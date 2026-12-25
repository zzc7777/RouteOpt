# DVRP 当前 SRC 实现说明

> 状态：已完成：A 共享记忆、C 分起点自适应记忆及 C 可选的并集退割复查
>
> 最后更新：2026-12-23

本文把已有 C2 割内核和 C3 生产调度串起来，回答“当前到底怎么做”，不另建实现计划。标准客户SRC的数学构造与适用条件见[SRC一致性证明](../研究/模型和割平面/分起点路径索引建模/补充-DVRP与标准SRC的一致性证明.md)。本文单独记录实际支持范围、配置和运行流程；逐方法细节及历史测试仍分别维护在[C2导读](DVRP节点记忆lm-SRC流程与方法导读.md)和[C3导读](DVRP生产割调度流程与方法导读.md)。

本文说明普通客户割。客户与外部车辆联合加权的选项、节点记忆和对照命令见[混合 R1C 实现与使用](DVRP混合R1C实现与使用.md)。

## 1. 当前不是把论文所有 SRC 都搬过来

当前在lm-1SRC/3SRC之上，增加原版默认基集上限5内的全部10个大小/乘子模板。模板和分离步骤见[节点记忆导读](DVRP节点记忆lm-SRC流程与方法导读.md)。C2负责系数、分离、记忆和定价，C3负责生产BP的根节点/全树加割循环；不等于已复制原版所有候选和记忆管理策略。

术语上，全1分子对应此前统一乘子形式的SRC；不同客户分子不同的模板属于更一般的客户行Rank-1割。代码沿用`LmSrc`家族名，但不能把“统一p的SRC”与全部加权模板混为一谈。加权有效性另见设计13，原有数学稿未改动。

| 项目 | 当前行为 |
| --- | --- |
| 基集 C | 1、3、4、5个本阶段待规划客户 |
| RHS | 客户分子总和除以公共分母向下取整 |
| 节点记忆 M | 默认起始类型，包含C；只含本阶段客户，不含任何起点/返回节点 |
| 弧记忆 E | 可选，无向客户连接；未记忆连接清余数，C内部连接也不例外 |
| 路线系数 | 每个记忆段加权访问和除以分母取整，再相加；ng按次数计 |
| 起点 | 所有起点的列进入同一条割行，路线身份不变；外部空路线系数0 |
| 支持组合 | A 保留原有组合；C 的生产入口要求 aligned 调度、双向桶图和 RouteOpt 割调度。ng 开/关，可与 RCC 并用 |
| 记忆/活动管理 | A02可受控退出不活跃割；A08可选一次/节点记忆缩减，改变后重建及重新定价 |
| 不支持 | RF＋cuts；目录外乘子/基集6以上、记忆选择MIP；未增加“分起点记忆、统一切换”模式 |

这里“节点记忆”的节点指路径中的客户点，不是搜索树节点。lm记忆用于算割系数，ng记忆用于限制重复访问，两者不是同一份状态。

下文M的计算是默认节点记忆路径；弧记忆、双向拼接、缩减及本轮证据见[A08详细导读](DVRP弧记忆Rank1与记忆缩减模块与方法导读.md)，不能把节点集包含关系直接套到连接记忆。

### 1.1 两种记忆策略

| 模式 | 每条割的记忆集合 | 节点记忆与弧记忆的切换 |
| --- | --- | --- |
| A：`shared`（默认） | 所有起点共用 | 统一选择、转换 |
| C：`per-start` | 原始车场一份，每个参与重规划的外部起点各一份 | 各起点独立选择、转换，同一行允许混用 |

[运行与日志对照见 §9.1](#91-动态实例-ac-对照)；[系数推导与六列算例](../需求/DVRP普通lm-SRC分起点记忆集合需求.md)说明为什么只加一条客户割。

两种模式都只使用一套基集、乘子、割 ID、右端和对偶。C 在没有外部起点时沿用 A 的流程。选择 C 用 `--profile aligned --lm-scope per-start`，保留双向桶图和 RouteOpt 割调度；不需要另加切换参数。

1. [初始选择](../../../packages_dvrp/application/dvrp/src/column_generation/src/node_refinement.cpp)：第一次进入根节点割循环时，用当前 RMP 中每个起点的真实路线列计算各自的平均客户访问次数（不按 λ 加权，直接返场为 0）。容量轴超过 8 或时间轴超过 30 才从弧记忆开始；无列按 0 处理。`--lm-memory node` 允许自动选择，`--lm-memory arc` 指定从弧记忆开始。子节点沿用继承行中的起点类型，新动态阶段重新建立。
2. [分离与提交](../../../packages_dvrp/application/dvrp/src/cuts/src/cut_controller.cpp)：先全局选基集与乘子，再把支持路线按 `startKey` 分组。新割无支持时，节点记忆取基集，弧记忆取基集内部不同客户的无向连接。普通扩充、受控缩减都不跨起点；按列的原始 LP 值复核整行。更新后重新计算已有列，新列按同一规则入模。例如基集 {1,2,3}，起点 42 记住客户 4，而起点 77 的弧记忆没有连接 {1,4}、{4,2}，序列 1→4→2 的半权系数分别为 1 和 0。
3. [定价](../../../packages_dvrp/application/dvrp/src/pricing/src/labeling_common.cpp)：每轮按起点编译非零对偶的记忆转移。只有规则完整相同、原有分支与价格条件相容且试探时限一致，才允许共享后向搜索；每条路线的余数仍从零开始。
4. [割后重新定价](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp)：C 对各起点分别计方向时限。共享后向组仅按代表起点归因；节点记忆超限时只为该起点重放历史支持、转换为弧记忆并重新分组定价。一次转换不改变其他起点；失败时按原规则回滚。总时限不续期，阶段硬超时不会触发按车转换。行级尾停仍只作一次判断，全部起点均为弧记忆时使用弧记忆的尾停参数。
5. [日志](../../../packages_dvrp/application/dvrp/src/configuration/src/solver_profile.cpp)：看 `CONFIG lm_scope`、`ROOT_CUT lm_start_modes`（如 `0:node,42:arc`）、转换动作中的 `start=` 及 `cut_arc_conversions`。仅对进入分起点分离的根节点轮次输出起点表。`priced_arc_lm` 表示至少有一份弧记忆的行数，混合行只计一次。

**2026-12-16 正确性回归**：MSVC Release / CPLEX，独立目录 `build/lm-ac`，两组共 46 项通过。包含 [多起点全局分离、单起点转换与动态阶段核验](../../../packages_dvrp/application/dvrp/test/cuts/arc_memory_cg_test.cpp)、[原地更新与冷建矩阵对照](../../../packages_dvrp/application/dvrp/test/cuts/cut_cg_test.cpp) 和 [后向共享、超时归属及独立逐路径核价](../../../packages_dvrp/application/dvrp/test/cuts/arc_memory_pricing_test.cpp)。两阶段小例中，时刻 5 有两辆车在途并新增三个请求；A/C 每阶段均与独立整路径模型的最优值一致，实际行驶总距离都是 80。这不是正式速度对照。

### 1.2 分起点时，退割可选用记忆并集复查

`--lm-retirement dual` 是原策略（默认）。在 aligned 的[非活动割清理](../../../packages_dvrp/application/dvrp/src/column_generation/src/node_refinement.cpp)中，非可行性必需的行若对偶绝对值小于 `1e-6`，就进入移除名单。

`--lm-retirement union` 只适用于 C，要求启用活动割管理和 lm-SRC。对上述候选中有多份起点记忆、割循环尚未停止的普通 lm-SRC，增加一次判断：

1. 对同一行的所有起点（包括本轮没有正权重列的起点），分别取节点集合与无向弧集合的并集。若两个端点都在节点并集中，或这条连接在弧并集中，保留余数。弧的端点不会自动变成节点记忆。
2. 用[临时规则](../../../packages_dvrp/rank1_cuts/src/lm_src_controller.cpp)重算当前整行左端。每条路线从零开始；按原 LP 权重求和，右端只算一次。若左端减右端大于 lm 违反容差，本次暂留**原行**；否则照常退割。后续仍可以再检查并退割。
3. 不把并集写回主问题、定价或历史记忆，不把暂留视为已经加强割。后续是否真正加强，仍由分离与提交决定。若复查中途耗尽预算，不提交半批退割。单起点、RCC 以及割循环已经停止时的清理不变。

例：半权基集 {1,2,3}，两个起点的节点记忆各额外包含 4 或 5。路线 1→4→5→2 在两份单独记忆下的系数都是 0，临时并集下是 1；路线 1→6→2 在并集下仍为 0，而完整记忆下是 1。是否暂留要看所有路线加权后的整行，不是只看这一列。

日志中 `CONFIG lm_retirement` 标识策略。`SOLVE` 和 `METRICS` 的 `cut_union_checks`、`cut_union_kept` 分别表示完成复查与暂留的行次（同一行可重复统计）；实际退掉的行另看 `cut_retired_lm`。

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

`CutDefinition`保存`id/family/customers/memory/rhs`，以及逐客户`multipliers`、公共`denominator`。A08追加`memoryMode`和`arcMemory`：默认Node使用节点集合，Arc使用无向客户连接且节点memory为空。空multipliers表示所有分子1，保留旧接口；旧标量numerator固定1，不替代新向量。例如默认Node下的旧3SRC仍可表示为：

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

一个相同后缀在共同重置之前最多令A多付一次该割罚值；共同重置后余数相同。这解释了补偿的来源。LIGHT/HEAVY可以粗筛漏列，但不能发布精确定价证明。

源码：[pricing_controller.cpp](../../../packages_dvrp/application/dvrp/src/pricing/src/pricing_controller.cpp) 的 `Work`、`extend()`、`dominates()`、`recover()`。

## 8. 什么时候加、加多少、由谁继承

生产调度在 `DVRP_NodeSolver::solve()` 委托的节点循环内进行：Cost LP完成EXACT列生成，并先处理ng加强，再尝试找割。提交后重建和重新定价；若第一次定价就触及标签上限，还没有走到自动加割步骤。

| 选项/预算 | 历史基础调度的默认值或含义（非 aligned 的实际配额） |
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

### 9.1 动态实例 A/C 对照

**目的**：比较共享记忆（A）与分起点自适应记忆（C）的整体效果。两组使用同一个可执行文件、同一条请求披露轨迹和同一套 `aligned` 配置，不给已知上界。只改变 `--lm-scope`。没有 B 组，因此不能把结果拆成“集合分开”和“分别切换”两项独立收益。

只比较退割规则时，两次都用 `--lm-scope per-start`，分别指定 `--lm-retirement dual` 与 `--lm-retirement union`。复现配置与实测见[动态 RC103 退割对照](../结果/DVRP分起点lm-SRC记忆并集退割对照.md)。

从仓库根目录在 PowerShell 运行。先关闭其他高负载程序，保持同一电源模式。下例使用[动态 RC103 第 1 条轨迹](../../../packages_dvrp/application/dvrp/instance/chen_xu_2006_event_v1/rc103_r01.txt)，不是静态 RC103。`--stage-seconds 300` 是**每个阶段**的求解时限，整条轨迹可能远超五分钟。某一阶段超时即停止该次仿真，保留结果供诊断。

```powershell
$solver = '.\build\lm-union-1217\Release\dvrp_solve.exe'
$instance = '.\packages_dvrp\application\dvrp\instance\chen_xu_2006_event_v1\rc103_r01.txt'
$out = New-Item -ItemType Directory -Path ("build\lm-ac-rc103-" + (Get-Date -Format 'yyyyMMdd-HHmmss')) -ErrorAction Stop

# A：共享记忆；C：分起点自动选择与转换。两个进程按顺序运行。
foreach ($scope in 'shared', 'per-start') {
    $log = Join-Path $out.FullName "$scope.log"
    $err = Join-Path $out.FullName "$scope.err"
    & $solver $instance --profile aligned --lm-scope $scope --stage-seconds 300 1> $log 2> $err
    Write-Host "$scope exit=$LASTEXITCODE log=$log"
    Select-String -LiteralPath $log -Pattern '^(SUMMARY|WALL) '
}
```

**怎样判断结果：**

1. 先核对两份日志的 `CONFIG lm_scope`。看 `SUMMARY complete`、`solve_calls` 和 `actual_distance`，两边都完成时再比较 `WALL seconds`。未完成时记录停止阶段、`SOLVE status`、最后的上下界和对应 `.err`，不要把提前退出当作加速。
2. 再找 `STAGE external_starts > 0` 且有实际 lm 割的阶段。结合 `METRICS cut_lm`（新增行数）、`ROOT_CUT lm_start_modes`（根节点分离时的各起点类型）、`cut_arc_conversions` 和带 `start=` 的转换记录，确认 C 是否有机会发挥作用。起点类型相同不代表记忆集合相同；没有外部起点时 C 沿用 A。
3. 针对同一阶段输入比较 `exact_calls`、`exact_seconds`、`backward_seconds`、`cut_rounds` 和 `root_lower_bound`。若 A/C 选了不同的等价最优路线，后续车辆起点、剩余容量或待服务客户可能不同。此时整条轨迹仍可比较，但不能把同一事件时刻的耗时差直接解释成同一个定价子问题的加速。

### 9.2 历史静态回归

下面的静态脚本用来检查原有流程，不用于判断分起点记忆的收益。

只测试SRC、桶图、根节点新割：

```powershell
python packages_dvrp/application/dvrp/test/cuts/run_solomon56.py --cuts lm --backend bucket --scope root
```

改 `--scope tree` 可在全树生成，改 `--cuts both` 可同时启用RCC。本脚本当前默认400万标签、每例最多五分钟；生产默认仍20万。它是静态56例测试入口，不是新增生产CLI。

对生产求解器，`METRICS cut_lm` 是实际新增的 lm 割数，`cut_rounds` 是成功批次；`ROOT_CUT updates` 是该轮该割族的新增与更新合计。不要将 `CONFIG cut_updates`（配置值）当作实际更新次数。启用 lm 不保证实际加割，也不保证提速。

历史独立验证见[C2 验证](DVRP节点记忆lm-SRC流程与方法导读.md#验证证据)与[C3验证报告](../结果/DVRP生产割调度验证与速度结果.md)。[默认范围扩展](../结果/DVRP默认范围Rank1验证与速度结果.md)后已完成[预算/候选协调](../结果/DVRP高阶割预算协调验证与速度结果.md)：281项全量回归与正式整树对照通过，R101和三外部起点例提速，RC101仍有未完成及相对小割版退化。不将割种类更多等同于普遍加速；该轮使用的基础选项默认关闭 cuts；上面的 A/C 命令使用 `aligned`，默认允许 RCC 和 lm-SRC。
