#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# 制作 fhos 可启动 ISO（Debian Live 标准结构）：
#   - rootfs 打包为 squashfs（ISO/live/filesystem.squashfs）
#   - live-boot 的 initrd hook 负责「找光盘 → 挂 squashfs → tmpfs 可写覆盖 → switch_root」
#   - grub-mkrescue 一键生成 BIOS + UEFI 双引导 ISO（需 xorriso、mtools、grub-pc-bin、grub-efi-amd64-bin）
# 需要 root 权限，且 build/rootfs 已由 build-rootfs.sh 生成。
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
cd "$PROJECT_ROOT"

ROOTFS_DIR="build/rootfs"
IMG_DIR="build/iso-tree"
IMG_ISO="build/fhos.iso"

if [[ "$(id -u)" -ne 0 ]]; then
    echo "错误：需要 root 权限，请使用 sudo bash scripts/build-iso.sh 运行。" >&2
    exit 1
fi
if [[ ! -d "${ROOTFS_DIR}/boot" ]]; then
    echo "错误：找不到 ${ROOTFS_DIR}/boot，请先执行 sudo bash scripts/build-rootfs.sh。" >&2
    exit 1
fi
for tool in mksquashfs grub-mkrescue; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "错误：缺少 $tool，请先安装（squashfs-tools / grub-pc-bin grub-efi-amd64-bin）。" >&2
        exit 1
    fi
done

echo "==> [iso] 清理并准备 ISO 树：${IMG_DIR}"
rm -rf "${IMG_DIR}" "${IMG_ISO}"
mkdir -p "${IMG_DIR}/boot/grub" "${IMG_DIR}/live"

echo "==> [iso] 取出内核与 initrd（initrd 需含 live-boot hook）"
KMOD="$(ls "${ROOTFS_DIR}"/boot/vmlinuz-* 2>/dev/null | head -n1 || true)"
INMD="$(ls "${ROOTFS_DIR}"/boot/initrd.img-* 2>/dev/null | head -n1 || true)"
if [[ -z "${KMOD}" || -z "${INMD}" ]]; then
    echo "错误：rootfs 里没有内核/initrd，先完成 build-rootfs.sh。" >&2
    exit 1
fi
cp "${KMOD}" "${IMG_DIR}/boot/vmlinuz"
cp "${INMD}" "${IMG_DIR}/boot/initrd.img"
echo "    + boot/vmlinuz  ($(du -h "${KMOD}" | cut -f1))"
echo "    + boot/initrd.img ($(du -h "${INMD}" | cut -f1))"

echo "==> [iso] 把 rootfs 打包为 squashfs（排除 apt 缓存）"
mksquashfs "${ROOTFS_DIR}" "${IMG_DIR}/live/filesystem.squashfs" \
    -comp xz -noappend \
    -e var/cache/apt var/lib/apt/lists
echo "    + live/filesystem.squashfs ($(du -h "${IMG_DIR}/live/filesystem.squashfs" | cut -f1))"

echo "==> [iso] 写 GRUB 配置（BIOS/UEFI 共用）"
cat > "${IMG_DIR}/boot/grub/grub.cfg" <<'CFG'
set default=0
set timeout=5
menuentry "fhos (live, RAM)" {
    linux /boot/vmlinuz boot=live ip=dhcp quiet
    initrd /boot/initrd.img
}
menuentry "fhos (live, verbose)" {
    linux /boot/vmlinuz boot=live ip=dhcp
    initrd /boot/initrd.img
}
CFG

echo "==> [iso] grub-mkrescue 生成双引导 ISO（BIOS + UEFI）"
grub-mkrescue -o "${IMG_ISO}" "${IMG_DIR}" \
    --compress=no -V "fhos"

echo "==> [iso] 完成：${IMG_ISO}"
ls -lh "${IMG_ISO}"
echo "==> 用法：Gen1/BIOS 虚拟机直接挂载启动；Gen2/UEFI 虚拟机关掉 Secure Boot 后挂载启动。"
