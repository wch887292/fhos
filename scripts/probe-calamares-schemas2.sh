#!/bin/bash
set -u
cd /root/fhos-build || exit 1
R=build/rootfs
MD="$R/usr/lib/x86_64-linux-gnu/calamares/modules"
for m in bootloader mount fstab grubcfg services-systemd; do
  echo "========== $m.schema.yaml =========="
  cat "$MD/$m/$m.schema.yaml" 2>/dev/null | head -55
  echo ""
done
echo "========== shellprocess module.desc =========="
cat "$MD/shellprocess/module.desc" 2>/dev/null
echo ""
echo "========== 找 shellprocess 配置文档（strings 提键名）=========="
strings "$MD/shellprocess/libcalamares_job_shellprocess.so" 2>/dev/null | grep -iE "^(script|command|name|user|timeout|workingDir|environment)$" | sort -u
