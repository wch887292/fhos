/*
 * fhos-pe.c - PE 文件解析核心实现
 *
 * 署名：
 * - 公司：晋江市虹启智信息咨询工作室
 * - 中心：飞扬研发中心
 * - 负责人：吴赐虹
 *
 * 本文件实现 fhos_pe_parse 与 fhos_pe_image_free。
 * fhos_pe_parse 对内存中的 PE 字节流做边界校验并解析：
 *   MZ 签名 -> e_lfanew -> PE 签名 -> IMAGE_FILE_HEADER ->
 *   可选头 -> 节表，任何越界或签名不符均返回 FHOS_WIN_ERR_BAD_PE。
 * 目标平台：Debian 12 (bookworm) / Linux x86_64，C99。
 */

#include "fhos-win.h"

#include <stdlib.h>
#include <string.h>

/* DOS 头 MZ 签名 */
#define FHOS_PE_DOS_SIGNATURE 0x5A4D /* 'MZ' */

/* PE 签名 "PE\0\0"（小端读作 0x00004550） */
#define FHOS_PE_NT_SIGNATURE 0x00004550U

/* IMAGE_FILE_HEADER 中可选头大小字段的偏移（相对 PE 签名之后） */
#define FHOS_PE_FILE_HEADER_SIZE 20
#define FHOS_PE_OPTIONAL_HEADER_SIZE_OFFSET 16

/* 节表项大小 */
#define FHOS_PE_SECTION_HEADER_SIZE 40

/* 节名称长度（不含 NUL） */
#define FHOS_PE_SECTION_NAME_LEN 8

/* 读取小端 16 位无符号整数 */
static uint16_t fhos_pe_read_u16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

/* 读取小端 32 位无符号整数 */
static uint32_t fhos_pe_read_u32(const uint8_t *p)
{
    return (uint32_t)p[0]
         | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16)
         | ((uint32_t)p[3] << 24);
}

/* 读取小端 64 位无符号整数 */
static uint64_t fhos_pe_read_u64(const uint8_t *p)
{
    uint64_t v = 0;
    size_t i;
    for (i = 0; i < 8; ++i)
        v |= ((uint64_t)p[i]) << (8 * i);
    return v;
}

/* 可选头 magic（PE32 与 PE32+ 偏移不同，需分支处理） */
#define FHOS_PE_OPT_MAGIC_PE32  0x010B
#define FHOS_PE_OPT_MAGIC_PE32P 0x020B
/* 可选头中入口点偏移（PE32 与 PE32+ 均在 16） */
#define FHOS_PE_OPT_ENTRY_POINT_OFFSET 16
/* 可选头中镜像基址偏移：PE32=28(32位)，PE32+=24(64位) */
#define FHOS_PE_OPT_IMAGE_BASE_PE32  28
#define FHOS_PE_OPT_IMAGE_BASE_PE32P 24

FhosWinResult fhos_pe_parse(const uint8_t *data, size_t size,
                            FhosPeImage *image)
{
    uint32_t pe_offset;
    uint32_t opt_size;
    uint32_t section_table_offset;
    uint32_t i;
    const uint8_t *p;
    FhosPeSection *sections;

    if (data == NULL || image == NULL) {
        return FHOS_WIN_ERR_INVALID_ARG;
    }

    /* 清空输出结构，避免残留指针 */
    memset(image, 0, sizeof(*image));

    /* 1. 校验 MZ 签名与 e_lfanew 偏移 */
    if (size < 0x40) {
        return FHOS_WIN_ERR_BAD_PE;
    }
    if (fhos_pe_read_u16(data) != FHOS_PE_DOS_SIGNATURE) {
        return FHOS_WIN_ERR_BAD_PE;
    }
    pe_offset = fhos_pe_read_u32(data + 0x3C);
    if (pe_offset == 0 || pe_offset > size - 4) {
        return FHOS_WIN_ERR_BAD_PE;
    }

    /* 2. 校验 PE 签名 "PE\0\0" */
    if (fhos_pe_read_u32(data + pe_offset) != FHOS_PE_NT_SIGNATURE) {
        return FHOS_WIN_ERR_BAD_PE;
    }

    /* 3. 解析 IMAGE_FILE_HEADER */
    p = data + pe_offset + 4;
    if ((size_t)(p - data) + FHOS_PE_FILE_HEADER_SIZE > size) {
        return FHOS_WIN_ERR_BAD_PE;
    }
    image->machine = fhos_pe_read_u16(p);
    image->section_count = fhos_pe_read_u16(p + 2);
    opt_size = fhos_pe_read_u16(p + FHOS_PE_OPTIONAL_HEADER_SIZE_OFFSET);

    /* 可选头大小至少为 2 字节（Magic），且必须落在文件内 */
    if (opt_size < 2) {
        return FHOS_WIN_ERR_BAD_PE;
    }

    /* 4. 解析可选头中的入口点与镜像基址 */
    p = data + pe_offset + 4 + FHOS_PE_FILE_HEADER_SIZE;
    if ((size_t)(p - data) + opt_size > size) {
        return FHOS_WIN_ERR_BAD_PE;
    }
    if (opt_size >= FHOS_PE_OPT_ENTRY_POINT_OFFSET + 4) {
        image->entry_point =
            fhos_pe_read_u32(p + FHOS_PE_OPT_ENTRY_POINT_OFFSET);
    }
    /* 镜像基址偏移与宽度取决于 magic：PE32+ 在 24 处读 64 位，PE32 在 28 处读 32 位 */
    if (fhos_pe_read_u16(p) == FHOS_PE_OPT_MAGIC_PE32P) {
        if (opt_size >= FHOS_PE_OPT_IMAGE_BASE_PE32P + 8)
            image->image_base = fhos_pe_read_u64(p + FHOS_PE_OPT_IMAGE_BASE_PE32P);
    } else {
        if (opt_size >= FHOS_PE_OPT_IMAGE_BASE_PE32 + 4)
            image->image_base = fhos_pe_read_u32(p + FHOS_PE_OPT_IMAGE_BASE_PE32);
    }

    /* 5. 解析节表 */
    if (image->section_count == 0) {
        image->sections = NULL;
        return FHOS_WIN_OK;
    }

    section_table_offset = (uint32_t)(p - data) + opt_size;
    if ((uint64_t)section_table_offset +
            (uint64_t)image->section_count * FHOS_PE_SECTION_HEADER_SIZE >
        size) {
        return FHOS_WIN_ERR_BAD_PE;
    }

    sections = (FhosPeSection *)calloc((size_t)image->section_count,
                                      sizeof(FhosPeSection));
    if (sections == NULL) {
        return FHOS_WIN_ERR_NO_MEMORY;
    }

    for (i = 0; i < image->section_count; i++) {
        const uint8_t *sec = data + section_table_offset +
                            (size_t)i * FHOS_PE_SECTION_HEADER_SIZE;
        FhosPeSection *out = &sections[i];

        memcpy(out->name, sec, FHOS_PE_SECTION_NAME_LEN);
        out->name[FHOS_PE_SECTION_NAME_LEN] = '\0';
        out->virtual_size = fhos_pe_read_u32(sec + 8);
        out->virtual_address = fhos_pe_read_u32(sec + 12);
        out->raw_size = fhos_pe_read_u32(sec + 16);
        out->raw_offset = fhos_pe_read_u32(sec + 20);
        out->characteristics = fhos_pe_read_u32(sec + 36);
    }

    image->sections = sections;
    return FHOS_WIN_OK;
}

void fhos_pe_image_free(FhosPeImage *image)
{
    if (image == NULL) {
        return;
    }
    free(image->sections);
    image->sections = NULL;
    image->section_count = 0;
}