# RouteOpt 与 DVRP：算法迁移漂移审计

> 状态：已完成（源码与既有轨迹复核；未做新消融或整程验收）
>
> 最后更新：2026-12-12

**结论：主要漂移发生在组件之间。** 两边都叫“双向标签 + ng + Rank-1”，但下一轮定价收到的图、割、价格和分界已经不同。即使把这些输入做成一样，标签支配与割余数处理也不是同一套实现。先看第 1 节的现场证据，再按第 2—5 节追源码；修改顺序只维护在[主链计划 §7](../计划/RouteOpt定价主链实质对齐计划.md#7-漂移复核与修改顺序)。

**口径。** 原版指固定 tag `routeopt-baseline-20261129`（`e89da20`）的静态 VRPTW；当前 `packages/` 与该 tag 无差异。DVRP 指 `03459d4` 之上的未提交 rev6 工作树，主看 [aligned 入口](../../../packages_dvrp/application/dvrp/src/configuration/src/solver_profile.cpp#L108) 与实际参数。下文只把静态、单原始起点时仍存在的算法差异列为漂移。外部起点、承诺任务、动态结算、外部车辆行及其对偶不是缺陷。原版有车辆数下界，DVRP 不添加车队行；这会改变 LP，但不纳入照搬清单。

## 1. 从 R211 找出分叉点

[既有对照与配置](R211与RouteOpt半小时隔离对比结果.md#9-12月12日rev5复测)。同为 100 客户、CPLEX、单线程、无已知上界。取原版完整日志 O 与两次 DVRP 短测（甲、乙）：

| 证据 | 本地目录（均在 build/） | 用途 |
| --- | --- | --- |
| O | `r211-diag-20261212-143756-125485/runs/routeopt/attempt-001/` | 原版 1364.793 s，5 节点，746.7 |
| 短测甲 | `r1d1/run1/` | 节点分离迁移后，295.59 s 超时，UB 4980 / LB 740.95849；已有转弧逻辑，尚未接入新版弧分离 |
| 短测乙 | `r1d2/run/` | 接入弧分离后的采样，175.66 s 超时，同界；只到第 689 次定价 |
| 固定 LP | `r1d2/check2/` | first、next、probe 原版与当前分离器逐列复核，不是整轮运行 |

**不能用 短测甲 的后半段代替 短测乙，也不能把两次超时相加。** 以下编号是各自的定价调用号，不是同一组 dual 的配对。时间来自 `trace.jsonl`；按根节点、EXACT、闭区间筛已完成调用。总计取 pricing_end；O 分向取普通 labeling_end 和 join_end，D 取逐次分项。总计含其他开销；不把 last-half 重复计入。

| 窗口 | 割行数¹ | 完成次数 | 前向 s | 后向 s | 拼接 s | 定价总计 s | 候选 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| O 467–484 | 108 | 18 | 9.860 | 9.296 | 0.334 | 19.497 | 8079 |
| 短测甲 588–606 | 118 | 19 | 18.146 | 25.105 | 2.898 | 47.156 | 9388 |
| 短测乙 588–606 | 118 | 19 | 22.036 | 29.405 | 3.096 | 55.747 | 9388 |
| O 转弧后 572–584 | 151 | 13 | 5.894 | 5.727 | 0.232 | 11.858 | 6005 |
| 短测甲转弧后 689–701 | 198 | 13 | 41.628 | 69.624 | 4.149 | 117.905 | 6364 |

¹ 指模型中的割行，本窗口无 RCC。**不等于非零对偶割数，也不是累计提交数。** 候选不是实际新加列。短测甲第 702 次中断未纳入。转弧后的 13 次中，短测甲有 **94.4%** 时间在前后向标号，约 **3.5%** 在拼接。不能把 117.905 / 11.858 当作同输入内核倍率；两边割数、LP、分界、图都不同。短测甲和乙 588–606 的前后标签计数相同，耗时仍不同，单次测速有波动。

三个时间点说明先查哪里：

1. **加割前已分叉。** O 起步 203 次 LIGHT、46 次 HEAVY，第 250 次首次 EXACT，LP 736.159；短测甲为 293、44，第 338 次 LP 737.054。这是当轮 LP 值，不是认证下界。两边都不是最初 C203 那种各 32 次就升级。
2. **图先变，割后变。** O 第 266 次后，UB 仍 4980、无割，已运行 last-half，前/后向普通桶弧仅余 44.79% / 45.10%（stdout.log:31829、32067）。这是原图内的比例，不含 jump arcs；不等于工作量减半，更不是 DVRP 多出 55% 的边。DVRP 的图本来就有资源筛选，但本配置未做这一轮再筛。O 第 524 次转弧后仍使用之前的图，下一次 last-half 在子节点第 1084 次。
3. **第一次转弧不因拼接超时。** O 第 524 次前向约 7.52 s 后停，短测甲第 648 次后向 5.999 s、前向与拼接为零。两边都未走到第二个方向。软时限规则确实不同，但仅把一次 6 s 换成每向 6 s，解释不了为什么一个方向就这么重。O 约 731 s 才离开根，约 1032 s 在子节点看到 746.7。早期 UB 同为 4980，不能用 L2B、最终 MIP 或早得好解解释这两个窗口。

## 2. 最值得追的链：分离 → 删行 → 转弧 → 重新定价

**“能找出相同的割”与“下轮定价是同一道题”之间，至少隔了四步。**

**① 选割与顺序。** [三份快照](R211与RouteOpt半小时隔离对比结果.md#10-rank-1-同输入复核)按分母、带权基集及已有列系数匹配，235、212、348 条全部匹配。重新按输出顺序逐位置比较，分别有 59、48、84 个位置不同。[原验收按键比较](../../../packages_dvrp/application/dvrp/test/cuts/rank1_replay/compare.py#L89)，没有验顺序。[原版](../../../packages/rank1_cuts/separation/src/rank1_cuts_selector.cpp#L49)按过滤支持上的完整违反量排序；[当前](../../../packages_dvrp/rank1_cuts/src/lm_src_controller.cpp#L342)还按记忆大小、客户等打破平局，并用原始带符号权重复核有限记忆违反量。顺序可能改变退化 LP 的基或对偶，未证实是计时主因。原版这里的最大基集大小也是 5，不能再按早期“当前仅 1/3 客户割”诊断。

**② 同一割轮的账断了。** 短测乙 stdout.log:5616–5618：新增 235 条后记为版本 1；清松弛新行后留 118 条，下一轮用版本 2，LB 从 733.87615 到 740.95849，上一轮却显示 `bound_after=NA`。[删行升版本](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp#L735)，而 [回填要求版本相等](../../../packages_dvrp/application/dvrp/src/column_generation/src/node_refinement.cpp#L63)，后续收益衰减判断收不到本轮数据。原版 [按轮观察且转弧重置基线](../../../packages/application/cvrp/src/main/src/call_cutting.cpp#L523)。这是实际观测缺口；不等于本轮应该停，也不是错误下界的证据。保留证明版本校验，另记逻辑割轮。

**③ 新割验收不等于旧割淘汰。** 原版 [完整定价后](../../../packages/application/cvrp/src/main/src/call_pricing.cpp#L177)对 [非保护行按近零对偶清理](../../../packages/application/cvrp/src/node/src/rm_cstr.cpp#L100)并重优化。当前 [旧割管理](../../../packages_dvrp/application/dvrp/src/column_generation/src/node_refinement.cpp#L236)须达配额、连续不活跃且有松弛，每节点至多一批四条；[aligned 实际 LM 配额 1998](../../../packages_dvrp/application/dvrp/src/column_generation/src/node_refinement.cpp#L20)，不是入口基础值 16。复算短测乙 `rank1-node-next.txt`：7335 列、127 非零权重，118 条旧行中 16 条松弛超过 1e−6，ID 8 左端 0.960187、右端 1。文件无 dual，不能说原版一定会删除 16 条，更不等于 16 条都增加了标签成本。日志 `cut_lm=405` 是累计新增。

**④ 转弧是另一条代码路径。** 同输入 probe 是**从零条旧割开始做弧分离**，没有覆盖已经带着 198 条割的求解器如何转换。

| 问题 | RouteOpt | DVRP |
| --- | --- | --- |
| 用哪些路线构造弧记忆？ | [保存根分离支持解](../../../packages/rank1_cuts/separation/src/rank1_separation_controller.cpp#L83)，清旧记忆后按历史逐轮求小记忆并累积 | [合并闭合历史和当前正权路线](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp#L619)，[权重统一为 1](../../../packages_dvrp/application/dvrp/src/cuts/src/cut_controller.cpp#L104)，走 [按首次进位保留中间边](../../../packages_dvrp/rank1_cuts/src/lm_src_controller.cpp#L204)，不是 [新弧分离的记忆搜索](../../../packages_dvrp/rank1_cuts/src/rank1_arc_memory.hpp#L173) |
| 旧列怎么处理？ | [转换后回跳](../../../packages/application/cvrp/src/main/src/call_cutting.cpp#L529)，[改割记忆](../../../packages/rank1_cuts/separation/src/rank1_separation_controller.cpp#L100)，[新列用新规则](../../../packages/application/cvrp/src/add_column/src/add_column.cpp#L128)；未发现这一入口批量改已有 LP 行。[枚举阶段恢复全系数](../../../packages/rank1_cuts/coefficient_getter/src/recover_r1c_in_enum.cpp#L18)是另一条路径 | [切换并更新模型](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp#L625)，[变化行覆盖存量列](../../../packages_dvrp/application/dvrp/src/node/src/rmp_controller.cpp#L648)，失效时冷建。保持新旧列一致的安全检查不应移除 |
| 同一条旧弧割被加强？ | [全列另加新行](../../../packages/application/cvrp/src/main/src/call_cutting.cpp#L369)，先验松弛再合并，占用顶点预算的规则也不同 | [验证旧记忆子集](../../../packages_dvrp/application/dvrp/src/cuts/src/cut_controller.cpp#L397)，同 ID 替换，不走新 ID 松弛筛选。[总名额只计新行](../../../packages_dvrp/rank1_cuts/src/lm_src_controller.cpp#L362)。两边都保留旧记忆，三组快照未验证旧 Arc 加强 |

**例子。** 割基集 {1,2,3}、乘子 1/2，支持路线 1→4→5→2→3。只记 {2,3} 可以配成一对；当前转换按第一次进位记 {1,4}、{4,5}、{5,2}，也配成一对。但对尚未入池的 2→3，两种记忆给出 1 和 0。说明旧路线系数相同不推出未来列相同，不代表其中一种割无效。

两份短测中，第 648 次定价中断、转弧并重解 LP 的前后，7872 列、软盒关，RMP 目标均从 747.293714 变成 748.604709（短测乙 stdout.log:5271–5277）。这是**重新求 LP 的值，不是节点下界上升的证明**。应导出转换前后相同列键的系数、记忆边集、dual；未做这一步不能判定原版有错或当前重写是减速主因。

## 3. 即使固定同一 LP，标签算法也有差异

| 关节 | 原版 → 当前 | 后果与核对方式 |
| --- | --- | --- |
| 割余数 | [预编译边和位集](../../../packages/rank1_cuts/chg_rc_getter/src/fill_data.cpp#L24)、[维护非零余数下标](../../../packages/rank1_cuts/chg_rc_getter/src/update_rc.cpp#L27)，按对偶大小排，拼接扫较短一侧并可提前停 → [对非零对偶建槽](../../../packages_dvrp/application/dvrp/src/pricing/src/labeling_common.cpp#L125)，按点列出相关割，但 [扩展](../../../packages_dvrp/application/dvrp/src/pricing/src/labeling_common.cpp#L291)、[后向](../../../packages_dvrp/application/dvrp/src/pricing/src/labeling_backward.cpp#L56)用全宽余数，弧保留用二分查找，[拼接](../../../packages_dvrp/application/dvrp/src/pricing/src/labeling_bidirectional.cpp#L151)扫余数 | 非零对偶数 ≠ 每个标签的非零余数数。记录真正访问槽数、早停次数、内存。先只改存取方式，不顺带放宽容差、丢小对偶 |
| 支配 | [按检验数决定比较方向，命中前移](../../../packages/application/cvrp/src/pricing/include/dominance.hpp#L65) → [正向](../../../packages_dvrp/application/dvrp/src/pricing/src/labeling_common.cpp#L319)、[反向](../../../packages_dvrp/application/dvrp/src/pricing/src/labeling_backward.cpp#L79)先判能否拒绝，再扫被支配项并删除 | 同桶顺序、访问次数和失活时点不同。原版同桶第二段删除不全计、跨桶有按桶计数；当前按判定调用计，含廉价失败。**不能直接比 dominance 计数倍数** |
| 相遇点 | [根 EXACT 看仍存活标签](../../../packages/application/cvrp/src/pricing/include/exact.hpp#L57)，失衡超 20% 乘调，反向后缩步，启发式沿用 → [按产生并保留的记录数含失活量](../../../packages_dvrp/application/dvrp/src/pricing/src/pricing_controller.cpp#L206)，超过 2 倍才 ±0.05，非根也调，启发式用设定值 | 一个方向慢时，两个反馈器反应不同。固定相遇点再分别启用反馈，记存活量及分向秒数 |
| 时间与桶 | [整数化资源、服务开始时刻](../../../packages/application/cvrp/src/pricing/include/set_resource_in_bucket_graph.hpp#L18)与可重分桶 → [浮点、服务完成及配置桶数](../../../packages_dvrp/application/dvrp/src/pricing/src/bucket_graph.cpp#L1) | R211 原 26 含端点桶，当前 25。检查相同物理时刻的桶、等待与跨界连接。不能把多一个桶解释成数量级差距 |
| 供列 | [双向种子、插入成功即有供列机会](../../../packages/application/cvrp/src/pricing/include/pricing_functors.hpp#L124) → [前向活标签扩展时尝试完成](../../../packages_dvrp/application/dvrp/src/pricing/src/labeling_bucket.cpp#L65)，后向主要供拼接，[最小值见证单独送入](../../../packages_dvrp/application/dvrp/src/pricing/src/labeling_bidirectional.cpp#L317) | 即使最小检验数相同也可能给出不同批次。比较第一个不同的有序路线、去重键、入 LP 后的 dual |
| 拼接 | [各层共享累计桶界、单桶界和逐标签截断](../../../packages/application/cvrp/src/pricing/include/pricing_functors.hpp#L176) → [累计与单桶界集中在 EXACT](../../../packages_dvrp/application/dvrp/src/pricing/src/labeling_bidirectional.cpp#L109)，启发式有重排和逐标签截断 | 短测乙 LIGHT/HEAVY 占拼接检查约 95%，只耗 3.45 s；EXACT 拼接约 6.75 s。按秒数排序，不能按次数排序 |
| 割后软停 | [先正后反](../../../packages/application/cvrp/src/pricing/include/exact.hpp#L18)、[每向桶循环查软限](../../../packages/application/cvrp/src/pricing/include/run_labeling.hpp#L107) → [先反后正，整次定价统一收紧](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp#L852)，含准备和拼接 | 5+5 秒与单向 7 秒应分别核对；另保留整阶段硬截止。不能为每个起点各放大一倍预算 |

**图和完成界要拆开。** [原版扩展中的 gap 完成界](../../../packages/application/cvrp/src/pricing/include/pricing_functors.hpp#L242)主要在 last-half 专项使用，不是普通 EXACT 每个标签都做。[定价闭合后尝试消弧](../../../packages/application/cvrp/src/main/src/call_pricing.cpp#L266)，得到的图和跳弧留给以后用。[当前 single 资源明确不兼容 safeArcs](../../../packages_dvrp/application/dvrp/src/pricing/src/pricing_controller.cpp#L109)，[另一套过滤器](../../../packages_dvrp/application/dvrp/src/pricing/src/safe_arc_filter.cpp#L57)也不等于原版 last-half。即使改 full 并打开，按当前 100 客户与 25 桶估算，工作量约 2500 万，默认 1000 万上限仍需核对。实验要分清“进入过滤”“成功生成”“后续确实使用”，不能只看布尔开关。

**排除项。** 核对短测乙 `pricing-replay-1.txt`，R211 每个客户的最晚服务开始 + 服务 + 直接返场均不超 H=1000，故原版额外正向直接返场检查在此例没有额外作用。其他输入也不能无条件迁移该剪枝：逐弧截断后 d(7,0)=21.2，而 d(7,52)+d(52,0)=9.8+11.3=21.1；要连同中间服务时间证明下界。

## 4. 更早的分叉：LP、启发式、ng、RCC

| 模块 | 源码差异 | 本轮如何判读 |
| --- | --- | --- |
| RMP / A10 | [高成本人工列、单客户列](../../../packages/application/cvrp/src/node/src/node.cpp#L18)和原模型延续 → [两阶段人工变量、阶段独立模型](../../../packages_dvrp/application/dvrp/src/node/src/rmp_controller.cpp#L1) | 静态根初始真实列已可行，短测乙首轮 Phase-I 人工量 0。不是当前热点；保留可行性和数值复核，不把更换人工列作为性能修复 |
| LP 方法 | [分级指定方法](../../../packages/application/cvrp/src/main/src/cg.cpp#L321)，首轮 barrier、随后 primal、改行后可转 dual → [由外层复用开关和 RMP 共同决定](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp#L476)，[AUTO 或 dual](../../../packages_dvrp/application/dvrp/src/node/src/rmp_controller.cpp#L826) | 两边同为 CPLEX 不等于求解路径相同。日志 `lp_reuse=0` 时不能从子选项 `lp_dual_simplex=1` 推出强制 dual |
| 软盒稳定化 / A04 | [原版增列时正负扰动列均用 UB](../../../packages/application/cvrp/src/main/src/cg.cpp#L204)，中心、宽度随节点值和估计改善更新 → [当前 LP 对偶作中心](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp#L753)、[±对偶 + 宽度](../../../packages_dvrp/application/dvrp/src/node/src/rmp_controller.cpp#L986)，[按本批与平均路线长更新](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp#L923) | 对偶轨迹可在首次 EXACT 前就分开。即使两边都开稳定化，也应先固定 LP 列序、求解方法，逐轮比较中心、宽度、扰动量、最小检验数 |
| 启发式升级 / A03 | 原版 [正式定价关早退](../../../packages/application/cvrp/src/main/src/call_pricing.cpp#L250)，[试探开](../../../packages/application/cvrp/src/main/include/call_branching.hpp#L60)，[1.5 万 / 2 万门槛](../../../packages/application/cvrp/src/main/src/cg.cpp#L352)受此开关控制 → [aligned 正式轮也检查](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp#L900) | 当前走 routeoptSchedule，不走旧 32 轮逻辑。短测甲乙记录的最大 columns_after 都是 10900，未见门槛触发，不用于解释本例 |
| 旧列清理 / A10 | [原版分位数可含软盒列，保护这些列不删](../../../packages/application/cvrp/src/node/src/rm_cols.cpp#L37)与 [当前只用真实列算分位数](../../../packages_dvrp/application/dvrp/src/node/src/rmp_controller.cpp#L714)的统计和保留对象不同 | 名义触发规模相近也会留下不同列；对比删除前后同一批路线键、基状态与重进列次数，不能只比总数 |
| ng / A11 | [原版支持阈值、逐点增广，以 DSSR 恢复耗时为基准](../../../packages/application/cvrp/src/main/src/call_dynamic_ng.cpp#L111) → [当前按正支持和整环更新](../../../packages_dvrp/application/dvrp/src/ng/src/ng_route.cpp#L94)，[含初次 CG 参考、恢复轮次与最小改善限制](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp#L980) | 允许的重复路径及后续标签数会变。要比每个客户的实际记忆和轮次，不只比较初始 ng8；分支强制消环不能拿掉 |
| RCC | [投影筛选、边序、大集合补集式、枚举强化](../../../packages/rounded_cap_cuts/separation/src/generate_rcc.cpp#L56) → [正权有序投影、内部边式、度数检查与复核](../../../packages_dvrp/rounded_cap_cuts/src/rcc_controller.cpp#L53)。[整数超载时按超载路线客户集处理](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp#L763)也不同 | 核查 CVRPSEP 的 27 对共有文件：未见正常完成的 CAPSEP 核心搜索改写，另有轮询、内存保护和中断清批。补集表达不同不等于割更弱。R211 上述窗口没有 RCC |

**软盒还挡住了一个入口。** 原版 [扰动列无正权时](../../../packages/application/cvrp/src/main/src/cg.cpp#L55)可以检查真实列的整数性。DVRP [只要盒开启](../../../packages_dvrp/application/dvrp/src/node/src/rmp_controller.cpp#L998)，[就跳过中途 LP 整数见证](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp#L677)及对应超载修割入口。短测乙 14 条 cg_end 记录软盒开且报告质量为 0。**不表示漏了 14 个整数解**；只说明值得对这些真实列独立复核，不能拿带盒 LP 当下界证明。

## 5. 后半程的差距，不要提前归因

- **有效下界与固定。** [原版利用 0.1 距离网格提早判停](../../../packages/application/cvrp/src/pricing/include/write_columns_from_pricing.hpp#L145)，[改善域扣一个网格步长](../../../packages/application/cvrp/src/node/include/node.hpp#L280)，枚举池中另有检验数固定。[当前使用有误差保护的对偶和与最小检验数](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp#L280)，[按连续界比较](../../../packages_dvrp/application/dvrp/src/branch_and_price/src/bp_controller.cpp#L156)。例：可靠路线 LB=746.65、已验证 UB=746.7，网格可排除更好整数距离，连续比较未必停。仅在证明了路线目标离散性和误差余量时可用，不给固定成本、Phase-I 或数值 cutoff 强套网格。清零权列不是变量固定。
- **上界。** [search-cutoff](../../../packages_dvrp/application/dvrp/src/branch_and_price/src/bp_controller.cpp#L185)是外部搜索门槛，不是已验证方案，也不与原版 `-u` 贯穿相同位置。[列池限时 MIP](../../../packages_dvrp/application/dvrp/src/heuristics/src/pool_mip.cpp#L1)可供见证，本配置关；原版 [HGS 也关](../../../packages/application/cvrp/src/main/include/cvrp_macro.hpp#L109)。不能把这轮的优劣归给 HGS。

- **枚举 / A07。** 原版 [结合消弧、已有割与动态 gap 决定枚举](../../../packages/application/cvrp/src/pricing/include/enumeration.hpp#L186)，复用标签与筛后图，进入 [持久路线池与检视矩阵](../../../packages/application/cvrp/src/node/src/manage_enumeration_matrix.cpp#L1)，恢复割系数、按检验数筛列并 [转最终 MIP](../../../packages/application/cvrp/src/main/src/solve_mip.cpp#L1)。第 1084 次附近再次消弧、枚出 5058 条（O stdout.log:130563–130578）。DVRP [整节点 CG 返回后](../../../packages_dvrp/application/dvrp/src/branch_and_price/src/bp_controller.cpp#L372)，有见证且差距不超过设定比例才 [另建改善域枚举](../../../packages_dvrp/application/dvrp/src/enumeration/src/node_enumeration.cpp#L47)，完整后尝试 MIP，未完成回 BP。本轮开关开、相对差 5%、2 s、100 万标签、10 万路线，实际调用 0。并非只差一个开关。
- **分支对象及整数恢复。** [原版聚合无向相邻边](../../../packages/application/cvrp/src/main/include/call_branching.hpp#L331)，单客户车场边只计一次；[当前本配置是按起点有向弧](../../../packages_dvrp/application/dvrp/src/branching/src/branching.cpp#L145)，[恢复规则](../../../packages_dvrp/application/dvrp/src/branch_and_price/src/integer_recovery.cpp#L54)也不同。即使选无向聚合，出发和返回仍是不同角色。把权重各 0.5 的 a→b、b→a 两条车场路线投影，原版三条无向边都是 1，分开出返后四条边界连接各为 0.5。仅说明候选集合不同，不表示原版必能恢复整数解，更不是 RF 同路分支。
- **选谁分支 / A09、A12。** [原版启用模型与 BKF](../../../packages/application/cvrp/src/main/include/cvrp_macro.hpp#L35)，[学习筛选、左右试探和选择性加深](../../../packages/application/cvrp/src/l2b/include/t_l2b_predict.hpp#L298)；DVRP [分支试探总开关关闭](../../../packages_dvrp/application/dvrp/src/configuration/src/solver_profile.cpp#L136)，默认按接近 0.5 选。即使 [另开私有试探](../../../packages_dvrp/application/dvrp/src/branching/src/branch_testing.cpp#L159)，评分、截断和历史更新也非原版。子选项 `branch_bkf=true` 不证明有调用。
- **子节点及调度。** 原版 [复制/修改节点模型和图](../../../packages/application/cvrp/src/main/src/add_brc.cpp#L145)，[按树流程调度](../../../packages/branching/bbt/include/workflow.hpp#L1)；DVRP [下界、编号顺序](../../../packages_dvrp/branching/bbt/include/bbt_controller.hpp#L51)，排队只存轻状态。当前继承可行父路线，不继承整套 LP；可选 [单父模型或基恢复](../../../packages_dvrp/application/dvrp/src/node/src/rmp_controller.cpp#L529)有兼容条件且重走可行性检查。原版 two-stage 恢复、独立 DeLuxing 非本次运行证据，不列为既得加速。

## 6. 下一步如何区分实现慢和搜索量大

**只建议首先做 D2 的观测与同输入回放。** 现有 [捕获入口](../../../packages_dvrp/application/dvrp/test/benchmark/c203_trace_patch.py#L77)只保留最早两次无割无分支 EXACT，[重放器](../../../packages_dvrp/application/dvrp/test/pricing/pricing_replay.cpp#L34)不读割。Rank-1 的 LP 快照也不是带割定价快照。当前无法用这些文件直接重跑第 648 次。下面是待确认的诊断，不是已执行的实验。

| 要排除什么 | 固定什么，只改变什么 | 首要判据 |
| --- | --- | --- |
| 价格或记忆不同 | 从首轮带割、软停前、转弧后各取一次；保存列键与顺序、真实 LP 系数、dual、割 ID/记忆、ng、分界、桶弧、阈值、调用原因。先回放原状态 | 完整定价最低检验数、合法见证、系数与有序批次；中断样本只比停点与工作量，不能当无负列证明 |
| 每次检查更贵 | 同一输入同一图，分别替换余数筛选、支配遍历，先不改支配数学条件 | 存活标签、到达余数比较的次数、实际扫描槽数、分向秒数。标签数接近但变快才支持内核解释 |
| 搜索空间更大 | 内核保持不动，分别锁定分界、比较经安全证明的桶弧与跳弧；另在同一支持历史比较两种转弧 | 可达扩展、留存标签、旧列及未见列系数和最低检验数。若输入一固定差距即消失，先查上游图、割、LP 轨迹 |

没有同输入证据前，不放宽容量或数值保护，不通过调高标签/路线额度、关闭旧列复核或改写最优判据追求表面提速。

## 7. 审计范围与复核边界

按两棵代码树的文件清单读取全文，逐模块交叉核对调用方、有效配置与日志；没有把“文件存在”算作功能迁移。统计路径，不按相同行去重。

| 目录 | 非 test 文件 | test 文件 | 计入总行数 |
| --- | ---: | ---: | ---: |
| packages | 186 | 10 | 29555 |
| packages_dvrp | 71 | 115 | 42166 |

统计用 `rg --files packages packages_dvrp -g '!**/external/**' -g '*.{cpp,cc,cxx,h,hpp,ipp,inl,c,cmake,py,ps1,sh}' -g CMakeLists.txt`，含顶层 external/CMakeLists.txt。分目录对相对路径（正斜杠、升序）与 UTF-8 正文（去 CR）依次追加零字节后做 SHA-256：原版 `7faf0e565f014bf0a8d1de73b8117ed7243979b2fc54101e3c8ee0f1aeb700d7`，DVRP `5b950871c82d8e2d55009d473a4f2bfd671580b7c2c8ea0e1dbefbe913a13168`。这是源码清单指纹，不是可执行文件哈希。

重点逐方法对照入口、列生成、定价、割、图、分支、上下界及枚举；测试、诊断脚本与非主链按配置及覆盖范围审查。额外核对 CVRPSEP 共用子集、构建查找、诊断补丁。未逐行审计 Eigen、Boost、商用求解器、模型二进制、实例和未使用的第三方组件；未重新编译、求解或修改生产代码。代码差异不等于错误，也不构成全输入等价证明。
