#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# 探测 Xfce 中文翻译是否缺失
set -uo pipefail
cd /root/fhos-build
R="build/rootfs"
for p in dev proc sys; do mount --bind /$p "${R}/${p}" 2>/dev/null || true; done

echo "==> xfce4-panel 包内是否含中文翻译 mo"
chroot "${R}" /bin/bash -c 'dpkg -L xfce4-panel 2>/dev/null | grep -iE "zh_CN.*mo" | head -5; echo "计数: $(dpkg -L xfce4-panel 2>/dev/null | grep -ic "zh_CN.*mo")"'

echo "==> 全系统 xfce 相关 zh_CN mo 计数"
chroot "${R}" /bin/bash -c 'find /usr/share/locale/zh_CN -name "*xfce*.mo" -o -name "*thunar*.mo" -o -name "*xfwm*.mo" 2>/dev/null | wc -l'

echo "==> 可用的中文/翻译候选包"
chroot "${R}" /bin/bash -c '
for p in xfce4-l10n language-pack-xfce task-chinese-s-desktop locales-all; do
    c=$(apt-cache policy "$p" 2>/dev/null | grep -i Candidate | sed "s/.*: *//")
    echo "  $p => ${c:-无}"
done'
echo "==> 搜索包含 xfce translation 的包"
chroot "${R}" /bin/bash -c 'apt-cache search xfce 2>/dev/null | grep -iE "translat|l10n|i18n|language" | head'
echo "==> 搜索 zh-hans/chinese 语言包"
chroot "${R}" /bin/bash -c 'apt-cache search --names-only "chinese|zh-hans|l10n" 2>/dev/null | head -20'

echo "==> 现有桌面 service 环境变量"
grep -hE "Environment|ExecStart" "${R}/etc/systemd/system/fhos-desktop.service" 2>/dev/null

for p in dev proc sys; do mountpoint -q "${R}/${p}" 2>/dev/null && umount -l "${R}/${p}" 2>/dev/null || true; done
echo "==> 完成"
