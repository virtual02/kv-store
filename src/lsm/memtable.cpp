#include "lsm/memtable.h"

#include <string>

namespace kv {
namespace {

constexpr size_t kEntryOverhead = 48;  // 粗略估算节点/字符串开销

std::string Encode(bool deleted, const std::string& value) {
  std::string encoded;
  encoded.reserve(value.size() + 1);
  encoded.push_back(static_cast<char>(deleted ? 1 : 0));
  encoded.append(value);
  return encoded;
}

MemTable::Value Decode(const std::string& encoded) {
  MemTable::Value out;
  if (encoded.empty()) {
    out.deleted = true;
    return out;
  }
  out.deleted = static_cast<unsigned char>(encoded[0]) != 0;
  out.data.assign(encoded, 1, encoded.size() - 1);
  return out;
}

}  // namespace

MemTable::MemTable() : list_(new SkipList()) {}

MemTable::~MemTable() = default;

void MemTable::Put(const std::string& key, const std::string& value) {
  const bool is_new = list_->Put(key, Encode(false, value));
  if (is_new) {
    ++entry_count_;
  }
  approx_bytes_ += key.size() + value.size() + 1 + kEntryOverhead;
}

void MemTable::Delete(const std::string& key) {
  const bool is_new = list_->Put(key, Encode(true, std::string()));
  if (is_new) {
    ++entry_count_;
  }
  approx_bytes_ += key.size() + 1 + kEntryOverhead;
}

bool MemTable::Get(const std::string& key, Value& out) const {
  std::string encoded;
  if (!list_->Get(key, encoded)) {
    return false;
  }
  out = Decode(encoded);
  return true;
}

std::vector<std::pair<std::string, MemTable::Value>> MemTable::Snapshot() const {
  std::vector<std::pair<std::string, MemTable::Value>> result;
  const auto raw = list_->Range(std::string(), std::string());
  result.reserve(raw.size());
  for (const auto& item : raw) {
    result.emplace_back(item.first, Decode(item.second));
  }
  return result;
}

void MemTable::Clear() {
  list_.reset(new SkipList());
  entry_count_ = 0;
  approx_bytes_ = 0;
}

}  // namespace kv
