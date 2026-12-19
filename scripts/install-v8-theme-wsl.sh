#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# fhos v8：原生中文现代桌面主题（参考 Lingmo 体验，保留 Debian bookworm + Xfce 稳定底座）
# 增量改造：修 zh_CN locale 生成 + 桌面会话中文环境变量 + Lingmo 风格壁纸
#           + Papirus 图标 + Greybird 主题 + Whisker 开始菜单 + 底部任务栏 + ibus 输入法
# 在 WSL Ubuntu-22.04 下以 root 运行：wsl -d Ubuntu-22.04 -u root bash <本脚本>
set -euo pipefail
cd /root/fhos-build

ROOTFS="build/rootfs"
OUT_ISO="/mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos-v8.iso"

echo "==> [0/8] 清理残留 bind mount + 污染目录"
for p in dev proc sys; do
    mountpoint -q "${ROOTFS}/${p}" 2>/dev/null && umount -l "${ROOTFS}/${p}" 2>/dev/null || true
done
for d in proc sys dev; do
    cnt=$(ls -A "${ROOTFS}/${d}" 2>/dev/null | wc -l)
    if [ "${cnt:-0}" -gt 5 ]; then
        echo "    清理被污染的 /${d}..."
        rm -rf "${ROOTFS}/${d}"; mkdir -p "${ROOTFS}/${d}"
    fi
done
echo "    清理完成"

echo "==> [1/8] chroot 安装现代桌面资源（图标/主题/开始菜单/字体）"
mount --bind /proc "${ROOTFS}/proc"
mount --bind /dev  "${ROOTFS}/dev"
mount --bind /sys  "${ROOTFS}/sys" 2>/dev/null || true
chroot "${ROOTFS}" /bin/bash <<'CHROOT'
set -e
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
for pkg in xfce4-whiskermenu-plugin papirus-icon-theme greybird-gtk-theme \
           fonts-noto-cjk fonts-noto-cjk-extra ibus ibus-libpinyin; do
    apt-get install -y --no-install-recommends "$pkg" 2>/dev/null \
        && echo "    OK   $pkg" || echo "    SKIP $pkg"
done

echo "  === 关键修复：真正生成 zh_CN.UTF-8 locale ==="
# 去重 locale.gen，确保 zh_CN 行存在且未注释
grep -q '^zh_CN.UTF-8' /etc/locale.gen 2>/dev/null || echo 'zh_CN.UTF-8 UTF-8' >> /etc/locale.gen
sed -i '/^#.*zh_CN.UTF-8/s/^# *//' /etc/locale.gen
awk '!seen[$0]++' /etc/locale.gen > /tmp/lg && mv /tmp/lg /etc/locale.gen
# 用 localedef 强制生成（不依赖 locale-gen 的路径问题）
localedef -i zh_CN -f UTF-8 zh_CN.UTF-8 2>/dev/null \
    && echo "    localedef zh_CN.UTF-8 OK" || echo "    localedef 跳过（可能已生成）"
/usr/sbin/locale-gen 2>/dev/null || true
echo "  --- locale 核验 ---"
if [ -d /usr/lib/locale/zh_CN.utf8 ]; then
    echo "    OK  /usr/lib/locale/zh_CN.utf8 已生成"
else
    echo "    !!  zh_CN.utf8 仍未生成，尝试 localedef --force"
    localedef --force -i zh_CN -f UTF-8 /usr/lib/locale/zh_CN.utf8 2>/dev/null || true
fi
CHROOT

echo "==> [2/8] 生成 Lingmo 风格壁纸（python3 纯标准库写 PNG）"
mkdir -p "${ROOTFS}/usr/share/backgrounds"
python3 - <<'PYEOF'
import zlib, struct
W, H = 1920, 1080
BG = "/root/fhos-build/build/rootfs/usr/share/backgrounds/fhos-lingmo.png"
def lerp(a, b, t): return a + (b - a) * t
# Lingmo 风格：深空蓝 -> 青蓝对角渐变 + 柔和光晕圆
c0 = (12, 30, 66)     # 深蓝
c1 = (28, 104, 150)   # 青蓝
c2 = (94, 196, 210)   # 亮青（光晕）
glows = [(1380, 300, 520, 0.55), (360, 820, 420, 0.35), (1650, 900, 300, 0.25)]
rows = []
for y in range(H):
    row = bytearray()
    ty = y / H
    for x in range(W):
        t = (x / W) * 0.45 + ty * 0.55
        r = lerp(c0[0], c1[0], t); g = lerp(c0[1], c1[1], t); b = lerp(c0[2], c1[2], t)
        for gx, gy, gr, ga in glows:
            dx, dy = x - gx, y - gy
            d2 = dx * dx + dy * dy
            if d2 < gr * gr:
                f = (1.0 - (d2 ** 0.5) / gr) * ga
                r = lerp(r, c2[0], f); g = lerp(g, c2[1], f); b = lerp(b, c2[2], f)
        row += bytes((int(r) & 255, int(g) & 255, int(b) & 255))
    rows.append(b'\x00' + bytes(row))
raw = b''.join(rows)
def chunk(tag, data):
    return struct.pack('>I', len(data)) + tag + data + struct.pack('>I', zlib.crc32(tag + data) & 0xffffffff)
png  = b'\x89PNG\r\n\x1a\n'
png += chunk(b'IHDR', struct.pack('>IIBBBBB', W, H, 8, 2, 0, 0, 0))
png += chunk(b'IDAT', zlib.compress(raw, 6))
png += chunk(b'IEND', b'')
open(BG, 'wb').write(png)
print("    壁纸已生成:", BG, len(png), "bytes")
PYEOF

echo "==> [3/8] 桌面会话中文环境变量（systemd service 注入 LANG/LANGUAGE）"
SVC="${ROOTFS}/etc/systemd/system/fhos-desktop.service"
cat > "${SVC}" <<'EOF'
[Unit]
Description=fhos desktop (Xfce4 + ibus 中文桌面)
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
ExecStart=/bin/sh -c 'LANG=zh_CN.UTF-8 LANGUAGE=zh_CN:zh LC_ALL=zh_CN.UTF-8; export LANG LANGUAGE LC_ALL; ibus-daemon -drx 2>/dev/null || true; sleep 1; /usr/bin/Xorg :0 vt7 -background none -nolisten tcp -noreset & sleep 3; exec /usr/bin/xfce4-session'
Restart=no

[Install]
WantedBy=multi-user.target
EOF
ln -sf /etc/systemd/system/fhos-desktop.service \
    "${ROOTFS}/etc/systemd/system/multi-user.target.wants/fhos-desktop.service"

# profile/lightdm 全局中文环境
cat > "${ROOTFS}/etc/profile.d/ibus.sh" <<'EOF'
export LANG=zh_CN.UTF-8
export LANGUAGE=zh_CN:zh
export LC_ALL=zh_CN.UTF-8
export GTK_IM_MODULE=ibus
export QT_IM_MODULE=ibus
export XMODIFIERS=@im=ibus
EOF
rm -f "${ROOTFS}/etc/profile.d/fcitx5.sh" 2>/dev/null || true
cat > "${ROOTFS}/etc/default/locale" <<'EOF'
LANG=zh_CN.UTF-8
LANGUAGE=zh_CN:zh
LC_ALL=zh_CN.UTF-8
EOF
echo "    + systemd service + profile.d + /etc/default/locale 已中文化"

echo "==> [4/8] Xfce xfconf 配置（壁纸/Papirus 图标/Greybird 主题/底部任务栏/Whisker）"
XCONF="${ROOTFS}/root/.config/xfce4/xfconf/xfce-perchannel-xml"
mkdir -p "${XCONF}"

cat > "${XCONF}/xfce4-desktop.xml" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<channel name="xfce4-desktop" version="1.0">
  <property name="backdrop" type="empty">
    <property name="screen0" type="empty">
      <property name="monitor0" type="empty">
        <property name="image-style" type="int" value="5"/>
        <property name="image-path" type="string" value="/usr/share/backgrounds/fhos-lingmo.png"/>
        <property name="last-image" type="string" value="/usr/share/backgrounds/fhos-lingmo.png"/>
        <property name="color-style" type="int" value="0"/>
      </property>
    </property>
  </property>
  <property name="desktop-icons" type="empty">
    <property name="style" type="int" value="0"/>
    <property name="file-icons" type="empty">
      <property name="show-home" type="bool" value="false"/>
      <property name="show-filesystem" type="bool" value="false"/>
      <property name="show-trash" type="bool" value="true"/>
      <property name="show-removable" type="bool" value="false"/>
    </property>
  </property>
</channel>
EOF

cat > "${XCONF}/xsettings.xml" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<channel name="xsettings" version="1.0">
  <property name="Net" type="empty">
    <property name="ThemeName" type="string" value="Greybird"/>
    <property name="IconThemeName" type="string" value="Papirus"/>
    <property name="FontName" type="string" value="Noto Sans CJK SC 10"/>
  </property>
  <property name="Gtk" type="empty">
    <property name="FontName" type="string" value="Noto Sans CJK SC 10"/>
    <property name="ColorScheme" type="string" value="default"/>
  </property>
</channel>
EOF

cat > "${XCONF}/xfwm4.xml" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<channel name="xfwm4" version="1.0">
  <property name="general" type="empty">
    <property name="theme" type="string" value="Greybird"/>
    <property name="title_font" type="string" value="Noto Sans CJK SC Bold 10"/>
    <property name="show_window_title" type="bool" value="true"/>
    <property name="button_layout" type="string" value="O|HMC"/>
  </property>
</channel>
EOF

# 底部任务栏：Whisker 开始菜单 + 任务列表 + 系统托盘 + 时钟 + 显示桌面
cat > "${XCONF}/xfce4-panel.xml" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<channel name="xfce4-panel" version="1.0">
  <property name="panels" type="uint" value="1">
    <property name="panel-1" type="empty">
      <property name="position" type="string" value="p=6;x=0;y=0"/>
      <property name="length" type="uint" value="100"/>
      <property name="position-locked" type="bool" value="true"/>
      <property name="size" type="uint" value="42"/>
      <property name="icon-size" type="uint" value="22"/>
      <property name="background-style" type="uint" value="0"/>
      <property name="plugin-ids" type="array">
        <value type="int" value="1"/>
        <value type="int" value="2"/>
        <value type="int" value="3"/>
        <value type="int" value="4"/>
        <value type="int" value="5"/>
        <value type="int" value="6"/>
        <value type="int" value="7"/>
      </property>
    </property>
  </property>
  <property name="plugins" type="empty">
    <property name="plugin-1" type="string" value="whiskermenu">
      <property name="button-title" type="string" value="开始"/>
    </property>
    <property name="plugin-2" type="string" value="tasklist"/>
    <property name="plugin-3" type="string" value="separator">
      <property name="style" type="uint" value="0"/>
      <property name="expand" type="bool" value="true"/>
    </property>
    <property name="plugin-4" type="string" value="systray"/>
    <property name="plugin-5" type="string" value="clock">
      <property name="digital-format" type="string" value="%H:%M"/>
    </property>
    <property name="plugin-6" type="string" value="showdesktop"/>
    <property name="plugin-7" type="string" value="actions"/>
  </property>
</channel>
EOF
echo "    + xfconf 壁纸/图标/主题/面板配置写入"

echo "==> [5/8] 桌面图标（中文名，拷到 /root/Desktop 供 xfdesktop 显示）"
ICONS="${ROOTFS}/root/.config/xfce4/xfdesktop/icons"
DESKTOP="${ROOTFS}/root/Desktop"
mkdir -p "${ICONS}" "${DESKTOP}"
# 复用已有图标文件，补齐缺失的，然后同步到 Desktop
cat > "${ICONS}/computer.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=我的电脑
Name[en]=My Computer
Comment=文件管理器
Exec=thunar
Icon=computer
Categories=System;
EOF
cat > "${ICONS}/browser.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=fhos 浏览器
Name[en]=fhos Browser
Comment=Firefox ESR
Exec=firefox-esr
Icon=web-browser
Categories=Network;
EOF
cat > "${ICONS}/terminal.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=终端
Name[en]=Terminal
Comment=Xfce 终端
Exec=xfce4-terminal
Icon=utilities-terminal
Categories=Utility;
EOF
cat > "${ICONS}/doctor.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=fhos 体检
Name[en]=fhos Doctor
Comment=fhos doctor 五维自检
Exec=xfce4-terminal -e "fhos doctor; echo; read -p '按回车关闭'"
Icon=utilities-system-monitor
Categories=Utility;
EOF
cat > "${ICONS}/wine.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Wine 终端
Name[en]=Wine Terminal
Comment=运行 Windows 程序
Exec=xfce4-terminal -e "wine cmd"
Icon=application-x-executable
Categories=Utility;
EOF
cat > "${ICONS}/harmony.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=fhos 鸿蒙查看
Name[en]=fhos Harmony
Comment=HAP 解析器
Exec=xfce4-terminal -e "fhos-harmony; echo; read -p '按回车关闭'"
Icon=utilities-system-monitor
Categories=Utility;
EOF
cat > "${ICONS}/mac-remote.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Mac 远程
Name[en]=Mac Remote
Comment=Remmina 远程桌面
Exec=remmina
Icon=accessories-remote-desktop
Categories=Utility;
EOF
cat > "${ICONS}/fhos-bridge.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=fhos 桥接
Name[en]=fhos Bridge
Comment=Mac 远程桥接工具
Exec=xfce4-terminal -e "fhos-mac-bridge"
Icon=accessories-dictionary
Categories=Utility;
EOF
cp "${ICONS}"/*.desktop "${DESKTOP}/" 2>/dev/null || true
chmod +x "${DESKTOP}"/*.desktop 2>/dev/null || true
echo "    + 桌面图标 $(ls "${DESKTOP}"/*.desktop 2>/dev/null | wc -l) 个"

echo "==> [6/8] ibus 拼音默认引擎 + 自启"
mkdir -p "${ROOTFS}/root/.config/ibus"
cat > "${ROOTFS}/root/.config/ibus/bus.conf" <<'EOF'
[engine]
default=libpinyin
EOF
cat > "${ROOTFS}/etc/xdg/autostart/fhos-ibus.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=IBus 中文输入法
Exec=ibus-daemon -drx
X-GNOME-Autostart-enabled=true
EOF
echo "    + ibus 自启 + libpinyin 默认引擎"

echo "==> [7/8] 核验"
echo "  --- zh_CN locale ---"
[ -d "${ROOTFS}/usr/lib/locale/zh_CN.utf8" ] && echo "    OK  zh_CN.utf8 已生成" || echo "    !!  zh_CN.utf8 缺失"
echo "  --- 壁纸 ---"
ls -lh "${ROOTFS}/usr/share/backgrounds/fhos-lingmo.png" 2>/dev/null || echo "    !!  壁纸缺失"
echo "  --- 主题资源 ---"
for t in Papirus Greybird; do
    [ -d "${ROOTFS}/usr/share/icons/${t}" ] && echo "    OK  icons/${t}" || echo "    MISS icons/${t}"
done
[ -d "${ROOTFS}/usr/share/themes/Greybird" ] && echo "    OK  themes/Greybird" || echo "    MISS themes/Greybird"
echo "  --- Whisker 插件 ---"
find "${ROOTFS}/usr/lib" -name "*whiskermenu*.so" 2>/dev/null | head -1 | grep -q . && echo "    OK  Whisker 插件" || echo "    MISS Whisker 插件"
echo "  --- 桌面 service 中文环境 ---"
grep -E "LANG|LANGUAGE" "${SVC}" | head -3
echo "  --- Xfce 中文翻译 mo 计数 ---"
find "${ROOTFS}/usr/share/locale/zh_CN" -name "*.mo" 2>/dev/null | wc -l
echo "  --- 六组件 ---"
for b in fhos fhos-pkg fhos-win fhos-harmony fhos-kernel fhos-desktop; do
    [ -x "${ROOTFS}/usr/local/bin/${b}" ] && echo "    OK  ${b}" || echo "    MISS ${b}"
done

echo "==> [8/8] 卸载 bind mount + 重打 ISO + 回传 Windows"
for p in dev proc sys; do
    mountpoint -q "${ROOTFS}/${p}" 2>/dev/null && umount -l "${ROOTFS}/${p}" 2>/dev/null || true
done
for p in dev proc sys; do
    if mountpoint -q "${ROOTFS}/${p}" 2>/dev/null; then
        echo "    强制卸载 ${p}"; umount -lf "${ROOTFS}/${p}" 2>/dev/null || true
    fi
done
echo "    bind mount 全部卸载"

bash scripts/build-iso.sh
cp build/fhos.iso "${OUT_ISO}"
ls -lh "${OUT_ISO}"
echo "==> 全部完成：fhos-v8.iso（原生中文现代桌面主题）已回传 Windows"
