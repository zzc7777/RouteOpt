# 第 28 轮 · 在上一阶段的真实路线里直接决定保留哪些旧客

> 状态 已完成 · 2027-01-02 · 仅开发实验 · 求解器源码与生产入口保持独立

[方法与真实例子](../../docs/实现说明/DVRP历史列保序调整与新客接入.md) · [结果与适用范围](../../docs/结果/DVRP跨阶段定价第28轮结构化修复验证.md) · [任务边界](../../docs/需求/DVRP历史列结构化修复验证需求.md)

**后续速度实验只做固定回放。** 见[实验规范](../../docs/计划/JOC研究路线与优先级.md#跨阶段定价固定回放规范)和[只做固定回放](#只做固定回放)。本轮的 `night` 会额外启动各方法自主推进的连续轨迹，只用于复现旧批次。

## 先看数字

在项目根目录运行 [run-ai28.cmd](../../../run-ai28.cmd)。不带参数只展示已有开发数据，不启动 CPLEX。双向回放和连续轨迹分别存放，不能重复计数。

```cmd
run-ai28.cmd
```

若当前目录为本文件所在目录，下面两行只需 Python 标准库，不需要安装模型训练环境。前一条复算五次 Solomon 开发筛选，后一条复算三母本的固定与连续核对。追加 `--check-local` 时还会从原始本机数据重新生成并逐项核对。

```cmd
python -B summary28.py --pool d16 d13 d14 d15 d12
python -B journeys28.py
```

- [timings28.json](timings28.json) 对应 32 个双遍批次，保存输入及最优值、协议与程序摘要、两遍计时、报价签名及适用的改写计数。只归档全组证优的开发小批次。读取器拒绝把不同构建、来源、方法参数或重复输入合并。
- [journeys28.json](journeys28.json) 对应同一组三个母本各 100 个正时刻的 `same12` 与 `flow12`，保存每个时刻时间、连续状态签名、初始耗时、实际里程及源文件摘要。两份时间归档的单位均是 100 纳秒的整数倍。已到达的超时或失证不能套用只收全证优记录的程序，扩大验证使用原 45 秒规则。
- [反事实冷启动对照](evidence/counter.csv)记录三条已见开发轨迹各 100 个正时刻。在两种方法走出的状态上都只运行原算法。输入从已核验的本期客户、起点与资源还原，逐项检查原算法的 300 个状态与旧档一致。两组不提供候选列或目标。执行 `python -B journeys28.py --counter` 读出这组诊断，原始时间和连续组的时间取自不同时段。详见 [counter28.py](counter28.py)。
- [逐路线样例](evidence/delta_cases.csv)和[六状态跟踪](evidence/delta.csv)来自单独记录的 `deltatrace`，不参与计时。序列以点号分隔，`mother` 为本次快照内的来源号，`gap` 从 0 开始，`rc` 是该次报价下的检验数。
- [权重](models/blocked1/policy.txt)与[训练记录](models/blocked1/fit.json)是主候选的副本。求解时由冻结研究程序在 CPU 读取本机签名权重，并核对训练清单。单有这两个文件不能取代原始档案。

## 十小时夜间验证

2027-01-02 已完成全部 17,076 次回放和 366 次连续运行。见[分析与口径](../../docs/结果/DVRP跨阶段定价第28轮夜间验证.md)、[30 组回放配对](evidence/night28_fixed.csv)和[122 组连续运行配对](evidence/night28_days.csv)。两张表各自汇总。连续表的可比时间只在三种方法全部完成时填写。

以下命令保留第 28 轮夜间任务的原始运行方式。新速度实验使用下方固定回放命令。

```cmd
D:\Documents\Projects\Research\Papers\RouteOpt\run-ai28.cmd night
D:\Documents\Projects\Research\Papers\RouteOpt\run-ai28.cmd status
D:\Documents\Projects\Research\Papers\RouteOpt\run-ai28.cmd stop
```

[夜间调度](night28.py)从本次启动计十小时，预检和等待其他求解进程也用这段时间。剩余不足五分钟或收到暂停时，不再开下一个进程。当前固定回放包或单个方法的一条连续轨迹会自然结束，可能略超时。清单全跑完则提前退出。电脑需保持唤醒并接电，脚本不改系统电源设置。再次执行 `night` 会复核已有回执，从未完成项继续，重新计十小时。已完成的原版 `run` 结果也会复用。

1. **先完成主回放。** 复用下文 `expand28` 的 2,846 个输入、17,076 次求解、45 秒限时及双向配对次序。若已有部分回执，缺少的部分照原计划补齐。主回放和连续结果各有自己的分母。
2. **再做连续求解。** 每组固定百客户母本和披露版本，原算法、普通插入、图网络修复分别从时刻零开始，传递各自已发生的历史。首八组覆盖八个开发母本。六个开局无已知请求的母本各取 20 个版本，六组一轮。每轮覆盖不同母本和至少五种披露版本，每种方法在各执行位置各占两次。先取与主回放来源对应的 r12 至 r16，再取 r17 至 r20 与 r01 至 r11。另两个 R107、R207 开局已知 50 人，余下 50 人再逐次披露。每个母本的 20 个版本在时刻零都是同一个问题。各取 r12 单独检查覆盖，在首轮六组后执行。至多 122 组、366 次整日运行。这些版本不增加独立母本数。
3. **核查完成率后再比时间。** `build/hp28/runs/night28` 里的 `days.csv` 保留每个方法的完成状态、已到达事件、时间、里程和神经编辑计数。原始阶段记录在各自进程目录。每次任务完成后刷新 `summary.json`，给出全部、与主回放来源一致的子集、两种披露比例和各母本的统计。先看三种方法均有记录的组及各自完成数、相对 A 少完成和多完成的轨迹，再在三种方法共同完成的组中分列正时刻时间、含初始的总时间与距离。各子集有重叠。计时指标是完整求解加交接，不含进程启动，未跑完不能当作节时。
4. `run-ai28.cmd night-plan` 锁定并校验夜间安排，不启动求解器。停止后用 `run-ai28.cmd night-verify` 核查主回放以及已连续保存的整日回执，不补算。若主回放尚未跑齐，只核验计划。查看进度用 `status`。日志分别见 `expand28/run.log` 和 `night28/run.log`。两个入口串行复用同一个研究程序，不要并行启动。初次设置新环境时先按下文锁定主回放。
5. [离线测试](test_night28.py)核对交错顺序、时间窗口和失败分母。独立的接续小测使用 `mini28` 和 `nightpair28`，不计入正式结果。先完成下文固定小测，再从本目录依次运行 `python -B night28.py smoke-pause --smoke`、`python -B night28.py night --smoke` 和 `python -B night28.py night-verify --smoke`。

## 只做固定回放

只在原环境从根目录执行。新程序不改动其他轮次的 CMD、日志、模型或计算结果。默认不启动扩大求解。可在 Windows 的 CMD 中输入绝对路径运行。

```cmd
run-ai28.cmd plan
run-ai28.cmd run
```

另开 CMD 查看进度或暂停。暂停在当前求解包完成后生效，重新执行 `run` 会复核已完成回执并接续。复核完整结果用 `verify`，缺少回执时报错，不会补跑。

```cmd
run-ai28.cmd status
run-ai28.cmd stop
run-ai28.cmd verify
```

1. [validate28.py](validate28.py) 固定第七组程序、权重、五个披露版本及三个方法。六个开发母本逐一取 r12–r16。旧档计划 3,000 个正时刻，到达 2,846 个，其中原档 4 个超时状态也在计划中。RC107 的 r15 少 5 个，R209 的 r12 与 r16 分别少 70、32 个，RC207 的 r12 少 47 个。未到达者不补零。此次覆盖之前部分小组，不能再并入小组总计。
2. 每批 26–30 个输入，覆盖所有母本、版本和四个时间段。每个时段按原计划序号划分。批次中轮换方法，紧接着反转状态和方法各跑一次。100 批共 17,076 次求解。过程中传统输出显示累计两遍总和，`status` 只计完整双遍，先取两遍平均再相加。中途结果只能描述该进度，不能挑批报告主指标。
3. 输出位于 `build/hp28/runs/expand28`。看 `run.log`、`plan.json`、`progress.csv` 和 `trials.csv`。最终 `breakdown.csv` 按总计、母本、轨迹列出配对均值、节时、各遍证优、相对 A 失证和新增证优。每个状态用完整分支定价加交接，未证优按 45 秒计，不能只筛成功样本。检查总表的 `pricing_traces_to_review` 和电源记录后再引用结论。
4. 包与包之间按原协议检查其他求解进程、电源、负载、内存和磁盘。它不能排除其他应用对计时的影响。进程中断时只有完整回执可复用。脚本遇到已有锁或指纹不匹配会停下，不要直接覆盖原档案。
5. `smoke-pause`、`smoke`、`smoke-verify` 是独立的 6 输入接续测试，目录为 `mini28`，不混入结果。一次完整接续测试共 36 次求解。仅首次启动新的小组时，`smoke-pause` 会在正序后模拟一次暂停。该测试暂停后用 `smoke` 接续。

## 重核现有研究结果

以下从本目录执行。原机器需保留 `build/hp28`、相应 `build/hp28-*-core`、早期冻结的 [v8](../dvrp-history-v8/README.md)、[v9](../dvrp-history-v9/README.md)、[v10](../dvrp-history-v10/README.md) 和相关训练及冷启动档案。各轮回执记录了原绝对路径、源文件和模型摘要。MSVC Release、单个 CPLEX 求解进程、完整资源、每阶段 45 秒，不传已知上界。构建使用两个编译作业。模型使用 PyTorch CUDA 训练，已完成实验的复核无需重新训练。

```cmd
python -B delta_build28.py --verify
python -B delta_run28.py deltatrace --kind trace --verify
python -B delta_run28.py d16 --rep 16 --count 2 --verify
python -B delta_run28.py d13 --rep 13 --count 2 --verify
python -B delta_run28.py d14 --rep 14 --count 4 --verify
python -B delta_run28.py d15 --rep 15 --count 4 --verify
python -B delta_run28.py d12 --rep 12 --count 6 --verify
python -B transfer28.py gh tgh --verify
python -B transfer28.py nds tnds --verify
python -B day28.py flow12 --verify
python -B matched28.py same12 --verify
python -B counter28.py --verify
python -B summary28.py --check-local --pool d16 d13 d14 d15 d12
python -B journeys28.py --check-local --counter
pushd ..\..\..
python -B reference\benchmark-reference\dvrp-history-v11\power28.py --path build/hp28/runs/same12 --since 2026-12-31T00:00:00+08:00
popd
```

电源核查的路径参数相对仓库根目录。受系统事件日志保留期限制，若以后无法覆盖原计时及两侧 90 秒，结果应视为无法复核。复现旧模型还需要真实训练快照、先前冻结的清单和研究内核。以下是建立新隔离环境时的主要顺序。已有目录为只写一次的证据，不能原地覆盖。

```cmd
python -B event_build28.py
python -B event_data28.py event1 --limit 0
python -B preserve28.py preserve1
python -B blocked_build28.py
python -B blocked_data28.py blocked1
python -B live_train28.py blocked1 --data blocked1 --target pure
python -B delta_build28.py
```

## 读代码的最短路径

| 目的 | 文件 |
|---|---|
| 看清动作 | [event28.inc](event28.inc) 给出一次披露时的有序改写。[blocked_build28.py](blocked_build28.py) 限定真正受阻的来源。[delta_build28.py](delta_build28.py) 先登记普通列，再引入新列并交替报价。最终代码由最后一个文件的 `render()` 生成，单看模板不代表最终运行行为 |
| 看清训练 | [order_teacher28.py](order_teacher28.py)、[preserve28.py](preserve28.py)、[blocked_data28.py](blocked_data28.py)、[live_train28.py](live_train28.py) 分别处理保序求解、保留优先目标、受阻筛选、图网络训练 |
| 看清证据 | [delta_run28.py](delta_run28.py) 固定配对，[delta_witness28.py](delta_witness28.py) 重算溯源和实际报价，[support28.py](support28.py) 仅核查原训练最优支持列可表示性 |
| 区分回放和执行 | [day28.py](day28.py) 使用每个方法自己形成的历史。[matched28.py](matched28.py) 按三个母本的 A 核对每个物理状态后，给各方法相同历史 |
| 区分其他设计 | `front_*` 把首批提前，`anchor_*` 将神经修改锁在投影后的可行起点，`roster_*` 额外补完整计划。它们均是独立对照，未叠加到主候选 |

在主候选中，`A` 为不启用历史的原算法，`insert` 为普通旧序与直接插入，`edit` 将新增神经编辑与原库混排，`mix` 在同一总名额下交替提供两组负列。其他研究批次的 `edit` 各自表示待检验的替代设计。不要跨内核按同名方法合并。`front` 的原方案叫 `now`，`anchor` 的叫 `any`，`roster` 的叫 `mix`。

```cmd
python -B test28.py
python -B order_teacher28.py
python -B event_test28.py
python -B preserve28.py
python -B support28.py
python -B collision28.py
python -B power28.py --selfcheck
```

前四项检查小规模动作、教师和导出一致性。后两项数据诊断分别依赖已有训练或旧实验档案。更早的 `gain`、`live`、`direct`、`arrival` 与 `event` 是研发对照。早期计时和发布失败的诊断不参与扩大实验。
