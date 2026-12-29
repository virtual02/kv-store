#include "index/skiplist.h"

#include <cstdlib>
#include <random>

namespace kv {

SkipList::SkipList(int max_level, double p)
    : max_level_(max_level), p_(p), size_(0), current_level_(1) {
  header_ = new Node("", "", max_level_);
}

SkipList::~SkipList() {
  Node* cur = header_->forward[0];
  while (cur != nullptr) {
    Node* next = cur->forward[0];
    delete cur;
    cur = next;
  }
  delete header_;
}

int SkipList::RandomLevel() const {
  static std::mt19937 rng(std::random_device{}());
  static std::uniform_real_distribution<double> dist(0.0, 1.0);
  int level = 1;
  while (level < max_level_ && dist(rng) < p_) {
    ++level;
  }
  return level;
}

bool SkipList::Get(const std::string& key, std::string& value) const {
  Node* cur = header_;
  for (int i = current_level_ - 1; i >= 0; --i) {
    while (cur->forward[i] != nullptr && cur->forward[i]->key < key) {
      cur = cur->forward[i];
    }
  }
  cur = cur->forward[0];
  if (cur != nullptr && cur->key == key) {
    value = cur->value;
    return true;
  }
  return false;
}

bool SkipList::Contains(const std::string& key) const {
  std::string ignored;
  return Get(key, ignored);
}

bool SkipList::Put(const std::string& key, const std::string& value) {
  std::vector<Node*> update(max_level_ + 1, nullptr);
  Node* cur = header_;

  for (int i = current_level_ - 1; i >= 0; --i) {
    while (cur->forward[i] != nullptr && cur->forward[i]->key < key) {
      cur = cur->forward[i];
    }
    update[i] = cur;
  }

  Node* target = cur->forward[0];
  if (target != nullptr && target->key == key) {
    target->value = value;  // 覆盖
    return false;
  }

  int level = RandomLevel();
  if (level > current_level_) {
    for (int i = current_level_; i < level; ++i) {
      update[i] = header_;
    }
    current_level_ = level;
  }

  Node* node = new Node(key, value, level - 1);
  for (int i = 0; i < level; ++i) {
    node->forward[i] = update[i]->forward[i];
    update[i]->forward[i] = node;
  }
  ++size_;
  return true;
}

bool SkipList::Delete(const std::string& key) {
  std::vector<Node*> update(max_level_ + 1, nullptr);
  Node* cur = header_;

  for (int i = current_level_ - 1; i >= 0; --i) {
    while (cur->forward[i] != nullptr && cur->forward[i]->key < key) {
      cur = cur->forward[i];
    }
    update[i] = cur;
  }

  Node* target = cur->forward[0];
  if (target == nullptr || target->key != key) {
    return false;
  }

  for (int i = 0; i < current_level_; ++i) {
    if (update[i]->forward[i] != target) break;
    update[i]->forward[i] = target->forward[i];
  }

  delete target;
  --size_;

  while (current_level_ > 1 && header_->forward[current_level_ - 1] == nullptr) {
    --current_level_;
  }
  return true;
}

std::vector<std::pair<std::string, std::string>> SkipList::Range(
    const std::string& start, const std::string& end) const {
  std::vector<std::pair<std::string, std::string>> result;
  const bool has_end = !end.empty();
  Node* cur = header_;
  for (int i = current_level_ - 1; i >= 0; --i) {
    while (cur->forward[i] != nullptr && cur->forward[i]->key < start) {
      cur = cur->forward[i];
    }
  }
  cur = cur->forward[0];
  while (cur != nullptr && (!has_end || cur->key < end)) {
    if (cur->key >= start) {
      result.emplace_back(cur->key, cur->value);
    }
    cur = cur->forward[0];
  }
  return result;
}

}  // namespace kv
