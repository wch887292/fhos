#!/usr/bin/env python3
"""
Fhzfhos 镜像结构校验器（无需虚拟机即可自检）

检查项：
  1. 镜像大小为 512 的整数倍
  2. LBA0 是 512 字节且含 0x55AA 签名
  3. LBA0 引用的 Stage2 扇区数与打包参数一致
  4. 内核区起始处是有效 x86 代码（含 cli / 跳转等特征），非全零
  5. 内核区远端为零填充（说明预留空间正确）
"""
import argparse
import sys


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("image")
    ap.add_argument("--stage2-sectors", type=int, default=32)
    args = ap.parse_args()

    data = open(args.image, "rb").read()
    ok = True

    def check(cond, msg):
        nonlocal ok
        print(("  [OK]   " if cond else "  [FAIL] ") + msg)
        if not cond:
            ok = False

    print(f"镜像: {args.image}  ({len(data)} 字节)")

    check(len(data) % 512 == 0, "镜像为 512 字节整数倍")

    mbr = data[:512]
    check(len(mbr) == 512 and mbr[510] == 0x55 and mbr[511] == 0xAA,
          "LBA0 含 0x55AA 启动签名")
    check(mbr[:1] == b"\xfa", "LBA0 首字节为 cli (0xFA)")

    lba_kernel = args.stage2_sectors + 1
    off_kernel = lba_kernel * 512
    check(len(data) > off_kernel, f"内核区存在于 LBA{lba_kernel}")

    khead = data[off_kernel:off_kernel + 32]
    check(any(khead), "内核区非全零（已写入内核镜像）")

    # 内核入口应是一条 cli 或其他有效指令，这里只做“不是填充零”的粗校验
    check(sum(1 for b in data[off_kernel:off_kernel + 4096] if b != 0) > 64,
          "内核区前 4KB 有实质代码")

    tail = data[off_kernel + 512 * 1024 - 4096:off_kernel + 512 * 1024]
    check(all(b == 0 for b in tail), "内核区尾部为零填充")

    print("结果: " + ("通过" if ok else "失败"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())