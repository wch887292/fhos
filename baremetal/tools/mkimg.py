#!/usr/bin/env python3
"""
Fhzfhos Stage1.1 镜像打包器

磁盘布局（LBA，每扇区 512 字节）：
    LBA 0                : MBR (512B)
    LBA 1 .. S2          : Stage2 加载器
    LBA B0 .. B0+B1-1    : boot32（32 位早期引导，页表 + 长模式切换）
    LBA K0 .. K0+K1-1    : kernel64（64 位主内核）

产物是裸磁盘镜像：dd 写入 U 盘即可在 BIOS 主板上启动。
"""
import argparse
import os
import sys


def pad(data: bytes, size: int) -> bytes:
    if len(data) > size:
        raise SystemExit(f"数据超长: {len(data)} > {size}")
    return data + b"\x00" * (size - len(data))


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--mbr", required=True)
    ap.add_argument("--stage2", required=True)
    ap.add_argument("--boot32", required=True)
    ap.add_argument("--kernel64", required=True)
    ap.add_argument("--stage2-sectors", type=int, default=31)
    ap.add_argument("--boot32-sectors", type=int, default=96)
    ap.add_argument("--kernel64-sectors", type=int, default=512)
    ap.add_argument("--out", required=True)
    args = ap.parse_args()

    mbr = open(args.mbr, "rb").read()
    stage2 = open(args.stage2, "rb").read()
    boot32 = open(args.boot32, "rb").read()
    kernel64 = open(args.kernel64, "rb").read()

    if len(mbr) != 512:
        raise SystemExit(f"MBR 必须是 512 字节，实际 {len(mbr)}")
    if mbr[510] != 0x55 or mbr[511] != 0xAA:
        raise SystemExit("MBR 缺少 0x55AA 启动签名")

    s2_zone = args.stage2_sectors * 512
    b32_zone = args.boot32_sectors * 512
    k64_zone = args.kernel64_sectors * 512

    if len(stage2) > s2_zone:
        raise SystemExit(f"Stage2 超出预留空间 ({len(stage2)} > {s2_zone})")
    if len(boot32) > b32_zone:
        raise SystemExit(f"boot32 超出预留空间 ({len(boot32)} > {b32_zone})")
    if len(kernel64) > k64_zone:
        raise SystemExit(f"kernel64 超出预留空间 ({len(kernel64)} > {k64_zone})")

    image = (mbr
             + pad(stage2, s2_zone)
             + pad(boot32, b32_zone)
             + pad(kernel64, k64_zone))

    os.makedirs(os.path.dirname(os.path.abspath(args.out)) or ".", exist_ok=True)
    with open(args.out, "wb") as f:
        f.write(image)

    total_sectors = len(image) // 512
    lba_b32 = 1 + args.stage2_sectors
    lba_k64 = lba_b32 + args.boot32_sectors
    print(f"[ok] 镜像写出: {args.out}")
    print(f"     大小      : {len(image)} 字节 ({len(image)/1024/1024:.2f} MB)")
    print(f"     总扇区    : {total_sectors}")
    print(f"     Stage2    : LBA 1..{args.stage2_sectors}  ({len(stage2)} 字节有效)")
    print(f"     boot32    : LBA {lba_b32} 起  ({len(boot32)} 字节有效)  -> 0x10000")
    print(f"     kernel64  : LBA {lba_k64} 起  ({len(kernel64)} 字节有效)  -> 0x1C000")
    return 0


if __name__ == "__main__":
    sys.exit(main())