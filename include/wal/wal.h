#pragma once

#include <cstdint>
#include <functional>
#include <fstream>
#include <string>

namespace kv {

enum class WalOp : uint8_t { Put = 1, Delete = 2 };

// 写前日志（WAL）：每条写操作先追加到日志文件，再更新内存索引。
// 记录为二进制格式：type(1B) + key_len(4B) + key + value_len(4B) + value，
// DELETE 记录的 value_len 为 0。一期单文件追加，不做分段与快照截断。
class Wal {
 public:
  explicit Wal(const std::string& path);
  ~Wal();

  Wal(const Wal&) = delete;
  Wal& operator=(const Wal&) = delete;

  bool AppendPut(const std::string& key, const std::string& value);
  bool AppendDelete(const std::string& key);

  // 回放日志：逐条调用 callback(op, key, value)，value 仅 Put 记录有效
  void Replay(const std::function<void(WalOp, const std::string&, const std::string&)>& cb);

  // 刷盘（fsync），保证已追加记录落盘
  void Sync();

  bool IsOpen() const { return file_.is_open(); }

 private:
  std::string path_;
  std::fstream file_;
};

}  // namespace kv
