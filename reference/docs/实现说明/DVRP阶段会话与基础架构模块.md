# DVRP 阶段会话与基础架构模块

> 状态：已完成（R0—R3；原版R204限时未完成风险保留）
>
> 最后更新：2026-12-01

> 本文保留R0—R3的历史范围与成绩。后续A10增加默认关闭的单父模型缓存、兼容基继承和列清理；开启时的生命周期及当前验证见[A10导读](DVRP模型基继承与列池清理模块与方法导读.md)。其他加速组件以[组件计划](../计划/RouteOpt组件补全计划.md)为准，不应把本页历史“未接入”理解为当前全部能力。

## 1. 本轮改变了什么

在不改变 v4、elementary 路线域、两阶段 RMP 和两种分支含义的前提下，把重复创建的阶段数据和定价工作区提升到阶段会话中。原 `packages/`、Java 和原始实例没有改动。未接入双向、ng、cuts、启发式或 LP 基恢复。

```text
动态层 → StageProblem → StageSolveSession
                         ├─ 只读 StageData、路线库、串行 solver 环境
                         ├─ BP 树中的轻量 NodeState
                         └─ NodeSolver → 独占 RMP ↔ 可复用 Pricing
                              ↓
                         整数独立复核 → StageSolution → 动态执行
```

详解见[流程与方法导读](DVRP基础架构流程与方法导读.md)。本轮Release/Debug均182/182，无solver算法/ASAN均71/71，默认26/26；3200次随机BP及冻结版400次对照通过。完整证据及120次性能结果见[重构验证结果](../结果/DVRP基础架构重构验证结果.md)，不把历史测试通过数当作本轮结果。原简版需求已合并到本说明。

## 2. 新文件与所有权

路径相对 `packages_dvrp/application/dvrp/src/`；新增生产 **3 个头文件、2 个 cpp**。

| 文件 | 职责 |
| --- | --- |
| `stage/include/stage_data.hpp` | 阶段契约、StageData；不包含执行中车辆或 solver |
| `stage/include/optimization_data.hpp` | RMP、CG、pricing 的行、列、dual 等值类型 |
| `stage/src/stage_data.cpp` | 校验输入、持有快照、ID 映射、距离与源点资源准备 |
| `node/include/node_state.hpp` | RouteId、NodeState、StageSolveSession 接口 |
| `node/src/node_state.cpp` | 路线登记、种子过滤、共享环境与活动模型创建 |

既有 RMP/CG/pricing/BP 和应用 CMake 相应接线。阶段契约从 `dynamic_data.hpp` 移出，名称和字段含义不变，旧动态头继续包含它。定价不再包含 RMP 控制器头文件。动态执行状态仍在动态模块。

一个会话持有一份真正只读的 StageData，BP 每阶段只创建一次。客户局部编号是 `1..n`，源是 0，返回是 `n+1`；起点 key 独立于客户 ID。独立 RMP 的旧入口仅做数据校验、按需计算弧，不被定价位集合上限限制。

## 3. 节点和路线继承

- 树只保存分支、父子关系、界和继承路线 ID，不保存排队节点的模型。
- 默认每个活动节点新建独占模型，加入经本节点限制过滤的父路线和可行初始路线，再做自己的 Phase-I/II。开启A10时可从兼容缓存复制独占子模型，缓存未命中则冷建；排队节点仅持token和共享只读基，不持LP模型。
- 父节点 dual、人工量、LP 列号、闭合证明不继承。阶段 RouteId 与模型内 `RmpColumn.id`、`lpColumn` 是三种身份。
- 路线库按 `(startKey, 有序客户序列)` 去重；默认最多 100000 条，不回收 ID。需要更多时返回 ResourceLimit，不能静默删路线后宣称收敛。
- 模型通过共享所有权保持环境存活；先释放最后一个模型，再释放环境。只支持串行，不表示该环境可用于并发求解。

## 4. 定价复用和批量供列

桶拓扑只依赖当前阶段客户、弧、时间窗、服务时间、返场期限和分桶配置；源点资源、RF/弧限制在实际扩展时检查。因此当前保守图可跨起点、节点、dual、Phase 共享。

缓存只保留一种桶数配置，改变后重建；命中仍核查当次图节点/邻接预算。建图失败不会安装半成品。普通标签不构图，缓存选项对它无作用。

标签存储使用稳定整数索引，扩容不使前驱失效；每起点清空逻辑标签、队列、游标和成本界，保留可复用容量。历史标签和成本界不是缓存内容。

每起点可以供多条已经发现的负列：包含最小 rc 见证，其他路线去重后按 rc、客户序列排序。不是全局前 K 条，也不会在找到 K 条时停止精确搜索。候选批次与最小 rc 证明分开返回，中断仍清空二者。

## 5. 保持的接口与新增选项

旧 `DVRP_RootCgController::solve`、`DVRP_BpController::solve` 和 CLI 调用方式不变。根入口创建临时会话并委托同一个节点循环；BP 在树内复用会话。

| C++ 选项 | 默认 | 含义 |
| --- | --- | --- |
| `BpOptions.inheritParentRoutes` | true | 关闭可对照冷启动 |
| `BpOptions.maxCatalogRoutes` | 100000 | 阶段不同路线数上限 |
| `PricingOptions.cacheBucketGraph` | true | 关闭则强制重建 |
| `PricingOptions.maxNegativeRoutesPerStart` | 1；BP 初始化为 16 | 候选批次上限，不是搜索停止条件 |

不新增 CLI 参数；原求解输出追加 `graph_builds`、`cache_hits`、`inherited_columns`、`catalog_routes`、`cg_iterations`、`added_columns`、`lp_seconds`、`preparation_seconds`。原有字段和退出码保留。

## 6. 长期边界

不跨动态阶段复用会话、路线库、分支、图或证明。缓存将来若引入依赖 dual/分支/源点的消弧，需要重新设计失效条件，不能沿用本轮规则。

资源计数和无 solver ASAN 不等于检查了 CPLEX 内部全部内存行为；配置的标签、图和路线数上限不等于进程字节上限。阶段超时即使有可行解仍停止动态执行。此次重构不承诺消除 elementary 标签数量爆炸。
