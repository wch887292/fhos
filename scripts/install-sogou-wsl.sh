#!/bin/bash
# fhos 安装搜狗输入法（Fcitx4 框架 + 搜狗官方 deb）
# 保守方案：ibus 全部保留兜底，环境变量与自启切到 Fcitx4，绝不动 Xorg/xfce4-session 启动方式
# 作者：晋江市虹启智信息咨询工作室 / 飞扬研发中心 / 负责人 吴赐虹
set -u
cd /root/fhos-build || exit 1
R=build/rootfs
DEB=/mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos/downloads/sogoupinyin_4.2.1.145_amd64.deb

echo "========== [0/6] 前置检查 =========="
if [ ! -s "$DEB" ]; then echo "FATAL: 搜狗 deb 不存在或为空: $DEB"; exit 1; fi
echo "deb 大小: $(du -h "$DEB" | cut -f1)"
echo "deb 架构: $(dpkg-deb -f "$DEB" Architecture 2>/dev/null)"

echo "========== [1/6] 挂载 chroot 环境 =========="
for m in dev proc sys; do mount --bind "/$m" "$R/$m" 2>/dev/null || true; done

echo "========== [2/6] 复制 deb 进 rootfs 并在 chroot 内安装 =========="
mkdir -p "$R/root/fhos-debs"
cp "$DEB" "$R/root/fhos-debs/sogoupinyin.deb"
chroot "$R" bash -c '
    export DEBIAN_FRONTEND=noninteractive
    echo "--- apt update ---"
    apt-get update -qq 2>&1 | tail -3
    echo "--- 安装 Fcitx4 框架 + Qt5 依赖 ---"
    apt-get install -y --no-install-recommends \
        fcitx fcitx-config-gtk fcitx-frontend-gtk2 fcitx-frontend-gtk3 \
        fcitx-frontend-qt5 fcitx-module-kimpanel fcitx-libs \
        libqt5qml5 libqt5quick5 libqt5quickwidgets5 \
        qml-module-qtquick2 libgsettings-qt1 im-config 2>&1 | tail -15
    echo "--- 安装搜狗 deb（apt 自动补依赖）---"
    cd /root/fhos-debs
    apt-get install -y ./sogoupinyin.deb 2>&1 | tail -15
    if [ $? -ne 0 ]; then
        echo "--- apt 装 deb 失败，尝试 dpkg + -f 修复 ---"
        dpkg -i sogoupinyin.deb 2>&1 | tail -10
        apt-get install -f -y 2>&1 | tail -10
    fi
    echo "--- 验证关键二进制 ---"
    for b in fcitx fcitx-config-gtk sogou-qimpanel; do
        [ -x /usr/bin/$b ] && echo "OK   $b" || echo "MISS $b"
    done
    echo "--- 搜狗输入法引擎目录 ---"
    ls /usr/lib/x86_64-linux-gnu/fcitx/ 2>/dev/null | grep -i sogou || echo "无 sogou 引擎"

    echo "--- Debian12 搜狗 Qt5 库链接修复（关键）---"
    SOGOU_QT_DIR="/opt/sogoupinyin/files/lib/qt5"
    SYS_LIB_DIR="/usr/lib/x86_64-linux-gnu"
    SYS_QT_PLUGIN_DIR="${SYS_LIB_DIR}/qt5/plugins"
    if [ -d "$SOGOU_QT_DIR" ]; then
        link_lib() {
            local src="$1" dst="$2"
            if [ ! -e "$src" ]; then echo "  警告: 源不存在 $src"; return 0; fi
            mkdir -p "$(dirname "$dst")"
            rm -f "$dst" 2>/dev/null
            ln -s "$src" "$dst" 2>/dev/null && echo "  链接: $(basename "$dst")"
        }
        for lib in Qt5Core Qt5Gui Qt5Widgets Qt5DBus Qt5Qml Qt5Network Qt5Quick Qt5QuickWidgets Qt5Svg Qt5XcbQpa; do
            link_lib "${SYS_LIB_DIR}/lib${lib}.so.5" "${SOGOU_QT_DIR}/lib/lib${lib}.so.5"
        done
        link_lib "${SYS_LIB_DIR}/libgsettings-qt.so.1" "${SOGOU_QT_DIR}/lib/libgsettings-qt.so.1"
        link_lib "${SYS_QT_PLUGIN_DIR}/platforms/libqxcb.so" "${SOGOU_QT_DIR}/plugins/platforms/libqxcb.so"
        link_lib "${SYS_QT_PLUGIN_DIR}/platforminputcontexts/libfcitxplatforminputcontextplugin.so" "${SOGOU_QT_DIR}/plugins/platforminputcontexts/libfcitxplatforminputcontextplugin.so"
        echo "  库链接修复完成"
    else
        echo "  警告: 未找到 $SOGOU_QT_DIR，跳过修复"
    fi

    echo "--- 预置 Fcitx4 启用搜狗输入法 ---"
    mkdir -p /root/.config/fcitx
    chmod 777 /root/.config/fcitx 2>/dev/null || true
    cat > /root/.config/fcitx/profile <<'FEOF'
[Profile]
ImmediateReload=false

[EnabledIMList]
EnabledIMList=sogoupinyin,fcitx-keyboard-us,

[IMNames]
ActiveIMName=sogoupinyin
FEOF
    echo "  + fcitx profile 已启用搜狗拼音"
' 2>&1

echo "========== [3/6] 卸载 chroot 挂载 =========="
for m in dev proc sys; do mountpoint -q "$R/$m" 2>/dev/null && umount -l "$R/$m" 2>/dev/null || true; done

echo "========== [4/6] 切换输入法环境变量（ibus -> fcitx，保留 ibus 兜底）=========="
cat > "$R/etc/profile.d/ibus.sh" <<'EOF'
# fhos 输入法环境变量：Fcitx4 + 搜狗（ibus 保留作兜底）
export LANG=zh_CN.UTF-8
export LANGUAGE=zh_CN:zh
export LC_ALL=zh_CN.UTF-8
export GTK_IM_MODULE=fcitx
export QT_IM_MODULE=fcitx
export XMODIFIERS=@im=fcitx
export SDL_IM_MODULE=fcitx
EOF
echo "  + /etc/profile.d/ibus.sh 已切 fcitx"

echo "========== [5/6] 改造桌面 service（只换 IM daemon，不动 Xorg）=========="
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
echo "  + fhos-desktop.service 已加 fcitx 自启（ibus 保留兜底）"

echo "========== [6/6] 搜狗状态栏自启 + 重打 ISO =========="
cat > "$R/etc/xdg/autostart/sogou-qimpanel.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Sogou IME Panel
Name[zh_CN]=搜狗输入法状态栏
Exec=sogou-qimpanel
NoDisplay=true
X-GNOME-Autostart-enabled=true
EOF
echo "  + sogou-qimpanel 自启已加"

# 清理 deb 缓存减小体积
rm -rf "$R/root/fhos-debs" 2>/dev/null
rm -f "$R"/var/cache/apt/archives/*.deb 2>/dev/null

echo "=== 调用 build-iso.sh 重打 ISO ==="
bash /mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos/scripts/build-iso.sh 2>&1 | tail -30
ISO_EXIT=$?
echo "build-iso 退出码: $ISO_EXIT"

echo "=== 回传 ISO 到 Windows ==="
cp -f build/fhos.iso /mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos-v8.iso 2>/dev/null && echo "回传成功" || echo "回传失败"
ls -lh /mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos-v8.iso 2>/dev/null

echo "安装完成"
