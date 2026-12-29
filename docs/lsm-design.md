# Mini LSM-Tree 设计与实现说明

> 本文档对应 `kv-store` 的 LSM 存储层（`include/lsm`、`src/lsm`）。目标是把原有「跳表 + WAL 单机引擎」升级成一条完整的 LSM 写读链路，并且每一步都能讲清「为什么这么做」。

## 1. 为什么要换成 LSM

原来的单机引擎（`KvStore`）结构是：跳表常驻内存当索引，WAL 保证持久化。问题是——**数据量受内存上限约束，进程一退内存索引就没了，只能靠 WAL 全量回放**。数据越多，启动越慢，内存越撑不住。

LSM 的核心思路是把「随机写」换成「顺序写」：

- 所有写先落到内存（MemTable，内部就是有序跳表），内存够快
- 内存满了就整块顺序写成不可变文件（SSTable），一次顺序 IO 代替多次随机 IO
- 读的时候从新到旧逐层找，用布隆过滤器把「肯定不存在」的文件直接跳过
- 文件越积越多就用归并压缩（Compaction）合并，顺手丢掉删除墓碑

代价是读放大（要查多层）、写放大（compaction 重写数据）、空间放大（旧版本数据要等 compaction 才消失）。这三者就是 LSM 永恒的三角权衡。

## 2. 整体架构

```
            Put / Delete
                 │
                 ▼
   ┌───────────────────────────┐
   │  1. Append WAL（顺序落盘）  │  wal/NNNNNN.log
   └───────────────────────────┘
                 │
                 ▼
   ┌───────────────────────────┐
   │  2. 写 MemTable（跳表）     │  达到阈值（条目数/字节数）
   └───────────────────────────┘
                 │ flush
                 ▼
   ┌───────────────────────────┐
   │  3. L0 SSTable（可有重叠）  │  sst/NNNNNN.sst
   └───────────────────────────┘
                 │ L0 文件数 ≥ 阈值
                 ▼
   ┌───────────────────────────┐
   │  4. Compaction → L1（有序） │  全量归并，key 范围不重叠
   └───────────────────────────┘

读：MemTable → L0（新→旧）→ L1，逐层 Bloom 先排除
元数据：MANIFEST（next_file_number + 存活 SSTable 列表），tmp + rename 原子替换
```

为什么 L0 允许重叠、L1 必须不重叠：L0 是每次 flush 直接产出的，写入时间不同必然可能撞 key，所以只能按「文件号越大越新」的顺序逐个查；到了 L1 是归并产物，天然有序且范围不重叠，可以用文件范围（smallest/largest key）直接跳过无关文件。

## 3. 各模块职责

### 3.1 BloomFilter（`bloom_filter.cpp`）

- 双哈希：`h1 = FNV-1a(key)`，`h2 = FNV-1a(key, 另一 seed) | 1`，第 i 个位置 = `(h1 + i·h2) mod bit_count`。用一次哈希算出 k 个位置，省掉 k 次哈希开销。
- 位宽与哈希个数按公式选：`bits = -n·ln(p)/(ln2)²`，`k = ln2·bits/n`，位宽向上对齐到字节倍数。
- 误判只会「假阳性」（说不存在一定不存在，说存在可能不存在），所以只能用来省 IO，不能用来做正确性判定。

### 3.2 SSTable（`sstable.cpp`）

不可变有序文件，四段结构：

```
[data block]  flag(1B) keyLen(4B) key valLen(4B) value  × N
[index block] count(4B) { keyLen(4B) key offset(8B) } × N
[bloom block] bitCount(8B) hashCount(4B) bits
[footer]      indexOffset(8B) indexSize(8B) bloomOffset(8B) bloomSize(8B) entryCount(8B) magic(8B)
```

- `flag` 就是墓碑位：0=有效值，1=已删除。
- 索引块记录每个 key 在文件内的偏移，所以读一条记录不需要扫全文件。
- 读取顺序：**先问 Bloom（挡住大部分不存在）→ 再比 key 是否在 [smallest, largest] → 再索引二分找「最后一个 ≤ target 的条目」→ 读出该条比对 key**。注意最后一定要比对 key，因为索引给的是「不大于目标」的候选，不是精确命中。
- 写的时候强制 key 严格升序，违反直接 `ok_ = false`，把「有序」这个不变量钉在构建器里，而不是靠调用方自觉。

### 3.3 MemTable（`memtable.cpp`）

底层直接复用既有的 `SkipList`，没有另写一套结构。关键手法：**把删除墓碑编码进 value 的第 1 个字节**，这样一个跳表同时表示「写入」和「删除」，不需要额外的删除集合。

- `Put` 覆盖已有 key 时跳表返回 false（表示覆盖），条目数不增加，`entry_count_` 只在新增时 +1。
- `Snapshot()` 按 key 升序导出全部条目，给 flush 用（`Range("", "")` 表示无上下界）。

### 3.4 LsmEngine（`lsm_engine.cpp`）

持有 `MemTable` + 当前 WAL + `level0_` + `level1_` + `next_file_number_`，用一把互斥锁保护全部状态。

## 4. 写路径

```
Put(k, v)
 ├─ EnsureWal()              确保有一个打开的 WAL
 ├─ wal->AppendPut(k, v)     顺序追加（失败就整体失败，不写内存）
 ├─ memtable_.Put(k, v)      写内存
 ├─ MaybeFlush()             条目数或字节数到阈值 → DoFlush()
 └─ MaybeCompact()           L0 文件数到阈值 → DoCompaction()
```

先 WAL 后内存，保证「只要返回成功，一定已经写在 WAL 里」；WAL 写失败则内存不动，避免出现内存有、磁盘没有的假成功。

### 4.1 DoFlush

1. 取 MemTable 快照（已按 key 升序）
2. 分配文件号，逐条 `Add` 进 `SstableBuilder`，`Finish()` 落盘
3. 重新 `Open` 该 SSTable 拿到 reader，挂进 `level0_`
4. **写 MANIFEST**（原子 rename）
5. 以上都成功，才删除这一批 WAL 文件、`memtable_.Clear()`、开新 WAL

第 4、5 步的顺序是崩溃安全的关键：SSTable 先落盘但 MANIFEST 没更新就崩 → 这个文件成了孤儿，启动时会被清掉，数据仍在 WAL 里，重放即恢复，不丢不脏。

### 4.2 DoCompaction

1. 把 L0（按文件号升序，越靠后越新）和 L1 全部喂进归并：同 key 保留 priority 最大的版本，`priority = L0 ? (1<<20)+number : number`
2. 输出时**直接丢弃墓碑**——因为 L1 是底层，参与归并的已经包含全部历史数据，没有更旧的版本需要被墓碑遮挡
3. 输出按 `sstable_target_bytes` 切分成多个 L1 文件，key 范围天然不重叠
4. 清空 `level0_`，`level1_ = 新文件`
5. 写 MANIFEST → 删旧文件

## 5. 读路径

```
Get(k)
 ├─ MemTable 命中？→ 命中墓碑返回 false，否则返回值
 ├─ L0 倒序（新→旧）：每个文件 Bloom → 范围 → 索引二分
 │    ├─ 命中有效值 → 返回
 │    └─ 命中墓碑 → 立即返回 false（更新的版本已判死）
 └─ L1：跳过范围不含 k 的文件，其余同上
```

**读到墓碑必须立刻返回「不存在」，不能继续往下找**——这是 LSM 正确性的核心：新版本说删了，旧版本有值也不能返回。这一条在 `lsm_engine_test.cpp` 的 `TombstoneSurvivesReopen` 与 `CompactionMergesFilesAndDropsTombstone` 里都有覆盖。

`Range(start, end, limit)` 走的是全量归并：把 MemTable 与所有命中范围的文件条目按 `key → (priority, deleted, value)` 收进有序 map，同 key 取 priority 大的，最后按 key 升序输出并跳过墓碑。正确但内存占用随结果集增长，属于已知取舍。

## 6. 崩溃恢复

`Open()` 的顺序：

1. 建目录 `data/`、`data/wal`、`data/sst`
2. 读 MANIFEST，恢复 `next_file_number` 与 L0/L1 文件列表
3. 逐个 `Open` SSTable，读不了的跳过并告警（避免一个坏文件让整个库打不开）
4. 扫描 sst 目录，**删除 MANIFEST 没引用的孤儿文件**
5. 扫描 wal 目录，按文件号升序逐个 `Replay` 进 MemTable（新写覆盖旧写）
6. `next_file_number = max(manifest, 现存最大文件号 + 1)`，防重号
7. 开一个新 WAL；旧 WAL 保留到下次 flush 成功再删

为什么「重放 WAL 再整体当作最新 MemTable」是安全的：重放是幂等的，同一个 key 重放出来的值和它已经落到 SSTable 里的值完全一致，不会造成数据错乱；而真正被后续写覆盖或删除的情况，对应的更新 WAL 文件号更大、重放顺序更靠后，最终仍然是新值生效。

## 7. 关键取舍（面试常被追问）

| 取舍 | 选择 | 理由 | 代价 |
| --- | --- | --- | --- |
| flush/compaction 时机 | 写路径同步执行 | 实现简单、状态一致、测试可确定性复现 | 单次写延迟有尖刺；生产要挪到后台线程 + 限速 |
| 层数 | 只做 L0/L1 | 能把「重叠与非重叠」「墓碑丢弃」讲透，代码可控 | 没有 L2+ 的按层比例调度，数据量大时 L1 会持续变大 |
| SSTable 读取 | 打开时整文件读入内存 | 免去 mmap/块缓存复杂度，聚焦 LSM 本身 | 内存占用 = 数据量，不能支撑大数据集 |
| WAL 校验 | 无 magic 无 CRC | 复用阶段 1 的既有 WAL，不破坏原有 17 个测试 | 内容被改写无法检测；只能靠读失败丢弃截断尾巴 |
| 并发 | 一把互斥锁 | 单机学习阶段不引入锁粒度问题 | 读读也互斥，吞吐受限 |
| Range 实现 | 全量归并到 map | 正确性最直观 | 结果集大时内存与时间都上升 |

## 8. 实测数据（`./build/lsm-demo`）

配置：每 500 条 flush 一次，L0 满 3 个触发 compaction，单文件目标 64KB，写入 5000 条。

| 指标 | 实测 |
| --- | --- |
| flush / compaction 次数 | 10 / 3 |
| 收敛后层级 | L0=1，L1=8 |
| 删除 500 条再归并 | L0=0，L1=8（墓碑全部丢弃） |
| 重开全量校验 | 存活错误 0，墓碑复活 0 |
| 重开后读 5000 次 | MemTable 命中 0、SSTable 命中 4500、Bloom 挡掉 490 |
| 范围查询 `[user:000100, user:000110)` | 9 条（正确排除已删的 `user:000100`） |

那两个数字值得注意：**重开后 MemTable 命中 0** 说明恢复没有把数据错误地留在内存里假装命中；**Bloom 挡掉 490/500** 说明对已删除 key 的查找有 98% 在碰盘前就被拒绝了，这就是 Bloom 存在的全部意义。

## 9. 面试可以怎么讲

1. **为什么 LSM 写比 B+ 树快**：B+ 树要原地改页，随机 IO + 页分裂；LSM 只追加，顺序写，代价推给后台 compaction。
2. **为什么删除要写墓碑而不是直接删**：SSTable 不可变，旧值还在更下层文件里；不写墓碑，删掉的 key 会被旧文件「复活」。
3. **Bloom 为什么只能加速不能判存在**：假阳性不可避免，所以 Bloom 说「有」之后必须真的读一次比对；但说「没有」一定对，可以直接跳过文件。
4. **为什么 compaction 能丢墓碑**：只有当参与归并的文件集合覆盖了该 key 的全部历史（这里是 L0 全体 + L1 全体，L1 即底层），墓碑才不会遮挡任何旧数据。
5. **崩溃在 flush 中间会怎样**：SSTable 半成品没有 MANIFEST 引用 → 启动时当孤儿删掉；数据还在 WAL → 重放恢复。所以「先 SST，再 MANIFEST，最后删 WAL」这个顺序不能乱。
6. **写放大怎么算**：一条记录每被 compaction 重写一次就多写一遍；层数越多、compaction 越频繁，写放大越大，这是拿写换读。
7. **读放大怎么缓解**：Bloom（减少无谓碰盘）+ 索引二分（文件内不扫全表）+ L1 范围跳过（文件间不乱找）。
8. **和 LevelDB 的差距**：无多级分层与大小比例调度、无 block 级索引与块缓存、无 CRC、无 manifest 版本化与快照、无后台压缩线程与限速——这些都是我有意识留下的边界，不是不知道。

## 10. 下一步

- 把 flush/compaction 挪到后台线程，写路径只负责「入队 + 通知」
- 增加 L2 层，按层容量比例（如 10 倍）触发归并，控制 L1 膨胀
- WAL 记录加 magic + CRC32，识别半条日志而不是靠读失败
- SSTable 改成块级索引（默认 4KB 一块）+ 块缓存，替代整文件读入
- 接阶段 2 的网络层，把 LSM 引擎挂到 TCP 服务后面