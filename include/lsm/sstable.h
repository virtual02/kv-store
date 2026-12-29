#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "lsm/bloom_filter.h"

namespace kv {

struct SstableOptions {
  double bloom_fp_rate = 0.01;
};

// SSTable 文件布局：
//   [data block]   按 key 升序排列的条目（flag + key + value）
//   [index block]  count(4B) + 每条 key 的 (keyLen, key, offset)
//   [bloom block]  BloomFilter 序列化结果
//   [footer]       indexOffset, indexSize, bloomOffset, bloomSize, entryCount, magic
// 打开时整文件读入内存，读取以 Bloom 过滤 + 索引二分 + 单条解析实现。
class SstableBuilder {
 public:
  explicit SstableBuilder(std::string path, SstableOptions options = SstableOptions());
  ~SstableBuilder();

  SstableBuilder(const SstableBuilder&) = delete;
  SstableBuilder& operator=(const SstableBuilder&) = delete;

  // 必须按 key 严格升序添加；返回 false 表示违反顺序或写失败
  bool Add(const std::string& key, const std::string& value, bool deleted);
  // 落盘：写索引块、Bloom 块与 footer
  bool Finish();

  bool ok() const { return ok_; }
  bool finished() const { return finished_; }
  uint64_t entry_count() const { return entry_count_; }
  size_t data_bytes() const { return data_.size(); }
  const std::string& first_key() const { return first_key_; }
  const std::string& last_key() const { return last_key_; }
  const std::string& path() const { return path_; }

 private:
  std::string path_;
  SstableOptions options_;
  std::string data_;
  std::string index_;
  std::vector<std::string> keys_;
  std::string first_key_;
  std::string last_key_;
  uint64_t entry_count_ = 0;
  bool finished_ = false;
  bool ok_ = true;
};

class SstableReader {
 public:
  class Iterator {
   public:
    Iterator(const char* data, size_t size);

    bool Valid() const { return valid_; }
    void Next();
    const std::string& key() const { return key_; }
    const std::string& value() const { return value_; }
    bool deleted() const { return deleted_; }

   private:
    void ParseCurrent();

    const char* data_;
    size_t size_;
    size_t pos_ = 0;
    bool valid_ = false;
    std::string key_;
    std::string value_;
    bool deleted_ = false;
  };

  static std::unique_ptr<SstableReader> Open(int number, const std::string& path);
  ~SstableReader() = default;

  SstableReader(const SstableReader&) = delete;
  SstableReader& operator=(const SstableReader&) = delete;

  int number() const { return number_; }
  uint64_t entry_count() const { return entry_count_; }
  const std::string& path() const { return path_; }
  const std::string& smallest_key() const { return smallest_key_; }
  const std::string& largest_key() const { return largest_key_; }

  // 查询：命中返回 true；rejected_by_bloom 用于统计被 Bloom 挡掉的查找
  bool Get(const std::string& key, std::string& value, bool& deleted,
           bool* rejected_by_bloom = nullptr) const;

  std::unique_ptr<Iterator> NewIterator() const;

 private:
  SstableReader() = default;
  bool Load();
  bool ParseEntryAt(uint64_t offset, std::string& key, std::string& value,
                    bool& deleted) const;

  int number_ = 0;
  std::string path_;
  std::string buf_;
  uint64_t index_offset_ = 0;
  uint64_t index_size_ = 0;
  uint64_t entry_count_ = 0;
  std::vector<std::pair<std::string, uint64_t>> index_;
  BloomFilter bloom_;
  std::string smallest_key_;
  std::string largest_key_;
};

}  // namespace kv
