#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# 在 chroot 内验证 v8 运行时链路：locale / ibus / Xorg / xfce4-session
set -uo pipefail
cd /root/fhos-build
R="build/rootfs"
for p in dev proc sys; do mount --bind /$p "${R}/${p}" 2>/dev/null || true; done

echo "=== 1. locale 是否真正生效 ==="
chroot "${R}" /bin/bash -c '
export LANG=zh_CN.UTF-8 LANGUAGE=zh_CN:zh LC_ALL=zh_CN.UTF-8
echo "locale 输出:"; locale 2>&1 | head -8
echo "--- zh_CN 目录 ---"; ls -ld /usr/lib/locale/zh_CN.utf8 2>&1
echo "--- locale -a 是否列出 zh_CN ---"; locale -a 2>/dev/null | grep -i zh_CN || echo "未列出!"
'

echo ""
echo "=== 2. ibus-daemon 库依赖是否齐全 ==="
chroot "${R}" /bin/bash -c '
ldd /usr/bin/ibus-daemon 2>&1 | grep -i "not found" || echo "ibus-daemon 依赖齐全"
echo "--- ibus-daemon 版本/参数 ---"; /usr/bin/ibus-daemon --version 2>&1 | head -2
'

echo ""
echo "=== 3. Xorg 库依赖 ==="
chroot "${R}" /bin/bash -c '
ldd /usr/bin/Xorg 2>&1 | grep -i "not found" || echo "Xorg 依赖齐全"
'

echo ""
echo "=== 4. xfce4-session 库依赖 ==="
chroot "${R}" /bin/bash -c '
ldd /usr/bin/xfce4-session 2>&1 | grep -i "not found" || echo "xfce4-session 依赖齐全"
'

echo ""
echo "=== 5. systemd service 是否 enable ==="
ls -l "${R}/etc/systemd/system/multi-user.target.wants/fhos-desktop.service" 2>&1

for p in dev proc sys; do mountpoint -q "${R}/${p}" 2>/dev/null && umount -l "${R}/${p}" 2>/dev/null || true; done
echo "=== 完成 ==="
