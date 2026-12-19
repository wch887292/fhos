#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# 带 dbus session 的 Xvfb 复现：用 v8 真实 xfconf 跑 panel/desktop 抓崩溃
set -uo pipefail
cd /root/fhos-build
R="build/rootfs"
for p in dev proc sys; do mount --bind /$p "${R}/${p}" 2>/dev/null || true; done

chroot "${R}" /bin/bash -c '
export HOME=/root
export LANG=zh_CN.UTF-8 LANGUAGE=zh_CN:zh LC_ALL=zh_CN.UTF-8
export XDG_CURRENT_DESKTOP=XFCE
export XDG_CONFIG_HOME=/root/.config

echo "=== 起 dbus session ==="
eval "$(dbus-launch --sh-syntax 2>/dev/null)"
echo "DBUS=$DBUS_SESSION_BUS_ADDRESS"

echo "=== 起 Xvfb :99 ==="
Xvfb :99 -screen 0 1280x720x24 >/root/xvfb.log 2>&1 &
XPID=$!
sleep 2
export DISPLAY=:99
export SESSION_MANAGER="local/host:@/tmp/.ICE-unix/9999"

echo ""
echo "=== xfce4-panel 实际运行（8秒，抓全部日志）==="
timeout 8 xfce4-panel 2>&1 | head -60
echo "panel 退出码=${PIPESTATUS[0]}"

echo ""
echo "=== xfdesktop 实际运行（8秒）==="
timeout 8 xfdesktop 2>&1 | head -40
echo "desktop 退出码=${PIPESTATUS[0]}"

echo ""
echo "=== 进程存活检查 ==="
pgrep -a xfce4-panel || echo "panel 未存活"
pgrep -a xfdesktop || echo "desktop 未存活"

kill $XPID 2>/dev/null
' 2>/dev/null

for p in dev proc sys; do mountpoint -q "${R}/${p}" 2>/dev/null && umount -l "${R}/${p}" 2>/dev/null || true; done
echo "=== 完成 ==="
