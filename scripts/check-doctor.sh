#!/bin/bash
cd /root/fhos-build || exit 1
R=build/rootfs
echo "=== usr/local/bin 下 fhos 组件 ==="
ls -1 "$R/usr/local/bin/" | grep -i fhos
echo ""
echo "=== fhos 主程序是否支持 doctor 子命令 ==="
grep -iE "doctor|诊断|自检" "$R/usr/local/bin/fhos" 2>/dev/null | head -8
echo ""
echo "=== doctor service 是否存在 ==="
ls -l "$R/etc/systemd/system/fhos-doctor.service" 2>/dev/null || echo "无独立 doctor service"
