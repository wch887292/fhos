#ifndef FHOS_PCI_H
#define FHOS_PCI_H

#include "kernel.h"

/* PCI 配置空间访问（0xCF8/0xCFC 机制） */
u32 pci_read32(u8 bus, u8 dev, u8 func, u8 off);
void pci_write32(u8 bus, u8 dev, u8 func, u8 off, u32 val);
u16 pci_read16(u8 bus, u8 dev, u8 func, u8 off);
void pci_write16(u8 bus, u8 dev, u8 func, u8 off, u16 val);

/* 查找 AHCI 控制器（class=0x01 mass storage, subclass=0x06 SATA, progIF=0x01 AHCI）
 * 返回 0 = 找到（结果写入出参），-1 = 未找到 */
int pci_find_ahci(u8 *bus, u8 *dev, u8 *func);

/* 查找显示控制器（PCI class 0x03，含 QEMU std-vga / Bochs VBE） */
int pci_find_vga(u8 *bus, u8 *dev, u8 *func);

/* 取指定 BAR（index 0..5）的 MMIO 基址；非 MMIO 或未使能返回 0 */
u64 pci_bar_mmio(u8 bus, u8 dev, u8 func, u8 index);

/* 开启内存空间解码 + 总线主控（DMA 必需） */
void pci_enable_device(u8 bus, u8 dev, u8 func);

#endif
