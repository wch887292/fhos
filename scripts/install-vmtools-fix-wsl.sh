#!/bin/bash
# fhos 安装 open-vm-tools（修正版）
# 修正：逐个探测包可用性再装，避免一个坏包名让 apt 整体失败
# （Debian bookworm 已移除 xserver-xorg-input-vmmouse，鼠标集成由 evdev 处理）
# 作者：晋江市虹启智信息咨询工作室 / 飞扬研发中心 / 负责人 吴赐虹
set -u
cd /root/fhos-build || exit 1
R=build/rootfs
OUT=/mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos-v8.iso

echo "========== [1/7] 挂载 bind =========="
for m in dev proc sys; do mount --bind "/$m" "$R/$m" 2>/dev/null || true; done

echo "========== [2/7] chroot 逐包探测 + 安装 =========="
chroot "$R" bash -c '
    export DEBIAN_FRONTEND=noninteractive
    apt-get update -qq 2>&1 | tail -1

    echo "--- 逐包探测可用性 ---"
    TO_INSTALL=""
    for p in open-vm-tools open-vm-tools-desktop xserver-xorg-video-vmware xserver-xorg-input-vmmouse; do
        CAND=$(apt-cache policy $p 2>/dev/null | grep -i candidate | sed "s/.*://" | tr -d " ")
        if [ -n "$CAND" ] && [ "$CAND" != "(none)" ]; then
            echo "  可用  $p ($CAND)"
            TO_INSTALL="$TO_INSTALL $p"
        else
            echo "  不存在 $p —— 跳过"
        fi
    done

    echo "--- 安装可用包: $TO_INSTALL ---"
    apt-get install -y --no-install-recommends $TO_INSTALL 2>&1 | tail -8

    echo "--- 二进制验证 ---"
    for b in vmtoolsd vmware-user-suid-wrapper vmware-hgfsclient vmware-xferlogs vmhgfs-fuse; do
        [ -x /usr/bin/$b ] && echo "OK   $b" || echo "MISS $b"
    done
    echo "--- vmusr 插件（剪贴板核心）---"
    ls /usr/lib/x86_64-linux-gnu/open-vm-tools/plugins/vmusr/ 2>/dev/null || echo "MISS vmusr 插件"
    echo "--- 显卡驱动 ---"
    find /usr/lib/xorg/modules/drivers/ -name "vmware*" 2>/dev/null || echo "无 vmware_drv"
    echo "--- systemd 单元文件 ---"
    ls /lib/systemd/system/open-vm-tools*.service 2>/dev/null || echo "无 unit 文件"
' 2>&1

echo "========== [3/7] vmusr 自启 + 服务启用 =========="
if ls "$R"/etc/xdg/autostart/ 2>/dev/null | grep -qiE "vmware-user|vmtoolsd"; then
    echo "  自启项已存在:"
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
    echo "  + 已写入 fhos-vmtools-vmusr.desktop"
fi

if [ -f "$R/lib/systemd/system/open-vm-tools.service" ]; then
    mkdir -p "$R/etc/systemd/system/multi-user.target.wants"
    ln -sf /lib/systemd/system/open-vm-tools.service "$R/etc/systemd/system/multi-user.target.wants/open-vm-tools.service"
    echo "  + open-vm-tools.service 已启用"
else
    echo "  警告: unit 文件仍不存在，删除悬空 symlink"
    rm -f "$R/etc/systemd/system/multi-user.target.wants/open-vm-tools.service"
fi

echo "========== [4/7] 卸载 bind（防 squashfs 污染）=========="
for m in dev proc sys; do mountpoint -q "$R/$m" 2>/dev/null && umount -l "$R/$m" 2>/dev/null || true; done
sleep 1
for m in proc sys dev; do mountpoint -q "$R/$m" 2>/dev/null && echo "警告: $m 仍挂载" || echo "  $m 已卸载"; done

echo "========== [5/7] 清理 apt 缓存 =========="
rm -f "$R"/var/cache/apt/archives/*.deb 2>/dev/null

echo "========== [6/7] 重打 ISO =========="
bash scripts/build-iso.sh 2>&1 | tail -8

echo "========== [7/7] 回传 Windows =========="
cp -f build/fhos.iso "$OUT" && echo "回传成功" || echo "回传失败"
ls -lh "$OUT"
echo "vmtools 修正版安装完成"
