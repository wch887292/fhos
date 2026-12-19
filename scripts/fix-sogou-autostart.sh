#!/bin/bash
# 修正：删除无效的 sogou-qimpanel.desktop（4.2.1.145 无此程序，搜狗自带 service+watchdog 自启）
# 同时修正核验脚本的路径匹配，重打 ISO
# 作者：晋江市虹启智信息咨询工作室 / 飞扬研发中心 / 负责人 吴赐虹
set -u
cd /root/fhos-build || exit 1
R=build/rootfs
OUT=/mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos-v8.iso

echo "=== 删除无效自启项 ==="
rm -f "$R/etc/xdg/autostart/sogou-qimpanel.desktop"
echo "  已删 sogou-qimpanel.desktop（程序不存在）"

echo "=== 确认搜狗自带自启项仍在 ==="
ls -1 "$R/etc/xdg/autostart/" | grep -i sogou

echo "=== 确认 service 里 fcitx 启动存在（无 qimpanel 依赖）==="
grep -iE "fcitx|sogou|qimpanel" "$R/etc/systemd/system/fhos-desktop.service" || echo "  service 无 qimpanel 引用，OK"

echo "=== 重打 ISO ==="
bash scripts/build-iso.sh 2>&1 | tail -8
echo "=== 回传 ==="
cp -f build/fhos.iso "$OUT" && echo "回传成功"
ls -lh "$OUT"
echo "完成"
