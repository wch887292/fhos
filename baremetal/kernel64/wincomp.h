#ifndef FHOS_WINCOMP_H
#define FHOS_WINCOMP_H

#include "kernel.h"
#include "surf.h"

/* ============================================================
 * Stage2.2f1b：PE 窗口离屏表面 + 合成呈现（串行会话模型）
 *
 * 开启窗口模式后，GDI 调用不再直写物理帧缓冲，而是画到按进程绑定的
 * 客户区 surf；PE 每次 ReleaseDC（一帧结束）由 wincomp_present() 把
 * 外框/标题栏/客户区一次性合成到已经画好的 wm 桌面上。
 *
 * f1b 仍是"单个 autorun PE 前台运行、退出后 wm 接管"的串行模型：
 * 不做并发调度、焦点路由、鼠标命中与窗口拖动（留给 f1c/f2）。
 * ============================================================ */

/* 屏幕上的窗口几何（客户区 CW×CH，上方 TITLE_H 标题栏，1px 外框） */
#define WINCOMP_X        232
#define WINCOMP_Y        118
#define WINCOMP_BORDER   1
#define WINCOMP_TITLE_H  30
#define WINCOMP_CW       560
#define WINCOMP_CH       360

void wincomp_set_enabled(int on);
int  wincomp_enabled(void);

/* 取（必要时懒分配并初始化）某 pid 的客户区表面；未启用/内存不足返回 NULL。 */
struct surf *wincomp_surface(u32 pid);

/* 把该 pid 的客户区表面连同标题栏/外框合成到帧缓冲。无表面则空操作。 */
void wincomp_present(u32 pid, const char *title);

/* 进程回收时释放其表面物理页。 */
void wincomp_release(u32 pid);

#endif /* FHOS_WINCOMP_H */
