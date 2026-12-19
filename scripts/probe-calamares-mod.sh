#!/bin/bash
set -u
cd /root/fhos-build || exit 1
R=build/rootfs
MD="$R/usr/lib/x86_64-linux-gnu/calamares/modules"

echo "=== modules 目录真实位置 ==="
find "$R/usr/lib" -type d -name calamares 2>/dev/null | head -5
find "$R/usr/lib" -type d -name modules 2>/dev/null | grep -i calamares | head -5

echo "=== shellprocess 文件 ==="
find "$R/usr/lib" -iname "*shellprocess*" 2>/dev/null | head -10

echo "=== unpackfs 文件 ==="
find "$R/usr/lib" -iname "*unpackfs*" 2>/dev/null | head -10

echo "=== unpackfs main.py 配置键（若 Python 模块）==="
UP=$(find "$R/usr/lib" -name "main.py" -path "*unpackfs*" 2>/dev/null | head -1)
echo "unpackfs main.py = $UP"
[ -n "$UP" ] && grep -inE "unpack|source|destination|sourceFS|configuration|value\(" "$UP" | head -30

echo "=== shellprocess 配置键（Python 模块）==="
SP=$(find "$R/usr/lib" -name "main.py" -path "*shellprocess*" 2>/dev/null | head -1)
echo "shellprocess main.py = $SP"
[ -n "$SP" ] && grep -inE "script|command|name|user|timeout|configuration|value\(" "$SP" | head -30
