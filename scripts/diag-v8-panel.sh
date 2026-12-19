#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# 诊断 v8 面板/窗口管理器配置是否会导致 xfce4-panel / xfwm4 崩溃
set -uo pipefail
cd /root/fhos-build
R="build/rootfs"

echo "=== 1. 面板插件目录里实际有哪些插件 ==="
find "${R}/usr/lib/xfce4/panel-plugins" "${R}/usr/lib/xfce4/panel" -type f -name "*.so" 2>/dev/null | sed 's|.*/||' | sort

echo "=== 2. 我们配置里引用的插件 ID ==="
grep -oE 'value="(whiskermenu|tasklist|separator|systray|clock|showdesktop|actions)"' \
    "${R}/root/.config/xfce4/xfconf/xfce-perchannel-xml/xfce4-panel.xml" 2>/dev/null | sort -u

echo "=== 3. 逐个核对插件 .so 是否存在 ==="
for p in whiskermenu tasklist separator systray clock showdesktop actions; do
    n=$(find "${R}/usr/lib/xfce4" -name "lib${p}.so" 2>/dev/null | wc -l)
    echo "  $p -> lib${p}.so 数量=$n"
done

echo "=== 4. xfwm4 button_layout 合法性 ==="
grep -i button_layout "${R}/root/.config/xfce4/xfconf/xfce-perchannel-xml/xfwm4.xml" 2>/dev/null

echo "=== 5. Greybird 是否有 xfwm4 主题（没有则窗口无边框）==="
find "${R}/usr/share/themes/Greybird" -maxdepth 2 -type d 2>/dev/null | head -20

echo "=== 6. Papirus / Greybird 目录真实存在 ==="
ls -ld "${R}/usr/share/icons/Papirus" "${R}/usr/share/themes/Greybird" 2>/dev/null
