# RouteOpt 原版 CPLEX 最终 MIP 状态处理

> 状态：已完成（CPLEX 专项修复通过；R204 限时未完成风险保留）
>
> 最后更新：2026-11-27；最终MIP修复前基线：`4b5b580`。

本文第1—5节保留2026-11-15最终MIP修复的证据；第6节另记录2026-11-27用户授权的分支读行修复。两者是不同的CPLEX接口问题，不混用测试结论。

## 1. 修复范围

本次经用户明确授权修改原 `packages/`，不是 DVRP 算法改动。只处理枚举后最终 MIP 的状态、整数解读取和节点终结；保留原模型、cutoff、距离、动态 ng、cuts、求解参数和 CLI。`packages_dvrp/`、Java 和实例不变。DVRP 成果已先单独提交并推送；本修复另作独立提交。

原错误：CPLEX 返回 MIP 最优状态 **101** 和成本 **1261.8**，应用却以 LP 最优状态 **1** 判断，未读取新解。节点已提前结束，空树随后把下界设为旧上界 **1262.2**。因果诊断保留在 [ng 报告 6.5](../结果/DVRP动态ng-route验证与速度结果.md#65-rc201100异常原因最终mip状态码误判)。

LP 的 `SOLVER_OPTIMAL` 没改。CPLEX 官方明确区分 101（证明最优）与 102（在 MIP gap 容差内停止）。[IBM 状态说明](https://www.ibm.com/docs/en/icos/22.1.1?topic=api-cpxmip-optimal)

## 2. 按实际方法理解流程

```text
callCutting
  → terminateByMIP：加入所有剩余枚举列
  → BbNode::solveMIP：设置 binary/cutoff，调用 CPLEX；不提前结束节点
  → Solver::getMipResult：读取本次 MIP 状态、解存在性、目标和下界
  → 读取 X、检查有限值/整数性/路线容量及时间窗，更新 UB
  → cplexMipProvesNoImprovement：判断是否已有终结证明
      ├─ 有：设置 node.if_terminate=true，交还原搜索树
      └─ 无：输出状态及已有整数路线，非零退出，不输出最终最优结果
```

### 2.1 谁负责什么

| 文件/方法 | 输入 → 输出及责任 |
| --- | --- |
| [cplex_mip_result.hpp](../../../packages/common/solver_interface/include/cplex_mip_result.hpp) | 原始整数状态码 → 类别；结果快照＋复核标志＋UB/目标精度 → 能否终结。纯判断，不调用求解器、不修改树 |
| [Solver::getMipResult](../../../packages/common/solver_interface/src/solver_cplex.cpp) | 当前 CPLEX 模型 → `CplexMipResult`。先确认状态允许取解且解池非空，才读目标；缺失/无穷下界不变成 0 |
| [solver.hpp](../../../packages/common/solver_interface/include/solver.hpp) | 只在 CPLEX 编译分支声明新接口；原 `getStatus` 及 LP 调用保持不变 |
| [solve_mip.cpp](../../../packages/application/cvrp/src/main/src/solve_mip.cpp) | 模型 → 原始结果 → 原 `checkSolutionFeasibility` / `updateIntegerSolution` → UB/路线/节点终结标志 |

模型仍由原 `BbNode` 持有，solver 环境所有权不变。结果快照不保存模型指针或跨求解证明。没有新增生产 `.cpp`，只新增一个生产 `.hpp`，修改三个已有生产文件。

### 2.2 为什么必须先取解再终结

以 RC201 为例：调用前 `UB=1262.2`。CPLEX 求出 `1261.8` 后，新接口返回 `rawStatus=101`、`hasIncumbent=true`、`objective=1261.8`。

上层读取路线变量，先检查非有限数、取值范围、路线资源，再按原整数检查更新 `UB=1261.8` 和路线集合。只有这些步骤完成后才设置终结标志。即使解没有改善 UB，也检查其路线资源，避免原 `updateIntegerSolution` 在非改善分支跳过资源检查。

若收到“超时但已有成本 1261.8 的解”，合法解仍被保存，但**有解不等于已证最优**。程序输出 `MIP_INCOMPLETE`、已有路线和错误信息，退出码 1；不让 BBT 把该节点当作已完成。未知状态、数值不可信状态和非法解同样不能进入正常最优输出。

## 3. 不同状态如何处理

| 状态 | 取解 | 结束节点 |
| --- | --- | --- |
| 101：严格 MIP 最优 | 必须读取并通过原检查 | 是；缺解或复核失败不允许 |
| 102：容差最优 | 有解且通过原检查 | 还须有效下界及目标网格证明；不是直接接受 102 |
| 103：不可行或 cutoff 排除全部解 | 不调用解读取 | 当前完整剩余模型无改善解，可以结束；不称整个问题不可行 |
| 时间/节点/内存/解数量限制、用户中止等 | 状态允许且确有解才读取 | 本版保守停止，不冒充证明、不恢复搜索 |
| LP 状态 1、未知状态、数值不可行、无界、feasopt/populate 专属状态 | 不当成本接口的有效 MIP 解 | 不允许 |

### 3.1 102 的判断依据

保持原目标精度：CVRP 的步长 `s=1`，当前 VRPTW 的步长 `s=0.1`。若 MIP 有有效下界 `L`，则目标网格上的下界为：

```text
roundedBound = ceil((L - TOLERANCE) / s) * s
```

当 `roundedBound >= 当前UB - TOLERANCE` 时，才可证明没有更好的网格目标。还会拒绝缺失、NaN、无穷及高于已获解目标的矛盾下界。

例如 UB=1261.8：L=1261.71 可提升到 1261.8；L=1261.70 不行，因为 1261.7 仍可能实现。减去容差，避免浮点微差把真正的 1261.7 错误向上取整。

此证明沿用原版“所有可改善路线已经枚举并加入模型”和“cutoff 不排除网格上更好的解”的前提，**不能用于未完成定价的 RMP**。CPLEX 的 `getbestobjval` 对普通 `mipopt` 提供最优目标的界；cutoff 无可行解可返回不可行状态。[IBM 下界接口](https://www.ibm.com/docs/en/icos/22.1.1?topic=g-cpxxgetbestobjval-cpxgetbestobjval)、[cutoff 语义](https://www.ibm.com/docs/en/icos/22.1.2?topic=parameters-upper-cutoff)

## 4. 测试与复现

独立测试目录：[`packages/common/solver_interface/test/`](../../../packages/common/solver_interface/test/)。

- `cplex_mip_result_test.cpp`：状态分类、证明边界及实际小 LP/MIP、不可行、cutoff、真实零秒时限与重复创建/释放。
- `final_mip_flow_test.cpp`＋`doubles/` 两个测试头文件：直接编译生产 `solve_mip.cpp`，用测试替身控制状态和复核结果，验证取解顺序、UB 更新、节点终结和失败停止。**替身不是路线可行性 oracle，也不宣称触发真实 solver 故障。**
- `run_static_regression.py`：独立读取 Solomon 七列，使用整数十分之一距离、时间传播和客户计数核查生产程序路线；不调用生产校验或 DVRP oracle。原实例不改，命令不传 `-u`。

```powershell
cmake -S packages/common/solver_interface/test -B build/routeopt-cplex-fix/tests "-DCPLEX_ROOT=D:/Applications/Development Tools/CPLEX_Studio221/cplex"
cmake --build build/routeopt-cplex-fix/tests --config Release
ctest --test-dir build/routeopt-cplex-fix/tests -C Release --output-on-failure
cmake --build build/routeopt-cplex-fix/tests --config Debug
ctest --test-dir build/routeopt-cplex-fix/tests -C Debug --output-on-failure
cmake --build packages/application/cvrp/build --config Release
python packages/common/solver_interface/test/run_static_regression.py --output build/routeopt-cplex-fix/rerun
```

最后一条要求输出目录尚不存在。实际证据位于 `build/routeopt-cplex-fix/`，原始日志和二进制不提交。

当前已验证：原版 Release 主程序构建成功；专项 Release/Debug 各 9/9；DVRP ng/状态相关回归 17/17（15.32 秒），未重跑全部 216 项。实际零秒模型返回 107、有整数解，验证其不能直接终结；无解时限及其他限制的控制流由确定性测试覆盖，不宣称已经实际触发所有 CPLEX 中断。

静态回归使用本机既有 Release 配置：MSVC 19.44、CPLEX 22.1、单线程、`LABEL_ASSIGN_OVERRIDE=320000`、原 VRPTW SINGLE_RESOURCE、原动态 ng/L2B 配置，不传 `-u`。没有调整算法参数。输入为 `reference/instance/solomon-100/In/` 的完整七列文件，工作目录为 `packages/application/cvrp/`（保留模型资源相对路径）。这是正确性回归，不是充分重复的性能对标。

| 实例/运行 | 程序目标与下界 | 程序时间 / 墙钟秒 | 结果 |
| --- | --- | --- | --- |
| RC201/100，第 1 次 | 1261.8 / 1261.8 | 14.9 / 15.32 | 最终 MIP 状态 101，9 条路线独立复核通过 |
| RC201/100，第 2 次 | 1261.8 / 1261.8 | 15.0 / 15.16 | 再次由最终 MIP 更新，9 条路线独立复核通过 |
| C204/100 | 588.1 / 588.1 | 126.6 / 126.68 | 3 条路线独立复核通过 |
| R204/100 | 未输出最终解/界 | 外部 180 秒截止，墙钟 180.21 | 仍在定价，未到最终 MIP；未完成，不计通过 |

数据和证据：`regression/results.json` 保存全部路线、状态和核查结果；`regression/metadata.json` 保存实际命令、输入和二进制哈希；同目录有每次 stdout/stderr。专项日志为 `ctest-release.log`、`ctest-debug.log`，DVRP 回归为 `dvrp-regression.log`。

前后核查的 4,266 个已有文件中仅 `solve_mip.cpp`、`solver.hpp`、`solver_cplex.cpp` 三个授权原版文件变化；其余 4,263 个（含 DVRP、Java、原始实例）哈希不变。新增头文件和测试单列在本次提交，不伪称原版全树哈希不变。核查记录为 `protected-before.json`、`protected-check.json`。

## 5. 限制与后续使用

- 这是本机原版 **CPLEX 最终 MIP 路径**修复，不是对 RouteOpt 全部算法/后端正确性的证明。
- Gurobi/MindOpt 预处理路径保留原行为，本轮没有运行验证，也未审计它们的全部非最优状态。
- 未完成最终 MIP 的处理是安全停止，不是可恢复 checkpoint；不会把二进制模型直接交回 LP 重优化。退出时由进程释放资源。
- 不改变全局计时架构，不保证旧程序在所有长调用中立即响应总时限；R204 仍使用外部硬截止。
- 旧版 1262.2 的最优声明已被推翻，不应继续用作 RC201 的正确性或耗时基准。历史诊断日志保留原样，不覆盖它们。

## 6. 枚举后分支读取约束的容量修复（2026-11-27）

### 6.1 范围与实际方法

`routeopt-baseline-02` 的 R202 在枚举后分支退出，错误来自第二次 `getConstraints`，CPLEX返回1810，没有最终解块；不能把中间UB当最终核查结果。上游初始`4c69d04`和在线核对的`main/c3f943f`均有此缺陷，本地CPLEX编译适配没有引入它。

生产只修改 [call_branching.hpp](../../../packages/application/cvrp/src/main/include/call_branching.hpp) 中的 `BbNode::obtainColIdxNotAllowByEdge`：首次和第二次单行读取前均将 `nz` 设置为真实数组容量 `num_col`。

```text
枚举后的正向分支 → obtainColIdxNotAllowByEdge(edge)
  → obtainBrcMap：取得已有的边—列关系（未修改）
  → getNumCol：确定当前模型列数，创建本地索引/系数数组
  → 每次 getConstraints 前重设 nz=num_col
  → 将实际读出的两行非零列号取并集，再排除使用该边的列
  → 返回需删除的列号；原下游分支/删列流程不变
```

输入仍是节点模型和边，输出仍是列号集合。模型由节点持有，数组只在本次方法调用内存在，不改变接口、LP系数、分支含义、ng、cuts、预算或CLI。DVRP、Java和实例不修改。

CPLEX封装的`nz`是输入/输出复用：调用前为可用容量，调用后为实际非零数。假设数组能装5项，第一行读出2项，则下一次仍必须传容量5，不能沿用2。即使第一次初始化正确，只漏掉第二次重设仍会失败。每次仅读一行，非零项最多为`num_col`，因此该容量足够；Gurobi只将此参数用作输出，本轮没有修改后端封装。

### 6.2 专项测试与复现

新增 [cplex_branch_rows_test.cpp](../../../packages/common/solver_interface/test/cplex_branch_rows_test.cpp)，扩展同目录CMake。CMake从生产头文件提取**真实方法原文**到构建目录编译，避免测试维护另一份修复逻辑；真实CPLEX模型有非零项数量为2、5、0、1的四行。边列映射由测试预设，`obtainBrcMap`为空替身，因此本单测不验证路径统计；完整实例负责覆盖调用链。

- 旧代码：新增6项全部失败，本轮返回1207；原R202的1810日志仍保留，不要求错误码完全相同。
- 仅初始化第一次、去掉第二次重设的隔离变异版：两项定向测试仍失败，均在第二次读取。
- 完整修复：Release/Debug各15/15通过（原9项＋新6项），包括车场、空行、读行数量增减及600次重复调用；原LP/MIP状态测试未回退。
- 基线工具37项单测实际通过；未重跑DVRP全量算法测试，不宣称审计了所有solver接口。

```powershell
cmake -S packages/common/solver_interface/test -B build/cplex-branch-rows-fix-20261127/tests "-DCPLEX_ROOT=D:/Applications/Development Tools/CPLEX_Studio221/cplex"
cmake --build build/cplex-branch-rows-fix-20261127/tests --config Release
ctest --test-dir build/cplex-branch-rows-fix-20261127/tests -C Release --output-on-failure
cmake --build build/cplex-branch-rows-fix-20261127/tests --config Debug
ctest --test-dir build/cplex-branch-rows-fix-20261127/tests -C Debug --output-on-failure
```

运行时须能找到CPLEX DLL；本轮将安装目录的`cplex/bin/x64_win64`加入子进程PATH，没有修改全局环境。

### 6.3 完整实例与基线边界

完整实例回归已在独立目录`build/cplex-branch-rows-fix-20261127/repaired/`完成。副本来自旧批次02，只替换授权生产头文件，复用相同构建参数和依赖；这是修复诊断版本，不伪装成正式批次续跑。Release、CPLEX、单线程、不带`-u`，串行运行，每例最多300秒，R204按既有约定外部180秒截止。

| 实例 | 状态 | 墙钟秒 | UB / LB | 最终路线核查 |
| --- | --- | --- | --- | --- |
| R202 | Optimal | 128.153 | 1029.6 / 1029.6 | 两套独立核查通过，与参考一致 |
| C101 | Optimal | 0.695 | 827.3 / 827.3 | 两套独立核查通过，与参考一致 |
| RC201 | Optimal | 12.703 | 1261.8 / 1261.8 | 两套独立核查通过，与参考一致 |
| C204 | Optimal | 97.967 | 588.1 / 588.1 | 两套独立核查通过，与参考一致 |
| R204 | ExternalTimeLimit | 180.304 | 无最终输出 | 未完成，无最终路线，不计通过 |

R202不再出现原批次的读行错误。已完成实例同时通过基线工具路线审计及整数十分位距离/时间传播核查；这仍是单次回归，不是三轮正式性能基线，也不构成所有实例正确性的证明。未运行Gurobi/MindOpt回归，R204既有未完成风险保留。

证据根目录为`build/cplex-branch-rows-fix-20261127/`：`old-code-tests.log`、`missing-reset-tests.log`保留修复前及缺少第二次重设的失败；`release-tests.log`、`debug-tests.log`保存专项测试；`repaired/regression-results.json`保存全部回归结果，`repaired/runs/<实例>/`保存命令和原始日志，`repaired/revision.json`、`frozen.json`保存来源和哈希。

最终`protection-result.json`核对4,382个既有源码/参考文件，只有授权的`call_branching.hpp`变化；测试CMake在该快照前已编辑，其差异另由Git审阅。旧批次01的2,698个、02的2,842个冻结/控制/日志文件均无变化，诊断副本冻结后也无变化。不将文档和新增测试排除在此次交付之外，也不宣称整个工作区无变化。

正式工具拒绝未提交的`packages/`修改是预期保护，本次没有放宽该检查。旧01/02批次的manifest、程序、日志和结果均须原样保留；修复版正式基线需要先提交，再使用新输出目录。验证结束后，用户另行授权将本修复、测试和说明单独本地提交，不push；不自动重跑56例，也不抹去旧R202失败。最终提交状态以Git为准。
