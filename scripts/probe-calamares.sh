#!/bin/bash
# 探测 Calamares 在 Debian bookworm rootfs 的可用性、依赖体积、内核情况
set -u
cd /root/fhos-build || exit 1
R=build/rootfs

echo "========== 1. Calamares 包可用性 =========="
for p in dev proc sys; do mount --bind /$p "$R/$p" 2>/dev/null || true; done
chroot "$R" bash -c '
echo "--- calamares 候选版本 ---"
apt-cache policy calamares 2>/dev/null | head -5
echo "--- calamares 依赖预览（install --simulate）---"
apt-get install -s calamares 2>/dev/null | grep -E "^(Inst|Conf)" | wc -l | xargs echo "将安装/conf 包数:"
apt-get install -s calamares 2>/dev/null | grep -E "^Inst" | awk "{print \$2}" | tr "\n" " " | head -c 1500
echo ""
echo "--- 需要下载体积 ---"
apt-get install -s calamares 2>/dev/null | grep -iE "Need to get|After this operation|upgraded, .* newly installed"
' 2>&1
for p in dev proc sys; do mountpoint -q "$R/$p" 2>/dev/null && umount -l "$R/$p" 2>/dev/null || true; done
for p in dev proc sys; do mountpoint -q "$R/$p" 2>/dev/null && umount -l "$R/$p" 2>/dev/null || true; done

echo ""
echo "========== 2. 内核与 initramfs 现状 =========="
echo "--- rootfs/boot ---"
ls -lh "$R"/boot/ 2>/dev/null | head -15
echo "--- 内核包 ---"
grep -iE "^Package: linux-image" "$R/var/lib/dpkg/status" 2>/dev/null | head -5
echo "--- initramfs-tools ---"
[ -x "$R/usr/sbin/update-initramfs" ] && echo "OK update-initramfs" || echo "MISS update-initramfs"
[ -x "$R/usr/sbin/mkinitramfs" ] && echo "OK mkinitramfs" || echo "MISS mkinitramfs"

echo ""
echo "========== 3. 装机相关工具（Calamares 依赖）=========="
for b in sgdisk parted mkfs.ext4 mkfs.vfat mount umount chroot; do
  P=$(find "$R/usr/sbin" "$R/sbin" "$R/usr/bin" -maxdepth 1 -name "$b" 2>/dev/null | head -1)
  [ -n "$P" ] && echo "OK   $b" || echo "MISS $b"
done

echo ""
echo "========== 4. 磁盘空间 =========="
df -h /root/fhos-build 2>/dev/null | tail -1
