#!/usr/bin/env python3
"""Fhzfhos 用户态 PE 写文件 / 掉电回环自动化（QEMU 无头，Stage1.11）。

与 persist_test.py 的区别：写动作不是内核自检函数做的，而是一个真实的
mingw-w64 PE32+ 程序 ``PERSIST.EXE`` 经 fhcrt stdio 完成：

    PE fopen("w")/fwrite/fclose -> SYS_FILE_WRITEOUT(49)
       fopen("a")/fwrite/fclose -> SYS_FILE_APPEND(50)
       -> FAT32 写/追加 + AHCI FLUSH -> PETEST.TXT

编排：
  1. 数据盘放 BOOT.CFG(gui=0, autorun=PERSIST.EXE) 和 PERSIST.EXE；
  2. 第一次启动内核自动运行 PE，PE 新建+追加+即时读回，串口出
     ``PE_WRITE_OK`` 后直接 SIGKILL（模拟掉电）；
  3. 第二次启动同一 PE，它发现文件已存在，只读比对，出 ``PE_REBOOT_OK``；
  4. 宿主侧在数据盘镜像字节里复核两段内容。

用法：
  make pe-persist-test
  python3 tools/pe_persist_test.py --img build/fhos.img --pe build/PERSIST.EXE
"""
import argparse
import os
import shutil
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkfat32 import build as build_fat_image  # noqa: E402
from persist_test import boot_once, tail, log  # noqa: E402

PE_NAME = "PERSIST.EXE"
DATA_NAME = "PETEST.TXT"
SEG1 = b"PE-PERSIST-SEG1-0123456789\n"
SEG2 = b"PE-PERSIST-SEG2-ABCDEFGHIJ\n"
EXPECT = SEG1 + SEG2

BOOT_CFG = ("gui=0\nmouse=0\nautorun=%s\n" % PE_NAME).encode("ascii")

# 任一阶段出现这些串都提前判失败，不必干等超时
FAIL_MARKERS = (
    b"PE_WRITE_FAIL",
    b"PE_REBOOT_FAIL",
    b"UNRESOLVED import",
    b"load FAILED",
    b"autorun: %s finished rc=-" % PE_NAME.encode("ascii"),
)


def main() -> int:
    ap = argparse.ArgumentParser(description="Fhzfhos PE 用户态写文件掉电回环")
    ap.add_argument("--img", default="build/fhos.img",
                    help="内核裸磁盘镜像（默认 build/fhos.img）")
    ap.add_argument("--pe", default="build/PERSIST.EXE",
                    help="待自动运行的 PE32+ 程序（默认 build/PERSIST.EXE）")
    ap.add_argument("--work", default="", help="工作目录（默认临时目录）")
    ap.add_argument("--timeout", type=float, default=60.0,
                    help="单次启动等待标记秒数（默认 60，PE 装载较慢）")
    ap.add_argument("--qemu", default="", help="qemu-system-x86_64 路径")
    a = ap.parse_args()

    qemu = a.qemu or os.environ.get("QEMU") or shutil.which("qemu-system-x86_64") \
        or "/usr/bin/qemu-system-x86_64"
    if not (os.path.isfile(qemu) or shutil.which(qemu)):
        log("SKIP: 未找到 qemu-system-x86_64，可用 --qemu 指定路径")
        return 3

    if not os.path.exists(a.img):
        log("FAIL: 系统镜像不存在：%s（先 make）" % a.img)
        return 2
    if not os.path.exists(a.pe):
        log("FAIL: PE 不存在：%s（先 make %s）" % (a.pe, PE_NAME))
        return 2

    with open(a.pe, "rb") as f:
        pe_bytes = f.read()
    if pe_bytes[:2] != b"MZ":
        log("FAIL: %s 不是有效 PE（缺 MZ 头）" % a.pe)
        return 2

    work = a.work or tempfile.mkdtemp(prefix="fhos-pepersist-")
    os.makedirs(work, exist_ok=True)
    sys_img = os.path.join(work, "sys.img")
    data_img = os.path.join(work, "data.img")
    shutil.copyfile(a.img, sys_img)

    # 干净数据盘：BOOT.CFG 指定 autorun，PE 本体一并放入；PETEST.TXT 由 PE 创建
    with open(data_img, "wb") as f:
        f.write(build_fat_image(64, [
            ("BOOT.CFG", BOOT_CFG),
            (PE_NAME, pe_bytes),
        ]))

    log("工作目录 %s" % work)
    log("PE=%s (%d 字节)，目标数据文件 %s（%d 字节）" %
        (a.pe, len(pe_bytes), DATA_NAME, len(EXPECT)))

    # ---------- 第一次：PE 新建 + 追加 + 即时读回，然后掉电 ----------
    log("第一次启动：autorun 运行 %s，fopen w/a 写 %s" % (PE_NAME, DATA_NAME))
    ok1, log1 = boot_once(
        qemu, sys_img, data_img,
        os.path.join(work, "serial1.log"), a.timeout,
        b"PE_WRITE_OK", FAIL_MARKERS)
    if not ok1:
        log("FAIL: 首次启动未得到 PE_WRITE_OK")
        print(tail(log1, 4000))
        return 2
    log("PE 首次写+追加+即时读回通过")

    # ---------- 第二次：掉电重启，同一 PE 走只读校验分支 ----------
    log("已 SIGKILL 模拟掉电；第二次启动，PE 应读到完整文件")
    ok2, log2 = boot_once(
        qemu, sys_img, data_img,
        os.path.join(work, "serial2.log"), a.timeout,
        b"PE_REBOOT_OK", FAIL_MARKERS)
    if not ok2:
        log("FAIL: 重启后未得到 PE_REBOOT_OK（用户态写入未持久化或读回不一致）")
        print(tail(log2, 4000))
        return 2
    log("PE 重启只读校验通过")

    # ---------- 宿主侧第三方字节复核 ----------
    disk = open(data_img, "rb").read()
    if not (SEG1 in disk and SEG2 in disk):
        log("FAIL: 宿主镜像未找到 PE 写入的完整两段 "
            "(seg1=%s seg2=%s)" % (SEG1 in disk, SEG2 in disk))
        return 2
    log("宿主镜像复核：PE 两段数据均在（连续拼接=%s）" % (EXPECT in disk))

    log("PASS: 真实 PE 经 fhcrt/int0x80/FAT32/AHCI 写入，掉电重启后完整保留")
    print("=" * 60)
    print("PASS PE user-mode write power-loss roundtrip")
    return 0


if __name__ == "__main__":
    sys.exit(main())
