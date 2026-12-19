#!/bin/bash
# fhos 安装 open-vm-tools（VMware Tools 开源版）—— 解决虚拟机与 Windows 真机之间的
# 复制粘贴、拖拽文件、自适应分辨率问题
# 剪贴板核心：vmtoolsd -n vmusr 用户级代理，挂进 Xfce 会话自启
# 作者：晋江市虹启智信息咨询工作室 / 飞扬研发中心 / 负责人 吴赐虹
set -u
cd /root/fhos-build || exit 1
R=build/rootfs
OUT=/mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos-v8.iso

echo "========== [1/7] 挂载 bind =========="
for m in dev proc sys; do mount --bind "/$m" "$R/$m" 2>/dev/null || true; done

echo "========== [2/7] chroot 安装 open-vm-tools 全家 =========="
chroot "$R" bash -c '
    export DEBIAN_FRONTEND=noninteractive
    apt-get update -qq 2>&1 | tail -2
    echo "--- 安装 open-vm-tools + 桌面集成 + VMware 显卡/鼠标驱动 ---"
    apt-get install -y --no-install-recommends \
        open-vm-tools open-vm-tools-desktop \
        xserver-xorg-video-vmware xserver-xorg-input-vmmouse 2>&1 | tail -12
    echo "--- 关键二进制验证 ---"
    for b in vmtoolsd vmware-user-suid-wrapper vmware-hgfsclient vmware-xferlogs vmhgfs-fuse; do
        [ -x /usr/bin/$b ] && echo "OK   $b" || echo "MISS $b"
    done
    echo "--- 用户级插件目录（剪贴板核心 vmusr）---"
    ls /usr/lib/x86_64-linux-gnu/open-vm-tools/plugins/vmusr/ 2>/dev/null || echo "MISS vmusr 插件"
    echo "--- 启用 systemd 核心服务 ---"
    systemctl enable open-vm-tools.service 2>&1 | tail -1 || true
    systemctl enable open-vm-tools-desktop.service 2>&1 | tail -1 || true
    echo "--- 官方自带 X 自启项检查 ---"
    ls /etc/xdg/autostart/ 2>/dev/null | grep -iE "vmware|vmtoolsd|vm-user" || echo "无官方自启项(稍后自写)"
' 2>&1

echo "========== [3/7] 确保 vmusr 自启（剪贴板代理）=========="
# 官方若已带自启项则不重复；否则写 fhos 自定义项（vmtoolsd -n vmusr 是 10.x+ 标准做法）
if ls "$R"/etc/xdg/autostart/ 2>/dev/null | grep -qiE "vmware-user|vmtoolsd"; then
    echo "  官方自启项已存在，不重复"
    ls "$R"/etc/xdg/autostart/ | grep -iE "vmware|vmtoolsd"
else
    cat > "$R/etc/xdg/autostart/fhos-vmtools-vmusr.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=VMware User Agent
Name[zh_CN]=VMware 集成工具
Comment=主机与客户机剪贴板共享、拖拽文件、分辨率自适应
Exec=vmtoolsd -n vmusr
Terminal=false
NoDisplay=true
X-GNOME-Autostart-enabled=true
EOF
    echo "  + 已写入自定义自启项 fhos-vmtools-vmusr.desktop"
fi

echo "========== [3b] systemd 服务 symlink 兜底 =========="
mkdir -p "$R/etc/systemd/system/multi-user.target.wants"
ln -sf /lib/systemd/system/open-vm-tools.service "$R/etc/systemd/system/multi-user.target.wants/open-vm-tools.service" 2>/dev/null \
    && echo "  + open-vm-tools.service 已启用" || echo "  服务文件不存在(检查安装)"

echo "========== [4/7] 卸载 bind（防 squashfs 污染）=========="
for m in dev proc sys; do mountpoint -q "$R/$m" 2>/dev/null && umount -l "$R/$m" 2>/dev/null || true; done
sleep 1
for m in proc sys dev; do mountpoint -q "$R/$m" 2>/dev/null && echo "警告: $m 仍挂载" || echo "  $m 已卸载"; done

echo "========== [5/7] 清理 apt 缓存 =========="
rm -f "$R"/var/cache/apt/archives/*.deb 2>/dev/null

echo "========== [6/7] 重打 ISO（相对路径调用）=========="
bash scripts/build-iso.sh 2>&1 | tail -20

echo "========== [7/7] 回传 Windows =========="
cp -f build/fhos.iso "$OUT" && echo "回传成功" || echo "回传失败"
ls -lh "$OUT"
echo "vmtools 安装完成"
