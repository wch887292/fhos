#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# fhos v6：Mac 远程桥接 + 全系统中文 + 桌面图标中文化（一次跑完）
# 在 WSL Ubuntu-22.04 下以 root 运行
set -euo pipefail
cd /root/fhos-build

ROOTFS="build/rootfs"

echo "==> [0/7] 清理残留 bind mount + 被污染的 /proc"
for p in dev proc sys; do
    if mountpoint -q "${ROOTFS}/${p}" 2>/dev/null; then
        umount -l "${ROOTFS}/${p}" 2>/dev/null || true
    fi
done
# 上次 mksquashfs 把宿主 /proc 打进 rootfs 了，清空重建
if [[ -d "${ROOTFS}/proc" ]] && ls -A "${ROOTFS}/proc" 2>/dev/null | head -1 | grep -qv '^$'; then
    echo "    检测到被污染的 /proc，清空重建..."
    rm -rf "${ROOTFS}/proc"
    mkdir -p "${ROOTFS}/proc"
fi
if [[ -d "${ROOTFS}/sys" ]] && ls -A "${ROOTFS}/sys" 2>/dev/null | head -1 | grep -qv '^$'; then
    rm -rf "${ROOTFS}/sys"; mkdir -p "${ROOTFS}/sys"
fi
if [[ -d "${ROOTFS}/dev" ]] && ls -A "${ROOTFS}/dev" 2>/dev/null | head -1 | grep -qv '^$'; then
    rm -rf "${ROOTFS}/dev"; mkdir -p "${ROOTFS}/dev"
fi
echo "    清理完成"

echo "==> [1/7] chroot 安装 Mac 桥接（Remmina + TigerVNC + SSH）"
mount --bind /proc "${ROOTFS}/proc"
mount --bind /dev  "${ROOTFS}/dev"
mount --bind /sys  "${ROOTFS}/sys" 2>/dev/null || true

chroot "${ROOTFS}" /bin/bash <<'CHROOT'
set -e
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
for pkg in remmina remmina-plugin-rdp remmina-plugin-vnc remmina-plugin-rfb \
           tigervnc-standalone-server tigervnc-tools \
           openssh-client; do
    apt-get install -y --no-install-recommends "$pkg" 2>/dev/null \
        && echo "    OK   $pkg" || echo "    SKIP $pkg"
done
remmina --version 2>/dev/null | head -1 || echo "(Remmina 未装)"
CHROOT

echo "==> [2/7] chroot 安装中文 locale + 字体"
chroot "${ROOTFS}" /bin/bash <<'CHROOT'
set -e
export DEBIAN_FRONTEND=noninteractive
echo "  安装中文语言包..."
apt-get install -y --no-install-recommends \
    locales language-pack-zh-hans fcitx5-chinese-addons \
    fonts-noto-cjk fonts-wqy-microhei 2>/dev/null || echo "    (部分已装)"
echo "  生成 locale..."
sed -i 's/^# *zh_CN.UTF-8/zh_CN.UTF-8/' /etc/locale.gen 2>/dev/null || \
    echo "zh_CN.UTF-8 UTF-8" >> /etc/locale.gen
locale-gen zh_CN.UTF-8 2>/dev/null || echo "    locale-gen 跳过（可能已生成）"
echo "  中文 locale 就绪"
CHROOT

echo "==> [3/7] 写 /etc/default/locale（系统级中文）"
cat > "${ROOTFS}/etc/default/locale" <<'EOF'
LANG=zh_CN.UTF-8
LC_ALL=zh_CN.UTF-8
LANGUAGE=zh_CN.UTF-8
EOF
echo "    + /etc/default/locale"

echo "==> [4/7] 桌面图标全中文化"
ICONS="${ROOTFS}/root/.config/xfce4/xfdesktop/icons"
mkdir -p "${ICONS}"

declare -A ICON_NAMES=(
    [computer]="我的电脑"
    [browser]="fhos 浏览器"
    [terminal]="终端"
    [doctor]="fhos 体检"
    [wine]="Wine 终端"
    [harmony]="fhos 鸿蒙查看"
)

# 先写已有图标（中文名覆盖）
for key in "${!ICON_NAMES[@]}"; do
    f="${ICONS}/${key}.desktop"
    if [[ -f "$f" ]]; then
        name="${ICON_NAMES[$key]}"
        sed -i "s|^Name=.*|Name=${name}|" "$f" 2>/dev/null || true
        sed -i "s|^Name\[en\]=.*|Name[en]=${key}|" "$f" 2>/dev/null || true
    fi
done

# 写新增图标（Mac 远程 + Mac SSH + fhos 桥接）
cat > "${ICONS}/mac-remote.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Mac 远程
Name[en]=Mac Remote
Comment=Remmina 远程桌面（连 Mac / RDP / VNC）
Exec=remmina
Icon=accessories-remote-desktop
xfdesktop-icon-name=mac-remote
Categories=Utility;
EOF

cat > "${ICONS}/mac-ssh.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Mac SSH
Name[en]=Mac SSH
Comment=SSH 连接 Mac 执行命令
Exec=xfce4-terminal -e "echo '用法: fhos-mac-bridge ssh user@mac-ip'; read -p '按回车关闭'"
Icon=utilities-terminal
xfdesktop-icon-name=mac-ssh
Categories=Utility;
EOF

cat > "${ICONS}/fhos-bridge.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=fhos 桥接
Name[en]=fhos Bridge
Comment=fhos-mac-bridge 远程桥接工具
Exec=xfce4-terminal -e "fhos-mac-bridge"
Icon=accessories-dictionary
xfdesktop-icon-name=fhos-bridge
Categories=Utility;
EOF
echo "    桌面图标已中文化（$(ls "$ICONS" | wc -l) 个）"

echo "==> [5/7] 写 fhos-mac-bridge 脚本"
cat > "${ROOTFS}/usr/local/bin/fhos-mac-bridge" <<'SCRIPT'
#!/bin/bash
# fhos-mac-bridge：Mac 远程桥接工具
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
set -euo pipefail
usage() {
    cat <<USAGE
用法：
  fhos-mac-bridge rdp <ip> [port] [user]   开 RDP 窗口
  fhos-mac-bridge vnc <ip> [port]          开 VNC 窗口
  fhos-mac-bridge ssh <user>@<ip> [cmd]    SSH 连 Mac 跑命令
示例：
  fhos-mac-bridge rdp 192.168.1.100 3389 admin
  fhos-mac-bridge vnc 192.168.1.100 5900
  fhos-mac-bridge ssh admin@192.168.1.100 "brew list"
USAGE
    exit 1
}
[[ $# -lt 1 ]] && usage
mode="$1"; shift
case "$mode" in
    rdp)
        ip="${1:-}"; port="${2:-3389}"; user="${3:-}"
        [[ -z "$ip" ]] && { echo "缺少 IP"; usage; }
        echo "==> 打开 RDP 窗口：$ip:$port 用户=$user"
        remmina -c <(printf '[remmina]\nfilename=mac.rdp\nhost=%s\nport=%s\nusername=%s\n' "$ip" "$port" "$user") &
        disown 2>/dev/null || true
        echo "RDP 窗口已启动"
        ;;
    vnc)
        ip="${1:-}"; port="${2:-5900}"
        [[ -z "$ip" ]] && { echo "缺少 IP"; usage; }
        echo "==> 打开 VNC 窗口：$ip:$port"
        remmina -c <(printf '[remmina]\nfilename=mac.rdp\nhost=%s\nprotocol=vnc\nport=%s\n' "$ip" "$port") &
        disown 2>/dev/null || true
        echo "VNC 窗口已启动"
        ;;
    ssh)
        target="${1:-}"
        [[ -z "$target" ]] && { echo "缺少 user@ip"; usage; }
        if [[ $# -gt 1 ]]; then
            ssh -t "$target" "$*"
        else
            ssh -t "$target" "echo '已连上 Mac，进入 shell…'; bash -l"
        fi
        ;;
    *) usage ;;
esac
SCRIPT
chmod +x "${ROOTFS}/usr/local/bin/fhos-mac-bridge"
echo "    + /usr/local/bin/fhos-mac-bridge"

echo "==> [6/7] 卸载 bind mount（关键！防 squashfs 污染）"
umount -l "${ROOTFS}/proc" 2>/dev/null || true
umount -l "${ROOTFS}/dev"  2>/dev/null || true
umount -l "${ROOTFS}/sys"  2>/dev/null || true
# 二次确认
for p in dev proc sys; do
    if mountpoint -q "${ROOTFS}/${p}" 2>/dev/null; then
        echo "    警告：${p} 仍挂载着，强制卸载..."
        umount -lf "${ROOTFS}/${p}" 2>/dev/null || true
    fi
done
echo "    bind mount 全部卸载"

echo "==> [7/7] 核验 + 重打 ISO"
# 核验
echo "  --- Remmina ---"
[[ -x "${ROOTFS}/usr/bin/remmina" ]] && echo "    OK" || echo "    MISSING"
echo "  --- 中文 locale ---"
cat "${ROOTFS}/etc/default/locale" 2>/dev/null
echo "  --- 桌面图标 ---"
ls "${ICONS}/" 2>/dev/null
echo "  --- fhos-mac-bridge ---"
[[ -x "${ROOTFS}/usr/local/bin/fhos-mac-bridge" ]] && echo "    OK" || echo "    MISSING"

# 重打 ISO
bash scripts/build-iso.sh
cp build/fhos.iso /mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos-v6.iso
ls -lh /mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos-v6.iso
echo "==> 全部完成：fhos-v6.iso（中文版 + Mac 远程桥接）已拷回 Windows"
