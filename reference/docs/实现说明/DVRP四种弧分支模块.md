# DVRP 四种弧分支模块

> 状态：已完成（四种策略与双后端接线、正确性验证及速度对照）
>
> 最后更新：2026-11-14

> 本文主要解释默认无ng模式。可选动态ng的计次列、显式1侧分支行、标签记忆和必要消环见[ng模块](DVRP动态ng-route模块.md)及[方法导读](DVRP动态ng-route流程与方法导读.md)；RF仍只用elementary，CLI默认未开启ng。
>
> 操作逻辑见[方法导读](DVRP四种弧分支流程与方法导读.md)，数学证明与接口见[设计09](../设计/M1-标准BP-DVRP/09-四种弧分支文件接口与正确性.md)。

实际证据见[验证与速度结果](../结果/DVRP四种弧分支验证与速度结果.md)：Release/Debug203/203、无solver/ASAN80/80、默认26/26；1600次随机BP及640次受限CG对照通过。正式258次性能运行包含6次超时，所有258份整数见证独立核查通过；不宣称哪种策略普遍最快。

## 1. 能力与使用方式

四种弧分支共用一套BP、RMP和普通/桶图定价，不是四份算法副本。RF保留；默认仍为elementary路线，可选ng由独立C++选项开启。

| `--branching` | C++策略 | 流量 |
| --- | --- | --- |
| `arc` | `StartDirectedArc` | 指定起点的i→j |
| `arc-undirected` | `StartUndirectedEdge` | 指定起点的i→j与j→i之和 |
| `arc-aggregate` | `AggregatedDirectedArc` | 所有起点的i→j之和 |
| `arc-undirected-aggregate` | `AggregatedUndirectedEdge` | 所有起点、两个方向之和 |

```powershell
.\build\dvrp-refactor\Release\dvrp_solve.exe .\packages_dvrp\application\dvrp\test\simulation\fixtures\three_events.txt --branching arc-undirected-aggregate --pricing bucket --stage-seconds 30
```

`--pricing plain`仍是不建桶图的普通标签；`bucket`是现有前向桶图。旧`rf`和`arc`语义、读取入口`dvrp.exe`、动态超时停止政策不变。C++中继续使用`BpOptions(strategy,backend)`。

## 2. 聚合边界

客户间连接、客户到共同返回点D的连接可以跨起点聚合。不同源点O、O¹、O²的出发连接不能合并，即使坐标相同。外部直接返场Oᵏ→D也保留起点身份。

Source与Return是不同节点类型。单客户路线O→i→D包含两条不同连接，没有原版将单客户车场边计一次的特殊处理。无向仅用于分支统计，不允许车辆违反原时间窗反向执行路线。

所有策略均检查出发、客户间、返回及外部空路线连接；只看客户间边会漏掉分数解。

## 3. 实际实现

- 连接投影、候选选择、累计限制：既有`src/branching`。保留`DirectedArc`类型名，聚合的非Source连接以`startKey=-1`编码；不能把0当作聚合。
- RMP初始/继承/新列继续经`routeAllowed`过滤。不新增分支约束行或分支dual；过滤与显式0/1分支行的等价性见设计09。
- 受限定价：既有`pricing_controller.cpp`。无向1侧编译为必需相邻客户，标签记录`pendingNext`；未完成义务不得换客户或返场。
- 精确及启发式支配均要求邻接义务一致；LIGHT/HEAVY仍只提供合法负列，不能提供闭合证明。
- 搜索树和整数恢复：既有BP模块接收新策略；无分数候选时仍验证覆盖、资源、历史限制、成本及有效下界，不能直接报告最优。

未新增生产文件；新增测试2个cpp、1个oracle头和1个实验脚本。具体路径及所有权见设计09。原版`packages/`、Java和原始实例不作适配修改。

## 4. 测试入口

```powershell
ctest --test-dir build/dvrp-refactor -C Release -R dvrp_arc_variant --output-on-failure
python packages_dvrp/application/dvrp/test/branching/run_arc_performance.py --output build/arc-rerun --repeats 3 --seconds 30
```

测试分别核查独立连接系数、受限定价最小rc、支配后缀、显式分支行全集LP/MIP、父列继承、整数恢复、中断及动态闭环。随机小阶段种子20261111，100阶段×16配置=1600次BP；不以测试通过代替所有输入的数学证明。

实验脚本只生成build下的静态前缀和合成多起点快照，使用真实BP而非枚举供列，并独立核查每份整数路线。测试专用`START`行不是生产TXT格式扩展；真实动态入口仍由动态状态机生成外部起点。

## 5. 限制

没有车辆数分支、混合策略回退、生产MIP补救、双向标签或cuts。本文的连接整数恢复依据以elementary正支撑、客户等式及分离的Source/Return为前提；ng模式先按设计10必要消环，再进入该恢复边界。

比较的是同一个阶段问题的最优值。一般动态实例可能因等成本阶段路线不同而走向不同后续状态，不要求整段仿真距离一律相同。速度依赖实例、分支树和定价开销，不预设哪种策略最快。
