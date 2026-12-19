#!/bin/bash
# 核验联网修复是否进 ISO
set -u
cd /root/fhos-build || exit 1
SQ=build/iso-tree/live/filesystem.squashfs
PASS=0; FAIL=0
ok(){ echo "  [PASS] $1"; PASS=$((PASS+1)); }
ng(){ echo "  [FAIL] $1"; FAIL=$((FAIL+1)); }
LIST=./.verify-net-list.tmp
unsquashfs -l "$SQ" > "$LIST" 2>/dev/null

echo "=== 1. 内核启动参数 ip=dhcp（grub.cfg 在 ISO 层，不在 squashfs）==="
grep -q "ip=dhcp" build/iso-tree/boot/grub/grub.cfg 2>/dev/null && ok "GRUB 含 ip=dhcp" || ng "GRUB 缺 ip=dhcp"

echo "=== 2. 兜底 DHCP 服务 ==="
unsquashfs -cat "$SQ" etc/systemd/system/fhos-network.service 2>/dev/null | grep -q "dhclient" && ok "兜底 service 含 dhclient" || ng "兜底 service 缺失"
grep -qi "fhos-network.service" "$LIST" && ok "fhos-network.service 已 enable" || ng "service 未 enable"

echo "=== 3. 网卡驱动 ==="
grep -qi "vmxnet3.ko" "$LIST" && ok "VMware vmxnet3 驱动在" || ng "vmxnet3 驱动缺失"
grep -qi "e1000e.ko" "$LIST" && ok "Intel e1000e 驱动在" || ng "e1000e 驱动缺失"

echo "=== 4. DHCP 客户端 ==="
grep -qiE "sbin/dhclient|usr/sbin/dhclient" "$LIST" && ok "dhclient 二进制在" || ng "dhclient 缺失"

echo "=== 5. 诊断工具 ==="
grep -qiE "bin/ping$" "$LIST" && ok "ping 已装" || ng "ping 缺失"
grep -qiE "bin/dig$" "$LIST" && ok "dig 已装" || ng "dig 缺失"

echo "=== 6. DNS 配置 ==="
unsquashfs -cat "$SQ" etc/resolv.conf 2>/dev/null | grep -q "nameserver" && ok "resolv.conf 有 DNS" || ng "resolv.conf 无 DNS"

echo "=== 7. 原有能力未破坏 ==="
grep -qi "usr/bin/firefox" "$LIST" && ok "Firefox 在" || ng "Firefox 丢失"
grep -qi "fcitx-sogoupinyin.so" "$LIST" && ok "搜狗输入法在" || ng "搜狗丢失"
grep -qi "usr/local/bin/fhos$" "$LIST" && ok "fhos 主程序在" || ng "fhos 丢失"
grep -qi "fhos-doctor.service" "$LIST" && ok "fhos doctor service 在" || ng "doctor 丢失"
grep -qi "xfce4-panel" "$LIST" && ok "Xfce 面板在" || ng "面板丢失"

echo "=== 8. /proc 污染检查 ==="
PROC=$(grep -cE "squashfs-root/proc/[0-9]" "$LIST" 2>/dev/null)
PROC=${PROC:-0}
[ "$PROC" -eq 0 ] && ok "无 /proc 污染" || ng "发现 $PROC 条 /proc 污染"

rm -f "$LIST"
echo ""
echo "========== 结果：PASS=$PASS FAIL=$FAIL =========="
