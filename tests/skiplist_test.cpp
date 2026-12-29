#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "index/skiplist.h"

using namespace kv;

TEST(SkipListTest, EmptyGetAndDelete) {
  SkipList sl;
  std::string v;
  EXPECT_FALSE(sl.Get("a", v));
  EXPECT_FALSE(sl.Contains("a"));
  EXPECT_FALSE(sl.Delete("a"));
  EXPECT_EQ(sl.Size(), 0);
}

TEST(SkipListTest, PutGetAndSize) {
  SkipList sl;
  EXPECT_TRUE(sl.Put("k1", "v1"));
  EXPECT_TRUE(sl.Put("k2", "v2"));
  EXPECT_EQ(sl.Size(), 2);

  std::string v;
  EXPECT_TRUE(sl.Get("k1", v));
  EXPECT_EQ(v, "v1");
  EXPECT_TRUE(sl.Get("k2", v));
  EXPECT_EQ(v, "v2");
  EXPECT_FALSE(sl.Contains("k3"));
}

TEST(SkipListTest, PutOverwriteKeepsSize) {
  SkipList sl;
  EXPECT_TRUE(sl.Put("k", "v1"));
  EXPECT_FALSE(sl.Put("k", "v2"));  // 覆盖，不新增
  EXPECT_EQ(sl.Size(), 1);

  std::string v;
  EXPECT_TRUE(sl.Get("k", v));
  EXPECT_EQ(v, "v2");
}

TEST(SkipListTest, DeleteExistingAndMissing) {
  SkipList sl;
  sl.Put("a", "1");
  sl.Put("b", "2");
  EXPECT_TRUE(sl.Delete("a"));
  EXPECT_EQ(sl.Size(), 1);
  EXPECT_FALSE(sl.Contains("a"));
  EXPECT_FALSE(sl.Delete("a"));  // 重复删除失败
}

TEST(SkipListTest, RangeIsHalfOpenAndSorted) {
  SkipList sl;
  for (const char* k : {"a", "b", "c", "d", "e"}) {
    sl.Put(k, std::string("val-") + k);
  }
  auto res = sl.Range("b", "d");  // [b, d)
  ASSERT_EQ(res.size(), 2);
  EXPECT_EQ(res[0].first, "b");
  EXPECT_EQ(res[1].first, "c");
}

TEST(SkipListTest, KeysStoredInLexicographicOrder) {
  SkipList sl;
  for (const char* k : {"x", "m", "a", "z", "p"}) {
    sl.Put(k, k);
  }
  auto all = sl.Range("a", "zzz");
  ASSERT_EQ(all.size(), 5);
  EXPECT_EQ(all[0].first, "a");
  EXPECT_EQ(all[1].first, "m");
  EXPECT_EQ(all[2].first, "p");
  EXPECT_EQ(all[3].first, "x");
  EXPECT_EQ(all[4].first, "z");
}
