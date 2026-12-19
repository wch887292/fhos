# Makefile - fhos-harmony HAP 解析组件构建脚本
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
#   all  - 编译 fhos-hap.o 与 tests/test-hap 测试程序
#   test - 编译并运行 test-hap，验证 HAP 解析（ZIP 签名校验 + config.json 定位）
#   clean- 清理全部构建产物

CC      := gcc
CFLAGS  := -std=c99 -Wall -Wextra -I. -Itests
TESTBIN := tests/test-hap

.PHONY: all test clean

all: $(TESTBIN)

$(TESTBIN): tests/test-hap.c fhos-hap.c fhos-harmony.h
	$(CC) $(CFLAGS) -o $@ tests/test-hap.c fhos-hap.c

test: $(TESTBIN)
	./$(TESTBIN)

clean:
	rm -f $(TESTBIN)