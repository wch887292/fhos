# Makefile - fhos-win PE 解析核心
#
# 署名：
# - 公司：晋江市飞虹智科技企业管理有限公司
# - 中心：飞扬企源研发中心
# - 负责人：吴赐虹
#
# 目标平台：Debian 12 (bookworm) / Linux x86_64，C99。
# 仅使用 C 标准库，不依赖第三方库。

CC      := gcc
CFLAGS  := -std=c99 -Wall -Wextra -I.
TEST_BIN := tests/test-pe
BIN      := fhos-win

.PHONY: all test clean

# 目标平台 Linux 的 Wine 桥接依赖 fork/execvp/WNOHANG（<unistd.h> <sys/wait.h>）；
# 本机 Windows/MinGW 下仅编译 PE 解析核心（平台无关），主程序在目标系统编译。
all: $(TEST_BIN)

# 主程序（仅 Linux 目标系统可完整编译运行，Wine 桥接依赖 fork/exec）
$(BIN): fhos-win.c fhos-pe.c fhos-win.h
	$(CC) $(CFLAGS) -o $@ fhos-win.c fhos-pe.c

$(TEST_BIN): fhos-pe.c tests/test-pe.c fhos-win.h
	$(CC) $(CFLAGS) -o $@ fhos-pe.c tests/test-pe.c

test: $(TEST_BIN)
	./$(TEST_BIN)

clean:
	rm -f $(TEST_BIN) $(BIN)