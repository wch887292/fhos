/* ============================================================
 * 最小 Win32 ABI 层实现（Stage1.8.3）
 *
 * 只做三件事：
 *   - 用户内存逐页读写（导入表在用户地址空间里，内核要能读）
 *   - 在用户空间造一页 stub（每 32 字节一个符号）
 *   - 遍历 IMAGE_IMPORT_DESCRIPTOR / thunk 数组，把 IAT 补成 stub 地址
 * ============================================================ */

#include "win32.h"
#include "usermode.h"     /* USER_STACK_TOP / USER_STACK_BASE */
/* fhcrt 导出符号：名字 + 在库镜像里的偏移（库装在固定地址，偏移即地址低位） */
struct fhcrt_sym { const char *name; u32 off; };
#include "fhcrt_syms.h"      /* 由 tools/mkfhcrt.py 从 fhcrt 目标文件生成 */

/* fhcrt 的裸镜像（Makefile 里 ld -r -b binary 打进来的） */
extern u8 _binary_fhcrt_bin_start[];
extern u8 _binary_fhcrt_bin_end[];

#define PE_IMAGE_VADDR_   0x0000008000000000ULL
#define DIR_IMPORT_OFF    120u        /* PE32+ 可选头里 DataDirectory[1] 的偏移 */
#define IMP_DESC_SIZE     20u

/* Windows 调用约定 -> Fhzfhos 调用约定 的胶水模式 */
#define WM_NONE  0u                   /* 无参数 */
#define WM_ARG1  1u                   /* rcx -> rdi */
#define WM_ARG4  2u                   /* rcx,rdx,r8,r9 -> rdi,rsi,rdx,r10（WriteFile 系） */
#define WM_EXIT  3u                   /* rcx -> rdi，syscall 后 hlt 不再返回 */
#define WM_ARG2  4u                   /* rcx,rdx -> rdi,rsi（FindFirstFile 系） */

struct win_sym {
    const char *dll;
    const char *name;
    u32 nr;          /* SYS_W32_* */
    u8  mode;
};

static const struct win_sym win_syms[] = {
    { "kernel32.dll", "GetStdHandle",        10u, WM_ARG1 },
    { "kernel32.dll", "WriteFile",           11u, WM_ARG4 },
    { "kernel32.dll", "WriteConsoleA",       11u, WM_ARG4 },
    { "kernel32.dll", "ExitProcess",         12u, WM_EXIT },
    { "kernel32.dll", "Sleep",               13u, WM_ARG1 },
    { "kernel32.dll", "GetTickCount64",      14u, WM_NONE },
    { "kernel32.dll", "GetCurrentProcessId", 15u, WM_NONE },
    { "kernel32.dll", "CloseHandle",         16u, WM_ARG1 },
    { "kernel32.dll", "GetLastError",         0u, WM_NONE },
    { "kernel32.dll", "FindFirstFileA",      53u, WM_ARG2 },
    { "kernel32.dll", "FindNextFileA",       54u, WM_ARG2 },
    { "kernel32.dll", "FindClose",           55u, WM_ARG1 },
    { "kernel32.dll", "GetFileAttributesA",  56u, WM_ARG1 },

    /* Stage1.8.9：user32/gdi32 最小子集，后端是内核帧缓冲系统调用。
     * Windows x64 参数：GetDC(HWND) / CreateSolidBrush(COLORREF)
     *   FillRect(HDC,const RECT*,HBRUSH) / SetTextColor(HDC,COLORREF)
     *   SetBkMode(HDC,int) / TextOutA(HDC,x,y,str,len)（第5参长度忽略） */
    { "user32.dll", "GetDC",               57u, WM_ARG1 },
    { "user32.dll", "ReleaseDC",           58u, WM_ARG1 },
    { "user32.dll", "FillRect",            60u, WM_ARG4 },
    { "gdi32.dll",  "CreateSolidBrush",   59u, WM_ARG1 },
    { "gdi32.dll",  "FillRect",           60u, WM_ARG4 },
    { "gdi32.dll",  "SetTextColor",       61u, WM_ARG2 },
    { "gdi32.dll",  "SetBkMode",          62u, WM_ARG2 },
    { "gdi32.dll",  "TextOutA",           63u, WM_ARG4 },
    { "gdi32.dll",  "SetBkColor",         64u, WM_ARG2 },
};
#define WIN_SYM_COUNT (sizeof(win_syms) / sizeof(win_syms[0]))

static u16 w_rd16(const u8 *p) { return (u16)(p[0] | (p[1] << 8)); }
static u32 w_rd32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static char w_lower(char c)
{
    if (c >= 'A' && c <= 'Z') return (char)(c - 'A' + 'a');
    return c;
}

static int w_streq_ci(const char *a, const char *b)
{
    while (*a && *b) {
        if (w_lower(*a) != w_lower(*b)) return 0;
        a++; b++;
    }
    return *a == 0 && *b == 0;
}

/* ---------- 用户内存访问 ---------- */

static int w_copy(u64 *pml4, u64 va, void *buf, u32 len, int to_user)
{
    u8 *b = (u8 *)buf;

    while (len) {
        u64 pa = paging_user_phys(pml4, va);
        u32 within = (u32)(va & 0xFFFu);
        u32 n = 4096u - within;

        if (!pa) return -1;
        if (n > len) n = len;
        /* pa 已含页内偏移（大页也一样），不能再加 within */
        if (to_user) memcpy((u8 *)(u64)pa, b, n);
        else         memcpy(b, (u8 *)(u64)pa, n);
        b += n; va += n; len -= n;
    }
    return 0;
}

int win32_uread(u64 *pml4, u64 va, void *dst, u32 len)
{
    return w_copy(pml4, va, dst, len, 0);
}

int win32_uwrite(u64 *pml4, u64 va, const void *src, u32 len)
{
    return w_copy(pml4, va, (void *)src, len, 1);
}

/* 读一个以 0 结尾的用户态字符串（带上限，异常地址返回 -1） */
static int w_read_str(u64 *pml4, u64 va, char *out, u32 max)
{
    u32 i;
    for (i = 0; i + 1 < max; i++) {
        char c;
        if (win32_uread(pml4, va + i, &c, 1) != 0) return -1;
        out[i] = c;
        if (!c) return 0;
    }
    out[max - 1] = 0;
    return 0;
}

/* ---------- stub 生成 ---------- */

/* mov dst64, src64 编码：REX.W(+R/+B) 8B /r
 * 注意：0x89 是 MOV r/m,r（reg=源、rm=目的），用它会把 dst 当源，
 * 生成的指令方向反转（曾把 mov rdi,rcx 编成 mov rcx,rdi，Windows
 * 参数被搬回去覆盖，表现为 API 全读到 0）。必须用 0x8B
 * （MOV r,r/m，reg=目的、rm=源），此时 modrm 才是 dst 在 reg。 */
static u8 *w_emit_mov(u8 *p, u32 dst, u32 src)
{
    u8 rex = 0x48;
    if (dst >= 8) rex |= 0x04;        /* REX.R */
    if (src >= 8) rex |= 0x01;        /* REX.B */
    *p++ = rex;
    *p++ = 0x8B;
    *p++ = (u8)(0xC0 | ((dst & 7) << 3) | (src & 7));
    return p;
}

static u8 *w_emit_stub(u8 *p, u32 nr, u8 mode)
{
    int save_rdi = (mode == WM_ARG1 || mode == WM_ARG2 || mode == WM_ARG4);
    int save_rsi = (mode == WM_ARG2 || mode == WM_ARG4);

    /* Win64 ABI：RDI/RSI/RBX/RBP/R12-R15 是非易失寄存器。
     * 我们的原生 syscall ABI 用 RDI/RSI 传参，下面的参数搬运会破坏
     * RDI/RSI；普通 syscall 入口只能保存“搬运后”的值，无法替 Windows
     * 调用方恢复。因此必须在用户桩里先压栈，返回后出栈。
     * 曾因漏保存 RSI，导致编译器把复用的 IAT 函数指针放在 RSI 时，
     * FillRect 返回后 RSI 变成 RECT 指针，下一条 call *%rsi 跳到栈上。 */
    if (save_rsi) *p++ = 0x56;               /* push rsi */
    if (save_rdi) *p++ = 0x57;               /* push rdi */

    switch (mode) {
    case WM_ARG4:
        p = w_emit_mov(p, 7, 1);       /* rdi = rcx  (hFile)      */
        p = w_emit_mov(p, 6, 2);       /* rsi = rdx  (lpBuffer)   */
        p = w_emit_mov(p, 2, 8);       /* rdx = r8   (nBytes)     */
        p = w_emit_mov(p, 10, 9);      /* r10 = r9   (lpWritten)  */
        break;
    case WM_ARG2:
        p = w_emit_mov(p, 7, 1);       /* rdi = rcx (lpFileName)  */
        p = w_emit_mov(p, 6, 2);       /* rsi = rdx (lpFindData)  */
        break;
    case WM_ARG1:
    case WM_EXIT:
        p = w_emit_mov(p, 7, 1);       /* rdi = rcx */
        break;
    default:
        break;
    }

    *p++ = 0xB8;                        /* mov eax, imm32 */
    *p++ = (u8)(nr & 0xFF);
    *p++ = (u8)((nr >> 8) & 0xFF);
    *p++ = (u8)((nr >> 16) & 0xFF);
    *p++ = (u8)((nr >> 24) & 0xFF);
    *p++ = 0x0F; *p++ = 0x05;           /* syscall */

    if (mode != WM_EXIT) {
        if (save_rdi) *p++ = 0x5F;       /* pop rdi */
        if (save_rsi) *p++ = 0x5E;       /* pop rsi */
        *p++ = 0xC3;                     /* ret */
    } else {
        *p++ = 0xF4;                     /* hlt：退出类调用不返回 */
    }
    return p;
}

/* 造一页 stub 并按表顺序摆放；返回 0 或负错误码 */
static int w_build_stub_page(u64 *pml4)
{
    u8 *page = (u8 *)pmm_alloc_page();
    u8 *p;
    u32 i;
    int rc;

    if (!page) return -30;
    memset(page, 0, WIN32_STUB_PAGE);

    p = page;
    for (i = 0; i < WIN_SYM_COUNT; i++) {
        u8 *slot = page + i * WIN32_STUB_SLOT;
        p = w_emit_stub(slot, win_syms[i].nr, win_syms[i].mode);
        if (p - slot > (int)WIN32_STUB_SLOT) {
            klog("win32: stub for %s too big (%d bytes)", win_syms[i].name, (int)(p - slot));
            pmm_free_page(page);
            return -31;
        }
    }

    rc = paging_map_user_4k(pml4, WIN32_STUB_VADDR, (u64)page, 0x002u);
    if (rc != 0) {
        klog("win32: map stub page failed rc=%d", rc);
        pmm_free_page(page);
        return -32;
    }
    klog("win32: stub page at 0x%x%08x, %u symbols",
         (u32)(WIN32_STUB_VADDR >> 32), (u32)(WIN32_STUB_VADDR), (u32)WIN_SYM_COUNT);
    return 0;
}

/* ---------- TEB / TLS ---------- */

/* x64 NT_TIB 布局（Windows 真实偏移）：
 *   +0x00 ExceptionList         +0x28 ArbitraryUserPointer
 *   +0x08 StackBase             +0x30 Self            ← CRT 启动链第一个要读的
 *   +0x10 StackLimit            +0x38 EnvironmentPointer
 *   +0x18 SubSystemTib          +0x40 ClientId {pid,tid}
 *   +0x20 FiberData             +0x50 ThreadLocalStoragePointer
 *   +0x58 ProcessEnvironmentBlock
 */
int win32_setup_teb(u64 *pml4, u32 pid, u32 tid, u64 *out_teb)
{
    u8 *teb, *tls;
    int rc;

    if (!pml4 || !out_teb) return -50;

    teb = (u8 *)pmm_alloc_page();
    tls = (u8 *)pmm_alloc_page();
    if (!teb || !tls) {
        if (teb) pmm_free_page(teb);
        if (tls) pmm_free_page(tls);
        return -51;
    }
    memset(teb, 0, 4096);
    memset(tls, 0, 4096);

    *(u64 *)(teb + 0x00) = ~0ULL;                 /* ExceptionList：SEH 链结束 */
    *(u64 *)(teb + 0x08) = USER_STACK_TOP;
    *(u64 *)(teb + 0x10) = USER_STACK_BASE;
    *(u64 *)(teb + 0x30) = USER_TEB_VADDR;        /* Self */
    *(u32 *)(teb + 0x40) = pid;
    *(u32 *)(teb + 0x44) = tid;
    *(u64 *)(teb + 0x50) = USER_TLS_VADDR;        /* TLS 槽数组 */

    rc = paging_map_user_4k(pml4, USER_TEB_VADDR, (u64)teb, 0x002u);
    if (rc == 0)
        rc = paging_map_user_4k(pml4, USER_TLS_VADDR, (u64)tls, 0x002u);
    if (rc != 0) {
        klog("teb: map failed rc=%d", rc);
        return -52;
    }

    *out_teb = USER_TEB_VADDR;
    klog("teb: pid=%u tid=%u teb=0x%x%08x stackbase=0x%x%08x",
         pid, tid, (u32)(USER_TEB_VADDR >> 32), (u32)USER_TEB_VADDR,
         (u32)(USER_STACK_TOP >> 32), (u32)USER_STACK_TOP);
    return 0;
}

/* ---------- fhcrt 装载 ---------- */

/* 把 fhcrt 镜像铺到用户空间的 FHCRT_BASE。
 * 每个进程一份（bss 里有堆指针、free list、iob 等可写状态，不能共享）。
 * 已映射过就直接返回。 */
static int w_load_fhcrt(u64 *pml4)
{
    const u8 *src = _binary_fhcrt_bin_start;
    u64 size = (u64)(_binary_fhcrt_bin_end - _binary_fhcrt_bin_start);
    u64 off;

    if (!pml4 || size == 0) return -40;
    if (size > FHCRT_MAX) {
        klog("fhcrt: image too big %u bytes", (u32)size);
        return -41;
    }
    if (paging_user_phys(pml4, FHCRT_BASE)) return 0;   /* 已装载 */

    for (off = 0; off < size; off += 4096u) {
        void *pg = pmm_alloc_page();
        u32 n;
        if (!pg) return -42;
        memset(pg, 0, 4096);
        if (paging_map_user_4k(pml4, FHCRT_BASE + off, (u64)pg, 0x002u) != 0) {
            pmm_free_page(pg);
            return -43;
        }
        n = (u32)((size - off > 4096u) ? 4096u : (size - off));
        memcpy(pg, src + off, n);
    }
    klog("fhcrt: loaded %u bytes at 0x%x%08x (%u symbols)",
         (u32)size, (u32)(FHCRT_BASE >> 32), (u32)FHCRT_BASE, (u32)FHCRT_SYM_COUNT);
    return 0;
}

static int w_fhcrt_index(const char *name)
{
    u32 i;
    for (i = 0; i < FHCRT_SYM_COUNT; i++) {
        if (w_streq_ci(fhcrt_syms[i].name, name)) return (int)i;
    }
    return -1;
}

static int w_lookup(const char *dll, const char *name)
{
    u32 i;
    for (i = 0; i < WIN_SYM_COUNT; i++) {
        if (w_streq_ci(win_syms[i].dll, dll) && w_streq_ci(win_syms[i].name, name))
            return (int)i;
    }
    return -1;
}

/* ---------- 导入表 ---------- */

int win32_patch_imports(u64 *pml4, const u8 *src, u64 file_size)
{
    u32 e_lfanew, opt, imp_rva, imp_size, d;
    int rc;

    if (!pml4 || !src || file_size < 0x40) return -1;
    if (w_rd16(src) != 0x5A4D) return -2;

    e_lfanew = w_rd32(src + 0x3C);
    if (e_lfanew < 0x40 || (u64)e_lfanew + 24 > file_size) return -3;
    if (w_rd32(src + e_lfanew) != 0x00004550) return -4;

    opt = e_lfanew + 24;
    imp_rva  = w_rd32(src + opt + DIR_IMPORT_OFF);
    imp_size = w_rd32(src + opt + DIR_IMPORT_OFF + 4);

    if (!imp_rva || !imp_size) {
        klog("win32: no import directory, image uses raw syscalls");
        return 0;                       /* 纯 syscall 的测试 PE 走这条 */
    }

    klog("win32: import directory rva=0x%x size=%u", imp_rva, imp_size);
    rc = w_load_fhcrt(pml4);
    if (rc != 0) {
        klog("win32: fhcrt load failed rc=%d", rc);
        return rc;
    }
    rc = w_build_stub_page(pml4);
    if (rc != 0) return rc;

    for (d = 0; d * IMP_DESC_SIZE < imp_size + IMP_DESC_SIZE; d++) {
        u8 desc[IMP_DESC_SIZE];
        char dll[64];
        u32 name_rva, oft, ft, thunk, i;

        if (win32_uread(pml4, PE_IMAGE_VADDR_ + imp_rva + d * IMP_DESC_SIZE, desc, IMP_DESC_SIZE) != 0)
            return -20;
        oft      = w_rd32(desc + 0);
        name_rva = w_rd32(desc + 12);
        ft       = w_rd32(desc + 16);
        if (!oft && !ft) break;                 /* 全零描述符 = 结束 */
        if (!ft || !name_rva) break;

        if (w_read_str(pml4, PE_IMAGE_VADDR_ + name_rva, dll, sizeof(dll)) != 0) return -21;

        thunk = oft ? oft : ft;
        for (i = 0; ; i++) {
            u64 t, stub;
            char fname[64];
            int idx;

            if (win32_uread(pml4, PE_IMAGE_VADDR_ + thunk + (u64)i * 8, &t, 8) != 0) return -22;
            if (!t) break;                       /* thunk 数组结束 */

            if (t >> 63) {
                klog("win32: %s ordinal import unsupported (thunk=0x%x)", dll, (u32)t);
                return -23;
            }
            if (w_read_str(pml4, PE_IMAGE_VADDR_ + (u32)t + 2u, fname, sizeof(fname)) != 0)
                return -24;

            idx = w_fhcrt_index(fname);
            if (idx >= 0) {
                /* fhcrt 已装载在固定地址：IAT 直接指向实现（MS ABI 原样传参） */
                stub = FHCRT_BASE + fhcrt_syms[idx].off;
            } else {
                idx = w_lookup(dll, fname);
                if (idx < 0) {
                    klog("win32: UNRESOLVED import %s!%s", dll, fname);
                    return -25;
                }
                stub = WIN32_STUB_VADDR + (u64)idx * WIN32_STUB_SLOT;
            }
            if (win32_uwrite(pml4, PE_IMAGE_VADDR_ + ft + (u64)i * 8, &stub, 8) != 0) return -26;

            klog("win32: IAT %s!%s -> 0x%x", dll, fname, (u32)stub);
        }
    }
    return 0;
}
