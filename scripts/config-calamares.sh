#!/bin/bash
# 配置 Calamares 图形安装器：支持装到物理硬盘 / VMware 虚拟硬盘 / U盘
# 用手动分区让用户自选目标盘；从 live 介质解包 squashfs；装 GRUB 到目标盘
# 公司：晋江市虹启智信息咨询工作室 / 中心：飞扬研发中心 / 负责人：吴赐虹
set -u
cd /root/fhos-build || exit 1
R=build/rootfs
C="$R/etc/calamares"

echo "==> 创建 Calamares 配置目录"
mkdir -p "$C/modules" "$C/branding/fhos"

echo "==> [1] settings.conf（模块序列）"
cat > "$C/settings.conf" <<'EOF'
---
modules-search: [ local ]
instances:
  - id: fhos-grub
    module: shellprocess
    config: fhos-grub.conf
  - id: fhos-post
    module: shellprocess
    config: fhos-post.conf
sequence:
  - show:
      - welcome
      - locale
      - keyboard
      - partition
      - users
      - summary
  - exec:
      - partition
      - mount
      - unpackfs
      - machineid
      - fstab
      - locale
      - keyboard
      - localecfg
      - initramfs
      - users
      - hwclock
      - grubcfg
      - shellprocess@fhos-grub
      - shellprocess@fhos-post
      - umount
  - show:
      - finished
branding: fhos
prompt-install: true
dont-chroot: false
oem-setup: false
disable-cancel: false
disable-cancel-during-exec: true
quit-at-end: false
EOF

echo "==> [2] 品牌 branding.desc"
cat > "$C/branding/fhos/branding.desc" <<'EOF'
---
componentName: fhos
welcomeStyleCalamares: false
welcomeExpandingLogo: true
windowExpanding: normal
windowSize: 860px,560px
windowPlacement: center
sidebar: widget
navigation: widget
strings:
    productName:         fhos
    shortProductName:    fhos
    version:             8.0
    shortVersion:        8.0
    versionedName:       fhos 8.0 中文桌面系统
    shortVersionedName:  fhos 8.0
    bootloaderEntryName: fhos
    productUrl:          https://example.com/
    supportUrl:          https://example.com/
    knownIssuesUrl:      https://example.com/
    releaseNotesUrl:     https://example.com/
images:
    productIcon:         squid.png
    productLogo:         squid.png
    productWelcome:      languages.png
style:
   sidebarBackground:    "#2C3E50"
   sidebarText:          "#FFFFFF"
   sidebarTextSelect:    "#2C3E50"
   sidebarTextHighlight: "#3498DB"
slideshow:               show.qml
slideshowAPI: 2
EOF
# 复用 default branding 的图片和 QML
cp "$R/usr/share/calamares/branding/default/"*.png "$C/branding/fhos/" 2>/dev/null
cp "$R/usr/share/calamares/branding/default/show.qml" "$C/branding/fhos/" 2>/dev/null
cp "$R/usr/share/calamares/branding/default/stylesheet.qss" "$C/branding/fhos/" 2>/dev/null

echo "==> [3] welcome.conf（中文欢迎语）"
cat > "$C/modules/welcome.conf" <<'EOF'
---
showSupport: false
showKnownIssues: false
showReleaseNotes: false
showDonate: false
EOF

echo "==> [4] locale.conf（中文默认）"
cat > "$C/modules/locale.conf" <<'EOF'
---
locale: zh_CN.UTF-8
timezone: Asia/Shanghai
language: zh_CN
EOF

echo "==> [5] keyboard.conf"
cat > "$C/modules/keyboard.conf" <<'EOF'
---
layout: us
model: pc105
variant: ""
EOF

echo "==> [6] partition.conf（手动分区，兼容物理盘/虚拟盘/U盘）"
cat > "$C/modules/partition.conf" <<'EOF'
---
# 用户自选目标磁盘（物理硬盘 / VMware 虚拟盘 / U盘 均可）
# 默认进入手动分区界面；自动"清除磁盘"作为备选
initialPartitioningChoice: manual
defaultFileSystemType: "ext4"
defaultPartitionTableType: gpt
userSwapChoices:
  - none
  - small
initialSwapChoice: none
efi:
  mountPoint: "/boot/efi"
  recommendedSize: 512MiB
  minimumSize: 32MiB
  label: "EFI"
lvm:
  enable: false
# 不自定义 partitionLayout：用 Calamares 默认单根分区布局（EFI 会自动前置）
EOF

echo "==> [7] unpackfs.conf（从 live 介质解包 squashfs）"
cat > "$C/modules/unpackfs.conf" <<'EOF'
---
# 从 ISO 介质解包 squashfs 到目标根分区（键名小写 sourcefs，见 schema）
unpack:
  - source: /run/live/medium/live/filesystem.squashfs
    sourcefs: squashfs
    destination: /
EOF

echo "==> [8] mount.conf（Calamares 自动挂载分区，无需额外项）"
cat > "$C/modules/mount.conf" <<'EOF'
---
extraMounts: []
extraMountsEfi: []
EOF

echo "==> [9] fstab.conf（schema 要求 mountOptions 为对象 + tmpOptions）"
cat > "$C/modules/fstab.conf" <<'EOF'
---
mountOptions:
  default: defaults
  ext4: defaults,noatime
  fat32: defaults
efiMountOptions: defaults
tmpOptions:
  default:
    tmpfs: true
    options: defaults
EOF

echo "==> [10] grubcfg.conf（只留 quiet，避免把 ip=dhcp 带进装好的系统）"
cat > "$C/modules/grubcfg.conf" <<'EOF'
---
kernel_params:
  - quiet
overwrite: true
EOF

echo "==> [11] 自愈式引导部署（替换内置 bootloader 作业）"
# 内置 bootloader 作业在 BIOS+GPT 缺 bios_grub 分区时直接返回 1 并中断整个安装，
# 且中断后不会再执行 grub-mkconfig，导致装好的系统开机停在 grub> 提示符。
# 这里改成 shellprocess 调用自研脚本：自动补 bios_grub、BIOS/UEFI 双路径、
# 强制生成并校验 grub.cfg，只有真正没有启动菜单时才让安装报错。
rm -f "$C/modules/bootloader.conf"
cat > "$C/modules/fhos-grub.conf" <<'EOF'
---
dontChroot: false
timeout: 300
script:
  - "/bin/sh /usr/local/bin/fhos-install-bootloader"
EOF

cat > "$R/usr/local/bin/fhos-install-bootloader" <<'SCRIPT'
#!/bin/sh
# fhos 安装阶段引导部署：BIOS(GPT/MBR) 与 UEFI 双路径，自愈式
# 成功判据：/boot/grub/grub.cfg 存在且含 menuentry
set -u
export LC_ALL=C   # 关键：安装时系统语言是 zh_CN，parted 输出会被翻译，必须固定英文才能匹配 gpt / bios_grub

LOG=/var/log/fhos-install-bootloader.log
exec >>"$LOG" 2>&1
echo "===== fhos-install-bootloader start ====="
echo "date: $(date -u '+%Y-%m-%dT%H:%M:%SZ')"

installed=0

# --- 1. 清理 live 专用内核参数，避免装好的系统仍然等光盘 ---
if [ -f /etc/default/grub ]; then
    sed -i 's/ *boot=live//g; s/ *ip=dhcp//g; s/ *findiso=[^ ]*//g' /etc/default/grub
    echo "cleaned /etc/default/grub"
fi

# --- 2. 定位根分区所在的整块磁盘 ---
root_src=$(awk '$2 == "/" { print $1; exit }' /proc/mounts)
echo "root_src=$root_src"
disk=""
case "$root_src" in
    /dev/*)
        name=${root_src##*/}
        link=$(readlink -f "/sys/class/block/$name" 2>/dev/null || true)
        echo "sysfs=$link"
        case "$link" in
            */block/*/*) disk="/dev/$(basename "$(dirname "$link")")" ;;
            */block/*)   disk="/dev/$name" ;;
        esac
        ;;
esac
if [ -z "$disk" ] || [ ! -b "$disk" ]; then
    pk=$(lsblk -no pkname "$root_src" 2>/dev/null | head -n 1)
    [ -n "${pk:-}" ] && disk="/dev/$pk"
fi
echo "target_disk=$disk"

# --- 3. 按固件类型安装 ---
if [ -d /sys/firmware/efi ]; then
    echo "firmware=UEFI"
    mkdir -p /boot/efi
    awk '$2=="/boot/efi"{f=1} END{exit !f}' /proc/mounts || mount /boot/efi 2>/dev/null || true
    if grub-install --target=x86_64-efi --efi-directory=/boot/efi \
            --bootloader-id=fhos --recheck; then
        installed=1
    else
        echo "UEFI 安装失败，回退传统 BIOS 引导"
        [ -n "$disk" ] && grub-install --target=i386-pc --recheck "$disk" && installed=1
    fi
else
    echo "firmware=BIOS"
    if [ -n "$disk" ] && [ -b "$disk" ]; then
        # GPT 且缺少 bios_grub 分区时先补一个 2MiB 的 BIOS 引导分区
        if parted -s "$disk" print 2>/dev/null | grep -q 'Partition Table: gpt'; then
            if ! parted -s "$disk" print 2>/dev/null | grep -qi 'bios_grub'; then
                echo "GPT 上未发现 bios_grub，尝试自动补建"
                if sgdisk -n 0:0:+2M -t 0:21686148-6449-6E6F-744E-656564454649 "$disk"; then
                    echo "bios_grub 已创建"
                    sleep 2
                else
                    echo "WARN 补建 bios_grub 失败（可能没有空闲空间）"
                fi
            fi
        fi
        if grub-install --target=i386-pc --recheck "$disk"; then
            installed=1
        else
            echo "常规安装失败，改用 --force（blocklists）重试"
            grub-install --target=i386-pc --recheck --force "$disk" && installed=1
        fi
    else
        echo "ERROR 未能定位目标磁盘"
    fi
fi

# --- 4. 生成 grub.cfg 并校验 ---
if [ "$installed" -eq 1 ]; then
    grub-mkconfig -o /boot/grub/grub.cfg || update-grub || true
fi

if [ -s /boot/grub/grub.cfg ] && grep -q '^menuentry' /boot/grub/grub.cfg; then
    echo "RESULT OK：grub 已安装且 grub.cfg 含启动菜单"
    sync
    exit 0
fi

echo "RESULT FAIL：grub.cfg 缺失或无菜单项"
exit 1
SCRIPT
chmod +x "$R/usr/local/bin/fhos-install-bootloader"

echo "==> [12] initramfs.conf（生成硬盘系统 initramfs，去掉 live-boot 依赖）"
cat > "$C/modules/initramfs.conf" <<'EOF'
---
# 生成目标系统自己的 initramfs（非 live 模式）
# initramfs 模块默认对目标系统执行 update-initramfs -u
EOF

echo "==> [13] machineid.conf / hwclock.conf / users.conf"
cat > "$C/modules/machineid.conf" <<'EOF'
---
EOF
cat > "$C/modules/hwclock.conf" <<'EOF'
---
hwclock: UTC
EOF
cat > "$C/modules/users.conf" <<'EOF'
---
# 用户自己设密码；默认建 root 和普通用户由用户在界面填写
userGroup: users
defaultGroups:
  - wheel
  - audio
  - video
  - network
  - plugdev
  - sudo
EOF

echo "==> [14] shellprocess@fhos-post.conf（装后：确保 fhos 服务 + 语言 + 去掉 live 内核参数）"
cat > "$C/modules/fhos-post.conf" <<'EOF'
---
# 安装后收尾：在目标系统 chroot 内执行（dontChroot: false）
dontChroot: false
timeout: 120
script:
  - "-systemctl enable fhos-desktop.service fhos-doctor.service fhos-network.service 2>/dev/null || true"
  - "-sh -c 'echo LANG=zh_CN.UTF-8 > /etc/default/locale; echo LANGUAGE=zh_CN:zh >> /etc/default/locale'"
  - "-sh -c 'sed -i s/\\ boot=live//g /etc/default/grub 2>/dev/null || true'"
  - "-update-initramfs -u 2>/dev/null || true"
EOF

echo "==> [15] 桌面安装图标"
DESK="$R/root/Desktop"
mkdir -p "$DESK"
cat > "$DESK/install-fhos.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=安装 fhos 到硬盘
Name[zh_CN]=安装 fhos 到硬盘
Comment=图形化安装 fhos 到物理硬盘 / 虚拟硬盘 / U盘
Exec=sh -c 'pkexec calamares || calamares'
Icon=system-installer
Terminal=false
Categories=System;
EOF
chmod +x "$DESK/install-fhos.desktop"
# 同步到 /etc/skel 与 root 桌面
cp "$DESK/install-fhos.desktop" "$R/etc/skel/Desktop/" 2>/dev/null || true
mkdir -p "$R/etc/skel/Desktop"
cp "$DESK/install-fhos.desktop" "$R/etc/skel/Desktop/" 2>/dev/null

echo "==> [16] 命令行启动器"
cat > "$R/usr/local/bin/fhos-install" <<'EOF'
#!/bin/sh
# 启动 fhos 图形安装器
exec calamares "$@"
EOF
chmod +x "$R/usr/local/bin/fhos-install"

echo "==> [17] 配置清单"
find "$C" -type f | sort
echo "==> 完成（未重打 ISO）"
