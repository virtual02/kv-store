#include "common/logger.h"

#include <chrono>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <sstream>
#include <thread>

namespace kv {
namespace {

LogLevel g_min_level = LogLevel::INFO;
std::mutex g_log_mutex;

const char* LevelName(LogLevel level) {
  switch (level) {
    case LogLevel::DEBUG: return "DEBUG";
    case LogLevel::INFO:  return "INFO";
    case LogLevel::WARN:  return "WARN";
    case LogLevel::ERROR: return "ERROR";
  }
  return "UNKNOWN";
}

std::string Timestamp() {
  using namespace std::chrono;
  auto now = system_clock::now();
  auto t = system_clock::to_time_t(now);
  auto ms = duration_cast<milliseconds>(now.time_since_epoch()) % 1000;

  std::tm tm{};
  localtime_r(&t, &tm);

  char buf[32];
  std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d.%03d",
                tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                tm.tm_hour, tm.tm_min, tm.tm_sec, static_cast<int>(ms.count()));
  return std::string(buf);
}

}  // namespace

void SetLogLevel(LogLevel level) {
  g_min_level = level;
}

void Log(LogLevel level, const char* file, int line, const std::string& msg) {
  if (static_cast<int>(level) < static_cast<int>(g_min_level)) {
    return;
  }

  std::ostringstream oss;
  oss << "[" << Timestamp() << "] [" << LevelName(level) << "] "
      << "[" << std::this_thread::get_id() << "] "
      << file << ":" << line << " " << msg;

  std::lock_guard<std::mutex> lock(g_log_mutex);
  std::fprintf(stderr, "%s\n", oss.str().c_str());
}

}  // namespace kv
