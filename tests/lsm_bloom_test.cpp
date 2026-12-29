#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "lsm/bloom_filter.h"

namespace {

using kv::BloomFilter;

TEST(BloomFilterTest, NoFalseNegative) {
  BloomFilter filter = BloomFilter::Create(1000, 0.01);
  ASSERT_GT(filter.BitCount(), 0u);
  ASSERT_GT(filter.HashCount(), 0u);

  for (int i = 0; i < 1000; ++i) {
    filter.Add("key_" + std::to_string(i));
  }
  for (int i = 0; i < 1000; ++i) {
    EXPECT_TRUE(filter.MayContain("key_" + std::to_string(i))) << "i=" << i;
  }
}

TEST(BloomFilterTest, FalsePositiveRateStaysLow) {
  BloomFilter filter = BloomFilter::Create(1000, 0.01);
  for (int i = 0; i < 1000; ++i) {
    filter.Add("key_" + std::to_string(i));
  }

  int false_positive = 0;
  for (int i = 0; i < 10000; ++i) {
    if (filter.MayContain("absent_" + std::to_string(i))) {
      ++false_positive;
    }
  }
  // 目标误判率 1%，给出宽松上限 3% 以适应双哈希近似
  EXPECT_LT(false_positive, 300) << "false_positive=" << false_positive;
}

TEST(BloomFilterTest, SerializeAndRestore) {
  BloomFilter filter = BloomFilter::Create(200, 0.01);
  for (int i = 0; i < 200; ++i) {
    filter.Add("k" + std::to_string(i));
  }

  const std::string raw = filter.Serialize();
  BloomFilter restored = BloomFilter::FromRaw(raw.data(), raw.size());

  EXPECT_EQ(restored.BitCount(), filter.BitCount());
  EXPECT_EQ(restored.HashCount(), filter.HashCount());
  for (int i = 0; i < 200; ++i) {
    EXPECT_TRUE(restored.MayContain("k" + std::to_string(i))) << "i=" << i;
  }
}

TEST(BloomFilterTest, EmptyFilterNeverRejects) {
  BloomFilter filter;
  EXPECT_TRUE(filter.Empty());
  EXPECT_TRUE(filter.MayContain("anything"));
}

TEST(BloomFilterTest, BrokenRawFallsBackToEmpty) {
  const char buffer[3] = {1, 2, 3};
  BloomFilter filter = BloomFilter::FromRaw(buffer, sizeof(buffer));
  EXPECT_TRUE(filter.Empty());
}

}  // namespace
