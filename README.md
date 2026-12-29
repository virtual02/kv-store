# kv-store

轻量级分布式 KV 存储中间件（学习级复刻），C++17 / Linux。目标是从零实现一个可运行、可测试、可讲清原理的 KV 引擎，再逐步叠加网络通信、协议与多副本一致性。

> 定位：求职作品集 / 原理练手项目。不宣称生产级，不虚构 QPS 与线上规模。

## 当前进度

### 阶段 1：单机引擎（已完成 ✅）

| 模块 | 目录 | 说明 |
| --- | --- | --- |
| 日志 | `src/common/logger.cpp` | 分级日志（DEBUG/INFO/WARN/ERROR），带时间戳、线程 id、文件行号 |
| 跳表索引 | `src/index/skiplist.cpp` | 内存有序索引，支持 Put/Get/Delete/Range，字典序升序 |
| LRU 缓存 | `src/cache/lru_cache.cpp` | 固定容量，汰汰最久未用，支持命中刷新与主动移除 |
| WAL 写前日志 | `src/wal/wal.cpp` | 二进制追加日志，崩溃后回放恢复内存 |
| 单机引擎 | `src/store/kv_store.cpp` | 组合索引 + 缓存 + WAL：先写日志再更新内存，启动回放恢复 |

### 阶段 1.5：升级为 Mini LSM-Tree（已完成 ✅）

在保留原有单机引擎的前提下，新增一条 LSM 存储路径，把「内存索引 + 单文件 WAL」升级为「MemTable + 分层 SSTable + 布隆过滤 + 归并压缩」：

| 模块 | 目录 | 说明 |
| --- | --- | --- |
| 布隆过滤器 | `src/lsm/bloom_filter.cpp` | 双哈希（h1 + i·h2）位数组，按预期条目数与目标误判率自动计算位宽与哈希个数，支持序列化进 SSTable |
| SSTable 读写 | `src/lsm/sstable.cpp` | 写：数据块 + 索引块 + Bloom 块 + footer；读：Bloom 先排除 → 索引二分定位 → 单条解析 |
| MemTable | `src/lsm/memtable.cpp` | 底层复用既有跳表，value 内编码 1 字节标记位，同一条跳表同时承载「写入」与「删除墓碑」 |
| LSM 引擎 | `src/lsm/lsm_engine.cpp` | WAL → MemTable → L0 → L1 全链路；MANIFEST 原子更新；启动恢复与孤儿文件清理 |

写路径：追加 WAL → 写 MemTable → 达到阈值 flush 成 L0 SSTable → L0 文件数达到阈值与 L1 全量归并 compaction。
读路径：MemTable → L0（新→旧）→ L1，逐层先用 Bloom Filter 排除，命中墓碑直接判「不存在」。

#### 端到端自检结果（`./build/lsm-demo`）

| 指标 | 实测值 |
| --- | --- |
| 写入 5000 条 | flush 10 次、compaction 3 次，收敛为 L0=1、L1=8 |
| 删除 500 条（每 10 条删 1 条）后归并与重开全量校验 | 存活错误 0、墓碑复活 0 |
| 重开后读 5000 次 | MemTable 命中 0、SSTable 命中 4500、Bloom 挡掉 490（对 500 个已删 key 的查找命中 98% 被挡） |
| 范围查询 `[user:000100, user:000110)` | 返回 9 条（恰好排除已删除的 `user:000100`） |

### 后续阶段

- 阶段 2：网络层 —— epoll Reactor 事件循环，TCP 连接收发
- 阶段 3：协议层 —— 自定义请求/响应编码，RPC 接口暴露 Put/Get/Delete/Range
- 阶段 4：多副本 —— Raft 共识（后置简化，先单机可用）
- 阶段 5：工程化 —— 配置、压测、性能基线与故障演练

## 目录结构

```
kv-store/
├── CMakeLists.txt
├── cli/                # 命令行演示程序（kv-cli / lsm-demo）
├── include/            # 头文件（按模块分目录）
│   ├── cache/ common/ index/ store/ wal/
│   └── lsm/            # 布隆过滤器、SSTable、MemTable、LSM 引擎
├── src/                # 实现
├── tests/              # GoogleTest 单元测试
└── docs/               # 设计文档（lsm-design.md）
```

## 编译与运行

```bash
cmake -S . -B build
cmake --build build -j

# 单机引擎演示
./build/kv-cli

# Mini LSM-Tree 端到端演示与自检
./build/lsm-demo /tmp/lsm-demo-data

# 运行全部单元测试
./build/kv-tests
```

## 测试现状

共 41 个单元测试，分 9 个测试套件：

| 测试文件 | 覆盖点 |
| --- | --- |
| `logger_test` / `skiplist_test` / `lru_cache_test` / `wal_test` / `kv_store_test` | 原有 17 个用例：日志过滤、跳表增删改查与范围查询、LRU 汰汰、WAL 回放、KvStore 重启恢复 |
| `lsm_bloom_test` | 无假阴性、误判率上限、序列化往返、空过滤器不误拒、损坏数据回退 |
| `lsm_memtable_test` | 覆盖不新增条目、墓碑写出、快照有序、Clear 复位 |
| `lsm_sstable_test` | 全 key 回读、缺失 key 被 Bloom/索引拒绝、墓碑保留、乱序写入被拒、迭代器有序 |
| `lsm_engine_test` | flush 落 L0、重开保持数据、墓碑跳重开有效、compaction 合并并丢弃墓碑、小阈值下自动 flush+compaction、仅 WAL 时恢复、Range 跳层归并、孤儿 SSTable 清理 |

## 已知限制（如实标注）

- flush 与 compaction 在写路径上同步执行，未做后台线程与写放大控制
- 单层 L0/L1，无多级（L2+）分层与按层大小比例调度
- SSTable 打开时整文件读入内存，未做 mmap、块缓存与数据压缩
- WAL 记录无 magic 与 CRC：截断记录会因读取失败被丢弃，但内容被改写的记录无法检测
- WAL 每条追加只 flush 到操作系统页缓存，未逐条 fsync，掉电可能丢失最近若干条写入
- 引擎内部用一把互斥锁，未做无锁读写与 MVCC 快照隔离
