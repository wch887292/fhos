#!/usr/bin/env python3
"""
FhOS FAT32 卷镜像生成器（只读场景够用）

生成一个最小可用的 FAT32 卷镜像，供 AHCI 驱动挂载测试：
  - 512 字节扇区，保留区 32 扇区，双 FAT
  - 根目录为簇 2
  - 写入若干 8.3 短名文件

用法：
  python3 tools/mkfat32.py --out build/fat32.img --size-mb 64 \
      --file HELLO.TXT:docs/hello.txt
"""

import argparse
import os
import struct
import sys

SECTOR = 512


def name83(name):
    """把短名规范成 11 字节 8.3 字段"""
    name = name.upper()
    if '.' in name:
        base, ext = name.split('.', 1)
    else:
        base, ext = name, ''
    if len(base) > 8 or len(ext) > 3:
        raise SystemExit("短名必须是 8.3 格式: %s" % name)
    return (base.ljust(8) + ext.ljust(3)).encode('ascii')


def long_name_checksum(name_field):
    s = 0
    for b in name_field:
        s = (((s & 1) << 7) + (s >> 1) + b) & 0xFF
    return s


def build(size_mb, files):
    total_sectors = size_mb * 1024 * 1024 // SECTOR
    reserved = 32
    num_fats = 2
    spc = 1                                   # 1 扇区/簇

    # 先粗估 FAT 大小，再迭代收敛
    fat_size = 1
    while True:
        data_sectors = total_sectors - reserved - num_fats * fat_size
        clusters = data_sectors // spc
        need = ((clusters + 2) * 4 + SECTOR - 1) // SECTOR
        if need <= fat_size:
            break
        fat_size = need

    # 布局：先给根目录 1 簇，再依次给每个文件分簇
    cluster_of = {}
    next_cluster = 2
    root_cluster = next_cluster
    next_cluster += 1
    file_plan = []

    for path, data in files:
        n = max(1, (len(data) + spc * SECTOR - 1) // (spc * SECTOR))
        first = next_cluster
        chain = list(range(first, first + n))
        next_cluster += n
        file_plan.append((path, data, first, chain))

    if next_cluster - 2 > clusters:
        raise SystemExit("卷太小，放不下这些文件")

    img = bytearray(total_sectors * SECTOR)

    # ---------------- BPB ----------------
    bpb = bytearray(SECTOR)
    bpb[0:3] = b'\xEB\x58\x90'
    bpb[3:11] = b'FHOS    '
    bpb[0x0B:0x0D] = struct.pack('<H', SECTOR)
    bpb[0x0D] = spc
    bpb[0x0E:0x10] = struct.pack('<H', reserved)
    bpb[0x10] = num_fats
    bpb[0x11:0x13] = struct.pack('<H', 0)      # root entries（FAT32 为 0）
    bpb[0x13:0x15] = struct.pack('<H', 0)      # total16
    bpb[0x15] = 0xF8                           # media
    bpb[0x16:0x18] = struct.pack('<H', 0)      # fat16
    bpb[0x18:0x1A] = struct.pack('<H', 32)     # sectors/track
    bpb[0x1A:0x1C] = struct.pack('<H', 64)     # heads
    bpb[0x1C:0x20] = struct.pack('<I', 0)      # hidden
    bpb[0x20:0x24] = struct.pack('<I', total_sectors)
    bpb[0x24:0x28] = struct.pack('<I', fat_size)
    bpb[0x28:0x2A] = struct.pack('<H', 0)      # ext flags
    bpb[0x2A:0x2C] = struct.pack('<H', 0)      # fs version
    bpb[0x2C:0x30] = struct.pack('<I', root_cluster)
    bpb[0x30:0x32] = struct.pack('<H', 1)      # fsinfo
    bpb[0x32:0x34] = struct.pack('<H', 6)      # backup boot
    bpb[0x34:0x36] = struct.pack('<H', 1)      # drive number
    bpb[0x36] = 0x29
    bpb[0x38:0x3B] = struct.pack('<I', 0x1234ABCD)
    bpb[0x3B:0x43] = b'FhOS VOL   '
    bpb[0x43:0x4B] = b'FAT32   '
    bpb[510:512] = b'\x55\xAA'
    img[0:SECTOR] = bpb

    # ---------------- FAT ----------------
    fat = bytearray(fat_size * SECTOR)
    def set_fat(cl, val):
        off = cl * 4
        fat[off:off + 4] = struct.pack('<I', val & 0x0FFFFFFF)

    set_fat(0, 0x0FFFFFF8)      # 介质描述
    set_fat(1, 0x0FFFFFFF)
    set_fat(root_cluster, 0x0FFFFFFF)
    for _, _, _, chain in file_plan:
        for a, b in zip(chain, chain[1:]):
            set_fat(a, b)
        set_fat(chain[-1], 0x0FFFFFFF)

    for i in range(num_fats):
        base = (reserved + i * fat_size) * SECTOR
        img[base:base + len(fat)] = fat

    # ---------------- 目录与数据 ----------------
    def cluster_offset(cl):
        return (reserved + num_fats * fat_size + (cl - 2) * spc) * SECTOR

    root_off = cluster_offset(root_cluster)
    entries = []
    for path, data, _, chain in file_plan:
        nm = name83(os.path.basename(path))
        e = bytearray(32)
        e[0:11] = nm
        e[0x0B] = 0x20                          # archive
        e[0x0C] = 0
        e[0x14:0x16] = struct.pack('<H', (chain[0] >> 16) & 0xFFFF)   # 簇号高 16 位
        e[0x1A:0x1C] = struct.pack('<H', chain[0] & 0xFFFF)           # 簇号低 16 位
        e[0x1C:0x20] = struct.pack('<I', len(data))                   # 文件大小
        entries.append(e)
        off = cluster_offset(chain[0])
        img[off:off + len(data)] = data

    blob = b''.join(entries)
    img[root_off:root_off + len(blob)] = blob

    return bytes(img)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', required=True)
    ap.add_argument('--size-mb', type=int, default=64)
    ap.add_argument('--file', action='append', default=[],
                    help='名字:内容文件路径（名字须 8.3）')
    a = ap.parse_args()

    files = []
    for spec in a.file:
        name, src = spec.split(':', 1)
        with open(src, 'rb') as f:
            files.append((name, f.read()))

    data = build(a.size_mb, files)
    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    with open(a.out, 'wb') as f:
        f.write(data)
    print("[ok] FAT32 卷镜像: %s (%d 字节, %d MB)" %
          (a.out, len(data), a.size_mb))
    for path, d, first, chain in [(p, d, 0, []) for p, d in files]:
        print("     文件 %-12s %d 字节" % (path, len(d)))


if __name__ == '__main__':
    main()
