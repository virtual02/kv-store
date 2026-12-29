#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <string>

#include "lsm/sstable.h"

namespace {

std::string MakeTempDir(const std::string& tag) {
  static int counter = 0;
  const auto dir = std::filesystem::temp_directory_path() /
                   ("kv_sstable_" + tag + "_" + std::to_string(::getpid()) + "_" +
                    std::to_string(counter++));
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  return dir.string();
}

TEST(SstableTest, BuildThenGetEveryKey) {
  const std::string dir = MakeTempDir("build");
  const std::string path = dir + "/000001.sst";

  kv::SstableBuilder builder(path);
  for (int i = 0; i < 200; ++i) {
    char key[16];
    std::snprintf(key, sizeof(key), "key_%04d", i);
    ASSERT_TRUE(builder.Add(key, "value_" + std::to_string(i), false));
  }
  ASSERT_TRUE(builder.Finish());
  ASSERT_EQ(builder.entry_count(), 200u);

  auto reader = kv::SstableReader::Open(1, path);
  ASSERT_NE(reader, nullptr);
  EXPECT_EQ(reader->entry_count(), 200u);
  EXPECT_EQ(reader->smallest_key(), "key_0000");
  EXPECT_EQ(reader->largest_key(), "key_0199");

  for (int i = 0; i < 200; ++i) {
    char key[16];
    std::snprintf(key, sizeof(key), "key_%04d", i);
    std::string value;
    bool deleted = true;
    ASSERT_TRUE(reader->Get(key, value, deleted)) << "key=" << key;
    EXPECT_FALSE(deleted);
    EXPECT_EQ(value, "value_" + std::to_string(i));
  }

  std::filesystem::remove_all(dir);
}

TEST(SstableTest, MissingKeyIsRejectedByBloomOrIndex) {
  const std::string dir = MakeTempDir("missing");
  const std::string path = dir + "/000002.sst";

  kv::SstableBuilder builder(path);
  for (int i = 0; i < 100; ++i) {
    char key[16];
    std::snprintf(key, sizeof(key), "k%03d", i);
    ASSERT_TRUE(builder.Add(key, "v", false));
  }
  ASSERT_TRUE(builder.Finish());

  auto reader = kv::SstableReader::Open(2, path);
  ASSERT_NE(reader, nullptr);

  std::string value = "unchanged";
  bool deleted = false;
  bool rejected = false;
  EXPECT_FALSE(reader->Get("zzz_not_exist", value, deleted, &rejected));
  EXPECT_TRUE(rejected);
  EXPECT_EQ(value, "unchanged");

  // 落在范围内但不存在的 key：Bloom 挡住或索引比对失败，都不会误命中
  EXPECT_FALSE(reader->Get("k050x", value, deleted, &rejected));

  std::filesystem::remove_all(dir);
}

TEST(SstableTest, TombstoneIsPreserved) {
  const std::string dir = MakeTempDir("tombstone");
  const std::string path = dir + "/000003.sst";

  kv::SstableBuilder builder(path);
  ASSERT_TRUE(builder.Add("a", "", true));
  ASSERT_TRUE(builder.Add("b", "keep", false));
  ASSERT_TRUE(builder.Finish());

  auto reader = kv::SstableReader::Open(3, path);
  ASSERT_NE(reader, nullptr);

  std::string value;
  bool deleted = false;
  ASSERT_TRUE(reader->Get("a", value, deleted));
  EXPECT_TRUE(deleted);
  EXPECT_TRUE(value.empty());

  ASSERT_TRUE(reader->Get("b", value, deleted));
  EXPECT_FALSE(deleted);
  EXPECT_EQ(value, "keep");

  std::filesystem::remove_all(dir);
}

TEST(SstableTest, RejectOutOfOrderInsert) {
  const std::string dir = MakeTempDir("order");
  kv::SstableBuilder builder(dir + "/000004.sst");
  EXPECT_TRUE(builder.Add("b", "1", false));
  EXPECT_FALSE(builder.Add("a", "2", false));
  EXPECT_FALSE(builder.ok());

  std::filesystem::remove_all(dir);
}

TEST(SstableTest, IteratorWalksKeysInOrder) {
  const std::string dir = MakeTempDir("iter");
  const std::string path = dir + "/000005.sst";

  kv::SstableBuilder builder(path);
  for (int i = 0; i < 50; ++i) {
    char key[16];
    std::snprintf(key, sizeof(key), "k%03d", i);
    ASSERT_TRUE(builder.Add(key, "v" + std::to_string(i), i == 10));
  }
  ASSERT_TRUE(builder.Finish());

  auto reader = kv::SstableReader::Open(5, path);
  ASSERT_NE(reader, nullptr);

  auto it = reader->NewIterator();
  int count = 0;
  std::string last_key;
  while (it->Valid()) {
    if (count > 0) {
      EXPECT_LT(last_key, it->key());
    }
    if (it->key() == "k010") {
      EXPECT_TRUE(it->deleted());
    }
    last_key = it->key();
    ++count;
    it->Next();
  }
  EXPECT_EQ(count, 50);

  std::filesystem::remove_all(dir);
}

}  // namespace
