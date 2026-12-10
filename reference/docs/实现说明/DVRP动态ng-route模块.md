# DVRP 动态 ng-route 模块

> 状态：已完成（DVRP功能及对照验证通过；原版回归状态单列于报告）
>
> 最后更新：2026-11-27；无ng冻结对照：`93f0c08`

## 1. 能力与启用方式

四种弧策略、普通标签和桶图共用一套可选ng定价。默认仍为原来的elementary；RF不支持ng，误配返回Error。不改变reader、CLI、v4阶段接口或动态执行规则。

[C3割调度](DVRP生产割调度模块.md)已可与ng共用：ng记忆控制路线域，lm记忆控制割系数，二者不是同一对象。节点先处理已有ng加强，再尝试割分离；任一变化都重建模型并作废旧闭合证明，不重新授予节点时限或分离额度。继承与动态闭环实测见[C3报告](../结果/DVRP生产割调度验证与速度结果.md)，默认ng/cuts仍各自关闭。

```cpp
BpOptions options(BranchStrategy::StartDirectedArc, PricingBackend::BucketGraph);
options.nodeCg.ng.enabled = true;
auto result = DVRP_BpController{}.solve(stage, options);
```

独立根CG通过`RootCgOptions.ng`开启；独立RMP/pricing使用同一个`shared_ptr<const StageData>`和`NgState`，分别传入`RmpOptions.ng`和`bindNg`。不能把另一阶段生成的邻域直接传给新阶段，即使stageId相同。

| 选项 | 默认 | 含义 |
| --- | --- | --- |
| enabled | false | 显式开启ng；不新增CLI参数 |
| initialSize | 8 | 含自身的近邻规模，实际不超过n |
| softMaxSize | 16 | 普通消环的邻域软上限 |
| maxAugmentationRounds | 3 | 单节点普通加强次数上限 |
| augmentationTimeFraction | 0.2 | 只在节点总预算前20%启动普通加强 |
| minimumRelativeImprovement | 1e-4 | 上轮普通加强收益不足时不再普通加强 |
| mandatoryRoundsBeforeFull | 8 | 必要加强达到阈值后改用满记忆；可设0专测退路 |

必要消环可以超过软上限，但不能重新计时或绕过标签、图、列库、节点及CG预算。当前实现只单调增加记忆，不缩减或回滚。

## 2. 与原模式的差别

记忆与消环依据[Roberti–Mingozzi原文](../../paper/Roberti和Mingozzi%20-%202014%20-%20Dynamic%20ng-Path%20Relaxation%20for%20the%20Delivery%20Man%20Problem.md)第2—4节；沿用RouteOpt的客户邻域、LP正支撑找环和旧列回放思路。论文的DMP单巡回、位置加权目标、恰好n次访问及对偶上升不搬入DVRP；这里是最多n次访问。RouteOpt的邻域缩减/回滚也未搬入。

内部NG路线最多访问n次客户，允许遗忘后重复；每次都消耗真实需求/时间，并贡献一次客户覆盖和客户对偶。外部起点对偶只扣一次。最终整数路线和派车仍不允许重复。

ng下0侧禁连接，1侧新增显式等式和对偶；不再执行旧1侧强制前驱/后继、端点禁用或pendingNext。行系数是经过次数。未开启ng时保持原过滤方式。

Phase-I所有等式各有一个人工变量，包括新增分支行。下界使用全部行数、全部对偶和逐起点精确定价结果，不能套旧n+外部起点行数。数学证明见[设计10](../设计/M1-标准BP-DVRP/10-动态ng-route文件接口与正确性.md)。

LIGHT/HEAVY按相同ng域供给合法负列，仍不发布最小rc或下界。EXACT的支配额外比较访问次数及ng记忆包含关系，两个标签后端完全共用此规则。

## 3. 动态加强及所有权

根节点建立近邻；子节点继承父节点只读快照。一次加强产生新快照，不修改兄弟。CG闭合后按LP权重降序检查重复路线，选择可完整消除的短环；普通加强受软限额控制。

满足以下情形才必要加强：无向流量超过1；或没有分数候选但正支撑含重复路线。否则可以在ng LP上直接分支，不要求先得到elementary LP。没有分数候选但没有重复、整数恢复仍失败时，报告数值/一致性问题。

加强后回放全部旧列，过滤不合法列，释放旧模型，重新Phase-I/II。旧模型世代、dual、最小rc和闭合状态不能复用；已证有效的标量下界可保留。桶图拓扑继续共享，标签/队列/rc界每轮清空。新披露阶段创建新会话和邻域。

## 4. 代码与阅读入口

- 新增`src/ng/include/ng_route.hpp`和`src/ng/src/ng_route.cpp`，其余均为原DVRP模块扩展；原`packages/`不改。
- `node/rmp_controller`处理计次、分支行、人工量和dual。
- `pricing_controller`处理扩展、支配、分支rc及回溯。
- `root_cg_controller`负责固定域CG、加强及重建；`bp_controller`负责继承与有效界。
- [详细流程与方法导读](DVRP动态ng-route流程与方法导读.md)从一次调用解释这些方法，不要求逐行理解C++。

## 5. 验证与限制

独立测试位于`test/ng/`：有限游走oracle、定价/支配测试、CPLEX全集ng LP与elementary MIP对照。默认小实例要显式设邻域1或2，否则8邻域退化为完整记忆。

```powershell
cmake --build build/dvrp-refactor --config Release
ctest --test-dir build/dvrp-refactor -C Release -R '^dvrp_ng_' --output-on-failure
python packages_dvrp/application/dvrp/test/ng/run_ng_performance.py --output build/ng-rerun --seconds 10 --repeats 3
```

上述性能脚本要求先按验证报告构建冻结`93f0c08`；三组均不用已知上界。完整构建、随机计数、速度、原版回归及限制汇总于[验证与速度结果](../结果/DVRP动态ng-route验证与速度结果.md)。专项通过不等于全部输入的数学证明；CPLEX及浮点下界不是精确有理数证书。

2026-11-15仅扩展测试harness：增加邻域/普通加强/启发式消融、原版隔离副本及RMP分段计时，生产行为未改。扩大实验发现真实ng收益及LP数据处理开销；原版RC201/100最优性矛盾已单列并停止扩表，见报告第6节，不把原版当成无条件正确oracle。

随后完成[五分钟静态规模实验第0节](../结果/DVRP五分钟规模与RouteOpt对标结果.md)：26次运行、18份整数方案核查，四个代表文件完成100客户、R20195、RC10140。实验显式开启ng8，生产默认仍关闭；失败、满记忆退路及标签限制完整保留，不代表动态多起点通用上限。

后续已接入C3 cuts，并新增可选[双向EXACT](DVRP双向精确定价模块.md)；双向的跨段ng兼容及最终验证见对应说明，不改变本页的动态加强规则。仍未实现：邻域缩减/回滚、消弧、车辆数分支、整数解启发式、L2B、RF+ng、跨动态阶段热启动。不能把动态ng“动态”理解为改变客户披露或允许车辆弧中改道。
