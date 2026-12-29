#include "lsm/bloom_filter.h"

#include <cmath>
#include <cstring>

namespace kv {
namespace {

constexpr uint64_t kFnvOffset = 1469598103934665603ULL;
constexpr uint64_t kFnvPrime = 1099511628211ULL;

uint64_t Fnv1a(std::string_view key, uint64_t seed) {
  uint64_t hash = seed;
  for (unsigned char c : key) {
    hash ^= static_cast<uint64_t>(c);
    hash *= kFnvPrime;
  }
  return hash;
}

}  // namespace

BloomFilter::BloomFilter(size_t bit_count, uint32_t hash_count)
    : bit_count_(bit_count), hash_count_(hash_count) {
  bits_.assign((bit_count_ + 7) / 8, 0);
}

BloomFilter BloomFilter::Create(size_t expected_keys, double false_positive_rate) {
  if (expected_keys == 0) {
    expected_keys = 1;
  }
  if (false_positive_rate <= 0.0 || false_positive_rate >= 1.0) {
    false_positive_rate = 0.01;
  }

  const double ln2 = std::log(2.0);
  const double bits =
      -static_cast<double>(expected_keys) * std::log(false_positive_rate) / (ln2 * ln2);

  size_t bit_count = static_cast<size_t>(bits) + 1;
  bit_count = (bit_count + 7) / 8 * 8;  // 对齐到字节

  auto hash_count =
      static_cast<uint32_t>(std::lround(ln2 * static_cast<double>(bit_count) /
                                        static_cast<double>(expected_keys)));
  if (hash_count < 1) {
    hash_count = 1;
  }
  if (hash_count > 32) {
    hash_count = 32;
  }

  return BloomFilter(bit_count, hash_count);
}

void BloomFilter::SetBit(uint64_t index) {
  bits_[index / 8] = static_cast<uint8_t>(bits_[index / 8] | (1u << (index % 8)));
}

bool BloomFilter::GetBit(uint64_t index) const {
  return (bits_[index / 8] & (1u << (index % 8))) != 0;
}

void BloomFilter::Add(std::string_view key) {
  if (bit_count_ == 0 || hash_count_ == 0) {
    return;
  }
  const uint64_t h1 = Fnv1a(key, kFnvOffset);
  const uint64_t h2 = Fnv1a(key, kFnvOffset ^ 0x9e3779b97f4a7c15ULL) | 1ULL;
  for (uint32_t i = 0; i < hash_count_; ++i) {
    SetBit((h1 + static_cast<uint64_t>(i) * h2) % bit_count_);
  }
}

bool BloomFilter::MayContain(std::string_view key) const {
  if (bit_count_ == 0 || hash_count_ == 0) {
    return true;  // 没有过滤器时不能据此排除
  }
  const uint64_t h1 = Fnv1a(key, kFnvOffset);
  const uint64_t h2 = Fnv1a(key, kFnvOffset ^ 0x9e3779b97f4a7c15ULL) | 1ULL;
  for (uint32_t i = 0; i < hash_count_; ++i) {
    if (!GetBit((h1 + static_cast<uint64_t>(i) * h2) % bit_count_)) {
      return false;
    }
  }
  return true;
}

std::string BloomFilter::Serialize() const {
  std::string out;
  const uint64_t bit_count = static_cast<uint64_t>(bit_count_);
  const uint32_t hash_count = hash_count_;
  out.append(reinterpret_cast<const char*>(&bit_count), sizeof(bit_count));
  out.append(reinterpret_cast<const char*>(&hash_count), sizeof(hash_count));
  out.append(reinterpret_cast<const char*>(bits_.data()), bits_.size());
  return out;
}

BloomFilter BloomFilter::FromRaw(const char* data, size_t size) {
  if (data == nullptr || size < sizeof(uint64_t) + sizeof(uint32_t)) {
    return BloomFilter();
  }

  uint64_t bit_count = 0;
  uint32_t hash_count = 0;
  std::memcpy(&bit_count, data, sizeof(bit_count));
  std::memcpy(&hash_count, data + sizeof(bit_count), sizeof(hash_count));

  const size_t expected_bytes = (static_cast<size_t>(bit_count) + 7) / 8;
  const size_t header = sizeof(uint64_t) + sizeof(uint32_t);
  if (size < header + expected_bytes) {
    return BloomFilter();
  }

  BloomFilter filter(static_cast<size_t>(bit_count), hash_count);
  std::memcpy(filter.bits_.data(), data + header, expected_bytes);
  return filter;
}

}  // namespace kv
