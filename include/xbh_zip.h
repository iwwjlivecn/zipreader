#ifndef XBH_ZIP_H
#define XBH_ZIP_H

#include <cstdint>
#include <cstddef>
#include <memory>
#include <string>

/**
 * ZIP 文件内单个文件的只读流接口
 * 
 * 约定：
 * - 只读 ZIP（含 ZIP64）
 * - 仅支持解压方法：Store (0) 和 Deflate (8)
 * - 不支持加密与写入
 */
class xbh_zip_stream {
public:
    virtual ~xbh_zip_stream() = default;

    /**
     * 读取数据到缓冲区
     * @param buf 输出缓冲区
     * @param size 要读取的字节数
     * @return 实际读取的字节数，0 表示到达文件末尾
     */
    virtual std::size_t read(void* buf, std::size_t size) = 0;

    /**
     * 重置流到开始位置
     */
    virtual void reset() = 0;

    /**
     * 检查是否到达文件末尾
     */
    virtual bool eof() const = 0;

    /**
     * 获取当前读取位置
     */
    virtual std::uint64_t position() const = 0;

    /**
     * 获取文件大小（解压后）
     */
    virtual std::uint64_t size() const = 0;

    /**
     * 获取文件名（ZIP 内的路径）
     */
    virtual const std::string& filename() const = 0;
};

/**
 * ZIP 文件只读接口
 */
class xbh_zip {
public:
    virtual ~xbh_zip() = default;

    /**
     * 打开 ZIP 文件内指定文件名的流
     * @param filename ZIP 内的文件路径或文件名后缀（例如："scatter.txt" 可以匹配 "merged/MT8189_Android_scatter.txt"）
     * @return 流指针，如果文件不存在则返回 nullptr
     */
    virtual std::unique_ptr<xbh_zip_stream> open_stream(const std::string& filename) = 0;

    /**
     * 检查 ZIP 文件是否成功打开
     */
    virtual bool is_open() const = 0;

    /**
     * 验证 ZIP 文件结构的有效性
     * @param public_key_path 可选：RSA 公钥文件路径，用于验证 ZIP 文件末尾的签名
     *                        如果提供，将验证 ZIP 文件末尾 256 字节的 SHA256+RSA 签名
     * @return true 如果结构有效（且签名验证通过，如果提供了公钥），false 否则
     */
    virtual bool verify(const std::string& public_key_path = "") = 0;

    /**
     * 从文件路径创建 ZIP 实例
     * @param path 文件系统路径
     * @return ZIP 实例指针，如果打开失败则返回 nullptr 或 is_open() == false 的实例
     */
    static std::unique_ptr<xbh_zip> create_from_path(const std::string& path);
};

#endif // XBH_ZIP_H
