# 跨阶段启发式定价 · 第 22 轮

> 2026-12-30 · 已完成隔离开发验证，未接入生产。
> [研究结论与口径](../../docs/结果/DVRP跨阶段定价第22轮整阶段验证.md) · [方法与算例](../../docs/实现说明/DVRP跨阶段定价图与成组路线生成.md)

这轮研究上一期计划、备选列及对偶能否帮助下一期更快求完。网络给有向连接打分，分数用于生成路线、组织启发式搜索、从已核验的负列里挑选本次入模列。模型、调度政策和完整定价的证明条件沿用冻结的第 20 轮副本。当前生产内核可能与该版本不同。

## 先复算，再决定是否重跑

从 RouteOpt 根目录在 PowerShell 运行。第一条 Python 命令用标准库复算开发结果及训练诊断，所需的母本清单随 `study22.zip` 一并提供。不启动求解器，不需要 GPU。

```powershell
$Study = 'reference/benchmark-reference/dvrp-history-v6'
python -B -X utf8 "$Study/evidence.py"
python -B -X utf8 "$Study/test_protocol.py"
$Run = "$Study/core/run.ps1"
& $Run Check
& $Run Build
& $Run Smoke -Name smoke_new
& $Run Smoke -Name smoke_new -Verify
```

- `test_protocol.py` 还检查成对计时、删失、重复和母本分组，使用研究环境的 psutil。`evidence.zip` 保存每个入选开发批次的原始时间、状态、上下界、输入散列、方法配置和程序标识，压缩文件内的 `panels.json` 给出来源。复算程序检查同状态配对、缺行与重复、限时计分、目标一致性及 r09 嵌套抽查。`days.csv` 和 `events.csv` 对应第一次三母本连续运行，带 `price_` 前缀的两份表属于后续排序对照。两次均保留同批 A。不同批次不能合并计分。早期 `fixed07` 没有保存后加的逐批统计，这些字段留空。训练用 `first.csv`、`supply.csv`、覆盖诊断和相邻定价分析单独核对。`fitting_actions.json` 只含 17 个拟合状态的事件新客编号与三份首批候选，再按路线和弧两种单位复算重合度。离线证据不会传进线上求解。
- `Check` 校验冻结的代码基线。构建使用 Windows、VS 2022、CMake、Python 3.12、psutil 和本机 CPLEX 22.1，切换安装位置用 `CPLEX_ROOT`。需要原有 v1 至 v5 研究目录和本地 `output/history-memory-17/study.zip`。可执行文件位于 `build/hp22-core`，原始求解器和生产代码不会被覆盖。
- `Smoke` 使用 6 个训练状态，含逐列核查日志，不作为速度成绩。常用方法定义见 [protocol.py](core/protocol.py)。训练权重在 [models](core/models)，求解时由 C++ 直接推理。
- 主实验保留在 `build/hp22`。复跑另存 `build/hp22-results`。已有记录须核对设计、版本、输入和收据，使用同一名称续跑时不能换方法。原始记录中断且没有收据时会另建子目录重跑该项。

## 重放选定开发批次

已有本机 `output/history-memory-22/replay.zip` 时，以下命令读取原状态和交错顺序，核对每个输入的散列、隐藏答案标记、母本分区、模型与方法开关。两组共 416 个不同输入。每组只取原配置中的方法，可用 `-Methods` 明确取以 A 开头的子集。省略时按原清单运行全部方法。文件不含当前阶段答案、已知界或测试实例。原计时来自研制副本，整理版逐项检查过抽样状态，运行时间以本机复跑结果为准。

```powershell
# r07 的四个母本，400 个已录制状态，12 种方法
& $Run Gate07 -Name paired400
& $Run Gate07 -Name paired400 -Verify

# 分层机制对照，23 个状态，10 种方法
& $Run Stress23 -Name paired23
& $Run Stress23 -Name paired23 -Verify
```

## 其他用途

```powershell
# 只用于开发筛选，45 个固定输入
& $Run Screen -Name dev45

# r09 旧版成组生成。六个开发母本共 587 个已录制输入，优先读取 output/history-memory-22/recorded09.zip
& $Run Recorded09 -Name r09pair -Methods A,FG,QF8R,F12R,F12R2,F12X,F12N

# 不依赖本轮的录制文件。先冷启动逐日推进，再对所有已达到的阶段配对
& $Run Capture -Name c107pair -Parents c107 -Replicate 7 -Methods A,F12N,F12R,F12X

# 每种方法使用自己产生的历史，连续执行整个动态实例
& $Run Day -Name three_days -Parents c107,r109,rc107 -Replicate 7 -Methods A,FG,QF8R,Q12R,Q12R2,Q12X,Q12N
```

`Recorded07` 与 `Recorded09` 使用不同的披露版本。`Recorded09` 优先读取已校验的本地 `output/history-memory-22/recorded09.zip`。其中有阶段输入、冷启动覆盖范围与初始计时，不包含目标阶段的答案或最优界。没有这个压缩包时从本轮 `build/hp22/memory` 与 `build/hp22/inputs` 复原。`Recorded07` 需要本机录制目录。自主运行和冷启动录制只允许 v1 的开发母本。未指定时使用 C107、R109、RC107、C207、R209、RC207。固定状态按母本和事件进度交错执行，`-Passes 2` 将第二次调度设为完整反序。保留历史上已见 r03 的单独入口，只有明确冻结程序、模型与方法清单后才能启用。它不能用于调参或充当新盲测。下文的 `followup09.py` 属于开发复核，不能替代预留外测。当前没有开启预留外测。

触发暂停时，当前求解结束后不再启动下一项。解除暂停只针对这里创建的标记。第 21 轮的文件和停止状态不受影响。

```powershell
$Stop = 'build/hp22-results/STOP'
New-Item -ItemType File -Path $Stop
# 确认本轮已停后，如需继续
Remove-Item -LiteralPath $Stop
& $Run Recorded09 -Name r09pair -Resume
& $Run Recorded09 -Name r09pair -Verify
```

仅同一版程序的设计文件和收据可以续跑或核查。若改过配置或重新编译后散列不一致，使用新名称，旧结果单独保留。

## 对照和结果

| 名称 | 做了什么 |
|---|---|
| A | 原始冷启动，不使用历史增强 |
| FG | 上版历史路线供列、规则图和定价顺序反馈 |
| F12 | 用图按分数和扰动顺序构造多组可行路线，启发式图只限制旧客户间连接 |
| J17 | F12 还对允许的割后重定价负列采用同一入模选择 |
| Q12 | J17 还限制启发式搜索中的新客户和外部车起点连接 |
| F7、QF8 | 束搜索生成，前者用基础图，后者同时采用割后选择和新客户、外部车启发式限制 |
| L22 | Q12 的另一种训练目标，增加每批至少保留一条完整负列的损失。在线调用相同 |
| D12 | 关闭 F12 的后续定价顺序反馈 |

末尾 N 为历史图注意力网络，R 为人工排序，X 为屏蔽历史后单独训练的网络。R2 只增强 R 的抽样排序偏好。Q12D、QF8D 为同组 R 屏蔽历史评分后按距离排序，仍有同样的历史交接和求解流程。L22 的匹配规则为 Q12R，去历史对照为 L22X。除固定的两个配对批次，默认运行 A、FG、QF8R、F12R、F12R2、F12X、F12N。需要比较其他组时显式列出方法，以 A 开头。R 与 N 的操作预算相同，但实际产生的列数可以不同。

固定状态保存到 `fixed/<名称>/`，核对 `summary.csv`、`parents.csv`、`effects.csv` 和 `trials.csv`。有录制轨迹时另看 `reach.csv`。主口径取相同正时刻输入的合计时间，证优计 min(45 秒, BP + 历史交接)，未证优计 45 秒。特征、推理、后续 LP 和精确定价都在 BP 内。进程时间另报。学习贡献用同组 R 与 N 的时间差，只有总节时为正时才解释顺序占比。

连续实例保存到 `days/<名称>/`，检查 `summary.json`、`days.csv` 和 `events.csv`。全部尝试都报告完成情况。用时对照只统计共同完成的实例，区分动态、初始、两者合计和进程实耗。不同方法可能因同价路线决策执行到不同状态。不要把这种差异当成固定输入下的模块节时。

## 训练复现

`output/history-memory-22/process.zip` 是本机的纯训练资料。可选的 `routes.zip` 仅追加批次大小、路线长度以及连接索引，使用同一训练母本。使用研制时的 PyTorch 2.6.0+cu124 环境，运行 `& $Run Train -Python '<该环境的 python.exe>'`。另用 `& $Run TrainRoutes -Python '<该环境的 python.exe>'` 复核 L22 的两个模型。拟合脚本先校验训练包、标签与母本归属，产物另存 `build/hp22-retrained`，不会修改交付的模型。检查输出的 `matches delivered weights`。两个路线损失模型遵循原 PyTorch 运算图的构造次序，先构造路线项再与交叉熵相加。训练使用的设备与软件版本可能影响逐字节复现。仅需评测时可以跳过训练。训练标签来自训练母本同一阶段内的后续列生成记录。在线只读当前已知状态和上阶段历史，不读后续请求或本阶段答案。

## 去掉后续筛列中的图分数

[后续排序消融](price_control.py)沿用 `Stress23` 的 23 个开发状态，从 `replay.zip` 读取输入、权重散列和运行顺序。保留 A、QF8R 和 Q12 的 R、R2、N、X 四组，另外四个位置改为 Q12CR、Q12CR2、Q12CN、Q12CX。新增字母 C 表示初次供列与启发式定价照旧，后续大批中除最小见证外只按当前真实检验数排序。每次满足原有条件才触发。研究主程序的常规方法清单不变。

```powershell
python -B -X utf8 "$Study/price_control.py" build
python -B -X utf8 "$Study/price_control.py" smoke
python -B -X utf8 "$Study/price_control.py" smoke --verify

# 如需复跑这一开发批次
python -B -X utf8 "$Study/price_control.py" run
python -B -X utf8 "$Study/price_control.py" run --verify

# 在相同三个母本上独立推进，沿用上面的 build 与 replay.zip 中的配置
python -B -X utf8 "$Study/price_days.py" run
python -B -X utf8 "$Study/price_days.py" verify
```

构建目录为 `build/hp22-price`，结果在 `build/hp22-results/price`。按需用 `--name` 指定单独的结果目录。用同名命令续跑时会验证程序、输入和已有收据。冒烟检查取两个有大批候选的已见状态，计时不进入分层样本。

[连续对照](price_days.py)让 A、QF8R、Q12N 与四个 C 组分别从时刻 0 开始，各自求解 C107、R109、RC107 的 r07 披露序列。每个方法都使用自己已发生的历史。保留原始 A、QF8R 和 Q12N 在第一次连续比较中的运行顺序位置。只从 `replay.zip` 校验方法定义，不加载回放状态作为阶段输入。中断后按原命令续跑，记录在 `build/hp22-results/days/triple_price`。

## 可选的较大规模开发复核

[固定 r09 复核脚本](followup09.py)用于检验分层样本中的优势能否在原来的 587 个可达事件上保持。使用 `price_control.py build` 产生的程序、`replay.zip` 中的分组定义及 `recorded09.zip` 中的同一批输入。每个状态按轮换顺序求解 A、QF8R、Q12 的 R、R2、X、N 以及仅用实际检验数筛列的 CR、CR2、CX、CN。按母本和时段交错，共 5,870 次。仅限这六个开发母本，脚本没有预留测试入口。

```powershell
$Study = 'reference/benchmark-reference/dvrp-history-v6'
# 本机已有本轮的 price 程序，换环境时先运行上一节的 build
python -B -X utf8 "$Study/followup09.py" check

# 由研究者择时启动。如中断，在程序和输入不变时重复 run
python -B -X utf8 "$Study/followup09.py" run
python -B -X utf8 "$Study/followup09.py" verify
```

默认是 `check`，只检查依赖、阶段输入和顺序。求解仅由 `run` 触发。暂停用上文同一 STOP 标记。输出到 `build/hp22-results/fixed/paired09`。按需用 `--name` 同时更改运行和复核的目录名。完成后先核查 `reach.csv` 和 `summary.csv` 的未到达、证优和损失数量，再看 `effects.csv` 中 Q12CN 相对 Q12CR、Q12CR2、Q12CX、QF8R 的对照，以及 `parents.csv` 中去掉一个母本后的方向。用同一张汇总表中的 Q12N 与 Q12CN 对比是否值得把图分数用于后续筛列。不要以计时最快的若干事件替换原分母。当初始阶段或后续轨迹也要计入时，另用连续运行。

## 单批选列对照

[独立诊断](first_batch.py)只对拟合母本运行。从本机 `output/history-memory-22/first.zip` 的 326 条训练记录中，每个拟合母本取教师完整求解在 1.5 秒内、无割根闭合前完整定价累计返回候选最多的一期。该选择只用于训练分析，不能据此推断线上收益。构建在 `build/hp22-first`，不会覆盖主程序。运行时串行完成两遍，第二遍顺序完全倒置。中断后以相同命令续跑，保留已完成的收据。

```powershell
python -B -X utf8 "$Study/first_batch.py" build
python -B -X utf8 "$Study/first_batch.py" run
python -B -X utf8 "$Study/first_batch.py" verify
```

三组都运行 Q12N。只在首次符合条件的大批负列上，分别按网络偏好与负检验数、历史规则偏好与负检验数、仅负检验数选同样多的列。三组记作 N、R、C，仅在此诊断内有效。保存所有候选的有序起点、序列、检验数、两种损失和逐起点最小见证，逐项核对并重算选择。没有触发时也保留记录。对应结果在 `build/hp22-first/records/initial/first.csv`。两个顺序下均不增加单纯形迭代数和完整定价调用次数，且至少有一项减少，才记作该组在工作量上占优。

## 固定首批供列数量，检查路线组合的作用

[首批供列诊断](supply_probe.py)仅在 `first.zip` 的同一批 17 个拟合母本上操作。程序在 `build/hp22-supply` 单独编译。三种组合都在同一初始 LP 上先生成并核价，再裁成相同条数，按起点与客户序列规范排序。实际只提交一组。后续启发式图固定为历史网络，完整定价大批只按实际检验数和起点见证筛选。N 用原网络抽样，R2 用加强规则，S 用相同网络仅更换抽样随机种子。这里的 R2 只控制首批路线。所有组都承担了三次候选构造以及诊断写出开销。

```powershell
python -B -X utf8 "$Study/supply_probe.py" build
python -B -X utf8 "$Study/supply_probe.py" run
python -B -X utf8 "$Study/supply_probe.py" verify
```

正序和反序均记录在 `build/hp22-supply/records/equal`，重发相同命令可以续跑。逐项核查三个路线集合、对偶、检验数、实际入模条数和反向重复。汇总位于 `supply.csv`。该诊断隔离第一批路线组合对后续工作的影响，不计入开发或外测成绩。
