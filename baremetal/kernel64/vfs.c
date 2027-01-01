/* ============================================================
 * 虚拟文件系统层
 * - fd 表 + vnode 池，对接 FAT32
 * - Stage2.0：open 走 fs_resolve 多级路径；fd 记录父目录与名字，
 *   供删除/改名前做"文件被占用"检查。
 * ============================================================ */

#include "vfs.h"
#include "fs.h"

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
    struct vnode resolved;
    int fd;

    if (fs_resolve(path, &resolved) != FS_OK) return -1;
    if (resolved.type != VNODE_FILE) return -2;

    fd = alloc_fd(&node);
    if (fd < 0) return -1;

    *node = resolved;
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

/* Stage2.1：按 fd 取打开文件（供 ftruncate 等"句柄自身操作"使用，
 * 调用方持有该 fd，因此不走路径版的占用拒绝）。非法 fd 返回 NULL。 */
struct file *vfs_fd_get(int fd)
{
    if (fd < 0 || fd >= VFS_MAX_OPEN || !fd_table[fd].used) return NULL;
    return &fd_table[fd];
}

/* Stage2.0：该目录下同名文件是否仍有打开的 fd（删除/改名占用检查）。
 * 名字匹配复用 FAT 的大小写不敏感比较。 */
int vfs_name_busy(u32 dir_cluster, const char *name)
{
    int i;
    if (!name) return 0;
    for (i = 0; i < VFS_MAX_OPEN; i++) {
        if (fd_table[i].used && fd_table[i].node &&
            fd_table[i].node->parent_cluster == dir_cluster &&
            fat32_match(name, fd_table[i].node->name))
            return 1;
    }
    return 0;
}
