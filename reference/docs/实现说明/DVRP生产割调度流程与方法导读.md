# DVRP生产割调度流程与方法导读

> 状态：已完成（对应当前生产节点循环与继承实现）
>
> 最后更新：2026-12-20

[RCC 分离](DVRP自动RCC分离流程与方法导读.md) · [节点记忆 lm-SRC](DVRP节点记忆lm-SRC流程与方法导读.md) · [历史验证](../结果/DVRP生产割调度验证与速度结果.md)。生产命令行使用 `--cuts off|rcc|lm|both`、`--cut-scope root|tree`，具体组合以[配置检查](DVRP统一求解配置与观测模块.md)为准。

`aligned` 的割调度另见[主链导读](DVRP定价主链对齐实现与导读.md#rev8-从列生成到下一次分支)。该配置启用 RCC 与 Rank-1，按分界资源选择弧记忆切换阈值，退割后重新求解。分起点记忆可在移除前[临时复查并集](DVRP当前SRC实现说明.md#12-分起点时退割可选用记忆并集复查)。下文保留通用配置的活动割管理流程。

## 1. 从哪儿进入

动态层仍然产生 `StageProblem`，把它交给 `DVRP_BpController::solve`。BP 建立本阶段唯一 `StageSolveSession`，从搜索树取一个 `NodeState`，交给 `DVRP_NodeSolver::solve`。

```text
动态阶段 → BP 搜索树 → 当前节点的 solveNode
                        ├─ Phase-I/II + L/H/EXACT 定价
                        ├─ 必要/普通 ng 加强 → 重求
                        ├─ manageCuts → 退出不活跃割 → 重求
                        └─ nextCuts → 发布新割快照 → 重求
                     → 整数恢复或分支 → 子节点继承
         → 独立复核 StageSolution → 动态执行
```

`DVRP_RootCgController::solve` 也委托同一个 `solveNode`。因此根 CG 测试与生产 BP 使用相同加割循环，不存在“测试会加割、生产却没调用”的第二套实现。

源码入口：[root_cg_controller.cpp](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp)、[bp_controller.cpp](../../../packages_dvrp/application/dvrp/src/branch_and_price/src/bp_controller.cpp)。

## 2. 节点带着什么进来

`NodeState` 是数据，不是执行算法的类。它带着累计分支、父路线ID、ng快照、割快照、活动记录和树深度。活动记录按值复制，连续观察及退出规则见[A02导读](DVRP活动割管理.md#3-结合方法看执行顺序)。

- 路线 ID 用于构建当前节点的初始列，不继承旧 LP 列号。
- `cuts` 是只读定义：客户集合、割记忆、RHS、稳定 CutId 和版本。
- `depth` 用于判定是否为根；不假设编号为 0 就一定是根。

节点在当前独立 RMP 中重建这些行。即使选择 `RootOnly`，子节点也必须保留父割；这个选项只禁止子节点继续找新割。

## 3. 为什么不是每次解 LP 后就找割

`solveNode` 先进行正常列生成。当前 RMP 是只有部分路线的模型；其中的分数解可能因为缺列而失真。因此首版只在 EXACT 已遍历完整定价域、没有需要加入的负列且界检查通过之后，尝试分离。

Phase-I 人工量仍为正时不找割。启用 ng 时，已有普通加强和必要消环先处理；如果它们改变路线域，就先重新列生成。C3 不绕过弧分支的安全条件，也不拿 1SRC 代替 ng 必要消环。

## 4. `nextCuts` 做什么

它是 [node_refinement.cpp](../../../packages_dvrp/application/dvrp/src/column_generation/src/node_refinement.cpp) 中的 `NodeCgDetail::nextCuts`，由 `root_cg_controller.cpp` 调用，不是新的公开求解器。输入是阶段会话、当前 LP、当前列、割选项、剩余截止时间和本节点统计；输出为一个新只读割快照，或“不更新”。重建与重新定价见[节点列生成](DVRP根节点列生成流程与方法导读.md)。

以 `Both` 为例：

1. 检查成功轮次、批次大小和本节点剩余工作量。
2. 为当前尝试分配额度，再调 `separateRccCuts` 或 `separateLmSrcCuts` 找候选。
3. 候选携带它对应的 LP/模型/分支/ng/割版本，不能拿另一个节点的结果提交。
4. 调 `StageSolveSession::withSeparated…Cuts`，核对[本轮不可变快照](DVRP自动RCC分离流程与方法导读.md)的身份，独立重算候选实际违反量。
5. 整批验证成功，才获得新 `CutState`。如果第一种没有候选，尝试另一种；只要提交成功，就返回给节点循环重新求解。

成功 RCC 批次之后优先尝试 lm；没有把两种 separator 的旧 LP 候选直接拼在一起提交。Both首次尝试给另一族保留剩余工作的1/4。RCC仍按自身额度的1/8预留复核；lm改为按当前列池计算提交工作上界，避免固定比例不够。未用额度仍留在节点总池，默认200万不变，也不因重求重新发放。

对启用高阶、至少4客户的lm调用，`nextCuts()`不再将全部可用量直接均分给剩余轮次。先扣规划扫描，再预留本次不可省的输入准备和最终提交成本，只有余下搜索额度均分。例如本族可用60万步、固定成本40万、还剩2轮，本次最多用50万（40万固定＋10万搜索），不是旧版30万。否则第一轮连准备都没完成，留给后续轮次的额度也发挥不了作用。只有3客户或关闭高阶时仍不作这次切分。

`estimateLmCommitWork()`一次读取列数、全部/严格非零列的访问次数、旧割行和ng分支行，同时估计提交上界和搜索前准备成本。扫描估计本身也扣工作。最终把本次额度减去提交预留后交给发现阶段；提交实际仍完整核查全部列，只省去每候选的零贡献计数。估计不修改LP，也不返回“割已验证”；时间或内存中断仍可使提交失败，总量不够时仍安全跳过。

每次尝试的`CutRoundRecord`记录`planningWork`、`discoveryLimit/discoveryWork`、`commitReserve/commitWork`，可核对“估计＋发现＋提交＝本次工作”；未使用的预留不算已消耗。记录只用于诊断，不产生下界证明。

第一族SoftLimit不再立即结束整个找割流程：未发布新状态时，另一族仍可尝试。lm返回Partial时，只含之前已完成核查和配额选择的候选，提交端仍按完整来源重新验证；提交中途软中断则不发布任何新状态。硬截止或错误仍停止，不降级为“没找到割”。

源码：[cut_controller.cpp](../../../packages_dvrp/application/dvrp/src/cuts/src/cut_controller.cpp)、[node_state.cpp](../../../packages_dvrp/application/dvrp/src/node/src/node_state.cpp)。

## 5. 一个完整例子：LP 30 变成 40

车场到三个同位置客户的距离都是 10，需求均为 1，容量为 2。一条访问两个客户的路线成本为 20。

无割 LP 可能选择 `ab、ac、bc` 各 0.5：每个客户覆盖 1，总成本 30；但不能真正派出半辆车。整数最优需要两条路线，成本 40。

- RCC 找到集合 `{a,b,c}`：内部连接总量最多为 1；当前三个双客户列各贡献 0.5，合计 1.5，违反。
- 3SRC 也能排除这一分数拼接：覆盖该三元组中两个客户的路线权重总和最多为 1。

提交后并非直接把结果改写成 40。程序保留路线序列、建立带新行的 RMP、从 Phase-I 重启、重新得到 dual，再进行完整定价。只有求解证据真的给出 40，才能将它用于节点处理。本例测试同时核查独立全集 MIP 的整数值 40。

## 6. 重建时哪些保留，哪些必须清掉

保留当前合法路线、累计分支、ng 快照、割定义，以及此前证明有效的**标量下界**。增加对整数解有效的割，不会让旧整数下界失效。

清掉当前 LP 快照、旧 dual、LP 列号对应关系和“定价闭合”结论。模型销毁后重新建立，所有列按新割重新算系数。pricing 重新绑定割，旧标签和成本界不继续使用。

特别是lm记忆扩大：CutId可以不变，但revision改变，所有列需重算。A02删除割也走同一重建路径；历史标量界仍是整数问题的合法界，但不能冒充删割后较弱LP的证明，参见[A02正确性说明](DVRP活动割管理.md#4-为什么不破坏正确性)。

## 7. 怎么传给子节点，为什么不会污染兄弟

`BpController::solve` 收到闭合结果后先执行原有整数恢复/分支。产生两个子节点时，把父节点最终 `cg.cuts` 分别放入两个 `NodeState`。

它们开始时指向同一个只读对象。左子节点找到新割，得到的是另一个对象；右子节点排队时仍持有旧对象。父路线是否继承，是另一独立选项，不影响割必须执行。

定向测试让兄弟按左、右、左及逆序反复求解，并比较同域同割的全集 LP。自动选割可能因退化 LP 支撑不同而不同，不能把不同割下的 LP 差异误诊为污染。

## 8. 中断发生在不同位置怎么办

| 发生位置 | 行为 |
| --- | --- |
| 找候选达到软额度，尚未提交 | lm可返回已验证的Partial；否则无候选。当前族未提交时尝试另一族；最终不更新则已有闭合结果仍可用于BP |
| 候选提交复核达到软额度 | 不发布新快照，仍使用旧模型 |
| 新割已提交，重求超时/标签不足/迭代耗尽 | 返回未完成；旧闭合快照已清空，只保留有效标量界 |
| 任意位置硬截止、库资源失败、不可恢复错误 | 停止当前阶段；不声称没有违反割或整数最优 |

轮次与工作计数覆盖整个节点，不因 ng、割重建或 Phase 切换重新给预算。`remaining()` 仍使用节点/阶段剩余时间；库内检查是协作式，不承诺操作系统级硬实时。

## 9. 动态层究竟改了什么

业务状态机没有变化。`DVRP_SimulationController` 只把选项传入同一个 BP，记录新增的割统计；收到可执行最优 `StageSolution` 后，仍由独立路线复核与原动态推进机制处理承诺任务、返场及距离。

下一个披露事件建立新 StageProblem、新会话、新割状态。客户集合和外部起点已变化，不能复用上一阶段的 CutId、局部客户下标或证据。

源码：[simulation_controller.cpp](../../../packages_dvrp/application/dvrp/src/simulation/src/simulation_controller.cpp)。

## 10. 如何核对这条链路

`test/cuts/cut_bp_test.cpp` 覆盖自动加割、6400 次随机 BP、实际树继承、兄弟隔离、提交后中断及动态停止；`cut_dynamic_audit.hpp` 独立重建车辆物理轨迹，不借用生产 VisitSchedule。C2 原有定价/全集 LP/支配测试仍重跑。

详细命令、通过数量与速度限制只维护在[验证报告](../结果/DVRP生产割调度验证与速度结果.md)，避免本导读变成数百行测试日志。

## 11. Solomon 56 脚本怎样调用现有算法

`test/cuts/run_solomon56.py` 是早期专用割对照脚本，分别传 `--cuts off` 或 `--cuts both`，同批续跑加 `--resume`。当前静态复测使用[夜间工具](DVRP夜间静态瓶颈批测工具.md)。早期脚本的调用方式如下：

```text
56个原始Solomon TXT
  → input_data：检查101节点，保留原7列，在build副本中追加披露时间0
  → build_program：增量构建并冻结本批程序/DLL
  → run_process：逐例调用已有performance-cuts，监控300秒截止
  → 原有BpController / NodeSolver / pricing / cut循环
  → parse_result + assess：独立核查路线、界和参考距离
  → save_summary：JSONL证据及CSV/Markdown汇总
```

例如 `--cuts off` 在C101上启动专属有向弧、普通标签、ng8，BP返回827.3及完整路线。`assess`不调用生产路线校验，而复用测试Python检查器，从原坐标/需求/时间窗独立传播，再比较输出UB。如果覆盖/时间窗/成本错误，即使日志写Optimal也不计入通过最优。

标签预算由脚本 `--max-labels`（当前默认4000000）作为 `performance-cuts` 最后一个可选参数传入；测试入口 `performance()` 校验后设置 `options.nodeCg.pricing.maxLabels`，原定价器按该值执行保护，不改变扩展/支配逻辑。输出 `SOLVE max_labels=4000000`，脚本核对实际值与请求值一致，再计入通过结果。配置、metadata和summary均记录预算，默认目录加 `labels4000000`；改预算不得续接旧批次。旧测试入口不传这个参数仍是20万，生产默认及CLI不变。

参考距离只在结果核查端使用。若求解器超时但已有合法路线且恰好等于参考值，`validated`和`benchmarkMatch`可为true，`provenOptimal`仍为false；参考表不能替BP补发闭合证明。若BP报告最优但与参考不同，保留原状态并单独标`referenceReview`，供人工检查口径/参考表/算法，不修改数学模型。

`main`负责本轮配置、输出锁、进程生命周期及续跑；当前活动子进程PID/命令写到`active.json`，结束后清除。Ctrl+C仅终止这个子进程，保留已落盘结果。`load_results`核对已完成日志指纹，续跑跳过所有已记录实例；未完成当前例重新求解。它不是求解器内部断点恢复，也不会复用中断节点的LP/标签。

改用`--cuts both`会使用不同输出目录，但仍走同一生产BP链。两轮固定输入和其余选项，只比较cuts开关，原始实例、原版RouteOpt和生产CLI均不改变。
