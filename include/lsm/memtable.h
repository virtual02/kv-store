#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "index/skiplist.h"

namespace kv {

// MemTable：LSM 的内存写缓冲。
// 底层复用 SkipList 保持 key 有序，value 里额外编码 1 字节标记位，
// 从而在同一条跳表里同时表示「写入」和「删除（墓碑）」。
class MemTable {
 public:
  struct Value {
    std::string data;
    bool deleted = false;
  };

  MemTable();
  ~MemTable();

  MemTable(const MemTable&) = delete;
  MemTable& operator=(const MemTable&) = delete;

  void Put(const std::string& key, const std::string& value);
  void Delete(const std::string& key);

  // 命中（含墓碑）返回 true，由调用方根据 deleted 判断语义
  bool Get(const std::string& key, Value& out) const;

  // 按 key 升序导出全部条目，供 flush 写 SSTable 使用
  std::vector<std::pair<std::string, Value>> Snapshot() const;

  size_t EntryCount() const { return entry_count_; }
  size_t ApproxBytes() const { return approx_bytes_; }
  bool Empty() const { return entry_count_ == 0; }

  // flush 完成后清空（内部重建跳表）
  void Clear();

 private:
  std::unique_ptr<SkipList> list_;
  size_t entry_count_ = 0;
  size_t approx_bytes_ = 0;
};

}  // namespace kv
