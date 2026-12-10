# RouteOpt固定性能基线测试工具

> 状态：已完成（CPLEX/no-u测试工具；当前固定速度基准另见55例报告）
>
> 最后更新：2026-11-29

## 1. 用途与范围

2026-11-29用户确认主速度基准为 `routeopt-baseline-20261129` 的[统一Gurobi55例结果](../结果/RouteOpt论文口径55例复测结果.md#21-后续统一对标约定2026-11-29)。本页脚本仍保留原CPLEX/no-u/300秒默认，**不是运行它就会自动重现该Gurobi/已知上界/700秒基准**；下文旧批次进度按当时日期理解，不覆盖新基准。

本工具把本仓库静态 RouteOpt 固定成一个可复查的性能基准：复制源码并独立构建，串行运行 Solomon 56 例，独立检查输出路线，再生成结果文档。以后 DVRP 的同口径静态结果另存，与这份基准比较，不覆盖原结果。

这里的“原版”指本仓库 `packages/`，不是未经修改的上游版本。旧01/02已包含本地CPLEX最终MIP状态修复；后续新批次还应包含2026-11-27的[分支读行容量修复](RouteOpt原版CPLEX最终MIP状态处理.md#6-枚举后分支读取约束的容量修复2026-11-27)。冻结提交、实际文件、程序和依赖哈希共同确定基线。本工具不修改原版源码、DVRP算法、Java或原始实例，也不自动commit/push。

生产求解链不变；新增的是测试外层：

```text
冻结源码/输入/依赖 → 副本构建一次 → 每例独立进程
                                  → 日志解析 → 独立路线核查 → 保存记录/汇总
```

当前只支持本机的 Windows / Visual Studio 2022 / CPLEX 配置，不自动安装依赖或切换 Gurobi。静态基线不代表真正动态、多起点阶段的求解速度。

## 2. 怎样运行

在仓库根目录运行正式基线。以下为目录示例；旧01/02已存在，不能覆盖。修复版应先按用户确认提交原版源码修改，再选择新的目录（例如尚不存在的`build/routeopt-baseline-03`）；未提交的`packages/`修改会被工具拒绝，这是保护，不应绕过。

```powershell
python packages_dvrp/application/dvrp/test/benchmark/run_routeopt_baseline.py --output build/routeopt-baseline-01
```

| 固定项 | 默认值及含义 |
| --- | --- |
| 输入 | `reference/instance/solomon-100/In/`，完整56例，每例100客户，原7列布局 |
| 目标 | 静态VRPTW最小距离，沿用原版距离与时间窗规则，不是先最少车辆 |
| 构建 | Release、CPLEX、solver单线程；实例串行，不带 `-u` |
| 算法配置 | 当前SINGLE_RESOURCE、双向桶图/ng、RCC/Rank-1、消弧/枚举、BKF/L2B；HGS关闭 |
| 标签池 | CMake覆盖初始池320000，允许原算法扩容；不是DVRP的标签硬上限 |
| 每次预算 | 外部墙钟300秒、峰值工作集6144 MiB保护 |
| 重复 | 固定顺序运行3轮，共168次；纯求解最坏约14小时 |

配置能力不等于每例都触发了全部组件。时间包含进程启动和退出清理，不含构建、复制或路线核查；外部截止可能略超300秒，报告实际墙钟。原程序内部总时限仍为3600秒，工具没有修改其常量。

若只想先跑一轮筛查，用另一个新目录：

```powershell
python packages_dvrp/application/dvrp/test/benchmark/run_routeopt_baseline.py --output build/routeopt-screen-01 --repeats 1
```

一轮纯求解最坏约4小时40分钟。可用 `--cases c101,rc201 --seconds 30 --repeats 1` 做短测；`--seconds` 不得超过300。其他参数为 `--memory-mib` 和 `--cplex-root`，完整说明用 `--help`。

首次会核对文件、复制源码并完整编译，可能几分钟后才进入第一例；这部分不计求解时间。CPLEX和ZLIB安装路径从现有本地CMake缓存或环境读取，仅作为路径提示，不复用旧程序。缺依赖会明确失败，不悄悄关闭原版功能。原版编码警告保留，不为消除警告改源码。

建议接电、保持同一电源计划、关闭其他重负载任务。脚本记录环境，但不更改系统设置。

### 暂停与续跑

按 `Ctrl+C` 会停止本脚本启动的求解进程，保留已完成记录；等脚本清理退出后运行：

```powershell
python packages_dvrp/application/dvrp/test/benchmark/run_routeopt_baseline.py --output build/routeopt-baseline-01 --resume
```

续跑使用保存的配置，不需要再写所有参数，**不重新构建**。已记录超时/内存上限的运行算已测，不自动重试；被Ctrl+C打断的尝试保留日志，并以新尝试目录重跑。正常完成的批次再次续跑应显示 `Pending: 0`。

新批次目录不能已存在；构建尚未完成就中断时，需要换新目录，不能将半成品当正式批次续跑。不要在运行期间修改脚本、独立核查器、原版源码、输入、冻结目录或依赖；版本、机器/电源计划、预算或证据发生变化会拒绝续跑。后续只改DVRP算法或说明文档不会触发原版重编译。

同目录有 `run.lock` 时拒绝第二个进程。若异常断电留下锁，应先核实锁中PID及原求解进程均已停止，再人工处理；不要直接删除正在运行的锁。复查异常不能靠 `--resume` 绕过。

2026-11-27的旧02批次在R202发生CPLEX读行错误，退出1且无最终解块；修复副本已完成R202及相关回归，但不能替换旧02程序后续跑。旧01/02的manifest、程序、日志和结果完整保留，修复验证见上述第6节；本工具的续跑/干净源码检查没有放宽。

## 3. 结果怎么看

结果在 `--output` 指定的目录，每例结束即更新，不必等整批结束。

| 文件/目录 | 内容 |
| --- | --- |
| `summary.md` | 可直接阅读的结果文档：是否完整、分类完成数、逐例状态和三轮中位时间 |
| `summary.json`、`results.csv` | 机器汇总与逐次明细，供后续DVRP对比 |
| `checkpoint.json` | 原子保存的权威记录及校验值；续跑据此恢复 |
| `results.jsonl` | 逐次记录视图，可由checkpoint重建，不手动拼接不同批次 |
| `manifest.json`、`manifest.sha256` | 提交、源码、程序/DLL/模型、输入、工具、依赖、编译配置及运行环境的冻结证据 |
| `runs/<实例>-r<轮次>/a<尝试>/` | 本次stdout/stderr、进程命令和独立运行目录 |
| `integrity.json` | 结束时原文件与冻结证据是否保持一致 |

报告将三件事分开：

1. **`validated`**：独立重算客户覆盖、容量、时间窗、返场和距离，确认输出路线可行。
2. **`referenceMatch`**：核查通过的目标是否与本地最小距离参考值相符。参考只作事后比较，未传给求解器。
3. **`optimal`**：正常退出、最终输出完整、合法上下界闭合且路线核查通过。这是“程序报告最优且核查通过”，不是第二套全局最优性证明。

`ExternalTimeLimit` 是外部时限；`ExternalMemoryLimit` 是内存保护；`Incomplete` 表示正常退出但未满足最优条件；`ProcessError` / `AuditFailure` 需检查。超时既不等于不可行，也不能算作300秒求得最优。

只从最终汇总块提取全局界，不把中间节点LP值当全局LB。没有完整路线就不造可行UB，没有有效UB就不填gap；`reportedUb`与核查后的`ub`分开保存。若正常未完成但已有合法较差路线，可以保留，不因未达到参考值而报错。

出现重复最优冲突、最优声明与参考不符、见证优于参考、LB超过UB、路线核查失败或文件变化时，保存证据并暂停批次。参考差异提示复查，不直接归罪于算法。报告只有该实例所有重复都最优时才给中位数，不能只挑成功运行。

## 4. 文件与方法导读

本功能新增两个Python文件，均在 `packages_dvrp/application/dvrp/test/benchmark/`：`run_routeopt_baseline.py` 是运行入口；`test_run_routeopt_baseline.py` 验证工具行为。不新增生产C++或修改CMake、旧批测入口。

| 阶段 | 方法 | 输入 → 输出及职责 |
| --- | --- | --- |
| 确定口径 | `configuration` | 命令行/旧配置 → 实例、轮次、预算；续跑不允许混改 |
| 保护原件 | `inventory`、`hashes` | 原版、Java、实例及必要vendor文件 → 哈希清单 |
| 准备程序 | `freeze_build` | 文件清单 → 副本构建、runtime和manifest；原版CMake写bin也只发生在副本 |
| 控制一次运行 | `run_process` | 程序、输入、预算 → 日志、退出原因、墙钟、峰值内存；异常时清理自身子进程 |
| 独立检查 | `load_input`、`assess` | 原7列输入和最终日志 → 路线、界、状态、核查与参考比较 |
| 保存与汇总 | `save_records`、`save_summary` | 已测记录 → 原子checkpoint、JSONL、CSV、JSON和Markdown |
| 续跑及结束 | `verify_manifest`、`load_records`、`main`的清理段 | 冻结证据/日志/原件 → 验证通过才继续；结束复查，不自动还原任何文件 |

`assess`复用 `test/branching/run_arc_performance.py` 的独立 `check_witness`，不调用生产路线可行性函数核查自身。它只复核已经输出的整数路线，不重新求优化模型。普通Python运行，禁止 `python -O`，以免禁用核查器断言。

例如C101一次求解结束后，先核查100个客户是否各出现一次，再按原版数值口径逐弧传播时间、需求和距离，最后检查与输出目标是否一致。只有这些都通过，才将该次整数见证计入汇总；下一例在全新的进程和目录里启动，不继承上例模型。

## 5. 验证与限制

工具测试命令：

```powershell
python packages_dvrp/application/dvrp/test/benchmark/test_run_routeopt_baseline.py
```

2026-11-27已实际通过37项：最终块/异常数字/路线错误/参考差异、超时有无见证、内存与中断、异常清理、原子记录、重复轮次、日志篡改、目录锁、环境与配置变化、保护检查，以及全部56个输入的读取。

真实短测命令：

```powershell
python packages_dvrp/application/dvrp/test/benchmark/run_routeopt_baseline.py --output build/ro-baseline-smoke-20261127 --cases c101,rc201 --repeats 1 --seconds 30
```

以提交 `210365a` 冻结2478份源码/必要资源并成功构建Release；短批证据见 [summary.md](../../../build/ro-baseline-smoke-20261127/summary.md)。

| 短测 | 实际结果 |
| --- | --- |
| C101，完整100客户 | Optimal，827.3，墙钟1.057秒；路线核查与参考比较通过 |
| RC201，完整100客户 | Optimal，1261.8，墙钟13.425秒；路线核查与参考比较通过 |
| 已完成批次 `--resume` | Pending: 0；程序、构建日志、权威checkpoint的哈希及修改时间均未变，没有重编译或重复求解 |
| 同一冻结RC201程序，0.05秒外部截止 | ExternalTimeLimit；含退出清理墙钟0.210秒；无路线、UB/LB为缺失、未报告最优 |
| 结束保护检查 | 4212份原文件哈希未变；冻结证据检查无异常 |

续跑证据在同目录 `resume-verification.log`，极短限时在 `timeout-diagnostic/result.json`；后者单独记录，不混入30秒短批明细。短测仅验证工具，不把两例单次耗时当三轮正式基准，也不据此判断全部56例性能。

完整56例正式实验尚未运行，本工具交付不等于已经有正式速度结论。没有重跑DVRP的295项算法回归，也没有据此覆盖此前原版R204限时未完成的记录。环境缺失、许可证错误或进程崩溃都会保留事实，不能改成“通过”。

用户完成正式批次后，将该目录的 `summary.json` 和 `summary.md` 交给分析；核查后再归档精简的 `RouteOpt固定性能基线结果.md`，链接原始证据。硬件、solver或原版配置改变时另建基线，重要论文实验前应同口径复测，不永久复用不同环境下的秒数。
