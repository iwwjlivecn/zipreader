# Makefile for ZIP64 Reader Project

# 编译器设置
CXX = g++
CXXFLAGS = -std=c++17 -Wall -Wextra -I include
LDFLAGS = -lz -lcrypto

# 目录
SRC_DIR = src
INCLUDE_DIR = include
TESTS_DIR = tests
EXAMPLES_DIR = examples
BUILD_DIR = build

# 源文件
LIB_SRC = $(SRC_DIR)/xbh_zip_zlib.cpp
LIB_OBJ = $(BUILD_DIR)/xbh_zip_zlib.o

# 测试文件
TEST_SRC = $(TESTS_DIR)/zip_tests.cpp
TEST_TARGET = $(TESTS_DIR)/zip_tests

# 示例文件
EXAMPLE_SRC = $(EXAMPLES_DIR)/list_zip.cpp
EXAMPLE_TARGET = $(EXAMPLES_DIR)/list_zip

# 默认目标
all: $(TEST_TARGET) $(EXAMPLE_TARGET)

# 创建构建目录
$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

# 编译库对象文件
$(LIB_OBJ): $(LIB_SRC) $(INCLUDE_DIR)/xbh_zip.h | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -c $< -o $@ $(LDFLAGS)

# 编译测试程序
$(TEST_TARGET): $(TEST_SRC) $(LIB_OBJ)
	$(CXX) $(CXXFLAGS) $< $(LIB_OBJ) -o $@ $(LDFLAGS)

# 编译示例程序
$(EXAMPLE_TARGET): $(EXAMPLE_SRC) $(LIB_OBJ)
	$(CXX) $(CXXFLAGS) $< $(LIB_OBJ) -o $@ $(LDFLAGS)

# 创建测试数据
test-data:
	python3 $(TESTS_DIR)/create_test_data.py

# 运行测试
test: $(TEST_TARGET) test-data
	./$(TEST_TARGET)

# 运行示例（需要提供 ZIP 文件路径作为参数）
run-example: $(EXAMPLE_TARGET)
	@if [ -z "$(ZIP_FILE)" ]; then \
		echo "用法: make run-example ZIP_FILE=<zip文件路径>"; \
		echo "示例: make run-example ZIP_FILE=tests/data/test_basic.zip"; \
	else \
		./$(EXAMPLE_TARGET) $(ZIP_FILE); \
	fi

# 清理生成的文件
clean:
	rm -rf $(BUILD_DIR)
	rm -f $(TEST_TARGET) $(EXAMPLE_TARGET)

# 深度清理（包括测试数据）
distclean: clean
	rm -f $(TESTS_DIR)/data/*.zip

# 显示帮助信息
help:
	@echo "ZIP64 Reader Project Makefile"
	@echo ""
	@echo "可用目标："
	@echo "  all          - 编译所有可执行文件（默认）"
	@echo "  test-data    - 创建测试数据"
	@echo "  test         - 创建测试数据并运行测试"
	@echo "  run-example  - 运行示例程序（需要 ZIP_FILE 参数）"
	@echo "  clean        - 清理编译生成的文件"
	@echo "  distclean    - 深度清理（包括测试数据）"
	@echo "  help         - 显示此帮助信息"
	@echo ""
	@echo "示例："
	@echo "  make                    # 编译所有程序"
	@echo "  make test               # 运行测试"
	@echo "  make run-example ZIP_FILE=tests/data/test_basic.zip"

.PHONY: all test-data test run-example clean distclean help
