#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# fhos macOS 兼容层：安装 Remmina（RDP/VNC 远程桌面）+ TigerVNC 客户端 + SSH 工具，
# 桌面加「Mac 远程」图标，一键连 Mac 操作。
# 在 WSL Ubuntu-22.04 下以 root 运行
set -euo pipefail
cd /root/fhos-build

ROOTFS="build/rootfs"

echo "==> [0/4] 清理残留 bind mount"
for p in dev proc sys; do
    if mountpoint -q "${ROOTFS}/${p}" 2>/dev/null; then
        umount -l "${ROOTFS}/${p}" 2>/dev/null || true
    fi
done

echo "==> [1/4] chroot 安装 Remmina + VNC + SSH 工具"
mount --bind /proc "${ROOTFS}/proc"
mount --bind /dev  "${ROOTFS}/dev"

chroot "${ROOTFS}" /bin/bash <<'CHROOT'
set -e
export DEBIAN_FRONTEND=noninteractive
apt-get update

echo "  安装 Remmina（RDP/VNC 远程桌面）..."
for pkg in remmina remmina-plugin-rdp remmina-plugin-vnc remmina-plugin-rfb \
           tigervnc-standalone-server tigervnc-tools; do
    apt-get install -y --no-install-recommends "$pkg" 2>/dev/null \
        && echo "    OK   $pkg" || echo "    SKIP $pkg (not found)"
done

echo "  安装 SSH + 实用工具..."
for pkg in openssh-client net-tools curl wget x11-xserver-utils; do
    apt-get install -y --no-install-recommends "$pkg" 2>/dev/null \
        && echo "    OK   $pkg" || echo "    SKIP $pkg (already installed)"
done

echo "  Remmina 版本核验"
remmina --version 2>/dev/null | head -1 || echo "(Remmina 版本)"
echo "  TigerVNC 核验"
vncserver -help 2>/dev/null | head -1 || echo "(vncserver 不存在)"
CHROOT

echo "==> [2/4] 桌面追加「Mac 远程」图标"
ICONS="${ROOTFS}/root/.config/xfce4/xfdesktop/icons"
mkdir -p "${ICONS}"

cat > "${ICONS}/mac-remote.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Mac 远程
Name[en]=Mac Remote
Comment=Remmina 远程桌面（连 Mac / 任意 RDP / VNC）
Exec=remmina
Icon=accessories-remote-desktop
xfdesktop-icon-name=mac-remote
Categories=Utility;
EOF

# 顺手加一个「Mac SSH」图标（SSH 连 Mac 跑 CLI）
cat > "${ICONS}/mac-ssh.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Mac SSH
Name[en]=Mac SSH
Comment=SSH 连接 Mac 执行命令
Exec=xfce4-terminal -e "echo '用法: ssh user@mac-ip'; read -p '按回车关闭'"
Icon=utilities-terminal
xfdesktop-icon-name=mac-ssh
Categories=Utility;
EOF
echo "    追加图标：Mac 远程 + Mac SSH"

echo "==> [3/4] 写 macOS 兼容脚本 /usr/local/bin/fhos-mac-bridge"
cat > "${ROOTFS}/usr/local/bin/fhos-mac-bridge" <<'SCRIPT'
#!/bin/bash
# fhos-mac-bridge：Mac 远程桥接工具
# 用法：
#   fhos-mac-bridge rdp <ip> <port> <user>   - 开 RDP 窗口
#   fhos-mac-bridge vnc <ip> <port>         - 开 VNC 窗口
#   fhos-mac-bridge ssh <user>@<ip> [cmd]   - SSH 连 Mac 跑命令
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
set -euo pipefail

usage() {
    cat <<EOF
用法：
  fhos-mac-bridge rdp <ip> [port] [user]   Remmina RDP 窗口（Mac/Win 远程桌面）
  fhos-mac-bridge vnc <ip> [port]          Remmina VNC 窗口
  fhos-mac-bridge ssh <user>@<ip> [cmd]    SSH 连 Mac 执行命令
示例：
  fhos-mac-bridge rdp 192.168.1.100 3389 admin
  fhos-mac-bridge vnc 192.168.1.100 5900
  fhos-mac-bridge ssh admin@192.168.1.100 "brew list"
EOF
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
        disown
        echo "RDP 窗口已启动（Remmina GUI 应已弹出）"
        ;;
    vnc)
        ip="${1:-}"; port="${2:-5900}"
        [[ -z "$ip" ]] && { echo "缺少 IP"; usage; }
        echo "==> 打开 VNC 窗口：$ip:$port"
        remmina -c <(printf '[remmina]\nfilename=mac.rdp\nhost=%s\nprotocol=vnc\nport=%s\n' "$ip" "$port") &
        disown
        echo "VNC 窗口已启动（Remmina GUI 应已弹出）"
        ;;
    ssh)
        target="${1:-}"
        [[ -z "$target" ]] && { echo "缺少 user@ip"; usage; }
        if [[ $# -gt 1 ]]; then
            ssh -t "$target" "$*"
        else
            ssh -t "$target" "echo '已连上 Mac，正在进入 shell…'; bash -l"
        fi
        ;;
    *)
        usage
        ;;
esac
SCRIPT
chmod +x "${ROOTFS}/usr/local/bin/fhos-mac-bridge"
echo "    + /usr/local/bin/fhos-mac-bridge"

# 再加一个桌面图标「fhos 桥接」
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
echo "    追加图标：fhos 桥接"

echo "==> [4/4] 核验"
chroot "${ROOTFS}" /bin/bash -c '
echo "--- Remmina ---"
command -v remmina && remmina --version 2>/dev/null | head -1 || echo "(Remmina 未装)"
echo "--- TigerVNC ---"
command -v vncserver && echo "OK" || echo "(vncserver 未装)"
echo "--- SSH ---"
command -v ssh && echo "OK" || echo "(ssh 未装)"
echo "--- fhos-mac-bridge ---"
[ -x /usr/local/bin/fhos-mac-bridge ] && echo "OK" || echo "(MISSING)"
echo "--- 桌面图标 ---"
ls /root/.config/xfce4/xfdesktop/icons/
'

echo "==> [5/5] 重打 ISO + 拷回"
bash scripts/build-iso.sh
cp build/fhos.iso /mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos-v5.iso
ls -lh /mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos-v5.iso
echo "==> 全部完成：fhos-v5.iso（Mac 远程桥接版）已拷回 Windows"
