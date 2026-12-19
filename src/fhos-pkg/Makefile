# Makefile - fhos-pkg 包管理器构建脚本
#
# 署名：
# - 公司：晋江市飞虹智科技企业管理有限公司
# - 中心：飞扬企源研发中心
# - 负责人：吴赐虹
#
# 目标平台：Debian 12 (bookworm) / Linux x86_64
# 编译器：gcc，标准 C99，仅 C 标准库，不依赖第三方库。
#
# target 说明：
#   all  - 编译 fhos-pkg 可执行文件与 test-dep 测试程序
#   test - 编译并运行 test-dep，验证依赖解析（拓扑排序 + 环检测）
#   clean- 清理全部构建产物

CC      := gcc
CFLAGS  := -std=c99 -Wall -Wextra -I. -Itests
TARGET  := fhos-pkg
TESTBIN := tests/test-dep

SRCS    := fhos-pkg.c fhos-dep.c
OBJS    := fhos-pkg.o fhos-dep.o

.PHONY: all test clean

all: $(TARGET) $(TESTBIN)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS)

$(TESTBIN): tests/test-dep.c fhos-dep.c fhos-pkg.h
	$(CC) $(CFLAGS) -o $@ tests/test-dep.c fhos-dep.c

fhos-pkg.o: fhos-pkg.c fhos-pkg.h
	$(CC) $(CFLAGS) -c -o $@ fhos-pkg.c

fhos-dep.o: fhos-dep.c fhos-pkg.h
	$(CC) $(CFLAGS) -c -o $@ fhos-dep.c

test: $(TESTBIN)
	./$(TESTBIN)

clean:
	rm -f $(OBJS) $(TARGET) $(TESTBIN)