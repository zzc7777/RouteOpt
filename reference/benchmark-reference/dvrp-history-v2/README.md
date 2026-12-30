# 跨阶段历史定价第 18 轮

[研究结论](../../docs/结果/DVRP跨阶段定价第18轮重构验证.md) · [算法与实现](../../docs/实现说明/DVRP跨阶段路线族定价隔离实验.md) · [上一版口径](../dvrp-history-v1/README.md)

**主候选 V 已固定。** 以当前状态评价从上阶段投影的路线，在当前 LP 上定价其局部变体。27 个开发状态节时 31.00%。独立的 GH800 派生预试上，18 个状态节时 0.78%，没有达到 20%。两批不能合并。正式测试尚未启动。

## 在项目根目录使用 PowerShell

```powershell
$run = '.\reference\benchmark-reference\dvrp-history-v2\run_full.ps1'
& $run -Action Verify
& $run -Action Freeze -Panel GH
& $run -Action Run -Panel GH
& $run -Action Check -Panel GH
```

- `Verify` 只复核已归档的逐次记录、样本划分、模型和文件哈希。可直接用 Python 3.11 以上运行 `python -B reference/benchmark-reference/dvrp-history-v2/verify.py`。
- `Freeze` 校验输入和固定版本，不调用求解器。输出已有 `lock.json` 时直接用 `Run`。本机已为 GH 准备了冻结目录，**在本机只需执行 Run 那一行及其变量定义**。
- `Run` 没有冻结目录时会先冻结。默认串行跑完，自动复算。可加 `-MaxJobs 50` 限制本次新增进程数。一次冷启动进程可能求解多个动态阶段。中断、遇到其他求解器或达到上限后，沿用同一命令和目录续跑。退出码 3 表示暂停。已有成功回执不重跑。
- `Check` 重验全部文件、路线见证、披露和承诺、时间、目标以及汇总。原始记录或模型变化会拒绝接续。更换实验时可用 `-Out D:\h18new` 指向新目录，三个动作使用同一路径。不要删慢例。
- 需要 Windows、Python 3.11 以上、psutil、可用的 CPLEX 22.1。实验从本机第 17 轮归档 `output/history-memory-17/study.zip` 重建。如需重新编译，在新一批冻结前运行 `& $run -Action Build`。需要 CMake、VS 2022 x64 和指向 cplex 子目录的 CPLEX_ROOT。旧归档和商用依赖不随本包分发。编译会改变程序指纹。
- `& $run -Action Smoke -Out D:\hp18smoke` 默认用已见训练母本 C101 的第 1 个披露版本，最多 11 个进程。到上限正常暂停。此目录仅用于联调。

## 样本与解释范围

| 参数 | 来源与用途 |
|---|---|
| `GH` | 唯一主测试。取 Gehring–Homberger 的 400、600 客户两种规模，每种取 C1、C2、R1、R2、RC1、RC2 的第 1、3 个时间窗版本。每个静态文件按预定种子选 100 客户并生成一条动态轨迹。24 个静态母本涉及 10 套客户坐标，计划 1,790 个正时刻。全部到达时为 17,900 次回放和 24 次冷启动录制。 |
| `XTW` | 18 个额外的分布外压力测试母本，和 4 个已用的 XTW 预试母本互斥。预试发现原内核出现检验数复核失败，建议先核验其数值稳定性。分开报告。 |
| `Development` | Solomon 八个开发母本 r04，重新录制。与第 17 轮已保存的 522 个状态可能不同。 |
| `Solomon` | 已见的 24 个历史测试母本 r11，只能说明相同静态母本换披露顺序后的稳健性。 |

公开静态来源见 [CVRPLib 实例目录](https://galgos.inf.puc-rio.br/cvrplib/en/vrptw/instances)、[Gehring–Homberger 基准](https://www.sintef.no/projectweb/top/vrptw/200-customers/)及 [XTW 生成说明](https://galgos.inf.puc-rio.br/cvrplib/uploads/files/vrptw_challenge/instances.pdf)。遵循[研究使用条款](https://galgos.inf.puc-rio.br/cvrplib/en/register/terms)，包内只存来源、转换脚本、指纹和本项目测量结果。缺少输入时脚本请求官方静态文件，不下载参考解。

百客户抽样以原始编号的固定哈希排序，种子 181229，同规模的不同时间窗版本使用相同编号集。抽样、重编号和 event_v1 披露策略见 [reserve18.py](src/reserve18.py) 与[生成器](../../../packages_dvrp/application/dvrp/tools/generate_chen_xu_instances.py)。运行中只向定价器提供当时已披露的请求。项目使用自身的距离规则、外部车辆、动态承诺和距离目标。派生结果不与原公开静态最优值比较。百客户指一天的客户总数，各阶段剩余规模另记。

## 看结果

默认输出在 `build/hp18-evaluation/gh`。先看 `days.csv` 的实际到达数和停点，再看 `summary.json` 的证优次数、数值错误和 `saving_pct.V`。状态得分为证优时实测秒数与 45 的较小者，其他已记录终止记 45 秒，缺测不计零。初始时刻、进程启动、加载权重与离线训练单列，不并入正时刻回放。每个正时刻的 BP、当期网络推理、构图、重优化、精确定价、分支和交接均计入。两遍相反顺序取平均，再按全部到达的状态求和。这个结果回答的是固定状态求解的耗时问题。

- A 关闭历史模块。G 是恢复的旧预供和规则图。R 在相同候选、图宽及扩展预算下用当前负检验数和覆盖分散度排序。V 为屏蔽显式历史特征后重训的注意力网络。M 为保留历史特征的网络。
- `incremental_share` 以 (R − V) / (A − V) 计算，须 A 大于 V。它衡量相对配套规则的增量，同时检查 `candidate_vs_G_pct`。G 的候选域和供列机制与 V 不同，不能视作一项单因素替换。
- `parents.csv` 和 `coordinates.csv` 给出每个静态母本、坐标组及逐一剔除后的结果。核查 `paired.csv` 中未证优的状态、实际客户数、重复次序和原始时间。出现数值异常、错误或不可行时不提供汇总节时率。
- `meets_external_project_screen` 只检查预设门槛。提前停点会改变可评价人群，必须同时报告初始失败、未到达阶段和完整轨迹数。测试结果打开后不据此继续选择参数。

## 可复算范围

[paired.csv](evidence/paired.csv) 保存 1,348 条逐次记录，[plans.json](evidence/plans.json) 按批次记录配置、可执行文件及数据摘要。字母限定在各自批次。早期筛选中的 M、V、J 含义曾变化，以各行对应批次的设置为准。`confirm` 与 `finaldev` 使用同一批开发状态，`smallH` 与 `smallQ` 使用不同来源和不同实现。最后的 `finaldev` 与 `smallQ` 才和 [正式配置](src/arms18.json) 的 V 一致。历史旧内核和训练快照需要本地归档。相关原始记录保存在本机 `build/hp18-evidence`。

