/* ============================================================
 * Fhzfhos Stage2.0：路径解析、当前目录与高层文件操作
 *
 * 设计要点：
 *  - 绝对路径以 '\' 或 '/' 开头，相对路径基于内核 cwd；
 *  - 支持 "." 与 ".."（".." 走 FAT 目录项里的父簇，根目录的 ".." 是根自身）；
 *  - 本阶段只支持 8.3 短名，长名/中文名返回 FS_ERR_NAMELEN，不写乱码项；
 *  - 所有错误码统一为 enum fs_err，控制台用 fs_strerror 翻译成英文行。
 * ============================================================ */

#include "fs.h"
#include "vfs.h"

static u32  cwd_cluster = 0;
static char cwd_path[128] = "\\";

const char *fs_strerror(int rc)
{
    switch (rc) {
    case FS_OK:           return "ok";
    case FS_ERR_IO:       return "I/O or FAT chain error";
    case FS_ERR_NOSPC:    return "no space / directory full";
    case FS_ERR_NOENT:    return "no such file or directory";
    case FS_ERR_EXIST:    return "target already exists";
    case FS_ERR_INVAL:    return "invalid argument";
    case FS_ERR_ISDIR:    return "is a directory";
    case FS_ERR_NOTDIR:   return "a path component is not a directory";
    case FS_ERR_NOTEMPTY: return "directory not empty";
    case FS_ERR_BUSY:     return "file is open (fd busy)";
    case FS_ERR_NAMELEN:  return "invalid 8.3 name (long/unicode names unsupported)";
    case FS_ERR_NOFILESYS:return "FAT32 not mounted";
    case FS_ERR_RANGE:    return "size out of range";
    default:              return "unknown error";
    }
}

static int fat_to_fs(int rc)
{
    switch (rc) {
    case 0:   return FS_OK;
    case -2:  return FS_ERR_NOSPC;
    case -3:  return FS_ERR_NOSPC;   /* 无空槽 / 目录需扩容 */
    case -5:  return FS_ERR_INVAL;
    case -6:  return FS_ERR_ISDIR;
    case -8:  return FS_ERR_RANGE;
    case -10: return FS_ERR_NOTEMPTY;
    case -9:  return FS_ERR_IO;
    case -1:
    case -4:
    case -7:
    default:  return FS_ERR_IO;
    }
}

void fs_init(void)
{
    cwd_cluster = fat32_root_cluster();
    if (cwd_cluster < 2) cwd_cluster = 2;
    strcpy(cwd_path, "\\");
}

u32 fs_cwd_cluster(void)
{
    if (cwd_cluster < 2) cwd_cluster = fat32_root_cluster();
    return cwd_cluster;
}

const char *fs_cwd_path(void)
{
    return cwd_path;
}

/* 取路径的下一段；跳过重复分隔符。
 * 返回 1=取到一段（*pp 停在段后第一个分隔符或结尾），0=没有更多段。 */
static int next_component(const char **pp, char *out, u32 outsz)
{
    const char *p = *pp;
    u32 n = 0;

    while (*p == '/' || *p == '\\') p++;
    if (!*p) { *pp = p; return 0; }

    while (*p && *p != '/' && *p != '\\') {
        if (n + 1 < outsz) out[n++] = *p;
        p++;
    }
    out[n] = 0;

    while (*p == '/' || *p == '\\') p++;
    *pp = p;
    return 1;
}

/* 解析到"父目录簇 + 最后一段名"。
 * 最后一段不要求存在（创建/删除/改名由调用方按需要 lookup）。
 * 若路径以分隔符结尾（或就是根），base 为空，parent 即目标目录。 */
int fs_split(const char *path, u32 *out_parent, char *base, u32 base_sz)
{
    u32 root, cluster;
    const char *p;

    if (!fat32_mounted()) return FS_ERR_NOFILESYS;
    if (!path || !*path || !out_parent) return FS_ERR_INVAL;

    root = fat32_root_cluster();
    if (root < 2) return FS_ERR_NOFILESYS;

    if (path[0] == '/' || path[0] == '\\') {
        cluster = root;
        p = path + 1;
    } else {
        cluster = fs_cwd_cluster();
        p = path;
    }

    for (;;) {
        char comp[16];
        int got = next_component(&p, comp, sizeof(comp));

        if (!got) {                       /* 纯根或尾分隔符：当前 cluster 即目标 */
            *out_parent = cluster;
            if (base && base_sz) base[0] = 0;
            return FS_OK;
        }

        if (*p == 0) {                    /* 最后一段：原样交给调用方 */
            *out_parent = cluster;
            if (base && base_sz) {
                u32 i = 0;
                while (comp[i] && i + 1 < base_sz) { base[i] = comp[i]; i++; }
                base[i] = 0;
            }
            return FS_OK;
        }

        /* 中间段：必须是可进入的目录 */
        if (strcmp(comp, ".") == 0) continue;

        if (strcmp(comp, "..") == 0) {
            if (cluster != root) {
                struct vnode dd;
                if (fat32_lookup(cluster, "..", &dd) != 0 ||
                    dd.type != VNODE_DIR || dd.start_cluster < 2)
                    return FS_ERR_IO;
                cluster = dd.start_cluster;
            }
            continue;
        }

        {
            struct vnode d;
            if (fat32_lookup(cluster, comp, &d) != 0) return FS_ERR_NOENT;
            if (d.type != VNODE_DIR) return FS_ERR_NOTDIR;
            cluster = d.start_cluster;
        }
    }
}

int fs_resolve(const char *path, struct vnode *out)
{
    u32 parent;
    char base[16];
    int rc;

    if (!out) return FS_ERR_INVAL;
    memset(out, 0, sizeof(*out));

    /* 空路径 / 纯分隔符 = 当前目录或根目录本身 */
    if (!path || !*path ||
        ((path[0] == '/' || path[0] == '\\') && path[1] == 0)) {
        if (!fat32_mounted()) return FS_ERR_NOFILESYS;
        out->type = VNODE_DIR;
        out->start_cluster = (path && path[0]) ? fat32_root_cluster()
                                               : fs_cwd_cluster();
        out->parent_cluster = 0;
        strcpy(out->name, (path && path[0]) ? "\\" : ".");
        return FS_OK;
    }

    rc = fs_split(path, &parent, base, sizeof(base));
    if (rc != FS_OK) return rc;

    if (base[0] == 0) {                   /* 尾分隔符目录 */
        out->type = VNODE_DIR;
        out->start_cluster = parent;
        out->parent_cluster = parent;
        strcpy(out->name, ".");
        return FS_OK;
    }

    if (strcmp(base, ".") == 0) {
        out->type = VNODE_DIR;
        out->start_cluster = parent;
        out->parent_cluster = parent;
        strcpy(out->name, ".");
        return FS_OK;
    }

    if (strcmp(base, "..") == 0) {
        if (parent == fat32_root_cluster()) {
            out->type = VNODE_DIR;
            out->start_cluster = parent;
            strcpy(out->name, "\\");
            return FS_OK;
        }
        if (fat32_lookup(parent, "..", out) != 0) return FS_ERR_IO;
        return FS_OK;
    }

    if (fat32_lookup(parent, base, out) != 0) return FS_ERR_NOENT;
    return FS_OK;
}

/* 词法规范化显示用 cwd 串（不触盘），并大写化。 */
static void normalize_cwd(const char *input)
{
    char raw[160];
    char *parts[16];
    int depth = 0;
    int absolute;
    char *p;

    absolute = (input[0] == '/' || input[0] == '\\');
    if (absolute)
        strcpy(raw, input);
    else {
        strcpy(raw, cwd_path);
        if (raw[strlen(raw) - 1] != '\\') strcat(raw, "\\");
        strcat(raw, input);
    }

    /* 分词（原地切） */
    p = raw;
    while (*p) {
        while (*p == '/' || *p == '\\') p++;
        if (!*p) break;
        {
            char *seg = p;
            while (*p && *p != '/' && *p != '\\') p++;
            if (*p) *p++ = 0;
            if (strcmp(seg, ".") == 0) continue;
            if (strcmp(seg, "..") == 0) {
                if (depth > 0) depth--;
                continue;
            }
            if (depth < 16) parts[depth++] = seg;
        }
    }

    {
        u32 w = 0, i;
        cwd_path[w++] = '\\';
        for (i = 0; i < (u32)depth; i++) {
            const char *s = parts[i];
            if (i) cwd_path[w++] = '\\';
            while (*s && w < sizeof(cwd_path) - 2) {
                char ch = *s++;
                if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
                cwd_path[w++] = ch;
            }
        }
        if (w == 1) cwd_path[w++] = 0;
        else        cwd_path[w] = 0;
    }
}

int fs_chdir(const char *path)
{
    struct vnode node;
    int rc;

    if (!path || !*path) return FS_ERR_INVAL;
    rc = fs_resolve(path, &node);
    if (rc != FS_OK) return rc;
    if (node.type != VNODE_DIR) return FS_ERR_NOTDIR;

    cwd_cluster = node.start_cluster;
    normalize_cwd(path);
    return FS_OK;
}

/* ---------------- 变更操作 ---------------- */

static int reject_dot_names(const char *base)
{
    if (!base || !base[0]) return FS_ERR_INVAL;
    if (strcmp(base, ".") == 0 || strcmp(base, "..") == 0)
        return FS_ERR_INVAL;
    return FS_OK;
}

int fs_mkdir(const char *path)
{
    u32 parent;
    char base[16];
    struct vnode exists;
    int rc;

    rc = fs_split(path, &parent, base, sizeof(base));
    if (rc != FS_OK) return rc;
    rc = reject_dot_names(base);
    if (rc != FS_OK) return rc;
    if (!fat32_valid_83(base)) return FS_ERR_NAMELEN;
    if (fat32_lookup(parent, base, &exists) == 0) return FS_ERR_EXIST;

    return fat_to_fs(fat32_mkdir_dir(parent, base));
}

int fs_unlink(const char *path)
{
    u32 parent;
    char base[16];
    struct vnode node;
    int rc;

    rc = fs_split(path, &parent, base, sizeof(base));
    if (rc != FS_OK) return rc;
    rc = reject_dot_names(base);
    if (rc != FS_OK) return rc;

    if (fat32_lookup(parent, base, &node) != 0) return FS_ERR_NOENT;
    if (node.type == VNODE_DIR) return FS_ERR_ISDIR;
    if (vfs_name_busy(parent, base)) return FS_ERR_BUSY;

    return fat_to_fs(fat32_unlink_dir(parent, base));
}

int fs_rmdir(const char *path)
{
    u32 parent;
    char base[16];
    struct vnode node;
    int rc;

    rc = fs_split(path, &parent, base, sizeof(base));
    if (rc != FS_OK) return rc;
    rc = reject_dot_names(base);
    if (rc != FS_OK) return rc;

    if (fat32_lookup(parent, base, &node) != 0) return FS_ERR_NOENT;
    if (node.type != VNODE_DIR) return FS_ERR_NOTDIR;

    return fat_to_fs(fat32_rmdir_dir(parent, base));
}

int fs_rename(const char *oldpath, const char *newpath)
{
    u32 old_parent, new_parent;
    char old_base[16], new_base[16];
    struct vnode node;
    int rc;

    if (!oldpath || !newpath) return FS_ERR_INVAL;

    rc = fs_split(oldpath, &old_parent, old_base, sizeof(old_base));
    if (rc != FS_OK) return rc;
    rc = fs_split(newpath, &new_parent, new_base, sizeof(new_base));
    if (rc != FS_OK) return rc;

    rc = reject_dot_names(old_base);
    if (rc != FS_OK) return rc;
    rc = reject_dot_names(new_base);
    if (rc != FS_OK) return rc;
    if (!fat32_valid_83(new_base)) return FS_ERR_NAMELEN;

    if (fat32_lookup(old_parent, old_base, &node) != 0) return FS_ERR_NOENT;
    if (vfs_name_busy(old_parent, old_base)) return FS_ERR_BUSY;

    /* 目标存在性交给 fat32_rename_dir 判定并返回 EXIST；这里提前给更稳的映射 */
    return fat_to_fs(fat32_rename_dir(old_parent, old_base,
                                      new_parent, new_base));
}

int fs_truncate(const char *path, u64 newsize)
{
    u32 parent;
    char base[16];
    struct vnode node;
    int rc;

    rc = fs_split(path, &parent, base, sizeof(base));
    if (rc != FS_OK) return rc;
    rc = reject_dot_names(base);
    if (rc != FS_OK) return rc;

    if (fat32_lookup(parent, base, &node) != 0) return FS_ERR_NOENT;
    if (node.type != VNODE_FILE) return FS_ERR_ISDIR;
    if (vfs_name_busy(parent, base)) return FS_ERR_BUSY;

    return fat_to_fs(fat32_truncate_dir(parent, base, newsize));
}

/* Stage2.1：按打开的 fd 截断（对应 Win32 SetEndOfFile）。
 * 调用方自己持有该句柄，因此不做"名字被占用"拒绝；落盘后同步 vnode
 * 大小，并把超过新长度的文件偏移收回到 EOF。 */
int fs_ftruncate(int fd, u64 newsize)
{
    struct file *f = vfs_fd_get(fd);
    int rc;

    if (!f || !f->node) return FS_ERR_INVAL;
    if (f->node->type != VNODE_FILE) return FS_ERR_ISDIR;

    rc = fat_to_fs(fat32_truncate_dir(f->node->parent_cluster,
                                      f->node->name, newsize));
    if (rc != FS_OK) return rc;

    f->node->size = newsize;
    if (f->offset > newsize) f->offset = newsize;
    return FS_OK;
}

int fs_write(const char *path, const u8 *data, u32 len)
{
    u32 parent;
    char base[16];
    struct vnode node;
    int rc;

    rc = fs_split(path, &parent, base, sizeof(base));
    if (rc != FS_OK) return rc;
    rc = reject_dot_names(base);
    if (rc != FS_OK) return rc;
    if (!fat32_valid_83(base)) return FS_ERR_NAMELEN;

    if (fat32_lookup(parent, base, &node) == 0) {
        if (node.type == VNODE_DIR) return FS_ERR_ISDIR;
        if (vfs_name_busy(parent, base)) return FS_ERR_BUSY;
    }

    return fat_to_fs(fat32_write_file_dir(parent, base, data, len));
}

int fs_append(const char *path, const u8 *data, u32 len)
{
    u32 parent;
    char base[16];
    struct vnode node;
    int rc;

    rc = fs_split(path, &parent, base, sizeof(base));
    if (rc != FS_OK) return rc;
    rc = reject_dot_names(base);
    if (rc != FS_OK) return rc;
    if (!fat32_valid_83(base)) return FS_ERR_NAMELEN;

    if (fat32_lookup(parent, base, &node) == 0) {
        if (node.type == VNODE_DIR) return FS_ERR_ISDIR;
        if (vfs_name_busy(parent, base)) return FS_ERR_BUSY;
    }

    return fat_to_fs(fat32_append_file_dir(parent, base, data, len));
}

int fs_stat(const char *path, struct vnode *out)
{
    return fs_resolve(path, out);
}

void fs_list_console(const char *path)
{
    struct vnode dir;
    u32 cluster;
    u32 i = 0, count = 0;
    int rc;

    if (!path || !*path) {
        cluster = fs_cwd_cluster();
        console_printf("--- directory %s ---\n", fs_cwd_path());
    } else {
        rc = fs_resolve(path, &dir);
        if (rc != FS_OK) {
            console_printf("ls: %s\n", fs_strerror(rc));
            return;
        }
        if (dir.type != VNODE_DIR) {
            console_printf("%s  size=%u  cluster=%u  attr=0x20\n",
                           dir.name, (u32)dir.size, dir.start_cluster);
            return;
        }
        cluster = dir.start_cluster;
        console_printf("--- directory %s ---\n", path);
    }

    for (;;) {
        struct vnode e;
        int r = fat32_dir_entry(cluster, i++, &e);
        u32 attr;
        if (r == 1) break;
        if (r < 0) {
            console_printf("fat32: read error at index %u\n", i);
            return;
        }
        attr = (e.type == VNODE_DIR) ? 0x10 : 0x20;
        console_printf("%s  size=%u  cluster=%u  attr=0x%x\n",
                       e.name, (u32)e.size, e.start_cluster, attr);
        count++;
    }
    console_printf("total %u entries\n", count);
}
