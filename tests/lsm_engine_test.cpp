#include <gtest/gtest.h>
#include <unistd.h>

#include <cstdio>
#include <filesystem>
#include <string>

#include "lsm/lsm_engine.h"
#include "wal/wal.h"

namespace {

std::string MakeTempDir(const std::string& tag) {
  static int counter = 0;
  const auto dir = std::filesystem::temp_directory_path() /
                   ("kv_lsm_" + tag + "_" + std::to_string(::getpid()) + "_" +
                    std::to_string(counter++));
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  return dir.string();
}

kv::LsmOptions MakeOptions(const std::string& dir) {
  kv::LsmOptions options;
  options.data_dir = dir;
  options.memtable_flush_entries = 1000;
  options.memtable_flush_bytes = 1024 * 1024;
  options.l0_compaction_trigger = 4;
  options.sstable_target_bytes = 512;
  return options;
}

TEST(LsmEngineTest, PutGetDeleteInMemTable) {
  const std::string dir = MakeTempDir("basic");
  kv::LsmEngine engine(MakeOptions(dir));
  ASSERT_TRUE(engine.Open());

  EXPECT_TRUE(engine.Put("a", "1"));
  EXPECT_TRUE(engine.Put("b", "2"));

  std::string value;
  ASSERT_TRUE(engine.Get("a", value));
  EXPECT_EQ(value, "1");

  EXPECT_TRUE(engine.Delete("a"));
  EXPECT_FALSE(engine.Get("a", value));
  EXPECT_FALSE(engine.Get("never", value));

  engine.Close();
  std::filesystem::remove_all(dir);
}

TEST(LsmEngineTest, FlushMovesDataToLevel0) {
  const std::string dir = MakeTempDir("flush");
  kv::LsmEngine engine(MakeOptions(dir));
  ASSERT_TRUE(engine.Open());

  for (int i = 0; i < 20; ++i) {
    ASSERT_TRUE(engine.Put("key_" + std::to_string(i), "value_" + std::to_string(i)));
  }
  EXPECT_EQ(engine.file_count(0), 0u);

  ASSERT_TRUE(engine.ForceFlush());
  EXPECT_EQ(engine.file_count(0), 1u);
  EXPECT_EQ(engine.memtable_entries(), 0u);

  std::string value;
  for (int i = 0; i < 20; ++i) {
    ASSERT_TRUE(engine.Get("key_" + std::to_string(i), value)) << "i=" << i;
    EXPECT_EQ(value, "value_" + std::to_string(i));
  }
  EXPECT_EQ(engine.stats().flush_count, 1u);

  engine.Close();
  std::filesystem::remove_all(dir);
}

TEST(LsmEngineTest, ReopenKeepsFlushedData) {
  const std::string dir = MakeTempDir("reopen");
  const auto options = MakeOptions(dir);

  {
    kv::LsmEngine engine(options);
    ASSERT_TRUE(engine.Open());
    ASSERT_TRUE(engine.Put("k1", "v1"));
    ASSERT_TRUE(engine.Put("k2", "v2"));
    ASSERT_TRUE(engine.ForceFlush());
    engine.Close();
  }

  kv::LsmEngine reopened(options);
  ASSERT_TRUE(reopened.Open());
  EXPECT_EQ(reopened.file_count(0), 1u);

  std::string value;
  ASSERT_TRUE(reopened.Get("k1", value));
  EXPECT_EQ(value, "v1");
  ASSERT_TRUE(reopened.Get("k2", value));
  EXPECT_EQ(value, "v2");

  reopened.Close();
  std::filesystem::remove_all(dir);
}

TEST(LsmEngineTest, TombstoneSurvivesReopen) {
  const std::string dir = MakeTempDir("tombstone");
  const auto options = MakeOptions(dir);

  {
    kv::LsmEngine engine(options);
    ASSERT_TRUE(engine.Open());
    ASSERT_TRUE(engine.Put("gone", "value"));
    ASSERT_TRUE(engine.ForceFlush());
    ASSERT_TRUE(engine.Delete("gone"));
    ASSERT_TRUE(engine.ForceFlush());
    std::string deleted_value;
    EXPECT_FALSE(engine.Get("gone", deleted_value));
    engine.Close();
  }

  kv::LsmEngine reopened(options);
  ASSERT_TRUE(reopened.Open());
  std::string value;
  EXPECT_FALSE(reopened.Get("gone", value));

  reopened.Close();
  std::filesystem::remove_all(dir);
}

TEST(LsmEngineTest, CompactionMergesFilesAndDropsTombstone) {
  const std::string dir = MakeTempDir("compact");
  kv::LsmEngine engine(MakeOptions(dir));
  ASSERT_TRUE(engine.Open());

  ASSERT_TRUE(engine.Put("a", "1"));
  ASSERT_TRUE(engine.Put("b", "2"));
  ASSERT_TRUE(engine.ForceFlush());
  ASSERT_TRUE(engine.Put("a", "9"));
  ASSERT_TRUE(engine.Delete("b"));
  ASSERT_TRUE(engine.ForceFlush());
  ASSERT_EQ(engine.file_count(0), 2u);

  std::string value;
  ASSERT_TRUE(engine.Get("a", value));
  EXPECT_EQ(value, "9");
  EXPECT_FALSE(engine.Get("b", value));

  ASSERT_TRUE(engine.ForceCompact());
  EXPECT_EQ(engine.file_count(0), 0u);
  EXPECT_EQ(engine.file_count(1), 1u);
  EXPECT_EQ(engine.stats().compaction_count, 1u);

  ASSERT_TRUE(engine.Get("a", value));
  EXPECT_EQ(value, "9");
  EXPECT_FALSE(engine.Get("b", value));

  engine.Close();

  // 墓碑被丢弃后重开也不能复活被删的 key
  kv::LsmEngine reopened(MakeOptions(dir));
  ASSERT_TRUE(reopened.Open());
  ASSERT_TRUE(reopened.Get("a", value));
  EXPECT_EQ(value, "9");
  EXPECT_FALSE(reopened.Get("b", value));
  reopened.Close();

  std::filesystem::remove_all(dir);
}

TEST(LsmEngineTest, AutoFlushAndCompactionUnderSmallThreshold) {
  const std::string dir = MakeTempDir("auto");
  kv::LsmOptions options = MakeOptions(dir);
  options.memtable_flush_entries = 5;
  options.l0_compaction_trigger = 2;
  options.sstable_target_bytes = 128;

  kv::LsmEngine engine(options);
  ASSERT_TRUE(engine.Open());

  for (int i = 0; i < 40; ++i) {
    char key[8];
    std::snprintf(key, sizeof(key), "k%02d", i);
    ASSERT_TRUE(engine.Put(key, "v" + std::to_string(i)));
  }
  ASSERT_TRUE(engine.Put("k00", "latest"));

  EXPECT_GT(engine.stats().flush_count, 0u);
  EXPECT_GT(engine.stats().compaction_count, 0u);

  std::string value;
  ASSERT_TRUE(engine.Get("k00", value));
  EXPECT_EQ(value, "latest");
  for (int i = 1; i < 40; ++i) {
    char key[8];
    std::snprintf(key, sizeof(key), "k%02d", i);
    ASSERT_TRUE(engine.Get(key, value)) << "key=" << key;
    EXPECT_EQ(value, "v" + std::to_string(i));
  }

  engine.Close();

  kv::LsmEngine reopened(options);
  ASSERT_TRUE(reopened.Open());
  ASSERT_TRUE(reopened.Get("k00", value));
  EXPECT_EQ(value, "latest");
  ASSERT_TRUE(reopened.Get("k39", value));
  EXPECT_EQ(value, "v39");
  reopened.Close();

  std::filesystem::remove_all(dir);
}

TEST(LsmEngineTest, RecoversFromWalWhenNoSstableExists) {
  const std::string dir = MakeTempDir("walrecover");
  std::filesystem::create_directories(dir + "/wal");
  std::filesystem::create_directories(dir + "/sst");

  {
    kv::Wal wal(dir + "/wal/000001.log");
    ASSERT_TRUE(wal.IsOpen());
    ASSERT_TRUE(wal.AppendPut("k1", "v1"));
    ASSERT_TRUE(wal.AppendPut("k2", "v2"));
    ASSERT_TRUE(wal.AppendDelete("k1"));
    wal.Sync();
  }

  kv::LsmEngine engine(MakeOptions(dir));
  ASSERT_TRUE(engine.Open());
  EXPECT_EQ(engine.memtable_entries(), 2u);

  std::string value;
  EXPECT_FALSE(engine.Get("k1", value));
  ASSERT_TRUE(engine.Get("k2", value));
  EXPECT_EQ(value, "v2");

  // flush 之后 WAL 应被清理，数据落到 SSTable
  ASSERT_TRUE(engine.ForceFlush());
  EXPECT_EQ(engine.file_count(0), 1u);

  engine.Close();

  kv::LsmEngine reopened(MakeOptions(dir));
  ASSERT_TRUE(reopened.Open());
  EXPECT_EQ(reopened.memtable_entries(), 0u);
  EXPECT_FALSE(reopened.Get("k1", value));
  ASSERT_TRUE(reopened.Get("k2", value));
  EXPECT_EQ(value, "v2");
  reopened.Close();

  std::filesystem::remove_all(dir);
}

TEST(LsmEngineTest, RangeMergesLevelsAndFiltersTombstone) {
  const std::string dir = MakeTempDir("range");
  kv::LsmEngine engine(MakeOptions(dir));
  ASSERT_TRUE(engine.Open());

  ASSERT_TRUE(engine.Put("a", "1"));
  ASSERT_TRUE(engine.Put("b", "2"));
  ASSERT_TRUE(engine.Put("c", "3"));
  ASSERT_TRUE(engine.ForceFlush());

  ASSERT_TRUE(engine.Put("b", "22"));
  ASSERT_TRUE(engine.Put("d", "4"));
  ASSERT_TRUE(engine.Delete("c"));
  ASSERT_TRUE(engine.ForceFlush());

  const auto all = engine.Range("", "", 0);
  ASSERT_EQ(all.size(), 3u);
  EXPECT_EQ(all[0].first, "a");
  EXPECT_EQ(all[0].second, "1");
  EXPECT_EQ(all[1].first, "b");
  EXPECT_EQ(all[1].second, "22");
  EXPECT_EQ(all[2].first, "d");
  EXPECT_EQ(all[2].second, "4");

  const auto bounded = engine.Range("b", "d", 0);
  ASSERT_EQ(bounded.size(), 1u);
  EXPECT_EQ(bounded[0].first, "b");

  const auto limited = engine.Range("", "", 2);
  ASSERT_EQ(limited.size(), 2u);
  EXPECT_EQ(limited[1].first, "b");

  engine.Close();
  std::filesystem::remove_all(dir);
}

TEST(LsmEngineTest, OrphanSstableIsCleanedOnOpen) {
  const std::string dir = MakeTempDir("orphan");
  const auto options = MakeOptions(dir);

  {
    kv::LsmEngine engine(options);
    ASSERT_TRUE(engine.Open());
    ASSERT_TRUE(engine.Put("k", "v"));
    ASSERT_TRUE(engine.ForceFlush());
    engine.Close();
  }

  // 模拟“写出 SSTable 但 MANIFEST 未更新”就崩溃留下的孤儿文件
  std::string live_sst;
  for (const auto& entry : std::filesystem::directory_iterator(dir + "/sst")) {
    if (entry.path().extension() == ".sst") {
      live_sst = entry.path().string();
    }
  }
  ASSERT_FALSE(live_sst.empty());
  const std::string orphan = dir + "/sst/000099.sst";
  std::filesystem::copy_file(live_sst, orphan);

  kv::LsmEngine reopened(options);
  ASSERT_TRUE(reopened.Open());
  EXPECT_FALSE(std::filesystem::exists(orphan));

  std::string value;
  ASSERT_TRUE(reopened.Get("k", value));
  EXPECT_EQ(value, "v");
  reopened.Close();

  std::filesystem::remove_all(dir);
}

}  // namespace
