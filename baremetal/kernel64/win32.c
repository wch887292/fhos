/* ============================================================
 * 最小 Win32 ABI 层实现（Stage1.8.3）
 *
 * 只做三件事：
 *   - 用户内存逐页读写（导入表在用户地址空间里，内核要能读）
 *   - 在用户空间造一页 stub（每 32 字节一个符号）
 *   - 遍历 IMAGE_IMPORT_DESCRIPTOR / thunk 数组，把 IAT 补成 stub 地址
 * ============================================================ */

#include "win32.h"

#define PE_IMAGE_VADDR_   0x0000008000000000ULL
#define DIR_IMPORT_OFF    120u        /* PE32+ 可选头里 DataDirectory[1] 的偏移 */
#define IMP_DESC_SIZE     20u

/* Windows 调用约定 -> FhOS 调用约定 的胶水模式 */
#define WM_NONE  0u                   /* 无参数 */
#define WM_ARG1  1u                   /* rcx -> rdi */
#define WM_ARG4  2u                   /* rcx,rdx,r8,r9 -> rdi,rsi,rdx,r10（WriteFile 系） */
#define WM_EXIT  3u                   /* rcx -> rdi，syscall 后 hlt 不再返回 */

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
        if (to_user) memcpy((u8 *)(u64)pa + within, b, n);
        else         memcpy(b, (u8 *)(u64)pa + within, n);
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
    switch (mode) {
    case WM_ARG4:
        p = w_emit_mov(p, 7, 1);       /* rdi = rcx  (hFile)      */
        p = w_emit_mov(p, 6, 2);       /* rsi = rdx  (lpBuffer)   */
        p = w_emit_mov(p, 2, 8);       /* rdx = r8   (nBytes)     */
        p = w_emit_mov(p, 10, 9);      /* r10 = r9   (lpWritten)  */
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
    *p++ = (mode == WM_EXIT) ? 0xF4 : 0xC3;   /* hlt / ret */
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

            idx = w_lookup(dll, fname);
            if (idx < 0) {
                klog("win32: UNRESOLVED import %s!%s", dll, fname);
                return -25;
            }

            stub = WIN32_STUB_VADDR + (u64)idx * WIN32_STUB_SLOT;
            if (win32_uwrite(pml4, PE_IMAGE_VADDR_ + ft + (u64)i * 8, &stub, 8) != 0) return -26;

            klog("win32: IAT %s!%s -> 0x%x (syscall %u)",
                 dll, fname, (u32)stub, win_syms[idx].nr);
        }
    }
    return 0;
}
