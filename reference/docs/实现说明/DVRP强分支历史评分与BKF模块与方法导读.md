# DVRP 强分支、历史评分与 BKF 模块与方法导读

> 当前：rev11。早期实验按其原始配置解读，不作为本轮测速。
>
> 最后更新：2026-12-21

## rev8 对齐配置怎样选边

在 `aligned` 下显式选 `--branching arc-undirected-aggregate --branch-testing bkf` 并启用 ng 即可复现这条路径。通用 C++ 参数仍可单独设置。默认命令不主动打开试探。第 5 节的参数表适用于直接构造 `BranchTestingOptions`，不能用来解释这组实验的候选数。

1. [parseSolverArguments](../../../packages_dvrp/application/dvrp/src/configuration/src/solver_profile.cpp) 将 LP 的常规数量 M 和首轮数量 N 设为 60、100，启发式则为 3、4。只有一条胜出边时结束筛选。固定额度配置为 30、3、1，不启用 BKF 校准。阶段剩余时间、RMP 和标签上限继续生效。可从 `CONFIG` 的 `branch_*_population` 和 `branch_*_candidates` 区分 N 与 M。
2. [BranchTestingState::bestK](../../../packages_dvrp/application/dvrp/src/branching/src/branch_testing.cpp) 在有 N 的每个层级首次取 min(N, 可用数)，随后按历史估计 k。校准时分母用 N。根有 25 个 LP 候选就最多试 25 对，α 为 60 / 100，进入启发式后最多先试 4 对。候选数量与每个节点实际求完的对数分别记录。
3. [试探控制器](../../../packages_dvrp/application/dvrp/src/branch_and_price/src/branch_probe.cpp) 在阶段内建立私有试探会话。使用 [testNgArcPair](../../../packages_dvrp/application/dvrp/src/node/src/rmp_controller.cpp) 时，固定一份通过 Phase-I 的父池矩阵，加临时行统计每条路线对这条无向边的使用次数。先试禁用侧 RHS=0，再试使用侧 RHS=1，删除临时行并恢复 crossover。两侧完整才参与当层配对评分。临时模型不可对正式节点发出下界或列生成证明。
4. 启发式试探通过 `seedBranchProbePricing` 从同一个阶段复制分界、起点槽数、首轮状态及路线长度统计。父 LP 目标提供稳定化初值。阶段的已有整数方案重新校验后才能供稳定化使用。试探固定父行，单资源提案若超载则无法成为整数见证，正式求解仍修复容量。试探的临时列和标签不回写父会话。 LP 层完成后，仅把已撤销临时行的矩阵保存在私有会话内；启发式试探可复制行布局相容的子矩阵。仍从 Phase-I 重新验证，不复制试探基或下界。可查 `probe_matrix_clones` / `probe_matrix_fallbacks`。
5. `rankRouteOpt` 在已完成的两侧中识别不平衡的提升。较大提升与较小提升之比超过同层比值几何均值三倍时，以平衡候选的最大提升限制其较大侧。调整后的数值只用于排序和历史，报告保留原样本。正式节点沿用 [BpController](../../../packages_dvrp/application/dvrp/src/branch_and_price/src/bp_controller.cpp) 的有效下界优先规则，对齐策略在同界时给使用侧较小编号。无向边只聚合现有定义允许的端点，外部车辆仍按各自身份约束。

`BP_PROGRESS` 的 `probe_seconds` 含筛选、建模和评分。各层的 `probe_side_seconds` 仅含逐侧工作，三层计时不能再加到正式定价。候选试探遇到截止时，仅保留可验证的完整结果。实际搜索和超时状态见[同机结果](../结果/性能模式静态56例与RouteOpt同机对照.md)。

## rev10 试探矩阵如何复用候选边列号

[testNgArcPair](../../../packages_dvrp/application/dvrp/src/node/src/rmp_controller.cpp) 首次拿到固定的试探 LP 后，沿当前分支策略逐条投影路线，将每条边对应的“物理列号、出现次数”保存在**私有模型**里。比如同列有 3→5→3，无向边 {3,5} 的系数是 2，不是 1；按起点区分时，两辆外部车的同一连接也不能误合并。下一个候选直接取稀疏行，再按前述 0、1 两侧顺序试探。

索引构造计入时限；中断不发布半张表。只恢复临时试探行可以保留索引，真实模型变化调用 `invalidateResult` 时清空。它不跨正式子节点共享，不改变候选容差、评分、剪枝依据或解的物理核查。验证见[配对试探测试](../../../packages_dvrp/application/dvrp/test/branch_and_price/branch_probe_test.cpp)。

和原版的两个区别要分开看。[原版临时分支行](../../../packages/application/cvrp/src/main/include/call_branching.hpp)从禁用侧切到使用侧时，还把第 0 列系数设为 1。它是原版的大惩罚人工列；DVRP 是各等式有各自的人工变量，进入成本阶段后将它们固定为 0。不能把“第 0 列”搬到多起点试探里。若一侧没有取得有效目标，候选不能冒充已完成配对。另外，原版有[学习辅助的进一步试探](../../../packages/application/cvrp/src/l2b/include/t_l2b_predict_deeper_testing.hpp)，该流程没有纳入 DVRP。比较分支效果时应同时核对试探开始的父 LP、候选数、完成对数和选中的边，不由首分支不同反推评分公式有错。

## rev9 试探和正式子节点分别从哪些列开始

原版在割循环结束时还会调用一次清列。DVRP 的 [thinBranchSeeds](../../../packages_dvrp/application/dvrp/src/branch_and_price/src/branch_probe.cpp) 只处理从闭合父 LP 导出的路线编号，不修改父模型或删除阶段路线目录里的对象。适用条件是对齐调度、对齐列管理、聚合无向边。rev11 打开 A10 时也筛选，按起点和客户序列匹配父模型列。

- 输入是未扰动的有限 Cost LP、与其列顺序一致的路线编号。将全部检验数升序排列，取下标 `min(n−1, floor(0.67n))` 的值和容差中较大的作为门槛。只省去权重**恰为零**且检验数严格高于门槛的列。例：6 条路线的检验数为 0、0、1、2、3、7，门槛是 3。只有最后一条且其权重为 0 时才省去，微小非零权重仍保留。
- 试探在私有会话里映射一次编号，再筛选；`seed_before/seed_after` 记录这一步，后续仍按分支可行性过滤、按需加入初始化路线。它们不是最终每一侧 LP 的列数。正式分支时 BP 独立对父节点的可继承编号筛选，两个孩子从这一份编号集合出发，分别执行各自限制。
- 该方法不固定变量。省去的路线可以在后续定价重新生成；临时试探的 LP 解、列和对偶不传给正式节点。专项测试见 [branch_probe_test.cpp](../../../packages_dvrp/application/dvrp/test/branch_and_price/branch_probe_test.cpp)。

## 1. 解决什么问题

父节点列生成闭合后，往往有多个可以分支的分数对象。原流程选择最接近 0.5 的对象；A09 先参考历史，再花少量时间测试候选的两个子问题，选择预计更有利的对象。BKF（Best K Formula）只决定“测试几个候选”，不决定“哪个子节点可以删除”。功能默认关闭，不改变 RF／四种弧分支的约束和合法解集合。

对熟悉 Java／Python 的读者，可以把本模块理解为搜索器前面的一个有预算的选择策略：输入候选列表，输出其中一个候选；它不能替代正式求解器，也不持有正式树节点。分支仍由原 `makeChildren` 创建，两个子节点仍独立执行完整列生成。

## 2. 主流程与方法映射

```text
正式父节点 CG 闭合 → 原候选生成与整数恢复
  → 历史／接近 0.5 初筛
  → 固定列池 LP 测试 → 少量启发式 CG 测试 → 少量限时精确 CG 测试
  → 仅替换 selected → 原 makeChildren → 正式两个子节点
```

候选不足两个或软额度耗尽时不再进入后续测试。每一层只比较本层完成的双侧数值；未评分候选保留上一层相对顺序，不把超时、缺列或正人工量伪造成“大提升”。

| 方法／位置（相对 `packages_dvrp/application/dvrp/src`） | 作用 |
| --- | --- |
| [branch_testing.cpp](../../../packages_dvrp/application/dvrp/src/branching/src/branch_testing.cpp)：`screen`、`record`、`rank` | 无 solver 的初筛、历史累计与同层排序 |
| 同文件：`bestK`、`observeNode`、`observeTesting` | BKF 额度选择、真实节点提升与试探成本估计 |
| [branch_probe.cpp](../../../packages_dvrp/application/dvrp/src/branch_and_price/src/branch_probe.cpp)：`testBranchCandidates` | 私有试探会话、预算、三个测试层及整数见证交接 |
| [root_cg_controller.cpp](../../../packages_dvrp/application/dvrp/src/column_generation/src/root_cg_controller.cpp)：`Mode::HeuristicProbe` | 在将要进入 EXACT 时退出，不生成闭合证明 |
| [bp_controller.cpp](../../../packages_dvrp/application/dvrp/src/branch_and_price/src/bp_controller.cpp) | 接收候选和核查后的 UB；正式树界仍由原 CG 证明管理 |

### 2.1 历史初筛与双侧评分

设候选当前分数流量为 `x`，父 Cost LP 目标为 `z`，某侧完整试探目标为 `z_side`，原始提升为 `delta = z_side - z`。

- 历史按规范分支对象、层和 0／1 方向分别保存提升的和与次数。两侧必须在同一层都有历史，优先 Exact，其次 Heuristic，最后 LP；不混用一侧精确值和另一侧启发式值。
- 历史分数为 `mean_0 * x * mean_1 * (1-x)`，不是先除以分数距离的标准伪成本。初筛约一半名额给历史候选，余下给无双侧历史且最接近 0.5 的候选，名额不足时补齐。
- 本轮双侧分数为 `max(delta_0, eps) * max(delta_1, eps)`，较大者优先；仅完整双侧候选有分数。实现用对数和比较，`eps=1e-6`，避免乘积溢出和零值取对数。
- 历史保留零提升；`[-1e-6,0)` 夹为 0，明显负提升不写入历史。完整试探中的负提升可按上述评分下限排序，但不是正提升证据。割变化可能使真实子 LP 低于父 LP。
- 真实子节点 Cost CG 完整闭合也更新精确历史。历史初筛同分时按规范键，测试层同分时保持输入顺序，避免无关容器遍历顺序影响选择。

例如父目标为100，候选A的流量0.49、双侧固定池目标101/108，候选B的流量0.35、双侧目标104/104。原流程会偏向A；本轮同层得分分别为8和16，会偏向B。这只说明B在这次试探中更均衡，不说明正式子节点下界是104；缺失路线仍可能降低这些受限LP目标。

### 2.2 三个测试层

1. **固定池 LP**：通用路径每侧由同一父列快照重新建模，先 Phase-I，再 Cost Phase-II。rev11 聚合无向边的配对 LP 共用私有矩阵。不定价；只有零人工量、最优有限 Cost 目标才是完整样本。正人工量说明当前列池不足，不表示该子问题不可行。
2. **启发式 CG**：运行 LIGHT／HEAVY 供列，在准备进入 EXACT 时返回 `HeuristicProbeFinished`。这个状态只表示试探按设计结束；还须检查 Cost 和人工量，才能用于排序。
3. **限时精确 CG**：对齐路径沿用父配置的启发式供列再转 EXACT（默认候选尾数 1 时不额外试探），只有 `LpConverged` 的有限 Cost 快照才能评分。即使私有求解产生了有效证明，本接口也不把它交给正式搜索树。

两类 CG 试探均关闭新割分离、活动割退出、记忆缩减、列池 MIP、对偶平滑和安全消弧。它们继承父割与父 ng；精确试探可以在私有会话内加密 ng，但不回灌正式节点。

## 3. 输入、输出和状态所有权

输入必须来自同一已闭合父节点：阶段数据、分支上下文、候选、LP stamp／模型 revision、父列与 ng／割快照，以及当前已核查 UB、阶段硬剩余时间和已用试探时间。身份不一致会拒绝调用，不用旧快照猜测当前候选。

`BranchProbeReport` 输出选中的原候选、逐侧样本与消息、各层选定 k、耗时和资源统计，以及可选整数路线见证。没有正式树下界字段。`BpResult.branchProbes` 保存试探日志，`branchTesting` 保存阶段内统计，`branchTestingSeconds` 单列试探总耗时；`nodesSolved` 只计正式节点 CG，不含试探。

试探只共享 `const StageData`，相当于 Java 的只读实例对象；`StageSolveSession` 自有 solver 环境、模型、路线目录和定价工作区。父 ng／割以只读快照共享；任何新状态都留在私有会话。各候选、各侧都从相同父列种子开始，前一次试探生成的新列不会偷偷成为后一次或正式子节点的种子。模型先销毁，环境随后释放。

`BranchTestingState` 每次 BP `solve` 新建，规范键保留起点身份、端点类型、方向与聚合语义；不同阶段、不同分支策略不混用历史。没有跨动态阶段学习、跨实例缓存或正式节点 ID 消耗。

## 4. BKF 是经验成本模型

BKF 在候选数范围内选择使下式最小的整数 `k`：

\[
T(k)=(\omega+k)\int_0^1 kx^{k-1}2^{\beta/(\alpha x+1-\alpha)}\,dx.
\]

可以把 `omega` 理解为“一次真实节点求解相当于多少次试探”，把 `beta` 理解为按观察到的分支提升估计还需处理的难度。它们不是概率保证，也不是 LP 对偶界。

- 对齐路径有配置数量 N 时，校准比 `alpha = min(0.8, M/N)`。按原版 `updateBKFtime`，各层每节点取单侧平均试探时间，节点耗时取 CG 加另两层试探总时间的一半，再按节点平均。未试探的层沿用原单侧均值。`omega` 是两者之比，至少为 1。通用策略仍按候选对计。
- `beta = max((UB - 父LP目标 - f) / rBest, 0)`。这里 UB 和 LP 目标均只含可选路线成本，不含阶段固定成本；仅对有已核验 UB 且有闭合 Cost LP 的正式终止节点更新 `f=max(f,UB−LP目标)`。例如 LP 30 经枚举证优 40，记 10，而非使用提升后的节点界算 0。不可行、仅凭截止值剪枝、未闭合及私有试探不提供样本。`branch_bkf_f` 仅供排序诊断。
- `rBest` 来自真实子节点提升，经 `lift / (1-alpha/(k+1))` 校正，在深度／方向上取几何平均，再乘 0.72。零提升按小正数参与，明显负提升不更新提升估计，但真实闭合节点的耗时仍记录。
- 测试成本按实际**启动双侧尝试对**计数，包含未成功的尝试；未配对的单侧尾部耗时作为本层开销，不虚增对数。不是按配置候选上限，也不是只统计成功样本。
- 积分用原版 100 段 Simpson。第一次调用、缺 UB／提升／计时、非有限值、`beta>16` 等情况回到固定额度；`beta=0` 取 1。扫描超过 4096 个候选时也回退，避免数值策略自身失控。
- 仅 LP／启发式两层接 BKF，精确层保持固定小尾部。返回 k 不超过本层可用候选与配置上限；不足两个候选时无需继续两两比较。

预测不准可能浪费测试时间或选到较差分支，但不会因此剪去整数解。

## 5. C++ 开关、默认预算与停止规则

直接调用 C++ 可以使用以下通用配置。命令行入口还支持 `--branch-testing off|history|fixed|bkf`。

```cpp
using namespace RouteOpt::Application::DVRP;
BpOptions options(BranchStrategy::StartDirectedArc, PricingBackend::BucketGraph);
options.branchTesting.enabled = true;     // 默认 false
options.branchTesting.useHistory = true;  // 开启测试后的默认值
options.branchTesting.useBkf = true;
auto result = DVRP_BpController{}.solve(stage, options);
```

关闭 `enabled` 恢复原最近 0.5 选择；同时关闭 `useHistory` 和 `useBkf` 可比较固定额度试探；仅关闭 `useBkf` 可比较保留历史的固定额度版本。

| 配置字段（`options.branchTesting`） | 默认值与口径 |
| --- | --- |
| `lpCandidates / heuristicCandidates / exactCandidates` | 30／3／2 个候选，每个候选有两个方向 |
| `nodeSeconds / stageSeconds` | 每个正式节点至多 2 秒／整阶段累计 10 秒试探软额度 |
| `lpSeconds / heuristicSeconds / exactSeconds` | 每侧 0.1／0.25／0.5 秒 |
| `maxHeuristicIterations / maxExactIterations` | 20／100 次 LP 迭代，另取生产配置较小值 |
| `maxLabels` | 20000，另取生产定价上限较小值；不是整个阶段的累计标签总额 |

时间必须有限且非负，数量必须为正。每次测试还受阶段硬剩余时间约束；模型构造、求解、结果读取和销毁都耗用同一时钟。软额度用完保留已有顺序；阶段硬时间用完仍报告超时，动态层仍停止且不派车。这里是协作式预算，不承诺模型构造或系统调用在任意瞬间可抢占。

试探发现的 elementary 整数路线经覆盖、外部起点、容量、时间窗和分支约束核查后，可以改善阶段 UB。先保存见证再处理后续停止；有 UB 不等于完成求解，也不能覆盖超时状态。

## 6. 接近实际代码的伪代码

```python
history = new_stage_local_state(stage_id, strategy)
for parent in formal_tree:
    closed = solve_formal_node(parent)       # 原完整 CG 和证明检查
    selection = original_select(closed)
    if testing_enabled and needs_branch(selection):
        candidates = history.screen(selection, best_k("LP"))
        private = new_session(readonly_stage_data)
        for level in ["LP", "Heuristic", "Exact"]:
            if budget_exhausted() or len(candidates) < 2: break
            samples = []
            for candidate in retained_candidates(candidates, level):
                for side in [0, 1]:
                    sample, routes = probe(private, parent_columns, candidate, side, level)
                    preserve_independently_verified_UB(routes)  # 不是 sample.objective
                    history.record_if_valid(sample, parent_cost)
                    samples.append(sample)
            candidates = rank_complete_same_level_pairs(candidates, samples)
        selection.selected = candidates[0]
    create_original_two_children(selection)  # 不复用试探列、域或证明
```

伪代码省略身份校验和异常处理；预算不足时可能一个完整候选对也没有，此时依靠已有初筛／上一层顺序，不造分数。

## 7. 与原版 RouteOpt 的对应及限制

来源保留 GPL-3.0 声明。原版 `packages/branching/common/include/initial_screen.hpp` 提供历史初筛思路；`candidate_selector/include/candidate_testing.hpp` 提供 LP／启发式／精确三层测试；`bkf/src/helper_bkf.cpp::getRealTk`、`bkf_get_k.cpp`、`bkf_update.cpp` 提供积分、额度与提升估计。原调用方 `packages/application/cvrp/src/main/include/call_branching.hpp` 在父模型临时加删行和列；DVRP 改成私有模型，不照搬其可变状态访问方式。

本版未接入原 ML／L2B。rev8 只在对齐分支路径修正极端不平衡提升。仍未用 Boost 求根／积分上下界缩小搜索区间，也未维护枚举前后两套计时。候选数量、计时和缺样本回退以本版预算为准。

不增加车辆数分支、枚举、路线修复、跨阶段历史、模型克隆或多线程；不扩大原 RF／弧、ng／双向的兼容范围。分支候选和动态 v4 业务语义不变。开启本模块会增加建模和求解成本，不能预设它普遍提速。

## 8. 测试与性能证据

证据根目录：`build/a09-branch-selection-20261201/`；冻结基线是 `e89da20` 加 A01—A08 及此前割优化的脏工作区，不是 HEAD 单独版本。621个冻结源码与已验证A08一致；本轮627个DVRP文件快照在验证期间未变。

### 8.1 实际验证

| 构建／测试 | 本轮结果 |
| --- | --- |
| 全功能 Release | 358/358（原347项＋新增11项），364.51秒 |
| Debug 新专项 | 11/11 |
| 默认无 solver | 39/39（包含新增4项纯评分） |
| 独立无 solver 算法配置 | 新专项4/4 |
| MSVC ASAN，CPLEX链接应用 | 新专项11/11；不覆盖闭源CPLEX内部 |
| `BUILD_TESTING=OFF` 生产程序 | 独立构建及 `--help` 通过 |

`validation-01`首次ASAN配置漏开 `DVRP_BUILD_BRANCHING_TESTS=ON`，报测试工程不存在。保留失败账本；`validation-02`仅补跑ASAN和生产等剩余检查，未改生产源码。`validation-final.json`按真实命令、退出码及快照合并，最终状态passed，不把缺目标记为算法测试通过。

新增专项含：72组独立高分辨积分对照；556次BP／全集MIP对照（另3次预期中断），其中40批×12配置＝480次，种子20261209，40批含35随机阶段及5个固定分数例；30次直接试探审计、172次独立LP审计。Release的7个应用专项合计4474个侧样本，其中4328完成、146未完成；这是侧数，不是候选对数。582次见证核查可重复同一解，不宣称582个独立解。8条动态轨迹24阶段完成，另有2次试探后注入TimeLimit验证有／无见证均不派车。Debug和ASAN重跑不重复累计覆盖量。

验证覆盖父节点ID为1/2、起点与客户同数字ID、兄弟顺序、ng与Node/Arc割、正人工池、陈旧revision拒收、零时间／标签／目录额度及迭代上限后恢复。BKF确在真实试探＋实际子CG数据校准的直测中改变过k；不能据此声称所有BP树都会触发。随机批次均可行；未专门注入CPLEX内部故障、系统分配失败或保存见证瞬间的硬截止，动态超时测试也不是CPLEX真实带解超时证据。

可重跑的专项命令（现有完整构建配置）：

```powershell
cmake --build build/a01-incumbent-20261129/compile --config Release --target dvrp_branch_testing_test dvrp_branch_probe_test -j 6
ctest --test-dir build/a01-incumbent-20261129/compile -C Release -R '^dvrp_branch_(testing|probe)_' --output-on-failure
```

完整配置、每条原生命令、工具版本及日志hash在验证账本；本轮未重跑全Debug／全ASAN、原版C204/R204长回归或55例性能，不冒用历史结果。

### 8.2 代表性能对照

冻结A08／当前关闭／仅历史／固定额度强分支／BKF，六例五配置串行，每组单次，共30次；25最优、5超时，30份整数方案独立核查通过，共同完成目标没有冲突。每次内部29秒、外部30秒、6GiB，CPLEX单线程、不用已知上界。定价为起点专属有向弧、双向桶图＋ng8＋分层供列，整树RCC/Node Rank-1；A02开启、lm配额16，A03开启；A04/A05/A06关闭、A08缩减关闭。试探计入同一预算；不是本轮重测原版RouteOpt。

下表为程序计时秒数（含试探），不是进程启动墙钟；各组只有一次，不作为普遍加速结论：

| 输入 | 冻结A08 | 当前关闭 | 仅历史 | 历史＋固定额度试探 | 历史＋BKF试探 |
| --- | ---: | ---: | ---: | ---: | ---: |
| C101，100客户 | 1.159 | 1.103 | 1.110 | 1.114 | 1.148 |
| C201，100客户 | 12.044 | 11.625 | 10.758 | 11.461 | 11.189 |
| R101，100客户 | 2.068 | 2.062 | 2.051 | 2.882 | 2.889 |
| RC101，前20客户 | 0.293 | 0.293 | 0.295 | 0.290 | 0.290 |
| RC101，100客户 | 超时 | 超时 | 超时 | 超时 | 超时 |
| RC101前20客户＋3外部起点 | 15.593 | 15.761 | 11.790 | 13.773 | 12.129 |

- C101、C201和RC101/20都在根完成，没有触发分支测试；CG轮次和标签工作完全一致，计时波动不计作A09收益。
- R101由13个正式节点降至3个，但约2秒试探使总时间由2.06增至2.89秒；不能仅凭缩树宣称提速。
- 多起点例目标均为401。关闭版311节点，历史版213节点，固定版71节点，BKF版83节点；BKF比关闭版约快23%，但仅历史版更快。BKF真实调用81次、改变k共71次（LP41、启发式30）；精确层固定版80/80、BKF版112/112侧完成，证明生产实验确实用到了多层试探。各组首个整数见证均约0.004秒，不能说收益来自更早获得首解。
- RC101/100五组均保留UB3677.5。关闭／历史／固定／BKF的LB分别约1613.668／1614.004／1611.757／1613.266；固定和BKF用去约10秒试探，未完成时处理节点更少不表示更快。无目标或有效界冲突不等于超时实例已证最优。

多起点例的试探工作必须与正式工作一起看：

| 配置 | 正式CG／pricing／标签 | 额外试探秒数 | 试探CG／pricing／标签 |
| --- | --- | ---: | --- |
| 关闭 | 3257／2768／1614733 | 0 | 0／0／0 |
| 仅历史 | 2415／2061／1219509 | 0.002 | 0／0／0 |
| 固定试探 | 741／627／383604 | 10.005 | 1146／826／495069 |
| BKF试探 | 844／722／435123 | 8.171 | 1301／945／535719 |

全批固定／BKF分别创建与释放1554／1174个试探模型、27／49个私有环境，计数配对；试探侧样本共2728个，2698完成、30未完成。中断或失败样本保留，不把缺失分数冒充证明。时间软额度可能因协作式检查和模型析构略超，已计入阶段硬时钟。

性能完整输入、命令、源码与可执行文件hash、上下界、首见证、峰值内存和分项计数在 `performance-01/manifest.json`、`summary.json`、`summary.md` 与逐例日志。重跑入口（新目录；审计不重新求解）：

```powershell
python build/a09-branch-selection-20261201/run_performance.py performance-02
python build/a09-branch-selection-20261201/run_performance.py performance-01 --audit --write-audit
```

最终离线审计 `performance-01/audit-20261201T090426345789Z.json` 通过；627当前DVRP源码、4193受保护文件（原版2507）及785冻结项一致。原版、Java、实例、研究稿及此前未提交工作保留，本轮未commit/push。

**交付结论：A09机制已经接通且有小规模独立正确性证据，但不能保证试探收益覆盖开销。** 保持默认关闭；下一步先审阅本轮收益与退化，再决定冻结平台进入混合割／跨阶段信息研究，或单独确认固定快照的分支成本诊断。不自动调大额度、开启其它组件或启动全量实验。
