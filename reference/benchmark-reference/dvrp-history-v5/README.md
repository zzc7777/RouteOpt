# 百客户动态实例夜间实验

> 状态 已完成运行工具 · 2026-12-29 · C01–C04 · 研究副本

[实验设计与口径](../../docs/实现说明/DVRP跨阶段定价夜间运行与配对.md) · [连续求解原理](../../docs/实现说明/DVRP连续动态实例与跨阶段启发式定价.md)

## 这次怎样查看、停止或接着跑

默认批次为 `n20261229`。在 Windows 资源管理器中双击 [status.cmd](status.cmd) 查看状态。双击 [stop-after-group.cmd](stop-after-group.cmd) 请求跑完当前对照组再停。也可以直接打开本机 `build/hp21/n20261229/summary.md`。目录位于项目根目录下。运行期间不要用会锁定原文件的应用编辑 CSV，如需用 Excel 查看可先复制一份。

命令从 RouteOpt 根目录执行。

~~~powershell
$tool = '.\reference\benchmark-reference\dvrp-history-v5\night.ps1'
powershell.exe -NoProfile -File $tool -Action Status
powershell.exe -NoProfile -File $tool -Action Stop
~~~

上两条各自独立。Status 只读。Stop 会在当前四方法连续组、当前录制或当前五方法回放组结束后停止。若此时主机忙，允许先保存再停。确实需要立刻腾出资源时可改用 `-Action StopNow`，只会终止本脚本正在运行的子求解器，该次不完整日志另存，恢复时从该任务开头重算。

如需从完成的任务续跑，明确给出新的本机停止时间。示例将检查点设在 2026 年 12 月 30 日上午 9 点。该时间已过时需更改。重复使用相同批次名会读取原回执，不重复已经通过核验的任务。测试期间使用同一台电脑、同一电源模式和原有求解器版本。

~~~powershell
powershell.exe -NoProfile -File $tool -Action Start -Until 2026-12-30T09:00:00
~~~

- Start 以隐藏窗口启动独立进程，Run 在当前终端运行。默认先复核或生成计划。新批次未指定时间时取本机下一次上午 9 点。到达检查点不再开新对照组，已开始的组可超过检查点。每次阶段求解仍限 45 秒。没有自动关机或永久电源设置修改。
- `-Action Freeze` 只冻结输入、权重、二进制、脚本和队列。更改方法或输入请用新批次，不覆盖旧结果。`-MaxJobs 1` 只用于工具自检，按求解进程数量限额，可能在一个对照组中间暂停。
- `-Action Check` 只能在该批次停止后执行。它从所有正式回执和原始轨迹重新核验，不求解。输出在同批次的 `checked` 目录。未启动的任务不会被当作失败或计为零时间。遇到错误先查 `exceptions.csv` 及 `runner-*.err`。

停止后从项目根目录执行下列复核。它不会启动求解器。

~~~powershell
python -B -X utf8 .\reference\benchmark-reference\dvrp-history-v5\src\recheck21.py --batch n20261229
~~~

[离线复核](src/recheck21.py)先在 `checked` 保留原核验结果，再处理一类可重现的日志歧义。旧解析器会把 CPLEX 附言中的 `status=11` 当成正式状态。复核只在退出码、末阶段、未执行标志、阶段明细和总表均指向超时时，在临时副本中分离这段附言，然后按原程序复核全组。此类记录只能归为未完成，逐条写入 `audited/message_cases.csv`。任何其他异常均停止发布。运行中的摘要仍显示旧核验器标出的异常，最终统计以本次复核成功的 `audited` 目录为准。

[分母与计时复算](src/review21.py)导出 `audited/coverage.csv`，按初始停止、后续停止和全程完成分列。`audited/paired_days.csv` 保留逐实例共同完成的秒数、距离和状态。first、second 对应单遍，paired 为两遍都完成时先按实例平均。不同视图不能相加。

## 文件与范围

| 路径，均相对批次目录 | 内容 |
|---|---|
| queue.csv | 按顺序列出 640 个连续对照组，每组四种方法。320 条动态输入各两遍，分属 32 个母本。另有独立的固定状态回放，见 plan.json |
| plan.json、plan.sha256 | 冻结的方法、配置、阶段、输入与代码指纹。窗口时间另存 window.json |
| status.json、progress.jsonl | 当前运行状态、进程号和任务开始结束记录 |
| summary.md、summary.json | 分组汇总。先看四组是否测齐、完成率和异常，再看节时 |
| days.csv | 一次方法运行一行。outer_s 为含启动与仿真的等待秒数，dyn_s 为正时刻完整求解及交接秒数。complete 为 0 时两个时间仅表示已经消耗的部分 |
| record.csv、replay.csv | 若进入固定状态阶段，分别保存录制覆盖和同状态比较。score45 为未证优计满 45 秒的正时刻得分 |
| 各组子目录 | 实例级回执、完整运行日志与路线。终止和无回执尝试均保留。不要拼接中途断开的轨迹 |

依赖本机 Python 3.11 及以上、psutil、CPLEX 22.1，以及既有第 19、20 轮的冻结 Release 程序和模型。独立临时小样本测试用 `python -B -X utf8 reference/benchmark-reference/dvrp-history-v5/tests/smoke.py`，不要与正式作业同时运行。无求解器调用的分组与计分检查用同一目录中的 `test_overnight.py`。本工具没有开启预留 GH400/600 外测的入口。