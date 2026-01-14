# ZIP64 只读 ZIP 解析库

基于 zlib 的 ZIP/ZIP64 只读解析库，支持基本的 ZIP 文件读取功能。

## 特性

- ✅ 支持标准 ZIP 格式（非 ZIP64）
- ✅ 支持 ZIP64 格式（大文件 > 4GB，条目数 > 65535）
- ✅ 支持两种压缩方法：
  - Store (0) - 无压缩
  - Deflate (8) - 使用 zlib 解压
- ✅ 支持 ZIP 文件末尾的 SHA256+RSA 签名验证（256 字节）
- ✅ 只读访问，不支持写入
- ❌ 不支持加密 ZIP

## 依赖

- C++17 或更高版本
- zlib 库
- OpenSSL 库（用于 SHA256+RSA 签名验证）
- 标准 C++ 库

## 构建

### 使用 Makefile（推荐）

项目提供了 Makefile 来简化编译过程：

```bash
# 编译所有可执行文件
make

# 创建测试数据并运行测试
make test

# 运行示例程序
make run-example ZIP_FILE=tests/data/test_basic.zip

# 查看所有可用目标
make help

# 清理编译生成的文件
make clean

# 深度清理（包括测试数据）
make distclean
```

### 手动编译

如果需要手动编译：

```bash
# 编译库对象文件
g++ -std=c++17 -c src/xbh_zip_zlib.cpp -I include -lz -lcrypto -o build/xbh_zip_zlib.o

# 编译测试程序
g++ -std=c++17 -o tests/zip_tests tests/zip_tests.cpp build/xbh_zip_zlib.o -I include -lz -lcrypto

# 编译示例程序
g++ -std=c++17 -o examples/list_zip examples/list_zip.cpp build/xbh_zip_zlib.o -I include -lz -lcrypto
```

## 使用方法

### 基本用法

```cpp
#include "include/xbh_zip.h"
#include <iostream>

using namespace xbh;

int main() {
    // 打开 ZIP 文件
    auto zip = xbh_zip::create_from_path("example.zip");
    
    if (!zip || !zip->is_open()) {
        std::cerr << "无法打开 ZIP 文件" << std::endl;
        return 1;
    }
    
    // 验证 ZIP 文件结构
    if (!zip->verify()) {
        std::cerr << "ZIP 文件验证失败" << std::endl;
        return 1;
    }
    
    // 可选：验证签名（如果 ZIP 文件末尾有 256 字节的 SHA256+RSA 签名）
    // if (!zip->verify("path/to/public_key.pem")) {
    //     std::cerr << "签名验证失败" << std::endl;
    //     return 1;
    // }
    
    // 打开文件流
    auto stream = zip->open_stream("file.txt");
    if (!stream) {
        std::cerr << "无法打开文件" << std::endl;
        return 1;
    }
    
    // 读取文件内容
    std::vector<char> buffer(stream->size());
    std::size_t bytes_read = stream->read(buffer.data(), buffer.size());
    
    std::cout << "读取了 " << bytes_read << " 字节" << std::endl;
    
    return 0;
}
```

### API 参考

#### `xbh_zip` 类

- `static std::unique_ptr<xbh_zip> create_from_path(const std::string& path)` - 从文件路径创建 ZIP 实例
- `bool is_open() const` - 检查 ZIP 文件是否成功打开
- `bool verify(const std::string& public_key_path = "")` - 验证 ZIP 文件结构的有效性
  - 如果提供了 `public_key_path`，将验证 ZIP 文件末尾 256 字节的 SHA256+RSA 签名
  - 公钥文件应为 PEM 格式的 RSA 公钥
- `std::unique_ptr<xbh_zip_stream> open_stream(const std::string& filename)` - 打开指定文件名的流

#### `xbh_zip_stream` 类

- `std::size_t read(void* buf, std::size_t size)` - 读取数据到缓冲区
- `void reset()` - 重置流到开始位置
- `bool eof() const` - 检查是否到达文件末尾
- `std::uint64_t position() const` - 获取当前读取位置
- `std::uint64_t size() const` - 获取文件大小（解压后）
- `const std::string& filename() const` - 获取文件名（ZIP 内的路径）

## 运行测试

使用 Makefile（推荐）：

```bash
make test
```

或者手动运行：

```bash
# 创建测试数据
python3 tests/create_test_data.py

# 运行测试
./tests/zip_tests
```

## 运行示例

使用 Makefile（推荐）：

```bash
make run-example ZIP_FILE=tests/data/test_basic.zip
```

或者手动运行：

```bash
./examples/list_zip tests/data/test_basic.zip
```

## 签名验证

ZIP 文件可以在末尾附加 256 字节的 SHA256+RSA 签名。签名验证功能：

1. **自动检测**：如果 ZIP 文件解析失败，会自动尝试检测文件末尾是否有签名
2. **签名格式**：文件末尾 256 字节为 RSA 签名，签名内容为整个 ZIP 文件（不包括签名本身）的 SHA256 哈希值
3. **公钥格式**：公钥文件应为 PEM 格式的 RSA 公钥
4. **使用方法**：
   ```cpp
   // 仅验证 ZIP 结构
   bool valid = zip->verify();
   
   // 验证 ZIP 结构并验证签名
   bool valid = zip->verify("path/to/public_key.pem");
   ```

## 限制

1. **只读访问**：当前实现只支持读取 ZIP 文件，不支持创建、修改或删除文件
2. **压缩方法**：仅支持 Store (0) 和 Deflate (8) 两种压缩方法
3. **加密**：不支持加密的 ZIP 文件（会跳过加密文件）
4. **文件名编码**：当前实现假设文件名为 UTF-8 或本地编码
5. **ZIP64 测试**：创建真正的 ZIP64 测试文件需要文件大小超过 4GB 或条目数超过 65535，可能需要特殊工具
6. **签名**：签名验证需要 OpenSSL 库，公钥必须为 PEM 格式的 RSA 公钥

## 实现说明

- 使用 `std::ifstream` 进行文件 I/O 操作
- 使用 zlib 的 `inflate` 函数进行 Deflate 解压
- 支持从文件末尾反向搜索 End of Central Directory (EOCD)
- 支持 ZIP64 End of Central Directory 和 ZIP64 Extra Field 解析
- 内部使用 `std::unordered_map` 管理文件条目索引

## 许可证

（根据项目需要添加许可证信息）
