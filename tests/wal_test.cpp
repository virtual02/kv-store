#include <gtest/gtest.h>

#include <cstdio>
#include <string>
#include <vector>

#include "wal/wal.h"

using namespace kv;

namespace {
struct Record {
  WalOp op;
  std::string key;
  std::string value;
};
}  // namespace

TEST(WalTest, EmptyReplayCallsBackNothing) {
  const std::string path = "/tmp/kv_wal_empty.log";
  std::remove(path.c_str());

  Wal wal(path);
  std::vector<Record> records;
  wal.Replay([&](WalOp op, const std::string& k, const std::string& v) {
    records.push_back({op, k, v});
  });
  EXPECT_TRUE(records.empty());
  std::remove(path.c_str());
}

TEST(WalTest, ReplayPutAndDeleteInOrder) {
  const std::string path = "/tmp/kv_wal_replay.log";
  std::remove(path.c_str());

  {
    Wal wal(path);
    wal.AppendPut("a", "1");
    wal.AppendPut("b", "2");
    wal.AppendDelete("a");
  }

  std::vector<Record> records;
  Wal wal(path);
  wal.Replay([&](WalOp op, const std::string& k, const std::string& v) {
    records.push_back({op, k, v});
  });

  ASSERT_EQ(records.size(), 3);
  EXPECT_EQ(records[0].op, WalOp::Put);
  EXPECT_EQ(records[0].key, "a");
  EXPECT_EQ(records[0].value, "1");
  EXPECT_EQ(records[1].op, WalOp::Put);
  EXPECT_EQ(records[1].key, "b");
  EXPECT_EQ(records[1].value, "2");
  EXPECT_EQ(records[2].op, WalOp::Delete);
  EXPECT_EQ(records[2].key, "a");
  std::remove(path.c_str());
}

TEST(WalTest, SurvivesReopenLikeRestart) {
  const std::string path = "/tmp/kv_wal_reopen.log";
  std::remove(path.c_str());

  {
    Wal wal(path);
    wal.AppendPut("k", "v");
    wal.Sync();
  }

  // 模拟进程重启后重新打开日志
  Wal wal(path);
  std::vector<Record> records;
  wal.Replay([&](WalOp op, const std::string& k, const std::string& v) {
    records.push_back({op, k, v});
  });

  ASSERT_EQ(records.size(), 1);
  EXPECT_EQ(records[0].op, WalOp::Put);
  EXPECT_EQ(records[0].key, "k");
  EXPECT_EQ(records[0].value, "v");
  std::remove(path.c_str());
}
