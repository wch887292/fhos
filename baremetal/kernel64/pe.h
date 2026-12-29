#ifndef FHOS_PE_H
#define FHOS_PE_H

#include "kernel.h"

/* ============================================================
 * PE/COFF（PE32+）装载器 —— Stage1.7 的 Stage2 前置件
 *
 * 只实现"把映像摆到内存并给出入口地址"，不做：
 *   - 导入表解析 / 重定位（我们的测试 PE 是位置固定、无导入的）
 *   - Windows API 层（kernel32/ntdll 那段属于后续 Stage2 的大头）
 * 失败返回负错误码，成功返回 0 并写出入口虚拟地址与映像大小。
 * ============================================================ */

#define PE_IMAGE_VADDR   0x0000008000000000ULL   /* 与 USER_CODE_VADDR 一致 */
/* Stage1.8.2：叶子从 2MB 大页换成 4KB 页，映像上限从 2MB 提到 32MB。
 * 上限仍受用户段 PD 窗口（PD[0..15]）与 USER_STACK_BASE 约束，不能乱调。 */
#define PE_MAX_IMAGE     0x2000000ULL            /* 32MB 上限 */

/* src=文件缓冲，dst=2MB 映像页（会被清零并铺开），两者不得重叠 */
int pe_load(const u8 *src, u64 file_size, u8 *dst,
            u64 *out_entry, u64 *out_image_size, u64 *out_entry_rva);

/* Stage1.8.2 起的正式装载路径：直接把映像按 4KB 页铺进用户地址空间，
 * 不再需要一整块连续的 32MB 缓冲。pml4 由 paging_create_user_space 给出。 */
int pe_map_into(u64 *pml4, const u8 *src, u64 file_size,
                u64 *out_entry, u64 *out_image_size, u64 *out_entry_rva);

#endif
