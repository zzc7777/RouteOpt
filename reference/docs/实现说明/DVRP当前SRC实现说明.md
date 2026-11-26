# DVRP 当前 SRC 实现说明

> 状态：已完成（含默认范围Rank-1扩展）
>
> 最后更新：2026-11-26（分离效率与软预算优化已验证；SRC数学形式不变）

本文把已有 C2 割内核和 C3 生产调度串起来，回答“当前到底怎么做”，不另建实现计划。师生讨论使用合并稿[DVRP中SRC与lm-SRC的适配与正确性](../模型和推导/DVRP中SRC与lm-SRC的适配与正确性.md)：重点是多起点适配，每节先给结论，再给必要公式与简短证明。本文单独记录实际支持范围、配置和运行流程；逐方法细节及历史测试仍分别维护在[C2导读](DVRP节点记忆lm-SRC流程与方法导读.md)和[C3导读](DVRP生产割调度流程与方法导读.md)。

## 1. 当前不是把论文所有 SRC 都搬过来

当前在lm-1SRC/3SRC之上，增加原版默认基集上限5内的全部10个大小/乘子模板。完整表和证明见[设计13](../设计/M1-标准BP-DVRP/13-默认范围Rank1扩展文件与接口.md)。C2负责系数、分离、记忆和定价，C3负责生产BP的根节点/全树加割循环；不等于已复制原版所有候选和记忆管理策略。

术语上，全1分子对应此前统一乘子形式的SRC；不同客户分子不同的模板属于更一般的客户行Rank-1割。代码沿用`LmSrc`家族名，但不能把“统一p的SRC”与全部加权模板混为一谈。加权有效性另见设计13，原有数学稿未改动。

| 项目 | 当前行为 |
| --- | --- |
| 基集 C | 1、3、4、5个本阶段待规划客户 |
| RHS | 客户分子总和除以公共分母向下取整 |
| 记忆 M | 包含C；只含本阶段客户，不含任何起点/返回节点 |
| 路线系数 | 每个记忆段加权访问和除以分母取整，再相加；ng按次数计 |
| 起点 | 所有起点的列进入同一条割行，路线身份不变；外部空路线系数0 |
| 支持组合 | 四种弧分支×普通/桶图，ng开/关；可与RCC并用 |
| 不支持 | RF＋cuts；目录外乘子/基集6以上、弧记忆、记忆MIP、已有M缩减、删割/自动回滚 |

这里“节点记忆”的节点指路径中的客户点，不是搜索树节点。lm记忆用于算割系数，ng记忆用于限制重复访问，两者不是同一份状态。

## 2. 从一个分数解走完整条调用链

假设当前节点有三条可行列：外部起点的 `ab`、`ac` 和原始起点的 `bc`，权重各0.5；其余约束已满足。

```text
DVRP_NodeSolver::solve：当前节点精确列生成闭合，必要ng处理完成
  → nextCuts：按开关和剩余预算决定是否找SRC
  → separateLmSrcCuts：检查LP/列/阶段，转换客户编号
  → Rank1Cuts::separate：找C、构造M、重算实际违反量
  → withSeparatedLmSrcCuts：复核后发布新的只读割快照
  → 重建RMP，旧列按新割重新算系数，重新Phase-I/II
  → pricing收到新dual和割状态，供给新列，EXACT重新闭合
  → 若无后续加割/加强，返回BP做整数恢复或分支
```

在这个例子中 $C=\{a,b,c\}$，三条路线的系数都是1，违反量是 $1.5-1=0.5$。加入的是约束 `λ_ab + λ_ac + λ_bc + 其他相关列系数 ≤ 1`，不是直接禁止这三条路线；单独使用其中任一条可能完全合法。

## 3. 一条割实际保存什么

`CutDefinition`保存`id/family/customers/memory/rhs`，以及逐客户`multipliers`、公共`denominator`。空multipliers表示所有分子1，保留旧接口；旧标量numerator固定1，不替代新向量。例如旧3SRC仍可表示为：

```text
family = LmSrc
customers = [a,b,c]   # C：哪些客户贡献半个单位
memory = [a,b,c,x]    # M：经过这些客户时不忘掉余数
numerator/denominator = 1/2
rhs = 1
```

示意里的a/b/c实际转换为本阶段局部下标1..n。公开手工接口使用原客户ID；`startKey`是车辆/起点身份，不能拿来当客户下标。`CutId`是阶段内稳定身份，不等于CPLEX行号。

新四客户例可用 `customers=[a,b,c,d], multipliers=[2,1,1,1], denominator=3, rhs=1`。客户排序时必须连同分子一起排序。换哪个客户分子为2会改变割身份；只扩大M不改变CutId。

源码：[cut_data.hpp](../../../packages_dvrp/common/cuts/include/cut_data.hpp)、[应用层cut_controller.cpp](../../../packages_dvrp/application/dvrp/src/cuts/src/cut_controller.cpp)。

## 4. 怎样找到 C，再决定 M

`separateLmSrcCuts()`先检查人工量为零的Cost LP、路线可行性、覆盖、外部起点等式和版本一致性，再调用 `Rank1Cuts::separate()`。它接收的是规划路线及LP权重，不是车辆实际行驶轨迹。

当前分离顺序如下：

1. 重访已有SRC基集，检查是否需要扩大记忆；再检查每个单客户基集。
2. 对三客户组合：客户数不超过5时检查所有组合；更大时只对正支撑路线相邻连接图中至少有两条连接的组合继续评估。
3. 继续由三元组沿正支持邻接扩展4/5基集，枚举不同乘子分配；不超过8客户时枚举全部4/5集合。所有候选先算完整违反量，不违反就不构造M。
4. `buildMemory()`扫描权重大于`1e-8`的路线，保留每次进位需要的连接，得到保守M；`selectMemory()`再比较可保留系数的替代连接方案，尝试减小新增记忆。已有M不能缩小。
5. 若M超过配额，放弃更新；否则用**全部原始LP权重**重算lm系数和违反量，超过 `1e-6` 才保留。
6. 按违反量降序、记忆大小升序及客户键排序，限量返回候选。

例如`a→x→b→y→c`，半整数3SRC保守取a/b之间的x；替代方案可取b/c之间的y。多个支持路线联合选并集，可能少用节点，但受方案数/工作预算限制，不保证全局最小M。

三元组已改为邻居并/交集枚举，不再扫描全部不连通组合；系数使用本轮非零列倒排索引。高阶仍需枚举乘子分配，存在额外开销。当前默认让小割与高阶各保留约一半候选池/输出机会，未用位置可共享；候选仍按违反量等排序，不按实例名选择。分离属于启发式：没有找到割，不证明所有SRC都不违反。

源码：[lm_src_controller.cpp](../../../packages_dvrp/rank1_cuts/src/lm_src_controller.cpp) 的 `separate()`、`buildMemory()`。

## 5. 列系数怎么计算：同一个例子手算

取 $C=\{a,b,c\}$、$M=\{a,b,c,x\}$，路线 `a→x→b→y→c`，其中 $y\notin M$：

| 当前访问 | 余数变化 | 本次增加的系数 | 累计系数 |
| --- | --- | ---: | ---: |
| a∈C | 0→1 | 0 | 0 |
| x∈M但不在C | 1→1 | 0 | 0 |
| b∈C | 1→0，凑成一对 | 1 | 1 |
| y∉M | 0→0，清余数 | 0 | 1 |
| c∈C | 0→1 | 0 | 1 |

代码中的余数1代表“还剩半个单位”，不是已经贡献了系数1。到M外只清除余数，不扣掉已经累计的整数系数。若M不含x，a与b不能配对，这条路线的lm系数就可能降为0。

`Rank1Cuts::advance()`执行单步更新，`coefficient()`顺序扫描整条路线；`evaluateCuts()`把路线客户ID映射后调用它。起点和返回点不在客户序列里，所以不增加系数；返回时未凑成一对的余数不再计费。

## 6. 提交后，主问题怎样变化

`withSeparatedLmSrcCuts()`委托 `commitLmSrcBatch()`：再次核对原LP、路线、分支/ng/割版本、配额和实际违反量，成功才返回新的 `shared_ptr<const CutState>`，不原地改父节点状态。

- 新加权键（客户—分子分配及分母）分配新CutId；同一键扩大M保留CutId并增加revision。
- 节点循环保留当前路线，释放旧模型，重新从Phase-I构建RMP，再转Phase-II；旧列和新列都用当前M重新计算系数。
- SRC是 `<=` 行，不为它新增人工变量；原人工变量仍对应客户/外部起点等式等既有等式行。
- 不能沿用旧dual、旧闭合标志；可以保留此前已经证明有效的标量下界。

特别是1SRC：若某列系数为1、RHS为0，非负LP变量只能取0；实现由LP执行约束，不把所有“参与割的路线”都从路线库删除。

源码：[node_state.hpp](../../../packages_dvrp/application/dvrp/src/node/include/node_state.hpp)、[rmp_controller.cpp](../../../packages_dvrp/application/dvrp/src/node/src/rmp_controller.cpp)、[root_cg_controller.cpp](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp)。

## 7. pricing 怎样感知这条割

令客户dual为 $\pi_i$，外部起点dual为 $\mu_k$（原始起点取0），SRC行dual为 $\sigma_s\le0$。保留其他分支/RCC项后，路线检验数含有：

$$
\bar c_r=w c_r-\sum_i a_{ir}\pi_i-\mu_k
-\text{其他行的系数与dual乘积之和}
-\sum_{s\in\mathrm{SRC}}\alpha_s(r)\sigma_s,
$$

其中Phase-I取 $w=0$，Phase-II取 $w=1$。例如某SRC的dual为−4，上节路线系数为1，其检验数就增加4，不是真实行驶距离增加4。

`Work`为非零dual的lm割准备`0..分母-1`余数；`extend()`加当前客户分子，满分母进位并增加`-cutDual`。原0/1异或已改成统一整数进位。`SearchWorkspace.lmStates`仍按稳定标签编号存byte余数；新起点/新dual初始化，不能带入另一辆车的余数。

普通标签和桶图共用这些扩展规则。每个起点仍独立使用自己的出发时间、剩余容量和外部dual；共用割不等于共用车辆资源。回溯得到路线后，`recover()`重新算完整系数和rc，检查与标签累计相符。

### 为什么支配规则也要改

两标签当前rc分别为A=−10、B=−8，其余条件满足，割dual为−4。若A余数1、B余数0，共同下一步访问C内客户（先忽略两者相同的距离和客户dual增量）：A需多付4，rc变−6；B仍是−8。因此不能仅因−10<−8就删除B。

EXACT在原资源/访问记忆/分支检查之外，使用保守补偿条件：

$$
\bar c_A+\sum_{s:u_{A,s}>u_{B,s}}(-\sigma_s)\le\bar c_B.
$$

一个相同后缀在共同重置之前最多令A多付一次该割罚值；共同重置后余数相同。这解释了补偿的来源，完整条件见[证明附页第4节](../设计/M1-标准BP-DVRP/12a-割平面正确性与验证.md#4-路线-rc-与标签状态)。LIGHT/HEAVY可以粗筛漏列，但不能发布精确定价证明。

源码：[pricing_controller.cpp](../../../packages_dvrp/application/dvrp/src/pricing/src/pricing_controller.cpp) 的 `Work`、`extend()`、`dominates()`、`recover()`。

## 8. 什么时候加、加多少、由谁继承

生产调度在 `DVRP_NodeSolver::solve()` 委托的节点循环内进行：Cost LP完成EXACT列生成，并先处理ng加强，再尝试找割。提交后重建和重新定价；若第一次定价就触及标签上限，还没有走到自动加割步骤。

| 选项/预算 | 当前默认或含义 |
| --- | --- |
| `CutMode` | 生产默认Off；LmSrc只找SRC，Both同时允许RCC/SRC |
| `CutScope` | 默认RootOnly：只有根生成新割，子节点继承；EveryNode允许子节点也生成 |
| `Both`调度 | 起初优先RCC；成功后优先尝试lm，不直接把旧LP的两批候选一起提交 |
| 成功批次 | 每个搜索树节点最多3批；每批最多8项新增/更新 |
| lm配额 | 候选池256、活动lm割16、每割M最多32个客户 |
| 新消融选项 | C++ `maxBaseSize=5`、`optimizeMemory=true`；3/false回到小割族/保守记忆，无生产新CLI |
| 工作预算 | 每节点分离与提交复核合计最多2,000,000次工作检查，另受剩余时间约束 |

上述配额是自动分离/调度的默认设置，不是SRC定理的一部分。手工接口仍需合法C/M，但不能把自动分离配额理解为其全部数学限制。

父子共享只读割快照；子节点增加/加强后，不污染父节点或兄弟。下一个动态阶段重建会话，不继承旧割。软预算耗尽时，lm可返回已核查的Partial候选，提交端仍独立复核；未提交时可尝试另一族。Both为另一族保留额度；lm按列池规模估计提交工作上界，并在启用高阶时为后续轮次保留发现额度，总工作上限不变。提交后的精确定价若超时，不能返回“已闭合”。动态阶段仍按既有政策停止，不用未完成解派车。分离器按一次LP构建非零权重客户访问索引，但微小非零权重、ng重复次数与全部输入检查仍保留；细节见[方法导读](DVRP节点记忆lm-SRC流程与方法导读.md)。

## 9. 怎样运行和理解结果

只测试SRC、桶图、根节点新割：

```powershell
python packages_dvrp/application/dvrp/test/cuts/run_solomon56.py --cuts lm --backend bucket --scope root
```

改 `--scope tree` 可在全树生成，改 `--cuts both` 可同时启用RCC。本脚本当前默认400万标签、每例最多五分钟；生产默认仍20万。它是静态56例测试入口，不是新增生产CLI。

日志 `cut_lm` 表示新增lm割数，`cut_updates`表示记忆更新，`cut_rounds`表示成功批次。打开lm开关不保证实际加入了割，必须看统计；加割后下界可能增强，但定价状态增多、支配变弱，总耗时不一定下降。

历史独立验证见[C2模块](DVRP节点记忆lm-SRC模块.md#5-验证证据)与[C3验证报告](DVRP生产割调度验证与速度结果.md)。[默认范围扩展](DVRP默认范围Rank1验证与速度结果.md)后已完成[预算/候选协调](DVRP高阶割预算协调验证与速度结果.md)：281项全量回归与正式整树对照通过，R101和三外部起点例提速，RC101仍有未完成及相对小割版退化。不将割种类更多等同于普遍加速；默认cuts仍关闭，原版/Java/实例不改。
