#!/bin/bash
# 精确检查 ISO 内 initrd 是否含 live-boot（决定能否引导 live 桌面）
set -u
cd /root/fhos-build || exit 1
echo "=== 解压 ISO 内 initrd ==="
rm -rf .ichk2; mkdir .ichk2
(cd .ichk2 && zcat ../build/iso-tree/boot/initrd.img 2>/dev/null | cpio -idm 2>/dev/null)
echo "条目数: $(find .ichk2 -type f 2>/dev/null | wc -l)"
echo "=== live 相关文件 ==="
find .ichk2 -type f 2>/dev/null | grep -iE "live|overlay|findiso|casper" | head -20
echo "=== scripts/init-premount 或 live 脚本 ==="
find .ichk2 -path "*scripts*" -type f 2>/dev/null | head -30
echo "=== 关键：init 脚本内容前 30 行 ==="
cat .ichk2/init 2>/dev/null | head -30
rm -rf .ichk2
