#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# fhos 中文输入法终极方案：ibus + ibus-libpinyin（拼音），桌面全中文
# 在 WSL Ubuntu-22.04 下以 root 运行
set -euo pipefail
cd /root/fhos-build

ROOTFS="build/rootfs"

echo "==> [0/5] 清理残留 bind mount + 污染"
for p in dev proc sys; do
    if mountpoint -q "${ROOTFS}/${p}" 2>/dev/null; then
        umount -l "${ROOTFS}/${p}" 2>/dev/null || true
    fi
done
# 清被污染的 /proc /dev /sys
for d in proc sys dev; do
    cnt=$(ls -A "${ROOTFS}/${d}" 2>/dev/null | wc -l)
    if [ "${cnt:-0}" -gt 5 ]; then
        echo "    清理被污染的 /${d}..."
        rm -rf "${ROOTFS}/${d}"
        mkdir -p "${ROOTFS}/${d}"
    fi
done
echo "    清理完成"

echo "==> [1/5] chroot 安装 ibus 中文输入法 + Xfce 全组件"
mount --bind /proc "${ROOTFS}/proc"
mount --bind /dev  "${ROOTFS}/dev"
mount --bind /sys  "${ROOTFS}/sys" 2>/dev/null || true

chroot "${ROOTFS}" /bin/bash <<'CHROOT'
set -e
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq

echo "  卸载旧的 fcitx5（避免冲突）..."
dpkg -r fcitx5 fcitx5-chinese-addons fcitx5-frontend-gtk3 fcitx5-frontend-qt5 fcitx5-config-qt 2>/dev/null || true
echo "  fcitx5 已清理"

echo "  安装 ibus + 拼音..."
for pkg in ibus ibus-libpinyin libgtk2.0-0 ibus-libpinyin; do
    apt-get install -y --no-install-recommends "$pkg" 2>/dev/null \
        && echo "    OK   $pkg" || echo "    SKIP $pkg"
done

echo "  安装 Xfce 完整组件（面板/菜单/文件管理器/终端/窗口管理器/桌面图标）..."
for pkg in xfce4 xfce4-panel xfce4-session xfce4-settings xfce4-whiskermenu \
           xfce4-notify xfce4-power-manager xfce4-terminal \
           thunar thunar-vcs-plugin thunar-archive-plugin \
           xfdesktop xfwm4 xfce4-appfinder xfce4-screensaver \
           mousepad gcalctool xfce4-appfinder xfce4-clipman \
           xfce4-cpu-plugin xfce4-diskplugin-plugin xfce4-netdata-plugin \
           xfce4-places-panel xfce4-pulseaudio-plugin xfce4-taskmanager-plugin \
           xsettingsd xinit lightdm; do
    apt-get install -y --no-install-recommends "$pkg" 2>/dev/null \
        && echo "    OK   $pkg" || echo "    SKIP $pkg"
done

echo "  安装 X11 核心（Xorg + 输入驱动）..."
for pkg in xserver-xorg-core xserver-xorg-input-libinput xserver-xorg-video-vmware \
           xserver-xorg-video-vesa xserver-xorg-video-fbdev xkb-data \
           x11-xserver-utils x11-utils x11-xkb-data dbus dbus-x11; do
    apt-get install -y --no-install-recommends "$pkg" 2>/dev/null \
        || echo "    SKIP $pkg"
done

echo "  ibus 配置（桌面环境 X 默认环境变量）"
# X11 session 里 ibus 自动启动
cat > /etc/profile.d/ibus.sh <<'IBUS'
export GTK_IM_MODULE=ibus
export QT_IM_MODULE=ibus
export XMODIFIERS=@im=ibus
IBUS
echo "    /etc/profile.d/ibus.sh 写入"

# ibus 配置（root 用户）
mkdir -p /root/.config/ibus
cat > /root/.config/ibus/bus-5.cache <<'EOF'
[Bus]
type=local
autostart=false
EOF
echo "    ibus 基础配置写入"
CHROOT

echo "==> [2/5] 桌面图标全中文化"
ICONS="${ROOTFS}/root/.config/xfce4/xfdesktop/icons"
mkdir -p "${ICONS}"

cat > "${ICONS}/computer.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=我的电脑
Name[en]=My Computer
Comment=Thunar 文件管理器
Exec=thunar thunar://computer/
Icon=computer
xfdesktop-icon-name=computer
Categories=System;
EOF

cat > "${ICONS}/browser.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=fhos 浏览器
Name[en]=fhos Browser
Comment=Firefox ESR
Exec=firefox
Icon=web-browser
xfdesktop-icon-name=browser
Categories=Network;
EOF

cat > "${ICONS}/terminal.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=终端
Name[en]=Terminal
Comment=Xfce 终端
Exec=xfce4-terminal
Icon=utilities-terminal
xfdesktop-icon-name=terminal
Categories=Utility;
EOF

cat > "${ICONS}/doctor.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=fhos 体检
Name[en]=fhos Doctor
Comment=fhos doctor 五维自检
Exec=xfce4-terminal -e "fhos doctor; echo; read -p '按回车关闭'"
Icon=utilities-system-monitor
xfdesktop-icon-name=doctor
Categories=Utility;
EOF

cat > "${ICONS}/wine.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Wine 终端
Name[en]=Wine Terminal
Comment=在终端中运行 Wine
Exec=xfce4-terminal -e "wine cmd"
Icon=application-x-executable
xfdesktop-icon-name=wine
Categories=Utility;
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
Categories=Utility;
EOF

cat > "${ICONS}/mac-remote.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Mac 远程
Name[en]=Mac Remote
Comment=Remmina 远程桌面（RDP / VNC）
Exec=remmina
Icon=accessories-remote-desktop
xfdesktop-icon-name=mac-remote
Categories=Utility;
EOF

cat > "${ICONS}/fhos-bridge.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=fhos 桥接
Name[en]=fhos Bridge
Comment=fhos-mac-bridge 远程桥接（RDP/VNC/SSH）
Exec=xfce4-terminal -e "fhos-mac-bridge"
Icon=accessories-dictionary
xfdesktop-icon-name=fhos-bridge
Categories=Utility;
EOF
echo "    桌面图标 8 个已中文化"

echo "==> [3/5] 系统中文 locale + ibus 开机自启"
# 中文 locale
cat > "${ROOTFS}/etc/default/locale" <<'EOF'
LANG=zh_CN.UTF-8
LC_ALL=zh_CN.UTF-8
LANGUAGE=zh_CN.UTF-8
EOF
# 生成 locale（如果 locales 包已装）
if [ -d "${ROOTFS}/usr/bin/locale-gen" ] || command -v locale-gen &>/dev/null; then
    echo "zh_CN.UTF-8 UTF-8" >> "${ROOTFS}/etc/locale.gen" 2>/dev/null || true
fi
echo "    /etc/default/locale → zh_CN.UTF-8"

# ibus 开机自启（systemd service）
cat > "${ROOTFS}/etc/systemd/system/fhos-ibus.service" <<'EOF'
[Unit]
Description=IBus Intelligent Input Bus（中文输入法）
After=dbus.service
Requires=dbus.service

[Service]
Type=simple
User=root
Environment=HOME=/root
Environment=DISPLAY=:0
ExecStartPre=/bin/sh -c 'ibus write-cache 2>/dev/null || true'
ExecStart=/usr/bin/ibus-daemon -dxrd
Restart=on-failure

[Install]
WantedBy=multi-user.target
EOF
ln -sf /etc/systemd/system/fhos-ibus.service \
    "${ROOTFS}/etc/systemd/system/multi-user.target.wants/fhos-ibus.service"
echo "    + /etc/systemd/system/fhos-ibus.service"

echo "==> [4/5] 核验"
echo "--- ibus 二进制 ---"
for b in ibus ibus-daemon ibus-setup; do
    [ -x "${ROOTFS}/usr/bin/${b}" ] && echo "    OK  ${b}" || echo "    MISSING ${b}"
done
echo "--- 中文 locale ---"
cat "${ROOTFS}/etc/default/locale"
echo "--- 桌面图标 ---"
ls "${ICONS}/"
echo "--- 六组件 ---"
for b in fhos fhos-pkg fhos-win fhos-harmony fhos-kernel fhos-desktop; do
    [ -x "${ROOTFS}/usr/local/bin/${b}" ] && echo "    OK  ${b}" || echo "    MISSING ${b}"
done
echo "--- ibus 自启服务 ---"
[ -L "${ROOTFS}/etc/systemd/system/multi-user.target.wants/fhos-ibus.service" ] && echo "    OK" || echo "    MISSING"

echo "==> [5/5] 卸载 bind mount + 重打 ISO"
for p in dev proc sys; do
    if mountpoint -q "${ROOTFS}/${p}" 2>/dev/null; then
        umount -l "${ROOTFS}/${p}" 2>/dev/null || true
    fi
done
# 二次确认无残留
for p in dev proc sys; do
    if mountpoint -q "${ROOTFS}/${p}" 2>/dev/null; then
        echo "    警告：${p} 仍挂载，强制卸载..."
        umount -lf "${ROOTFS}/${p}" 2>/dev/null || true
    fi
done
echo "    bind mount 全部卸载"

bash scripts/build-iso.sh
cp build/fhos.iso /mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos-v7.iso
ls -lh /mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos-v7.iso
echo "==> 全部完成：fhos-v7.iso（中文输入法 ibus + 全中文桌面）已拷回 Windows"
