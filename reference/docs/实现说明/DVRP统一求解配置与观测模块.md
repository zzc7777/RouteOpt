# DVRP 统一求解配置与观测

> 状态：已完成（含 aligned rev10；双后端既往专项与本轮 CPLEX Release 分开记录）
>
> 最后更新：2026-12-23

## 1. 解决什么问题

此前生产 `dvrp_solve` 只公开少量选项，而速度实验通过测试程序的一长串位置参数选择 ng、割、双向定价及其他增强。新模块让生产入口和实验工具使用同一份具名配置，并输出实际生效选项。

这次不改变模型、客户数据、动态调度或定价公式，也不保证“开启更多开关就更快”。旧命令仍可用，旧默认值不变。

## 2. 三种配置

| 名称 | 含义 |
| --- | --- |
| `legacy` | 原生产 CLI 默认；仍需给出 `--branching` 和 `--pricing`。60 秒阶段预算、20 万标签，ng/cuts 默认关闭。 |
| `baseline` | 保留的基线配置：专属有向弧、桶图、双向 EXACT、ng8、分层启发式、每起点16列、全树两类割、400万标签；阶段与内部预算默认300秒。 |
| `aligned` | `profile_revision=10`、`profile_status=candidate`。使用原版式供列、列清理、softbox 和割调度、双向启发式、拼接桶界及访问数证书。默认单资源时间分界、每起点启发式 30 列、EXACT 1000 列。 |

`baseline` 保留 A01—A03：中途整数见证、启用 cuts 时的活动割管理、早期启发式供列升级。A04平滑、A05池MIP、A06安全消弧、弧记忆/缩减、A09分支试探、A10模型基复用及新的根割策略，均不因配置名自动开启。

上述关闭项描述 baseline；[makeSolverProfile 对应实现](../../../packages_dvrp/application/dvrp/src/configuration/src/solver_profile.cpp) 单独构造 aligned。这里的 softbox 是扰动列，不等于 `--stabilization` 平滑。原版式割调度也不等于旧的独立 `--root-cuts` 额度。legacy、baseline 的配置版本均为 1，旧报告的 revision 2 不代表当前 aligned。

仅写 `--profile aligned` 不会自动开启自适应 ng、完整改善域枚举或强分支。静态 56 例配对用 [run_dvrp_overnight.py](../../../packages_dvrp/application/dvrp/test/benchmark/run_dvrp_overnight.py) 的 `--routeopt-policy --no-controls`：显式开启自适应 ng、枚举、聚合无向边和 BKF，关闭 A05；C1/R1/RC1 采用 full/capacity，C2/R2/RC2 采用 single/time。这是测试入口的统一分类，求解器不按文件名选择参数。没有传入已知上界。

使用示例：

```powershell
# 原命令不变。
.\dvrp_solve.exe instance.txt --branching arc --pricing bucket

# 保留的 baseline 配置。
.\dvrp_solve.exe instance.txt --profile baseline --stage-seconds 299

# 只改变根节点割策略，便于归因。
.\dvrp_solve.exe instance.txt --profile baseline --stage-seconds 299 --root-cuts on

# 显式测试新增主链组合；不是新的默认配置，也不预先保证更快。
.\dvrp_solve.exe instance.txt --profile aligned --stage-seconds 299 --exact-batch-size 1000 --bidirectional-heuristics on --ng-adaptive on --enumeration on
```

输入仍必须是八字段的 DVRP TXT。静态测试使用“全部披露时间为0”的测试副本；新配置不会自动忽略披露时间或截断客户。

## 3. 覆盖选项与停止边界

| 范围 | 已公开选项 |
| --- | --- |
| 原入口 | `--branching`、`--pricing`、`--pricing-direction`、`--stage-seconds`、`--max-nodes` |
| 定价与记忆 | `--max-labels`、`--batch-size`、`--exact-batch-size`、`--bucket-count`、`--ng on/off`、`--ng-size`、`--ng-adaptive on/off`、`--share-backward on/off` |
| 双向启发式 | `--bidirectional-heuristics on/off`：仅Cost LIGHT/HEAVY；要求双向和弧分支，Phase-I启发式仍前向 |
| 双向定价 | `--join-bounds on/off`、`--split-resource time/capacity`、`--resource-mode full/single`；single 只允许时间分界，不与 RF 或 safe-arcs 混用。完整路线见证仍验证实际容量。 |
| 资源证书 | `--visit-dominance on/off`：仅EXACT＋ng，资源证书成立才省略次数支配比较；aligned 默认开，扩展/拼接/回溯次数保护不变 |
| 割 | `--cuts off/rcc/lm/both`、`--cut-scope root/tree`、`--cut-rounds`、`--cut-work`、`--cut-updates`、`--lm-quota`、`--cut-management on/off`、`--root-cuts on/off` |
| 普通 lm-SRC | `--lm-scope shared/per-start`、`--lm-retirement dual/union`；默认 shared + dual。union 要求 aligned 分起点、双向桶图、启用割管理与 lm-SRC；[仅在退割前临时复查](DVRP当前SRC实现说明.md#12-分起点时退割可选用记忆并集复查)。`CONFIG` 看 `lm_scope`、`lm_retirement`，`METRICS` 看 `cut_union_checks`、`cut_union_kept`。 |
| 混合 R1C | [使用与对照](DVRP混合R1C实现与使用.md)。默认关闭。`--mixed-r1c on` 在 `aligned` 配置启用分起点记忆及混合割，要求 `--cuts lm` 或 `both`。普通割策略不变，混合割使用节点记忆。 |
| 后向物理扩展 | `--backward-cache off/on`，默认 off。需分起点 lm-SRC、后向共享、时间分界和 `--safe-arcs off`。`CONFIG backward_cache_bytes=8388608` 表示开启，关闭时省略以保持旧配置标识。见[兼容条件、回退和计数](DVRP双向精确定价流程与方法导读.md#31-p0记忆不同只复用物理扩展)。 |
| 独立根策略 | `--root-cut-rounds`、`--root-cut-updates`、`--root-cut-work`、`--root-lm-quota`、`--root-lm-states`、`--root-repricing-seconds`；只改变可选根策略，不改变普通节点额度 |
| 可选技术 | `--stabilization on/off`、`--pool-mip on/off`、`--safe-arcs on/off`、`--enumeration on/off`、`--branch-testing off/history/fixed/bkf`、`--lp-reuse off/basis/full`、`--lm-memory node/arc`、`--shrink-memory on/off` |
| 供列与复用 | `--heuristic-pricing on/off`、`--early-supply on/off`、`--early-batch on/off`、`--heuristic-restart on/off`、`--inherit-routes on/off`、`--cache-buckets on/off` |
| 内部预算 | `--node-seconds`、`--lp-seconds`、`--pricing-seconds` |
| 显式实验阈值 | `--search-cutoff`：严格改善的路线成本阈值，不是一个可行解或上界见证 |

所有选项都有固定白名单，不支持任意 `--set` 修改内部成员。重复参数、未知参数、非法数值及 RF 与 ng/cuts/双向的不支持组合，在读取实例前报错并返回2。

新增四项分别控制不同位置，不能互相替代：

- `--exact-batch-size N` 必须为正，只覆盖EXACT每起点供列批次；LIGHT/HEAVY仍取 `--batch-size`。若配置和命令均未设置时 `exact_batch=inherit`、`effective_exact_batch`为实际继承值；EXACT不会因为凑够N列而提前停止证明。
- `--bidirectional-heuristics on` 让Cost启发式复用前后向/拼接内核。后向软停可保留部分标签并重建active索引，但不使用未完成桶界；输出无 `starts` 证明，硬中断清空。启发式不读写EXACT自适应分割状态，所有方向共享原始时钟。
- `--ng-adaptive on` 要求ng已开启，执行LP support缩减、恢复旧LP水平、限时加强和回滚。旧路线与旧邻域一起保存，恢复时用新revision并重新Phase-I/II，不复用旧dual/闭合证据；`--shrink-memory`仍只管割记忆，两者独立。
- `--enumeration on` 在有合法UB、完整Cost节点闭合且满足gap门槛时枚举改善域。同起点、同完整客户集合且状态兼容的便宜路线可以替代等价路线；仅枚举 `Complete` 时，最终池MIP下界才能经 `min(枚举时UB, 池界)` 提升为节点界。部分枚举没有该权限，继续BP；阶段硬截止仍停止。

`--enumeration on --pool-mip on` 还会从既有A05每节点额度中预留最后一次调用，在CG闭合后使用成熟列池争取改善UB，再检查枚举门槛。不是新增预算，也不是放宽池MIP证明权限：成熟池只贡献合法整数见证；其池下界/不可行状态不能替代完整枚举证据。新调度已经接入生产BP，不另加CLI开关。

开启 `--root-cuts on` 后，根节点使用 `root-*` 独立额度；普通 `--lm-quota`、`--cut-rounds` 等不覆盖它。只给 `root-*` 数值不会隐式开启根策略。例如可用 `--root-cuts on --root-cut-rounds 6 --root-lm-quota 48 --root-lm-states 8` 指定一个明确的候选档。

`--heuristic-restart on` 只恢复“仍在供列、但因有效软限轮数额度而延后”的启发式：一次完整EXACT实际加入新列后，再从LIGHT开始；自然无新增列、Phase-I、分支试探或EXACT闭合均不触发。原预算不增加，Phase/ng/割等域重建会清除该延期状态。`METRICS heuristic_restarts` 记录实际触发次数，不把开关开启等同于真正使用。

`--visit-dominance on` 不放宽可行路线域：每个起点或兼容后向组先核查容量/时间能否严格证明任意完整路线不会超过当前客户数的访问次数。证书失败仍使用旧支配；只在EXACT、ng已开启时适用。`certified_visit_starts/backward_groups`计证书命中，`visit_comparisons_skipped`计通过便宜资源条件后实际省略的次数比较，`forward/backward_reverse_visit_dominations`计访问次数更多但满足其他全部条件而真正成功的支配。旧版五对开关实验不决定当前开关值，复现实验应读 `CONFIG`。

先应用配置，再应用显式覆盖，与命令中 `--profile` 的位置无关。对具名配置，`--stage-seconds` 同时对齐阶段、节点、LP及定价时限；显式内部时限再覆盖。旧 `legacy --stage-seconds` 仍只改变阶段时限，保持兼容。

`--search-cutoff` 是独立的研究对照选项：只搜索严格改善该阈值的解，不凭空生成 incumbent。不设置时仍为 no-u。若只得到 `CutoffReached`，不能当作完整问题最优或不可行，动态循环停止且不派车。阶段超时即停止的规则不变。

## 4. 实际调用顺序与方法

```text
solve_main
 → parseSolverArguments
   → makeSolverProfile
   → applySolverOption：显式覆盖
   → validateSolverProfile
 → 原 reader / DynamicController
 → writeEffectiveSolverProfile
 → 原 SimulationController → 原 BP
 → writeSolverMetrics
```

- `SolverProfile` 是配置值对象，不持有 solver、路线、dual 或证明。
- `parseSolverArguments` 只解析，不打开文件、不求解；纯配置测试不需要许可证。
- `makeSolverProfile` 选择现有机制，不根据实例名称偷偷调参。
- 新选项仍接同一 `BP → NodeSolver → RMP/pricing`：A11在节点循环换域/回滚；EXACT批次在每次定价前按level覆盖；`effectivePricingDirection()`统一实际方向；A07在完整节点结果之后进入枚举及最终MIP，不新增平行求解器。
- `writeSolverRunLog` 被动态循环调用，保留原 `RUN branching=... pricing=...` 前缀，并补齐配置字段。
- `writeSolverMetrics` 只读取 `BpResult` 及已保存的节点迭代记录，不修改搜索状态。

源码：[配置头文件](../../../packages_dvrp/application/dvrp/src/configuration/include/solver_profile.hpp)、[配置与观测实现](../../../packages_dvrp/application/dvrp/src/configuration/src/solver_profile.cpp)、[生产入口](../../../packages_dvrp/application/dvrp/src/solve_main.cpp)、[动态循环](../../../packages_dvrp/application/dvrp/src/simulation/src/simulation_controller.cpp)。

## 5. 如何解读日志

自 rev9 起， `CONFIG enumeration_ng_completion=true` 表示该次配置同时启用枚举、ng 和同价完成表功能；并不保证触发枚举或复用标签。按节点看 `enum_status`、`support_labels/support_reused`、`enum_routes` 与 `enum_recovered_rows`。枚举和最终求解时间见[枚举导读](DVRP改善域路线枚举与最终MIP.md#日志读法)。分支试探输出 `seed_before/seed_after`，只反映私有试探的初始筛列；不能直接用作正式子节点的列数。

- `CONFIG`：配置名、版本、后端、实际字段与 `options_id`。后者只是确定性的非密码学配置指纹，不替代源码/输入 SHA256，也不是正确性证明。
- `RUN`：旧动态运行记录；现在和 `CONFIG` 共用字段序列，避免一套配置、两套回显。
- `METRICS`：总时间、节点/CG/列数量、分层定价、图缓存/拼接、割及池MIP等。LP优化、读数、核验是 `lp_total_seconds` 内的子项，不能再相加计算总耗时。
- `exact_batch_min/max`、`heuristic_batch_min/max`：本次实际调用使用的批次范围；配置值不等于实际供出了这么多列。
- `heuristic_backward_soft_stops/forward_soft_stops/join_soft_stops`、`heuristic_partial_backward_groups`、`heuristic_joined_negative_candidates`：分别记录三段软停、部分后向组、实际保留的拼接负候选；计数为零不能声称机制已触发。
- `ng_reductions/ng_rollbacks/ng_recovery_rounds/ng_memory_removed`：ng缩减、回滚、恢复轮数和删除记忆项；不是lm-SRC记忆统计。
- `enumeration_calls/complete/closed/routes/labels/fixed_arcs/join_checks/bound_prunes`：区分调用、完整性证书和真正关闭节点；`enumeration_seconds`包含枚举及其最终MIP工作。只看枚举路线数不能判定它已完整或已改善速度。
- `pool_closure_calls`：原A05额度中实际移到CG闭合后执行的成熟池MIP次数；已包含在 `pool_calls`，不要重复相加。它仍是上界启发式，不能与枚举Complete后的最终MIP混淆。
- `root_lp` 是根节点最终保存的受限LP目标；必须结合 `root_status`、`root_lp_closed` 和独立的 `root_lower_bound` 使用，未闭合LP目标不是有效下界。
- `ROOT_CUT`：每次根分离的候选、活动割、工作额度、提交数量及强化前后有效界；`bound_after=NA` 表示没有相应的再次闭合证据。`repricing_seconds` 是提交后实测 LP 与 pricing 工作时间之和，不含重建/加列，不能写成完整迭代墙钟。
- `ROOT_CUT_STOP`：根分离停止原因，包括轮次/工作额度、收益下降、重定价成本或没有可提交候选。停止分离不等于证明不存在其他违反割。

这些事件在一个阶段返回后输出；不是逐LP实时日志。进程被操作系统强制结束时，不能假定仍能收到完整阶段记录。`first_incumbent_seconds` 仍表示首次任意合法整数见证，不是最优成本首次出现时刻。

## 6. 验证

rev9 和 rev10 各通过 CPLEX Release 431 项 CTest 和 159 项 Python 检查。冻结程序与正式对照见[性能模式批次](../结果/性能模式静态56例与RouteOpt同机对照.md)。下列是不同历史版本的检查，不据此推断 rev9 的 Gurobi、Debug 或 ASAN 结论。

### 2026-12-03新增主链接线

成熟池调用修复后，CPLEX与Gurobi Release相关专项均 **49/49通过**。覆盖A07、A11、双向启发式、独立EXACT批次及相关配置/整数池边界；最新时间、日志与保留失败记录统一见[验证报告第11.5节](../结果/DVRP性能主链对齐验证与速度结果.md#115-成熟池调用修复与双后端专项)。这是增量专项，不是完整回归。

当时新增机制的Debug、ASAN与全量回归仍待统一验证，不能用下面的历史结果代替。四例、每次30秒的首轮包开关短测已完成，结果见报告第11节；成熟池修复后的RC201单独复测尚未结论。

### 2026-12-02及此前的配置记录

资源证书增量已纳入`build/alignment-20261202/final-validation-03/validation.json`，本轮状态passed：两后端Release各402项、Debug相关各50项、CPLEX链接应用ASAN相关50项通过；新增定价、全集LP/MIP和动态测试均在覆盖内。首轮发现并修复BP遗漏五项统计汇总；测试用节点内每轮记录独立求和核查汇总，并限定真实外部续行阶段的触发，不能用原始起点计数代替。失败账本保留；后续10次开关实验及新源码双后端生产构建/CLI核查已完成，速度结论见[报告第9.3节](../结果/DVRP性能主链对齐验证与速度结果.md#93-新次数支配开关实际生效但本批没有扩大完成规模)，不是新增Gurobi性能测试。

初始全客户RCC的补充实验仅使用隔离RootCg工具，未新增生产profile或CLI机制。C203/R202四次60秒开关短测均TimeLimit；两份开启组最终割对偶0且正松弛，完整根定价未闭合，不把受限LP目标当有效界，也不据此启用生产默认，见[报告第10节](../结果/DVRP性能主链对齐验证与速度结果.md#10-初始全客户rcc两例60秒根节点隔离诊断)。

纯配置 Release、Debug 各6/6：旧默认等价、静态配对配置等价、参数覆盖/顺序、错误输入、locale独立回显与指纹、嵌套耗时和根状态记录。

生产 CLI 在 CPLEX 与 Gurobi 各9组核查通过：旧7组参数/成功/异常回归，加2组具名配置与cutoff停止。具名配置覆盖 baseline/aligned × 根割开关，三事件实际距离仍为28；cutoff为0时必须停止、实际距离保持0，不派车。CPLEX记录在 `build/alignment-20261202/current-cplex/Testing/Temporary/`；Gurobi对同一 `check_cli.cmake` 的9个case逐一运行通过，程序在 `build/alignment-20261202/backend-gurobi/Release/`。运行Gurobi沿用本机已有许可证位置，未改系统配置。

```powershell
cmake -S packages_dvrp/application/dvrp -B build/alignment-profile-nosolver -DBUILD_TESTING=ON
cmake --build build/alignment-profile-nosolver --config Release --target dvrp_solver_profile_test
ctest --test-dir build/alignment-profile-nosolver -C Release -R dvrp_solver_profile --output-on-failure
```

测试入口：[solver_profile_test.cpp](../../../packages_dvrp/application/dvrp/test/configuration/solver_profile_test.cpp)、[生产CLI回归](../../../packages_dvrp/application/dvrp/test/simulation/check_cli.cmake)。全量算法回归和性能实验随本轮整体对齐单独报告，不把本节配置/CLI验证等同全部算法或速度验收。

当前已补上A07改善域枚举/最终MIP主链，不再将其列为未实现；但不能据此声称原版全部RC fixing、枚举后列检查、资源松弛修复或性能均已对齐。profile本身只选择已有能力，不提供正确性或速度保证。
