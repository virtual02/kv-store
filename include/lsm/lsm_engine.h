#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "lsm/memtable.h"
#include "lsm/sstable.h"
#include "wal/wal.h"

namespace kv {

struct LsmOptions {
  std::string data_dir = "./data";
  size_t memtable_flush_bytes = 256 * 1024;
  size_t memtable_flush_entries = 2000;
  size_t l0_compaction_trigger = 4;
  size_t sstable_target_bytes = 512 * 1024;
  double bloom_fp_rate = 0.01;
};

struct LsmStats {
  uint64_t put_count = 0;
  uint64_t get_count = 0;
  uint64_t delete_count = 0;
  uint64_t flush_count = 0;
  uint64_t compaction_count = 0;
  uint64_t bloom_reject_count = 0;
  uint64_t memtable_hit_count = 0;
  uint64_t sstable_hit_count = 0;
};

// Mini LSM-Tree 存储引擎。
//
// 写路径：WAL append -> MemTable(Put/Delete 墓碑) -> 达到阈值后 flush 成 L0 SSTable
//        -> L0 文件数达到阈值后与 L1 全量归并 compaction。
// 读路径：MemTable -> L0（新->旧）-> L1，逐层用 Bloom Filter 先排除。
// 元数据：MANIFEST 记录 next_file_number 与存活 SSTable 列表，采用临时文件 + rename 原子替换。
// 恢复：读 MANIFEST 恢复文件集合，清理孤儿 SSTable，再按文件号升序回放 WAL 到 MemTable。
class LsmEngine {
 public:
  explicit LsmEngine(LsmOptions options = LsmOptions());
  ~LsmEngine();

  LsmEngine(const LsmEngine&) = delete;
  LsmEngine& operator=(const LsmEngine&) = delete;

  bool Open();
  void Close();

  bool Put(const std::string& key, const std::string& value);
  bool Get(const std::string& key, std::string& value) const;
  bool Delete(const std::string& key);

  // [start, end) 半开区间，start 为空表示无下界，end 为空表示无上界
  std::vector<std::pair<std::string, std::string>> Range(const std::string& start,
                                                         const std::string& end,
                                                         size_t limit = 0) const;

  // 主动触发 flush / compaction（测试与运维用）
  bool ForceFlush();
  bool ForceCompact();

  LsmStats stats() const;
  size_t memtable_entries() const;
  size_t file_count(int level) const;

 private:
  struct FileMeta {
    int number = 0;
    int level = 0;
    std::string path;
    std::shared_ptr<SstableReader> reader;
  };
  using FilePtr = std::shared_ptr<FileMeta>;

  bool Recover();
  bool EnsureWal();
  bool MaybeFlush();
  bool MaybeCompact();

  bool DoFlush();
  bool DoCompaction();

  bool ReadFromFilesLocked(const std::string& key, std::string& value) const;
  size_t MergeAllLocked(std::vector<std::pair<std::string, bool>>& keys_out,
                        std::vector<std::string>& values_out) const;

  std::string WalPath(uint64_t number) const;
  std::string SstablePath(uint64_t number) const;
  std::string ManifestPath() const;
  bool WriteManifestLocked();
  bool ReadManifestLocked();

  LsmOptions options_;
  mutable std::mutex mutex_;

  std::string wal_dir_;
  std::string sst_dir_;

  MemTable memtable_;
  std::unique_ptr<Wal> wal_;
  std::vector<uint64_t> wal_numbers_;

  std::vector<FilePtr> level0_;  // 按文件号升序（旧 -> 新）
  std::vector<FilePtr> level1_;  // 底层的非重叠有序段

  uint64_t next_file_number_ = 1;
  bool opened_ = false;

  mutable LsmStats stats_;
};

}  // namespace kv
