#!/bin/bash
# 核验带图形安装器的 ISO：Calamares 配置 + live 能力 + 装机工具
set -u
cd /root/fhos-build || exit 1
SQ=build/iso-tree/live/filesystem.squashfs
PASS=0; FAIL=0
ok(){ echo "  [PASS] $1"; PASS=$((PASS+1)); }
ng(){ echo "  [FAIL] $1"; FAIL=$((FAIL+1)); }
LIST=./.verify-cal-list.tmp
unsquashfs -l "$SQ" > "$LIST" 2>/dev/null

echo "=== 1. Calamares 本体与配置 ==="
unsquashfs -cat "$SQ" etc/calamares/settings.conf 2>/dev/null | grep -q "branding: fhos" && ok "Calamares settings.conf 在" || ng "settings.conf 缺失"
unsquashfs -cat "$SQ" etc/calamares/settings.conf 2>/dev/null | grep -q "shellprocess@fhos-post" && ok "装后收尾模块已配置" || ng "收尾模块缺失"
unsquashfs -cat "$SQ" etc/calamares/branding/fhos/branding.desc 2>/dev/null | grep -q "productName:.*fhos" && ok "fhos 品牌配置在" || ng "品牌配置缺失"
unsquashfs -cat "$SQ" etc/calamares/modules/unpackfs.conf 2>/dev/null | grep -q "sourcefs: squashfs" && ok "解包源配置正确" || ng "解包源配置错误"
grep -qi "bin/calamares$" "$LIST" && ok "calamares 二进制在" || ng "calamares 二进制缺失"
for m in partition mount fstab bootloader grubcfg; do
  grep -qi "etc/calamares/modules/$m.conf" "$LIST" && ok "$m.conf 在" || ng "$m.conf 缺失"
done

echo "=== 2. 装机工具 ==="
for b in parted sgdisk mkfs.vfat mkfs.ext4; do
  grep -qiE "sbin/$b$|usr/sbin/$b$" "$LIST" && ok "$b 在" || ng "$b 缺失"
done

echo "=== 3. 桌面安装入口 ==="
grep -qi "install-fhos.desktop" "$LIST" && ok "桌面安装图标在" || ng "安装图标缺失"
grep -qi "usr/local/bin/fhos-install" "$LIST" && ok "命令行启动器在" || ng "启动器缺失"

echo "=== 4. live 能力未破坏 ==="
grep -q "ip=dhcp" build/iso-tree/boot/grub/grub.cfg 2>/dev/null && ok "GRUB ip=dhcp" || ng "GRUB 缺 ip=dhcp"
grep -qi "fhos-network.service" "$LIST" && ok "联网兜底服务在" || ng "联网服务缺失"
grep -qi "vmxnet3.ko" "$LIST" && ok "VMware 网卡驱动在" || ng "网卡驱动缺失"
grep -qiE "bin/ping$" "$LIST" && ok "ping 在" || ng "ping 缺失"
grep -qi "fcitx-sogoupinyin.so" "$LIST" && ok "搜狗输入法在" || ng "搜狗丢失"
grep -qi "usr/bin/firefox" "$LIST" && ok "Firefox 在" || ng "Firefox 丢失"
grep -qi "usr/local/bin/fhos$" "$LIST" && ok "fhos 主程序在" || ng "fhos 丢失"
grep -qi "fhos-doctor.service" "$LIST" && ok "doctor service 在" || ng "doctor 丢失"
grep -qi "xfce4-panel" "$LIST" && ok "Xfce 面板在" || ng "面板丢失"
grep -qi "zh_CN/LC_MESSAGES" "$LIST" && ok "中文 locale 在" || ng "中文 locale 缺失"

echo "=== 5. /proc 污染 ==="
PROC=$(grep -cE "squashfs-root/proc/[0-9]" "$LIST" 2>/dev/null); PROC=${PROC:-0}
[ "$PROC" -eq 0 ] && ok "无 /proc 污染" || ng "发现 $PROC 条污染"

rm -f "$LIST"
echo ""
echo "========== 结果：PASS=$PASS FAIL=$FAIL =========="
