#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# fhos 桌面版追加：Windows 兼容层（Wine64）+ 驱动 + 中英文字体
# 在 WSL Ubuntu-22.04 下以 root 运行（桌面安装完成后再跑）
set -euo pipefail
cd /root/fhos-build

ROOTFS="build/rootfs"

echo "==> [0/5] 清理残留 bind mount"
for p in dev proc sys; do
    if mountpoint -q "${ROOTFS}/${p}" 2>/dev/null; then
        umount -l "${ROOTFS}/${p}" 2>/dev/null || true
    fi
done

echo "==> [1/5] chroot 安装 Wine64 + 驱动 + 中英文字体"
mount --bind /proc "${ROOTFS}/proc"
mount --bind /sys  "${ROOTFS}/sys" 2>/dev/null || true
mount --bind /dev  "${ROOTFS}/dev"

chroot "${ROOTFS}" /bin/bash <<'CHROOT_SCRIPT'
set -e
export DEBIAN_FRONTEND=noninteractive
apt-get update

echo "  [1a] Wine64 + OpenAL + 驱动 + 声卡 + USB + X 工具..."
# 只装 64 位 Wine（wine64）。wine32/i386 拖 300M+ 32 位依赖，对 2G live 不划算。
# Debian 12 里部分包名有调整，逐一用 || true 兜底，不因单个缺包失败。
for pkg in wine64 winetricks libopenal1 xserver-xorg-video-vmware \
           libgl1-mesa-dri pulseaudio libasound2 libasound2-plugins \
           isc-dhcp-client usbutils x11-xserver-utils x11-utils xdg-utils; do
    apt-get install -y --no-install-recommends "$pkg" 2>/dev/null && echo "    OK   $pkg" || echo "    SKIP $pkg (not found)"
done

echo "  [1b] 中英文字体..."
for pkg in ttf-mscorefonts-installer fonts-noto-cjk fonts-liberation fonts-dejavu-core; do
    apt-get install -y --no-install-recommends "$pkg" 2>/dev/null && echo "    OK   $pkg" || echo "    SKIP $pkg (not found)"
done

echo "  [1c] Wine 首次初始化（生成 wineprefix）..."
export WINEPREFIX=/root/.wine
export WINEDEBUG=-all
wine64 wineboot --init 2>/dev/null || echo "    wine64 prefix 跳过（二进制可能未装）"
echo "    Wine prefix 初始化完成"
CHROOT_SCRIPT

echo "==> [2/5] Wine 环境变量写入 /etc/profile.d"
cat > "${ROOTFS}/etc/profile.d/wine.sh" <<'EOF'
export WINEPREFIX=/root/.wine
export WINEDEBUG=-all
export WINESYNC=1
EOF
echo "    + /etc/profile.d/wine.sh"

echo "==> [3/5] 桌面追加图标（Wine 终端 + fhos 鸿蒙查看）"
ICONS="${ROOTFS}/root/.config/xfce4/xfdesktop/icons"
mkdir -p "${ICONS}"
cat > "${ICONS}/wine.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Wine 终端
Name[en]=Wine Terminal
Comment=在 Xfce 终端中运行 wine64
Exec=xfce4-terminal -e "wine64 cmd"
Icon=application-x-executable
xfdesktop-icon-name=wine
EOF
cat > "${ICONS}/harmony.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=fhos 鸿蒙查看
Name[en]=fhos Harmony
Comment=fhos-harmony HAP 解析器
Exec=xfce4-terminal -e "fhos-harmony; echo; read -p '按回车关闭'"
Icon=utilities-system-monitor
xfdesktop-icon-name=harmony
EOF
echo "    追加图标：Wine 终端 + fhos 鸿蒙查看"

echo "==> [4/5] 卸载 bind mount（防止宿主 /dev /proc /sys 被打进 squashfs）"
umount -l "${ROOTFS}/dev"  2>/dev/null || true
umount -l "${ROOTFS}/sys"   2>/dev/null || true
umount -l "${ROOTFS}/proc"  2>/dev/null || true

echo "==> [5/5] 核验"
chroot "${ROOTFS}" /bin/bash -c '
echo "--- Wine ---"
command -v wine64 && wine64 --version 2>/dev/null || echo "(wine64 未安装)"
echo "--- 驱动/服务 ---"
for b in /usr/bin/lsusb /sbin/dhclient /usr/bin/pulseaudio; do
    [ -x "$b" ] && echo "    OK  $b" || echo "    SKIP $b"
done
echo "--- 字体 ---"
fc-list 2>/dev/null | grep -ci "wqy\|noto.*cjk\|liberation\|dejavu\|arial\|times\|verdana\|tahoma" || echo "(fc-list 结果)"
echo "--- 桌面图标 ---"
ls /root/.config/xfce4/xfdesktop/icons/ 2>/dev/null
'

echo "==> 追加安装完成，可执行 build-iso.sh 重打 ISO"
