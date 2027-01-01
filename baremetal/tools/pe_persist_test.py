#!/usr/bin/env python3
"""Fhzfhos 用户态 PE 写文件 / 掉电回环自动化（QEMU 无头，Stage1.11）。

支持两套 profile：

* stdio（默认）：PERSIST.EXE 经 fhcrt msvcrt stdio
  （fopen/fwrite/fclose -> SYS_FILE_WRITEOUT/APPEND）写 PETEST.TXT；
* win32：W32FILE.EXE 经 fhcrt 的 Win32 文件句柄
  （CreateFileA/WriteFile/CloseHandle）写 W32TEST.TXT。

编排一致：
  1. 数据盘放 BOOT.CFG(gui=0, autorun=<PE>) 与 PE 本体；
  2. 第一次启动内核自动运行 PE，写后即时读回，串口出 ``*_WRITE_OK``
     后直接 SIGKILL（模拟掉电）；
  3. 第二次启动同一 PE 走只读校验分支，出 ``*_REBOOT_OK``；
  4. 宿主侧在数据盘镜像字节里复核两段内容。

用法：
  make pe-persist-test
  make w32-persist-test
  python3 tools/pe_persist_test.py --profile stdio \
      --img build/fhos.img --pe build/PERSIST.EXE
"""
import argparse
import os
import shutil
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkfat32 import build as build_fat_image  # noqa: E402
from persist_test import boot_once, tail, log  # noqa: E402

PROFILES = {
    "stdio": {
        "pe": "build/PERSIST.EXE",
        "data": "PETEST.TXT",
        "seg1": b"PE-PERSIST-SEG1-0123456789\n",
        "seg2": b"PE-PERSIST-SEG2-ABCDEFGHIJ\n",
        "want1": b"PE_WRITE_OK",
        "want2": b"PE_REBOOT_OK",
    },
    "win32": {
        "pe": "build/W32FILE.EXE",
        "data": "W32TEST.TXT",
        "seg1": b"W32-FILE-SEG1-0123456789\n",
        "seg2": b"W32-FILE-SEG2-ABCDEFGHIJ\n",
        "want1": b"W32_WRITE_OK",
        "want2": b"W32_REBOOT_OK",
    },
    "fsops": {
        # Stage2.1：目录/改名/截断/删除。最终 G.TXT 内容为 "01234"，
        # OPSDIR 目录与 DONE 标记存在；删除项不做字节否定（FAT 删除目录项
        # 仅置 0xE5，名字余字节可能残留），以 PE 重启分支的语义断言为准。
        "pe": "build/FSOPS.EXE",
        "want1": b"FS_WRITE_OK",
        "want2": b"FS_REBOOT_OK",
        "host_contains": [b"01234", b"OPSDIR", b"G       TXT", b"DONE"],
    },
}

# 任一阶段出现这些子串都提前判失败，不必干等超时
FAIL_MARKERS = (
    b"WRITE_FAIL",
    b"REBOOT_FAIL",
    b"UNRESOLVED import",
    b"load FAILED",
)


def main() -> int:
    ap = argparse.ArgumentParser(description="Fhzfhos PE 用户态写文件掉电回环")
    ap.add_argument("--profile", choices=sorted(PROFILES), default="stdio",
                    help="stdio=fhcrt C 文件流；win32=CreateFileA/WriteFile")
    ap.add_argument("--img", default="build/fhos.img",
                    help="内核裸磁盘镜像（默认 build/fhos.img）")
    ap.add_argument("--pe", default=None,
                    help="待运行 PE（默认按 profile 取 build/*.EXE）")
    ap.add_argument("--work", default="", help="工作目录（默认临时目录）")
    ap.add_argument("--timeout", type=float, default=60.0,
                    help="单次启动等待标记秒数（默认 60，PE 装载较慢）")
    ap.add_argument("--qemu", default="", help="qemu-system-x86_64 路径")
    a = ap.parse_args()

    prof = PROFILES[a.profile]
    pe_path = a.pe or prof["pe"]
    seg1, seg2 = prof.get("seg1", b""), prof.get("seg2", b"")
    expect = seg1 + seg2
    want1, want2 = prof["want1"], prof["want2"]
    data_name = prof.get("data", "(namespace ops)")
    host_contains = prof.get("host_contains", [])

    qemu = a.qemu or os.environ.get("QEMU") or shutil.which("qemu-system-x86_64") \
        or "/usr/bin/qemu-system-x86_64"
    if not (os.path.isfile(qemu) or shutil.which(qemu)):
        log("SKIP: 未找到 qemu-system-x86_64，可用 --qemu 指定路径")
        return 3

    if not os.path.exists(a.img):
        log("FAIL: 系统镜像不存在：%s（先 make）" % a.img)
        return 2
    if not os.path.exists(pe_path):
        log("FAIL: PE 不存在：%s（先 make 对应目标）" % pe_path)
        return 2

    with open(pe_path, "rb") as f:
        pe_bytes = f.read()
    if pe_bytes[:2] != b"MZ":
        log("FAIL: %s 不是有效 PE（缺 MZ 头）" % pe_path)
        return 2

    # BOOT.CFG autorun 与数据盘里的 PE 名都用大写 8.3
    autorun_name = os.path.basename(pe_path).upper()
    boot_cfg = ("gui=0\nmouse=0\nautorun=%s\n" % autorun_name).encode("ascii")

    work = a.work or tempfile.mkdtemp(prefix="fhos-pepersist-")
    os.makedirs(work, exist_ok=True)
    sys_img = os.path.join(work, "sys.img")
    data_img = os.path.join(work, "data.img")
    shutil.copyfile(a.img, sys_img)

    # 干净数据盘：BOOT.CFG 指定 autorun，PE 本体一并放入；数据文件由 PE 创建
    with open(data_img, "wb") as f:
        f.write(build_fat_image(64, [
            ("BOOT.CFG", boot_cfg),
            (autorun_name, pe_bytes),
        ]))

    log("[%s] 工作目录 %s" % (a.profile, work))
    if expect:
        log("PE=%s (%d 字节)，autorun=%s，目标 %s（%d 字节）" %
            (pe_path, len(pe_bytes), autorun_name, data_name, len(expect)))
    else:
        log("PE=%s (%d 字节)，autorun=%s，命名空间操作 profile" %
            (pe_path, len(pe_bytes), autorun_name))

    # ---------- 第一次：写 + 即时读回，然后掉电 ----------
    log("第一次启动：autorun 运行 %s（%s）" % (autorun_name, data_name))
    ok1, log1 = boot_once(
        qemu, sys_img, data_img,
        os.path.join(work, "serial1.log"), a.timeout,
        want1, FAIL_MARKERS)
    if not ok1:
        log("FAIL: 首次启动未得到 %s" % want1.decode())
        print(tail(log1, 4000))
        return 2
    log("PE 首次写入+即时读回通过（%s）" % want1.decode())

    # ---------- 第二次：掉电重启，同一 PE 走只读校验 ----------
    log("已 SIGKILL 模拟掉电；第二次启动，PE 应读到完整文件")
    ok2, log2 = boot_once(
        qemu, sys_img, data_img,
        os.path.join(work, "serial2.log"), a.timeout,
        want2, FAIL_MARKERS)
    if not ok2:
        log("FAIL: 重启后未得到 %s（用户态写入未持久化或读回不一致）" %
            want2.decode())
        print(tail(log2, 4000))
        return 2
    log("PE 重启只读校验通过（%s）" % want2.decode())

    # ---------- 宿主侧第三方字节复核 ----------
    disk = open(data_img, "rb").read()
    if host_contains:
        missing = [tok for tok in host_contains if tok not in disk]
        if missing:
            log("FAIL: 宿主镜像缺少期望字节：%s" %
                [m.decode("ascii", "replace") for m in missing])
            return 2
        log("宿主镜像复核：%d 项目录/内容字节均在" % len(host_contains))
    else:
        if not (seg1 in disk and seg2 in disk):
            log("FAIL: 宿主镜像未找到 PE 写入的完整两段 "
                "(seg1=%s seg2=%s)" % (seg1 in disk, seg2 in disk))
            return 2
        log("宿主镜像复核：两段数据均在（连续拼接=%s）" % (expect in disk))

    log("PASS[%s]: 真实 PE 用户态写入在掉电重启后完整保留" % a.profile)
    print("=" * 60)
    print("PASS PE(%s) user-mode write power-loss roundtrip" % a.profile)
    return 0


if __name__ == "__main__":
    sys.exit(main())
