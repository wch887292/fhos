#!/bin/bash
# 探测搜狗输入法在 fhos (Debian bookworm) rootfs 中的可行性
# 作者：晋江市虹启智信息咨询工作室 / 飞扬研发中心 / 负责人 吴赐虹
set -u
BUILD=/root/fhos-build
ROOTFS="$BUILD/build/rootfs"

echo "========== 1. 当前输入法框架状态 =========="
for p in ibus ibus-libpinyin fcitx fcitx5; do
    if [ -d "$ROOTFS/usr/share/$p" ] || [ -x "$ROOTFS/usr/bin/$p" ]; then
        echo "PRESENT $p"
    else
        echo "ABSENT  $p"
    fi
done
echo "--- dpkg status 中 ibus/fcitx 记录 ---"
grep -iE '^Package: (ibus|fcitx)' "$ROOTFS/var/lib/dpkg/status" 2>/dev/null | head -20 || echo "无记录"

echo ""
echo "========== 2. 下载工具与网络连通性 =========="
for t in curl wget aria2c; do
    command -v $t >/dev/null 2>&1 && echo "HOST 有 $t: $(command -v $t)" || echo "HOST 无 $t"
done
echo "--- 测试搜狗 CDN 连通性 ---"
if command -v curl >/dev/null 2>&1; then
    curl -sIL --max-time 20 "http://cdn2.ime.sogou.com/dl/index/1684573474/sogoupinyin_4.2.1.145_amd64.deb" 2>/dev/null | grep -iE "HTTP/|content-length|content-type" | head -6 || echo "CDN 探测失败"
elif command -v wget >/dev/null 2>&1; then
    wget -S --spider --timeout=20 "http://cdn2.ime.sogou.com/dl/index/1684573474/sogoupinyin_4.2.1.145_amd64.deb" 2>&1 | grep -iE "HTTP/|Length|remote file" | head -6 || echo "CDN 探测失败"
else
    echo "无下载工具，跳过 CDN 探测"
fi

echo ""
echo "========== 3. Debian bookworm 源中 Fcitx4 + Qt5 依赖可用性 =========="
for m in dev proc sys; do mount --bind "/$m" "$ROOTFS/$m" 2>/dev/null || true; done
chroot "$ROOTFS" bash -c '
    apt-get update -qq 2>/dev/null
    for p in fcitx fcitx-config-gtk fcitx-frontend-gtk2 fcitx-frontend-gtk3 fcitx-frontend-qt5 fcitx-module-kimpanel fcitx-libs libqt5qml5 libqt5quick5 libqt5quickwidgets5 qml-module-qtquick2 libgsettings-qt1 im-config; do
        v=$(apt-cache policy "$p" 2>/dev/null | grep -i candidate | sed "s/.*: //")
        echo "$p => ${v:-NONE}"
    done
' 2>&1
for m in dev proc sys; do umount -l "$ROOTFS/$m" 2>/dev/null || true; done

echo ""
echo "========== 4. 磁盘空间 =========="
df -h "$BUILD" 2>/dev/null | tail -1
echo "探测完成"
