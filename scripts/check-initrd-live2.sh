#!/bin/bash
# 用 zstd 解压 ISO initrd（zstd 压缩），检查 live-boot 组件
set -u
cd /root/fhos-build || exit 1
echo "=== zstd 可用性 ==="
command -v zstd && echo "宿主有 zstd" || echo "宿主无 zstd"
ZSTD=$(command -v zstd 2>/dev/null || true)

if [ -n "$ZSTD" ]; then
  echo "=== 解压 zstd initrd ==="
  rm -rf .iz; mkdir .iz
  zstd -dc build/iso-tree/boot/initrd.img 2>/dev/null | (cd .iz && cpio -idm 2>/dev/null)
  echo "条目数: $(find .iz -type f 2>/dev/null | wc -l)"
  echo "=== live 相关 ==="
  find .iz -type f 2>/dev/null | grep -iE "live|overlay|findiso|casper" | head -20
  echo "=== scripts 目录 ==="
  find .iz -path "*scripts*" -type f 2>/dev/null | head -20
  rm -rf .iz
else
  echo "=== 用 rootfs 的 lsinitramfs ==="
  cp build/iso-tree/boot/initrd.img build/rootfs/tmp-initrd-check.img
  for p in dev proc sys; do mount --bind /$p build/rootfs/$p 2>/dev/null || true; done
  chroot build/rootfs bash -c 'echo "总数:"; lsinitramfs /tmp-initrd-check.img 2>/dev/null | wc -l; echo "live 相关:"; lsinitramfs /tmp-initrd-check.img 2>/dev/null | grep -iE "live|overlay|findiso" | head -20' 2>&1
  for p in dev proc sys; do mountpoint -q build/rootfs/$p 2>/dev/null && umount -l build/rootfs/$p 2>/dev/null || true; done
  rm -f build/rootfs/tmp-initrd-check.img
fi
