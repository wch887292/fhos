#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# fhos 桌面版升级：在现有 rootfs 上增量安装 Xfce + Firefox + fcitx5(拼音) + 中文字体，
# 写 systemd 自启服务与桌面图标，重打 ISO（不重跑 debootstrap，不重编六组件）。
# 在 WSL Ubuntu-22.04 下以 root 运行：wsl -d Ubuntu-22.04 -u root -- bash <本脚本>
set -euo pipefail
cd /root/fhos-build

ROOTFS="build/rootfs"
SRC_SCRIPTS="/mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos/scripts"

echo "==> [0/7] 同步工作区最新脚本到构建树"
cp "${SRC_SCRIPTS}/build-iso.sh" "${SRC_SCRIPTS}/rebuild-iso-wsl.sh" scripts/ 2>/dev/null || true
# 清理上次失败可能残留的 bind mount（避免叠加挂载）
for p in dev proc sys; do
    if mountpoint -q "${ROOTFS}/${p}" 2>/dev/null; then
        umount -l "${ROOTFS}/${p}" 2>/dev/null || true
    fi
done

echo "==> [1/7] rootfs apt 源切阿里云"
cat > "${ROOTFS}/etc/apt/sources.list" <<'EOF'
deb http://mirrors.aliyun.com/debian/ bookworm main contrib non-free non-free-firmware
deb http://mirrors.aliyun.com/debian-security/ bookworm-security main contrib non-free non-free-firmware
EOF

echo "==> [2/7] chroot 安装桌面层（Xfce + Firefox + fcitx5 + 中文字体）"
mount --bind /proc "${ROOTFS}/proc"
mount --bind /sys  "${ROOTFS}/sys" 2>/dev/null || true
mount --bind /dev  "${ROOTFS}/dev"
chroot "${ROOTFS}" bash -c '
set -e
export DEBIAN_FRONTEND=noninteractive
apt-get update
apt-get install -y --no-install-recommends \
    ca-certificates \
    dbus dbus-x11 \
    xserver-xorg-core xserver-xorg-input-libinput \
    xserver-xorg-video-vesa xserver-xorg-video-fbdev \
    xfce4 xfce4-terminal xsettingsd \
    thunar \
    firefox-esr \
    fcitx5 fcitx5-chinese-addons fcitx5-frontend-gtk3 fcitx5-frontend-qt5 fcitx5-config-qt \
    fonts-wqy-microhei
echo "    桌面层安装完成"
'

echo "==> [3/7] fcitx5 默认环境变量与拼音配置"
cat > "${ROOTFS}/etc/profile.d/fcitx5.sh" <<'EOF'
export GTK_IM_MODULE=fcitx5
export QT_IM_MODULE=fcitx5
export XMODIFIERS=@im=fcitx5
EOF
mkdir -p "${ROOTFS}/root/.config/fcitx5"
cat > "${ROOTFS}/root/.config/fcitx5/auto.conf" <<'EOF'
[Behavior]
active_im_module_list=pinyin
[General]
show_tray_icon=1
EOF

echo "==> [4/7] 桌面图标（我的电脑/浏览器/终端/fhos体检）"
ICONS="${ROOTFS}/root/.config/xfce4/xfdesktop/icons"
mkdir -p "${ICONS}"
cat > "${ICONS}/computer.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=我的电脑
Name[en]=My Computer
Comment=文件管理器
Exec=thunar thunar://computer/
Icon=computer
xfdesktop-icon-name=computer
EOF
cat > "${ICONS}/browser.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=fhos 浏览器
Name[en]=fhos Browser
Comment=Firefox
Exec=firefox
Icon=web-browser
xfdesktop-icon-name=browser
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
EOF
cat > "${ICONS}/doctor.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=fhos 体检
Name[en]=fhos Doctor
Comment=fhos doctor 五维自检
Exec=xfce4-terminal -e "fhos doctor; echo; read -p '按回车关闭'"
Icon=utilities-system-monitor
xfdesktop-icon-name=fhos-doctor
EOF
echo "    桌面图标写入 ${ICONS}"

echo "==> [5/7] systemd 桌面自启服务（dbus 后、不依赖网络，live 不卡启动）"
mkdir -p "${ROOTFS}/etc/systemd/system" "${ROOTFS}/etc/systemd/system/multi-user.target.wants"
cat > "${ROOTFS}/etc/systemd/system/fhos-desktop.service" <<'EOF'
[Unit]
Description=fhos desktop (Xfce4 + Firefox + fcitx5)
After=dbus.service

[Service]
Type=simple
User=root
Environment=HOME=/root
Environment=DISPLAY=:0
Environment=GTK_IM_MODULE=fcitx5
Environment=QT_IM_MODULE=fcitx5
Environment=XMODIFIERS=@im=fcitx5
ExecStart=/bin/sh -c 'fcitx5 -d 2>/dev/null || true; sleep 1; /usr/bin/Xorg :0 vt7 -background none -nolisten tcp -noreset & sleep 3; exec /usr/bin/xfce4-session'
Restart=no

[Install]
WantedBy=multi-user.target
EOF
ln -sf /etc/systemd/system/fhos-desktop.service \
    "${ROOTFS}/etc/systemd/system/multi-user.target.wants/fhos-desktop.service"
echo "    + /etc/systemd/system/fhos-desktop.service"

echo "==> [6/7] 安装结果核验"
chroot "${ROOTFS}" bash -c '
echo "--- 关键二进制 ---"
for b in /usr/bin/xfce4-session /usr/bin/Xorg /usr/bin/thunar /usr/bin/firefox /usr/bin/fcitx5 /usr/bin/xfce4-terminal; do
    [ -x "$b" ] && echo "    OK  $b" || echo "    MISSING $b"
done
echo "--- 图标 ---"
ls /root/.config/xfce4/xfdesktop/icons/
echo "--- 字体 ---"
fc-list | grep -i wqy | head -3 || echo "(fc-list 不在 chroot 内正常)"
'

echo "==> [6.5/7] 卸载 bind mount（防止宿主 /dev /proc /sys 被打进 squashfs）"
umount -l "${ROOTFS}/dev"  2>/dev/null || true
umount -l "${ROOTFS}/sys"   2>/dev/null || true
umount -l "${ROOTFS}/proc"  2>/dev/null || true

echo "==> [7/7] 重打 ISO（build-iso.sh）"
bash scripts/build-iso.sh
cp build/fhos.iso /mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos-v3.iso
ls -lh /mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos-v3.iso
echo "==> 全部完成：fhos-v3.iso（桌面版）已拷回 Windows"
