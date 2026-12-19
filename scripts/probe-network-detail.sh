#!/bin/bash
# 精确读取 GRUB 启动参数 + 网络自启配置 + ISO 内 resolv.conf
set -u
cd /root/fhos-build || exit 1
ISO=build/fhos.iso
SQ=build/iso-tree/live/filesystem.squashfs
R=build/rootfs

echo "========== 1. GRUB 启动参数（真实菜单项）=========="
LF=./.grubcfg.tmp
xorriso -indev "$ISO" -cat /boot/grub/grub.cfg > "$LF" 2>/dev/null
if [ -s "$LF" ]; then
  grep -iE "menuentry|linux|initrd|boot=live|ip=" "$LF" | head -30
else
  echo "(xorriso -cat 读不到，尝试从 iso-tree 直接读)"
  grep -iE "menuentry|linux|initrd|boot=live|ip=" build/iso-tree/boot/grub/grub.cfg 2>/dev/null | head -30
fi
rm -f "$LF"

echo ""
echo "========== 2. 网络自启机制 =========="
echo "--- systemd-networkd 启用? ---"
[ -e "$R/etc/systemd/system/multi-user.target.wants/systemd-networkd.service" ] && echo "networkd ENABLED" || echo "networkd NOT enabled"
echo "--- /etc/network/interfaces ---"
cat "$R/etc/network/interfaces" 2>/dev/null || echo "(无)"
echo "--- dhclient/dhcp 自启 service ---"
find "$R/etc/systemd/system" -iname "*dhcp*" -o -iname "*network*" 2>/dev/null | head -10
echo "--- live-boot 网络参数支持 ---"
ls "$R/lib/live/boot" 2>/dev/null | head -10

echo ""
echo "========== 3. ISO 内真实 resolv.conf =========="
unsquashfs -cat "$SQ" etc/resolv.conf 2>/dev/null || echo "(ISO 内无 resolv.conf)"

echo ""
echo "========== 4. dhclient 能否在 chroot 内启动测试 =========="
echo "(仅看二进制与配置，不做实际 DHCP 请求)"
ls -l "$R/sbin/dhclient" "$R/usr/sbin/dhclient" 2>/dev/null
[ -f "$R/etc/dhcp/dhclient.conf" ] && echo "dhclient.conf 存在" || echo "无 dhclient.conf"

echo ""
echo "========== 5. ifupdown 工具 =========="
for b in ifup ifdown ifconfig; do
  find "$R/sbin" "$R/usr/sbin" -maxdepth 1 -name "$b" 2>/dev/null | head -1 | grep -q . && echo "OK $b" || echo "MISS $b"
done
