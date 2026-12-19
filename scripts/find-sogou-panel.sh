#!/bin/bash
cd /root/fhos-build || exit 1
SQ=build/iso-tree/live/filesystem.squashfs
LF=./.sq-sogou-bin.tmp
unsquashfs -l "$SQ" > "$LF" 2>/dev/null
echo "=== /opt/sogoupinyin 下可执行文件（排除库/资源） ==="
grep -iE "sogoupinyin/files/" "$LF" | grep -vE "\.so|\.qm$|\.png|\.svg|\.json|\.conf|\.xml|\.txt|\.ttf|\.qss|\.ini|\.dat|\.db" | head -30
echo ""
echo "=== usr/bin 下 sogou/qim 相关 ==="
grep -iE "usr/bin/.*(sogou|qim|ime)" "$LF" | head -15
echo ""
echo "=== 所有 sogou 相关 desktop 启动器 ==="
grep -iE "\.desktop$" "$LF" | grep -i sogou | head -10
rm -f "$LF"
