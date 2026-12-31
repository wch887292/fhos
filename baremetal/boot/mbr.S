/* ============================================================
 * Fhzfhos Stage1 - MBR (512 bytes, 16-bit real mode)
 * 职责：仅做一件事——把 Stage2 从磁盘 LBA1 起读入 0x0000:0x7E00 并跳过去。
 * 磁盘访问使用 BIOS INT13h AH=42h（LBA 扩展读），U 盘与硬盘通用。
 * ============================================================ */

.code16
.section .text
.globl _start

_start:
    cli
    xorw    %ax, %ax
    movw    %ax, %ds
    movw    %ax, %es
    movw    %ax, %ss
    movw    $0x7C00, %sp
    sti

    /* 保存 BIOS 传入的启动盘号（DL） */
    movb    %dl, drive

    /* 复位磁盘 */
    xorw    %ax, %ax
    movb    drive, %dl
    int     $0x13

    /* 初始化 DAP：目标物理地址 0x7E00，起始 LBA=1
     * 注意：DAP 的 buffer 字段是 seg:off，物理地址 = seg*16 + off，
     * 所以线性 0x7E00 必须填段值 0x07E0，不能填 0x7E00
     * （填 0x7E00 会落到物理 0x7E000，Stage2 载入错误位置） */
    movw    $0x07E0, dap_seg
    movw    $0x0000, dap_off
    movl    $1, dap_lba
    movl    $0, dap_lba + 4

    movw    $STAGE2_SECTORS, %cx
read_loop:
    pushw   %cx
    movb    drive, %dl
    movw    $dap, %si
    movb    $0x42, %ah
    int     $0x13
    jc      disk_error
    popw    %cx

    /* 目标段 += 512B(0x20 段落)，LBA += 1 */
    addw    $0x20, dap_seg
    addl    $1, dap_lba
    loop    read_loop

    /* 远跳进入 Stage2 */
    ljmp    $0x0000, $0x7E00

disk_error:
    movw    $errmsg, %si
print_loop:
    lodsb
    testb   %al, %al
    jz      halt
    movb    $0x0E, %ah
    movw    $0x0007, %bx
    int     $0x10
    jmp     print_loop
halt:
    cli
    hlt
    jmp     halt

/* ---------- 数据区 ---------- */
drive:      .byte 0

dap:
    .byte 0x10, 0x00        /* 结构长度 16，保留 */
    .word 1                 /* 每次读 1 扇区 */
dap_off:    .word 0
dap_seg:    .word 0
dap_lba:    .long 0, 0

errmsg:     .asciz "Fhzfhos: boot disk read error"

/* MBR 签名 */
.org 510
.word 0xAA55