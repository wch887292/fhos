#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# fhos v8 主题包可用性探测（在 rootfs chroot 内查 apt）
set -uo pipefail
cd /root/fhos-build
R="build/rootfs"

echo "==> 挂载 bind"
mount --bind /proc "${R}/proc" 2>/dev/null || true
mount --bind /dev  "${R}/dev"  2>/dev/null || true
mount --bind /sys  "${R}/sys"  2>/dev/null || true

echo "==> apt update"
chroot "${R}" /bin/bash -c 'apt-get update -qq 2>&1 | tail -3'

echo "==> 关键包候选版本"
chroot "${R}" /bin/bash -c '
for p in xfce4-l10n language-pack-zh-hans xfce4-whiskermenu-plugin \
         papirus-icon-theme arc-theme greybird-gtk-theme \
         fonts-noto-cjk fonts-wqy-microhei ibus ibus-libpinyin; do
    cand=$(apt-cache policy "$p" 2>/dev/null | grep -i Candidate | sed "s/.*: *//")
    echo "  $p => ${cand:-未找到}"
done
'

echo "==> 卸载 bind"
for p in dev proc sys; do
    mountpoint -q "${R}/${p}" 2>/dev/null && umount -l "${R}/${p}" 2>/dev/null || true
done
echo "==> 探测完成"
