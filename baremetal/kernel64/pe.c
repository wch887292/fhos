/* ============================================================
 * PE32+ 装载器（Stage1.7）
 *
 * 解析顺序：DOS 头 MZ / e_lfanew -> "PE\0\0" -> COFF 头（Machine
 * 必须是 AMD64）-> 可选头（Magic 必须 0x20B）-> 节表。
 * 然后把每个节按 VirtualAddress 搬到映像页，raw 之外的尾部清零（.bss 语义）。
 *
 * 检查项都对应真实的装载器职责，不是装饰：
 *   - 映像大小必须装得进一个 2MB 用户页
 *   - ImageBase 必须等于 PE_IMAGE_VADDR（我们不做重定位）
 *   - 节区间不得越过映像上限，节数据不得越过文件末尾
 * ============================================================ */

#include "pe.h"

#define PE_OPT_MAGIC_PE32P 0x20Bu
#define PE_MACHINE_AMD64   0x8664u
#define PE_SECTION_HDR     40u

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
    u16 nsect, opt_size, machine;
    u32 i;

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

    if (image_base != PE_IMAGE_VADDR) return -9;            /* 不做重定位 */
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
        memcpy((u8 *)(u64)pa + within, src, n);

        src    += n;
        len    -= n;
        va_off += n;
    }
    return 0;
}

int pe_map_into(u64 *pml4, const u8 *src, u64 file_size,
                u64 *out_entry, u64 *out_image_size, u64 *out_entry_rva)
{
    u32 e_lfanew, opt, size_image, size_headers, entry_rva;
    u64 image_base;
    u16 nsect, opt_size, machine;
    u32 i, off;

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

    if (image_base != PE_IMAGE_VADDR) return -9;
    if (size_image == 0 || size_image > PE_MAX_IMAGE) return -10;
    if (entry_rva >= size_image) return -13;

    klog("pe: map_into size_image=%u bytes entry_rva=0x%x", size_image, entry_rva);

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

    *out_entry      = PE_IMAGE_VADDR + entry_rva;
    *out_image_size = size_image;
    *out_entry_rva  = entry_rva;
    return 0;
}
