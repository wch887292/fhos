# Makefile - fhos-kernel 内核骨架构建脚本
#
# 署名：
# - 公司：晋江市飞虹智科技企业管理有限公司
# - 中心：飞扬企源研发中心
# - 负责人：吴赐虹
#
# 目标平台：Windows MinGW gcc / Debian 12，C99。
# 仅使用 C 标准库，不依赖 Linux 内核头文件、不依赖 pthread、
# 不依赖任何第三方库。
#
# target 说明：
#   all   - 编译 tests/test-kernel 测试程序
#   test  - 编译并运行 test-kernel，验证内核骨架功能
#   clean - 清理全部构建产物

CC      := gcc
CFLAGS  := -std=c99 -Wall -Wextra -I.
TESTBIN := tests/test-kernel

.PHONY: all test clean

all: $(TESTBIN)

$(TESTBIN): fhos-kernel.c tests/test-kernel.c fhos-kernel.h
	$(CC) $(CFLAGS) -o $@ fhos-kernel.c tests/test-kernel.c

test: $(TESTBIN)
	./$(TESTBIN)

clean:
	rm -f $(TESTBIN)
