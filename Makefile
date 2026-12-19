# fhos 顶层 Makefile
# 公司：晋江市飞虹智科技企业管理有限公司
# 中心：飞扬企源研发中心
# 负责人：吴赐虹

.PHONY: dist clean test image image-clean

# 构建可发布的 fhos 镜像产物
dist:
	@echo "==> [dist] 构建 fhos 发布镜像"
	@bash scripts/build-dist.sh

# 清理构建产物与临时文件
clean:
	@echo "==> [clean] 清理 fhos 构建产物"
	@rm -rf build dist-out
	@echo "==> [clean] 完成"

# 运行项目测试套件
test:
	@echo "==> [test] 运行 fhos 测试套件"
	@bash scripts/run-tests.sh

# 构建可启动 ISO（需 Debian root）：先生成 rootfs，再打 ISO
image:
	@echo "==> [image] 构建 fhos 可启动 ISO"
	@bash scripts/build-rootfs.sh
	@bash scripts/build-iso.sh

# 清理 ISO 构建产物
image-clean:
	@echo "==> [image-clean] 清理 ISO 构建产物"
	@rm -rf build