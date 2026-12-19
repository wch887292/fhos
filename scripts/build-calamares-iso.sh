#!/bin/bash
# 重打带 Calamares 图形安装器的 fhos ISO 并回传 Windows
set -u
cd /root/fhos-build || exit 1
WIN_ISO="/mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos-v8.iso"

echo "==> 确认关键组件在 rootfs"
for f in usr/bin/calamares usr/sbin/parted usr/sbin/sgdisk usr/sbin/mkfs.vfat etc/calamares/settings.conf etc/calamares/branding/fhos/branding.desc; do
  [ -e "build/rootfs/$f" ] && echo "OK   $f" || echo "MISS $f"
done

echo "==> 确认 initrd 含 live-boot（能引导 live）"
rm -rf .ichk; mkdir .ichk
(cd .ichk && zcat ../build/iso-tree/boot/initrd.img 2>/dev/null | cpio -idm 2>/dev/null)
find .ichk -type f 2>/dev/null | grep -qi live && echo "OK initrd 含 live 组件" || echo "WARN initrd 未见 live 组件"
rm -rf .ichk

echo "==> 重打 ISO（相对路径）"
bash scripts/build-iso.sh

echo "==> 拷回 Windows"
cp -f build/fhos.iso "$WIN_ISO"
ls -lh build/fhos.iso "$WIN_ISO"
echo "==> 完成"
