#!/bin/bash
# 侦察 fhos 装到硬盘的可行性：persistence 支持 / 安装器 / 装机工具
set -u
cd /root/fhos-build || exit 1
R=build/rootfs
SQ=build/iso-tree/live/filesystem.squashfs
ISO=build/fhos.iso

echo "========== 1. live-boot persistence 支持 =========="
[ -x "$R/usr/bin/live-persistence" ] && echo "OK   live-persistence 工具在" || echo "MISS live-persistence"
echo "--- /lib/live/boot 下 persistence 相关 hook ---"
ls "$R/lib/live/boot" 2>/dev/null | grep -i persist || echo "(无独立 persistence hook)"
echo "--- initrd 内的 persistence 脚本 ---"
rm -rf .initrdchk; mkdir -p .initrdchk
(cd .initrdchk && gzip -dc ../build/iso-tree/boot/initrd.img 2>/dev/null | cpio -idm 2>/dev/null)
find .initrdchk -iname "*persist*" 2>/dev/null | head -10
[ -f .initrdchk/scripts/live 2>/dev/null ] && grep -qi persist .initrdchk/scripts/live && echo "OK   initrd live 脚本含 persistence 逻辑" || echo "--- initrd live 脚本检查 ---"
find .initrdchk -maxdepth 3 -type f 2>/dev/null | grep -iE "/live|persist" | head -10
rm -rf .initrdchk

echo ""
echo "========== 2. 图形/文本安装器 =========="
for b in calamares ubiquity debian-installer; do
  find "$R/usr/bin" "$R/usr/sbin" -maxdepth 1 -name "$b" 2>/dev/null | head -1 | grep -q . && echo "OK   $b" || echo "MISS $b"
done
echo "--- ISO 顶层目录（有无 install.amd64 / d-i）---"
xorriso -indev "$ISO" -find / -maxdepth 1 2>/dev/null | head -20

echo ""
echo "========== 3. rootfs 内装机工具 =========="
for b in grub-install update-grub grub-mkconfig parted fdisk sfdisk mkfs.ext4 mkfs.vfat mkfs.btrfs; do
  P=$(find "$R/usr/sbin" "$R/sbin" "$R/usr/bin" -maxdepth 1 -name "$b" 2>/dev/null | head -1)
  [ -n "$P" ] && echo "OK   $b" || echo "MISS $b"
done

echo ""
echo "========== 4. 当前 fstab 与磁盘结构 =========="
echo "--- /etc/fstab ---"
cat "$R/etc/fstab" 2>/dev/null | grep -v '^#' | grep -v '^$' | head -10 || echo "(空)"
echo "--- rootfs 顶层 ---"
ls -ld "$R"/boot "$R"/etc "$R"/usr "$R"/var "$R"/home "$R"/root 2>/dev/null

echo ""
echo "========== 5. initrd 是否含 live-boot hook =========="
rm -rf .initrdchk2; mkdir -p .initrdchk2
(cd .initrdchk2 && gzip -dc ../build/iso-tree/boot/initrd.img 2>/dev/null | cpio -idm 2>/dev/null)
find .initrdchk2 -maxdepth 4 -type f 2>/dev/null | grep -iE "live-boot|live_init|live.conf|hooks" | head -10
rm -rf .initrdchk2
