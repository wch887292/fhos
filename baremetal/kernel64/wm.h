#ifndef FHOS_WM_H
#define FHOS_WM_H

#include "kernel.h"

/* Stage1.9：内核态窗口管理器
 * 在 gfx 线性帧缓冲之上提供：桌面背景、任务栏、可拖动窗口、
 * PS/2 鼠标光标、键盘事件分发、系统状态与日志面板。 */

enum wm_win_kind {
    WM_WIN_STATUS = 1,   /* CPU / 内存 / 磁盘 / 任务 */
    WM_WIN_LOG    = 2,   /* 内核日志滚动面板 */
    WM_WIN_ROADMAP= 3    /* 里程碑与能力边界 */
};

int  wm_init(void);                 /* 建窗口、首次全屏绘制；0=成功 */
int  wm_run(void);                  /* 进入桌面事件循环（正常不返回） */
void wm_poll(void);                 /* 单次事件处理 + 必要重绘 */
void wm_redraw(void);               /* 强制整屏重绘 */
void wm_log_line(const char *s);    /* klog 同时喂给日志窗口 */

int  wm_window_count(void);
int  wm_focused_id(void);
u32  wm_event_count(void);          /* 键盘+鼠标事件累计，供自检 */
u32  wm_redraw_count(void);
void wm_status_text(char *buf, size_t len);   /* 单行状态摘要（串口/控制台用） */

#endif
