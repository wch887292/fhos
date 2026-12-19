# fhos 构建指南

本文档说明如何在 Debian 12 上构建 fhos 可启动镜像。

## 署名

- 公司：晋江市虹启智信息咨询工作室
- 中心：飞扬研发中心
- 负责人：吴赐虹

## 环境要求

- Debian 12（bookworm）x86_64
- 至少 20 GB 可用磁盘空间
- 至少 4 GB 内存
- 已安装 `git`、`make`、`build-essential`、`debootstrap`、`xorriso`、`grub-pc-bin`、`grub-efi-amd64-bin`、`mtools`、`squashfs-tools`

## 安装依赖

```bash
sudo apt update
sudo apt install -y git make build-essential debootstrap xorriso \
    grub-pc-bin grub-efi-amd64-bin mtools squashfs-tools
```

## 获取源码

```bash
# 请按实际仓库地址替换下面这行中的占位链接
git clone https://github.com/<your-org>/fhos.git
cd fhos
```

## 构建步骤

### 1. 构建 fhos-pkg 包管理器

```bash
make -C src/fhos-pkg
```

### 2. 构建 Windows 兼容层

```bash
make -C src/fhos-win
```

### 3. 构建自研桌面

```bash
make -C desktop
```

### 4. 制作根文件系统

```bash
sudo bash scripts/build-rootfs.sh
```

### 5. 制作可启动 ISO 镜像

```bash
sudo bash scripts/build-iso.sh
```

### 6. 运行测试

```bash
make test
```

## 产物

构建完成后，可启动镜像位于 `build/fhos.iso`，可用以下方式验证：

```bash
qemu-system-x86_64 -cdrom build/fhos.iso -m 4096 -boot d
```

## 常见问题

- 若 `debootstrap` 下载缓慢，可更换国内 Debian 镜像源后重试。
- 若磁盘空间不足，请先执行 `make clean` 清理旧构建产物。
- 构建过程需要 root 权限的步骤，请使用 `sudo` 执行。
## WSL2 打包注意事项（2026-12-19 补充）

- WSL2 里用 `wsl ... bash -lc 'nohup ... &'` 起的后台打包进程会在最后一个会话退出后被回收，`mksquashfs` 跑到 8% 就中断。
  正确做法是用 systemd 单元托管（WSL 已启用 systemd）：

  ```bash
  wsl -d Ubuntu-22.04 -u root -- systemd-run --unit=fhos-iso-build --collect \
      --property=Type=oneshot --property=WorkingDirectory=/root/fhos-build \
      /bin/bash -lc 'bash scripts/build-iso.sh > build/rebuild-v9.log 2>&1; echo EXIT=$? >> build/rebuild-v9.log'
  wsl -d Ubuntu-22.04 -u root -- systemctl is-active fhos-iso-build   # 查状态
  ```

- 全量打包（rootfs 4.0G → squashfs xz + grub-mkrescue）在 12 核机器上约 6 分钟。

## 安装引导（GRUB）设计说明

- Calamares 内置 `bootloader` 作业在 **BIOS + GPT 且没有 bios_grub 分区** 时，
  `grub-install --target=i386-pc --recheck --force /dev/sda` 返回 1，作业中断，
  后续 `grub-mkconfig` 不再执行，装完的系统开机停在 `grub>` 提示符。
- 因此 ISO 内已用它替换：`shellprocess@fhos-grub` → `/usr/local/bin/fhos-install-bootloader`。
  - 从 `/proc/mounts` + sysfs 定位根分区所在整盘；
  - BIOS + GPT 缺 bios_grub 时，先用 `sgdisk` 自动补一个 2MiB BIOS boot 分区；
  - 仍失败则降级 `--force`（blocklists）重试；
  - UEFI 走 `--target=x86_64-efi --efi-directory=/boot/efi`；
  - 最后强制执行 `grub-mkconfig` 并校验 `/boot/grub/grub.cfg` 含 `menuentry`，
    只有确实没有启动菜单时安装才报错；
  - 全过程日志写在目标系统 `/var/log/fhos-install-bootloader.log`；
  - 脚本内 `export LC_ALL=C`，避免中文环境下 `parted` 输出被翻译导致判断失效。
- `grubcfg.conf` 已改为 `kernel_params: [quiet]`、`overwrite: true`，不再把 `ip=dhcp` 带进装好的系统。
- 旧的 `bootloader.conf` 不再使用（脚本已删除），其中硬编码的内核版本号也随之失效。
