# DVRP 自动 RCC 分离模块

> 状态：已完成（C1自动分离及提交接口；生产调度另见C3）
>
> 最后更新：2026-11-18；冻结基线：`e26e5a5`，本轮未 commit/push。

## 1. 本次增加什么

C0 要由调用者提供客户集合；C1 可以从当前 LP 自动寻找违反 RCC 的集合，复核后生成新割快照，再交给原节点求解器重新列生成。三客户验收例由无割 LP=30 提高到 LP=40。

**本模块提供分离与提交接口，不自行启动生产BPC。** 当前由[C3生产调度](DVRP生产割调度模块.md)决定何时找割、轮数及父子继承；[C2模块](DVRP节点记忆lm-SRC模块.md)提供lm-SRC。RF不扩展，无新CLI参数，默认cuts仍关闭。本页测试数量为C1检查点记录。

稳定接口见[设计12第10节](../设计/M1-标准BP-DVRP/12-割平面文件与接口.md)，逐方法解释见[导读](DVRP自动RCC分离流程与方法导读.md)。完整已实现边界合入[C3说明](DVRP生产割调度模块.md)，不保留平行需求。

## 2. 接口与调用者职责

| 方法 | 输入 | 返回及副作用 |
| --- | --- | --- |
| `separateRccCuts` | 共享 StageData、Cost LP、对应列快照、选项、预算 | 候选批次及状态；不修改模型或节点 |
| `StageSolveSession::withSeparatedRccCuts` | 批次、仍匹配的 LP/列、预算 | 新不可变 CutState；分配不复用的 CutId，不修改旧快照 |
| `DVRP_NodeSolver::solve`（已有） | 携带新 cuts、原路线 ID 和 ng 的 NodeState | 重新 Phase-I/II、定价并返回新的 LP 结果 |

调用者应在节点 LP 已闭合后尝试分离。接口要求人工量为零的已验证 Cost LP；Phase-I、错位列、无效覆盖/起点等式或不同域的快照会被拒绝。

批次绑定实际 StageData、旧 cuts/ng 对象、模型世代/版本、分支上下文、LP 权重及列内容。节点或 LP 已变化时，不能把旧批次继续提交；必须重新分离。即使编号相同，不同数据对象也不能混用。

一次调用的示意顺序：

```text
节点 CG 闭合
  → separateRccCuts(session.data(), lp, columns, options, budget)
  → Complete 且候选非空
  → session.withSeparatedRccCuts(batch, lp, columns, budget)
  → 将返回的 cuts、当前 ng、路线 ID 放入新的 NodeState
  → 在原总截止时间内再次调用 NodeSolver
```

不能把新 cuts 配上旧 LP 就宣称已闭合，也不能重新计一份完整总时限。旧的有效标量下界可保留，旧 dual 和闭合证明不可复用。

## 3. 分离和数值规则

- 所有起点及返回节点只在分离图上合为虚拟车场；原模型的起点身份、剩余容量、出发时间和外部等式不变。
- 单客户路线在虚拟车场边贡献 `2λ`；外部空路线不产生边；ng 连接重复经过几次就贡献几次。不能使用分支模块的去重流量。
- CVRPSEP 只提供客户集合。RHS 重新由原需求与标准容量 Q 计算，违反量重新扫描全部原始 LP 权重，不使用库的 RHS 或 `IntegerAndFeasible` 作证明。
- solver 容差允许的极小负 λ，只在候选图中投影到 0；最终违反量仍用原始 λ。明显负值拒绝，投影使客户度数偏差超过库容差时安全跳过，绝不改写 LP。
- 候选规范化、去重，按真实违反量和客户集合稳定排序；已有割不重复新增。启发式不保证找到全部违反割。
- 零需求、超过库保守范围或自环输入安全跳过该分离器；手工 RCC 和原求解不因此失效。目前支持 1–1000 个客户、正整数需求、容量及总需求不超过 `10^9`。

默认每次最多请求32条候选、提交8条、活动RCC总量32条；工作检查额度200万、库分配有效载荷64MiB。预算只限制工作，不删除旧割或改变数学模型。库内存额度不等于整个进程的内存上限。

## 4. 中断与文件边界

CVRPSEP 的 RCC 依赖副本位于 `packages_dvrp/external/cvrpsep/`，独立 target 为 `dvrp_cvrpsep`。实际复制清单、原文件哈希和许可见其 `README.DVRP.md`、`License.txt`；没有修改或链接原版 `packages/` 的库。

副本所有可执行 for/while 条件，以及最大流的向后跳转，均检查调用者预算。调用级内存登记负责异常清理；排序改用固定线程局部数组，避免与统一释放冲突。时间限制是协作式，不是操作系统硬实时保证。

| 状态 | 调用者应如何理解 |
| --- | --- |
| Complete | 本轮候选查找完成，可能为空；不代表没有其他割或已整数最优 |
| Skipped | 库不支持当前输入；保留已有模型，不伪造候选 |
| SoftLimit | 本轮找割额度耗尽，整批候选丢弃 |
| TimeLimit / ResourceLimit | 总截止或内存失败；不得当作正常完成继续派车 |
| Error | 输入/版本或库内部异常，需报告原因 |

本轮未新增自主生产 cpp/hpp，扩展既有 RCC、cut_controller、cut_data 和 node_state；第三方增加12对源码/头文件、调用保护头/实现及独立构建/许可文件。测试新增 `cut_separation_test.cpp`，扩展原 `cut_cg_test.cpp`。默认 reader 不构建或链接 CVRPSEP。

## 5. 验证与复现

追加[速度测试](../结果/DVRP自动RCC速度测试结果.md)：172次无割/RCC根LP对照，167闭合、3超时、2标签上限，213份快照独立核查。部分下界提高，但重新列生成增加根耗时；RC201/50的收益与动态ng重叠。不代表带割完整BP已接线或已提速。

本轮 Windows/MSVC 19.44、CPLEX 22.1、C++20，不使用已知上界。实际构建矩阵：

| 配置 | 实际结果 |
| --- | --- |
| 全功能 Release / Debug | 各244/244，包含原237项实际重跑 |
| 默认无solver reader/动态配置 | 26/26，包含434个实例读取 |
| 无solver算法 Release / MSVC ASAN | 各96/96 |
| solver应用路径 ASAN | 10/10；不覆盖闭源CPLEX内部 |
| `BUILD_TESTING=OFF` 独立生产CLI | 十种算法组合及帮助、参数、输入、不可行、限额退出码通过 |

新增正确性与故障证据：

- 新增7项CTest：投影、候选、软/硬取消、分配失败、随机分离、CG提交/版本、随机受限CG。
- 种子20261118：100组候选输入，298条候选逐条独立重算；另有100客户图测试，无路线穷举。
- 种子20261119：80个随机阶段＋20个定向容量缺口阶段，最多5客户/3外部起点。每阶段四弧策略×普通/桶图×ng开/关，共1600个配置，444批实际提交、208次安全跳过，共2044次节点CG。每次与同域同割全集LP对照；无分支有效下界另与原始全集整数MIP比较。
- 3595个工作前缀取消、248个库分配点失败、11728个库检查点硬取消，检查整批丢弃、清理与重试。ASAN覆盖DVRP及第三方副本，不覆盖闭源CPLEX。
- 固定小例覆盖LP30→40、外部空路线、非连续客户ID/起点key同值、ng重复连接、过期批次、人工量未清、提交截止及微负权重。

复现新增专项：

```powershell
cmake -S packages_dvrp/application/dvrp -B build/dvrp-c1 -G "Visual Studio 17 2022" -A x64 -DDVRP_BUILD_PRICING_TESTS=ON -DDVRP_BUILD_ROOT_CG_TESTS=ON -DCPLEX_ROOT="D:/Applications/Development Tools/CPLEX_Studio221/cplex"
cmake --build build/dvrp-c1 --config Release
ctest --test-dir build/dvrp-c1 -C Release -R '^dvrp_cut_' --output-on-failure
```

完整配置/命令与本地日志在 `build/cuts-c1-20261118/validate.ps1`、`*-tests.log` 和各构建的 `Testing/Temporary/LastTest.log`；最终全量结果为 `full-{Release,Debug}-tests.log`、`final-asan-tests.log`、`final-nosolver-tests.log`。CLI命令/日志为 `production-cli.ps1/.log`。build不提交，测试源码和以上命令可复现。排序跨调用工作区与新增统一释放的冲突、随机微负λ问题已转成重复调用ASAN、逐前缀和固定数值回归，不靠修改期望目标值处理；前者是本次副本生命周期适配问题，不是对原库原有生命周期的缺陷结论。

原版C204不带-u得到588.1且3条路线独立复核通过；R204在180秒外部截止未完成，不能记作全部通过。日志见 `original-regression/results.jsonl` 及同目录实例日志。原版运行资源复制到build，6328个原版/Java/实例受保护文件前后哈希一致（`protect.ps1`、`protected.json`）；并行构建期间的回归时间不作为速度结论。

## 6. 下一步

C2提供节点记忆lm-1SRC/3SRC，C3统一接线根/全树及动态执行。最新状态和整体速度见[C3报告](../结果/DVRP生产割调度验证与速度结果.md)；C1本身不提供完整BPC提速结论，不改变默认开关。
