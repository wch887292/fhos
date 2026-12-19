#!/bin/bash
set -u
cd /root/fhos-build || exit 1
R=build/rootfs
MD="$R/usr/lib/x86_64-linux-gnu/calamares/modules"

echo "=== shellprocess.so 全部可读字符串（筛配置键）==="
strings "$MD/shellprocess/libcalamares_job_shellprocess.so" 2>/dev/null | grep -vE "^_|^GLIBC|^Qt|^CXX|^\.so|gxx|GLIBCXX" | grep -iE "script|command|name|user|timeout|working|environment|danger|critical|cmd" | sort -u | head -40

echo ""
echo "=== bootloader 官方示例（从 apt 包文档或源码缓存）==="
find "$R/usr/share" -path "*calamares*" -name "bootloader.conf*" 2>/dev/null | head
# 尝试从网上已下载的源码包找（若有）
find /root -name "bootloader.conf" 2>/dev/null | head -5

echo ""
echo "=== 校验工具：python3 jsonschema 是否可用 ==="
chroot "$R" python3 -c "import jsonschema; print('jsonschema OK', jsonschema.__version__)" 2>/dev/null || echo "无 jsonschema"
