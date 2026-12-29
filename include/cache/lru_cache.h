#pragma once

#include <list>
#include <string>
#include <unordered_map>

namespace kv {

// 固定容量的 LRU 缓存：链表头部为最近使用，尾部为最久未使用；
// 容量超限时汰汰尾部结点。一期为单线程使用，并发安全由上层统一加锁。
class LruCache {
 public:
  explicit LruCache(size_t capacity);

  LruCache(const LruCache&) = delete;
  LruCache& operator=(const LruCache&) = delete;

  // 命中返回 true 并把该条目刷新为最近使用；未命中返回 false
  bool Get(const std::string& key, std::string& value);

  // 写入：已存在则更新值并刷新；不存在则插入头部，超容量汰汰尾部
  void Put(const std::string& key, const std::string& value);

  bool Contains(const std::string& key) const;
  void Remove(const std::string& key);
  size_t Size() const { return map_.size(); }

 private:
  struct Entry {
    std::string key;
    std::string value;
  };

  using Iterator = std::list<Entry>::iterator;

  void Touch(Iterator it);

  std::list<Entry> list_;
  std::unordered_map<std::string, Iterator> map_;
  size_t capacity_;
};

}  // namespace kv
