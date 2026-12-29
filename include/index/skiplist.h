#pragma once

#include <string>
#include <utility>
#include <vector>

namespace kv {

// 跳表：内存中的有序索引，key/value 均为 std::string，按 key 字典序升序。
// 一期为单线程使用，不内置互斥锁；并发安全在后续网络层统一加锁。
class SkipList {
 public:
  explicit SkipList(int max_level = 12, double p = 0.5);
  ~SkipList();

  SkipList(const SkipList&) = delete;
  SkipList& operator=(const SkipList&) = delete;

  // 插入或覆盖；返回 true 表示新增，false 表示覆盖已存在的 key
  bool Put(const std::string& key, const std::string& value);

  // 查找：命中则写入 value 并返回 true，否则返回 false
  bool Get(const std::string& key, std::string& value) const;

  // 删除：返回 true 表示删除成功，false 表示 key 不存在
  bool Delete(const std::string& key);

  bool Contains(const std::string& key) const;

  int Size() const { return size_; }

  // 范围查询 [start, end)，结果按 key 升序返回。
  // start 为空表示无下界，end 为空表示无上界。
  std::vector<std::pair<std::string, std::string>> Range(
      const std::string& start, const std::string& end) const;

 private:
  struct Node {
    std::string key;
    std::string value;
    std::vector<Node*> forward;
    Node(const std::string& k, const std::string& v, int level)
        : key(k), value(v), forward(level + 1, nullptr) {}
  };

  int RandomLevel() const;

  Node* header_;
  int max_level_;
  double p_;
  int size_;
  int current_level_;
};

}  // namespace kv
