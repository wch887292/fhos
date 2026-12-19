#!/bin/bash
# fhos 会话层持久化修复：
#  1. 移除 lightdm（它抢占 :0 与手写直启服务 fhos-desktop.service 冲突，导致登录 greeter、ibus 不起）
#  2. 直启会话 fhos-desktop.service 拥有 seat（Xorg + xfce4-session），不经过 DM
#  3. 建 dconf user profile 关联 ibus 系统库，使 engines-order/preload 生效，libpinyin 为默认引擎
#  4. 停用前置 fhos-ibus.service（X 未起就退出的空单元）；会话内由 fhos-ibus.desktop 自启 ibus
set -u
cd /root/fhos-build || exit 1
R=build/rootfs

echo "==> [1/5] bind mount"
for p in dev proc sys; do mount --bind /$p "$R/$p" 2>/dev/null || true; done

echo "==> [2/5] purge lightdm / greeter，去掉 display-manager 链接"
chroot "$R" bash -c '
    set -u
    export DEBIAN_FRONTEND=noninteractive
    apt-get update -qq 2>&1 | tail -3
    apt-get purge -y -qq lightdm lightdm-gtk-greeter liblightdm-gobject-1-0 2>&1 | tail -15
    apt-get autoremove -y -qq 2>&1 | tail -8
'
rm -f "$R/etc/systemd/system/display-manager.service"
echo "  display-manager 链接已移除"

echo "==> [3/5] dconf user profile 关联 ibus 系统库并 dconf update"
cat > "$R/etc/dconf/profile/user" <<'EOF'
user-db:user
system-db:ibus
EOF
chroot "$R" dconf update 2>&1 | tail -3
echo "  profile/user 已写"

echo "==> [4/5] 停用前置 fhos-ibus.service（保留单元文件，去掉 wants）"
rm -f "$R/etc/systemd/system/multi-user.target.wants/fhos-ibus.service"
echo "  已停用"

echo "==> [5/5] 卸载 bind + 核验"
for p in dev proc sys; do mountpoint -q "$R/$p" 2>/dev/null && umount -l "$R/$p" 2>/dev/null || true; done
for p in dev proc sys; do mountpoint -q "$R/$p" 2>/dev/null && umount -l "$R/$p" 2>/dev/null || true; done

echo "----- 核验 -----"
echo "[DM 链接]"; ls -l "$R/etc/systemd/system/display-manager.service" 2>/dev/null || echo "  无 display-manager"
echo "[lightdm 包]"; dpkg -l --root="$R" 2>/dev/null | grep -i lightdm || echo "  已清"
echo "[dconf profile/user]"; cat "$R/etc/dconf/profile/user"
echo "[dconf override]"; cat "$R/etc/dconf/db/ibus.d/10-fhos-pinyin"
echo "[fhos-desktop wants]"; ls -l "$R/etc/systemd/system/multi-user.target.wants/fhos-desktop.service" 2>/dev/null || echo "  缺失!"
echo "[fhos-ibus wants]"; ls -l "$R/etc/systemd/system/multi-user.target.wants/fhos-ibus.service" 2>/dev/null || echo "  已停用"
echo "[ibus 会话自启]"; cat "$R/etc/xdg/autostart/fhos-ibus.desktop"
echo "==> rootfs 会话补丁完成（尚未重打 ISO）"
