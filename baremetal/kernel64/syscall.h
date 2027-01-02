#ifndef FHOS_SYSCALL_H
#define FHOS_SYSCALL_H

#include "kernel.h"

/* Nt* 系统调用号（骨架；命名沿用 Windows Nt 习惯） */
#define SYS_NOP         0
#define SYS_GET_PID     1
#define SYS_YIELD       2
#define SYS_THREAD_EXIT 3
#define SYS_READ_FILE   4
#define SYS_WRITE_FILE  5
#define SYS_LOG         6      /* rdi = 用户态字符串地址，内核打印 */
#define SYS_HEAP_BASE   7      /* 返回用户态堆起点（Stage1.8.2） */
#define SYS_HEAP_LIMIT  8      /* 返回用户态堆上限（不含） */
#define SYS_PGFAULT     9      /* 返回累计按需补页次数（诊断） */

/* Stage1.8.3：Win32 最小 ABI 层的内核后端（只由用户态 stub 页调用） */
#define SYS_W32_GETSTDHANDLE 10
#define SYS_W32_WRITEFILE    11   /* WriteFile/WriteConsoleA：写控制台 */
#define SYS_W32_EXITPROC     12   /* ExitProcess */
#define SYS_W32_SLEEP        13   /* Sleep（毫秒） */
#define SYS_W32_TICKCOUNT    14   /* GetTickCount64（毫秒） */
#define SYS_W32_GETPID       15   /* GetCurrentProcessId */
#define SYS_W32_CLOSEHANDLE  16

/* Stage1.8.4：fhcrt（用户态 CRT 支撑库）的内核后端。
 * 这些号只由 fhcrt 自己的代码用 int 0x80 发起，普通程序接触不到。 */
#define SYS_FC_WRITE 40    /* rdi=buf, rsi=len -> 写控制台 + 串口 */
#define SYS_FC_BRK   41    /* rdi=need -> 新分配的堆块起点（已映射、已清零），0 = 失败 */
#define SYS_FC_EXIT  42    /* rdi=code -> 线程退出，不返回 */
#define SYS_FC_TICKS 43
#define SYS_FC_PUTCH 44    /* rdi=字符（按值传，内核不读用户内存） */

/* Stage1.8.6：fhcrt 的文件 I/O 后端（下一步是 Win32 的 CreateFileA 一族） */
#define SYS_FILE_OPEN     45   /* rdi=用户态文件名, rsi=mode(0 读/1 写) -> fd, 失败 -1 */
#define SYS_FILE_CLOSE    46   /* rdi=fd -> 0 / -1 */
#define SYS_FILE_READ     47   /* rdi=fd, rsi=用户缓冲, rdx=len -> 实际读到的字节数 */
#define SYS_FILE_SEEK     48   /* rdi=fd, rsi=偏移, rdx=whence(0 SET/1 CUR/2 END) -> 新偏移 / -1 */
#define SYS_FILE_WRITEOUT 49   /* rdi=用户态文件名, rsi=用户缓冲, rdx=len -> 落盘字节数 */

/* Stage1.8.7：追加写 + 目录遍历 + Win32 Find 一族 */
#define SYS_FILE_APPEND   50   /* rdi=文件名, rsi=用户缓冲, rdx=len -> 追加字节数 / -1 */
#define SYS_FILE_SIZE     51   /* rdi=文件名 -> 文件大小 / -1（不存在） */
#define SYS_DIR_ENTRY     52   /* rdi=序号(从0起), rsi=用户 struct fdir_raw -> 0 找到/1 结束/-1 错 */
#define SYS_W32_FINDFIRST 53   /* rdi=用户态模式串, rsi=用户 WIN32_FIND_DATAA -> 句柄 / -1 */
#define SYS_W32_FINDNEXT  54   /* rdi=句柄, rsi=用户 WIN32_FIND_DATAA -> 1 有/0 结束/-1 错 */
#define SYS_W32_FINDCLOSE 55   /* rdi=句柄 -> 1 */
#define SYS_W32_GETFILEATTR 56 /* rdi=文件名 -> 属性(0x10 目录/0x20 文件) / -1 不存在 */

/* Stage1.8.9：user32/gdi32 接到内核线性帧缓冲（只由 win32 stub 调用） */
#define SYS_GDI_GETDC        57 /* rdi=hWnd(忽略) -> 魔法 HDC=1，首次调用懒 modeset */
#define SYS_GDI_RELEASEDC    58 /* rdi=hWnd,rsi=hdc -> 1 */
#define SYS_GDI_CREATEBRUSH  59 /* rdi=COLORREF -> 编码画刷句柄 */
#define SYS_GDI_FILLRECT     60 /* rdi=hdc,rsi=RECT*,rdx=HBRUSH -> 非0 */
#define SYS_GDI_SETTEXTCOLOR 61 /* rdi=hdc,rsi=COLORREF -> 旧文字色 */
#define SYS_GDI_SETBKMODE    62 /* rdi=hdc,rsi=mode(1 透明/2 不透明) -> 旧模式 */
#define SYS_GDI_TEXTOUT      63 /* rdi=hdc,rsi=x,rdx=y,r10=字符串 -> 非0 */
#define SYS_GDI_SETBKCOLOR   64 /* rdi=hdc,rsi=COLORREF -> 旧背景色 */

/* ---- Stage2.1：命名空间操作（PE/Win32 文件 API 下沉到 fs_*） ---- */
#define SYS_FS_MKDIR     65 /* rdi=path -> 0 / -1（最近错误走 71） */
#define SYS_FS_RMDIR     66 /* rdi=path -> 0 / -1 */
#define SYS_FS_UNLINK    67 /* rdi=path -> 0 / -1 */
#define SYS_FS_RENAME    68 /* rdi=oldpath, rsi=newpath -> 0 / -1 */
#define SYS_FS_TRUNCATE  69 /* rdi=path, rsi=u64 size -> 0 / -1 */
#define SYS_FS_CHDIR     70 /* rdi=path -> 0 / -1 */
#define SYS_FS_LASTERR   71 /* -> 最近一次 fs_* 负错误码（0=无） */
#define SYS_FS_FTRUNCATE 72 /* rdi=fd, rsi=u64 size -> 0 / -1（按打开句柄截断） */

/* ---- Stage2.2b：用户态输入消息（非阻塞轮询原始键盘/鼠标事件） ---- */
#define SYS_INPUT_POLL   73 /* rdi=用户缓冲, rsi=缓冲字节数 -> 1=事件 0=空 -1=错 */
/* ---- Stage2.2c：阻塞等待输入（无事件时按 tick 睡眠，超时返回） ---- */
#define SYS_INPUT_WAIT   74 /* rdi=缓冲, rsi=大小, rdx=timeout_ms(0=非阻塞) -> 1/0/-1 */

/* 与用户态约定的定长消息（24 字节，字段均为 u32，避免对齐/指针问题） */
struct fhos_input_msg {
    u32 type;   /* 1=键按下 2=键松开（预留 3=鼠标移动 4=按钮） */
    u32 key;    /* 可打印字符 ASCII；功能键为 0（看 sc） */
    u32 sc;     /* PC set-1 scancode（已去 0x80） */
    u32 flags;  /* bit0 shift / bit1 ctrl / bit2 alt / bit3 E0扩展键 */
    s32 x;      /* 预留：鼠标坐标 */
    s32 y;
};

void sys_gdi_reset(u32 pid);   /* 进程退出时清 GDI 状态 */
void sys_gdi_set_window_mode(int on);  /* Stage2.2f1b：PE GDI 重定向到窗口表面 */

void syscall_init(void);

/* SYSCALL 指令不切换栈，进入内核前必须预置一个内核栈顶 */
void syscall_set_kernel_stack(u64 top);

/* int 0x80 与 SYSCALL 共用的统一分发入口
 * 参数：nr, a, b, c, d, e（对应 rax, rdi, rsi, rdx, r10, r8） */
u64 syscall_dispatch(u64 nr, u64 a, u64 b, u64 c, u64 d, u64 e);

#endif
