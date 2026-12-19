# DVRP 活动割管理（A02）

> 状态：已完成（生产接线、回归及代表对照；不宣称普遍提速）
>
> 最后更新：2026-12-17

## 1. 解决什么

此前父割只增不减：根节点的16条lm即使在后代不再起作用，也一直占用名额。现在允许在配额已满时，退出一小批持续不活跃的割，再让既有分离器寻找适合当前节点的割。

不是增加割家族，也不是把16条改成32条。模型、定价规则和独立整数复核不变；原 `packages/` 不改。原版 `call_pricing.cpp → findNonActiveCuts()` 提供清理思路，下文的通用调度采用更保守的连续观察及独立模型重建，不复制原版行号操作。

**aligned 例外**：采用近零对偶清理，不要求先占满配额或连续观察。C（分起点）可选 `--lm-retirement union`，只在可继续分离时复查低对偶的普通 lm-SRC；决定去留后仍使用原记忆。见[并集规则与日志](DVRP当前SRC实现说明.md#12-分起点时退割可选用记忆并集复查)。

## 2. 开关与条件

```cpp
options.nodeCg.cuts.mode = CutMode::Both;
options.nodeCg.cuts.scope = CutScope::EveryNode;
options.nodeCg.cuts.management.enabled = true;
```

`management.enabled` 默认true，仅在cuts开启范围内生效；设false对照只增不减流程。没有新增生产CLI；cuts本身默认仍Off。

退出必须同时满足：

- 当前是EXACT已闭合的Cost LP，人工量为零，不是任意一次RMP。
- 连续至少两次有效观察中，`abs(dual) <= 1e-9` 且 `rhs - lhs > 1e-6`。
- 所属启用割族配额已满，节点仍有加割轮次、更新额度和工作预算。

每节点最多一次退出批次、最多四条；按不活跃次数、松弛量、CutId排序。RCC/lm配额32/16、加割批次3、共同工作预算200万不变，检查也计入预算。

紧约束即使dual为零也不退出；rhs为0的lm-1SRC通常因此保留。退出是启发式调度，不证明该割永远无用，也不保证整体更快。

RootOnly子节点保留父割、不管理活动记录；EveryNode允许后代清理。显式 `manualRccSets` 不自动删除。RF+cuts仍拒绝。

## 3. 结合方法看执行顺序

### 3.1 `solveNode`：先得到可信LP

按原方式完成Phase-I/II、定价和必要ng加强。EXACT结束且界核查通过，才在既有 `nextCuts` 前调用 `NodeCgDetail::manageCuts`。根和受限节点共用这条链路。

### 3.2 `manageCuts`：观察并提出退出方案

输入是阶段会话、当前LP及列、选项、截止时间、父活动记录。先核对阶段、模型世代、分支、ng、割指针/版本和dual，再按当前路线计算每条割的松弛量。严格零权重不参与系数求和；微小非零和容差内带符号权重仍计入。

`CutActivityState` 保存割快照、每个CutId的连续不活跃次数及来源stamp/context/modelRevision。同一个LP不能重复计数。定义或记忆变了重新累计，不继承旧定义的年龄。

例如父节点余量0.5、dual=0，记一次；子节点重求后余量0.2、dual=0，记第二次，满配额时有资格退出。若第二次变成紧约束，次数清零。

### 3.3 `removeCuts`：生成新快照

按CutId复制保留项，生成 `revision+1` 的新不可变 `CutState`。保留项不重新编号；全部删除也返回带新版本的空对象。未知/重复ID、外来阶段及版本溢出拒绝。

它不执行CPLEX删行，不修改父对象。以后分离器再次发现同一基集，可以用新CutId重新加入；没有永久黑名单。

### 3.4 `solveNode → rebuild`：发布并重新求证

先完成路线复制、日志准备等可能失败的操作。实际发布时清空旧snapshot/闭合状态，再更新割快照和退出统计，随后重建本节点RMP、重新Phase-I/II及EXACT。

旧dual、列系数、定价最小值和闭合证明失效。桶拓扑仍可按原缓存规则复用，标签和割成本重新计算。合法整数见证及整数问题的历史标量下界保留。

再次闭合后，原 `nextCuts` 可使用空出的名额找新割；提交核查通过后再重建。退出不保证一定找到替代割，预算不会重发。

### 3.5 `BpController`：继承与隔离

父割只读共享，活动记录按值复制到两个子节点。左节点观察、退割或扩大记忆，不影响右节点。排队节点不持有LP模型；下个动态阶段创建新会话，不跨阶段复用。

## 4. 为什么不破坏正确性

删除有效割只放宽当前LP，不排除原整数可行解。新LP重新定价后得到新的合法界；选择哪条退出只影响效率。

底层删除接口不能假设新LP值单调上升：三客户压力测试主动删除3SRC后，全集LP从40降为30，整数最优仍为40。这是接口测试，不是自动策略会删除紧约束。原来的40仍是整数问题下界，却不能称为新LP的下界或闭合证明。因此历史标量界与当前snapshot证据分开保存。

检查中断不发布半份活动记录。正式换状态后重求中断，返回未完成，不回用旧闭合结论。合法整数见证保留，但动态阶段超时仍不派车。

## 5. 文件与输出

调用位置见[生产割调度](DVRP生产割调度流程与方法导读.md)。

跟读源码：[活动判断](../../../packages_dvrp/application/dvrp/src/column_generation/src/node_refinement.cpp)、[节点发布与重建](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp)、[快照删除](../../../packages_dvrp/application/dvrp/src/cuts/src/cut_controller.cpp)、[父子继承](../../../packages_dvrp/application/dvrp/src/branch_and_price/src/bp_controller.cpp)。

| 应用src位置 | 职责 |
| --- | --- |
| `stage/optimization_data.hpp`、`node/node_state.hpp` | 活动记录及节点所有权 |
| `cuts/cut_controller` | 不可变删除和空版本状态 |
| `column_generation/root_cg_controller`、`node_refinement` | 配置、观察、提案、发布、重建 |
| `branch_and_price/bp_controller`、`simulation/simulation_controller` | 子节点值复制及统计日志 |

`managementObservations` 为实际观察次数，`managementWork/Seconds` 为开销；`retirementPasses`、`retiredRcc/Lm` 仅统计已发布的退出。`RootCgIteration.retiredCutIds` 定位具体ID。树级统计是累计量，`active` 是活动数峰值，不是最终割数。管理工作和时间也包含在总割工作/时间里，不重复相加。

## 6. 验证与性能

本轮实际重建并运行：全功能Release **304/304**；Debug相关 **64/64**；无solver Release **35/35**。新增五组也在独立构建中分别通过Release、Debug各5/5，不与304/64相加。

新增 `test/cuts/cut_activity_test.cpp`：删除、观察、隔离、集成、限制五组；包括独立全集LP/MIP、四弧×两后端×ng×双向重建、删除全部后重定价、新ID重新加入、记忆变化、逐工作检查点中断及保留见证/整数界。

专项包含32种真实受限CG重建配置（实际退出64条割），16个固定随机小阶段共256次BP与独立全集MIP对照，以及45个工作预算前缀的原子中断检查。小例验证覆盖不等于对所有输入的数学证明。

重跑命令（PowerShell；CMake/CTest需在PATH中）：

```powershell
cmake --build build/a01-incumbent-20261129/compile --config Release
ctest --test-dir build/a01-incumbent-20261129/compile -C Release --output-on-failure -j 2
cmake --build build/a01-incumbent-20261129/compile --config Debug
ctest --test-dir build/a01-incumbent-20261129/compile -C Debug -R '^dvrp_(cut_(activity|cg|bp)_|cg_incumbent_|simulation_|ng_solver_|bidirectional_solver_)' --output-on-failure -j 2
cmake --build build/a01-incumbent-20261129/no-solver --config Release
ctest --test-dir build/a01-incumbent-20261129/no-solver -C Release --output-on-failure
```

目录名沿用A01构建目录，但上述是A02源码本轮重建与重跑，不是引用A01历史测试。日志在 `build/a02-cut-management-20261129/`：`build-release-02.log`、`ctest-release-console.log`、`build-debug.log`、`ctest-debug-console.log`、`build-no-solver.log`、`ctest-no-solver-console.log`。首次构建遗漏内部函数using声明已修正，失败日志保留。配置、HEAD/dirty diff和保护文件核对由 `verify_delivery.py` 生成的 `validation.json` 及时间戳证据目录记录。

本轮未重跑完整Debug、ASAN、独立BUILD_TESTING=OFF生产构建及原版C204/R204长回归；不将历史通过数当作本轮验证。原版采用文件一致性保护。

## 7. 代表实例对照

2026-11-29—30串行完成12次：三个完整Solomon100静态实例、每配置一次。CPLEX单线程、无已知上界、双向桶图/ng8/分层定价/全树both、400万标签；RC101外部300秒、其余外部30秒，内部各少1秒，6GiB保护。32条只做隔离控制，不改默认。

| 实例 | 冻结A01 | 新版关闭管理/16 | 新版开启管理/16 | 新版关闭管理/32 |
| --- | --- | --- | --- | --- |
| C101 | 1.321秒，最优 | 1.451秒，最优 | 1.040秒，最优 | 1.029秒，最优 |
| R101 | 1.793秒，最优 | 1.779秒，最优 | 1.784秒，最优 | 2.803秒，最优 |
| RC101 | 299.104秒，超时有解 | 299.100秒，超时有解 | 163.067秒，最优 | 79.446秒，最优 |

10次最优、2次内部超时；12份整数方案独立核查通过。三例上界分别为827.3、1637.7、1619.8；两次RC101超时的下界分别1619.1476、1619.4654，不称为最优。

RC101开启管理后实际执行60个节点退出批次，共退出88条lm、0条RCC；管理本身0.468秒，总工作7667665是全树累计，不是单节点突破200万额度。节点数为369，关闭管理16条为879且未结束；CG轮数5570对10170，EXACT29.643对44.561秒，割处理37.059对79.682秒。各组根LP均1597.7443，因此该例收益发生在后代搜索，不是增强了根割。

R101开启管理观察14次、无符合条件的退出，工作约0.003秒，搜索节点与耗时基本不变。C101未执行活动检查，约1秒的墙钟差异不能归因于清理。32条控制在RC101更快，在R101更慢（13→17节点）；本轮不据此调整默认。首个整数见证时间不等于最优成本首次出现；完整CG总秒数未单列，不能把有重叠的计时相加伪造它。

本轮HEAD为`e89da20`加未提交工作区；A01基准是预先核验、冻结的程序，不是HEAD源码重建。冻结程序哈希、实际命令/输入/配置和日志在 `build/a02-cut-management-20261129/performance-check-01/` 的 `manifest.json`、`summary.json/md`、`metrics.json/md`；准备时观测源码不是A01精确源码快照。4193个受保护文件（原版2507个）及冻结程序/输入均未变化。重跑需使用新输出目录：

```powershell
python build/a02-cut-management-20261129/run_check.py --current-exe build/a01-incumbent-20261129/compile/Release/dvrp_refactor_test.exe --cases c101,r101,rc101 --profiles before,off16,on16,off32 --repeats 1 --output performance-check-02
```

上述结果是三个代表例的单轮证据，未做全55例或大规模真实动态速度验证，也不是与Gurobi/已知上界的RouteOpt主基准同条件比较。A02机制完成不表示达到原版速度；下一步先审阅收益和限制，再单独确认A03早期供列，或冻结平台推进混合割/历史复用。不自动commit/push。
