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
