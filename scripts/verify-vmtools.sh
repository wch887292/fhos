#!/bin/bash
# 核验 open-vm-tools 已进 fhos-v8.iso 的 squashfs
# 作者：晋江市虹启智信息咨询工作室 / 飞扬研发中心 / 负责人 吴赐虹
set -u
cd /root/fhos-build
SQ="build/iso-tree/live/filesystem.squashfs"
[ -f "$SQ" ] || { echo "FATAL: 找不到 squashfs"; exit 1; }

PASS=0; FAIL=0
ok()  { echo "PASS $*"; PASS=$((PASS+1)); }
ng()  { echo "FAIL $*"; FAIL=$((FAIL+1)); }

# 先写文件再 grep（避免 SIGPIPE 截断误判）
LIST="./.sq-vmtools-list.tmp"
unsquashfs -l "$SQ" > "$LIST" 2>/dev/null
LINES=$(wc -l < "$LIST")
echo "squashfs 条目总数: $LINES"
echo ""

echo "=== 1. 核心二进制 ==="
grep -qE "usr/bin/vmtoolsd" "$LIST" && ok "vmtoolsd 主程序" || ng "vmtoolsd 缺失"
grep -qE "usr/bin/vmware-user-suid-wrapper" "$LIST" && ok "vmware-user-suid-wrapper" || ng "suid-wrapper 缺失"
grep -qE "usr/bin/vmware-hgfsclient" "$LIST" && ok "vmware-hgfsclient(共享文件夹查询)" || ng "hgfsclient 缺失"

echo "=== 2. vmusr 用户级插件（剪贴板核心）==="
grep -qE "plugins/vmusr" "$LIST" && ok "vmusr 插件目录存在" || ng "vmusr 插件缺失"
grep -qE "libdndcp" "$LIST" && ok "libdndcp(复制粘贴+拖拽)" || ng "dndcp 插件缺失"
grep -qE "libdesktopEvents" "$LIST" && ok "libdesktopEvents(桌面事件)" || ng "desktopEvents 插件缺失"
grep -qE "libresolutionSet" "$LIST" && ok "libresolutionSet(分辨率自适应)" || ng "resolutionSet 插件缺失"

echo "=== 3. 自启项（vmusr 代理挂进 X 会话）==="
grep -qiE "autostart.*(vmtoolsd|vmware-user|vmusr)" "$LIST" && ok "X 会话自启项存在" || ng "无 vmusr 自启项"

echo "=== 4. systemd 核心服务 ==="
grep -qE "systemd/system/open-vm-tools.service" "$LIST" && ok "open-vm-tools.service" || ng "service 缺失"
grep -qE "multi-user.target.wants/open-vm-tools" "$LIST" && ok "服务已启用(wants 链)" || ng "服务未启用"

echo "=== 5. VMware 显卡驱动（分辨率自适应）==="
grep -qE "vmware_drv.so" "$LIST" && ok "vmware 显卡驱动" || ng "显卡驱动缺失"
# 注: xserver-xorg-input-vmmouse 在 Debian bookworm 已移除(上游放弃)，鼠标由 evdev/libinput 处理，预期无此包
grep -qE "xserver-xorg-input-vmmouse|vmmouse_drv.so" "$LIST" \
    && echo "PASS vmmouse 存在(意外)" \
    || echo "SKIP vmmouse 预期缺失(bookworm 移除, evdev 接管)"

echo "=== 6. 共享文件夹 HGFS 支持 ==="
grep -qE "vmhgfs-fuse|libhgfs" "$LIST" && ok "HGFS 共享文件夹组件" || ng "HGFS 组件缺失"

echo "=== 7. 既有能力未破坏 ==="
grep -qE "usr/local/bin/fhos$" "$LIST" && ok "fhos 主程序" || ng "fhos 主程序丢失"
grep -qE "usr/bin/fcitx$" "$LIST" && ok "Fcitx4+搜狗框架" || ng "Fcitx 缺失"
grep -qE "opt/sogoupinyin" "$LIST" && ok "搜狗本体" || ng "搜狗丢失"
grep -qE "usr/bin/calamares" "$LIST" && ok "Calamares 安装器" || ng "Calamares 丢失"
grep -qE "usr/bin/firefox-esr" "$LIST" && ok "Firefox" || ng "Firefox 丢失"
grep -qE "locale/zh_CN" "$LIST" && ok "zh_CN locale" || ng "locale 丢失"

echo "=== 8. /proc 污染检查 ==="
PROC_CNT=$(grep -cE "squashfs-root/proc/[0-9]+/" "$LIST")
[ "$PROC_CNT" -eq 0 ] && ok "零 /proc 污染" || ng "发现 $PROC_CNT 条 /proc 污染"
rm -f "$LIST"

echo ""
echo "========================================"
echo "结果: PASS=$PASS FAIL=$FAIL"
[ "$FAIL" -eq 0 ] && echo "全部通过" || echo "存在失败项"
