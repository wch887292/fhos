#!/usr/bin/env bash
# fhos 发布镜像构建入口（make dist 调用）
# 串起各阶段构建；ISO 打包依赖 Debian 12 构建环境。
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
cd "$PROJECT_ROOT"

echo "==> [dist] 构建 fhos 发布镜像"

echo "==> [dist] 阶段 1/4：构建 fhos-pkg 包管理器"
make -C src/fhos-pkg

echo "==> [dist] 阶段 2/4：构建 fhos-win 兼容层"
make -C src/fhos-win

echo "==> [dist] 阶段 3/4：构建自研桌面"
make -C desktop

echo "==> [dist] 阶段 4/4：制作根文件系统并打包 ISO"
bash scripts/build-rootfs.sh
bash scripts/build-iso.sh

echo "==> [dist] 完成"
echo "==> [dist] 产物路径：build/fhos.iso"
echo "==> [dist] 提示：请在 Debian 12（bookworm）构建环境中执行本脚本，"
echo "==> [dist]      依赖 debootstrap、xorriso、grub 等工具，详见 BUILD.md。"
