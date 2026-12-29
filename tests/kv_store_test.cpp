#include <gtest/gtest.h>

#include <cstdio>
#include <string>
#include <vector>

#include "store/kv_store.h"

using namespace kv;

TEST(KvStoreTest, BasicPutGetDeleteRange) {
  const std::string path = "/tmp/kv_store_basic.log";
  std::remove(path.c_str());

  KvStore store(path, 4);
  store.Put("a", "1");
  store.Put("b", "2");
  store.Put("c", "3");

  std::string v;
  EXPECT_TRUE(store.Get("b", v));
  EXPECT_EQ(v, "2");
  EXPECT_EQ(store.Size(), 3);

  EXPECT_TRUE(store.Delete("a"));
  EXPECT_FALSE(store.Get("a", v));
  EXPECT_EQ(store.Size(), 2);

  auto range = store.Range("b", "z");
  ASSERT_EQ(range.size(), 2);
  EXPECT_EQ(range[0].first, "b");
  EXPECT_EQ(range[1].first, "c");
  std::remove(path.c_str());
}

TEST(KvStoreTest, RecoversAfterRestart) {
  const std::string path = "/tmp/kv_store_recover.log";
  std::remove(path.c_str());

  {
    KvStore store(path, 2);
    store.Put("a", "1");
    store.Put("b", "2");
    store.Delete("a");
  }

  // 模拟重启：用同一 WAL 路径重新打开
  KvStore store(path, 2);
  std::string v;
  EXPECT_FALSE(store.Get("a", v));
  EXPECT_TRUE(store.Get("b", v));
  EXPECT_EQ(v, "2");
  EXPECT_EQ(store.Size(), 1);
  std::remove(path.c_str());
}

TEST(KvStoreTest, MissAfterCacheEvictionFallsBackToIndex) {
  const std::string path = "/tmp/kv_store_cache.log";
  std::remove(path.c_str());

  KvStore store(path, 1);  // 缓存容量仅 1
  store.Put("a", "1");
  store.Put("b", "2");  // 缓存汰汰 a

  std::string v;
  EXPECT_TRUE(store.Get("a", v));  // 缓存未命中，回退索引取回
  EXPECT_EQ(v, "1");
  EXPECT_TRUE(store.Get("b", v));
  EXPECT_EQ(v, "2");
  std::remove(path.c_str());
}
