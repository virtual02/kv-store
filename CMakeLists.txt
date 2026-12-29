cmake_minimum_required(VERSION 3.16)
project(kv-store CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

add_compile_options(-Wall -Wextra -Wpedantic)

# 拉取 GoogleTest（网络可达时在 configure 阶段下载）
include(FetchContent)
FetchContent_Declare(
  googletest
  GIT_REPOSITORY https://github.com/google/googletest.git
  GIT_TAG v1.14.0)
FetchContent_MakeAvailable(googletest)

include_directories(${CMAKE_CURRENT_SOURCE_DIR}/include)

# 核心静态库
file(GLOB_RECURSE KV_SOURCES src/*.cpp)
add_library(kvstore STATIC ${KV_SOURCES})

# 命令行演示程序
add_executable(kv-cli cli/main.cpp)
target_link_libraries(kv-cli PRIVATE kvstore)

# Mini LSM-Tree 端到端演示与自检
add_executable(lsm-demo cli/lsm_demo.cpp)
target_link_libraries(lsm-demo PRIVATE kvstore)

# 单元测试
enable_testing()
add_executable(kv-tests
  tests/logger_test.cpp
  tests/skiplist_test.cpp
  tests/lru_cache_test.cpp
  tests/wal_test.cpp
  tests/kv_store_test.cpp
  tests/lsm_bloom_test.cpp
  tests/lsm_memtable_test.cpp
  tests/lsm_sstable_test.cpp
  tests/lsm_engine_test.cpp)
target_link_libraries(kv-tests PRIVATE gtest_main kvstore)
include(GoogleTest)
gtest_discover_tests(kv-tests)
