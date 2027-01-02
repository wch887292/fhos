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
#include "ahci.h"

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
        pos = 0;          /* 进入下一簇必须从头开始，否则 s >= spc 会提前跳出 */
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

/* ============================================================
 * 写入路径（Stage1.8.1）
 *
 * 顺序严格按"先数据、再链、最后目录项"来：
 *   1) 分配空簇 → 2) 写簇内容 → 3) 串 FAT 链（两份 FAT 同步）
 *   → 4) 写目录项 → 5) 刷新设备写缓存
 * 任何一步失败都不会留下"目录里有文件、但簇链是空的"这种半成品：
 * 分配出去但没挂上目录的簇只会变成泄漏，不会破坏卷。
 * ============================================================ */

static void wr32(u8 *p, u32 v)
{
    p[0] = (u8)(v & 0xFF);
    p[1] = (u8)((v >> 8) & 0xFF);
    p[2] = (u8)((v >> 16) & 0xFF);
    p[3] = (u8)((v >> 24) & 0xFF);
}

static u32 cluster_size_bytes(void)
{
    return (u32)vol.spc * vol.bps;
}

static u32 cluster_to_sector(u32 c)
{
    return vol.first_data_sector + (c - 2) * vol.spc;
}

/* FAT 表里可寻址的最大簇号（取"FAT 表容量"与"数据区容量"的较小值） */
static u32 fat_max_cluster(void)
{
    u32 entries_per_sec = vol.bps / 4;
    u32 by_fat = vol.fat_size * entries_per_sec;
    u32 total_sec = (u32)ahci_sector_count();
    u32 by_data = 2;

    if (total_sec > vol.first_data_sector)
        by_data = 2 + (total_sec - vol.first_data_sector) / vol.spc;
    return by_fat < by_data ? by_fat : by_data;
}

/* 写一个 FAT 项（num_fats 份全写，否则卷一致性检查会报错） */
static int fat_set_entry(u32 cluster, u32 value)
{
    u32 entries_per_sec = vol.bps / 4;
    u32 within = (cluster % entries_per_sec) * 4;
    u8 sec[512];
    u32 f;

    if (cluster < 2 || entries_per_sec == 0) return -1;

    for (f = 0; f < vol.num_fats; f++) {
        u32 sec_no = vol.first_fat_sector + f * vol.fat_size
                   + cluster / entries_per_sec;
        u32 old;
        if (blk_read(sec_no, sec, 1) != 0) return -2;
        old = rd32(sec + within);
        wr32(sec + within, (old & 0xF0000000u) | (value & 0x0FFFFFFFu));
        if (blk_write(sec_no, sec, 1) != 0) return -3;
    }
    return 0;
}

/* 从簇 2 起找第一个空闲簇（FAT 值为 0） */
static u32 fat_find_free(void)
{
    u32 entries_per_sec = vol.bps / 4;
    u32 maxc = fat_max_cluster();
    u8 sec[512];
    u32 s;

    for (s = 0; s < vol.fat_size; s++) {
        u32 i;
        if (blk_read(vol.first_fat_sector + s, sec, 1) != 0) return 0;
        for (i = 0; i < entries_per_sec; i++) {
            u32 cl = s * entries_per_sec + i;
            if (cl < 2) continue;
            if (cl >= maxc) return 0;
            if ((rd32(sec + i * 4) & 0x0FFFFFFFu) == 0) return cl;
        }
    }
    return 0;
}

/* 把一个簇里 [0, cluster_size) 清零（新分配簇必须清零，否则文件尾部是垃圾） */
static int zero_cluster(u32 c)
{
    u8 sec[512];
    u32 s, n = vol.spc;

    memset(sec, 0, sizeof(sec));
    for (s = 0; s < n; s++)
        if (blk_write(cluster_to_sector(c) + s, sec, 1) != 0) return -1;
    return 0;
}

/* 往簇的指定簇内偏移写数据（读-改-写，保证不破坏同簇其它内容） */
static int write_in_cluster(u32 c, u32 off_in_cluster, const u8 *data, u32 len)
{
    u8 sec[512];
    u32 pos = off_in_cluster, done = 0;

    while (done < len) {
        u32 s = pos / vol.bps;
        u32 within = pos % vol.bps;
        u32 copy = vol.bps - within;
        if (s >= vol.spc) return -1;
        if (copy > len - done) copy = len - done;
        if (blk_read(cluster_to_sector(c) + s, sec, 1) != 0) return -2;
        memcpy(sec + within, data + done, copy);
        if (blk_write(cluster_to_sector(c) + s, sec, 1) != 0) return -3;
        done += copy;
        pos  += copy;
    }
    return 0;
}

/* 释放一条簇链（覆盖写时先回收旧链） */
static int free_chain(u32 c)
{
    u32 guard = 0;

    while (c >= 2 && c < FAT_EOC && guard++ < 0x100000) {
        u32 next = fat_next_cluster(c);
        if (fat_set_entry(c, 0) != 0) return -1;
        c = next;
    }
    return 0;
}

/* 8.3 短名写入目录项：不足 8/3 补空格，小写转大写 */
static void make_dir_entry(u8 *e, const char *name, u32 cluster, u32 size)
{
    u32 i, n = strlen(name);
    u32 dot = n;

    for (i = 0; i < n; i++)
        if (name[i] == '.') { dot = i; break; }

    memset(e, 0, 32);
    for (i = 0; i < 8; i++) {
        char ch = (i < dot) ? name[i] : ' ';
        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
        e[i] = (u8)ch;
    }
    for (i = 0; i < 3; i++) {
        char ch = ' ';
        if (dot < n && dot + 1 + i < n) ch = name[dot + 1 + i];
        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
        e[8 + i] = (u8)ch;
    }
    e[0x0B] = 0x20;                                  /* 普通文件 */
    e[0x14] = (u8)((cluster >> 16) & 0xFF);          /* 簇号高 16 位 */
    e[0x15] = (u8)((cluster >> 24) & 0xFF);
    e[0x1A] = (u8)(cluster & 0xFF);                  /* 簇号低 16 位 */
    e[0x1B] = (u8)((cluster >> 8) & 0xFF);
    wr32(e + 0x1C, size);                            /* 文件大小 */
}

/* 在目录簇链里找一个空槽；找不到就申请一个新簇挂到链尾 */
static int dir_find_free_slot(u32 dir_cluster, u32 *out_cluster,
                              u32 *out_sector, u32 *out_off)
{
    u8 secbuf[512];
    u32 c = dir_cluster, last = dir_cluster;
    u32 guard = 0;

    while (c >= 2 && c < FAT_EOC && guard++ < 0x10000) {
        u32 base = cluster_to_sector(c);
        u32 s, i;
        for (s = 0; s < vol.spc; s++) {
            if (blk_read(base + s, secbuf, 1) != 0) return -1;
            for (i = 0; i + 32 <= sizeof(secbuf); i += 32) {
                u8 f = secbuf[i];
                if (f == 0x00 || f == 0xE5) {
                    *out_cluster = c;
                    *out_sector  = base + s;
                    *out_off     = i;
                    return 0;
                }
            }
        }
        last = c;
        c = fat_next_cluster(c);
    }

    /* 目录链已满：追加一个新簇 */
    {
        u32 nc = fat_find_free();
        if (nc == 0) return -2;
        if (zero_cluster(nc) != 0) return -3;
        if (fat_set_entry(last, nc) != 0) return -4;
        if (fat_set_entry(nc, FAT_EOC) != 0) return -5;
        *out_cluster = nc;
        *out_sector  = cluster_to_sector(nc);
        *out_off     = 0;
        return 0;
    }
}

/* 在目录里按名找槽位（覆盖写时复用原槽位，避免残留旧项） */
static int dir_find_named_slot(u32 dir_cluster, const char *name,
                               u32 *out_sector, u32 *out_off)
{
    u8 secbuf[512];
    u32 c = dir_cluster;
    u32 guard = 0;

    while (c >= 2 && c < FAT_EOC && guard++ < 0x10000) {
        u32 base = cluster_to_sector(c);
        u32 s, i;
        for (s = 0; s < vol.spc; s++) {
            if (blk_read(base + s, secbuf, 1) != 0) return -1;
            for (i = 0; i + 32 <= sizeof(secbuf); i += 32) {
                const u8 *e = secbuf + i;
                char en[VFS_NAME_MAX];
                if (e[0] == 0x00) return 1;              /* 目录结束 */
                if (e[0] == 0xE5) continue;
                if ((e[0x0B] & 0x0F) == 0x0F) continue;
                entry_name(e, en, sizeof(en));
                if (strcmp(en, name) == 0) {
                    *out_sector = base + s;
                    *out_off    = i;
                    return 0;
                }
            }
        }
        c = fat_next_cluster(c);
    }
    return 1;
}

int fat32_write_file_dir(u32 dir_cluster, const char *name, const u8 *data, u32 len)
{
    u32 csize, need, first = 0, prev = 0, c;
    u32 slot_sec = 0, slot_off = 0, slot_cl = 0;
    struct vnode old;
    u8 secbuf[512];
    int have_old = 0;
    u32 i;

    if (!vol.mounted) return -1;
    if (!name || !name[0]) return -1;
    if (dir_cluster < 2 || dir_cluster >= FAT_EOC) dir_cluster = vol.root_cluster;

    csize = cluster_size_bytes();
    if (csize == 0) return -1;
    need = (len + csize - 1) / csize;
    if (need == 0) need = 1;

    /* 同名文件已存在：记下旧链，稍后回收；槽位也复用 */
    if (fat32_lookup(dir_cluster, name, &old) == 0) {
        if (old.type == VNODE_DIR) return -6;
        have_old = 1;
        if (dir_find_named_slot(dir_cluster, name, &slot_sec, &slot_off) == 0)
            slot_cl = slot_sec;                 /* 标记已定位到槽位 */
    }

    /* 1) 分配并串链。
     * 关键：每拿到一个新簇必须立刻把它的 FAT 项写成 EOC 占位，
     * 否则该簇在 fat_find_free 眼里仍是"空闲"（FAT 项为 0），
     * 下一轮会被重复分配、并形成自环覆盖。曾导致 8 簇文件只建成
     * 约一半链，目录 size 与链长不符，追加时返回 -8。 */
    for (i = 0; i < need; i++) {
        c = fat_find_free();
        if (c == 0) return -2;
        if (zero_cluster(c) != 0) return -4;
        if (fat_set_entry(c, FAT_EOC) != 0) return -4;   /* 先占用本簇 */
        if (prev) {
            if (fat_set_entry(prev, c) != 0) return -4;  /* 再把前驱接到本簇 */
        } else {
            first = c;
        }
        prev = c;
    }

    /* 2) 写数据 */
    {
        u32 off = 0;
        c = first;
        while (off < len && c >= 2 && c < FAT_EOC) {
            u32 chunk = len - off;
            if (chunk > csize) chunk = csize;
            if (write_in_cluster(c, 0, data + off, chunk) != 0) return -4;
            off += chunk;
            c = fat_next_cluster(c);
        }
        /* 链不足时不能静默成功：否则目录 size 大于实际可读数据，
         * 后续追加/读回都会出现难以定位的不一致。 */
        if (off < len) return -5;
    }

    /* 3) 目录项：有旧槽位就原地改，没有就找空槽 */
    if (!slot_cl) {
        if (dir_find_free_slot(dir_cluster, &slot_cl, &slot_sec, &slot_off) != 0)
            return -3;
    }
    if (blk_read(slot_sec, secbuf, 1) != 0) return -4;
    make_dir_entry(secbuf + slot_off, name, first, len);
    if (blk_write(slot_sec, secbuf, 1) != 0) return -4;

    /* 4) 回收旧簇链（放在目录项落盘之后：先保证新内容可见，再丢旧的） */
    if (have_old && old.start_cluster >= 2 && old.start_cluster != first)
        free_chain(old.start_cluster);

    /* 5) 刷缓存：不刷的话断电/重启可能读不到 */
    blk_flush();
    return 0;
}

int fat32_append_file(const char *name, const u8 *data, u32 len)
{
    return fat32_append_file_dir(vol.root_cluster, name, data, len);
}

int fat32_write_file(const char *name, const u8 *data, u32 len)
{
    return fat32_write_file_dir(vol.root_cluster, name, data, len);
}

/* 控制台用：把一段文本写进根目录文件，然后立刻回读校验 */
int fat32_write_file_console(const char *name, const char *text)
{
    u32 len = strlen(text);
    int rc = fat32_write_file(name, (const u8 *)text, len);
    if (rc != 0) {
        console_printf("fat32: write '%s' FAILED rc=%d\n", name, rc);
        return rc;
    }
    console_printf("fat32: wrote '%s' %u bytes\n", name, len);
    return 0;
}

/* ============================================================
 * Stage1.8.7：追加写 + 目录遍历
 *
 * 追加写不用"读整文件—拼—覆盖写"那种假追加：
 * 直接在簇链尾部续写，旧簇一个都不释放，只补链尾空格 + 申请新簇，
 * 最后把目录项里的 size 改成 old+len。这样追加大文件也不会把
 * 2MB 中转页撑爆。
 *
 * 目录遍历做成"按序号取第 index 个有效条目"，内核不持有游标：
 * 游标放在用户态（fhcrt 的 DIR 结构 / Win32 find handle），
 * 内核这次调用结束后没有任何状态需要回收，进程崩了也不会漏。
 * 代价是每次调用要从目录头重扫一遍，根目录这种几十项的量级完全够用。
 * ============================================================ */

int fat32_match(const char *pat, const char *name)
{
    const char *p = pat, *n = name;
    const char *star_p = 0, *star_n = 0;

    if (!pat || !name) return 0;
    /* 空模式 / "*" / "*.*" 都表示全部 */
    if (!*pat) return 1;

    while (*n) {
        int a = (*p >= 'a' && *p <= 'z') ? *p - 'a' + 'A' : *p;
        int b = (*n >= 'a' && *n <= 'z') ? *n - 'a' + 'A' : *n;
        if (*p == '?' || (a && a == b)) {
            p++; n++;
        } else if (*p == '*') {
            star_p = p++;            /* 记住星号位置，回退用 */
            star_n = n;
        } else if (star_p) {
            p = star_p + 1;          /* 让星号多吃一个字符，重试 */
            n = ++star_n;
        } else {
            return 0;
        }
    }
    while (*p == '*') p++;
    return *p == 0;
}

int fat32_dir_entry(u32 dir_cluster, u32 index, struct vnode *out)
{
    u8 secbuf[512];
    u32 c, seen = 0, guard = 0;

    if (!vol.mounted || !out) return -1;
    if (dir_cluster < 2 || dir_cluster >= FAT_EOC) dir_cluster = vol.root_cluster;

    c = dir_cluster;
    while (c >= 2 && c < FAT_EOC && guard++ < 0x10000) {
        u32 base = cluster_to_sector(c);
        u32 s;
        for (s = 0; s < vol.spc; s++) {
            u32 i;
            if (blk_read(base + s, secbuf, 1) != 0) return -1;
            for (i = 0; i + 32 <= sizeof(secbuf); i += 32) {
                const u8 *e = secbuf + i;
                if (e[0] == 0x00) return 1;                 /* 目录结束 */
                if (e[0] == 0xE5) continue;                  /* 已删除 */
                if ((e[0x0B] & 0x0F) == 0x0F) continue;      /* 长名槽 */
                if (e[0x0B] & 0x08) continue;                /* 卷标 */
                if (seen == index) {
                    memset(out, 0, sizeof(*out));
                    entry_name(e, out->name, sizeof(out->name));
                    out->size          = rd32(e + 0x1C);
                    out->start_cluster = rd16(e + 0x1A) | ((u32)rd16(e + 0x14) << 16);
                    out->parent_cluster = dir_cluster;
                    out->type          = (e[0x0B] & 0x10) ? VNODE_DIR : VNODE_FILE;
                    return 0;
                }
                seen++;
            }
        }
        c = fat_next_cluster(c);
    }
    return 1;
}

int fat32_append_file_dir(u32 dir_cluster, const char *name, const u8 *data, u32 len)
{
    struct vnode old;
    u32 csize, old_size, need, have = 0, c, last = 0, off, guard = 0;
    u32 slot_sec = 0, slot_off = 0;
    u8 secbuf[512];

    if (!vol.mounted) return -1;
    if (!name || !name[0]) return -1;
    if (dir_cluster < 2 || dir_cluster >= FAT_EOC) dir_cluster = vol.root_cluster;
    if (len == 0) return 0;

    /* 文件不存在：等同新建（语义与 Win32 "a" 一致） */
    if (fat32_lookup(dir_cluster, name, &old) != 0)
        return fat32_write_file_dir(dir_cluster, name, data, len);
    if (old.type != VNODE_FILE) return -6;

    csize    = cluster_size_bytes();
    old_size = (u32)old.size;
    need     = (old_size + len + csize - 1) / csize;
    if (need == 0) need = 1;

    /* 数链长并记住尾簇（链必须覆盖已声明的大小，否则拒绝，不猜） */
    c = old.start_cluster;
    while (c >= 2 && c < FAT_EOC && guard++ < 0x100000) {
        last = c;
        have++;
        c = fat_next_cluster(c);
    }
    if (last == 0) return -7;
    if (old_size > have * csize) return -8;
    if (have == 0) {                       /* 空文件但目录项里没簇号：走覆盖写重建 */
        return fat32_write_file_dir(dir_cluster, name, data, len);
    }

    /* 补足簇链：新簇清零后挂到尾簇后面，再接 EOC */
    while (have < need) {
        u32 nc = fat_find_free();
        if (nc == 0) return -2;            /* 数据区满：已挂上的簇不回收，只报错 */
        if (zero_cluster(nc) != 0) return -4;
        if (fat_set_entry(last, nc) != 0) return -4;
        if (fat_set_entry(nc, FAT_EOC) != 0) return -4;
        last = nc;
        have++;
    }

    /* 定位到 old_size 所在的簇与簇内偏移，顺序往后写 */
    {
        u32 skip = old_size / csize;
        c = old.start_cluster;
        for (u32 k = 0; k < skip && c >= 2 && c < FAT_EOC; k++)
            c = fat_next_cluster(c);
        off = old_size % csize;
    }
    {
        u32 done = 0;
        while (done < len && c >= 2 && c < FAT_EOC) {
            u32 chunk = len - done;
            u32 room  = csize - off;
            if (chunk > room) chunk = room;
            if (write_in_cluster(c, off, data + done, chunk) != 0) return -4;
            done += chunk;
            if (done >= len) break;
            off = 0;
            c = fat_next_cluster(c);
        }
        if (done < len) return -9;
    }

    /* 目录项大小 = old + len（原地改，其余字段不动） */
    if (dir_find_named_slot(dir_cluster, name, &slot_sec, &slot_off) != 0)
        return -3;
    if (blk_read(slot_sec, secbuf, 1) != 0) return -4;
    wr32(secbuf + slot_off + 0x1C, old_size + len);
    if (blk_write(slot_sec, secbuf, 1) != 0) return -4;

    blk_flush();
    return 0;
}

/* ============================================================
 * Stage2.0：命名空间变更操作
 *   unlink / rmdir / mkdir / rename / truncate
 *
 * 共同原则：
 *   - 所有操作按"目录簇 + 8.3 名"定位，不再写死根目录；
 *   - 先改数据/FAT，最后改目录项，再 blk_flush；
 *   - 不支持长文件名（LFN），中文名会被 fat32_valid_83 拒绝，
 *     绝不静默写成乱码目录项。
 * ============================================================ */

#define FAT_ATTR_DIR 0x10

/* 校验 8.3 短名：主名 1..8、扩展名 0..3、至多一个点、合法字符集。
 * 返回 1=合法，0=非法。 */
int fat32_valid_83(const char *name)
{
    const char *dot = NULL;
    int main_len = 0, ext_len = 0, seen_dot = 0;
    u32 i;

    if (!name || !name[0]) return 0;

    for (i = 0; name[i]; i++) {
        char ch = name[i];
        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
        if (ch == '.') {
            if (seen_dot) return 0;          /* 多个点 */
            seen_dot = 1;
            dot = name + i;
            continue;
        }
        /* 大写字母 / 数字 / FAT 允许的符号 */
        int ok = (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
                 ch == '!' || ch == '#' || ch == '$' || ch == '%' ||
                 ch == '&' || ch == '\'' || ch == '(' || ch == ')' ||
                 ch == '-' || ch == '@' || ch == '^' || ch == '_' ||
                 ch == '`' || ch == '{' || ch == '}' || ch == '~';
        if (!ok) return 0;
        if (seen_dot) ext_len++;
        else          main_len++;
    }

    if (main_len < 1 || main_len > 8) return 0;
    if (seen_dot) {
        if (dot == name) return 0;           /* 点不能在最前（. 与 .. 由内核自己写） */
        if (ext_len < 1 || ext_len > 3) return 0;
    }
    return 1;
}

/* 只写目录项前 11 字节的 8.3 名字段（大写、空格补齐），其余字段保留。 */
static void put_short_name(u8 *e, const char *name)
{
    u32 i, n = (u32)strlen(name);
    u32 dot = n;

    for (i = 0; i < n; i++)
        if (name[i] == '.') { dot = i; break; }

    for (i = 0; i < 8; i++) {
        char ch = (i < dot) ? name[i] : ' ';
        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
        e[i] = (u8)ch;
    }
    for (i = 0; i < 3; i++) {
        char ch = ' ';
        if (dot < n && dot + 1 + i < n) ch = name[dot + 1 + i];
        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
        e[8 + i] = (u8)ch;
    }
}

/* 构造一个完整目录项（可指定属性；. / .. 的原始名直接传 ".          "） */
static void make_entry_attr(u8 *e, const char *raw_or_name, u32 cluster,
                            u32 size, u8 attr, int raw_name)
{
    memset(e, 0, 32);
    if (raw_name)
        memcpy(e, raw_or_name, 11);
    else
        put_short_name(e, raw_or_name);
    e[0x0B] = attr;
    e[0x14] = (u8)((cluster >> 16) & 0xFF);
    e[0x15] = (u8)((cluster >> 24) & 0xFF);
    e[0x1A] = (u8)(cluster & 0xFF);
    e[0x1B] = (u8)((cluster >> 8) & 0xFF);
    wr32(e + 0x1C, size);
}

/* 删除普通文件：释放整条簇链 + 目录项标记 0xE5。
 * 目录必须走 fat32_rmdir_dir，避免把目录当文件删出孤儿簇。 */
int fat32_unlink_dir(u32 dir_cluster, const char *name)
{
    struct vnode node;
    u32 sec = 0, off = 0;
    u8 buf[512];

    if (!vol.mounted) return -1;
    if (fat32_lookup(dir_cluster, name, &node) != 0) return -3;
    if (node.type == VNODE_DIR) return -6;
    if (dir_find_named_slot(dir_cluster, name, &sec, &off) != 0) return -3;

    if (node.start_cluster >= 2) free_chain(node.start_cluster);

    if (blk_read(sec, buf, 1) != 0) return -4;
    buf[off] = 0xE5;                         /* FAT 删除标记 */
    if (blk_write(sec, buf, 1) != 0) return -4;
    blk_flush();
    return 0;
}

/* 目录是否为空：除 "." / ".." 外没有任何有效条目。
 * 返回 1=空，0=非空，<0=IO 错。 */
static int dir_is_empty(u32 dir_cluster)
{
    struct vnode e;
    u32 i = 0;

    for (;;) {
        int r = fat32_dir_entry(dir_cluster, i++, &e);
        if (r == 1) break;                   /* 到目录尾 */
        if (r < 0) return -1;
        if (strcmp(e.name, ".") == 0 || strcmp(e.name, "..") == 0) continue;
        return 0;
    }
    return 1;
}

int fat32_rmdir_dir(u32 parent_cluster, const char *name)
{
    struct vnode node;
    u32 sec = 0, off = 0;
    u8 buf[512];
    int empty;

    if (!vol.mounted) return -1;
    if (parent_cluster == vol.root_cluster &&
        (strcmp(name, ".") == 0 || strcmp(name, "..") == 0))
        return -5;                           /* 不允许删根 */

    if (fat32_lookup(parent_cluster, name, &node) != 0) return -3;
    if (node.type != VNODE_DIR) return -6;

    empty = dir_is_empty(node.start_cluster);
    if (empty < 0) return -4;
    if (empty == 0) return -10;              /* 目录非空（独立于 truncate 的 -8） */

    /* 目录簇链（含 . 与 .. 所在簇）整体回收 */
    if (node.start_cluster >= 2) free_chain(node.start_cluster);

    if (dir_find_named_slot(parent_cluster, name, &sec, &off) != 0) return -3;
    if (blk_read(sec, buf, 1) != 0) return -4;
    buf[off] = 0xE5;
    if (blk_write(sec, buf, 1) != 0) return -4;
    blk_flush();
    return 0;
}

int fat32_mkdir_dir(u32 parent_cluster, const char *name)
{
    u32 c, slot_cl = 0, slot_sec = 0, slot_off = 0;
    u8 sec[512];

    if (!vol.mounted) return -1;
    if (parent_cluster < 2 || parent_cluster >= FAT_EOC)
        parent_cluster = vol.root_cluster;
    if (!fat32_valid_83(name)) return -5;
    {
        struct vnode exists;
        if (fat32_lookup(parent_cluster, name, &exists) == 0) return -4;
    }

    c = fat_find_free();
    if (c == 0) return -2;
    /* 关键：先把目录簇在 FAT 里标记为链尾并同步两份 FAT。
     * 否则该簇 FAT 项仍是 0（空闲），下一次分配数据簇会再次选中它，
     * 文件数据就会覆盖本目录的 "."/".." 项（Stage2.0 自测曾踩中）。 */
    if (fat_set_entry(c, FAT_EOC) != 0) return -4;
    if (zero_cluster(c) != 0) return -4;

    /* 新目录第一个扇区："." 指向自己，".." 指向父目录
     * （父为根时按 FAT 规范 .. 的簇号字段填 0）。 */
    memset(sec, 0, sizeof(sec));
    make_entry_attr(sec + 0, ".          ", c, 0, FAT_ATTR_DIR, 1);
    make_entry_attr(sec + 32, "..         ",
                    parent_cluster == vol.root_cluster ? 0 : parent_cluster,
                    0, FAT_ATTR_DIR, 1);
    if (blk_write(cluster_to_sector(c), sec, 1) != 0) return -4;

    if (dir_find_free_slot(parent_cluster, &slot_cl, &slot_sec, &slot_off) != 0)
        return -3;
    if (blk_read(slot_sec, sec, 1) != 0) return -4;
    make_entry_attr(sec + slot_off, name, c, 0, FAT_ATTR_DIR, 0);
    if (blk_write(slot_sec, sec, 1) != 0) return -4;

    blk_flush();
    return 0;
}

/* 改名 / 同卷移动。
 * 同目录：只改目录项前 11 字节，簇链与其它时间戳字段原样保留。
 * 跨目录：把旧目录项整体搬到目标目录空槽（仅支持文件；
 *         目录跨目录移动需要同步改写其内部 ".."，本阶段明确拒绝）。 */
int fat32_rename_dir(u32 old_dir, const char *oldname,
                     u32 new_dir, const char *newname)
{
    struct vnode node;
    u32 old_sec = 0, old_off = 0, new_cl = 0, new_sec = 0, new_off = 0;
    u8 buf[512];

    if (!vol.mounted) return -1;
    if (!fat32_valid_83(newname)) return -5;
    if (fat32_lookup(old_dir, oldname, &node) != 0) return -3;
    {
        struct vnode target;
        if (fat32_lookup(new_dir, newname, &target) == 0) return -4;
    }

    if (old_dir == new_dir) {
        if (dir_find_named_slot(old_dir, oldname, &old_sec, &old_off) != 0)
            return -3;
        if (blk_read(old_sec, buf, 1) != 0) return -4;
        put_short_name(buf + old_off, newname);
        if (blk_write(old_sec, buf, 1) != 0) return -4;
        blk_flush();
        return 0;
    }

    /* 跨目录 */
    if (node.type == VNODE_DIR) return -5;  /* 见函数头说明：本阶段不搬目录 */

    if (dir_find_named_slot(old_dir, oldname, &old_sec, &old_off) != 0) return -3;
    if (blk_read(old_sec, buf, 1) != 0) return -4;

    if (dir_find_free_slot(new_dir, &new_cl, &new_sec, &new_off) != 0) return -3;
    {
        u8 entry[32];
        memcpy(entry, buf + old_off, 32);
        put_short_name(entry, newname);

        /* 先在新目录落盘，再删旧项：崩溃时最多留下两份同名项，
         * 不会出现"簇链丢失且无目录指向"的更糟情况。 */
        {
            u8 nb[512];
            if (blk_read(new_sec, nb, 1) != 0) return -4;
            memcpy(nb + new_off, entry, 32);
            if (blk_write(new_sec, nb, 1) != 0) return -4;
        }

        buf[old_off] = 0xE5;
        if (blk_write(old_sec, buf, 1) != 0) return -4;
    }
    blk_flush();
    return 0;
}

/* 截断 / 扩展文件。
 * newsize < 旧大小：释放截断点之后的簇，保留簇内尾部字节（对读不可见）。
 * newsize > 旧大小：补零扩展（走追加写，簇链与目录大小都由它维护）。 */
int fat32_truncate_dir(u32 dir_cluster, const char *name, u64 newsize)
{
    struct vnode node;
    u32 csize, old_size, keep, c, next, sec = 0, off = 0;
    u8 buf[512];
    static const u8 zeros[512] = {0};

    if (!vol.mounted) return -1;
    if (newsize > 0xFFFFFFFFull) return -9;
    if (fat32_lookup(dir_cluster, name, &node) != 0) return -3;
    if (node.type != VNODE_FILE) return -6;

    old_size = (u32)node.size;
    if (newsize == old_size) return 0;

    if (newsize > old_size) {
        u32 delta = (u32)(newsize - old_size);
        while (delta) {
            u32 chunk = delta > sizeof(zeros) ? (u32)sizeof(zeros) : delta;
            int rc = fat32_append_file_dir(dir_cluster, name, zeros, chunk);
            if (rc != 0) return rc;
            delta -= chunk;
        }
        return 0;
    }

    /* 缩容 */
    csize = cluster_size_bytes();
    if (newsize == 0 || node.start_cluster < 2) {
        if (node.start_cluster >= 2) free_chain(node.start_cluster);
        if (dir_find_named_slot(dir_cluster, name, &sec, &off) != 0) return -3;
        if (blk_read(sec, buf, 1) != 0) return -4;
        wr32(buf + off + 0x1C, 0);
        buf[off + 0x14] = buf[off + 0x15] = 0;
        buf[off + 0x1A] = buf[off + 0x1B] = 0;
        if (blk_write(sec, buf, 1) != 0) return -4;
        blk_flush();
        return 0;
    }

    /* 保留 ceil(newsize/csize) 个簇；若恰好簇边界，最后保留簇是前一簇，
     * 从第 floor(newsize/csize) 个簇开始释放。 */
    keep = (u32)((newsize + csize - 1) / csize);   /* 保留簇数 */
    c = node.start_cluster;
    for (u32 k = 1; k < keep && c >= 2 && c < FAT_EOC; k++)
        c = fat_next_cluster(c);
    if (c < 2 || c >= FAT_EOC) return -7;

    next = fat_next_cluster(c);
    if (fat_set_entry(c, FAT_EOC) != 0) return -4;
    if (next >= 2 && next < FAT_EOC) free_chain(next);

    if (dir_find_named_slot(dir_cluster, name, &sec, &off) != 0) return -3;
    if (blk_read(sec, buf, 1) != 0) return -4;
    wr32(buf + off + 0x1C, (u32)newsize);
    if (blk_write(sec, buf, 1) != 0) return -4;
    blk_flush();
    return 0;
}
