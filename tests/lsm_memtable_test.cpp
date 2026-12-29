#include <gtest/gtest.h>

#include <string>

#include "lsm/memtable.h"

namespace {

using kv::MemTable;

TEST(MemTableTest, PutGetAndOverwrite) {
  MemTable table;
  table.Put("a", "1");
  table.Put("b", "2");
  table.Put("a", "3");

  EXPECT_EQ(table.EntryCount(), 2u);  // 覆盖不新增条目

  MemTable::Value value;
  ASSERT_TRUE(table.Get("a", value));
  EXPECT_FALSE(value.deleted);
  EXPECT_EQ(value.data, "3");

  ASSERT_TRUE(table.Get("b", value));
  EXPECT_EQ(value.data, "2");

  EXPECT_FALSE(table.Get("missing", value));
}

TEST(MemTableTest, DeleteWritesTombstone) {
  MemTable table;
  table.Put("a", "1");
  table.Delete("a");

  MemTable::Value value;
  ASSERT_TRUE(table.Get("a", value));
  EXPECT_TRUE(value.deleted);
  EXPECT_EQ(table.EntryCount(), 1u);

  table.Delete("never_exist");
  ASSERT_TRUE(table.Get("never_exist", value));
  EXPECT_TRUE(value.deleted);
}

TEST(MemTableTest, SnapshotIsSortedByKey) {
  MemTable table;
  table.Put("c", "3");
  table.Put("a", "1");
  table.Put("b", "2");
  table.Delete("d");

  const auto snapshot = table.Snapshot();
  ASSERT_EQ(snapshot.size(), 4u);
  EXPECT_EQ(snapshot[0].first, "a");
  EXPECT_EQ(snapshot[1].first, "b");
  EXPECT_EQ(snapshot[2].first, "c");
  EXPECT_EQ(snapshot[3].first, "d");
  EXPECT_TRUE(snapshot[3].second.deleted);
}

TEST(MemTableTest, ClearResetsEverything) {
  MemTable table;
  table.Put("a", "1");
  table.Put("b", "2");
  EXPECT_GT(table.ApproxBytes(), 0u);

  table.Clear();
  EXPECT_TRUE(table.Empty());
  EXPECT_EQ(table.EntryCount(), 0u);
  EXPECT_EQ(table.ApproxBytes(), 0u);

  MemTable::Value value;
  EXPECT_FALSE(table.Get("a", value));
  EXPECT_TRUE(table.Snapshot().empty());
}

TEST(MemTableTest, ApproxBytesGrowsWithWrites) {
  MemTable table;
  const size_t before = table.ApproxBytes();
  table.Put("key", std::string(100, 'x'));
  EXPECT_GT(table.ApproxBytes(), before + 100);
}

}  // namespace
