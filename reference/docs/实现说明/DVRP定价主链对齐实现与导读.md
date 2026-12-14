# DVRP定价主链对齐实现与导读

> 状态：已完成（rev10 当前行为与验收口径；[静态结果](../结果/性能模式静态56例与RouteOpt同机对照.md#106-rev10-验收结论)不代表全部组件等价或动态性能）
>
> 最后更新：2026-12-14

## 适用范围与静态验收口径

这里改的是阶段求解器的供列、定价、割循环、分支与收尾，不是调度模型。原始车场不限车辆数，客户覆盖和每个外部起点的等式不变；外部车辆从承诺任务完成的时刻和位置出发，保留各自剩余容量与直接返场的权利。不同起点不混用路径、价格或记忆。未完成定价、失败的试探和不完整枚举都不能证明节点最优；超时保留已经核查的见证，但不执行下一阶段。

静态对照是单起点、全披露的 Solomon 100 客户 56 例。按[复跑说明](DVRP夜间静态瓶颈批测工具.md)使用同机、同电源的 CPLEX 单线程，无已知上界，每个进程 300 秒。原版固定为 `routeopt-baseline-20261129`；候选每个版本只用一份程序。原版保留已有学习策略，DVRP 不移植学习分支、DeLuxing、混合割和跨阶段学习。

- 倍率为 DVRP / RouteOpt 墙钟，只对双方证优的实例计算中位数，目标 ≤2。按原版证优集合计算同限证优比例 ≥90%、3 倍内 ≥80%、5 倍内 ≥90%。超时不计达标，不按实例挑选版本或用复测覆盖原测。
- 输入与运行参数必须可复核，已报告可行解逐条检查，证优值与参考一致，有效界不得冲突。共载时结合三层调用、分离及后续重定价、全局上下界与实际访问节点数复核。静态验收不等于多起点速度、全组件等价或用户演示验收。

## rev10 从桶序、标签到试探矩阵

三处变化沿同一条调用链生效。没有新增按实例选择的参数，`CONFIG profile_revision=10` 用来区分这次 `aligned` 的实现；`legacy` 和 `baseline` 的版本号不代表仍运行旧的共用标签内核。

1. **P04**：[根列生成](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp)按 ng 的真实进度选择依赖顺序。初始定价保留原序；采用对齐供列和自适应 ng 时，考虑过首次缩减后，双向容量轴或服务开始时间轴只根据已有桶后继重建依赖。改变访问顺序，不缩紧容量边界、不消除可行路线。阶段标识随定价输入传入，不从调用次数或实例名推断。
2. **P03**：每轮建立按端点压缩的 Rank-1 余数及补偿表。桶内比较已筛过端点和价格的标签；跨端点仍按全局割身份转接，访问包含和补偿没有放松。详见[双向导读 §11](DVRP双向精确定价流程与方法导读.md#11-rev10客户内比较跨客户按割身份传递)的余数例子。
3. **A09**：进入引导分支的配对 LP 后，在同一个私有矩阵内由路线一次生成候选边列号与次数。筛选结果送回原评分流程，正式模型不继承试探索引。见[分支导读](DVRP强分支历史评分与BKF模块与方法导读.md#rev10-试探矩阵如何复用候选边列号)。

下列 rev9、rev8 的机制继续有效。单例回放和正式批测的输入格式各自独立，见[单例工具](C203隔离日志对比工具.md)与[夜测工具](DVRP夜间静态瓶颈批测工具.md)。

## rev9 已闭合节点怎样交给枚举或分支

入口仍是 [配置解析](../../../packages_dvrp/application/dvrp/src/configuration/src/solver_profile.cpp) → [节点 BP](../../../packages_dvrp/application/dvrp/src/branch_and_price/src/bp_controller.cpp)。`--profile aligned` 选择主链；[静态 56 例脚本](../../../packages_dvrp/application/dvrp/test/benchmark/run_dvrp_overnight.py) 另传资源、分支、ng 和枚举参数，见[配置表](DVRP统一求解配置与观测模块.md#2-三种配置)。没有动态事件、客户覆盖、外部起点或整数核查接口变更。

1. 正常定价中，前向扩展在确定要留下新标签时才更新记忆，RF 仍提前检查。符合条件的最后一次 EXACT 可以把前后向半程交给本次枚举，不留给另一次定价。条件和价格转换见[双向导读](DVRP双向精确定价流程与方法导读.md#10-rev9一次性把已闭合的半程交给枚举)。
2. CG 在**原始价格**下闭合后，有合法 UB 且进入指定 gap 才尝试 A07。先在同价 ng 辅助表上排除不可能的连接，再按真实容量和完整客户集合找代表。完整时恢复 RCC 和完整记忆 Rank-1，计算最终池整数解和可用下界；部分池无此权限。例：池下界为 950，而已核验上界 949.8，则本节点最多取 949.8；枚举中断时连这一池界也不能取。见[改善域与最终 MIP](DVRP改善域路线枚举与最终MIP.md)。
3. 节点还未关闭且需要分支时，按同一父 LP 检验数分别筛选试探与正式孩子的初始路线，不删阶段目录，不用试探界剪枝。见[分支导读](DVRP强分支历史评分与BKF模块与方法导读.md#rev9-试探和正式子节点分别从哪些列开始)。未迁入学习分支、跨节点持久枚举池或永久变量固定。

## rev8 从列生成到下一次分支

[性能模式结果](../结果/性能模式静态56例与RouteOpt同机对照.md)单列了已核验的范围。下列 rev8 行为在 rev9、rev10 的 `aligned` 配置中继续生效，静态脚本显式选 `--routeopt-policy` 才使用与原版家族相应的资源和非学习分支组合。以下按一次根节点求解说明。

### 1. 分清分桶用的资源和物理资源

[price](../../../packages_dvrp/application/dvrp/src/pricing/src/pricing_controller.cpp) 依据分界选轴。[buildBucketGraph](../../../packages_dvrp/application/dvrp/src/pricing/src/bucket_graph.cpp) 建立双向桶、可行后继和同桶的强连通分量。容量主轴采用与原版一致的计量位置，前向读进入客户前的载重，反向按剩余容量定位。时间主轴用服务开始时刻。切换轴、桶数或阶段时不得误用旧图。普通前向和安全消弧保留原服务完成时间桶。

例如到达时刻 25、窗左端 30、服务 20，对齐供列用 30 确定时间桶，前向标签仍记录完成时刻 50。下一条弧最早从 50 出发。保留 double 时间与实际等待，防止整数编码截断改变可行性。外部起点的时间、容量、车辆行和直接返场继续逐起点处理。

[insertUndominated](../../../packages_dvrp/application/dvrp/src/pricing/include/pricing_internal.hpp) 在开放桶优先检查最近保留的标签。旧标签若支配新标签则移到前端。新标签首次替换旧标签后，仅检查新标签能否继续淘汰余下旧标签。新标签保留成功后才提交删除。跨桶支配可以阻止扩展，同桶标签仍可参与拼接。封桶保持同价相对次序。启发式的同价带不用于放宽 EXACT 证明。

### 2. 从负检验数路线到 LP

[runBidirectional](../../../packages_dvrp/application/dvrp/src/pricing/src/labeling_bidirectional.cpp) 在实际起点上处理前向返场、后向直连以及分界弧。处理前向时已更新的批次门槛由拼接沿用。同一条最优记录不会再次推动门槛。启发式只需选择负列，EXACT 即使没有负列，也必须给出各起点真实最小值。最终路线由独立的序列校验重新计算成本、资源和检验数。

第一次启发式调用单独处理尚未建好对向种子时的供列顺序。后续按起点保留分界弧散列表的槽数，每次仍重新生成弧和标签。重放工具自 v4 保存槽数和轴；v5 增加前、后向必须一致的桶依赖顺序。v3 仅在核验旧图时使用旧分量次序，求解仍用当前次序。原始结构、槽数及起点校验见[重放入口](../../../packages_dvrp/application/dvrp/test/pricing/pricing_replay.cpp)。

[solveNode](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp) 在启用列生命周期管理、未启用额外 LP 复用时，按层比较成本 LP。满足清理条件时先请求原始单纯形重优化，使用同一版原始检验数选择可清理的真实列。删除后重新求解。已经删掉的列仍可由定价生成。扰动初始化和新行检查各自保留独立的工作边界。

### 3. 解释一次停止与下一批割

根节点缩减 ng 后，DSSR 每次完整恢复的耗时分别采样，取最大值作普通加强的参考。若 `ng_decision=soft_time`，该轮已完成，保留结果并停止普通加强。若为 `tail_off` 或 `small_gain` 则记录相对收益停止。若没有可用后继，用 `ng_no_successor` 结合 `ng_repeated` 检查。发生 `rollback` 后恢复旧记忆和可用列，旧 LP 证明失效。阶段硬截止仍停止整个求解。

[分离控制器](../../../packages_dvrp/application/dvrp/src/column_generation/src/node_refinement.cpp) 在根节点依据路线长度均值判断是否直接用弧记忆。容量分界时阈值为 8，时间分界时为 30，超过才切换。显式弧记忆不依赖此阈值。对齐路径先按完整 Rank-1 得分排列，再构造记忆并对实际系数复核。退割可以沿用旧列权重作后续分离参考。旧证书不能证明新行集的最小检验数，重新定价后才更新本轮证据。割后前、后向搜索分别记录耗时，阶段截止和中断回滚仍生效。

### 4. 证界、派车方案和分支

距离按每弧 0.1 网格取值。完整成本定价给出的路线下界可用 `RootCgBound::integerRouteLowerBound` 扣除数值保护量，再上取整到整数方案的成本网格。假如 LP 下界为 0.45、整数最优路线成本为 0.5，另有固定距离 7.035，最终总成本为 7.535。LP 快照仍保留 0.45。固定距离不参与取整，未完整定价、Phase-I 或试探不会因此产生整数证明。仅当有效界与通过物理复核的方案足够接近时才报告整数间隙闭合。

未闭合则进入[分支试探](DVRP强分支历史评分与BKF模块与方法导读.md#rev8-对齐配置怎样选边)，正式子节点分别重新求解。根的每类工作按 `ROOT_WORK` 汇总。阶段方案的改进另由 `UB_PROGRESS` 记录所在节点、耗时和发现来源。余下 `BP_PROGRESS` 字段包括父节点、正负侧、分支对象、逐层试探数和枚举状态。试探时间与节点正式定价分开查看。

[阶段 BP 的 `recordUpper`](../../../packages_dvrp/application/dvrp/src/branch_and_price/src/bp_controller.cpp)和 `METRICS elapsed_seconds` 使用相同的阶段起始时钟。`cg_session` 是列生成期间发布，`branch_probe` 是试探返回并复核后更新，`enumeration` 是从完整枚举的收尾结果更新。因此 `UB_PROGRESS.seconds` 表示该上界**首次被阶段接受**，不反推出子程序内部最早生成路线的时刻。只有最终证优，才用阶段总秒数减首次接受该目标的时间计算剩余证明用时。它包含其后的定价、试探和收尾，不是独立计时器。

## 从节点入口到阶段报告

1. [BpController](../../../packages_dvrp/application/dvrp/src/branch_and_price/src/bp_controller.cpp) 把选取该节点时的树账本上下界存到节点记录。入口界、该节点局部界和最终全局界是三个量。例如兄弟节点仍有下界 19，本节点下界 25 不能把全局下界抬到 25。
2. [writeSolverMetrics](../../../packages_dvrp/application/dvrp/src/configuration/src/solver_profile.cpp) 在阶段结束时读取正式 CG 记录。每个被访问的节点输出一行 `BP_PROGRESS`，包含深度、入口界、节点局部界、三层定价次数、加列与动作。因已有界被剪掉的节点也有记录，但不增加 `METRICS nodes` 的 CG 求解数。强分支试探不混入。
3. 根的每次 EXACT、每层启发式的首轮、每 30 次及其下一次、退出、整数改进和部分 ng 事件写入 `ROOT_PROGRESS`。受限目标 `lp` 不是证明；只有完整成本阶段定价产生 `priced_lb`，有负列时也能给出修正下界。系统保留连续证据和已核查整数提案，均不含阶段固定距离。活动割数来自该次证据的行集，不等于本轮提交数。`ROOT_CUT` 另记分离时的均长和实际记忆选择。 例如初始实列 100、每次 30 列：第 30 次调用前为 970 列，第 31 次调用前才是 1000 列。后者对应原版中间输出的 `it=30`，不是原版层退出时的强制输出。
4. [静态核查](../../../packages_dvrp/application/dvrp/test/benchmark/run_alignment.py) 比对阶段、根 EXACT 记录数、各节点计数和与全局界相关的证据，再交给[夜测](DVRP夜间静态瓶颈批测工具.md)汇总。阶段外部强杀可能缺少收尾记录；旧日志无进度时保留原审计，缺失不解释成零。中间提案只有数值，不能代替最终路线的独立核查。

## 预算检查与可重复定价

在对齐供列路径中，[Budget](../../../packages_dvrp/application/dvrp/src/pricing/include/pricing_internal.hpp) 对扩展、支配、排序和拼接的高频操作共用倒计数。第一次、每到桶边界和长循环中约每 2048 次操作读取时钟。它只降低轮询频率，不增加搜索额度。未启用对齐供列的路径保留原频率。阶段内不同起点仍遵守同一总截止时间；[price](../../../packages_dvrp/application/dvrp/src/pricing/src/pricing_controller.cpp) 在发出完整证明前还会检查。硬截止清除候选和证明，启发式软停可回收有效列但不给证据。改变轮询时刻可改变触限的具体位置，因此[固定输入测试](../结果/均衡模式静态56例与RouteOpt同机对照.md#41-r211-固定成本阶段定价计时频率p03)与限时整程需分开。

## 代表实例对齐：从一次定价到下一轮割（P01—P06）

入口和 v4 路线语义不变。以下按实际调用顺序解释，数字是[实验记录](../结果/RouteOpt对齐迭代验证与速度结果.md)的样本，不用于选择算法。

1. **一次调用的价格只属于这次调用。** `DVRP_PricingController::price` 为本轮组装 `RoundCosts`。[LmPlan](../../../packages_dvrp/application/dvrp/src/pricing/src/labeling_common.cpp) 按惩罚由大到小编译所有非零 Rank-1 对偶，为每个客户准备局部余数槽和基集种子，弧记忆另用多字位图判定连接。切换对偶就重新编译；共享的桶拓扑不保存这些费用。
2. **扩展、支配、拼接读同一份系数规则。** 对 1/2 割，路线 1→4→2 首次命中保留余数 1；4 在记忆内、或两条所需连接在弧记忆内时，到 2 进位，支付一次负割对偶的相反数。离开记忆则前段未进位的余数作废。`extend` 从目标顶点的局部种子出发，只合并前驱的非零项。试探未通过，下一条试探覆盖临时尾部；已登记标签仍可回溯。`dominates` 只看可能多付费用的一侧。`concatenate` 只遍历较短的活跃表：双侧余数都非零才可能跨切点进位；只有剩余费用非负时才可提前拒绝。改善域枚举用同一拼接计算，自己的阈值不改。
3. **同桶只走一趟。** [insertUndominated](../../../packages_dvrp/application/dvrp/src/pricing/include/pricing_internal.hpp) 先比较前缀检验数，只让较便宜的一侧尝试支配，平手先看旧标签。命中者移到开放列表前面。被新标签支配的旧 ID 暂存，等新标签通过额度检查并登记后才失活。资源、访问和分支条件仍须成立；封闭桶排序和扩展队列不跟着移动。
4. **下一轮的分界来自完整搜索。** [pricing_controller.cpp](../../../packages_dvrp/application/dvrp/src/pricing/src/pricing_controller.cpp) 的原版供列路径用前后向存活客户标签数；多个前向分别算，共享后向只计一次。差值严格大于较少端的 20% 才往标签较多的一端收缩。例：分界 0.5、前向较多，下一轮为 0.4；若反过来，步长减半，更新为 0.44，不是 0.5。分界是本阶段资源区间内的比例。根完整 EXACT 更新，启发式与子节点可读取；中断、被放弃的消弧试探不提交更新。
5. **轮次不是割版本。** [node_refinement.cpp](../../../packages_dvrp/application/dvrp/src/column_generation/src/node_refinement.cpp) 同一批 RCC 和 lm-SRC 各保留自己的记录，但只触发一次收益判断。`followCutBatch` 显式跟踪删除松弛割、修复容量、记忆转换这些变更；`finishCutBatch` 只接受同一割对象、模型版本、分支域、目标及精确定价凭证的成本阶段闭合。前一轮提交版本 1、删除松弛变 2，日志就写 `new_revision=1 priced_revision=2`。转弧时重置增益比较，回滚不记收益。节点结束或截止不伪造闭合。
6. **按当时看见的支持路线转成弧记忆。** `rememberRank1Support` 只在根节点实际进入节点记忆 Rank-1 分离前，取权重 > 1e−8 的路线，按权重降序保留最近 20 批。纯 RCC、重建模型或软停时的当前 LP 不额外采样。[convertLmSrcHistoryToArc](../../../packages_dvrp/application/dvrp/src/cuts/src/cut_controller.cpp) 按批次扩充每条割的必要连接，校验已保存的系数。成功后更新旧列再定价；局部构造失败恢复旧域，真实截止报告超时。原始起点、车辆专属外部起点和直接返场仍按同一客户规则计费。
7. **数值保护。** [computeBound](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp) 不把 LP 目标直接当下界。令 n 为客户数，y 为割对偶。割费用的尺度用 `max(Σ|rhs·y|, n·max_j Σ_{c:j∈C_c}|y_c|)`，分别覆盖右端和路线。RCC 内部连接归入到达客户；Rank-1 基集每次命中贡献小于 1，每个记忆段取整至多等于命中次数，跨切点的进位是合并两段所需补差。即便 ng 重复，单路访问数也不超过 n；直接返场无贡献。严格零不产生加法误差，所有非零价格都保留。64 倍机器精度、检验数修正、列质量上界和闭合容差保留。这是浮点安全估计，不是有理数最优性证书。

## 从求 LP 到重新定价（P13–P17）

以一轮节点求解为例：[根/子节点共用循环](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp)取阶段会话的真实 UB、上次闭合目标和当前 RMP。以下只指对齐配置，显式 LP 复用实验仍保留其方法。

1. **P13**：[solveLp](../../../packages_dvrp/application/dvrp/src/node/src/rmp_controller.cpp) 只在成本阶段按本轮请求选择方法。每层首次请求 Barrier，加列后请求 Primal，修复超载后请求 Dual。Phase-I 仍单独处理。请求记录在迭代日志中，不等于求解器内部迭代统计。
2. **P14**：[SoftBox::start / afterPricing](../../../packages_dvrp/application/dvrp/src/column_generation/src/node_refinement.cpp) 首先用入场上界给一对正负扰动定价，零中心。历史节点值非零时宽度为该值除以行数，否则用本次成本 LP 目标除以行数再除 10。先写上一轮中心、再评价本次对偶；宽度大于 1 且未用扰动时减半。HEAVY 无新列时先重解检查，必要时只缩半径；移除后可能重新需要 Phase-I。只有去扰动且重新求解后的 EXACT 可证明闭合。
3. **P15**：在扰动量过阈值时不接受整数提议。扰动均小于容差时，只从真实列提取路线，重算成本、逐车容量、时间、覆盖与分支，不能将扰动目标当 UB。普通供列不按试探的列数阈值升级；均长按阶段历史取样，不作为下界。
4. **P16**：例如 100 个人工变量、9800 条真实列、200 条扰动列。物理列数为 10100；与原版的单人工列比较时只算 10001。分位数样本有 10000 个，实际只准移除真实路线。删除后重建索引，失去当前 LP 证明，必要时回到 Phase-I。
5. **P17**：[manageCuts](../../../packages_dvrp/application/dvrp/src/column_generation/src/node_refinement.cpp) 在完整成本 LP 闭合且割管理开启时，检查普通行的绝对对偶是否严格小于 1e−6。受保护的可行性行不删，手工诊断不走该路径。每批最多一次；更新后以 Dual 重新解 LP 并重新完成 EXACT，不把旧行集的闭合状态当作新行集的证明。

**资源分界。** 单资源仍只能按时间切分。完整资源的容量分界也可用于双向 LIGHT/HEAVY，仍是启发式供列。例：容量 10、分界 5、首客户需求 6，必须保留到达该客户的标签。前缀尚未越界时仍能扩展，一旦越界，保留返场以及到后续客户的连接。后向容量最多为同组最大容量乘剩余比例，实际拼接检查所属车辆。零需求路线即使不越界也能前向返场。在 rev8 对齐供列、关闭安全消弧时，容量分界配套使用容量桶。

**读懂本轮回归中的三个判断。**

- [CLI 三事件](../../../packages_dvrp/application/dvrp/test/simulation/check_cli.cmake)：三阶段都得到合法路线，总距离 28。baseline 报 `LpConverged`。aligned 用完整定价下界与独立路线见证证明整数 gap 已闭合，报 `IntegerGapClosed`；`root_lp=NA`、`root_lp_closed=false` 不能改写成已解完整 LP。
- [割记忆缩减](../../../packages_dvrp/application/dvrp/test/cuts/arc_memory_cg_test.cpp)：查看 `domainUpdatedInPlace` 和下一次求 LP 的阶段。缩减后旧证据作废，冷重建从 Phase-I 开始；原地更新后若列池仍可行，则在新版本上重求 Cost，若不可行则回 Phase-I。历史 action 字符串中的 rebuild 不是实际重建的充分证据。两条路径都要重新做 EXACT。
- [供列重启](../../../packages_dvrp/application/dvrp/test/pricing/layered_cg_test.cpp)：完整 EXACT 找到负列，仍能计算该轮校正下界，这不等于 LP 已闭合。重启要看到所有起点的定价记录、负检验数、真实新增列和对应模型版本；启发式和不完整定价不提供独立下界。

## 2026-12-12：一次 Rank-1 分离从哪里开始（rev6）

**先筛候选，再为入围者求记忆，最后统一选割。** 原来每遇到一条违反的带权基集，就构造记忆、复制并重选整个池。数量大的时候，花费主要在反复处理后来被淘汰的候选。

1. **谁发起。** [effectiveCutOptions / routeoptNextCuts](../../../packages_dvrp/application/dvrp/src/column_generation/src/node_refinement.cpp) 在闭合的 LP 上调用 [separateLmSrcCuts](../../../packages_dvrp/application/dvrp/src/cuts/src/cut_controller.cpp)。仅 RouteOpt 调度、客户数大于 8 且最大基集为 5 时切到新搜索。小域保留原穷举对照，legacy 不改。复用本阶段只读距离矩阵的客户块，不把任何起点当客户。
2. **哪些行参与。** [separate](../../../packages_dvrp/rank1_cuts/src/lm_src_controller.cpp) 校验全部路线；零权重也要校验。按正权重排序，弧记忆搜索只用权重在 [0.001, 0.999] 的支持列。原始与外部路线按客户号共同贡献，各自计次；外部直接返场没有客户贡献。已有割优先重访，保留 ID、记忆类型和旧记忆。
3. **候选从哪来。** 单客户看重复访问，三客户看支持路线中的连接，分别最多取 100、150 条。[generateHighDimensional](../../../packages_dvrp/rank1_cuts/src/rank1_candidates.hpp) 用最近 16 个客户和同路关系构造种子，对每个基集/乘子方案缓存最优排列；按原版增、删、换搜索，6 行种子只能缩到至多 5 行后才能输出。分组按峰值的 10% 过滤，按原版先筛基集和方案，再按带权键排重，每个最终维数最多 100 条。这不是所有新割合计只能取 100 条。
4. **记忆和选择。** [alignedNodeMemory](../../../packages_dvrp/rank1_cuts/src/rank1_node_memory.hpp) 采用原版 EASY 规则：先找所有保系数方案共同需要的中间点，超过客户数加一的 15% 则拒绝，再挑剩余片段代价最小的方案。原有记忆不会缩小。长重复序列或组合过大时用保系数的连续记忆回退。[弧记忆](../../../packages_dvrp/rank1_cuts/src/rank1_arc_memory.hpp) 先逐路线找可行连接，再消去强制弧和冗余方案，跨路线选最小并集后归并为无向边。某路线基集访问达到 16 次、未定弧超过 128 或合并状态超过 1024 时跳过本候选，不删除旧割。这里是分离，不是把节点记忆批量转为弧记忆。首次可用结果作为软中断检查点，完成时统一按实际违反量和状态额度选择；活动割上限 1998、每客户最多 127 个相关状态。硬中断不提交。
5. **下游。** 对每条候选，用全部非零有符号权重重算有限记忆违反量；`commitLmSrcBatch` 再核对 LP 版本、起点、序列、额度、实际系数。新模型仍需求解和精确定价。分离结束不是无其他割的证明，新增行数也不等于删去松弛行后的活跃行数。

例：三条各占 0.5 的路线分别访问 AB、BC、AC，三元割左端 1.5、右端 1。给 AB 前加外部起点不变；若在 A 与 B 中间插入 X，节点记忆需保留 X 才能继续贡献 1。对照以**实际系数**为准，见 [R211 结果](../结果/R211与RouteOpt半小时隔离对比结果.md#10-rank-1-同输入复核)。

## 2026-12-10：N1—N5控制流程接线（rev5）

修改前检查点为`03459d4`。未新增生产文件，未改v4模型、原版源码或动态状态机。下文说明实际接线，尚未完成性能验收；[复测与已知限制](../结果/R211与RouteOpt半小时隔离对比结果.md#9-12月12日rev5复测)。

### N1：阶段开始，根级ng只启动一次

`BpController`创建`StageSolveSession`，节点循环以真实depth和分支上下文识别根，独立根CG也明确为根。`beginRootNg/finishRootNg`记录未启动、运行、完成、中断。adaptive的整套缩减/恢复/普通加强只在根启动，在加割前结束；孩子继承父ng，仍保留分支/消环需要的mandatory strengthening。

例：根ID为73、孩子ID为2和1，仍只有根启动预处理。中断不标完成，显式重试可再次启动，新动态阶段使用新会话；关闭adaptive时保留旧小实例路径。

### N2：域变化，就地改LP并重新求解

节点更新入口优先调用`DVRP_RmpController::updateDomain(ng,cuts)`：删除不兼容列，加删割行，只重算新增/记忆改变的割系数，再补缺列并绑定pricing。客户、外部起点、分支和容量基础行不换。普通ng更新不重算全部割，CutId、真实列ID和solver列号仍分离。

行布局改变前清除软盒；更新后域戳/模型版本变化，旧dual、LP快照及闭合凭据失效。原生API失败使模型不可继续使用，CG记录`domainFallbackReason`后冷建同一目标域。`--domain-updates off`为冷更新对照，不扩成整树模型继承。

例：3客户的三个两客户列原LP为30，加入3SRC后当前列池不可行。`solveLp`在剩余预算内释放人工变量，恢复Phase-I；补入单客户列后Phase-I归零，Cost LP为40。人工量正只要求可行性定价，不能据当前列池判定完整节点不可行。

### N3：加割，按收益/耗时/尾效应调度

`nextCuts → routeoptNextCuts → routeoptCutTailOff`对应固定原版`callCutting/setIfTailOff`。根先RCC，空轮或尾效应转入Rank-1阶段；子节点直接进入含Rank-1阶段。同一闭合LP上的两类批次分别复核后合并发布，不拿一家旧状态覆盖另一家更新。

原版常量映射：RCC每轮100，3行/高阶150/100，Rank-1 pricing容量2048并预留50，每客户状态127；名义改善0.1，剩余gap改善比例0.04，gap区间0.1，尾计数3，分支参考比0.2/0.1。阶段会话按深度/方向几何均值与0.72折扣维护分支收益参考；它只控制搜索努力，不是证明。

aligned不再用原根12轮/32更新、共享2000万步、128活动lm或24状态作为主停止。计数保留观测，真实阶段截止、库内存及标签/目录硬限仍有效；软中断不写成自然无候选。旧调度用`--cut-schedule legacy`。

新割后先求受限LP，按分支参考拒绝弱批次，并删除新加入但松弛的非必需行，再做昂贵定价。受限LP改善只用于调度；有效下界仍要求完整EXACT。分离家族和记忆优化器仍为DVRP既有实现，不宣称逐条等于原版。

### N4：困难重定价，转弧记忆或恢复上一割轮

每个割轮最多保留一个`DVRP_RmpController::checkpoint()`，成套保存LP/真实列、ng/cuts和活动记录。模型复制有新域戳，旧dual/闭合结论不能直接使用，不跨阶段缓存。

根Node新割的EXACT单次软限6秒，Arc及子节点10秒。Node软停时，`convertLmSrcToArc`保持CutId、基集和乘子，利用最多20份根支持解及当前支持路线构造弧记忆，就地重算系数、绑定pricing，并取消这一次转换重试的软限。不同车辆分别从零余数开始，直接返场无客户贡献。

后续Arc割轮软停，恢复上一割轮模型及域，再重求LP和EXACT。历史有效整数域标量界`retainedLowerBound`与恢复模型当前LP值分开。真实阶段超时、数值错误和资源失败不会冒充回滚成功/最优。本轮没有复制原版完整弧记忆优化器、枚举池或last-half链。

### N5：发现合法方案，立即发布全局UB

`captureLpIntegerWitness/solvePoolMip → StageSolveSession::publishIncumbent → BP observer`。会话按实际StageData身份和物理资源复核，采用更好方案后立即通知BP；后续pricing读取`upperBound()`，不依赖safeArcs，也不等节点返回。独立NodeSolver同样有本地阶段账本。

例：CG第10秒找到1500方案，后面的定价立即读1500，不等节点第13秒返回。兄弟方案违反当前强制弧时，仍能作全局标量UB，但不会成为当前节点可行路线。完整定价界达到它可结束该分区，证书单独保存`pruningUpperBound`，不伪造本节点incumbent。新阶段不沿用旧见证，阶段超时仍停止动态派车。

主候选及夜测脚本不再额外强制pool-MIP；CLI显式`--pool-mip on`仍可开启，预算不增加。

### 用户门禁与观测

新用例复用现有文件：`dvrp_node_session_alignment`、`dvrp_rmp_reuse_domain`、`dvrp_cut_bp_routeopt_schedule`，并扩展配置/Python工具检查。覆盖根/孩子/阶段隔离、及时UB、篡改见证、就地/冷建、Phase-I、软盒/行列映射、Node→Arc及确定性软限回滚；仍用独立全集LP/MIP和段计数系数oracle。

```powershell
python -B packages_dvrp/application/dvrp/test/benchmark/run_r211_diagnostic.py --seconds 1800 --validation smoke
python -B packages_dvrp/application/dvrp/test/benchmark/run_c203_diagnostic.py --seconds 1800 --validation smoke
```

两命令请串行。各自在新隔离目录编译、门禁通过后跑原版/新DVRP各最多1800秒，不续用旧ready批次。完整Release门禁可用`--validation full --prepare-only`；Debug/无solver/Gurobi仍未验证。

CONFIG回显revision 5、cut_schedule、domain_updates和pool_mip。METRICS新增root_ng_runs、lp_domain_updates/fallbacks/cold_builds、cut_arc_conversions和cut_round_rollbacks；私有时间线记录域更新/转换/回滚。返回summary.md/json；编译或门禁失败返回相应validation日志。12月12日用户已完成 R211 冒烟复测和配对；摘要文字仍写 revision 4，应核对 CONFIG。

## 以下为rev4及以前的实现背景

## R103校验修复（2026-12-09，专项验证通过）

调用链不变：`NodeSolver → DVRP_RmpController::solveLp → readOptimal → verifiedRouteReducedCost`。`readOptimal`先保留CPLEX原始对偶和检验数，再把允许的微小正割对偶投影至0；`verifiedRouteReducedCost`用原始对偶检查原始检验数恒等式，用投影对偶检查非负性和互补性，返回投影检验数供pricing/界计算使用。不是将负检验数随意截成0，也没有放宽原有检查容差。

一个合成校验例：某条零权重列的原始重算检验数和solver检验数都是0，投影三个微小正对偶后变成`1.2e-6`。原代码混比这两个口径会拒绝；现在原始恒等式通过，投影后非负且lambda为0，仍单独通过互补性检查。这解释代码缺陷，不是声称旧R103已记录到该组数值。

若仍失败，`readOptimal`读取实际失败列的目标和行系数，与模型缓存对照。系数/索引不符直接停止；只有实际矩阵一致的数值检查失败，`solveLp`才在本次剩余预算内调用CPLEX `refineLpForVerification`一次。它临时采用更严格的`1e-9`容差、数值强调、冷启动dual simplex，随后恢复共享环境参数；完整重读和所有校验成功才输出LP结果、允许Phase-I切换或继续定价。超时不输出证明，二次失败保留两次诊断并停止。Gurobi没有新增恢复策略。

原始/投影检验数缓存分开保存，清列也不再混比。新的stderr诊断包含实际列号、模型版本、客户序列、两套检验数和矩阵一致性；数值重求不修改路线、割或分支。Error状态的METRICS在脚本中先解析后审查，保留指标不等于允许错误继续运行。

用户命令和停止边界见[夜间工具R103验证入口](DVRP夜间静态瓶颈批测工具.md#r103修复候选与用户验证入口)，实际门禁/求解成绩只维护在[统一汇总](../结果/DVRP性能测试汇总.md#52-12月3日夜测与r103修复)。该专项已由用户验证通过，不证明全部输入正确，也不能唯一还原旧日志没有记录的失败数值。

## 1. 本轮改了什么

目标是替换C203诊断发现的非业务必要偏移，不新增另一套求解器。原版来源仍为固定基准；实现位置均在`packages_dvrp`，原`packages/`、实例和动态状态机未改。

| 环节 | 本轮代码行为 | 保留的区别 |
|---|---|---|
| 负列收集 | 增量门槛、标签对暂存，排序后再回溯；近等rc只筛供列 | 完整最小rc及其路线独立保留，不以批次上限停止EXACT |
| LIGHT/HEAVY | aligned每起点最多30列；不再绑定32次生产性软限升级，按零新增或LP列数阈值退出 | 阶段截止和标签硬上限仍有效；不是无限启发式 |
| 双向拼接 | Time切分先记录跨界连接，不再遍历全部前向标签×全部客户 | Capacity切分保留原有覆盖逻辑；多起点保留兼容性分组 |
| 资源 | single模式只以时间参与资源可行性/支配，载重仍记录；RMP接收容量松弛列 | 外部车辆增加专属容量行，原始车辆整数超载触发RCC修复；最终见证严格复核 |
| 稳定化 | 真正的有界正负LP扰动列，调整中心、delta/gamma，EXACT前删除 | 保留两阶段人工变量；旧对偶混合是另一开关，不称作软盒 |
| 界与停止 | 完整EXACT后可发布有效下界，以物理整数见证闭合整数gap | `IntegerGapClosed`与`LpConverged`分开，不假称已闭合LP |

这些是当前代码行为，已有用户专项及静态分批运行证据，但不是完整等价或整体速度验收结论。成绩统一见[性能汇总](../结果/DVRP性能测试汇总.md)，范围只维护在[执行计划](../计划/RouteOpt定价主链实质对齐计划.md)。

rev4的清列和延迟登记已有对应用户运行证据，详见[统一汇总的C203配对](../结果/DVRP性能测试汇总.md#51-c203与routeopt的隔离配对)。后文“本轮未运行”指初次代码交付时Agent未运行；用户后续结果不等于全量回归，多起点及大例兄弟回收仍待验证。

## 2. 从入口到定价：谁调用谁

调用链没有改变：

```text
solve_main → SimulationController → BpController
           → NodeSolver：RMP求LP → LIGHT/HEAVY/EXACT → 加列/重求
           → 独立整数复核 → StageSolution → 原动态执行层
```

`makeSolverProfile("aligned")`选择revision 4候选配置；`baseline/legacy`保留原默认策略。`--resource-mode single|full`、`--softbox on|off`和`--column-lifecycle on|off`可作显式控制，实际参数写入CONFIG/RUN。rev4只在rev3主链上接入下面的列生命周期，不隐式开启A10模型克隆或改动LP方法。

阶段输入仍是客户、原始起点、外部起点的时间与剩余容量、共同终点。没有给`StageProblem`加入LP状态；新增资源域和容量对偶通过`RmpOptions → RmpLpResult/RmpDuals → Pricing`传递。

源码：[配置](../../../packages_dvrp/application/dvrp/src/configuration/src/solver_profile.cpp)、[节点求解循环](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp)。

## 3. RMP：人工变量、软盒列、真实路线分开

`DVRP_RmpController::solveLp`仍核对稀疏行系数、原解、对偶、检验数和目标。Phase-I人工变量只负责启动；人工量为0后进入真实成本阶段。

`setSoftBox(center, delta, gamma)`在每行添加正负扰动列，成本为正负中心价格加delta，变量有界。节点循环在启发式阶段更新中心，必要时缩小delta或gamma；`clearSoftBox()`删除这些列并重映射真实路线的LP列号。随后必须重求原LP，才允许EXACT证明。

扰动存在时，路线权重不必满足原覆盖等式，不能当完整派车方案；也不能将扰动LP目标当节点下界。池MIP、清列和完整证书不消费该扰动快照。真实路线ID不变，solver列号可能改变，`readOptimal`按实际列号读取lambda。软盒存在时不导出/恢复原模型的基。

源码：[RMP](../../../packages_dvrp/application/dvrp/src/node/src/rmp_controller.cpp)、[轻量契约](../../../packages_dvrp/application/dvrp/src/stage/include/optimization_data.hpp)。

### 3.1 K5：活动LP与继承目录分别管理

原版`optimizeLPForOneIteration`会在LP超过10000列且目标改变时调用`cleanIndexColForNode`，默认保留分位0.67。DVRP节点循环采用同一触发原则，调用`cleanColumnsRouteOpt`：读取当前模型rc，对真实路线取分位门槛，删除高于门槛且大于容差的列。DVRP的逐行Phase-I列和有界软盒列不是路线，不参加分位和删除。没有“一次/1000条”上限，也不要求启用模型/基继承。

`removeColumns`压紧模型内真实列ID与solver列号；CG丢弃旧LP快照及其列映射，保持当前LIGHT/HEAVY/EXACT层级、软盒中心，然后重新求LP。pricing图/允许路线集合不缩小，所以这不是永久变量固定，已删路线仍可生成。已经独立核查的整数见证和完整定价得到的标量有效界不因清列消失。

`StageSolveSession::remember`在新生命周期模式下只于闭合节点导出继承池时调用，不再每轮登记临时列；中断时不额外登记临时继承池，不影响保存独立整数见证。目录ID与模型内列号仍完全分离。

`BpController`在节点边界使用BBT的只读`forEachOpenNode`收集全部活动/排队节点引用，再调用`collectRoutes(keep)`。该方法先验证所有keep ID存在，再删除无人引用的路线。目录采用稀疏ID存储，回收后ID不复用，同一序列将来重新登记可以获得新ID。10万额度约束当前保留的不同路线，而不是累计生成次数；所有仍有引用的路线真实超过额度时，依然报告ResourceLimit。

例：CG累计生成20万条路线、反复清理后只剩1万条继承列，就只登记这1万条。两个孩子共同使用的ID不回收；一个孩子结束后，仍被另一个孩子引用的ID保留。独立使用NodeSolver的外部调用者必须自行提供完整keep集合才能显式回收，模块不能猜测外部还有哪些引用。历史目录之外的独立整数见证、LP模型克隆、ng回滚快照各自持有路线值，不会被目录回收修改。

日志区分`added_columns`（累计供列）、`lp_columns_removed`（累计LP删除）、`catalog_routes/peak/retired`（存活/峰值/回收）。本轮新增门禁覆盖反复清列与重生成、软盒列号、兄弟引用、过期ID拒绝、存活额度和继承；未运行，不能引用rev3成绩。

源码：[会话目录](../../../packages_dvrp/application/dvrp/src/node/src/node_state.cpp)、[CG](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp)、[BP引用根](../../../packages_dvrp/application/dvrp/src/branch_and_price/src/bp_controller.cpp)。

## 4. SINGLE_RESOURCE如何保持DVRP容量语义

`relaxCapacity=true`允许标签/RMP暂存容量不合法的路线，但不放松时间窗和起点身份。每个外部起点k另外有：`sum(load(r) * lambda_kr) <= remainingCapacity(k)`。

例如外部车A剩余容量5：后续需求7的路线可以是松弛列，但其权重不能为1；最终A恰好选一条路线时，上式保证其需求不超过5。该行对偶按需求累计到A的检验数，不能给其他起点共用。

原始起点没有逐车选择等式。若原LP给出整数方案且原始路线超载，节点循环为其客户集合S添加容量RCC、保留路线、重建并继续求解。例如Q=10而路线服务需求6+6，S的内部连接数1超过`|S|-ceil(12/10)=0`，该路线不能再以权重1进入整数解。修复割标记`requiredForFeasibility`，活动割管理不能将它退休。

真实整数解均满足这些容量行/割，没有排除合法派车方案。松弛LP可以更低，不要求与严格容量路径LP相等。预算耗尽或不能新增修复割时报告未完成/错误，不冒充解决了容量问题。`validateIntegerRoutes`始终按真实容量逐路线复核。

后向标签仅在起点分支、容量对偶等兼容时共享。最终枚举仍枚举物理可行路线；池MIP过滤超载/重复客户列，不直接派遣松弛列。

## 5. 拼接与供列的实际方法

`Work::extend(parent, j)`检查弧、时间和记忆后，若下一客户完成时间跨过Time分界，只保存`(parent索引, j)`，不继续保留跨界前向标签。`JoinCollector::join`查询这些连接的后向桶；整条路线位于分界前时由前向直接返场表示。分界相等、等待和晚出发外部起点有专项用例，当前未运行。

`JoinCollector::add/cutoff`维护候选与门槛。aligned路径不在每次查询时扫描1000条候选，也不在每个标签对上恢复整条路线。最小值见证独立更新；候选先存标签索引，完成后排序、筛近等rc，再回溯并复核成本。

K条候选不是全局前K条承诺，也不是精确定价停止条件；资源中断不能发布完整最小值证明。

源码：[前向扩展/恢复](../../../packages_dvrp/application/dvrp/src/pricing/src/labeling_common.cpp)、[双向收集/拼接](../../../packages_dvrp/application/dvrp/src/pricing/src/labeling_bidirectional.cpp)、[后向扩展](../../../packages_dvrp/application/dvrp/src/pricing/src/labeling_backward.cpp)。

## 6. 用户运行：先门禁，再两边各30分钟

遵照用户要求，本轮rev4没有执行构建、测试或求解。脚本在用户执行时才构建副本并运行9项smoke检查（在原8项上增加K5），失败即停止，不继续长测。请使用默认新目录，不用旧批次续跑新代码。

```powershell
python -B packages_dvrp/application/dvrp/test/benchmark/run_c203_diagnostic.py --seconds 1800
```

默认新建唯一目录，不传旧目录，不需要先提交或回退。两程序串行，每个进程外部最多1800秒；准备、构建与小测试另计。`--validation full`替代默认smoke运行完整Release配置；Debug/ASAN/Gurobi不在该命令中。

运行后交回`summary.md/json`；构建/门禁失败则交回`prepare-*/dvrp-build.log`或`validation-*.log`。完整说明见[C203工具](C203隔离日志对比工具.md)。

新增用例覆盖分界0/0.5/1、批次1/16/30/1000、plain/bucket最小rc与独立枚举，以及单资源BP对照完整物理集合划分MIP、软盒删除和资源释放。上述smoke用户已运行通过；仅CPLEX配置，不等于CPLEX/Gurobi全量回归。

## 7. 尚存边界

- 仍使用稳定索引、double服务完成时刻、现有桶/SCC及资源预算；原版完整共享池扩容重试、last-half完成池等尚待差异核销，不假称已齐。
- 路线库10万条、标签显式硬上限未提高；rev4目录改为存活路线计数，并非取消资源停止。仍可能因排队引用太多、LP退化或时间预算而未完成。
- 供列、清列和资源策略改变路线轨迹；旧成绩不是当前rev4成绩。C203历史63.506/710.493秒为rev3之前诊断，rev3的48.438/87.196秒也不作为rev4结果。
- 全量回归、四弧深分支、多阶段、Debug/ASAN及两个solver的新组合均未运行。未验证前不称稳定版本或承诺原版速度。
