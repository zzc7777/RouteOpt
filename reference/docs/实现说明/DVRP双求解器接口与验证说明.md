# DVRP 双求解器接口与验证说明

> 状态：P0 后端接入已通过专项验证；完整性能对齐尚在进行。
>
> 最后更新：2026-12-02

## 1. 这次改变了什么

原来生产 RMP 的基、迭代数与列池整数启发式中，仍有直接调用 CPLEX 的位置。现在这些操作统一经过 `Solver`，CMake 决定连接 CPLEX 或 Gurobi。**不是更换集合划分模型，也没有更换定价、分支和动态调度算法。**

调用链变为：

```text
StageProblem → BP / 节点列生成 → RMP 或私有列池 MIP
                            → Solver 公共接口
                            → CPLEX 或 Gurobi
                            → 原有独立路线复核 → 有效见证
```

同一个构建目录只选择一个后端；CPLEX 和 Gurobi 必须使用不同构建目录。未指定后端仍默认 CPLEX，无 solver 的 reader 和算法测试不需要安装任一商业求解器。

## 2. 文件职责

下列路径相对于 `packages_dvrp/`：

| 文件 | 作用 |
| --- | --- |
| `common/solver_interface/include/solver.hpp` | 公共状态、基状态、迭代数、模型类型与环境释放接口 |
| `common/solver_interface/src/solver_cplex.cpp` | 保留 CPLEX 实现，补公共接口的对应操作 |
| `common/solver_interface/include/solver_grb.hpp`、`src/solver_grb.cpp` | 从原版复制并适配的 Gurobi 后端，保留原版权与 GPL 来源 |
| `external/cmake_modules/FindGUROBI.cmake` | 从 `GUROBI_ROOT` 或环境变量 `GUROBI_HOME` 定位依赖，不写死本机安装位置 |
| `application/dvrp/src/node/src/rmp_controller.cpp` | 用公共基状态、克隆、迭代数及 LP 类型接口，移除直接 CPX 调用 |
| `application/dvrp/src/heuristics/src/pool_mip.cpp` | 后端无关的私有列池 MIP；仍然只提供整数上界，不证明完整节点最优 |
| `application/dvrp/test/solver_backend/solver_backend_test.cpp` | 独立的手算 LP/MIP、基/克隆、行方向与错误恢复测试 |

## 3. 几个容易出错的边界

### 3.1 相同公共含义，不是相同内部数字

公共行方向固定为 `E/L/G`。Gurobi 内部用 `= / < / >`，只在适配器边界转换，读回时再转成公共形式。因此 RMP 和独立对照工具无需因后端改变系数或不等号。

公共基状态为下界、基内、上界、自由四种。Gurobi 的原始状态码与 CPLEX 不同，适配器显式转换。节点继承的是可核查的基映射，不是直接把某个后端的数组传给另一个后端。

### 3.2 “最优”“有整数解”“超时”分开判断

`getStatusInfo(isMip)` 返回终止类型及是否有原解。Gurobi 的 LP/MIP 最优状态码相同，但该方法还核查模型类型，不能把 LP 最优误称为整数最优；超时等状态还须查真实解数量。

列池 MIP 即使在自己的有限路线集合上最优，也仅返回可行上界候选。候选还须通过原有客户覆盖、外部起点选择、时间窗、容量、分支和真实成本复核。它不替代精确定价，更不能把池不可行当作完整阶段不可行。

数值 `SearchCutoff` 与路线见证仍是两个对象：给定参考值不产生派车方案；没有见证就不能报告已获得该上界。

### 3.3 模型和环境按生命周期释放

RMP 保持既有阶段共享环境、节点独占模型；缓存/克隆模型也先于环境释放。列池 MIP 与独立 oracle 使用各自环境，不覆盖活动 LP 的参数和变量。Gurobi 的待提交变量类型先完成 update 再读取，模型克隆前也完成 update。

`Solver` 本身仍是原有的原始句柄包装，不能把浅拷贝当资源所有权转移；资源所有权由不可复制的局部 owner / 阶段对象管理。本次没有大范围改写这些生命周期。RMP 与 oracle 既有析构函数无法向调用方报告所有底层释放错误；列池 owner 有失败记录。这是保留边界，不宣称已注入验证全部厂商内部故障。

## 4. 独立对照是否还独立

完整路线枚举、集合划分系数、路线物理可行性核查、独立单路径 MIP 的距离与资源传播没有改成调用生产 pricing 或生产路线校验。

但它们与生产代码共用 `Solver` 适配层。因此：

- 相同后端的“BP 与全集 MIP 一致”能检查算法/模型层，不是对 solver 适配层的完全独立证明。
- 为公共层另设手算矩阵，预期 LP=3、IP=4，并直接读回方向、系数、变量类型、基与原解；验证错误类型的状态查询不会产生整数证明。
- CPLEX/Gurobi 分开构建并运行同样的手算、RMP、全集模型、列池及 cutoff 测试，减少单一后端映射错误被共同掩盖的风险。
- LP oracle 还检查原对偶目标、检验数和互补性；整数方案另做覆盖与真实成本复核。

这仍是测试覆盖内的证据，不是对全部输入或商业求解器内部实现的数学证明。极小时限不保证真实触发 solver 超时；状态码与停止边界另有确定性测试。

## 5. 本轮实际验证

| 专项 | CPLEX | Gurobi |
| --- | --- | --- |
| 公共接口手算 LP/MIP、基/克隆、E/L/G、API 失败恢复 | 3/3 | 3/3 |
| 既有 RMP | 17/17 | 17/17 |
| RMP 模型/基继承 | 6/6 | 6/6 |
| 列池整数启发式（含外部起点、随机、动态） | 7/7 | 7/7 |
| SearchCutoff（24 组合） | 1/1 | 1/1 |
| 完整小实例集合划分工具 | 父任务冻结回归另记 | 15/15 |
| 旧 CLI 与新增 profile/cutoff 动态停止 | 9/9 | 9/9 |

另在当前 CPLEX 构建完成 19/19 组回归，包含后端三项、根割调度 `16 BP + 7 停止策略`、局部状态额度、root profile 及原 cut/rank1 预算/隔离。上表与这 19 项有重叠，不能相加当作不同测试总数。完整当前代码全套回归、Debug/ASAN 和性能配对由父任务统一验收，本表不代替它们。

持久日志与构建位置：

- `build/alignment-20261202/current-cplex/`：CPLEX Release 构建；`backend-cut-final.log` 记录最终 19 项。
- `build/alignment-20261202/backend-gurobi/`：Gurobi Release 构建；`backend-gurobi-final.log` 记录最终公共接口三项。
- `build/alignment-20261202/original-gurobi-verification.json`：原版固定基线来源和复制后 runtime hash，不是速度结果。
- 后续 P3 接线后两后端各 23/23 专项通过：`p3-cplex-validation.log`、`p3-gurobi-validation.log`，完整输出分别为 `p3-cplex-test-details.log`、`p3-gurobi-test-details.log`。包含 6 组配置、6 组双向定价、9 组 CLI、cutoff 和根割调度；与上述项目重叠，不累计为新的独立测试总数。
- P3 容量切分接线后，两后端各 35/35 专项通过：`capacity-cplex-validation.log`、`capacity-gurobi-validation.log` 及同名前缀的 `test-details.log`。新增容量组包括 5,965 次定价/72,507 份候选、30 次独立单路径 MIP/480 次标签对照、16 次全集 LP/64 次 BP、4 条三事件完整轨迹和 4 次第二阶段失败不派车检查；还实际重跑了旧双向随机与动态组。此处并非当前全部 CTest 的最终验收。

最初 CPLEX 行方向 fixture 显式创建连续类型列，导致其模型类型成为 MIP，LP API 拒绝调用；已改为生产所用的 LP 建模方式后通过，未修改最优值预期。Gurobi 接口开发中发现“建模前设置时限/绝对 gap”及“立即读回类型”需要适配，修正后重跑上述专项。失败过程不应解读为基准性能结果。

复现例（先配置对应构建目录）：

```powershell
cmake --build build/alignment-20261202/current-cplex --config Release --target dvrp_solver_backend_test
ctest --test-dir build/alignment-20261202/current-cplex -C Release -R '^dvrp_solver_backend_' --output-on-failure
```

Gurobi 使用 `-DROUTEOPT_SOLVER=GUROBI -DGUROBI_ROOT=<安装根目录>`。本机有效许可由 `GRB_LICENSE_FILE` 指向安装目录内 `bin/gurobi.lic`，已实际加载和求解；不读取、不复制、不提交许可内容。测试脚本应显式传递该环境变量，不能假设新终端自动继承。

## 6. 原版 Gurobi 基线如何复用

`test/benchmark/static_gap_baseline.py::verify_and_copy_gurobi(root,out)` 为本轮对照提供不可变运行时，不编译或修改原 `packages/`。每个资源家族核查 2,559 个冻结文件 hash、1,772 个 tag 源码文本，除 type-1 容量主资源/记忆 8 配置及隔离 `FindGUROBI` 根路径外，文本必须匹配 `routeopt-baseline-20261129`。manifest 侧文件、底层 build manifest、构建参数、程序和 DLL 均参与来源链核查。

已通过 6 个纯 Python 篡改/重复准备测试，且在本机实际完成两族 runtime 的核验和复制。返回结构与原 CPLEX 助手一致（`engines`、`frozen`）；不复制许可证，不容许存在不同文件时静默覆盖。副轨使用参考值+0.1 的标量阈值而非路线种子，必须另记，不能与 CPLEX/no-u 主轨拼接成绩。历史主要单次结果不是新三次中位数，需要重新同机配对运行。
