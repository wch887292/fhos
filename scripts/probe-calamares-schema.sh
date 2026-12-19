#!/bin/bash
set -u
cd /root/fhos-build || exit 1
R=build/rootfs
MD="$R/usr/lib/x86_64-linux-gnu/calamares/modules"

echo "=== unpackfs.schema.yaml ==="
cat "$MD/unpackfs/unpackfs.schema.yaml" 2>/dev/null | head -80

echo ""
echo "=== shellprocess 目录 ==="
ls -la "$MD/shellprocess/" 2>/dev/null

echo ""
echo "=== 各模块 schema 文件列表 ==="
find "$MD" -name "*.schema.yaml" 2>/dev/null | head -30

echo ""
echo "=== partition schema 里的 key（若存在）==="
PF=$(find "$MD" -path "*partition*" -name "*.schema.yaml" 2>/dev/null | head -1)
echo "partition schema = $PF"
[ -n "$PF" ] && grep -iE "manual|erase|partitionLayout|filesystem|mountPoint|size|initialPartitioningChoices|defaultPartitioning" "$PF" | head -40
