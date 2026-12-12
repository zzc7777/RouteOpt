# DVRP 动态 ng 记忆缩减与回滚

> 2026-12-10增量（未编译/测试）：adaptive整套根预处理改由阶段会话只启动一次，孩子保留必要加强；普通ng变化就地更新LP。旧专项成绩不覆盖该增量，当前方法和用户门禁见[主链导读N1—N5](DVRP定价主链对齐实现与导读.md)。

> 状态：A11 已接入代码，CPLEX/Gurobi Release 合并专项均49/49通过；默认关闭，不承诺速度收益。更新：2026-12-03。

## 1. 解决什么问题

以前的 ng 主要不断扩大记忆，阻止路线反复访问客户。记忆变大可能提高 LP 下界，也可能让标签数量和支配检查成本上升。

A11 增加一个完整调度：**先删除当前 LP 用不到的部分记忆，重新求解并恢复原来的 LP 水平，再有控制地继续加强；加强过于昂贵时恢复上一轮状态。** 这不是 lm-SRC 的割记忆缩减，两者分别管理。

开关为 `RootCgOptions.ng.adaptive.enabled`，默认关闭；求解配置支持 `--ng-adaptive on|off`。开启还要求 ng 已启用，只适用于四种弧分支，不使 RF 支持 ng。

## 2. 与 RouteOpt 的对应

参考原版 `packages/application/cvrp/src/main/src/call_dynamic_ng.cpp`，未修改该文件。

| 原版步骤 | DVRP 的对应行为 |
| --- | --- |
| `reduceNGSet` | 用当前正权重 LP 路线的客户连接，缩小旧邻域，始终保留客户自身 |
| `dssrRound` | 对缩减后的新域重新列生成；下界尚未恢复时，从当前解的重复访问中加强记忆 |
| `augmentNG` | 根据上轮 CG 工作时间和下界增益，继续加强或停止；过慢时回滚 |

每次节点求解最多启动一次缩减，避免反复缩减同一支持集。已有整数见证且有效界已经闭合时，直接跳过这项额外工作。

多起点只改变各条路线自己的出发时间、剩余容量和身份；ng 集合仍只包含本阶段客户。外部起点 key 即使与客户 ID 相同，也不进入客户记忆。

## 3. 一次节点中怎么运行

1. 原有 Phase-I/II 列生成完成，拿到经过完整定价认证的 Cost LP。
2. 从正权重路线收集客户间连接，令新邻域等于“旧邻域与这些邻接客户的交集，再加自身”。零权重列不保留连接；原始/外部起点和返场连接不进入这一步。
3. 若确实减少了记忆，保存旧邻域、旧路线和旧 LP 目标，建立新版本，再重新 Phase-I/II 和定价。
4. 若新 LP 值降低，检查当前正权重路线中的重复客户，按路线权重和周期长度选择一批环，增加记忆后继续重求，争取恢复缩减前 LP 水平。
5. 恢复成功后，开始普通加强。每轮保存一个检查点：加强后求解太慢就回滚；耗时较高或下界改善太少就停止后续普通加强。
6. 当分支正确性要求消除重复访问时，仍执行原有强制加强或完整记忆后备，不能因普通加强停止而跳过。

精简流程可以理解为：

```python
closed_lp = solve_current_ng_domain()
if reduction_is_useful(closed_lp):
    checkpoint = save(memory, model_routes, closed_lp.objective)
    shrink_memory_using_lp_edges()
    reprice_and_remove_cycles_until_target_recovered_or_rollback()
while optional_augmentation_is_useful():
    checkpoint = save_current_domain()
    strengthen_cycles_and_reprice()
    if optional_trial_too_expensive:
        restore_checkpoint_and_reprice()
        break
enforce_mandatory_branch_refinement_if_needed()
```

这里的旧 LP 目标只是“希望恢复的水平”，不是新域已经闭合的证据。

## 4. 方法和文件对应

路径均相对于 `packages_dvrp/application/dvrp/src/`。

| 方法/对象 | 所在文件 | 作用 |
| --- | --- | --- |
| `NgAdaptiveOptions` | `ng/include/ng_route.hpp` | 控制调度，不持有求解状态 |
| `reduceNgBySupport` | `ng/src/ng_route.cpp` | 纯邻域缩减；不改 LP、路线或起点资源 |
| `strengthenNgSupport` | 同上 | 对选定路线提取连续两次出现之间的周期，按短周期优先批量加强 |
| `restoreNgState` | 同上 | 恢复旧邻域内容，但分配大于当前值的新 revision |
| `NgProgress` | `column_generation/include/node_cg_internal.hpp` | 节点内检查点、原目标、试探截止和停止状态 |
| `nextNg` | `column_generation/src/node_refinement.cpp` | 区分普通加强与分支所需的强制加强 |
| 节点求解循环 | `column_generation/src/root_cg_controller.cpp` | 保存/恢复列、重建 RMP、绑定新 ng、管理时限和证据 |

默认普通加强软/硬耗时因子为 1/2，增益尾衰比例为 0.5，最多查看 200 条重复支持路线，周期软长度为 8；最短周期类别即使超过该长度也会考虑。恢复轮数上限为 8，未恢复则回滚，不强行接受旧目标。普通加强仍遵守 `softMaxSize`，强制加强可以扩至全部客户。

## 5. 为什么回滚不能只复制一个数组

加强 ng 后，原来合法的一些带重复访问路线会被过滤出 RMP。只恢复邻域而不恢复旧列，仍会丢掉有用的启动列。

本实现同时保存旧列。回滚时恢复这些列，合并新模型中在旧域仍合法的路线，再重建 RMP。路线库中的 `RouteId` 保持稳定；LP 列号、模型内列 ID 和当前变量值则重新产生，不能混用。

无论缩减、加强还是回滚，旧 LP、dual、定价闭合证据和启发式搜索状态均失效。回滚后 revision 继续增大，不退回旧 revision；必须重新求解才能发布当前域证据。

仍可保留的是已独立核查的整数方案，以及对整个整数可行域仍有效的标量下界。

## 6. 正确性和时限边界

任何始终包含自身的 ng 邻域，都不会排除 elementary 路线。缩减允许更多重复访问的松弛路线，加强只排除其中部分；两者都保留真正的整数可行路线。起点资源、客户覆盖、外部车辆选择、已有割和分支约束均不变。

恢复旧 LP 水平是性能策略，不是正确性要求。没有恢复时可以回滚并重求；不能把旧目标填进新 LP 结果，也不能把中断的定价当作“没有负列”。

时间分两层：

- 节点/阶段的硬预算沿用原始时钟，从未因回滚或重建重新计时。硬预算耗尽直接停止，动态层不派车。
- ng 试探软预算从当前检查点计时，并同时裁剪 LP 和 pricing 的单次时限。软预算耗尽且硬预算仍有剩余时，才允许回滚重求。重建、过滤和恢复同样消耗硬预算。

普通加强的基准时间来自先前的完整 CG 工作，恢复成功后计入实际恢复耗时。耗时因子是调度参数，不承诺比原版快，也不是新的节点求解时间上限。

## 7. 检查结果与风险

新测试文件为 `test/ng/ng_adaptive_test.cpp`。2026-12-03成熟池调用修复后，CPLEX/Gurobi Release合并专项均 **49/49通过**，包含A11的以下5项；最新时间、日志与失败记录统一见[验证报告第11.5节](../结果/DVRP性能主链对齐验证与速度结果.md#115-成熟池调用修复与双后端专项)：

- `memory`：独立 elementary 全集未被删、缩减确实放入某条周期路线、批量加强排除该周期、跨阶段拒绝和 revision 溢出。
- `recovery`：真实 CG 缩减、与独立全集 LP=30 对照、父子节点/兄弟调用不污染。
- `rollback`：零软预算确定性触发缩减/加强回滚，恢复被过滤路线的原 `RouteId`，重求而非复用闭合；硬停止和失败后重试。
- `matrix`：8 个小阶段、四弧分支、两种标签后端，64 次与独立全集 MIP 对照。
- `dynamic`：四弧×两后端的三事件闭环，实际距离 28；硬超时不执行阶段。

同次合并测试还包含枚举随机组的64个“枚举＋adaptive ng”联合配置，与独立全集 MIP 核对最优值；以及双向启发式前/后向×LIGHT/HEAVY四组软中断替换检查。它们是联合回归覆盖，不等于每个配置都实际触发了 ng 缩减，也不单独计作新增64项 CTest。

观察字段包括 `ngReductions`、`ngMemoryEntriesRemoved`、`ngRollbacks`、`ngRecoveryRounds`。已有 `ngAugmentations`、`ngMandatoryAugmentations` 和过滤列计数继续保留。开关开启但计数为零，不能称该实例用到了缩减或回滚。

历史独立测试与中途失败记录均保留，详细流水只在上述验证报告维护，不把修正后通过写成首次全部通过。

新增机制的Debug/ASAN与全量回归尚未统一验证。首轮四例30秒包开关筛查已记录于报告第11节，但不是A11独立消融；开关开启而触发计数为零时不能归因于A11。缩减可能降低支配成本，也可能造成恢复LP的额外轮次，不把机制接线完成写成性能已达标。
