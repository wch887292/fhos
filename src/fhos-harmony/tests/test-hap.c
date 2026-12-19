/*
 * test-hap.c - fhos_hap_parse 单元测试
 *
 * 署名：
 * - 公司：晋江市虹启智信息咨询工作室
 * - 中心：飞扬研发中心
 * - 负责人：吴赐虹
 *
 * 使用标准 assert 验证 HAP 解析：
 *   1. 构造最小伪 HAP 字节数组（若干节区含 PK\x03\x04 魔数与一段伪
 *      config.json），验证 fhos_hap_parse 成功且包名字段非空
 *   2. 喂一个无 ZIP 签名的字节流，验证返回 FHOS_HARMONY_ERR_BAD_HAP
 *
 * 目标平台：Debian 12 / Linux x86_64，C99，仅标准库。
 */

#include "fhos-harmony.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

/* 小端写入 16 位无符号整数 */
static void put_le16(unsigned char *p, unsigned int v)
{
    p[0] = (unsigned char)(v & 0xffu);
    p[1] = (unsigned char)((v >> 8) & 0xffu);
}

/* 小端写入 32 位无符号整数 */
static void put_le32(unsigned char *p, unsigned long v)
{
    p[0] = (unsigned char)(v & 0xfful);
    p[1] = (unsigned char)((v >> 8) & 0xfful);
    p[2] = (unsigned char)((v >> 16) & 0xfful);
    p[3] = (unsigned char)((v >> 24) & 0xfful);
}

/*
 * 构造一个 ZIP 本地文件头节区。
 * 返回写入的字节数。
 */
static size_t build_local_entry(unsigned char *buf,
                                const char *name,
                                const unsigned char *content,
                                size_t content_len)
{
    size_t name_len = strlen(name);
    size_t off = 0;

    /* 本地文件头签名 PK\x03\x04 */
    put_le32(buf + off, 0x04034b50u);
    off += 4;
    /* 版本 20 */
    put_le16(buf + off, 20);
    off += 2;
    /* 通用标志 0 */
    put_le16(buf + off, 0);
    off += 2;
    /* 压缩方式 0（存储） */
    put_le16(buf + off, 0);
    off += 2;
    /* 修改时间 0 */
    put_le16(buf + off, 0);
    off += 2;
    /* 修改日期 0 */
    put_le16(buf + off, 0);
    off += 2;
    /* CRC32 0（骨架级不校验） */
    put_le32(buf + off, 0);
    off += 4;
    /* 压缩后大小 = 内容长度 */
    put_le32(buf + off, (unsigned long)content_len);
    off += 4;
    /* 未压缩大小 = 内容长度 */
    put_le32(buf + off, (unsigned long)content_len);
    off += 4;
    /* 文件名长度 */
    put_le16(buf + off, (unsigned int)name_len);
    off += 2;
    /* 扩展字段长度 0 */
    put_le16(buf + off, 0);
    off += 2;
    /* 文件名 */
    memcpy(buf + off, name, name_len);
    off += name_len;
    /* 文件内容 */
    if (content_len > 0) {
        memcpy(buf + off, content, content_len);
        off += content_len;
    }
    return off;
}

/* 测试 1：合法伪 HAP 应解析成功且包名非空 */
static void test_valid_hap(void)
{
    static const char config_json[] =
        "{ \"app\": { \"bundleName\": \"com.example.demo\","
        " \"versionName\": \"1.0.0\", \"versionCode\": \"1\" },"
        " \"module\": { \"abilities\": [ { \"name\": \"MainAbility\" } ] } }";
    static const char other_txt[] = "hello from fhos-harmony";
    unsigned char hap[1024];
    size_t hap_len = 0;
    FhosHapInfo info;
    FhosHarmonyResult rc;

    memset(hap, 0, sizeof(hap));

    /* 第一个节区：config.json */
    hap_len += build_local_entry(hap + hap_len, "config.json",
                                 (const unsigned char *)config_json,
                                 sizeof(config_json) - 1);
    /* 第二个节区：普通文本文件 */
    hap_len += build_local_entry(hap + hap_len, "assets/hello.txt",
                                 (const unsigned char *)other_txt,
                                 sizeof(other_txt) - 1);

    memset(&info, 0, sizeof(info));
    rc = fhos_hap_parse(hap, hap_len, &info);
    assert(rc == FHOS_HARMONY_OK);
    assert(info.package_name != NULL);
    assert(strlen(info.package_name) > 0);
    assert(strcmp(info.package_name, "com.example.demo") == 0);
    assert(info.version_name != NULL);
    assert(strcmp(info.version_name, "1.0.0") == 0);
    assert(info.config_offset > 0);
    assert(info.config_length == sizeof(config_json) - 1);
    assert(info.module_count > 0);

    fhos_hap_info_free(&info);
    assert(info.package_name == NULL);
    assert(info.abilities == NULL);
    assert(info.ability_count == 0);
}

/* 测试 2：无 ZIP 签名的字节流应返回 BAD_HAP */
static void test_bad_hap(void)
{
    static const unsigned char garbage[] = {
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
        0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f
    };
    FhosHapInfo info;
    FhosHarmonyResult rc;

    memset(&info, 0, sizeof(info));
    rc = fhos_hap_parse(garbage, sizeof(garbage), &info);
    assert(rc == FHOS_HARMONY_ERR_BAD_HAP);
    assert(info.package_name == NULL);
    assert(info.abilities == NULL);
}

/* 测试 3：空参数应返回 INVALID_ARG */
static void test_invalid_arg(void)
{
    FhosHapInfo info;
    FhosHarmonyResult rc;

    memset(&info, 0, sizeof(info));
    rc = fhos_hap_parse(NULL, 0, &info);
    assert(rc == FHOS_HARMONY_ERR_INVALID_ARG);
}

/*
 * 构造一个完整的 ZIP（本地头 + 中央目录 + EOCD），内含一个
 * stored 方式的 config.json。返回总字节数。
 */
static size_t build_zip_with_config(unsigned char *buf,
                                    const char *config_json,
                                    size_t config_len)
{
    static const char name[] = "config.json";
    size_t name_len = sizeof(name) - 1u;
    size_t off = 0;
    size_t local_off;
    size_t cd_off;
    size_t cd_start = 0;

    local_off = 0;
    off += build_local_entry(buf + off, name,
                             (const unsigned char *)config_json, config_len);

    /* 中央目录条目：签名 PK\x01\x02 + 46 字节固定部分 + 文件名 */
    cd_start = off;
    put_le32(buf + off, 0x02014b50u); off += 4;  /* 签名 */
    put_le16(buf + off, 20); off += 2;           /* 生成版本 */
    put_le16(buf + off, 20); off += 2;           /* 读取版本 */
    put_le16(buf + off, 0); off += 2;            /* 标志 */
    put_le16(buf + off, 0); off += 2;            /* 压缩方式 stored */
    put_le16(buf + off, 0); off += 2;            /* 时间 */
    put_le16(buf + off, 0); off += 2;            /* 日期 */
    put_le32(buf + off, 0); off += 4;            /* CRC32 */
    put_le32(buf + off, (unsigned long)config_len); off += 4;  /* 压缩大小 */
    put_le32(buf + off, (unsigned long)config_len); off += 4;  /* 原始大小 */
    put_le16(buf + off, (unsigned int)name_len); off += 2;     /* 文件名长 */
    put_le16(buf + off, 0); off += 2;            /* 扩展长 */
    put_le16(buf + off, 0); off += 2;            /* 注释长 */
    put_le16(buf + off, 0); off += 2;            /* 磁盘号 */
    put_le16(buf + off, 0); off += 2;            /* 内部属性 */
    put_le32(buf + off, 0); off += 4;            /* 外部属性 */
    put_le32(buf + off, (unsigned long)local_off); off += 4;   /* 本地头偏移 */
    memcpy(buf + off, name, name_len); off += name_len;

    cd_off = cd_start;

    /* EOCD：签名 PK\x05\x06 + 22 字节固定部分 */
    put_le32(buf + off, 0x06054b50u); off += 4;  /* 签名 */
    put_le16(buf + off, 0); off += 2;            /* 磁盘号 */
    put_le16(buf + off, 0); off += 2;            /* CD 起始磁盘 */
    put_le16(buf + off, 1); off += 2;            /* 本盘条目数 */
    put_le16(buf + off, 1); off += 2;            /* 总条目数 */
    put_le32(buf + off, (unsigned long)(off - cd_off + 46u)); off += 4; /* CD 大小（回填近似，见下修正） */
    put_le32(buf + off, (unsigned long)cd_off); off += 4;      /* CD 偏移 */
    put_le16(buf + off, 0); off += 2;            /* 注释长 */

    /* 修正 CD 大小字段：EOCD 起始前的 CD 字节数 */
    {
        size_t eocd_off = cd_off + 46u + name_len;
        size_t cd_size = eocd_off - cd_off;
        put_le32(buf + eocd_off + 12, (unsigned long)cd_size);
    }
    return off;
}

/* 测试 4：从完整 ZIP 中解压提取 config.json（stored 方式） */
static void test_extract_config(void)
{
    static const char config_json[] =
        "{ \"app\": { \"bundleName\": \"com.harmony.demo\","
        " \"versionName\": \"2.0.0\" } }";
    unsigned char hap[2048];
    size_t hap_len;
    char out[512];
    size_t out_len = 0;
    FhosHarmonyResult rc;

    memset(hap, 0, sizeof(hap));
    hap_len = build_zip_with_config(hap, config_json, sizeof(config_json) - 1u);

    rc = fhos_hap_extract_config(hap, hap_len, out, sizeof(out), &out_len);
    assert(rc == FHOS_HARMONY_OK);
    assert(out_len == sizeof(config_json) - 1u);
    assert(strcmp(out, config_json) == 0);
    assert(strstr(out, "com.harmony.demo") != NULL);
}

/* 测试 5：输出缓冲不足应返回 NO_MEMORY */
static void test_extract_small_buffer(void)
{
    static const char config_json[] = "{\"bundleName\":\"com.long.package\"}";
    unsigned char hap[2048];
    size_t hap_len;
    char out[4];
    FhosHarmonyResult rc;

    memset(hap, 0, sizeof(hap));
    hap_len = build_zip_with_config(hap, config_json, sizeof(config_json) - 1u);

    rc = fhos_hap_extract_config(hap, hap_len, out, sizeof(out), NULL);
    assert(rc == FHOS_HARMONY_ERR_NO_MEMORY);
}

/* 测试 6：无 EOCD 的字节流应返回 BAD_HAP */
static void test_extract_bad_hap(void)
{
    static const char config_json[] = "{}";
    unsigned char hap[2048];
    size_t local_len;
    char out[64];
    FhosHarmonyResult rc;

    memset(hap, 0, sizeof(hap));
    /* 只有本地头，没有中央目录与 EOCD */
    local_len = build_local_entry(hap, "config.json",
                                  (const unsigned char *)config_json,
                                  sizeof(config_json) - 1u);
    rc = fhos_hap_extract_config(hap, local_len, out, sizeof(out), NULL);
    assert(rc == FHOS_HARMONY_ERR_BAD_HAP);
}

int main(void)
{
    test_valid_hap();
    test_bad_hap();
    test_invalid_arg();
    test_extract_config();
    test_extract_small_buffer();
    test_extract_bad_hap();
    printf("test-hap: 全部断言通过\n");
    return 0;
}