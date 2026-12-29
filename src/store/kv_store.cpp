#include "store/kv_store.h"

namespace kv {

KvStore::KvStore(const std::string& wal_path, size_t cache_capacity)
    : index_(), cache_(cache_capacity), wal_(wal_path) {
  Recover();
}

void KvStore::Recover() {
  wal_.Replay([this](WalOp op, const std::string& key, const std::string& value) {
    if (op == WalOp::Put) {
      index_.Put(key, value);
    } else {
      index_.Delete(key);
    }
  });
}

bool KvStore::Put(const std::string& key, const std::string& value) {
  if (!wal_.AppendPut(key, value)) {
    return false;
  }
  index_.Put(key, value);
  cache_.Put(key, value);
  return true;
}

bool KvStore::Get(const std::string& key, std::string& value) {
  if (cache_.Get(key, value)) {
    return true;
  }
  if (index_.Get(key, value)) {
    cache_.Put(key, value);  // 回填缓存
    return true;
  }
  return false;
}

bool KvStore::Delete(const std::string& key) {
  if (!wal_.AppendDelete(key)) {
    return false;
  }
  index_.Delete(key);
  cache_.Remove(key);
  return true;
}

std::vector<std::pair<std::string, std::string>> KvStore::Range(
    const std::string& start, const std::string& end) {
  return index_.Range(start, end);
}

}  // namespace kv
