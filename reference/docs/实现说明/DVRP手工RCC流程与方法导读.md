# DVRP 手工 RCC：流程与方法导读

> 状态：已完成（给定集合的割接口与系数计算）
>
> 最后更新：2026-12-19

本页说明给定客户集合后 RCC 怎样进入列生成。[自动分离](DVRP自动RCC分离流程与方法导读.md)负责找集合，[生产割调度](DVRP生产割调度流程与方法导读.md)负责决定何时加入及重求。

## 1. 先看总流程

```text
StageProblem + manualRccSets（原始客户 ID）
  → 阶段会话生成只读 CutState
  → RMP 建客户/起点等式与 RCC 不等式
  → 解 LP，取得客户/起点/分支/割的 dual
  → pricing 扩展标签时计算割带来的 rc 修正
  → 新路线重新计算同一割系数，加入 RMP
  → 精确定价完成，计算包含割贡献的有效下界
```

它仍然是原来的“解 LP—找列—加列”循环。变化是 RMP 多了约束，pricing 必须知道这些约束的价格；否则找到的所谓负列和主问题不一致。

RCC 本身不要求新标签资源。以后 lm-SRC 才需要额外的标签余数状态，本次没有实现这一部分。

## 2. 谁创建割？保存的是什么？

公开入口是 [DVRP_RootCgController::solve](../../../packages_dvrp/application/dvrp/src/column_generation/include/root_cg_controller.hpp)，选项字段为 `manualRccSets`。

它创建阶段会话，调用 [StageSolveSession::withRccCuts](../../../packages_dvrp/application/dvrp/src/node/src/node_state.cpp)，再交给 [appendRccCuts](../../../packages_dvrp/application/dvrp/src/cuts/src/cut_controller.cpp)：

1. 检查客户 ID 确实属于当前阶段；不能把一个起点 key 当作客户。
2. 将原 ID 转为当前阶段的局部 `1..n` 下标，排序，拒绝集合内重复 ID。
3. 用标准容量 Q 和集合需求的整数和计算 RHS。
4. 去掉与已有定义重复的集合；确有新增才分配 CutId、增加版本。
5. 返回新的只读快照。原快照不被修改，兄弟节点不会互相改割。

例如原客户 ID 是 `[3,5,8]`，需求各 1，Q=2：

```text
输入：manualRccSets = [[3,5,8]]
保存：客户局部下标 [1,2,3]，rhs = 3-ceil(3/2) = 1
身份：阶段内唯一 CutId + 此快照的 revision
```

`CutState` 是数据，不是求解器。它引用阶段数据、保存定义和版本；不保存 LP 指针、标签、dual 或路线权重。CutId 不是 LP 行号。

## 3. 一条路线在割里的系数怎么得来？

应用侧 [evaluateCuts](../../../packages_dvrp/application/dvrp/src/cuts/src/cut_controller.cpp) 将路线客户 ID 转为局部下标，调用通用 [RCCs::internalCoefficient](../../../packages_dvrp/rounded_cap_cuts/src/rcc_controller.cpp)。

它逐对查看相邻客户：两个端点都在 S，就加 1。不看车辆起点来自哪个车场。

| S={3,5,8} 时的客户序列 | 系数 | 原因 |
| --- | --- | --- |
| 空序列 | 0 | 外部车辆直接返场，没有客户连接 |
| `[3]` | 0 | 出发/返回连接不在 S 内 |
| `[3,5]` | 1 | 3→5 计一次 |
| `[3,17,5]` | 0 | 17 不属于 S，没有 S 内相邻连接 |
| `[3,5,3]` | 2 | ng 临时列的两次经过分别计数 |

最后一行不因为系数 2 大于 RHS 1 就直接删除：它可以在 LP 中取较小权重。最终整数执行依然不允许重复客户。若 RHS=0 且系数为正，LP 约束本身会迫使该列权重为 0。

## 4. RMP 怎么建？人工变量变了吗？

[DVRP_RmpController](../../../packages_dvrp/application/dvrp/src/node/src/rmp_controller.cpp) 的构造过程保留旧等式行，追加 `Cut` 类型的 `<= rhs` 行。

上述三个客户、没有外部起点时，LP 有：

```text
客户3覆盖 + 人工3 = 1
客户5覆盖 + 人工5 = 1
客户8覆盖 + 人工8 = 1
内部连接总量       <= 1
```

因此是 **4 行、3 个人工变量**，不是 4 个人工变量。solver 自动处理不等式松弛；无需伪造一条“割人工路线”。Phase-I 的初始解仍可让真实路线全为 0、三个等式人工量各为 1。

实现显式维护“人工列下标→等式行”映射。`lp.artificial` 为方便查行仍长 4，割位置填 0；真实路线的第一列下标从 3 开始，不从 4 开始。

`addRoutes` 对初始、继承、新定价路线统一计算系数。基础访问行缓存和当前模型的割系数缓存分别管理；换割版本后建新 RMP，不能沿用旧系数。

## 5. 解 LP 后，怎么把信息给标签算法？

公开方法 `solveLp` 调 solver；内部 `readOptimal` 读取并独立检查：

- 所有客户/起点/分支等式满足；RCC 左侧不超过 RHS；
- 路线成本、变量非负、人工量和互补关系；
- `<=` 行的 dual 必须非正；
- 主目标与 `Σ(rhs × dual)` 一致，不能只把所有 dual 相加。

结果的 `RmpDuals` 按 CutId 保存割 dual，同时携带同一个 CutState 和模型版本。之后 [pricing.bindCuts](../../../packages_dvrp/application/dvrp/src/pricing/include/pricing_controller.hpp) 绑定快照，`price` 检查输入 dual 是否属于该状态。

solver 可能返回极小的正值，例如 `8e-15`。RMP 仅在现有容差范围内将其改为 0，并重新核对所有 rc、互补关系和 dual 目标；记录投影次数及最大原值。明显正值报错，负值无论多小都保留。对于非负系数/RHS，这个投影只会降低 dual 目标、增大 rc，不会凭空抬高下界。

## 6. 标签扩展具体变在哪里？

实际入口是共用的 [Work::extend](../../../packages_dvrp/application/dvrp/src/pricing/src/pricing_controller.cpp)。普通标签和桶图都调用它。

原来经过客户连接 i→j，计算旅行成本和客户/分支 dual；现在额外调用内部 `Work::cutDual(i,j)`，把包含这条内部连接的各个 RCC dual 加起来，从 rc 中扣除。

例如割 dual 为 `σ=-5`：经过 3→5 就有 `-σ=+5` 的修正。这让继续使用该受限连接的路线不再像无割时那么便宜。反方向 5→3 也修正一次；重复经过重复修正。

Phase-I 的旅行成本权重为 0，**割 dual 仍然要算**。否则人工量未归零时，定价解的就不是当前 LP 的可行性问题。

RCC 修正只依赖连接两端，所以原来的资源、访问/ng 记忆、分支义务和支配规则不变。`Work::complete` 回溯路线后重新计算整条路线的 rc；CG 的 `validateWitness` 再次核对，不能只相信标签里累计的数字。

## 7. 下界为什么也必须改？

CG 的内部 `computeBound` 使用：

```text
加权对偶目标 = 原 RHS=1 等式的 dual 和 + Σ(割 RHS × 割 dual)
有效下界     = 加权对偶目标 + 最小 rc 修正 - 数值安全余量
```

修正的路线质量上限仍由原 RHS=1 等式行数给出，割行没有人工变量，也不产生 `1-割dual` 这种人工列 rc。

手工 LP30→40 的例子里，客户 dual 和可能为 60，而割贡献为 −20；正确目标为 40。漏掉割贡献会产生错误的高下界，严重时会剪掉正确解。

只在 EXACT 完整完成并核对当前版本后形成证明。LIGHT/HEAVY 仍只供列；超时、图/标签上限、迭代中断不等于“没有负列”。Phase-I 的正界用于证明无法把人工量降到零，不是车辆行驶距离。

## 8. 换节点、ng 加强或失败时怎么办？

受限节点接口 [DVRP_NodeSolver::solve](../../../packages_dvrp/application/dvrp/src/column_generation/include/root_cg_controller.hpp) 从 `NodeState.cuts` 获取快照，在该节点独占 RMP 中使用。C0手工父子/兄弟测试覆盖模型隔离；生产自动继承/分离见[C3导读](DVRP生产割调度流程与方法导读.md)。

当 ng 加强导致节点重建时，割定义保留，新 RMP 按新 ng 域重新筛路线和算系数。此前的 dual、标签成本界及闭合证明都失效；只保留已经有效的标量下界。相同 stageId/nodeId 不足以证明对象相同，还核对真实共享数据身份与版本。

输入错误在建模型前拒绝；预算/资源中断返回未完成。失败的半更新模型不会作为成功结果返回，之后新建会话或重试仍须重新求解。模型先于环境释放。

## 9. 验证和相关模块

[测试目录](../../../packages_dvrp/application/dvrp/test/cuts/)分为系数、pricing、CG 三层：分别验证割定义、最小 rc、完整 LP 和下界。预期值由测试内独立路线枚举、独立系数和独立 solver 模型计算，不复用生产系数器作为答案。

可先阅读第2—7节并运行LP30→40例子，再依次阅读C1分离、C2的lm-SRC记忆、C3生产调度导读。它们各有独立验收记录，C0的手工例本身不能代替整树和动态验证。

## 进入次数与内部弧的等价条件

对集合 `S`，每次访问都对应一次从外进入或一次内部弧。客户等式全部由真实列满足时，二者的加权和为 `|S|`。因此全起点进入次数至少 `ceil(q(S)/Q)`，等价于内部弧至多 `|S| − ceil(q(S)/Q)`。直接返场贡献零；ng 路线按访问次数计，不能去重。Phase-I 人工量为正时不能直接套用这个 LP 等价变换。
