# DVRP 列生成数据处理优化

> 状态：已完成（保留原版R204未完成及运行库故障覆盖限制）
>
> 最后更新：2026-11-16；冻结对照：`fd2b22d`

## 1. 做了什么

这次没有换算法，而是减少列生成每轮的重复整理工作。公开输入、输出、命令行和默认选项不变；ng 仍默认关闭。

| 原先重复做的事 | 现在怎样做 | 仍必须做的检查 |
| --- | --- | --- |
| 每次读取 LP 都从所有路线重建行索引 | 新列进入当前 RMP 时构造一次，模型内复用 | 每轮重新检查全部变量、行残差、dual、rc、互补性和目标 |
| 加列后把整份列池重新登记到阶段路线库 | 初始登记全部，之后只登记真正新增的尾段 | 路线身份、去重、100000 条路线上限不变 |
| 每轮深拷贝整份路线池保存 LP 快照 | 更新本轮 LP 数值，只复制新增路线 | 快照路线数必须与该轮 lambda 数量一致 |

例如已有1000列，新增16列：登记/路线复制只处理16列，但下一次 LP 仍验证全部1016列。不是只检查新列，也不是直接相信上次解。

## 2. 文件与接口

没有新增生产文件、类层级或目录。修改应用 `src/` 下三 cpp、三 hpp：

- `node/src/rmp_controller.cpp`：模型私有 `columnRows` 和分段计时。
- `node/include/node_state.hpp`、`node/src/node_state.cpp`：`remember(span)`；原 vector 入口保留。
- `column_generation/src/root_cg_controller.cpp`：增量登记和 `RootCgDetail::updateSnapshot`。
- `stage/include/optimization_data.hpp`、`column_generation/include/root_cg_controller.hpp`：只读诊断字段。

调用链仍是 `BP → NodeSolver → RMP / pricing → BP → 整数复核`。根 CG 仍委托同一节点循环。如何逐步执行见[方法导读](DVRP列生成数据处理流程与方法导读.md)，稳定接口见[设计11](../设计/M1-标准BP-DVRP/11-列生成数据处理文件与接口.md)。

## 3. 不变的正确性边界

- 新路线先完整复核，再写 solver；非法批次不部分添加。缓存保留重复客户/连接的出现次数和原累加顺序。
- `inspectModel()` 继续从 solver 读真实矩阵，测试不拿生产缓存作为预期答案。
- ng 加强、新节点、新阶段重新建立模型缓存及列 ID 映射。Phase 切换只改变目标/人工变量边界，可复用固定行信息，但重新求解和校验数值。
- 加列后下一轮未完成时，保留旧 LP 与旧列池的配套快照。ng 重建则清空旧快照，只可保留既有有效标量下界。
- 快照更新分配失败时，保留完整旧值或清空；不返回半新半旧结果。返回结果独立拥有路线，不借用已销毁模型的内存。
- 不删除最终整数路线和动态轨迹复核，不改变超时停止政策，不改原 `packages/`、Java、原始实例。

## 4. 诊断字段怎么读

`RmpLpResult.dataStatistics` 的 `optimizeSeconds/readSeconds/verificationSeconds` 分别是 solver 优化、取值、数值复核；均属于原 `solveSeconds`，不能再与总量相加。

`preparedColumns/preparedRowEntries` 是当前模型累计构造的列结构/行条目数，不能逐轮相加。`verifiedColumns` 是本次实际验证列数，包括 lambda 为0的列。

`RootCgIteration` 另记录登记/快照耗时及 `registeredColumns/copiedSnapshotColumns`。初始登记计入首轮；ng 重建登记计入触发轮；若没有进入 LP 轮次，不补造记录。

缓存额外占用每列一个行索引向量，以及按出现次数保存的整数行号。它不是免费内存，也不缓存 pricing、dual 或最优性证明。

## 5. 验证入口和限制

新增 `test/root_cg/cg_data_test.cpp`，在 `DVRP_BUILD_BP_SOLVER_TESTS=ON` 时接入七组测试：实际矩阵、登记、快照、增量、中断重建、随机 BP、动态轨迹。

```powershell
ctest --test-dir build/dvrp-refactor -C Release -R '^dvrp_cg_data_' --output-on-failure
ctest --test-dir build/dvrp-refactor -C Release --output-on-failure
ctest --test-dir build/dvrp-refactor -C Debug --output-on-failure
```

新增随机集为固定种子20261116、100阶段、每阶段18配置：四弧×两后端×ng开关，以及RF×两后端无ng。ng邻域1/2，对照独立全集MIP；原有限游走LP、独立定价MIP和其他回归继续执行。

内存分配故障注入只在测试进程中启用。Release 检查可抛出的分配失败点；MSVC Debug 的检查迭代器在部分 noexcept 操作中也会分配代理，故该配置不做全局故障注入。无solver ASAN 不覆盖 CPLEX 内部，也不等于验证所有内存耗尽情形。

实际Release/Debug均223/223，默认26/26、无solver及ASAN85/85，新增solver应用路径ASAN7/7。固定随机集新旧及独立MIP目标一致；正式108次静态实验84最优/24超时、12次动态闭环228阶段独立核查通过。主例中位数提速约17%—59%，手工小例略慢。详细命令、处理量、内存和原版回归见[验证报告](../结果/DVRP列生成数据处理验证与速度结果.md)；原C204通过，R204外部180秒未完成。

此优化不减少标签搜索空间或CG轮数，不保证所有实例加速，不代替新一轮五分钟规模测试。未commit/push，M1用户演示验收仍待确认。
