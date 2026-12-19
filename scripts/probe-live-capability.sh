#!/bin/bash
# fhos live ISO 运行能力侦察：网络栈 / 网卡驱动 / 核心服务 / 持久化
# 用法: wsl -d Ubuntu-22.04 -u root bash /mnt/c/.../probe-live-capability.sh
set -u
cd /root/fhos-build || exit 1
R=build/rootfs
SQ=build/iso-tree/live/filesystem.squashfs
ISO=build/fhos.iso

echo "========== A. 网络栈组件 =========="
for b in nmcli NetworkManager dhclient dhcpcd ip ping curl wget host dig nslookup; do
  P=$(find "$R/usr/bin" "$R/usr/sbin" "$R/bin" "$R/sbin" -maxdepth 1 -name "$b" 2>/dev/null | head -1)
  [ -n "$P" ] && echo "OK   $b -> ${P#$R}" || echo "MISS $b"
done

echo ""
echo "========== B. resolv.conf =========="
if [ -f "$R/etc/resolv.conf" ]; then
  cat "$R/etc/resolv.conf" 2>/dev/null
else
  echo "(无 resolv.conf - live 由 DHCP 动态生成，属正常)"
fi

echo ""
echo "========== C. 网卡驱动模块 =========="
find "$R/lib/modules" -type f \( -name "*.ko" -o -name "*.ko.xz" -o -name "*.ko.zst" \) 2>/dev/null \
  | grep -iE "vmxnet3|e1000|virtio_net|r8169|igb" | head -12
echo "--- 内核模块总数 ---"
find "$R/lib/modules" -type f \( -name "*.ko" -o -name "*.ko.xz" -o -name "*.ko.zst" \) 2>/dev/null | wc -l

echo ""
echo "========== D. 网络图形组件 =========="
for b in nm-applet; do
  find "$R/usr/bin" -maxdepth 1 -name "$b" 2>/dev/null | head -1 | grep -q . && echo "OK   $b" || echo "MISS $b"
done
echo "--- autostart 网络项 ---"
ls "$R/etc/xdg/autostart/" 2>/dev/null | grep -iE "network|nm" || echo "(autostart 无网络项)"

echo ""
echo "========== E. GRUB live 引导参数 =========="
if [ -f "$ISO" ]; then
  xorriso -indev "$ISO" -cat /boot/grub/grub.cfg 2>/dev/null | grep -iE "linux|boot=live|persistence" | head -12
else
  echo "(ISO 不存在)"
fi

echo ""
echo "========== F. live 持久化支持 =========="
if [ -d "$R/lib/live" ]; then
  ls "$R/lib/live" | head
else
  echo "(无 /lib/live)"
fi
find "$R" -maxdepth 3 -iname "*persistence*" 2>/dev/null | head

echo ""
echo "========== G. 核心开机服务 =========="
for s in fhos-desktop.service fhos-doctor.service; do
  [ -f "$R/etc/systemd/system/$s" ] && echo "OK   $s" || echo "MISS $s"
done
echo "--- doctor ExecStart ---"
grep -i "ExecStart" "$R/etc/systemd/system/fhos-doctor.service" 2>/dev/null
echo "--- desktop 关键环境 ---"
grep -iE "ExecStart|Environment=DISPLAY" "$R/etc/systemd/system/fhos-desktop.service" 2>/dev/null | head -6

echo ""
echo "========== H. 浏览器 =========="
find "$R/usr/bin" -maxdepth 1 -name "firefox*" 2>/dev/null | head -3

echo ""
echo "========== I. 输入法框架 =========="
for b in fcitx sogou-qimpanel ibus-daemon; do
  find "$R/usr/bin" -maxdepth 1 -name "$b" 2>/dev/null | head -1 | grep -q . && echo "OK   $b" || echo "MISS $b"
done
echo "--- 搜狗引擎 ---"
find "$R/usr/lib" -name "*sogou*.so" 2>/dev/null | head -4
