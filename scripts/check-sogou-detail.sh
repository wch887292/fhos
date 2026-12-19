#!/bin/bash
# 精确核验 fhos 主程序与搜狗状态栏（避免 unsquashfs 管道 SIGPIPE）
cd /root/fhos-build || exit 1
SQ=build/iso-tree/live/filesystem.squashfs
LF=./.check-detail-list.tmp
unsquashfs -l "$SQ" > "$LF" 2>/dev/null
echo "squashfs 条目总数: $(wc -l < "$LF")"
echo ""
echo "=== fhos 主程序/组件 ==="
grep -iE "fhos" "$LF" | head -20
echo ""
echo "=== sogou-qimpanel ==="
grep -i "qimpanel" "$LF" | head -10
echo ""
echo "=== sogou 引擎 .so ==="
grep -iE "sogoupinyin.*\.so|fcitx-sogou" "$LF" | head -10
echo ""
echo "=== fcitx 二进制 ==="
grep -E "usr/bin/fcitx$|usr/bin/fcitx-config" "$LF" | head -10
rm -f "$LF"
