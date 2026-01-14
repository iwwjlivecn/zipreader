#include "../include/xbh_zip.h"
#include <iostream>
#include <vector>
#include <string>

using namespace xbh;

int main(int argc, char* argv[]) {
    if (argc != 2) {
        std::cerr << "用法: " << argv[0] << " <zip_file_path>" << std::endl;
        return 1;
    }
    
    std::string zip_path = argv[1];
    
    // 创建 ZIP 实例
    auto zip = xbh_zip::create_from_path(zip_path);
    
    if (!zip || !zip->is_open()) {
        std::cerr << "错误: 无法打开 ZIP 文件: " << zip_path << std::endl;
        return 1;
    }
    
    // 验证 ZIP 文件
    if (!zip->verify()) {
        std::cerr << "警告: ZIP 文件验证失败" << std::endl;
        return 1;
    }
    
    std::cout << "ZIP 文件打开成功: " << zip_path << std::endl;
    std::cout << "\n文件列表:\n" << std::endl;
    
    // 示例：读取已知的文件名列表
    // 注意：实际应用中，你可能需要维护一个文件列表
    // 这里只是一个简单的示例，展示如何打开和读取文件
    
    std::vector<std::string> files_to_read = {
        "test1.txt",
        "test2.txt",
        "subdir/test3.txt"
    };
    
    for (const auto& filename : files_to_read) {
        auto stream = zip->open_stream(filename);
        if (stream) {
            std::cout << "文件名: " << stream->filename() << std::endl;
            std::cout << "大小: " << stream->size() << " 字节" << std::endl;
            
            // 读取文件内容
            std::vector<char> buffer(stream->size());
            std::size_t bytes_read = stream->read(buffer.data(), buffer.size());
            
            if (bytes_read > 0) {
                std::cout << "内容预览（前 100 字符）:" << std::endl;
                std::size_t preview_len = (bytes_read < 100) ? bytes_read : 100;
                std::cout.write(buffer.data(), preview_len);
                if (bytes_read > 100) {
                    std::cout << "...";
                }
                std::cout << std::endl;
            }
            std::cout << "---" << std::endl;
        } else {
            std::cout << "无法打开文件: " << filename << std::endl;
        }
    }
    
    return 0;
}
