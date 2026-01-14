#include "../include/xbh_zip.h"
#include <cassert>
#include <iostream>
#include <vector>
#include <string>
#include <fstream>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <openssl/evp.h>

// 简单的测试辅助函数
void test_assert(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "测试失败: " << message << std::endl;
        assert(false);
    }
}

// 验证测试数据格式和 MD5
// 数据格式: <PREFIX><random data><MD5 HEX>
bool verify_test_data(const std::vector<char>& data, const std::string& expected_prefix) {
    if (data.size() < expected_prefix.size() + 32) {
        return false; // 数据太小，无法包含前缀和 MD5
    }
    
    // 检查前缀
    std::string prefix(data.data(), expected_prefix.size());
    if (prefix != expected_prefix) {
        std::cerr << "  前缀不匹配: 期望 '" << expected_prefix << "', 实际 '" << prefix << "'" << std::endl;
        return false;
    }
    
    // 提取 MD5（最后 32 个字符）
    std::string stored_md5(data.data() + data.size() - 32, 32);
    
    // 计算 MD5（对 prefix + random_data）- 使用 EVP 接口（OpenSSL 3.0 推荐）
    std::vector<unsigned char> data_to_hash(data.begin(), data.end() - 32);
    unsigned char md5_hash[EVP_MAX_MD_SIZE];
    unsigned int md5_len = 0;
    
    EVP_MD_CTX* mdctx = EVP_MD_CTX_new();
    if (mdctx == nullptr) {
        return false;
    }
    
    bool success = false;
    if (EVP_DigestInit_ex(mdctx, EVP_md5(), nullptr) == 1) {
        if (EVP_DigestUpdate(mdctx, data_to_hash.data(), data_to_hash.size()) == 1) {
            if (EVP_DigestFinal_ex(mdctx, md5_hash, &md5_len) == 1 && md5_len == 16) {
                success = true;
            }
        }
    }
    
    EVP_MD_CTX_free(mdctx);
    
    if (!success) {
        return false;
    }
    
    // 转换为十六进制字符串（大写）
    std::ostringstream oss;
    for (unsigned int i = 0; i < md5_len; ++i) {
        oss << std::hex << std::uppercase << std::setfill('0') << std::setw(2) 
            << static_cast<int>(md5_hash[i]);
    }
    std::string calculated_md5 = oss.str();
    
    if (calculated_md5 != stored_md5) {
        std::cerr << "  MD5 不匹配: 计算值 '" << calculated_md5 << "', 存储值 '" << stored_md5 << "'" << std::endl;
        return false;
    }
    
    return true;
}

// 测试基本 ZIP 文件读取（非 ZIP64）
void test_basic_zip() {
    std::cout << "测试基本 ZIP 文件..." << std::endl;
    
    // 创建一个简单的 ZIP 文件用于测试
    // 注意：这里我们假设测试 ZIP 文件已经存在，或者使用系统工具生成
    std::string test_zip_path = "tests/data/test_basic.zip";
    
    auto zip = xbh_zip::create_from_path(test_zip_path);
    
    if (!zip) {
        std::cout << "  跳过：测试 ZIP 文件不存在，需要先创建测试数据" << std::endl;
        return;
    }
    
    test_assert(zip->is_open(), "ZIP 文件应该成功打开");
    test_assert(zip->verify(), "ZIP 文件验证应该通过");
    
    // 测试打开流
    auto stream = zip->open_stream("test1.txt");
    if (stream) {
        test_assert(stream->size() > 0, "文件大小应该大于 0");
        test_assert(stream->filename() == "test1.txt", "文件名应该匹配");
        test_assert(!stream->eof(), "初始状态不应该在 EOF");
        test_assert(stream->position() == 0, "初始位置应该是 0");
        
        // 读取数据
        std::vector<char> buffer(stream->size());
        std::size_t bytes_read = stream->read(buffer.data(), buffer.size());
        test_assert(bytes_read == stream->size(), "应该读取完整文件");
        test_assert(stream->eof(), "读取后应该在 EOF");
        test_assert(stream->position() == stream->size(), "位置应该等于文件大小");
        
        // 验证数据格式和 MD5
        test_assert(verify_test_data(buffer, "TEST1:"), "数据格式和 MD5 验证应该通过");
        
        // 测试 reset
        stream->reset();
        test_assert(!stream->eof(), "reset 后不应该在 EOF");
        test_assert(stream->position() == 0, "reset 后位置应该是 0");
        
        // 重新读取
        std::vector<char> buffer2(stream->size());
        bytes_read = stream->read(buffer2.data(), buffer2.size());
        test_assert(bytes_read == stream->size(), "reset 后应该能重新读取");
        test_assert(memcmp(buffer.data(), buffer2.data(), buffer.size()) == 0, "重新读取的内容应该相同");
        
        // 再次验证 MD5
        test_assert(verify_test_data(buffer2, "TEST1:"), "重新读取的数据 MD5 验证应该通过");
    }
    
    // 测试不存在的文件
    auto stream2 = zip->open_stream("nonexistent.txt");
    test_assert(stream2 == nullptr, "不存在的文件应该返回 nullptr");
    
    // 测试后缀匹配功能
    auto stream3 = zip->open_stream("test3.txt");
    if (stream3) {
        test_assert(stream3->filename() == "subdir/test3.txt", "应该通过后缀匹配找到 subdir/test3.txt");
        test_assert(stream3->size() > 0, "文件大小应该大于 0");
        
        // 验证数据格式
        std::vector<char> buffer3(stream3->size());
        std::size_t bytes_read3 = stream3->read(buffer3.data(), buffer3.size());
        test_assert(bytes_read3 == stream3->size(), "应该读取完整文件");
        test_assert(verify_test_data(buffer3, "TEST3:"), "test3.txt 数据格式和 MD5 验证应该通过");
    }
    
    // 测试 test2.txt
    auto stream4 = zip->open_stream("test2.txt");
    if (stream4) {
        std::vector<char> buffer4(stream4->size());
        std::size_t bytes_read4 = stream4->read(buffer4.data(), buffer4.size());
        test_assert(bytes_read4 == stream4->size(), "应该读取完整文件");
        test_assert(verify_test_data(buffer4, "TEST2:"), "test2.txt 数据格式和 MD5 验证应该通过");
    }
    
    std::cout << "  基本 ZIP 测试通过" << std::endl;
}

// 测试 ZIP64 文件
void test_zip64() {
    std::cout << "测试 ZIP64 文件..." << std::endl;
    
    std::string test_zip64_path = "tests/data/test_zip64.zip";
    
    auto zip = xbh_zip::create_from_path(test_zip64_path);
    
    if (!zip) {
        std::cout << "  跳过：ZIP64 测试文件不存在，需要先创建测试数据" << std::endl;
        return;
    }
    
    test_assert(zip->is_open(), "ZIP64 文件应该成功打开");
    test_assert(zip->verify(), "ZIP64 文件验证应该通过");
    
    // 测试 ZIP64 条目
    auto stream = zip->open_stream("super.img");
    test_assert(stream != nullptr, "ZIP64 文件应该成功打开");

    std::uint64_t size = stream->size();
    test_assert(size > 0, "ZIP64 文件大小应该大于 0");
    // 注意：ZIP64 文件大小可能超过 32 位，这里主要测试能正确解析
    std::cout << "  ZIP64 文件大小: " << size << std::endl;
    
    std::cout << "  ZIP64 测试通过" << std::endl;
}

// 测试分卷 ZIP 文件
void test_split_zip() {
    std::cout << "测试分卷 ZIP 文件..." << std::endl;
    
    std::string test_split_path = "tests/data/test_split.zip";
    
    // 检查分卷文件是否存在
    bool has_split_files = false;
    // 检查第一个分卷（.zip 或 .z01）
    std::ifstream f1(test_split_path);
    if (f1.good()) {
        has_split_files = true;
    } else {
        // 检查 .z01 格式
        std::string z01_file = test_split_path + ".z01";
        std::ifstream f2(z01_file);
        if (f2.good()) {
            has_split_files = true;
        }
    }
    
    if (!has_split_files) {
        std::cout << "  跳过：分卷 ZIP 测试文件不存在，需要先创建测试数据" << std::endl;
        std::cout << "  提示：运行 python3 tests/create_test_data.py 创建测试数据" << std::endl;
        return;
    }
    
    auto zip = xbh_zip::create_from_path(test_split_path);
    
    if (!zip) {
        std::cout << "  跳过：无法打开分卷 ZIP 文件" << std::endl;
        return;
    }
    
    test_assert(zip->is_open(), "分卷 ZIP 文件应该成功打开");
    test_assert(zip->verify(), "分卷 ZIP 文件验证应该通过");
    
    // 测试打开流
    auto stream = zip->open_stream("split_test1.txt");
    if (stream) {
        test_assert(stream->size() > 0, "文件大小应该大于 0");
        test_assert(stream->filename() == "split_test1.txt", "文件名应该匹配");
        test_assert(!stream->eof(), "初始状态不应该在 EOF");
        test_assert(stream->position() == 0, "初始位置应该是 0");
        
        // 读取数据
        std::vector<char> buffer(stream->size());
        std::size_t bytes_read = stream->read(buffer.data(), buffer.size());
        test_assert(bytes_read == stream->size(), "应该读取完整文件");
        test_assert(stream->eof(), "读取后应该在 EOF");
        test_assert(stream->position() == stream->size(), "位置应该等于文件大小");
        
        // 验证数据格式和 MD5
        test_assert(verify_test_data(buffer, "SPLIT1:"), "分卷文件 1 数据格式和 MD5 验证应该通过");
        
        std::cout << "  成功读取分卷 ZIP 中的文件，大小: " << bytes_read << " 字节" << std::endl;
    }
    
    // 测试其他文件
    auto stream2 = zip->open_stream("split_test2.txt");
    if (stream2) {
        test_assert(stream2->size() > 0, "第二个文件大小应该大于 0");
        std::vector<char> buffer2(stream2->size());
        std::size_t bytes_read2 = stream2->read(buffer2.data(), buffer2.size());
        test_assert(bytes_read2 == stream2->size(), "应该读取完整文件");
        test_assert(verify_test_data(buffer2, "SPLIT2:"), "分卷文件 2 数据格式和 MD5 验证应该通过");
        std::cout << "  成功打开第二个文件，大小: " << stream2->size() << " 字节" << std::endl;
    }
    
    auto stream3 = zip->open_stream("split_test3.txt");
    if (stream3) {
        test_assert(stream3->size() > 0, "第三个文件大小应该大于 0");
        std::vector<char> buffer3(stream3->size());
        std::size_t bytes_read3 = stream3->read(buffer3.data(), buffer3.size());
        test_assert(bytes_read3 == stream3->size(), "应该读取完整文件");
        test_assert(verify_test_data(buffer3, "SPLIT3:"), "分卷文件 3 数据格式和 MD5 验证应该通过");
        std::cout << "  成功打开第三个文件，大小: " << stream3->size() << " 字节" << std::endl;
    }
    
    std::cout << "  分卷 ZIP 测试通过" << std::endl;
}

// 测试错误路径
void test_error_paths() {
    std::cout << "测试错误路径..." << std::endl;
    
    // 测试不存在的文件
    auto zip1 = xbh_zip::create_from_path("nonexistent.zip");
    test_assert(!zip1 || !zip1->is_open(), "不存在的文件应该返回 nullptr 或 is_open() == false");
    
    // 测试损坏的文件（这里我们创建一个简单的损坏文件）
    std::string corrupt_file = "tests/data/corrupt.zip";
    std::ofstream corrupt(corrupt_file, std::ios::binary);
    corrupt.write("NOT A ZIP FILE", 14);
    corrupt.close();
    
    auto zip2 = xbh_zip::create_from_path(corrupt_file);
    if (zip2) {
        test_assert(!zip2->is_open() || !zip2->verify(), "损坏的文件应该验证失败");
    } else {
        // 也可能返回 nullptr
        test_assert(true, "损坏的文件可以返回 nullptr");
    }
    
    std::cout << "  错误路径测试通过" << std::endl;
}

int main() {
    std::cout << "开始运行 ZIP 读取器测试..." << std::endl;
    
    try {
        test_basic_zip();
        test_zip64();
        test_split_zip();
        test_error_paths();
        
        std::cout << "\n所有测试完成！" << std::endl;
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "测试异常: " << e.what() << std::endl;
        return 1;
    }
}
