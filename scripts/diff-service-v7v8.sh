#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# 提取 v7/v8 的桌面 service 与 locale 做精确对比
set -uo pipefail
BASE="/mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22"
TD=$(mktemp -d)

echo "=== v7 fhos-desktop.service ==="
xorriso -indev "${BASE}/fhos-v7.iso" -cat /live/filesystem.squashfs 2>/dev/null | head -c 0
# 直接从两个 ISO 里提取 squashfs 文件比对
for tag in 7 8; do
    iso="${BASE}/fhos-v${tag}.iso"
    echo "--- 从 v${tag} 提取 fhos-desktop.service ---"
    # 先把 squashfs 从 iso 提取出来
    xorriso -indev "${iso}" -extract /live/filesystem.squashfs -target "${TD}/sq-${tag}" 2>/dev/null || true
done
ls -lh "${TD}" 2>/dev/null

cd /root/fhos-build
echo "=== v8 当前 rootfs service（构建树）==="
cat build/rootfs/etc/systemd/system/fhos-desktop.service 2>/dev/null

echo "=== v8 locale 目录实际内容 ==="
ls -la build/rootfs/usr/lib/locale/zh_CN.utf8/ 2>/dev/null | head

rm -rf "${TD}"
