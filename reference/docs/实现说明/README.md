# DVRP 已实现模块索引

> 状态：已确认 · 最后更新：2026-12-16

[返回文档首页](../README.md) · [当前计划](../计划/README.md) · [实验结果](../结果/README.md) · [RouteOpt 组件差距](../计划/RouteOpt组件补全计划.md)

## 跑一次动态实例

1. 从[构造方法与复现](DVRP动态实例构造与复现.md)了解输入。按[当前清单](../../../packages_dvrp/application/dvrp/instance/chen_xu_2006_event_v1/manifest.csv)选一条轨迹，例如 `rc103_r01.txt`；`legacy_java/` 中的旧 TXT 只供回归。
2. 用 [`dvrp`](DVRP数据读取模块.md) 检查客户数和披露时刻。这是输入检查，不是求解。
3. 用 [`dvrp_solve`](DVRP动态BP闭环与命令行模块.md) 求解。先看[动态事件与承诺任务](DVRP动态调度流程与方法导读.md)，再看[逐阶段求解与停止条件](DVRP动态BP闭环流程与方法导读.md)。本批输入已读通，尚未验收整日求解效果。

## 模块状态

从[性能主链架构](DVRP性能主链架构与方法导读.md)、[统一配置](DVRP统一求解配置与观测模块.md)和[定价主链实现](DVRP定价主链对齐实现与导读.md)了解当前行为。模块说明中的默认值和实验结论按各自版本理解，具体运行看配置回显。历史结构变化见[内核整理](DVRP现有内核整理流程与方法导读.md)。


### 输入、事件与完整仿真

| 模块 | 状态 | 代码位置 | 文档 |
| --- | --- | --- | --- |
| 动态实例构造 | 从 56 个静态母本生成事件驱动轨迹，独立核验 | 应用 `tools/generate_chen_xu_instances.py` | [规则、生成与验证](DVRP动态实例构造与复现.md) |
| DVRP 数据读取 | 已实现并通过测试 | `packages_dvrp/application/dvrp` | [DVRP数据读取模块.md](DVRP数据读取模块.md) |
| DVRP 动态状态与事件推进 | 已实现并通过手工路线测试 | `packages_dvrp/application/dvrp/src/dynamic` | [模块说明](DVRP动态状态与事件推进模块.md)、[流程与方法导读](DVRP动态调度流程与方法导读.md) |
| 动态BP闭环与命令行 | 已实现逐事件BP、失败停止、实际距离核对和独立dvrp_solve入口 | 应用`src/simulation`及`src/solve_main.cpp` | [模块说明](DVRP动态BP闭环与命令行模块.md)、[流程与方法导读](DVRP动态BP闭环流程与方法导读.md) |
| 小实例完整集合划分对照 | 已实现完整枚举、CPLEX LP/MIP及测试动态闭环 | `packages_dvrp/application/dvrp/test/stage_reference` | [模块说明](DVRP小实例集合划分对照求解器.md)、[流程与方法导读](DVRP阶段对照求解流程与方法导读.md) |

### 阶段求解与搜索树

| 模块 | 状态 | 代码位置 | 文档 |
| --- | --- | --- | --- |
| 阶段会话与基础架构 | R0—R3完成并通过DVRP验证，原版R204限时风险保留 | 应用`src/stage`、`node`及既有CG/pricing/BP | [模块说明](DVRP阶段会话与基础架构模块.md)、[方法导读](DVRP基础架构流程与方法导读.md) |
| 统一求解配置与观测 | 配置/CLI专项通过；baseline/aligned和白名单覆盖、实际配置/根割/耗时回显；整体调优仍在实施 | 应用`src/configuration`、solve_main、simulation | [模块与方法导读](DVRP统一求解配置与观测模块.md)、[主链架构核查](DVRP性能主链架构与方法导读.md) |
| CPLEX / Gurobi 后端接口 P0 | 独立构建与专项验证通过；数学模型不变，不代表性能已对齐 | `common/solver_interface`、RMP、列池、CMake及测试 | [接口与验证说明](DVRP双求解器接口与验证说明.md) |
| 多起点 RMP | 已实现根LP、两阶段人工变量、加列和dual | `packages_dvrp/application/dvrp/src/node` | [模块说明](DVRP多起点RMP模块.md)、[流程与方法导读](DVRP多起点RMP流程与方法导读.md) |
| 多起点定价 | 已实现普通无桶/RouteOpt前向桶图，已完成RMP测试接线 | `packages_dvrp/application/dvrp/src/pricing` | [模块说明](DVRP多起点定价模块.md)、[流程与方法导读](DVRP多起点定价流程与方法导读.md) |
| 定价MIP独立对照 | 已实现独立单路径MIP、逐起点最小rc及测试CG审核；不属于生产求解器 | `packages_dvrp/application/dvrp/test/pricing/mip_reference` | [说明与方法导读](DVRP定价MIP独立对照测试.md) |
| 根节点列生成 | 已实现两阶段RMP/pricing正式循环、数值界及总预算 | `packages_dvrp/application/dvrp/src/column_generation` | [模块说明](DVRP根节点列生成模块.md)、[流程与方法导读](DVRP根节点列生成流程与方法导读.md) |
| 双策略分支与受限列生成 | 已实现RF/起点专属有向弧候选、限制及受限节点LP，两版pricing均支持 | `packages_dvrp/application/dvrp/src/branching`及既有RMP/pricing/CG | [模块说明](DVRP双策略分支与受限列生成模块.md)、[流程与方法导读](DVRP双策略分支流程与方法导读.md) |
| 共同BP搜索树与整数恢复 | 已实现单阶段BP、四种组合、整数校验、全局界和停止状态 | `packages_dvrp/branching/bbt`及应用`src/branch_and_price` | [模块说明](DVRP共同BP搜索树与整数恢复模块.md)、[流程与方法导读](DVRP共同BP搜索树与整数恢复流程与方法导读.md) |
| 四种弧分支 | 四策略及双后端验证完成，保留超时和退化案例 | 应用`src/branching`及既有pricing/BP | [模块说明](DVRP四种弧分支模块.md)、[方法导读](DVRP四种弧分支流程与方法导读.md)、[验证与速度结果](../结果/DVRP四种弧分支验证与速度结果.md) |
| 强分支、历史评分与BKF A09 | 已实现验证；私有试探用于选边，独立核验的整数见证也可改善上界，不发布试探下界，默认关闭；多起点有收益、部分例退化 | 应用`src/branching`、`branch_and_price`及CG/node/日志 | [功能与详细方法导读](DVRP强分支历史评分与BKF模块与方法导读.md) |

### 列生成、定价与收尾

| 模块 | 状态 | 代码位置 | 文档 |
| --- | --- | --- | --- |
| 列生成数据处理 | 当前模型缓存与增量登记/快照，保留全量数值检查 | 既有`node`、`column_generation`、`stage` | [模块说明](DVRP列生成数据处理优化模块.md)、[方法导读](DVRP列生成数据处理流程与方法导读.md)、[验证报告](../结果/DVRP列生成数据处理验证与速度结果.md) |
| 分层启发式定价 / A03 | aligned rev4自然循环/分界拼接/新供列已参加分批静态筛查；完整回归和单机制收益未验证 | 应用`src/pricing`、`column_generation`及BP统计 | [方法导读](DVRP分层启发式定价流程与方法导读.md)、[旧模块](DVRP分层启发式定价模块.md)、[本轮主链导读](DVRP定价主链对齐实现与导读.md)、[历史验证](../结果/DVRP分层启发式定价验证与速度结果.md) |
| 双向精确定价 | 两后端、四弧、ng/cuts、兼容起点后向共享及异常恢复已验证 | 应用`src/pricing`及CG/BP/simulation接线 | [模块说明](DVRP双向精确定价模块.md)、[方法导读](DVRP双向精确定价流程与方法导读.md)、[验证报告](../结果/DVRP双向精确定价验证与速度结果.md) |
| 动态ng-route | 四种弧策略×两后端可选ng，默认关闭；RF不接入 | 应用`src/ng`及既有RMP/pricing/CG/BP | [缩减与回滚](DVRP动态ng记忆缩减与回滚.md)、[模块说明](DVRP动态ng-route模块.md)、[方法导读](DVRP动态ng-route流程与方法导读.md)、[验证与速度结果](../结果/DVRP动态ng-route验证与速度结果.md) |
| 安全消弧与jump arcs A06 | 保守版已实现验证，默认关闭；原版同级性能未达，存在建界退化和预算跳过 | 应用`src/pricing`及CG、BP、日志接线 | [模块与方法导读](DVRP安全消弧与jump-arcs模块与方法导读.md) |
| 启发式对偶平滑 A04 | 已完成；默认关闭，启发式搜索价格与真实LP证明隔离；含收益及退化对照 | 应用CG、pricing契约、BP及日志 | [功能与详细方法导读](DVRP对偶平滑模块与方法导读.md) |
| 列生成中途整数见证 A01 | 已实现并通过本轮回归；上界保存与精确定价证明分离 | 应用`src/stage`、`column_generation`、`branch_and_price`及日志接线 | [功能与方法导读](DVRP列生成中途整数见证.md) |
| 限时列池整数上界 A05 | 已完成；默认关闭，多起点/分支合法列的独立MIP只供UB；代表对照无搜索量收益 | 应用`src/heuristics`及CG、node、BP、日志接线 | [功能与详细方法导读](DVRP限时列池整数上界启发式.md) |
| 模型/基继承与列池清理 A10 | 已实现验证；默认关、单父模型缓存、兼容基及可再生成清列；代表集复用率低、有退化 | 应用`src/node`、CG/BP/stage/日志 | [功能与详细方法导读](DVRP模型基继承与列池清理模块与方法导读.md) |
| 改善域枚举与最终 MIP / A07 | 逐起点辅助表、完整代表、整数模型强化与回退；不含持久枚举树 | 应用 `src/enumeration`、`pricing`、`heuristics` 及 BP | [方法与验证](DVRP改善域路线枚举与最终MIP.md) |

### 割平面

| 模块 | 状态 | 代码位置 | 文档 |
| --- | --- | --- | --- |
| 手工RCC / 割接口C0 | 混合行、dual、两版定价、下界；自动找割见C1，生产调度见C3 | `common/cuts`、`rounded_cap_cuts`、应用`src/cuts`及既有RMP/CG/pricing | [模块说明](DVRP手工RCC与割接口模块.md)、[方法导读](DVRP手工RCC流程与方法导读.md) |
| 自动RCC分离C1 | 自动候选、复核/快照提交、取消及CG对照；已由C3接入生产BP调度 | `external/cvrpsep`、`rounded_cap_cuts`、应用`src/cuts`和`node` | [模块说明](DVRP自动RCC分离模块.md)、[方法导读](DVRP自动RCC分离流程与方法导读.md) |
| 节点记忆Rank-1 | 基集上限5的10个模板、记忆选择及预算/候选协调已验证；保留RC101性能限制 | `rank1_cuts`、应用`src/cuts`、`node`、`pricing` | [SRC 总览](DVRP当前SRC实现说明.md)、[模块说明](DVRP节点记忆lm-SRC模块.md)、[方法导读](DVRP节点记忆lm-SRC流程与方法导读.md)、[最新验证](../结果/DVRP高阶割预算协调验证与速度结果.md) |
| 弧记忆Rank-1与记忆缩减 A08 | 已实现验证；可选无向连接记忆，原子缩减后重新Phase-I/II及EXACT；Node默认、缩减关闭 | `common/cuts`、`rank1_cuts`及应用cuts/pricing/CG/BP/日志 | [功能与详细方法导读](DVRP弧记忆Rank1与记忆缩减模块与方法导读.md) |
| 活动割管理 A02 | 已完成；满额时有限退出，重建后重新定价；含正确性与代表例开关对照 | 应用cut/controller、CG、node、BP及日志 | [功能与方法导读](DVRP活动割管理.md) |
| 生产割调度 C3 | 自动分离/重求、根/全树、继承及动态统计 | 既有CG、node、BP、simulation | [模块说明](DVRP生产割调度模块.md)、[方法导读](DVRP生产割调度流程与方法导读.md)、[验证报告](../结果/DVRP生产割调度验证与速度结果.md) |

## 实验工具与结果入口

- 静态实验：[固定 RouteOpt 基线](RouteOpt固定性能基线测试工具.md) · [静态配对](DVRP静态瓶颈配对测试工具.md) · [夜间筛查](DVRP夜间静态瓶颈批测工具.md) · [C203 / R211 隔离诊断](C203隔离日志对比工具.md)。
- 原版复现：[双向标签扩容](RouteOpt双向标签扩容修复与速度复现.md) · [CPLEX 最终 MIP 状态](RouteOpt原版CPLEX最终MIP状态处理.md)。
- 混合割：[固定列池批测](DVRP混合SRC较大阶段批测说明.md)与[初步结果](../结果/DVRP客户与外部车辆混合SRC初步实验.md)；不代表生产求解已启用。
- 看成绩请查[结果索引](../结果/README.md)。[rev10 静态验收](../结果/性能模式静态56例与RouteOpt同机对照.md#106-rev10-验收结论)与[早期分批筛查](../结果/DVRP性能测试汇总.md)的版本和条件不同。

## 怎样阅读

- 想知道“已经实现什么、怎样运行和验证”：先读模块说明。
- 想知道“业务逻辑如何对应到方法、数据怎样变化”：读详细导读；动态模块已单独拆出，避免扩充简短入口。
- 导读面向未参与 C++ 编写的用户，按实际调用顺序解释，并提供具体例子和源码入口；简单功能可在模块说明内承载，不强制拆文件。

## 维护规则

- 以实际代码和可重复测试为准，不以需求或计划作为完成依据；
- 每个功能完成后都要持久化详细导读；模块行为发生变化时，同一批修改必须同步更新受影响的模块说明和导读；
- 每份说明应包含入口、文件职责、数据流、实际行为、验证方式和已知限制；
- 未实现内容只能写入“已知限制”或需求文档，不能描述成现有能力。
