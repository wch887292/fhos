#include "kernel.h"

/* ============================================================
 * FhRPC 帧格式（串口 115200 8N1）
 *   [0xAA][CMD(1)][LEN_LO(1)][LEN_HI(1)][PAYLOAD(N)][SUM(1)][0xBB]
 *   SUM = CMD + LEN_LO + LEN_HI + PAYLOAD 各字节累加（u8 截断）
 *
 * CMD:
 *   0x01 PING     内核<->fhcode 心跳
 *   0x02 LOG      内核 -> fhcode 日志文本
 *   0x03 CMD      fhcode -> 内核 控制指令（payload[0] 为子命令）
 *   0x04 MEM_DUMP 内核 -> fhcode 内存数据
 *   0x05 ACK      通用应答
 * ============================================================ */

#define FRAME_START   0xAA
#define FRAME_END     0xBB

#define CMD_PING      0x01
#define CMD_LOG       0x02
#define CMD_CMD       0x03
#define CMD_MEM_DUMP  0x04
#define CMD_ACK       0x05

#define SUB_PRINT     0x01
#define SUB_REBOOT    0x02
#define SUB_MEMDUMP   0x03
#define SUB_INFO      0x04
#define SUB_ECHO      0x05

#define RX_BUF_SIZE   1024
#define MAX_PAYLOAD   256

/* ---------- 串口接收环形缓冲（中断写入） ---------- */
static volatile u8  rx_buf[RX_BUF_SIZE];
static volatile u32 rx_head = 0;
static volatile u32 rx_tail = 0;

/* ---------- 解析状态机 ---------- */
static u8  frm[MAX_PAYLOAD];
static u16 frm_pos  = 0;
static u16 frm_need = 0;
static u8  frm_cmd  = 0;
static u8  frm_sum  = 0;
static u8  frm_state = 0;

void fhrpc_on_serial_irq(void)
{
    u32 guard = 0;
    while (serial_rx_ready() && guard++ < 64) {
        u8 c = inb(0x3F8);
        u32 next = (rx_head + 1) % RX_BUF_SIZE;
        if (next != rx_tail) {
            rx_buf[rx_head] = c;
            rx_head = next;
        }
    }
}

/* ---------- 发送 ---------- */
static void send_frame(u8 cmd, const u8 *data, u16 len)
{
    u16 i;
    u8  sum = 0;

    if (len > MAX_PAYLOAD) len = MAX_PAYLOAD;

    serial_putc((char)FRAME_START);
    serial_putc((char)cmd);
    serial_putc((char)(len & 0xFF));
    serial_putc((char)(len >> 8));

    sum += cmd;
    sum += (u8)(len & 0xFF);
    sum += (u8)(len >> 8);

    for (i = 0; i < len; i++) {
        serial_putc((char)data[i]);
        sum += data[i];
    }

    serial_putc((char)sum);
    serial_putc((char)FRAME_END);
}

void fhrpc_log(const char *s)
{
    u16 n = (u16)strlen(s);
    if (n > MAX_PAYLOAD) n = MAX_PAYLOAD;
    send_frame(CMD_LOG, (const u8 *)s, n);
}

void fhrpc_emit_log(const char *s)
{
    fhrpc_log(s);
}

void fhrpc_printf(const char *fmt, ...)
{
    char    buf[MAX_PAYLOAD + 1];
    va_list ap;

    va_start(ap, fmt);
    kvsprintf(buf, (int)sizeof(buf), fmt, ap);
    va_end(ap);

    fhrpc_log(buf);
}

static void send_ack(u8 sub, u8 status)
{
    u8 p[2];
    p[0] = sub;
    p[1] = status;
    send_frame(CMD_ACK, p, 2);
}

/* ---------- 指令实现 ---------- */
static void do_reboot(void)
{
    u8 ack[2] = { SUB_REBOOT, 0 };
    send_frame(CMD_ACK, ack, 2);

    klog("Fhzfhos: reboot requested by fhcode");
    pit_sleep_ms(60);

    /* 先走键盘控制器复位，失败再走三重故障 */
    outb(0x64, 0xFE);
    pit_sleep_ms(50);
    {
        struct { u16 limit; u64 base; } __attribute__((packed)) null_idt = { 0, 0 };
        __asm__ volatile("lidt %0" : : "m"(null_idt));
        __asm__ volatile("int $0x03");
    }
    for (;;) hlt();
}

static void do_memdump(u64 addr, u16 len)
{
    u8  payload[MAX_PAYLOAD];
    u16 done = 0;

    while (done < len) {
        u16 chunk = (u16)(len - done);
        u16 i;
        if (chunk > 64) chunk = 64;

        /* 头 8 字节：64 位地址（小端） */
        for (i = 0; i < 8; i++)
            payload[i] = (u8)((addr + done) >> (8 * i));
        for (i = 0; i < chunk; i++)
            payload[8 + i] = *(volatile u8 *)(u64)(addr + done + i);

        send_frame(CMD_MEM_DUMP, payload, (u16)(8 + chunk));
        done += chunk;
        pit_sleep_ms(2);
    }
}

void kernel_status(char *buf, size_t len)
{
    char tmp[200];
    ksnprintf(tmp, (int)sizeof(tmp),
              "Fhzfhos 0.1.0-64 | ticks=%u (%uHz) | mem_total=%uKB free=%uKB pages",
              pit_ticks(), 100u, (u32)pmm_total_kb(), (u32)pmm_free_pages());
    ksnprintf(buf, (int)len, "%s", tmp);
}

/* ---------- 帧派发 ---------- */
static void dispatch(u8 cmd, u8 *data, u16 len)
{
    switch (cmd) {
    case CMD_PING:
        send_frame(CMD_PING, (const u8 *)"PONG", 4);
        break;

    case CMD_CMD: {
        if (len < 1) { send_ack(0, 1); break; }
        switch (data[0]) {
        case SUB_PRINT: {
            char text[MAX_PAYLOAD + 1];
            u16  n = (u16)(len - 1);
            memcpy(text, data + 1, n);
            text[n] = 0;
            klog("%s", text);
            send_ack(SUB_PRINT, 0);
            break;
        }
        case SUB_REBOOT:
            do_reboot();
            break;
        case SUB_MEMDUMP: {
            u64 addr;
            u16 n;
            if (len < 11) { send_ack(SUB_MEMDUMP, 1); break; }
            addr = (u64)data[1]  | ((u64)data[2]  << 8)  |
                   ((u64)data[3] << 16) | ((u64)data[4] << 24) |
                   ((u64)data[5] << 32) | ((u64)data[6] << 40) |
                   ((u64)data[7] << 48) | ((u64)data[8] << 56);
            n = (u16)(data[9] | (data[10] << 8));
            if (n > 512) n = 512;
            send_ack(SUB_MEMDUMP, 0);
            do_memdump(addr, n);
            break;
        }
        case SUB_INFO: {
            char buf[200];
            kernel_status(buf, sizeof(buf));
            send_frame(CMD_CMD, (const u8 *)buf, (u16)strlen(buf));
            send_ack(SUB_INFO, 0);
            break;
        }
        case SUB_ECHO:
            send_frame(CMD_CMD, data, len);
            break;
        default:
            send_ack(data[0], 2);   /* 未知子命令 */
            break;
        }
        break;
    }

    default:
        send_ack(cmd, 3);           /* 未知命令 */
        break;
    }
}

/* ---------- 逐字节状态机 ---------- */
static void feed_byte(u8 c)
{
    switch (frm_state) {
    case 0:
        if (c == FRAME_START) frm_state = 1;
        break;

    case 1:
        frm_cmd = c;
        frm_sum = c;
        frm_state = 2;
        break;

    case 2:
        frm_need = c;
        frm_sum += c;
        frm_state = 3;
        break;

    case 3:
        frm_need |= (u16)c << 8;
        frm_sum += c;
        frm_pos = 0;
        if (frm_need > MAX_PAYLOAD) { frm_state = 0; break; }
        frm_state = (frm_need == 0) ? 5 : 4;
        break;

    case 4:
        frm[frm_pos++] = c;
        frm_sum += c;
        if (frm_pos >= frm_need) frm_state = 5;
        break;

    case 5:
        if (c == frm_sum) frm_state = 6;
        else frm_state = 0;               /* 校验失败，丢帧 */
        break;

    case 6:
        if (c == FRAME_END) dispatch(frm_cmd, frm, frm_need);
        frm_state = 0;
        break;

    default:
        frm_state = 0;
        break;
    }
}

void fhrpc_poll(void)
{
    while (rx_tail != rx_head) {
        u8 c = rx_buf[rx_tail];
        rx_tail = (rx_tail + 1) % RX_BUF_SIZE;
        feed_byte(c);
    }
}

void fhrpc_init(void)
{
    rx_head = rx_tail = 0;
    frm_state = 0;
    frm_pos = 0;
    frm_need = 0;
    frm_sum = 0;

    fhrpc_log("Fhzfhos-FhRPC v1 ready");
}