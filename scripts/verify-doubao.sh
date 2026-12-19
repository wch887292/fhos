#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# 核验豆包快捷方式进入 squashfs
set -uo pipefail
cd /root/fhos-build
SQ="build/iso-tree/live/filesystem.squashfs"
echo "=== 豆包桌面图标 ==="
unsquashfs -cat "$SQ" root/Desktop/doubao.desktop 2>/dev/null || echo "MISS"
echo "=== 豆包命令行启动器 ==="
unsquashfs -cat "$SQ" usr/local/bin/fhos-doubao 2>/dev/null || echo "MISS"
echo "=== 面板回退确认：用户级 xfconf 应为空 ==="
unsquashfs -l "$SQ" 2>/dev/null | grep "root/.config/xfce4/xfconf/xfce-perchannel-xml/" | head -10 || echo "  (无用户级 xfconf = 已回退默认面板)"
