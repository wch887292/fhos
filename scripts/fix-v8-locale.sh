#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# fhos v8 热修复（黑屏）：
#   根因1：rootfs 缺 /usr/share/i18n 源数据，localedef 一直失败，空壳目录骗过 [ -d ] 判断，
#          service 里 export LC_ALL=zh_CN.UTF-8 指向无效 locale → setlocale 失败 → 黑屏。
#   根因2：v8 service 的 ExecStart 加了危险的 export 前缀，v7 干净写法能进桌面。
#   修复：装 locales-all（预生成 locale，不依赖 i18n 源）+ 用 locale -a 验证 + service 恢复干净写法。
set -euo pipefail
cd /root/fhos-build
R="build/rootfs"
OUT="/mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos-v8.iso"

echo "==> [0/6] 清理 bind mount"
for p in dev proc sys; do mountpoint -q "${R}/${p}" 2>/dev/null && umount -l "${R}/${p}" 2>/dev/null || true; done

echo "==> [1/6] chroot 装 locales-all（预生成全 locale）+ 验证"
mount --bind /proc "${R}/proc"
mount --bind /dev  "${R}/dev"
mount --bind /sys  "${R}/sys" 2>/dev/null || true
chroot "${R}" /bin/bash <<'CHROOT'
set -e
export DEBIAN_FRONTEND=noninteractive
echo "  --- 安装 locales-all ---"
apt-get install -y --no-install-recommends locales-all 2>&1 | tail -6
echo "  --- locale -a 验证（关键判据）---"
if locale -a 2>/dev/null | grep -qi '^zh_CN'; then
    echo "  OK zh_CN 已进入 locale -a:"
    locale -a 2>/dev/null | grep -i zh_CN
else
    echo "  !! zh_CN 仍不在 locale -a，中止"; exit 1
fi
echo "  --- setlocale 实测 ---"
LANG=zh_CN.UTF-8 LC_ALL=zh_CN.UTF-8 locale 2>&1 | head -5
CHROOT

echo "==> [2/6] 修正桌面 service：去掉危险 export 前缀，恢复干净 ExecStart"
# 保留 systemd Environment 中文变量（locale 已有效），ExecStart 恢复 v7 干净写法
cat > "${R}/etc/systemd/system/fhos-desktop.service" <<'EOF'
[Unit]
Description=fhos desktop (Xfce4 + ibus 中文桌面)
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
ExecStart=/bin/sh -c 'ibus-daemon -drx 2>/dev/null || true; sleep 1; /usr/bin/Xorg :0 vt7 -background none -nolisten tcp -noreset & sleep 3; exec /usr/bin/xfce4-session'
Restart=no

[Install]
WantedBy=multi-user.target
EOF
echo "  + service ExecStart 已恢复干净写法（无 export 前缀）"
# 确认 ibus 独立服务仍在
[ -f "${R}/etc/systemd/system/fhos-ibus.service" ] && echo "  + fhos-ibus.service 存在" || echo "  - fhos-ibus.service 不存在（由桌面 service 内的 ibus-daemon 顶上）"

echo "==> [3/6] 卸载 bind mount"
for p in dev proc sys; do mountpoint -q "${R}/${p}" 2>/dev/null && umount -l "${R}/${p}" 2>/dev/null || true; done
for p in dev proc sys; do mountpoint -q "${R}/${p}" 2>/dev/null && umount -lf "${R}/${p}" 2>/dev/null || true; done
echo "  已全部卸载"

echo "==> [4/6] 运行前核验"
chroot "${R}" /bin/bash -c 'locale -a 2>/dev/null | grep -qi "^zh_CN" && echo "LOCALE_OK" || { echo "LOCALE_FAIL"; exit 1; }'
grep -q 'export LC_ALL' "${R}/etc/systemd/system/fhos-desktop.service" && { echo "service 仍有危险 export，中止"; exit 1; } || echo "SERVICE_OK（无 export 前缀）"

echo "==> [5/6] 重打 ISO"
bash scripts/build-iso.sh

echo "==> [6/6] 拷回 Windows"
cp build/fhos.iso "${OUT}"
ls -lh "${OUT}"
echo "==> 完成：fhos-v8.iso（locale 真正修复 + service 干净写法）"
