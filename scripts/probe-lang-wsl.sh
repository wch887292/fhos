#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# 探测中文语言包真实包名
set -uo pipefail
cd /root/fhos-build
R="build/rootfs"
for p in dev proc sys; do mount --bind /$p "${R}/${p}" 2>/dev/null || true; done

echo "==> apt update 完整输出"
chroot "${R}" /bin/bash -c 'apt-get update 2>&1 | tail -8'

echo "==> search zh-hans"
chroot "${R}" /bin/bash -c 'apt-cache search language-pack-zh-hans 2>/dev/null'
echo "==> search xfce l10n / language-pack-xfce"
chroot "${R}" /bin/bash -c 'apt-cache search xfce 2>/dev/null | grep -iE "l10n|language|chinese|zh" | head -20'
echo "==> policy 精确"
chroot "${R}" /bin/bash -c 'apt-cache policy language-pack-zh-hans language-pack-zh-hans-base xfce4-l10n language-pack-gnome-zh-hans 2>/dev/null'

for p in dev proc sys; do mountpoint -q "${R}/${p}" 2>/dev/null && umount -l "${R}/${p}" 2>/dev/null || true; done
echo "==> 完成"
