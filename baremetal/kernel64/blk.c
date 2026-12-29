/* ============================================================
 * 块设备读取层
 * 当前后端：AHCI（SATA）驱动
 * 上层（FAT32 / VFS）只认这个按扇区读的接口。
 * ============================================================ */

#include "vfs.h"
#include "ahci.h"

int blk_read(u64 sector, void *buf, u32 count)
{
    if (!ahci_present()) return -1;      /* 无块设备 */
    return ahci_read(sector, buf, count);
}
