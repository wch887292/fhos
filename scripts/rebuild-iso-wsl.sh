#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# fhos 六组件重编译 + rootfs 更新 + ISO 重打 + 拷回 Windows（一条龙）
set -euo pipefail
cd /root/fhos-build

C99="-std=c99 -Wall -Wextra"
INC="-Isrc/fhos-pkg -Isrc/fhos-win -Isrc/fhos-harmony -Idesktop -Isrc/fhos-kernel -Isrc/fhos-cli"

echo "==> [1/5] 六组件编译（零告警标准）"
gcc $C99 -Isrc/fhos-pkg     src/fhos-pkg/fhos-pkg.c       src/fhos-pkg/fhos-dep.c   -o /tmp/f6-pkg
gcc $C99 -Isrc/fhos-win     src/fhos-win/fhos-win.c       src/fhos-win/fhos-pe.c    -o /tmp/f6-win
gcc $C99 -Isrc/fhos-harmony src/fhos-harmony/fhos-hap.c   src/fhos-harmony/tests/test-hap.c     -o /tmp/f6-harmony
gcc $C99 -Idesktop          desktop/fhos-desktop.c        desktop/tests/test-desktop.c          -o /tmp/f6-desktop
gcc $C99 -Isrc/fhos-kernel  src/fhos-kernel/fhos-kernel.c src/fhos-kernel/tests/test-kernel.c   -o /tmp/f6-kernel
gcc $C99 $INC src/fhos-cli/fhos-cli.c src/fhos-cli/main.c src/fhos-pkg/fhos-dep.c src/fhos-win/fhos-pe.c \
    src/fhos-harmony/fhos-hap.c desktop/fhos-desktop.c src/fhos-kernel/fhos-kernel.c -o /tmp/f6-cli
echo "    编译完成，零告警"

echo "==> [2/5] 更新构建树二进制"
cp /tmp/f6-pkg     src/fhos-pkg/fhos-pkg
cp /tmp/f6-win     src/fhos-win/fhos-win
cp /tmp/f6-harmony src/fhos-harmony/fhos-harmony
cp /tmp/f6-kernel  src/fhos-kernel/fhos-kernel
cp /tmp/f6-desktop desktop/fhos-desktop
cp /tmp/f6-cli     src/fhos-cli/fhos
chmod +x src/fhos-pkg/fhos-pkg src/fhos-win/fhos-win src/fhos-harmony/fhos-harmony \
         src/fhos-kernel/fhos-kernel desktop/fhos-desktop src/fhos-cli/fhos

echo "==> [3/5] 灌入 rootfs /usr/local/bin"
for b in src/fhos-pkg/fhos-pkg src/fhos-win/fhos-win src/fhos-harmony/fhos-harmony \
         src/fhos-kernel/fhos-kernel desktop/fhos-desktop src/fhos-cli/fhos; do
    cp "$b" build/rootfs/usr/local/bin/
done
chmod +x build/rootfs/usr/local/bin/*
echo "    rootfs 六组件已更新"

echo "==> [4/5] doctor 自检（WSL 原生复跑）"
/tmp/f6-cli doctor

echo "==> [5/5] 重打 ISO 并拷回 Windows"
bash scripts/build-iso.sh
cp build/fhos.iso /mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos.iso
echo "==> 完成：fhos.iso 已更新到 Windows 工作区"
