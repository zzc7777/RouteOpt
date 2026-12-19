# DVRP 分层启发式定价流程与方法导读

> 状态：已完成（A03修订版正确性及代表性能验证完成）
>
> 最后更新：2026-12-19

[配置与实际开关](DVRP统一求解配置与观测模块.md) · [历史验证和局限](../结果/DVRP分层启发式定价验证与速度结果.md)。下文先讲通用调度，不能把它的软限当作所有配置的共同上限。

rev8 按[对齐策略](DVRP定价主链对齐实现与导读.md#rev8-从列生成到下一次分支)在分界弧拼接时延续已登记的供列门槛。通用策略的软限和升级规则见下文。

## 1. 总流程：先供列，再严格证明

```text
BP取节点 → NodeSolver建RMP → 求LP/当前dual
  → LIGHT：搜索并交回合法负路线（首批早停默认关闭）
  → 校验、加列、重求LP；还能供新列就继续LIGHT
  → 无新列/累计有效软限调用达到上限 → HEAVY，同样处理
  → EXACT：完整精确定价和数值证明
  → 整数复核、分支/剪枝 → StageSolution → 动态执行
```

启发式产生“一条条可加入主问题的路线”，不是整套派车方案。ng开启时可包含当前松弛域允许的重复访问列，最终派车仍需独立elementary整数复核，不能直接执行候选。

## 2. `solveNode`：谁选择当前层

[BP控制器](../../../packages_dvrp/application/dvrp/src/branch_and_price/src/bp_controller.cpp)将选项传给 `DVRP_NodeSolver::solve`，进入[root_cg_controller.cpp](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp)的共用 `solveNode`。当前层、全部有效供列数及其中的有效软限调用数属于这个节点调用，不是全局变量。

开启分层就从LIGHT开始，每轮先 `rmp.solveLp` 再用该LP的dual调用 `pricing.price`。不是三个完整求解器，也不是三个并行线程。每次加列后重求LP，不能一直用旧dual。

旧版HeuristicLimit也会保留合法候选并先加列，但随后无条件升层。A03改为：先看本次有没有真实新列，再决定是否值得继续同层。**不是修复丢列，而是调整调度。**

## 3. `price/Work`：各起点资源独立

[`price`](../../../packages_dvrp/application/dvrp/src/pricing/src/pricing_controller.cpp)先核对阶段、版本、Phase、分支、ng/割快照与dual，再为原始起点和各外部起点依次建立Work。

Work可理解为“这辆车本轮搜索的工作台”：自己的位置、出发时间、剩余容量和起点dual，以及本轮标签和计数。每次清空标签逻辑，不可变基础桶图可缓存。同坐标不同资源的车辆不能混用。

LIGHT/HEAVY始终前向调用 `runPlain/runBucket`；选择双向定价也只影响EXACT。RF仍只用elementary/前向；四弧策略沿用既有ng/cuts能力。

## 4. `dominates`：只放宽筛选

标签是一条路线前缀，含终点、时间、装载、检验数、访问记忆、割余数及前驱。EXACT要求资源/记忆足以安全替代另一个标签，并处理割余数补偿。LIGHT省略资源优劣和完整记忆/割补偿检查；HEAVY保留资源优劣，仍省略后一部分。两层更易删前缀，也可能漏好路线。

RF相关记忆、无向邻接义务等现有必要兼容状态仍保留。`Work::extend`继续检查资源和分支：elementary检查完整访问记忆；ng检查当前ng记忆及访问次数，1侧分支沿用主问题行和对偶。实际客户访问和割余数正常传播，输出要再复核。

### 空候选为什么不能当证明

车场在0，A/B/C都在10，需求均为1、容量2；往返成本20，客户dual为5、12、13。

| 路线 | 检验数 |
| --- | ---: |
| A→B | 20−5−12=3 |
| A→C | 20−5−13=2 |
| B→C | 20−12−13=−5 |

LIGHT可能保留经A到B的便宜前缀，却删掉直接到B的前缀；前者容量已满，接不上C。因此可能漏掉B→C并返回空候选。已有测试要求随后EXACT仍找到−5，而不是误报无负列。

## 5. `complete/recover`：完整路线才计入一批

[`Work::complete`](../../../packages_dvrp/application/dvrp/src/pricing/src/labeling_common.cpp)先确认能合法返场、分支义务已完成，再记录整条路线成本及检验数。不是发现一个负成本标签就算可用路线。

只有A03和独立 `stopAfterBatch` 同时开启，每起点完成负路线数达到 `maxNegativeRoutesPerStart` 才发内部 `HeuristicBatchReady` 信号，提前结束当前起点搜索。**该早停默认关闭**：搜索可继续到正常结束或既有软限，输出仍受原每起点批量限制。BP通常每起点16条，底层默认1；EXACT完全忽略这一提前停止。

控制器捕获信号，沿 `result/candidates/recover/validateSequence` 回溯客户顺序，重算距离、装载、时间、分支/ng与割检验数，去重后交回。前驱索引稳定；候选携带startKey。外部直接返场可空序列，原始起点不可空。

接着仍处理其它起点；不能第一辆车收够就跳过其它车。起点共用本次硬时限和软时间，切换不重新计时。

显式启用早停后，收足批次一般返回HeuristicFinished，**不表示完整路线域已搜完，不保证全局前K条或精确最小检验数**。精确证据容器starts始终为空。

## 6. `addRoutes` 与升级：具体例子

当前是Cost Phase的LIGHT：

1. price返回16条，`validateHeuristicResult`核对当前快照和合法负列。
2. `rmp.addRoutes`去重后新增12条。`productiveRounds`只加1，计有效调用而非路线数。
3. 若正常HeuristicFinished，就重求LP继续LIGHT；不增加也不清零 `productiveSoftLimitRounds`。因此正常有效供列可以超过32次，仍受总迭代/硬时限约束。
4. 若本次HeuristicLimit，再给有效软限计数加1；累计第32次先加入新列再升级。此前即使穿插正常完成也不清零。任何一轮全为已有列则立即升HEAVY。
5. HEAVY计数从0开始，再按同样规则进入EXACT。

原因记作 `no-new-columns` 或 `productive-soft-limit-round-limit`。关闭A03则恢复旧规则：软额度后升级，记为 `legacy-soft-limit`；正常结束且有新列仍继续本层，同时关闭首批早停。

为什么不把所有有效调用都限制为32次？初版这样做时，C201原本可持续LIGHT供列，却被提前推入大量EXACT调用，实测退化。本版只限制“软限后仍继续”的累计次数，不阻断原本正常结束且有进展的调用；批次早停另设开关，避免把两个作用混为一个。

## 7. 重置与停止边界

进入Cost Phase、ng加强或割增删导致模型重建，`resetLevel`重新从LIGHT开始并清零两个计数；升级也清零，新节点重新计数。**32是当前Phase/路线域内每层“有效软限调用”的上限，不是全部供列、整个节点或全树总配额。**

单纯加列、重求dual不重置计数。EXACT中普通加列不会降回LIGHT。继续、升层和重建都不延长节点/阶段硬预算。

- 软额度：LIGHT每调用0.25秒/每起点5000标签，HEAVY每调用1秒/每起点20000标签。返回HeuristicLimit，保留已复核完整候选，按真实新增和累计有效软限次数决定是否升级。
- 硬预算/错误：返回TimeLimit/ResourceLimit/Error，清空本次候选和证明，不得解释成无负列。

软时间从price进入累计，包含准备和构图。回溯仍检查硬预算。阶段超时即使已有合法整数见证也停止动态执行，不报告最优。

## 8. 为什么不会错误剪枝

`validateHeuristicResult`禁止携带starts精确最小值。`computeBound`仍要求 `Complete + Exact`，全部起点完整定价后才按数值规则判断Phase-I不可行或Cost LP闭合。

A03不删除完整问题的可行路线，也不把启发式删掉的标签状态沿用到EXACT。ng消环、割有效性、最终整数及动态检查保持各自规则；调度变化不代替这些正确性保护。

## 9. 怎么对照、读日志

仅测默认A03升级策略：保持 `useHeuristicPricing=true`、`stopAfterBatch=false`，切换 `earlySupply.enabled`。再保持A03开启，单独切换 `stopAfterBatch`，才是首批早停对照。前者 `useHeuristicPricing=false` 会同时关闭LIGHT/HEAVY，那是整个分层策略对照，不是仅A03。

同时看总时间、每层调用/耗时、`light_columns/heavy_columns`、`heuristic_batch_stops`、`heuristic_escalations`、`heuristic_soft_limit_calls`、`first_exact_seconds`。批次停止按起点搜索累计，升级按CG决策累计；有效软限调用总量包含触发升级的一次，不是实际重试次数。单轮日志分开记录全部有效调用和有效软限调用；首次EXACT时间是从阶段开始到首个调用开始，不是已经完成证明。

提前供列可能减少定价工作，也可能增加 LP 轮次、改变割和分支路径。早期通用策略的独立对照见 [A03 结果](../结果/DVRP分层启发式定价验证与速度结果.md)，不代表 aligned 的单项收益。

## 双向启发式与候选去重

`--bidirectional-heuristics on` 可让 Cost 阶段的 LIGHT/HEAVY 走双向分界拼接；可用组合见[配置说明](DVRP统一求解配置与观测模块.md)。同一条路线可能由不止一种拼接得到。批内按客户序列去重，替换候选时同步更新索引，避免重复路线占满整批。近似同价筛选只用于启发式供列，不是数学支配，更不能用来固定变量或替代 EXACT。

`joinDuplicateCandidates` 计已通过预筛的重复序列，`heuristicRcDuplicateCandidates` 计入批时的近价拒绝。两者都不是全部拼接次数。参见[双向方法](DVRP双向精确定价流程与方法导读.md)与[组合短测](../结果/DVRP性能主链对齐验证与速度结果.md)。
