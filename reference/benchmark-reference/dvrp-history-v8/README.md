# 第 25 轮 · 上期列编辑定价

本目录是独立的研究副本。在项目根目录运行。生产求解器不读取这里的实验参数。

- [需求](../../docs/需求/DVRP上期列编辑定价验证需求.md)
- [机制与文献](../../docs/实现说明/DVRP上期列编辑启发式定价.md)
- [独立检验](../../docs/结果/DVRP跨阶段定价第25轮独立测试.md)
- [验证记录](../../docs/结果/DVRP跨阶段定价第25轮列编辑验证.md)

## 数据与时间

母本划分沿用 v1。监督数据来自第 22 轮训练区的 505 个已核实快照和对应根 LP 价格轨迹。按静态母本把 17 个拟合母本和 6 个内部验证母本分开，后者用于选择训练轮数和检查监督、候选排序与离线时延估计。不同披露版本不会跨组。6 个常规和 2 个扩展开发母本只用于设计选择。部分 Solomon 母本共享布局，因此开发结果不能证明跨布局泛化。

每份固定输入来自原求解器独立推进到该时刻时可见的状态。所有方法收到相同输入。以正时刻完整 BP 加历史交接为一次耗时，证优时截在 45 秒，未证优记满 45 秒。初始求解、程序启动、模型加载及离线训练另计。对同一批输入先累计秒数再求节时率。不将候选覆盖率、单独启发式时间或自主推进时的里程差当作主结果。

## 入口

在 Windows PowerShell 中运行。沿用前期隔离内核的构建环境，要求可用的 CMake、MSVC、CPLEX、Python 3.11 或更高版本和 psutil。训练及离线推理核查需 NumPy，训练另需 PyTorch。默认在有 CUDA 的环境训练，可传入 `--device cpu`。脚本固定在项目的 `build/hp25-core` 编译，在 `build/hp25` 存放开发数据。研究者的原始工作区、v6、v7 和旧结果目录不作写入。

```powershell
$exp = 'reference/benchmark-reference/dvrp-history-v8'
python -B -X utf8 "$exp/test25.py" -v
python -B -X utf8 "$exp/build25.py"
python -B -X utf8 "$exp/coverage25.py"
python -B -X utf8 "$exp/holdout25.py" preflight
```

`build25.py` 先比对旧内核的内容摘要。重建程序会生成新的可执行文件。不要在跑批期间重建。准备模型或开发批次时用尚未占用的新名称。开发脚本只接受预设的开发数据，不开封外测。

```powershell
# 示例训练，在含 PyTorch 的环境执行
python -B -X utf8 "$exp/train25.py" example --target path --graph --balanced --twin

# 按母本和事件位置取样，按批次轮换方法，第二遍反向运行
python -B -X utf8 "$exp/run25.py" example14 --rep 14 --count 6 --passes 2 --methods A R5b4p4T N5b4p4T_example
python -B -X utf8 "$exp/audit25.py" example14

# 用小规模追踪核实来源、检验数和网络实现，不用追踪耗时计算节时
python -B -X utf8 "$exp/run25.py" exampletrace --kind trace --methods A R5b4p4T N5b4p4T_example
python -B -X utf8 "$exp/policy_check25.py" exampletrace N5b4p4T_example
python -B -X utf8 "$exp/audit25.py" exampletrace
python -B -X utf8 "$exp/controls25.py" examplecheck --candidate N5b4p4T_example
```

每个开发批次先保存计划、代码、可执行文件和权重摘要。原始日志、汇总、失败和输入均有记录。`audit25.py` 只读复核旧版凭据，不执行归档程序。相同参数重启未完成的开发批次会先检查已完成凭据。不同代码或配置需要另开批次。要暂停开发求解，在 `build/hp25` 创建 `STOP` 文件，当前子进程结束后不再开下一任务。恢复前移走自己创建的标志文件。

## 方法代号

`A` 为原算法。`R` 和 `N` 分别使用历史规则与神经网络，在同样的可行编辑、预算、当前检验数过滤和入模顺序下比较。默认规则考虑上期检验数与权重、插入增距、换车和历史频次。模型名写在下划线后。

以 `N5b4p4T_example` 为例，`5` 限制从同一客户或外部起点开放的不同后继数，整条候选一起验收。改成 `0` 即完全禁用后续历史搜索限制。`b4` 每轮最多加入 $\min(160,4n+4)$ 条当前负列，$n$ 为本阶段待规划客户数，`b0` 禁用直接供列。`p4` 可在根 LP 启动常规定价前重复检验最多四次。反序重测由命令行 `--passes 2` 单独控制。

| 可选标记 | 要回答的问题 |
|---|---|
| E、F | E 在历史定价用完后先调用一次原始完整定价。F 先供一轮，剩余名额留到无割根节点在未扰动价格下准备精确定价时再试。提交新负列即返回主问题重新求解。历史未找到列时继续完整定价 |
| C、Z、G | C 让直接提交和启发式扩展共享同一批整条修复，Z 将已有修复的重叠结构沿用到普通子节点启发式定价，G 同时使用 C 和 Z。分支试探与精确定价不读取限制 |
| X | 先提名若干整条修复，再按当前价格直接求同起点、有序子序列中的低检验数路线。每条提名每轮至多新增一条，起点和顺序均可追溯 |
| H | 由含新客的候选补齐整份历史计划，允许用同一批旧列填补空缺。仅测试可行上界，需重新验证 |
| O | 确实加入修复列后，如果当前主问题的真实价格在所有准备好的直接修复上都不再产生负列，尝试一次原完整定价。仍有遗漏则走常规流程 |
| -trim、-reserve、-relay | 分别测试清理初期新增的非基正检验数列、在普通子节点重验未用修复、同时进行两项。-bank 在子节点无修复负列时先尝试完整定价，-plain 仅测调整子节点调用顺序 |
| P | 只投影旧列，不插入新客，保留原生后续定价 |
| V | 每次报价用真实负检验数绝对值除以路线名次平方根，重新比较候选 |
| Q | 优先保留约五分之一的含新客名额，其余互补 |
| T | 相同有序序列尝试另一可行车辆起点 |
| S | 用当前可见客户的最大车场距离校准成本特征，物理距离和检验数不变 |
| I | 另外验证上期计划最便宜插入的完整本期可行解，仅更新可行上界。R0b0p1I 单独测这一步 |
| K | 用首轮已提交且含新客的一条修复列作为起点，保留旧计划的其余顺序并补齐覆盖，与直接插入共同比较。可行解仍由原验证器独立重验 |
| B、M | 首个 LP 前的初始列对照。B 用修复计划和可行编辑建立初始主问题，M 同时保留默认单客与空返列。这批不计为负列，B、M 和 I、K 互斥 |
| Y、J | 从第二次起允许用两条先前选出的完整修复作接续。Y 只用正向，J 也允许第二段反转。在这里首个数字为 0，后续三级定价不变 |
| L | 允许释放一名旧客再接入新客，每条母列至多保留一条含新客编辑 |
| W、U、D | 由每位客户及每辆外车分别提名排名靠前的整条候选，首个数字改为每行名额。W 只限制后续拼接，U 使用同一个提名并集直接供列和拼接，D 仅供列 |

这些标记用于互相区分的对照，不能把所有标记合称一个 AI 方法。完整 EXACT 对所有方法一致。没有上一阶段列池时增强部分退出。

## 训练目标

`tight` 按训练阶段根 LP 闭合时的真实检验数生成软标签。`path` 另加入当前阶段从首次有效成本对偶到首次精确定价为止的非软盒价格信息，比较不同轮次哪些编辑能产生负列。训练用这些价格，在线只看当时的已披露状态。默认网络对整组修复候选做一次注意力汇聚。`--graph` 在整条候选与客户、外车约束之间传递消息。`--balanced` 让各个有候选的约束行参与分配监督权重。`--conditional` 将比较范围限制为同一约束行的替代列。

`--target residual` 保留终局紧度，另一半监督改用未加割根节点调用精确定价时的真实价格。`--target support` 则用记录到的终局根 LP 正权重。两种替代目标均只利用训练母本的轨迹，不会预测或替代本期精确定价结果。

训练时可用 `--twin --family --target path` 对同一旧客顺序不同接续方案增加组内比较。该设置沿用同一网络和推理接口。该组与仅在约束行内比较的 `--conditional` 不同时启用。

### 以当前阶段的修复任务为训练目标

`bankteach25.py build` 在固定的 505 份训练输入上解小型 LP。每份用全部真实修复、可行单客与空返列组成。只用于生成训练标签，依赖 SciPy。通过 SHA 核验编辑次序，训练接口只读取两列单精度数，即入解权重和相应对偶下的检验数。`bankmiss25.py build` 另对先前学习策略没选入、会造成受限目标差距的备选给予监督。初始短名单按 $n+4$、$4n+4$ 两种名额，各自封顶 160。先在完整修复集可表示的旧计划上补齐已有列。前者可用 `--target bank`，后者用 `--target miss`。和已有的 `grow2` 一样，两者均加 `--twin --graph --balanced`，不改推理接口。

```powershell
python -B -X utf8 "$exp/bankteach25.py" selfcheck
python -B -X utf8 "$exp/bankteach25.py" build
python -B -X utf8 "$exp/bankmiss25.py" build
# 下面的训练使用已配置 PyTorch 的解释器以及未占用的新名称
python -B -X utf8 "$exp/train25.py" exbank --twin --graph --balanced --target bank
python -B -X utf8 "$exp/train25.py" exmiss --twin --graph --balanced --target miss
python -B -X utf8 "$exp/bankteach25.py" score exbank exmiss --budget 1
python -B -X utf8 "$exp/subseq25.py"
```

离线分数用于解释原因。已有历史的原轨迹价格、受限 LP 目标差、支持集覆盖、子序列命中数都不能换算成节时率。上述训练依赖本机前期已核实的 `grow2` 批次和训练快照。

## 额外的验证数据

```powershell
# 新披露版本，按原求解器实际到达的位置记录
python -B -X utf8 "$exp/panel25.py" capture new18 --rep 18
python -B -X utf8 "$exp/panel25.py" check new18

# NDS 原始张量转换要使用含 PyTorch 的 Python
python -B -X utf8 "$exp/nds25.py" prepare-valid
python -B -X utf8 "$exp/nds25.py" capture-valid
python -B -X utf8 "$exp/nds25.py" run-valid --name sample --candidate N0b4p4TS_grow2 --count 10 --passes 2
python -B -X utf8 "$exp/nds25.py" verify-valid --name sample
python -B -X utf8 "$exp/witness25.py" new18 nds-valid
python -B -X utf8 "$exp/bundle25.py" new18 nds-valid training --parents
```

`new18` 固定输入从 8 个既有验证母本的第 18 个披露版本截取。`panel25.py run new18 --name ... --count 0` 使用全部已到达正时刻，包括停止轨迹的末状态。非零计数按各自已到达阶段等分取中点。

NDS 的 100 客户静态布局来自[论文](https://openreview.net/forum?id=bCmEP1Ltwq)配套的[固定版本](https://github.com/ahottung/NDS/blob/ca374200f70f1954ec82348d6c4e92ad4aff3168/configs/eval/vrptw_100.yaml)。只下载输入张量并核验 Git 对象编号、文件大小和结构。用 `weights_only=True` 从 CPU 读取。按[原数据生成器](https://github.com/ahottung/NDS/blob/ca374200f70f1954ec82348d6c4e92ad4aff3168/src/generator_vrptw.py)的千分之一单位还原坐标和时间，以项目 `event_v1` 生成新披露序列。所得动态版本和本文成绩来自本项目。验证按原始次序等分取 8 个中心下标。测试使用不同随机种子文件按相同方法取 24 个，禁止替换。NDS 非零计数按各自计划事件的等分中点取样，未到达位置不向前替补。外测必须使用 `--count 0`，即所有可到达事件，正反序各一遍。冷轨迹完成率和完整输入覆盖另列。测试锁定后若有缺失不能把部分还原成完整一日。

## 复核历史证据

```powershell
python -B -X utf8 "$exp/audit25.py" pulses13 pulses14 --compare24
python -B -X utf8 "$exp/rankcheck25.py" --mixes edit1 path1
python -B -X utf8 "$exp/audit25.py" direct13 direct14 --compare24
python -B -X utf8 "$exp/rankcheck25.py" --congested --budget 2 grow2 family1
```

这些命令要求保留本机最初批次的原始日志、模型与导出缓存。排序核查只看训练区内部保留组，比较同样候选的排序与配额，不能代替计时。

## 扩展验证的入口

```powershell
# 只读复核旧的 100 客户开发母本。它们源于 GH 的 200 和 800 客户数据，开发时已经用过。
python -B -X utf8 "$exp/legacy25.py" inspect 800
python -B -X utf8 "$exp/legacy25.py" capture 800
python -B -X utf8 "$exp/legacy25.py" check 800
python -B -X utf8 "$exp/legacy25.py" run 800 --name comparison800 --count 12 --passes 2 --methods A R0b4p4P R0b4p4T N0b4p4T_grow2
python -B -X utf8 "$exp/legacy25.py" verify 800 --name comparison800

# 合成布局，同样的固定状态计时。先完成 NDS 验证输入和旧数据排重。
python -B -X utf8 "$exp/nds25.py" prepare-valid --data layout
python -B -X utf8 "$exp/nds25.py" capture-valid --data layout
python -B -X utf8 "$exp/nds25.py" run-valid --data layout --name sample --candidate N0b4p4T_grow2 --count 10 --passes 2
python -B -X utf8 "$exp/nds25.py" verify-valid --data layout --name sample

# 录制轨迹的计时分解与学习增益诊断自测
python -B -X utf8 "$exp/stagecost25.py" --all --summary
python -B -X utf8 "$exp/screen25.py"
```

旧 GH 的另一组用 `200` 替代 `800`，并换一个批次名称。两组均用此前固定的客户下标和披露种子，先核对原始母本与动态文件的摘要。跨分支重建需要保留早期原始数据。所有验证面板都可以先按事件位置等分抽样。正式计分另用未打开的面板，验证成绩不能代替外测。

### 合成布局的来源

`layout25.py` 参考 RL4CO 固定版本中的[空间分布](https://github.com/ai4co/rl4co/blob/dbd18e7a06ef9c8e35f54ab93adf6136ceeffad0/rl4co/envs/common/distribution_utils.py#L6-L106)及[时间窗端点采样](https://github.com/ai4co/rl4co/blob/dbd18e7a06ef9c8e35f54ab93adf6136ceeffad0/rl4co/envs/routing/cvrptw/generator.py#L45-L130)。以下是项目自己生成的动态分布，不能引用为 RL4CO 官方实例。

100 个客户分为均匀 R、三簇 C、半均匀半单簇 RC 三种布局。簇中心各维范围为 0.2 至 0.8，标准差 0.07。坐标放大到 150 的整数网格。车场在中心，时域 480，容量 50，需求 1 至 9，服务时间分别取 10 与 30。时间窗从单客可达的整数区间中无放回抽取两个端点。动态化使用本项目 event_v1。验证每组 1 个，外测每组 4 个，每个母本独立生成。种子由数据组、布局类型、服务时间、组内下标共同确定，不替换超时实例。验证和外测的布局与坐标需通过排重。

`screen25.py` 在整批非学习方案中选择合计用时最少的一个作为补充对照，逐一给出方法间的绝对节秒、失去证明数、反序复测、按母本统计及逐一去掉母本的敏感性。比较对象在整批上固定，不能针对每个状态挑最快算法。

## 后续诊断与运行

当前验证针对两个问题。一是旧列池里哪些修改对本期有用，二是在相同的可行修改和预算下，神经网络额外省了多少时间。只有在留出的不同母本上按完整阶段计时，才能评价外推性能。

- `M` 先用真实上期计划截尾并插入新客，保留可行单客列与空返列。首批额外编辑在第一次 LP 之前加入，不能称为当前负列。后续报价要通过原模型的检验数检查。
- 最后一个 `R` 表示共用有限次根定价预算，历史编辑用完或没有可加入的列时，交由原始完整定价检查。是否完成证明仍由求解器判断。开头的 `R` 才是非学习规则。
- `M` 后的 `A` 或 `I` 比较两种选择整列的方式。`A` 考虑加入路线后客户和车辆覆盖向量的边际贡献，`I` 优先覆盖相对计划独立的变化方向。两者均不设置求解器基。
- `M` 后的 `D` 优先加入从本次修复计划删除一位顾客的可行多客户路线。设有选列预算时，剩下的名额才交给规则或网络。`R0b0p1MD` 只测这些路线，没有额外选列。`Y` 在高排名的备选编辑上尝试单删，作为机制对照。
- `T` 前的 `H` 给网络加入上期价格相对于修复后计划的偏差信息。非学习组仍用原规则，不收取未使用的特征计算费用。
- `face25.py` 在训练区用编辑库的最优支撑构造目标已收敛但仍可能找到负列的价格。仅用于离线监督。`teachreview25.py` 是冷启动价格轨迹的诊断。
- `mix25.py` 是开发区小样本筛查。每个来源的每个母本按实际待规划人数小于 30 和至少 30 分层，在已记录证优的阶段中按事件顺序取样。其 `shift` 对照只取当前客户、车辆、承诺、旧计划和价格相同而历史池已改变的状态。此工具的汇总不能代替全部预定事件的评价。
- `power25.py` 复核时钟是否落在供电切换附近。完整开发回放与留出检验应保留全部结果，敏感性分析另列。

### 从同一旧序列产生的不同修改

`--target choice` 以旧客相对次序分组，用有限修复集的线性松弛权重监督每个可行修改及暂不用这一组的份额。`--target uptake` 使用相同权重，取消组内比较，作为学习目标消融。两者都需要 `--twin --graph`，不能附加会重分配权重的 `--balanced`。同一组的车辆起点和插入位置可以不同。

`M` 后的 `N` 是初始列对照，沿当前完整候选排序为每位客户提名一个可行单删，和直接编辑共用一次预算。`sensitivity25.py` 只读核对开发阶段的口径、母本交叉和计时对长尾的敏感性。`trainpair25.py` 仅采集原 505 份训练输入的配对耗时。`scope25.py` 对这些计时做事后分析，不能替代实际运行一个新策略。

### CMD 入口

在项目根目录运行 `run-ai25.cmd status` 查看主面板是否已冻结。若未冻结，默认命令会停止，不会任意选用当前最快的权重。正式冻结参数应先写入实验记录。所有面板必须使用同一候选。分别用 `gh`、`windows`、`layout`、`nds` 选择面板。启动时须使用冻结时相同的 Python 环境和二进制。可由环境变量 `ROUTEOPT_PYTHON` 指定 Python。

```bat
run-ai25.cmd preflight
run-ai25.cmd preflight windows
run-ai25.cmd status gh
run-ai25.cmd run gh
run-ai25.cmd stop gh
run-ai25.cmd resume gh
run-ai25.cmd verify gh
```

冻结前可以用 `run-ai25.cmd preflight gh --candidate N5b4p4T_choice1` 在内存中核对指定候选、训练来源、对照与其他锁的共享摘要。这里的名字仅演示语法。预检不会开封或冻结任何输入。

`run` 和 `resume` 才会实际开封该面板，求解完成后自动复核已写凭据。需要暂停时从另一个 CMD 调用 `stop`，让当前子进程正常结束。已经结束的批次不会重复求解。程序日志在 `build/hp25/cmd25`。

同一面板固定回放完成后，可对以上命令中的运行、状态、暂停、恢复、复核追加 `--continuous`，核验从初始阶段自行推进的整日轨迹。该结果使用各方法自己经历的状态，不与固定回放混算。


### 交接与初始基对照

实验名必须区分字母所在的位置。例如 `N0b2p4TMV-units_miss1` 表示用一次 `miss1` 网络对上期有序列的本期修复打分。无历史搜索限制，每次至多 $\min(160,2n+4)$ 个额外名额。初始化占四次调用中的第一次，另有至多三次按当前价格重验。首次提交修复计划和备选编辑，同时保留常规初始列。可行性 LP 使用修复计划、单客与空返列构造的基，首次成本 LP 使用原始单纯形法。其余 LP 与完整定价流程维持原设置。把首字母改为 R 是匹配规则，模型名后缀仅供匹配实验标签，不加载神经网络。

| 位置 | 干预 |
|---|---|
| 前置 V，如 `p4VT` | 当前负检验数幅度按名次平方根折算 |
| 末尾 V，如 `p4TV` | 修复库无负列时先检查正权重路线能否通过单删得到当前负列。若能，恢复原启发式。若没有，尝试一次完整定价。检查结果不作为证明 |
| 末尾 Vx，如 `p4TVx` | 同上，有单删反例时保留由整条修复开放的衔接 |
| -gain | 提交当前负列的名额不够时，按网络权重乘负检验数幅度排序。规则对照按最负检验数优先 |
| -primal | 只改变第一次成本 LP 的方法 |
| -units | 修复计划与普通单客或空返列补基，第一次成本 LP 用原始单纯形法 |
| -phase、-basis | 按编辑排名优先用增秩的已入模备选列补基，余下用普通列。前者保留原成本 LP 方法，后者在首次成本 LP 用原始单纯形法 |
| -sets、-warmsets、-bestset | 按候选排名成组加入含新客的修复与补齐本期计划所需的余段。依次对应普通 LP 启动、直接插入方案补基、已接收的最低成本完整方案补基 |

运行下列命令时使用未占用的批次名。这里取 windows 的开发数据，已有验证输入和冷录制凭据时可复算。完整留出使用项目根目录的 `run-ai25.cmd`。

```powershell
$exp = 'reference/benchmark-reference/dvrp-history-v8'
python -B -X utf8 "$exp/nds25.py" run-valid --data windows --candidate N0b2p4TMV-units_miss1 --name sampleunits --count 14 --passes 1 --methods A R0b4p4P R0b2p4TMV-units_miss1 N0b2p4TMV-units_miss1
python -B -X utf8 "$exp/nds25.py" verify-valid --data windows --name sampleunits
```

开发数据的时间、证优、方法代号和哪些对照被否定，见[第 25 轮验证记录](../../docs/结果/DVRP跨阶段定价第25轮列编辑验证.md)。


### 复核接入老客户的编辑

运行 `python -B reference/benchmark-reference/dvrp-history-v8/transfercheck25.py miss1 choice1 extra1` 检查 183 个内部验证状态。该离线诊断需要本机原有的相应训练导出。 `-move` 在第二轮起允许排名前 $K$ 的每个母列接入一位仍待服务的老客户。 `-movebase` 同时采用 M 初始化和单客补基。 `N0b2p4TV-move_choice1` 的规则对照只把首字母改成 R。训练专门的单客接入网络用 `train25.py NEWNAME --target oneextra --graph --twin`。 `test25.py` 在跟踪模式下用独立的路径检查函数逐位置重算每次提名，审查车辆和原顺序、客户出处、价格、与重复提交。

### 正式实验的复核顺序

所有开发输入与正式检验分开。冻结前使用四个面板的预检命令并核对训练集、模型、程序和对照摘要。所有面板先冻结再开封。一次只运行一批。以下以 GH 为例，标明命令作用，不由此变更候选。

```bat
run-ai25.cmd status gh
run-ai25.cmd run gh
run-ai25.cmd verify gh
run-ai25.cmd run gh --continuous
run-ai25.cmd verify gh --continuous
```

固定输入结果目录为 `build/hp25-evaluation/gh`，另外三组分别为 `build/hp25/windows/test`、`build/hp25/layout/test` 和 `build/hp25/nds/test`。连续分开写入 `build/hp25/rollouts/面板名`。暂停、继续与查看进度也需指定正确的面板和 `--continuous`。不中途改动程序、模型或冻结计划。连续验证要求固定输入试验已完整落盘并可复验。

用冻结环境运行 `evidence25.py gh`，可核对固定试验的原始凭据后，按坐标组生成配对区间。运行 `evidence25.py selfcheck` 不读取测试数据。 `primary_pass` 是对原始基线和同预算规则的覆盖、证优与节时检查。 `ai_majority_pass` 还比较整批上最快的固定非学习对照。分母相同且条件均满足时，才能称学习在这组对照中贡献了大部分节时。

跨批次的开发诊断可用 `sensitivity25.py --projection --ai N0b4p4TV_miss1 cross36 cross37 cross38`。脚本标注每批程序摘要，核对实际暂存输入、模型和调度表。只有同模型且没有重复输入时才另列合计。不同构建的合计只能作为探索性诊断，不参与正式检验。


### 常规启发式报价时调用历史修复

`train25.py NEWNAME --target persist --graph --twin --balanced` 只从训练母本的原始主问题价格中提取相邻两轮持续负价的修复。可用 `survival25.py miss1 NEWNAME` 在内部验证组检查命中与归一化质量。`N0b4p4T-first_NEWNAME` 在原启发式调用前用实际价格先查修复库，失败仍交给原算法。`-along` 在同一次调用中补充原启发式没有提名的负列。两者后面加 `base` 启用修复方案加单客补基的初始化，此时参数中还需有 `M`，如 `N0b2p4TM-alongbase_NEWNAME`。启动用掉一次报价机会。均保留启发式失败后的原精确定价。对应的 R 只改变排序器。

### 复核学习对提交集合的影响

选择对照时，区分一次推理、一次初始列改变和一次价格变化后的提交改变。新版本由求解器对按起点和客户顺序规范排序的实际修复计算诊断摘要。初始组记录全部初始修复方案与额外备选，后续组按轮次记录所有实际交入的负列。正式运行前使用单状态跟踪回放和 `test25.py` 的独立读取器从原始路线复算两项摘要，汇总脚本的合成检查为 `python -B reference/benchmark-reference/dvrp-history-v8/attribution25.py`。

固定检验完成后，用 `evidence25.py 面板名` 复核冻结凭据并得到按提交区别的配对统计。只对照 R 和 N。优先把同一方法两遍摘要不一致的状态和有未证优的状态单列。其余区分初始集不同、仅后续不同、执行推理但两组摘要相同、没有推理。组间时间差帮助解释机制，不能逆向筛选输入、认定单列因果或改动主结果。64 位诊断值不同说明提交内容有差异，相同不排除碰撞。摘要不代替原始记录、可行性与精确定价检查。
