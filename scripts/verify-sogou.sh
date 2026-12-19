#!/bin/bash
# 核验搜狗输入法是否真正落进 fhos ISO（squashfs 内真实内容）
# 作者：晋江市虹启智信息咨询工作室 / 飞扬研发中心 / 负责人 吴赐虹
set -u
cd /root/fhos-build || exit 1
SQ=build/iso-tree/live/filesystem.squashfs
PASS=0; FAIL=0
ok(){ echo "  [PASS] $1"; PASS=$((PASS+1)); }
ng(){ echo "  [FAIL] $1"; FAIL=$((FAIL+1)); }

echo "========== 搜狗输入法核验 =========="
LIST=./.verify-sogou-list.tmp
unsquashfs -l "$SQ" > "$LIST" 2>/dev/null

echo "--- 1. 搜狗输入法引擎与程序 ---"
grep -qiE "sogoupinyin/files" "$LIST" && ok "搜狗主程序 /opt/sogoupinyin 存在" || ng "搜狗主程序缺失"
grep -qiE "fcitx-sogoupinyin.*\.so" "$LIST" && ok "搜狗 Fcitx 引擎 .so 存在" || ng "搜狗引擎缺失"
grep -qiE "sogoupinyin-service.desktop" "$LIST" && ok "搜狗服务自启存在" || ng "搜狗服务缺失"

echo "--- 2. Fcitx4 框架 ---"
grep -E "usr/bin/fcitx$" "$LIST" && ok "Fcitx4 二进制存在" || ng "Fcitx4 二进制缺失"
grep -qiE "fcitx-config-gtk3|fcitx-configtool" "$LIST" && ok "Fcitx 配置工具存在" || ng "Fcitx 配置工具缺失"

echo "--- 3. 环境变量切到 fcitx ---"
unsquashfs -cat "$SQ" etc/profile.d/ibus.sh 2>/dev/null > .imenv.tmp
grep -q "GTK_IM_MODULE=fcitx" .imenv.tmp && ok "GTK_IM_MODULE=fcitx" || ng "GTK 环境变量未切"
grep -q "XMODIFIERS=@im=fcitx" .imenv.tmp && ok "XMODIFIERS=@im=fcitx" || ng "XMODIFIERS 未切"

echo "--- 4. 桌面 service 保留 Xorg + 加 fcitx ---"
unsquashfs -cat "$SQ" etc/systemd/system/fhos-desktop.service 2>/dev/null > .svc.tmp
grep -q "fcitx -d" .svc.tmp && ok "service 启动 fcitx" || ng "service 未启动 fcitx"
grep -q "ibus-daemon" .svc.tmp && ok "ibus 兜底保留" || ng "ibus 兜底丢失"
grep -q "/usr/bin/Xorg" .svc.tmp && ok "Xorg 启动方式未动" || ng "Xorg 启动被改坏"

echo "--- 5. Fcitx 配置启用搜狗 ---"
unsquashfs -cat "$SQ" root/.config/fcitx/profile 2>/dev/null > .fcitxprofile.tmp
grep -q "sogoupinyin" .fcitxprofile.tmp && ok "Fcitx 已启用搜狗拼音" || ng "Fcitx 未启用搜狗"

echo "--- 6. 搜狗服务/守护自启（4.2.1.145 架构）---"
grep -qiE "sogoupinyin-service.desktop" "$LIST" && ok "搜狗服务自启在" || ng "搜狗服务自启缺失"
grep -qiE "sogoupinyin-watchdog.desktop" "$LIST" && ok "搜狗守护自启在" || ng "搜狗守护自启缺失"

echo "--- 7. 六组件未破坏 ---"
grep -qiE "usr/local/bin/fhos$" "$LIST" && ok "fhos 主程序在" || ng "fhos 主程序丢失"
grep -qiE "etc/systemd/system/fhos-doctor.service" "$LIST" && ok "fhos doctor 自检服务在" || ng "fhos doctor 服务丢失"

echo "--- 8. /proc 污染检查 ---"
PC=$(grep -cE "squashfs-root/proc/[0-9]" "$LIST" 2>/dev/null)
PC=${PC:-0}
[ "$PC" -eq 0 ] && ok "无 /proc 污染" || ng "发现 $PC 条 /proc 污染"

rm -f "$LIST" .imenv.tmp .svc.tmp .fcitxprofile.tmp
echo ""
echo "========== 结果: PASS=$PASS FAIL=$FAIL =========="
[ "$FAIL" -eq 0 ] && echo "全部通过" || echo "有失败项，需排查"
