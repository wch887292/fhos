#!/bin/bash
# 检查用户提供的 VMware linux.iso 内容，并对比已装 open-vm-tools
# 作者：晋江市虹启智信息咨询工作室 / 飞扬研发中心 / 负责人 吴赐虹
set -u
SRC=/mnt/c/Users/Administrator/Downloads/linux.iso

echo "=== 1. 文件信息 ==="
ls -lh "$SRC" 2>/dev/null || { echo "文件不存在"; exit 1; }

echo ""
echo "=== 2. 挂载并列出内容 ==="
MD=/root/fhos-build/.vmtools-iso-chk
rm -rf "$MD"; mkdir -p "$MD"
mount -o loop,ro "$SRC" "$MD" 2>&1 || { echo "挂载失败"; rmdir "$MD"; exit 1; }
ls -la "$MD"

echo ""
echo "=== 3. 找 VMwareTools tarball 与版本 ==="
find "$MD" -maxdepth 2 -iname "*.tar.gz" -o -maxdepth 2 -iname "*.deb" -o -maxdepth 2 -iname "*.rpm" 2>/dev/null | head -10
TB=$(find "$MD" -maxdepth 1 -iname "VMwareTools-*.tar.gz" | head -1)
if [ -n "$TB" ]; then
    VER=$(basename "$TB" | sed 's/VMwareTools-//; s/\.tar\.gz//')
    echo "官方安装包版本: $VER"
fi

echo ""
echo "=== 4. manifest/组件清单（看含哪些功能）==="
find "$MD" -maxdepth 2 -iname "manifest*" -o -maxdepth 2 -iname "*.txt" 2>/dev/null | head -5

echo ""
echo "=== 5. 卸载 ==="
umount "$MD" 2>/dev/null; rmdir "$MD" 2>/dev/null

echo ""
echo "=== 6. 对比：rootfs 已装 open-vm-tools 版本 ==="
R=/root/fhos-build/build/rootfs
grep -A1 "^Package: open-vm-tools-desktop$" "$R/var/lib/dpkg/status" 2>/dev/null | head -3
echo "vmusr 插件（剪贴板/拖拽/分辨率）:"
ls "$R/usr/lib/x86_64-linux-gnu/open-vm-tools/plugins/vmusr/" 2>/dev/null
echo "官方自启项内容:"
cat "$R/etc/xdg/autostart/vmware-user.desktop" 2>/dev/null
