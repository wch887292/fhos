/*
 * fhos-hap.c - HAP 文件骨架级解析实现
 *
 * 署名：
 * - 公司：晋江市虹启智信息咨询工作室
 * - 中心：飞扬研发中心
 * - 负责人：吴赐虹
 *
 * 实现说明（骨架级）：
 *   HAP 包本质是 ZIP 容器。本实现只做最小校验与定位：
 *     1. 校验字节流中存在 ZIP 本地文件头签名 PK\x03\x04
 *     2. 扫描节区，定位第一个名为 config.json 的条目（偏移 + 长度）
 *     3. 从 config.json 内容中粗提取 bundleName / versionName / versionCode
 *     4. 填充 FhosHapInfo（ability 列表与模块数在骨架级填占位值）
 *   不做真实 ZIP 解压，不解析完整 ZIP 中央目录。
 *
 * 目标平台：Debian 12 / Linux x86_64，C99，仅 C 标准库加可选 zlib。
 *
 * 升级说明（可解压提取配置）：
 *   在骨架解析基础上新增 fhos_hap_extract_config：
 *     1. 定位 ZIP 中央目录（EOCD 签名 PK\x05\x06 逆序扫描）
 *     2. 遍历中央目录条目，找到 config.json（兼容根目录与子目录前缀）
 *     3. 存储方式 0（stored）直接拷贝未压缩内容到输出缓冲
 *     4. 存储方式 8（deflate）在编译期检测到 zlib 时调用 uncompress
 *        解压；未启用 zlib 时返回 FHOS_HARMONY_ERR_UNSUPPORTED
 *     5. 输出文本以 NUL 结尾（容量足够时），*out_len 为实际字节数
 *   FhosHapInfo 与 fhos_hap_parse 接口保持不变。
 */

#include "fhos-harmony.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef FHOS_ENABLE_ZLIB
#include <zlib.h>
#endif


/* ZIP 本地文件头签名：PK\x03\x04 */
#define FHOS_ZIP_LOCAL_SIG 0x04034b50u

/* ZIP 本地文件头固定部分大小（签名 4 + 版本 2 + 标志 2 + 压缩方式 2
 * + 时间 2 + 日期 2 + CRC32 4 + 压缩后大小 4 + 未压缩大小 4 + 文件名长 2
 * + 扩展长 2 = 30 字节） */
#define FHOS_ZIP_LOCAL_HEADER_FIXED 30u

/* config.json 文件名 */
#define FHOS_CONFIG_NAME "config.json"

/* 骨架级 ability 占位名 */
#define FHOS_DEFAULT_ABILITY "MainAbility"

/* 骨架级模块数占位值 */
#define FHOS_DEFAULT_MODULE_COUNT 1u

/* ZIP 中央目录条目签名：PK\x01\x02 */
#define FHOS_ZIP_CENTRAL_SIG 0x02014b50u

/* ZIP 中央目录条目固定部分大小（签名 4 + 创建版本 2 + 读取版本 2
 * + 标志 2 + 压缩方式 2 + 时间 2 + 日期 2 + CRC32 4 + 压缩后大小 4
 * + 未压缩大小 4 + 文件名长 2 + 扩展长 2 + 注释长 2 + 磁盘号 2
 * + 本地头偏移 4 = 46 字节） */
#define FHOS_ZIP_CENTRAL_HEADER_FIXED 46u

/* ZIP 中央目录结束记录（EOCD）签名：PK\x05\x06 */
#define FHOS_ZIP_EOCD_SIG 0x06054b50u

/* ZIP EOCD 固定部分大小（签名 4 + 磁盘号 2 + 本磁盘 CD 起始 2
 * + 本磁盘 CD 条目数 2 + CD 总条目数 2 + CD 总长 4 + 注释长 2 = 22） */
#define FHOS_ZIP_EOCD_FIXED 22u

/* ZIP 压缩方式：存储（不压缩） */
#define FHOS_ZIP_METHOD_STORE 0u

/* ZIP 压缩方式：deflate */
#define FHOS_ZIP_METHOD_DEFLATE 8u

/* deflate 缓冲 20% 余量（含 zlib 解压缩头开销 2 字节） */
#define FHOS_DEFLATE_HEADROOM 20u

/* 从字节流中读取小端 16 位无符号整数 */
static unsigned int fhos_read_le16(const unsigned char *p)
{
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8);
}

/* 从字节流中读取小端 32 位无符号整数 */
static unsigned long fhos_read_le32(const unsigned char *p)
{
    return (unsigned long)p[0]
         | ((unsigned long)p[1] << 8)
         | ((unsigned long)p[2] << 16)
         | ((unsigned long)p[3] << 24);
}

/* 判断 data 中是否存在 ZIP 本地文件头签名 */
static int fhos_has_zip_signature(const unsigned char *data, size_t len)
{
    size_t i;

    if (len < 4) {
        return 0;
    }
    for (i = 0; i + 4 <= len; ++i) {
        if (fhos_read_le32(data + i) == FHOS_ZIP_LOCAL_SIG) {
            return 1;
        }
    }
    return 0;
}

/*
 * 在 HAP 字节流中定位第一个 config.json 条目。
 * 成功时通过 out_offset / out_length 返回条目偏移与长度，返回 1；
 * 未找到返回 0。
 */
static int fhos_find_config_entry(const unsigned char *data,
                                   size_t len,
                                   size_t *out_offset,
                                   size_t *out_length)
{
    size_t i;

    for (i = 0; i + FHOS_ZIP_LOCAL_HEADER_FIXED <= len; ++i) {
        unsigned long sig;
        unsigned int name_len;
        unsigned int extra_len;
        unsigned long comp_size;
        size_t name_off;
        size_t data_off;

        sig = fhos_read_le32(data + i);
        if (sig != FHOS_ZIP_LOCAL_SIG) {
            continue;
        }

        name_len = fhos_read_le16(data + i + 26);
        extra_len = fhos_read_le16(data + i + 28);
        comp_size = fhos_read_le32(data + i + 18);
        name_off = i + FHOS_ZIP_LOCAL_HEADER_FIXED;
        data_off = name_off + (size_t)name_len + (size_t)extra_len;

        if (name_off + (size_t)name_len > len) {
            continue;
        }
        if (name_len == (unsigned int)strlen(FHOS_CONFIG_NAME) &&
            memcmp(data + name_off, FHOS_CONFIG_NAME, name_len) == 0) {
            if (data_off + (size_t)comp_size > len) {
                /* 条目数据越界，视为非法 HAP */
                return 0;
            }
            *out_offset = data_off;
            *out_length = (size_t)comp_size;
            return 1;
        }
    }
    return 0;
}

/* 在 config.json 内容中查找 "key" 对应的字符串值（骨架级粗提取） */
static char *fhos_extract_json_string(const char *json,
                                      size_t json_len,
                                      const char *key)
{
    const char *pos = json;
    const char *end = json + json_len;
    size_t key_len = strlen(key);
    char *value = NULL;
    const char *vstart;
    const char *vend;
    size_t vlen;

    while (pos + key_len <= end) {
        const char *found = memchr(pos, '"', (size_t)(end - pos));
        if (found == NULL) {
            break;
        }
        if ((size_t)(end - found) >= key_len + 2 &&
            memcmp(found + 1, key, key_len) == 0 &&
            found[key_len + 1] == '"') {
            /* 找到 "key" 后，跳过冒号与空白，定位字符串值 */
            const char *p = found + key_len + 2;
            while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' ||
                               *p == '\r' || *p == ':')) {
                ++p;
            }
            if (p < end && *p == '"') {
                ++p;
                vstart = p;
                while (p < end && *p != '"') {
                    ++p;
                }
                if (p < end) {
                    vend = p;
                    vlen = (size_t)(vend - vstart);
                    value = (char *)malloc(vlen + 1);
                    if (value != NULL) {
                        memcpy(value, vstart, vlen);
                        value[vlen] = '\0';
                    }
                }
            }
            break;
        }
        pos = found + 1;
    }
    return value;
}

FhosHarmonyResult fhos_hap_parse(const unsigned char *data,
                                 size_t data_len,
                                 FhosHapInfo *out)
{
    FhosHapInfo info;
    size_t config_offset = 0;
    size_t config_length = 0;
    char *config_buf = NULL;
    char *package_name = NULL;
    char *version_name = NULL;
    char *version_code = NULL;
    FhosHarmonyResult rc = FHOS_HARMONY_OK;

    if (data == NULL || data_len == 0 || out == NULL) {
        return FHOS_HARMONY_ERR_INVALID_ARG;
    }

    memset(&info, 0, sizeof(info));

    /* 1. 校验 ZIP 签名 */
    if (!fhos_has_zip_signature(data, data_len)) {
        return FHOS_HARMONY_ERR_BAD_HAP;
    }

    /* 2. 定位第一个 config.json 条目 */
    if (!fhos_find_config_entry(data, data_len, &config_offset,
                                &config_length)) {
        return FHOS_HARMONY_ERR_BAD_HAP;
    }

    /* 3. 读取 config.json 内容（骨架级：仅用于粗提取字段） */
    config_buf = (char *)malloc(config_length + 1);
    if (config_buf == NULL) {
        return FHOS_HARMONY_ERR_NO_MEMORY;
    }
    memcpy(config_buf, data + config_offset, config_length);
    config_buf[config_length] = '\0';

    package_name = fhos_extract_json_string(config_buf, config_length,
                                            "bundleName");
    version_name = fhos_extract_json_string(config_buf, config_length,
                                            "versionName");
    version_code = fhos_extract_json_string(config_buf, config_length,
                                            "versionCode");

    free(config_buf);

    /* 4. 填充 FhosHapInfo */
    info.package_name = package_name;
    info.version_name = version_name;
    info.version_code = version_code;
    info.config_offset = config_offset;
    info.config_length = config_length;
    info.module_count = FHOS_DEFAULT_MODULE_COUNT;

    /* 骨架级：ability 列表填一个占位项 */
    info.abilities = (FhosHapAbility *)malloc(sizeof(FhosHapAbility));
    if (info.abilities == NULL) {
        fhos_hap_info_free(&info);
        return FHOS_HARMONY_ERR_NO_MEMORY;
    }
    memset(info.abilities, 0, sizeof(FhosHapAbility));
    /* 注：strdup 是 POSIX 函数，-std=c99 下隐式声明返回 int 会截断 64 位指针（Linux 实测段错误），
       改用 malloc+strcpy 保持纯 C99。 */
    info.abilities[0].name = (char *)malloc(strlen(FHOS_DEFAULT_ABILITY) + 1);
    if (info.abilities[0].name != NULL) {
        strcpy(info.abilities[0].name, FHOS_DEFAULT_ABILITY);
    }
    if (info.abilities[0].name == NULL) {
        fhos_hap_info_free(&info);
        return FHOS_HARMONY_ERR_NO_MEMORY;
    }
    info.ability_count = 1;

    *out = info;
    return rc;
}

/* 从中央目录条目文件名中判断是否名为 config.json（兼容子目录前缀） */
static int fhos_cd_name_is_config(const unsigned char *name, size_t name_len)
{
    size_t i = name_len;
    static const char base[] = FHOS_CONFIG_NAME;
    const size_t base_len = sizeof(base) - 1u;

    if (name_len < base_len) {
        return 0;
    }
    /* 取最后一个 '/' 之后的部分比对 */
    while (i > 0 && name[i - 1] != (unsigned char)'/') {
        --i;
    }
    if (name_len - i != base_len) {
        return 0;
    }
    return memcmp(name + i, base, base_len) == 0;
}

/*
 * 逆序扫描 EOCD（PK\x05\x06）。ZIP 注释最长 65535 字节，
 * 从末尾往前找最后一个合法的 EOCD 记录。成功返回其偏移，失败返回 len。
 */
static size_t fhos_find_eocd(const unsigned char *data, size_t len)
{
    size_t pos = len;

    if (len < FHOS_ZIP_EOCD_FIXED) {
        return len;
    }
    pos = len - FHOS_ZIP_EOCD_FIXED;
    while (1) {
        if (fhos_read_le32(data + pos) == FHOS_ZIP_EOCD_SIG) {
            unsigned int comment_len = fhos_read_le16(data + pos + 20);
            if (pos + FHOS_ZIP_EOCD_FIXED + (size_t)comment_len == len) {
                return pos;
            }
        }
        if (pos == 0) {
            break;
        }
        --pos;
    }
    return len;
}

FhosHarmonyResult fhos_hap_extract_config(const unsigned char *data,
                                          size_t data_len,
                                          char *out_json,
                                          size_t out_cap,
                                          size_t *out_len)
{
    size_t eocd;
    unsigned long cd_offset;
    unsigned int cd_entries;
    size_t cd_pos;
    unsigned int idx;

    if (data == NULL || data_len == 0 || out_json == NULL || out_cap == 0) {
        return FHOS_HARMONY_ERR_INVALID_ARG;
    }
    if (out_len != NULL) {
        *out_len = 0;
    }

    /* 1. 定位 EOCD */
    eocd = fhos_find_eocd(data, data_len);
    if (eocd == data_len) {
        return FHOS_HARMONY_ERR_BAD_HAP;
    }

    cd_entries = fhos_read_le16(data + eocd + 10);
    cd_offset = fhos_read_le32(data + eocd + 16);
    cd_pos = (size_t)cd_offset;
    if (cd_pos > data_len || cd_entries == 0) {
        return FHOS_HARMONY_ERR_BAD_HAP;
    }

    /* 2. 遍历中央目录 */
    for (idx = 0; idx < cd_entries; ++idx) {
        unsigned long sig;
        unsigned int method;
        unsigned long comp_size;
        unsigned long uncomp_size;
        unsigned int name_len;
        unsigned int extra_len;
        unsigned int comment_len;
        unsigned long local_off;
        const unsigned char *name;
        size_t name_off;
        size_t local_data_off;
        unsigned int local_name_len;
        unsigned int local_extra_len;

        if (cd_pos + FHOS_ZIP_CENTRAL_HEADER_FIXED > data_len) {
            return FHOS_HARMONY_ERR_BAD_HAP;
        }
        sig = fhos_read_le32(data + cd_pos);
        if (sig != FHOS_ZIP_CENTRAL_SIG) {
            return FHOS_HARMONY_ERR_BAD_HAP;
        }

        method = (unsigned int)fhos_read_le16(data + cd_pos + 10);
        comp_size = fhos_read_le32(data + cd_pos + 20);
        uncomp_size = fhos_read_le32(data + cd_pos + 24);
        name_len = (unsigned int)fhos_read_le16(data + cd_pos + 28);
        extra_len = (unsigned int)fhos_read_le16(data + cd_pos + 30);
        comment_len = (unsigned int)fhos_read_le16(data + cd_pos + 32);
        local_off = fhos_read_le32(data + cd_pos + 42);
        name_off = cd_pos + FHOS_ZIP_CENTRAL_HEADER_FIXED;

        if (name_off + (size_t)name_len + extra_len + comment_len > data_len) {
            return FHOS_HARMONY_ERR_BAD_HAP;
        }
        name = data + name_off;

        if (method == FHOS_ZIP_METHOD_STORE &&
            fhos_cd_name_is_config(name, name_len)) {
            /* 用本地头偏移算出实际数据起点 */
            if (local_off + FHOS_ZIP_LOCAL_HEADER_FIXED > data_len ||
                fhos_read_le32(data + local_off) != FHOS_ZIP_LOCAL_SIG) {
                return FHOS_HARMONY_ERR_BAD_HAP;
            }
            local_name_len = (unsigned int)fhos_read_le16(data + local_off + 26);
            local_extra_len = (unsigned int)fhos_read_le16(data + local_off + 28);
            local_data_off = (size_t)local_off + FHOS_ZIP_LOCAL_HEADER_FIXED +
                             local_name_len + local_extra_len;
            if (local_data_off + (size_t)comp_size > data_len) {
                return FHOS_HARMONY_ERR_BAD_HAP;
            }
            /* stored：压缩大小即原文大小 */
            if ((size_t)comp_size + 1u > out_cap) {
                return FHOS_HARMONY_ERR_NO_MEMORY;
            }
            memcpy(out_json, data + local_data_off, (size_t)comp_size);
            out_json[comp_size] = '\0';
            if (out_len != NULL) {
                *out_len = (size_t)comp_size;
            }
            return FHOS_HARMONY_OK;
        }

        if (method == FHOS_ZIP_METHOD_DEFLATE &&
            fhos_cd_name_is_config(name, name_len)) {
#ifdef FHOS_ENABLE_ZLIB
            uLongf dest_len = (uLongf)(out_cap - 1u);
            if (uncompress((Bytef *)out_json, &dest_len,
                           (const Bytef *)(data + (size_t)local_off),
                           (uLong)comp_size) != Z_OK) {
                return FHOS_HARMONY_ERR_INTERNAL;
            }
            out_json[dest_len] = '\0';
            if (out_len != NULL) {
                *out_len = (size_t)dest_len;
            }
            return FHOS_HARMONY_OK;
#else
            (void)uncomp_size;
            return FHOS_HARMONY_ERR_UNSUPPORTED;
#endif
        }

        cd_pos = name_off + (size_t)name_len + extra_len + comment_len;
    }

    return FHOS_HARMONY_ERR_NOT_FOUND;
}

void fhos_hap_info_free(FhosHapInfo *info)
{
    size_t i;

    if (info == NULL) {
        return;
    }
    free(info->package_name);
    free(info->version_name);
    free(info->version_code);
    if (info->abilities != NULL) {
        for (i = 0; i < info->ability_count; ++i) {
            free(info->abilities[i].name);
            free(info->abilities[i].type);
        }
        free(info->abilities);
    }
    memset(info, 0, sizeof(*info));
}