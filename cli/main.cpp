#include <cstdio>
#include <string>

#include "common/logger.h"
#include "store/kv_store.h"

int main() {
  kv::SetLogLevel(kv::LogLevel::INFO);

  const std::string wal_path = "/tmp/kv_cli_demo.log";
  std::remove(wal_path.c_str());

  kv::KvStore store(wal_path, 4);
  store.Put("name", "jin tao");
  store.Put("role", "backend");
  store.Put("lang", "cpp");

  std::string v;
  if (store.Get("role", v)) {
    LOG_INFO("Get role = " + v);
  }

  store.Delete("lang");

  auto range = store.Range("a", "z");
  LOG_INFO("当前条目数：" + std::to_string(store.Size()));
  for (const auto& [k, val] : range) {
    LOG_INFO(k + " => " + val);
  }

  return 0;
}
