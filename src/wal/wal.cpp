#include "wal/wal.h"

#include <cstring>

namespace kv {
namespace {

void WriteU32(std::ostream& out, uint32_t v) {
  out.write(reinterpret_cast<const char*>(&v), sizeof(v));
}

bool ReadU32(std::istream& in, uint32_t& v) {
  return static_cast<bool>(in.read(reinterpret_cast<char*>(&v), sizeof(v)));
}

}  // namespace

Wal::Wal(const std::string& path) : path_(path) {
  file_.open(path_, std::ios::out | std::ios::app | std::ios::binary);
}

Wal::~Wal() {
  if (file_.is_open()) {
    file_.close();
  }
}

bool Wal::AppendPut(const std::string& key, const std::string& value) {
  if (!file_.is_open()) return false;
  auto type = static_cast<uint8_t>(WalOp::Put);
  file_.write(reinterpret_cast<const char*>(&type), sizeof(type));
  WriteU32(file_, static_cast<uint32_t>(key.size()));
  file_.write(key.data(), key.size());
  WriteU32(file_, static_cast<uint32_t>(value.size()));
  file_.write(value.data(), value.size());
  file_.flush();
  return static_cast<bool>(file_);
}

bool Wal::AppendDelete(const std::string& key) {
  if (!file_.is_open()) return false;
  auto type = static_cast<uint8_t>(WalOp::Delete);
  file_.write(reinterpret_cast<const char*>(&type), sizeof(type));
  WriteU32(file_, static_cast<uint32_t>(key.size()));
  file_.write(key.data(), key.size());
  WriteU32(file_, 0);  // 无 value
  file_.flush();
  return static_cast<bool>(file_);
}

void Wal::Replay(
    const std::function<void(WalOp, const std::string&, const std::string&)>& cb) {
  std::ifstream in(path_, std::ios::in | std::ios::binary);
  if (!in.is_open()) return;

  while (in.good()) {
    uint8_t type_byte;
    if (!in.read(reinterpret_cast<char*>(&type_byte), sizeof(type_byte))) break;

    uint32_t key_len;
    if (!ReadU32(in, key_len)) break;
    std::string key(key_len, '\0');
    if (!in.read(&key[0], key_len)) break;

    uint32_t value_len;
    if (!ReadU32(in, value_len)) break;
    std::string value(value_len, '\0');
    if (value_len > 0 && !in.read(&value[0], value_len)) break;

    cb(static_cast<WalOp>(type_byte), key, value);
  }
}

void Wal::Sync() {
  if (file_.is_open()) {
    file_.flush();
    file_.sync();
  }
}

}  // namespace kv
