#!/bin/bash
# fhos live ISO 联网修复：
#   0. 同步 Windows 侧改好的 build-iso.sh（含 ip=dhcp）到 WSL 构建树
#   1. 装 ping/dig 诊断工具（失败不中断）
#   2. 写 fhos-network.service 兜底：开机后所有网卡自动 DHCP（已有 IP 则跳过）
#   3. cd 构建目录用相对路径重打 ISO，拷回 Windows
set -u
cd /root/fhos-build || exit 1
R=build/rootfs
WIN_ISO="/mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos-v8.iso"
WIN_SCRIPT="/mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos/scripts/build-iso.sh"

echo "==> [0/4] 同步 build-iso.sh（含 ip=dhcp）到 WSL 构建树"
cp -f "$WIN_SCRIPT" scripts/build-iso.sh
grep -n "ip=dhcp" scripts/build-iso.sh && echo "OK 已同步 GRUB ip=dhcp" || { echo "FAIL 同步后仍缺 ip=dhcp"; exit 1; }

echo "==> [1/4] 装网络诊断工具（iputils-ping / dnsutils），失败不中断"
for p in dev proc sys; do mount --bind /$p "$R/$p" 2>/dev/null || true; done
chroot "$R" bash -c 'DEBIAN_FRONTEND=noninteractive apt-get install -y -qq iputils-ping dnsutils >/dev/null 2>&1' && echo "OK 诊断工具已装" || echo "WARN 诊断工具安装失败（不影响联网本身）"
for p in dev proc sys; do mountpoint -q "$R/$p" 2>/dev/null && umount -l "$R/$p" 2>/dev/null || true; done
for p in dev proc sys; do mountpoint -q "$R/$p" 2>/dev/null && umount -l "$R/$p" 2>/dev/null || true; done

echo "==> [2/4] 写 fhos-network.service 兜底 DHCP"
cat > "$R/etc/systemd/system/fhos-network.service" <<'SVC'
[Unit]
Description=fhos auto network (DHCP fallback)
After=network-pre.target
Wants=network-pre.target

[Service]
Type=oneshot
RemainAfterExit=yes
ExecStart=/bin/sh -c 'for i in $(ls /sys/class/net 2>/dev/null | grep -v "^lo$"); do ip link set "$i" up 2>/dev/null; if ! ip -4 addr show "$i" 2>/dev/null | grep -q "inet "; then dhclient -4 -nw "$i" 2>/dev/null || true; fi; done'

[Install]
WantedBy=multi-user.target
SVC
mkdir -p "$R/etc/systemd/system/multi-user.target.wants"
ln -sf /etc/systemd/system/fhos-network.service "$R/etc/systemd/system/multi-user.target.wants/fhos-network.service"
echo "OK 兜底服务已写并 enable"

echo "==> [3/4] 重打 ISO（相对路径调用，避免 PROJECT_ROOT 推导错误）"
bash scripts/build-iso.sh
echo "--- 拷回 Windows ---"
cp -f build/fhos.iso "$WIN_ISO"
ls -lh "$WIN_ISO"
echo "==> 完成"
