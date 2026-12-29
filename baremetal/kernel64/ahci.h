#ifndef FHOS_AHCI_H
#define FHOS_AHCI_H

#include "kernel.h"

#define AHCI_SECTOR_SIZE 512u

/* 初始化 AHCI：PCI 定位 -> MMIO 映射 -> HBA/端口初始化 -> IDENTIFY
 * 返回 0 成功，负数失败码 */
int  ahci_init(void);
int  ahci_present(void);

/* 读扇区（LBA48）。buf 必须是物理地址 == 虚拟地址的低半区内核缓冲 */
int  ahci_read(u64 lba, void *buf, u32 count);
int  ahci_write(u64 lba, const void *buf, u32 count);
int  ahci_flush(void);

/* 设备信息（IDENTIFY 结果） */
u64  ahci_sector_count(void);
void ahci_dump_console(void);

#endif
