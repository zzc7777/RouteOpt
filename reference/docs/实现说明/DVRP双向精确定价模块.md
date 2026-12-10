# DVRP 双向精确定价模块

> 状态：已完成
>
> 最后更新：2026-11-27

## 1. 已接入什么

在原有单向定价旁增加可选的双向 EXACT：从各起点向前搜索，从共同返回车场向后搜索，再以桥弧连接。普通标签和桶图均可选择双向。阶段模型、RMP、动态调度和最终整数复核没有改变。

支持四种弧分支、elementary/ng 两种路线域、RCC及节点记忆加权Rank-1。RF仍为单向；LIGHT/HEAVY仍使用原来的前向启发式。双向不是另一种分支策略，也不自动打开 ng 或 cuts。

详解见[流程与方法导读](DVRP双向精确定价流程与方法导读.md)，接口及数学边界见[设计15](../设计/M1-标准BP-DVRP/15-双向精确定价文件与接口.md)和[正确性依据](../设计/M1-标准BP-DVRP/15a-双向精确定价正确性与验证.md)。

## 2. 调用方式

现有 `PricingOptions` 增加：

| 选项 | 默认 | 含义 |
| --- | --- | --- |
| `direction` | `Forward` | EXACT使用单向还是双向；不改变普通/桶图选择 |
| `shareBackwardLabels` | `true` | 同轮内按相同后半段规则分组，共享后向标签 |
| `meetingFraction` | `0.5` | 时间范围的初始划分位置，不是客户数的一半 |
| `balanceBidirectional` | `true` | 成功完成后，按两方向标签量调整下一轮划分；中断不更新 |

完整 BP 的 C++ 设置为 `options.nodeCg.pricing.direction = PricingDirection::Bidirectional`。共享、划分和平衡只作为 C++ 选项，不另增CLI参数。

生产求解入口可显式选择：

```powershell
.\build\bidirectional-20261127\production\Release\dvrp_solve.exe `
  .\packages_dvrp\application\dvrp\test\simulation\fixtures\three_events.txt `
  --branching arc --pricing bucket --pricing-direction bidirectional
```

省略方向参数仍为单向。RF＋双向、未知值、重复参数均报参数错误，不静默退回单向。原 reader `dvrp.exe` 不承担求解，也不接受这些求解选项。

## 3. 关键不变量

- 前向时间是最早服务完成时刻；后向时间是该后半段允许的最晚服务完成时刻。
- 后向构造次序相反，但费用、时间和分支都按车辆真实行驶方向计算。
- 起点时间、剩余容量和起点对偶在各自前向/拼接中处理；组内后向用最大容量保留可能供其他车辆使用的后半段。
- 不同起点具有不同后半段禁弧、邻接义务或弧对偶时分别建组。不是“一个终点所以永远只搜索一次”。
- ng拼接检查两段记忆的交集及总访问次数；lm拼接补上交界两块余数合并后的进位。
- EXACT仍返回逐起点最小检验数，包括非负最小值；不能找到一批负列就宣告完成。
- 返回候选前按完整序列重新检查资源、分支、ng、割系数和检验数。
- 两方向共同受原标签配额保护；后向与当前前向的保留记录数相加，不各领一份额度。
- 时间预算覆盖建图、两向扩展、配对、排序及恢复。中断清空候选与最小值，不能发布无负列证明。

图拓扑可缓存，标签、成本界、配对结果和最小值证明不跨轮复用；不跨动态阶段复用状态。

## 4. 文件与诊断

新增生产文件为1个头文件、2个实现文件，均位于 `src/pricing/`：

- `bidirectional_internal.hpp`：后向工作区及内部接口。
- `labeling_backward.cpp`：反向传播、支配、普通队列与桶/SCC调度。
- `labeling_bidirectional.cpp`：兼容分组、前向划分、桥弧配对及完整路线恢复。

原 `pricing_controller.cpp` 选择方向；`labeling_common.cpp` 复用完整序列复核；`bucket_graph.cpp` 增加反向拓扑。CG/BP和动态日志传递方向与统计，未重新搭建求解器。

诊断包括前/后向标签和耗时、后向组数、共享起点数、配对数及配对耗时。生产 `SOLVE` 日志的 `pricing_direction` 是文本；测试性能入口保留数值0/1以兼容已有统计脚本。`RUN` 行不代替实际定价方向统计。

## 5. 验证入口与范围

- `dvrp_bidirectional_test`：独立枚举/有界ng游走，最小rc、候选、分支、加权割、资源边界、共享和中断。
- `dvrp_bidirectional_solver_test`：全集LP/MIP对照、受限CG、BP、动态物理轨迹复核。
- `dvrp_refactor_test snapshot-bidirectional`：固定一次实际RMP的dual/ng/cut快照，对比两后端和两方向，独立检查完整路线。
- `test/pricing/run_bidirectional_experiment.py`：串行完整BP实验，保留未完成记录并独立核查整数方案；不传已知上界。

本轮Release/Debug各295项、默认26项、无solver及ASAN各124项通过；另有19200次独立定价、12800次BP全集对照、1920次受限CG，以及分配失败/重试和动态轨迹核查。ASAN大随机测试首轮超时后以相同样本分片完成；早期增量构建异常也保留日志。完整口径见[验证与速度结果](../结果/DVRP双向精确定价验证与速度结果.md)，不把覆盖范围内的测试当作所有输入的证明。

42次完整BP筛查为30最优/12超时，36份见证核查通过；固定快照可见标签减少，完整求解有改善也有退化，R201/100和RC101/45仍未在29秒内完成。6条真实动态子集轨迹共114阶段核查通过。原版C204通过，R204外部180秒未完成；原版源码和实例未改。默认仍为单向。

未包含：RF双向化、弧消除/jump arcs、完成界预跑、枚举、强分支、L2B、弧记忆、混合SRC或新整数启发式。不承诺所有实例提速，不自动改变单向、ng、cuts及预算默认值。

## 6. 参考与适配边界

主要对照原RouteOpt的`exact.hpp`、`run_labeling.hpp`和`pricing_functors.hpp`中的时间窗双向搜索、桶/SCC调度和拼接；保留当前DVRP服务完成时间、起点身份及独立返回节点，不复制唯一车场假设。Pecin 2017 §4.1.1—4.1.2提供ng与有限记忆割拼接依据；其中CVRP载重分层、载重相关弧成本和等载重支配不能直接替代我们的VRPTW资源规则。

与只找负列的实现不同，当前CG接口要求每个起点的完整最小rc（包括非负值）；因此双向过滤保留这一协议。具体资源、覆盖、支配及共享证明见设计15a，已完成需求的长期边界合并于本说明。
