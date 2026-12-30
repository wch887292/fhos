/* ============================================================
 * PE32+ 装载器（Stage1.7）
 *
 * 解析顺序：DOS 头 MZ / e_lfanew -> "PE\0\0" -> COFF 头（Machine
 * 必须是 AMD64）-> 可选头（Magic 必须 0x20B）-> 节表。
 * 然后把每个节按 VirtualAddress 搬到映像页，raw 之外的尾部清零（.bss 语义）。
 *
 * Stage1.8.5：支持任意 ImageBase —— 映像一律摆到 PE_IMAGE_VADDR，
 * 原基址与目标基址的差 delta 通过 .reloc（基址重定位表）抹平：
 *   - type 0 (ABSOLUTE) 是填充项，跳过；
 *   - type 10 (DIR64) 读 8 字节加 delta 写回；
 *   - type 3 (HIGHLOW) 读 4 字节加 delta 写回（PE32+ 里少见，仍兼容）；
 *   - 其它类型直接拒绝，不猜。
 * 没有 .reloc 且 delta != 0 时拒绝装载（返回 -14），绝不假装成功。
 *
 * 检查项都对应真实的装载器职责，不是装饰：
 *   - 映像大小必须装得进 32MB 用户窗口
 *   - 节区间不得越过映像上限，节数据不得越过文件末尾
 *   - 重定位条目目标必须落在映像范围内
 * ============================================================ */

#include "pe.h"

#define PE_OPT_MAGIC_PE32P 0x20Bu
#define PE_MACHINE_AMD64   0x8664u
#define PE_SECTION_HDR     40u

#define PE_DIR_BASERELOC    5u      /* 可选头数据目录第 5 项 */
#define PE_DIR_BASE_OFF     112u    /* 数据目录起点在可选头内的偏移 */
#define PE_RELOC_ABS        0u
#define PE_RELOC_HIGHLOW    3u
#define PE_RELOC_DIR64     10u

/* 前向声明：pe_load 用到定义在文件后半段的重定位实现 */
static int pe_copy_into_image(u64 *pml4, u64 va_off, const u8 *src, u32 len);
static int pe_apply_relocs(u64 *pml4, u8 *buf, const u8 *src, u64 file_size,
                           u32 opt, u16 opt_size, u16 nsect, u32 num_dirs,
                           u32 size_image, s64 delta);

static u16 pe_rd16(const u8 *p) { return (u16)(p[0] | (p[1] << 8)); }
static u32 pe_rd32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static u64 pe_rd64(const u8 *p)
{
    return (u64)pe_rd32(p) | ((u64)pe_rd32(p + 4) << 32);
}

int pe_load(const u8 *src, u64 file_size, u8 *dst,
            u64 *out_entry, u64 *out_image_size, u64 *out_entry_rva)
{
    u32 e_lfanew, opt, size_image, size_headers, entry_rva;
    u64 image_base;
    s64 srcdelta;
    u16 nsect, opt_size;
    u32 i;
    u16 machine;

    if (!src || !dst || file_size < 0x40) return -1;
    if (pe_rd16(src) != 0x5A4D) return -2;                 /* "MZ" */

    e_lfanew = pe_rd32(src + 0x3C);
    if (e_lfanew < 0x40 || (u64)e_lfanew + 24 > file_size) return -3;
    if (pe_rd32(src + e_lfanew) != 0x00004550) return -4;  /* "PE\0\0" */

    machine  = pe_rd16(src + e_lfanew + 4);
    nsect    = pe_rd16(src + e_lfanew + 6);
    opt_size = pe_rd16(src + e_lfanew + 20);
    opt      = e_lfanew + 24;

    if (machine != PE_MACHINE_AMD64) return -5;
    if (nsect == 0 || nsect > 32) return -6;
    if (opt_size < 112 || (u64)opt + opt_size > file_size) return -7;
    if (pe_rd16(src + opt) != PE_OPT_MAGIC_PE32P) return -8;

    entry_rva    = pe_rd32(src + opt + 16);
    image_base   = pe_rd64(src + opt + 24);
    size_image   = pe_rd32(src + opt + 56);
    size_headers = pe_rd32(src + opt + 60);

    klog("pe: machine=0x%x sections=%u entry_rva=0x%x image_base=0x%x%08x",
         (u32)machine, (u32)nsect, entry_rva,
         (u32)(image_base >> 32), (u32)image_base);
    klog("pe: size_image=%u size_headers=%u", size_image, size_headers);

    if (size_image == 0 || size_image > PE_MAX_IMAGE) return -10;

    memset(dst, 0, PE_MAX_IMAGE);
    if (size_headers > file_size) size_headers = (u32)file_size;
    if (size_headers > PE_MAX_IMAGE) size_headers = PE_MAX_IMAGE;
    memcpy(dst, src, size_headers);

    for (i = 0; i < nsect; i++) {
        const u8 *sh = src + opt + opt_size + i * PE_SECTION_HDR;
        u32 vsize, va, rawsize, rawptr, copy, off;

        if ((u64)(sh - src) + PE_SECTION_HDR > file_size) return -11;

        vsize   = pe_rd32(sh + 8);
        va      = pe_rd32(sh + 12);
        rawsize = pe_rd32(sh + 16);
        rawptr  = pe_rd32(sh + 20);

        klog("pe: section %u va=0x%x vsize=%u raw=%u@0x%x",
             i, va, vsize, rawsize, rawptr);

        if (va >= PE_MAX_IMAGE || (u64)va + vsize > PE_MAX_IMAGE) return -12;

        /* 节数据超出文件（常见于 .bss 只给 virtual size）就不再拷 */
        if (rawptr < file_size && rawsize) {
            copy = rawsize;
            if ((u64)rawptr + copy > file_size) copy = (u32)(file_size - rawptr);
            if (copy > vsize) copy = vsize;
            if ((u64)va + copy > PE_MAX_IMAGE) copy = (u32)(PE_MAX_IMAGE - va);
            memcpy(dst + va, src + rawptr, copy);
            off = copy;
        } else {
            off = 0;
        }
        /* raw 之后到 vsize 之间是 BSS 语义，清零 */
        if (vsize > off) {
            u32 tail = vsize - off;
            if ((u64)va + off + tail > PE_MAX_IMAGE) tail = (u32)(PE_MAX_IMAGE - va - off);
            memset(dst + va + off, 0, tail);
        }
    }

    if (entry_rva >= size_image) return -13;

    /* Stage1.8.5：平铺缓冲路径同样按 .reloc 搬基址 */
    srcdelta = (s64)PE_IMAGE_VADDR - (s64)image_base;
    if (srcdelta != 0) {
        int rr = pe_apply_relocs(NULL, dst, src, file_size, opt, opt_size, nsect,
                                 pe_rd32(src + opt + 108), size_image, srcdelta);
        if (rr < 0) return rr;
        if (rr == 1) return -14;
    }

    *out_entry      = PE_IMAGE_VADDR + entry_rva;
    *out_image_size = size_image;
    *out_entry_rva  = entry_rva;
    return 0;
}

/* ============================================================
 * Stage1.8.2：按 4KB 页把映像铺进用户地址空间
 *
 * 与 pe_load 的区别只有"目的地"：pe_load 往一整块 2MB 缓冲里铺，
 * 只能装得下 2MB；这里直接给用户页表按页要物理内存（内核身份映射
 * 下物理地址可直接读写），映像上限因此跟着 PE_MAX_IMAGE 走到 32MB。
 *
 * 校验逻辑与 pe_load 完全一致，错误码也保持一致，便于两处对照。
 * ============================================================ */

/* 把 len 字节从 src 写进用户空间 [PE_IMAGE_VADDR + va_off, ...)，
 * 逐页翻译到物理地址后写 —— 物理页是零散分配的，不能直接 memcpy。 */
static int pe_copy_into_image(u64 *pml4, u64 va_off, const u8 *src, u32 len)
{
    while (len) {
        u64 va = PE_IMAGE_VADDR + va_off;
        u64 pa = paging_user_phys(pml4, va);
        u32 within = (u32)(va & 0xFFF);
        u32 n = 4096u - within;

        if (!pa) return -1;
        if (n > len) n = len;
        memcpy((u8 *)(u64)pa, src, n);      /* pa 已含页内偏移 */

        src    += n;
        len    -= n;
        va_off += n;
    }
    return 0;
}

/* 从用户空间 [PE_IMAGE_VADDR + va_off, ...) 读回 len 字节 */
static int pe_read_from_image(u64 *pml4, u64 va_off, u8 *dst, u32 len)
{
    while (len) {
        u64 va = PE_IMAGE_VADDR + va_off;
        u64 pa = paging_user_phys(pml4, va);
        u32 within = (u32)(va & 0xFFF);
        u32 n = 4096u - within;

        if (!pa) return -1;
        if (n > len) n = len;
        memcpy(dst, (const u8 *)(u64)pa, n);

        dst    += n;
        len    -= n;
        va_off += n;
    }
    return 0;
}

/* RVA -> 文件偏移。数据目录里的地址是 RVA，不是文件偏移，
 * 必须按节表换算 —— 直接拿 RVA 当偏移去读文件是错的（1.8.5 踩过）。 */
static s64 pe_rva_to_off(const u8 *src, u32 opt, u16 opt_size, u16 nsect,
                         u32 size_headers, u32 rva)
{
    u32 i;
    if (rva < size_headers) return (s64)rva;
    for (i = 0; i < nsect; i++) {
        const u8 *sh = src + opt + opt_size + i * 40u;
        u32 vsize = pe_rd32(sh + 8);
        u32 va    = pe_rd32(sh + 12);
        u32 rawsz = pe_rd32(sh + 16);
        u32 rawpt = pe_rd32(sh + 20);
        u32 span  = vsize > rawsz ? vsize : rawsz;
        if (rva >= va && rva < va + span) return (s64)rawpt + (s64)(rva - va);
    }
    return -1;
}

/* ---- 基址重定位（Stage1.8.5） ------------------------------------------
 * pml4 != NULL：就地改用户空间映像；
 * pml4 == NULL：就地改平铺缓冲区 buf（pe_load 的旧路径）。
 * 返回：>0 已修条数；1 表示没有重定位目录；<0 错误码。
 * ---------------------------------------------------------------------- */
static int pe_apply_relocs(u64 *pml4, u8 *buf, const u8 *src, u64 file_size,
                           u32 opt, u16 opt_size, u16 nsect, u32 num_dirs,
                           u32 size_image, s64 delta)
{
    u32 dir_rva, dir_size, pos, blocks = 0, applied = 0;
    u32 size_headers;
    const u8 *dir;
    s64 dir_off;

    if (num_dirs <= PE_DIR_BASERELOC) return 1;
    dir_rva  = pe_rd32(src + opt + PE_DIR_BASE_OFF + PE_DIR_BASERELOC * 8);
    dir_size = pe_rd32(src + opt + PE_DIR_BASE_OFF + PE_DIR_BASERELOC * 8 + 4);
    if (dir_size == 0) return 1;
    if ((u64)dir_rva + dir_size > size_image) return -30;

    /* 数据目录给的是 RVA，先换算成文件偏移 */
    size_headers = pe_rd32(src + opt + 60);
    dir_off = pe_rva_to_off(src, opt, opt_size, nsect, size_headers, dir_rva);
    if (dir_off < 0) return -30;
    if ((u64)dir_off + dir_size > file_size) return -30;
    dir = src + dir_off;

    pos = 0;
    while (pos + 8 <= dir_size) {
        u32 page_rva = pe_rd32(dir + pos);
        u32 block_sz = pe_rd32(dir + pos + 4);
        u32 i, n;

        if (block_sz < 8 || (u64)pos + block_sz > dir_size) return -31;
        n = (block_sz - 8u) / 2u;

        for (i = 0; i < n; i++) {
            u16 e = pe_rd16(dir + pos + 8u + i * 2u);
            u32 type = (u32)(e >> 12), ofs = (u32)(e & 0xFFFu);
            u64 target = (u64)page_rva + ofs;

            if (type == PE_RELOC_ABS) continue;             /* 填充项 */
            if (target >= size_image) return -32;

            if (type == PE_RELOC_DIR64) {
                u64 v;
                if (target + 8 > size_image) return -32;
                if (pml4) {
                    if (pe_read_from_image(pml4, target, (u8 *)&v, 8) != 0) return -33;
                    v = (u64)((s64)v + delta);
                    if (pe_copy_into_image(pml4, target, (const u8 *)&v, 8) != 0) return -33;
                } else {
                    v = pe_rd64(buf + target);
                    v = (u64)((s64)v + delta);
                    buf[target + 0] = (u8)v;
                    buf[target + 1] = (u8)(v >> 8);
                    buf[target + 2] = (u8)(v >> 16);
                    buf[target + 3] = (u8)(v >> 24);
                    buf[target + 4] = (u8)(v >> 32);
                    buf[target + 5] = (u8)(v >> 40);
                    buf[target + 6] = (u8)(v >> 48);
                    buf[target + 7] = (u8)(v >> 56);
                }
                applied++;
            } else if (type == PE_RELOC_HIGHLOW) {
                u32 v32;
                if (target + 4 > size_image) return -32;
                if (pml4) {
                    if (pe_read_from_image(pml4, target, (u8 *)&v32, 4) != 0) return -33;
                    v32 = (u32)((s64)(s32)v32 + delta);
                    if (pe_copy_into_image(pml4, target, (const u8 *)&v32, 4) != 0) return -33;
                } else {
                    v32 = pe_rd32(buf + target);
                    v32 = (u32)((s64)(s32)v32 + delta);
                    buf[target + 0] = (u8)v32;
                    buf[target + 1] = (u8)(v32 >> 8);
                    buf[target + 2] = (u8)(v32 >> 16);
                    buf[target + 3] = (u8)(v32 >> 24);
                }
                applied++;
            } else {
                klog("pe: unsupported reloc type %u at rva 0x%x", type, (u32)target);
                return -34;
            }
        }
        blocks++;
        pos += block_sz;
    }

    klog("pe: reloc %u blocks, %u entries applied, delta=0x%x%08x",
         blocks, applied, (u32)((u64)delta >> 32), (u32)(u64)delta);
    return applied ? (int)applied : 1;
}

int pe_map_into(u64 *pml4, const u8 *src, u64 file_size,
                u64 *out_entry, u64 *out_image_size, u64 *out_entry_rva)
{
    u32 e_lfanew, opt, size_image, size_headers, entry_rva, num_dirs;
    u64 image_base;
    s64 delta;
    u16 nsect, opt_size, machine;
    u32 i, off;
    int rc;

    if (!pml4 || !src || file_size < 0x40) return -1;
    if (pe_rd16(src) != 0x5A4D) return -2;

    e_lfanew = pe_rd32(src + 0x3C);
    if (e_lfanew < 0x40 || (u64)e_lfanew + 24 > file_size) return -3;
    if (pe_rd32(src + e_lfanew) != 0x00004550) return -4;

    machine  = pe_rd16(src + e_lfanew + 4);
    nsect    = pe_rd16(src + e_lfanew + 6);
    opt_size = pe_rd16(src + e_lfanew + 20);
    opt      = e_lfanew + 24;

    if (machine != PE_MACHINE_AMD64) return -5;
    if (nsect == 0 || nsect > 32) return -6;
    if (opt_size < 112 || (u64)opt + opt_size > file_size) return -7;
    if (pe_rd16(src + opt) != PE_OPT_MAGIC_PE32P) return -8;

    entry_rva    = pe_rd32(src + opt + 16);
    image_base   = pe_rd64(src + opt + 24);
    size_image   = pe_rd32(src + opt + 56);
    size_headers = pe_rd32(src + opt + 60);
    num_dirs     = pe_rd32(src + opt + 108);

    if (size_image == 0 || size_image > PE_MAX_IMAGE) return -10;
    if (entry_rva >= size_image) return -13;

    delta = (s64)PE_IMAGE_VADDR - (s64)image_base;
    klog("pe: map_into size_image=%u bytes entry_rva=0x%x base=0x%x%08x delta=0x%x",
         size_image, entry_rva, (u32)(image_base >> 32), (u32)image_base, (u32)delta);

    /* 1) 整个映像范围按 4KB 页分配并清零（.bss 与页内空洞都在这一步归零） */
    for (off = 0; off < size_image; off += 4096u) {
        void *p = pmm_alloc_page();
        if (!p) return -20;
        memset(p, 0, 4096);
        { int mrc = paging_map_user_4k(pml4, PE_IMAGE_VADDR + off, (u64)p, 0x002u);
          if (mrc != 0) {
            klog("pe: map_4k failed off=0x%x rc=%d", off, mrc);
            pmm_free_page(p);
            return -21;
          } }
    }

    /* 2) 头部 */
    if (size_headers > size_image) size_headers = size_image;
    if (size_headers > file_size) size_headers = (u32)file_size;
    if (size_headers && pe_copy_into_image(pml4, 0, src, size_headers) != 0) return -22;

    /* 3) 各节按 RVA 铺开，raw 之外的尾部已是零（第一步清零保证） */
    for (i = 0; i < nsect; i++) {
        const u8 *sh = src + opt + opt_size + i * PE_SECTION_HDR;
        u32 vsize, va, rawsize, rawptr, copy;

        if ((u64)(sh - src) + PE_SECTION_HDR > file_size) return -11;

        vsize   = pe_rd32(sh + 8);
        va      = pe_rd32(sh + 12);
        rawsize = pe_rd32(sh + 16);
        rawptr  = pe_rd32(sh + 20);

        if (va >= PE_MAX_IMAGE || (u64)va + vsize > PE_MAX_IMAGE) return -12;

        if (rawptr >= file_size || rawsize == 0) continue;
        copy = rawsize;
        if ((u64)rawptr + copy > file_size) copy = (u32)(file_size - rawptr);
        if (copy > vsize) copy = vsize;

        if (pe_copy_into_image(pml4, va, src + rawptr, copy) != 0) return -23;
        klog("pe: section %u va=0x%x copied %u bytes", i, va, copy);
    }

    /* 4) 基址不一致就按 .reloc 搬（Stage1.8.5）。没有重定位表就拒绝，不假装成功。 */
    if (delta != 0) {
        rc = pe_apply_relocs(pml4, NULL, src, file_size, opt, opt_size, nsect,
                             num_dirs, size_image, delta);
        if (rc < 0) return rc;
        if (rc == 1) {
            klog("pe: image_base 0x%x%08x needs move but no .reloc, refuse",
                 (u32)(image_base >> 32), (u32)image_base);
            return -14;
        }
    }

    *out_entry      = PE_IMAGE_VADDR + entry_rva;
    *out_image_size = size_image;
    *out_entry_rva  = entry_rva;
    return 0;
}
