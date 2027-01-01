#ifndef FHOS_VFS_H
#define FHOS_VFS_H

#include "kernel.h"

#define VFS_NAME_MAX 28
#define VFS_MAX_OPEN 16

enum vnode_type { VNODE_NONE = 0, VNODE_FILE, VNODE_DIR };
enum vfs_mode { VFS_READ = 1, VFS_WRITE = 2 };

struct vnode {
    enum vnode_type type;
    char name[VFS_NAME_MAX];
    u64  size;
    u32  start_cluster;
    u32  parent_cluster;
    void *fs_data;              /* 挂载点私有数据（FAT32 卷指针等） */
};

struct file {
    int used;
    struct vnode *node;
    u64  offset;
    u32  mode;
};

/* 块设备读取（blk.c，AHCI 驱动占位） */
int  blk_read(u64 sector, void *buf, u32 count);
int  blk_write(u64 sector, const void *buf, u32 count);
int  blk_flush(void);

/* FAT32 卷挂载（fat32.c） */
int  fat32_mount(void);
int  fat32_mounted(void);
void fat32_list_root_console(void);   /* 控制台列根目录（诊断用） */
u32  fat32_root_cluster(void);
int  fat32_lookup(u32 dir_cluster, const char *name, struct vnode *out);
u32  fat32_read(struct vnode *node, u64 offset, void *buf, u32 len);

/* 写路径（Stage1.8.1）：新建或覆盖一个根目录文件并落盘
 * 返回 0 成功；<0 失败（-1 未挂载 / -2 空间不足 / -3 目录满 / -4 IO 错） */
int  fat32_write_file(const char *name, const u8 *data, u32 len);
int  fat32_write_file_console(const char *name, const char *text);

/* Stage1.8.7：追加写（文件不存在等同新建；真追加到簇链尾部，不覆盖旧内容） */
int  fat32_append_file(const char *name, const u8 *data, u32 len);

/* Stage2.0：按目录簇操作的写接口与命名空间变更 */
int  fat32_write_file_dir(u32 dir_cluster, const char *name,
                          const u8 *data, u32 len);
int  fat32_append_file_dir(u32 dir_cluster, const char *name,
                           const u8 *data, u32 len);
int  fat32_valid_83(const char *name);
int  fat32_unlink_dir(u32 dir_cluster, const char *name);
int  fat32_rmdir_dir(u32 parent_cluster, const char *name);
int  fat32_mkdir_dir(u32 parent_cluster, const char *name);
int  fat32_rename_dir(u32 old_dir, const char *oldname,
                      u32 new_dir, const char *newname);
int  fat32_truncate_dir(u32 dir_cluster, const char *name, u64 newsize);

/* Stage1.8.7：目录遍历。按序号取第 index 个有效条目
 * 返回 0=找到 / 1=已到末尾 / -1=读盘出错。index 从 0 开始。 */
int  fat32_dir_entry(u32 dir_cluster, u32 index, struct vnode *out);

/* Stage1.8.7：8.3 名通配符匹配（大小写不敏感，支持 * 与 ?） */
int  fat32_match(const char *pat, const char *name);

/* VFS 接口：返回 fd 号，失败返回负数 */
int  vfs_open(const char *path, u32 mode);
int  vfs_read(int fd, void *buf, u32 len);
int  vfs_seek(int fd, u64 offset);
int  vfs_close(int fd);
u64  vfs_size(int fd);
u64  vfs_tell(int fd);                     /* 当前偏移（fseek 用） */
struct file *vfs_fd_get(int fd);           /* Stage2.1：按 fd 取打开文件 */

/* Stage2.0：目录下该名字是否仍被打开的 fd 占用 */
int  vfs_name_busy(u32 dir_cluster, const char *name);

#endif
