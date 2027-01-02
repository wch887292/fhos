#!/usr/bin/env python3
"""Fhzfhos FAT32 多簇/追加/覆盖收缩 掉电回环（QEMU 无头，Stage1.13）。

驱动真实 PE ``FSBIG.EXE``（user/fsbound_demo.c）：
  * BIG.TXT 4096B 整簇写 + 1500B 跨簇追加（共 5596B）；
  * SHRINK.TXT 3000B -> 短内容覆盖收缩；
首次启动 PE 自检通过出 ``FS_WRITE_OK`` 后 SIGKILL 模拟掉电；第二次启动
PE 走只读复核出 ``FS_REBOOT_OK``；宿主再在镜像里搜首尾特征字节。

用法：
  make fsbound-test
  python3 tools/fsbound_test.py --img build/fhos.img --pe build/FSBIG.EXE
"""
import argparse
import os
import shutil
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkfat32 import build as build_fat_image  # noqa: E402
from persist_test import boot_once, tail, log  # noqa: E402

PE_NAME = "FSBIG.EXE"
TAIL = b"FSBIG-TAIL-7F3A9C21"
SHR_DATA = b"SHRUNK-SHORT-CONTENT-0123456789"

BOOT_CFG = ("gui=0\nmouse=0\nautorun=%s\n" % PE_NAME).encode("ascii")

FAIL_MARKERS = (
    b"FS_WRITE_FAIL",
    b"FS_REBOOT_FAIL",
    b"UNRESOLVED import",
    b"load FAILED",
)


def main() -> int:
    ap = argparse.ArgumentParser(description="Fhzfhos FAT32 写边界掉电测试")
    ap.add_argument("--img", default="build/fhos.img")
    ap.add_argument("--pe", default="build/FSBIG.EXE")
    ap.add_argument("--work", default="")
    ap.add_argument("--timeout", type=float, default=60.0)
    ap.add_argument("--qemu", default="")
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

    pe_bytes = open(a.pe, "rb").read()
    if pe_bytes[:2] != b"MZ":
        log("FAIL: %s 缺 MZ 头" % a.pe)
        return 2

    work = a.work or tempfile.mkdtemp(prefix="fhos-fsbound-")
    os.makedirs(work, exist_ok=True)
    sys_img = os.path.join(work, "sys.img")
    data_img = os.path.join(work, "data.img")
    shutil.copyfile(a.img, sys_img)

    with open(data_img, "wb") as f:
        f.write(build_fat_image(64, [
            ("BOOT.CFG", BOOT_CFG),
            (PE_NAME, pe_bytes),
        ]))

    log("工作目录 %s" % work)
    log("PE=%s (%d 字节)；BIG=5596B 多簇+追加，SHRINK=3000->%dB 收缩" %
        (a.pe, len(pe_bytes), len(SHR_DATA)))

    log("第一次启动：多簇写/追加/覆盖收缩 + 即时读回")
    ok1, log1 = boot_once(
        qemu, sys_img, data_img,
        os.path.join(work, "serial1.log"), a.timeout,
        b"FS_WRITE_OK", FAIL_MARKERS)
    if not ok1:
        log("FAIL: 未得到 FS_WRITE_OK")
        print(tail(log1, 5000))
        return 2
    log("首次写边界自检通过")

    log("已 SIGKILL 模拟掉电；第二次启动只读复核")
    ok2, log2 = boot_once(
        qemu, sys_img, data_img,
        os.path.join(work, "serial2.log"), a.timeout,
        b"FS_REBOOT_OK", FAIL_MARKERS)
    if not ok2:
        log("FAIL: 重启后未得到 FS_REBOOT_OK")
        print(tail(log2, 5000))
        return 2
    log("重启只读复核通过")

    disk = open(data_img, "rb").read()
    if TAIL not in disk:
        log("FAIL: 宿主镜像未找到 BIG.TXT 尾部魔串（多簇追加可能未落盘）")
        return 2
    if SHR_DATA not in disk:
        log("FAIL: 宿主镜像未找到收缩后的 SHRINK.TXT 内容")
        return 2
    log("宿主镜像复核：BIG 尾串与 SHRINK 短内容均在")

    log("PASS: 多簇写/跨簇追加/覆盖收缩在掉电重启后正确保留")
    print("=" * 60)
    print("PASS FAT32 boundary power-loss roundtrip")
    return 0


if __name__ == "__main__":
    sys.exit(main())
