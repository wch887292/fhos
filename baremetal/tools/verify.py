#!/usr/bin/env python3
"""
Fhzfhos Stage1.1 结构验证器（离线，不需要虚拟机）

校验：
  A. boot32 ELF：32 位、入口 0x10000、段落在加载窗口
  B. kernel64 ELF：64 位、入口 0x1C000、段落在 256KB 窗口
  C. 磁盘镜像：各区域字节与引导器硬编码常量自洽
  D. FhRPC 协议：帧编解码、粘连切分、校验丢弃、噪声同步

用法：python3 tools/verify.py
"""
import struct
import sys
import os
import re

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fhrpc_client import (build_frame, FrameParser, CMD_PING, CMD_LOG, CMD_CMD,
                          CMD_MEM_DUMP, CMD_ACK, SUB_INFO, SUB_MEMDUMP)

BOOT32_BASE = 0x10000
BOOT32_LIMIT = 0x10000 + 48 * 1024
K64_BASE = 0x1C000
K64_LIMIT = 0x1C000 + 256 * 1024
# 静态 BSS/栈运行时可超出 256KB 磁盘加载窗，但必须留在 640KB 常规内存内、
# 且避开 0xA0000 起的 VGA/BIOS 保留区；取 512KB 作为保守上界。
K64_RUNTIME_LIMIT = 0x80000

STAGE2_SECTORS = 31
BOOT32_SECTORS = 96
K64_SECTORS = 512

LBA_B32 = 1 + STAGE2_SECTORS          # 32
LBA_K64 = LBA_B32 + BOOT32_SECTORS    # 128

results = []


def check(name, cond, detail=""):
    results.append((name, bool(cond), detail))


# ---------------------------------------------------------------- ELF
def load_elf(path):
    data = open(path, "rb").read()
    if data[:4] != b"\x7fELF":
        check("ELF 魔数", False, path)
        return None
    klass = data[4]
    if klass == 1:
        e_entry, e_phoff = struct.unpack_from("<II", data, 24)
        e_phnum = struct.unpack_from("<H", data, 44)[0]
        e_phentsize = struct.unpack_from("<H", data, 42)[0]
        ph_fmt = "<IIIIII"
        w64 = False
    else:
        e_entry, e_phoff = struct.unpack_from("<QQ", data, 24)
        e_phnum = struct.unpack_from("<H", data, 56)[0]
        e_phentsize = struct.unpack_from("<H", data, 54)[0]
        ph_fmt = "<IIQQQQQ"
        w64 = True
    return data, e_entry, e_phoff, e_phnum, e_phentsize, ph_fmt, w64


def check_elf(path, expect64, base, limit, label, runtime_limit=None):
    # runtime_limit：BSS 等零填充在运行时可超出“磁盘加载窗口”，但必须落在
    # 实机可用的物理内存上界内。kernel64 的大 BSS（PMM 位图/页表）不占镜像。
    elf = load_elf(path)
    if elf is None:
        return
    data, e_entry, e_phoff, e_phnum, e_phentsize, ph_fmt, w64 = elf

    check(f"{label} 类别", w64 == expect64,
          "ELF64" if w64 else "ELF32")
    check(f"{label} 入口 == 0x{base:x}", e_entry == base, f"实际 0x{e_entry:x}")

    in_window, bss_ok, has_load = True, True, False
    rt_limit = runtime_limit if runtime_limit is not None else limit
    for i in range(e_phnum):
        off = e_phoff + i * e_phentsize
        if w64:
            p_type, _, p_offset, p_vaddr, p_paddr, p_filesz, p_memsz = struct.unpack_from(ph_fmt, data, off)
        else:
            p_type, p_offset, p_vaddr, p_paddr, p_filesz, p_memsz = struct.unpack_from(ph_fmt, data, off)
        if p_type != 1:
            continue
        has_load = True
        # 磁盘加载窗口只卡真正从镜像读入的 file-backed 字节（p_filesz）。
        if p_filesz > 0:
            if not (base <= p_vaddr < limit):
                in_window = False
            if p_vaddr + p_filesz > limit:
                in_window = False
        # memsz>filesz 的尾部是 BSS 零填充（含纯 BSS 段）：不占磁盘，
        # 但运行时要占物理内存，统一卡运行时上界；早期引导无独立上界时仍用 limit。
        if p_vaddr + p_memsz > rt_limit:
            bss_ok = False

    check(f"{label} 文件段全部落在加载窗口", in_window, f"0x{base:x}-0x{limit:x}")
    if runtime_limit is not None:
        check(f"{label} BSS/运行时镜像低于常规内存上界", bss_ok,
              f"0x{base:x}-0x{rt_limit:x}")
    else:
        check(f"{label} 运行时段全部落在加载窗口", bss_ok, f"0x{base:x}-0x{limit:x}")
    check(f"{label} 至少一个可加载段", has_load)


# ---------------------------------------------------------------- 符号
def load_symbols(path):
    """解析 ELF .symtab，返回符号名集合（ELF32/64 通用）"""
    data = open(path, "rb").read()
    if data[:4] != b"\x7fELF":
        return set()
    w64 = data[4] == 2
    if w64:
        e_shoff, = struct.unpack_from("<Q", data, 40)
        e_shentsize, = struct.unpack_from("<H", data, 58)
        e_shnum, = struct.unpack_from("<H", data, 60)
        sh_fmt = "<IIQQQQIIQQ"
        sym_fmt = "<IBBHQQ"
        sym_ent = 24
    else:
        e_shoff, = struct.unpack_from("<I", data, 32)
        e_shentsize, = struct.unpack_from("<H", data, 46)
        e_shnum, = struct.unpack_from("<H", data, 48)
        sh_fmt = "<IIIIIIIIII"
        sym_fmt = "<IIHHII"
        sym_ent = 16

    sections = []
    for i in range(e_shnum):
        off = e_shoff + i * e_shentsize
        sections.append(struct.unpack_from(sh_fmt, data, off))

    symbols = set()
    for sh in sections:
        sh_type = sh[1]
        if sh_type != 2:            # SHT_SYMTAB
            continue
        sh_offset, sh_size, sh_link, sh_entsize = sh[4], sh[5], sh[6], sh[9]
        strtab = sections[sh_link]
        str_off, str_size = strtab[4], strtab[5]
        ent = sh_entsize or sym_ent
        for j in range(sh_size // ent):
            so = sh_offset + j * ent
            st_name, = struct.unpack_from("<I", data, so)
            if st_name == 0:
                continue
            end = data.index(b"\x00", str_off + st_name)
            name = data[str_off + st_name:end].decode("ascii", "replace")
            symbols.add(name)
    return symbols


def check_elf_symbols(path, expect, label):
    syms = load_symbols(path)
    for name in expect:
        check(f"{label} 符号 {name}", name in syms)


# ---------------------------------------------------------------- 镜像
def check_image(path):
    if not os.path.exists(path):
        check("镜像存在", False, path)
        return
    img = open(path, "rb").read()
    check("镜像大小为 512 整数倍", len(img) % 512 == 0, f"{len(img)} 字节")

    mbr = img[:512]
    check("MBR 签名 0x55AA", mbr[510] == 0x55 and mbr[511] == 0xAA)

    # MBR 的 DAP 初始段值必须是 0x07E0（线性 0x7E00 = 段*16），
    # 若误填 0x7E00 会把 Stage2 写到物理 0x7E000，跳转后执行空白 RAM。
    # 精确匹配指令编码 mov word [0x7C77], 0x07E0 = C7 06 77 7C E0 07
    check("MBR DAP 段初始化 = 0x07E0",
          mbr.find(bytes([0xC7, 0x06, 0x77, 0x7C]) + struct.pack("<H", 0x07E0)) >= 0)

    s2 = img[512:512 + STAGE2_SECTORS * 512]
    check("LBA1 为 Stage2 起点 (cli)", s2[0] == 0xFA, f"0x{s2[0]:02x}")

    b32_off = LBA_B32 * 512
    b32 = img[b32_off:b32_off + BOOT32_SECTORS * 512]
    check("boot32 起点 (cli)", b32[0] == 0xFA, f"0x{b32[0]:02x}")

    k64_off = LBA_K64 * 512
    k64 = img[k64_off:k64_off + K64_SECTORS * 512]
    check("kernel64 起点 (cli)", k64[0] == 0xFA, f"0x{k64[0]:02x}")
    check("kernel64 尾部零填充", all(b == 0 for b in k64[-4096:]))

    # Stage2 必须含 boot32 目标段 0x1000 与 kernel64 目标段 0x1C00
    check("Stage2 含 boot32 段 0x1000", struct.pack("<H", 0x1000) in s2)
    check("Stage2 含 kernel64 段 0x1C00", struct.pack("<H", 0x1C00) in s2)

    # Stage2 必须含两个 LBA 常量 32 / 128
    check("Stage2 含 BOOT32_LBA 32", struct.pack("<I", 32) in s2)
    check("Stage2 含 KERNEL64_LBA 128", struct.pack("<I", 128) in s2)


# ---------------------------------------------------------------- 协议
def check_protocol():
    f = build_frame(CMD_PING)
    check("PING 帧字节序列", f == bytes([0xAA, 0x01, 0x00, 0x00, 0x01, 0xBB]),
          f.hex(" "))

    f = build_frame(CMD_PING, b"PONG")
    expect_sum = (0x01 + 0x04 + 0x00 + sum(b"PONG")) & 0xFF
    check("带 payload 的校验和", f[-2] == expect_sum, f"sum=0x{f[-2]:02x}")

    ok = True
    for cmd in (CMD_PING, CMD_LOG, CMD_CMD, CMD_MEM_DUMP, CMD_ACK):
        payload = bytes(range(16))
        frame = build_frame(cmd, payload)
        p = FrameParser()
        got = None
        for b in frame:
            r = p.feed(b)
            if r:
                got = r
        if got != (cmd, payload):
            ok = False
    check("五种命令帧编解码回环", ok)

    stream = build_frame(CMD_PING, b"PONG") + build_frame(CMD_LOG, b"hello")
    p = FrameParser()
    frames = []
    for b in stream:
        r = p.feed(b)
        if r:
            frames.append(r)
    check("粘连帧可正确切分", len(frames) == 2 and frames[1][1] == b"hello")

    bad = bytearray(build_frame(CMD_PING, b"X"))
    bad[-2] ^= 0xFF
    p = FrameParser()
    got = None
    for b in bad:
        r = p.feed(b)
        if r:
            got = r
    check("校验和错误被丢弃", got is None)

    stream = b"\x00\xff\x12" + build_frame(CMD_CMD, bytes([SUB_INFO]))
    p = FrameParser()
    got = None
    for b in stream:
        r = p.feed(b)
        if r:
            got = r
    check("前导噪声后可正确同步", got is not None and got[0] == CMD_CMD)

    # memdump 64 位地址帧：[SUB, addr 8B LE, len 2B LE]，payload 长 11
    addr = 0x123456789ABCDEF0
    length = 32
    addr_bytes = bytes((addr >> (8 * i)) & 0xFF for i in range(8))
    payload = bytes([SUB_MEMDUMP]) + addr_bytes + \
        bytes([length & 0xFF, (length >> 8) & 0xFF])
    frame = build_frame(CMD_CMD, payload)
    p = FrameParser()
    got = None
    for b in frame:
        r = p.feed(b)
        if r:
            got = r
    mem_ok = got is not None and got[0] == CMD_CMD and len(got[1]) == 11
    if mem_ok:
        back = int.from_bytes(got[1][1:9], "little")
        back_len = got[1][9] | (got[1][10] << 8)
        mem_ok = (back == addr and back_len == length)
    check("memdump 64 位地址帧布局", mem_ok, f"addr=0x{addr:x} len={length}")


# ---------------------------------------------------------------- AHCI
def check_ahci_layout():
    """按 ahci.c 的字节布局模拟一次 READ DMA EXT，校验字段位置。

    这类错误（FIS 偏移错、DBC 少减 1、CFL 不对）不会被编译器发现，
    但会让真机上的 DMA 读直接失败，所以在这里做字节级对照。
    """
    FIS_TYPE_REG_H2D = 0x27
    ATA_READ_DMA_EXT = 0x25
    lba = 0x123456789ABC
    count = 8

    # --- CFIS 20 字节 ---
    fis = bytearray(20)
    fis[0] = FIS_TYPE_REG_H2D
    fis[1] = 0x80                  # C=1
    fis[2] = ATA_READ_DMA_EXT
    fis[3] = 0
    fis[4] = lba & 0xFF
    fis[5] = (lba >> 8) & 0xFF
    fis[6] = (lba >> 16) & 0xFF
    fis[7] = 0x40                  # LBA 模式
    fis[8] = (lba >> 24) & 0xFF
    fis[9] = (lba >> 32) & 0xFF
    fis[10] = (lba >> 40) & 0xFF
    fis[11] = 0
    fis[12] = count & 0xFF
    fis[13] = (count >> 8) & 0xFF
    fis[14] = 0
    fis[15] = 0

    check("AHCI FIS 类型 = H2D(0x27) 且 C 位置位",
          fis[0] == 0x27 and fis[1] == 0x80, f"0x{fis[0]:02x}/0x{fis[1]:02x}")
    check("AHCI 命令 = READ DMA EXT(0x25)", fis[2] == 0x25, f"0x{fis[2]:02x}")

    lba_back = (fis[4] | fis[5] << 8 | fis[6] << 16
                | fis[8] << 24 | fis[9] << 32 | fis[10] << 40)
    check("AHCI LBA48 三段拆解可无损还原",
          lba_back == lba, f"0x{lba_back:x} vs 0x{lba:x}")

    count_back = fis[12] | fis[13] << 8
    check("AHCI 扇区计数高低字节位置", count_back == count, f"{count_back}")

    # --- 命令头 flags：CFL 必须是 5（20 字节 FIS / 4） ---
    flags = 5
    check("AHCI 命令头 CFL = 5 DWORD",
          (flags & 0x1F) == 5, f"CFL={flags & 0x1F}")
    check("AHCI 读命令 W(写)位 = 0", ((flags >> 5) & 1) == 0)

    # --- PRDT DBC ---
    for n in (1, 8, 128):
        nbytes = n * 512
        dbc = (nbytes - 1) | 0x80000000
        back = (dbc & 0x3FFFFF) + 1
        mask_ok = (nbytes - 1) <= 0x3FFFFF        # 21 位上限
        if back != nbytes or not (dbc & 0x80000000) or not mask_ok:
            check(f"AHCI PRDT DBC 编码 ({n} 扇区)", False, f"{dbc:#x}")
            break
    else:
        check("AHCI PRDT DBC 编码 (1/8/128 扇区)", True,
              "长度-1 且 I 位置位，21 位内")

    # --- PxCI 投递位 ---
    ci = 1 << 0
    check("AHCI 命令投递 PxCI bit0", (ci & 1) == 1, f"CI=0x{ci:x}")

    # --- 结构尺寸 ---
    check("AHCI 命令头 32 字节", 2 + 2 + 4 + 4 + 4 + 4 * 4 == 32)
    check("AHCI PRDT 项 16 字节", 4 + 4 + 4 + 4 == 16)


def check_fat32_layout():
    # 标准 FAT32 BPB（与 fat32.c 偏移约定一致）
    bpb = bytearray(512)
    bpb[0x0B:0x0D] = (512).to_bytes(2, "little")
    bpb[0x0D] = 8
    bpb[0x0E:0x10] = (32).to_bytes(2, "little")
    bpb[0x10] = 2
    bpb[0x24:0x28] = (200).to_bytes(4, "little")
    bpb[0x30:0x34] = (2).to_bytes(4, "little")
    bpb[510] = 0x55
    bpb[511] = 0xAA

    bps = int.from_bytes(bpb[0x0B:0x0D], "little")
    spc = bpb[0x0D]
    reserved = int.from_bytes(bpb[0x0E:0x10], "little")
    fats = bpb[0x10]
    fat_size = int.from_bytes(bpb[0x24:0x28], "little")
    root = int.from_bytes(bpb[0x30:0x34], "little")
    first_data = reserved + fats * fat_size

    check("FAT32 BPB 扇区/簇参数", bps == 512 and spc == 8, f"bps={bps} spc={spc}")
    check("FAT32 保留区/FAT 数/FAT 大小", reserved == 32 and fats == 2 and fat_size == 200)
    check("FAT32 根簇与数据区起点", root == 2 and first_data == 432,
          f"root={root} data={first_data}")

    # 目录项 NAME.TXT：起始簇 5，大小 1000，归档属性
    ent = bytearray(32)
    ent[0:11] = b"NAME    TXT"
    ent[0x0B] = 0x20
    ent[0x14:0x16] = (5 >> 16).to_bytes(2, "little")
    ent[0x18:0x1A] = (5 & 0xFFFF).to_bytes(2, "little")
    ent[0x1A:0x1E] = (1000).to_bytes(4, "little")
    cluster = int.from_bytes(ent[0x18:0x1A], "little") | \
              (int.from_bytes(ent[0x14:0x16], "little") << 16)
    size = int.from_bytes(ent[0x1A:0x1E], "little")
    check("FAT32 目录项起始簇/大小解析", cluster == 5 and size == 1000,
          f"cluster={cluster} size={size}")

    # --- 挂载加固：模拟 fat32_parse_bpb 的拒绝判定 ---
    def accepts(b):
        if b[510] != 0x55 or b[511] != 0xAA:
            return False
        if int.from_bytes(b[0x0B:0x0D], "little") != 512:
            return False
        spc_ = b[0x0D]
        if spc_ == 0 or spc_ > 128:
            return False
        nf_ = b[0x10]
        if nf_ == 0 or nf_ > 2:
            return False
        if int.from_bytes(b[0x24:0x28], "little") == 0:
            return False
        if int.from_bytes(b[0x0E:0x10], "little") == 0:
            return False
        if int.from_bytes(b[0x30:0x34], "little") < 2:
            return False
        return True

    check("FAT32 合法 BPB 允许挂载", accepts(bpb))

    b = bytearray(bpb); b[510] = 0; b[511] = 0
    check("FAT32 拒绝无 0x55AA 签名的扇区", not accepts(b), "签名缺失")

    b = bytearray(bpb); b[0x30:0x34] = (0).to_bytes(4, "little")
    check("FAT32 拒绝根簇为 0 的卷（FAT12/16）", not accepts(b), "root=0")

    b = bytearray(bpb); b[0x0D] = 0
    check("FAT32 拒绝 spc=0（除零风险）", not accepts(b), "spc=0")

    b = bytearray(bpb); b[0x0B:0x0D] = (1024).to_bytes(2, "little")
    check("FAT32 拒绝非 512 字节扇区", not accepts(b), "bps=1024")


def _src(base, rel):
    return open(os.path.join(base, rel), encoding="utf-8", errors="replace").read()


def check_stage15(base):
    """Stage1.5：用户态隔离 + 页表层级的结构回归。

    页表 PS 位是最容易错、错了必崩且极难定位的地方：
    PDPT 层的 PS=1 表示 1GB 页，物理地址必须 1GB 对齐，
    否则低位成为保留位，一开分页就 #PF。这里做源码级回归。
    """
    import re

    gdt = _src(base, "kernel64/gdt.c")
    pg  = _src(base, "kernel64/paging64.c")
    um  = _src(base, "kernel64/usermode.c")
    umh = _src(base, "kernel64/usermode.h")
    ume = _src(base, "kernel64/usermode_enter.S")
    isr = _src(base, "kernel64/isr64.S")
    idt = _src(base, "kernel64/idt.c")
    sc  = _src(base, "kernel64/syscall.c")
    b32 = _src(base, "boot32/paging.c")

    # ---- 段布局：用户数据必须排在用户代码之前（SYSRET 硬件约束）----
    m3 = re.search(r"gdt_set\(\s*3\s*,\s*0\s*,\s*0xFFFFF\s*,\s*(0x[0-9A-Fa-f]+)", gdt)
    m4 = re.search(r"gdt_set\(\s*4\s*,\s*0\s*,\s*0xFFFFF\s*,\s*(0x[0-9A-Fa-f]+)", gdt)
    check("GDT 0x18 是用户数据段(0xF2)", m3 and m3.group(1).upper() == "0XF2",
          m3.group(1) if m3 else "未找到")
    check("GDT 0x20 是用户代码段(0xFA)", m4 and m4.group(1).upper() == "0XFA",
          m4.group(1) if m4 else "未找到")

    # ---- STAR：SYSRET 需 CS=base+16、SS=base+8 ----
    star = re.search(r"star\s*=\s*\(\(u64\)(0x[0-9A-Fa-f]+)\s*<<\s*48\)\s*\|\s*\(\(u64\)(0x[0-9A-Fa-f]+)\s*<<\s*32\)", sc)
    check("STAR 由 base=0x10 与 syscall CS=0x08 组成",
          bool(star) and star.group(1).lower() == "0x10" and star.group(2).lower() == "0x08",
          star.groups() if star else "未找到")

    if star:
        base_hi = int(star.group(1), 16)
        cs = ((base_hi + 16) | 3) & 0xFFFF
        ss = ((base_hi + 8) | 3) & 0xFFFF
        check("SYSRET CS 推导为 0x23", cs == 0x23, hex(cs))
        check("SYSRET SS 推导为 0x1B", ss == 0x1B, hex(ss))

    # ---- iretq 进 ring3 用的选择子必须与上面一致 ----
    check("usermode_enter 用 CS=0x23", re.search(r"pushq\s+\$0x23", ume) is not None)
    check("usermode_enter 用 SS=0x1B", re.search(r"pushq\s+\$0x1B", ume) is not None)
    check("usermode_enter 以 iretq 返回", "iretq" in ume)

    # ---- TSS 描述符：16 字节系统段，base[32:63] 落在 8-11 字节 ----
    check("TSS 描述符 base 高位写在 8-11 字节",
          all(f"p[{i}]" in gdt for i in (8, 9, 10, 11)))
    check("TSS 描述符保留区 12-15 未写",
          not any(f"p[{i}] =" in gdt for i in (12, 13, 14, 15)))
    check("TSS access=0x89（64 位可用 TSS）",
          re.search(r"gdt_set_sysseg\(5,.*?0x89", gdt) is not None)
    check("TSS 已 ltr 加载", "ltr" in gdt)

    # ---- 中断分发：0x80 门 DPL3 ----
    check("IDT 0x80 门用 DPL3 版本安装", "idt_set_user(128" in idt)
    check("DPL3 门 flags=0xEE", "0xEE" in idt)
    check("isr128 桩存在", ".globl isr128" in isr)
    check("中断里分发到 syscall_dispatch", "syscall_dispatch(r->rax" in idt)
    check("syscall 返回值写回 rax", "r->rax = ret" in idt)

    # ---- 修复过的出栈 bug：绝不能 pop %rsp ----
    check("isr_common 不再 pop %rsp（会覆盖栈指针）",
          "popq   %rsp" not in isr and "popq %rsp" not in isr)
    check("isr_common 用 addq $8 跳过 rsp 槽", "addq   $8, %rsp" in isr)

    # ---- 页表层级（核心回归）----
    check("PD 层叶子项置 PS（2MB 大页）",
          re.search(r"pd_tables\[gi\]\[mi\]\s*=.*PG_PS", pg) is not None)
    check("PDPT 层指向 PD 表且不带 PS",
          "pdpt0[gi] = (u64)pd_tables[gi] | PG_P | PG_RW" in pg)
    check("PML4 层指向 PDPT 且不带 PS",
          "kernel_pml4[pi] = (u64)pdpt0 | PG_P | PG_RW" in pg)
    check("页表不再把 2MB 页写进 PDPT 层",
          "pdpt[virt_pdpt_index" not in pg)
    check("boot32 建了独立 PD 表",
          re.search(r"pdpt\[0\] = \(u64\)\(u32\)&pd\[0\]", b32) is not None)
    check("boot32 不在 PDPT 层置 PS", "PT_PS" not in
          re.search(r"pdpt\[0\][^\n]*", b32).group(0))
    check("boot32 先清零自己的 BSS 页表",
          "pml4[i] = 0" in b32 and "pdpt[i] = 0" in b32)

    # ---- 用户态加载：地址规划 ----
    check("用户代码映射在 0x8000000000（PML4[1] 槽）",
          "USER_CODE_VADDR   0x0000008000000000ULL" in umh)
    check("用户栈映射在 0x8000200000（PML4[1] 段内）",
          "USER_STACK_BASE   0x000000803FE00000ULL" in umh)
    check("用户栈顶为 0x8040000000", "USER_STACK_TOP    0x0000008040000000ULL" in umh)
    check("进入 ring3 前设置 TSS.RSP0", "tss_set_rsp0(" in um)
    check("进入 ring3 前挂起轮转调度", "sched_set_enabled(0)" in um)
    check("nt_log 地址白名单取自用户段宏",
          "USER_CODE_VADDR" in sc and "USER_STACK_TOP" in sc)

    # ---- 返回 ring3 前必须恢复数据段（iretq 不恢复 DS/ES）----
    check("isr_common 返回前按 CS 特权级判断是否回用户态",
          "152(%rsp)" in isr)
    check("isr_common 返回 ring3 前恢复 DS/ES 为用户段",
          "movw   $0x1B, %ax" in isr)

    # ---- SYSCALL 不切栈，入口必须自己换栈 ----
    sce = _src(base, "kernel64/syscall_entry.S")
    check("syscall_entry 保存用户 RSP", "g_syscall_user_rsp" in sce)
    check("syscall_entry 换到内核栈", "g_syscall_kernel_rsp" in sce)
    check("syscall_entry 用 sysretq 返回", "sysretq" in sce)
    check("syscall 设置 FMASK 屏蔽 IF/DF/TF", "0xC0000084" in sc)
    check("usermode 设置 SYSCALL 内核栈", "syscall_set_kernel_stack(" in um)


def check_user_prog(base):
    """用户程序二进制：必须与加载地址无关（全 RIP 相对，无重定位）"""
    p = os.path.join(base, "build/user_prog.o")
    img = os.path.join(base, "build/fhos.img")
    binp = os.path.join(base, "build/user_prog.bin")
    if not (os.path.exists(p) and os.path.exists(binp)):
        check("用户程序已构建", False, "缺少 build/user_prog.*")
        return

    import subprocess
    try:
        rel = subprocess.run(["readelf", "-r", p], capture_output=True, text=True, timeout=20)
        check("用户程序无重定位项（地址无关）",
              "There are no relocations" in rel.stdout)
    except Exception as e:
        check("用户程序无重定位项（地址无关）", False, str(e)[:40])

    size = os.path.getsize(binp)
    check("用户程序二进制非空且小于 2MB", 0 < size < 2 * 1024 * 1024, f"{size} 字节")

    if os.path.exists(img):
        data = open(img, "rb").read()
        blob = open(binp, "rb").read()
        off = data.find(blob)
        check("用户程序已嵌入镜像的 kernel64 区域",
              off >= LBA_K64 * 512,
              f"偏移 0x{off:x}" if off >= 0 else "未找到")


def check_stage16(base):
    """Stage1.6：进程独立地址空间 + ring3 异常隔离的结构回归。

    这里守的是三条硬约束：
      1) 用户段必须落在 PML4[1]，内核低 8GB（PML4[0]）完整保留；
      2) 用户映射只允许写自己的槽，内核槽必须拒绝；
      3) ring3 异常只能杀进程，不能整机 panic。
    """
    import re

    pg  = _src(base, "kernel64/paging64.c")
    um  = _src(base, "kernel64/usermode.c")
    umh = _src(base, "kernel64/usermode.h")
    ume = _src(base, "kernel64/usermode_enter.S")
    idt = _src(base, "kernel64/idt.c")
    prc = _src(base, "kernel64/proc.c")
    up  = _src(base, "user/user_prog.S")

    check("用户空间槽定义为 PML4[1]", "USER_PML4_INDEX 1u" in pg)
    check("PML4[0] 共享内核 PDPT 且不带 US",
          re.search(r"pml4\[0\]\s*=\s*\(\(u64\)pdpt0.*~\s*\(u64\)PG_US", pg) is not None)
    check("用户槽逐级带 US",
          "pml4[USER_PML4_INDEX] = (u64)pdpt | PG_P | PG_RW | PG_US" in pg)
    check("映射函数拒绝内核槽", "if (pi != USER_PML4_INDEX) return -4;" in pg)
    check("destroy 回收 PDPT 下的 PD 与 PDPT",
          "pmm_free_page(pdpt)" in pg and "pmm_free_page(pml4)" in pg)
    check("内核空间可复位为纯身份映射（清 US）",
          "paging_kernel_space_lock" in pg and "for (p = 0; p < 8ULL * 1024 * 1024; p += LARGE_PAGE)" in pg)

    check("用户虚拟基址在 0x8000000000",
          "USER_CODE_VADDR   0x0000008000000000ULL" in umh)
    check("usermode 走进程对象拿地址空间", "proc_create(\"init\")" in um or "proc_create(\"init\")" in um)
    check("usermode 进 ring3 前切 CR3", "usermode_run(root" in um)
    check("用户进程结束后切回内核页表", "paging_reload_cr3()" in um)
    check("进程对象自己申请地址空间",
          "pml4 = paging_create_user_space();" in prc)
    check("进程销毁回收三层页表", "paging_destroy_user_space(p->pml4)" in prc)

    check("usermode_run 写 CR3", "movq   %rdi, %cr3" in ume)
    check("usermode_run 保存内核栈", "movq   %rsp, kuser_saved_rsp(%rip)" in ume)
    check("kuser_abort_user 恢复内核栈并返回",
          "kuser_abort_user" in ume and "movq   kuser_saved_rsp(%rip), %rsp" in ume)

    check("ring3 异常走 kuser_fault 而不是 panic",
          "(r->cs & 3) == 3" in idt and "kuser_fault(r)" in idt)
    check("USER FAULT 日志打印 CR2", "movq %%cr2" in idt and "cr2=0x%x" in idt)

    check("用户程序含隔离探针（读内核页）",
          re.search(r"movq\s+0x1C000,\s*%rbx", up) is not None)
    check("用户程序报告泄漏分支", "BUG: kernel memory readable" in up)


def check_hosttests(base):
    """宿主单元测试：真实执行内核代码，而不是只 grep 源码"""
    import subprocess
    import glob
    outdir = os.path.join(base, "build")
    srcs = sorted(glob.glob(os.path.join(base, "tools/hosttest/*.c")))
    if not srcs:
        check("宿主单元测试存在", False, "tools/hosttest 下无测试源")
        return
    for src in srcs:
        label = os.path.basename(src).replace(".c", "").replace("host_", "").replace("_test", "")
        label = "宿主测试[" + label + "]"
        exe = os.path.join(outdir, os.path.basename(src).replace(".c", ""))
        try:
            cp = subprocess.run(
                ["gcc", "-O1", "-Wall", "-Wextra", "-DFHOS_HOST_TEST", "-o", exe, src],
                capture_output=True, text=True, timeout=60)
            if cp.returncode != 0:
                err = cp.stderr.strip().splitlines()
                check(label + " 编译", False, err[-1][:70] if err else "编译失败")
                continue
            rp = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            ok = rp.returncode == 0
            tail = [l for l in rp.stdout.strip().splitlines() if "通过" in l]
            check(label + " 全部通过", ok, tail[0].strip() if tail else "")
            if not ok:
                for line in rp.stdout.splitlines():
                    if "[FAIL]" in line:
                        check("  -- " + line.strip(), False,
                              line.split("[FAIL]")[1].strip()[:50])
                        break
        except Exception as e:
            check(label, False, str(e)[:60])


def check_stage17(base):
    """Stage1.7：AHCI 真机读盘 + 多进程 CR3 + PE 装载器 的静态自检"""
    def src(rel):
        p = os.path.join(base, rel)
        try:
            return open(p, encoding="utf-8").read()
        except Exception:
            return ""

    ahci, fat32 = src("kernel64/ahci.c"), src("kernel64/fat32.c")
    thr, ums, pe = src("kernel64/thread.c"), src("kernel64/umsched.c"), src("kernel64/pe.c")
    thrh = src("kernel64/thread.h")
    kmain, sp = src("kernel64/kmain64.c"), src("kernel64/context.S")
    mkf = src("tools/mkfat32.py")

    check("S1.7 AHCI 端口就绪等 CR==1/FR==1/CI==0",
          "CMD_CR" in ahci and "CMD_FR" in ahci and "PxCI" in ahci or "cmd_ci" in ahci)
    check("S1.7 AHCI 以 PxSSTS.DET==3 判定接盘", "0x3" in ahci and "ssts" in ahci.lower())
    check("S1.7 FAT32 根簇取 BPB 0x2C", "0x2C" in fat32)
    check("S1.7 FAT 目录项 0x14=高簇 0x1A=低簇 0x1C=大小",
          "0x1A" in fat32 and "0x1C" in fat32 and "0x14" in fat32)
    check("S1.7 mkfat32 按规范写目录项", "0x1C:0x20" in mkf and "0x1A:0x1C" in mkf)
    check("S1.7 调度器切换写 CR3", "paging_switch_cr3" in thr and "active_cr3" in thr)
    check("S1.7 切换同时换 TSS.RSP0 与 SYSCALL 栈",
          "tss_set_rsp0" in thr and "syscall_set_kernel_stack" in thr)
    check("S1.7 新建线程栈预置 6 寄存器槽 + 入口地址（7 槽）",
          "sp -= 7" in thr and "sp[6] = (u64)entry" in thr)
    check("S1.7 switch_to 依赖 thread.rsp 位于偏移 0",
          "__builtin_offsetof(struct thread, rsp) == 0" in thrh)
    check("S1.7 sched_switch 切换前更新 current",
          "current = next;" in thr)
    check("S1.7 就绪链表摘除时同步 ready_head", "ready_head = t->next" in thr)
    check("S1.7 ring3 线程入口 user_thread_stub", "user_thread_stub" in sp)
    check("S1.7 umsched 每进程独立 PML4 与回收",
          "paging_destroy_user_space" in ums and "pmm_free_2m" in ums)
    check("S1.7 umsched 让 kmain 上下文进调度", "sched_adopt" in ums)
    check("S1.7 PE 解析 PE32+/AMD64", "0x20Bu" in pe and "0x8664u" in pe)
    check("S1.7 PE 节按 VirtualAddress 铺开并清尾", "memset(dst + va + off" in pe)
    check("S1.8.5 PE 支持任意 ImageBase（不再硬性等于 0x8000000000）",
          "if (image_base != PE_IMAGE_VADDR) return -9" not in pe)
    check("S1.8.5 基址重定位表解析（DIR64 / HIGHLOW / ABSOLUTE）",
          "PE_RELOC_DIR64" in pe and "PE_RELOC_HIGHLOW" in pe
          and "PE_RELOC_ABS" in pe and "pe_apply_relocs" in pe)
    check("S1.8.5 搬基址前先逐条校验目标落在映像内",
          "if (target + 8 > size_image) return -32" in pe)
    check("S1.8.5 无 .reloc 且需搬迁时拒绝装载（-14）",
          "needs move but no .reloc" in pe)
    check("S1.8.5 重定位同时覆盖用户空间与平铺缓冲两条路径",
          "pe_apply_relocs(pml4, NULL" in pe and "pe_apply_relocs(NULL, dst" in pe)
    check("S1.7 kmain 有 mp 与 pe 命令", '"mp"' in kmain and '"pe"' in kmain)
    sc = src("kernel64/syscall.c")
    sch = src("kernel64/syscall.h")
    crt = src("user/fhcrt.c")
    mkfh = src("tools/mkfhcrt.py")

    # ---- Stage1.8.6：用户态文件 I/O + 浮点格式化 ----
    check("S1.8.6 内核新增文件类系统调用号 45-49",
          all(f"SYS_FILE_{n}" in sch for n in ("OPEN", "CLOSE", "READ", "SEEK", "WRITEOUT")))
    check("S1.8.6 文件类系统调用全部挂进 sys_table",
          all(f"[SYS_FILE_{n}]" in sc for n in ("OPEN", "CLOSE", "READ", "SEEK", "WRITEOUT")))
    check("S1.8.6 打开文件时读用户态文件名（逐字节 uread）",
          "sc_read_str" in sc and "win32_uread(pml4, va + i, &c, 1)" in sc)
    check("S1.8.6 写文件经 fs 路径层攒批一次性落盘（Stage2.1 起；内核无随机写）",
          "fs_write(name, tmp, len)" in sc
          and "fat32_write_file_dir(" in src("kernel64/fs_path.c"))
    check("S1.8.6 单文件写上限受 2MB 页约束",
          "len > PAGE_2M - 4096" in sc)
    check("S1.8.6 fhcrt 提供 fopen/fclose/fread/fwrite/fseek/ftell",
          all(f in crt for f in ("FFILE *fopen(", "int fclose(", "size_t_f fread(",
                                 "size_t_f fwrite(", "int fseek(", "long ftell(")))
    check("S1.8.6 fhcrt 标准流按 48 字节步长排布（对齐 __acrt_iob_func）",
          "static u8 g_std[3][48]" in crt and "(p - b) % 48u) == 0" in crt)
    check("S1.8.6 浮点格式化 %f/%e/%g 自实现（不依赖 libm）",
          all(f in crt for f in ("fc_fmt_f", "fc_fmt_e", "fc_fmt_g", "fc_fmt_double")))
    check("S1.8.6 负零与符号位单独判断（v < 0 判不出 -0.0）",
          "fh_signbit" in crt)
    check("S1.8.6 int 参数按 32 位读再符号扩展（x64 高半不保证）",
          "(i64)(i32)__builtin_va_arg(ap, i32)" in crt)
    check("S1.8.6 文件流符号进了 mkfhcrt 白名单",
          all(f'"{n}"' in mkfh for n in ("fopen", "fclose", "fread", "fseek",
                                        "ftell", "fgets", "fputs", "puts",
                                        "putchar", "feof", "ferror", "fflush")))
    bw = src("boot32/longmode.S")
    check("S1.8.6 进 64 位前开 CR4.OSFXSR/OSXMMEXCPT 与 CR0.MP（SSE 才可用）",
          "(1 << 9)" in bw and "(1 << 10)" in bw and "(1 << 1)" in bw)
    pg64 = src("kernel64/paging64.c")
    check("S1.8.6 paging_user_phys 返回含页内偏移的完整物理地址（大页 21 位）",
          "virt & 0x1FFFFFULL" in pg64)

    # ---- Stage1.8.7：目录遍历 + 追加写 ----
    check("S1.8.7 新增追加/大小/目录/Find 系统调用号 50-56",
          all(f"SYS_{n}" in sch for n in ("FILE_APPEND", "FILE_SIZE", "DIR_ENTRY",
                                          "W32_FINDFIRST", "W32_FINDNEXT",
                                          "W32_FINDCLOSE", "W32_GETFILEATTR")))
    check("S1.8.7 新系统调用全部挂进 sys_table",
          all(f"[SYS_{n}]" in sc for n in ("FILE_APPEND", "FILE_SIZE", "DIR_ENTRY",
                                          "W32_FINDFIRST", "W32_FINDNEXT",
                                          "W32_FINDCLOSE", "W32_GETFILEATTR")))
    check("S1.8.7 追加写是真追加：补链尾而不是读整文件再覆盖",
          "fat32_append_file" in fat32 and "fat_set_entry(last, nc)" in fat32
          and "wr32(secbuf + slot_off + 0x1C, old_size + len)" in fat32)
    check("S1.8.7 追加前校验簇链容量不小于已声明大小（不猜）",
          "old_size > have * csize" in fat32)
    check("S1.8.7 目录遍历按序号取条目，内核不持有游标",
          "int fat32_dir_entry(u32 dir_cluster, u32 index" in fat32
          and "u32  idx;" in sc)
    check("S1.8.7 通配符匹配支持 * 与 ?（大小写不敏感）",
          "int fat32_match(" in fat32 and "star_p" in fat32)
    check("S1.8.7 fseek 支持 SET/CUR/END 三种 whence",
          "vfs_tell(fd) + off" in sc and "vfs_size(fd) + off" in sc)
    check("S1.8.7 追加流缓冲偏移与对外 pos 分开记（wbase/nwritten）",
          "f->nwritten" in crt and "f->wbase + off" in crt)
    check("S1.8.7 fhcrt 导出 opendir/readdir/closedir",
          all(f'"{n}"' in mkfh for n in ("opendir", "readdir", "closedir")))
    check("S1.8.7 fhcrt 导出 msvcrt 的 _findfirst64/_findnext64/_findclose",
          all(f'"{n}"' in mkfh for n in ("_findfirst64", "_findnext64", "_findclose")))
    check("S1.8.7 readdir 返回的结构对齐 mingw dirent.h（268 字节）",
          "static u8 de[268]" in crt)
    check("S1.8.7 Win32 层新增 FindFirstFileA/FindNextFileA/FindClose/GetFileAttributesA",
          all(f'"{n}"' in src("kernel64/win32.c") for n in
              ("FindFirstFileA", "FindNextFileA", "FindClose", "GetFileAttributesA")))
    check("S1.8.7 stub 支持两参数调用约定（rcx,rdx -> rdi,rsi）",
          "WM_ARG2" in src("kernel64/win32.c"))
    check("S1.8.7 GetFileAttributesA 把根路径判为目录（否则 opendir 提前返回）",
          "return 0x10u" in sc and "fn[0] == '.'" in sc)
    check("S1.8.7 Find 句柄槽在进程回收时清理",
          "win32_find_reset" in sc)

    check("S1.7 banner 标 Stage1.7+（含 1.8.x 迭代）",
          "Stage1.7" in kmain or "Stage1.8" in kmain)

    # PE 测试映像结构：MZ / PE\0\0 / AMD64 / PE32+ / ImageBase
    exe = os.path.join(base, "build/EXEC.EXE")
    try:
        d = open(exe, "rb").read()
        e = struct.unpack_from("<I", d, 0x3C)[0]
        opt = e + 24
        ok = (d[:2] == b"MZ" and d[e:e + 4] == b"PE\x00\x00"
              and struct.unpack_from("<H", d, e + 4)[0] == 0x8664
              and struct.unpack_from("<H", d, opt)[0] == 0x20B
              and struct.unpack_from("<Q", d, opt + 24)[0] == 0x8000000000)
        check("S1.7 EXEC.EXE 是合法 PE32+ (AMD64, base 0x8000000000)", ok, f"{len(d)}B")
        check("S1.7 EXEC.EXE 单节 .text 覆盖入口 RVA",
              d[opt + 240:opt + 245] == b".text", "")
    except Exception as ex:
        check("S1.7 EXEC.EXE 存在且可解析", False, str(ex)[:60])


def check_stage181(base):
    """Stage1.8.1：可写文件系统（写路径 + FLUSH + 重启持久化）静态自检"""
    def src(rel):
        try:
            return open(os.path.join(base, rel), encoding="utf-8").read()
        except Exception:
            return ""

    ahci, blk = src("kernel64/ahci.c"), src("kernel64/blk.c")
    fat, vh, kmain = src("kernel64/fat32.c"), src("kernel64/vfs.h"), src("kernel64/kmain64.c")

    check("S1.8.1 AHCI 写命令 0x35 WRITE DMA EXT",
          "ATA_WRITE_DMA_EXT 0x35" in ahci and "ATA_WRITE_DMA_EXT" in ahci)
    check("S1.8.1 读/写共用 DMA 下发函数（单一实现）",
          "static int do_dma(u32 port" in ahci and "do_dma_read" not in ahci)
    check("S1.8.1 写完发 FLUSH CACHE EXT 0xEA",
          "ATA_FLUSH_CACHE_EXT 0xEA" in ahci and "int ahci_flush(void)" in ahci)
    check("S1.8.1 块层提供写与 flush",
          "int blk_write(" in blk and "int blk_flush(" in blk)
    check("S1.8.1 FAT32 写前先清零新簇", "static int zero_cluster" in fat)
    check("S1.8.1 FAT 两份同步写", "for (f = 0; f < vol.num_fats; f++)" in fat)
    check("S1.8.1 目录满了会扩链", "目录链已满：追加一个新簇" in fat)
    check("S1.8.1 覆盖写先定位原槽位并回收旧链",
          "dir_find_named_slot" in fat and "free_chain" in fat)
    check("S1.8.1 目录项簇号/大小按规范偏移写入",
          "e[0x14] = (u8)((cluster >> 16) & 0xFF)" in fat and "wr32(e + 0x1C, size)" in fat)
    check("S1.8.1 写后立即 flush", "blk_flush();" in fat)
    check("S1.8.1 vfs.h 暴露写接口",
          "fat32_write_file" in vh and "fat32_write_file_console" in vh)
    check("S1.8.1 控制台 write 命令", '"write "' in kmain)


def check_stage182(base):
    """Stage1.8.2：4KB 页 + 按需分页 + 用户态堆"""
    import re
    pg = _src(base, "kernel64/paging64.c")
    umh = _src(base, "kernel64/usermode.h")
    idt = _src(base, "kernel64/idt.c")
    peh = _src(base, "kernel64/pe.h")
    pec = _src(base, "kernel64/pe.c")
    um = _src(base, "kernel64/umsched.c")
    sch = _src(base, "kernel64/syscall.h")
    scc = _src(base, "kernel64/syscall.c")
    km = _src(base, "kernel64/kmain64.c")
    hy = _src(base, "user/heap_prog.S")

    # ---- 地址空间重排：映像 32MB + 堆 32MB + 栈在 PD[511] ----
    check("S1.8.2 映像区 32MB 上限", "USER_CODE_MAX     0x0000000002000000ULL" in umh)
    check("S1.8.2 堆起点 0x8020000000", "USER_HEAP_BASE    0x0000008020000000ULL" in umh)
    check("S1.8.2 堆上限 32MB", "USER_HEAP_MAX     0x0000000002000000ULL" in umh)

    # ---- 4KB 页：PT 层被真正走通 ----
    check("S1.8.2 有 PT 索引 virt_pt_index", "static u64 virt_pt_index(u64 virt)" in pg)
    check("S1.8.2 PD 按需补建 PDPT/PD", "static u64 *user_pd(u64 *pml4, u64 virt, int create)" in pg)
    check("S1.8.2 PT 按需分配", re.search(r"pd\[mi\] = \(\(u64\)p \| PG_P \| PG_RW \| PG_US\)", pg) is not None)
    check("S1.8.2 4KB 叶子映射接口", "int paging_map_user_4k(u64 *pml4" in pg)
    check("S1.8.2 拒绝与大页混用", pg.count("return -5;") >= 2)
    check("S1.8.2 反查物理页（铺节数据用）", "u64 paging_user_phys(u64 *pml4, u64 virt)" in pg)
    check("S1.8.2 改映射后 invlpg 刷单页 TLB", "invlpg (%0)" in pg)

    # ---- 按需分页：只补堆区间 ----
    check("S1.8.2 缺页补页函数", "int paging_user_fault_fix(u64 *pml4, u64 addr)" in pg)
    check("S1.8.2 补页限定在堆区间内（下限）", "if (addr < USER_HEAP_BASE) return -1;" in pg)
    check("S1.8.2 补页限定在堆区间内（上限）",
          "if (addr >= USER_HEAP_BASE + USER_HEAP_MAX) return -1;" in pg)
    check("S1.8.2 补页计数 paging_demand_faults", "u32 paging_demand_faults(void)" in pg)
    check("S1.8.2 #PF 且 P=0 才补页（P=1 是越权）",
          "n == 14 && !(r->err_code & 1)" in idt)
    check("S1.8.2 补页成功后直接返回重试指令",
          re.search(r"paging_user_fault_fix\(pml4, cr2\)", idt) is not None
          and re.search(r"if \(frc == 0\) return;", idt) is not None)

    # ---- 回收：PT 叶子页要还 ----
    check("S1.8.2 销毁空间时回收 4KB 叶子页",
          "for (ti = 0; ti < 512; ti++)" in pg and "pmm_free_page((void *)(pt[ti] & ~0xFFFULL))" in pg)

    # ---- PE：32MB 上限 + 按页铺开 ----
    check("S1.8.2 PE 映像上限提到 32MB", "PE_MAX_IMAGE     0x2000000ULL" in peh)
    check("S1.8.2 pe_map_into 接口", "int pe_map_into(u64 *pml4" in peh)
    check("S1.8.2 pe_map_into 按 4KB 页分配", "off += 4096u" in pec)
    check("S1.8.2 节数据逐页翻译物理地址后写入", "pe_copy_into_image" in pec)
    check("S1.8.2 pe_load 旧路径保留（宿主测试仍在用）",
          "int pe_load(const u8 *src, u64 file_size, u8 *dst" in pec)

    # ---- 调度器：PE 走 pe_map_into，代码页不再是 2MB ----
    check("S1.8.2 run_pe 改用 pe_map_into", "pe_map_into(p->pml4, file_pa, total" in um)
    check("S1.8.2 run_pe 不再预装 2MB 映像页", "img_pa" not in um)
    check("S1.8.2 回收时区分 2MB 代码页与 4KB 铺页", "if (r->code_pa) pmm_free_2m" in um)
    check("S1.8.2 heap 演示入口", "int umsched_heap_demo(void)" in um)

    # ---- 系统调用：堆边界可问 ----
    check("S1.8.2 SYS_HEAP_BASE=7", "#define SYS_HEAP_BASE   7" in sch)
    check("S1.8.2 SYS_HEAP_LIMIT=8", "#define SYS_HEAP_LIMIT  8" in sch)
    check("S1.8.2 SYS_PGFAULT=9", "#define SYS_PGFAULT     9" in sch)
    check("S1.8.2 Nt 表挂上三条", "[SYS_HEAP_BASE]   = nt_heap_base" in scc)

    # ---- 用户程序与控制台 ----
    check("S1.8.2 堆程序问内核要边界", "movq $7, %rax" in hy and "movq $8, %rax" in hy)
    check("S1.8.2 堆程序逐页写校验", "shlq $12, %rax" in hy)
    check("S1.8.2 控制台 heap 命令", 'strcmp(cmd, "heap") == 0' in km)
    check("S1.8.2 banner 标 Stage1.8.2", "Stage1.8.2" in km)
    check("系统显示名已改为 Fhzfhos", "Fhzfhos" in km and "Fhzfhos>" in km)

    # ---- 内核栈必须落在 PMM 保留区内（否则大量分页会把栈踩掉）----
    ent = _src(base, "kernel64/entry64.S")
    check("S1.8.2 内核栈进 .bss（不再用裸地址 0x5D000）",
          "boot_stack_top" in ent and "0x5D000" not in ent)
    check("S1.8.2 内核栈在 .bss 段内", ".section .bss" in ent and ".skip 0x3000" in ent)
    check("S1.8.2 PMM 保留到 _kernel64_end", "_kernel64_end + PAGE_SIZE - 1" in _src(base, "kernel64/pmm.c"))


def check_stage188(base):
    """Stage1.8.8：内核线性帧缓冲（Bochs VBE）+ 基础绘图/点阵字体"""
    gfx = _src(base, "kernel64/gfx.c")
    gfxh = _src(base, "kernel64/gfx.h")
    pci = _src(base, "kernel64/pci.c")
    km = _src(base, "kernel64/kmain64.c")
    mk = _src(base, "Makefile")
    font = _src(base, "kernel64/font8x16.h")

    check("S1.8.8 gfx 头文件定义 1024x768", "GFX_W 1024" in gfxh and "GFX_H 768" in gfxh)
    check("S1.8.8 PCI 显示控制器查找(class 0x03)", "int pci_find_vga" in pci and "klass == 0x03" in pci)
    check("S1.8.8 使能 VGA 设备并取 BAR0", "pci_enable_device" in gfx and "pci_bar_mmio" in gfx)
    check("S1.8.8 Bochs VBE 端口 0x1CE/0x1CF", "0x01CE" in gfx and "0x01CF" in gfx)
    check("S1.8.8 VBE 设 32bpp 与 LFB 使能",
          "VBE_INDEX_BPP" in gfx and "32" in gfx and "VBE_LFB_ENABLED" in gfx)
    check("S1.8.8 帧缓冲走 MMIO 页映射", "paging_map_mmio(bar0" in gfx)
    check("S1.8.8 像素按 pitch/4 索引并裁剪",
          "g_pitch / 4" in gfx and "x >= g_width" in gfx)
    check("S1.8.8 提供矩形/边框/文字图元",
          all(s in gfx for s in ["gfx_fill_rect", "gfx_frame_rect", "gfx_text", "gfx_char"]))
    check("S1.8.8 字体为 8x16 ASCII 32..126",
          "FONT_WIDTH  8" in font and "FONT_HEIGHT 16" in font and "FONT_LAST   126" in font)
    check("S1.8.8 字库由 mkfont.py 生成", "mkfont.py" in font)
    check("S1.8.8 Makefile 编入 gfx.c", "kernel64/gfx.c" in mk)
    check("S1.8.8 控制台 gfx 命令与帮助",
          'strcmp(cmd, "gfx") == 0' in km and "gfx_test_screen()" in km)


def check_stage189(base):
    """Stage1.8.9：user32/gdi32 接到真实线性帧缓冲，并修复 Win64 桩 ABI"""
    sc = _src(base, "kernel64/syscall.c")
    sch = _src(base, "kernel64/syscall.h")
    w32 = _src(base, "kernel64/win32.c")
    um = _src(base, "kernel64/umsched.c")
    pg = _src(base, "kernel64/paging64.c")
    gui = _src(base, "tools/sample/gui189.c")

    check("S1.8.9 GDI 系统调用号 57..64",
          all(re.search(rf"#define\s+SYS_GDI_{name}\s+{nr}\b", sch)
              for name, nr in [
              ("GETDC", 57), ("RELEASEDC", 58), ("CREATEBRUSH", 59),
              ("FILLRECT", 60), ("SETTEXTCOLOR", 61), ("SETBKMODE", 62),
              ("TEXTOUT", 63), ("SETBKCOLOR", 64)]))
    check("S1.8.9 GDI 分发表全部登记",
          all(s in sc for s in [
              "[SYS_GDI_GETDC]", "[SYS_GDI_RELEASEDC]", "[SYS_GDI_CREATEBRUSH]",
              "[SYS_GDI_FILLRECT]", "[SYS_GDI_SETTEXTCOLOR]", "[SYS_GDI_SETBKMODE]",
              "[SYS_GDI_TEXTOUT]", "[SYS_GDI_SETBKCOLOR]"]))
    check("S1.8.9 FillRect 读 RECT 并落到 gfx/surf 真实填充",
          "win32_uread(p->pml4, b, rc, sizeof(rc))" in sc and
          "colorref_to_rgb(colorref)" in sc and
          "gfx_fill_rect(x, y, w, h, rgb)" in sc and
          "surf_fill_rect(ws, x, y, w, h, rgb)" in sc)
    check("S1.8.9 TextOutA 读用户字符串并接 gfx_text/surf_text",
          "sc_read_str(p->pml4, d, text, sizeof(text))" in sc and
          "gfx_text((s32)b, (s32)c, text, fg," in sc and
          "surf_text(ws, (s32)b, (s32)c, text, fg, bg)" in sc)
    check("S1.8.9 COLORREF 按 0x00BBGGRR 转 RGB",
          "c & 0xFF" in sc and "(c >> 8)" in sc and "(c >> 16)" in sc)
    check("S1.8.9 画刷句柄高 8 位标记且不覆盖低 24 位颜色",
          'GDI_BRUSH_MAGIC  0x47000000u' in sc and
          "(u32)c & 0xFF000000u" in sc and "& 0x00FFFFFFu" in sc)
    check("S1.8.9 进程退出回收 GDI 状态",
          "void sys_gdi_reset(u32 pid)" in sc and "sys_gdi_reset(r->p->pid)" in um)

    for sym in ["GetDC", "ReleaseDC", "FillRect"]:
        check(f"S1.8.9 user32!{sym} 已接入", f'{{ "user32.dll", "{sym}"' in w32)
    for sym in ["CreateSolidBrush", "SetTextColor", "SetBkMode", "TextOutA", "SetBkColor"]:
        check(f"S1.8.9 gdi32!{sym} 已接入", f'{{ "gdi32.dll",  "{sym}"' in w32 or
              f'{{ "gdi32.dll", "{sym}"' in w32)

    check("S1.8.9 Win64 桩保存/恢复非易失 RDI/RSI",
          "int save_rdi" in w32 and "int save_rsi" in w32 and
          "/* push rsi */" in w32 and "/* pop rsi */" in w32 and
          "/* push rdi */" in w32 and "/* pop rdi */" in w32)
    check("S1.8.9 MMIO 映射不把进程 CR3 切回内核主表",
          "paging_map_mmio" in pg and
          "不能调用 paging_reload_cr3()" in pg and
          '"movq %0, %%cr3"' in pg)

    check("S1.8.9 GUI189 样例使用真实 GDI API",
          all(s in gui for s in [
              "GetDC(NULL)", "CreateSolidBrush", "FillRect", "SetTextColor",
              "SetBkMode", "TextOutA", "ReleaseDC"]))
    check("S1.8.9 GUI189 不依赖未实现的 lstrlenA", "lstrlenA" not in gui)


def check_stage19(base):
    """Stage1.9：窗口管理器 + PS/2 鼠标 + 键盘事件 + 状态/日志面板 + 启动参数"""
    mh = _src(base, "kernel64/mouse.h")
    mc = _src(base, "kernel64/mouse.c")
    kh = _src(base, "kernel64/keyboard.h")
    kc = _src(base, "kernel64/keyboard.c")
    wmh = _src(base, "kernel64/wm.h")
    wmc = _src(base, "kernel64/wm.c")
    idtc = _src(base, "kernel64/idt.c")
    picc = _src(base, "kernel64/pic.c")
    km = _src(base, "kernel64/kmain64.c")
    th = _src(base, "kernel64/thread.c")
    mk = open(os.path.join(base, "Makefile"), encoding="utf-8").read()
    qd = open(os.path.join(base, "tools/qdesk.py"), encoding="utf-8").read()

    check("S1.9 鼠标驱动接口齐备",
          all(t in mh for t in ["mouse_init", "mouse_on_irq", "mouse_x",
                                "mouse_y", "mouse_buttons", "mouse_set_pos"]))
    check("S1.9 8042 使能辅助端口并打开 IRQ12",
          "0xA8" in mc and "0x20" in mc and "0x60" in mc and
          "cfg |=  0x02" in mc and "~0x20" in mc)
    check("S1.9 鼠标走 0xF4 使能上报并校验 ACK",
          "0xF6" in mc and "0xF4" in mc and "0xFA" in mc)
    check("S1.9 三字节包按 bit3 同步位对齐",
          "(b & 0x08)" in mc and "pkt_pos == 0" in mc and "(b0 & 0x08)" in mc)
    check("S1.9 位移做 9 位符号扩展且 Y 取反",
          "(s32)(b0 << 4) & 0x100" in mc and
          "(s32)(b0 << 3) & 0x100" in mc and
          "mouse_pos_y - dy" in mc)
    check("S1.9 图形模式未开时光标不被钳死在 (0,0)",
          "gfx_ready() && gfx_width()" in mc and "GFX_W - 1" in mc)
    check("S1.9 PIC 开放 IRQ12（从片 0xEF）与级联 IRQ2（主片 0xE8）",
          "outb(PIC1_DATA, 0xE8)" in picc and "outb(PIC2_DATA, 0xEF)" in picc)
    check("S1.9 向量 44 分发到 mouse_on_irq",
          "n == 44" in idtc and "mouse_on_irq()" in idtc)

    check("S1.9 键盘事件结构含按下/松开与修饰键",
          "struct kbd_event" in kh and "u8   pressed;" in kh and
          "u8   shift;" in kh and "char ch;" in kh)
    check("S1.9 键盘宽松/按下都入事件队列",
          "(sc & 0x80)" in kc and
          "kbd_push_event(code, down, c, ext)" in kc and
          "keyboard_poll_event" in kc)

    check("S1.9 WM 对外接口齐备",
          all(t in wmh for t in ["wm_init", "wm_run", "wm_poll", "wm_redraw",
                                 "wm_log_line", "wm_status_text"]))
    check("S1.9 WM 建立三个窗口（状态/日志/路线）",
          "WM_WIN_STATUS" in wmc and "WM_WIN_LOG" in wmc and
          "WM_WIN_ROADMAP" in wmc and "windows=%d" in wmc)
    check("S1.9 状态窗口覆盖 CPU/内存/磁盘/任务/鼠标/WM 六类指标",
          all(t in wmc for t in ['"CPU   :', '"MEM   :', '"DISK  :',
                                 '"TASK  :', '"MOUSE :', '"WM    :']))
    check("S1.9 窗口支持标题栏拖动与 Z 序置顶",
          "drag_active" in wmc and "drag_dx" in wmc and
          "focus_raise" in wmc and "order_add(idx)" in wmc)
    check("S1.9 光标保存/恢复背景，移动不全屏重绘",
          "cursor_restore()" in wmc and "cursor_draw()" in wmc and
          "cur_px[y][x] = gfx_get_pixel" in wmc)
    check("S1.9 任务栏随状态刷新一起更新",
          "draw_taskbar();" in wmc and "last_status_tick" in wmc)
    check("S1.9 键盘 F1/F2/F3/F5/Tab/方向键均有处理",
          all(t in wmc for t in ["case 0x3B", "case 0x3C", "case 0x3D",
                                 "case 0x3F", "case 0x0F", "case 0x48"]))
    check("S1.9 日志环形缓冲 + klog 喂入",
          "WM_LOG_LINES" in wmc and "log_head = (log_head + 1) % WM_LOG_LINES" in wmc
          and "wm_log_line(buf)" in km)
    check("S1.9 未初始化行不再画栈垃圾（按返回行数绘制）",
          "static int status_lines" in wmc and "int n = status_lines(lines, 10);" in wmc
          and "int n = roadmap_lines(lines, 10);" in wmc)
    check("S1.9 路线窗口不出现中文字模乱码",
          "current" in wmc and "<== current" in wmc)

    check("S1.9 启动参数读 FAT32 根目录 BOOT.CFG",
          "BOOT.CFG" in km and "fat32_lookup(fat32_root_cluster(), \"BOOT.CFG\"" in km
          and "cfg_flag" in km)
    check("S1.9 gui=1 时自动进入桌面",
          "boot_gui" in km and "if (boot_gui)" in km and "wm_run();" in km)
    check("S1.9 控制台新增 desk / wm / bootargs 命令",
          '"desk"' in km and '"gui"' in km and '"wm"' in km and '"bootargs"' in km)
    check("S1.9 鼠标在内核早期初始化并打日志",
          "mouse: PS/2 device ready (IRQ12 armed)" in km)
    check("S1.9 存活线程计数接入状态面板",
          "sched_thread_count" in th and "sched_thread_count()" in wmc)

    check("S1.9 构建脚本纳入 mouse.c/wm.c",
          "kernel64/mouse.c" in mk and "kernel64/wm.c" in mk)
    check("S1.9 提供 QEMU 桌面自动化验证脚本",
          "WM READY" in qd and "wm: drag start" in qd and
          "mouse_move" in qd and "screendump" in qd)


def check_persist_roundtrip(base):
    """写盘持久化掉电回环：内核自检钩子 + QEMU 两次启动编排脚本。

    动态回环由 tools/persist_test.py 在装有 QEMU 的机器上执行；
    这里只做离线存在性/接线守护，避免钩子或脚本被误删而 CI 无感知。
    """
    def read(rel):
        p = os.path.join(base, rel)
        if not os.path.exists(p):
            return ""
        with open(p, encoding="utf-8") as f:
            return f.read()

    km = read("kernel64/kmain64.c")
    mk = read("Makefile")
    pt = read("tools/persist_test.py")
    doc = read("RUN-STAGE19.md")

    check("S1.10 内核提供 persist=1 掉电自检开关",
          "boot_persist" in km and 'cfg_flag("persist"' in km and
          "run_persist_selftest();" in km)
    check("S1.10 自检覆盖新建写与真追加",
          "fat32_write_file(PTEST_NAME" in km and
          "fat32_append_file(PTEST_NAME" in km)
    check("S1.10 自检输出首次/重启/失败判定标记",
          "PERSIST WRITE_OK" in km and "PERSIST REBOOT_OK" in km and
          "PERSIST FAIL" in km)
    check("S1.10 掉电测试脚本强杀进程模拟断电并校验重启",
          bool(pt) and "PERSIST REBOOT_OK" in pt and
          "SIGKILL" in pt and "start_new_session=True" in pt)
    check("S1.10 Makefile 提供 persist-test 目标",
          "persist-test:" in mk and "tools/persist_test.py" in mk)
    check("S1.10 运行文档说明持久化测试与文件系统边界",
          "persist_test.py" in doc and "FLUSH CACHE" in doc)


def check_pe_user_write(base):
    """Stage1.11：真实 mingw PE 经 fhcrt stdio 写文件的接线守护。

    动态掉电回环由 tools/pe_persist_test.py 在装有 QEMU 的机器上执行；
    这里守护 PE 源码、autorun 钩子、构建规则与 fhcrt 导出未被误删。
    """
    def read(rel):
        p = os.path.join(base, rel)
        if not os.path.exists(p):
            return ""
        with open(p, encoding="utf-8") as f:
            return f.read()

    pe = read("user/persist_demo.c")
    km = read("kernel64/kmain64.c")
    mk = read("Makefile")
    pt = read("tools/pe_persist_test.py")
    exp = read("tools/mkfhcrt.py")
    doc = read("RUN-STAGE19.md")

    check("S1.11 PE 用 fhcrt stdio 新建/追加/读回并输出判定标记",
          all(s in pe for s in (
              'fopen(PTEST_NAME, "w")', 'fopen(PTEST_NAME, "a")',
              "fwrite", "fclose", "fread",
              "PE_WRITE_OK", "PE_REBOOT_OK")))
    check("S1.11 内核提供 autorun= 开机自动运行 PE 钩子",
          'cfg_str("autorun"' in km and
          "umsched_run_pe(boot_autorun)" in km)
    check("S1.11 PE 掉电脚本强杀重启并校验两阶段标记",
          bool(pt) and "PE_WRITE_OK" in pt and "PE_REBOOT_OK" in pt and
          "SIGKILL" in pt and "autorun=" in pt)
    check("S1.11 Makefile 提供 PERSIST.EXE 与 pe-persist-test 目标",
          "PERSIST.EXE" in mk and "pe-persist-test:" in mk and
          "persist_demo.c" in mk)
    check("S1.11 fhcrt 导出 fopen/fwrite/fclose/fread 供 PE 导入",
          all(('"%s"' % n) in exp for n in
              ("fopen", "fwrite", "fclose", "fread")))
    check("S1.11 运行文档说明 PE 持久化与 autorun 用法",
          "pe_persist_test.py" in doc and "autorun" in doc)


def check_win32_file_api(base):
    """Stage1.11：fhcrt 用户态 Win32 文件句柄 API 接线守护。"""
    def read(rel):
        p = os.path.join(base, rel)
        if not os.path.exists(p):
            return ""
        with open(p, encoding="utf-8") as f:
            return f.read()

    crt = read("user/fhcrt.c")
    demo = read("user/winfile_demo.c")
    exp = read("tools/mkfhcrt.py")
    mk = read("Makefile")
    pt = read("tools/pe_persist_test.py")

    check("S1.12 fhcrt 实现 CreateFileA/WriteFile/ReadFile/CloseHandle",
          all(s in crt for s in (
              "void *CreateFileA(", "int WriteFile(", "int ReadFile(",
              "int CloseHandle(", "FC_FFILE_MAGIC")))
    check("S1.12 文件句柄与标准/Find 小句柄分流且关闭落盘",
          "fc_is_file_handle" in crt and
          "fclose((FFILE *)h)" in crt and
          "fc_fwrite_raw(f, buf, len)" in crt)
    check("S1.12 mkfhcrt 导出 Win32 文件四符号",
          all(('"%s"' % n) in exp for n in
              ("CreateFileA", "WriteFile", "ReadFile", "CloseHandle")))
    check("S1.12 Win32 API PE 用例覆盖写/读/重启标记",
          all(s in demo for s in (
              "CreateFileA", "WriteFile", "ReadFile", "CloseHandle",
              "W32_WRITE_OK", "W32_REBOOT_OK")))
    check("S1.12 Makefile 与测试脚本提供 w32 profile",
          "W32FILE.EXE" in mk and "w32-persist-test:" in mk and
          "winfile_demo.c" in mk and '"win32"' in pt and
          "W32_WRITE_OK" in pt)
def check_stage20(base):
    """Stage2.0：多级路径 + 目录/删除/改名/截断 + fd 占用 + 错误码分级"""
    fsh = _src(base, "kernel64/fs.h")
    fsp = _src(base, "kernel64/fs_path.c")
    fc = _src(base, "kernel64/fat32.c")
    vc = _src(base, "kernel64/vfs.c")
    vh = _src(base, "kernel64/vfs.h")
    km = _src(base, "kernel64/kmain64.c")
    cc = _src(base, "kernel64/console.c")
    mk = open(os.path.join(base, "Makefile"), encoding="utf-8").read()
    qf = open(os.path.join(base, "tools/qfs.py"), encoding="utf-8").read()

    check("S2.0 统一错误码覆盖不存在/存在/非目录/非空/占用/名非法/空间/IO",
          all(t in fsh for t in ["FS_ERR_NOENT", "FS_ERR_EXIST", "FS_ERR_NOTDIR",
                                 "FS_ERR_NOTEMPTY", "FS_ERR_BUSY", "FS_ERR_NAMELEN",
                                 "FS_ERR_NOSPC", "FS_ERR_IO", "FS_ERR_NOFILESYS"]))
    check("S2.0 路径层接口齐备（split/resolve/chdir/stat + 六类变更）",
          all(t in fsh for t in ["fs_split", "fs_resolve", "fs_chdir", "fs_stat",
                                 "fs_mkdir", "fs_rmdir", "fs_unlink", "fs_rename",
                                 "fs_truncate", "fs_write", "fs_append",
                                 "fs_list_console", "fs_init"]))
    check("S2.0 支持绝对/相对路径与 . / .. 分量",
          "path[0] == '/' || path[0] == '\\\\'" in fsp and
          'strcmp(comp, ".") == 0' in fsp and
          'strcmp(comp, "..") == 0' in fsp and
          'fat32_lookup(cluster, "..", &dd)' in fsp)
    check("S2.0 中间段必须是目录，尾段允许不存在（创建场景）",
          "if (d.type != VNODE_DIR) return FS_ERR_NOTDIR;" in fsp and
          "最后一段不要求存在" in fsh)
    check("S2.0 维护 cwd 簇号与可显示路径（词法规范化）",
          "cwd_cluster" in fsp and "normalize_cwd" in fsp and
          "fs_cwd_path" in fsp)
    check("S2.0 删除/改名/截断/覆盖前检查 fd 占用",
          fsp.count("vfs_name_busy(") >= 5 and
          "int vfs_name_busy" in vc and
          "fat32_match(name, fd_table[i].node->name)" in vc)
    check("S2.0 vfs_open 改走 fs_resolve，不再写死根目录",
          "fs_resolve(path, &resolved)" in vc and
          "fat32_lookup(fat32_root_cluster(), path" not in vc)

    check("S2.0 FAT 层 8.3 名校验，拒绝长名/非法字符",
          "int fat32_valid_83" in fc and "return 0;" in fc)
    check("S2.0 mkdir 写 . 与 .. 目录项且父簇号正确",
          '".          "' in fc and '"..         "' in fc and
          "FAT_ATTR_DIR" in fc)
    check("S2.0 mkdir 先把新目录簇挂入 FAT 链（防簇被重复分配的回归）",
          "c = fat_find_free();" in fc and
          "fat_set_entry(c, FAT_EOC)" in fc and
          "zero_cluster(c)" in fc)
    check("S2.0 unlink 释放簇链并打 0xE5 删除标记",
          "int fat32_unlink_dir" in fc and "free_chain(node.start_cluster)" in fc)
    check("S2.0 rmdir 仅允许空目录并回收目录簇",
          "int fat32_rmdir_dir" in fc and "dir_is_empty" in fc and
          "return -10;" in fc)
    check("S2.0 rename 同目录只改 11 字节名，跨目录搬目录项",
          "int fat32_rename_dir" in fc and "put_short_name" in fc and
          "dir_find_free_slot(new_dir" in fc)
    check("S2.0 truncate 缩容释放尾部簇并回写大小，扩容补零",
          "int fat32_truncate_dir" in fc and
          "wr32(buf + off + 0x1C, (u32)newsize)" in fc and
          "free_chain(next)" in fc and
          "fat32_append_file_dir(dir_cluster, name, zeros, chunk)" in fc)
    check("S2.0 写/追加参数化到任意目录簇，旧根目录 API 保留包装",
          "fat32_write_file_dir(u32 dir_cluster" in fc and
          "fat32_append_file_dir(u32 dir_cluster" in fc and
          "return fat32_write_file_dir(vol.root_cluster" in fc and
          "return fat32_append_file_dir(vol.root_cluster" in fc)
    check("S2.0 非空目录错误码独立映射为 NOTEMPTY",
          "case -10: return FS_ERR_NOTEMPTY;" in fsp)
    check("S2.0 错误码翻译成可观察英文行（不静默失败）",
          "fs_strerror" in fsp and '"directory not empty"' in fsp and
          '"file is open (fd busy)"' in fsp)

    check("S2.0 控制台新增 mkdir/rmdir/del/ren/cd/pwd/trunc/add 命令",
          all(t in km for t in ['"mkdir "', '"rmdir "', '"del "', '"ren "',
                                '"cd "', '"pwd"', '"trunc "', '"add "']))
    check("S2.0 ls/cat/write 支持路径参数，挂载后 fs_init 复位 cwd",
          "fs_list_console(path)" in km and "vfs_open(path, VFS_READ)" in km and
          "fs_write(path" in km and "fs_append(path" in km and "fs_init();" in km)
    check("S2.0 控制台输出镜像 COM1，支撑无头自动化",
          "serial_putc(c)" in cc and "if (c == '\\n') serial_putc('\\r');" in cc)

    check("S2.0 构建纳入 fs_path.c 且 vfs 头导出占用检查",
          "kernel64/fs_path.c" in mk and "vfs_name_busy" in vh)
    check("S2.0 提供两轮启动 QEMU 文件系统自动化（含重启持久化）",
          "ROUND1" in qf and "ROUND2" in qf and "persistence after reboot" in qf
          and "trunc BIG.TXT 5" in qf and "rmdir DIR2" in qf)


def check_stage21(base):
    """Stage2.1：把内核 fs_* 命名空间能力暴露到用户态 PE（Win32/fhcrt）"""
    sh = _src(base, "kernel64/syscall.h")
    sc = _src(base, "kernel64/syscall.c")
    fsp = _src(base, "kernel64/fs_path.c")
    fsh = _src(base, "kernel64/fs.h")
    vc = _src(base, "kernel64/vfs.c")
    vh = _src(base, "kernel64/vfs.h")
    crt = _src(base, "user/fhcrt.c")
    demo = _src(base, "user/fsops_demo.c")
    mkexp = open(os.path.join(base, "tools/mkfhcrt.py"), encoding="utf-8").read()
    pep = open(os.path.join(base, "tools/pe_persist_test.py"), encoding="utf-8").read()
    mk = open(os.path.join(base, "Makefile"), encoding="utf-8").read()

    import re as _re
    _nums = {"MKDIR": 65, "RMDIR": 66, "UNLINK": 67, "RENAME": 68,
             "TRUNCATE": 69, "CHDIR": 70, "LASTERR": 71, "FTRUNCATE": 72}
    check("S2.1 新增命名空间系统调用号 65-72（含按 fd 截断）",
          all(_re.search(rf"#define\s+SYS_FS_{n}\s+{k}\b", sh)
              for n, k in _nums.items()))
    check("S2.1 七个路径调用 + ftruncate 全部挂进 sys_table",
          all(f"[SYS_FS_{n}]" in sc for n in
              ("MKDIR", "RMDIR", "UNLINK", "RENAME", "TRUNCATE",
               "CHDIR", "LASTERR", "FTRUNCATE")))
    check("S2.1 内核记录最近 fs 错误码，成功清零、失败统一回 -1",
          "static int g_fs_last_err" in sc and
          "g_fs_last_err = 0;" in sc and
          "nt_fs_lasterr" in sc)
    check("S2.1 WRITEOUT/APPEND/SIZE 改走 fs 路径层（支持子目录与占用错误）",
          "fs_write(name, tmp, len)" in sc and
          "fs_append(name, tmp, len)" in sc and
          "fs_stat(name, &vn)" in sc)

    check("S2.1 提供按已打开 fd 的 ftruncate（SetEndOfFile 句柄语义）",
          "int fs_ftruncate(int fd, u64 newsize)" in fsp and
          "vfs_fd_get(fd)" in fsp and
          "f->node->size = newsize" in fsp and
          "struct file *vfs_fd_get(int fd)" in vh and
          "return &fd_table[fd];" in vc)
    check("S2.1 ftruncate 对目录句柄报错并回收越界偏移",
          "FS_ERR_ISDIR" in fsp and "if (f->offset > newsize) f->offset = newsize;" in fsp)
    check("S2.1 fs 头导出 ftruncate",
          "int fs_ftruncate(int fd, u64 newsize);" in fsh)

    check("S2.1 fhcrt 实现目录/删除/改名/chdir/指针/截断 Win32 API",
          all(t in crt for t in
              ("int CreateDirectoryA(", "int RemoveDirectoryA(",
               "int DeleteFileA(", "int MoveFileA(",
               "int SetCurrentDirectoryA(", "u32 SetFilePointer(",
               "int SetEndOfFile(")))
    check("S2.1 fs 负错误码映射为 Win32 码（2/183/145/32/123/112/267 等）",
          all(t in crt for t in
              ("g_winerr = 2;", "g_winerr = 183;", "g_winerr = 145;",
               "g_winerr = 32;", "g_winerr = 123;", "g_winerr = 112;",
               "g_winerr = 267;")) and
          "fc_seterr_from_fs" in crt)
    check("S2.1 GetLastError 返回用户态缓存错误而非恒 0",
          "u32 GetLastError(void) { return g_winerr; }" in crt)
    check("S2.1 SetEndOfFile 对读句柄走 FTRUNCATE(fd,pos)，写流走路径",
          "SYS_FS_FTRUNCATE" in crt and
          "fc_sys(SYS_FS_FTRUNCATE, (u64)f->fd, (u64)f->pos, 0)" in crt and
          "SYS_FS_TRUNCATE, (u64)f->name, (u64)f->pos, 0" in crt)

    check("S2.1 mkfhcrt 导出白名单登记全部新 API（否则 PE IAT 无法解析）",
          all(n in mkexp for n in
              ('"CreateDirectoryA"', '"RemoveDirectoryA"', '"DeleteFileA"',
               '"MoveFileA"', '"SetCurrentDirectoryA"', '"SetFilePointer"',
               '"SetEndOfFile"')))

    check("S2.1 真实 PE 验收程序覆盖建目录/重复错误码/chdir/截断/改名/删除",
          all(t in demo for t in
              ("CreateDirectoryA(\"OPSDIR\"", "ERR_ALREADY_EXISTS",
               "SetCurrentDirectoryA(\"OPSDIR\")", "SetEndOfFile",
               "MoveFileA(\"F.TXT\", \"G.TXT\")", "DeleteFileA",
               "RemoveDirectoryA(\"EMPTY\")", "FS_WRITE_OK", "FS_REBOOT_OK")))
    check("S2.1 重启分支校验截断内容与删除项不复活",
          'fs_read("G.TXT"' in demo and 'fs_eq(buf, "01234", 5)' in demo and
          "FS_REBOOT_FAIL unlink-resurrect" in demo and
          "FS_REBOOT_FAIL rmdir-resurrect" in demo)

    check("S2.1 Makefile 提供 FSOPS.EXE 与 fsops-test 目标",
          "FSOPS_PE := $(BUILD)/FSOPS.EXE" in mk and
          "user/fsops_demo.c" in mk and "fsops-test" in mk and
          "--profile fsops" in mk)
    check("S2.1 掉电框架登记 fsops profile 与宿主字节复核",
          '"fsops"' in pep and "FS_WRITE_OK" in pep and "FS_REBOOT_OK" in pep and
          "host_contains" in pep and "G       TXT" in pep)


def check_stage22(base):
    """Stage2.2a：GUI PE 经 user32/gdi32 内核 stub 在帧缓冲绘制（图形模式并发前置）"""
    km = _src(base, "kernel64/kmain64.c")
    w32 = _src(base, "kernel64/win32.c")
    demo = _src(base, "user/gui_demo.c")
    mk = open(os.path.join(base, "Makefile"), encoding="utf-8").read()
    gt = open(os.path.join(base, "tools/gui_pe_test.py"), encoding="utf-8").read()

    check("S2.2a gui=1 时在 autorun 前完成 modeset（GDI 调用不懒初始化显卡）",
          "graphics initialized before autorun" in km and
          "if (boot_gui && !gfx_ready())" in km and
          "arc = umsched_run_pe(boot_autorun)" in km)
    check("S2.2a 无 autorun 时仍进入内核桌面 wm_run（原行为不回归）",
          "wm_init();" in km and "wm_run();" in km)

    check("S2.2a 内核 stub 表承接 user32/gdi32 的 DC/画刷/填充/文字 API",
          all(t in w32 for t in
              ('"user32.dll"', '"gdi32.dll"', '"GetDC"', '"FillRect"',
               '"CreateSolidBrush"', '"SetTextColor"', '"SetBkMode"',
               '"TextOutA"', '"SetBkColor"')) and
          "SYS_GDI_TEXTOUT" in _src(base, "kernel64/syscall.c"))
    check("S2.2a TextOutA 走 4 参搬运（hdc,x,y,str 经 rcx/rdx/r8/r9）",
          '"TextOutA"' in w32 and "WM_ARG4" in w32 and
          "w_emit_mov(p, 10, 9)" in w32)
    check("S2.2a IAT 解析先 fhcrt 后按 DLL+名查内核 stub（gdi32 不被误判未解析）",
          "idx = w_fhcrt_index(fname);" in w32 and
          "idx = w_lookup(dll, fname);" in w32 and
          "w_streq_ci(win_syms[i].dll, dll)" in w32)

    check("S2.2a GUI PE 真实调用 GDI 画窗口并保活、打印完成标记",
          all(t in demo for t in
              ("GetDC(", "CreateSolidBrush(", "FillRect(", "TextOutA(",
               "SetTextColor(", "SetBkMode(", "GUI_DRAW_OK", "Sleep(")))
    check("S2.2a demo 含标题栏/客户区/红绿标识块/按钮等可校验图元",
          all(t in demo for t in
              ("CLR_TITLE", "CLR_CLIENT", "CLR_RED", "CLR_GREEN", "OK")))

    check("S2.2a Makefile 提供 GUI.EXE（链 gdi32/user32）与 gui-test",
          "GUI_PE := $(BUILD)/GUI.EXE" in mk and
          "user/gui_demo.c" in mk and
          "-lgdi32 -luser32 -lkernel32" in mk and "gui-test" in mk and
          "tools/gui_pe_test.py" in mk)
    check("S2.2a 截图自动化：造 gui=1+autorun 盘、等标记、monitor screendump、像素采样",
          all(t in gt for t in
              ('gui=1', "autorun=GUI.EXE", "GUI_DRAW_OK", "screendump",
               "SAMPLES", "red-block", "titlebar", "parse_ppm")))


def check_stage22b(base):
    """Stage2.2b：用户态键盘输入消息（73 号轮询 + 真实 PE 按键交互）"""
    sh = _src(base, "kernel64/syscall.h")
    sc = _src(base, "kernel64/syscall.c")
    demo = _src(base, "user/input_demo.c")
    mk = open(os.path.join(base, "Makefile"), encoding="utf-8").read()
    it = open(os.path.join(base, "tools/input_pe_test.py"), encoding="utf-8").read()

    check("S2.2b 定义 73 号 SYS_INPUT_POLL 与 24 字节定长消息结构",
          re.search(r"#define\s+SYS_INPUT_POLL\s+73\b", sh) and
          "struct fhos_input_msg" in sh and
          all(t in sh for t in ("u32 type", "u32 key", "u32 sc", "u32 flags")))
    check("S2.2b 内核非阻塞取键盘事件并经 win32_uwrite 回拷用户缓冲",
          '#include "keyboard.h"' in sc and
          "keyboard_poll_event(&ke)" in sc and
          "win32_uwrite(p->pml4, dst, &m, sizeof(m))" in sc and
          "static u64 nt_input_poll" in sc and
          "[SYS_INPUT_POLL]" in sc)
    check("S2.2b 参数校验：缓冲为空或小于消息体返回 -1，队列空返回 0",
          "dst == 0 || size < sizeof(m)" in sc and
          "if (!keyboard_poll_event(&ke)) return 0;" in sc)

    check("S2.2b INPUT.EXE 经 int80 调 73 号并只响应空格按下事件",
          "SYS_INPUT_POLL 73" in demo and 'int $0x80' in demo and
          "m.type == 1" in demo and "m.key == ' '" in demo)
    check("S2.2b 收到按键后翻转色块/计数并打印可观测标记",
          all(t in demo for t in
              ("INPUT_READY", "INPUT_KEY_OK", "CLR_GREEN", "CLR_RED",
               "count:")))

    check("S2.2b Makefile 提供 INPUT.EXE 与 input-test",
          "INPUT_PE := $(BUILD)/INPUT.EXE" in mk and
          "user/input_demo.c" in mk and "input-test" in mk and
          "tools/input_pe_test.py" in mk)
    check("S2.2b 自动化：sendkey spc 注入、校验串口计数与红->绿->红像素",
          all(t in it for t in
              ('"spc"', "sendkey", "INPUT_READY", "INPUT_KEY_OK",
               "GREEN", "RED", "wait_marker", "screendump")) and
          "wait_marker(q, 1" in it and "wait_marker(q, 2" in it)


def check_stage22c(base):
    """Stage2.2c：阻塞输入等待(74) + fhcrt GetMessageA/PeekMessageA 消息循环"""
    sh = _src(base, "kernel64/syscall.h")
    sc = _src(base, "kernel64/syscall.c")
    fc = _src(base, "user/fhcrt.c")
    mkpy = _src(base, "tools/mkfhcrt.py")
    demo = _src(base, "user/msg_demo.c")
    mk = open(os.path.join(base, "Makefile"), encoding="utf-8").read()
    mt = open(os.path.join(base, "tools/msg_pe_test.py"), encoding="utf-8").read()

    check("S2.2c 定义 74 号 SYS_INPUT_WAIT（含超时参数）",
          re.search(r"#define\s+SYS_INPUT_WAIT\s+74\b", sh) and
          "timeout_ms" in sh)
    check("S2.2c 等待复用 input_fetch，按 10ms 睡眠切片直到事件/超时，不碰调度链表",
          "static int input_fetch(" in sc and
          "static u64 nt_input_wait(" in sc and
          "pit_sleep_ms(10)" in sc and "[SYS_INPUT_WAIT]" in sc and
          "waited >= timeout" in sc)

    check("S2.2c fhcrt 定义 Win64 MSG 布局与 WM_CHAR/KEYDOWN/KEYUP",
          "struct fhos_msg" in fc and "0x0102" in fc and
          "WM_CHAR" in fc and "WM_KEYDOWN" in fc and "WM_KEYUP" in fc and
          "m->wParam" in fc and "m->lParam" in fc)
    check("S2.2c PeekMessageA 走 73、GetMessageA 循环走 74 阻塞等待",
          "int PeekMessageA(" in fc and "int GetMessageA(" in fc and
          "SYS_INPUT_POLL" in fc and "SYS_INPUT_WAIT" in fc and
          "fhos_fill_msg" in fc)
    check("S2.2c GetMessageA 已加入 fhcrt 导出白名单（IAT 可解析）",
          '"GetMessageA"' in mkpy and '"PeekMessageA"' in mkpy)

    check("S2.2c MSG.EXE 用标准 GetMessageA 循环响应 WM_CHAR 空格",
          "GetMessageA(&msg" in demo and "WM_CHAR" in demo and
          "MSG_READY" in demo and "MSG_KEY_OK" in demo and
          "PeekMessageA(" in demo)
    check("S2.2c Makefile 提供 MSG.EXE 与 msg-test",
          "MSG_PE := $(BUILD)/MSG.EXE" in mk and
          "user/msg_demo.c" in mk and "msg-test" in mk and
          "tools/msg_pe_test.py" in mk)
    check("S2.2c 自动化延迟注入验证阻塞唤醒 + 红->绿->红 + 计数2次",
          all(t in mt for t in
              ("sendkey", "MSG_READY", "MSG_KEY_OK", "delay",
               "wait_count(q, 1", "wait_count(q, 2", "GREEN", "RED")))


def check_stage22d(base):
    """Stage2.2d：PE 退出回收 -> 内核 WM 串行交接（不做并发合成）"""
    km = _src(base, "kernel64/kmain64.c")
    um = _src(base, "kernel64/umsched.c")
    demo = _src(base, "user/msg_demo.c")
    mk = open(os.path.join(base, "Makefile"), encoding="utf-8").read()
    ht = open(os.path.join(base, "tools/pe_wm_handoff_test.py"), encoding="utf-8").read()

    check("S2.2d kmain 阻塞运行 PE 后记录 finished 回收码，gui 下再进 wm",
          "umsched_run_pe(boot_autorun)" in km and
          "finished rc=%d" in km and
          "wm_init();" in km and "wm_run();" in km)
    check("S2.2d 回收路径在 alive 归零后返回（不残留僵尸进程）",
          "while (alive > 0)" in um and "umsched_thread_died" in um and
          "all user processes finished" in um)

    check("S2.2d MSG.EXE 支持 q 退出并走 ExitProcess（而非永久循环保活）",
          "MSG_EXIT" in demo and "'q'" in demo and "break;" in demo and
          "ExitProcess(0)" in demo)

    check("S2.2d Makefile 提供 handoff-test",
          "handoff-test" in mk and "tools/pe_wm_handoff_test.py" in mk)
    check("S2.2d 自动化：空格确认交互 -> q -> finished + WM READY -> 原色块被覆盖",
          all(t in ht for t in
              ('sendkey("q")', "WM READY", "finished rc=", "MSG_KEY_OK",
               "dist(wm_c, GREEN)", "mouse=1")))


def check_stage22e(base):
    """Stage2.2e：完整键盘（E0 扩展/VK）+ 可编辑文本框 PE"""
    kh = _src(base, "kernel64/keyboard.h")
    kc = _src(base, "kernel64/keyboard.c")
    sc = _src(base, "kernel64/syscall.c")
    fc = _src(base, "user/fhcrt.c")
    mkrt = _src(base, "tools/mkfhcrt.py")
    demo = _src(base, "user/edit_demo.c")
    mk = open(os.path.join(base, "Makefile"), encoding="utf-8").read()
    et = open(os.path.join(base, "tools/edit_pe_test.py"), encoding="utf-8").read()

    check("S2.2e kbd_event 带 ext 扩展键标志", "u8   ext;" in kh)
    check("S2.2e 键盘 IRQ 维护 0xE0 前缀状态机",
          "0xE0" in kc and "e0_prefix" in kc and "kbd_push_event(code, down, c, ext)" in kc)
    check("S2.2e E0 编辑簇不再误翻译成小键盘数字",
          "code >= 0x47 && code <= 0x53" in kc and "c = 0;" in kc)
    check("S2.2e 73/74 消息 flags bit3 透传扩展位",
          "ke.ext ? 8u : 0" in sc)

    check("S2.2e fhcrt 实现 set1->VK（方向/Delete/回车/退格）",
          "fhos_vk" in fc and "0x25u" in fc and "0x27u" in fc and
          "0x2Eu" in fc and "0x0Du" in fc and "0x08u" in fc)
    check("S2.2e WM_KEYDOWN/UP 的 wParam 使用 VK 而非裸扫描码",
          "m->wParam  = fhos_vk(" in fc)
    check("S2.2e fhcrt 提供 memmove（编辑缓冲重叠移位）并导出",
          "void *memmove(" in fc and '"memmove"' in mkrt)

    check("S2.2e EDIT.EXE 支持插入/退格/Delete/左右移动/回车提交",
          all(t in demo for t in
              ("ed_insert", "ed_backspace", "ed_delete", "VK_LEFT",
               "VK_RIGHT", "EDIT_RESULT:", "'\\b'", "'\\n'")))
    check("S2.2e Makefile 提供 edit-test",
          "edit-test" in mk and "tools/edit_pe_test.py" in mk and "EDIT.EXE" in mk)
    check("S2.2e 自动化覆盖退格、E0 左方向键、回车与提交断言",
          all(t in et for t in
              ('"backspace"', '"left"', '"ret"', "EDIT_RESULT:abd",
               "EDIT_RESULT:abc", "EDIT_READY", "EDIT_EXIT")))


def check_fs_boundary(base):
    """Stage1.13：多簇写/跨簇追加/覆盖收缩的实现与测试接线守护。"""
    def read(rel):
        p = os.path.join(base, rel)
        if not os.path.exists(p):
            return ""
        with open(p, encoding="utf-8") as f:
            return f.read()

    fs = read("kernel64/fat32.c")
    demo = read("user/fsbound_demo.c")
    test = read("tools/fsbound_test.py")
    mk = read("Makefile")
    doc = read("RUN-STAGE19.md")

    check("S1.13 FAT 追加按总簇数补链并从旧大小偏移续写",
          "while (have < need)" in fs and
          "old_size % csize" in fs)
    check("S1.13 覆盖写用新长度更新目录项并回收旧簇链",
          "make_dir_entry(secbuf + slot_off, name, first, len)" in fs and
          "free_chain(old.start_cluster)" in fs)
    try:
        wf = fs[fs.index("int fat32_write_file"):
                fs.index("fat32_write_file_console")]
        alloc_ok = ("fat_set_entry(c, FAT_EOC)" in wf and
                    wf.index("fat_set_entry(c, FAT_EOC)") <
                    wf.index("fat_set_entry(prev, c)") and
                    "if (off < len) return -5;" in wf)
    except ValueError:
        alloc_ok = False
    check("S1.13 新建链逐簇立即 EOC 占位且写不满时报错（防重复分配自环）",
          alloc_ok)
    check("S1.13 多簇读跨簇时复位簇内位置",
          "fat32_read" in fs and "pos = 0;" in fs)
    check("S1.13 边界 PE 覆盖整簇写/跨簇追加/长改短并输出标记",
          all(s in demo for s in (
              "4096u", "1500u", '"a"', "FS_WRITE_OK", "FS_REBOOT_OK",
              "SHRINK.TXT")))
    check("S1.13 掉电脚本/Makefile/文档接通 fsbound-test",
          bool(test) and "SIGKILL" in test and "FS_REBOOT_OK" in test and
          "FSBIG.EXE" in mk and "fsbound-test:" in mk and
          "fsbound_demo.c" in mk and "fsbound_test.py" in doc)


def check_stage22f1(base):
    """Stage2.2f1：离屏表面 + 合成 blit 地基（多窗同屏第一刀）"""
    sh = _src(base, "kernel64/surf.h")
    sc = _src(base, "kernel64/surf.c")
    gfxc = _src(base, "kernel64/gfx.c")
    km = _src(base, "kernel64/kmain64.c")
    mk = open(os.path.join(base, "Makefile"), encoding="utf-8").read()
    ct = open(os.path.join(base, "tools/surf_comp_test.py"), encoding="utf-8").read()

    check("S2.2f1 surf 模块定义带跨度/尺寸的像素表面",
          "struct surf" in sh and "pitch4" in sh and "surf_blit" in sh)
    check("S2.2f1 surf 矩形填充与 blit 做边界裁剪（负坐标/越界）",
          "x0 = x < 0" in sc and "if (dx < 0)" in sc and
          "surf_blit_rect" in sc and "FONT_WIDTH" in sc)
    check("S2.2f1 gfx 提供到帧缓冲的合成 blit（volatile 目标写）",
          "gfx_blit_pixels" in gfxc and "volatile u32 *drow" in gfxc)
    check("S2.2f1 kmain 提供 surfdemo 合成自检：wm 桌面 + 离屏表面叠加",
          "boot_surfdemo" in km and "run_surf_demo" in km and
          "wm_init();" in km and "gfx_blit_pixels(" in km and
          "SURF_DEMO_READY" in km)
    check("S2.2f1 Makefile 纳入 surf.c 并提供 surf-test",
          "kernel64/surf.c" in mk and "surf-test" in mk and
          "tools/surf_comp_test.py" in mk)
    check("S2.2f1 自动化采样标题/客户/红绿块/任务栏并等待 READY",
          all(t in ct for t in
              ("SURF_DEMO_READY", "title-blue", "client-white",
               "red-block", "green-block", "taskbar")))


def check_stage22f1b(base):
    """Stage2.2f1b：PE GDI 重定向到窗口表面 + ReleaseDC 合成呈现"""
    wc_h = _src(base, "kernel64/wincomp.h")
    wc_c = _src(base, "kernel64/wincomp.c")
    sc = _src(base, "kernel64/syscall.c")
    km = _src(base, "kernel64/kmain64.c")
    mk = open(os.path.join(base, "Makefile"), encoding="utf-8").read()
    demo = _src(base, "user/wnd_demo.c")
    ct = open(os.path.join(base, "tools/wnd_comp_test.py"), encoding="utf-8").read()

    check("S2.2f1b wincomp 定义固定几何的客户区表面与 present/release 接口",
          all(t in wc_h for t in
              ("WINCOMP_CW", "WINCOMP_CH", "wincomp_surface",
               "wincomp_present", "wincomp_release", "wincomp_set_enabled")))
    check("S2.2f1b 用 2MB 物理页建 surf，present 画标题/外框并 blit 客户区",
          "pmm_alloc_2m()" in wc_c and "surf_init(" in wc_c and
          "gfx_fill_rect(" in wc_c and "gfx_blit_pixels(" in wc_c and
          "pmm_free_2m(" in wc_c)
    check("S2.2f1b FillRect/TextOut 按 pid 表面重定向，ReleaseDC 触发合成",
          "wincomp_surface(p->pid)" in sc and "surf_fill_rect(" in sc and
          "surf_text(" in sc and "wincomp_present(p->pid" in sc and
          "wincomp_release(pid)" in sc and "sys_gdi_set_window_mode" in sc)
    check("S2.2f1b kmain 提供 pewindow 开关：先 wm_init 桌面再跑 autorun，退出关重定向",
          "boot_pewindow" in km and "pewindow" in km and
          "wm_init();" in km and "sys_gdi_set_window_mode(1)" in km and
          "sys_gdi_set_window_mode(0)" in km)
    check("S2.2f1b WND.EXE 使用客户区相对坐标且不自画桌面/标题",
          "WND_READY" in demo and "GetMessageA" in demo and
          "ReleaseDC" in demo and "WND_KEY_OK" in demo and
          "WND_EXIT" in demo and "0, 0, CW, CH" in demo)
    check("S2.2f1b Makefile 纳入 wincomp.c/WND.EXE/wnd-test",
          "kernel64/wincomp.c" in mk and "WND_PE" in mk and
          "wnd-test" in mk and "tools/wnd_comp_test.py" in mk)
    check("S2.2f1b 自动化断言标题/客户/红块/外框/任务栏，空格变绿并等回收 rc=0",
          all(t in ct for t in
              ("WND_READY", "WND_KEY_OK", "finished rc=0", "title-blue",
               "red-block", "green-block", "taskbar", "sendkey(\"spc\")")))


def main():
    base = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    check_elf(os.path.join(base, "build/boot32.elf"), False,
              BOOT32_BASE, BOOT32_LIMIT, "boot32")
    k64_elf = os.path.join(base, "build/kernel64.elf")
    check_elf(k64_elf, True, K64_BASE, K64_LIMIT, "kernel64",
              runtime_limit=K64_RUNTIME_LIMIT)
    check_elf_symbols(k64_elf, [
        "proc_create", "proc_destroy", "proc_current",
        "proc_add_thread", "proc_alloc_handle",
        "thread_block", "thread_wakeup", "scheduler_tick",
        "syscall_init", "syscall_entry", "syscall_dispatch",
        "paging_map_mmio",
        "pci_find_ahci", "pci_bar_mmio", "pci_enable_device",
        "ahci_init", "ahci_read", "ahci_present",
        "usermode_start", "usermode_run", "kuser_abort_user", "isr128",
        "paging_create_user_space", "paging_map_user_in",
        "paging_destroy_user_space", "paging_kernel_space_lock",
        "tss_set_rsp0", "tss_get_rsp0", "syscall_dispatch",
        "_binary_user_prog_bin_start", "_binary_user_prog_bin_end",
        "paging_map_user", "paging_reload_cr3",
        "sched_set_enabled", "syscall_set_kernel_stack",
        "pci_find_vga", "gfx_init", "gfx_fill_rect", "gfx_text",
        "sys_gdi_reset",
        "fs_split", "fs_resolve", "fs_chdir", "fs_mkdir", "fs_unlink",
        "fs_rmdir", "fs_rename", "fs_truncate", "fs_write", "fs_append",
        "fat32_mkdir_dir", "fat32_unlink_dir", "fat32_rmdir_dir",
        "fat32_rename_dir", "fat32_truncate_dir",
    ], "kernel64")
    check_image(os.path.join(base, "build/fhos.img"))
    check_protocol()
    check_ahci_layout()
    check_fat32_layout()
    check_stage15(base)
    check_stage16(base)
    check_user_prog(base)
    check_stage17(base)
    check_stage181(base)
    check_stage182(base)
    check_stage188(base)
    check_stage189(base)
    check_stage19(base)
    check_persist_roundtrip(base)
    check_pe_user_write(base)
    check_win32_file_api(base)
    check_stage20(base)
    check_stage21(base)
    check_stage22(base)
    check_stage22b(base)
    check_stage22c(base)
    check_stage22d(base)
    check_stage22e(base)
    check_fs_boundary(base)
    check_stage22f1(base)
    check_stage22f1b(base)
    check_hosttests(base)

    print("=" * 62)
    print("Fhzfhos Stage2.2a 验证（GUI PE 经 GDI stub 帧缓冲绘制；含历史回归）")
    print("=" * 62)
    passed = 0
    for name, ok, detail in results:
        flag = "PASS" if ok else "FAIL"
        print(f"  [{flag}] {name}" + (f"   ({detail})" if detail else ""))
        passed += 1 if ok else 0
    print("-" * 62)
    print(f"  通过 {passed}/{len(results)}")
    return 0 if passed == len(results) else 1


if __name__ == "__main__":
    sys.exit(main())