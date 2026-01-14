#!/usr/bin/env python3
"""
创建测试 ZIP 文件用于测试
"""
import zipfile
import os
import subprocess
import tempfile
import shutil
import hashlib
import secrets

def generate_test_data(prefix, random_size):
    """
    生成测试数据，格式为: <PREFIX><random data><MD5 HEX>
    
    Args:
        prefix: 数据前缀（字符串）
        random_size: 随机数据的大小（字节数）
    
    Returns:
        (data, md5_hex): 生成的测试数据和 MD5 哈希值的十六进制字符串
    """
    # 生成随机数据
    random_data = secrets.token_bytes(random_size)
    
    # 计算 MD5 哈希值（对整个数据：prefix + random_data）
    # 注意：MD5 是对 prefix + random_data 计算的
    full_data = prefix.encode('utf-8') + random_data
    md5_hash = hashlib.md5(full_data).digest()
    md5_hex = md5_hash.hex().upper()
    
    # 组合数据：<PREFIX><random data><MD5 HEX>
    test_data = prefix.encode('utf-8') + random_data + md5_hex.encode('utf-8')
    
    return test_data, md5_hex

# 创建测试数据目录
os.makedirs("tests/data", exist_ok=True)

# 创建基本 ZIP 文件（非 ZIP64）
print("创建基本 ZIP 文件...")
with zipfile.ZipFile("tests/data/test_basic.zip", "w", zipfile.ZIP_DEFLATED) as zf:
    data1, md5_1 = generate_test_data("TEST1:", 1024)
    zf.writestr("test1.txt", data1)
    
    data2, md5_2 = generate_test_data("TEST2:", 2048)
    zf.writestr("test2.txt", data2)
    
    data3, md5_3 = generate_test_data("TEST3:", 512)
    zf.writestr("subdir/test3.txt", data3)
    
    print(f"  创建了 3 个文件，MD5: {md5_1[:8]}..., {md5_2[:8]}..., {md5_3[:8]}...")

print("基本 ZIP 文件创建完成: tests/data/test_basic.zip")

# 创建 Store 压缩的 ZIP 文件
print("创建 Store 压缩的 ZIP 文件...")
with zipfile.ZipFile("tests/data/test_store.zip", "w", zipfile.ZIP_STORED) as zf:
    data, md5 = generate_test_data("STORE:", 1536)
    zf.writestr("store1.txt", data)
    print(f"  创建了 1 个文件，MD5: {md5[:8]}...")

print("Store ZIP 文件创建完成: tests/data/test_store.zip")

# 创建分卷 ZIP 文件（split 模式）
# Split 模式格式：第一个分卷是 .zip，后续分卷是 .z01, .z02, .z03, ...
print("创建分卷 ZIP 文件（split 模式）...")
try:
    # 创建临时目录和测试文件
    with tempfile.TemporaryDirectory() as tmpdir:
        # 创建几个测试文件
        test_files = []
        for i in range(10):
            test_files.append(f"split_test{i+1}.txt")
            with open(os.path.join(tmpdir, test_files[i]), "wb") as f:
                f.write(generate_test_data(f"SPLIT{i+1}:", 200 * 1024)[0])
        
        # 先创建一个完整的 ZIP 文件
        full_zip_path = os.path.join(tmpdir, "full.zip")
        with zipfile.ZipFile(full_zip_path, "w", zipfile.ZIP_DEFLATED) as zf:
            for test_file in test_files:
                zf.write(os.path.join(tmpdir, test_file), test_file)
        
        # 读取完整 ZIP 文件
        with open(full_zip_path, "rb") as f:
            zip_data = f.read()
        
        # 删除已存在的分卷文件
        split_zip_path = os.path.join(os.getcwd(), "tests/data", "test_split.zip")
        if os.path.exists(split_zip_path):
            os.remove(split_zip_path)
        
        for i in range(1, 20):  # 从 .z01 开始检查
            vol_file = split_zip_path.replace(".zip", f".z{i:02d}")
            if os.path.exists(vol_file):
                os.remove(vol_file)
        
        # 手动分割为 split 模式：第一个分卷是 .zip，后续是 .z01, .z02, ...
        volume_size = 300 * 1024  # 300KB 每个分卷
        total_size = len(zip_data)
        volume_index = 0
        
        offset = 0
        while offset < total_size:
            chunk_size = min(volume_size, total_size - offset)
            chunk_data = zip_data[offset:offset + chunk_size]
            
            if volume_index == 0:
                # 第一个分卷是 .zip
                output_path = split_zip_path
            else:
                # 后续分卷是 .z01, .z02, ...
                output_path = split_zip_path.replace(".zip", f".z{volume_index:02d}")
            
            with open(output_path, "wb") as f:
                f.write(chunk_data)
            
            offset += chunk_size
            volume_index += 1
        
        print(f"Split 模式分卷 ZIP 文件创建完成: {split_zip_path}")
        # 列出创建的分卷文件
        split_files = [f for f in os.listdir("tests/data") if f.startswith("test_split")]
        print(f"  创建了 {len(split_files)} 个分卷文件:")
        for f in sorted(split_files):
            size = os.path.getsize(os.path.join("tests/data", f))
            print(f"    {f} ({size} 字节)")
        
        # 验证 split 模式格式：第一个应该是 .zip
        if "test_split.zip" in split_files:
            print("  ✓ 第一个分卷是 .zip 文件（split 模式正确）")
        else:
            print("  ⚠ 警告：第一个分卷不是 .zip 文件，可能不是 split 模式")
                
except Exception as e:
    print(f"警告：创建分卷 ZIP 时出错: {e}")
    import traceback
    traceback.print_exc()

# 注意：创建真正的 ZIP64 文件需要文件大小超过 4GB 或条目数超过 65535
# 这里我们创建一个小的 ZIP 文件，但具有 ZIP64 格式的结构
# 实际测试中，ZIP64 测试可能需要手动构造或使用特殊工具

print("\n测试数据创建完成！")
print("注意：ZIP64 测试文件需要手动创建或使用特殊工具生成")
