# DVRP 节点记忆 lm-SRC 模块

> 状态：已完成（C2 接口、定价和受限 CG；不含 C3 生产调度）
>
> 最后更新：2026-11-18；冻结对照：`757c535`。本轮未 commit/push。

## 1. 现在能做什么

C2 在现有割接口上增加节点记忆 `lm-1SRC/3SRC`：可以手工指定，也能从当前 LP 寻找违反的割、构造或扩大记忆，再由调用者重求受限列生成。普通标签和桶图共用状态、支配和回溯；四种弧分支、ng 开/关均支持，可与 RCC 同时存在。

**C2提供割与定价接口，不自行管理生产树。** 根/全树找割、父子继承及动态接线见[C3模块](DVRP生产割调度模块.md)。cuts默认关闭，RF＋cuts继续显式拒绝；reader、CLI、v4、原`packages/`和实例不变。本页的构建数量及日志保留C2检查点口径。

先读[流程与方法导读](DVRP节点记忆lm-SRC流程与方法导读.md)理解调用顺序。稳定接口见[设计12第11节](../设计/M1-标准BP-DVRP/12-割平面文件与接口.md)，有效性、rc、支配与下界见[证明附页](../设计/M1-标准BP-DVRP/12a-割平面正确性与验证.md)。

## 2. 已落地的规则

- 客户基集 C 仅允许 1 或 3 个客户，乘子为 1/2；右端分别为 0、1。记忆 M 必须包含 C，仅包含本阶段待规划客户。
- 路线按 M 外客户切段，各段 C 访问次数除以 2 向下取整后相加；ng 重复访问按次数算。起点/返回点不当客户，外部空路线系数为 0。
- 1SRC 在 elementary 列上全为 0；它用于限制部分 ng 环，不代替 ng 必要消环。
- 按原 RouteOpt 的正支撑连接寻找三元组，小阶段（不超过 5 客户）扫描全部三元组。候选启发式不保证找全。
- 按 Pecin 2017 算法2，为支撑路线成对的 C 访问保留中间客户。已有 M 只能取并集扩大；超出记忆上限则放弃本次更新，不截断记忆。
- 支撑阈值只用于找候选和构造 M。最终违反量重新使用全部原始 λ 计算，不把完整 SRC 的违反量当作有限记忆割的违反量。
- 同一基集扩大 M 保留 CutId、增加快照版本；RCC 与 lm-SRC 即使基集相同，也有各自 ID 和配额。
- RMP 沿用 C0 混合行和两阶段法，人工变量只对应等式行。割系数大于 RHS 的列不擅自删除；1SRC 右端为 0 时，由 LP 强制正系数列的权重为 0。
- 标签存 0/1 余数。进位时加入 `-cutDual` 罚值，走出 M 仅清余数；EXACT 支配补偿可能多出的一次进位。只有严格为零的 dual 可省去状态运算。

## 3. 文件与公开入口

路径均相对 `packages_dvrp/`。

| 文件/对象 | 当前职责 |
| --- | --- |
| `rank1_cuts/include/lm_src_controller.hpp`、`src/lm_src_controller.cpp` | 与 DVRP/CPLEX 无关的系数、记忆构造、候选分离 |
| `common/cuts/include/cut_data.hpp` | `LmSrcSpec`、候选、配额及 `CutDefinition` 的 C/M/乘子 |
| 应用 `src/cuts` | 原客户 ID 到局部下标、LP 快照校验、批次提交与通用系数派发 |
| 应用 `src/node` 的 `StageSolveSession` | 阶段内 CutId、不可变状态的公开入口；原 RMP 使用通用系数 |
| 应用 `src/pricing` 的 `Work/SearchWorkspace` | 扁平余数数组、扩展罚值、补偿支配；每次起点/dual/Phase 重置逻辑状态 |

手工入口 `session.withLmSrcCuts(specs, previous)` 使用**原客户 ID**；底层 Rank-1 接口使用 **1..n 局部客户下标**。两者都不使用外部起点 key 代替客户编号。

自动入口：

```text
separateLmSrcCuts(data, lp, columns, options, budget)
  → LmSrcCutBatch（只读来源快照、候选、停止原因）
session.withSeparatedLmSrcCuts(batch, lp, columns, budget)
  → 新 shared_ptr<const CutState>
node.cuts = 新状态
NodeSolver.solve(session, node, options)
  → 从 Phase-I 重建并重新定价
```

这条调用链已在C2测试中执行，C3生产调度在显式开启后调用。分离要求已验证、人工量为零的Cost LP；它本身不认证“此前定价已经闭合”，调用方负责在闭合节点上调度。

默认分离配额：候选池 256、本批最多 8 个新增/更新、活动 lm 割 16、每割记忆最多 32；违反容差 `1e-6`，正支撑阈值 `1e-8`。共享 `SeparationBudget` 默认 2,000,000 工作检查及调用方截止时间。`maxLibraryBytes` 属于 CVRPSEP，不是 lm-SRC 的内存字节预算；lm 分配失败报告 ResourceLimit。

## 4. 版本与中断

批次绑定实际 StageData、模型世代、分支、ng、CutState、Phase、λ 和列。换数字相同的阶段对象也不能复用。提交前再次检查路线、覆盖、实际违反量和配额；取消时不发布部分割状态。

更新 M 后由新模型重算全部列系数；旧 dual/定价证明拒收。基础桶拓扑可缓存，但标签余数、桶 rc 界、活动割及 dual 每轮重建。父/兄弟持有的旧快照保持不变。节点/分离中断后可重新调用；不会将未完成当成无负列或最优。

## 5. 验证证据

专项对照：独立分段 floor 系数 117,187 次、余数后缀 390,624 次、整数路线划分 60,120 次；真实标签 38,672 对支配关系及 52,332 个独立完成后缀。固定种子 `20261120` 的 100 随机小阶段（最多 5 客户、3 外部起点）产生 3,200 次精确定价对照、20,657 条候选核查；CG 另用 80 随机＋20 定向阶段，1,600 配置、356 批新增/更新、1,956 次求解与独立全集 LP 对照。整数对照仍为不使用生产 cuts 的原始 v4 全集 MIP。

覆盖 Phase-I/II、负/零/极小 dual、混合割、RHS=0、内存扩展、兄弟隔离、旧证明拒收、ng 重建、时间/标签/图限制、失败后重试。三客户 LP30 → 3SRC 后 LP40；已有 1SRC 的 M 扩大后，旧重复列由系数 0 变为 1，其 λ 由 LP 强制为 0。

| 实际构建/回归 | 结果 |
| --- | --- |
| 全功能 Release / Debug | 各 259/259；原 244 项实际重跑，新增 15 项 |
| 默认无 solver | 26/26，含 434 个生产 TXT 读取 |
| 无 solver 算法 Release / MSVC ASAN | 各 106/106 |
| solver 应用路径 ASAN | 15/15；不检查闭源 CPLEX 内部 |
| `BUILD_TESTING=OFF` 独立生产程序 | 十种组合与帮助、参数、输入、不可行和限额退出码通过 |

本机 Windows/MSVC 19.44、C++20、CPLEX Studio 22.1；单模型单线程，无已知上界。全功能开关为 `DVRP_BUILD_{REFERENCE_SOLVER,RMP_TESTS,PRICING_TESTS,ROOT_CG_TESTS,BRANCHING_TESTS,BRANCHING_CG_TESTS,BP_TESTS,BP_SOLVER_TESTS,SOLVER,SIMULATION_TESTS}=ON`。无 solver 算法开 `PRICING_TESTS/BRANCHING_TESTS/BP_TESTS`；solver ASAN 仅开 `ROOT_CG_TESTS` 并运行 `dvrp_cut_cg_*`。ASAN 编译参数为 `/fsanitize=address /Zi /EHsc`、链接 `/DEBUG`。

日志均在 `build/cuts-c2-20261118/`：`full-{Release,Debug}-tests.log`、`default-Release-tests.log`、`nosolver-Release-tests.log`、`asan-Release-tests.log`、`solver-asan-Release-tests.log`；命令脚本为 `validate.ps1` 和 `remaining-builds.ps1`，CLI 输出在 `remaining-builds.log`。第一次全量运行碰到新增后缀用例使用旧测试二进制（unknown case），重新构建后已实际重跑完整 Release/Debug；失败日志保留，未修改算法预期值。

原 C204 不带 `-u` 为 588.1，3 条路线独立核查通过。R204 首次设置 180 秒外部截止，但并行验证时实际 257.86 秒才结束，属于截止超限、未完成，不能冒充标准180秒结果；原始记录保留在 `original-regression/`，本轮未进一步定位该次外部截止超限原因。单独补测按 180 秒截止、实际墙钟 180.17 秒，仍未完成，记录在 `original-r204-serial/`；不能把原版回归一概记为通过。原版/Java/实例全目录6,328文件哈希检查见`protected-final-verify.log`；两批原版实验另各核对4,178个受保护的Git跟踪文件，`integrity.json`均无变化。本轮未进行完整带割 BP/动态速度测试。

最小复现 C2 专项（CPLEX 路径按本机配置）：

```powershell
cmake -S packages_dvrp/application/dvrp -B build/c2-check -DDVRP_BUILD_PRICING_TESTS=ON -DDVRP_BUILD_ROOT_CG_TESTS=ON "-DCPLEX_ROOT=D:/Applications/Development Tools/CPLEX_Studio221/cplex"
cmake --build build/c2-check --config Release --target dvrp_lm_src_test dvrp_cut_pricing_test dvrp_cut_cg_test
ctest --test-dir build/c2-check -C Release -R "dvrp_(lm_src_|cut_(pricing|cg)_lm)" --output-on-failure
```

## 6. 仍有限制

本轮只支持节点记忆、单位乘子、分母 2 的 1SRC/3SRC，不含高阶/弧记忆、记忆缩减、删割或模型自动回滚。增加割会增加标签状态、削弱支配，未必提速。有限测试是覆盖范围内的证据，不是全部输入的数学正确性证明；ASAN 不覆盖闭源 CPLEX 内部。原 C1 库分配故障测试已重跑，C2 未对所有 C++/solver 分配点另作穷尽故障注入，不宣称覆盖系统内存耗尽的所有行为。

生产接线和最新验证状态见[C3模块](DVRP生产割调度模块.md)及[报告](DVRP生产割调度验证与速度结果.md)。C2的定价/受限CG证据不代替整树验收，后续工作以文档首页和里程碑最新条目为准。
