#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# 装 Xvfb，在虚拟 DISPLAY 里实际跑 panel/xfdesktop 抓崩溃日志
set -uo pipefail
cd /root/fhos-build
R="build/rootfs"
for p in dev proc sys; do mount --bind /$p "${R}/${p}" 2>/dev/null || true; done

echo "=== 0. chroot 安装 xvfb ==="
chroot "${R}" /bin/bash -c 'DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends xvfb 2>&1 | tail -4'

echo ""
echo "=== 1. 起 Xvfb :99 并跑 panel（抓 5 秒日志）==="
chroot "${R}" /bin/bash -c '
export LANG=zh_CN.UTF-8 LANGUAGE=zh_CN:zh LC_ALL=zh_CN.UTF-8
export HOME=/root
Xvfb :99 -screen 0 1024x768x24 >/tmp/xvfb.log 2>&1 &
XPID=$!
sleep 2
export DISPLAY=:99
echo "--- xfsettingsd ---"; timeout 4 xfsettingsd 2>&1 | head -15
echo "--- xfwm4 ---"; timeout 4 xfwm4 2>&1 | head -15
echo "--- xfce4-panel ---"; timeout 5 xfce4-panel 2>&1 | head -30
echo "--- xfdesktop ---"; timeout 5 xfdesktop 2>&1 | head -30
kill $XPID 2>/dev/null
' 2>/dev/null

for p in dev proc sys; do mountpoint -q "${R}/${p}" 2>/dev/null && umount -l "${R}/${p}" 2>/dev/null || true; done
echo "=== 完成 ==="
