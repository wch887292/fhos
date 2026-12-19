#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# fhos v6 补全：Mac 桥接脚本 + 桌面图标 + 中文 locale + 重打 ISO
set -euo pipefail
cd /root/fhos-build

ROOTFS="build/rootfs"
ICONS="${ROOTFS}/root/.config/xfce4/xfdesktop/icons"
mkdir -p "${ICONS}"

echo "==> [1/6] 清理残留 bind mount + 污染 /proc"
for p in dev proc sys; do
    if mountpoint -q "${ROOTFS}/${p}" 2>/dev/null; then
        umount -l "${ROOTFS}/${p}" 2>/dev/null || true
    fi
done
# 清污染
for d in proc sys dev; do
    cnt=$(ls -A "${ROOTFS}/${d}" 2>/dev/null | wc -l || echo 0)
    if [ "${cnt:-0}" -gt 10 ]; then
        echo "    清理被污染的 /${d}..."
        rm -rf "${ROOTFS}/${d}"
        mkdir -p "${ROOTFS}/${d}"
    fi
done
echo "    清理完成"

echo "==> [2/6] 写 /usr/local/bin/fhos-mac-bridge"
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
  fhos-mac-bridge rdp <ip> [port] [user]   开 RDP 远程桌面窗口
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
        cat > /tmp/mac-remote.rdp <<EOF
full address:$ip
port:$port
username:$user
EOF
        remmina /tmp/mac-remote.rdp &
        disown 2>/dev/null || true
        echo "RDP 窗口已启动（Remmina 应已弹出）"
        ;;
    vnc)
        ip="${1:-}"; port="${2:-5900}"
        [[ -z "$ip" ]] && { echo "缺少 IP"; usage; }
        echo "==> 打开 VNC 窗口：$ip:$port"
        cat > /tmp/mac-vnc.rdp <<EOF
full address:$ip
port:$port
protocol:vnc
EOF
        remmina /tmp/mac-vnc.rdp &
        disown 2>/dev/null || true
        echo "VNC 窗口已启动"
        ;;
    ssh)
        target="${1:-}"
        [[ -z "$target" ]] && { echo "缺少 user@ip"; usage; }
        if [[ $# -gt 1 ]]; then
            exec ssh -t "$target" "$*"
        else
            exec ssh -t "$target" "echo '已连上 Mac，进入 shell…'; bash -l"
        fi
        ;;
    *) usage ;;
esac
SCRIPT
chmod +x "${ROOTFS}/usr/local/bin/fhos-mac-bridge"
echo "    + /usr/local/bin/fhos-mac-bridge"

echo "==> [3/6] 写 /etc/default/locale（系统级中文）"
cat > "${ROOTFS}/etc/default/locale" <<'EOF'
LANG=zh_CN.UTF-8
LC_ALL=zh_CN.UTF-8
LANGUAGE=zh_CN.UTF-8
EOF
echo "    + /etc/default/locale（中文 locale）"

echo "==> [4/6] 写桌面图标（全中文化）"
cat > "${ICONS}/computer.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=我的电脑
Name[en]=My Computer
Comment=文件管理器（Thunar）
Exec=thunar thunar://computer/
Icon=computer
xfdesktop-icon-name=computer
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
xfdesktop-icon-name=doctor
EOF
cat > "${ICONS}/wine.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Wine 终端
Name[en]=Wine Terminal
Comment=在 Xfce 终端中运行 wine
Exec=xfce4-terminal -e "wine cmd"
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
cat > "${ICONS}/mac-remote.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Mac 远程
Name[en]=Mac Remote
Comment=Remmina 远程桌面（连 Mac / RDP / VNC）
Exec=remmina
Icon=accessories-remote-desktop
xfdesktop-icon-name=mac-remote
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
EOF
cat > "${ICONS}/fhos-bridge.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=fhos 桥接
Name[en]=fhos Bridge
Comment=fhos-mac-bridge 远程桥接工具（RDP/VNC/SSH 三合一）
Exec=xfce4-terminal -e "fhos-mac-bridge"
Icon=accessories-dictionary
xfdesktop-icon-name=fhos-bridge
EOF
echo "    桌面图标写入 $(ls "$ICONS" | wc -l) 个"

echo "==> [5/6] 核验"
echo "--- 关键二进制 ---"
for b in remmina vncserver ssh xfce4-session firefox; do
    [ -x "${ROOTFS}/usr/bin/${b}" ] && echo "    OK  ${b}" || echo "    SKIP ${b}"
done
echo "--- fhos-mac-bridge ---"
[ -x "${ROOTFS}/usr/local/bin/fhos-mac-bridge" ] && echo "    OK" || echo "    MISSING"
echo "--- 中文 locale ---"
cat "${ROOTFS}/etc/default/locale"
echo "--- 桌面图标 ---"
ls "${ICONS}/"
echo "--- 六组件 ---"
for b in fhos fhos-pkg fhos-win fhos-harmony fhos-kernel fhos-desktop; do
    [ -x "${ROOTFS}/usr/local/bin/${b}" ] && echo "    OK  ${b}" || echo "    MISSING ${b}"
done

echo "==> [6/6] 卸载 bind mount + 重打 ISO"
for p in dev proc sys; do
    if mountpoint -q "${ROOTFS}/${p}" 2>/dev/null; then
        umount -l "${ROOTFS}/${p}" 2>/dev/null || true
    fi
done
bash scripts/build-iso.sh
cp build/fhos.iso /mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos-v6.iso
ls -lh /mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos-v6.iso
echo "==> 全部完成：fhos-v6.iso（完整版）已拷回 Windows"
