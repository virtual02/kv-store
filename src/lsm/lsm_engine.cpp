#include "lsm/lsm_engine.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <sstream>

#include "common/logger.h"

namespace fs = std::filesystem;

namespace kv {
namespace {

constexpr int kLevel0PriorityBase = 1 << 20;

std::string FormatNumber(uint64_t number) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%06llu", static_cast<unsigned long long>(number));
  return std::string(buf);
}

}  // namespace

LsmEngine::LsmEngine(LsmOptions options) : options_(std::move(options)) {
  wal_dir_ = options_.data_dir + "/wal";
  sst_dir_ = options_.data_dir + "/sst";
}

LsmEngine::~LsmEngine() { Close(); }

bool LsmEngine::Open() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (opened_) {
    return true;
  }

  std::error_code ec;
  fs::create_directories(wal_dir_, ec);
  fs::create_directories(sst_dir_, ec);
  if (ec) {
    LOG_ERROR("lsm open: cannot create dirs under " + options_.data_dir);
    return false;
  }

  if (!Recover()) {
    return false;
  }
  opened_ = true;
  LOG_INFO("lsm open: L0=" + std::to_string(level0_.size()) + " L1=" +
           std::to_string(level1_.size()) + " memtable=" +
           std::to_string(memtable_.EntryCount()));
  return true;
}

void LsmEngine::Close() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!opened_) {
    return;
  }
  DoFlush();
  wal_.reset();
  for (uint64_t number : wal_numbers_) {
    std::remove(WalPath(number).c_str());
  }
  wal_numbers_.clear();
  opened_ = false;
}

bool LsmEngine::Recover() {
  level0_.clear();
  level1_.clear();
  memtable_.Clear();
  wal_numbers_.clear();
  wal_.reset();
  next_file_number_ = 1;
  stats_ = LsmStats();

  ReadManifestLocked();

  auto load_readers = [&](std::vector<FilePtr>& files) {
    std::vector<FilePtr> loaded;
    for (auto& meta : files) {
      meta->reader = SstableReader::Open(meta->number, meta->path);
      if (!meta->reader) {
        LOG_WARN("lsm recover: skip unreadable sstable " + meta->path);
        continue;
      }
      loaded.push_back(meta);
    }
    files.swap(loaded);
  };
  load_readers(level0_);
  load_readers(level1_);
  std::sort(level0_.begin(), level0_.end(),
            [](const FilePtr& a, const FilePtr& b) { return a->number < b->number; });

  uint64_t max_sst = 0;
  for (const auto& meta : level0_) {
    max_sst = std::max(max_sst, static_cast<uint64_t>(meta->number));
  }
  for (const auto& meta : level1_) {
    max_sst = std::max(max_sst, static_cast<uint64_t>(meta->number));
  }

  std::error_code ec;

  // 清理未被 MANIFEST 引用的孤儿 SSTable（比如 manifest 更新前崩溃）
  if (fs::exists(sst_dir_, ec)) {
    for (const auto& entry : fs::directory_iterator(sst_dir_, ec)) {
      if (!entry.is_regular_file()) {
        continue;
      }
      const std::string name = entry.path().filename().string();
      if (name.size() < 8 || name.substr(name.size() - 4) != ".sst") {
        continue;
      }
      const uint64_t number = std::strtoull(name.c_str(), nullptr, 10);
      bool live = false;
      for (const auto& meta : level0_) {
        live = live || static_cast<uint64_t>(meta->number) == number;
      }
      for (const auto& meta : level1_) {
        live = live || static_cast<uint64_t>(meta->number) == number;
      }
      if (!live) {
        fs::remove(entry.path(), ec);
        LOG_WARN("lsm recover: remove orphan sstable " + name);
      }
    }
  }

  // 回放尚未 flush 的 WAL（按文件号升序，新写入覆盖旧写入）
  std::vector<uint64_t> wal_numbers;
  if (fs::exists(wal_dir_, ec)) {
    for (const auto& entry : fs::directory_iterator(wal_dir_, ec)) {
      if (!entry.is_regular_file()) {
        continue;
      }
      const std::string name = entry.path().filename().string();
      if (name.size() < 8 || name.substr(name.size() - 4) != ".log") {
        continue;
      }
      wal_numbers.push_back(std::strtoull(name.c_str(), nullptr, 10));
    }
  }
  std::sort(wal_numbers.begin(), wal_numbers.end());

  for (uint64_t number : wal_numbers) {
    Wal replay(WalPath(number));
    replay.Replay([this](WalOp op, const std::string& key, const std::string& value) {
      if (op == WalOp::Put) {
        memtable_.Put(key, value);
      } else {
        memtable_.Delete(key);
      }
    });
    wal_numbers_.push_back(number);
  }

  uint64_t max_used = max_sst;
  if (!wal_numbers.empty()) {
    max_used = std::max(max_used, wal_numbers.back());
  }
  next_file_number_ = std::max(next_file_number_, max_used + 1);

  EnsureWal();
  return true;
}

bool LsmEngine::EnsureWal() {
  if (wal_ && wal_->IsOpen()) {
    return true;
  }
  const uint64_t number = next_file_number_++;
  wal_.reset(new Wal(WalPath(number)));
  if (!wal_->IsOpen()) {
    LOG_ERROR("lsm: cannot open wal " + WalPath(number));
    wal_.reset();
    return false;
  }
  wal_numbers_.push_back(number);
  return true;
}

bool LsmEngine::Put(const std::string& key, const std::string& value) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!opened_) {
    LOG_ERROR("lsm put: engine not open");
    return false;
  }
  if (!EnsureWal()) {
    return false;
  }
  if (!wal_->AppendPut(key, value)) {
    LOG_ERROR("lsm put: wal append failed");
    return false;
  }
  memtable_.Put(key, value);
  ++stats_.put_count;

  if (!MaybeFlush()) {
    return false;
  }
  return MaybeCompact();
}

bool LsmEngine::Delete(const std::string& key) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!opened_) {
    LOG_ERROR("lsm delete: engine not open");
    return false;
  }
  if (!EnsureWal()) {
    return false;
  }
  if (!wal_->AppendDelete(key)) {
    LOG_ERROR("lsm delete: wal append failed");
    return false;
  }
  memtable_.Delete(key);
  ++stats_.delete_count;

  if (!MaybeFlush()) {
    return false;
  }
  return MaybeCompact();
}

bool LsmEngine::ReadFromFilesLocked(const std::string& key, std::string& value) const {
  auto probe = [&](const FilePtr& meta) -> int {
    std::string found;
    bool deleted = false;
    bool rejected = false;
    const bool hit = meta->reader->Get(key, found, deleted, &rejected);
    if (rejected) {
      ++stats_.bloom_reject_count;
    }
    if (!hit) {
      return 0;  // 未命中
    }
    ++stats_.sstable_hit_count;
    if (!deleted) {
      value = std::move(found);
    }
    return deleted ? 2 : 1;  // 2=墓碑命中，1=值命中
  };

  for (auto it = level0_.rbegin(); it != level0_.rend(); ++it) {
    const int result = probe(*it);
    if (result == 1) {
      return true;
    }
    if (result == 2) {
      return false;
    }
  }
  for (const auto& meta : level1_) {
    if (key < meta->reader->smallest_key() || key > meta->reader->largest_key()) {
      continue;
    }
    const int result = probe(meta);
    if (result == 1) {
      return true;
    }
    if (result == 2) {
      return false;
    }
  }
  return false;
}

bool LsmEngine::Get(const std::string& key, std::string& value) const {
  std::lock_guard<std::mutex> lock(mutex_);
  ++stats_.get_count;

  MemTable::Value from_memtable;
  if (memtable_.Get(key, from_memtable)) {
    ++stats_.memtable_hit_count;
    if (from_memtable.deleted) {
      return false;
    }
    value = std::move(from_memtable.data);
    return true;
  }
  return ReadFromFilesLocked(key, value);
}

std::vector<std::pair<std::string, std::string>> LsmEngine::Range(
    const std::string& start, const std::string& end, size_t limit) const {
  std::lock_guard<std::mutex> lock(mutex_);

  struct Candidate {
    bool deleted = false;
    std::string value;
    int priority = 0;
  };
  std::map<std::string, Candidate> merged;

  auto push = [&](const std::string& key, bool deleted, const std::string& value,
                  int priority) {
    if (!start.empty() && key < start) {
      return;
    }
    if (!end.empty() && key >= end) {
      return;
    }
    auto it = merged.find(key);
    if (it == merged.end()) {
      merged.emplace(key, Candidate{deleted, value, priority});
    } else if (it->second.priority < priority) {
      it->second = Candidate{deleted, value, priority};
    }
  };

  for (const auto& item : memtable_.Snapshot()) {
    push(item.first, item.second.deleted, item.second.data, std::numeric_limits<int>::max());
  }

  auto scan_file = [&](const FilePtr& meta, int priority) {
    if (!start.empty() && meta->reader->largest_key() < start) {
      return;
    }
    if (!end.empty() && meta->reader->smallest_key() >= end) {
      return;
    }
    auto it = meta->reader->NewIterator();
    while (it->Valid()) {
      push(it->key(), it->deleted(), it->value(), priority);
      it->Next();
    }
  };

  for (const auto& meta : level1_) {
    scan_file(meta, meta->number);
  }
  for (const auto& meta : level0_) {
    scan_file(meta, kLevel0PriorityBase + meta->number);
  }

  std::vector<std::pair<std::string, std::string>> result;
  for (const auto& item : merged) {
    if (item.second.deleted) {
      continue;
    }
    result.emplace_back(item.first, item.second.value);
    if (limit != 0 && result.size() >= limit) {
      break;
    }
  }
  return result;
}

bool LsmEngine::MaybeFlush() {
  if (memtable_.EntryCount() >= options_.memtable_flush_entries ||
      memtable_.ApproxBytes() >= options_.memtable_flush_bytes) {
    return DoFlush();
  }
  return true;
}

bool LsmEngine::MaybeCompact() {
  if (level0_.size() >= options_.l0_compaction_trigger) {
    return DoCompaction();
  }
  return true;
}

bool LsmEngine::DoFlush() {
  if (memtable_.Empty()) {
    return true;
  }
  const auto snapshot = memtable_.Snapshot();
  if (snapshot.empty()) {
    memtable_.Clear();
    return true;
  }

  const uint64_t number = next_file_number_++;
  const std::string path = SstablePath(number);

  SstableBuilder builder(path, SstableOptions{options_.bloom_fp_rate});
  for (const auto& item : snapshot) {
    if (!builder.Add(item.first, item.second.data, item.second.deleted)) {
      LOG_ERROR("lsm flush: build sstable failed at key " + item.first);
      return false;
    }
  }
  if (!builder.Finish()) {
    LOG_ERROR("lsm flush: finish sstable failed " + path);
    return false;
  }

  auto meta = std::make_shared<FileMeta>();
  meta->number = static_cast<int>(number);
  meta->level = 0;
  meta->path = path;
  meta->reader = SstableReader::Open(meta->number, path);
  if (!meta->reader) {
    LOG_ERROR("lsm flush: reopen sstable failed " + path);
    return false;
  }
  level0_.push_back(meta);

  if (!WriteManifestLocked()) {
    return false;
  }

  // SSTable 与 MANIFEST 都落盘后，才能丢弃 WAL
  wal_.reset();
  for (uint64_t wal_number : wal_numbers_) {
    std::remove(WalPath(wal_number).c_str());
  }
  wal_numbers_.clear();
  memtable_.Clear();
  EnsureWal();

  ++stats_.flush_count;
  LOG_INFO("lsm flush: " + FormatNumber(number) + " entries=" +
           std::to_string(snapshot.size()) + " L0=" + std::to_string(level0_.size()));
  return true;
}

bool LsmEngine::DoCompaction() {
  if (level0_.empty() && level1_.empty()) {
    return true;
  }

  // 归并：L1 最旧，L0 内部按文件号升序（越新越靠后），同 key 取最新
  std::map<std::string, std::pair<int, std::pair<bool, std::string>>> merged;
  auto absorb = [&](const FilePtr& meta, int priority) {
    auto it = meta->reader->NewIterator();
    while (it->Valid()) {
      auto found = merged.find(it->key());
      if (found == merged.end() || found->second.first < priority) {
        merged[it->key()] =
            std::make_pair(priority, std::make_pair(it->deleted(), it->value()));
      }
      it->Next();
    }
  };
  for (const auto& meta : level1_) {
    absorb(meta, meta->number);
  }
  for (const auto& meta : level0_) {
    absorb(meta, kLevel0PriorityBase + meta->number);
  }

  std::vector<std::string> obsolete_paths;
  for (const auto& meta : level0_) {
    obsolete_paths.push_back(meta->path);
  }
  for (const auto& meta : level1_) {
    obsolete_paths.push_back(meta->path);
  }

  std::vector<FilePtr> new_files;
  std::unique_ptr<SstableBuilder> builder;
  uint64_t current_number = 0;

  auto finish_current = [&]() -> bool {
    if (!builder) {
      return true;
    }
    if (!builder->Finish()) {
      LOG_ERROR("lsm compact: finish sstable failed " + builder->path());
      return false;
    }
    auto meta = std::make_shared<FileMeta>();
    meta->number = static_cast<int>(current_number);
    meta->level = 1;
    meta->path = builder->path();
    meta->reader = SstableReader::Open(meta->number, meta->path);
    if (!meta->reader) {
      LOG_ERROR("lsm compact: reopen sstable failed " + meta->path);
      return false;
    }
    new_files.push_back(meta);
    builder.reset();
    return true;
  };

  for (const auto& item : merged) {
    if (item.second.second.first) {
      continue;  // 底层归并，墓碑可以直接丢弃
    }
    if (!builder || builder->data_bytes() >= options_.sstable_target_bytes) {
      if (!finish_current()) {
        return false;
      }
      current_number = next_file_number_++;
      builder.reset(
          new SstableBuilder(SstablePath(current_number), SstableOptions{options_.bloom_fp_rate}));
    }
    if (!builder->Add(item.first, item.second.second.second, false)) {
      LOG_ERROR("lsm compact: add failed at key " + item.first);
      return false;
    }
  }
  if (!finish_current()) {
    return false;
  }

  level0_.clear();
  level1_ = new_files;

  if (!WriteManifestLocked()) {
    return false;
  }
  for (const auto& path : obsolete_paths) {
    std::remove(path.c_str());
  }

  ++stats_.compaction_count;
  LOG_INFO("lsm compact: inputs=" + std::to_string(obsolete_paths.size()) + " outputs=" +
           std::to_string(new_files.size()) + " keys=" + std::to_string(merged.size()));
  return true;
}

bool LsmEngine::ForceFlush() {
  std::lock_guard<std::mutex> lock(mutex_);
  return DoFlush();
}

bool LsmEngine::ForceCompact() {
  std::lock_guard<std::mutex> lock(mutex_);
  return DoCompaction();
}

LsmStats LsmEngine::stats() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return stats_;
}

size_t LsmEngine::memtable_entries() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return memtable_.EntryCount();
}

size_t LsmEngine::file_count(int level) const {
  std::lock_guard<std::mutex> lock(mutex_);
  if (level == 0) {
    return level0_.size();
  }
  if (level == 1) {
    return level1_.size();
  }
  return 0;
}

std::string LsmEngine::WalPath(uint64_t number) const {
  return wal_dir_ + "/" + FormatNumber(number) + ".log";
}

std::string LsmEngine::SstablePath(uint64_t number) const {
  return sst_dir_ + "/" + FormatNumber(number) + ".sst";
}

std::string LsmEngine::ManifestPath() const { return options_.data_dir + "/MANIFEST"; }

bool LsmEngine::WriteManifestLocked() {
  const std::string target = ManifestPath();
  const std::string tmp = target + ".tmp";

  {
    std::ofstream out(tmp, std::ios::trunc);
    if (!out.is_open()) {
      LOG_ERROR("lsm: cannot write manifest " + tmp);
      return false;
    }
    out << "next_file_number " << next_file_number_ << "\n";
    for (const auto& meta : level0_) {
      out << "sst 0 " << meta->number << "\n";
    }
    for (const auto& meta : level1_) {
      out << "sst 1 " << meta->number << "\n";
    }
    out.flush();
    if (!out.good()) {
      LOG_ERROR("lsm: manifest write failed");
      return false;
    }
  }

  std::error_code ec;
  fs::rename(tmp, target, ec);
  if (ec) {
    LOG_ERROR("lsm: manifest rename failed: " + ec.message());
    return false;
  }
  return true;
}

bool LsmEngine::ReadManifestLocked() {
  std::ifstream in(ManifestPath());
  if (!in.is_open()) {
    return false;
  }

  std::string line;
  while (std::getline(in, line)) {
    std::istringstream iss(line);
    std::string tag;
    if (!(iss >> tag)) {
      continue;
    }
    if (tag == "next_file_number") {
      uint64_t value = 0;
      if (iss >> value) {
        next_file_number_ = value;
      }
    } else if (tag == "sst") {
      int level = 0;
      int number = 0;
      if (!(iss >> level >> number)) {
        continue;
      }
      auto meta = std::make_shared<FileMeta>();
      meta->number = number;
      meta->level = level;
      meta->path = SstablePath(static_cast<uint64_t>(number));
      if (level == 0) {
        level0_.push_back(meta);
      } else {
        level1_.push_back(meta);
      }
    }
  }
  return true;
}

}  // namespace kv
