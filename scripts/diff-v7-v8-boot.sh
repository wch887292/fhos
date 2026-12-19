#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# 对比 v7/v8 ISO 引导链差异，定位 v8 黑屏根因
set -uo pipefail
BASE="/mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22"
ISO7="${BASE}/fhos-v7.iso"
ISO8="${BASE}/fhos-v8.iso"

echo "=== 1. v7/v8 ISO 顶层文件对比 ==="
for tag in 7 8; do
    iso="${BASE}/fhos-v${tag}.iso"
    echo "--- v${tag} ---"
    xorriso -indev "${iso}" -find / -type f 2>/dev/null | sort | head -15
done

echo ""
echo "=== 2. v7/v8 GRUB 配置对比 ==="
for tag in 7 8; do
    iso="${BASE}/fhos-v${tag}.iso"
    echo "--- v${tag} grub.cfg ---"
    xorriso -indev "${iso}" -cat /boot/grub/grub.cfg 2>/dev/null | grep -v '^$'
done

echo ""
echo "=== 3. v7/v8 EFI 引导文件对比 ==="
for tag in 7 8; do
    iso="${BASE}/fhos-v${tag}.iso"
    echo "--- v${tag} efi.img 内文件 ---"
    xorriso -indev "${iso}" -cat /efi.img 2>/dev/null | head -c 0  # efi.img 是镜像, cat 无意义
    xorriso -indev "${iso}" -find / -type f 2>/dev/null | grep -iE "efi|grubx64|bootx64" | head
done

echo ""
echo "=== 4. v8 squashfs 内启动关键项 ==="
cd /root/fhos-build
SQ="build/iso-tree/live/filesystem.squashfs"
echo "--- fhos-desktop.service ---"
unsquashfs -cat "${SQ}" etc/systemd/system/fhos-desktop.service 2>/dev/null
echo "--- 是否存在 Xorg ---"
unsquashfs -l "${SQ}" 2>/dev/null | grep -E "bin/Xorg$" | head -2
echo "--- xorg.conf.d 配置 ---"
unsquashfs -l "${SQ}" 2>/dev/null | grep -iE "xorg.conf" | head
echo "--- ibus-daemon 二进制 ---"
unsquashfs -l "${SQ}" 2>/dev/null | grep -E "bin/ibus-daemon$" | head -2
