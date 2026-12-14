# DVRP 性能主链架构与方法导读

> 状态：已完成（架构与所有权导读；§5、§8 的早期配对参数为历史版本）
>
> 最后更新：2026-12-13

当前配置请看[求解配置表](DVRP统一求解配置与观测模块.md#2-三种配置)，当前流程变化见[主链导读](DVRP定价主链对齐实现与导读.md)。本文保留早期架构、组件来源及当时分工，不能按历史表重构 rev9 的命令行。

本文按当前源码解释“谁调用谁、传什么、谁保管数据”，不另建一份组件实施计划。最新进度以[组件补全计划](../计划/RouteOpt组件补全计划.md)为准；具体运行配置见[统一配置与观测](DVRP统一求解配置与观测模块.md)。

## 1. 先明确：不是再造一套求解器

当前 DVRP 仍只有一条生产 BP 主链。A01—A11 中已经实现的功能，是这条链上的可选策略，不是多套独立求解器。根节点、普通子节点、分支试探复用同一个节点列生成内核，只是状态、预算和允许发布的结果不同。

它也不是原版 RouteOpt 换一个输入文件：多起点、两阶段人工变量、独立整数核查和域版本管理是 DVRP 自己的适配。原 `packages/` 与 DVRP 平行维护，当前不会把原版全套控制器偷偷链接进 DVRP。

```text
dvrp_solve：解析配置、读取八列TXT
  → SimulationController：控制事件循环
    → DynamicController.buildStageProblem()：给出阶段快照
      → BpController.solve(stage, options)
        → StageSolveSession：本阶段共用数据、环境、路线库、pricing工作区
        → BBT搜索树：取出一个NodeState
          → NodeSolver：当前节点的唯一列生成循环
            ↔ RMP：LP解、dual、人工变量
            ↔ Pricing：合法新列；仅完整EXACT提供定价证明
            ↔ ng/割管理：必要时换域并重新求解
          → 整数复核 / 可选改善域枚举＋最终MIP / 剪枝 / 产生两个子节点
      → BpResult → toStageSolution()
    → DynamicController.acceptSolution()：复核并接受
    → advanceTo() / finish()：执行路线、结算实际距离
```

`dvrp.exe` 仍是只读实例入口；`dvrp_solve.exe` 才执行上述闭环。静态实验是“披露时间全为0、没有外部起点”的同一阶段接口，不是另一套静态求解代码。

## 2. 从文件夹定位职责

下面除特别注明外，路径相对 `packages_dvrp/application/dvrp/src/`。

| 位置 | 主要文件/对象 | 职责，不负责什么 |
| --- | --- | --- |
| `configuration` | `solver_profile.*` | 创建、覆盖、检查选项及回显；不求解、不保存路线 |
| `read_data` | `read_data.cpp` | 八列TXT读取和输入校验；不生成外部起点 |
| `dynamic`、`simulation` | 两个controller | 前者管理车辆实际执行，后者调用阶段BP并控制停止 |
| `stage` | `stage_data.*`、`optimization_data.hpp` | 阶段契约、只读距离/索引、LP与dual结果契约 |
| `node` | `node_state.*`、`rmp_controller.*` | 阶段资源所有权、路线登记；当前节点的LP模型 |
| `branch_and_price` | `bp_controller.cpp`、`integer_recovery.cpp`、`branch_probe.cpp` | 全局界、正式节点调用、整数恢复和可选候选试探 |
| `column_generation` | `root_cg_controller.cpp`、`node_refinement.cpp` | 节点LP—定价循环；后者集中ng/割策略，对偶平滑仍在前者 |
| `pricing` | `pricing_controller.cpp`、`labeling_*.cpp`、`bucket_graph.cpp` | 单向/双向、普通/桶图的共享资源传播、搜索及回溯 |
| `branching`、`ng`、`cuts` | 各自controller/数据 | 分支语义、记忆域、割快照和提交；不各自管理一棵BP树 |
| `heuristics` | `pool_mip.*` | 列池整数方案和池内界；普通A05只供上界，池界须经A07完整性证据才能提升为节点界 |
| `enumeration` | `node_enumeration.*` | 基于闭合节点对偶枚举改善域；不把部分列池当完整路线域 |
| `packages_dvrp/branching/bbt` | `bbt_controller.hpp` | 通用节点调度和分区界账本；不知道客户、标签或割 |
| `packages_dvrp/common/solver_interface` | `solver.*`及后端实现 | 对接CPLEX/Gurobi；不替代BP或动态层 |

RCC、Rank-1的可复用计算分别位于 `packages_dvrp/rounded_cap_cuts`、`rank1_cuts`；应用侧 `cuts` 负责把它们接到本阶段、当前LP和版本检查。

## 3. 一次阶段求解究竟怎么走

### 3.1 动态层交付的是问题，不是标签或根节点

`buildStageProblem()` 返回 `StageProblem`：待规划客户、原始起点、外部起点、共同返场节点和固定剩余成本。每个外部起点有独立 `startKey/startTime/remainingCapacity`；承诺客户已从待覆盖客户集合排除。

例如事件时间100，车A必须先服务完客户3，完成时间130、剩余容量70。交给BP的是“从客户3位置、130开始、容量70、key=A”的外部起点；动态层实际状态仍是时间100，未提前执行到130。

`StageData(stage)` 在BP内部校验并复制快照，准备距离矩阵和客户ID映射。原始客户ID仍保留；pricing内部才使用客户 `1..n`、源 `0`、终点 `n+1`。起点key不是客户数组下标，同坐标也不代表同一辆车。

### 3.2 BP创建会话，搜索树保存轻量节点

`BpController::solve()` 每次新建 `StageSolveSession` 和 `BBTController<NodeState>`。会话只存在于这一次阶段调用中；BP保存当前合法整数见证、全局上下界和阶段总时钟。

`NodeState` 保存累计分支、可继承 `RouteId`、只读ng/割快照、割活动记录，以及可选基快照/模型缓存token。树的 `startNext()` 选择节点，`replaceActive()` 放入左右子节点；排队节点不各自长期占有一个LP模型。

`NodeSolver::solve(session, node, options)` 负责当前节点。单独调用 `RootCgController::solve()` 也最终进入同一个内部 `solveNode()`，不是复制了一套“根专用CG”。

### 3.3 RMP：先可行，再优化路线成本

会话的 `makeRmp()` 建立当前节点模型；父路线经过本节点分支/ng规则过滤，再与合法初始路线一起加入。A10开启且兼容时可克隆一个缓存模型，否则正常新建；即使克隆，也重新启动Phase-I，不继承父节点的闭合结论。

RMP拥有客户覆盖等式、外部起点选择等式，以及当前需要的分支行/割行。Phase-I最小化等式行人工量，Phase-II固定人工量为0并优化真实路线成本；原始车场不限车辆，不增加车队上限行。

`solveLp()` 返回 `RmpLpResult`：当前模型的目标、人工量、路线权重、检验数和 `RmpDuals`。`addRoutes()` 将新路线转换为真实成本及稀疏行系数。同一模型内是增量加列，不是每轮LP都从零建模。

LP在当前列池上最优，不等于所有可行路线上的LP最优；仅凭这个目标不能剪枝。CPLEX/Gurobi由中立 `Solver` 调用，LP与MIP状态分别分类，不能混用一个“最优”整数码。

### 3.4 Pricing：接收价格和限制，不直接读取RMP模型

节点循环先绑定分支、ng和割快照，再调用 `pricing.price(duals, options)`。定价读取共享阶段资源和本轮dual，不持有RMP控制器或solver模型；返回带起点身份的客户序列、真实成本和检验数。

普通/桶图、LIGHT/HEAVY/EXACT共用资源与路线恢复逻辑；差别主要在搜索组织、支配强度和是否可以发布证明。LIGHT/HEAVY默认仍前向；`--bidirectional-heuristics on` 让Cost两层复用双向内核，Phase-I仍前向。`effectivePricingDirection()`统一实际方向与CG校验，启发式输出仅是候选列，不能据“没找到”判定无负列。

双向启发式在同一次调用中为后向、前向和拼接分配软时间及共享标签额度。后向软停后可以保留合法半标签，重新从active标签建立拼接索引，不消费未完成桶的最小值/累计成本界；硬中断仍清空候选。它使用显式meetingFraction，不读写EXACT自适应比例，也不发布 `starts` 或完整最小rc证明。资源传播仍完整，不含原版SINGLE_RESOURCE放松/修复。

`--batch-size` 保留原批次，`--exact-batch-size` 可只覆盖EXACT。节点CG仅在进入EXACT时设置独立批次；LIGHT/HEAVY不变。达到批次大小不会提前终止EXACT，仍要完成定价证明；profile未设置覆盖时输出 `exact_batch=inherit`，实际仍为原16。

完整EXACT逐起点给出最小检验数和对应见证；双向EXACT将前向与兼容组的后向标签拼接。后向共享不是“所有外部车场无条件共用一次”：必须满足相同后向规则，且在拼接时检查各起点自己的资源与归属。

P3新增的桶级拼接界复用本轮已经完成的后向桶索引及最小检验数，跳过不可能改进当前候选的拼接；不是预先得到任意半标签的全部后缀界。容量切分也只是可选的前后向分工：保留首次跨阈值前缀，并按兼容组最大容量生成后向超集。桶仍按时间组织，真实时间窗、各起点容量和割进位仍逐次检查；默认切分轴保持Time。

基础桶图拓扑可以在阶段内缓存，标签容器可以复用容量；本轮dual、标签逻辑状态、可变成本界和证明不能沿用旧值。当前完整域接口还需要保留非负的最小检验数，不仅是回答“有无负列”。

#### 资源证书：只省略已经冗余的次数支配条件（已验证，本批未增加完成例）

`--visit-dominance on|off`设置`PricingOptions.resourceCertifiedVisitDominance`，`CONFIG`回显`visit_dominance`并计入配置身份。legacy 和 baseline 默认关闭，aligned rev9 默认开启；它不是ng缩减、资源松弛，也不新增一套标签算法。

实际调用为：`NodeSolver → pricing.price() → Work / runBidirectional() → resourceCertifiesVisitLimit() → 前/后向dominates()`。证书只在EXACT＋ng下尝试：若容量或服务时间已经保证完整可行路线不可能访问超过当前阶段的客户数n次，支配时就不再额外要求`visits(A) <= visits(B)`。实现以向外舍入检查前后向不同累计顺序，证明与数值边界见[接口第9节](../设计/DVRP性能主链对齐文件接口.md#9-p3第三假设资源已限制路线长度时省略冗余的访问次数支配条件)。

- 前向：`Work`按本起点的剩余容量、最早出发时间建立证书。后向：`runBidirectional()`对整个兼容组取最大容量、最早出发时间再建证书；不用第一辆车或“半容量”代表全组。某个前向起点获证，不代表共享后向组也获证。
- 证书仅让`Work::dominates()`或`BackwardSearch::dominates()`省略**次数比较这一项**；时间、容量、ng记忆、分支义务、割余数补偿仍检查。`visits`字段、扩展次数上限、拼接总次数上限和路线回溯核查全部保留，因此不放大原ng路线域。
- off、非EXACT、无ng、空阶段或证书无法严格成立时，直接使用原次数支配条件。证书按本次数据重算，不跨阶段/调用复用；阶段客户数变小也不能沿用静态100客户证书。

`PricingStatistics → CG/BP汇总 → METRICS`保留五项观察量；都是实际调用累计数，不是唯一客户或唯一车辆数：

| 代码字段 / METRICS键 | 含义 |
| --- | --- |
| `certifiedVisitStarts` / `certified_visit_starts` | 实际前向起点发证次数 |
| `certifiedVisitBackwardGroups` / `certified_visit_backward_groups` | 实际后向兼容组发证次数 |
| `visitComparisonsSkipped` / `visit_comparisons_skipped` | 因证书省略次数比较的次数，不等于成功支配 |
| `forwardReverseVisitDominations` / `forward_reverse_visit_dominations` | A访问次数更多，但其余条件全部满足，实际成功的前向支配 |
| `backwardReverseVisitDominations` / `backward_reverse_visit_dominations` | 同上，后向实际成功支配 |

新增独立定价、全集LP/MIP与动态测试已在`final-validation-03`通过本轮覆盖；两后端Release各402项、Debug相关各50项及CPLEX链接应用ASAN相关50项通过，完整账本见`build/alignment-20261202/final-validation-03/validation.json`。这提供覆盖范围内的正确性证据，不是所有输入的证明。

随后五例开关对照各一次、共10次已结束：两组均仅2/5最优；C103约持平（61.819→61.513秒），RC201退化（133.110→148.511秒），其余三例均超时，没有新增完成例。局部逆序支配确实发生，但不能直接推出完整BP更快；**三个profile默认保持off**。完整工作量、核查和单次测量边界见[验证报告第9.3节](../结果/DVRP性能主链对齐验证与速度结果.md#93-新次数支配开关实际生效但本批没有扩大完成规模)。

首轮测试暴露BP手工汇总遗漏这五个字段，已补齐；测试独立对节点内每轮定价计数求和并与BP汇总比较，动态断言只在真实外部续行阶段计证书，避免被原始起点或零统计假覆盖。原失败记录保留，不将这次观测修复描述为定价算法修复。

### 3.5 新列、ng和割，都回到同一节点循环

候选经检查后交回 `RMP.addRoutes()`，重新求LP。普通定价完成且证据合法后才能计算有效界；Phase-I/II、供列和闭合均在同一循环中处理。

P2的可选 `earlySupply.restartAfterExact` 也留在这个循环里：Cost阶段的启发式仍有新列、但因有效软限次数达到上限而升级时，暂记一个“延期周期”；后续完整EXACT确实加入新列，才返回LIGHT再尝试。自然无新列不触发；EXACT无负列仍照常闭合；Phase/ng/割变更和清列都会清除标志。它默认关闭，不能把重新尝试当作新的证明或新的时间预算。

`nextNg()`、`manageCuts()`、`shrinkCutMemory()`、`nextCuts()` 可以要求加强ng、退出割、缩减记忆或加入新割。变化提交为新快照后，循环过滤/保留路线并重建Phase-I/II，重新完成精确定价；不是把旧dual套到新模型。

A11由 `--ng-adaptive on` 开启：完整Cost闭合后，按正权LP客户连接缩减ng；重新列生成并消环，争取恢复旧LP水平；后续加强根据耗时和增益停止或回滚。检查点保存旧记忆和旧列，回滚恢复列并分配新revision，再重新求解。它不是lm-SRC记忆缩减；强制分支修环不因普通加强停止而取消。软试探截止与阶段硬截止共用原始时钟，不重置预算。

`OptimizationStamp`、模型revision、完整分支context及ng/割快照一起防止旧证据误用。已有合法整数见证和有依据的整数域标量下界可保留，但旧LP解、dual和闭合凭据失效。

### 3.6 整数核查和派车是两道边界

A01在列生成中途发现近0/1方案时先核查并保存；BP节点结束还调用 `recoverIntegerRoutes()`，处理分支聚合后的恢复并再次核查。公共 `integer_witness` 检查真实客户覆盖、起点选择、路线elementary、容量、时间窗、返场及分支。

仅“无分数分支候选”不能冒充整数最优。BP要同时有真实整数见证和合法全局界，才能报告Optimal；池MIP最优、试探分数、单个RMP目标都不能替代这一条件。

`toStageSolution()` 只把结果转换成动态层契约。`SimulationController` 在临时动态副本上执行 `acceptSolution()`，核对阶段成本后才提交；超时即使有方案也停止，不派车。数值 `searchCutoff` 不是上界见证，`CutoffReached` 也停止而不派车。

源码入口：[阶段与会话](../../../packages_dvrp/application/dvrp/src/node/include/node_state.hpp)、[BP](../../../packages_dvrp/application/dvrp/src/branch_and_price/src/bp_controller.cpp)、[节点CG](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp)、[定价](../../../packages_dvrp/application/dvrp/src/pricing/src/pricing_controller.cpp)、[动态接线](../../../packages_dvrp/application/dvrp/src/simulation/src/simulation_controller.cpp)。

### 3.7 A07：完整改善域才允许最终MIP影响节点界

开启 `--enumeration on` 后，BP在节点完整Cost CG闭合、已有独立整数UB且满足gap门槛时调用 `enumerateImprovingRoutes()`。输入为当前阶段身份、分支/割/ng与对偶快照、整数UB和剩余硬时间；不接受旧域或未闭合RMP作为枚举证据。

同时开启 `--pool-mip on` 时，BP从原有每节点A05次数额度中预留最后一次机会，在CG闭合后的成熟列池上调用MIP，争取先得到更好的UB，再判断枚举门槛。这不增加次数或时间预算；成熟池仍只提供独立核验的整数见证，不把池下界或池不可行用于关闭节点。`pool_closure_calls`记录这种调用，与完整枚举后的最终MIP不同；若其见证恰好匹配已认证CG下界，可以按原有上下界规则关闭节点。

枚举不使用普通定价的访问集包含支配去删除路线。允许的替代限于同起点、同完整客户集合且状态兼容、成本/资源不劣的路线；目标是覆盖全部可能改善整数方案，不要求保存每一种等价排列。

rev9 的对齐配置还可在本次枚举内建立 ng 完成表。单起点且价格、阶段、资源和分支完全相同时，允许从刚闭合的定价移交半程工作区，仍然独立枚举实际可行列。最终池从当前有效割重建 RCC 和完整记忆 Rank-1 行。见[A07 具体流程](DVRP改善域路线枚举与最终MIP.md)。

只有 `EnumerationStatus::Complete` 才进入可影响节点证明的最终 `solvePoolMip()`。设枚举时的整数上界为U，完整池MIP给出下界B，则提升为节点界的是 `min(U,B)`；池不可行只排除低于U的改善，不报告整个节点不可行。部分枚举、局部预算中断没有这个权限，正常继续BP；硬阶段截止仍停止。

最终MIP的路线仍由独立整数核查接受；它不是拿测试全集枚举当生产算法，也不是把A05已有列池的最优值冒充全节点最优。

## 4. 谁保管什么，哪些不能跨节点/阶段带走

| 数据/资源 | 所有者与生命周期 | 允许共享的内容 |
| --- | --- | --- |
| 车辆实际状态、完整事件表 | `DynamicController`，整个仿真 | BP只得到当前阶段快照，不得到未披露客户来优化 |
| `StageData` | 本阶段会话；通过 `shared_ptr<const ...>` 读取 | 同阶段正式节点及私有试探共享只读距离/资源 |
| 路线库 | 会话，按 `(startKey, 有序客户序列)` 去重 | 父子传稳定 `RouteId`，进入子模型时再次过滤 |
| 正式LP环境 | 会话；模型先释放，环境后释放 | 串行正式节点共享环境，不共享一个可变LP解 |
| 活动RMP | 当前节点；可选单槽缓存保存一个父模型 | A10只作启动计算基础，不保留父dual/证明 |
| ng与割 | 不可变快照；修改产生新版本 | 父子只读继承，兄弟节点变化互不覆盖 |
| pricing工作区 | 会话；每轮重新绑定和重置 | 容量及基础图复用，不复用旧标签证明 |
| A05/A09辅助求解 | 独立模型/环境或私有会话 | 仅核查后的整数见证进入正式上界账本 |
| 历史评分、模型缓存、路线库 | 本阶段 | 下一动态阶段重新建立，不跨阶段热启动 |

三个ID尤其不能混用：`RouteId` 是阶段路线库身份，`RmpColumn.id` 是当前模型真实列编号，`lpColumn` 是solver列号。人工变量、删列或模型重建都可能使后两者改变。

## 5. A01—A11：已接线不等于自动开启或实际触发

以下旧配置表只核查入口和边界，不重复各轮性能成绩。`baseline`是当时统一对照配置；`aligned` revision 2仅在其基础上开启根割调度和桶级拼接界。该冻结版验收已执行完成，主轨9/18最优、共同完成7/9在10倍内，未达到整体速度目标；不因此把后续待验证变更算入已验收版本。

| 功能 | 实际生产接线 | baseline值 / 重要限制 |
| --- | --- | --- |
| A01 中途整数见证 | `solveNode()`检查LP提案，BP先接收见证再处理停止 | 始终保留；不依赖最终LP仍为整数 |
| A02 活动割管理 | 完整Cost闭合后 `manageCuts()`，新快照后重求 | 管理开；只有cuts开启且满足不活动/配额条件才触发 |
| A03 早期供列 | `heuristicEscalationReason()`控制LIGHT/HEAVY升级 | 开；有新列的软限累计最多32次，正常供列不占该计数；首批早停关 |
| A04 对偶平滑 | `DualStabilizer.prepare/observe()`及原价候选复核 | 关；只改启发式搜索价格，不改EXACT原对偶证明 |
| A05 列池MIP | `PoolMipSchedule` → `solvePoolMip()` → 独立见证 | 关；池不可行不等于节点不可行，不是HGS或完整枚举 |
| A06 消弧/jump | `price()`内建安全filter、桶扩展/桥弧使用、必要时完整图重跑 | 关；Cost/EXACT/桶图/合法UB等条件，预算不足可跳过 |
| A07 路线枚举收尾 | `enumerateImprovingRoutes → Complete检查 → solvePoolMip → 节点界账本` | 关；同完整集合替代，部分枚举无节点闭合权，不等于原版全部列池管理 |
| A08 弧记忆/缩减 | lm分离/标签状态/拼接，以及 `shrinkCutMemory()` | Node记忆、缩减关；Arc并非另一个pricing实现 |
| A09 强分支/历史/BKF | `testBranchCandidates()`复用私有节点试探 | 关；只选候选，试探目标和评分不进正式界账本 |
| A10 模型/基/清列 | `cloneCached/restoreBasis/cleanColumns/cacheModel` | 关；单槽、严格兼容；临时清列不是RC永久固定 |
| A11 ng缩减/回滚 | LP support缩减、DSSR恢复、限时加强及旧列/记忆回滚 | 关；ng revision单调，重求Phase-I/II，不继承旧LP/dual/证明 |

上述已有功能均找到生产调用点，不是只有测试类或空开关；但运行时仍须看调用/命中/跳过计数。例如“安全消弧开启但预算预检跳过”和“从未接线”完全不同，二者都不能声称获得提速。

旧无profile入口与本轮baseline也不同：旧入口默认单向、ng/cuts关闭、20万标签、60秒阶段；baseline显式双向、ng8、全树both、400万标签、300秒。新CLI通过 `CONFIG/RUN` 给出实际值，不能只根据“默认”二字比较历史实验。

### 5.1 本轮P1—P4状态，避免与历史A编号混淆

P编号是当前对齐任务的检查点，A编号是历史组件清单；不是又实现一套求解器。

| 检查点 | 当前事实 | 尚不能据此声称什么 |
| --- | --- | --- |
| P1 根割调度 | 已实现，revision 2正式首轮RC101在根完成；并非所有代表例达标 | 不代表所有实例都受益，也不改变子节点普通额度或派车条件 |
| P2 供列/LP | 独立EXACT批次已接线；restart仍可选；历史全层batch64和平滑收益混合 | 不将全层批次实验当独立EXACT批次结果，当前profile仍inherit=16 |
| P3 双向搜索 | 新增Cost双向LIGHT/HEAVY与部分后向恢复；已有拼接界、Capacity及资源证书保留 | 新功能专项通过不等于已提速；未迁SINGLE_RESOURCE；当前profile不自动开启新机制 |
| P4 枚举收尾 | A07生产改善域枚举、完整性门槛和最终MIP池界接线已实现 | 不等于原版全部RC fixing、枚举后列检查与列池管理已相同 |

历史 revision 2 的统一验收使用 `aligned` revision 2：根割调度、桶级拼接界开启，Time切分、batch16、Node割记忆，其余维持baseline。restart、Capacity、平滑等仍可显式实验，但不按实例名称选择配置。速度与正确性分开验收，完整数据只维护在[当时的验证报告](../结果/DVRP性能主链对齐验证与速度结果.md)。

补充的初始全客户RCC只在隔离RootCg入口诊断：C203、R202各开关一次，四次60秒根短测均TimeLimit；两份开启组最后LP快照中的割对偶为0、松弛为正，不能推断全过程对偶均为0。未得到完整根界或上界改善，不接入生产默认；小实例等价性与大例审计见[报告第10节](../结果/DVRP性能主链对齐验证与速度结果.md#10-初始全客户rcc两例60秒根节点隔离诊断)。这不是新增生产车辆数约束或完整BP提速结果。

## 6. RF参考线与弧性能线：共享内核，保留不同语义

RF与四种弧策略使用同一个BP、RMP和节点循环；分支限制在 `branching` 编译，并由加列过滤、标签状态/支配和最终整数复核共同执行，不是仅在主问题删掉旧列。

- RF目前是 elementary、前向、普通/桶图的正确性参考；RF与ng、cuts、双向的组合显式拒绝，不会偷偷切到弧分支。
- 四种弧策略仍可对照；本次性能主线统一使用起点专属有向弧。聚合方式改变连接键及恢复条件，不改变外部起点身份。
- elementary弧分支与ng弧分支需要不同落实方式：ng允许重复连接，1侧通过显式分支行及其dual处理，不能沿用只针对elementary的逐列邻接假设。这是必要的域适配，不是需要删除的“旧版本”。
- 普通标签和单向EXACT保留作回归/消融；LIGHT/HEAVY和EXACT仍共享资源传播。独立枚举、单路径MIP、物理路线审计留在 `test/`，不得为了去重而改成调用生产搜索结果自证。

## 7. 这次核查发现的复杂边界与处理原则

1. **配置确实曾经分散。** 旧性能driver用长位置参数，生产入口公开项少。新profile与生产CLI已收敛；历史driver暂保留以复现旧记录，新对齐实验调用生产入口，不能认为所有旧脚本已经自动使用新profile。
2. **节点循环确实偏重。** `solveNode()`同时协调两阶段、供列、版本重建、可选上界与停止；辅助策略已分到 `node_refinement.cpp`，但还没有完全解耦。保留一个有测试的状态循环比再复制一个“高速CG”更稳；后续拆分应保持输入、输出和状态转移一致。
3. **统计存在兼容重复输出。** 旧 `SOLVE` 和新 `METRICS` 都读取同一 `BpResult`；部分统计还经过CG→BP累计。新字段应先明确累计/峰值/嵌套耗时，不能相加重复计费；保留旧日志不表示重复求解。
4. **所有权已清楚，头依赖仍偏宽。** `node_state.hpp`同时需要RMP、pricing、割和池MIP；这是会话装配点，不要求现在引入插件框架。可继续减少不必要include，但不能把它直接当作运行速度瓶颈。
5. **solver直连已收敛，构建仍可更简洁。** RMP/池MIP通过 `common/solver_interface`，CPLEX/Gurobi实现单选；CMake已有 `dvrp_labeling/dvrp_lp/dvrp_node_cg/dvrp_bp`共享组，但仍有全局include和尾部重组。它主要影响维护/编译，不应混入定价算法提速归因。
6. **完整域与改善域不能混成一个布尔开关。** A06仍有完整图回退；A10删列后允许重新生成。A07另有枚举Complete及最终池界提升协议，不能删除回退或永久禁列后仍输出旧的完整LP证书。

本轮没有发现需要推倒 `StageProblem → Session → NodeSolver` 的理由。真正要避免的漂移是：将未开启当作已提速、将局部/试探结果当全局证明、将测试oracle接成生产捷径，以及为每个新策略复制一套求解流程。

## 8. 与冻结RouteOpt的配置及实际机制对照

> 这是 2026-12-03 的差异快照，保留以解释当时结果。当前割记忆、softbox、双向定价与枚举的接线状态以[组件计划](../计划/RouteOpt组件补全计划.md)为准。

这里比较的是已核验的CPLEX/no-u控制，不是任意GitHub默认值。`packages_dvrp/application/dvrp/test/benchmark/static_gap_baseline.py:14–23,98–111,165–168`固定原版tag及两档配置：type1为CAP_MAIN_RESOURCE、割记忆切换阈值8；type2为SINGLE_RESOURCE、阈值30；两者单线程、稳定化开、gamma=0.1、初始标签640000。该标签数是初始分配，不是DVRP的硬标签上限。已核对 `build/routeopt-paper-20261128/{arcguard-capmain-label640k,clean-arcguard-single-label640k}/source/`，下表七个主流程/定价文件与当前原版哈希相同。

表内原版路径除注明外相对 `packages/application/cvrp/src/`；数字是本轮源码行号。分类中的“可对齐”不表示参数应全部照搬，“缺能力”也不表示已经证明它是主要速度来源。

| 项目 | 冻结原版：配置与实际动作 | DVRP当前及对齐判断 |
| --- | --- | --- |
| 运行口径 | CPLEX、1线程、不输入已知UB；脚本提供外部时限 | **可直接对齐**solver/线程/输入/时限。Gurobi＋cutoff另外报告，不混成一个速度比 |
| 主问题基础行 | `main/src/cvrp.cpp:33`取`ceil(总需求/Q)`，`node/src/node.cpp:41`加入路线数`>=`该值 | DVRP只有客户/外部起点等式，原始起点不限车辆。静态单起点时该下限在合法整数域冗余、却可强化LP；**缺这条强化行，不是缺车辆上限**，多起点不能原式直接套用 |
| 根割批次与停止 | RCC每次最多100；R1分离输入3行割150、其他100、基集上限5。根先RCC、尾停再R1；根据界改善/分支收益/定价耗时停止，必要时Node→Arc或回滚。见`main/include/cvrp.hpp:62`、`main/src/call_cutting.cpp:95,429,475,532` | **同类割、调度不等价**。aligned根最多12轮、每轮32更新、2000万工作、64 RCC/128 lm、每客户24割状态；子节点仍普通额度。原版定价状态容量2048、每点128（选择器预留名额），不能仅把我们的总割数调大就视为迁移完成 |
| 割记忆模式 | `main/include/cvrp_macro.hpp:99`的8/30供`main/src/call_cutting.cpp:396`比较平均路线长度，超过阈值后根节点改用Arc | A08有Arc/缩减，但aligned固定Node。**缺原版自动切换、回滚和完整记忆管理**；这里的30绝不是ng大小 |
| LIGHT/HEAVY | `pricing/include/heuristic_labeling.hpp:18,27,34,40`每次上限30、前后向扩展后拼接；`main/src/cg.cpp:405,457`无新列后升级，试探可按LP列数提前停 | **双向Cost启发式已可选接线**，默认仍前向、每起点16列；另有软限及32次有效软限升级。部分后向/前向可继续拼接，但没有完整定价证明；P2 restart也不是原版现成控制流 |
| EXACT供列批次 | `main/include/cvrp_macro.hpp:123–126`设EXACT低/高档100/1000、LIGHT/HEAVY均30；`main/src/cg.cpp:390–392`按`if_last_cg_type`选档，普通EXACT调用在`:468–470`实际传false，故使用**1000**而非100 | **独立覆盖已实现**：`--exact-batch-size 1000`只改EXACT，LIGHT/HEAVY保持`--batch-size`。完整搜索和最小rc证明不提前终止；profile仍inherit=16。历史全层16→64的混合收益不能代替新开关效果 |
| 双向切分及资源 | `main/include/cvrp_macro.hpp:86–97`：type1容量主资源、比较两资源；type2时间主资源、只比较首资源。`pricing/include/label.hpp:40`及同目录`pricing_functors.hpp:16,36`连可行性/拼接也使用该比较；`pricing/include/exact.hpp:84`按前后标签量乘法调整切分点并考虑转向衰减 | **同名不等价**。DVRP Time/Capacity只改变切分轴，桶仍是时间桶、两资源都检查；0.5是初始比例，默认平衡策略在两向标签量超过2倍时按0.05加减，限制于[0.05,0.95]，兼容配置下复用。原版type2实际含容量资源松弛：`main/src/cg.cpp:334–346`发现整数解不可行且允许改行时调用`VRPTW::addFeasibilityCuts`，其在`main/src/call_cutting.cpp:581–595`加入RCC后返回重解LP/CG，**不只是最终检查拒收**；不得在DVRP简单删掉容量检查追求同速 |
| ng记忆 | 两份冻结`pricing/include/pricing_macro.hpp:50–51`均初始8、加强上限16；`main/src/call_dynamic_ng.cpp:103,147,188`有缩减、DSSR、按耗时/改善停增及回滚 | 初始8/软上限16数值已对齐；**A11缩减→恢复→限时加强/回滚已实现**，默认关。回滚恢复旧列但不复用旧证明；`--ng-size30`不是原版type2设置 |
| LP稳定化 | `pricing/include/pricing_macro.hpp:81,87`开、gamma=0.1；`main/src/cg.cpp:200,449`在启发式阶段建立带界稳定化人工列，调整/移除后转原LP EXACT | A04是启发式dual平滑＋原价复核，aligned关。**数学机制不等价**，不能将`centerWeight`当作原版gamma来调 |
| 消弧、枚举及最终MIP | `pricing/include/enumeration.hpp:185`要求消弧成功及gap门槛；初始相对gap0.008，随后动态调整。枚举后列检查/RC固定，池足够小才MIP收尾；见`pricing/include/pricing_macro.hpp:64,75`、`main/src/call_enumeration.cpp:15`、`main/src/solve_mip.cpp:36` | A07已有独立生产改善域枚举与最终MIP收尾，默认关；只在Complete时把池界提升为节点界。**不能等同原版全部消弧、枚举后列检查/路线固定管理或相同性能**；A05和A10仍不代替A07 |
| BKF/L2B分支选择 | `main/include/cvrp_macro.hpp:37,48`为ML_USE_MODEL且BKF开；`main/src/ml_candidate_selection.cpp:42`接学习选择，`packages/branching/bbt/include/workflow.hpp:93`按阶段选K并更新耗时 | A09有限历史/试探/BKF可选，aligned关；L2B无生产适配。**同名BKF非整套原控制器**，关闭/未迁移与没有触发须分别记录 |

割容量常量另见 `packages/rounded_cap_cuts/separation/include/rcc_separation_macro.hpp:21`、`packages/rank1_cuts/common/include/rank1_macro.hpp:28–30`、其`separation/src/rank1_cuts_selector.cpp:56–65`。表中配额是上限，不代表每轮实际加入该数量。结论应是“按相同瓶颈复现机制并测工作量”，不是“把有相同名字的开关全打开”。

## 9. 怎样读和验证这份导读

建议依次看第1节调用链、第4节所有权、第5节开关，然后按问题进入[基础架构导读](DVRP基础架构流程与方法导读.md)、[节点CG导读](DVRP根节点列生成流程与方法导读.md)、[定价导读](DVRP多起点定价流程与方法导读.md)或[BP导读](DVRP共同BP搜索树与整数恢复流程与方法导读.md)。

架构边界对应测试主要在 `test/refactor`、`test/rmp`、`test/pricing`、`test/branching`、`test/branch_and_price`、`test/simulation`；配置与后端分别在 `test/configuration`、`test/solver_backend`。独立oracle可共享底层solver API，但其建模、路线全集或物理核查仍须与生产搜索隔离。

2026-12-03成熟池调用修复后，CPLEX与Gurobi Release相关专项均 **49/49通过**；这是增量专项，不是完整回归。最新时间、日志、许可证环境与保留失败记录统一见[验证报告第11.5节](../结果/DVRP性能主链对齐验证与速度结果.md#115-成熟池调用修复与双后端专项)。新增机制的Debug、ASAN及全量回归仍待验证，不沿用历史402项通过来代替。

四例、单次30秒的首轮包开关短测已完成，结果及退化见[报告第11节](../结果/DVRP性能主链对齐验证与速度结果.md#11-恢复后的组件增量与四例30秒筛查2026-12-03)；不能据短测声称所有Solomon实例与原版同量级。成熟池修复后的单独RC201复测尚未结论，不混入首轮冻结程序成绩。profile仍是revision 2：新功能默认关，EXACT独立批次默认未覆盖。组件边界由[本轮接口](../设计/DVRP性能主链对齐文件接口.md)和验证报告维护；A07主链补上不代表原版全部变量固定、列检查及资源松弛修复都已等价迁移。
