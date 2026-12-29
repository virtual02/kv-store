#include <gtest/gtest.h>

#include <string>

#include "cache/lru_cache.h"

using namespace kv;

TEST(LruCacheTest, MissOnEmpty) {
  LruCache cache(3);
  std::string v;
  EXPECT_FALSE(cache.Get("a", v));
  EXPECT_EQ(cache.Size(), 0);
}

TEST(LruCacheTest, HitAndUpdateValue) {
  LruCache cache(3);
  cache.Put("a", "1");
  std::string v;
  EXPECT_TRUE(cache.Get("a", v));
  EXPECT_EQ(v, "1");

  cache.Put("a", "2");  // 更新值，不新增条目
  EXPECT_EQ(cache.Size(), 1);
  EXPECT_TRUE(cache.Get("a", v));
  EXPECT_EQ(v, "2");
}

TEST(LruCacheTest, EvictsLeastRecentlyUsed) {
  LruCache cache(2);
  cache.Put("a", "1");
  cache.Put("b", "2");
  cache.Put("c", "3");  // 容量超限，汰汰 a

  EXPECT_FALSE(cache.Contains("a"));
  EXPECT_TRUE(cache.Contains("b"));
  EXPECT_TRUE(cache.Contains("c"));
  EXPECT_EQ(cache.Size(), 2);
}

TEST(LruCacheTest, GetRefreshesRecency) {
  LruCache cache(2);
  cache.Put("a", "1");
  cache.Put("b", "2");

  std::string v;
  cache.Get("a", v);  // 访问 a，a 变为最近使用，b 成为最久未用

  cache.Put("c", "3");  // 汰汰 b，保留 a
  EXPECT_TRUE(cache.Contains("a"));
  EXPECT_FALSE(cache.Contains("b"));
  EXPECT_TRUE(cache.Contains("c"));
}
