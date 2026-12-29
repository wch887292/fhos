/* ============================================================
 * AHCI（SATA）存储驱动
 * 链路：PCI 定位控制器 -> 映射 ABAR -> HBA 复位 -> 端口初始化
 *       -> IDENTIFY 取容量 -> READ DMA EXT 读扇区
 *
 * 重要前提：低半区是身份映射，虚拟地址即物理地址，
 * 因此 pmm 分配的缓冲可直接作为 DMA 物理地址。
 * 若后续引入高半区内核映射，dma_phys() 必须相应修改。
 * ============================================================ */

#include "ahci.h"
#include "pci.h"

/* ---------- HBA 全局寄存器偏移 ---------- */
#define HBA_CAP    0x00
#define HBA_GHC    0x04
#define HBA_IS     0x08
#define HBA_PI     0x0C
#define HBA_VS     0x10

/* GHC 位 */
#define GHC_HR     (1u << 0)      /* HBA Reset          */
#define GHC_IE     (1u << 1)      /* Interrupt Enable   */
#define GHC_AE     (1u << 31)     /* AHCI Enable        */

/* ---------- 端口寄存器偏移（基址 0x100 + port*0x80） ---------- */
#define P_CLB    0x00
#define P_CLBU   0x04
#define P_FB     0x08
#define P_FBU    0x0C
#define P_IS     0x10
#define P_IE     0x14
#define P_CMD    0x18
#define P_TFD    0x20
#define P_SIG    0x24
#define P_SSTS   0x28
#define P_SERR   0x30
#define P_CI     0x38

/* PxCMD 位 */
#define CMD_ST    (1u << 0)       /* Start               */
#define CMD_FRE   (1u << 4)       /* FIS Receive Enable  */
#define CMD_FR    (1u << 14)      /* FIS Receive Running */
#define CMD_CR    (1u << 15)      /* Command List Running*/

/* PxIS 错误位 */
#define IS_TFES   (1u << 30)      /* Task File Error     */
#define IS_HBDS   (1u << 29)
#define IS_HBFS   (1u << 28)
#define IS_IFS    (1u << 27)
#define IS_OFS    (1u << 26)
#define IS_ERR_MASK (IS_TFES | IS_HBDS | IS_HBFS | IS_IFS | IS_OFS)

#define SIG_ATA   0x00000101u

/* ATA 命令 */
#define ATA_READ_DMA_EXT  0x25
#define ATA_WRITE_DMA_EXT 0x35
#define ATA_FLUSH_CACHE_EXT 0xEA
#define ATA_IDENTIFY      0xEC

#define MAX_PORTS 32

/* ---------- 数据结构 ---------- */

struct ahci_cmd_hdr {          /* 32 字节 */
    u16 flags;                 /* [4:0] CFL, [5] W */
    u16 prdtl;
    u32 prdbc;
    u32 ctba;
    u32 ctbau;
    u32 rsv[4];
} __attribute__((packed));

struct ahci_prdt {             /* 16 字节 */
    u32 dba;
    u32 dbau;
    u32 rsv;
    u32 dbc;                   /* [21:0] 字节数-1, [31] I */
} __attribute__((packed));

#define FIS_H2D_REG 0x27

/* ---------- 驱动状态 ---------- */

static volatile u32 *hba = NULL;
static u32 hba_pi = 0;
static int active_port = -1;
static u64 dev_sectors = 0;
static char dev_model[41];

static struct ahci_cmd_hdr *cmdlist = NULL;   /* 32 槽，1KB，需 1KB 对齐 */
static u8  *fisbuf  = NULL;                   /* 256B，需 256B 对齐 */
static u8  *cmdtbl  = NULL;                   /* 命令表，需 128B 对齐 */
static u16 ident_buf[256] __attribute__((aligned(4096)));

/* ---------- 基础访问 ---------- */

#define HBA_R(o)        (hba[(o) / 4])
#define PORT_R(p, o)    (hba[(0x100 + (p) * 0x80 + (o)) / 4])

static u64 dma_phys(void *p)
{
    /* 身份映射：虚拟地址即物理地址 */
    return (u64)p;
}

static int wait_bits(volatile u32 *reg, u32 mask, u32 want, u32 spin)
{
    while (spin--) {
        if ((*reg & mask) == want) return 0;
    }
    return -1;
}

static void barrier(void) { __asm__ volatile("" ::: "memory"); }

/* ---------- 端口初始化 ---------- */

static int port_init(u32 port)
{
    u32 spin;

    /* 1. 等命令引擎与 FIS 引擎停下 */
    PORT_R(port, P_CMD) &= ~(CMD_ST | CMD_FRE);
    if (wait_bits(&PORT_R(port, P_CMD), CMD_CR | CMD_FR, 0, 20000000u) != 0)
        return -3;

    /* 2. 挂上命令列表与 FIS 缓冲 */
    HBA_R(HBA_IS) = 1u << port;
    PORT_R(port, P_CLB)  = (u32)dma_phys(cmdlist);
    PORT_R(port, P_CLBU) = (u32)(dma_phys(cmdlist) >> 32);
    PORT_R(port, P_FB)   = (u32)dma_phys(fisbuf);
    PORT_R(port, P_FBU)  = (u32)(dma_phys(fisbuf) >> 32);

    /* 3. 清错误状态 */
    PORT_R(port, P_IS)   = 0xFFFFFFFFu;
    PORT_R(port, P_SERR) = 0xFFFFFFFFu;

    /* 4. 启动 FIS 接收引擎，等 FR 置位 */
    PORT_R(port, P_CMD) |= CMD_FRE;
    if (wait_bits(&PORT_R(port, P_CMD), CMD_FR, CMD_FR, 20000000u) != 0)
        return -4;

    /* 5. 启动命令引擎 */
    PORT_R(port, P_CMD) |= CMD_ST;
    spin = 1000;
    while (spin-- && (PORT_R(port, P_CMD) & CMD_CR) == 0) { }

    return 0;
}

/* ---------- 命令下发 ---------- */

/* 构造 H2D Register FIS（20 字节） */
static void build_cfis(u8 *fis, u8 cmd, u64 lba, u16 count)
{
    memset(fis, 0, 64);
    fis[0] = FIS_H2D_REG;
    fis[1] = 0x80;                       /* C=1：本例承载命令 */
    fis[2] = cmd;
    fis[3] = 0;                          /* featurel */
    fis[4] = (u8)(lba & 0xFF);
    fis[5] = (u8)((lba >> 8) & 0xFF);
    fis[6] = (u8)((lba >> 16) & 0xFF);
    fis[7] = 0x40;                       /* device：LBA 模式 */
    fis[8] = (u8)((lba >> 24) & 0xFF);
    fis[9] = (u8)((lba >> 32) & 0xFF);
    fis[10] = (u8)((lba >> 40) & 0xFF);
    fis[11] = 0;                         /* featureh */
    fis[12] = (u8)(count & 0xFF);
    fis[13] = (u8)((count >> 8) & 0xFF);
    fis[14] = 0;
    fis[15] = 0;
}

/* 下发一条 DMA 命令（读 / 写共用）并等待完成。
 * 读用 0x25 READ DMA EXT，写用 0x35 WRITE DMA EXT：
 * 两者命令表结构一致，只差 CFIS 的命令字，所以合成一个函数，
 * 避免 future 里读写两套代码各自漂移。 */
static int do_dma(u32 port, u64 lba, void *buf, u16 count, u8 cmd)
{
    struct ahci_cmd_hdr *h;
    struct ahci_prdt *prd;
    u32 bytes = (u32)count * AHCI_SECTOR_SIZE;
    u32 spin;
    int rc = 0;

    /* 端口就绪条件（AHCI 规范）：
     *   CR（命令列表运行）必须为 1 —— port_init 已经把 ST 打开了；
     *   FR（FIS 接收运行）必须为 1；
     *   真正判断"空闲"的是 PxCI == 0（没有未完成的命令槽）。
     * 原先这里错误地等 CR==0：port_init 之后 CR 恒为 1，
     * IDENTIFY 永远返回 -5。这是接上真盘才暴露的 bug。 */
    if (wait_bits(&PORT_R(port, P_CMD), CMD_CR, CMD_CR, 20000000u) != 0) return -5;
    if (wait_bits(&PORT_R(port, P_CMD), CMD_FR, CMD_FR, 20000000u) != 0) return -6;
    if (wait_bits(&PORT_R(port, P_CI), 0xFFFFFFFFu, 0, 20000000u) != 0) return -9;

    PORT_R(port, P_IS) = 0xFFFFFFFFu;

    /* 命令头（槽 0） */
    h = &cmdlist[0];
    memset(h, 0, sizeof(*h));
    h->flags  = 5;                        /* CFL=5 DWORD = 20 字节 FIS */
    h->prdtl  = 1;
    h->ctba   = (u32)dma_phys(cmdtbl);
    h->ctbau  = (u32)(dma_phys(cmdtbl) >> 32);

    /* 命令表：CFIS + PRDT */
    build_cfis(cmdtbl, cmd, lba, count);
    prd = (struct ahci_prdt *)(cmdtbl + 0x80);
    memset(prd, 0, sizeof(*prd));
    prd->dba  = (u32)dma_phys(buf);
    prd->dbau = (u32)(dma_phys(buf) >> 32);
    prd->dbc  = (bytes - 1) | 0x80000000u;   /* I=1 */

    barrier();

    /* 投递：写 PxCI bit0 */
    PORT_R(port, P_CI) = 1;
    barrier();

    /* 等完成：CI bit0 清零 */
    spin = 200000000u;
    while (spin--) {
        if ((PORT_R(port, P_CI) & 1u) == 0) break;
    }
    if (spin == 0) rc = -7;                        /* 超时 */
    else if (PORT_R(port, P_IS) & IS_ERR_MASK) rc = -8;

    PORT_R(port, P_IS) = 0xFFFFFFFFu;
    return rc;
}

/* ---------- IDENTIFY ---------- */

static void parse_identify(void)
{
    u16 *id = ident_buf;
    u64 lba48, lba28;
    int i;

    lba48 = (u64)id[100] | ((u64)id[101] << 16)
          | ((u64)id[102] << 32) | ((u64)id[103] << 48);
    lba28 = (u64)id[60] | ((u64)id[61] << 16);
    dev_sectors = lba48 ? lba48 : lba28;

    /* 型号：word 27..46，逐字高低字节交换 */
    for (i = 0; i < 20; i++) {
        u16 w = id[27 + i];
        dev_model[i * 2]     = (char)(w >> 8);
        dev_model[i * 2 + 1] = (char)(w & 0xFF);
    }
    dev_model[40] = 0;
    for (i = 39; i >= 0 && (dev_model[i] == ' ' || dev_model[i] == 0); i--)
        dev_model[i] = 0;
}

static int do_identify(u32 port)
{
    struct ahci_cmd_hdr *h;
    u32 spin;

    if (wait_bits(&PORT_R(port, P_CMD), CMD_CR, CMD_CR, 20000000u) != 0) return -5;
    if (wait_bits(&PORT_R(port, P_CMD), CMD_FR, CMD_FR, 20000000u) != 0) return -6;
    if (wait_bits(&PORT_R(port, P_CI), 0xFFFFFFFFu, 0, 20000000u) != 0) return -9;

    PORT_R(port, P_IS) = 0xFFFFFFFFu;

    h = &cmdlist[0];
    memset(h, 0, sizeof(*h));
    h->flags = 5;
    h->prdtl = 1;                          /* 256 字 = 512 字节，一项足够 */
    h->ctba  = (u32)dma_phys(cmdtbl);
    h->ctbau = (u32)(dma_phys(cmdtbl) >> 32);

    build_cfis(cmdtbl, ATA_IDENTIFY, 0, 1);
    {
        struct ahci_prdt *prd = (struct ahci_prdt *)(cmdtbl + 0x80);
        memset(prd, 0, sizeof(*prd));
        prd->dba  = (u32)dma_phys(ident_buf);
        prd->dbau = (u32)(dma_phys(ident_buf) >> 32);
        prd->dbc  = (512 - 1) | 0x80000000u;
    }

    barrier();
    PORT_R(port, P_CI) = 1;
    barrier();

    spin = 200000000u;
    while (spin--) {
        if ((PORT_R(port, P_CI) & 1u) == 0) break;
    }
    PORT_R(port, P_IS) = 0xFFFFFFFFu;
    return spin ? 0 : -7;
}

/* ---------- 初始化 ---------- */

int ahci_init(void)
{
    u8 bus = 0, dev = 0, func = 0;
    u64 abar;
    u32 port;
    int rc;

    if (pci_find_ahci(&bus, &dev, &func) != 0) return -1;   /* 无 AHCI */

    pci_enable_device(bus, dev, func);          /* MEM + BUS MASTER */

    abar = pci_bar_mmio(bus, dev, func, 5);     /* BAR5 = ABAR */
    if (!abar) return -2;

    /* ABAR 在 E820 reserved 区，必须先建立 MMIO 映射 */
    if (paging_map_mmio(abar, 0x2000) != 0) return -2;

    hba = (volatile u32 *)abar;

    /* 开启 AHCI 模式 */
    HBA_R(HBA_GHC) |= GHC_AE;

    /* HBA 复位（失败不致命，BIOS 可能已初始化好） */
    HBA_R(HBA_GHC) |= GHC_HR;
    wait_bits(&HBA_R(HBA_GHC), GHC_HR, 0, 100000000u);
    HBA_R(HBA_GHC) |= GHC_AE;

    /* 分配 DMA 结构 */
    cmdlist = (struct ahci_cmd_hdr *)pmm_alloc_page();
    fisbuf  = (u8 *)pmm_alloc_page();
    cmdtbl  = (u8 *)pmm_alloc_page();
    if (!cmdlist || !fisbuf || !cmdtbl) return -3;

    memset((void *)cmdlist, 0, 4096);
    memset(fisbuf, 0, 4096);
    memset(cmdtbl, 0, 4096);

    hba_pi = HBA_R(HBA_PI);
    klog("ahci: abar=0x%x PI=0x%x CAP=0x%x VS=0x%x",
         (u32)abar, hba_pi, HBA_R(HBA_CAP), HBA_R(HBA_VS));
    if (!hba_pi) {
        klog("ahci: HBA reports no implemented port (PI=0)");
        return -4;
    }

    /* 找第一个接 ATA 盘的端口 */
    for (port = 0; port < MAX_PORTS; port++) {
        u32 sig, ssts, det;
        if (!(hba_pi & (1u << port))) continue;

        sig  = PORT_R(port, P_SIG);
        ssts = PORT_R(port, P_SSTS);
        klog("ahci: probe port %u clb=0x%x ssts=0x%x sig=0x%x tfd=0x%x",
             port, PORT_R(port, P_CLB), ssts, sig, PORT_R(port, P_TFD));
        det  = ssts & 0xF;                /* 0=无设备 1=已连接未就绪 3=就绪 */

        /* DET 必须为 3（设备已连接并就绪），否则端口上根本没有盘 */
        if (det != 3) {
            klog("ahci: port %u not ready (DET=%u SIG=0x%x)", port, det, sig);
            continue;
        }
        /* 不拿 PxSIG 当门槛：部分实现（含 QEMU 的 ich9-ahci）在端口
         * 未做 COMRESET 前读到的是 0xFFFFFFFF。DET==3 才说明真的接着盘，
         * 是不是 ATA 盘交给 IDENTIFY 自己回答。 */
        (void)sig;

        rc = port_init(port);
        if (rc != 0) {
            klog("ahci: port %u init failed (rc=%d)", port, rc);
            continue;
        }

        rc = do_identify(port);
        if (rc != 0) {
            klog("ahci: port %u IDENTIFY failed (rc=%d)", port, rc);
            continue;
        }

        parse_identify();
        active_port = (int)port;
        klog("ahci: port %u online, model='%s'", port, dev_model);
        return 0;
    }
    return -5;
}

int ahci_present(void) { return active_port >= 0; }

u64 ahci_sector_count(void) { return dev_sectors; }

/* ---------- 对外读接口 ---------- */

int ahci_read(u64 lba, void *buf, u32 count)
{
    u32 done = 0;

    if (active_port < 0) return -1;
    if (!count) return 0;
    if (dev_sectors && lba + count > dev_sectors) return -2;

    /* 单次 DMA 最多 128 扇区（64KB），超出分段 */
    while (done < count) {
        u32 chunk = count - done;
        int rc;
        if (chunk > 128) chunk = 128;
        rc = do_dma((u32)active_port,
                         lba + done,
                         (u8 *)buf + (u64)done * AHCI_SECTOR_SIZE,
                         (u16)chunk, ATA_READ_DMA_EXT);
        if (rc != 0) return rc;
        done += chunk;
    }
    return 0;
}

/* ---------- 对外写接口（Stage1.8.1） ---------- */

/* 刷新设备写缓存：WRITE DMA EXT 完成后数据可能还在盘缓存里，
 * 掉电就丢。要想"重启后还能读到"，写完必须发 FLUSH CACHE EXT。 */
int ahci_flush(void)
{
    u32 port = (u32)active_port;
    struct ahci_cmd_hdr *h;
    u32 spin;

    if (active_port < 0) return -1;

    if (wait_bits(&PORT_R(port, P_CMD), CMD_CR, CMD_CR, 20000000u) != 0) return -5;
    if (wait_bits(&PORT_R(port, P_CI), 0xFFFFFFFFu, 0, 20000000u) != 0) return -9;

    PORT_R(port, P_IS) = 0xFFFFFFFFu;

    h = &cmdlist[0];
    memset(h, 0, sizeof(*h));
    h->flags = 5;
    h->prdtl = 0;                            /* 无数据传输 */
    h->ctba  = (u32)dma_phys(cmdtbl);
    h->ctbau = (u32)(dma_phys(cmdtbl) >> 32);
    build_cfis(cmdtbl, ATA_FLUSH_CACHE_EXT, 0, 0);

    barrier();
    PORT_R(port, P_CI) = 1;
    barrier();

    spin = 200000000u;
    while (spin--) {
        if ((PORT_R(port, P_CI) & 1u) == 0) break;
    }
    PORT_R(port, P_IS) = 0xFFFFFFFFu;
    return spin ? 0 : -7;
}

int ahci_write(u64 lba, const void *buf, u32 count)
{
    u32 done = 0;

    if (active_port < 0) return -1;
    if (!count) return 0;
    if (dev_sectors && lba + count > dev_sectors) return -2;

    while (done < count) {
        u32 chunk = count - done;
        int rc;
        if (chunk > 128) chunk = 128;
        rc = do_dma((u32)active_port,
                    lba + done,
                    (void *)((const u8 *)buf + (u64)done * AHCI_SECTOR_SIZE),
                    (u16)chunk, ATA_WRITE_DMA_EXT);
        if (rc != 0) return rc;
        done += chunk;
    }
    return 0;
}

void ahci_dump_console(void)
{
    if (active_port < 0) {
        console_printf("ahci: no device\n");
        return;
    }
    console_printf("ahci: port=%d sig=ATA model=%s\n",
                   active_port, dev_model);
    console_printf("ahci: sectors=%u  (%u MB)\n",
                   (u32)dev_sectors, (u32)(dev_sectors / 2048));
}
