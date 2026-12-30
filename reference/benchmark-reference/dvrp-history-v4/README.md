# 连续动态实例计时工具

> 状态 已完成 · 2026-12-29 · 第 20 轮开发验证

[逐例结果和局限](../../docs/结果/DVRP跨阶段定价第20轮连续求解.md) · [方法与数据流](../../docs/实现说明/DVRP连续动态实例与跨阶段启发式定价.md)

一次运行从时间 0 求解到全部返场，或在一个阶段未能证优时停止。用 `outer_s` 看实际等了几秒，用 `dyn_s` 看全部正时刻的完整求解累计时间。优先看 `complete`。停止记录的两项时间仅表示已经耗掉的时间。

## 在项目根目录操作

Windows PowerShell，Python 3.11 及以上。第一条命令只用标准库复核随包逐例数据，不运行求解器。

~~~powershell
$tool = '.\reference\benchmark-reference\dvrp-history-v4\run_days20.ps1'
powershell.exe -NoProfile -File $tool -Action Verify
~~~

本机已编好独立的 Release 求解器。新跑需要 psutil、可用的 CPLEX 22.1 及本仓库的第 18、19 轮研究代码与权重。示例为一条百客户轨迹的网络版和三方法对照，分别写到不同批次目录。更改实例、方法、时间限制或披露版本请同时换批次名。

~~~powershell
powershell.exe -NoProfile -File $tool -Action Run -Cases c107 -Arms FU -Batch one-fu
powershell.exe -NoProfile -File $tool -Action Run -Cases c107,c207,r109 -Arms A,FH,FU -Batch first-three
powershell.exe -NoProfile -File $tool -Action Check -Batch first-three
~~~

- A 关闭历史加速，FH 用规则选历史序列，FU 用冻结网络选历史序列。方法配置复用 [arms19.json](../dvrp-history-v3/src/arms19.json)。研究工具还保留 FG、FC、FQ、FM 的可选入口，本轮连续测试仅运行 A、FH、FU。
- 默认单阶段限时 45 秒，`-Limit` 修改的是每次求解的上限。不开启已知上界。初始无客户仍做一次求解。每次披露后使用上一次自己的状态、路线和列池，不能混用回放文件。
- 运行时检查其他同类求解器及主机负载。批次中断时重复原命令，已有回执会保留。使用 `-MaxJobs 1` 可限制在一次新运行，可能只拿到一部分方法的结果。用原命令去掉这一参数才能完整核验与汇总。
- 详表保存到 `build/hp20-runs/<批次名>/days.csv`。同目录的 `input_overlap.csv` 核对状态和同成本分歧，`summary.json` 记录覆盖、停止、共同完成子集和各类时间。缺失或矛盾的记录会阻止完整汇总。不要把不同批次加入同一分母。
- 以下为第 20 轮的复现实验。只会使用已接触的开发或计时样例，无正式外测入口。`examples` 专门选了此前已完成、初始有客户的旧轨迹，存在选择偏差。`pilot` 依赖本机 `build/hp19-evidence/audit19.zip` 内已公开的预试输入。两者均单列。

~~~powershell
powershell.exe -NoProfile -File $tool -Action Run -Panel dev -Cases all -Disclosure 4 -Batch days-dev
powershell.exe -NoProfile -File $tool -Action Run -Panel dev -Cases c107,rc207,c207,rc107,r109 -Arms FU,FH,A -Disclosure 4 -Batch reverse-five
powershell.exe -NoProfile -File $tool -Action Run -Panel examples -Cases all -Disclosure 3 -Batch days-initial
powershell.exe -NoProfile -File $tool -Action Run -Panel pilot -Cases all -Disclosure 1 -Repeats 2 -Batch days-pilot
~~~

## 重建与核验

- 仅在本机缺少独立求解器时才需 `-Action Build`。脚本从 `output/history-memory-17/study.zip` 及第 18、19 轮脚本重建 `build/hp20`，依赖 CMake、Visual Studio 2022 与 CPLEX 22.1。现有正式评测锁和生产构建不变。
- `-Action Smoke` 测试 C107 的 A、FH、FU 和禁止混用回放等约束。对已完整运行的开发组可用 `python -B -X utf8 reference/benchmark-reference/dvrp-history-v4/src/negative20.py build/hp20-runs/days-dev` 检查反例。
- 本轮原始运行日志和回执保存在本机 `build/hp20-evidence/day20.zip`，仓库保留汇总、逐例数据、逐阶段数据和校验摘要。[两遍配对](evidence/paired04.json)给出按实例先平均、再跨实例合计的结果。[开发组逐事件表](evidence/dev04/events.csv)中 stage 0 是初始求解，之后依次为披露事件。运行 `python -B -X utf8 reference/benchmark-reference/dvrp-history-v4/src/verify_archive20.py` 可从归档逐日核验，不求解。
- 运行时间取决于计算机负载。一天内的调度路径也可能因为等价最优方案不同而变化。因此本轮仅用于估计真实使用耗时和说明结果敏感性。固定状态配对、正式留出评测及旧版本可分别查阅 [V3](../dvrp-history-v3/README.md)、[V2](../dvrp-history-v2/README.md)、[V1](../dvrp-history-v1/README.md)。