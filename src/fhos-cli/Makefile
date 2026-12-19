# Makefile - fhos-cli 统一集成入口构建脚本
#
# 署名：
# - 公司：晋江市飞虹智科技企业管理有限公司
# - 中心：飞扬企源研发中心
# - 负责人：吴赐虹
#
# 目标平台：Windows MinGW gcc / Debian 12，C99。
# 仅使用 C 标准库，不依赖任何第三方库。
#
# 链接约束：fhos-pkg.c 与 fhos-win.c 内部含 main 函数，本可执行文件
# 只链入 fhos-dep.c、fhos-pe.c、fhos-hap.c、fhos-desktop.c、
# fhos-kernel.c 这五个无 main 的实现文件。
#
# target 说明：
#   all   - 编译 tests/test-cli 测试程序
#   test  - 编译并运行 test-cli，验证统一集成入口功能
#   cli   - 编译 main.c 为 fhos 可执行文件
#   clean - 清理全部构建产物

CC      := gcc
CFLAGS  := -std=c99 -Wall -Wextra -I. -I../../src/fhos-kernel -I../../src/fhos-pkg -I../../src/fhos-win -I../../src/fhos-harmony -I../../desktop
TESTBIN := tests/test-cli
FHOS_BIN := fhos

# 五个无 main 的组件实现文件（跨目录相对路径）
COMP_SRCS := \
	../../src/fhos-pkg/fhos-dep.c \
	../../src/fhos-win/fhos-pe.c \
	../../src/fhos-harmony/fhos-hap.c \
	../../desktop/fhos-desktop.c \
	../../src/fhos-kernel/fhos-kernel.c

.PHONY: all test cli clean

all: $(TESTBIN)

$(TESTBIN): fhos-cli.c tests/test-cli.c fhos-cli.h $(COMP_SRCS)
	$(CC) $(CFLAGS) -o $@ fhos-cli.c tests/test-cli.c $(COMP_SRCS)

test: $(TESTBIN)
	./$(TESTBIN)

$(FHOS_BIN): main.c fhos-cli.c fhos-cli.h $(COMP_SRCS)
	$(CC) $(CFLAGS) -o $@ main.c fhos-cli.c $(COMP_SRCS)

cli: $(FHOS_BIN)

clean:
	rm -f $(TESTBIN) $(FHOS_BIN)
