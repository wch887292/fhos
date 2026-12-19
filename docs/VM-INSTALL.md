公司：晋江市虹启智信息咨询工作室
中心：飞扬研发中心
负责人：吴赐虹

# fhos 可启动 ISO 虚拟机安装指南

本文件说明如何把 fhos 打包成可启动 ISO，并在常见虚拟化环境中引导安装。

## 1. 前置：构建环境

- fhos 的 ISO 必须在 **Debian 12** 上以 **root** 身份构建，支持物理机、WSL2 Debian 或 Debian 虚拟机。
- **Windows 本机无法直接打包**（缺少 debootstrap / syslinux / root 权限），请准备一台 Debian 12 环境。
- 安装依赖：

```sh
sudo apt update
sudo apt install -y debootstrap syslinux-utils xorriso
```

- 生成 ISO：

```sh
sudo bash scripts/build-rootfs.sh
sudo bash scripts/build-iso.sh
```

产物为 `build/fhos.iso`。

## 2. QEMU

```sh
qemu-system-x86_64 -cdrom build/fhos.iso -m 2048 -boot d
```

若宿主机支持 KVM，加上加速参数：

```sh
qemu-system-x86_64 -cdrom build/fhos.iso -m 2048 -boot d -enable-kvm
```

## 3. VirtualBox

1. 新建虚拟机，类型选 **Linux / Debian 64-bit**。
2. 内存设为 **2048 MB**。
3. 新建虚拟硬盘（建议 20 GB，动态分配）。
4. 在「存储」中把光驱（CD/DVD）挂载到 `build/fhos.iso`。
5. 启动类型（Boot Order / 固件）选择 **Legacy BIOS（传统 BIOS）**，不要选 EFI，因为本 ISO 为 BIOS 引导。
6. 启动虚拟机，等待 syslinux 菜单出现后选择 fhos rootfs。

命令行方式：

```sh
VBoxManage createvm --name fhos --ostype "Debian_64" --register
VBoxManage modifyvm fhos --memory 2048 --boot1 dvd --boot2 disk
VBoxManage createhd --filename fhos-disk.vdi --size 20480
VBoxManage storagectl fhos --name "SATA" --add sata --controller sata
VBoxManage storageattach fhos --storagectl "SATA" --port 0 --device 0 --type hdd --medium fhos-disk.vdi
VBoxManage storageattach fhos --storagectl "SATA" --port 1 --device 0 --type dvddrive --medium build/fhos.iso
VBoxManage startvm fhos
```

## 4. VMware Workstation

1. 新建虚拟机，选择 Linux / Debian。
2. 内存 2048 MB，创建虚拟硬盘。
3. 在「光驱」中挂载 ISO 文件，指向 `build/fhos.iso`。
4. 直接电源开启（Power on），BIOS 自动检测光驱并引导。

## 5. Hyper-V

1. 新建 **Generation 1**（第一代 / 传统 BIOS）虚拟机。对 ISO 引导而言，Gen1 的传统 BIOS 最稳定。
2. 内存 2048 MB，把 DVD 驱动器的 ISO 映像指向 `build/fhos.iso`。
3. 启动虚拟机电源。
4. 注意：**Generation 2 使用 UEFI，不适用本简化 BIOS ISO**。若使用 Gen2，需要改用 UEFI 引导镜像（grub-mkrescue 等工具生成）。

## 6. 进入系统后自检

引导进入 fhos 后，运行：

```sh
fhos doctor
```

应输出 5 项自检：`kernel`、`pkg-dep`、`desktop`、`win-pe`、`harmony`，全部 **PASS** 或 **SKIP**，零 **FAIL**，即为正常。

## 7. 常见问题

- **ISO 不引导 / 找不到启动项**：
  - 检查虚拟机的 BIOS 启动顺序，确保光驱 / CD/DVD 在硬盘之前。
  - 确认 ISO 确实由 syslinux 生成（本脚本产物），而非误用了无引导头的纯数据 ISO。
  - 确认虚拟机固件模式与本 ISO 匹配：本 ISO 为 BIOS 引导，虚拟机须选 Legacy / UEFI 需换镜像。
