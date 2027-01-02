# 第 24 轮 · 上期路线修复定价

[方法与实例](../../docs/实现说明/DVRP上期路线修复与启发式定价.md) · [结果和口径](../../docs/结果/DVRP跨阶段定价第24轮路线修复验证.md) · [需求](../../docs/需求/DVRP上期路线修复定价隔离验证需求.md)

只在冻结研究副本中运行。主方法从已经执行到当前时刻的计划出发，在至多两辆车的剩余行程上接入一位新客。一个模型决定采用哪些完整修复。仅把发生变化、可行、未入模且检验数为负的路线交给根节点，然后原算法继续。

## 从 CMD 运行

可以从任意目录使用脚本的绝对路径。以下为在项目根目录运行的示例。每一行单独使用。

```bat
set "V=reference\benchmark-reference\dvrp-history-v7"
%V%\run.cmd results
%V%\run.cmd check
%V%\run.cmd trace
%V%\run.cmd sample
%V%\run.cmd day
%V%\run.cmd larger
%V%\run.cmd status
%V%\run.cmd stop
%V%\run.cmd audit
```

| 命令 | 工作量与用途 |
|---|---|
| results | 仅用 Python 标准库读随附的 evidence.zip，核验数据表、配对及计时并分批复算。不会求解。 |
| check / build | 校验源文件并做小测试 / 仅构建本轮的独立 C++ 可执行文件。首次求解缺少二进制会自动构建。 |
| trace | 6 个已录制的 r16 输入，4 种方法。逐份复核候选、对偶和 C++ 推理，详细日志不进入计时表。 |
| sample | r15，C107、R109、RC107、C207、R209、RC207 各 6 个已到达的正时刻，36 个固定输入 × 4 种方法。 |
| day | r17，C107、R109、RC107 各 1 条全日轨迹 × 4 种方法。 |
| larger | r19，6 个验证母本 × 4 种方法 × 正反序各一遍，最多 48 条轨迹。仅在需要扩大验证时手动启动。 |
| status / stop | 查看完成的进程回执 / 请求在下一次启动求解器前停止。连续求解时当前整条轨迹会先结束。 |
| audit | 重读所有已完成的 cmd_* 批次，按原始求解日志、散列、界和路线重新校验。 |

输出目录是 `build/hp24/runs/cmd_*`。暂停后将 `build/hp24/STOP` 重命名，再重复原命令。相同名字默认核验已有回执、只补缺失工作。新计时用下方 Python 接口指定新名字。不要同时启动两个计时任务。开跑前检查其他主求解器、CPU、内存、电源和磁盘状态。过忙会中止，保留已完成记录。

## 对照和结果

| 代号 | 同一次修复中的选择依据 |
|---|---|
| A | 原始阶段求解器，不从上期额外供列 |
| CPR12 | 上期两车修复，按增加的行驶距离选最多 12 份方案 |
| CPD12 | 同样的修复与预算，用 pair1 预测每组中较差路线也接近根松弛最优的程度 |
| CPU12 | 同样的修复与预算，用 useful1 预测组内至少有一条有潜力入模的改动路线 |

末尾数字是完整修复方案的上限。对照之间实际负列数量可不同。当前二进制统一按起点和客户序列排序入模，隔离评分次序本身的干扰。早期原次序的计时和当前计时分开保留。

研究中的其他对照通过 `run24.py --methods` 指定。I 只插入新客，R/N/D 可把一名旧客挪到另一车，依次使用距离、监督权重、终局检验数。P 指整条历史顺序的一车或两车修复。C 只定价发生改变的路线。无 C 会一同定价没改变的旧路线。S 只用于第一次 LP 前可行初始化，不能与 P 或 C 合并。PD 须指定 `--dual pair1`，单客转移 D 使用默认 dual1。PU 只支持改动路线模式。没有任何一种同时在多个定价层切换 AI。

```bat
python -B -X utf8 %V%\run24.py local14 --rep 14 --count 6 --dual pair1 --methods A CPR12 CPD12 CPU12
python -B -X utf8 %V%\order_probe.py localprobe local14
python -B -X utf8 %V%\run24.py local13 --rep 13 --count 6 --dual pair1 --methods A CPR12 CPD12 CPU12
python -B -X utf8 %V%\compare24.py local13 local14
python -B -X utf8 %V%\run24.py localday --kind day --rep 18 --dual pair1 --methods A CPR12 CPD12 CPU12 --parents c107 r109 rc107
python -B -X utf8 %V%\audit24.py local13 local14 localprobe localday
python -B -X utf8 %V%\run24.py localwidth --rep 15 --count 3 --dual pair1 --methods A CPR12 CPD12 CPU12 CPR64 CPD64 CPU64
```

固定回放使用 `build/hp22-night/inputs` 的掩码快照和 `trials.csv` 的到达索引。只使用 r12–r16 的验证母本，不按求解快慢选点。`--count` 表示每个母本按可达事件顺序等分后的取样数，0 表示全部。连续运行用 event_v1 的原始动态输入，可以独立于上述回放档案执行。全部命令都拒绝正式测试母本。

固定输入汇总为 `trials.csv`，每次计阶段完整算法时间加历史交接，未证优计 45 秒。连续运行输出 `days.csv` 与 `events.csv`，分列完成率、共同完成轨迹的动态实耗、初始阶段、进程耗时和里程。两者都输出 `plan.json` 和 `summary.json`。比较算法以 A 为分母，比较学习增量以相同修复预算的规则为分母。重复执行不会增加独立母本数。自主演化时同一披露序号可能有不同的车辆状态。

## 实现和环境

- `build24.py` 复用 v6 构建工具与 v4 冻结内核。需要仓库的前序研究目录、`output/history-memory-17/study.zip`、Windows、VS 2022、CMake、CPLEX 22.1、Python 3.12 及 psutil。安装目录可通过 `CPLEX_ROOT` 指向 CPLEX 的 cplex 子目录。实验目标为 `build/hp24-core/x/b/Release/dvrp_solve.exe`。使用 aligned、full、45 秒，不传已知上界。
- `repair.inc` 保存有序路线、可行编辑、网络和真实定价入口。`test_repair.py`、`trace_checks.py`、`check_policy.py` 分别核查物理可行性、日志完整性和神经网络推理。`order_probe.py` 对照同一输入上全选情况下的实际入模顺序。
- 运行直接使用 `models` 中已保存的小网络，无需安装 PyTorch。重新拟合另需 NumPy、PyTorch 和本地 `build/hp22` 教师归档。训练名称不得覆盖原记录。新模型保存在 `build/hp24/training/<名称>`。可以用 `--useful 名称` 指定。例子如下。

```bat
python -B -X utf8 %V%\train.py --name fresh_min --target useful --paired
python -B -X utf8 %V%\labels24.py --model fresh_min
```

`labels24.py` 与 `neighborhood.py` 是训练区诊断，需本地归档中的 pair1 动作导出，后者还需 edit1。事后知道真实对偶的排序只衡量标签潜力。在线代码与动态输入都不读取教师数据。核对训练和验证快照中的披露时刻，可在本机运行 `python -B -X utf8 %V%\audit24.py --disclosures audit06 stable13 stable14 width15`。这一步还需要 `build/hp24/training/useful1/examples.json`、历史动态输入归档及上述本地批次。旧二进制的逐条原始回执需要本地 `build/hp24/revisions`。随附证据只保存脱离求解器复算计时需要的表格、方法和散列。
