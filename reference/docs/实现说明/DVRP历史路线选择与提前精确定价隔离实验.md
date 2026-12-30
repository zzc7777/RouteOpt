# DVRP 历史路线选择与提前精确定价隔离实验

> 2026-12-29 · 第 19 轮 · 仅用于固定状态回放

[需求边界](../需求/DVRP跨阶段学习重构启发式定价隔离验证需求.md) · [结果](../结果/DVRP跨阶段定价第19轮验证.md) · [评测和数据](../../benchmark-reference/dvrp-history-v3/README.md) · [第 18 轮路线族导读](DVRP跨阶段路线族定价隔离实验.md)

研究问题是一次新披露之后，能否先判断哪些上一阶段的路线值得继续搜索。历史池可能含有大量只有起点或插入位置不同的路线。FU 在展开前为每个旧客户序列打一次分，让有限的局部定价机会投向网络认为有用的序列。FQ 保留另一种做法，先构造具体的起点和插入位置，再给每种改法打分。

## 隔离入口和状态

- [run_full19.ps1](../../benchmark-reference/dvrp-history-v3/run_full19.ps1) 调用 [confirm19.py](../../benchmark-reference/dvrp-history-v3/src/confirm19.py)，用 [full18.py](../../benchmark-reference/dvrp-history-v2/src/full18.py) 的 Batch 录制原政策、检查承诺推进与路线、固定每一阶段的输入，按[配置](../../benchmark-reference/dvrp-history-v3/src/arms19.json)串行回放。当前输入相同，比较的是所需的求解工作量。各方法独立运行整日后的车辆轨迹没有在本批测量。
- [build19.py](../../benchmark-reference/dvrp-history-v3/src/build19.py) 的 source 核对第 17 轮归档和第 18 轮基线，patches 只在副本接入选择与定价顺序，install 写入 build/hp19。实际生成的控制器在 build/hp19/x/frozen/application/dvrp/src/column_generation/src/root_cg_controller.cpp。生产 packages_dvrp 没有接入这些实验。
- 上阶段输入是已披露的方案、至多 2,000 条历史池列及其支持、检验数和对偶。当前输入包括仍可优化的客户、各车辆可用起点与资源、本次新客户和真实 LP 对偶。每个回放进程只获得当前快照。评分器没有下一次披露的信息。

## 从一条旧路线到本阶段的新列

假设上阶段备选为 2 → 3 → 6，客户 2 已经进入承诺任务，新订单 8 刚披露。当前能用两个起点 k 和 h。以下为说明流程的假设数据。

1. **投影。** 在根节点初始真实成本 LP 上，控制器调用 supply。排除初始时刻、无合适历史、非单次披露、软盒、容量松弛、割或分支对偶等情形。[construct 基础代码](../../benchmark-reference/dvrp-history-v2/src/routes18.inc)及[本轮补丁](../../benchmark-reference/dvrp-history-v3/src/build19.py)把旧路线投影为 3 → 6。相同剩余顺序的路线合并，保留支持信息。
2. **取代表。** 当前可行的 k → 3 → 6 和 h → 3 → 6 的检验数若分别为 −5、−2，取前者。只有不插新客户时已可行且为负的序列能成为 FU 代表。这节约了枚举开销，也可能漏掉只有插入 8 后才值得尝试的路线。
3. **网络选种子。** learn 把每个代表与其覆盖的客户行、专属外部车辆行关联。使用[两头图注意力网络](../../benchmark-reference/dvrp-history-v2/src/net18.inc)和[训练权重](../../benchmark-reference/dvrp-history-v3/src/ancestor19.txt)打分。41 个输入包含历史支持、当前检验数、容量与时间余量，还包括到新客户的最短和最长距离、时间窗重叠。choose 逐步降低重复覆盖行的边际权重，首批最多选择 min(160, 2n) 条，n 为当前待优化客户数。FH 用历史计划、原 LP 支持、紧列、同起点及当前检验数排序，FL 仅用当前负检验数和覆盖分散度。首批名额与后续扩展机会相同。
4. **启发式图和局部定价。** induce 用每条旧弧在全部代表中的最高分设置有历史证据的旧客户行，最多保留三个旧后继。没有证据的行完整保留，新客户、起点与返场始终开放。该限制只影响 LIGHT 与 HEAVY。若选中 k → 3 → 6，重优化后 priceNeighbors 可尝试 h → 3 → 6、k → 6 或 k → 3 → 8 → 6 等。最多两轮扩展，每轮最多 160 条。当前资源、客户唯一性、起点、当前对偶下的真实检验数和 ng 兼容性均在进入主问题前复核。无法加列时转入原定价流程。
5. **提前询问完整定价。** [Shift19::decide](../../benchmark-reference/dvrp-history-v3/src/shift19.inc) 在真实 LP 上决定是否先尝试 EXACT。FU 与 FH 至少经过选代表和一次扩展尝试，FQ 与 FC 经过第一批。具体动作版本使用候选数 ≤800，代表版本使用各代表 min(2, 可用起点数) × (序列长度 + 2) 的和 ≤800。该数量只是工作量估计。最多连续试三次，单次产生至少 250 个候选也会停止提前尝试。发现负列仍需按原程序核验、加列、重优化。必要时恢复原分层搜索。首次完整闭合撤销图限制。
6. **之后的重定价。** 只有第一次真实闭合已完成、该段完整成本定价调用为 1 至 3 次且合计候选不超过 250，later 才允许合格的割后或子节点 LP 在启发式之前尝试完整定价。这里不加入历史列，排除试探和 ng 恢复。FG 在旧规则上只加此安排。提前调用与后续重定价是规则，不能将其收益直接算到网络上。
7. **终止。** 对完整定价结果的原校验、上下界、分支和调度规则保持不变。排序和历史图均不能给出无负列证明。日志 rebuild.csv 记录候选及供列，shift19.csv 与 later19.csv 分别记录两种提前调用。

## 标签、训练与核对

[聚合程序](../../benchmark-reference/dvrp-history-v3/src/parentlabels19.py)只读 17 个训练母本的 265 个快照。用第 18 轮[同一阶段内的过程和终局标签](../../benchmark-reference/dvrp-history-v2/src/trace18.py)，删除动作中的新客户，忽略其起点，按剩余顺序对标签质量求和。共 1,041,975 个具体动作对应 135,950 个可打分代表，256 个快照有可区分的目标。非空快照平均保留 94.98% 的原始标签质量。此统计不能解释为节时或最优列召回率。当前阶段后续对偶只用于离线监督，正式输入不带答案。

[训练记录](../../benchmark-reference/dvrp-history-v3/src/ancestor19.txt.json)使用监督学习，种子 181229，PyTorch 2.6、CUDA，18 轮约 8.54 秒，不含特征及标签采集。以下命令从项目根目录运行，要求旧的 build/hp17 环境和已经从本地第 18 轮归档恢复的 runs/features1。重训结果另存，不覆盖冻结模型。

~~~powershell
$src = '.\reference\benchmark-reference\dvrp-history-v3\src'
$old = '.\reference\benchmark-reference\dvrp-history-v2\src'
$env:DP19_OUT = (Join-Path (Get-Location) 'build\hp19-pilot')
python -B "$src\parentlabels19.py" export
python -B "$src\parentlabels19.py" '.\build\hp18-pilot\runs\features1'
python -B "$old\fit18.py" train "$env:DP19_OUT\runs\ancestor\families.csv" "$env:DP19_OUT\retrained.txt" --parents '.\reference\benchmark-reference\dvrp-history-v1\parents.csv' --labels '.\build\hp17\labels17' --device cuda --epochs 18 --holdout none --deterministic --objective benefit
~~~

[控制器接入检查](../../benchmark-reference/dvrp-history-v3/src/test19.py)核对作用范围和完整定价路径。[网络一致性](../../benchmark-reference/dvrp-history-v3/evidence/parity19.json)覆盖五个训练状态的 1,950 个打分对象，C++ 与 PyTorch 结果最大绝对误差约 1.91 × 10⁻⁶。早期尝试过单独学习切换时机，162 个训练配对中，按母本留一仅用于小型决策网络。其累计值 3.0557 秒与简单计数规则 3.0632 秒接近，未在正式方法中使用。[训练诊断](../../benchmark-reference/dvrp-history-v3/src/fit19.json)

## 显式历史特征消融

[features19.py](../../benchmark-reference/dvrp-history-v3/src/features19.py)只允许已用的 45 个开发状态。两组对照分别为先选序列的 FU 与 FX、直接选择改法的 FM 与 FQ。FX、FQ 的特征标准化中将第 0–8、34–36 维的缩放值设为零并重新训练。它们仍使用上一阶段产生的序列和当前覆盖关系。保留了当前起点、客户、资源、对偶及新客户信息。训练输入、标签、母本、网络结构、初始化种子和训练超参数逐一核对。两组均在 41 维输入上做单种子监督训练。具体改法组使用第 18 轮已有的 path18 与 neutral18，序列组使用 ancestor19 与本轮重训的 [without19](../../benchmark-reference/dvrp-history-v3/src/without19.txt.json)。

复现序列组时，在上述训练命令末尾追加 --mask-columns "0,1,2,3,4,5,6,7,8,34,35,36"，输出改为一个新的文件名。用当前冻结模型检查四个模型的标签及特征设置可运行下列命令。将 check 改为 run 会在空的批次目录重跑两组开发回放，共 450 次。此命令不触发正式评测。

~~~powershell
python -B .\reference\benchmark-reference\dvrp-history-v3\src\features19.py check
~~~
[跨披露复核](../../benchmark-reference/dvrp-history-v3/src/versions19.py)从同母本较早的三个披露版本各取中间状态，在同一程序中加入 A、FG、FH 和 FC。运行 check 只校验输入划分及训练配置，run 会在新的 versions19 批次下启动 288 次配对回放。选取依据是存档的事件顺序，不以求解时间或算法输赢为条件。
