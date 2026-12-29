#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kv {

// 布隆过滤器：用于在查 SSTable 前快速排除“肯定不存在”的 key。
// 采用双哈希（h1 + i*h2）模拟多个独立哈希函数，位数组按字节存储。
// 只保证“不存在一定不误报通过”，存在极小概率误判为存在。
class BloomFilter {
 public:
  BloomFilter() = default;
  BloomFilter(size_t bit_count, uint32_t hash_count);

  // 按预期 key 数量与目标误判率计算位宽和哈希个数
  static BloomFilter Create(size_t expected_keys, double false_positive_rate);

  // 从序列化块中恢复：bit_count(8B) + hash_count(4B) + bits
  static BloomFilter FromRaw(const char* data, size_t size);

  void Add(std::string_view key);
  bool MayContain(std::string_view key) const;

  size_t BitCount() const { return bit_count_; }
  uint32_t HashCount() const { return hash_count_; }
  const std::vector<uint8_t>& Raw() const { return bits_; }
  bool Empty() const { return bit_count_ == 0; }

  // 序列化为可写入 SSTable 的字节块
  std::string Serialize() const;

 private:
  void SetBit(uint64_t index);
  bool GetBit(uint64_t index) const;

  std::vector<uint8_t> bits_;
  size_t bit_count_ = 0;
  uint32_t hash_count_ = 0;
};

}  // namespace kv
