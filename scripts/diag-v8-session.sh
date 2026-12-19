#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# 诊断 xfce4-session 是否会自动拉起 panel + desktop
set -uo pipefail
cd /root/fhos-build
R="build/rootfs"

echo "=== 1. xfce4-session.xml 默认启动组件 ==="
cat "${R}/etc/xdg/xfce4/xfconf/xfce-perchannel-xml/xfce4-session.xml" 2>/dev/null

echo ""
echo "=== 2. 是否有 xfce4-panel / xfdesktop 的 autostart .desktop ==="
find "${R}/etc/xdg/autostart" "${R}/usr/etc/xdg/autostart" -type f 2>/dev/null | grep -iE "panel|desktop|xfdesktop"

echo ""
echo "=== 3. xfce4-session 依赖组件检查（panel/desktop 二进制）==="
for b in xfce4-panel xfdesktop xfwm4 xfsettingsd; do
    [ -x "${R}/usr/bin/$b" ] && echo "  OK   $b" || echo "  MISS $b"
done

echo ""
echo "=== 4. 对照 v7：v7 是否有 xfce4-panel.xml 配置 ==="
# v7 的 rootfs 已被 v8 覆盖，但可以从 install-ibus-wsl.sh 看出 v7 没写 xfconf
echo "  v7 未写 xfconf（install-ibus-wsl.sh 无 xfconf 段），用 Xfce 默认配置即可进桌面"
echo "  v8 写了自定义 xfconf，若 XML 有格式错误可能导致 panel 不加载"

echo ""
echo "=== 5. 校验 4 个 xfconf XML 是否 well-formed ==="
for f in xfce4-desktop.xml xfce4-panel.xml xfwm4.xml xsettings.xml; do
    fp="${R}/root/.config/xfce4/xfconf/xfce-perchannel-xml/$f"
    if python3 -c "import xml.dom.minidom; xml.dom.minidom.parse('$fp')" 2>/dev/null; then
        echo "  OK   $f (XML 合法)"
    else
        echo "  BAD  $f (XML 格式错误!)"
    fi
done
