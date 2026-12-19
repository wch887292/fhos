#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# fhos 内置豆包 AI 助手（网页版快捷方式）：桌面图标点击用 Firefox 打开 doubao.com
# 零依赖、不增大 ISO、不碰输入法框架。增量安装，重打 ISO。
set -euo pipefail
cd /root/fhos-build
R="build/rootfs"
OUT="/mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos-v8.iso"

echo "==> [0/5] 清理 bind mount"
for p in dev proc sys; do mountpoint -q "${R}/${p}" 2>/dev/null && umount -l "${R}/${p}" 2>/dev/null || true; done

echo "==> [1/5] 写豆包 AI 桌面图标"
DESKTOP="${R}/root/Desktop"
ICONS="${R}/root/.config/xfce4/xfdesktop/icons"
mkdir -p "${DESKTOP}" "${ICONS}"

cat > "${DESKTOP}/doubao.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=豆包 AI
Name[en]=Doubao AI
Comment=豆包 AI 助手（网页版，登录后可对话）
Exec=firefox-esr https://www.doubao.com/
Icon=web-browser
Terminal=false
Categories=Network;
StartupNotify=true
EOF
cp "${DESKTOP}/doubao.desktop" "${ICONS}/doubao.desktop"
chmod +x "${DESKTOP}/doubao.desktop" "${ICONS}/doubao.desktop"
echo "  + 豆包 AI 桌面图标已写入"

echo "==> [2/5] 写命令行启动器 fhos-doubao（终端也能打开）"
cat > "${R}/usr/local/bin/fhos-doubao" <<'EOF'
#!/bin/bash
# 打开豆包 AI 助手（网页版）
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
firefox-esr https://www.doubao.com/ >/dev/null 2>&1 &
echo "豆包 AI 已在浏览器打开：https://www.doubao.com/"
EOF
chmod +x "${R}/usr/local/bin/fhos-doubao"
echo "  + /usr/local/bin/fhos-doubao"

echo "==> [3/5] 核验"
echo "  --- Firefox 是否存在 ---"
[ -x "${R}/usr/bin/firefox-esr" ] && echo "    OK  firefox-esr" || echo "    MISS firefox-esr（需先装）"
echo "  --- 桌面图标 ---"
ls -l "${DESKTOP}/doubao.desktop"
echo "  --- 命令行启动器 ---"
ls -l "${R}/usr/local/bin/fhos-doubao"

echo "==> [4/5] 卸载 bind mount"
for p in dev proc sys; do mountpoint -q "${R}/${p}" 2>/dev/null && umount -l "${R}/${p}" 2>/dev/null || true; done
for p in dev proc sys; do mountpoint -q "${R}/${p}" 2>/dev/null && umount -lf "${R}/${p}" 2>/dev/null || true; done

echo "==> [5/5] 重打 ISO + 回传"
bash scripts/build-iso.sh
cp build/fhos.iso "${OUT}"
ls -lh "${OUT}"
echo "==> 完成：fhos-v8.iso（内置豆包 AI 网页快捷方式）"
