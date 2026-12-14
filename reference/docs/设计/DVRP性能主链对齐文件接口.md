# DVRP性能主链对齐文件接口

> 状态：已完成（本次 rev10 接口与接线；[静态证据](../结果/性能模式静态56例与RouteOpt同机对照.md#106-rev10-验收结论)）。标有“隔离”的方案只记录对照边界，生产行为见[主链导读](../实现说明/DVRP定价主链对齐实现与导读.md)。
>
> 最后更新：2026-12-14

## 均衡模式同机对齐（2026-12-12）

- 2026-12-14：rev10 以 rev9 为起点，已采用下面隔离对照中的 P03 活动余数、已筛对和访问集合，P04 按真实阶段切换到实际后继依赖，以及 A09 私有 LP 边列索引。P04 整数容量边界不纳入。共用既有 3 个生产头、9 个生产实现（含配置和命令行）、10 个测试或诊断文件（含按局部槽核验的弧记忆测试）；没有新入口或持久图。旧程序及历史 v1—4 回放格式保留，v5 在图校验前记录顺序 0/1。用 5 客户、2 个外部起点、102 条混合记忆规则（均为客户割）验证跨字长、跨顶点及改变对偶排序；已完成单版本静态对照，未更改默认配置。

- P03 带割直接索引（隔离）：对照 `packages/rank1_cuts/chg_rc_getter/src/update_rc.cpp`，在独立副本的 `pricing_internal.hpp`、`labeling_common.cpp` 保留按端点压缩的余数数组，让 `lmActive` 与状态数组使用同一局部槽。每个端点的只读表由本轮价格建立，保存局部槽对应的全局割编号和补偿；同端点支配直接查两个余数，跨端点转到全局编号后才查弧和另一端。扩展遇等于分母时删除本次余数，下一次仍可重新激活。例：同一割在两端分别是局部 2 和 0，不能用 2 查另一端。既有 `bidirectional_test.cpp` 用重叠记忆及不同价格顺序与完整路径复算比对；历史快照比较最低检验数、候选顺序和搜索计数。不触及当前 V9 正式代码与数据。

- P03 已筛对（隔离）：`pricing_internal.hpp`、`bidirectional_internal.hpp` 声明受约束的 `dominanceCore`。参照 `dominance.hpp::doDominance/checkIfDominated`：同桶插入和 `labeling_bucket.cpp` / `labeling_backward.cpp` 已完成端点、方向和检验数检查，直接进 `labeling_common.cpp` / `labeling_backward.cpp` 的资源与状态判断。例：同终点 rc=2 可以尝试支配 rc=3，仍需资源和 Rank-1 补偿可行；反向不进核心。独立枚举的两标签即使物理成本有序，检验数仍可能相反，因此常规 `dominates` 继续完整检查。保留比较计数、硬截止和通用分支；`bidirectional_test.cpp` 核对异端点、劣价、同价和未决分支。

- P03 访问集合（隔离）：只在 `labeling_common.cpp`、`labeling_backward.cpp` 按原版 `dominance.hpp` 比较 `((A & B) ^ A).any()`，非空说明 A 有 B 中不存在的位；数学上与 `(A & ~B).any()` 相同。例：A={1,3}、B={1,2}，交集为 {1}，异或得到 {3}，拒绝支配。沿用 1002 位宽与 RF、余数及访问上限判断，`bidirectional_test.cpp` 以交叉及包含样例检查正反向。固定价格下的非计时工作量也应相同。

- P04 按保留弧重排（隔离）：原版 `arc_elimination.hpp::eliminateBucketArcs` 后从实际后继重建 `getTopologicalOrder4OneBin`。对齐副本先只研究这一差异，不做基于 gap 的消弧。在 `pricing_internal.hpp` 区分图序；在 `pricing_controller.cpp` 中，对原版供列的双向容量/服务开始时间图，用 ng 初次更新（revision > 1）作为初始定价之后的诊断切点。换序计入正反图缓存键。它是可重复的代理事件，不表示原版总会在此消弧。原始、Completion 与历史重放校验不切换。`bucket_graph.cpp` 保留两版完全相同的物理后继，重排版只从这些后继取同桶依赖。例：客户 1 和 2 间有 0 距离，但时间窗不交，只有 1→2 可行；排除不可用的 2→1 后不再强迫二者在同一强连通分量。`bidirectional_test.cpp` 双向验证、变更前后缓存、重放兼容及小实例独立复算。

- P04 第二步（隔离）：撤掉用 ng 版本号做代理的做法。对齐主链 `root_cg_controller.cpp` 从现有自适应 ng 进度 `reductionConsidered` 派生 `PricingOptions` 的实际顺序标志（`pricing_controller.hpp`），传到 `pricing_controller.cpp`，只用于对齐双向资源轴，不能改可行弧或界。初始为 0，已有根闭合后的恢复与继承会话为 1；空图、普通完成时间轴不切换。重放从 `c203_trace_patch.py` 获取实际图序，v5 的 `ORDER 1` 让 `pricing_replay.cpp` 以真实后继预检和重算，旧格式不推测新顺序。测试 `test_c203_diagnostic.py` 检查注入，`bidirectional_test.cpp` 检查同一 ng 下两种拓扑缓存的切换。

- P04 整数容量边界（隔离）：只改 `bucket_graph.cpp` 和 `bidirectional_test.cpp`。对齐 `getTopologicalOrder4OneBin` 的前向严格上界、反向闭下界。若当前定价用容量轴、已进入重排，且 Q 及各项需求为 [0,2^52] 内整数，0 起累加与 Q 减去后缀载重在可行域内均精确；剩余容量仅限制路线，不加入累加值。实际桶 [lo,hi) 上整数最大差为 ceil(hi)−1−ceil(lo)，末桶为 Q−ceil(lo)。需求超过此差时不连同桶依赖。例：[0,8) 只能容纳载重 0 到 7，需求 8 可以跨桶，不能成为桶内边。保留实际后继和零需求；StageData 已验证容量、需求为整数，Q > 2^52 时保留旧依赖。

- A09 LP 试探（隔离）：对照 `call_branching.hpp::obtainBrcMap/obtainBrcCoefficient`，仅在 `rmp_controller.cpp` 的模型私有 Impl 上按需构造边 → (求解器列号，出现次数) 稀疏表。沿用 routeBranchArcs；列 7 为 O→3→5→3→终点时，聚合无向 3–5 对应 (7,2)，起点与返回仍分开。仅试探临时行保留该表，其余矩阵变化使其失效，不向克隆、子节点或启发式定价借出。索引构造计入原试探时限。外部接口不变，`branch_probe_test.cpp` 检查 LP 两侧、缺边、增删列和跨起点。

- 对照批次的求解器与输入在 `build/g8p` 单独冻结。沿用既有性能入口，按真实电源标识核验。原版二进制相同，性能报告只在同一电源方案内比较。并发使用机器时把 CPU/墙钟比作为复核标记。原始观测和复核结果分开保存。
- P03 同桶首次替换后仅检查新标签能否淘汰余下旧标签，参照 `dominance.hpp::doDominance` 第二个循环。修改已有 `pricing_internal.hpp` 和 `bidirectional_test.cpp`，无新增类或文件。例：新标签 (rc=2, 时刻=2) 淘汰 (5,5) 后，(1,10) 无法被新标签淘汰，直接保留。EXACT 仍需完整支配证明才能移除旧标签。所有替换等保留新标签成功后一次生效，超额中止不得改原桶。无对齐供列时维持旧流程。
- P03 按层级定型（隔离）：参照 `dominance.hpp::doDominance<dir,pricing_level>`，在 `pricing_internal.hpp` 里只给同桶插入分派一次 LIGHT、HEAVY 或 EXACT。前后向现有 `labeling_common.cpp`、`labeling_backward.cpp` 共享各自的按层级比较实现，`bidirectional_internal.hpp` 只补反向声明。例：同价且较早的旧标签在 HEAVY 时查资源，EXACT 时仍需 ng/分支、访问上限和 lm 支配补偿；新标签不因层级定型取得额外优势。`bidirectional_test.cpp` 覆盖三层分派及替换失败不改桶。冻结重放核对最低检验数、见证、整批和标签工作量，不改价格/容差/合法域。
- P03 前向记忆（隔离）：原版 `pricing_functors.hpp::updateLabel` 先判是否重复和资源可行/是否跨界，再做新访问集与 ng 集的交。仅在 `labeling_common.cpp::Work::extend` 与 `bidirectional_test.cpp` 对照。例：1→2 跨界时只收集父标签 ID，不修改父记忆；若不是跨界，ng1 下新集合只有 2。Ryan–Foster 的提前排斥、弧限制、费用和 lm 状态不改变。固定输入重放要求候选、计数与最低检验数不变。
- 旧归档兼容只改 `pricing_internal.hpp`、`bucket_graph.cpp`、`test/pricing/pricing_replay.cpp`。v3 用原有序 SCC 核验输入，v4 校验当前顺序和起点槽数。验证后求解始终用当前图。损坏的顺序必须拒绝，最小检验数、见证和所有候选的独立复算须通过。

- R207 的 ng 停止诊断使用现有 `root_cg_controller.hpp/.cpp`、`solver_profile.cpp` 和 `test/ng/ng_adaptive_test.cpp`、`test/configuration/solver_profile_test.cpp`。保存已闭合恢复轮或加强轮的耗时、参考时长和停止原因。例：DSSR 最慢 2 秒，普通加强 2.1 秒，软因子 1、硬因子 2。保留已闭合的加强结果，记录软时间停止。若是 4 秒硬截止，仍需恢复旧状态再定价。只在收尾输出，先不通过放大预算改变算法。
- A11 隔离对照。沿用现有 `node_cg_internal.hpp`、`root_cg_controller.cpp`、`node_refinement.cpp` 和 `test/ng/ng_adaptive_test.cpp`。仅在对齐且自适应时，第一组将可选加强的计时起点移到过滤旧列和重建后。DSSR 参考 2 秒，重建耗时 0.2 秒，随后 CG 耗时 1.9 秒，只计后者作比较。第二组按原版 `SOL_NG_X_TOLERANCE` 筛选重复列，权重 0.00001 在可选加强和 DSSR 中跳过，0.0001 保留。强制消环和最终整数检查继续考虑所有正流量。单独核验计时边界、微小权重、强制消环、硬限、未取得后继时的回退。每组只改一个条件，保留阶段硬截止，改动先限于实验副本。 计时组另在既有 `root_cg_controller.hpp` 保存本轮被剥离的准备耗时，`solver_profile.cpp` 只在阶段结束时随引发下一次加强的进度行输出 `ng_next_prepare_seconds`。以原计时点和新计时点的差值计算，避免另加一次读取时钟。
- A11 只读影子核查（不进生产）：`build/g8p` 副本既有 `ng_route.cpp` 在 `strengthenNgSupport` 中使用同一批、同次序的环，另算 `findNGMemorySets` 的按 ID 遍历、遇到大小等于 16 就停止，以及既有整环规则用 16 作为软上限的差异。只输出与当前选择的对称差和峰值，不把两份集合写回状态。例如大小 15 的中间客户刚新增一个记忆位时，影子模拟才中止本环其余位；仍以实际计算的完整新域重定价，不能用此影子模拟作正确性判断。
- A11 编号遍历（隔离）：沿用 `ng_route.hpp/.cpp` 和 `node_refinement.cpp`，仅对 aligned 自选加强在 `strengthenNgSupport` 增加有界编号遍历。按内部客户编号扫描一个周期的不同中间客户，达到 `softMaxSize` 即停止该周期；已满时不再添加。例：3→17→8→5→3，初始只含自身、上限 2，若 5 的内部编号最小，则只把 3 加到 5 的记忆，不声称该环已经消除。`test/ng/ng_adaptive_test.cpp` 核对重复调用不越界、同起点/外部 elementary 路线不丢失以及强制消环仍能排除这条路。DSSR、强制加强及旧入口维持整环处理；发布状态后域版本照常更新，重定价或按原流程回滚。
- A11 缩减支持图（第三个隔离对照）：已有 `ng_route.hpp/.cpp` 的 `reduceNgBySupport` 增加默认关闭的对齐参数；`root_cg_controller.cpp` 仅在 RouteOpt 调度下传入。输入为本次同序路线及 LP 权重，局部累加非车场客户对，不保存到下一次 LP。参照 `call_branching.hpp::obtainSolEdgeMap` 过滤权重小于 1e-8 的列，按出现次数在两个方向求和，按 `call_dynamic_ng.cpp::reduceNGSet` 与旧记忆相交，只保留总量严格大于 1e-6 的相邻客户及自身。例：两个方向各 0.6e-6 合计后保留，单向等于 1e-6 则移除。测试沿用 `ng_adaptive_test.cpp`，覆盖权重门槛、重复边、外部起点与客户键重名、自身、原策略和 elementary 可行性。只缩减记忆，不删实际可行路线，不改变后续强制消环或阶段预算。
- A11 删列后预热（仅隔离对照）：原版 `deleteColumnByNGMemory` 在补单客列前先对偶单纯形重优化。复用 `rmp_controller.hpp/.cpp` 提供一次不返回对偶、证明或方案的限时预热，只在 `root_cg_controller.cpp` 中自选 ng 加强 / 恢复实际删列且原地更新时用；后续仍补初始列、核对 LP 和完整重定价。`ng_adaptive_test.cpp` 中两条循环列全部删去后当前列池不可行，补回单客列才重新求解，禁止把预热的暂时不可行传给 BP。无原版大 M 列，不改变两阶段可行性恢复或硬截止。
- A07 完成表资源对照（仅实验副本）：在既有 `enumeration/src/node_enumeration.cpp` 传入本次闭合价格供辅助 ng 表使用，保留 `physicalDuals` 给完整路径枚举。原 LP 只按时间定价时，辅助表按同样方式放松容量，查表不能再用被放松的载重删候选；主枚举仍在实际起点逐弧、拼接和整条验算时检查容量与外部起点行价格。例如剩余容量 2、替代后缀载重 3，只能说明该辅助界不足以剪枝，不代表存在可行路线。复用 `test/branch_and_price/node_enumeration_test.cpp` 的独立集合划分对照和两类记忆、直接返场、强制找改进解、预算中断，不改变外限及标签额度。
- A07 访问资源证明（隔离）：`node_enumeration.cpp` 在对齐的 ng 辅助表里沿用 `resourceCertifiesVisitLimit`，每起点分别证明，反向表只取本次同一起点证书。仍保留访问次数硬限制、真实枚举成本和成员记忆。例：三客户每次服务 26，时域 100，第四次服务已不可行；零服务且单时间资源时仍比较次数。`node_enumeration_test.cpp` 与独立集合划分全枚举、同一输入的无表结果核对，包含多起点、单时间资源和不同服务时长。
- A07 扩展顺序（隔离）：参照 `pricing_functors.hpp::updateLabel` 和 `enumeration.hpp`，只在辅助 last-half 与有表的真实枚举中，将原 `possible` 提前到资源检查后、计算新 Rank-1 状态前；只读上一标签、目标、时间和对向已封闭桶。既有 `pricing_internal.hpp`、`bidirectional_internal.hpp` 给 `extend` 增加可选只读筛查，入口由 `node_enumeration.cpp` 中的本次完成表提供。`labeling_common.cpp` 和 `labeling_backward.cpp` 拒绝无补全的扩展；成功返回的每个标签仍携带完整费用和余数，不暴露半构造标签。例如接客户 17 时必须先找到相容后缀，随后才能计入新余数和支配。`node_enumeration_test.cpp` 对照未筛选版本与独立全集中每一个起点和客户集合的最低成本、完整门槛、资源与截止；普通 CG 和无表流程不使用筛查。
- A07 代表路线收集（隔离）：`enumeration.hpp::checkGroupInner` 的 `Tags` 先按客户集只留最低成本的标签对，枚举完成后再回溯。DVRP 仅修改既有 `node_enumeration.cpp` 和 `node_enumeration_test.cpp`，无新文件。集合仅在同一起点、完整访问记忆、相同分支行系数且 `routeAllowed` 通过后合并；外部 42 的路线不可替代同集合的起点 3 路线。按原行驶顺序加总成本，精确同价按原字典序，保留原首次发现的列序。保留下来的每列都要独立重算物理可行性和全部割价，通过后才发布给最终 MIP。未完成或任意异常清空全部局部结果。用无表枚举、独立全集、不同起点、割和分支、紧上界及时间/标签/路线额度对照。
- A07 / P03 读时钟（隔离）：`pricing_internal.hpp` 仅在当前枚举 `Budget` 中复用按桶定价的计时间隔，`node_enumeration.cpp` 仅在使用 ng 完成表的本次调用启用。不要改 `PricingOptions::routeoptSupply`，否则价格分配与时间轴都会变。每次扩展仍扣步骤，内层最迟 2048 次工作检查硬限，真实枚举队列/进入起点/提交前强制检查；例如中途已找到外部直接返场、但下一起点触发硬限，结果仍不得使用。复用两秒、100 万标签和原路线上限，沿用 `node_enumeration_test.cpp` 核对 0 秒、精确标签额度和路线额度耗尽后回退。
- A07 同一闭合输入的析因对照（仅 `build/g8p`）：在上述副本已有 `node_enumeration.hpp/.cpp`、`bp_controller.cpp`、`node_enumeration_test.cpp` 内，调用方先运行固定基线，再以同一只读阶段、闭合快照、上界和预算重建各自工作区，掩码 1=先查补全，2=代表后复核，4=按桶轮询，0=原同价辅助表。分段记录辅助池、真实枚举、拼接、复核的进度。每个小检查和诊断中完成的代表列按列序、起点、路径和成本逐一对照；不完整的池必须为空。真实节点只看首次基线，额外计算量走全局时限，不能把该次墙钟或未完成节点当作新候选速度。
- A07 分界弧（隔离）：原版 `enumeration.hpp::enumerateHalfwardRoutes` 和 `concatenateRoutesPriorForwardInEnumeration` 记录首次越界弧。本次仅改已有 `node_enumeration.cpp`、`node_enumeration_test.cpp`。在完成表建立之后才为真实前向枚举打开已实现的 `frontierJoins`，沿用真实出发时刻、等待与完成时间轴，关闭供列半价，逆向池不变。例：分界 50，1→2 最早完成为 50，1→2 留在前半；2→3 最早完成为 51，才记 2→3。始终没越界则靠直接返场，起点晚于分界也不能漏首客。按稳定父 ID 和目标拼接，不再从所有切口重复恢复。客户集内若前缀被同集、同分支、成本不高且资源不差的标签替换，则替代可更晚跨界或整条直接返场；覆盖性不依赖原切口。核对每个起点/全集/分支行的最便宜合法代表、直接返场、分界相等、晚起点、次数上限和中断。
- A07 隔离计数：只在两份完成表实验源中改既有 `node_enumeration.hpp/.cpp`、`bp_controller.hpp/.cpp`、`solver_profile.cpp` 和 `node_enumeration_test.cpp`，无新生产文件。将枚举最后阶段由结果传入节点日志，逐起点分清辅助表初始两半、last-half、真实枚举两半与拼接。达到标签上限且阶段仍是 `support_backward` 时不能指责真实枚举拼接。完整交付后标记 `done`，未完成时保留已有状态码和无交付合同。
- P16 / A09 节点末清列（隔离）：原版 `call_cutting.cpp` 在进入分支前另调 `cleanIndexColForNode`，独立于 CG 内的一万列规则。仅在 `build/g8p/` 的既有 `branch_probe.hpp/.cpp`、`bp_controller.cpp`、`solver_profile.cpp`、`branch_probe_test.cpp` 中对照。闭合 Cost 快照的检验数按原版 0.67 分位、`TOLERANCE` 取较大值，在对应的试探本地 RouteId 和（第二组）真实子节点起始 RouteId 向量上稳定删去超阈值且权重为零的列。例：检验数 0、1、2、3、4，索引 ⌊5×0.67⌋=3，门槛 3；若第 5 列零权重则不作种子。并列、实际使用列、原父快照、上下界、活动行和外部车身份保留；不把清列当固定，不删定价域。比较种子数、试探两层时间与节点进展，核对小例独立 LP、父快照及硬截止。不是原版原地重求，旧模型/基继承路径不启用。
- P16 / A09 清理后的试探种子（仅隔离）：原版 `call_branching.hpp` 在父 LP 增删试探行，不调用 `constructInitialColumns`。在已有 `branch_probe.cpp` 已按原版筛列、使用 ng 聚合无向边和独立试探模型的路径上，初次建 LP 和试探 CG 都不额外补单客列；原先保留的列照常带入。仍保留显式要求外部起点覆盖、阶段可行性恢复及独立验证，未完成的试探不产生分值或证明。`branch_probe_test.cpp` 用三客户缺列父 LP 对照：删掉全部零权列后当前子问题列池不足，完整子模型可行。比较相同 LP 的两侧分值和同例后续排序，正式孩子不变。
- rev8 的 `CONFIG` 与配置指纹同时包含 BKF 的 N 和 M。夜间脚本的 `--routeopt-policy` 校验两层首轮总体、常规数量及末层数量，对照命令保留，修订号不允许跨批次续跑。
- 组合候选（仍隔离）：以上 P03 前向记忆、P16/A09 私有试探和孩子种子过滤、A07 同价支持表/访问资源证明/提前判界/分界弧/代表收集/轮询共用一个副本。已有 5 个头文件、6 个实现和 4 个测试，无新接口入口。对照无表路径时按（起点、客户集合、独立重算的分支行系数）核对每个最低成本，不要求改用首个跨界位置后的发现顺序相同。每个试探和枚举后继续由正式主问题和物理核验决定界，所有额度与阶段约束不变。
- A07 同节点完成表复用（隔离）：参照原版保留最后一次完整定价池后续做 last-half。沿用 `pricing_controller.hpp/.cpp`、`bidirectional_internal.hpp`、`labeling_bidirectional.cpp` 存储一次可取的两侧标签和价格身份，`node_enumeration.hpp/.cpp` 通过可选定价器借用入口消费一次，`bp_controller.hpp/.cpp` 和 `solver_profile.cpp` 仅传递该入口及记录复用数。原有 4 个头、5 个实现、1 个测试，无新目标。只限原始单起点、无消弧的对齐时间分界桶图、未扰动 Cost、完整 EXACT，检查阶段对象、ng 和割对象、分支、版本戳以及所有对偶和资源策略完全一致。任何重绑、新定价、失败、中断或已取过均使旧入口失效；不共享跨节点/阶段证明，外部起点和容量分界按原方式建表。
- 接续时只取标签池和割状态，不取旧桶、待扩展队列或证明。原半弧价格的端点客户再扣一半（例如价格 8 则额外扣 4）；按实际完成时刻重新分桶并刷新每桶和累计最低价。保留上次实际服务开始分界，不用反馈后的下一次分界；last-half 依各客户服务时间换算为完成时刻，临界带宁可多保留，不能把可行接续判空。总标签数同时包含借用和新增标签；超过既定预算、节点已换或没有来源则重新建表或正常报告未完成，不允许交付部分结果。沿用 `node_enumeration_test.cpp` 核对两种记忆、完整双向/重新建表/无表/独立全集输出、单次使用、同版本不同价格、安全回退和额度。
- A07 复用计时复核（独立 `build/g8p` 副本）：仅在 `node_enumeration.hpp/.cpp` 保存初始、前后 last-half、真实枚举两侧和首次进入拼接等累计秒数，`bp_controller.cpp` 在成功借用后对同一个只读闭合输入再不借用地重建一份，只使用前一份作为节点输出。均完整则逐列比对；后者也占用总时限，整例墙钟不作验收。扩充同一个 `node_enumeration_test.cpp`：5 客户独立全集，四种弧分支、两侧、节点或弧记忆、容量放松或实际容量，按（起点、客户集、分支行系数）比较真实最便宜代表和所有可改善整数覆盖，容量分界不借用。 在同一副本 `branch_probe.cpp` 中附带输出实际排序后的弧、父 LP、流量、两侧试探 LP 和排名；不把试探目标当子节点下界，不改变候选和顺序。
- A07 严格改善域（隔离）：参照 `BbNode::calculateOptimalGap` 与 VRPTW `round_up_tolerance`，只在 `bp_controller.cpp` 对齐策略向 `node_enumeration.hpp/.cpp` 附加可复核的阶段整数见证。仍传原始路线总价 U，不含固定成本；见证可以来自兄弟节点，核对基础阶段而不把它当成本孩子的解。按每弧 0.1 成本网格，至多 2n+|K| 个非负加项，采用 P19 量级的正向误差保护；确认与格点相容才以 U−0.1+保护量筛路线，数值不确定或只有标量仍使用原门槛。不改变 LP 证据或最终 MIP 回传上界 U。例：U=949.8，949.7 仍在完整改善域内；单客户只有并列解时允许空改善域。沿用 `node_enumeration_test.cpp`，独立核查并列解、多起点、外部直接返场、固定成本、冒用上界和中断。
- A07 最终整数模型（先隔离）：对照 `preprocess_enumeration.cpp`、`recover_rccs_in_enum.cpp` 和 `recover_r1c_in_enum.cpp`。只有 `bp_controller.cpp` 在确认改善域完整后才向 `pool_mip.hpp/.cpp` 传当前 `CutState` 和同一份 `StageData::stage`。对每个已通过物理核验的 elementary 列，RCC 用相交指示、右端为客户集大小减原右端、方向 ≥；Rank-1 重算完整权重和再整除分母，方向 ≤，单客恒零行省略。这两类系数只取决于客户集，不破坏同集合代表替换。空返系数为零，基础覆盖和外部车辆等式、正向分支行、原 LP、A05 与下界传递规则不变。`node_enumeration_test.cpp` 独立枚举多起点方案对照改动前后最优、非零元、过期身份和资源停止。诊断可在同一列序上重复旧模型一次，只做核对，不读取其答案继续求解。
- 诊断计时不反向控制求解。复用 `bp_controller.hpp/.cpp` 的节点记录保存 `enum_search_seconds`（含建表和代表恢复）、`enum_final_seconds`（最终 MIP 调用全程）、`enum_solver_seconds`（其中的纯 MIP）和 `enum_recovered_rows`。`solver_profile.cpp` 逐节点输出；`run_alignment.py` 只检查新版证据。例：建表枚举 1 秒、最终调用 20.58 秒、其中纯求解 20.45 秒，这三项不能直接相加。`solver_profile_test.cpp` 和 `test_run_dvrp_overnight.py` 检查输出与坏记录。原 `METRICS enumeration_seconds` 保持总口径。
- rev9 实际接线：汇合 `branch_and_price`、`pricing`、`enumeration` 中已隔离的 A07、P03 和 P16/A09 路径以及 `solver_profile.cpp`、`solve_main.cpp`，合计 7 个既有生产头、10 个既有实现（包括追加的 `heuristics/include/pool_mip.hpp` 和 `heuristics/src/pool_mip.cpp`）；复用 branch_probe、node_enumeration、solver_profile、bidirectional 四个 C++ 测试及 5 个既有 Python 入口/测试，共 26 个文件。排除排名输出、重复枚举、影子调度及删列预热。
- 复用 benchmark 下三个脚本 `run_alignment.py`、`run_dvrp_overnight.py`、`run_c203_diagnostic.py` 和后两者的测试。配置记录枚举与 ng 都启用后才生效的完成表开关。夜间和诊断批次换协议，不能续入旧运行。试探记录筛前 / 筛后列数；枚举记录总辅助标签、其中复用数、检查、剪枝和最后一步。拒绝反向计数、超量复用、缺项、未完成却发布列或步骤与状态矛盾。辅助标签 4851、复用 3818 意味着只新建 1033，不将两者相加。早期 rev8 存档保留原始字段。

- 先记录同机受保护原版及 rev7（不修改生产），从 `build/g8/` 下的隔离快照做变体；使用已存在的静态输入转换、进程监控、独立目标与路线审核接口；正式复测固定单一 Release 程序。前后校验保护文件，每轮记录哈希和负例。
- P16b 清列：暂定改 1 个已有生产 cpp（`column_generation/src/root_cg_controller.cpp`），不新增生产文件；补既有 `test/node/node_session_test.cpp`，并跑割和节点 CG。输入为节点值、价格层、当前 RMP 版本及 LP 结果。例：切入 HEAVY 后，成本 LP 超过 10000 列且目标相对该层初值变化，先用 Primal 刷新，再取当前版本的原始检验数按分位清理；发生删除则重求，旧对偶不进入定价。不把软盒初始化和新割校验当作正式层迭代，不修改可生成的路线域。模型仍归本节点；不改变 Phase-I、非对齐或基复用的既有契约。与 rev7 分列对照，通过后才合并。
- P19 仅对齐改善判据：已有 `root_cg_controller.cpp`、`root_cg_controller.hpp` 和 `test/branch_and_price/cg_incumbent_test.cpp`，无新增文件。只在对齐配置 Cost 阶段完整精确定价后，将剔除固定成本的有效下界按弧长 0.1 网格、扣除浮点保护后写入节点整数界；树沿用已有 `retainedLowerBound` 与已核查物理解。例：连续界 932.0689、上界 932.1，可排除 932.0，不能把原始 LP 界改为 932.1。恰好 932.0 或仅浮点扰动时不跳格，不把固定成本取整。人工量、分支测试、软盒、上界猜测及未完成定价不能用作证据。
- P15 供列次序：不新增文件，计划依次验证已有 `pricing/src/labeling_bidirectional.cpp`（前向门槛延续）、`labeling_bucket.cpp`（通过同桶支配即考虑返场）、同一双向入口的后向直连。测试补 `test/pricing/bidirectional_test.cpp`。以批次 2、检验数 −1、−2 为例，前向已经得到门槛 −1；传到拼接不再先压入 −2 第二次，以免抛弃合法的 −1.5。最低检验数见证独立保留；后向连接按每个具体起点的时间、余量、起点对偶和分支约束判断，不能用组代表的资源替代。保留同价与序列复核，完整定价不中途封口。
- P03 的计时子项：在既有 `pricing_internal.hpp` 中内联比较检查，`labeling_common.cpp`、`labeling_bucket.cpp`、`labeling_backward.cpp`、`labeling_bidirectional.cpp` 调整最内层调用；无新增文件。沿用 RouteOpt 的每桶检查，长桶内仍每 2048 次工作检查一次，未对齐模式不改原频率。例：定价预算为 0，仍在入口立即中断；途中触限不发布候选或证明。输出核查用既有 `pricing_replay.cpp` 和限时/中断测试。先用完全相同的抓取输入重放，对照最小值、候选、标签数和耗时再决定是否合入。
- P04 资源主轴：既有 `pricing_internal.hpp`、`bucket_graph.cpp`、`pricing_controller.cpp`、`labeling_bucket.cpp`、`labeling_backward.cpp`、`labeling_bidirectional.cpp` 及 `bidirectional_test.cpp`。只在对齐双向容量切分、未开时间消弧时用容量桶。仿照无对称 VRPTW 的前向离点消耗、反向进点消耗，容量 200、初始 25 桶时步长 8、含末桶 26 个。前向索引按访问当前点前载重，反向按阶段最大容量减后缀需求；同桶依赖保留零需求弧。拼接扫描从保守容量下限开始，逐标签仍查所属车的时间、容量与分支。缓存键区分时间/容量；支持不同外部剩余容量、整数需求与零需求和超预算重建；原时间过滤器不能读容量桶。独立枚举对照输出与最小值，和时间桶、单向及未对齐模式交叉切换。
- P04 时间主轴：对照原版 `setTimeWindowResource` 及 `updateLabel`。先在现有 `labeling_common.cpp`、`labeling_backward.cpp` 内让对齐双向时间分界按服务开始判断（标签仍保存完成时刻），再单独验证 P04 上述桶图文件的时间刻度与缓存。例：50 分界、45 开始、65 完成，前向可保留；逆向允许该客户成为后缀须最迟可在 50 及以后开始。连接按原时间传播和每车资源验证。以无桶、桶图、零/长服务、恰逢分界和迟发外部起点对照；原时间消弧仍使用完成时间桶。对齐不引入未经证明的直返最短路假设。
- 逐弧价格单项（`pricing/src/labeling_common.cpp`、`labeling_backward.cpp`、`labeling_bidirectional.cpp`、`pricing/include/pricing_internal.hpp`，已有 `test/pricing/bidirectional_test.cpp`）：参照原版 `pricePartitioning`，把客户对偶的一半分配给每条入弧和出弧，方向相关分支和 RCC 按弧，Rank-1 仍逐标签进位。例：O→i→j→回场共扣 πi+πj；外部 μ 仍只在起点扣一次。共享表仅本轮有效；起点距离、容量对偶和分支值不得跨起点套用。重复访问按次数；直接返场不扣客户。对齐以外、时间消弧和独立路线复算仍走原有算法。保留固定重放、等价数学域的枚举和整程对照。
- A06 的资源可行性部分（隔离试验）：原版首次完整列生成后 `eliminateBucketArcs` 收紧邻接表。先在既有 `bucket_graph.cpp` 为对齐容量/服务开始桶过滤必要资源条件；既有 `bidirectional_test.cpp` 和固定定价复核。仅删除该桶任何实际标签都不能用的弧，保留原 SCC 超图、标签逐次验证和外部起点分开定价。例如最早 50、服务 10、行驶 5 不可能接最迟 60 的下一位。无需假设舍入后的三角不等式。全局数据可缓存；不把静态可行性筛选当作原版完整的 gap 消弧、jump arcs 或双向完成界。
- 切弧记忆（隔离试验）：复核冻结二进制对应 cvrp_macro.hpp 的 SHA256 后，按两个 VRPTW 模板的 NODE_MEMORY_ROUTE_LENGTH 区分容量主轴 8、时间主轴 30。改既有 node_cg_internal.hpp、node_refinement.cpp、root_cg_controller.cpp 及 cut_cg_test.cpp；不新增文件。首次切割根据已经观测的列平均长度与主轴选记忆模式；例：根平均 9，容量主轴直接用弧记忆，时间主轴仍用节点记忆。显式弧记忆及继承弧割保留，子节点不按均长自动切换，普通调度不变。不改割系数、分离有效性和回滚证据。
- 加割后双向试算时钟（隔离试验）：沿用 call_cutting.cpp 的 6/10 秒软额度与恢复动作；原版 exact.hpp 对两个方向分别调用 run_labeling.hpp，按桶末检查。既有 pricing_controller.hpp/.cpp、pricing_internal.hpp、labeling_bidirectional.cpp、labeling_backward.cpp、labeling_bucket.cpp、root_cg_controller.cpp 及 bidirectional_test.cpp，不新增文件。对齐双向桶图时，按前向、后向分别累计各起点或各组实际扩展时间，拼接/建图只计原硬限。例：6 秒时两个方向各 4 秒、拼接 3 秒，不因合计 11 秒撤割；一个方向累计超过 6 秒则无证书，走现有重新定价/撤回。非对齐、单向或普通标签保留原逻辑。零额度、负值、硬截止、失败后复用及已用份额需检查。
- ng 恢复计时（隔离试验）：只改既有 `node_cg_internal.hpp`、`root_cg_controller.cpp`、`test/ng/ng_adaptive_test.cpp`。按 `call_dynamic_ng.cpp::dssrRound` 在对齐配置中逐轮记录缩减后完整 CG 的最大耗时，初始未缩减 CG 不作为样本，DSSR 不消耗随后普通加强才适用的相对软时限。例：初始 30 秒、恢复两轮 3/7 秒，后续软/硬试探按 7/14 秒，而非 30/60 秒。保留全局截止、恢复次数保护、回滚和所有强制消环规则。
- 快照兼容性：若采用不同分桶或分向时钟，现有测试 `pricing_replay.cpp`、`c203_trace_patch.py` 和 `test_c203_diagnostic.py` 需同步。v1 保持简版；v2 逐项核对旧完成时间图的桶、邻接和 SCC，另标明重放实际轴；v3 记录实际轴与分向预算，静态根节点同时覆盖时间主轴单资源和容量主轴完整资源。例：R108 的容量图不能改写为时间图重放，底层资源开关、桶和邻接顺序需要一致；带分支、多起点、安全消弧、非完整缓存仍拒绝。仅测试副本读写；正式程序不读快照。
- 进度记录：在现有 `branch_and_price/include/bp_controller.hpp` 的 `BpNodeRecord` 和 `branch_and_price/src/bp_controller.cpp` 记录取节点前已有的全树上下界；`configuration/src/solver_profile.cpp` 从已有迭代记录在阶段结束后输出 `ROOT_PROGRESS` 与 `BP_PROGRESS`，保留原 `METRICS`/`ROOT_CUT`。三个既有生产文件、现有 `test/configuration/solver_profile_test.cpp`，不引入选路或求解回调。例：根第 30 次 LIGHT 的受限目标 830 不作为下界；完整 EXACT 给出的 810 只记当前根证据，节点 2 的入口界记录所有待处理分区的全局界。计数只含正式 CG 调用，分支试探另列。原版只提取已有记录，缺少的证据记为未知。先在隔离程序验证，再同步生产输出和脚本读取。 另在既有 `root_cg_controller.hpp`/`node_refinement.cpp` 的 Rank-1 分离记录填入当次均长与实际选择的记忆模式，写为 `ROOT_CUT` 附加项，不以有无转换事件反推首次选择。
- P15d 启发式后向桶复用：原 `run_labeling.hpp::concatenateCols_prior_forward` 的 LIGHT/HEAVY 也按可行起桶向后搜索。只改已有 `pricing/src/labeling_bidirectional.cpp` 与 `test/pricing/layered_pricing_test.cpp`，不引入生产文件。每组仅在 `BackwardSearch::run` 正常结束时才能使用该组按价排序的桶和后缀最小值。例：后向 3 个桶已完成，某个前缀只能从第 2 桶起接；从 2 到 3 扫描，对这组已生成的后缀做价格过滤。若后向在第 2 桶中断则重新收集可用活动标签，不用未完成的桶。受限结果只供列，不能给出精确证明；验证中断前后同一控制器、不同起点与冷启动 EXACT。
- P15e/f 容量跨界及按弧收集：对照 `pricing_functors.hpp::updateLabel` 和 `run_labeling.hpp::concatenateCols_prior_forward`，用现有 `pricing_internal.hpp`、`labeling_common.cpp`、`labeling_bidirectional.cpp`、`test/pricing/bidirectional_test.cpp` 分步验证。容量 10、分界 5、载重 4 到达需求 3 的 i，i 仍可作为前缀终点返场；离开 i 时载重 7，才检查 i→j 并记录跨界。不可漏掉首客户需求已过半、分界恰好相等、零需求或无后续客户的路线。每个真实起点只保存本轮的前缀编号，按有向 (i,j) 分组复用同一桥弧价格；活跃性、时间、容量、ng、割、分支、不同起点身份和证明仍逐一核对。按弧分组会改变供列次序，单独验证。普通模式、关闭 frontier 的全域基线保留，不引入新的公开开关。
- P15g 有序负列去重：已有 `pricing/src/labeling_bidirectional.cpp` 和 `test/pricing/bidirectional_test.cpp`，不增加公开接口。对齐模式取原 `write_columns_from_pricing.hpp::cleanNegativeTuple` 的“按检验数排序后只比较上一保留项”，例如 −3、−3、−2 产生两个价格档。每个起点保留独立的最低检验数及必需见证；不在排序前跨价格档删候选，最终路线仍重算并按序列去重。普通 EXACT 可以返回同价不同序列，不改变这一行为。用独立枚举和同输入重放核对。
- P03b 跨桶支配：沿用 `run_labeling.hpp` 的 `is_extended` 与桶内存活分离。改已有 `labeling_bucket.cpp`、`labeling_backward.cpp` 和 `test/pricing/layered_pricing_test.cpp`。对齐时第 3 桶被后向第 4 桶支配的候选不再扩展，但仍留在本桶内，可被同桶更好标签替换，可作为后缀参与拼接或计入原版分界平衡。非对齐沿用旧做法。用实际桶、双向固定输入及小例全枚举核对；不使用容差跳过更小的 EXACT 路线。
- P03c 启发式同价带（隔离）：`pricing_internal.hpp`、`labeling_common.cpp`、`labeling_bucket.cpp`、`labeling_backward.cpp` 与同一个分层测试。参照 `dominance.hpp` 同桶与跨桶的 `rc-RC_TOLERANCE`，仅在对齐 LIGHT/HEAVY 中允许同状态旧标签的检验数差不超过 1e−5。例：旧 −1，新 −1.000001，启发式可保留旧标签，EXACT 保留真实较小者；普通模式不变。不把启发式同价规则移到证明定价。
- P17b 删行和下一轮提交（隔离）：原 `call_pricing.cpp` 删除近零行后 Dual 重解，进入 `call_cutting.cpp` 的下一批分离。现有 `root_cg_controller.cpp/.hpp`、`node_refinement.cpp`、`node_cg_internal.hpp`，日志沿用 `solver_profile.cpp`，既有 `cut_bp_test.cpp`。仅对齐正式 CG、启用原版调度且下一轮允许分离时，一次性保留删行前的上一轮连续界、来源版本和预期删后行集。例：版本 3 已定价，删除两行后新 LP 属于版本 4，立即在 4 的未扰动最优 LP 分离，提交 5 后重定价；3 仅用于调度和记录，不能证明 4 或 5。若 4 无新割、无合格 LP、已停、回滚或中断，按原流程重新定价或报未完成。不得跳过容量修复、强制 ng、独立整数检查。校验提交前后身份、无新批次、回滚、超时和小例全列对照。
- P06b Rank-1 提交顺序（隔离）：只改 `rank1_cuts/src/lm_src_controller.cpp` 和 `test/cuts/rank1_replay/compare.py`。原版 `rank1_cuts_selector.cpp` 对已构造记忆的候选按搜索支持上完整系数的违反量降序排列，没有记忆大小或字典序的次关键字；最终接受仍按实际有限记忆在全部非零权重（含极小、符号）的 LP 上核验。例：A、B 在三个输入列上的系数相同，输出顺序 AB/BA 不能仅凭无序集合相同就认定选择一致。重放须同时核对带重数的加权行、全部列系数、位置及首次分歧。
- P04o 组内次序：对齐资源轴时在已有 `bucket_graph.cpp` 中依 `get_topological_order.hpp` 按原版栈式 Kosaraju、缩点零入度队列和剩余孤立组大小顺序取出客户，不再重排同一组的客户编号。例：同桶 1↔3，3→2，另有孤立 4，先访问 {1,3} 再到 {2}，4 不能遗漏或重复。原完成时刻图与 v2 回放不变，时间、容量和起点仍单独验证。已有 `bidirectional_test.cpp` 覆盖两个方向的拓扑顺序和全列最低值，无新增生产文件。
- P15h 双向初始化：对照 `write_columns_from_pricing.hpp::initializeLabels` 和 `pricing_functors.hpp::initializeLabels`。既有 `bidirectional_internal.hpp`、`labeling_common.cpp`、`labeling_backward.cpp`、`labeling_bidirectional.cpp`、`test/pricing/bidirectional_test.cpp`。参照原版先录入可行单客户种子，再约束客户间扩展。不把分界当成硬时间窗或硬容量。例如 50 分界时只能在 70 开始的单点也能作前向种子，最晚 20 的可作后向种子；后向上限只放到本组真实容量最大值，实际每车必须重新验证时间和余量。分界外种子不得放开后续扩展。
- 其余候选按首个可测差异追加本节，不能由静态成绩推断多起点正确性。生产配置有变化时同步 profile 版本、脚本读回断言与回归。

- P15 同价复核：只改 `build/g8/early` 的已验 tag 副本，在价格和供列形成之后记录客户与车辆对偶、ng、序列。将车辆行对偶为零的根 LIGHT 输入交给 `build/g8/priceprobe`，直接链接隔离快照的定价库；未校验价格、邻域、轴、版本或预算时不将差异解释为生产失效。对照批次顺序、重复价格、交集与最低检验数，另按整数十分之一距离核算，不把启发式当作精确证明或纳入正式计时。
  - 同价复核的容量对照仅在 `build/g8` 再取 tag 副本，使用主基准的 CAP_MAIN_RESOURCE / 记忆阈值 8，复用同一记录点。R107、R108 只取首轮未进入 ng 加强的连续价格段，输入同时检查客户需求与路线总载重，剔除车辆行非零价格；超过原版首个 EXACT 后不可假定分界仍为一半。无新增生产文件。
- P15 多起点价格回归：仅在已有 `test/pricing/bidirectional_test.cpp` 增加手算用例。两个起点同位置但容量价格不同，不能合并后向搜索；价格相同而时间、起点对偶不同的，可共享后向搜索，必须按本车校核拼接及直返。例：客户价格 4、7，后续载重 4，路线长 3，外部起点对偶 2、容量行对偶 −0.5，则检验数为 3−4−7−2+2=−8。容量松弛列仍非物理可执行见证。

- 进度样本口径：`solver_profile.cpp` 的 `writeProgress` 只读阶段结束记录，已有 `solver_profile_test.cpp` 覆盖。启发式每层额外取第 1、31、61…次调用前的 LP；保留 30、60…次及原退出记录。原版 `cg.cpp` 在本轮定价计数增加前打印每 30 批后的中间值，在最后强制打印该层最后一次已有的 LP；不能将所有 `it` 统一偏移 1。例：同样加入 900 条新列的价格点是原版中途 it=30 和本版第 31 次前，而非两者的第 30 次。

- 进度补充（已验证的上界改善）：已有 `bp_controller.hpp/.cpp` 在每个节点上只记录经检查后严格改善全局上界的路线成本、阶段观测时点及来源（CG 会话、节点返回、整数恢复、CG 后列池、最终枚举 MIP、分支试探）；不复制方案，不写回求解器。CG 会话涵盖 CG 内部检查和中途列池。已有 `solver_profile.cpp` 在阶段结束写 `UB_PROGRESS`，`run_alignment.py` 校验事件与节点入口、最后 UB 相符，`run_dvrp_overnight.py` 展示。例：根 CG 只记录 4980，试探独立核验的解 1637.7 才是下一节点入口的 UB；不能把它列为 CG 发现。旧日志可不包含该记录，不从截止值补造事件。复用配置、CG 上界与夜间脚本测试。
- 定价工作量：已有 `root_cg_controller.hpp/.cpp` 的迭代记录存调用前的最近重定价原因。例：第一次 EXACT 结束后才触发 ng 缩减，则这一次属于初次 CG，恢复中的下一次才计 DSSR；删行后若直接提交新批，不计一次虚构的验证。阶段结束由 `solver_profile.cpp` 写根节点 `ROOT_WORK` 分项与每条采样的来源，`run_alignment.py` 核对 L/H/E 分组合计和逐轮 EXACT。既有配置、CG/割及夜间脚本测试覆盖。旧 `ng_recovery` 表示该轮是否触发下一轮恢复，不是工作量；不写标签内日志、不把分支试探混进来。

- P15i（隔离）：已有 `labeling_bidirectional.cpp`。原版 `cleanNegativeTuple` 只以元组检验数为排序键，对齐配置不把前后向标签编号作为额外优先级。例如两条独立路线原始价格都是 −5，保留排序后第一条；只有与独立追踪的最小值完全相等才同步交换见证。用既有 `bidirectional_test.cpp` 的同价/近价回归及同输入重放验证，普通模式不变。

- P15j（隔离）：`labeling_bidirectional.cpp` 的 `JoinCollector::cutoff` 对齐 `pricing_functors.hpp` 的启发式 `rc_std`。LIGHT/HEAVY 只发布负列，不用为最优正值放宽拼接扫描；EXACT 仍独立跟踪最小值。用 `layered_pricing_test.cpp` 校验两个同地点客户跨越时间分界时，客户价格均零、全程成本 20 无负列时整桶跳过；各为 12 时仍需找到检验数 −4 的拼接，单客户均非负。测试重放比较有负列时的输出。

- P15k（隔离）：对齐 `pricing_functors.hpp::sortLabelsInBinByRC` 的同价规则。已有 `pricing_internal.hpp` 提供对齐模式的封桶排序，`labeling_bucket.cpp`、`labeling_backward.cpp` 在过滤失效标签后调用。工作区拥有的 ID 向量尾部代表原版链表表头；先还原方向，再稳定按检验数升序。例：开放时按数组存储 [1,3,2]，价格分别为 −5、−5、−8，封桶应为 [2,3,1]，不按 ID 重排并列项。`bidirectional_test.cpp` 验证相同价格、非升序 ID、空桶和单标签；普通路径保留原次序，精确定价支配与最低值证据不变。

- A09 同界分支顺序（2026-12-13，隔离）：原版 `add_brc.cpp` 在建正侧副本后才给负侧父节点重编号，`node.hpp::defineBetterNode` 同界取小编号。对齐的聚合无向边在已有 `bp_controller.cpp` 交换分配给 `makeChildren` 的两个 ID，随后按实际 ID 入队；不改变该函数返回负/正的公开约定。子节点上下文、`NodeState::branchSide`、历史样本和 BKF 必须一致，仍按有效下界选节点，不修改历史样本或注入参考路线。例如根选择车场到客户 40，编号 1 走使用侧、2 走禁用侧。其余策略仍负侧先。已有 `bp_controller.hpp` 记录进入方向；`solver_profile.cpp` 只在节点收尾报告父 ID、方向、选择对象及分支流量，区分起点、客户和返回端。复用 `bp_solver_test.cpp` 的可枚举三客户模型及 `solver_profile_test.cpp` 合成日志。该检查不代表已迁移持久枚举或原版所有分支评分。
- 节点证据：用同一条 `BP_PROGRESS` 同时报告枚举状态、改善域门槛、标签与拼接计数、候选和交付池大小，复用 benchmark 的 `run_alignment.py` 和夜间审计单测，按父子与方向、全树计数核对。中断时可以有已考察候选，但不交付路线。
- A07 反向完成查表（隔离）：复用 `node_enumeration.hpp/.cpp`、`solver_profile.cpp` 和 `node_enumeration_test.cpp`。只在当前节点完整 Cost 价格、原 ng 与相同起点下另建支持表，参考原版 `pricing/include/enumeration.hpp` 对相反方向的价格桶检查；不借用历史价格或另一个起点。例：待加入前缀 i→j，查从 j 回场的兼容后缀，计算前缀至 i、弧 i→j、后缀（含 j）和 Rank-1 跨弧进位，不能把 j 计两次。只有在全部兼容后缀都超门槛或资源冲突时才丢弃此前缀；反向对称。输出仍是按起点、客户集、分支系数保留的最便宜实际路线，未完成返回空、正常 BP 接管。无 ng 仍按原 elementary 流程。正式接入以独立小例覆盖证明和同条件整程为前提。
- A07 后半程（2026-12-13，再隔离）：先前直接建双向全资源表在 R202 上耗尽 2 秒而没有查询。复用同一枚举 cpp 和现有枚举测试，保留两个方向分界内的已定价 ng 标签，只在越过分界时检查相反方向的半程表，再对保留项做支配；参考 `pricing_functors.hpp::updateLabel<...,if_last_half,...>` 和 `arc_elimination.hpp`。例如同一服务完成口径的分界为 50，前向到 j 已为 55，任何可行补全在 j 的最晚完成都 ≥55，故只查 ≥50 的已有后向标签不会漏解；反向同理，等号留在原半程，含源点/返场的首次越界也要查。分界内不按不完整表剪枝。只在一次枚举申请内复用，两边与 elementary 实际保留标签共占同一额度；不是沿用上次定价时的旧价格或模型。按原 2 秒、独立小例和标签临界值检查，未通过不合入。
- A07 分桶查表（隔离）：沿用已有 `node_enumeration.cpp` 与测试。按 `pricing_functors.hpp::concatenateOneLabelWithOtherLabels` 用相反方向现有完成时刻桶。先用剩余桶的累积最小检验数判停，再以单桶最小值跳过；通过后仍做原来的资源、记忆、Rank-1 检查。越界扩展修改的那一侧先重排并刷新界，再交给另一侧。空桶无候选，阈值相等保留；时间窗容差覆盖邻桶。保持同一价格、额度和分界，按有 / 无表两条路径的小实例完备性和 R202 对照选择。
- A09 私有矩阵试探（隔离）：沿用 `rmp_controller.hpp/.cpp`、`branch_probe.cpp`、`branch_probe_test.cpp`。仅对齐配置的 ng 聚合无向边；同一已闭合父池、同样外部起点行、割和历史分支，在试探会话新建一个 Cost 模型，边约束系数按出现次数聚合。先 RHS=0、再 1，测试后删行。只向选边器返回临时目标与可复核路线建议，不发布对偶、证书或正式节点模型令牌；未最优侧不评分。逐侧比原冷建和独立小 LP。原版安装的 L2B 选边流程不移入 DVRP；非学习对照看 `main/include/call_branching.hpp`、`cvrp_macro.hpp` 和 `candidate_testing.hpp`。
- A09 非学习调度（独立于私有 LP 对照）：现有 `branch_testing.hpp/.cpp` 调整每层配对的评分，应用几何均比 ×3 的极端不平衡修正，只对有双侧有效值的候选做排序和历史更新；原始观测仍在报告。现有 `solver_profile.cpp` 在 aligned、聚合无向边、ng、显式 BKF 或固定试探组合下按原版非学习预算，候选 60（固定 30）/3/1，不加额外 EXACT 决赛；不删试探列，沿用已选阶段、LP、定价和额度上限。补现有分支与配置单测；原有其他配置不变。
- A09 BKF 校准复核（2026-12-13，隔离）：`main.cpp → workflow.hpp → bkf_get_k.cpp` 中第一次返回 N，不是 M。只对已选 aligned + ng + 聚合无向边 + BKF 组合，在已有 `branch_testing.hpp/.cpp` 留出首选总体 N，用 `solver_profile.cpp` 传原版非学习 (M,N)=(60,100)/(3,4)，在 `branch_probe.cpp` 选择实际可用数。示例：18 个可用 LP 候选首次最多 18，α 仍为 60/100；120 个可用首次最多 100，次轮缺信息时最多 60。启发式首次最多 4，此后缺样本退 3。旧版 60/3 是 M 对照。复用 `branch_testing_test.cpp` 与 `solver_profile_test.cpp` 断言比例、可用数和兼容；不改强制分支、整数验证、非对齐策略或真实样本计数。
- A09 试探起始状态（隔离）：`call_branching.hpp` 试探沿用当前分界、相同列起点，固定行，测完一侧移除本侧新列。试探求解器仍为独立会话。改已有 2 个头文件（pricing_controller、branch_probe）、3 个 cpp（pricing_controller、bp_controller、branch_probe），复用 bidirectional_test，约束同一个 StageData 的不同控制器。传只读父定价器，复制上次分界和分起点槽数/首轮标志；不复用标签、图、成本、割对偶、会话目录或证书。父分界 50→60 后，试探从 60 开始，错轴或配置不一致按原规则失效，试探不能写回。另检查 `root_cg_controller.cpp` 和 `branch_probe_test.cpp` 的单资源超载情况：只有对齐配置的 HeuristicProbe 固定行，正式阶段仍必须修复容量并重定价，超载列绝不能发布为整数方案。
- A09 试探的稳定化输入单列对照：复用 `node_state.hpp/.cpp` 提供同一 StageData 内向独立试探会话复制定价几何和路线长度均值/样本数的接口；只读父会话取代单独的只读定价器参数。父 Cost LP 作为 `NodeState.parentLpObjective`，如 1027.25 而非“首次根 LP 除以 10”；阶段已验方案只经 `RootCgOptions.stageIncumbent` 重验后提供稳定化价格，不把候选边试探的 LP 当作见证、也不接受裸 cutoff。沿用 `branch_probe_test.cpp` 验证方案、统计和目录不回写，保留不继承几何及只继承几何的对照。

## 代表实例迭代（2026-12-12）

- P01：测试 c203_trace_patch.py → 隔离副本中受选的根 EXACT → pricing_replay.cpp；test_c203_diagnostic.py 验证锚点。例：调用 588 保存实际分界、阶段、价格、ng/割、批次与 LP 行列；仅支持声明过的输入域，正常实验不抓取。
- P02：定价内部头 pricing_internal.hpp / bidirectional_internal.hpp、统计头按需，labeling_common/backward/bidirectional 三个实现与 node_enumeration 的同一拼接入口；已有 cut_pricing_test、arc_memory_pricing_test。RoundCosts 按本轮对偶编译访问和保留，标签工作区管理活跃状态，支配与拼接读取。例：基集含 1、2，1/2 割沿 1→4→2 仅记忆连续时进位。无跨调用复用旧对偶。
- P03：复用 pricing_internal.hpp + labeling_common/backward.cpp 与 layered_pricing_test.cpp，活动标签按检验数选择比较方向，成功登记才失活；封闭桶仍用已排序界。
- P04：现有 bidirectional_internal.hpp 维护比例、方向和步长；labeling_bidirectional.cpp 计数，pricing_controller.cpp 在成功后发布。根节点判断沿用分支上下文，无须接入 RMP。bidirectional_test.cpp 对照 exact.hpp 的阈值、反向衰减、终止及根/子节点边界。
- P05：root_cg_controller.hpp 的割轮批次 → node_cg_internal.hpp / node_refinement.cpp 完成同域校验 → root_cg_controller.cpp 在重新定价、删松弛割、换记忆和回滚处串接。solver_profile.cpp 追加批次号/闭合版本；cut_bp_test.cpp 验证。例：一批提交 rev1、删松弛变 rev2，认证后回填两族记录，尾停仅评一次；改弧后不跨域比较增益。
- P06：root_cg_controller.cpp 拥有最近 20 轮历史，node_cg_internal.hpp / node_refinement.cpp 实际分离时采样；cut_controller.hpp/.cpp 调用 rank1_arc_memory.hpp 中已有构造。按轮独立维护新增记忆，转换结果或无结果交还节点，全部候选验证成功才替换；既有割测试及 rmp_reuse_test.cpp 检查。示例：支持 1→4→5→2→3 的三元割可保留 2→3，而非固定在第一次进位时记忆长段。
- P13：既有 rmp_controller.hpp/.cpp 接收单次 RmpLpMethod，root_cg_controller.hpp/.cpp 记下请求；例：成本阶段 LIGHT 首轮 Barrier、加列后 Primal、切换 HEAVY 后 Barrier。重新开 Phase-I 恢复默认；求解器可内部选择实际路径。cut_cg_test.cpp 检查请求序列和完整 LP。
- P14：在 node_cg_internal.hpp / node_refinement.cpp 中由节点独占 SoftBox，优化数据与 RMP 返回最大单列扰动；rmp_controller.hpp/.cpp 提供只缩半径的 shrinkSoftBox，root_cg_controller.cpp 决定下一次重解。例：首轮宽度 6、未用扰动，下一轮先写零中心与宽度 3；本轮识别的更优中心只能再下一轮写入。cut_cg_test、bidirectional_solver_test 针对闭合与多起点回归。
- P15：root_cg_controller.cpp 区分 Full/HeuristicProbe；integer_witness.hpp/.cpp 的提议收集允许显式传入「忽略未使用的扰动列」，默认仍拒绝扰动 LP，实列必须独立通过 validateIntegerRoutes。node_state.hpp 保存阶段均长计数，同一次闭合只采样一次，不含人工列。例：三条实列 λ=1 且扰动为 0，仍按真实成本与服务顺序复核；若有一个扰动正权超过容差则跳过。复用 cut_cg_test、bidirectional_solver_test。
- P16：RMP 保留物理列数，另给 root_cg_controller.cpp 按原版计数的清列判断。cleanColumnsRouteOpt 取实列和扰动列的 rc 分位数，遍历删除时只看实列。例：100 个人工列、9800 条实列、200 个扰动项，LP 物理列 10100，比较用 10001，取分位数用 10000。实际加列和 id 不受影响。
- P16b 控制只在 build 下的副本中调整 root_cg_controller.cpp：价格层首次比较本节点上轮目标、触发阈值后先用 Primal 重求再读取 rc。重求仍走 solveLp 的预算、状态及独立检验，不新建全局状态。用 F10a 的 C204 为对照，检查清理次数、总加列、LP 和 EXACT 耗时。
- P17：node_refinement.cpp 的 manageCuts 接收同域 LP 与闭合凭证，按原版阈值收集行 ID；root_cg_controller.cpp 发布新割状态、完成旧批统计、Dual 重解与 EXACT 重新认证。例：零对偶的普通行删除，保留对偶 −1e-6 及受保护行；若删行后没有额外负列即完成，否则照常列生成。旧 A02 年龄策略不变。
- 资源分界：solver_profile.cpp → pricing_controller.cpp → labeling_common.cpp 已有容量前缀和反向资源域，labeling_bidirectional.cpp 按前缀越界处拼接，LP 无新字段。Q=10、分界 5、首客户需求 6 时必须保留其返场和到下一点的可能。时间和容量相等时均可继续扩展；同一分组反向用最大资源，每次拼接仍检查本起点。复用 solver_profile、bidirectional、layered_pricing、bidirectional_solver 测试。
- 割后 LP：root_cg_controller.cpp 在 cutAwaitingValidation 上选择单次方法，按 slack 结果回到初始定价；用 cut_cg_test 对照。
- 测试入口：run_dvrp_overnight.py 的 command_for 从 task.case 和固定的 family 映射得资源、分界；check_echo 校验相同字段与无上界，test_run_dvrp_overnight.py 覆盖两类、续跑和错误配置。例：r101→full/capacity，r211→single/time，均为 arc-undirected-aggregate 与 bkf；求解入口参数仍可独立传入。

## D0/D1：Rank-1 候选对齐（2026-12-12）

独立测试入口保存 LP 及阶段距离；对照程序分别调用原版和 DVRP，不互相链接。生产调用：
`separateLmSrcCuts` 借用本阶段只读距离和列 → `Rank1Cuts::separate` 校验、重访旧割 → 新内部头 `rank1_candidates.hpp` 用局部客户号生成带乘子的候选 → 按模式构造记忆、带符号列复核、状态限额 → `commitLmSrcBatch`。例如 3 条权重 0.5 的两两覆盖路线，三元割的完整违反量为 0.5，记忆构造后还须重新计算。

邻域和查找缓存仅活一轮；DVRP 的客户号与起点键分开，不能把起点放进基集。另一个内部头 `rank1_node_memory.hpp` 单独封装 EASY 节点记忆计划和 15% 必需中间点筛选。`rank1_arc_memory.hpp` 在已有弧记忆基础上，为每条路线生成可行段方案，再跨路线求最小并集；超出规模就跳过候选，不改旧割。此处不替换割轮中的 Node→Arc 转换。保留 1–8 客户的高维穷举测试路径。对照检查小实例、两种记忆、超时和 R211；不改变定价证明、割轮终止或树搜索。

## 当前方案（2026-12-10控制流程对齐）

唯一任务边界见[计划N1—N5](../计划/RouteOpt定价主链实质对齐计划.md)。接口现已落代码，待用户验证；下方12月8日及P0—P5/§14历史步骤不自动授权继续。

### 文件与调用链

默认新增生产`hpp=0、cpp=0`，不复制第二套BP/定价器；相关状态放现有头文件。改动按N1—N5分批，编码前列明该批实际hpp/cpp/测试数量，不一次修改下列全部文件。

| 现有文件（相对应用src，除注明者外） | 本轮接口责任 |
| --- | --- |
| `column_generation/include/root_cg_controller.hpp`、`include/node_cg_internal.hpp`、`src/root_cg_controller.cpp`、`src/node_refinement.cpp` | 根/受限节点角色、ng调度与历史、就地更新请求、原版割状态机与合法解事件 |
| `node/include/rmp_controller.hpp`、`src/rmp_controller.cpp` | 就地行列事务，维持LP列号和人工/软盒布局，返回新版本与映射 |
| `node/include/node_state.hpp`、`src/node_state.cpp` | 阶段身份、根级调度记录、有限快照及UB查询/通知接线，不持有排队节点LP |
| `cuts/include/cut_controller.hpp`、`src/cut_controller.cpp`及`packages_dvrp/rank1_cuts`既有hpp/cpp | 旧/新割记忆转换、支持解和系数重算/提交，保持割身份 |
| `branch_and_price/include/bp_controller.hpp`、`src/bp_controller.cpp` | 向节点传角色，唯一全局见证账本的及时更新及兄弟限制区分 |
| `configuration/src/solver_profile.cpp`、既有benchmark/CLI观测 | 原版式触发参数、配置回显、旧控制与候选的明确身份 |

复用现有公共solver的行列/系数修改、重优化及模型复制；只有确实缺少公共操作时才扩展接口，先说明文件数和必要性，不在算法中CPLEX直连。测试优先扩展`test/root_cg`、`test/rmp`、`test/ng`、`test/cuts`及BP既有用例；本轮计划不新增测试框架。

```text
BP给出阶段/节点角色、分支、继承ng/cuts、UB查询与合法见证通知
  → NodeSolver按根级/受限级调度
  → RMP就地更新事务 ↔ 原版式割轮状态机/快照
  → Pricing重新绑定当前版本、完成EXACT
  → 独立物理复核后通知阶段账本
  → 既有StageSolution/动态执行（外部接口不变）
```

### 四个关键契约（逻辑名，最终C++声明随相应步骤落地）

1. **节点角色与ng历史。** BP传入真实根/子节点角色，独立RootCg入口明确为根；阶段记录区分未启动、完成和中断，不拿`nodeId=0`或单个布尔值掩盖中断。根已终结时按原版跳过预处理；正常孩子继承记忆，只做必要加强，不重复根级缩减/恢复。
2. **RMP域更新事务。** 输入旧版本和新ng/cut快照/变化集；成功返回新版本、行列映射及状态。模型就地变更也必须失效旧dual/rc/闭合凭据；当前列池不足可恢复Phase-I。失败恢复旧一致模型或显式受控冷建，禁止半更新继续求解。
3. **割轮快照。** 同节点只保留原版需要的有限前轮模型/列/记忆/版本和支持解；模型先于共享环境释放。转换/回滚后重算需要的系数并重绑定pricing，不把旧对偶当新模型证明。有效历史下界和当前LP值分开；不跨阶段、起点不兼容域或兄弟节点混用。
4. **合法UB事件/查询。** 账本唯一持有已核查全阶段方案；NodeSolver可通知新见证、读取只读标量UB，不依赖BpController头文件或safeArcs。兄弟路线可以给出全局上界，但不得写入本节点局部可行解；独立NodeSolver可接本地账本。通知失败/身份不符不能发布UB。

例：根CG第10秒发现成本1500的物理可行方案，账本立即采用，后续CG读取1500，不等第13秒节点返回；某个孩子的强制弧与这套路线冲突时，它仍可拿1500作全局剪枝阈值，但不能拿这套路线终结或派车。下一动态阶段的客户/起点变化后，该见证不能直接沿用。

### 配置与证据

本轮实际新增生产hpp/cpp均为0；公开接口在既有文件增加`StageSolveSession::beginRootNg/finishRootNg/publishIncumbent/upperBound`、`DVRP_RmpController::updateDomain/checkpoint`和`convertLmSrcToArc`，CG仍只有一条节点循环。冷更新对照用`RootCgOptions::inPlaceDomainUpdates=false`或`--domain-updates off`；旧割调度用`--cut-schedule legacy`。测试复用已有4个C++文件和Python工具，不新建测试框架。`aligned`升级revision 5，脚本不额外强制打开pool-MIP，生产CLI仍可显式`--pool-mip on`。

原版触发常量逐项登记出处和对应字段，不主观猜数。更新CONFIG/profile版本及脚本预期，不能仍按固定revision 4审核新程序；检查夜间脚本`RECENT`的pool-MIP强制开启项。主候选和额外池MIP控制明确分列，不隐式变更旧冻结批次。

短门禁与最终R211/C203配对交用户运行；各步保留调用范围、就地/冷建/回退、割转换/回滚、UB发现/采用的证据。尚未运行不写通过，报告放结果目录，不恢复历史全量/长goal。

## 以下为历史设计与既有能力参考

当前已实现范围、未实现项及验证边界见[阶段交接](../计划/阶段交接-2026-12-04.md)。下文保留原需求/设计，不能把方案或历史“持续goal”当作继续执行指令。

2026-12-08曾获授权的主链接线及后续验证见[主链导读](../实现说明/DVRP定价主链对齐实现与导读.md)；这段是历史记录，不延伸为2026-12-10新方案的编码许可，也不恢复§14.2等未实现范围。

### 2026-12-08 本轮实际文件边界

2026-12-09 R103修复不新增生产文件：修改RMP cpp，分开原始/投影对偶校验、失败时核对实际稀疏矩阵并输出列身份；修改DVRP solver接口hpp/CPLEX cpp，提供一次严格数值重求并恢复共享环境参数。`solveLp`只在剩余预算内重试，完整重读后仍经过全部原有检查。修改现有`run_alignment.py`让METRICS/根割解析独立于状态审核；夜间脚本增加可选RMP门禁，用户单命令先验证再跑R103。扩展既有RMP cpp/Python测试及CMake登记，不新增测试文件。输入/输出、起点语义、分支和定价保持不变；不会就地更新旧冻结批次。

K5续作不新增生产文件：在RMP hpp/cpp增加`cleanColumnsRouteOpt`；CG hpp/cpp增加独立`routeoptColumnLifecycle`开关、按原版10000/0.67策略调度清列及闭合时登记；节点会话hpp/cpp增加显式`collectRoutes(保留RouteId)`，目录改用不复用ID的稀疏存储；BBT hpp提供只读open-node遍历，BP cpp在节点边界传入全部活动/排队引用。配置和观测回显aligned rev4。修改既有node_session与双向solver测试cpp，不新增测试cpp；C203脚本继续私有构建、门禁、串行各1800秒。本轮不运行测试。

所有权例：根节点求解途中产生20万条临时列，但活动LP可反复清理；只在闭合时将仍需继承的1万条登记为RouteId。两个孩子共享这些ID；若一方结束，其独有且另一方不引用的ID才可被回收。已回收ID永不分配给新路线，删除LP列不是永久变量固定；完整定价仍可重新生成它。外部调用者必须显式给出完整保留集合才允许收集，不能在独立NodeSolver中猜测外部持有者。

不新增生产hpp/cpp。修改既有`optimization_data.hpp`、pricing的3个hpp/5个cpp、RMP的hpp/cpp、CG的hpp/cpp、配置cpp和必要的整数复核/列池接线；测试复用既有pricing/CG/配置入口及C203工具，增加专项用例。上游阶段接口不变，RMP通过`RmpDuals`显式传递容量松弛模式与外部容量行对偶。

容量松弛的外部适配：每个外部起点增加`sum(load(r)*lambda_kr)<=R^k`。整数解中该起点恰好选一条路线，因此该行恰好保证该车真实容量；原始起点超载的整数路线仍按原版加入客户集合RCC并重新定价。公共Q的RCC不能替代外部专属容量行。真实可行整数解均满足这些行，故不改变其集合；松弛LP下界有效。只在整数LP且无softbox扰动时触发容量修复；每次新RCC排除当前超载路线，有限受限路线域下不重复接受同一违例。

软盒为真实LP正负扰动列，独立于Phase-I变量和真实路线；启发式结束时按gamma收缩，清零后重新求原LP，再运行EXACT。存在扰动质量时不能采纳LP整数见证、计算完整节点证书或启动最终枚举。独立整数路线复核始终保持严格容量检查。

分界连接由扩展时记录（前缀ID、下一客户；资源和成本从前缀及只读图读取）；跨界新标签不进入前向池。起点晚于分界时允许空前缀跨界；整条路线在分界前可由直接返场覆盖；容量切分保留原有跨界前缀语义。相同检验数只作供列筛选，不合并最小值证据。

## 1. 保留与职责划分

保留StageProblem/StageRoute/StageSolution及StageData、StageSolveSession、NodeState、NodeSolver骨架。客户ID、startKey、RouteId、模型列ID和solver列号继续分离。动态控制器只消费核查后的StageSolution，不读取pricing缓存或solver状态。

节点循环仍唯一，按资源生命周期、供列策略、域/证明更新、观测拆职责，不新增平行求解版本。配置/策略可变，但共享阶段数据只读，兄弟节点和不同阶段隔离。

## 2. 第一批文件与接口（P0）

**后端子项已验收（2026-12-02）：** CPLEX/Gurobi 独立构建、公共 E/L/G、基/克隆和 LP/MIP 原解分类已接通；两后端手算、RMP、列池及 cutoff 专项通过。实际范围、独立 oracle 的共享层边界和证据路径见[双求解器说明](../实现说明/DVRP双求解器接口与验证说明.md)。这是 P0 后端子项验收，不替代整体性能目标或最终全量回归。

- `src/configuration/include/solver_profile.hpp`、`src/configuration/src/solver_profile.cpp`：共同创建/校验BpOptions及effective profile；生产CLI与测试均调用。新增测试cpp在test/configuration。旧命令行保持原义，aligned显式选择；不隐式启用不支持的RF组合。
- `packages_dvrp/common/solver_interface`：增加独立Gurobi实现，统一LP/MIP分类、是否有解/界、时限/参数、释放、基/克隆；改现有RMP及pool_mip中的CPLEX直接访问。CMake按后端只链接一套生产对象，测试oracle不得与生产类型宏混编。
- `test/benchmark/alignment_harness.py`：源码/保护文件冻结、原始命令/程序证据、8小时预算账本和性能运行互斥；最终配对复用独立物理核查器，不调用生产路线验证。

例：读取c101的八列静态副本后创建stage，aligned配置产生显式有向弧/桶图/双向/ng/cuts选项，公开BpController::solve仍接收stage与options；Gurobi只替换solver层，返回同样的路线/状态结构。未指定profile的旧CLI不因此改变默认。

## 3. 加速证据协议（P3/P4的前置）

完整LP定价证据、整数改善域证据、枚举完成证据是三种不同结果。证据绑定实际阶段数据、起点/分支、model/dual、ng/cut-memory版本、图资源配置和阈值。仅完整LP证据允许原LP闭合；整数改善域只证明删除部分不可能参与更好整数方案；完整枚举加合法MIP终结条件才允许节点收尾。

SearchCutoff（外部数值阈值）与IntegerWitness（已验证路线）分开；没有见证时cutoff失败返回独立未获解状态，不得Infeasible/Optimal。原有效标量下界可保留，但域/割/ng变化后旧dual与闭合凭据失效。

例如RC201从当前合法UB和完整定价证据建立改善域，枚举受限中断时只保留核查过的路线供列/UB，不允许终结；枚举完成后才用最终MIP的状态、原解、界联合判断。Phase-I不得据不完整域判全问题不可行。

## 4. 实施检查点

1. P0冻结、完整旧Release回归、配置/后端/观测统一；结构改动与冻结语义对照。
2. P1对照RC101根割轮次/记忆/停止；只保留有证据的调度改动。
3. P2对照C201/R201/RC201供列/LP；双向启发式/稳定化按收益接入同一循环。
4. P3/P4先核查上述证据协议，再引入标签界复用/RC fixing/安全枚举，不能删除完整图回退后仍宣称旧证明。
5. P5冻结统一配置、18+6配对及动态/后端回归；未做组件明确登记，不用代码存在代替真实触发。

每个检查点保存命令、源码/程序hash、状态、路线核查、工作量和性能账本。原版不得与DVRP性能运行并发，不与编译/重回归抢资源。内部方案可按本计划调整，但不得触碰模型和保护边界。

## 5. P3第一步：复用后向桶界，仅加速精确拼接

**范围：** 本步不是安全消弧或改善域搜索。保持完整域最小检验数接口，普通标签、单向及启发式不变。`PricingOptions.bidirectionalBucketBounds` 默认关闭；开启后仅作用于双向EXACT桶图。

当前后向搜索已按每个客户、时间桶保存排序标签、桶内最小检验数，以及该桶至更晚桶的累计最小值。旧拼接又逐起点重新分桶排序，并逐标签检查成本。本步直接只读复用同一后向组的桶索引；前向仍使用各起点自己的时间、容量和分支规则，不跨组混用。

**安全性。** 固定前向标签 $F$、下一客户 $j$ 和桥弧成本 $d$，后向标签 $B$ 的完成检验数为

$$\bar c(F,j,B)=g(F)+d+g(B)+h(F,j,B),\qquad h(F,j,B)\ge0.$$

非负项来自当前非正割对偶对应的lm-SRC拼接进位；客户、分支及RCC的桥弧费用已经进入 $d$。令 $m_{jb}$ 为桶内后向标签最低 $g(B)$，$M_{jb}=\min_{q\ge b}m_{jq}$。因此 $g(F)+d+M_{jb}$ 是从桶 $b$ 起全部后向拼接的下界。容量、时间、访问记忆和分支义务尚未检查，只会进一步缩小可行集合，不会破坏这个下界；共享后向组用组内最大容量，仍是各起点可行后缀的超集。

从允许的最早桶向后扫描时，若该下界严格大于当前安全候选阈值，则剩余桶都可跳过；桶内界只排除单个桶。阈值仍取旧实现的 `max(bestRc, batchCutoff)`，不是强行取0，因此正的全域最小检验数和最优见证也保留。严格 `>` 保留等成本情况；具体路线继续经过原容量、访问记忆、分支及进位检查，最后独立回溯复核。

该证明只针对已完成的后向半程与其拼接范围，**不允许**据此删除任意前向半标签、物理弧或未覆盖的后缀。也不允许跨dual/ng/cut/分支版本复用这些成本界。每个定价调用重建标签逻辑状态；共享只发生在本调用中规则相同的后向组内。

文件限于`pricing_controller.hpp/.cpp`、`labeling_bidirectional.cpp`和既有`test/pricing/bidirectional_test.cpp`。新增统计区分桶界检查、单桶跳过、累计界跳过、后向索引复用。开关关闭保留旧循环；开启与关闭均对独立路线全集核查正/负最小检验数、四弧分支、不同容量起点、ng、节点/弧记忆及共享开关；硬中断仍清空候选和证明。

## 6. P3第二步：可选容量切分，保留时间桶与完整资源检查

**范围：** `PricingOptions.splitResource` 显式选择 `Time`（原默认）或 `Capacity`；只作用于双向EXACT。时间桶、时间窗、完整容量检查、ng及割状态规则全部保留；这不是原版容量桶的完整迁移，也不是原版SINGLE_RESOURCE容量放松。不按实例名称自动选择。启发式和普通单向不改变。

当前前后向标签的`load`均包含端点客户需求。因此不能把两边简单截成不超过半容量，否则容量10、需求6的单客户合法路线就会丢失。容量模式对起点$k$令$h_k=\rho R^k$：前向允许从`parent.load <= h_k`生成一个跨阈值标签，保留它用于返场和拼接，但不再由该标签扩展客户；后向标签的累计需求至多为$(1-\rho)R_{\max}$，其中$R_{\max}$是同一后向规则组的最大剩余容量。实际拼接仍检查$load_F+load_B\le R^k$及该起点时间条件。

**覆盖性证明。** 对任意合法路线，若全部客户需求之和不超过$h_k$，完整前向搜索已覆盖；否则取第一个前缀累计需求超过$h_k$的位置。它的父前缀尚未超过阈值，因而跨阈值标签能够生成；余下后缀需求不超过$R^k-h_k\le(1-\rho)R_{\max}$，所以后向搜索覆盖该后缀，或后缀为空而由前向返场覆盖。需求非负，故之前的前缀、后缀扩展也满足各自截断。零需求、$\rho=0/1$和单客户需求超过半容量均满足同一论证。实现沿用资源容差，后向额度同样允许原有容量容差，不引入更窄的可行域。

前向支配仍比较完整时间、载重及访问/割/分支状态；载重更小的标签不会更早失去跨阈值扩展能力，因此原充分支配条件仍安全。后向仍使用组内最大额度的超集，起点专属实际容量在拼接处检查；共同后缀的成本和割进位规则不变。时间桶只是标签处理顺序，不要求双向切分轴也必须为时间。切换切分资源时重置平衡比例的复用依据，不能沿用另一轴上的自适应状态。

生产改动限于pricing选项、工作区字段、前向扩展截止与双向调度；不改变根/节点/后端。新增统计计容量切分起点数及被截止的后续扩展尝试。验证包含同dual独立枚举与单路径MIP、Time/Capacity切换顺序、两种后端/共享/桶界开关、不同容量和出发时间、零需求、跨阈值大需求、强制弧、ng与节点/弧记忆进位，以及中断后重新调用。收益由固定性能实验另行判断。

## 7. P4最小方案评估：完整改善路线枚举与MIP收尾

> 状态：历史方案评估；2026-12-03已获恢复实现授权，实际接线与数值协议见§14。池MIP自身仍没有全节点完整性证明。

**结论：数学上可行，但不能把当前定价候选池改名为枚举池，也不能预计小改即可复现原版 RC201 的收尾速度。** 原版 `callEnumeration` 调用专门的 `enumerateMIP`，只有成功后才进入枚举状态；当前 DVRP 只有路线登记库及只供 UB 的有限列池 MIP，尚无对应完整性证据。

1. **启动条件和证据。** 必须取得当前节点已闭合的 Cost LP、核查过的全阶段整数 UB，以及冻结的阶段/起点/分支/ng/割记忆/dual 版本。Phase-I、仅启发式定价或只有数值 SearchCutoff 均不启动首版。证据保存完整性标志、阈值、全部起点覆盖和数值误差口径；状态变化即失效。全局 UB 可来自另一节点，它是剪枝目标，不冒充本节点可行路线。

2. **充分条件。** 记等式和有效 `<=` 割对偶的右端积之和为 $D$，割对偶非正。对任何节点合法整数解，$c(\lambda)\ge D+\sum_r\bar c_r\lambda_r$。每个外部起点恰好一条路线，原始路线至少服务一个客户，故总路线数最多 $M=|N|+|K^E|$。若已证明所有合法 elementary 路线的检验数至少为 $m\le0$，则任何成本小于已核查 $U$ 的解中，每条被选路线满足

   $$\bar c_r<U-D-(M-1)m.$$

   因为其他至多 $M-1$ 条路线的检验数和不小于 $(M-1)m$。所以完整枚举该阈值内的全部合法路线足够覆盖所有改善整数解；不能只用任意历史 LB 代替这一份同 dual 的分解证据。统一使用路线成本，固定成本不重复计入。

3. **ng 与枚举范围。** ng 的完整定价域是 elementary 域的超集，理论上其安全最小 rc 下界可作上述 $m$；ng 重复客户列只用于 LP，最终枚举/MIP 必须 elementary。外部直接返场列必须覆盖。首版用独立、有限预算的 elementary DFS，不使用普通“最低 rc 标签支配”删除路线；同终点的较贵前缀可能覆盖不同客户，仍可能是全局整数解必需列。已有受支配标签和 `RouteCatalog` 都不能证明枚举完整。

4. **数值必须额外审查。** 当前 `computeBound` 明说其 guard 是浮点保守余量，不是区间/有理证明。因此不能直接拿其最小值和一个经验 epsilon 宣称安全 RC fixing。至少要对 $D$、终端路线 rc 及后缀界采用向外舍入误差区间：用 $D$ 下界、$m$ 下界、$U$ 上界形成放宽阈值，只在路线 rc 下界严格超过阈值上界时排除。没有可靠 $m$ 时可用解析宽下界或取消 RC 筛选，但必须预算中断，不伪造完成；资源可行性也沿用生产容差或取超集枚举后独立核查。直接使用成本网格取整需要额外验证，不在此默认假设。

5. **MIP 终结协议。** 枚举完整才允许另建 `EnumerationMipResult`。有限池最优只在其路线全集覆盖全部改善解时才能终结节点；限时只保留独立核查见证。MIP 池不可行/其有效下界达到 $U$ 时可证明本节点无改善，不等于原节点全域不可行。保留未完成的树分区；任何时间/路线/内存中断返回 `Incomplete`，最多把合法新列和整数见证交回原 BP，绝不结束该节点。已有 `solvePoolMip` 继续保持只供 UB 的旧含义。

6. **必要改动与成本。** 建议新增 `enumeration/include/node_enumeration.hpp`（带版本的请求/完整性结果）及两个实现文件（无支配枚举、最终 MIP），在 BP/NodeSolver 单点接入，并增加独立全集/故障测试。可复用阶段资源、列身份和 Solver，不复用测试枚举器作为生产 oracle。小实例正确版属于中等新增模块；100 客户可用版还需要可证明的 gap 后缀界、双向不丢列枚举及额度调度，明显大于本轮 P3 的桶索引复用。若无法在预算内完成或阈值证据不够稳，应保留普通 BP 并明确 P4 未完成，不能将有限列池 MIP 包装成 RouteOpt 同级枚举收尾。

## 8. P2：精确供列后恢复被软额度推迟的启发式周期

**范围：** `EarlySupplyOptions.restartAfterExact` 默认关闭，保留原32次有效软限供列额度。仅 Full 节点求解的 Cost 阶段适用；不改变 Phase-I、分支 HeuristicProbe、路线合法性、检验数、定价证明或硬预算。这不是原版算法的逐行搬迁，也不是每次 EXACT 后无条件重启。

旧策略会在 LIGHT/HEAVY 仍提供真实新列但达到软限次数时升级；升级到 EXACT 后，只要没有 Phase/ng/cut 域重建，后面始终 EXACT。原版同样分层升级，但其启发式循环没有这项32次有效软限供列额度，不能把两者的停止含义等同。

新策略只增加一个节点局部 `deferredHeuristic` 标志：因 `productive-soft-limit-round-limit` 升级时置位；后续完整 EXACT **实际加入新模型列**后消费一次，重置供列计数并返回 LIGHT。LIGHT 的标志允许穿过 HEAVY 的自然无新列退出，因为两者共属本次延后的周期。仅自然 `no-new-columns` 不置位；EXACT 无负列时正常进入原闭合/ng/割流程，不重启。Phase 变化、ng/割重建和列清理同时清除标志；不向父子节点、其他阶段或探测模型传播。

**正确性边界。** 启发式只补充经过原对偶重新核查及路线验证的真实列，不能发布下界或无负列结论。恢复周期只发生在既有完整 EXACT 证明对象已核验、且确实有新列加入之后；原有列进展检查、独立整数核查及 EXACT 闭合条件不变。因此不会把局部启发式穷尽当作完整定价，也不会改变允许的整数方案。任何硬超时/资源中断仍优先返回未完成。每次恢复需要一个已达到额度且实际供列的周期及其后的精确新列，不能由连续空调用自我循环；整体仍受原 LP 轮数、时间和路线库上限控制，不新增收敛保证或预算。

观测字段 `RootCgIteration.heuristicRestartedAfterExact/heuristicRestartReason` 只记录消费事件；恢复原因固定为 `productive-soft-limit-deferred`。测试检查真实恢复、关闭时旧轨迹、自然无新列、Phase-I、HeuristicProbe、硬停止、ng/割重建，以及 LP/MIP 独立全集和三事件距离28/失败阶段不执行。代码仅改既有 CG 头/实现及现有测试，收益须由固定配置实验判断，不先修改默认。

## 9. P3第三假设：资源已限制路线长度时，省略冗余的访问次数支配条件

> 状态：代码、验证03及五组开关对照已完成；无新增完成例，默认关闭，revision 2首次正式结果不覆盖。

**结论与范围。** 当前 ng 定价保留“每条路线最多访问本阶段客户数 $n$ 次”的保护，并在支配时额外要求 `visits(A) <= visits(B)`。若容量或时间已能证明任何完整可行路线都不可能访问超过 $n$ 次，则这项支配条件是冗余的。实现仅在获得该充分证书时省略这一项比较；`visits` 字段、扩展上限、拼接总次数检查、路线恢复检查全部保留。C++ 开关默认关闭；不删除容量资源、不迁移原版 SINGLE_RESOURCE 放松、不改变 ng 路线域、RMP 系数或模型。

### 9.1 充分条件及支配证明

令 $d_{\min}$、$s_{\min}$ 为当前阶段客户的最小需求、最小服务时间。起点 $k$ 的剩余容量为 $R^k$、最早出发时间为 $T^k$，返场期限为 $H$。在精确算术中，下列任一严格条件足够：

$$d_{\min}>0,\quad (n+1)d_{\min}>R^k+\varepsilon_Q;\qquad s_{\min}>0,\quad T^k+(n+1)s_{\min}>H+\varepsilon_T.$$

这里 $\varepsilon_Q=\varepsilon_T=\texttt{TOLERANCE}=10^{-6}$，只是现有资源可行性容差，不是新增加的放松。需求非负，旅行和等待时间非负；每次重复访问也累计需求和服务时间。因此超过 $n$ 次访问必违反至少一种资源约束。

对满足其他充分支配条件的同终点标签 $A,B$，任取 $B$ 的可行共同后缀。原资源、ng 记忆包含关系、分支义务和割余数补偿保证该后缀接到 $A$ 后仍资源可行且检验数不更差。上述证书进一步保证这条替代路线自动不超过 $n$ 次访问，因此现有长度保护不会截断它。故不需要再要求 $\operatorname{visits}(A)\le\operatorname{visits}(B)$。后向对共同前缀作同样论证。NG、分支和割状态条件不删除，也不跨不同起点直接比较前向标签。

### 9.2 按实际前后向时间语义作向外舍入检查

不能只将上式乘法结果与一个经验 epsilon 比较。前后向各自累计后再拼接，浮点结合顺序不同，单次前向 $n+1$ 步试算不足以直接证明所有拼接。

已核实 `BackwardSearch::extend` 的 `back.time` 是**后缀首客户服务完成时刻的上界**：减去的是下一客户的服务时间；单客户后缀上界为 $H+\varepsilon_T$ 减返场旅行时间。拼接计算的是 `max(front.time + travel, ready) + service`，再直接比较 `<= back.time`，没有额外一次拼接容差。因此下面使用 $F_{p+1}$，不是 $F_p$；首个后缀客户的服务只计算一次。

记 `down(x)`、`up(x)` 为对一次浮点计算结果分别调用 `nextafter(x, -infinity)`、`nextafter(x, +infinity)`。在一次定价调用内，为起点或共享后向组建立：

- 容量下界：$L_0=0$，$L_i=\operatorname{down}(L_{i-1}+d_{\min})$，$i=1,\ldots,n+1$；$U_Q=\operatorname{up}(R_{\max}+\varepsilon_Q)$。
- 前向完成时刻下界：$F_0=T_{\min}$，$F_i=\operatorname{down}(F_{i-1}+s_{\min})$，$i=1,\ldots,n+1$。
- 后向首客户完成时刻上界：$B_1=\operatorname{up}(H+\varepsilon_T)$，$B_m=\operatorname{up}(B_{m-1}-s_{\min})$，$m=2,\ldots,n+1$。

检查全部 $0\le p\le n$、$1\le m\le n$ 且 $p+m>n$ 的组合，**另加 $p=0,m=n+1$**：

$$\operatorname{down}(L_p+L_m)>U_Q\quad\text{对全部组合成立，或}\quad F_{p+1}>B_m\quad\text{对全部组合成立。}$$

两条分别构成容量证书、时间证书，任一证书成立即可。浮点加减法单调，逐步向外舍入使 $L,F$ 不高估真实实现的累计载重/完成时刻，$B,U_Q$ 不低估允许上界。时间式中，前缀及桥首客户计 $p+1$ 次服务，后向剩余计 $m-1$ 次，合计恰为 $p+m$。组合 $p=n,m=1$ 覆盖前向第 $n+1$ 次访问；新增的 $p=0,m=n+1$ 覆盖后向替换标签后继续逆扩展、先碰到次数保护的情况，具体为 $\operatorname{down}(L_0+L_{n+1})>U_Q$ 或 $F_1>B_{n+1}$。不能仅从前向检查推断后向检查成立，因为两种向外舍入方向不同。其余组合覆盖前后向拼接的不同累计顺序。每组仅 $O(n^2)$ 标量检查，不在每次支配时重算。

前向证书用本起点的 $R^k,T^k$；共享后向组用**整个兼容组**的最大 $R^k$、最小 $T^k$，不能用代表起点或容量切分后的后缀额度代替。组证书不成立时，后向仍比较次数，即使某个前向起点已有证书。$n=0$、相应最小值为零、任何中间值非有限或边界无法严格分离，均回退原规则。动态阶段、起点资源、分组改变即重算；不跨调用保存失效证书。

只读数值核查：C101/C103/C104 为 $n=100,d_{\min}=10,Q=200,s_{\min}=90,H=1236$；C201/C203/C204 为 $Q=700,H=3390$，其他上述最小值相同，两种证书均成立。逐文件核对 R201—R211 的 $d_{\min}=1,Q=1000,s_{\min}=10,H=1000$，RC201—RC208 的 $d_{\min}=2,Q=1000,s_{\min}=10,H=960$：容量条件不成立，时间条件成立。按上述向外舍入递推实际检查每组5051种组合（含后向边界），R2、RC2最小时间余量分别约9.999999和49.999999。这里只证明判据可触发，不是求解性能结果；动态小阶段不能沿用静态100客户结论。

### 9.3 文件、观测及验证边界

不新增平行定价器或通用资源框架。实际使用现有文件及类型：

- `pricing_controller.hpp/.cpp`：默认关闭的 C++ 选项`resourceCertifiedVisitDominance`、统计汇总；统一配置增加显式`--visit-dominance on|off`及CONFIG回显/身份，不改变legacy、baseline、aligned默认。
- `pricing_internal.hpp`、`labeling_common.cpp`：`Work` 的本调用证书及前向支配条件；不是另造 `Context` 类。
- `labeling_backward.cpp`：`BackwardSearch` 接收组证书，只省略后向次数比较。
- `labeling_bidirectional.cpp`：兼容组累计最大容量/最早出发时间并建立组证书，实际拼接保护不变。
- `bp_controller.cpp`：将节点迭代的五项新计数累加到阶段结果，保持现有溢出检查；测试逐项核对迭代和与BP汇总，避免内部已生效但对外显示0。
- 既有定价、独立单路径 MIP 和 BP/动态测试：复用 oracle，不将 oracle 改成生产判据。

统计至少区分证书成立的起点/后向组、因证书省略的次数比较，以及**`visits(A)>visits(B)` 但其余条件满足、实际成功发生的支配次数**。后者用于证明机制真正发挥作用，不把设置开关当成优化已经生效。

正确性覆盖容量/时间分别成立、相等及紧邻舍入边界、零需求/零服务、动态 $n$ 缩小、组内不同容量和出发时间、组证书失败而单起点成立、共享开关及求解顺序、普通/桶图和两切分轴、ng与节点/弧记忆进位、强制弧、正最小检验数、两阶段和极小预算中断重试。必须保留两类数值拒绝样例：$n=3,d_{\min}=0,s_{\min}=0.25,T=H=2^{53}$，以及 $n=3,d_{\min}=0,s_{\min}=1,T=0,H=4-10^{-6}$，均不得发布证书。共享组反例用原始起点专属禁弧将它分到另一组，再令晚发、小容量外部起点排在待检查组首；不能让默认先遍历的原始起点掩盖“误用代表起点”的错误。固定同 dual 的枚举/单路径 MIP 核查最小检验数与每条候选，再以完整 LP/IP 和动态闭环复核目标、有效界与执行轨迹。

先完成当前冻结验收，再由主任务按剩余性能账本批准隔离试验。建议首批 C103、C203、R202、RC201 覆盖四类资源情况；R211可作为“后向构造尚未完成、拼接次数为零”的压力补例。只切换该开关，统一同一后端、输入、预算、批次与其他选项，串行记录标签/支配/逆序次数支配及时间。判定先看目标/有效界和见证一致，再看实际支配压缩与总体成本；没有稳定收益则保持关闭，不据此扩展为删除容量维、扩大 ng 次数域或追加未经批准的新策略。

## 10. 正式配对暴露问题后的有限配置复核

> 状态：冻结验收03、三组单项及一次组合复核均已执行；组合gap为0.3723%但仍超时，详见验证报告第8节，不修改当前生产默认。

RC103正式运行在根割工作额度中断后进入48节点，仍只有较差整数上界。源码和日志已区分：最后RCC消耗完本家族分离额度而取消，随后lm的分离可用额度为0，尚未开始快照；这不是完整扫描后不存在违反割。现有列池MIP又有每节点2次、每阶段8次/5秒的额度，早期可能已用完，没有为LP闭合预留一次调用。

因此在当前冻结48次对照及动态检查全部结束后，使用同一份已验证CPLEX生产二进制，对RC103串行运行三种配置，各300秒：

1. `aligned` revision 2 原配置重跑控制，不替换首次结果；
2. 仅将 `--root-cut-work` 从2000万改为1亿（P1第二假设）；
3. 保留2000万工作额度，仅设 `--pool-mip on`，验证已有整数上界功能。

其他根轮数、活动割名额、10秒重定价停止、批次、ng、时间/标签上限完全相同。只计实际有效界、独立核查的整数见证、工作量和完整耗时；若pool无收益，不能推断成熟列池上的MIP也无价值，因为当前早期调用额度可能已耗尽。池MIP始终只供UB，不当作完整枚举或全节点最优证明。不把提高工作额度直接写入默认，不依据单例盲目增加其它额度；只有明确收益后才考虑一次有限组合复核。

所有运行进入同一个8小时账本；不与编译/正确性测试并行，不覆盖原正式结果。任何目标/可行性/有效界冲突均停止后续性能运行。

## 11. P1第三假设：初始全客户RCC的隔离诊断

> 状态：隔离小例与四次短测已完成；全部大例短测未闭合，ON最终快照割对偶均为0，不接入生产或修改默认。

原版从初始RMP就建立 `路线数 >= ceil(总需求/Q)`；DVRP的自动RCC通常在根列生成闭合后才分离。这是实际流程差异，不仅是割额度不同。本轮已在已有RootCg独立入口中比较全客户RCC开/关，两组均关闭后续自动分离，保留共同profile的ng、定价、预算和初始化。只测共同根列生成，不把该诊断结果当完整BP提速。

**使用的仍是现有有效RCC。** 令路线客户访问次数为 $m_r$、$z_r=\mathbf1[m_r>0]$，全客户集合 $N$ 的内部连接系数为 $b_N(r)=m_r-z_r$。客户覆盖行计访问次数，故真实路线满足 $\sum_r m_r\lambda_r=n$。任意合法整数方案满足 $D\le Q\sum_r z_r\lambda_r$（所有外部剩余容量不超过 $Q$），因此

$$\sum_r b_N(r)\lambda_r\le n-\lceil D/Q\rceil\quad\Longleftrightarrow\quad\sum_r z_r\lambda_r\ge\lceil D/Q\rceil.$$

外部空返场路线的 $m_r=z_r=b_N(r)=0$。这是非空路线的有效容量下界，不限制原始车场可用车辆数，不使用输入NUMBER。ng重复访问仍按次数计，系数恒等式不变；割只须保留合法整数方案，并非要求所有ng分数解满足。Phase-I中客户等式的人工量尚未归零时不使用上述等价变换作对照；全N的RCC右端非负，全人工初解仍可行。

范围限于ignored build下的诊断driver，链接已验证冻结源码的共同生产库，不改生产BP入口、RMP或系数实现。现有 `manualRccSets` 能在Phase-I之前注入并传入定价、有效界计算；两组自动割均关闭，避免手工割禁用管理/缩减造成混杂。空客户或现有RCC精确整数口径不支持的输入显式跳过/拒绝，不静默改公式。

先用手工小例独立检查RCC与非空路线数行的LP等价、外部空返场及ng重复系数；再固定C203/R202各做开/关60秒首根筛查（最多4分钟实际求解）。记录Phase、人工量、非空路线权重数、全N割对偶/松弛、首次EXACT、标签/支配、最终状态和有效界；导出列/LP值，由独立代码核查成本、资源、覆盖与割系数。初始单客户LP上该割通常松弛，不能假定第一轮对偶非零。未闭合不得把RMP值当有效根下界；不同ng强化终态也不能把LP差额全部归因于这一行。

试验在现有visit批次和生产构建检查结束后串行运行，计入同一开发性能账本。若无实质触发或收益，停止这一假设；若出现明确收益，再按已批准主链范围补充生产接口、完整正确性与正式配对验证，不能仅凭隔离实验直接启用默认。

实际结果：11次小例独立LP核查与四次大例快照审计通过；C203/R202开关各一次60秒均TimeLimit，无新的完整域下界或更好整数见证。ON最后快照的割对偶均为0、松弛分别约17.44/46.58；未记录每轮割对偶，不能推断全过程均为0。本轮停止扩测并不接生产，完整结果见[验证报告第10节](../结果/DVRP性能主链对齐验证与速度结果.md#10-初始全客户rcc两例60秒根节点隔离诊断)。

## 12. 持续goal：按层拆分EXACT供列批次

> 状态：EXACT专属批次已接线，两后端增量专项各21/21；速度未验证。构建/实验因用户要求路线重评而停止，不覆盖首轮验收。

**原因。** 原版启发式供列上限30、普通EXACT上限1000；DVRP目前三层共用每起点16条。此前把三层一起改64的试验，不能回答“只增加昂贵EXACT一次返回的列数、保持便宜启发式行为”的问题。原版也不是达到1000列就提前停止半程标签；本步保持现有完整搜索与最小检验数证明。

**接口与调用链。** 只修改既有CG头/实现、配置、CLI及对应测试，不新增生产类或平行求解器。`RootCgOptions.exactMaxNegativeRoutesPerStart`使用可选正整数，默认未设置；未设置时沿用`pricing.maxNegativeRoutesPerStart`。CG在每次构造本轮`PricingOptions`时，仅对`level==Exact`覆盖批次。每次迭代记录实际批次；生产CLI增加`--exact-batch-size N`，CONFIG和配置身份同时保存`inherit`或显式数值。原`--batch-size`语义、legacy/baseline/aligned默认、启发式探测和独立pricing接口不变。

例如`--batch-size 16 --exact-batch-size 1000`：LIGHT/HEAVY仍最多每起点16条，EXACT最多1000条；外部起点各自计数，不能将不同起点混成同一条路线。只有已找到且通过原有路线/检验数复核的负列进入RMP，仍包含实际最小检验数见证，不保证全域前1000条。到达批次上限不终止EXACT，不改变正最小值、Phase-I不可行证明、下界或重复列无进展检查；硬预算/标签/路线库上限仍照旧停止。

**验证。** 配置默认、覆盖顺序、零值拒绝、CONFIG身份；逐轮检查LIGHT/HEAVY/EXACT实际批次。固定dual测试比较不同批次的最小值与独立全集，逐列复核；根CG及BP对照完整LP/MIP，覆盖多起点、四弧、ng、两种割记忆、Phase-I、继承、超时与三事件距离28。保留独立oracle，不根据新算法修改预期最优值。

正确性通过后，从同一冻结程序以16/1000做有界串行筛查，至少包含C103（EXACT轮数多）、C203/R202（首次根难闭合）及RC201（供列/LP混合瓶颈）；沿用已有累计预算和保护集合。记录供列量、CG/EXACT次数、搜索/加列/LP时间及路线库占用，不以减少迭代自动推断总耗时改善。批次扩大也可能增加候选收集/拼接成本；若出现该开销，用固定快照定位，不盲目进一步加大批次。

## 13. 持续goal：双向LIGHT/HEAVY，保持完整证明只由EXACT产生

> 状态：2026-12-03生产接线与CPLEX相关49项合并专项通过；其他构建配置及速度待验，不把接线当作速度已提升。

**原版差别。** 原版VRPTW的LIGHT/HEAVY同样执行前后向半程和拼接；当前DVRP强制两层为Forward。原版还使用不同模型稳定化及供列调度，本步不同时搬入。此步保留完整容量和时间资源，不采用SINGLE_RESOURCE容量放松；后者对外部剩余容量的修复需要专属有效割，不能套用全Q的RCC。

**接口。** 在既有`PricingOptions`增加`bidirectionalHeuristics=false`，配置增加`--bidirectional-heuristics on|off`及CONFIG身份；显式开启须选择Bidirectional、Time轴及非RF。只有Cost的LIGHT/HEAVY使用新路径，Phase-I仍走原前向；EXACT的方向、分割、支配和证明不变。CG候选验证使用同一有效方向规则，不能继续硬编码Forward；不放宽启发式不得发布`starts/minimumReducedCost`的限制。

**复用与隔离。** 不新增定价器。复用`runBidirectional`、兼容起点分组、前后向资源传播和现有拼接。后向LIGHT只按终点/分支义务/rc近似支配，HEAVY再比较后向时间和容量；资源传播、ng、分支、割进位和最终回放仍完整。外部起点对偶只扣一次，各起点最终核查自己的出发时间与剩余容量。启发式使用显式配置的meetingFraction，不读写EXACT自适应比例；标签和本轮成本索引每次清空，基础拓扑仍可缓存。

**软额度不是硬截止。** 一次调用仍共享原始began和硬时限，不能每方向重新获得整份预算。仅新路径把剩余启发式时间按尚待起点分组：组内约三分之一预留后向，后续按起点分配，前向使用本起点余量约三分之二，留剩余给拼接；未使用时间可交给后续处理。具体实现必须采用同一调用的绝对软截止，不累计重置。软标签额度按共享后向与该起点前向的总保留数处理，后向先取约三分之一，实际未使用额度留给前向；失活前驱也算保留标签。硬`maxLabels`和内存约束仍优先。

**部分后向如何使用。** 软中断只说明没有搜索完，已生成标签仍可表示真实后缀。局部捕获后向/前向/拼接软限，保留已生成标签，从active后向标签重新建立排序索引；不能使用未封口桶的minimum/prefixMinimum，也不计为EXACT桶完成界证书。拼接只生成并逐条回放核查真实路线。硬中断/异常则清空整批候选与证明，沿用旧停止政策。启发式始终返回HeuristicFinished/HeuristicLimit与候选，`starts`为空；找不到列只触发下一层，不能闭合LP、证明不可行或剪枝。

**文件。** 仅修改既有pricing头、内部预算/后向/双向/调度实现，CG有效方向验证、配置/help及BP统计汇总；测试扩既有layered_pricing、bidirectional、layered_cg/bidirectional_solver。不新建平行solver或改变StageProblem/RMP。统计区分后向/前向/拼接软停止、部分后向组和实际拼接负候选，逐轮到BP总计均核查。

**验证与实测。** 必须有确定性“后向软标签限额→部分索引→实际双向拼接负列”样例，而不只统计开启开关；覆盖前向软停后的拼接、拼接软停保留候选、零/硬预算清空、空返场、同rc、多外部起点不同资源、四弧、ng、Node/Arc割、原dual重算。启发式后同controller重新EXACT与冷调用的最小值和分割状态一致。全集LP/MIP及三事件距离28/失败不派车复核不减。首轮固定原有16列、软额度、升级及稳定化配置，只开关双向启发式；§12批次收益另列，必要时最后才做有限组合，不逐实例调参数。

### 13.1 双向供列按路线计额，而非按拼接位置计额

> 状态：2026-12-03开始实现；源自C201组合短测退化后的源码核对，尚不将其当作已证实的唯一性能原因。

原版在`updateLabel`登记跨meeting的桥，并在`cleanNegativeTuple`按检验数清理候选；本实现会检查多个可行切分，旧`JoinCollector`先保留K个标签对，输出时才按路线去重。相同路线的不同切分可能占满K个名额，尤其会使启发式过早返回不足K条不同路线。

改为起点内部以完整有序客户序列为键，在加入负候选集合时去重，再执行批次替换与早停。EXACT中相同检验数但不同序列仍保留。最小检验数`best`独立于批次记录，所有精确拼接仍正常检查；中断、候选重放、资源/分支/割核查均不变。起点之间不合并路线，不改meeting边界或支配。

只修改现有双向收集器、统计字段与现有聚合/输出，加一个`joinDuplicateCandidates`计数（实际具备入批次资格但已在批次中的重复路线数，不是所有潜在重复拼接总数）。先做廉价rc资格检查，只有可入批次者回溯序列，完整路线验证仍在最终输出。批次上限仍不是全域前K保证。

正确性依据：同起点、同序列具有相同真实成本、资源轨迹、覆盖/分支/割系数，删去重复表示不删不同路线。`best`不受该删除影响；批次阈值由保留的真实可行路线产生且始终不低于独立最小记录，原最小值搜索证据不变。专项覆盖多切分、等rc不同序列、两后端/启发式层/早停、EXACT独立全集最小值和统计汇总。

**C201短测后的第二项有限调整。** 仅路线去重使不同列12536→16270，但CG951→1022、LP优化12.62→20.10秒、总18.77→28.45秒，两次最优与路线核查均正确。说明不能把批次填满视作加速。接下来对齐原版`cleanNegativeTuple`的供列多样化：仅LIGHT/HEAVY在入批次时合并相差小于TOLERANCE的rc档位，`best`仍独立保留，最后输出也避免与best近似同价的重复档位；增加`heuristicRcDuplicateCandidates`实际计数。允许舍弃同价但不同覆盖的启发式候选，这是供列策略，不是数学支配；不得用于EXACT证明、删全域路线或RMP永久固定。它找不到列仍按旧协议升级EXACT。不增加新选项或修改profile默认，用现有双向启发式开关控制该路径。增加独立候选核查与随后EXACT冷暖一致性测试，再只补一轮C20130秒筛查；即使无收益，也收束本项并转向完成界，不继续逐实例调批次。

## 14. A07恢复实施：改善域枚举与节点MIP收尾

> 状态：2026-12-03生产接线与CPLEX相关49项合并专项通过；稳定后统一多配置验收与性能验证。

调用链为 `BP闭合节点 → enumerateImprovingRoutes → 完整性检查 → solvePoolMip → 核查见证/池下界 → BP界账本`。增加枚举头/实现各一份和独立测试cpp；复用现有stage、资源传播、分支与割系数、solver接口。不更改动态数据契约，不以测试枚举器代替生产实现。

输入是同一StageData、当前节点的完整Cost CG快照、已独立核查的全阶段整数路线成本上界U及剩余硬时间。输出状态明确区分Complete、TimeLimit、ResourceLimit、NotApplicable、Error，附带列、阈值和工作量。局部预算耗尽不结束节点；硬预算照旧停止阶段。启用选项属于BpOptions.enumeration，不让普通pricing承担枚举完整性职责。

冻结当前对偶和CG数值协议：令δ为全域最小检验数减rc误差余量并包含0，L为本快照的保守对偶下界（不是历史保留下界）。CG使用路线数上界m得到 L≤D+mδ。任何成本小于U的整数方案，含路线r时成本≥L+rc(r)−δ，因此只需保留rc(r)≤U−L+δ的路线，并对筛选阈值向外放宽现有误差余量。客户、外部起点、显式弧行、RCC和Rank-1对偶均计入。数值保障沿用现有solver/CG浮点容差体系，不声称有理数或区间算术全局证明。

普通pricing的访问集包含支配不能用来枚举。枚举只允许同完整客户集合、同起点且分支状态兼容的替代，并保留不更差的真实成本/资源；不能跨起点合并。枚举完整性指覆盖所有改善整数方案（允许等价更便宜列替代），不是保存每一种客户排列。外部空返场必须覆盖。最终MIP保留客户/外部起点等式和分支，不依赖cuts才成立的可行性假设。

例如根LP=30、已有整数UB=40：完整枚举范围内求MIP得到40且池有效下界达到40，才能关闭节点。仅枚举到部分路线，即使池MIP最优40，也仍继续BP。

池MIP新增的下界/最优标记只描述输入列池；只有枚举Complete的调用者可以提升成节点证据。池下界B对应全节点下界min(U,B)；池不可行只说明无成本低于U的解，不标整个节点不可行。超时若仍有池下界和整数见证可分别保留，但不把有限解冒充最优；最终派车仍走独立整数与动态核查。

首批专项：独立全集覆盖与最优目标、相同客户不同顺序、起点资源/ID碰撞/空返场、四弧及ng/Node/Arc cuts、标签/路线/时间中断与重试、陈旧证据拒绝、LP30/IP40真实BP收尾。性能筛查只在专项通过后使用少量代表例，未实测不得称达到RouteOpt枚举性能。

### 14.1 成熟列池的调用时机（12-03短测后接线）

RC201短测根节点在24.252秒闭合，但A05的两次节点名额已在第3/53轮用完；当时各只有100条合法整数路线。阶段时间与调用额度尚有余量，不能将枚举未触发解释为枚举内核无效。后续子节点才由成熟池得到1265.5的上界，随即硬超时；日志未保存根闭合时的具体上界，不用最终值倒推。

只在`enumeration.enabled && poolMip.enabled`时调整调度：将原`maxCallsPerNode`中的一次留给节点Cost CG闭合后，其他名额仍用于中途供上界。闭合后的整数/界/cutoff检查若已结束节点，就不浪费这次调用；否则在枚举gap判断前，用成熟快照列池调用一次现有`solvePoolMip`。仍受原每节点、每阶段次数与时间额度、剩余硬时间约束，不增加总预算。关闭枚举保持原A05行为；零额度不调用。

闭合池只贡献独立核查的整数见证，绝不贡献节点下界；更新上界后再判断普通剪枝和枚举门槛。调用结束先保存见证，再处理硬截止，动态停止政策不变。`BpNodeRecord::postCgPoolMip`记录该调用及结果，清除日志中的见证副本；`BpResult::poolMipClosureCalls`区分成熟池调用，耗时和次数仍纳入原pool统计及共享阶段用量。只改既有BP头/实现、CLI观测与枚举测试，不新增控制器或接口层。

验证采用LP30/IP40全集对照、每节点仅一次名额（必须在闭合后触发）、零额度、节点CG中断和枚举中断普通BP继续；候选与最终整数方案继续独立核查。

### 14.2 枚举扩展前的完整 ng 完成标签池

> 状态：设计中，未实现（2026-12-03）。本节是下一步内核补全范围，不把当前半程拼接界或Bellman界写成已完成的原版机制。

**要解决的问题。** RC201本轮枚举保留708987个标签，`joinChecks=0`、`boundPrunes=0`，在最终拼接前中断。当前先枚举完后向、再枚举完前向，最后才拼接；步数Bellman界忽略时间、容量与lm进位，实际没有过滤扩展。`fixedArcs=100`恰好是100条自环，不能当作有用消弧效果。不能据此认定没有改善路线，也不以增加预算代替内核改进。

**原版依据。** 对照原`packages/application/cvrp/src/pricing/include/`：

1. `arc_elimination.hpp::runLabelingForArcElimination`接回越过meeting的边界标签，执行`runLabeling<dir,true,false,...EXACT>`，补展last-half。
2. `pricing_functors.hpp::updateLabel(if_last_half)`用对向标签和`opt_gap`筛选补展；其保证范围是改善域相关完成，不要求保存所有路线排列。
3. `enumeration.hpp::determineIfEnumeration`要求消弧补全成功；`enumerateRoutes`随后复制两侧桶，供`extendKernel4Enumeration`使用。
4. 每个枚举扩展在保留前，依次经过对向累计桶rc界、桶内rc界、具体标签的资源/记忆/Rank-1拼接检查；之后才做枚举同集合支配。

所以原版不是把普通EXACT的half标签池直接当作任意前缀的完成证书；当前DVRP的桶级拼接过滤也只覆盖已生成的半程池。

**目标调用链与最小边界。**

```text
当前Cost CG闭合
→ 保留最后一次匹配的EXACT两向池及crossing队列
→ 用当前改善阈值补展last-half并封口完成桶
→ 枚举每次extend后、retain前查询对向完成池
→ 原同集合枚举支配、最终拼接、Complete及MIP协议
```

优先复用已有EXACT池，不默认从零完整跑前后向两遍。当前`labeling_bidirectional.cpp`组末清空后向记录、起点切换覆盖前向记录，且普通扩展丢弃越界状态；需调整为可保留本次完整EXACT的分组/起点记录、稳定前驱与crossing状态。启发式池不能替代它；只有最后闭合快照实际使用的原dual精确调用才可供接续。

**输入、输出与证据绑定。** 输入沿用当前`StageData`、闭合Cost快照及§14的阈值$G$，另接同次EXACT池句柄。输出是只读完成池、覆盖状态、适用阈值和工作量；逻辑状态至少区分`HalfReady`、`ImprovementDomainComplete`、`Incomplete`。前者只表示普通双向搜索完成，后者才允许作为扩展淘汰依据。

- 绑定`StageData`对象身份、`stageId/modelRevision/OptimizationStamp`、原dual全部数值、客户索引与当前`BranchContext`。
- 绑定ng内容/revision、cut定义/revision、激活行、Node/Arc记忆及分支行对偶；不能只比较节点编号或割条数。
- 记录各起点的时间、容量、位置及已覆盖方向/资源范围；记录建桶配置、切分轴和meeting，不能把不同布局的桶号互用。
- 改善域补全池记录已认证阈值$G_0$；仅可回答$G\le G_0$的请求。阈值增大、dual或模型域改变必须重新补全，不能拿旧空桶当无路线证明。
- 保留源点直接返场与空客户边界；原始起点不能生成空路线，外部起点的空返场不能因没有客户桶而遗漏。

**起点与资源兼容。** 前向池按实际起点建立：从$T^k$出发、容量上限$R^k$，起始rc只扣一次$\mu_k$；原始起点对应$\tau,Q,\mu_0=0$。后向池从共同返场期限逆推，不扣起点对偶。

后向共享只能沿用已核查的兼容规则：分支禁用/强制连接、弧对偶、ng与割状态相同，使用整个兼容组的最大容量和最早起点时间构造安全超集；具体查询仍检查本起点资源。坐标相同不等于可共享。若补全过滤已经依赖某起点的前向池或$-\mu_k$，应保持起点专属，或明确对整个组取所有起点完成可能的并集，不能用代表起点过滤全组。

**查询与完整性。** 枚举仍使用完整访问集；完成池使用当前普通ng域与EXACT支配，仅作为完成可能性的下界，不作为最终整数列。对枚举前缀$P$，查询同一真实方向的桥和对向标签，检查时间、剩余容量、访问/分支义务，并按现有Node/Arc割规则计算桥接进位；后向枚举查询前向池时对称处理。客户对偶不重复扣，起点对偶只在前向计入。

令$B(P)$为已认证完成池给出的完成检验数下界。任意elementary完成$S$属于当前ng松弛域；EXACT支配为被删除标签保留资源不差、状态兼容且计入割补偿后rc不高的代表。因此在已认证阈值覆盖内，有

$$\bar c(P\oplus S)\le G\quad\Longrightarrow\quad B(P)\le\bar c(P\oplus S)\le G.$$

只有$B(P)>G$才淘汰扩展；数值沿用§14向外放宽协议。累计桶界用于跳过不可能合格的桶，具体状态检查决定是否存在合格完成。普通subset支配只用于完成池；真正枚举仍使用同完整客户集合/分支签名和不差真实成本的规则，不能因完成池较小而改为普通pricing支配。

**半程池反例。** meeting=50，合法后缀首客户最晚服务完成时间为30：它可能接到时间20的前缀，却不在要求`back.time>=50`的后向half池中。若直接把该half池空桶视为`INF`并删除前缀，会漏掉合法改善路线。因此必须先补展相应资源范围；未覆盖区域只能继续补全或不用该完成检查。

**生命周期、预算和中断。** 完成池属于当前节点的当前闭合快照；不可跨动态阶段、兄弟节点、Phase或ng/割变更复用。接续期间保留稳定标签索引和lm状态，不能在枚举尚引用时清空/重用工作区。封口后只读，结束后释放或按同版本所有权回收；基础桶拓扑仍按既有缓存规则管理。

补展、索引和枚举共用原剩余硬时间、原枚举局部时间及总标签/内存额度；旧池保留内存也计入，不能每个方向/起点重置整份预算。某SCC或方向未完成时，不发布对应累计桶完成界；时间/资源中断不把部分池空白解释为无完成。整次枚举保持`Incomplete`回原BP，不关闭节点、不丢已有核查整数见证；下次重试先核对版本，不能继续使用损坏状态。

**文件映射。** 不新增独立定价器或公共插件层：在既有`pricing_controller.hpp/.cpp`管理本次EXACT池句柄及版本，`bidirectional_internal.hpp`与`labeling_bidirectional.cpp`管理组/起点记录和crossing，`labeling_common.cpp/labeling_backward.cpp`复用资源扩展及last-half接续，既有桶实现负责封口索引；`node_enumeration.hpp/.cpp`接入完成池查询，CG/BP仅传递匹配闭合快照的句柄。具体C++签名在编码前按现有所有权收敛，不把内部可变标签暴露给动态层。

**必测反例及验收。** 扩展既有枚举/双向测试，不改独立oracle：

1. 上述早时间窗后缀、跨meeting桥、全路线落在一侧及边界相等；半程空桶必须补全后才可作排除证据。
2. 同坐标不同$T^k/R^k/\mu_k$、起点顺序变化、共享组首起点不是最大容量者，含外部空返场与完全空阶段。
3. 四种弧分支及正分支对偶、累计限制、ng重复松弛、Node/Arc割桥接进位；完成池下界逐前缀对独立全集核查。
4. 相同数字stage/node ID但数据不同、dual/cut/ng/阈值变化，以及未完成SCC、标签上限、软/硬中断后重试；均不能复用陈旧完成证书。
5. 完成过滤开/关保留同一改善整数域，与独立全集MIP一致；每方向/起点的完成状态、过滤标签数和准备成本分开记录。

通过后仅做固定RC201短测对照，不增加时间/标签预算；必须观察到扩展前过滤实际触发，再评估枚举能否完成。若补全本身耗尽预算，如实记录机制成本和未完成，不声称达到原版性能或提前更改默认。

## 15. A11：LP support 缩减、DSSR 恢复与限时加强回滚

> 状态：2026-12-03生产接线与CPLEX相关49项合并专项通过。默认关闭，不改变已冻结基线；验证与收益分别记录。

原版 `call_dynamic_ng.cpp` 的链路是 `reduceNGSet → dssrRound → augmentNG`：先按LP中有流量的客户连接缩小邻域，再加强到缩减前LP水平；后续加强以恢复阶段的CG耗时为基准，超过2倍回滚，超过1倍或增益尾衰停止。DVRP采用同一调度结构，不把割的记忆缩减当作ng缩减。

接口：`NgOptions.adaptive` 显式开启，包含软/硬时间因子（1/2）、增益尾衰0.5、恢复轮数安全阈值8、support路线数200和周期长度8。零时间因子允许确定性回滚测试。`reduceNgBySupport` 只保留旧邻域中当前正权路线客户连接的端点及自身；源点身份、外部起点时间/剩余容量、返回节点都不进入邻域索引。`strengthenNgSupport` 按权重排序路线、最短周期优先批量消环。一次节点求解只启动一轮缩减，避免同一support反复缩减/加强振荡。

缩减在完整Cost LP闭合后启动；保存旧邻域、旧列和旧LP目标。新域重新Phase-I/II与精确定价，若LP值尚未恢复目标则消除support中的环；恢复轮数耗尽或软试探时间耗尽时回滚。回滚恢复旧邻域内容和被过滤的旧列，并合并新域中仍合法的列；revision必须大于当前值，不能恢复旧revision/dual/闭合证据。普通加强同样保存一轮检查点：只有自选加强可回滚，分支正确性所必需的消环不能因软时间策略省略。硬节点/阶段截止始终停止，不转为回滚后延长时间。

正确性：任意含自身的客户邻域都包含所有elementary路线，所以缩减扩大松弛域但不删合法整数解；加强只删带周期的松弛路线。各起点的可行资源与路线归属仍分别检查。两次域变化之间旧LP/dual/完整定价结论均作废，原有效整数域标量下界和核查过的整数见证可以保留。恢复旧LP水平是性能策略，不是正确性的前提；无法恢复时回滚并重求，不能将旧目标当新LP最优。割、起点及分支保持不变，cut-memory版本与ng版本分别管理。

生产只扩展现有ng与节点CG文件，不增加控制器：`ng_route.hpp/.cpp` 提供纯记忆操作；`node_cg_internal.hpp` 保存节点局部试探事务；`node_refinement.cpp` 批量加强策略；`root_cg_controller.cpp` 负责计时、模型/列回滚及重求。结果追加缩减次数/删除记忆项/回滚/恢复轮数和每轮事件。测试新文件覆盖纯记忆域包含、真实缩减/回滚、硬停止、兄弟节点隔离及全集LP/MIP；不复用生产周期检测作为oracle。

- P04s 首轮与顺序（隔离对照）：`pricing_functors.hpp` 在后向初始化才建立返场种子，原版第一次前向扩展不会即时向候选流追加多客直接返场。已有 `bidirectional_internal.hpp` 的定价工作区只记录是否见过已完成的后向搜索，`labeling_bidirectional.cpp` 在调用入口取得首轮标志，在同次所有起点共享，`pricing_internal.hpp` 的单起点 Work 和 `labeling_bucket.cpp` 只控制**启发式**供列时点。例：第一轮前向 1→4→0 不立即提交，但可由后向直接接源或跨界拼接供列；后续轮次立即提交。空返、单客、软停的回退和 EXACT 不受该标志影响。另独立对照只保留分界弧散列表的槽数，按起点分开；不保存弧、标签或价格。比较同价重放、真实求解和快照可复现性后取舍。

- P04s 的状态复现（仅在采用槽数复用时）：沿用 `pricing_controller.hpp/.cpp` 及内部 `pricing_internal.hpp`，以私有友元仅恢复槽数，`test/benchmark/c203_trace_patch.py` 在调用前取快照，`test/pricing/pricing_replay.cpp` 在图预热后恢复。同一原始车场的 `SLOTS 1 0 8192` 表示起点 0 下次从 8192 槽开始，不能据此恢复任何列、标签或约束。v1—3 无此项；v4 记录它。已有限定重放域不扩展，异常起点和槽数拒绝。现有 Python 断言、双向单测及真实定价恢复校验覆盖。
