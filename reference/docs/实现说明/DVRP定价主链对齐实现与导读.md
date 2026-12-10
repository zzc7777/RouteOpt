# DVRP定价主链对齐实现与导读

> 状态：实现中（rev4用户9项smoke/C203通过；代表集与完整回归未完成）
>
> 最后更新：2026-12-09

## R103校验修复（2026-12-09，专项验证通过）

调用链不变：`NodeSolver → DVRP_RmpController::solveLp → readOptimal → verifiedRouteReducedCost`。`readOptimal`先保留CPLEX原始对偶和检验数，再把允许的微小正割对偶投影至0；`verifiedRouteReducedCost`用原始对偶检查原始检验数恒等式，用投影对偶检查非负性和互补性，返回投影检验数供pricing/界计算使用。不是将负检验数随意截成0，也没有放宽原有检查容差。

一个合成校验例：某条零权重列的原始重算检验数和solver检验数都是0，投影三个微小正对偶后变成`1.2e-6`。原代码混比这两个口径会拒绝；现在原始恒等式通过，投影后非负且lambda为0，仍单独通过互补性检查。这解释代码缺陷，不是声称旧R103已记录到该组数值。

若仍失败，`readOptimal`读取实际失败列的目标和行系数，与模型缓存对照。系数/索引不符直接停止；只有实际矩阵一致的数值检查失败，`solveLp`才在本次剩余预算内调用CPLEX `refineLpForVerification`一次。它临时采用更严格的`1e-9`容差、数值强调、冷启动dual simplex，随后恢复共享环境参数；完整重读和所有校验成功才输出LP结果、允许Phase-I切换或继续定价。超时不输出证明，二次失败保留两次诊断并停止。Gurobi没有新增恢复策略。

原始/投影检验数缓存分开保存，清列也不再混比。新的stderr诊断包含实际列号、模型版本、客户序列、两套检验数和矩阵一致性；数值重求不修改路线、割或分支。Error状态的METRICS在脚本中先解析后审查，保留指标不等于允许错误继续运行。

用户命令和停止边界见[夜间工具R103验证入口](DVRP夜间静态瓶颈批测工具.md#r103修复候选与用户验证入口)，实际门禁/求解成绩只维护在[统一汇总](../结果/DVRP性能测试汇总.md#52-12月3日夜测与r103修复)。该专项已由用户验证通过，不证明全部输入正确，也不能唯一还原旧日志没有记录的失败数值。

## 1. 本轮改了什么

目标是替换C203诊断发现的非业务必要偏移，不新增另一套求解器。原版来源仍为固定基准；实现位置均在`packages_dvrp`，原`packages/`、实例和动态状态机未改。

| 环节 | 本轮代码行为 | 保留的区别 |
|---|---|---|
| 负列收集 | 增量门槛、标签对暂存，排序后再回溯；近等rc只筛供列 | 完整最小rc及其路线独立保留，不以批次上限停止EXACT |
| LIGHT/HEAVY | aligned每起点最多30列；不再绑定32次生产性软限升级，按零新增或LP列数阈值退出 | 阶段截止和标签硬上限仍有效；不是无限启发式 |
| 双向拼接 | Time切分先记录跨界连接，不再遍历全部前向标签×全部客户 | Capacity切分保留原有覆盖逻辑；多起点保留兼容性分组 |
| 资源 | single模式只以时间参与资源可行性/支配，载重仍记录；RMP接收容量松弛列 | 外部车辆增加专属容量行，原始车辆整数超载触发RCC修复；最终见证严格复核 |
| 稳定化 | 真正的有界正负LP扰动列，调整中心、delta/gamma，EXACT前删除 | 保留两阶段人工变量；旧对偶混合是另一开关，不称作软盒 |
| 界与停止 | 完整EXACT后可发布有效下界，以物理整数见证闭合整数gap | `IntegerGapClosed`与`LpConverged`分开，不假称已闭合LP |

这些是当前代码行为，已有用户专项及静态分批运行证据，但不是完整等价或整体速度验收结论。成绩统一见[性能汇总](../结果/DVRP性能测试汇总.md)，范围只维护在[执行计划](../计划/RouteOpt定价主链实质对齐计划.md)。

rev4的清列和延迟登记已有对应用户运行证据，详见[统一汇总的C203配对](../结果/DVRP性能测试汇总.md#51-c203与routeopt的隔离配对)。后文“本轮未运行”指初次代码交付时Agent未运行；用户后续结果不等于全量回归，多起点及大例兄弟回收仍待验证。

## 2. 从入口到定价：谁调用谁

调用链没有改变：

```text
solve_main → SimulationController → BpController
           → NodeSolver：RMP求LP → LIGHT/HEAVY/EXACT → 加列/重求
           → 独立整数复核 → StageSolution → 原动态执行层
```

`makeSolverProfile("aligned")`选择revision 4候选配置；`baseline/legacy`保留原默认策略。`--resource-mode single|full`、`--softbox on|off`和`--column-lifecycle on|off`可作显式控制，实际参数写入CONFIG/RUN。rev4只在rev3主链上接入下面的列生命周期，不隐式开启A10模型克隆或改动LP方法。

阶段输入仍是客户、原始起点、外部起点的时间与剩余容量、共同终点。没有给`StageProblem`加入LP状态；新增资源域和容量对偶通过`RmpOptions → RmpLpResult/RmpDuals → Pricing`传递。

源码：[配置](../../../packages_dvrp/application/dvrp/src/configuration/src/solver_profile.cpp)、[节点求解循环](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp)。

## 3. RMP：人工变量、软盒列、真实路线分开

`DVRP_RmpController::solveLp`仍核对稀疏行系数、原解、对偶、检验数和目标。Phase-I人工变量只负责启动；人工量为0后进入真实成本阶段。

`setSoftBox(center, delta, gamma)`在每行添加正负扰动列，成本为正负中心价格加delta，变量有界。节点循环在启发式阶段更新中心，必要时缩小delta或gamma；`clearSoftBox()`删除这些列并重映射真实路线的LP列号。随后必须重求原LP，才允许EXACT证明。

扰动存在时，路线权重不必满足原覆盖等式，不能当完整派车方案；也不能将扰动LP目标当节点下界。池MIP、清列和完整证书不消费该扰动快照。真实路线ID不变，solver列号可能改变，`readOptimal`按实际列号读取lambda。软盒存在时不导出/恢复原模型的基。

源码：[RMP](../../../packages_dvrp/application/dvrp/src/node/src/rmp_controller.cpp)、[轻量契约](../../../packages_dvrp/application/dvrp/src/stage/include/optimization_data.hpp)。

### 3.1 K5：活动LP与继承目录分别管理

原版`optimizeLPForOneIteration`会在LP超过10000列且目标改变时调用`cleanIndexColForNode`，默认保留分位0.67。DVRP节点循环采用同一触发原则，调用`cleanColumnsRouteOpt`：读取当前模型rc，对真实路线取分位门槛，删除高于门槛且大于容差的列。DVRP的逐行Phase-I列和有界软盒列不是路线，不参加分位和删除。没有“一次/1000条”上限，也不要求启用模型/基继承。

`removeColumns`压紧模型内真实列ID与solver列号；CG丢弃旧LP快照及其列映射，保持当前LIGHT/HEAVY/EXACT层级、软盒中心，然后重新求LP。pricing图/允许路线集合不缩小，所以这不是永久变量固定，已删路线仍可生成。已经独立核查的整数见证和完整定价得到的标量有效界不因清列消失。

`StageSolveSession::remember`在新生命周期模式下只于闭合节点导出继承池时调用，不再每轮登记临时列；中断时不额外登记临时继承池，不影响保存独立整数见证。目录ID与模型内列号仍完全分离。

`BpController`在节点边界使用BBT的只读`forEachOpenNode`收集全部活动/排队节点引用，再调用`collectRoutes(keep)`。该方法先验证所有keep ID存在，再删除无人引用的路线。目录采用稀疏ID存储，回收后ID不复用，同一序列将来重新登记可以获得新ID。10万额度约束当前保留的不同路线，而不是累计生成次数；所有仍有引用的路线真实超过额度时，依然报告ResourceLimit。

例：CG累计生成20万条路线、反复清理后只剩1万条继承列，就只登记这1万条。两个孩子共同使用的ID不回收；一个孩子结束后，仍被另一个孩子引用的ID保留。独立使用NodeSolver的外部调用者必须自行提供完整keep集合才能显式回收，模块不能猜测外部还有哪些引用。历史目录之外的独立整数见证、LP模型克隆、ng回滚快照各自持有路线值，不会被目录回收修改。

日志区分`added_columns`（累计供列）、`lp_columns_removed`（累计LP删除）、`catalog_routes/peak/retired`（存活/峰值/回收）。本轮新增门禁覆盖反复清列与重生成、软盒列号、兄弟引用、过期ID拒绝、存活额度和继承；未运行，不能引用rev3成绩。

源码：[会话目录](../../../packages_dvrp/application/dvrp/src/node/src/node_state.cpp)、[CG](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp)、[BP引用根](../../../packages_dvrp/application/dvrp/src/branch_and_price/src/bp_controller.cpp)。

## 4. SINGLE_RESOURCE如何保持DVRP容量语义

`relaxCapacity=true`允许标签/RMP暂存容量不合法的路线，但不放松时间窗和起点身份。每个外部起点k另外有：`sum(load(r) * lambda_kr) <= remainingCapacity(k)`。

例如外部车A剩余容量5：后续需求7的路线可以是松弛列，但其权重不能为1；最终A恰好选一条路线时，上式保证其需求不超过5。该行对偶按需求累计到A的检验数，不能给其他起点共用。

原始起点没有逐车选择等式。若原LP给出整数方案且原始路线超载，节点循环为其客户集合S添加容量RCC、保留路线、重建并继续求解。例如Q=10而路线服务需求6+6，S的内部连接数1超过`|S|-ceil(12/10)=0`，该路线不能再以权重1进入整数解。修复割标记`requiredForFeasibility`，活动割管理不能将它退休。

真实整数解均满足这些容量行/割，没有排除合法派车方案。松弛LP可以更低，不要求与严格容量路径LP相等。预算耗尽或不能新增修复割时报告未完成/错误，不冒充解决了容量问题。`validateIntegerRoutes`始终按真实容量逐路线复核。

后向标签仅在起点分支、容量对偶等兼容时共享。最终枚举仍枚举物理可行路线；池MIP过滤超载/重复客户列，不直接派遣松弛列。

## 5. 拼接与供列的实际方法

`Work::extend(parent, j)`检查弧、时间和记忆后，若下一客户完成时间跨过Time分界，只保存`(parent索引, j)`，不继续保留跨界前向标签。`JoinCollector::join`查询这些连接的后向桶；整条路线位于分界前时由前向直接返场表示。分界相等、等待和晚出发外部起点有专项用例，当前未运行。

`JoinCollector::add/cutoff`维护候选与门槛。aligned路径不在每次查询时扫描1000条候选，也不在每个标签对上恢复整条路线。最小值见证独立更新；候选先存标签索引，完成后排序、筛近等rc，再回溯并复核成本。

K条候选不是全局前K条承诺，也不是精确定价停止条件；资源中断不能发布完整最小值证明。

源码：[前向扩展/恢复](../../../packages_dvrp/application/dvrp/src/pricing/src/labeling_common.cpp)、[双向收集/拼接](../../../packages_dvrp/application/dvrp/src/pricing/src/labeling_bidirectional.cpp)、[后向扩展](../../../packages_dvrp/application/dvrp/src/pricing/src/labeling_backward.cpp)。

## 6. 用户运行：先门禁，再两边各30分钟

遵照用户要求，本轮rev4没有执行构建、测试或求解。脚本在用户执行时才构建副本并运行9项smoke检查（在原8项上增加K5），失败即停止，不继续长测。请使用默认新目录，不用旧批次续跑新代码。

```powershell
python -B packages_dvrp/application/dvrp/test/benchmark/run_c203_diagnostic.py --seconds 1800
```

默认新建唯一目录，不传旧目录，不需要先提交或回退。两程序串行，每个进程外部最多1800秒；准备、构建与小测试另计。`--validation full`替代默认smoke运行完整Release配置；Debug/ASAN/Gurobi不在该命令中。

运行后交回`summary.md/json`；构建/门禁失败则交回`prepare-*/dvrp-build.log`或`validation-*.log`。完整说明见[C203工具](C203隔离日志对比工具.md)。

新增用例覆盖分界0/0.5/1、批次1/16/30/1000、plain/bucket最小rc与独立枚举，以及单资源BP对照完整物理集合划分MIP、软盒删除和资源释放。上述smoke用户已运行通过；仅CPLEX配置，不等于CPLEX/Gurobi全量回归。

## 7. 尚存边界

- 仍使用稳定索引、double服务完成时刻、现有桶/SCC及资源预算；原版完整共享池扩容重试、last-half完成池等尚待差异核销，不假称已齐。
- 路线库10万条、标签显式硬上限未提高；rev4目录改为存活路线计数，并非取消资源停止。仍可能因排队引用太多、LP退化或时间预算而未完成。
- 供列、清列和资源策略改变路线轨迹；旧成绩不是当前rev4成绩。C203历史63.506/710.493秒为rev3之前诊断，rev3的48.438/87.196秒也不作为rev4结果。
- 全量回归、四弧深分支、多阶段、Debug/ASAN及两个solver的新组合均未运行。未验证前不称稳定版本或承诺原版速度。
