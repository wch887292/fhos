#!/bin/bash
set -u
cd /root/fhos-build || exit 1
R=build/rootfs
echo "=== calamares 二进制里 instances 相关字符串 ==="
strings "$R/usr/bin/calamares" 2>/dev/null | grep -iE "instance|Custom instance|module instance|Invalid entry" | head -30

echo ""
echo "=== 尝试从系统里找任何含 instances: 的 calamares 配置 ==="
grep -rl "instances" "$R/usr/share/calamares" "$R/etc/calamares" 2>/dev/null | head -10

echo ""
echo "=== 从 apt 源码索引找（若有）==="
find /root -path "*calamares*" -name "settings.conf" 2>/dev/null | head -5
