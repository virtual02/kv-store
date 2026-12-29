#pragma once

#include <string>

namespace kv {

enum class LogLevel { DEBUG = 0, INFO = 1, WARN = 2, ERROR = 3 };

// 设置全局日志级别，低于该级别的日志不输出
void SetLogLevel(LogLevel level);

// 内部使用的统一日志入口，一般通过下面的宏调用
void Log(LogLevel level, const char* file, int line, const std::string& msg);

#define LOG_DEBUG(msg) ::kv::Log(::kv::LogLevel::DEBUG, __FILE__, __LINE__, (msg))
#define LOG_INFO(msg)  ::kv::Log(::kv::LogLevel::INFO,  __FILE__, __LINE__, (msg))
#define LOG_WARN(msg)  ::kv::Log(::kv::LogLevel::WARN,  __FILE__, __LINE__, (msg))
#define LOG_ERROR(msg) ::kv::Log(::kv::LogLevel::ERROR, __FILE__, __LINE__, (msg))

}  // namespace kv
