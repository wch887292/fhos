#!/bin/bash
# fhos 持久化修复（不重打 ISO，仅改 rootfs；复核通过后再单独 build-iso）
# 修复A：缺 udisks2/policykit-1 → Calamares KPMcore 枚举 0 设备，欢迎页一直转圈
# 修复B：fcitx4+搜狗失效且与 ibus 冲突 → 统一为 ibus + ibus-libpinyin
#   - 装 ibus-gtk3 / ibus-gtk（GTK2/GTK3 immodule）
#   - 清退 fcitx4 / 搜狗包、自启、Xsession 脚本、/opt 残留
#   - env / desktop service / dconf 预载引擎全部切到 ibus
set -u
cd /root/fhos-build || exit 1
R=build/rootfs

echo "==> [0/7] bind mount dev/proc/sys"
for p in dev proc sys; do mount --bind /$p "$R/$p" 2>/dev/null || true; done

echo "==> [1/7] chroot：装 udisks2 / policykit-1 / ibus-gtk3 / ibus-gtk"
chroot "$R" bash -c '
    set -u
    export DEBIAN_FRONTEND=noninteractive
    apt-get update -qq 2>&1 | tail -3
    apt-get install -y -qq udisks2 policykit-1 ibus-gtk3 ibus-gtk 2>&1 | tail -25
    echo "--- 二进制核验 ---"
    for b in udisksctl ibus-daemon; do command -v $b >/dev/null 2>&1 && echo "OK   $b -> $(command -v $b)" || echo "MISS $b"; done
'

echo "==> [2/7] chroot：purge fcitx4 + 搜狗，autoremove 清依赖"
chroot "$R" bash -c '
    set -u
    export DEBIAN_FRONTEND=noninteractive
    apt-get purge -y -qq \
        fcitx fcitx-bin fcitx-config-common fcitx-config-gtk fcitx-data \
        fcitx-frontend-gtk2 fcitx-frontend-gtk3 fcitx-frontend-qt5 \
        fcitx-module-dbus fcitx-module-kimpanel fcitx-module-x11 fcitx-modules \
        libfcitx-config4 libfcitx-core0 libfcitx-gclient1 libfcitx-utils0 \
        sogoupinyin 2>&1 | tail -25
    apt-get autoremove -y -qq 2>&1 | tail -10
    rm -rf /opt/sogoupinyin /root/.config/fcitx
    echo "--- purge 后残留 fcitx/sogou 包 ---"
    dpkg -l | grep -iE "fcitx|sogou" || echo "  无残留包"
'

echo "==> [3/7] 清理搜狗 / fcitx 自启与 Xsession 钩子"
rm -f "$R/etc/xdg/autostart/sogoupinyin-service.desktop"
rm -f "$R/etc/xdg/autostart/sogoupinyin-watchdog.desktop"
rm -f "$R/etc/xdg/autostart/sogou-qimpanel.desktop"
rm -f "$R/etc/xdg/autostart/fhos-sogou.desktop"
rm -f "$R/etc/X11/Xsession.d/72sogoupinyinsogouimebs"
# im-config 默认走 ibus
cat > "$R/root/.xinputrc" <<'EOF'
run_im ibus
EOF
echo "  自启/Xsession 已清"

echo "==> [4/7] 重写输入法环境变量（profile.d）"
cat > "$R/etc/profile.d/ibus.sh" <<'EOF'
# fhos 输入法：ibus + libpinyin（拼音）
export LANG=zh_CN.UTF-8
export LANGUAGE=zh_CN:zh
export LC_ALL=zh_CN.UTF-8
export GTK_IM_MODULE=ibus
export QT_IM_MODULE=ibus
export XMODIFIERS=@im=ibus
export CLUTTER_IM_MODULE=ibus
export SDL_IM_MODULE=ibus
EOF
echo "  profile.d/ibus.sh 已写"

echo "==> [5/7] 重写 fhos-desktop.service（仅起 ibus，不再起 fcitx）"
cat > "$R/etc/systemd/system/fhos-desktop.service" <<'EOF'
[Unit]
Description=fhos desktop (Xfce4 + ibus 拼音)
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
Environment=CLUTTER_IM_MODULE=ibus
Environment=SDL_IM_MODULE=ibus
ExecStart=/bin/sh -c 'ibus-daemon -drx 2>/dev/null || true; sleep 1; /usr/bin/Xorg :0 vt7 -background none -nolisten tcp -noreset & sleep 3; exec /usr/bin/xfce4-session'
Restart=no

[Install]
WantedBy=multi-user.target
EOF
echo "  service 已写"

echo "==> [6/7] dconf 预载 libpinyin 并 dconf update"
cat > "$R/etc/dconf/db/ibus.d/10-fhos-pinyin" <<'EOF'
[desktop/ibus/general]
preload-engines=['libpinyin','xkb:us::eng']
engines-order=['libpinyin','xkb:us::eng']
EOF
chroot "$R" dconf update 2>&1 | tail -5
cat > "$R/root/.config/ibus/bus.conf" <<'EOF'
[engine]
default=libpinyin
EOF
echo "  dconf 预载已写"

echo "==> [7/7] 卸载 bind mount + 核验"
for p in dev proc sys; do mountpoint -q "$R/$p" 2>/dev/null && umount -l "$R/$p" 2>/dev/null || true; done
for p in dev proc sys; do mountpoint -q "$R/$p" 2>/dev/null && umount -l "$R/$p" 2>/dev/null || true; done

echo "----- 核验输出 -----"
echo "[immodule GTK3]"; ls "$R/usr/lib/x86_64-linux-gnu/gtk-3.0/3.0.0/immodules/" 2>/dev/null | grep -iE "ibus|fcitx" || echo "  空"
echo "[immodule GTK2]"; ls "$R/usr/lib/x86_64-linux-gnu/gtk-2.0/2.10.0/immodules/" 2>/dev/null | grep -iE "ibus|fcitx" || echo "  空"
echo "[udisks]"; ls "$R/usr/bin/udisksctl" 2>/dev/null && echo "  udisksctl OK" || echo "  udisksctl MISSING"
echo "[残留自启]"; ls "$R/etc/xdg/autostart/" | grep -iE "sogou|fcitx" || echo "  无搜狗/fcitx 自启"
echo "[残留 Xsession]"; ls "$R/etc/X11/Xsession.d/" | grep -iE "sogou|fcitx" || echo "  无搜狗/fcitx 钩子"
echo "[/opt]"; ls -d "$R/opt/sogoupinyin" 2>/dev/null || echo "  /opt/sogoupinyin 已删"
echo "==> rootfs 补丁完成（尚未重打 ISO）"
