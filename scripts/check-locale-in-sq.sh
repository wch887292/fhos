#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# 确认 locales-all 数据与修复后的 service 进入 squashfs
set -uo pipefail
cd /root/fhos-build
SQ="build/iso-tree/live/filesystem.squashfs"
LIST="./.sq-list-v8.tmp"
unsquashfs -l "${SQ}" > "${LIST}" 2>/dev/null
echo "条目总数: $(wc -l < "${LIST}")"
echo "=== zh_CN locale 数据（locales-all 提供）==="
grep -iE "zh_CN" "${LIST}" | head -8 || echo "  无"
echo "=== locale-archive / charmap ==="
grep -iE "locale-archive|i18n/charmaps" "${LIST}" | head -5 || echo "无"
echo "=== service ExecStart ==="
unsquashfs -cat "${SQ}" etc/systemd/system/fhos-desktop.service 2>/dev/null | grep -i execstart
echo "=== locales-all dpkg 记录 ==="
unsquashfs -cat "$SQ" var/lib/dpkg/status 2>/dev/null | grep -A2 "^Package: locales-all" | head -4
rm -f "${LF:-}" "${LIST}"
