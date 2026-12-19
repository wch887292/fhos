#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# fhos v8 诊断版：service 全日志落盘 + 兜底强拉 panel/desktop，开机后能从日志定位面板为何没起
set -euo pipefail
cd /root/fhos-build
R="build/rootfs"
OUT="/mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos-v8-diag.iso"

echo "==> [1/4] 清理 bind mount"
for p in dev proc sys; do mountpoint -q "${R}/${p}" 2>/dev/null && umount -l "${R}/${p}" 2>/dev/null || true; done

echo "==> [2/4] 写诊断版 service（日志落盘 + 兜底拉起 panel/desktop）"
cat > "${R}/etc/systemd/system/fhos-desktop.service" <<'EOF'
[Unit]
Description=fhos desktop diagnostic (Xfce4 + ibus)
After=dbus.service

[Service]
Type=simple
User=root
Environment=HOME=/root
Environment=DISPLAY=:0
Environment=LANG=zh_CN.UTF-8
Environment=LANGUAGE=zh_CN:zh
Environment=LC_ALL=zh_CN.UTF-8
Environment=GTK_IM_MODULE=ibus
Environment=QT_IM_MODULE=ibus
Environment=XMODIFIERS=@im=ibus
ExecStart=/bin/bash -c '
exec >>/root/fhos-boot.log 2>&1
echo "=== boot $(date) ==="
echo "[1] start dbus"
mkdir -p /run/dbus
dbus-daemon --system --fork 2>&1 || true
eval $(dbus-launch --sh-syntax 2>/dev/null) 2>/dev/null || true
echo "DBUS_SESSION_BUS_ADDRESS=$DBUS_SESSION_BUS_ADDRESS"
echo "[2] ibus"
ibus-daemon -drx 2>&1 || true
sleep 1
echo "[3] Xorg"
/usr/bin/Xorg :0 vt7 -background none -nolisten tcp -noreset 2>&1 &
sleep 4
echo "[4] xfce4-session"
export DISPLAY=:0
xfce4-session 2>&1 &
sleep 8
echo "[5] 兜底强拉 panel/desktop"
pgrep -x xfce4-panel >/dev/null || { echo "panel 未运行，手动拉起"; xfce4-panel 2>&1 & }
pgrep -x xfdesktop >/dev/null || { echo "xfdesktop 未运行，手动拉起"; xfdesktop 2>&1 & }
sleep 2
echo "[6] 进程清单"
ps aux | grep -E "xfce4-panel|xfdesktop|xfwm4|xfce4-session|Xorg|ibus" | grep -v grep
echo "=== boot done ==="
'
Restart=no

[Install]
WantedBy=multi-user.target
EOF
echo "  + 诊断 service 写入"

echo "==> [3/4] 卸载 bind mount + 重打 ISO"
for p in dev proc sys; do mountpoint -q "${R}/${p}" 2>/dev/null && umount -l "${R}/${p}" 2>/dev/null || true; done
for p in dev proc sys; do mountpoint -q "${R}/${p}" 2>/dev/null && umount -lf "${R}/${p}" 2>/dev/null || true; done
bash scripts/build-iso.sh

echo "==> [4/4] 拷回 Windows"
cp build/fhos.iso "${OUT}"
ls -lh "${OUT}"
echo "==> 完成：fhos-v8-diag.iso"
