#!/bin/bash
# 用 Xvfb + dbus 在 chroot 内启动 Calamares，验证配置能否加载
# Calamares 若有配置错误会打印到 stderr 并退出
set -u
cd /root/fhos-build || exit 1
R=build/rootfs

echo "=== 1. 确认 Xvfb/dbus 可用 ==="
for b in Xvfb dbus-launch; do
  [ -x "$R/usr/bin/$b" ] && echo "OK $b" || echo "MISS $b"
done

echo "=== 2. 挂载 bind 并 chroot 启动测试 ==="
for p in dev proc sys; do mount --bind /$p "$R/$p" 2>/dev/null || true; done
chroot "$R" bash -s <<'CHROOT' 2>&1
export HOME=/root
export LANG=zh_CN.UTF-8
export DISPLAY=:99
# 启动 Xvfb
Xvfb :99 -screen 0 1024x768x24 >/tmp/xvfb.log 2>&1 &
XPID=$!
sleep 2
# 启动 dbus session
eval "$(dbus-launch --sh-syntax)"
echo "=== calamares --version ==="
calamares --version 2>&1 | head -5
echo "=== calamares 配置校验启动（5秒后杀掉）==="
timeout 8 calamares -d 2>&1 | grep -iE "error|warning|fail|invalid|schema|could not|unable|config|module" | head -40
echo "=== 启动退出码: ${PIPESTATUS[0]} ==="
kill $XPID 2>/dev/null
[ -n "$DBUS_SESSION_BUS_PID" ] && kill "$DBUS_SESSION_BUS_PID" 2>/dev/null
CHROOT
for p in dev proc sys; do mountpoint -q "$R/$p" 2>/dev/null && umount -l "$R/$p" 2>/dev/null || true; done
for p in dev proc sys; do mountpoint -q "$R/$p" 2>/dev/null && umount -l "$R/$p" 2>/dev/null || true; done
echo "=== 完成 ==="
