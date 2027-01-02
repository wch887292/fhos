/* wincomp.c - PE 窗口客户区表面与合成呈现（Stage2.2f1b）
 *
 * 单 PE 串行前台模型：只维护一个窗口表面（按 pid 归属），用一块 2MB
 * 物理页做 560×360×4≈806KB 的客户区后备缓冲。present 时直接用 gfx
 * 画外框/标题，再 gfx_blit_pixels 贴客户区。 */
#include "wincomp.h"
#include "gfx.h"

#define WINCOMP_BYTES  (WINCOMP_CW * WINCOMP_CH * 4u)

/* 合成器颜色（RGB 打包，与 gfx 一致） */
#define WC_FRAME   0x00202830u
#define WC_TITLE   0x002B5799u
#define WC_TITLEFG 0x00FFFFFFu
#define WC_CLIENT  0x00F2F5F8u

struct wc_slot {
    u32          pid;
    void        *mem;       /* pmm_alloc_2m 返回的物理地址（内核身份映射可直接访问） */
    struct surf  s;
    int          used;
};

static int g_enabled = 0;
static struct wc_slot g_win;

void wincomp_set_enabled(int on)
{
    g_enabled = on ? 1 : 0;
}

int wincomp_enabled(void)
{
    return g_enabled;
}

static struct wc_slot *slot_for(u32 pid, int alloc)
{
    if (!g_enabled || pid == 0) return NULL;

    if (g_win.used && g_win.pid == pid)
        return &g_win;

    /* 串行模型下同时只有一个 PE；若残留别的 pid，先回收。 */
    if (g_win.used && alloc)
        wincomp_release(g_win.pid);

    if (!alloc)
        return NULL;

    if (!gfx_ready())
        gfx_init();
    if (!gfx_ready())
        return NULL;

    g_win.mem = pmm_alloc_2m();
    if (!g_win.mem) {
        klog("wincomp: no 2MB surface memory for pid=%u", pid);
        return NULL;
    }

    g_win.pid = pid;
    g_win.used = 1;
    surf_init(&g_win.s, (u32 *)g_win.mem,
              WINCOMP_CW, WINCOMP_CH, WINCOMP_CW * 4u);
    surf_clear(&g_win.s, WC_CLIENT);
    klog("wincomp: client surface %dx%d for pid=%u",
         WINCOMP_CW, WINCOMP_CH, pid);
    return &g_win;
}

struct surf *wincomp_surface(u32 pid)
{
    struct wc_slot *w = slot_for(pid, 1);
    return w ? &w->s : NULL;
}

void wincomp_present(u32 pid, const char *title)
{
    struct wc_slot *w;
    s32 x = WINCOMP_X, y = WINCOMP_Y;
    s32 outer_w = WINCOMP_CW + 2 * WINCOMP_BORDER;
    s32 outer_h = WINCOMP_TITLE_H + WINCOMP_CH + 2 * WINCOMP_BORDER;

    if (!g_enabled) return;
    w = slot_for(pid, 0);
    if (!w) return;

    /* 外框（含标题栏底与客户区边） */
    gfx_fill_rect(x - WINCOMP_BORDER, y - WINCOMP_BORDER,
                  outer_w, outer_h, WC_FRAME);
    /* 标题栏 */
    gfx_fill_rect(x, y, WINCOMP_CW, WINCOMP_TITLE_H, WC_TITLE);
    gfx_text(x + 12, y + 8, title ? title : "Fhzfhos PE Window",
             WC_TITLEFG, WC_TITLE);

    /* 客户区：离屏表面整体贴到标题栏下方 */
    gfx_blit_pixels(x, y + WINCOMP_TITLE_H, w->s.px,
                    WINCOMP_CW, WINCOMP_CH, WINCOMP_CW * 4u);
}

void wincomp_release(u32 pid)
{
    if (!g_win.used || g_win.pid != pid) return;
    if (g_win.mem)
        pmm_free_2m(g_win.mem);
    g_win.mem = NULL;
    g_win.used = 0;
    g_win.pid = 0;
    g_win.s.px = NULL;
    klog("wincomp: released surface pid=%u", pid);
}
