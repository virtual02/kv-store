#include "lsm/sstable.h"

#include <cstring>
#include <fstream>
#include <iterator>
#include <utility>

#include "common/logger.h"

namespace kv {
namespace {

constexpr char kMagic[8] = {'K', 'V', 'S', 'S', 'T', '0', '0', '1'};
constexpr size_t kFooterSize = 6 * sizeof(uint64_t);

void AppendU32(std::string& out, uint32_t value) {
  out.append(reinterpret_cast<const char*>(&value), sizeof(value));
}

void AppendU64(std::string& out, uint64_t value) {
  out.append(reinterpret_cast<const char*>(&value), sizeof(value));
}

bool ReadU32(const std::string& buf, size_t& pos, uint32_t& value) {
  if (pos + sizeof(uint32_t) > buf.size()) {
    return false;
  }
  std::memcpy(&value, buf.data() + pos, sizeof(value));
  pos += sizeof(uint32_t);
  return true;
}

bool ReadU64(const std::string& buf, size_t& pos, uint64_t& value) {
  if (pos + sizeof(uint64_t) > buf.size()) {
    return false;
  }
  std::memcpy(&value, buf.data() + pos, sizeof(value));
  pos += sizeof(uint64_t);
  return true;
}

// flag(1B) + keyLen(4B) + key + valLen(4B) + value
void EncodeEntry(std::string& out, const std::string& key, const std::string& value,
                 bool deleted) {
  out.push_back(static_cast<char>(deleted ? 1 : 0));
  AppendU32(out, static_cast<uint32_t>(key.size()));
  out.append(key);
  AppendU32(out, static_cast<uint32_t>(value.size()));
  out.append(value);
}

}  // namespace

// ---------------- SstableBuilder ----------------

SstableBuilder::SstableBuilder(std::string path, SstableOptions options)
    : path_(std::move(path)), options_(options) {}

SstableBuilder::~SstableBuilder() = default;

bool SstableBuilder::Add(const std::string& key, const std::string& value, bool deleted) {
  if (!ok_ || finished_) {
    return false;
  }
  if (entry_count_ > 0 && key <= last_key_) {
    LOG_ERROR("sstable builder: keys must be added in ascending order");
    ok_ = false;
    return false;
  }

  const uint64_t offset = static_cast<uint64_t>(data_.size());
  EncodeEntry(data_, key, value, deleted);

  AppendU32(index_, static_cast<uint32_t>(key.size()));
  index_.append(key);
  AppendU64(index_, offset);

  keys_.push_back(key);
  if (entry_count_ == 0) {
    first_key_ = key;
  }
  last_key_ = key;
  ++entry_count_;
  return true;
}

bool SstableBuilder::Finish() {
  if (!ok_ || finished_) {
    return false;
  }
  if (entry_count_ == 0) {
    LOG_WARN("sstable builder: refuse to write an empty table");
    return false;
  }

  BloomFilter bloom = BloomFilter::Create(static_cast<size_t>(entry_count_),
                                          options_.bloom_fp_rate);
  for (const auto& key : keys_) {
    bloom.Add(key);
  }
  const std::string bloom_block = bloom.Serialize();

  std::string file;
  file.reserve(data_.size() + index_.size() + bloom_block.size() + kFooterSize);
  file.append(data_);

  const uint64_t index_offset = static_cast<uint64_t>(file.size());
  std::string index_block;
  AppendU32(index_block, static_cast<uint32_t>(entry_count_));
  index_block.append(index_);
  file.append(index_block);
  const uint64_t index_size = static_cast<uint64_t>(index_block.size());

  const uint64_t bloom_offset = static_cast<uint64_t>(file.size());
  file.append(bloom_block);
  const uint64_t bloom_size = static_cast<uint64_t>(bloom_block.size());

  AppendU64(file, index_offset);
  AppendU64(file, index_size);
  AppendU64(file, bloom_offset);
  AppendU64(file, bloom_size);
  AppendU64(file, entry_count_);
  file.append(kMagic, sizeof(kMagic));

  std::ofstream out(path_, std::ios::binary | std::ios::trunc);
  if (!out.is_open()) {
    LOG_ERROR("sstable builder: cannot open " + path_);
    ok_ = false;
    return false;
  }
  out.write(file.data(), static_cast<std::streamsize>(file.size()));
  out.flush();
  if (!out.good()) {
    LOG_ERROR("sstable builder: write failed " + path_);
    ok_ = false;
    return false;
  }
  out.close();

  finished_ = true;
  return true;
}

// ---------------- SstableReader ----------------

SstableReader::Iterator::Iterator(const char* data, size_t size)
    : data_(data), size_(size) {
  ParseCurrent();
}

void SstableReader::Iterator::ParseCurrent() {
  valid_ = false;
  if (data_ == nullptr || pos_ + 1 + sizeof(uint32_t) > size_) {
    return;
  }
  size_t cursor = pos_;
  deleted_ = static_cast<unsigned char>(data_[cursor]) != 0;
  ++cursor;

  uint32_t key_len = 0;
  if (cursor + sizeof(uint32_t) > size_) {
    return;
  }
  std::memcpy(&key_len, data_ + cursor, sizeof(key_len));
  cursor += sizeof(uint32_t);
  if (cursor + key_len + sizeof(uint32_t) > size_) {
    return;
  }
  key_.assign(data_ + cursor, key_len);
  cursor += key_len;

  uint32_t value_len = 0;
  std::memcpy(&value_len, data_ + cursor, sizeof(value_len));
  cursor += sizeof(uint32_t);
  if (cursor + value_len > size_) {
    return;
  }
  value_.assign(data_ + cursor, value_len);
  cursor += value_len;

  pos_ = cursor;
  valid_ = true;
}

void SstableReader::Iterator::Next() {
  if (!valid_) {
    return;
  }
  ParseCurrent();
}

std::unique_ptr<SstableReader> SstableReader::Open(int number, const std::string& path) {
  std::unique_ptr<SstableReader> reader(new SstableReader());
  reader->number_ = number;
  reader->path_ = path;
  if (!reader->Load()) {
    return nullptr;
  }
  return reader;
}

bool SstableReader::Load() {
  std::ifstream in(path_, std::ios::binary);
  if (!in.is_open()) {
    LOG_ERROR("sstable reader: cannot open " + path_);
    return false;
  }
  buf_.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  in.close();

  if (buf_.size() < kFooterSize) {
    LOG_ERROR("sstable reader: file too small " + path_);
    return false;
  }

  size_t pos = buf_.size() - kFooterSize;
  uint64_t bloom_offset = 0;
  uint64_t bloom_size = 0;
  if (!ReadU64(buf_, pos, index_offset_) || !ReadU64(buf_, pos, index_size_) ||
      !ReadU64(buf_, pos, bloom_offset) || !ReadU64(buf_, pos, bloom_size) ||
      !ReadU64(buf_, pos, entry_count_)) {
    LOG_ERROR("sstable reader: broken footer " + path_);
    return false;
  }
  if (std::memcmp(buf_.data() + pos, kMagic, sizeof(kMagic)) != 0) {
    LOG_ERROR("sstable reader: bad magic " + path_);
    return false;
  }
  if (index_offset_ > buf_.size() || index_size_ > buf_.size() ||
      index_offset_ + index_size_ > buf_.size() ||
      bloom_offset + bloom_size > buf_.size()) {
    LOG_ERROR("sstable reader: invalid offsets " + path_);
    return false;
  }

  // 解析索引块
  std::string index_block(buf_, index_offset_, index_size_);
  size_t index_pos = 0;
  uint32_t count = 0;
  if (!ReadU32(index_block, index_pos, count)) {
    LOG_ERROR("sstable reader: broken index block " + path_);
    return false;
  }
  index_.clear();
  index_.reserve(count);
  for (uint32_t i = 0; i < count; ++i) {
    uint32_t key_len = 0;
    if (!ReadU32(index_block, index_pos, key_len)) {
      return false;
    }
    if (index_pos + key_len > index_block.size()) {
      return false;
    }
    std::string key(index_block, index_pos, key_len);
    index_pos += key_len;
    uint64_t offset = 0;
    if (!ReadU64(index_block, index_pos, offset)) {
      return false;
    }
    index_.emplace_back(std::move(key), offset);
  }
  if (index_.empty()) {
    LOG_ERROR("sstable reader: empty index " + path_);
    return false;
  }

  bloom_ = BloomFilter::FromRaw(buf_.data() + bloom_offset, static_cast<size_t>(bloom_size));
  smallest_key_ = index_.front().first;
  largest_key_ = index_.back().first;
  return true;
}

bool SstableReader::ParseEntryAt(uint64_t offset, std::string& key, std::string& value,
                                 bool& deleted) const {
  if (offset + 1 + sizeof(uint32_t) > index_offset_) {
    return false;
  }
  size_t pos = static_cast<size_t>(offset);
  deleted = static_cast<unsigned char>(buf_[pos]) != 0;
  ++pos;

  uint32_t key_len = 0;
  if (pos + sizeof(uint32_t) > index_offset_) {
    return false;
  }
  std::memcpy(&key_len, buf_.data() + pos, sizeof(key_len));
  pos += sizeof(uint32_t);
  if (pos + key_len + sizeof(uint32_t) > index_offset_) {
    return false;
  }
  key.assign(buf_, pos, key_len);
  pos += key_len;

  uint32_t value_len = 0;
  std::memcpy(&value_len, buf_.data() + pos, sizeof(value_len));
  pos += sizeof(uint32_t);
  if (pos + value_len > index_offset_) {
    return false;
  }
  value.assign(buf_, pos, value_len);
  return true;
}

bool SstableReader::Get(const std::string& key, std::string& value, bool& deleted,
                        bool* rejected_by_bloom) const {
  if (rejected_by_bloom != nullptr) {
    *rejected_by_bloom = false;
  }
  if (!bloom_.MayContain(key)) {
    if (rejected_by_bloom != nullptr) {
      *rejected_by_bloom = true;
    }
    return false;
  }
  if (key < smallest_key_ || key > largest_key_) {
    return false;
  }

  // 找到最后一个 <= key 的索引项
  size_t lo = 0;
  size_t hi = index_.size();
  while (lo < hi) {
    const size_t mid = lo + (hi - lo) / 2;
    if (index_[mid].first <= key) {
      lo = mid + 1;
    } else {
      hi = mid;
    }
  }
  if (lo == 0) {
    return false;
  }
  const auto& candidate = index_[lo - 1];
  std::string found_key;
  std::string found_value;
  bool found_deleted = false;
  if (!ParseEntryAt(candidate.second, found_key, found_value, found_deleted)) {
    return false;
  }
  if (found_key != key) {
    return false;
  }
  value = std::move(found_value);
  deleted = found_deleted;
  return true;
}

std::unique_ptr<SstableReader::Iterator> SstableReader::NewIterator() const {
  return std::unique_ptr<Iterator>(
      new Iterator(buf_.data(), static_cast<size_t>(index_offset_)));
}

}  // namespace kv
