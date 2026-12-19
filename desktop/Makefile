# Makefile - fhos-desktop 自研桌面核心构建脚本
#
# 署名：
# - 公司：晋江市飞虹智科技企业管理有限公司
# - 中心：飞扬企源研发中心
# - 负责人：吴赐虹
#
# 目标平台：Windows MinGW gcc / Debian 12，C99。
# 仅使用 C 标准库，不依赖 X11 或 GTK。
#
# target 说明：
#   all  - 编译 tests/test-desktop 测试程序
#   test - 编译并运行 test-desktop，验证桌面核心功能
#   clean- 清理全部构建产物

CC      := gcc
CFLAGS  := -std=c99 -Wall -Wextra -I.
TESTBIN := tests/test-desktop

.PHONY: all test clean

all: $(TESTBIN)

$(TESTBIN): fhos-desktop.c tests/test-desktop.c fhos-desktop.h
	$(CC) $(CFLAGS) -o $@ fhos-desktop.c tests/test-desktop.c

test: $(TESTBIN)
	./$(TESTBIN)

clean:
	rm -f $(TESTBIN)
