#include "../include/xbh_zip.h"
#include <fstream>
#include <unordered_map>
#include <vector>
#include <stdexcept>
#include <cstring>
#include <filesystem>
#include <algorithm>
#include <iostream>
#include <zlib.h>
#include <openssl/sha.h>
#include <openssl/rsa.h>
#include <openssl/pem.h>
#include <openssl/err.h>
#include <openssl/evp.h>

// ZIP 文件结构常量
namespace zip_constants {
    constexpr std::uint32_t EOCD_SIGNATURE = 0x06054b50;
    constexpr std::uint32_t ZIP64_EOCD_SIGNATURE = 0x06064b50;
    constexpr std::uint32_t ZIP64_LOCATOR_SIGNATURE = 0x07064b50;
    constexpr std::uint32_t CENTRAL_DIR_SIGNATURE = 0x02014b50;
    constexpr std::uint32_t LOCAL_FILE_HEADER_SIGNATURE = 0x04034b50;
    
    constexpr std::uint16_t COMPRESSION_STORE = 0;
    constexpr std::uint16_t COMPRESSION_DEFLATE = 8;
    
    constexpr std::uint16_t ZIP64_EXTRA_FIELD_ID = 0x0001;
    constexpr std::uint16_t MAX_COMMENT_LENGTH = 65535;
    constexpr std::size_t EOCD_MIN_SIZE = 22;
    constexpr std::size_t ZIP64_EOCD_FIXED_SIZE = 56;
    constexpr std::size_t ZIP64_LOCATOR_SIZE = 20;
    constexpr std::size_t SIGNATURE_SIZE = 256; // SHA256+RSA 签名大小（256 字节）
}

// End of Central Directory 记录
struct EOCD {
    std::uint16_t disk_number;
    std::uint16_t disk_with_cd;
    std::uint16_t cd_entries_on_disk;
    std::uint16_t total_cd_entries;
    std::uint32_t cd_size;
    std::uint32_t cd_offset;
    std::uint16_t comment_length;
};

// ZIP64 End of Central Directory 记录
struct ZIP64_EOCD {
    std::uint64_t cd_size;
    std::uint64_t cd_offset;
    std::uint64_t total_cd_entries;
    std::uint64_t cd_entries_on_disk;
    std::uint64_t disk_number;
    std::uint64_t disk_with_cd;
};

// ZIP 文件条目信息
struct ZipEntry {
    std::string filename;
    std::uint64_t local_header_offset;
    std::uint64_t compressed_size;
    std::uint64_t uncompressed_size;
    std::uint16_t compression_method;
    bool is_zip64;
};

// xbh_zip_file 类：统一处理单个文件和 split 模式的分卷文件
class xbh_zip_file {
private:
    struct VolumeInfo {
        std::shared_ptr<std::ifstream> file;
        std::uint64_t size;
        std::uint64_t cumulative_offset; // 累积偏移量（之前所有分卷的总大小）
    };
    
    std::vector<VolumeInfo> volumes_;
    std::uint64_t total_size_;
    std::string base_path_;
    bool has_signature_;
    
    // 根据全局偏移量找到对应的分卷索引和本地偏移量
    std::pair<std::size_t, std::uint64_t> find_volume(std::uint64_t global_offset) const {
        for (std::size_t i = 0; i < volumes_.size(); ++i) {
            if (global_offset < volumes_[i].cumulative_offset + volumes_[i].size) {
                return {i, global_offset - volumes_[i].cumulative_offset};
            }
        }
        // 如果超出范围，返回最后一个分卷
        if (!volumes_.empty()) {
            return {volumes_.size() - 1, volumes_.back().size};
        }
        return {0, 0};
    }
    
public:
    xbh_zip_file() : total_size_(0), has_signature_(false) {}
    
    // 打开 ZIP 文件（单个文件或 split 模式的分卷）
    bool open(const std::string& path) {
        base_path_ = path;
        volumes_.clear();
        total_size_ = 0;
        has_signature_ = false;
        
        if (!std::filesystem::exists(path)) {
            return false;
        }
        
        // 获取文件路径和基础名称
        std::filesystem::path fs_path(path);
        std::string base_name = fs_path.stem().string();
        std::string extension = fs_path.extension().string();
        std::string directory = fs_path.parent_path().string();
        
        // 标准 split 模式：第一个分卷是 .zip，后续是 .z01, .z02, ...
        // 打开第一个分卷 (.zip)
        auto file = std::make_shared<std::ifstream>(path, std::ios::binary);
        if (!file->is_open()) {
            return false;
        }
        
        file->seekg(0, std::ios::end);
        std::streamoff file_size = file->tellg();
        file->seekg(0, std::ios::beg);
        
        VolumeInfo info;
        info.file = file;
        info.size = static_cast<std::uint64_t>(file_size);
        info.cumulative_offset = 0;
        volumes_.push_back(info);
        total_size_ = info.size;
        
        // 尝试打开后续分卷 (.z01, .z02, ...)
        std::size_t volume_index = 1;
        while (true) {
            char volume_suffix[16];
            std::snprintf(volume_suffix, sizeof(volume_suffix), ".z%02zu", volume_index);
            std::string volume_path;
            if (directory.empty()) {
                volume_path = base_name + volume_suffix;
            } else {
                volume_path = directory + "/" + base_name + volume_suffix;
            }
            
            if (!std::filesystem::exists(volume_path)) {
                break; // 没有更多分卷
            }
            
            auto vol_file = std::make_shared<std::ifstream>(volume_path, std::ios::binary);
            if (!vol_file->is_open()) {
                break;
            }
            
            vol_file->seekg(0, std::ios::end);
            std::streamoff vol_size = vol_file->tellg();
            vol_file->seekg(0, std::ios::beg);
            
            VolumeInfo vol_info;
            vol_info.file = vol_file;
            vol_info.size = static_cast<std::uint64_t>(vol_size);
            vol_info.cumulative_offset = total_size_;
            volumes_.push_back(vol_info);
            total_size_ += vol_info.size;
            
            volume_index++;
        }
        
        return !volumes_.empty();
    }
    
    // 从指定偏移量读取数据
    std::size_t read(std::uint64_t offset, void* buf, std::size_t size) {
        if (volumes_.empty() || offset >= total_size_) {
            return 0;
        }
        
        std::size_t total_read = 0;
        std::uint8_t* output = static_cast<std::uint8_t*>(buf);
        
        while (size > 0 && offset < total_size_) {
            auto [vol_idx, local_offset] = find_volume(offset);
            if (vol_idx >= volumes_.size()) {
                break;
            }
            
            const auto& vol = volumes_[vol_idx];
            std::uint64_t remaining_in_volume = vol.size - local_offset;
            std::size_t to_read = static_cast<std::size_t>(std::min(
                static_cast<std::uint64_t>(size), remaining_in_volume));
            
            vol.file->seekg(static_cast<std::streamoff>(local_offset));
            vol.file->read(reinterpret_cast<char*>(output), to_read);
            std::size_t bytes_read = vol.file->gcount();
            
            if (bytes_read == 0) {
                break;
            }
            
            output += bytes_read;
            total_read += bytes_read;
            size -= bytes_read;
            offset += bytes_read;
        }
        
        return total_read;
    }
    
    // 定位到指定偏移量
    bool seek(std::uint64_t offset) {
        if (volumes_.empty() || offset >= total_size_) {
            return false;
        }
        
        auto [vol_idx, local_offset] = find_volume(offset);
        if (vol_idx >= volumes_.size()) {
            return false;
        }
        
        volumes_[vol_idx].file->seekg(static_cast<std::streamoff>(local_offset));
        return true;
    }
    
    // 获取文件总大小
    std::uint64_t size() const {
        return total_size_;
    }
    
    // 检查是否为空
    bool empty() const {
        return volumes_.empty();
    }
    
    // 检查是否有签名
    bool has_signature() const {
        return has_signature_;
    }
    
    // 验证 RSA 签名
    bool verify_signature(const std::string& public_key_path) {
        if (!has_signature_ || total_size_ < zip_constants::SIGNATURE_SIZE) {
            return false;
        }
        
        // 读取签名（文件末尾 256 字节）
        std::vector<unsigned char> signature(zip_constants::SIGNATURE_SIZE);
        std::uint64_t signature_offset = total_size_ - zip_constants::SIGNATURE_SIZE;
        std::size_t sig_bytes_read = read(signature_offset, signature.data(), zip_constants::SIGNATURE_SIZE);
        if (sig_bytes_read != zip_constants::SIGNATURE_SIZE) {
            return false;
        }
        
        // 流式计算 SHA256 哈希（不将整个文件读入内存）
        std::uint64_t zip_data_size = total_size_ - zip_constants::SIGNATURE_SIZE;
        unsigned char hash[SHA256_DIGEST_LENGTH];
        EVP_MD_CTX* mdctx = EVP_MD_CTX_new();
        if (!mdctx) {
            return false;
        }
        
        if (EVP_DigestInit_ex(mdctx, EVP_sha256(), nullptr) != 1) {
            EVP_MD_CTX_free(mdctx);
            return false;
        }
        
        // 分块读取并更新哈希
        constexpr std::size_t BUFFER_SIZE = 65536; // 64KB 缓冲区
        std::vector<unsigned char> buffer(BUFFER_SIZE);
        std::uint64_t offset = 0;
        
        while (offset < zip_data_size) {
            std::size_t to_read = (zip_data_size - offset < BUFFER_SIZE) 
                ? static_cast<std::size_t>(zip_data_size - offset) 
                : BUFFER_SIZE;
            
            std::size_t bytes_read = read(offset, buffer.data(), to_read);
            if (bytes_read == 0) {
                EVP_MD_CTX_free(mdctx);
                return false;
            }
            
            if (EVP_DigestUpdate(mdctx, buffer.data(), bytes_read) != 1) {
                EVP_MD_CTX_free(mdctx);
                return false;
            }
            
            offset += bytes_read;
        }
        
        unsigned int hash_len;
        if (EVP_DigestFinal_ex(mdctx, hash, &hash_len) != 1 || hash_len != SHA256_DIGEST_LENGTH) {
            EVP_MD_CTX_free(mdctx);
            return false;
        }
        
        EVP_MD_CTX_free(mdctx);
        
        // 加载公钥
        FILE* key_file = fopen(public_key_path.c_str(), "r");
        if (!key_file) {
            return false;
        }
        
        EVP_PKEY* public_key = PEM_read_PUBKEY(key_file, nullptr, nullptr, nullptr);
        fclose(key_file);
        
        if (!public_key) {
            return false;
        }
        
        // 验证签名
        EVP_PKEY_CTX* ctx = EVP_PKEY_CTX_new(public_key, nullptr);
        if (!ctx) {
            EVP_PKEY_free(public_key);
            return false;
        }
        
        bool result = false;
        if (EVP_PKEY_verify_init(ctx) > 0) {
            if (EVP_PKEY_CTX_set_rsa_padding(ctx, RSA_PKCS1_PADDING) > 0) {
                if (EVP_PKEY_CTX_set_signature_md(ctx, EVP_sha256()) > 0) {
                    int ret = EVP_PKEY_verify(ctx, signature.data(), signature.size(), hash, SHA256_DIGEST_LENGTH);
                    result = (ret == 1);
                }
            }
        }
        
        EVP_PKEY_CTX_free(ctx);
        EVP_PKEY_free(public_key);
        
        return result;
    }
    
    // 从指定偏移量读取小端序整数
    template<typename T>
    T read_le_at(std::uint64_t& offset) {
        T value = 0;
        std::size_t read_bytes = read(offset, &value, sizeof(T));
        if (read_bytes == sizeof(T)) {
            offset += sizeof(T);
        }
        return value;
    }
    
    // 从指定偏移量读取字符串
    std::string read_string_at(std::uint64_t& offset, std::size_t length) {
        std::vector<char> buf(length);
        read(offset, buf.data(), length);
        offset += length;
        return std::string(buf.data(), length);
    }
    
    // 查找 EOCD
    bool find_eocd(EOCD& eocd, std::uint64_t& zip64_eocd_offset) {
        std::uint64_t file_size = size();
        
        if (file_size < zip_constants::EOCD_MIN_SIZE) {
            return false;
        }
        
        // 搜索范围：最多向前搜索 MAX_COMMENT_LENGTH + EOCD_MIN_SIZE
        std::uint64_t search_start = (file_size > zip_constants::MAX_COMMENT_LENGTH + zip_constants::EOCD_MIN_SIZE) 
            ? file_size - zip_constants::MAX_COMMENT_LENGTH - zip_constants::EOCD_MIN_SIZE 
            : 0;
        
        std::uint64_t search_end = file_size - zip_constants::EOCD_MIN_SIZE;
        for (std::uint64_t pos = search_end; pos >= search_start && pos < file_size; --pos) {
            std::uint64_t offset = pos;
            std::uint32_t signature = read_le_at<std::uint32_t>(offset);
            if (signature == zip_constants::EOCD_SIGNATURE) {
                // 读取 EOCD 结构
                eocd.disk_number = read_le_at<std::uint16_t>(offset);
                eocd.disk_with_cd = read_le_at<std::uint16_t>(offset);
                eocd.cd_entries_on_disk = read_le_at<std::uint16_t>(offset);
                eocd.total_cd_entries = read_le_at<std::uint16_t>(offset);
                eocd.cd_size = read_le_at<std::uint32_t>(offset);
                eocd.cd_offset = read_le_at<std::uint32_t>(offset);
                eocd.comment_length = read_le_at<std::uint16_t>(offset);
                
                // 计算 EOCD 结束位置（EOCD 固定部分 22 字节 + comment 长度）
                std::uint64_t eocd_end = pos + 22 + eocd.comment_length;
                
                // 检查 EOCD 结束后是否还有 SIGNATURE_SIZE 字节的数据
                if (file_size >= eocd_end + zip_constants::SIGNATURE_SIZE) {
                    has_signature_ = true;
                } else {
                    has_signature_ = false;
                }
                
                // 检查是否需要 ZIP64
                if (eocd.cd_offset == 0xFFFFFFFF || 
                    eocd.cd_entries_on_disk == 0xFFFF ||
                    eocd.total_cd_entries == 0xFFFF ||
                    eocd.cd_size == 0xFFFFFFFF) {
                    // 查找 ZIP64 Locator（在 EOCD 之前）
                    if (pos >= zip_constants::ZIP64_LOCATOR_SIZE) {
                        std::uint64_t locator_pos = pos - zip_constants::ZIP64_LOCATOR_SIZE;
                        std::uint64_t locator_offset = locator_pos;
                        std::uint32_t locator_sig = read_le_at<std::uint32_t>(locator_offset);
                        if (locator_sig == zip_constants::ZIP64_LOCATOR_SIGNATURE) {
                            // 读取 ZIP64 EOCD 偏移
                            locator_offset = locator_pos + 8;
                            zip64_eocd_offset = read_le_at<std::uint64_t>(locator_offset);
                        }
                    }
                }
                return true;
            }
        }
        return false;
    }
    
    // 解析 ZIP64 EOCD
    bool parse_zip64_eocd(std::uint64_t offset, ZIP64_EOCD& zip64_eocd) {
        std::uint64_t current_offset = offset;
        std::uint32_t signature = read_le_at<std::uint32_t>(current_offset);
        if (signature != zip_constants::ZIP64_EOCD_SIGNATURE) {
            return false;
        }
        
        // 跳过 size of ZIP64 end of central directory record (8 bytes) 和 signature (4 bytes)
        current_offset = offset + 8 + 4;
        
        [[maybe_unused]] std::uint16_t version_made_by = read_le_at<std::uint16_t>(current_offset);
        [[maybe_unused]] std::uint16_t version_needed = read_le_at<std::uint16_t>(current_offset);
        [[maybe_unused]] std::uint32_t disk_number = read_le_at<std::uint32_t>(current_offset);
        [[maybe_unused]] std::uint32_t disk_with_cd = read_le_at<std::uint32_t>(current_offset);
        
        zip64_eocd.cd_entries_on_disk = read_le_at<std::uint64_t>(current_offset);
        zip64_eocd.total_cd_entries = read_le_at<std::uint64_t>(current_offset);
        zip64_eocd.cd_size = read_le_at<std::uint64_t>(current_offset);
        zip64_eocd.cd_offset = read_le_at<std::uint64_t>(current_offset);
        
        return true;
    }
    
    // 解析 ZIP64 Extra Field
    void parse_zip64_extra_field(std::uint64_t& offset, std::uint16_t extra_length,
                                  std::uint32_t uncompressed_size_32,
                                  std::uint32_t compressed_size_32,
                                  std::uint32_t local_header_offset_32,
                                  std::uint64_t& uncompressed_size,
                                  std::uint64_t& compressed_size,
                                  std::uint64_t& local_header_offset) {
        std::uint64_t start_offset = offset;
        std::uint64_t remaining = extra_length;
        
        uncompressed_size = uncompressed_size_32;
        compressed_size = compressed_size_32;
        local_header_offset = local_header_offset_32;
        
        while (remaining >= 4) {
            std::uint16_t field_id = read_le_at<std::uint16_t>(offset);
            std::uint16_t field_size = read_le_at<std::uint16_t>(offset);
            remaining -= 4;
            
            if (field_size > remaining) break;
            
            if (field_id == zip_constants::ZIP64_EXTRA_FIELD_ID) {
                std::uint64_t field_start = offset;
                if (uncompressed_size_32 == 0xFFFFFFFF) {
                    uncompressed_size = read_le_at<std::uint64_t>(offset);
                }
                if (compressed_size_32 == 0xFFFFFFFF) {
                    compressed_size = read_le_at<std::uint64_t>(offset);
                }
                if (local_header_offset_32 == 0xFFFFFFFF) {
                    local_header_offset = read_le_at<std::uint64_t>(offset);
                }
                offset = field_start + field_size;
                break;
            } else {
                offset += field_size;
            }
            remaining -= field_size;
        }
        
        // 确保偏移量正确
        offset = start_offset + extra_length;
    }
};

// ZIP 流实现
class xbh_zip_stream_zlib : public xbh_zip_stream {
private:
    std::shared_ptr<xbh_zip_file> zip_file_;
    std::uint64_t data_offset_;
    std::uint64_t compressed_size_;
    std::uint64_t uncompressed_size_;
    std::uint16_t compression_method_;
    std::string filename_;
    std::uint64_t position_;
    bool eof_flag_;
    
    z_stream zstream_;
    bool zstream_initialized_;
    std::vector<std::uint8_t> input_buffer_;
    std::uint64_t compressed_position_; // 当前压缩数据读取位置
    static constexpr std::size_t BUFFER_SIZE = 65536; // 64KB
    
    bool init_zstream() {
        if (zstream_initialized_) {
            inflateEnd(&zstream_);
        }
        std::memset(&zstream_, 0, sizeof(zstream_));
        int ret = inflateInit2(&zstream_, -MAX_WBITS);
        zstream_initialized_ = (ret == Z_OK);
        return zstream_initialized_;
    }
    
public:
    xbh_zip_stream_zlib(std::shared_ptr<xbh_zip_file> zip_file,
                        std::uint64_t data_offset,
                        std::uint64_t compressed_size,
                        std::uint64_t uncompressed_size,
                        std::uint16_t compression_method,
                        const std::string& filename)
        : zip_file_(zip_file)
        , data_offset_(data_offset)
        , compressed_size_(compressed_size)
        , uncompressed_size_(uncompressed_size)
        , compression_method_(compression_method)
        , filename_(filename)
        , position_(0)
        , eof_flag_(false)
        , zstream_initialized_(false)
        , input_buffer_(BUFFER_SIZE)
        , compressed_position_(0)
    {
        std::memset(&zstream_, 0, sizeof(zstream_));
        if (compression_method_ == zip_constants::COMPRESSION_DEFLATE) {
            init_zstream();
            if (zip_file_) {
                zip_file_->seek(data_offset_);
            }
            zstream_.avail_in = 0;
        }
    }
    
    ~xbh_zip_stream_zlib() {
        if (zstream_initialized_) {
            inflateEnd(&zstream_);
        }
    }
    
    std::size_t read(void* buf, std::size_t size) override {
        if (eof_flag_ || position_ >= uncompressed_size_) {
            eof_flag_ = true;
            return 0;
        }
        
        if (compression_method_ == zip_constants::COMPRESSION_STORE) {
            // Store 方法：直接读取
            std::size_t remaining = uncompressed_size_ - position_;
            std::size_t to_read = (size < remaining) ? size : remaining;
            
            std::size_t bytes_read = zip_file_->read(data_offset_ + position_, buf, to_read);
            position_ += bytes_read;
            
            if (position_ >= uncompressed_size_) {
                eof_flag_ = true;
            }
            return bytes_read;
        } else if (compression_method_ == zip_constants::COMPRESSION_DEFLATE) {
            // Deflate 方法：使用 zlib 顺序解压
            if (!zstream_initialized_) {
                return 0;
            }
            
            zstream_.next_out = static_cast<std::uint8_t*>(buf);
            zstream_.avail_out = size;
            
            while (zstream_.avail_out > 0 && position_ < uncompressed_size_) {
                if (zstream_.avail_in == 0) {
                    // 读取更多压缩数据
                    if (compressed_position_ >= compressed_size_) {
                        break;
                    }
                    
                    std::uint64_t remaining_compressed = compressed_size_ - compressed_position_;
                    std::size_t to_read = (BUFFER_SIZE < remaining_compressed) ? BUFFER_SIZE : remaining_compressed;
                    
                    std::size_t bytes_read = zip_file_->read(data_offset_ + compressed_position_, input_buffer_.data(), to_read);
                    
                    if (bytes_read == 0) {
                        break;
                    }
                    compressed_position_ += bytes_read;
                    zstream_.next_in = input_buffer_.data();
                    zstream_.avail_in = bytes_read;
                }
                
                int ret = inflate(&zstream_, Z_NO_FLUSH);
                if (ret == Z_STREAM_END) {
                    eof_flag_ = true;
                    break;
                } else if (ret != Z_OK && ret != Z_BUF_ERROR) {
                    break;
                }
            }
            
            std::size_t bytes_read = size - zstream_.avail_out;
            position_ += bytes_read;
            
            if (position_ >= uncompressed_size_) {
                eof_flag_ = true;
            }
            return bytes_read;
        }
        
        return 0;
    }
    
    void reset() override {
        position_ = 0;
        eof_flag_ = false;
        compressed_position_ = 0;
        if (compression_method_ == zip_constants::COMPRESSION_DEFLATE) {
            if (zstream_initialized_) {
                inflateEnd(&zstream_);
                zstream_initialized_ = false;
            }
            init_zstream();
        }
        if (zip_file_) {
            zip_file_->seek(data_offset_);
        }
        if (compression_method_ == zip_constants::COMPRESSION_DEFLATE) {
            zstream_.avail_in = 0;
        }
    }
    
    bool eof() const override {
        return eof_flag_;
    }
    
    std::uint64_t position() const override {
        return position_;
    }
    
    std::uint64_t size() const override {
        return uncompressed_size_;
    }
    
    const std::string& filename() const override {
        return filename_;
    }
};

// ZIP 实现
class xbh_zip_zlib : public xbh_zip {
private:
    std::shared_ptr<xbh_zip_file> zip_file_;
    std::unordered_map<std::string, ZipEntry> entries_;
    bool is_open_;
    std::string file_path_;
    
    bool parse_zip() {
        try {
            auto zip_file = std::make_shared<xbh_zip_file>();
            if (!zip_file->open(file_path_)) {
                return false;
            }
            
            EOCD eocd;
            std::uint64_t zip64_eocd_offset = 0;
            
            if (zip_file->find_eocd(eocd, zip64_eocd_offset)) {
                zip_file_ = zip_file;
                return parse_zip_entries(eocd, zip64_eocd_offset);
            }
            
            return false;
        } catch (...) {
            return false;
        }
    }
    
    bool parse_zip_entries(const EOCD& eocd, std::uint64_t zip64_eocd_offset) {
        try {
            ZIP64_EOCD zip64_eocd;
            std::uint64_t cd_offset;
            std::uint64_t total_entries;
            
            // 解析 ZIP64 EOCD（如果存在）
            if (zip64_eocd_offset != 0) {
                if (!zip_file_ || !zip_file_->parse_zip64_eocd(zip64_eocd_offset, zip64_eocd)) {
                    return false;
                }
                cd_offset = zip64_eocd.cd_offset;
                total_entries = zip64_eocd.total_cd_entries;
            } else {
                cd_offset = eocd.cd_offset;
                total_entries = eocd.total_cd_entries;
            }
            
            // 解析中央目录
            std::uint64_t current_offset = cd_offset;
            
            for (std::uint64_t i = 0; i < total_entries; ++i) {
                std::uint32_t signature = zip_file_->read_le_at<std::uint32_t>(current_offset);
                if (signature != zip_constants::CENTRAL_DIR_SIGNATURE) {
                    return false;
                }
                
                [[maybe_unused]] std::uint16_t version_made_by = zip_file_->read_le_at<std::uint16_t>(current_offset);
                [[maybe_unused]] std::uint16_t version_needed = zip_file_->read_le_at<std::uint16_t>(current_offset);
                std::uint16_t general_purpose_bit = zip_file_->read_le_at<std::uint16_t>(current_offset);
                
                // 检查加密标志
                if (general_purpose_bit & 0x0001) {
                    // 加密文件，不支持，需要跳过整个条目
                    [[maybe_unused]] std::uint16_t compression_method = zip_file_->read_le_at<std::uint16_t>(current_offset);
                    [[maybe_unused]] std::uint16_t last_mod_time = zip_file_->read_le_at<std::uint16_t>(current_offset);
                    [[maybe_unused]] std::uint16_t last_mod_date = zip_file_->read_le_at<std::uint16_t>(current_offset);
                    [[maybe_unused]] std::uint32_t crc32 = zip_file_->read_le_at<std::uint32_t>(current_offset);
                    [[maybe_unused]] std::uint32_t compressed_size_32 = zip_file_->read_le_at<std::uint32_t>(current_offset);
                    [[maybe_unused]] std::uint32_t uncompressed_size_32 = zip_file_->read_le_at<std::uint32_t>(current_offset);
                    std::uint16_t filename_length = zip_file_->read_le_at<std::uint16_t>(current_offset);
                    std::uint16_t extra_field_length = zip_file_->read_le_at<std::uint16_t>(current_offset);
                    std::uint16_t file_comment_length = zip_file_->read_le_at<std::uint16_t>(current_offset);
                    [[maybe_unused]] std::uint16_t disk_number_start = zip_file_->read_le_at<std::uint16_t>(current_offset);
                    [[maybe_unused]] std::uint16_t internal_file_attrs = zip_file_->read_le_at<std::uint16_t>(current_offset);
                    [[maybe_unused]] std::uint32_t external_file_attrs = zip_file_->read_le_at<std::uint32_t>(current_offset);
                    [[maybe_unused]] std::uint32_t local_header_offset_32 = zip_file_->read_le_at<std::uint32_t>(current_offset);
                    
                    // 跳过文件名、额外字段和注释
                    current_offset += filename_length + extra_field_length + file_comment_length;
                    continue;
                }
                
                std::uint16_t compression_method = zip_file_->read_le_at<std::uint16_t>(current_offset);
                if (compression_method != zip_constants::COMPRESSION_STORE &&
                    compression_method != zip_constants::COMPRESSION_DEFLATE) {
                    // 不支持的压缩方法，跳过
                    [[maybe_unused]] std::uint16_t last_mod_time = zip_file_->read_le_at<std::uint16_t>(current_offset);
                    [[maybe_unused]] std::uint16_t last_mod_date = zip_file_->read_le_at<std::uint16_t>(current_offset);
                    [[maybe_unused]] std::uint32_t crc32 = zip_file_->read_le_at<std::uint32_t>(current_offset);
                    [[maybe_unused]] std::uint32_t compressed_size_32 = zip_file_->read_le_at<std::uint32_t>(current_offset);
                    [[maybe_unused]] std::uint32_t uncompressed_size_32 = zip_file_->read_le_at<std::uint32_t>(current_offset);
                    std::uint16_t filename_length = zip_file_->read_le_at<std::uint16_t>(current_offset);
                    std::uint16_t extra_field_length = zip_file_->read_le_at<std::uint16_t>(current_offset);
                    std::uint16_t file_comment_length = zip_file_->read_le_at<std::uint16_t>(current_offset);
                    [[maybe_unused]] std::uint16_t disk_number_start = zip_file_->read_le_at<std::uint16_t>(current_offset);
                    [[maybe_unused]] std::uint16_t internal_file_attrs = zip_file_->read_le_at<std::uint16_t>(current_offset);
                    [[maybe_unused]] std::uint32_t external_file_attrs = zip_file_->read_le_at<std::uint32_t>(current_offset);
                    [[maybe_unused]] std::uint32_t local_header_offset_32 = zip_file_->read_le_at<std::uint32_t>(current_offset);
                    
                    current_offset += filename_length + extra_field_length + file_comment_length;
                    continue;
                }
                
                [[maybe_unused]] std::uint16_t last_mod_time = zip_file_->read_le_at<std::uint16_t>(current_offset);
                [[maybe_unused]] std::uint16_t last_mod_date = zip_file_->read_le_at<std::uint16_t>(current_offset);
                [[maybe_unused]] std::uint32_t crc32 = zip_file_->read_le_at<std::uint32_t>(current_offset);
                std::uint32_t compressed_size_32 = zip_file_->read_le_at<std::uint32_t>(current_offset);
                std::uint32_t uncompressed_size_32 = zip_file_->read_le_at<std::uint32_t>(current_offset);
                std::uint16_t filename_length = zip_file_->read_le_at<std::uint16_t>(current_offset);
                std::uint16_t extra_field_length = zip_file_->read_le_at<std::uint16_t>(current_offset);
                std::uint16_t file_comment_length = zip_file_->read_le_at<std::uint16_t>(current_offset);
                [[maybe_unused]] std::uint16_t disk_number_start = zip_file_->read_le_at<std::uint16_t>(current_offset);
                [[maybe_unused]] std::uint16_t internal_file_attrs = zip_file_->read_le_at<std::uint16_t>(current_offset);
                [[maybe_unused]] std::uint32_t external_file_attrs = zip_file_->read_le_at<std::uint32_t>(current_offset);
                std::uint32_t local_header_offset_32 = zip_file_->read_le_at<std::uint32_t>(current_offset);
                
                std::string filename = zip_file_->read_string_at(current_offset, filename_length);
                
                ZipEntry entry;
                entry.filename = filename;
                entry.compression_method = compression_method;
                entry.is_zip64 = (compressed_size_32 == 0xFFFFFFFF ||
                                 uncompressed_size_32 == 0xFFFFFFFF ||
                                 local_header_offset_32 == 0xFFFFFFFF);
                
                // 解析 ZIP64 Extra Field
                zip_file_->parse_zip64_extra_field(current_offset, extra_field_length,
                                                  uncompressed_size_32, compressed_size_32, local_header_offset_32,
                                                  entry.uncompressed_size, entry.compressed_size, entry.local_header_offset);
                
                // 跳过文件注释
                current_offset += file_comment_length;
                
                entries_[filename] = entry;
            }
            
            return true;
        } catch (...) {
            return false;
        }
    }
    
    std::uint64_t get_data_offset(const ZipEntry& entry) {
        if (!zip_file_) {
            return 0;
        }
        std::uint64_t offset = entry.local_header_offset;
        std::uint32_t signature = zip_file_->read_le_at<std::uint32_t>(offset);
        if (signature != zip_constants::LOCAL_FILE_HEADER_SIGNATURE) {
            return 0;
        }
        
        // 跳过 Local File Header
        [[maybe_unused]] std::uint16_t version = zip_file_->read_le_at<std::uint16_t>(offset);
        [[maybe_unused]] std::uint16_t flags = zip_file_->read_le_at<std::uint16_t>(offset);
        [[maybe_unused]] std::uint16_t compression = zip_file_->read_le_at<std::uint16_t>(offset);
        [[maybe_unused]] std::uint16_t mod_time = zip_file_->read_le_at<std::uint16_t>(offset);
        [[maybe_unused]] std::uint16_t mod_date = zip_file_->read_le_at<std::uint16_t>(offset);
        [[maybe_unused]] std::uint32_t crc32 = zip_file_->read_le_at<std::uint32_t>(offset);
        [[maybe_unused]] std::uint32_t comp_size_32 = zip_file_->read_le_at<std::uint32_t>(offset);
        [[maybe_unused]] std::uint32_t uncomp_size_32 = zip_file_->read_le_at<std::uint32_t>(offset);
        std::uint16_t filename_len = zip_file_->read_le_at<std::uint16_t>(offset);
        std::uint16_t extra_len = zip_file_->read_le_at<std::uint16_t>(offset);
        
        std::uint64_t data_offset = entry.local_header_offset + 30 + filename_len + extra_len;
        return data_offset;
    }
    
public:
    xbh_zip_zlib(const std::string& path) : is_open_(false), file_path_(path) {
        is_open_ = parse_zip();
    }
    
    std::unique_ptr<xbh_zip_stream> open_stream(const std::string& filename) override {
        // 查找以给定文件名结尾的条目（例如：scatter.txt 可以匹配 merged/MT8189_Android_scatter.txt）
        for (const auto& pair : entries_) {
            const std::string& entry_filename = pair.first;
            if (entry_filename.length() >= filename.length()) {
                // 检查是否以 filename 结尾
                if (entry_filename.compare(entry_filename.length() - filename.length(), 
                                          filename.length(), filename) == 0) {
                    const ZipEntry& entry = pair.second;
                    std::uint64_t data_offset = get_data_offset(entry);
                    if (data_offset != 0) {
                        return std::make_unique<xbh_zip_stream_zlib>(
                            zip_file_, data_offset, entry.compressed_size,
                            entry.uncompressed_size, entry.compression_method, entry.filename);
                    }
                }
            }
        }
        
        return nullptr;
    }
    
    bool is_open() const override {
        return is_open_;
    }
    
    bool verify(const std::string& public_key_path = "") override {
        if (!is_open_) {
            return false;
        }
        
        try {
            // 验证所有条目可以访问
            for (const auto& pair : entries_) {
                const ZipEntry& entry = pair.second;
                std::uint64_t data_offset = get_data_offset(entry);
                if (data_offset == 0) {
                    return false;
                }
            }
            
            // 如果提供了公钥路径，验证签名
            if (!public_key_path.empty()) {
                if (!zip_file_ || !zip_file_->has_signature()) {
                    return false; // 文件没有签名或文件未正确打开
                }
                
                return zip_file_->verify_signature(public_key_path);
            }
            
            return true;
        } catch (...) {
            return false;
        }
    }
};

// 工厂函数实现
std::unique_ptr<xbh_zip> xbh_zip::create_from_path(const std::string& path) {
    auto zip = std::make_unique<xbh_zip_zlib>(path);
    if (!zip->is_open()) {
        return nullptr;
    }
    return zip;
}

