#!/usr/bin/env python3
"""把一段 x86-64 机器码包装成最小可用的 PE32+ 可执行映像。

只做"能装载、能执行"这一件事：
  - 一个 .text 节（代码 + 内联字符串，RIP 相对寻址）
  - ImageBase 固定为 0x8000000000（Fhzfhos 用户代码段基址）
  - Subsystem = CUI，无导入表、无重定位
loader 侧按节表把节内容搬到 ImageBase+VirtualAddress 即可运行。

用法：python3 tools/mkpe.py --in build/pe_prog.bin --out build/EXEC.EXE
"""
import argparse
import struct

IMAGE_BASE = 0x8000000000
SEC_ALIGN = 0x1000
FILE_ALIGN = 0x200


def align_up(v, a):
    return (v + a - 1) // a * a


def build(code: bytes, image_bytes: int = 0) -> bytes:
    num_sections = 1
    text_va = SEC_ALIGN
    text_raw = FILE_ALIGN
    headers_size = align_up(0x40 + 4 + 20 + 240 + 40 * num_sections, FILE_ALIGN)
    raw_size = align_up(len(code), FILE_ALIGN)
    size_of_image = align_up(text_va + len(code), SEC_ALIGN)
    # --image-mb：把 SizeOfImage 撑到指定大小（文件本身不变大）。
    # 用来验证 loader 是按 4KB 页铺开映像，而不是要求"映像 ≤ 2MB"。
    if image_bytes:
        need = align_up(image_bytes, SEC_ALIGN)
        if need < size_of_image:
            raise SystemExit(f"--image-mb 太小：映像至少需要 {size_of_image} 字节")
        size_of_image = need

    out = bytearray(b"\x00" * headers_size)
    # --- DOS 头 ---
    out[0:2] = b"MZ"
    struct.pack_into("<I", out, 0x3C, 0x40)          # e_lfanew
    # --- PE 签名 ---
    out[0x40:0x44] = b"PE\x00\x00"
    coff = 0x44
    struct.pack_into("<HHIIIHH", out, coff,
                     0x8664,        # Machine = AMD64
                     num_sections,
                     0, 0, 0,
                     240,           # SizeOfOptionalHeader (PE32+)
                     0x0022)        # EXECUTABLE_IMAGE | LARGE_ADDRESS_AWARE
    opt = coff + 20
    struct.pack_into("<HBB", out, opt, 0x20B, 1, 0)  # Magic=PE32+, linker 1.0
    struct.pack_into("<I", out, opt + 4, raw_size)   # SizeOfCode
    struct.pack_into("<I", out, opt + 8, 0)          # SizeOfInitializedData
    struct.pack_into("<I", out, opt + 12, 0)         # SizeOfUninitializedData
    struct.pack_into("<I", out, opt + 16, text_va)   # AddressOfEntryPoint
    struct.pack_into("<I", out, opt + 20, text_va)   # BaseOfCode
    struct.pack_into("<Q", out, opt + 24, IMAGE_BASE)  # ImageBase
    struct.pack_into("<I", out, opt + 32, SEC_ALIGN)
    struct.pack_into("<I", out, opt + 36, FILE_ALIGN)
    struct.pack_into("<HHHH", out, opt + 40, 6, 0, 0, 0)  # OS / image version
    struct.pack_into("<HHHH", out, opt + 48, 6, 0, 0, 0)  # Subsystem version
    struct.pack_into("<I", out, opt + 56, size_of_image)
    struct.pack_into("<I", out, opt + 60, headers_size)
    struct.pack_into("<H", out, opt + 68, 3)         # Subsystem = CUI
    struct.pack_into("<Q", out, opt + 72, 0x100000)  # SizeOfStackReserve
    struct.pack_into("<Q", out, opt + 80, 0x1000)    # SizeOfStackCommit
    struct.pack_into("<Q", out, opt + 88, 0x100000)
    struct.pack_into("<Q", out, opt + 96, 0x1000)
    struct.pack_into("<I", out, opt + 108, 16)       # NumberOfRvaAndSizes
    # 16 个数据目录全 0（无导入/重定位/资源）

    # --- 节表 ---
    sec = opt + 240
    out[sec:sec + 8] = b".text\x00\x00\x00"
    struct.pack_into("<IIII", out, sec + 8, len(code), text_va, raw_size, text_raw)
    struct.pack_into("<I", out, sec + 36, 0x60000020)  # CODE|EXECUTE|READ

    # --- 节内容 ---
    out += code
    out += b"\x00" * (raw_size - len(code))
    return bytes(out)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--in", dest="src", required=True)
    ap.add_argument("--out", dest="dst", required=True)
    ap.add_argument("--image-mb", dest="image_mb", type=int, default=0,
                    help="把映像大小撑到 N MB（验证 32MB 上限与按页铺开）")
    a = ap.parse_args()
    with open(a.src, "rb") as f:
        code = f.read()
    if not code:
        raise SystemExit("empty input")
    data = build(code, a.image_mb * 1024 * 1024)
    with open(a.dst, "wb") as f:
        f.write(data)
    img = struct.unpack_from("<I", data, 0x44 + 20 + 56)[0]
    print(f"[ok] {a.dst} {len(data)} bytes (PE32+, image base 0x{IMAGE_BASE:x}, "
          f"image {img} bytes = {img / 1048576:.1f} MB)")


if __name__ == "__main__":
    main()
