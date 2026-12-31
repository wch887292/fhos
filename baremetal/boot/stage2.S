/* ============================================================
 * Fhzfhos Stage2 - 实模式加载器 -> 保护模式跳板
 * 磁盘布局（LBA，512B/扇区）：
 *   0          MBR
 *   1..31      Stage2 自身（31 扇区）
 *   32..127    boot32（96 扇区，加载到 0x10000）
 *   128..639   kernel64（512 扇区，加载到物理 0x1C000）
 * 流程：读 boot32 -> 读 kernel64 -> 采集 E820 -> 开 A20 -> 保护模式跳 0x10000
 * ============================================================ */

.code16
.section .text
.globl _stage2

_stage2:
    cli
    xorw    %ax, %ax
    movw    %ax, %ds
    movw    %ax, %es
    movw    %ax, %ss
    movw    $0x7000, %sp

    /* 清屏 */
    movb    $0x00, %ah
    movb    $0x03, %al
    int     $0x10

    movb    %dl, drive

    /* ---------- 读 boot32：96 扇区 -> 0x10000 ---------- */
    movw    $0x1000, dap_seg
    movw    $0x0000, dap_off
    movl    $BOOT32_LBA, dap_lba
    movl    $0, dap_lba + 4

    movw    $2, boot32_batches
boot32_loop:
    pushw   boot32_batches
    cmpw    $2, boot32_batches
    jne     1f
    movw    $64, dap_count        /* 第一批 64 扇区 */
    jmp     2f
1:
    movw    $32, dap_count         /* 第二批 32 扇区 */
2:
    movb    drive, %dl
    movw    $dap, %si
    movb    $0x42, %ah
    int     $0x13
    jc      read_error
    popw    boot32_batches
    addw    $0x800, dap_seg
    addl    $64, dap_lba
    decw    boot32_batches
    jnz     boot32_loop

    /* ---------- 读 kernel64：512 扇区 -> 0x1C000（1MB 内可达） ---------- */
    movw    $0x1C00, dap_seg
    movw    $0x0000, dap_off
    movl    $KERNEL64_LBA, dap_lba
    movl    $0, dap_lba + 4

    movw    $8, kernel64_batches
kernel64_loop:
    pushw   kernel64_batches
    movw    $64, dap_count
    movb    drive, %dl
    movw    $dap, %si
    movb    $0x42, %ah
    int     $0x13
    jc      read_error
    popw    kernel64_batches
    addw    $0x800, dap_seg
    addl    $64, dap_lba
    decw    kernel64_batches
    jnz     kernel64_loop

    /* ---------- E820 内存映射 -> 0x5000 ---------- */
    movl    $0, 0x5000
    xorl    %ebx, %ebx
    movl    $0x5010, %esi
e820_next:
    movl    $0x534D4150, %edx
    movl    $0xE820, %eax
    movl    $24, %ecx
    movl    %esi, %edi
    int     $0x15
    jc      e820_done
    cmpl    $0x534D4150, %eax
    jne     e820_done
    cmpl    $0, %ecx
    je      e820_done
    addl    $24, %esi
    incl    0x5000
    testl   %ebx, %ebx
    jne     e820_next
e820_done:

    /* ---------- 打开 A20 ---------- */
    inb     $0x92, %al
    orb     $0x02, %al
    andb    $0xFE, %al
    outb    %al, $0x92

    /* ---------- 装 GDT，进 32 位保护模式 ---------- */
    lgdt    gdt_desc

    movl    %cr0, %eax
    orl     $0x00000001, %eax
    movl    %eax, %cr0

    ljmp    $0x08, $pm_entry

read_error:
    movw    $errmsg, %si
3:
    lodsb
    testb   %al, %al
    jz      4f
    movb    $0x0E, %ah
    movw    $0x0007, %bx
    int     $0x10
    jmp     3b
4:
    cli
    hlt
    jmp     4b

/* ================= 32 位保护模式入口 ================= */
.code32
.globl pm_entry
pm_entry:
    movw    $0x10, %ax
    movw    %ax, %ds
    movw    %ax, %es
    movw    %ax, %fs
    movw    %ax, %gs
    movw    %ax, %ss
    movl    $0x70000, %esp

    /* 跳 boot32 入口（固定 0x10000，间接调用避免重定位） */
    movl    $0x10000, %eax
    call    *%eax

5:
    cli
    hlt
    jmp     5b

/* ================= 数据 ================= */
.align 8
gdt:
    .quad 0x0000000000000000        /* null */
    .quad 0x00CF9A000000FFFF        /* 0x08 code: 32bit */
    .quad 0x00CF92000000FFFF        /* 0x10 data */
gdt_end:

gdt_desc:
    .word gdt_end - gdt - 1
    .long gdt

drive:          .byte 0
boot32_batches: .word 0
kernel64_batches: .word 0
dap:
    .byte 0x10, 0x00
dap_count:      .word 64
dap_off:        .word 0
dap_seg:        .word 0
dap_lba:        .long 0, 0
errmsg:         .asciz "Fhzfhos: load error"