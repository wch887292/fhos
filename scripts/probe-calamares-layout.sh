#!/bin/bash
# 查看 Calamares 安装后的模块目录、示例配置、branding 布局
set -u
cd /root/fhos-build || exit 1
R=build/rootfs

echo "========== 1. /usr/share/calamares 结构 =========="
find "$R/usr/share/calamares" -maxdepth 2 -type d 2>/dev/null | head -30

echo ""
echo "========== 2. 可用模块（lib）=========="
ls "$R/usr/lib/x86_64-linux-gnu/calamares/modules/" 2>/dev/null | head -50
echo "--- 备用路径 ---"
ls "$R/usr/lib/calamares/modules/" 2>/dev/null | head -50

echo ""
echo "========== 3. 自带示例配置（modules/*.conf）=========="
find "$R/usr/share/calamares" -name "*.conf" 2>/dev/null | head -30

echo ""
echo "========== 4. branding 组件 =========="
find "$R/usr/share/calamares/branding" -maxdepth 2 -type f 2>/dev/null | head -20

echo ""
echo "========== 5. /etc/calamares 现状 =========="
find "$R/etc/calamares" -type f 2>/dev/null | head -30 || echo "(无 /etc/calamares)"

echo ""
echo "========== 6. calamares 二进制依赖检查 =========="
ls -l "$R/usr/bin/calamares" 2>/dev/null
