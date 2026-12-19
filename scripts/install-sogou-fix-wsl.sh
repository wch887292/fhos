#!/bin/bash
# fhos 搜狗输入法安装（修正版）
# 修正1：先清除 fcitx5 冲突残留包，再装 Fcitx4 + 搜狗
# 修正2：用相对路径调用 build-iso.sh（PROJECT_ROOT 推导正确）
# 保守方案：ibus 保留兜底，不动 Xorg/xfce4-session
# 作者：晋江市虹启智信息咨询工作室 / 飞扬研发中心 / 负责人 吴赐虹
set -u
cd /root/fhos-build || exit 1
R=build/rootfs
DEB=/mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos/downloads/sogoupinyin_4.2.1.145_amd64.deb
OUT=/mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos-v8.iso

echo "========== [0/6] 前置检查 =========="
[ -s "$DEB" ] || { echo "FATAL: deb 为空"; exit 1; }
echo "deb: $(du -h "$DEB" | cut -f1)"

echo "========== [1/6] 挂载 =========="
for m in dev proc sys; do mount --bind "/$m" "$R/$m" 2>/dev/null || true; done

echo "========== [2/6] chroot 内清除冲突 + 安装 =========="
mkdir -p "$R/root/fhos-debs"
cp "$DEB" "$R/root/fhos-debs/sogoupinyin.deb"
chroot "$R" bash -c '
    export DEBIAN_FRONTEND=noninteractive
    apt-get update -qq 2>&1 | tail -2

    echo "--- 清除 fcitx5 冲突残留（与 fcitx-data 冲突）---"
    apt-get remove -y fcitx5-chinese-addons-data fcitx5-module-punctuation \
        fcitx5-pinyin fcitx5-table fcitx5-chinese-addons-bin \
        fcitx5-modules fcitx5-data fcitx5-module-pinyinhelper 2>&1 | tail -8
    dpkg --purge fcitx5-chinese-addons-data fcitx5-module-punctuation \
        fcitx5-pinyin fcitx5-table 2>/dev/null | tail -5 || true

    echo "--- 安装 Fcitx4 框架 + Qt5 依赖 ---"
    apt-get install -y --no-install-recommends \
        fcitx fcitx-config-gtk fcitx-frontend-gtk2 fcitx-frontend-gtk3 \
        fcitx-frontend-qt5 fcitx-module-kimpanel \
        libqt5qml5 libqt5quick5 libqt5quickwidgets5 \
        qml-module-qtquick2 libgsettings-qt1 im-config 2>&1 | tail -12

    echo "--- 安装搜狗 deb ---"
    cd /root/fhos-debs
    dpkg -i sogoupinyin.deb 2>&1 | tail -10
    apt-get install -f -y 2>&1 | tail -10

    echo "--- 二进制验证 ---"
    for b in fcitx fcitx-config-gtk sogou-qimpanel; do
        [ -x /usr/bin/$b ] && echo "OK   $b" || echo "MISS $b"
    done
    echo "--- 搜狗引擎 ---"
    ls /usr/lib/x86_64-linux-gnu/fcitx/ 2>/dev/null | grep -i sogou || find /usr/lib -name "*sogou*.so" 2>/dev/null | head -5

    echo "--- Debian12 Qt5 库链接修复 ---"
    SOGOU_QT_DIR="/opt/sogoupinyin/files/lib/qt5"
    SYS_LIB_DIR="/usr/lib/x86_64-linux-gnu"
    SYS_QT_PLUGIN_DIR="${SYS_LIB_DIR}/qt5/plugins"
    if [ -d "$SOGOU_QT_DIR" ]; then
        link_lib() {
            local src="$1" dst="$2"
            [ -e "$src" ] || { echo "  跳过(源缺) $(basename "$src")"; return 0; }
            mkdir -p "$(dirname "$dst")"; rm -f "$dst" 2>/dev/null
            ln -s "$src" "$dst" 2>/dev/null && echo "  链接 $(basename "$dst")"
        }
        for lib in Qt5Core Qt5Gui Qt5Widgets Qt5DBus Qt5Qml Qt5Network Qt5Quick Qt5QuickWidgets Qt5Svg Qt5XcbQpa; do
            link_lib "${SYS_LIB_DIR}/lib${lib}.so.5" "${SOGOU_QT_DIR}/lib/lib${lib}.so.5"
        done
        link_lib "${SYS_LIB_DIR}/libgsettings-qt.so.1" "${SOGOU_QT_DIR}/lib/libgsettings-qt.so.1"
        link_lib "${SYS_QT_PLUGIN_DIR}/platforms/libqxcb.so" "${SOGOU_QT_DIR}/plugins/platforms/libqxcb.so"
        link_lib "${SYS_QT_PLUGIN_DIR}/platforminputcontexts/libfcitxplatforminputcontextplugin.so" "${SOGOU_QT_DIR}/plugins/platforminputcontexts/libfcitxplatforminputcontextplugin.so"
        echo "  修复完成"
    else
        echo "  警告: 无 $SOGOU_QT_DIR"
    fi

    echo "--- 预置 Fcitx 启用搜狗 ---"
    mkdir -p /root/.config/fcitx
    cat > /root/.config/fcitx/profile <<'"'"'FEOF'"'"'
[Profile]
ImmediateReload=false
[EnabledIMList]
EnabledIMList=sogoupinyin,fcitx-keyboard-us,
[IMNames]
ActiveIMName=sogoupinyin
FEOF
    echo "  + fcitx profile 已启用搜狗"
' 2>&1

echo "========== [3/6] 卸载挂载 =========="
for m in dev proc sys; do mountpoint -q "$R/$m" 2>/dev/null && umount -l "$R/$m" 2>/dev/null || true; done
sleep 1
# 二次确认无 bind mount 残留（防止污染 squashfs）
for m in proc sys dev; do mountpoint -q "$R/$m" 2>/dev/null && echo "警告: $m 仍挂载" || echo "  $m 已卸载"; done

echo "========== [4/6] 环境变量 + service（ibus 兜底保留）=========="
cat > "$R/etc/profile.d/ibus.sh" <<'EOF'
# fhos 输入法环境变量：Fcitx4 + 搜狗（ibus 保留兜底）
export LANG=zh_CN.UTF-8
export LANGUAGE=zh_CN:zh
export LC_ALL=zh_CN.UTF-8
export GTK_IM_MODULE=fcitx
export QT_IM_MODULE=fcitx
export XMODIFIERS=@im=fcitx
export SDL_IM_MODULE=fcitx
EOF
cat > "$R/etc/systemd/system/fhos-desktop.service" <<'EOF'
[Unit]
Description=fhos desktop (Xfce4 + 搜狗输入法 Fcitx4)
After=dbus.service

[Service]
Type=simple
User=root
Environment=HOME=/root
Environment=DISPLAY=:0
Environment=LANG=zh_CN.UTF-8
Environment=LANGUAGE=zh_CN:zh
Environment=LC_ALL=zh_CN.UTF-8
Environment=GTK_IM_MODULE=fcitx
Environment=QT_IM_MODULE=fcitx
Environment=XMODIFIERS=@im=fcitx
Environment=SDL_IM_MODULE=fcitx
ExecStart=/bin/sh -c 'ibus-daemon -drx 2>/dev/null || true; fcitx -d 2>/dev/null || true; sleep 1; /usr/bin/Xorg :0 vt7 -background none -nolisten tcp -noreset & sleep 3; exec /usr/bin/xfce4-session'
Restart=no

[Install]
WantedBy=multi-user.target
EOF
cat > "$R/etc/xdg/autostart/sogou-qimpanel.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Sogou IME Panel
Name[zh_CN]=搜狗输入法状态栏
Exec=sogou-qimpanel
NoDisplay=true
X-GNOME-Autostart-enabled=true
EOF
echo "  + 环境变量/service/自启已配"

echo "========== [5/6] 清理 deb 缓存 =========="
rm -rf "$R/root/fhos-debs" 2>/dev/null
rm -f "$R"/var/cache/apt/archives/*.deb 2>/dev/null

echo "========== [6/6] 重打 ISO（相对路径调用）=========="
bash scripts/build-iso.sh 2>&1 | tail -25
echo "--- 回传 ---"
cp -f build/fhos.iso "$OUT" && echo "回传成功" || echo "回传失败"
ls -lh "$OUT"
echo "安装完成"
