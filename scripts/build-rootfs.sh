#!/usr/bin/env bash
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
# 用 debootstrap 生成 fhos 根文件系统到 build/rootfs，安装内核/GRUB，并装入 fhos 组件与 systemd 服务（需要 root 权限）
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
cd "$PROJECT_ROOT"

ROOTFS_DIR="build/rootfs"
DEBIAN_SUITE="bookworm"

if [[ "$(id -u)" -ne 0 ]]; then
    echo "错误：需要 root 权限执行 debootstrap，请使用 sudo bash scripts/build-rootfs.sh 运行。" >&2
    exit 1
fi

if ! command -v debootstrap >/dev/null 2>&1; then
    echo "错误：未找到 debootstrap，请先安装（sudo apt install debootstrap）。" >&2
    exit 1
fi

echo "==> [rootfs] 开始生成根文件系统：${ROOTFS_DIR}（Debian ${DEBIAN_SUITE} minbase）"
mkdir -p build
# 第 4 参数指定镜像源：国内走阿里云，加速且稳定
debootstrap --variant=minbase "${DEBIAN_SUITE}" "${ROOTFS_DIR}" "http://mirrors.aliyun.com/debian"
echo "==> [rootfs] 基础系统生成完成"

echo "==> [rootfs] 在 chroot 内安装内核 / GRUB / 启动工具"
chroot "${ROOTFS_DIR}" bash -c '
    set -e
    apt-get update
    # live-boot：live 系统引导组件；grub-efi：UEFI 引导件；isolinux：BIOS 光盘引导
    DEBIAN_FRONTEND=noninteractive apt-get install -y linux-image-amd64 grub-pc grub-efi-amd64-bin systemd-sysv syslinux-utils xorriso live-boot isolinux
    echo "root:fhos" | chpasswd
'
echo "==> [rootfs] 内核 / GRUB / syslinux / xorriso 已安装，root 密码已设为 fhos"

echo "==> [rootfs] 装入宿主已编译的 fhos 组件"
mkdir -p "${ROOTFS_DIR}/usr/local/bin"
declare -a HOST_BINARIES=(
    "src/fhos-pkg/fhos-pkg"
    "src/fhos-win/fhos-win"
    "src/fhos-harmony/fhos-harmony"
    "src/fhos-kernel/fhos-kernel"
    "desktop/fhos-desktop"
    "src/fhos-cli/fhos"
)
for rel in "${HOST_BINARIES[@]}"; do
    if [[ -f "${rel}" ]]; then
        cp "${rel}" "${ROOTFS_DIR}/usr/local/bin/"
        echo "    + ${rel} -> /usr/local/bin/"
    else
        echo "    ! 未找到 ${rel}，请先在宿主执行 make 编译对应组件。"
    fi
done

echo "==> [rootfs] 写入 systemd 服务 fhos-doctor"
mkdir -p "${ROOTFS_DIR}/etc/systemd/system"
cat > "${ROOTFS_DIR}/etc/systemd/system/fhos-doctor.service" <<'UNIT'
[Unit]
Description=fhos 启动自检
After=network.target

[Service]
Type=oneshot
ExecStart=/usr/local/bin/fhos doctor
RemainAfterExit=yes

[Install]
WantedBy=multi-user.target
UNIT
mkdir -p "${ROOTFS_DIR}/etc/systemd/system/multi-user.target.wants"
ln -sf "/etc/systemd/system/fhos-doctor.service" \
    "${ROOTFS_DIR}/etc/systemd/system/multi-user.target.wants/fhos-doctor.service"
echo "    + /etc/systemd/system/fhos-doctor.service"

echo "==> [rootfs] 写入 systemd 服务 fhos-network（开机 DHCP 兜底）"
cat > "${ROOTFS_DIR}/etc/systemd/system/fhos-network.service" <<'UNIT'
[Unit]
Description=fhos auto network (DHCP fallback)
After=network-pre.target
Wants=network-pre.target

[Service]
Type=oneshot
RemainAfterExit=yes
ExecStart=/bin/sh -c 'for i in $(ls /sys/class/net 2>/dev/null | grep -v "^lo$"); do ip link set "$i" up 2>/dev/null; if ! ip -4 addr show "$i" 2>/dev/null | grep -q "inet "; then dhclient -4 -nw "$i" 2>/dev/null || true; fi; done'

[Install]
WantedBy=multi-user.target
UNIT
ln -sf "/etc/systemd/system/fhos-network.service" \
    "${ROOTFS_DIR}/etc/systemd/system/multi-user.target.wants/fhos-network.service"
echo "    + /etc/systemd/system/fhos-network.service"

echo "==> [rootfs] 生成 GRUB 配置（update-grub）"
if chroot "${ROOTFS_DIR}" update-grub; then
    echo "    update-grub 完成"
else
    echo "警告：update-grub 执行失败（可能尚无内核或磁盘），不影响镜像制作，可在启动介质内补做。" >&2
fi

echo "==> [rootfs] 完成：${ROOTFS_DIR}"
echo "==> 下一步：sudo bash scripts/build-iso.sh"
