#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# 复现 v8 面板/桌面启动崩溃：在 chroot 内用 xvfb-run 跑 panel/desktop 抓错误
set -uo pipefail
cd /root/fhos-build
R="build/rootfs"
for p in dev proc sys; do mount --bind /$p "${R}/${p}" 2>/dev/null || true; done

echo "=== 0. 是否有 xvfb-run / Xvfb ==="
chroot "${R}" /bin/bash -c 'command -v Xvfb; command -v xvfb-run' 2>/dev/null || echo "无 Xvfb"

echo ""
echo "=== 1. 直接跑 xfce4-panel（无 DISPLAY，看立即报什么）==="
chroot "${R}" /bin/bash -c 'timeout 5 xfce4-panel 2>&1 | head -30' 2>/dev/null

echo ""
echo "=== 2. 直接跑 xfdesktop（无 DISPLAY）==="
chroot "${R}" /bin/bash -c 'timeout 5 xfdesktop 2>&1 | head -30' 2>/dev/null

echo ""
echo "=== 3. xfce4-session 启动日志路径 ==="
chroot "${R}" /bin/bash -c 'ls -la /root/.xfce4* /root/.cache/xfce4 2>/dev/null; find /root -name "*.log" -o -name "xfce4-session*" 2>/dev/null | head' 2>/dev/null

for p in dev proc sys; do mountpoint -q "${R}/${p}" 2>/dev/null && umount -l "${R}/${p}" 2>/dev/null || true; done
echo "=== 完成 ==="
