#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# chroot 内逐个探测兼容层各包在 rootfs(Debian bookworm) 的可用性
set -u
export DEBIAN_FRONTEND=noninteractive
echo "=== 源（应为 Debian bookworm）==="
grep -rh '^deb ' /etc/apt/sources.list 2>/dev/null | head -2
echo "=== 逐个探测（apt-cache candidate）==="
pkgs="wine64 winetricks libopenal1 openal-ocp libgl1-mesa-dri \
xserver-xorg-video-vmware xserver-xorg-video-vesa xserver-xorg-video-fbdev \
pulseaudio libasound2 libasound2-plugins isc-dhcp-client dhclient \
usbutils x11-xserver-utils x11-utils x11-xkb-data xdg-utils \
ttf-mscorefonts-installer fonts-noto-cjk fonts-liberation fonts-dejavu-core \
fonts-wqy-microhei"
for p in $pkgs; do
    v="$(apt-cache policy "$p" 2>/dev/null | grep -m1 'Candidate' | awk '{print $2}')"
    echo "${v:-Missing}  $p"
done
