#!/bin/bash
# 侦察 fhos rootfs 内 open-vm-tools 安装状态
# 虹启智: 剪贴板共享依赖 open-vm-tools-desktop 提供的 vmware-user-suid-wrapper
set -u
cd /root/fhos-build
R=build/rootfs

echo "=== 1. dpkg 状态里的 vm-tools 相关包 ==="
grep -A2 -iE "^Package: open-vm-tools" $R/var/lib/dpkg/status 2>/dev/null | head -20 || echo "dpkg 无 open-vm-tools 记录"

echo ""
echo "=== 2. 关键二进制 ==="
for b in vmtoolsd vmware-user vmware-user-suid-wrapper vmware-xferlogs vmhgfs-fuse; do
  found=$(find $R/usr/bin $R/usr/sbin $R/usr/local/bin -name "$b" 2>/dev/null | head -1)
  [ -n "$found" ] && echo "OK   $b -> $found" || echo "MISS $b"
done

echo ""
echo "=== 3. 桌面集成库（剪贴板核心）==="
find $R/usr/lib -name "libvmtools*" -o -name "libvgauth*" 2>/dev/null | head -5
find $R/usr/lib -name "*vmblock*" 2>/dev/null | head -3

echo ""
echo "=== 4. 自启项 / systemd 服务 ==="
ls $R/etc/xdg/autostart/ 2>/dev/null | grep -iE "vmware|vm-tools|vmuser" || echo "无 X 自启项"
ls $R/lib/systemd/system/ $R/etc/systemd/system/ 2>/dev/null | grep -iE "open-vm|vmtoolsd" || echo "无 systemd 服务"

echo ""
echo "=== 5. apt 源里 open-vm-tools 可用性 ==="
for p in dev proc sys; do mountpoint -q $R/$p 2>/dev/null || mount --bind /$p $R/$p 2>/dev/null || true; done
chroot $R bash -c 'apt-get update -qq 2>&1 | tail -1; for p in open-vm-tools open-vm-tools-desktop; do echo -n "$p => "; apt-cache policy $p 2>/dev/null | grep -i candidate | sed "s/.*://" ; done'
for p in dev proc sys; do mountpoint -q $R/$p 2>/dev/null && umount -l $R/$p 2>/dev/null || true; done

echo ""
echo "=== 6. 桌面 service 现状（看 X session 启动点，剪贴板代理要挂在 X 里）==="
grep -E "ExecStart|Environment" $R/etc/systemd/system/fhos-desktop.service 2>/dev/null || echo "无 fhos-desktop.service"
