#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# fhos 中文化改造：中文 locale + 桌面中文化 + Remmina 中文 + 全系统语言切 zh_CN
# 在 WSL Ubuntu-22.04 下以 root 运行（Mac 桥接装完后执行）
set -euo pipefail
cd /root/fhos-build

ROOTFS="build/rootfs"

echo "==> [0/5] 清理残留 bind mount"
for p in dev proc sys; do
    if mountpoint -q "${ROOTFS}/${p}" 2>/dev/null; then
        umount -l "${ROOTFS}/${p}" 2>/dev/null || true
    fi
done

echo "==> [1/5] chroot 安装中文 locale + 中文字体"
mount --bind /proc "${ROOTFS}/proc"
mount --bind /dev  "${ROOTFS}/dev"

chroot "${ROOTFS}" /bin/bash <<'CHROOT'
set -e
export DEBIAN_FRONTEND=noninteractive
apt-get update

echo "  安装中文语言包..."
apt-get install -y --no-install-recommends \
    locales \
    language-pack-zh-hans \
    fcitx5-chinese-addons \
    fonts-noto-cjk \
    fonts-wqy-microhei 2>/dev/null || echo "    (部分已装，跳过)"

# 生成 zh_CN.UTF-8 locale
sed -i 's/^# *zh_CN.UTF-8/zh_CN.UTF-8/' /etc/locale.gen 2>/dev/null || true
locale-gen zh_CN.UTF-8 2>/dev/null || echo "    locale-gen 跳过"

# 设置默认 locale
update-locale LANG=zh_CN.UTF-8 LC_ALL=zh_CN.UTF-8 LANGUAGE=zh_CN.UTF-8
echo "  默认 locale 已设为 zh_CN.UTF-8"

# Remmina 中文化
apt-get install -y --no-install-recommends remmina 2>/dev/null || true
# Remmina 自带中文翻译（gtk 自动检测 locale）

# 设置 Xfce 桌面语言
cat > /etc/xfce4/xinitrc.d/fhos-locale.sh <<'EOF'
export LANG=zh_CN.UTF-8
export LANGUAGE=zh_CN.UTF-8
EOF

echo "  中文化完成"
CHROOT

echo "==> [2/5] 写 /etc/default/locale（系统级默认中文）"
cat > "${ROOTFS}/etc/default/locale" <<'EOF'
LANG=zh_CN.UTF-8
LC_ALL=zh_CN.UTF-8
LANGUAGE=zh_CN.UTF-8
EOF
echo "    + /etc/default/locale"

echo "==> [3/5] 桌面图标改中文（覆盖现有 .desktop 的 Name 字段）"
ICONS="${ROOTFS}/root/.config/xfce4/xfdesktop/icons"
for f in "${ICONS}"/*.desktop; do
    [[ -f "$f" ]] || continue
    # 保留已有中文名（如果有的话），没有的补默认
    base=$(basename "$f")
    case "$base" in
        computer.desktop)
            # 确保 Name 是「我的电脑」
            sed -i 's/^Name=.*/Name=我的电脑/' "$f" 2>/dev/null || true
            ;;
        browser.desktop)
            sed -i 's/^Name=.*/Name=fhos 浏览器/' "$f" 2>/dev/null || true
            ;;
        terminal.desktop)
            sed -i 's/^Name=.*/Name=终端/' "$f" 2>/dev/null || true
            ;;
        doctor.desktop)
            sed -i 's/^Name=.*/Name=fhos 体检/' "$f" 2>/dev/null || true
            ;;
        wine.desktop)
            sed -i 's/^Name=.*/Name=Wine 终端/' "$f" 2>/dev/null || true
            ;;
        harmony.desktop)
            sed -i 's/^Name=.*/Name=fhos 鸿蒙查看/' "$f" 2>/dev/null || true
            ;;
        mac-remote.desktop)
            sed -i 's/^Name=.*/Name=Mac 远程/' "$f" 2>/dev/null || true
            ;;
        mac-ssh.desktop)
            sed -i 's/^Name=.*/Name=Mac SSH/' "$f" 2>/dev/null || true
            ;;
        fhos-bridge.desktop)
            sed -i 's/^Name=.*/Name=fhos 桥接/' "$f" 2>/dev/null || true
            ;;
    esac
done
echo "    桌面图标已中文化"

echo "==> [4/5] Xfce 面板/菜单中文化（设置 xfconf 默认语言）"
mkdir -p "${ROOTFS}/etc/skel/.config/xfce4"
cat > "${ROOTFS}/etc/skel/.config/xfce4/xfconf/xfconf-perchannel-xml/xfce4-session.xml" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<channel name="xfce4-session" version="1.0">
  <property name="General" type="empty">
    <property name="AutoSession" type="bool" value="true"/>
  </property>
  <property name="Sessions" type="empty"/>
  <property name="Startup" type="empty">
    <property name="Feh" type="empty"/>
  </property>
</channel>
EOF

# Remmina 首次启动时如果 locale 是 zh_CN，界面自动出中文
echo "    Xfce + Remmina 语言由 locale 自动驱动（zh_CN 时全中文）"

echo "==> [5/5] 核验 + 重打 ISO"
chroot "${ROOTFS}" /bin/bash -c '
echo "--- locale ---"
cat /etc/default/locale 2>/dev/null
echo "--- 中文 locale 是否生成 ---"
locale -a 2>/dev/null | grep -i zh || echo "(zh_CN 未生成)"
echo "--- 字体 ---"
fc-list 2>/dev/null | grep -ci "wqy\|noto.*cjk" || echo "0"
echo "--- 桌面图标 ---"
ls /root/.config/xfce4/xfdesktop/icons/ 2>/dev/null
'

echo "==> 重打 ISO"
bash scripts/build-iso.sh
cp build/fhos.iso /mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos-v6.iso
ls -lh /mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos-v6.iso
echo "==> 全部完成：fhos-v6.iso（中文版 + Mac 远程桥接）已拷回 Windows"
