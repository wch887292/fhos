/* ============================================================
 * FAT32 只读解析（卷 BPB / 目录项 / 簇链）
 * - 纯字节解析，核心函数可对内存缓冲操作，便于离线校验
 * - 扇区读取走 blk.c（后端 AHCI）
 *
 * 约束（硬件驱动接通后按这些约束做了加固）：
 *   1. 只接受 512 字节扇区；簇按扇区逐个读，不使用整簇缓冲，
 *      避免把小缓冲当成整簇用导致的栈溢出。
 *   2. 挂载时校验 BPB 合法性，非 FAT32（GPT/NTFS 等）直接拒绝，
 *      不把垃圾数据当文件系统解析。
 * ============================================================ */

#include "vfs.h"

struct fat32_vol {
    u16 bps;                /* 字节/扇区 */
    u8  spc;                /* 扇区/簇 */
    u16 reserved;
    u8  num_fats;
    u32 fat_size;           /* 单个 FAT 扇区数 */
    u32 root_cluster;
    u32 first_fat_sector;
    u32 first_data_sector;
    int mounted;
};

static struct fat32_vol vol;

#define FAT_EOC 0x0FFFFFFFu

static u16 rd16(const u8 *p) { return (u16)(p[0] | (p[1] << 8)); }
static u32 rd32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

/* 从 BPB 缓冲解析卷参数（不依赖块设备）
 * 返回 0 成功；负数为拒绝原因，调用方可据此打印诊断 */
int fat32_parse_bpb(const u8 *bpb, struct fat32_vol *v)
{
    v->bps       = rd16(bpb + 0x0B);
    v->spc       = bpb[0x0D];
    v->reserved  = rd16(bpb + 0x0E);
    v->num_fats  = bpb[0x10];
    v->fat_size  = rd32(bpb + 0x24);
    /* BPB_RootClus 位于 0x2C（offset 44）。曾经误读 0x30（BPB_FSInfo），
     * 把一个扇区号当成簇号，mount 居然还能"成功"，直到 ls 才炸出来。 */
    v->root_cluster = rd32(bpb + 0x2C);
    v->mounted = 0;

    /* 引导扇区签名 */
    if (bpb[510] != 0x55 || bpb[511] != 0xAA) return -8;
    /* 只支持 512 字节扇区（驱动与缓冲都按此假设） */
    if (v->bps != 512) return -2;
    if (v->spc == 0 || v->spc > 128) return -3;
    if (v->num_fats == 0 || v->num_fats > 2) return -4;
    if (v->fat_size == 0) return -5;
    if (v->reserved == 0) return -6;
    /* FAT12/16 此字段为 0；FAT32 必须 >= 2 */
    if (v->root_cluster < 2) return -7;
    /* 根目录簇号必须落在数据区内，否则就是读错了字段或 BPB 被破坏 */
    if (v->root_cluster > 0x0FFFFFF6u) return -9;

    v->first_fat_sector  = v->reserved;
    v->first_data_sector = v->reserved + v->num_fats * v->fat_size;
    v->mounted = 1;
    return 0;
}

int fat32_mount(void)
{
    u8 bpb[512];
    int rc;

    if (blk_read(0, bpb, 1) != 0) return -1;
    rc = fat32_parse_bpb(bpb, &vol);
    return rc;
}

u32 fat32_root_cluster(void)
{
    return vol.root_cluster;
}

int fat32_mounted(void)
{
    return vol.mounted;
}

/* 目录项 8.3 名 -> 点分短名（如 "README.TXT"） */
static void entry_name(const u8 *e, char *out, u32 outsz)
{
    u32 i, n = 0;
    int has_ext = 0;

    for (i = 0; i < 8 && e[i] != ' '; i++)
        if (n < outsz - 1) out[n++] = e[i];
    for (i = 8; i < 11 && e[i] != ' '; i++)
        has_ext = 1;
    if (has_ext && n < outsz - 1) out[n++] = '.';
    for (i = 8; i < 11 && e[i] != ' '; i++)
        if (n < outsz - 1) out[n++] = e[i];
    out[n] = 0;
}

/* 在单个扇区的目录项中按名查找。
 * 返回 0=找到，1=本扇区无匹配可继续，2=目录结束（0x00 项） */
static int dir_find_in_buf(const u8 *buf, u32 bufsz, const char *name,
                           struct vnode *out)
{
    for (u32 i = 0; i + 32 <= bufsz; i += 32) {
        const u8 *e = buf + i;
        if (e[0] == 0x00) return 2;             /* 目录结束 */
        if (e[0] == 0xE5) continue;             /* 已删除 */
        if ((e[0x0B] & 0x0F) == 0x0F) continue; /* 长名项跳过 */

        char en[VFS_NAME_MAX];
        entry_name(e, en, sizeof(en));
        if (strcmp(en, name) != 0) continue;

        /* FAT 目录项布局（offset 44/48）：
         *   0x14 高 16 位簇号，0x1A 低 16 位簇号，0x1C 文件大小
         * 曾经把 0x18 当低簇号、把 0x1A 当大小，导致 cat 读到 0 字节。 */
        out->start_cluster = rd16(e + 0x1A) | ((u32)rd16(e + 0x14) << 16);
        out->size          = rd32(e + 0x1C);
        out->type          = (e[0x0B] & 0x10) ? VNODE_DIR : VNODE_FILE;
        u64 n = strlen(name);
        if (n >= VFS_NAME_MAX) n = VFS_NAME_MAX - 1;
        memcpy(out->name, name, n);
        out->name[n] = 0;
        return 0;
    }
    return 1;
}

/* 读 FAT 表项，返回下一簇号 */
static u32 fat_next_cluster(u32 cluster)
{
    u32 entries_per_sec, fat_sec, off;
    u8 fat[512];

    if (cluster < 2) return FAT_EOC;
    entries_per_sec = vol.bps / 4;
    if (entries_per_sec == 0) return FAT_EOC;

    fat_sec = vol.first_fat_sector + cluster / entries_per_sec;
    off = (cluster % entries_per_sec) * 4;
    if (off + 4 > sizeof(fat)) return FAT_EOC;   /* 缓冲边界保护 */

    if (blk_read(fat_sec, fat, 1) != 0) return FAT_EOC;
    return rd32(fat + off) & 0x0FFFFFFF;
}

/* 在目录簇链中按名查找文件/目录
 * 按扇区逐段扫描：每个目录项 32 字节、扇区 512 字节，
 * 512 % 32 == 0，因此目录项不会跨扇区，可安全按扇区处理。 */
int fat32_lookup(u32 dir_cluster, const char *name, struct vnode *out)
{
    u8 secbuf[512];
    u32 c = dir_cluster;

    if (!vol.mounted) return -1;

    while (c >= 2 && c < FAT_EOC) {
        u32 base = vol.first_data_sector + (c - 2) * vol.spc;
        for (u32 s = 0; s < vol.spc; s++) {
            int r;
            if (blk_read(base + s, secbuf, 1) != 0) return -1;
            r = dir_find_in_buf(secbuf, sizeof(secbuf), name, out);
            if (r == 0) {
                out->parent_cluster = dir_cluster;
                return 0;
            }
            if (r == 2) return -1;              /* 目录结束，未找到 */
        }
        c = fat_next_cluster(c);
    }
    return -1;
}

/* 从文件 offset 处读取至多 len 字节，返回实际读到字节数 */
u32 fat32_read(struct vnode *node, u64 offset, void *buf, u32 len)
{
    u8 secbuf[512];
    u32 c;
    u64 cluster_size, cluster_off, pos;
    u32 done = 0;

    if (!vol.mounted || !node) return 0;
    if (offset >= node->size) return 0;
    if (offset + len > node->size) len = (u32)(node->size - offset);

    cluster_size = (u64)vol.spc * vol.bps;
    cluster_off  = offset / cluster_size;
    pos          = offset % cluster_size;

    c = node->start_cluster;
    for (u64 k = 0; k < cluster_off && c >= 2 && c < FAT_EOC; k++)
        c = fat_next_cluster(c);

    while (done < len && c >= 2 && c < FAT_EOC) {
        u32 base   = vol.first_data_sector + (c - 2) * vol.spc;
        u32 s      = (u32)(pos / vol.bps);
        u32 within = (u32)(pos % vol.bps);

        for (; s < vol.spc && done < len; s++, within = 0) {
            u32 avail, copy;
            if (blk_read(base + s, secbuf, 1) != 0) return done;
            avail = vol.bps - within;
            copy  = avail;
            if (done + copy > len) copy = len - done;
            memcpy((u8 *)buf + done, secbuf + within, copy);
            done += copy;
            pos  += copy;
        }
        if (done >= len) break;
        c = fat_next_cluster(c);
    }
    return done;
}

/* 列出根目录所有条目（控制台诊断用，不经过 VFS fd 表） */
void fat32_list_root_console(void)
{
    u8 secbuf[512];
    u32 c = vol.root_cluster;
    u32 count = 0;

    if (!vol.mounted) {
        console_printf("fat32: not mounted\n");
        return;
    }

    console_printf("--- root directory ---\n");
    while (c >= 2 && c < FAT_EOC) {
        u32 base = vol.first_data_sector + (c - 2) * vol.spc;
        for (u32 s = 0; s < vol.spc; s++) {
            u32 i;
            if (blk_read(base + s, secbuf, 1) != 0) {
                console_printf("fat32: read error at cluster %u\n", c);
                return;
            }
            for (i = 0; i + 32 <= sizeof(secbuf); i += 32) {
                const u8 *e = secbuf + i;
                char nm[VFS_NAME_MAX];
                u32 cl, sz;

                if (e[0] == 0x00) {
                    console_printf("total %u entries\n", count);
                    return;
                }
                if (e[0] == 0xE5) continue;
                if ((e[0x0B] & 0x0F) == 0x0F) continue;
                if (e[0x0B] & 0x08) continue;          /* 卷标 */

                entry_name(e, nm, sizeof(nm));
                cl = rd16(e + 0x1A) | ((u32)rd16(e + 0x14) << 16);
                sz = rd32(e + 0x1C);
                console_printf("%s  size=%u  cluster=%u  attr=0x%x\n",
                               nm, sz, cl, (u32)e[0x0B]);
                count++;
            }
        }
        c = fat_next_cluster(c);
    }
    console_printf("total %u entries\n", count);
}
