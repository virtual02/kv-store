#include "cache/lru_cache.h"

namespace kv {

LruCache::LruCache(size_t capacity) : capacity_(capacity) {}

void LruCache::Touch(Iterator it) {
  list_.splice(list_.begin(), list_, it);
}

bool LruCache::Get(const std::string& key, std::string& value) {
  auto it = map_.find(key);
  if (it == map_.end()) {
    return false;
  }
  Touch(it->second);
  value = it->second->value;
  return true;
}

bool LruCache::Contains(const std::string& key) const {
  return map_.find(key) != map_.end();
}

void LruCache::Remove(const std::string& key) {
  auto it = map_.find(key);
  if (it == map_.end()) return;
  list_.erase(it->second);
  map_.erase(it);
}

void LruCache::Put(const std::string& key, const std::string& value) {
  auto it = map_.find(key);
  if (it != map_.end()) {
    it->second->value = value;
    Touch(it->second);
    return;
  }

  list_.emplace_front(Entry{key, value});
  map_[key] = list_.begin();

  if (map_.size() > capacity_) {
    Entry oldest = list_.back();
    map_.erase(oldest.key);
    list_.pop_back();
  }
}

}  // namespace kv
