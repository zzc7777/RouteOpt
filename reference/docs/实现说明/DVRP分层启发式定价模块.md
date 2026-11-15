# DVRP 分层启发式定价模块

> 状态：已完成（DVRP功能及开关对照通过；原版回归单独见验证报告）
>
> 最后更新：2026-11-14

> 本文主要解释默认无ng模式。可选动态ng的计次列、显式1侧分支行、标签记忆和必要消环见[ng模块](DVRP动态ng-route模块.md)及[方法导读](DVRP动态ng-route流程与方法导读.md)；RF仍只用elementary，CLI默认未开启ng。

## 1. 做了什么

在节点列生成中增加 `LIGHT → HEAVY → EXACT`。前两层尽快提供可行负列，最后一层保持原有完整访问记忆精确定价，负责最优性证据。普通标签／桶图、RF／起点专属有向弧和两阶段RMP都使用同一调度。

生产BP默认开启；独立pricing和独立根CG默认仍为EXACT。TXT、StageProblem、reader及求解CLI参数没有变化。原`packages/`没有修改。不包含双向、cuts、消弧、稳定化、L2B或整数MIP启发式；ng开启时三层均按同一ng域供列，仍只有EXACT提供证明。

## 2. 三层差别

所有层都检查相同终点、相同RF相关访问状态和rc不劣；下面是额外要求：

| 层 | 时间／装载不劣 | 完整visited包含关系 | 能否证明没有负列 |
| --- | --- | --- | --- |
| LIGHT | 不要求 | 不要求 | 不能 |
| HEAVY | 要求 | 不要求 | 不能 |
| EXACT | 要求 | 要求 | 完整完成后才可以 |

这改变的是“哪些标签值得保留”，不是路线合法性。三层仍维护完整visited，资源扩展仍拒绝重复客户、超容量、违反时间窗和分支的路线；输出也重新核对路线成本及rc。

启发式可能删掉唯一能产生负列的前缀，因此候选为空也必须继续升级。`PricingResult.starts`在启发式结果中始终为空；不能用其计算LP下界或判不可行。CG同时检查`Complete`状态与`Exact`层级，只有两者满足才接受精确证明。

正确性保持的逻辑是：启发式只向RMP加入原可行路线域中的列，没有删除该域中的路线；后续EXACT仍在原完整域和当前分支限制上搜索。故启发式只改变供列顺序，不改变最终要解的完整模型。数值闭合、容差和中断保证仍依赖原EXACT／CG实现及其验证，不将这一说明当作所有浮点输入的形式化证明。

## 3. 调用和参数

```cpp
BpOptions options(BranchStrategy::RyanFoster, PricingBackend::BucketGraph);
options.nodeCg.useHeuristicPricing = false; // 关闭，仅用原精确版本作对照
```

| 选项 | 默认值 | 含义 |
| --- | --- | --- |
| `BpOptions::nodeCg.useHeuristicPricing` | true | 生产BP分层开关 |
| 独立`RootCgOptions::useHeuristicPricing` | false | 独立根入口保留原默认 |
| `PricingOptions::level` | Exact | 单次pricing调用的层级 |
| LIGHT软时间／标签额度 | 0.25秒／5000 | 时间跨本次全部起点累计；标签按每起点计 |
| HEAVY软时间／标签额度 | 1秒／20000 | 同上 |

软时间从本次`price`进入时计时，在搜索检查点触发；不是独立于构图的纯CPU搜索计时。候选回溯使用硬总预算，不因为软额度耗尽就丢弃已完整找到的合法路线。构图仍受原硬图预算约束。

软额度耗尽返回`HeuristicLimit`，保留已复核候选并升级。正常搜索完返回`HeuristicFinished`；有新列就继续本层，否则升级。到EXACT后不退回启发式；切换Phase或新节点才重新从LIGHT开始。

硬时限、硬标签／图预算、分配失败或错误仍清空pricing候选及最小值，并按原规则停止。动态阶段超时即使已有整数解也不继续执行。

## 4. 文件和证据入口

- [pricing接口](../../../packages_dvrp/application/dvrp/src/pricing/include/pricing_controller.hpp)：层级、状态、额度、候选与精确证据。
- [pricing内核](../../../packages_dvrp/application/dvrp/src/pricing/src/pricing_controller.cpp)：筛选、资源检查、候选回溯、软硬预算。
- [节点CG](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp)：按Phase推进层级、加列及精确闭合。
- [BP](../../../packages_dvrp/application/dvrp/src/branch_and_price/src/bp_controller.cpp)：默认开关与各层调用／时间统计。
- [详细导读](DVRP分层启发式定价流程与方法导读.md)：按实际调用顺序解释，并给出LIGHT漏列反例。
- [设计08](../设计/M1-标准BP-DVRP/08-分层启发式定价文件与接口.md)：稳定接口和预算边界。
- [验证与速度结果](DVRP分层启发式定价验证与速度结果.md)：构建矩阵、独立对照、196次速度实验及未完成风险。

测试入口为`dvrp_layered_pricing_test`、`dvrp_layered_cg_test`及`dvrp_branching_cg_test layered`。本轮Release/Debug均191/191，默认26/26，无solver算法及ASAN均75/75；包括新增800次随机BP对照和既有3200次结构交叉。正式性能使用`test/refactor/run_layered_performance.ps1`，串行开／关对照，不使用已知上界；180份整数见证独立核查通过。详细命令、输入、日志及原版回归状态以验证报告为准，不把测试当作所有输入的数学证明。

明显收益来自减少早期精确定价；最终精确证明仍可能困难。简单多起点和三事件例开启后略慢；不承诺所有实例加速，也没有重测新的100客户规模边界。
