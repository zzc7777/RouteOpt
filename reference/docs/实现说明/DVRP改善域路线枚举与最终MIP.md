# DVRP 改善域路线枚举与最终 MIP

> 状态：枚举主链及成熟列池调度已通过 CPLEX/Gurobi Release 相关专项；完整验收和速度收益尚未验证
> 最后更新：2026-12-03
> 对应组件：A07；包含仅服务本次改善域的弧筛选，不代表原版所有 RC fixing 已完整迁移。

## 1. 解决什么问题

当节点的列生成已经结束、已有合法整数方案，而且上下界足够接近时，继续做很多次分支可能不划算。本模块先找齐所有“仍可能改善当前方案”的必要路线代表，再把这些路线交给整数求解器收尾。

它不同于 A05 的列池 MIP：A05 只处理已经发现的路线，找不到更好解不能结束节点；A07 必须先取得改善域完整性，才有权利用最终 MIP 的下界结束节点。

目前默认关闭。生产 CLI 使用 `--enumeration on` 开启，关闭不改变原 BP 流程。当前默认触发相对 gap 不超过 5%，枚举单次软时限 2 秒、每起点双向记录合计上限 100 万、输出路线代表上限 10 万；参数属于 `BpOptions::enumeration`，并非按实例名选择。

## 2. 从输入到输出的调用链

```text
当前节点完成 Cost 阶段列生成
  → 若同时开启列池MIP和枚举，用预留机会尝试成熟列池整数方案
      → 只更新核查后的上界，不使用这个有限池的下界
  → BP 核对合法整数上界、gap 和剩余总预算
  → enumerateImprovingRoutes：固定当前证书，枚举改善域
      ├─ 未完成：回到普通 BP，不结束节点
      └─ Complete：solvePoolMip 求完整改善域的整数问题
          → 独立复核路线 → 更新上界和节点有效下界
          → 只有界已闭合才结束节点，否则继续普通 BP
```

输入包括只读 `StageData`、当前 `RootCgResult`、已独立核查的阶段路线成本上界及剩余时间。这里的上界不含动态固定成本，可以来自另一搜索节点，不要求它满足当前节点的分支限制。

输出 `EnumerationResult` 包含状态、路线代表、数值阈值、证书版本及标签/拼接/筛选计数。`Complete` 表示全部起点均处理完，所有可能改善的整数解都可以用不更贵的路线代表表示；**不是每种客户访问排列都逐条保存**。

### 枚举前为什么增加“成熟列池”机会

CG很早期的列池可能只有差方案。若A05的机会都在早期用完，即使后续根节点已经闭合，仍可能因为上界太差而达不到枚举的gap门槛。这里的“成熟”只表示当前节点已经完成CG，不表示路线全集已经齐全。

仅当 `enumeration.enabled` 与 `nodeCg.poolMip.enabled` 同时开启时，BP在调用CG前用 `reserveClosurePool` 从**原有每节点调用额度**中预留最后一次机会。闭合后、通常界剪枝和cutoff检查之后，再用当前快照路线调用 `solvePoolMip`。阶段总调用数/秒数仍与A05共用，单次时间取调用上限、阶段余量及BP硬预算余量的最小值；不新增免费调用，不保证阶段预算耗尽后还能执行。关闭任一开关不启用此调度。

成熟列池仍然只是上界启发式：即使池已最优或不可行，也不提升节点下界。新整数见证先独立复核并存入阶段incumbent，再检查硬截止；只能凭新上界与原已认证CG下界闭合来剪枝。若仍有gap，才尝试完整改善域枚举；那之后的最终MIP才可以按第6节提升有效界。

`BpNodeRecord::postCgPoolMip` 保存本次状态/耗时/资源计数，不重复持有完整见证；`poolMipClosureCalls` 是既有 `poolMipCalls` 的子集，日志使用 `POOL_MIP_CLOSURE` 区分CG内部调用和闭合后调用。

## 3. 主要文件和方法

以下链接指向本工作区源码，路径中的 `src/` 均为 DVRP 独立应用源码树。

| 位置与方法 | 职责 |
| --- | --- |
| [bp_controller.cpp](C:/Users/zczhang/Documents/Codex/2026-07-16/zhengzhong-you-routeopt-https-github-com/Cpp/RouteOpt/packages_dvrp/application/dvrp/src/branch_and_price/src/bp_controller.cpp)：`DVRP_BpController::solve` | 唯一生产调度入口；决定是否枚举、调用最终 MIP、维护树分区与有效界 |
| [node_enumeration.hpp](C:/Users/zczhang/Documents/Codex/2026-07-16/zhengzhong-you-routeopt-https-github-com/Cpp/RouteOpt/packages_dvrp/application/dvrp/src/enumeration/include/node_enumeration.hpp) | 选项和结果契约；不拥有动态状态或搜索树 |
| [node_enumeration.cpp](C:/Users/zczhang/Documents/Codex/2026-07-16/zhengzhong-you-routeopt-https-github-com/Cpp/RouteOpt/packages_dvrp/application/dvrp/src/enumeration/src/node_enumeration.cpp)：`enumerateImprovingRoutes` | 核对当前证书，逐起点执行枚举；只有全部完成才发布路线集合 |
| 同文件：`CompletionBounds`、`enumerateStart`、`Collector` | 构造松弛界与弧筛选；双向同集枚举；拼接、回溯、复核和去重 |
| [pool_mip.cpp](C:/Users/zczhang/Documents/Codex/2026-07-16/zhengzhong-you-routeopt-https-github-com/Cpp/RouteOpt/packages_dvrp/application/dvrp/src/heuristics/src/pool_mip.cpp)：`solvePoolMip` | 复用独立整数模型；返回池内见证与池下界，本身不声称全节点最优 |
| [integer_witness.cpp](C:/Users/zczhang/Documents/Codex/2026-07-16/zhengzhong-you-routeopt-https-github-com/Cpp/RouteOpt/packages_dvrp/application/dvrp/src/stage/src/integer_witness.cpp)：`validateIntegerRoutes` | 独立检查覆盖、外部车辆、分支、容量、时间窗和实际成本 |

原定价的 `Work::extend/validateSequence` 和 `BackwardSearch::extend` 提供资源与割状态传播。枚举不调用普通定价的候选数量截断，也不把测试枚举器作为生产实现。

## 4. 为什么只枚举这个阈值内的路线

固定当前节点的原 LP 对偶，包括客户、外部起点、显式分支行和有效割。记其右端对偶积总和为 $D$，一条路线的完整检验数为 $\bar c_r$。

对任何节点合法整数解，由等式行成立、割对偶非正且割有效，有：

$$c(\lambda)\ge D+\sum_r\bar c_r\lambda_r.$$

设已完成精确定价给出所有允许路线检验数的公共下界 $\delta\le0$；令 $m$ 为真实路线数量的安全上限。客户覆盖与外部起点选择等式给出 $|N|+|K^E|$ 的上限，当前沿用 CG 的等式行数，包含正弧分支行时只是更宽的上限。

如果一个整数方案选择了路线 $r$，其他路线至多 $m-1$ 条，因此：

$$c(\lambda)\ge D+\bar c_r+(m-1)\delta.$$

当前同一份证书的下界为 $L\le D+m\delta$，于是 $c(\lambda)\ge L+\bar c_r-\delta$。要使方案成本严格小于已知上界 $U$，必要条件是：

$$\boxed{\bar c_r<U-L+\delta.}$$

所以，在该阈值之外的路线不可能出现在改善方案中。外部直接返场路线也按同一规则处理，其检验数包含所属起点对偶，不能忽略。

实现取 `delta = min(0, minimumReducedCost - rcRoundingGuard)`，阈值保留额外数值边界带；不直接拿历史 `retainedLowerBound` 代替当前对偶证书。阶段数据对象、模型版本、分支、ng、割和对偶必须一致。

这里延续现有 CG 的浮点 guard 协议，并在松弛界累加中向下舍入；**不是区间求解器或有理数精确证明**。测试验证该数值口径的行为，不将有限实验表述为所有浮点输入的严格保证。

## 5. 枚举时实际做什么

每个起点单独使用自己的位置、开始时间和剩余容量。已有 ng 节点在枚举内部临时使用完整访问记忆，禁止重复客户，但不修改节点的 ng 状态或 LP；外部起点对偶仅在前向初始化时扣一次。

`CompletionBounds` 计算最多 $|N|$ 次客户访问的前后向松弛界。它保留客户、弧分支与 RCC 的价格，忽略资源限制、重复访问限制和非负 lm-SRC 进位费用，因此得到可用于安全排除的下界。如果任何前后访问数量组合都不能让某条弧进入改善域，本次枚举排除该弧。

`enumerateStart` 以前后向半路径枚举，并用这些界过滤不可能进入 gap 的标签。前向记录最早服务完成时间，后向记录最晚服务完成时间；中点取该起点开始时间与返场期限的中间值。全部客户在中点前完成的路线直接返场，跨越中点的路线通过桥弧拼接。

拼接检查完整客户集不相交、起点容量、时间、分支状态及 lm-SRC 余数进位。`Collector` 回溯客户序列，重新检查成本和检验数，再按“起点、完整客户集合、显式分支行系数”保留较便宜代表。

### 为什么不能使用普通定价的子集支配

普通定价只需要找到低检验数路线；较短前缀可能支配访问更多客户的前缀。但整数模型需要不同的客户覆盖组合，被删掉的那种覆盖组合可能恰好是最终整数解所需。

枚举因此只在**相同完整客户集、终点及分支已用系数**内比较，且要求真实成本不增加、资源不差，并满足现有检验数/割余数补偿条件。这样替换后缀不改变覆盖与起点归属，也不会把必要路线换成更贵或超出阈值的路线。

## 6. 最终 MIP 为什么可以结束节点

例如当前证书下界为 30、已有路线方案成本为 40、$\delta\approx0$，则只需保留检验数不超过约 10 的必要路线代表。完整枚举后，任何未被代表的整数方案都不可能优于 40。

最终 MIP 建立客户覆盖、外部起点等式和必要正弧分支行；列已经通过完整路线限制检查。有效 cuts 不必加入这个整数模型：它们已用于界和枚举筛选，所有合法整数解本来就满足它们。

设这个完整改善池的 MIP 有效下界为 $B$，全节点的可用下界为 $\min(U,B)$：池内方案至少为 $B$，被省略方案至少为 $U$。池不可行只表示节点没有更好的方案，不表示原节点全域不可行。

新的整数方案先独立核查，再更新上界。只有节点界达到当前合法上界，BP 才关闭该节点；有限列池自身的最优状态不能单独作为终结依据。

池下界还须通过求解器状态检查。代码显式排除 Gurobi `SUBOPTIMAL` 状态的下界提升，但仍允许独立复核该状态保存的整数见证；此保护及编译期断言已随 Gurobi Release 构建验证，不宣称测试实际触发了真实 `SUBOPTIMAL` 状态。

## 7. 中断、所有权与仍然存在的差异

- 枚举临时工作区归本次调用所有，不修改普通 pricing 缓存、动态状态或当前 RMP。
- 时间、标签、路线或分配上限导致 `TimeLimit/ResourceLimit` 时，清空输出路线集合；剩余阶段时间允许时继续普通 BP。
- 数据、证书或算术错误返回 `Error`，生产 BP 停止并报告，不能把错误当成“没有改善路线”。
- 最终 MIP 限时可保留经过核查的整数见证及可靠池下界；阶段总时限到达仍停止，动态层不继续派车。
- 原版使用已有 EXACT 标签、桶图和专用枚举调度加强过滤；本版枚举是双向队列与有限步松弛界，没有复用原版整套枚举桶图及自适应触发逻辑。
- 当前枚举结果只用于本节点收尾，不建立跨子节点持久化枚举池；失败后保持普通 BP。
- 因此应分别评价“改善域完整性/安全终结”和“是否达到原版速度”，不能以功能接通代替性能证据。

## 8. 验证入口

专项测试为 [node_enumeration_test.cpp](C:/Users/zczhang/Documents/Codex/2026-07-16/zhengzhong-you-routeopt-https-github-com/Cpp/RouteOpt/packages_dvrp/application/dvrp/test/branch_and_price/node_enumeration_test.cpp)，CTest 前缀为 `dvrp_node_enumeration_`。

本轮覆盖独立全集中的改善方案必要路线代表、四弧及 RF 限制、ng 与 Node/Arc 割、多起点资源差异、外部空返、空阶段、中断、同编号异数据旧证书和 BP 最终收尾。测试 oracle 不调用生产枚举器或支配实现。

2026-12-03 成熟列池修正后的相关专项结果如下；同一批测试在两个后端各执行一次，不能相加为98项互不重复的案例。

| 后端 / 构建 | 结果 | 日志（相对于 `build/alignment-20261203/`） |
| --- | --- | --- |
| CPLEX Release | 49/49，16.80秒 | `closure-cplex.log` |
| Gurobi Release | 49/49，22.44秒 | `closure-gurobi-02.log` |

包含枚举6项、ng调度5项，以及分层定价/CG、对偶稳定化、列池MIP和配置回归；不是全量回归。成熟列池的 `final_mip` 扩展检查覆盖单槽预留、关闭枚举、零节点/阶段额度、未闭合节点、cutoff先剪枝，以及有限池资源失败不能替代完整枚举证明。完整当前记录统一见[性能报告§11.5](C:/Users/zczhang/Documents/Codex/2026-07-16/zhengzhong-you-routeopt-https-github-com/Cpp/RouteOpt/reference/docs/实现说明/DVRP性能主链对齐验证与速度结果.md#115-成熟池调用修复与双后端专项)。

枚举随机组固定种子 `20261203`，与独立全集 MIP 比较96次，其中64组同时开启枚举与 adaptive ng；不表示每组都实际触发缩减或枚举。新增 RF 限制已通过。LP30/IP40手工组实际经完整枚举和 MIP 关闭节点，标签中断组继续普通 BP。

失败记录没有覆盖：`build/alignment-20261203/enumeration-initial.log` 记录 `RootCgResult.stamp` 未随快照赋值的证书拒绝，现同步真实版本，未放宽检查；`combined-final.log` 记录 RF 无显式弧行仍调用弧投影，现仅在有弧行时计算弧签名，RF 仍按自身限制核查。成熟池修正前的CPLEX合并记录仍保留在 `combined-final-02.log`，不代替本次重跑。

首次Gurobi运行的 `closure-gurobi.log` 中34项因未设置既有许可证路径而加载失败，记录保留。第二次只为当前测试进程设置该路径，未修改系统环境或许可证文件；之后得到上表结果，不把初次运行改写为通过。

Debug/ASAN及全量回归尚未重跑。功能接通和小实例正确性证据不代表性能已接近原版，成熟池调度的性能效果也不由上述专项耗时推出。

此前四例30秒组合筛查见[性能报告§11](C:/Users/zczhang/Documents/Codex/2026-07-16/zhengzhong-you-routeopt-https-github-com/Cpp/RouteOpt/reference/docs/实现说明/DVRP性能主链对齐验证与速度结果.md#11-恢复后的组件增量与四例30秒筛查2026-12-03)。那8次运行中枚举调用均为0，既不是成熟列池新调度的测试，也不能证明A07在大实例上的速度收益。
