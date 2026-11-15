# DVRP 分层启发式定价流程与方法导读

> 状态：已完成
>
> 最后更新：2026-11-14

> 本文主要解释默认无ng模式。可选动态ng的计次列、显式1侧分支行、标签记忆和必要消环见[ng模块](DVRP动态ng-route模块.md)及[方法导读](DVRP动态ng-route流程与方法导读.md)；RF仍只用elementary，CLI默认未开启ng。

本篇解释当前代码如何运行，不要求先学C++。参数及能力边界见[模块说明](DVRP分层启发式定价模块.md)。

对应源码：[节点列生成](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp)、[定价内核](../../../packages_dvrp/application/dvrp/src/pricing/src/pricing_controller.cpp)、[普通调度](../../../packages_dvrp/application/dvrp/src/pricing/src/labeling_plain.cpp)、[桶图调度](../../../packages_dvrp/application/dvrp/src/pricing/src/labeling_bucket.cpp)。

## 1. 总流程：在原精确循环前加两层快速搜索

```text
BP取出节点 → NodeSolver建立本节点RMP
  → 求LP，获得本轮dual
  → LIGHT：便宜地找负列，有新列则加列、重求LP
  → HEAVY：更谨慎地找负列，有新列则加列、重求LP
  → EXACT：原精确定价，负列继续加，完整证明后才结束本节点
  → 原整数复核／分支／剪枝 → StageSolution → 动态执行
```

启发式不生成整套车辆方案，只生成“一条条可加入主问题的路线”。BP整数解和动态执行仍由原模块负责。

## 2. 谁决定当前用哪一层

`DVRP_BpController::solve`把选项传给`DVRP_NodeSolver::solve`，后者委托`root_cg_controller.cpp`里的共用`solveNode`。

`solveNode`拥有当前层级变量。开启分层时从LIGHT开始，每轮先执行`rmp.solveLp`，再用该LP的dual调用`pricing.price`。不是三种算法各自独立解完整问题，也不是三个线程并行。

例如LIGHT找到rc=-3的路线：先验证，再`rmp.addRoutes`，重新求LP得到新dual，然后继续LIGHT。找不到新列、只返回已有列，或本层软额度用完，就升级到HEAVY。HEAVY同样升级到EXACT。

当前实现为保持原迭代／日志结构，升层时可以再求一次未改变的RMP；这项开销计入LP耗时。只要加了列，就必须重新求LP，不能拿旧dual一直搜索。

Phase-I人工量为零时，`enterCostPhase`恢复距离目标并从LIGHT重新开始；进入EXACT后直到该Phase结束都维持EXACT，不在每轮反复支付两层启发式开销。

## 3. `price`：分起点搜索，不能混用车辆资源

`DVRP_PricingController::price`先检查阶段、节点、模型版本、Phase及dual键集合。它依次为原始起点和各外部起点建立`Work`。

每个`Work`使用自己的位置、出发时间、剩余容量和外部起点dual。普通标签调用`runPlain`；桶图调用`runBucket`。基础图可以缓存，标签、队列、游标、成本界和当前最优路线必须重新清空。

因此，同位置但时间或容量不同的外部车辆，不会互相支配标签；新dual也不会沿用旧搜索结论。

## 4. `dominates`：只放宽筛选，不放宽路线约束

标签可理解为“一条尚未走完的路线”：当前客户、时间、累计装载、rc、访问集合、前驱索引。

原EXACT只有在A成本／时间／装载不劣，且访问集合等条件保证A能替代B时，才删B。LIGHT只保留成本及必要RF状态比较；HEAVY额外保留资源比较，但省略完整访问集合包含关系。因此前两层删除更激进，可能遗漏好路线。

默认无ng时，`Work::extend`仍检查完整visited、时间窗、容量及禁用／强制弧；ng模式改查ng记忆、访问次数和0侧禁连接，1侧通过RMP行及对偶落实。`rfAllowed(..., true)`在路线完成时检查“必须同路”的义务；支配还比较RF涉及客户的访问状态，不能把“已履行”和“尚未履行”的配对义务混在一起。

### 一个实际测试反例

车场在0，三个客户A/B/C都位于10，需求均为1，车辆容量2；忽略等待，往返成本均为20。本轮客户dual分别为5、12、13。

| 路线 | rc |
| --- | ---: |
| A→B | 20−5−12=3 |
| A→C | 20−5−13=2 |
| B→C | 20−12−13=−5 |

普通队列先扩展A。LIGHT认为“经A到B”的前缀成本更好，丢掉“直接到B”的前缀，但前者容量已满，无法再去C；C也遇到同样情况。于是LIGHT完整搜索结束，仍可能没有负列。

这不是实例不可行，更不是列生成收敛。当前测试明确验证：LIGHT返回空候选、无证明；接着EXACT在同一控制器中得到最小rc=-5。它同时检查启发式删标签没有污染后续精确搜索。

## 5. `complete/recover`：完整路线才能进入主问题

`complete`检查返场期限及最终分支义务，记录已完成的负路线。标签被淘汰时只改活动标记，不销毁前驱记录，后续回溯不会悬空。

`recover`沿前驱索引恢复客户序列，再计算距离、装载、服务时间和rc，并检查分支。输出保留`startKey`；外部直接返场允许空序列，原始起点不允许空客户路线。

启发式供列批次仍受`maxNegativeRoutesPerStart`限制，不承诺是全路线域的全局前K条。

## 6. 预算为什么分两种

- **软额度**：只说明这一层不值得再花更多时间，返回`HeuristicLimit`，保留已经找到并通过复核的候选，随后升级。
- **硬预算／错误**：表示此次求解必须停止。返回TimeLimit／ResourceLimit／Error，清空本次pricing候选及精确证据。

软时间跨一轮全部起点累计，标签额度按每起点计。构图不会被启发式“找不到路线”解释为不可行；候选恢复仍受硬预算检查。

## 7. 何时才有下界与停止结论

CG中的`validateHeuristicResult`只接受当前快照的合法负列，禁止其携带`starts`最小rc结果。候选重复会被检查；所有候选都是已有列时，升层，不当作收敛。

`validatePricingResult/computeBound`要求`status=Complete`且`level=Exact`。只有全部起点完成精确定价，才使用原数值下界逻辑决定Phase-I不可行或Phase-II闭合。单独把启发式状态改成Complete也会被测试拒绝。

BP仍独立复核整数路线；仿真仍只提交Optimal阶段，超时即使有可行整数解也停止。这些没有因启发式改变。

## 8. 如何观察效果

BP和仿真日志增加`light_calls/heavy_calls/exact_calls`及对应耗时。比较应同时看总耗时、精确定价耗时、CG轮数、标签／支配次数和节点数，而不只看LIGHT本身多快。

若早期供列有效，后续dual更合适，EXACT可能轻很多；若难点在最后一次精确证明，启发式可能帮助有限，甚至增加开销。本轮已测得加速和退化两类情况，见[验证与速度结果](DVRP分层启发式定价验证与速度结果.md)。
