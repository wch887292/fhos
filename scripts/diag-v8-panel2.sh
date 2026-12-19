#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# 精确定位 Xfce4 面板插件路径 + 检查实际加载
set -uo pipefail
cd /root/fhos-build
R="build/rootfs"

echo "=== 1. 全盘搜 xfce4 面板插件 .so ==="
find "${R}/usr/lib" -path "*xfce4*panel*" -name "*.so" 2>/dev/null | head -30

echo "=== 2. 搜各插件名 .so（全 /usr/lib）==="
for p in whiskermenu tasklist separator systray clock showdesktop actions; do
    f=$(find "${R}/usr/lib" -name "*${p}*.so" 2>/dev/null | head -1)
    [ -n "$f" ] && echo "  OK   $p -> ${f#${R}}" || echo "  MISS $p"
done

echo "=== 3. xfce4-panel 版本 ==="
find "${R}/usr/lib" -path "*xfce4*" -name "libxfce4panel*" 2>/dev/null | head -3

echo "=== 4. session 启动时会拉起哪些组件（看 xfce4-session 的 defaults）==="
find "${R}/etc/xdg/xfce4" "${R}/usr/share/xfce4" -type f 2>/dev/null | grep -iE "session|sessionrc|autostart" | head -20

echo "=== 5. 当前 autostart 目录全部内容 ==="
find "${R}/etc/xdg/autostart" -type f 2>/dev/null | sed 's|.*/||'

echo "=== 6. xfconf 是否需要 X 环境才能验证 ==="
ls -la "${R}/root/.config/xfce4/xfconf/xfce-perchannel-xml/" 2>/dev/null
