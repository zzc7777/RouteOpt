# DVRP 跨阶段路线族定价隔离实验

> 2026-12-29 · 仅在研究副本实现 · [需求](../需求/DVRP跨阶段学习重构启发式定价隔离验证需求.md) · [结果与限制](../结果/DVRP跨阶段定价第18轮重构验证.md) · [运行入口](../../benchmark-reference/dvrp-history-v2/README.md)

## 一个学习决策

上一阶段可能已经搜过数千条路线。新顾客披露、车辆推进和承诺变化后，原路线值得保留的部分会变化。研究假设是网络可以从历史路线中找出值得继续局部定价的组合，减少当前阶段重复寻找有用列的工作。把一条候选及其在当前阶段可生成的局部变体称为一个路线族。网络只为候选路线评分。

例如旧路线为 1→2→3→6，1 已经完成或成为承诺点，8 刚披露。当前允许的起点 k 可以尝试 k→2→3→8→6。对选中路线，LP 重优化后可再试去掉 3 或换到另一可行起点。其余客户仍由主问题覆盖。路线始终在当前资源和对偶下审核，历史得分不能证明可行性或最优性。

相近工作包括 Liu 与 Yang 的[学习式预供列预印本](https://arxiv.org/abs/2610.21001)，该文也讨论在主问题外构造候选池，再用当前价格筛选。本文实验的问题是在动态执行后，利用上一阶段已搜索的路线，学习哪些组合值得在新的多起点问题中再定价。尚无首创性结论。

## 实际调用

1. [build18.py](../../benchmark-reference/dvrp-history-v2/src/build18.py) 校验 `output/history-memory-17/study.zip` 及其文件清单，在 `build/hp18r` 重建隔离内核。结合 [restore18.py](../../benchmark-reference/dvrp-history-v2/src/restore18.py) 恢复旧规则对照。只修改副本的实验钩子，不链接正在修改的生产源码。
2. 根节点成本阶段由 `MemoryExperiment::supply` 进入 [Rebuild18::supply](../../benchmark-reference/dvrp-history-v2/src/routes18.inc)。初始阶段、非单一新增请求、软盒稳定、非真实对偶、有分支、活动割或容量松弛等不满足条件的阶段或轮次跳过供列。正式对照都用上一阶段相同的冷启动记录，包含已执行方案、至多 2,000 条根快照列及其统计量。
3. `construct` 删去当前不可选客户，去掉重复访问，合并重复序列。在当前原仓和车辆专属外部起点尝试剩余路线及新客户的每个插入位置。检查容量、时间窗、返场和当前负检验数。每个序列和插入位置最多保留两个候选起点。
4. `learn` 调用 [net18.inc](../../benchmark-reference/dvrp-history-v2/src/net18.inc)。候选路线与它覆盖的客户行、外部车行构成二部图。两个注意力头汇聚竞争候选，再把每行的上下文发回路线，得到一个分数。宽度 16，输入 41 维。V 训练时将从 0 起算的 0–8 和 34–36 维标准化系数置零。M 使用全部特征。在线使用 CPU。车号和客户号只做连接索引。
5. `choose` 给已充分覆盖的行降低边际权重，取最多 160 条负列。相同分数还在 `induce` 中为旧客户间的每条弧提供最高支持分，每个有历史证据的起点保留至多三个后继。没有证据时保留该行。新客户、车辆起点和返场弧始终开放。该图只影响根节点 LIGHT 和 HEAVY。
6. 最多再做两次局部定价。对选中的种子尝试移除一位客户、在尚未插入时加入新客户、替换起点。按需版本 `priceNeighbors` 利用局部成本变化先筛，再逐条重算可行性和负检验数。每轮最多 160 条，经 ng 或分支兼容性检查后交给原 RMP。无进展即回到原流程。
7. 在首次无割成本 LP 获得完整定价闭合时，`closedTarget17` 通知 `unmask` 撤销搜索图。所有 EXACT 调用一直使用完整定价，原有割、分支、终止判据与调度规则保持不变。多起点约束仍由原求解器处理。

## 离线监督学习

[训练入口](../../benchmark-reference/dvrp-history-v2/src/fit18.py) 按 [母本划分](../../benchmark-reference/dvrp-history-v1/parents.csv) 拒绝混入非训练实例。同一静态实例的披露版本跟随母本。训练用 17 个训练母本的 265 个百客户快照，258 个有可区分目标。候选通过初始合格 LP 直接导出。录制阶段答案为 −1。训练标签来自训练母本**同一次阶段求解**的后续记录，不跨到下一次披露。

[终局标签](../../benchmark-reference/dvrp-history-v2/src/label18.py) 用首次无割成本 LP 闭合时的检验数赋予接近零的路线较高权重。[过程标签](../../benchmark-reference/dvrp-history-v2/src/trace18.py) 统计这些候选能排除哪些后续对偶。设第 t 轮加入列数为 mₜ，候选 r 的违反量为 max(0, −rcₜᵣ)。只取闭合前有加列且对偶有效的非软盒轮次，每轮在候选间按违反量分配权重，按 √mₜ 加权汇总。最终分布混合 80% 过程信息和 20% 终局信息，无过程信号时只用终局分布。损失同时比较全局和每个共享覆盖行内的候选分布。历史标签没有进入在线推理，也不能保证反事实上一定节约时间。

`path18.txt` 与 `neutral18.txt` 分别为 M 和 V，同随机种子 181229、同数据、同目标、同结构，各训练 18 个 epoch。各自的 .json 记录输入哈希、种子、环境和屏蔽列，训练程序内部记录的时间约为 24 秒一份，不含原始标签采集。训练依赖 Python、PyTorch 和 NumPy，正式回放不依赖 PyTorch。

从 src 目录重建开发证据时，需要本机 `build/hp17` 的输入、阶段标签和校验脚本。先执行 `python -B panels18.py pilot`，再按需执行下列命令。每批输出须使用新标签。

```powershell
$proj = (Resolve-Path ../../../..).Path
$lab = Join-Path $proj 'build/hp18-pilot'
python -B pilot18.py dev18 check18.json "$lab/checkarms.json" --repeat 2 --seed 181229
python -B report18.py dev18
python -B pilot18.py features train18.json E
python -B label18.py features
python -B trace18.py features
python -B fit18.py train "$lab/runs/features/trace.csv" "$lab/retrained.txt" --parents ../../dvrp-history-v1/parents.csv --labels "$proj/build/hp17/labels17" --device cuda --epochs 18 --holdout none --deterministic --objective benefit --mask-columns 0,1,2,3,4,5,6,7,8,34,35,36
```

该训练命令仅生成独立输出，不覆盖正式权重。当前工作机使用 PyTorch 2.6 和 CUDA，CPU 可用于逻辑检查。重建不同批次时不能要求墙钟时间逐位相同。

## 验证

- 旧版检查确认 158 份屏蔽答案输入一致，在两个共用训练状态做 10 组供列、图规模、LP 和目标核查。只证明这些检查项相符。
- 网络测试 7 项，合成的 768 个候选上 C++ 与 PyTorch 最大差约 1.2 × 10⁻⁷。在 5 个真实训练快照上，12,414 个候选的最大误差约 3.82 × 10⁻⁶，按需与原展开的 1,691 条供列日志一致。[细项](../../benchmark-reference/dvrp-history-v2/evidence/cpp18.json)
- [正式评测](../../benchmark-reference/dvrp-history-v2/src/full18.py) 支持先冻结再顺序录制和回放。模拟测试 10 项，包含防混入训练标签、暂停恢复、篡改检测、承诺重演和错误抑制。调用方式见[评测包](../../benchmark-reference/dvrp-history-v2/README.md)。
