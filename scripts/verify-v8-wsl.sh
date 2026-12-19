#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# fhos v8 ISO 内容核验（直接从 squashfs 提取关键文件，不挂载 rootfs）
set -uo pipefail
cd /root/fhos-build
ISO="build/fhos.iso"
SQ="build/iso-tree/live/filesystem.squashfs"
PASS=0; FAIL=0
ok(){ echo "    [PASS] $1"; PASS=$((PASS+1)); }
ng(){ echo "    [FAIL] $1"; FAIL=$((FAIL+1)); }

echo "=== 0. ISO 文件 ==="
ls -lh "${ISO}" 2>/dev/null && ok "ISO 存在" || ng "ISO 缺失"

echo "=== 1. squashfs 关键文件列表 ==="
if [ ! -f "${SQ}" ]; then ng "squashfs 缺失"; exit 1; fi
LIST=$(mktemp)
unsquashfs -l "${SQ}" > "${LIST}" 2>/dev/null
echo "    squashfs 条目数: $(wc -l < "${LIST}")"

check(){ # $1=说明 $2=grep模式
    if grep -qE "$2" "${LIST}"; then ok "$1"; else ng "$1"; fi
}
echo "--- locale ---"
check "zh_CN.utf8 locale 已生成" "zh_CN.utf8"
echo "--- 壁纸 ---"
check "Lingmo 壁纸存在" "fhos-lingmo.png"
echo "--- 图标主题 ---"
check "Papirus 图标主题" "icons/Papirus"
echo "--- GTK 主题 ---"
check "Greybird 主题" "themes/Greybird"
echo "--- Whisker 开始菜单插件 ---"
check "Whisker 插件 .so" "whiskermenu.*\.so"
echo "--- Xfce 中文翻译 mo ---"
check "xfce4-panel 中文翻译" "zh_CN/LC_MESSAGES/xfce4-panel.mo"
echo "--- xfconf 配置 ---"
check "壁纸配置 xfce4-desktop.xml" "xfce4-desktop.xml"
check "面板配置 xfce4-panel.xml" "xfce4-panel.xml"
check "图标主题配置 xsettings.xml" "xsettings.xml"
echo "--- 桌面图标 ---"
check "桌面图标 computer.desktop" "Desktop/computer.desktop"
check "桌面图标 browser.desktop" "Desktop/browser.desktop"
echo "--- ibus 输入法 ---"
check "ibus libpinyin 引擎" "ibus-libpinyin"
echo "--- 六组件 ---"
for b in fhos fhos-pkg fhos-win fhos-harmony fhos-kernel fhos-desktop; do
    check "组件 $b" "usr/local/bin/$b$"
done

echo "=== 2. 污染检查（/proc /sys /dev 不应有宿主内容） ==="
PROC_CNT=$(grep -cE "squashfs-root/proc/[0-9]" "${LIST}" 2>/dev/null)
PROC_CNT=${PROC_CNT:-0}
if [ "${PROC_CNT}" -eq 0 ]; then ok "无宿主 /proc 进程污染"; else ng "发现 ${PROC_CNT} 条 /proc 污染"; fi

echo "=== 3. 提取核对文件内容 ==="
echo "--- 桌面 service 中文环境 ---"
if unsquashfs -cat "${SQ}" etc/systemd/system/fhos-desktop.service 2>/dev/null | grep -q "LANGUAGE=zh_CN"; then
    ok "service 注入 LANGUAGE=zh_CN"
    unsquashfs -cat "${SQ}" etc/systemd/system/fhos-desktop.service 2>/dev/null | grep -E "Environment=(LANG|LANGUAGE)"
else ng "service 未注入中文环境"; fi
echo "--- 面板开始菜单按钮 ---"
if unsquashfs -cat "${SQ}" root/.config/xfce4/xfconf/xfce-perchannel-xml/xfce4-panel.xml 2>/dev/null | grep -q 'button-title.*开始'; then
    ok "Whisker 按钮=开始"; else ng "面板按钮未中文化"; fi
echo "--- 系统 locale ---"
unsquashfs -cat "${SQ}" etc/default/locale 2>/dev/null

echo "=== 4. GRUB 菜单 ==="
xorriso -indev "${ISO}" -eltorito 2>/dev/null | head -5 || true

rm -f "${LIST}"
echo ""
echo "================================"
echo " 核验结果: PASS=${PASS}  FAIL=${FAIL}"
echo "================================"
[ "${FAIL}" -eq 0 ] && echo "==> v8 ISO 全部核验通过" || echo "==> 存在 FAIL 项，需排查"
