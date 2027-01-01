#ifndef FHOS_FS_H
#define FHOS_FS_H

/* ============================================================
 * Fhzfhos Stage2.0：统一文件系统接口
 *
 * 分层：
 *   控制台 / 未来用户态 ABI
 *          │  fs_*（路径解析、cwd、错误码翻译）
 *   fs_path.c
 *          │  fat32_*_dir（按目录簇操作的 FAT 原语）
 *   fat32.c
 *          │  blk_read/write/flush
 *   ahci / blk.c
 *
 * 旧的根目录专用 API（fat32_write_file 等）保留为薄包装，
 * 避免 Stage1.8 系列系统调用与 verify 断言回归。
 * ============================================================ */

#include "kernel.h"
#include "vfs.h"

/* ---- 统一错误码（对应《后续开发文档》Stage2.0：
 * 不存在 / 权限不足 / 空间不足 / 设备错误 / 文件已占用 必须可区分） ---- */
enum fs_err {
    FS_OK            = 0,
    FS_ERR_IO        = -1,   /* 块设备读写错 / FAT 结构损坏 */
    FS_ERR_NOSPC     = -2,   /* 数据区或目录空间不足 */
    FS_ERR_NOENT     = -3,   /* 路径或最后一段不存在 */
    FS_ERR_EXIST     = -4,   /* 新建/改名目标已存在 */
    FS_ERR_INVAL     = -5,   /* 非法名 / 非法参数 / 跨目录移动目录等 */
    FS_ERR_ISDIR     = -6,   /* 对目录做了文件操作 */
    FS_ERR_NOTDIR    = -7,   /* 路径中间段不是目录 */
    FS_ERR_NOTEMPTY  = -8,   /* rmdir 的目录非空 */
    FS_ERR_BUSY      = -9,   /* 文件仍被 fd 占用 */
    FS_ERR_NAMELEN   = -10,  /* 8.3 名超长或含非法字符（暂不支持长名/中文） */
    FS_ERR_NOFILESYS = -11,  /* 未挂载 FAT32 */
    FS_ERR_RANGE     = -12   /* truncate 长度等参数越界 */
};

const char *fs_strerror(int rc);

/* ---- 路径解析 ---- */

/* 解析一个路径的"父目录 + 最后一段 8.3 名"。
 * 路径可以是绝对（\ 或 / 开头，相对 FAT 根）或相对 cwd；
 * 支持 "." 与 ".."。最后一段不要求存在（创建/改名场景）。
 *
 *   path        输入路径（可含多级分隔符）
 *   out_parent  输出最后一段所在目录的簇号
 *   base        输出大写化后的 8.3 基名（调用方给缓冲，>=13 字节）
 *   base_sz     基名缓冲大小
 *
 * 最后一段不要求存在；需要判存在由调用方自行 fat32_lookup。
 * 返回 FS_OK 或负数错误码。 */
int fs_split(const char *path, u32 *out_parent, char *base, u32 base_sz);

/* 完整解析一个必须存在的路径（chdir/cat/stat 用）。 */
int fs_resolve(const char *path, struct vnode *out);

/* 当前工作目录（内核单会话；未来进程化后挪进 PCB） */
u32  fs_cwd_cluster(void);
const char *fs_cwd_path(void);
int  fs_chdir(const char *path);

/* ---- 高层路径操作（控制台命令直接调用） ---- */
int fs_mkdir(const char *path);
int fs_rmdir(const char *path);
int fs_unlink(const char *path);
int fs_rename(const char *oldpath, const char *newpath);
int fs_truncate(const char *path, u64 newsize);
int fs_ftruncate(int fd, u64 newsize);   /* Stage2.1：按已打开句柄截断 */
int fs_write(const char *path, const u8 *data, u32 len);   /* 覆盖写 */
int fs_append(const char *path, const u8 *data, u32 len);  /* 真追加 */
int fs_stat(const char *path, struct vnode *out);

/* 列目录到控制台；path 为 NULL 或空时列 cwd。 */
void fs_list_console(const char *path);

/* 由 kmain 在挂载成功后调用：cwd 复位到根。 */
void fs_init(void);

#endif
