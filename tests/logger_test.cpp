#include <gtest/gtest.h>

#include "common/logger.h"

TEST(LoggerTest, SetLevelAndLogNoThrow) {
  kv::SetLogLevel(kv::LogLevel::DEBUG);
  EXPECT_NO_THROW(LOG_DEBUG("debug 日志"));
  EXPECT_NO_THROW(LOG_INFO("info 日志"));
  EXPECT_NO_THROW(LOG_WARN("warn 日志"));
  EXPECT_NO_THROW(LOG_ERROR("error 日志"));

  // 调高级别后，低级别日志被过滤，调用本身也不应抛异常
  kv::SetLogLevel(kv::LogLevel::ERROR);
  EXPECT_NO_THROW(LOG_INFO("应被过滤的 info"));
  EXPECT_NO_THROW(LOG_ERROR("仍应输出的 error"));
}
