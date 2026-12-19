#!/usr/bin/env bash
# fhos 测试套件入口（make test 调用）
# 依次对 src/fhos-pkg、src/fhos-win、src/fhos-harmony 执行 make test。
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
cd "$PROJECT_ROOT"

TEST_TARGETS=(
    "src/fhos-pkg"
    "src/fhos-win"
    "src/fhos-harmony"
    "desktop"
    "src/fhos-kernel"
)

all_passed=true
for target in "${TEST_TARGETS[@]}"; do
    echo "==> [test] 运行 ${target} 单元测试"
    if make -C "$target" test; then
        echo "==> [test] ${target} 通过"
    else
        echo "==> [test] ${target} 测试失败"
        all_passed=false
    fi
done

if [ "$all_passed" = true ]; then
    echo "==> [test] PASS：全部模块单元测试通过"
else
    echo "==> [test] FAIL：存在失败的模块单元测试"
    exit 1
fi
