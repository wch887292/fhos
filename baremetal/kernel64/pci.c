/* ============================================================
 * PCI 配置空间访问与设备枚举
 * - 传统 0xCF8/0xCFC 机制（Legacy BIOS 环境普遍可用）
 * - 用于定位 AHCI 控制器并取得其 BAR5（ABAR）
 * ============================================================ */

#include "pci.h"

#define PCI_CONFIG_ADDR 0xCF8
#define PCI_CONFIG_DATA 0xCFC

static u32 pci_address(u8 bus, u8 dev, u8 func, u8 off)
{
    return 0x80000000u
         | ((u32)bus  << 16)
         | ((u32)(dev & 0x1F) << 11)
         | ((u32)(func & 0x07) << 8)
         | ((u32)(off & 0xFC));
}

u32 pci_read32(u8 bus, u8 dev, u8 func, u8 off)
{
    outl(PCI_CONFIG_ADDR, pci_address(bus, dev, func, off));
    return inl(PCI_CONFIG_DATA);
}

void pci_write32(u8 bus, u8 dev, u8 func, u8 off, u32 val)
{
    outl(PCI_CONFIG_ADDR, pci_address(bus, dev, func, off));
    outl(PCI_CONFIG_DATA, val);
}

u16 pci_read16(u8 bus, u8 dev, u8 func, u8 off)
{
    u32 v = pci_read32(bus, dev, func, off & 0xFC);
    return (u16)((v >> ((off & 2) * 8)) & 0xFFFF);
}

void pci_write16(u8 bus, u8 dev, u8 func, u8 off, u16 val)
{
    u32 v = pci_read32(bus, dev, func, off & 0xFC);
    u32 shift = (off & 2) * 8;
    v &= ~(0xFFFFu << shift);
    v |= ((u32)val) << shift;
    pci_write32(bus, dev, func, off & 0xFC, v);
}

int pci_find_ahci(u8 *out_bus, u8 *out_dev, u8 *out_func)
{
    u32 bus, dev, func;

    for (bus = 0; bus < 256; bus++) {
        for (dev = 0; dev < 32; dev++) {
            u32 id = pci_read32((u8)bus, (u8)dev, 0, 0x00);
            if ((id & 0xFFFF) == 0xFFFF) continue;      /* 设备不存在 */

            for (func = 0; func < 8; func++) {
                u32 cls = pci_read32((u8)bus, (u8)dev, (u8)func, 0x08);
                u32 klass    = (cls >> 24) & 0xFF;
                u32 subclass = (cls >> 16) & 0xFF;
                u32 prog_if  = (cls >> 8)  & 0xFF;

                if (klass == 0x01 && subclass == 0x06 && prog_if == 0x01) {
                    *out_bus = (u8)bus;
                    *out_dev = (u8)dev;
                    *out_func = (u8)func;
                    return 0;
                }
                /* 单功能设备不必继续探测 func 1..7 */
                if (func == 0) {
                    u32 ht = pci_read32((u8)bus, (u8)dev, 0, 0x0C);
                    if (((ht >> 16) & 0x80) == 0) break;
                }
            }
        }
    }
    return -1;
}

int pci_find_vga(u8 *out_bus, u8 *out_dev, u8 *out_func)
{
    u32 bus, dev, func;

    for (bus = 0; bus < 256; bus++) {
        for (dev = 0; dev < 32; dev++) {
            u32 id = pci_read32((u8)bus, (u8)dev, 0, 0x00);
            if ((id & 0xFFFF) == 0xFFFF) continue;

            for (func = 0; func < 8; func++) {
                u32 cls = pci_read32((u8)bus, (u8)dev, (u8)func, 0x08);
                u32 klass    = (cls >> 24) & 0xFF;
                u32 subclass = (cls >> 16) & 0xFF;
                (void)subclass;
                /* 0x03 = 显示控制器（VGA/兼容、3D、其他显示） */
                if (klass == 0x03) {
                    *out_bus = (u8)bus;
                    *out_dev = (u8)dev;
                    *out_func = (u8)func;
                    return 0;
                }
                if (func == 0) {
                    u32 ht = pci_read32((u8)bus, (u8)dev, 0, 0x0C);
                    if (((ht >> 16) & 0x80) == 0) break;
                }
            }
        }
    }
    return -1;
}

u64 pci_bar_mmio(u8 bus, u8 dev, u8 func, u8 index)
{
    u8 off = (u8)(0x10 + index * 4);
    u32 lo = pci_read32(bus, dev, func, off);
    u64 addr;

    if (lo & 0x1) return 0;                     /* I/O 空间，不是 MMIO */
    if (((lo >> 1) & 0x3) == 0x2) {             /* 64 位 BAR */
        u32 hi = pci_read32(bus, dev, func, (u8)(off + 4));
        addr = ((u64)hi << 32) | (u64)(lo & ~0xFULL);
    } else {
        addr = (u64)(lo & ~0xFULL);
    }
    return addr;
}

/* 开启内存空间解码 + 总线主控（DMA 必需） */
void pci_enable_device(u8 bus, u8 dev, u8 func)
{
    u16 cmd = pci_read16(bus, dev, func, 0x04);
    cmd |= 0x0002;      /* Memory Space Enable */
    cmd |= 0x0004;      /* Bus Master Enable  */
    pci_write16(bus, dev, func, 0x04, cmd);
}
