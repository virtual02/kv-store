// Mini LSM-Tree 端到端演示与自检：
// 写入 -> 自动 flush -> 自动 compaction -> 删除 -> 重开 -> 全量校验
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "common/logger.h"
#include "lsm/lsm_engine.h"

namespace {

std::string MakeKey(int i) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "user:%06d", i);
  return std::string(buf);
}

std::string MakeValue(int i) {
  return "profile_payload_" + std::to_string(i) + std::string(64, 'x');
}

void PrintLayout(const std::string& dir) {
  std::printf("--- 落盘结构 %s ---\n", dir.c_str());
  for (const auto& sub : {"", "/wal", "/sst"}) {
    const std::string path = dir + sub;
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
      continue;
    }
    std::printf("%s/\n", path.c_str());
    std::vector<std::string> names;
    for (const auto& entry : std::filesystem::directory_iterator(path, ec)) {
      if (entry.is_regular_file()) {
        names.push_back(entry.path().filename().string() + "  " +
                        std::to_string(entry.file_size()) + "B");
      }
    }
    std::sort(names.begin(), names.end());
    for (const auto& name : names) {
      std::printf("  %s\n", name.c_str());
    }
  }
}

}  // namespace

int main(int argc, char** argv) {
  kv::SetLogLevel(kv::LogLevel::WARN);

  const std::string dir = argc > 1 ? argv[1] : "./lsm-demo-data";
  std::filesystem::remove_all(dir);

  kv::LsmOptions options;
  options.data_dir = dir;
  options.memtable_flush_entries = 500;   // 每 500 条刷一次 L0
  options.l0_compaction_trigger = 3;      // 3 个 L0 文件触发一次归并
  options.sstable_target_bytes = 64 * 1024;

  constexpr int kTotal = 5000;

  {
    kv::LsmEngine engine(options);
    if (!engine.Open()) {
      std::printf("open failed\n");
      return 1;
    }

    for (int i = 0; i < kTotal; ++i) {
      if (!engine.Put(MakeKey(i), MakeValue(i))) {
        std::printf("put failed at %d\n", i);
        return 1;
      }
    }

    const kv::LsmStats after_write = engine.stats();
    std::printf("写入 %d 条后：flush=%llu compaction=%llu L0=%zu L1=%zu\n", kTotal,
                static_cast<unsigned long long>(after_write.flush_count),
                static_cast<unsigned long long>(after_write.compaction_count),
                engine.file_count(0), engine.file_count(1));

    // 抽查读
    std::string value;
    int sample_miss = 0;
    for (int i = 0; i < kTotal; i += 97) {
      if (!engine.Get(MakeKey(i), value) || value != MakeValue(i)) {
        ++sample_miss;
      }
    }
    std::printf("抽样读 %d 次，失败 %d 次\n", (kTotal + 96) / 97, sample_miss);

    // 删除 1/10 的 key，再压一次
    for (int i = 0; i < kTotal; i += 10) {
      engine.Delete(MakeKey(i));
    }
    if (!engine.ForceFlush() || !engine.ForceCompact()) {
      std::printf("flush/compact failed\n");
      return 1;
    }
    std::printf("删除后归并完成：L0=%zu L1=%zu\n", engine.file_count(0), engine.file_count(1));
    engine.Close();
  }

  PrintLayout(dir);

  // 重开校验：没删的都在，删掉的一个都不能复活
  kv::LsmEngine reopened(options);
  if (!reopened.Open()) {
    std::printf("reopen failed\n");
    return 1;
  }

  int alive_bad = 0;
  int dead_resurrected = 0;
  std::string value;
  for (int i = 0; i < kTotal; ++i) {
    const bool should_exist = (i % 10) != 0;
    const bool found = reopened.Get(MakeKey(i), value);
    if (should_exist) {
      if (!found || value != MakeValue(i)) {
        ++alive_bad;
      }
    } else if (found) {
      ++dead_resurrected;
    }
  }

  const auto range = reopened.Range("user:000100", "user:000110", 100);
  std::printf("范围查询 [user:000100, user:000110) 返回 %zu 条\n", range.size());

  const kv::LsmStats stats = reopened.stats();
  std::printf("重开后全量校验：存活错误=%d 墓碑复活=%d\n", alive_bad, dead_resurrected);
  std::printf("读 %llu 次，MemTable 命中 %llu，SSTable 命中 %llu，Bloom 挡掉 %llu\n",
              static_cast<unsigned long long>(stats.get_count),
              static_cast<unsigned long long>(stats.memtable_hit_count),
              static_cast<unsigned long long>(stats.sstable_hit_count),
              static_cast<unsigned long long>(stats.bloom_reject_count));

  reopened.Close();

  if (alive_bad != 0 || dead_resurrected != 0) {
    std::printf("SELF-CHECK FAILED\n");
    return 1;
  }
  std::printf("SELF-CHECK PASSED\n");
  return 0;
}
