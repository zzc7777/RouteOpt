# DVRP 分层启发式定价模块

> 状态：已完成（A03修订版正确性及代表性能验证完成）
>
> 最后更新：2026-11-30

## 1. 当前做了什么

节点列生成共用 `LIGHT → HEAVY → EXACT`：前两层快速提供负检验数路线，最后一层提供完整定价证明。A03默认让“软限但仍有新列”的调用继续本层，并保留默认关闭的“够一批就先交列”实验开关，减少过早进入昂贵EXACT的机会，不承诺普遍提速。

**旧版没有丢弃软额度前找到的合法路线。** 原问题是：即使成功加了新列，只要本次碰到软额度就升层。现在允许继续，但每层每个Phase/路线域累计32次有效软限调用后升级；正常结束且有新列的调用不受这个32次限制。

初版曾默认首批即交，并把所有有效调用都限制为32次；C201实测明显退化。当前已拆开两个控制：默认不按首批提前停止，只改有效软限后的升级。修订版已独立重跑正确性回归及代表性能，不沿用初版通过或退化记录代替修订版结果。已完成的A03需求合并至本文及设计08，不保留平行需求。

BP默认开启分层；独立pricing/根CG默认仍精确。LIGHT/HEAVY始终前向，EXACT可选前向/双向；普通标签/桶图共用调度。RF保持elementary/前向；四种弧策略沿用已有ng、cuts和双向EXACT能力。本次不改模型、割配额、精确标签上限、CLI或原 `packages/`。

## 2. 三层差别与合法性

所有层都维护实际资源与所选路线域的状态，扩展时遵守资源和分支约束，主要差别是如何筛掉路线前缀：

| 层 | 时间/装载不劣 | 访问记忆包含及完整割状态补偿 | 能否证明无负列 |
| --- | --- | --- | --- |
| LIGHT | 不要求 | 不要求 | 不能 |
| HEAVY | 要求 | 不要求 | 不能 |
| EXACT | 要求 | 要求 | 完整完成并通过数值检查才可以 |

比较限同一起点、同终点；RF记忆和无向邻接义务等必要状态按原实现保持兼容。elementary模式拒绝重复客户；ng开启后三层共用当前ng域，而不是启发式自行放宽。细节见[ng模块](DVRP动态ng-route模块.md)、[lm-SRC模块](DVRP节点记忆lm-SRC模块.md)。

启发式可能漏负列，空候选不代表收敛。其 `PricingResult.starts` 始终为空，不得用于下界或不可行证明；精确入口同时要求 `Complete + Exact`。启发式改变供列顺序，不删除后续EXACT可搜索的路线。输出仍复核资源、分支、成本与检验数；最终整数及派车检查保持elementary。

## 3. A03 调度规则

1. 默认不因收足首批负列提前结束搜索；若显式开启 `stopAfterBatch`，每个起点可收足一批完整负路线后先返回，再处理其它起点，不追求该起点全域最小rc。
2. CG校验、去重并加列。实际新增大于零就重求LP，用新dual继续本层；软额度不再单独成为升层理由。
3. 无真实新列就升级；有新增但触及软限时，累计到32次后升级LIGHT→HEAVY→EXACT。普通HeuristicFinished有新列就继续，不增加或清零软限计数。
4. 普通供列不使EXACT退回启发式；Phase改变、ng/割重建或新节点会重新计数。

例如LIGHT返回16条、实际新增12条：若正常完成，就继续LIGHT；若HeuristicLimit，就累计一次有效软限调用，未到32则继续。16条全是已有列则升级。32按每个Phase/路线域的每层累计，只计软限且有新增的调用，普通完成穿插其间也不清零；它不是所有供列或整个节点总配额。

原版RouteOpt也会持续同层供列，但它有不同的两向搜索和拼接组织。本次是参考其调度思想的独立适配，不是完整照搬，更不是允许EXACT提前宣告完成。

## 4. 开关与预算

```cpp
BpOptions options(BranchStrategy::StartDirectedArc, PricingBackend::BucketGraph);
options.nodeCg.earlySupply.enabled = false; // 只关闭A03，保留旧LIGHT/HEAVY调度
// options.nodeCg.earlySupply.stopAfterBatch = true; // A03开启时，另测首批提前供列；默认false
// options.nodeCg.useHeuristicPricing = false; // 关闭全部启发式，只用EXACT
```

| 选项 | 默认值 | 含义 |
| --- | --- | --- |
| BP的 `nodeCg.useHeuristicPricing` | true | 分层总开关 |
| 独立 `RootCgOptions::useHeuristicPricing` | false | 独立根仍默认精确 |
| `earlySupply.enabled` | true | 分层开启时使用A03；无新CLI |
| `earlySupply.stopAfterBatch` | false | 独立首批早停开关，只影响启发式 |
| `earlySupply.maxProductiveSoftLimitRoundsPerLevel` | 32 | 当前Phase/域内每层有新增列的软限调用上限 |
| 底层 `PricingOptions::heuristicEarlySupply` | false | 直接price调用保留原默认；CG按A03设置 |
| `maxNegativeRoutesPerStart` | 底层1、BP16 | 每起点批次，不保证全局前K条 |
| LIGHT软时间/标签 | 0.25秒/5000 | 时间跨本调用全部起点，标签按每起点 |
| HEAVY软时间/标签 | 1秒/20000 | 同上 |

软时间从price进入计时，包含准备/构图；切换起点不重置。候选回溯受硬预算约束，不因软额度用尽而取消已经完整找到的候选。若开启首批早停，收足批次可返回HeuristicFinished；触及软额度返回HeuristicLimit，两者都不意味着完整路线域已搜索完。

硬时限、硬标签/图预算、分配失败或错误仍清空本次pricing候选及证明并停止；继续同层和模型重建不延长节点/阶段总预算。动态阶段超时即使已有合法整数见证仍停止执行。

## 5. 文件与观测入口

- [pricing接口](../../../packages_dvrp/application/dvrp/src/pricing/include/pricing_controller.hpp)：层级、候选、早期开关和批次统计。
- [共用标签内核](../../../packages_dvrp/application/dvrp/src/pricing/src/labeling_common.cpp)：complete收集，recover/validateSequence复核。
- [pricing控制器](../../../packages_dvrp/application/dvrp/src/pricing/src/pricing_controller.cpp)：逐起点搜索与软硬返回状态。
- [节点CG](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp)：真实进展判断、升级、证据隔离。
- [BP](../../../packages_dvrp/application/dvrp/src/branch_and_price/src/bp_controller.cpp)：累计每层供列及时间。
- [方法导读](DVRP分层启发式定价流程与方法导读.md)、[设计08](../设计/M1-标准BP-DVRP/08-分层启发式定价文件与接口.md)：调用顺序、接口和所有权。

日志含各层调用/耗时、`light_columns/heavy_columns`、`heuristic_batch_stops`、`heuristic_escalations`、`heuristic_soft_limit_calls`、`first_exact_seconds`。有效软限调用总量包含触发升级的一次，不等于实际重试次数。首次EXACT时间是从阶段求解开始到首次调用开始，不是第一次闭合或最优解产生时间。单轮CG还分别记录全部有效调用数、有效软限调用数、候选/真实新增列和升级原因；配置输出独立的 `early_supply`、`early_batch` 和软限调用上限。

## 6. 验证与局限

### A03 修订版（2026-11-30）

最终代码已实际重跑：全量Release **309/309**（259.26秒）、相关Debug **65/65**（57.53秒）、无solver **35/35**、无solver ASAN分层定价专项 **6/6**；新增5项也单独通过。命令与日志在 `build/a03-early-supply-20261130/ctest-final-*.log`，不是把初版成绩重新标为通过。

本轮关键覆盖：

- 真实40客户、容量1、无初始列的CG连续至少40次正常有效供列，解析完整LP为800；正常供列不被32次软限守卫截断。实际软限累计升级另用cap=2触发，默认32边界有直接规则测试。
- 日志确认8次软限有新列继续、4次累计上限升级、24次Phase重置、2次割重建、2次ng重建；实际“软限→正常→软限”交替由固定种子20261130、trial=2、桶图、batchStop=1、标签额度20触发，正常调用不清零软限计数。
- 1024次混合启发式调用，独立核查10968条候选；128次EXACT最小rc对照、128次固定组合BP和1280次随机BP对照独立全集MIP。
- 三事件动态交叉96次、288个阶段全部独立对照，最终实际距离均28；覆盖分层总开关、A03及批次早停独立开关。数量已从最终Release详细日志逐项核对。

两后端、两Phase、RF/四弧、ng/割、批次1/16、起点隔离、重复列、硬中断清空候选、工作区失败重试与EXACT证据隔离均保留。oracle没有改用生产分支过滤、割系数或支配实现作为答案。原有随机、独立MIP、434实例读取与CLI也包含在全量中。

修订版默认六个完整100客户代表均最优；加三次关闭控制及两次批次早停实验，共11次10最优/1超时，11份有限上界见证独立核查。R201由冻结A02的299秒未完成变为84.866秒最优；RC201由86.452退化到106.704秒。独立批次早停使C101变慢、C201短预算超时，故默认关闭。全部单次运行，不宣称普遍提速或已接近原版；初版18次另列。

未重跑全Debug、全ASAN、无测试生产独立构建、原版C204/R204长回归或全55例，不能由专项推称这些通过。详细命令、初版记录及最终性能统一见[验证报告](../结果/DVRP分层启发式定价验证与速度结果.md#6-a03早期供列与升级2026-11-30)。不同dual和搜索路径可能造成退化，启发式不消除最后一次精确定价的困难。原版/Java/实例/研究稿未改，未commit/push。

### 历史分层交付（2026-11-11）

该轮Release/Debug各191/191，默认26/26，无solver及ASAN各75/75；含800次随机BP、既有3200次结构交叉。196次速度实验、180份整数见证核查和原版C204/R204状态见[历史报告](../结果/DVRP分层启发式定价验证与速度结果.md)。这些不是A03重跑成绩。历史简单多起点和三事件例也存在退化，不保证普遍提速。

## 7. 双向 LIGHT/HEAVY（2026-12-03）

> 状态：内核和接口已接线，CPLEX Release 合并专项 49/49 通过；尚无本功能的速度结论。以下补充第1节的旧描述：关闭新开关仍是前向启发式，开启后 Cost 可走双向。

### 7.1 改了什么，没有改什么

新选项是 `PricingOptions::bidirectionalHeuristics`，默认关闭，对应 `--bidirectional-heuristics on|off`；开启要求双向、Time切分、非RF。公共函数 `effectivePricingDirection(phase, options)` 同时供pricing和CG验证使用：EXACT取原配置方向；开启后的Cost LIGHT/HEAVY取双向；Phase-I启发式仍前向。

原版 `heuristic_labeling.hpp::generateColumnsByHeuristic` 对VRPTW运行前后向标签，再拼接路线。这里复用既有 `runBidirectional`，不增加另一套定价器。后向LIGHT比较终点、邻接义务和检验数；HEAVY另比较剩余时间裕度与载重，仍省略完整访问记忆/割余数支配检查。它们只改变淘汰前缀/后缀的强弱，扩展和最终路线核查仍遵守资源、分支、ng及割费用。

**本步不迁移原版可选的 `SINGLE_RESOURCE` 资源放松及后续修复协议。** DVRP各外部起点的剩余容量可能不同，不能放松后套一个全车容量Q的修复条件。当前前后向均保留容量和时间窗检查；这与“启发式支配不检查所有状态”是两回事。

### 7.2 实际调用与配额

```text
price → effectivePricingDirection → runBidirectional
      → 按相同后缀分支规则/成本分组
      → 每组一次后向标签 → 各起点前向标签 → 拼接/逐路线回放
      → 仅返回启发式负列 → CG按真实新增列决定继续或升级
```

同组后向使用该组最大容量作为后缀搜索包络；前向和拼接仍检查每个起点自己的出发时间、剩余容量与身份。外部起点对偶只在它自己的前向源标签扣一次。

所有配额都从同一次 `price` 的原始时钟计算，不能每个方向重新获得完整软时间：

1. 剩余软时间按尚待处理的起点组分配，该组约三分之一用于后向；未使用时间保留给后续步骤。
2. 组内余时再按尚待处理的起点分配，每个起点约三分之二用于前向，剩余部分留给拼接。
3. 后向软标签额度约为每起点总额度的三分之一；前向额度统计“共享后向记录数＋当前前向记录数”，失活但仍用于回溯的记录也计入。
4. 硬时间、硬标签、图预算和分配错误仍优先；软限不能把硬失败改为可继续。

### 7.3 后向没有搜索完，为什么还能拼接

软中断只表示没有找全后缀，已保留标签仍表示可行后缀。局部捕获后向软停止后，保留这些记录，继续前向；前向软停止也保留已有前缀。拼接重新扫描active后向标签建立排序索引，不读取未完成桶的 `minimumRc/prefixMinimumRc`，也不把它计作EXACT的桶完成界证书。

拼接过程中触及软时间，保留已经找到并能通过完整回放核查的候选；开启首批供列时，够一批即可结束该起点。候选回溯受硬截止约束，不受已经耗尽的软搜索配额阻止。硬中断或错误仍清空整次调用的候选。

软中断下的标签替换必须是原子操作：先收集将被新标签支配的旧记录，成功保存新标签后，才将旧记录标为失活。若比较或保存新标签时用完软额度，旧前缀/后缀仍然可用于拼接，不能出现“旧标签已删、新标签又没存下”的空缺。`Work::insert` 和 `BackwardSearch::insert` 对 LIGHT/HEAVY 都按此顺序处理；EXACT 仍沿用硬中断后整轮不发布证据的协议。

### 7.4 与EXACT的隔离和观测

启发式只使用显式 `meetingFraction`，不读写EXACT上轮自适应分割比例；其后重新EXACT应与未运行该启发式的同状态控制器一致。标签、队列、检验数和拼接索引每次重置，允许复用的只有基础桶图拓扑和内存容量。

启发式返回 `HeuristicFinished/HeuristicLimit`，`starts` 始终为空，不返回最小检验数证明，不能独立关闭节点或证明无负列。EXACT的传播、精确支配、证据及平衡规则不变。

新增统计是 `heuristicBackwardSoftStops`、`heuristicForwardSoftStops`、`heuristicJoinSoftStops`、`heuristicPartialBackwardGroups`、`heuristicJoinedNegativeCandidates`：分别观察三段软停止、实际部分后向组，以及最终保留下来的拼接负候选。旧前后向标签、拼接次数及计时仍保留。

实现分工：`pricing_controller.hpp/.cpp` 负责方向、选项与返回协议；`pricing_internal.hpp` 和 `labeling_common.cpp` 提供绝对软截止/共享标签额度；`labeling_backward.cpp` 提供后向近似支配；`labeling_bidirectional.cpp` 负责分组、局部软停恢复与新索引拼接。无新增生产文件。

专项测试覆盖部分后向确实产生拼接负列、两种标签后端、LIGHT/HEAVY、异质多起点和空返场、Phase-I回退、零/硬预算、四弧及ng/Node/Arc割、EXACT冷暖结果与分割状态隔离，以及CG真实加列。

2026-12-03 最终 CPLEX Release 合并专项 **49/49 通过，16.79 秒**，日志为 `build/alignment-20261203/combined-final-02.log`。其中包含上述新功能及原分层定价/CG回归、枚举、adaptive ng、对偶稳定化、列池MIP和配置检查，不是本功能独占49项，也不是全量回归。新增四组“前/后向×LIGHT/HEAVY”检查确定性耗尽软标签额度，确认旧记录仍有效、放宽额度后可成功替换；使用合成检验数测试替换原子性，不将其当作真实路线证明。

初次CG测试发现BP漏汇总拼接候选统计，失败日志保留在 `build/alignment-20261203/bidirectional-cg-initial.log`，现补齐统计并通过最终回归。同轮的stamp/RF失败另见 `enumeration-initial.log`、`combined-final.log`，未删除或改写历史失败。

上述为首批记录；后续CPLEX/Gurobi各49项和四例短筛查见[主链报告§11](../结果/DVRP性能主链对齐验证与速度结果.md#11-恢复后的组件增量与四例30秒筛查2026-12-03)。Debug/ASAN及全量回归尚未重跑，不把组合筛查当成单机制提速结论。

### 7.5 双向候选去重必须先于批次计数

同一条路线可能由多个前后向切分得到。旧`JoinCollector`先取K个标签对，最后才对完整路线去重；这样K=16可能只返回十几条甚至更少的不同路线。现先以“当前起点＋有序客户序列”识别路线，再占用批次名额。同rc不同序列仍是不同路线，EXACT不按rc合并；启发式另有7.6节的供列选择策略，不能将两者混为数学等价。

```python
best = min(best, joined_pair)       # 独立维护最小检验数证据
if not qualifies_for_batch(joined_pair):
    return
sequence = recover_sequence(joined_pair)
if sequence in batch:
    update_representation_if_better(sequence, joined_pair)
else:
    insert_or_replace_worst(sequence, joined_pair)
# 仅启发式可以在不同路线数量达到K时早停；EXACT继续搜索。
```

方法调用仍是`runBidirectional → JoinCollector.add → result → validateSequence`。改变的是`add`的批次身份：`routeIndex`保存序列到槽位的映射，替换最差候选时同步移除旧键。回溯只对具备入批次资格的候选执行，最终资源/成本/分支/割系数仍完整重放核查。没有改资源传播、支配、起点身份或EXACT最小值证明。

新增`joinDuplicateCandidates`从定价轮累计到BP及`METRICS`，只计实际通过资格预筛并命中序列的重复，不表示所有可能的重复拼接。2026-12-03修复后CPLEX定价/CG专项20/20通过（7.27秒），命令为`ctest --test-dir build/alignment-20261202/current-cplex -C Release -R "^dvrp_(layered_pricing|layered_cg)_" --output-on-failure`；日志`build/alignment-20261203/unique-batch-cplex.log`。新增固定dual测试覆盖同rc不同顺序、多起点、K=1/3/64、两后端/桶界开关及非负最小值；旧随机、ng/割/四弧和动态闭环继续通过。当前修复未单独重跑Gurobi、Debug/ASAN和全量回归。

此修复保证批次不被重复表示挤占，但序列恢复有成本，且列供给会改变后续LP/dual；不能仅凭批次变满断言完整求解一定更快。C201短筛查和原版枚举机制核对统一记录到主链报告。

### 7.6 LIGHT/HEAVY按检验数档位选择供列

C201单次配对发现，仅填满不同路线的批次反而增加列池和LP负担。参考原版`write_columns_from_pricing.hpp::cleanNegativeTuple`，双向LIGHT/HEAVY在批次已有近似同rc（差小于TOLERANCE）时不再占一个名额；输出时也避免与独立保留的best近似同价。这使一批候选覆盖不同价格档位，但不保证不同客户覆盖模式，更不保证全局提速。

同价路线可能覆盖完全不同的客户，所以这**不是数学支配**。它只决定启发式这次向RMP交哪些列：不删除可行域、不永久固定变量，不改变EXACT；启发式无新增仍必须按旧流程升级精确定价。独立best在筛选前更新，当前找到的最低价见证保留。两处筛选都有`level != Exact`限制，EXACT仍可同时输出同rc不同序列。

`heuristicRcDuplicateCandidates`只计入批阶段近价拒绝，不包含输出阶段的再次筛除。固定9条路线全集测试覆盖LIGHT/HEAVY、两后端、桶界开关和early supply开关；候选逐条核查且不发布最小值证明，随后同工作区EXACT与独立最小值一致。最终CPLEX相关20/20通过（6.89秒），日志`build/alignment-20261203/rc-diverse-cplex.log`；本次不重跑Gurobi/Debug/ASAN/全量，不能沿用上一版通过记录。C201单次筛查18.77→仅序列去重28.45→再近价筛选22.21秒，均最优589.1；本轮不宣称提速、不改变默认，停止此项扩测，完整证据见主链报告§11.7。
