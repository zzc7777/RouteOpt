# A10：模型、基继承与列池清理

> 状态：rev11 对齐分支配置自动启用相容继承，通用配置仍默认关闭。
>
> 最后更新：2026-12-21

> `aligned` + ng + 聚合无向边 + 显式 `--branch-testing fixed` 或 `bkf` 启用 A10，显式 `--lp-reuse off/basis/full` 优先。自动启用不改 Phase-I 方法；对齐路径的重优化、清列和[导出筛选](DVRP强分支历史评分与BKF模块与方法导读.md#rev9-试探和正式子节点分别从哪些列开始)不再被继承开关屏蔽。

## 1. 本次做什么

不改变路线、分支或证明规则，只减少LP准备工作，并控制受限主问题中的无用列。不能据此承诺普遍加速。

此前同一节点的列生成已经反复使用同一个CPLEX模型，并不是每轮都重新建模。A10主要增加：

- 子节点可以复制父模型；没有合适缓存则继续按原方式建模。
- 子节点可以继承兼容的单纯形基，即LP求解器的起始状态；不是继承父节点的解或下界证明。
- 当前模型可清除严格零值、非基本且正检验数的路线列，再求LP和定价；被删路线以后仍能重新生成。
- 可显式使用dual simplex重优化，并记录模型、加列、基、清理及LP迭代开销。

业务模型、Phase-I/II、EXACT闭合、独立整数复核、原硬预算及动态超时停止规则不变。没有新增CLI，没有修改原版 `packages/`。

## 2. 与原版的对应关系

原版 `add_brc.cpp` 创建一侧子节点时复制模型；`rm_cols.cpp` 根据检验数压缩真实列，`optimize_lp_one_iter.cpp` 和 `cg.cpp` 控制清理时机。A10借鉴这些机制，不照搬其下标和证明假设：

| 原版特点 | 本次DVRP处理 |
| --- | --- |
| 原版只保护第0号人工列 | DVRP有多个人工变量，只对显式真实列集合进行删除 |
| 复制模型 | 同阶段最多缓存一个父模型，子节点独占副本；排队节点不持有CPLEX模型 |
| 单车场路线及分支布局 | 按起点和有序客户序列映射；新增ng正分支行等结构变化时冷建 |
| 检验数分位清理及其他reduced-cost fixing | 仅清理当前零非基本正检验数列；不迁移基于UB的永久变量固定 |
| 原版清理附近使用primal simplex | 本次提供独立可关闭的dual-simplex选项，不能称完全同版算法 |

CPLEX的模型复制不包含解或起始基。因此“复制矩阵”和“恢复基”必须分开处理。

## 3. 调用链和所有权

```text
BP父节点完成列生成
  → 导出兼容基；会话至多保存一个父模型和token
  → 子NodeState保存分支、路线ID、ng/割、token和共享只读基
  → NodeSolver尝试缓存克隆；失败则冷建并尝试基映射
  → 子节点自己的Phase-I → Phase-II → CG
      → 可选清理 → 重新LP/定价
  → 只有当前节点重新取得完整证据后，才能分支或剪枝
```

`StageSolveSession`拥有CPLEX环境、路线库和缓存模型；缓存模型先于环境释放。缓存token在进程内唯一，相同数字stageId/nodeId不能误命中。`cacheModel`同时检查实际阶段数据和环境身份，私有试探会话即使共享数据也不能混入正式缓存。

正式会话仍只有一个父模型槽。先访问的强制边孩子新增 ng 等式和人工列，若父槽仍命中，就保留给禁弧侧，不用新矩阵覆盖。克隆前按每条种子路线的起点及有序客户序列在父模型中顺序匹配；只复制筛选后仍符合分支的列。额外或重排的种子、跨阶段或布局改变都走冷建。A09 只复用自己的私有矩阵，不借用正式模型。

## 4. 方法导读

底层公开入口见[rmp_controller.hpp](../../../packages_dvrp/application/dvrp/src/node/include/rmp_controller.hpp)，实现见[rmp_controller.cpp](../../../packages_dvrp/application/dvrp/src/node/src/rmp_controller.cpp)；会话缓存由[node_state.cpp](../../../packages_dvrp/application/dvrp/src/node/src/node_state.cpp)管理，[root_cg_controller.cpp](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp)决定何时调用。`NodeState`和基快照只是数据，不自行求解。

### 4.1 `captureBasis / restoreBasis`：只提供起点，不提供答案

基快照保存行语义、路线身份和CPLEX成对的行列状态。只有RMP内部确认最近一次LP成功后才可导出，不依赖调用者伪造一个“最优”结果。

恢复要求：同一StageData、ng/割快照、兼容累计分支、相同行布局，以及全部基本路线仍存在。新增路线设为非基本下界。缺失基本列时拒用旧基，继续冷求；原Cost阶段固定为0的人工变量恢复Phase-I后，其无限上界不能继续标为“非基本上界”。

恢复会失效旧求解凭据，不能直接跳过Phase-I，也不能直接读取父dual。结构性拒绝可回退；solver API发生异常时停止当前求解，不假定部分写入可恢复。

### 4.2 `cloneFor / cloneCached`：子节点独立副本

`cloneFor`检查兼容性，复制矩阵，物理删除不满足子分支的真实列，恢复Phase-I的人工变量上界及目标，分配新的模型身份，最后可选恢复基。

如果ng正分支新增了等式行和人工列，或者ng/割发生变化，本版不强行修补复制模型，返回空让CG冷建。复制成功但基本列被子分支删除时，模型仍可使用，只是不恢复旧基。

会话仅保留最近一个闭合父模型；另一节点替换它后，旧token成为缓存未命中，仍可使用独立基快照尝试冷建热启。关闭父路线继承，也不暗中传递模型或基。

### 4.3 `cleanColumns`：只缩小当前LP，不缩小完整路线域

先核对结果的模型身份、revision、Phase及当前CPLEX的真实x、rc和基。候选须同时满足：真实路线、严格 `x == 0`、非基本下界、检验数大于阈值。人工变量和正权重列不删。

删除前准备完整新映射，再物理删列并提交映射；solver写入异常使模型不可继续使用。删除后：

- `RmpColumn.id`和LP列号重新排列；旧lambda不能继续按新编号解释。
- 阶段内的 `RouteId`不变，路线库不删除路线。
- 清空旧LP快照、重新登记当前模型列、重置启发式层和平滑中心。
- 重新求LP及EXACT。被删路线再次出现负检验数时可以重新加入。

默认每50次Cost LP检查，至少1000列，最多一次**成功删除**/节点、每次最多1000条、阈值1e-7。没有可删列的检查不消耗成功次数，但仍计入原时间和CG预算。不是把当前正rc当作永久消弧或永久删列证明。

### 4.4 编号例子

父模型真实列为A/B/C，本地编号0/1/2；子分支删B后变成A/C，本地编号0/1。阶段路线库中的A/B/C身份不变。C不能继续使用父lambda[1]；若以后重新加入B，分配新的本地列号，但复用B原有的阶段RouteId。

## 5. 伪代码

```python
def solve_node(session, node, options):
    session.drop_cache_if_over_new_limit()
    rmp = try_clone_compatible_parent(node.token)
    if rmp is None:
        rmp = build_cold_model(node.branches, node.ng, node.cuts)
        rmp.add(filtered_parent_routes, feasible_initial_routes)
        try_restore_compatible_basis(rmp, node.basis)

    while budget_remains():
        lp = rmp.solve()
        independently_capture_integer_witness_if_any(lp)
        if phase_one_is_feasible(lp):
            rmp.enter_cost_phase()
            continue
        if cleanup_due() and remove_zero_nonbasic_positive_rc_columns(lp):
            invalidate_snapshot_and_remap_routes()
            continue
        # 原列生成、ng、割及完整定价证明不变
        if exact_column_generation_is_closed():
            return current_result_and_optional_warm_start()
```

此伪代码省略原停止、割重建等已实现流程，不表示可以忽略预算或只凭有限列LP剪枝。

## 6. 使用与范围

C++入口：`options.nodeCg.lpReuse.enabled = true`。子开关 `cloneParentModel / inheritBasis / cleanColumns / dualSimplex` 可分别消融。缓存初始上限10000列，超过时冷建；把额度调小会释放超额旧模型，不能靠恢复旧token重新使用。此额度不是整个搜索树内存上限，排队基快照仍占内存。

```cpp
BpOptions options(BranchStrategy::StartDirectedArc, PricingBackend::BucketGraph);
options.nodeCg.lpReuse.enabled = true; // 默认仍为false；只影响本次阶段求解
// 如只比较基/dual simplex，关闭模型复制和列清理：
options.nodeCg.lpReuse.cloneParentModel = false;
options.nodeCg.lpReuse.cleanColumns = false;
```

日志中的 `lp_cloned_models`、`lp_basis_restored` 和 `lp_removed_columns` 分别说明真实触发次数/数量；`lp_clone_fallbacks`、`lp_basis_rejected` 记录保守回退。`lp_model_seconds`包含建模及克隆，克隆内部的基恢复也计在该段；`lp_basis_seconds`仅记录外部导出/冷建恢复，不是所有基处理时间。`lp_simplex_iterations`累加每次LP实际迭代数，不把求解器的重复读取当作新迭代。

不新增生产hpp/cpp；主要改动RMP、node、CG、BP、simulation及CMake，新增 `test/rmp/rmp_reuse_test.cpp` 和 `test/refactor/lp_reuse_test.cpp`。

## 7. 验证与性能

证据目录：`build/a10-lp-reuse-20261201/`。本节只记录本轮实际执行，不以历史测试代替本轮验证。

| 构建/测试 | 本轮实际结果 |
| --- | --- |
| 全Release回归 | 371/371通过；329.20秒 |
| Debug新增专项 | 13/13通过；23.00秒 |
| 默认无solver配置 | 39/39通过 |
| CPLEX链接应用ASAN专项 | 13/13通过；77.29秒，不覆盖CPLEX内部 |
| `BUILD_TESTING=OFF` | 独立生产构建及`--help`通过 |
| native执行账本/离线审计 | 14步骤均成功；`validation-01/validation.json`与独立审计均passed |

冻结基线是 `e89da20` 加A01—A09等已验证脏工作区，而不是HEAD单独版本。旧日志诊断显示C201的LP流程约占74%，20客户多起点约占12.5%；这只是测试选择依据，不是A10收益。代表对照采用六例、冻结/关闭/基/完整四配置、30秒串行预算；不以固定秒数断言正确性。

### 7.1 独立正确性检查

新增6项RMP专项、7项CG/BP集成专项。包含：矩阵复制与冷建对照，Phase-I/II转换，全部基本列存活要求，旧凭据失效，父子/兄弟及私有会话隔离，缓存换代/额度缩小，严格零值清理、列号重排和删后再生成。

集成测试以独立全集LP/MIP及整数路线核查作对照，不用生产清理或基映射代码计算预期答案：

- 56次手工BP和480次固定种子小阶段BP对照，覆盖RF、四弧、普通/桶图及ng、节点/弧记忆割；后一组40阶段含35个随机阶段及5个固定分数结构，种子20261210。
- 共566次BP与完整MIP对照，另有4次预期中断的BP调用；53次受限节点与完整LP对照。
- 8条动态轨迹、24个阶段，保留三事件总距离28的核查；2个强制停止场景。动态停止注入不等于触发真实CPLEX超时。
- Release集成专项实际触发109次模型复制、16次基恢复、2204次清理，删除3804列；2个用例验证删除的路线能够重新加入。强制测试配置的触发次数不能当作默认性能。

### 7.2 重跑入口

完整构建/测试命令、退出码、CTest实际发现名单及日志散列保存在 `validation-01/validation.json`；脚本逐项串行执行，不把空正则测试当作通过。常用复查命令：

```powershell
cmake --build build/a01-incumbent-20261129/compile --config Release -j 6
ctest --test-dir build/a01-incumbent-20261129/compile -C Release --output-on-failure
ctest --test-dir build/a01-incumbent-20261129/compile -C Debug -R '^dvrp_(rmp_reuse|lp_reuse)_' --output-on-failure
```

本轮性能脚本为证据目录内 `run_performance.py`，只运行已冻结的可执行文件，不改生产CLI或原56例脚本。输入、命令、配置、退出码和日志在 `performance-01/`。

### 7.3 六例性能对照：有收益也有退化，保持默认关闭

六例各跑四种配置，单次观测、串行、CPLEX单线程、不带已知上界；每次内部29秒、外部30秒、6GiB保护。固定双向桶图、ng8、分层定价、全树RCC＋lm、A02开启且lm额度16、A03开启；A04/A05/A06/A09关闭，Node记忆且不缩减。

- 冻结A09：本轮修改前的实际脏工作区版本。
- A10关闭：当前源码，所有A10行为关闭。
- 基模式：启用基继承和dual simplex，不克隆模型、不清列。
- 完整模式：A10四项均开启，使用本节列出的默认技术额度。

| 实例 | 冻结A09 | A10关闭 | 基模式 | 完整模式 |
| --- | ---: | ---: | ---: | ---: |
| C101／100客户 | 0.952秒 | 0.960秒 | 0.670秒 | 0.698秒 |
| C201／100客户 | 11.025秒 | 10.737秒 | 13.928秒 | 13.683秒 |
| R101／100客户 | 1.736秒 | 1.814秒 | 2.481秒 | 2.422秒 |
| RC101／20客户 | 0.248秒 | 0.255秒 | 0.253秒 | 0.254秒 |
| RC101／100客户 | 29秒未完成 | 29秒未完成 | 29秒未完成 | 29秒未完成 |
| RC101／20客户＋3外部起点 | 15.862秒 | 15.731秒 | 14.806秒 | 15.267秒 |

共24次：20次最优、4次超时，24份整数方案独立核查通过；共同完成目标无冲突。五组共同完成实例的冻结/关闭版本全部16项搜索工作计数一致；RC101／100因时间截止的执行前缀不同，不能要求节点数相同。

**实际复用率仍低。** 性能批次完整模式340次克隆尝试中仅4次成功、336次回退；两个开启模式共686次基恢复尝试均被保守拒绝。完整模式四次清理各删除1000列。专项测试已证实基恢复能够真实执行，但这批代表例不能宣传“继承父基带来提速”。ng正分支新增行、子分支删除父基本列会拒绝旧基；单槽缓存也不保证best-bound调度后仍命中父模型。当前没有逐次细分全部拒绝原因，不把这些解释写成精确占比。

**C101改善不能归因于父模型继承。** 它在根完成，没有父模型可用；关闭/基/完整模式CG轮数为148/113/114，显式LP算法改变了后续供列路径。R101则由13节点、198轮CG增至17节点、238或334轮，结果相同但耗时增加。

**C201的LP迭代减少不等于变快。** 关闭/基/完整模式simplex迭代为144473/54530/56422，但solver优化时间为7.539/10.691/10.292秒；整个LP流程为7.988/11.129/10.714秒。关闭模式模型准备仅约0.00037秒、加列约0.336秒，不能把该例主要瓶颈称为重复建模。

多起点例关闭311节点/3257轮CG，两个开启模式均269节点/3011轮；完整模式仅克隆一次，模型准备约0.136秒，高于基模式0.076秒。此次轻微提速是单次结果，不外推所有多起点或动态场景。

RC101／100四组均有已核查UB=3677.5；关闭/基/完整模式截止时LB约1613.668/1615.367/1616.074，均未证最优。下界改善不记作求解成功，也不能由短时未完成实验推断最终提速比例。

审计文件：`validation-01/audit-20261201T104042333162Z.json`、`performance-01/audit-20261201T104651476253Z.json`；细分工作量在 `findings-20261201T104748162708Z.json`。629个当前源码、804个冻结项及4193个保护文件（原版2507）均核对一致。额外离线汇总曾遇到GBK日志解码错误，已保留错误记录并只修读取方式；不涉及求解或测试失败，没有重跑并挑选较快成绩。

本轮没有重新运行原版速度实验，原固定基准未改；以上是A10增量消融，不是新的原版对标结论。下一步先审阅这些限制，再单独决定是否冻结平台进入混合割/历史复用；不自动扩成多槽模型缓存、激进基修复或启用其他组件。

## 8. 当前边界

- 单模型缓存不保证每个兄弟节点命中，基兼容检查也可能拒绝；这是设计内冷回退。
- 清理不回收阶段路线库，也不提高原100000条路线库上限；因此不能把模型变小理解为所有内存或资源额度都会降低。
- 没有跨阶段热启动、全部排队模型持久化、激进基修复或新的路线域限制。
- 清理可能引起路线重新生成，dual simplex可能改变退化LP的解序列；速度未必更快。
- 有效整数见证及独立标量界按原流程保留；未闭合或超时不能借父证据冒充完成，动态阶段超时仍不派车。
- 未重跑全Debug/ASAN、原版C204/R204长回归或全55例；未逐项注入CPLEX内部API/内存分配失败，也未宣称真实solver超时边界均已覆盖。上述测试是覆盖范围内的证据，不是所有输入的数学证明。
