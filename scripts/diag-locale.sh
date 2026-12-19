#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# 诊断 zh_CN.UTF-8 为什么没生成成功
set -uo pipefail
cd /root/fhos-build
R="build/rootfs"
for p in dev proc sys; do mount --bind /$p "${R}/${p}" 2>/dev/null || true; done

echo "=== 1. /etc/locale.gen 里 zh_CN 行 ==="
grep -n "zh_CN" "${R}/etc/locale.gen" 2>/dev/null || echo "无 zh_CN 行"

echo "=== 2. locale 源文件是否存在 ==="
ls -l "${R}/usr/share/i18n/locales/zh_CN" 2>/dev/null || echo "缺 /usr/share/i18n/locales/zh_CN"
ls -l "${R}/usr/share/i18n/charmaps/UTF-8.gz" 2>/dev/null || echo "缺 charmaps/UTF-8.gz"

echo "=== 3. locale-archive 是否存在 ==="
ls -lh "${R}/usr/lib/locale/locale-archive" 2>/dev/null || echo "无 locale-archive"

echo "=== 4. zh_CN.utf8 目录内容（是否空壳）==="
ls -la "${R}/usr/lib/locale/zh_CN.utf8/" 2>/dev/null | head -30

echo "=== 5. 实测 localedef 生成（带完整错误输出）==="
chroot "${R}" /bin/bash -c '
echo "--- localedef 到系统路径 ---"
localedef -i zh_CN -f UTF-8 zh_CN.UTF-8 2>&1 | head -20
echo "退出码=$?"
echo "--- locale -a 复查 ---"
locale -a 2>/dev/null | grep -i zh || echo "仍无 zh_CN"
'

for p in dev proc sys; do mountpoint -q "${R}/${p}" 2>/dev/null && umount -l "${R}/${p}" 2>/dev/null || true; done
echo "=== 完成 ==="
