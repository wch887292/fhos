#!/bin/bash
# 安装 Calamares + 分区/格式化工具到 fhos rootfs（只装包，不改 ISO）
# 用后台跑，apt 下载 176 包需要几分钟
set -u
cd /root/fhos-build || exit 1
R=build/rootfs

echo "==> 挂载 bind"
for p in dev proc sys; do mount --bind /$p "$R/$p" 2>/dev/null || true; done

echo "==> 安装 Calamares + 装机工具"
chroot "$R" bash -c '
export DEBIAN_FRONTEND=noninteractive
apt-get install -y -qq calamares parted dosfstools gdisk udisks2 policykit-1 2>&1 | tail -20
echo "--- 结果 ---"
for b in calamares parted sgdisk mkfs.vfat mkfs.fat; do
  command -v $b >/dev/null 2>&1 && echo "OK   $b -> $(command -v $b)" || echo "MISS $b"
done
' 2>&1

echo "==> 卸载 bind"
for p in dev proc sys; do mountpoint -q "$R/$p" 2>/dev/null && umount -l "$R/$p" 2>/dev/null || true; done
for p in dev proc sys; do mountpoint -q "$R/$p" 2>/dev/null && umount -l "$R/$p" 2>/dev/null || true; done
echo "==> 完成（未重打 ISO）"
