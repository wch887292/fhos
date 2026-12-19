#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# fhos v8 面板回退：删除会被 migrate 搞坏的用户级手写 xfconf，改用 Xfce 内置默认面板；
# 壁纸/主题/图标改走系统级 /etc/xdg 默认配置（不经过 migrate），保留中文/ibus/壁纸文件。
set -euo pipefail
cd /root/fhos-build
R="build/rootfs"
OUT="/mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos-v8.iso"

echo "==> [0/6] 清理 bind mount"
for p in dev proc sys; do mountpoint -q "${R}/${p}" 2>/dev/null && umount -l "${R}/${p}" 2>/dev/null || true; done

echo "==> [1/6] 删除用户级手写 xfconf（元凶：会被 xfce4-panel-migrate 改写导致面板丢失）"
UXF="${R}/root/.config/xfce4/xfconf/xfce-perchannel-xml"
rm -f "${UXF}/xfce4-panel.xml" "${UXF}/xfce4-desktop.xml" "${UXF}/xfwm4.xml" "${UXF}/xsettings.xml"
echo "  已删用户级 4 个 XML，Xfce 将用内置默认面板"
# 确保没有残留的 migrate 标记
rm -rf "${R}/root/.config/xfce4/xfconf/xfce-perchannel-xml/xfce4-panel.xml" 2>/dev/null || true

echo "==> [2/6] 系统级默认配置：壁纸 + 主题（/etc/xdg，不经过 migrate）"
SYSXF="${R}/etc/xdg/xfce4/xfconf/xfce-perchannel-xml"
mkdir -p "${SYSXF}"

cat > "${SYSXF}/xfce4-desktop.xml" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<channel name="xfce4-desktop" version="1.0">
  <property name="backdrop" type="empty">
    <property name="screen0" type="empty">
      <property name="monitor0" type="empty">
        <property name="image-style" type="int" value="5"/>
        <property name="image-path" type="string" value="/usr/share/backgrounds/fhos-lingmo.png"/>
        <property name="last-image" type="string" value="/usr/share/backgrounds/fhos-lingmo.png"/>
      </property>
    </property>
  </property>
</channel>
EOF

cat > "${SYSXF}/xsettings.xml" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<channel name="xsettings" version="1.0">
  <property name="Net" type="empty">
    <property name="ThemeName" type="string" value="Greybird"/>
    <property name="IconThemeName" type="string" value="Papirus"/>
    <property name="FontName" type="string" value="Noto Sans CJK SC 10"/>
  </property>
  <property name="Gtk" type="empty">
    <property name="FontName" type="string" value="Noto Sans CJK SC 10"/>
  </property>
</channel>
EOF
echo "  + 系统级壁纸/主题配置写入"

echo "==> [3/6] 确认 service 是干净写法（无 export 前缀）"
if grep -q 'export LC_ALL' "${R}/etc/systemd/system/fhos-desktop.service"; then
    cat > "${R}/etc/systemd/system/fhos-desktop.service" <<'EOF'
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
ExecStart=/bin/sh -c 'ibus-daemon -drx 2>/dev/null || true; sleep 1; /usr/bin/Xorg :0 vt7 -background none -nolisten tcp -noreset & sleep 3; exec /usr/bin/xfce4-session'
Restart=no

[Install]
WantedBy=multi-user.target
EOF
    echo "  + service 已重写为干净写法"
else
    echo "  service 已是干净写法"
fi

echo "==> [4/6] 卸载 bind mount"
for p in dev proc sys; do mountpoint -q "${R}/${p}" 2>/dev/null && umount -l "${R}/${p}" 2>/dev/null || true; done
for p in dev proc sys; do mountpoint -q "${R}/${p}" 2>/dev/null && umount -lf "${R}/${p}" 2>/dev/null || true; done
echo "  已全部卸载"

echo "==> [5/6] 核验"
echo "  --- 用户级 xfconf（应为空）---"
ls -la "${UXF}/" 2>/dev/null
echo "  --- 系统级壁纸/主题 ---"
ls -l "${SYSXF}/xfce4-desktop.xml" "${SYSXF}/xsettings.xml" 2>/dev/null
echo "  --- locale ---"
chroot "${R}" /bin/bash -c 'locale -a 2>/dev/null | grep -i "^zh_CN" | head -2' || true

echo "==> [6/6] 重打 ISO + 回传"
bash scripts/build-iso.sh
cp build/fhos.iso "${OUT}"
ls -lh "${OUT}"
echo "==> 完成：fhos-v8.iso（面板回退默认，壁纸/中文/ibus 保留）"
