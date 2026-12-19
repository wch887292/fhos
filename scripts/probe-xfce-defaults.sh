#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# 侦察 Xfce 系统级默认 xfconf 路径，确保回退后壁纸/主题仍生效
set -uo pipefail
cd /root/fhos-build
R="build/rootfs"

echo "=== 1. /etc/xdg/xfce4/xfconf 现有默认配置 ==="
find "${R}/etc/xdg/xfce4/xfconf" -type f 2>/dev/null | sort

echo "=== 2. xsessionrc / Xinit 环境变量注入点 ==="
ls -la "${R}/etc/xdg/xfce4/" 2>/dev/null
find "${R}/etc/X11" -name "Xsession*" -o -name "xinitrc*" 2>/dev/null | head

echo "=== 3. 用户目录 xfconf（要删的）==="
ls -la "${R}/root/.config/xfce4/xfconf/xfce-perchannel-xml/" 2>/dev/null

echo "=== 4. 壁纸文件确认 ==="
ls -lh "${R}/usr/share/backgrounds/fhos-lingmo.png" 2>/dev/null

echo "=== 5. 默认面板配置（xfce4-panel 系统级）==="
cat "${R}/etc/xdg/xfce4/xfconf/xfce-perchannel-xml/xfce4-panel.xml" 2>/dev/null | head -40 || echo "无系统级面板配置（用内置默认）"
