#!/bin/bash
# 探测 fhos 当前输入法链路与桌面 service 真实状态
# 作者：晋江市虹启智信息咨询工作室 / 飞扬研发中心 / 负责人 吴赐虹
set -u
cd /root/fhos-build || exit 1
R=build/rootfs

echo "========== 1. 桌面 service 位置 =========="
find "$R/etc/systemd/system" -type f 2>/dev/null | grep -iE "fhos|desktop|display|xorg" | head -20
echo "--- 直接尝试常见路径 ---"
for f in fhos-desktop.service fhos.service desktop.service; do
    if [ -f "$R/etc/systemd/system/$f" ]; then
        echo "FOUND: /etc/systemd/system/$f"
        echo "--- 内容 ---"
        cat "$R/etc/systemd/system/$f"
    fi
done

echo ""
echo "========== 2. IM 环境变量（所有可能位置）=========="
for f in "$R/etc/profile.d/"*im* "$R/etc/profile.d/"*ibus* "$R/etc/profile.d/"*fcitx*; do
    [ -f "$f" ] && { echo "--- $f"; cat "$f"; }
done
grep -rE "GTK_IM_MODULE|QT_IM_MODULE|XMODIFIERS" "$R/etc/profile" "$R/etc/profile.d/" "$R/etc/environment" 2>/dev/null | head -20 || echo "无 IM 环境变量"

echo ""
echo "========== 3. autostart 全列表 =========="
ls -1 "$R/etc/xdg/autostart/" 2>/dev/null

echo ""
echo "========== 4. ibus / fcitx 二进制 =========="
for b in ibus-daemon ibus-setup fcitx fcitx5 fcitx-config-gtk; do
    [ -x "$R/usr/bin/$b" ] && echo "OK   $b" || echo "MISS $b"
done

echo ""
echo "========== 5. ISO 内 service（从 squashfs 直接读）=========="
SQ=build/iso-tree/live/filesystem.squashfs
if [ -f "$SQ" ]; then
    unsquashfs -cat "$SQ" etc/systemd/system/fhos-desktop.service 2>/dev/null | head -30 || echo "ISO 中无该 service"
else
    echo "squashfs 不存在: $SQ"
fi
echo "探测完成"
