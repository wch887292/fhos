/*
 * fhos-desktop.c - fhos 自研桌面核心实现
 *
 * 署名：
 * - 公司：晋江市虹启智信息咨询工作室
 * - 中心：飞扬研发中心
 * - 负责人：吴赐虹
 *
 * 实现 fhos_desktop_create / fhos_desktop_add_window /
 * fhos_desktop_close_window / fhos_desktop_top_window /
 * fhos_desktop_refresh_taskbar / fhos_desktop_destroy 六个接口。
 *
 * 骨架级说明：窗口与任务栏项均使用带容量上限的堆内存数组管理，
 * 所有函数含边界判断。X11 后端作为后续阶段接入，当前仅维护
 * 数据结构与逻辑层，不涉及任何图形系统调用。
 */

#include "fhos-desktop.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 默认容量 */
#define FHOS_DESKTOP_DEFAULT_CAPACITY 16

/* 窗口标题最大长度（含 NUL） */
#define FHOS_WINDOW_TITLE_MAX 64
/* 任务栏 label 最大长度（含 NUL） */
#define FHOS_TASKBAR_LABEL_MAX 64

/*
 * fhos_desktop_create - 初始化桌面实例
 *
 * 分配 FhosDesktop 结构体，并为其内部 windows / taskbar_items
 * 数组分配堆内存，容量分别为 window_capacity 与 taskbar_capacity
 * （为 0 时取默认值 16）。
 */
FhosDesktopResult fhos_desktop_create(FhosDesktop *desktop,
                                      size_t window_capacity,
                                      size_t taskbar_capacity)
{
    if (desktop == NULL) {
        return FHOS_DESKTOP_ERR_INVALID_ARG;
    }

    memset(desktop, 0, sizeof(*desktop));

    size_t win_cap = (window_capacity == 0) ? FHOS_DESKTOP_DEFAULT_CAPACITY : window_capacity;
    size_t tb_cap  = (taskbar_capacity == 0) ? FHOS_DESKTOP_DEFAULT_CAPACITY : taskbar_capacity;

    desktop->windows = (FhosWindow *)calloc(win_cap, sizeof(FhosWindow));
    if (desktop->windows == NULL) {
        return FHOS_DESKTOP_ERR_NO_MEMORY;
    }

    desktop->taskbar_items = (FhosTaskbarItem *)calloc(tb_cap, sizeof(FhosTaskbarItem));
    if (desktop->taskbar_items == NULL) {
        free(desktop->windows);
        desktop->windows = NULL;
        return FHOS_DESKTOP_ERR_NO_MEMORY;
    }

    desktop->window_count = 0;
    desktop->window_capacity = win_cap;
    desktop->taskbar_count = 0;
    desktop->taskbar_capacity = tb_cap;
    desktop->next_window_id = 1;

    return FHOS_DESKTOP_OK;
}

/*
 * 内部辅助：在任务栏中查找指定 window_id 的项索引
 * 返回索引，未找到返回 -1
 */
static long taskbar_find_index(const FhosDesktop *desktop, int window_id)
{
    size_t i;
    for (i = 0; i < desktop->taskbar_count; i++) {
        if (desktop->taskbar_items[i].window_id == window_id) {
            return (long)i;
        }
    }
    return -1;
}

/*
 * fhos_desktop_add_window - 新增一个窗口
 *
 * 追加新窗口到 desktop->windows，分配自增 window_id，
 * 复制 title，并自动在任务栏中生成对应的 FhosTaskbarItem。
 */
FhosDesktopResult fhos_desktop_add_window(FhosDesktop *desktop,
                                          const char *title,
                                          int x, int y,
                                          int width, int height,
                                          FhosWindow **out_window)
{
    if (desktop == NULL || title == NULL) {
        return FHOS_DESKTOP_ERR_INVALID_ARG;
    }

    if (desktop->window_count >= desktop->window_capacity) {
        return FHOS_DESKTOP_ERR_WINDOW_LIMIT;
    }

    if (desktop->taskbar_count >= desktop->taskbar_capacity) {
        return FHOS_DESKTOP_ERR_TASKBAR_LIMIT;
    }

    /* 追加窗口 */
    FhosWindow *win = &desktop->windows[desktop->window_count];
    win->window_id = desktop->next_window_id;
    snprintf(win->title, FHOS_WINDOW_TITLE_MAX, "%s", title);
    win->x = x;
    win->y = y;
    win->width = width;
    win->height = height;
    win->visible = 1;
    win->topmost = 0;
    desktop->window_count++;
    desktop->next_window_id++;

    /* 自动生成任务栏项 */
    FhosTaskbarItem *item = &desktop->taskbar_items[desktop->taskbar_count];
    item->window_id = win->window_id;
    snprintf(item->label, FHOS_TASKBAR_LABEL_MAX, "%s", title);
    item->active = 0;
    desktop->taskbar_count++;

    if (out_window != NULL) {
        *out_window = win;
    }

    return FHOS_DESKTOP_OK;
}

/*
 * fhos_desktop_close_window - 按 id 关闭窗口
 *
 * 找到匹配窗口后将其 visible 置为 0，并从任务栏中移除对应项
 * （后续项前移，taskbar_count 减 1）。
 */
FhosDesktopResult fhos_desktop_close_window(FhosDesktop *desktop, int window_id)
{
    if (desktop == NULL) {
        return FHOS_DESKTOP_ERR_INVALID_ARG;
    }

    size_t i;
    int found = 0;
    for (i = 0; i < desktop->window_count; i++) {
        if (desktop->windows[i].window_id == window_id) {
            desktop->windows[i].visible = 0;
            found = 1;
            break;
        }
    }

    if (!found) {
        return FHOS_DESKTOP_ERR_WINDOW_NOT_FOUND;
    }

    /* 从任务栏中移除对应项 */
    long tb_idx = taskbar_find_index(desktop, window_id);
    if (tb_idx >= 0) {
        size_t tb_i = (size_t)tb_idx;
        memmove(&desktop->taskbar_items[tb_i],
                &desktop->taskbar_items[tb_i + 1],
                (desktop->taskbar_count - tb_i - 1) * sizeof(FhosTaskbarItem));
        desktop->taskbar_count--;
    }

    return FHOS_DESKTOP_OK;
}

/*
 * fhos_desktop_top_window - 置顶窗口
 *
 * 将指定窗口 topmost 置为 1，并更新任务栏项 active 为 1，
 * 同时将其他窗口的 topmost 与任务栏项 active 复位。
 */
FhosDesktopResult fhos_desktop_top_window(FhosDesktop *desktop, int window_id)
{
    if (desktop == NULL) {
        return FHOS_DESKTOP_ERR_INVALID_ARG;
    }

    size_t i;
    int found = 0;
    for (i = 0; i < desktop->window_count; i++) {
        if (desktop->windows[i].window_id == window_id) {
            found = 1;
            break;
        }
    }

    if (!found) {
        return FHOS_DESKTOP_ERR_WINDOW_NOT_FOUND;
    }

    if (desktop->windows[i].topmost) {
        return FHOS_DESKTOP_ERR_ALREADY_TOP;
    }

    /* 复位所有窗口的 topmost 与任务栏 active */
    for (i = 0; i < desktop->window_count; i++) {
        desktop->windows[i].topmost = 0;
    }
    for (i = 0; i < desktop->taskbar_count; i++) {
        desktop->taskbar_items[i].active = 0;
    }

    /* 置顶目标窗口 */
    desktop->windows[i].topmost = 1;
    desktop->windows[i].visible = 1;

    /* 更新任务栏项 active */
    long tb_idx = taskbar_find_index(desktop, window_id);
    if (tb_idx >= 0) {
        desktop->taskbar_items[(size_t)tb_idx].active = 1;
    }

    return FHOS_DESKTOP_OK;
}

/*
 * fhos_desktop_refresh_taskbar - 生成/刷新任务栏项
 *
 * 遍历所有 visible 为 1 的窗口，确保任务栏中存在对应项。
 */
FhosDesktopResult fhos_desktop_refresh_taskbar(FhosDesktop *desktop)
{
    if (desktop == NULL) {
        return FHOS_DESKTOP_ERR_INVALID_ARG;
    }

    size_t i;
    for (i = 0; i < desktop->window_count; i++) {
        if (desktop->windows[i].visible) {
            if (taskbar_find_index(desktop, desktop->windows[i].window_id) >= 0) {
                continue; /* 已存在 */
            }
            if (desktop->taskbar_count >= desktop->taskbar_capacity) {
                return FHOS_DESKTOP_ERR_TASKBAR_LIMIT;
            }
            FhosTaskbarItem *item = &desktop->taskbar_items[desktop->taskbar_count];
            item->window_id = desktop->windows[i].window_id;
            snprintf(item->label, FHOS_TASKBAR_LABEL_MAX, "%s", desktop->windows[i].title);
            item->active = 0;
            desktop->taskbar_count++;
        }
    }

    return FHOS_DESKTOP_OK;
}

/*
 * fhos_desktop_destroy - 销毁桌面实例
 *
 * 释放 windows 与 taskbar_items 数组，并清零 desktop。
 */
FhosDesktopResult fhos_desktop_destroy(FhosDesktop *desktop)
{
    if (desktop == NULL) {
        return FHOS_DESKTOP_OK;
    }

    free(desktop->windows);
    free(desktop->taskbar_items);

    memset(desktop, 0, sizeof(*desktop));

    return FHOS_DESKTOP_OK;
}

/*
 * fhos_desktop_result_str - 错误码转可读字符串
 */
const char *fhos_desktop_result_str(FhosDesktopResult result)
{
    switch (result) {
        case FHOS_DESKTOP_OK:
            return "success";
        case FHOS_DESKTOP_ERR_INVALID_ARG:
            return "invalid argument";
        case FHOS_DESKTOP_ERR_NO_MEMORY:
            return "out of memory";
        case FHOS_DESKTOP_ERR_WINDOW_LIMIT:
            return "window limit reached";
        case FHOS_DESKTOP_ERR_TASKBAR_LIMIT:
            return "taskbar limit reached";
        case FHOS_DESKTOP_ERR_WINDOW_NOT_FOUND:
            return "window not found";
        case FHOS_DESKTOP_ERR_ALREADY_TOP:
            return "window already topmost";
        case FHOS_DESKTOP_ERR_INTERNAL:
            return "internal error";
        default:
            return "unknown";
    }
}
