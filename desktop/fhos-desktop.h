/*
 * fhos-desktop.h - fhos 自研桌面核心公共头文件
 *
 * 署名：
 * - 公司：晋江市虹启智信息咨询工作室
 * - 中心：飞扬研发中心
 * - 负责人：吴赐虹
 *
 * 本头文件定义 fhos 桌面核心的公共 API、错误码枚举 FhosDesktopResult、
 * 窗口结构 FhosWindow、任务栏项结构 FhosTaskbarItem 与桌面实例结构
 * FhosDesktop，并声明桌面初始化、新增窗口、按 id 关闭窗口、置顶窗口、
 * 生成任务栏项与桌面销毁六个核心函数。
 *
 * 骨架级说明：本组件为纯 C99 实现，仅依赖 C 标准库，不依赖 X11 或 GTK，
 * 可在 Windows MinGW gcc 下以 -std=c99 -Wall -Wextra 编译。X11 后端
 * 作为后续阶段接入，当前以注释占位。
 */

#ifndef FHOS_DESKTOP_H
#define FHOS_DESKTOP_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* fhos-desktop 版本号 */
#define FHOS_DESKTOP_VERSION "0.1.0"

/*
 * FhosDesktopResult - fhos 桌面核心统一错误码
 *
 * 所有公共函数均返回 FhosDesktopResult，FHOS_DESKTOP_OK 表示成功，
 * 其余值表示各类错误，便于上层区分失败原因。
 */
typedef enum FhosDesktopResult {
    FHOS_DESKTOP_OK = 0,            /* 成功 */
    FHOS_DESKTOP_ERR_INVALID_ARG,   /* 参数非法（空指针等） */
    FHOS_DESKTOP_ERR_NO_MEMORY,     /* 内存分配失败 */
    FHOS_DESKTOP_ERR_WINDOW_LIMIT,  /* 窗口数量已达容量上限 */
    FHOS_DESKTOP_ERR_TASKBAR_LIMIT, /* 任务栏项数量已达容量上限 */
    FHOS_DESKTOP_ERR_WINDOW_NOT_FOUND, /* 指定 id 的窗口不存在 */
    FHOS_DESKTOP_ERR_ALREADY_TOP,   /* 窗口已处于置顶状态 */
    FHOS_DESKTOP_ERR_INTERNAL       /* 内部未知错误 */
} FhosDesktopResult;

/*
 * FhosWindow - 桌面窗口描述
 *
 * window_id   : 窗口唯一标识，由桌面自增生成，从 1 开始递增
 * title       : 窗口标题（UTF-8 字符串，以 NUL 结尾）
 * x, y        : 窗口左上角坐标（像素）
 * width, height : 窗口宽高（像素）
 * visible     : 是否可见（1 = 可见，0 = 隐藏）
 * topmost     : 是否置顶（1 = 置顶，0 = 普通层级）
 */
typedef struct FhosWindow {
    int window_id;
    char title[64];
    int x;
    int y;
    int width;
    int height;
    int visible;
    int topmost;
} FhosWindow;

/*
 * FhosTaskbarItem - 任务栏项描述
 *
 * window_id : 关联的窗口 id
 * label     : 任务栏显示文本（UTF-8 字符串，以 NUL 结尾）
 * active    : 是否处于激活状态（1 = 激活，0 = 未激活）
 */
typedef struct FhosTaskbarItem {
    int window_id;
    char label[64];
    int active;
} FhosTaskbarItem;

/*
 * FhosDesktop - 桌面实例
 *
 * windows     : 窗口数组，由 fhos_desktop_create 内部分配，
 *               调用方用 fhos_desktop_destroy 释放
 * window_count : 当前窗口数量
 * window_capacity : 窗口数组容量上限
 * taskbar_items : 任务栏项数组，由 fhos_desktop_create 内部分配，
 *               调用方用 fhos_desktop_destroy 释放
 * taskbar_count : 当前任务栏项数量
 * taskbar_capacity : 任务栏项数组容量上限
 * next_window_id : 下一个待分配的窗口 id（从 1 开始）
 */
typedef struct FhosDesktop {
    FhosWindow *windows;
    size_t window_count;
    size_t window_capacity;
    FhosTaskbarItem *taskbar_items;
    size_t taskbar_count;
    size_t taskbar_capacity;
    int next_window_id;
} FhosDesktop;

/*
 * fhos_desktop_create - 初始化桌面实例
 *
 * 分配 FhosDesktop 结构体及其内部窗口数组与任务栏项数组，
 * 并将窗口容量设为 window_capacity、任务栏容量设为 taskbar_capacity。
 * 成功时返回 FHOS_DESKTOP_OK 并填充 desktop，调用方使用完毕后
 * 必须调用 fhos_desktop_destroy 释放。
 *
 * window_capacity / taskbar_capacity 为 0 时使用默认值 16。
 * 内存不足时返回 FHOS_DESKTOP_ERR_NO_MEMORY，desktop 内容不被修改。
 */
FhosDesktopResult fhos_desktop_create(FhosDesktop *desktop,
                                      size_t window_capacity,
                                      size_t taskbar_capacity);

/*
 * fhos_desktop_add_window - 新增一个窗口
 *
 * 在 desktop 中追加一个新窗口，分配自增的 window_id，
 * 将 title 复制到 window->title，并初始化坐标与宽高。
 * 成功后自动在任务栏中生成对应的 FhosTaskbarItem（label 取窗口 title）。
 *
 * 窗口数量已达容量上限时返回 FHOS_DESKTOP_ERR_WINDOW_LIMIT；
 * 任务栏项数量已达容量上限时返回 FHOS_DESKTOP_ERR_TASKBAR_LIMIT；
 * desktop 或 title 为 NULL 时返回 FHOS_DESKTOP_ERR_INVALID_ARG。
 * 成功时通过 out_window 返回新窗口的指针（指向 desktop->windows 内部），
 * out_window 可为 NULL。
 */
FhosDesktopResult fhos_desktop_add_window(FhosDesktop *desktop,
                                          const char *title,
                                          int x, int y,
                                          int width, int height,
                                          FhosWindow **out_window);

/*
 * fhos_desktop_close_window - 按 id 关闭窗口
 *
 * 在 desktop 中查找 window_id 匹配的窗口，将其 visible 置为 0，
 * 并从任务栏中移除对应的 FhosTaskbarItem（后续项前移，taskbar_count 减 1）。
 * 找到并关闭成功返回 FHOS_DESKTOP_OK；id 不存在返回 FHOS_DESKTOP_ERR_WINDOW_NOT_FOUND；
 * desktop 为 NULL 返回 FHOS_DESKTOP_ERR_INVALID_ARG。
 */
FhosDesktopResult fhos_desktop_close_window(FhosDesktop *desktop, int window_id);

/*
 * fhos_desktop_top_window - 置顶窗口
 *
 * 将指定 window_id 的窗口 topmost 置为 1，并更新任务栏项的 active 为 1；
 * 同时将其他窗口的 topmost 与任务栏项 active 复位。
 * 成功返回 FHOS_DESKTOP_OK；窗口已置顶返回 FHOS_DESKTOP_ERR_ALREADY_TOP；
 * id 不存在返回 FHOS_DESKTOP_ERR_WINDOW_NOT_FOUND。
 */
FhosDesktopResult fhos_desktop_top_window(FhosDesktop *desktop, int window_id);

/*
 * fhos_desktop_refresh_taskbar - 生成/刷新任务栏项
 *
 * 遍历 desktop 中所有 visible 为 1 的窗口，确保任务栏中存在对应的
 * FhosTaskbarItem（label 取窗口 title）。若任务栏项数量已达容量上限，
 * 返回 FHOS_DESKTOP_ERR_TASKBAR_LIMIT；否则追加新项并返回 FHOS_DESKTOP_OK。
 * desktop 为 NULL 返回 FHOS_DESKTOP_ERR_INVALID_ARG。
 */
FhosDesktopResult fhos_desktop_refresh_taskbar(FhosDesktop *desktop);

/*
 * fhos_desktop_destroy - 销毁桌面实例
 *
 * 释放 desktop 内部分配的窗口数组与任务栏项数组，
 * 并将 desktop 内容清零（窗口数、容量、任务栏数等归零）。
 * desktop 为 NULL 时直接返回 FHOS_DESKTOP_OK（空操作）。
 */
FhosDesktopResult fhos_desktop_destroy(FhosDesktop *desktop);

/*
 * fhos_desktop_result_str - 将错误码转换为可读字符串
 *
 * 返回与 result 对应的中文/英文描述字符串，便于上层日志输出。
 * result 为 NULL 时返回 "unknown"。
 */
const char *fhos_desktop_result_str(FhosDesktopResult result);

#ifdef __cplusplus
}
#endif

#endif /* FHOS_DESKTOP_H */
