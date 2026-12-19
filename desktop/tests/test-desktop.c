/*
 * test-desktop.c - fhos 自研桌面核心单元测试
 *
 * 署名：
 * - 公司：晋江市虹启智信息咨询工作室
 * - 中心：飞扬研发中心
 * - 负责人：吴赐虹
 *
 * 对 fhos_desktop_create / fhos_desktop_add_window /
 * fhos_desktop_close_window / fhos_desktop_top_window /
 * fhos_desktop_destroy 做至少 3 组断言：
 *   1. 初始化成功
 *   2. 连续新增多个窗口后窗口数与任务栏项数正确
 *   3. 按 id 关闭与置顶行为正确
 *
 * 全部通过则打印 "全部断言通过" 并 return 0。
 * 目标平台：Windows MinGW gcc / Debian 12，C99。
 */

#include "fhos-desktop.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    FhosDesktop desktop;
    FhosDesktopResult r;
    FhosWindow *win;

    /* ---- 1. 初始化成功 ---- */
    r = fhos_desktop_create(&desktop, 8, 8);
    assert(r == FHOS_DESKTOP_OK);
    assert(desktop.windows != NULL);
    assert(desktop.taskbar_items != NULL);
    assert(desktop.window_count == 0);
    assert(desktop.taskbar_count == 0);
    assert(desktop.window_capacity == 8);
    assert(desktop.taskbar_capacity == 8);
    assert(desktop.next_window_id == 1);

    /* ---- 2. 连续新增多个窗口后窗口数与任务栏项数正确 ---- */
    r = fhos_desktop_add_window(&desktop, "窗口A", 10, 20, 300, 200, &win);
    assert(r == FHOS_DESKTOP_OK);
    assert(win != NULL);
    assert(win->window_id == 1);
    assert(strcmp(win->title, "窗口A") == 0);
    assert(win->visible == 1);
    assert(win->topmost == 0);

    r = fhos_desktop_add_window(&desktop, "窗口B", 50, 60, 400, 300, &win);
    assert(r == FHOS_DESKTOP_OK);
    assert(win->window_id == 2);
    assert(strcmp(win->title, "窗口B") == 0);

    r = fhos_desktop_add_window(&desktop, "窗口C", 90, 100, 500, 400, &win);
    assert(r == FHOS_DESKTOP_OK);
    assert(win->window_id == 3);

    assert(desktop.window_count == 3);
    assert(desktop.taskbar_count == 3);
    assert(desktop.taskbar_items[0].window_id == 1);
    assert(strcmp(desktop.taskbar_items[0].label, "窗口A") == 0);
    assert(desktop.taskbar_items[1].window_id == 2);
    assert(strcmp(desktop.taskbar_items[1].label, "窗口B") == 0);
    assert(desktop.taskbar_items[2].window_id == 3);
    assert(strcmp(desktop.taskbar_items[2].label, "窗口C") == 0);

    /* ---- 3. 按 id 关闭与置顶行为正确 ---- */

    /* 3a. 关闭窗口 id=2 */
    r = fhos_desktop_close_window(&desktop, 2);
    assert(r == FHOS_DESKTOP_OK);
    assert(desktop.windows[1].visible == 0);
    assert(desktop.taskbar_count == 2);
    /* 任务栏中 id=2 的项应被移除 */
    assert(desktop.taskbar_items[0].window_id == 1);
    assert(desktop.taskbar_items[1].window_id == 3);

    /* 3b. 关闭不存在的窗口 */
    r = fhos_desktop_close_window(&desktop, 999);
    assert(r == FHOS_DESKTOP_ERR_WINDOW_NOT_FOUND);

    /* 3c. 置顶窗口 id=3 */
    r = fhos_desktop_top_window(&desktop, 3);
    assert(r == FHOS_DESKTOP_OK);
    assert(desktop.windows[2].topmost == 1);
    /* 其他窗口 topmost 应为 0 */
    assert(desktop.windows[0].topmost == 0);
    /* 任务栏中 id=3 的项 active 应为 1 */
    assert(desktop.taskbar_items[1].active == 1);
    assert(desktop.taskbar_items[0].active == 0);

    /* 3d. 重复置顶同一窗口 */
    r = fhos_desktop_top_window(&desktop, 3);
    assert(r == FHOS_DESKTOP_ERR_ALREADY_TOP);

    /* 3e. 置顶不存在的窗口 */
    r = fhos_desktop_top_window(&desktop, 999);
    assert(r == FHOS_DESKTOP_ERR_WINDOW_NOT_FOUND);

    /* ---- 4. 销毁桌面 ---- */
    r = fhos_desktop_destroy(&desktop);
    assert(r == FHOS_DESKTOP_OK);
    assert(desktop.windows == NULL);
    assert(desktop.taskbar_items == NULL);
    assert(desktop.window_count == 0);
    assert(desktop.taskbar_count == 0);

    printf("全部断言通过\n");
    return 0;
}
