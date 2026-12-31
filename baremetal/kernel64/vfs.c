/* ============================================================
 * 虚拟文件系统层
 * - fd 表 + vnode 池，对接 FAT32 只读解析
 * - 本轮路径仅支持根目录单层文件名；子目录路径解析留后续
 * ============================================================ */

#include "vfs.h"

extern int  fat32_mount(void);
extern int  fat32_lookup(u32 dir_cluster, const char *name, struct vnode *out);
extern u32  fat32_read(struct vnode *node, u64 offset, void *buf, u32 len);
extern u32  fat32_root_cluster(void);
extern int  fat32_mounted(void);

static struct file  fd_table[VFS_MAX_OPEN];
static struct vnode vnode_pool[VFS_MAX_OPEN];

static int alloc_fd(struct vnode **out_node)
{
    int i;
    for (i = 0; i < VFS_MAX_OPEN; i++) {
        if (!fd_table[i].used) {
            *out_node = &vnode_pool[i];
            return i;
        }
    }
    return -1;
}

int vfs_open(const char *path, u32 mode)
{
    struct vnode *node = NULL;
    int fd = alloc_fd(&node);
    if (fd < 0) return -1;

    memset(node, 0, sizeof(*node));

    /* 本轮：path 即根目录下的文件名（8.3 短名） */
    if (fat32_lookup(fat32_root_cluster(), path, node) != 0) return -1;

    fd_table[fd].used   = 1;
    fd_table[fd].node   = node;
    fd_table[fd].offset = 0;
    fd_table[fd].mode   = mode;
    return fd;
}

int vfs_read(int fd, void *buf, u32 len)
{
    struct file *f;
    u32 n;
    if (fd < 0 || fd >= VFS_MAX_OPEN || !fd_table[fd].used) return -1;
    f = &fd_table[fd];
    n = fat32_read(f->node, f->offset, buf, len);
    f->offset += n;
    return (int)n;
}

int vfs_seek(int fd, u64 offset)
{
    struct file *f;
    if (fd < 0 || fd >= VFS_MAX_OPEN || !fd_table[fd].used) return -1;
    f = &fd_table[fd];
    if (offset > f->node->size) offset = f->node->size;
    f->offset = offset;
    return 0;
}

int vfs_close(int fd)
{
    if (fd < 0 || fd >= VFS_MAX_OPEN || !fd_table[fd].used) return -1;
    fd_table[fd].used = 0;
    fd_table[fd].node = NULL;
    return 0;
}

u64 vfs_size(int fd)
{
    if (fd < 0 || fd >= VFS_MAX_OPEN || !fd_table[fd].used) return 0;
    return fd_table[fd].node->size;
}

u64 vfs_tell(int fd)
{
    if (fd < 0 || fd >= VFS_MAX_OPEN || !fd_table[fd].used) return 0;
    return fd_table[fd].offset;
}
