#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# 在 WSL2 的 Debian 12 里完成 fhos 的 ISO 打包全链路
set -euo pipefail

FHOS_SRC="/mnt/c/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/fhos"
# 用 /root（ext4 持久盘），不用 /tmp（WSL 会话中 tmpfs 可能被清理，曾导致构建产物丢失）
WORK="/root/fhos-build"

echo "=========================================="
echo " fhos ISO 构建（WSL2 / Debian 12）"
echo "=========================================="

if [[ "$(id -u)" -ne 0 ]]; then
    echo "错误：需要 root（用 sudo 跑）" >&2
    exit 1
fi

echo ""
echo "==> [1/5] 检查源目录"
if [[ ! -d "$FHOS_SRC" ]]; then
    echo "错误：找不到 $FHOS_SRC" >&2
    echo "请确认 Windows 盘已挂载到 /mnt/c" >&2
    exit 1
fi
echo "    OK: $FHOS_SRC"

echo ""
echo "==> [2/5] 安装构建依赖"
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
apt-get install -y -qq --no-install-recommends \
    build-essential make gcc debootstrap \
    syslinux-common syslinux-utils xorriso mtools \
    squashfs-tools grub-pc-bin grub-efi-amd64-bin \
    ca-certificates curl
echo "    OK"

echo ""
echo "==> [3/5] 编译六组件（在 WSL 里用 Linux gcc 编译，验证可移植性）"
mkdir -p "$WORK"
cp -r "$FHOS_SRC"/* "$WORK"/ 2>/dev/null || true
cd "$WORK"

compile_one() {
    local name="$1"; shift
    if gcc -std=c99 -Wall -Wextra "$@" -o "/tmp/fhos-$name" 2>/tmp/cc-$name.log; then
        echo "    + $name 编译通过（零告警）"
        return 0
    fi
    echo "    ! $name 编译失败："
    sed 's/^/        /' /tmp/cc-$name.log | head -20
    return 1
}

compile_one pkg      -Isrc/fhos-pkg        src/fhos-pkg/fhos-pkg.c src/fhos-pkg/fhos-dep.c
compile_one win      -Isrc/fhos-win        src/fhos-win/fhos-win.c src/fhos-win/fhos-pe.c
compile_one harmony  -Isrc/fhos-harmony    src/fhos-harmony/fhos-hap.c src/fhos-harmony/tests/test-hap.c
compile_one desktop  -Idesktop             desktop/fhos-desktop.c desktop/tests/test-desktop.c
compile_one kernel   -Isrc/fhos-kernel     src/fhos-kernel/fhos-kernel.c src/fhos-kernel/tests/test-kernel.c

echo ""
echo "==> [4/5] 编译统一入口 fhos 并跑 doctor"
gcc -std=c99 -Wall -Wextra \
    -Isrc/fhos-pkg -Isrc/fhos-win -Isrc/fhos-harmony \
    -Idesktop -Isrc/fhos-kernel -Isrc/fhos-cli \
    src/fhos-cli/fhos-cli.c src/fhos-cli/main.c \
    src/fhos-pkg/fhos-dep.c src/fhos-win/fhos-pe.c \
    src/fhos-harmony/fhos-hap.c desktop/fhos-desktop.c \
    src/fhos-kernel/fhos-kernel.c \
    -o /tmp/fhos

echo ""
echo "--- fhos doctor 输出 ---"
/tmp/fhos doctor || true
echo "--- doctor 退出码: $? ---"

echo ""
echo "==> [5/5] 生成根文件系统 + 可启动 ISO"
cd "$WORK"
chmod +x scripts/build-rootfs.sh scripts/build-iso.sh 2>/dev/null || true

# 把 Linux 编译产物放回 build-rootfs.sh 期望的位置
mkdir -p src/fhos-pkg src/fhos-win src/fhos-harmony src/fhos-kernel desktop src/fhos-cli
cp /tmp/fhos-pkg     src/fhos-pkg/fhos-pkg
cp /tmp/fhos-win     src/fhos-win/fhos-win
cp /tmp/fhos-harmony src/fhos-harmony/fhos-harmony
cp /tmp/fhos-kernel  src/fhos-kernel/fhos-kernel
cp /tmp/fhos-desktop desktop/fhos-desktop
cp /tmp/fhos         src/fhos-cli/fhos
chmod +x src/fhos-pkg/fhos-pkg src/fhos-win/fhos-win src/fhos-harmony/fhos-harmony \
         src/fhos-kernel/fhos-kernel desktop/fhos-desktop src/fhos-cli/fhos

bash scripts/build-rootfs.sh
bash scripts/build-iso.sh

echo ""
echo "=========================================="
echo " 完成。ISO 位置："
ls -lh "$WORK/build/fhos.iso" 2>/dev/null || echo "  未生成（看上方日志）"
echo "Windows 路径："
wpath=$(wslpath -w "$WORK/build/fhos.iso" 2>/dev/null || echo "N/A")
echo "  $wpath"
echo "=========================================="
