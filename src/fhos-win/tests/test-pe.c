/*
 * test-pe.c - fhos_pe_parse 单元测试
 *
 * 署名：
 * - 公司：晋江市虹启智信息咨询工作室
 * - 中心：飞扬研发中心
 * - 负责人：吴赐虹
 *
 * 构造最小合法 PE 字节数组，验证 fhos_pe_parse 成功解析且
 * machine / section_count 正确；再喂入损坏头，验证返回
 * FHOS_WIN_ERR_BAD_PE。目标平台：Debian 12 / Linux x86_64，C99。
 */

#include "fhos-win.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* 小端写入辅助 */
static void put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
}

static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

static void put_u64(uint8_t *p, uint64_t v); /* 前向声明 */

/* 构造最小合法 PE：DOS 头 + PE 签名 + IMAGE_FILE_HEADER + 可选头 + 2 个节 */
static void build_min_pe(uint8_t *buf, size_t buf_size, size_t *out_size)
{
    size_t pe_offset = 0x40;
    size_t opt_offset = pe_offset + 4 + 20; /* PE 签名 + IMAGE_FILE_HEADER */
    size_t section_offset = opt_offset + 96; /* 可选头 96 字节 */
    size_t total = section_offset + 2 * 40;  /* 2 个节表项 */

    memset(buf, 0, buf_size);

    /* DOS 头 */
    buf[0] = 'M';
    buf[1] = 'Z';
    put_u32(buf + 0x3C, (uint32_t)pe_offset);

    /* PE 签名 */
    buf[pe_offset] = 'P';
    buf[pe_offset + 1] = 'E';
    buf[pe_offset + 2] = 0;
    buf[pe_offset + 3] = 0;

    /* IMAGE_FILE_HEADER */
    /* IFILE 起点 = pe_offset + 4，字段偏移相对 IFILE 起点 */
    put_u16(buf + pe_offset + 4 + 0, 0x8664);      /* machine = AMD64 */
    put_u16(buf + pe_offset + 4 + 2, 2);           /* section_count = 2 */
    put_u16(buf + pe_offset + 4 + 16, 96);         /* SizeOfOptionalHeader */
    put_u16(buf + pe_offset + 4 + 18, 0x0022);    /* Characteristics */

    /* 可选头（PE32+ 风格，仅填入口点与镜像基址） */
    put_u16(buf + opt_offset, 0x020B);         /* PE32+ magic */
    put_u32(buf + opt_offset + 16, 0x1000);    /* AddressOfEntryPoint */
    put_u64(buf + opt_offset + 24, 0x140000000ULL); /* ImageBase */

    /* 节表：.text 与 .data */
    memcpy(buf + section_offset, ".text", 5);
    put_u32(buf + section_offset + 8, 0x200);   /* virtual_size */
    put_u32(buf + section_offset + 12, 0x1000); /* virtual_address */
    put_u32(buf + section_offset + 16, 0x200);  /* raw_size */
    put_u32(buf + section_offset + 20, 0x200);  /* raw_offset */
    put_u32(buf + section_offset + 36, 0x60000020); /* characteristics */

    memcpy(buf + section_offset + 40, ".data", 5);
    put_u32(buf + section_offset + 40 + 8, 0x100);
    put_u32(buf + section_offset + 40 + 12, 0x2000);
    put_u32(buf + section_offset + 40 + 16, 0x100);
    put_u32(buf + section_offset + 40 + 20, 0x400);
    put_u32(buf + section_offset + 40 + 36, 0xC0000040);

    *out_size = total;
}

/* 辅助：写入 64 位小端整数 */
static void put_u64(uint8_t *p, uint64_t v)
{
    size_t i;
    for (i = 0; i < 8; i++) {
        p[i] = (uint8_t)((v >> (8 * i)) & 0xFF);
    }
}

int main(void)
{
    uint8_t buf[512];
    size_t size;
    FhosPeImage image;
    FhosWinResult r;

    /* 1. 最小合法 PE：解析成功，machine/section_count 正确 */
    build_min_pe(buf, sizeof(buf), &size);
    r = fhos_pe_parse(buf, size, &image);
    assert(r == FHOS_WIN_OK);
    assert(image.machine == 0x8664);
    assert(image.section_count == 2);
    assert(image.entry_point == 0x1000);
    assert(image.image_base == 0x140000000ULL);
    assert(image.sections != NULL);
    assert(strcmp(image.sections[0].name, ".text") == 0);
    assert(image.sections[0].virtual_address == 0x1000);
    assert(strcmp(image.sections[1].name, ".data") == 0);
    assert(image.sections[1].virtual_address == 0x2000);
    fhos_pe_image_free(&image);
    assert(image.sections == NULL);
    assert(image.section_count == 0);

    /* 2. 坏 MZ 签名 */
    build_min_pe(buf, sizeof(buf), &size);
    buf[0] = 'X';
    r = fhos_pe_parse(buf, size, &image);
    assert(r == FHOS_WIN_ERR_BAD_PE);

    /* 3. 坏 e_lfanew 偏移（越界） */
    build_min_pe(buf, sizeof(buf), &size);
    put_u32(buf + 0x3C, 0xFFFFFFF0U);
    r = fhos_pe_parse(buf, size, &image);
    assert(r == FHOS_WIN_ERR_BAD_PE);

    /* 4. 坏 PE 签名 */
    build_min_pe(buf, sizeof(buf), &size);
    buf[0x40] = 'p';
    r = fhos_pe_parse(buf, size, &image);
    assert(r == FHOS_WIN_ERR_BAD_PE);

    /* 5. 节表越界（size 截断） */
    build_min_pe(buf, sizeof(buf), &size);
    r = fhos_pe_parse(buf, size - 1, &image);
    assert(r == FHOS_WIN_ERR_BAD_PE);

    /* 6. 空指针参数 */
    r = fhos_pe_parse(NULL, 0, &image);
    assert(r == FHOS_WIN_ERR_INVALID_ARG);
    r = fhos_pe_parse(buf, size, NULL);
    assert(r == FHOS_WIN_ERR_INVALID_ARG);

    printf("test-pe: all assertions passed\n");
    return 0;
}