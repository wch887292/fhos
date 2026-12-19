#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# 精确核验：直接从 squashfs 读取文件内容（unsquashfs -cat），不走落盘路径
set -uo pipefail
cd /root/fhos-build
SQ="build/iso-tree/live/filesystem.squashfs"

echo "=== 1. 桌面 service 中文环境（真实文件内容）==="
unsquashfs -cat "$SQ" etc/systemd/system/fhos-desktop.service 2>/dev/null | grep -nE "Environment=|ExecStart=" || echo "  (读取失败)"

echo ""
echo "=== 2. 面板配置 begin/按钮/插件 ==="
unsquashfs -cat "$SQ" root/.config/xfce4/xfconf/xfce-perchannel-xml/xfce4-panel.xml 2>/dev/null \
    | grep -nE "whiskermenu|button-title|tasklist|systray|clock" || echo "  (读取失败)"

echo ""
echo "=== 3. 系统 locale（真实文件内容）==="
unsquashfs -cat "$SQ" etc/default/locale 2>/dev/null || echo "  (读取失败)"

echo ""
echo "=== 4. 壁纸配置 image-path ==="
unsquashfs -cat "$SQ" root/.config/xfce4/xfconf/xfce-perchannel-xml/xfce4-desktop.xml 2>/dev/null \
    | grep -nE "image-path|last-image" || echo "  (读取失败)"

echo ""
echo "=== 5. /proc 污染计数 ==="
N=$(unsquashfs -l "$SQ" 2>/dev/null | grep -cE "squashfs-root/proc/[0-9]")
echo "  宿主 /proc 条目数: ${N}"
