#pragma once

#include <string>
#include <utility>
#include <vector>

#include "cache/lru_cache.h"
#include "index/skiplist.h"
#include "wal/wal.h"

namespace kv {

// 单机 KV 引擎：组合跳表索引、LRU 缓存与 WAL。
// 写路径：先追加 WAL，再更新内存索引，最后刷新缓存；
// 读路径：先查缓存，未命中再查索引并回填缓存；启动时回放 WAL 恢复内存。
// 一期为单线程实现，并发安全在后续网络层统一加锁。
class KvStore {
 public:
  KvStore(const std::string& wal_path, size_t cache_capacity);

  KvStore(const KvStore&) = delete;
  KvStore& operator=(const KvStore&) = delete;

  bool Put(const std::string& key, const std::string& value);
  bool Get(const std::string& key, std::string& value);
  bool Delete(const std::string& key);

  std::vector<std::pair<std::string, std::string>> Range(
      const std::string& start, const std::string& end);

  int Size() const { return index_.Size(); }

 private:
  void Recover();

  SkipList index_;
  LruCache cache_;
  Wal wal_;
};

}  // namespace kv
