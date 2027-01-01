/* ============================================================
 * Fhzfhos Stage1.9：内核态窗口管理器（wm）
 *
 * 定位：不是完整 Win32 窗口系统，而是"可观察、可操作"的图形地基：
 *   - 桌面背景 + 底部任务栏
 *   - 多个可拖动、可置顶的窗口（标题栏拖动、客户区聚焦）
 *   - PS/2 鼠标光标（保存/恢复背景，局部重绘）
 *   - 键盘事件分发（F1/F2/F3 切窗口、F5 重绘、方向键移动窗口、Tab 切焦点）
 *   - 系统状态窗口：CPU / 内存 / 磁盘 / 进程线程 / 输入设备
 *   - 内核日志窗口：滚动显示最近 klog 行
 *
 * 绘制模型：直接往线性帧缓冲写。整屏重绘走 wm_redraw()，
 * 鼠标移动只做光标局部保存/恢复，不整屏重绘，避免拖动卡顿。
 * ============================================================ */

#include "kernel.h"
#include "gfx.h"
#include "wm.h"
#include "mouse.h"
#include "keyboard.h"
#include "ahci.h"
#include "thread.h"

#define WM_MAX_WIN     6
#define WM_TITLE_H     26
#define WM_BORDER      2
#define WM_TASKBAR_H   34
#define WM_LOG_LINES   15
#define WM_LOG_COLS    74
#define WM_LINE_H      18

/* ---------- 颜色 ---------- */
#define C_DESK       0x0020364A
#define C_DESK_LINE  0x002A465C
#define C_TASKBAR    0x00101820
#define C_TITLE_ON   0x002B5799
#define C_TITLE_OFF  0x00506070
#define C_FRAME_ON   0x004A8FD0
#define C_FRAME_OFF  0x00383C40
#define C_CLIENT     0x00F2F5F8
#define C_TEXT       0x00141820
#define C_TEXT_DIM   0x00505C68
#define C_WHITE      0x00FFFFFF
#define C_ACCENT     0x00F0B020
#define C_OK         0x0030A050
#define C_SHADOW     0x00141A20

struct wm_win {
    int  used;
    int  visible;
    int  id;
    int  kind;
    char title[48];
    s32  x, y, w, h;
};

static struct wm_win wins[WM_MAX_WIN];
static int  win_count = 0;
static int  order[WM_MAX_WIN];       /* 底 -> 顶，存 wins[] 下标 */
static int  order_n = 0;
static int  focused = -1;

static int  wm_ready_flag = 0;
static u32  wm_events = 0;
static u32  wm_redraws = 0;

/* 拖动状态 */
static int  drag_active = 0;
static int  drag_idx = -1;
static s32  drag_dx = 0, drag_dy = 0;
static int  drag_dirty = 0;

/* 鼠标上一轮状态 */
static s32  last_mx = -1, last_my = -1;
static u32  last_btn = 0;

/* 状态窗口刷新节流 */
static u32  last_status_tick = 0;

/* ---------- 日志环 ---------- */
static char log_ring[WM_LOG_LINES][WM_LOG_COLS + 1];
static int  log_head = 0;
static int  log_used = 0;

void wm_log_line(const char *s)
{
    int i = 0;
    char *dst;

    if (!s) return;
    dst = log_ring[log_head];
    while (s[i] && i < WM_LOG_COLS) { dst[i] = s[i]; i++; }
    dst[i] = 0;
    log_head = (log_head + 1) % WM_LOG_LINES;
    if (log_used < WM_LOG_LINES) log_used++;
}

/* ---------- 鼠标光标位图（12x19 箭头） ---------- */
#define CUR_W 12
#define CUR_H 19

static const char *cur_rows[CUR_H] = {
    "X",
    "XX",
    "X.X",
    "X..X",
    "X...X",
    "X....X",
    "X.....X",
    "X......X",
    "X.......X",
    "X........X",
    "X.....XXXXX",
    "X..X..X",
    "X.X X..X",
    "XX  X..X",
    "X    X..X",
    "     X..X",
    "      X..X",
    "      X..X",
    "       XX",
};

static u32 cur_px[CUR_H][CUR_W];
static int cur_saved = 0;
static s32 cur_sx = 0, cur_sy = 0;

static void cursor_restore(void)
{
    int y, x;
    if (!cur_saved) return;
    for (y = 0; y < CUR_H; y++) {
        for (x = 0; x < CUR_W; x++) {
            if (cur_px[y][x] == 0xFFFFFFFFu) continue;     /* 空点 */
            gfx_pixel(cur_sx + x, cur_sy + y, cur_px[y][x]);
        }
    }
    cur_saved = 0;
}

static void cursor_draw(void)
{
    s32 cx = mouse_x(), cy = mouse_y();
    int y, x;

    for (y = 0; y < CUR_H; y++) {
        const char *row = cur_rows[y];
        for (x = 0; x < CUR_W; x++) {
            char c = row[x];
            if (c == 0) break;
            cur_px[y][x] = gfx_get_pixel(cx + x, cy + y);
            if (c == 'X')      gfx_pixel(cx + x, cy + y, 0x00000000u);
            else if (c == '.') gfx_pixel(cx + x, cy + y, 0x00FFFFFFu);
        }
    }
    cur_saved = 1;
    cur_sx = cx;
    cur_sy = cy;
}

/* ---------- 基础图形辅助 ---------- */

static void draw_text_clip(s32 x, s32 y, const char *s, u32 fg, s32 max_w)
{
    char buf[96];
    int i = 0;
    s32 limit = max_w / 8;      /* 8x16 字模 */

    while (s[i] && i < (int)sizeof(buf) - 1 && i < limit) { buf[i] = s[i]; i++; }
    buf[i] = 0;
    gfx_text(x, y, buf, fg, GFX_TRANSPARENT);
}

static void draw_hline(s32 x, s32 y, s32 w, u32 color)
{
    gfx_fill_rect(x, y, w, 1, color);
}

/* ---------- 窗口管理 ---------- */

static void order_add(int idx)
{
    if (order_n >= WM_MAX_WIN) return;
    order[order_n++] = idx;
}

static void order_remove(int idx)
{
    int i, k = 0;
    int tmp[WM_MAX_WIN];
    for (i = 0; i < order_n; i++) {
        if (order[i] != idx) tmp[k++] = order[i];
    }
    for (i = 0; i < k; i++) order[i] = tmp[i];
    order_n = k;
}

static void focus_raise(int idx)
{
    if (idx < 0 || idx >= win_count) return;
    order_remove(idx);
    order_add(idx);              /* 放到最顶 */
    focused = idx;
}

/* 从顶到底找窗口命中；返回窗口下标，未命中返回 -1 */
static int win_hit(s32 mx, s32 my)
{
    int i;
    for (i = order_n - 1; i >= 0; i--) {
        int idx = order[i];
        struct wm_win *w = &wins[idx];
        if (!w->visible) continue;
        if (mx >= w->x && mx < w->x + w->w &&
            my >= w->y && my < w->y + w->h)
            return idx;
    }
    return -1;
}

/* ---------- 窗口内容绘制 ---------- */

static int status_lines(char lines[][96], int max)
{
    int i;
    char vendor[13];
    u32 a, b, c, d;
    int n = 0;

    for (i = 0; i < max; i++) lines[i][0] = 0;

    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0));
    memcpy(vendor, &b, 4);
    memcpy(vendor + 4, &d, 4);
    memcpy(vendor + 8, &c, 4);
    vendor[12] = 0;

    ksnprintf(lines[n++], 96, "CPU   : %s", vendor);
    ksnprintf(lines[n++], 96, "TICKS : %u  (PIT 100Hz, ~%u s uptime)",
              pit_ticks(), pit_ticks() / 100);
    ksnprintf(lines[n++], 96, "MEM   : total %u KB | free %u pages",
              (u32)pmm_total_kb(), (u32)pmm_free_pages());
    if (ahci_present())
        ksnprintf(lines[n++], 96, "DISK  : AHCI ready, sectors=%u (%u MB)",
                  (u32)ahci_sector_count(), (u32)(ahci_sector_count() / 2048));
    else
        ksnprintf(lines[n++], 96, "DISK  : no SATA device on AHCI");
    ksnprintf(lines[n++], 96, "TASK  : threads=%u running, windows=%d",
              sched_thread_count(), win_count);
    if (mouse_ready())
        ksnprintf(lines[n++], 96, "MOUSE : x=%u y=%u btn=0x%x pkts=%u",
                  (u32)mouse_x(), (u32)mouse_y(), mouse_buttons(),
                  mouse_event_count());
    else
        ksnprintf(lines[n++], 96, "MOUSE : not initialised");
    ksnprintf(lines[n++], 96, "WM    : events=%u redraws=%u focus=%d",
              wm_events, wm_redraws, focused >= 0 ? wins[focused].id : 0);

    return n;
}

static int roadmap_lines(char lines[][96], int max)
{
    int i;
    int n = 0;
    for (i = 0; i < max; i++) lines[i][0] = 0;
    ksnprintf(lines[n++], 96, "Stage1.9  graphics foundation  <== current");
    ksnprintf(lines[n++], 96, "  desktop, draggable windows, mouse cursor");
    ksnprintf(lines[n++], 96, "  keyboard events, status + log panels");
    ksnprintf(lines[n++], 96, "M1  visible / interactive / screenshot-verified");
    ksnprintf(lines[n++], 96, "M2  directory + file ops (Stage2.0)");
    ksnprintf(lines[n++], 96, "M3  block device cache (Stage2.1)");
    ksnprintf(lines[n++], 96, "M5  snapshot + COW (Stage2.3)");
    ksnprintf(lines[n++], 96, "M8  Linux ABI subset (Stage3.1)");
    return n;
}

static void win_draw_content(struct wm_win *w)
{
    s32 cx = w->x + WM_BORDER + 8;
    s32 cy = w->y + WM_TITLE_H + 10;
    int i;

    if (w->kind == WM_WIN_STATUS) {
        char lines[10][96];
        int n = status_lines(lines, 10);
        for (i = 0; i < n; i++)
            gfx_text(cx, cy + i * WM_LINE_H, lines[i], C_TEXT, GFX_TRANSPARENT);
        draw_hline(cx, cy + 8 * WM_LINE_H + 2, w->w - 28, 0x00C8D2DC);
        gfx_text(cx, cy + 8 * WM_LINE_H + 8,
                 "F1 status  F2 log  F3 roadmap  F5 redraw", C_TEXT_DIM,
                 GFX_TRANSPARENT);
        gfx_text(cx, cy + 8 * WM_LINE_H + 26,
                 "mouse: drag title bar / arrows move window / Tab raise",
                 C_TEXT_DIM, GFX_TRANSPARENT);
    } else if (w->kind == WM_WIN_LOG) {
        int start = (log_used < WM_LOG_LINES) ? 0 : log_head;
        int shown = 0;
        for (i = 0; i < log_used && i < WM_LOG_LINES; i++) {
            int slot = (start + i) % WM_LOG_LINES;
            s32 ly = cy + shown * WM_LINE_H;
            draw_text_clip(cx, ly, log_ring[slot], C_TEXT, w->w - 28);
            shown++;
        }
        if (log_used == 0)
            gfx_text(cx, cy, "(no kernel log yet)", C_TEXT_DIM, GFX_TRANSPARENT);
    } else if (w->kind == WM_WIN_ROADMAP) {
        char lines[10][96];
        int n = roadmap_lines(lines, 10);
        for (i = 0; i < n; i++)
            gfx_text(cx, cy + i * WM_LINE_H, lines[i],
                     i == 0 ? C_OK : C_TEXT, GFX_TRANSPARENT);
    }
}

static void win_draw(int idx)
{
    struct wm_win *w = &wins[idx];
    int active = (idx == focused);
    s32 x = w->x, y = w->y, ww = w->w, hh = w->h;

    if (!w->visible) return;

    /* 阴影 */
    gfx_fill_rect(x + 6, y + 6, ww, hh, C_SHADOW);
    /* 边框 */
    gfx_frame_rect(x, y, ww, hh, active ? C_FRAME_ON : C_FRAME_OFF);
    gfx_frame_rect(x + 1, y + 1, ww - 2, hh - 2, active ? C_FRAME_ON : C_FRAME_OFF);

    /* 标题栏 */
    gfx_fill_rect(x + WM_BORDER, y + WM_BORDER,
                  ww - 2 * WM_BORDER, WM_TITLE_H - WM_BORDER,
                  active ? C_TITLE_ON : C_TITLE_OFF);
    draw_text_clip(x + 10, y + 6, w->title, C_WHITE, ww - 60);
    /* 右上角视觉关闭/最小化标记（本轮只做视觉，不实现关闭语义） */
    gfx_fill_rect(x + ww - 22, y + 7, 12, 12, 0x00C05060);

    /* 客户区 */
    gfx_fill_rect(x + WM_BORDER, y + WM_TITLE_H,
                  ww - 2 * WM_BORDER, hh - WM_TITLE_H - WM_BORDER, C_CLIENT);

    win_draw_content(w);
}

/* ---------- 桌面 / 任务栏 ---------- */

static void draw_desktop(void)
{
    s32 i;

    gfx_clear(C_DESK);
    /* 网格 */
    for (i = 0; i < (s32)gfx_width(); i += 64)
        gfx_fill_rect(i, 0, 1, (s32)gfx_height() - WM_TASKBAR_H, C_DESK_LINE);
    for (i = 0; i < (s32)gfx_height() - WM_TASKBAR_H; i += 64)
        gfx_fill_rect(0, i, (s32)gfx_width(), 1, C_DESK_LINE);

    /* 左上角水印 */
    gfx_text(28, 16, "Fhzfhos", 0x006080A0, GFX_TRANSPARENT);
    gfx_text(28, 34, "Stage1.9 desktop", 0x00406078, GFX_TRANSPARENT);
}

static void draw_taskbar(void)
{
    s32 y = (s32)gfx_height() - WM_TASKBAR_H;
    s32 x = 0;
    char buf[80];
    int i;

    gfx_fill_rect(0, y, (s32)gfx_width(), WM_TASKBAR_H, C_TASKBAR);
    gfx_fill_rect(0, y, (s32)gfx_width(), 1, 0x00304050);

    gfx_text(10, y + 9, "Fhzfhos 1.9", C_WHITE, GFX_TRANSPARENT);

    /* 窗口按钮 */
    x = 130;
    for (i = 0; i < win_count && i < WM_MAX_WIN; i++) {
        int bw;
        if (!wins[i].used) continue;
        bw = (s32)strlen(wins[i].title) * 8 + 24;
        if (x + bw > (s32)gfx_width() - 170) break;
        gfx_fill_rect(x, y + 5, bw, WM_TASKBAR_H - 10,
                      (i == focused) ? C_TITLE_ON :
                      (wins[i].visible ? 0x00242E38 : 0x00182028));
        draw_text_clip(x + 8, y + 9, wins[i].title, C_WHITE, bw - 12);
        x += bw + 6;
    }

    ksnprintf(buf, sizeof(buf), "ticks=%u  mem=%uKB  win=%d",
              pit_ticks(), (u32)pmm_total_kb(), win_count);
    {
        s32 tw = (s32)strlen(buf) * 8;
        gfx_text((s32)gfx_width() - tw - 14, y + 9, buf, 0x00C0D0E0,
                 GFX_TRANSPARENT);
    }
}

/* ---------- 整屏重绘 ---------- */

void wm_redraw(void)
{
    int i;

    if (!gfx_ready()) return;

    cur_saved = 0;                    /* 整屏重绘会覆盖光标底图 */
    draw_desktop();
    for (i = 0; i < order_n; i++) win_draw(order[i]);
    draw_taskbar();
    cursor_draw();
    wm_redraws++;
}

/* 只重绘一个窗口（状态刷新用），光标先收起再落回 */
static void win_redraw_only(int idx)
{
    struct wm_win *w = &wins[idx];
    if (!w->visible) return;
    cursor_restore();
    win_draw(idx);
    cursor_draw();
}

/* ---------- 初始化 ---------- */

static int win_create(const char *title, int kind, s32 x, s32 y, s32 w, s32 h)
{
    struct wm_win *ww;
    int idx;
    if (win_count >= WM_MAX_WIN) return -1;
    idx = win_count++;
    ww = &wins[idx];
    ww->used = 1;
    ww->visible = 1;
    ww->id = idx + 1;
    ww->kind = kind;
    ww->x = x; ww->y = y; ww->w = w; ww->h = h;
    memset(ww->title, 0, sizeof(ww->title));
    {
        u32 n = (u32)strlen(title);
        if (n > sizeof(ww->title) - 1) n = sizeof(ww->title) - 1;
        memcpy(ww->title, title, n);
    }
    order_add(idx);
    return idx;
}

int wm_init(void)
{
    int i;

    for (i = 0; i < WM_MAX_WIN; i++) { wins[i].used = 0; wins[i].visible = 0; }
    for (i = 0; i < WM_MAX_WIN; i++) order[i] = 0;
    win_count = 0;
    order_n = 0;
    focused = -1;
    wm_events = 0;
    wm_redraws = 0;
    drag_active = 0;
    drag_idx = -1;
    last_mx = last_my = -1;
    last_btn = 0;

    if (!gfx_ready()) return -1;

    /* 布局：状态窗口左上，日志窗口右上，路线窗口底部居中 */
    win_create("System Status", WM_WIN_STATUS, 40, 60, 468, 300);
    win_create("Kernel Log", WM_WIN_LOG, 528, 60, 452, 330);
    win_create("Roadmap", WM_WIN_ROADMAP, 200, 400, 520, 210);

    /* 光标放到桌面中心：mouse_init() 在内核早期就跑，那时图形模式还没开 */
    mouse_set_pos((s32)gfx_width() / 2, (s32)gfx_height() / 2);

    focused = 0;
    wm_ready_flag = 1;

    wm_redraw();
    klog("wm: desktop up %ux%u, windows=%d", gfx_width(), gfx_height(), win_count);
    klog("WM READY");
    return 0;
}

/* ---------- 事件处理 ---------- */

static void handle_mouse(void)
{
    s32 mx = mouse_x(), my = mouse_y();
    u32 btn = mouse_buttons();
    int moved = (mx != last_mx || my != last_my);
    int pressed = (btn & 1) && !(last_btn & 1);      /* 左键按下沿 */
    int released = !(btn & 1) && (last_btn & 1);     /* 左键松开沿 */

    if (moved) {
        if (drag_active && drag_idx >= 0 && (btn & 1)) {
            struct wm_win *w = &wins[drag_idx];
            s32 nx = mx - drag_dx;
            s32 ny = my - drag_dy;
            if (nx < -(w->w - 80)) nx = -(w->w - 80);
            if (ny < 0) ny = 0;
            if (ny > (s32)gfx_height() - WM_TASKBAR_H - 30)
                ny = (s32)gfx_height() - WM_TASKBAR_H - 30;
            if (nx != w->x || ny != w->y) {
                w->x = nx;
                w->y = ny;
                drag_dirty = 1;
            }
            wm_events++;
        }

        /* 光标跟手（拖动中每包都整屏重绘代价太高，交给主循环统一处理） */
        if (!drag_dirty && !drag_active) {
            cursor_restore();
            cursor_draw();
        }
        last_mx = mx;
        last_my = my;
    }

    if (pressed) {
        int hit = win_hit(mx, my);

        /* 先看任务栏按钮 */
        if (my >= (s32)gfx_height() - WM_TASKBAR_H) {
            s32 bx = 130;
            int i;
            for (i = 0; i < win_count; i++) {
                s32 bw;
                if (!wins[i].used) continue;
                bw = (s32)strlen(wins[i].title) * 8 + 24;
                if (mx >= bx && mx < bx + bw) {
                    wins[i].visible = 1;
                    focus_raise(i);
                    klog("wm: taskbar click -> win=%d '%s'", wins[i].id, wins[i].title);
                    wm_redraw();
                    last_btn = btn;
                    return;
                }
                bx += bw + 6;
            }
        }

        klog("wm: click at (%d,%d) hit=%d btn=0x%x", (int)mx, (int)my, hit, btn);

        if (hit >= 0) {
            struct wm_win *w = &wins[hit];
            focus_raise(hit);
            if (my >= w->y && my < w->y + WM_TITLE_H) {
                drag_active = 1;
                drag_idx = hit;
                drag_dx = mx - w->x;
                drag_dy = my - w->y;
                klog("wm: drag start win=%d at (%u,%u)", w->id,
                     (u32)mx, (u32)my);
            } else {
                klog("wm: focus win=%d kind=%d", w->id, w->kind);
            }
            wm_events++;
            wm_redraw();
        } else {
            wm_events++;
            klog("wm: desktop click at (%u,%u)", (u32)mx, (u32)my);
        }
        last_btn = btn;
        return;
    }

    if (released) {
        if (drag_active) {
            klog("wm: drag end win=%d -> (%d,%d)", drag_idx >= 0 ? wins[drag_idx].id : 0,
                 drag_idx >= 0 ? (int)wins[drag_idx].x : 0,
                 drag_idx >= 0 ? (int)wins[drag_idx].y : 0);
            drag_active = 0;
            drag_idx = -1;
            drag_dirty = 1;
        }
        last_btn = btn;
    }
}

static void handle_key(const struct kbd_event *ev)
{
    if (!ev->pressed) return;

    wm_events++;

    switch (ev->sc) {
    case 0x3B:                       /* F1 */
        if (win_count > 0) {
            wins[0].visible = !wins[0].visible;
            if (wins[0].visible) focus_raise(0);
            klog("wm: F1 toggle status -> %s", wins[0].visible ? "show" : "hide");
        }
        break;
    case 0x3C:                       /* F2 */
        if (win_count > 1) {
            wins[1].visible = !wins[1].visible;
            if (wins[1].visible) focus_raise(1);
            klog("wm: F2 toggle log -> %s", wins[1].visible ? "show" : "hide");
        }
        break;
    case 0x3D:                       /* F3 */
        if (win_count > 2) {
            wins[2].visible = !wins[2].visible;
            if (wins[2].visible) focus_raise(2);
            klog("wm: F3 toggle roadmap -> %s", wins[2].visible ? "show" : "hide");
        }
        break;
    case 0x3F:                       /* F5 */
        klog("wm: F5 manual redraw");
        break;
    case 0x0F: {                     /* Tab */
        int i, next = -1;
        for (i = 0; i < win_count; i++) {
            int cand = (focused + 1 + i) % win_count;
            if (wins[cand].visible) { next = cand; break; }
        }
        if (next >= 0) { focus_raise(next); klog("wm: tab focus -> win=%d", wins[next].id); }
        break;
    }
    case 0x48: case 0x50: case 0x4B: case 0x4D: {   /* 方向键移动焦点窗口 */
        int dx = 0, dy = 0;
        if (focused >= 0 && wins[focused].visible) {
            struct wm_win *w = &wins[focused];
            if (ev->sc == 0x48) dy = -12;
            if (ev->sc == 0x50) dy =  12;
            if (ev->sc == 0x4B) dx = -12;
            if (ev->sc == 0x4D) dx =  12;
            w->x += dx;
            w->y += dy;
            if (w->y < 0) w->y = 0;
            if (w->y > (s32)gfx_height() - WM_TASKBAR_H - 30)
                w->y = (s32)gfx_height() - WM_TASKBAR_H - 30;
            klog("wm: arrow move win=%d -> (%d,%d)", w->id, (int)w->x, (int)w->y);
        }
        break;
    }
    default:
        if (ev->ch)
            klog("wm: key '%c' sc=0x%x", ev->ch, ev->sc);
        else
            klog("wm: key sc=0x%x", ev->sc);
        break;
    }
}

void wm_poll(void)
{
    struct kbd_event ev;

    if (!wm_ready_flag) return;

    /* 键盘：全部事件 */
    while (keyboard_poll_event(&ev)) handle_key(&ev);

    /* 鼠标 */
    handle_mouse();

    /* 拖动中重绘（节流：只在位置真变化时重画一次） */
    if (drag_dirty) {
        drag_dirty = 0;
        wm_redraw();
        last_mx = mouse_x();
        last_my = mouse_y();
        last_btn = mouse_buttons();
        return;
    }

    /* 状态窗口每 100 tick（约 1 秒）刷新一次，只重绘该窗口 */
    if (win_count > 0 && wins[0].used && wins[0].visible &&
        (pit_ticks() - last_status_tick) >= 100) {
        last_status_tick = pit_ticks();
        win_redraw_only(0);
        {
            /* 任务栏右侧的 ticks/mem 计数也要跟着刷，否则永远停在首帧 */
            cursor_restore();
            draw_taskbar();
            cursor_draw();
        }
    }
}

int wm_run(void)
{
    if (!wm_ready_flag) {
        int rc = wm_init();
        if (rc != 0) return rc;
    }

    last_status_tick = pit_ticks();

    for (;;) {
        fhrpc_poll();
        wm_poll();
        /* 无事件时休眠，等下一个中断唤醒（鼠标/键盘/定时器都会打断） */
        __asm__ volatile("hlt");
    }
    return 0;
}

int wm_window_count(void) { return win_count; }
int wm_focused_id(void) { return (focused >= 0 && focused < win_count) ? wins[focused].id : 0; }
u32 wm_event_count(void) { return wm_events; }
u32 wm_redraw_count(void) { return wm_redraws; }

void wm_status_text(char *buf, size_t len)
{
    ksnprintf(buf, (int)len,
              "wm: windows=%d focused=%d events=%u redraws=%u mouse=%s",
              win_count, wm_focused_id(), wm_events, wm_redraws,
              mouse_ready() ? "ok" : "absent");
}
