# DVRP 列生成数据处理：流程与方法导读

> 状态：已完成（对应当前已验证代码）
>
> 最后更新：2026-12-20

以下按数据创建、复用、失效的顺序说明。列清理与模型继承见 [A10](DVRP模型基继承与列池清理模块与方法导读.md)。

## 1. 先区分三份数据

可以把当前节点想成一张不断增加候选路线的表：

| 数据 | 类比 | 谁负责保存 |
| --- | --- | --- |
| RMP 列及行信息 | 路线会影响哪些约束行 | 当前 RMP 模型 |
| 阶段 RouteId | 一条路线在本阶段的档案编号 | `StageSolveSession` |
| LP 快照 | 某一次求解时的路线表和每条路线的权重 | 返回的 `RootCgResult` |

三者不能混用：阶段路线42进入一个新模型后可能是模型列0；应读取 `lambda[0]`，不是 `lambda[42]`。LP 快照则必须保存当次模型的顺序。

## 2. 新路线进来：`DVRP_RmpController::addRoutes`

上游是 CG，输入是 pricing 找到的路线。方法先逐条检查起点、客户、容量、时间窗、返场、分支和 ng 规则，并重算成本；整个批次合法后才准备添加。

对于真正的新路线，内部 `rowIndices` 把业务身份转换成当前模型行号。例如路线 `外部起点42 → 客户5 → 客户8 → 返回` 对应客户5行、客户8行、外部42行；若有显式 ng 分支等式，还加对应连接行。

这些行号存在 `columnRows`。写 solver 时统计各行系数，读取解时使用原顺序逐项累加。ng 路线中客户出现两次就贡献两次，不能因为叫“缓存”就变成只记录是否出现。

写入成功后同时保存列及其行信息。重复路线返回已有列 ID，不再创建结构；非法批次拒绝，solver 写入失败则模型失效，不拿旧缓存继续运行。

源码：[rmp_controller.cpp](../../../packages_dvrp/application/dvrp/src/node/src/rmp_controller.cpp)。

## 3. 登记档案：`StageSolveSession::remember`

这是给路线分配阶段编号，不是再求一次 LP。

首次建立模型，CG 登记全部初始/继承列。之后 `inheritableRoutes` 保存“模型列号 → 阶段 RouteId”，它的长度也表示登记到哪里。

假设模型原有1000列，地图长度也是1000，加列后变为1016列。CG 只把 `[1000,1016)` 交给 `remember(span)`，得到16个阶段编号追加到地图。`span` 可以理解成 Python 列表的一段只读视图；方法结束后不会保存这个视图，会话仍独立拥有路线值。

阶段路线库可能已经见过某条父节点路线，此时复用原 RouteId。去重键始终是“起点＋有序客户序列”。路线库满而还需要新路线时立刻停止，不拖到后续轮次才检查。

源码：[node_state.cpp](../../../packages_dvrp/application/dvrp/src/node/src/node_state.cpp)。

## 4. 每轮解 LP：`solveLp → readOptimal`

固定行号不变，不代表本轮结果不变。

CPLEX 每次重新优化后，`readOptimal` 仍读取本轮变量、dual、reduced cost、人工变量和目标；然后遍历所有列检查数值是否一致。区别只是从 `columnRows` 读取固定的行号，不再对同一条路线做重复 ID 查找和连接展开。

因此，1016列仍验证1016列，包含权重为0的路线。省掉的是整理工作，不是数学检查。Phase-I换到Phase-II后，真实路线成本和人工变量边界改变，必须重新求解；固定行贡献可继续用。

## 5. 保存这一轮：`RootCgDetail::updateSnapshot`

这是 CG 内部辅助方法，外部调用者仍使用原 `solve`，不用自行维护快照。

假设旧快照有1000条路线和1000个lambda，现在成功求出了1016列的新LP：

1. 检查阶段、分支上下文、ng状态、模型版本以及列数是否对应。
2. 只复制新增16条路线，为旧路线向量预留空间。
3. 追加16条路线，保留已有1000条路线的所有权；复制本轮1016个lambda、dual等LP数值，建立新的完整快照。
4. 清除旧下界证明；只有后续本轮精确定价完成，才写入匹配的新证据。

Java/Python风格的逻辑是：

```text
new_routes = copy(model.routes[old_snapshot.route_count:])
prepare_capacity()
try:
    owned_routes.append(new_routes)  # 不重拷贝旧路线内部序列
    snapshot = Snapshot(copy(current_lp), move(owned_routes), no_bound)
except allocation_failure:
    keep_complete_old_snapshot_or_clear()
    stop_as_resource_limit()
```

这里 `move` 不是重新复制路线内容，可以理解为把已有容器交给新快照保存。LP数值每轮仍是新副本；快照不会引用随后被销毁的 RMP。

如果刚加完16列就超时、还没求出新LP，则根本不更新快照：返回1000条旧路线和1000个旧lambda。不能把1016条路线配上1000个权重。

源码：[root_cg_controller.cpp](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp)。

## 6. ng 加强为什么必须从头建立映射

加强可能删除旧路线，并从Phase-I重建模型。这时“前1000列没变”的前提不成立。

ng 改变时，CG 清空旧快照，按过滤后的路线重新建立模型列到 RouteId 的映射。允许原位更新时保留合格列，否则冷建；阶段路线档案仍可查询。

只加割、退割、切换或缩减记忆时，起点、分支、ng 不变。此时 `rebuild(nullptr, log)` 让 `updateDomain` 核对 ng 对象相同，更新行和系数但不删除实列，不再复制全部路线、构造整池集合或重复登记原前缀。被清列移除的初始列仍可补入。原位更新失败或显式关闭时，从旧模型取回路线冷建。即使保留列，也要丢弃旧 LP 证据并重新求解。

若在重建中中断，可以保留之前已经有效的标量下界；不能保留已失效的dual、列号或“新模型已闭合”结论。新节点和新动态阶段同样不复用旧模型行缓存。

## 7. 下游有没有变化

没有。BP 仍接收同样意义的 `RootCgResult`，选择分支或恢复整数路线；最终方案仍独立检查后才交给动态执行。

新增测试直接检查：实际 solver 矩阵、父列/重复列登记、快照独立所有权、加列后中断、ng重建中断/重试，以及内存分配失败。性能计数用来确认确实只处理新增列，而不是只换了一种写法。

## 诊断字段怎么读

`RmpLpResult.dataStatistics` 的 `optimizeSeconds/readSeconds/verificationSeconds` 分别是 solver 优化、取值、数值复核；均属于原 `solveSeconds`，不能再与总量相加。

`preparedColumns/preparedRowEntries` 是当前模型累计构造的列结构/行条目数，不能逐轮相加。`verifiedColumns` 是本次实际验证列数，包括 lambda 为0的列。

`RootCgIteration` 另记录登记/快照耗时及 `registeredColumns/copiedSnapshotColumns`。初始登记计入首轮；ng 重建登记计入触发轮；若没有进入 LP 轮次，不补造记录。

缓存额外占用每列一个行索引向量，以及按出现次数保存的整数行号。它不是免费内存，也不缓存 pricing、dual 或最优性证明。

[验证与性能记录](../结果/DVRP列生成数据处理验证与速度结果.md)
