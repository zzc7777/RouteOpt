# 跨阶段历史定价第 19 轮

[结果与局限](../../docs/结果/DVRP跨阶段定价第19轮验证.md) · [方法导读](../../docs/实现说明/DVRP历史路线选择与提前精确定价隔离实验.md) · [第 18 轮](../dvrp-history-v2/README.md)

**先复算已有证据。** 新的独立小样本里，FU 比关闭模块节时 24.27%，配套规则 FH 节时 20.61%。复测后两者更接近。尚无证据表明大部分节省由学习产生。完整外测保留给研究者启动。

## 从项目根目录运行

在当前工作机，隔离程序、CPLEX 和 GH400/600 派生的百客户输入已经准备好。使用 Python 3.11 或更新版本、psutil 和 Windows PowerShell。外测使用 C++ 推理，无需 PyTorch。

~~~powershell
$run = '.\reference\benchmark-reference\dvrp-history-v3\run_full19.ps1'
powershell.exe -NoProfile -File $run -Action Verify
powershell.exe -NoProfile -File $run -Action Freeze
~~~

Verify 只用 Python 标准库核对文件、配对、目标、分组和节时。Freeze 首次固定输入、八组配置、求解器、动态库及依赖文件，此后仅复核，不求解。冒烟测试可单独使用 -Action Smoke，默认最多新开 9 个任务，仅对训练母本。-Action Build 只用于本机从零重建，已有评测锁时拒绝重建。源码来自本地 output/history-memory-17/study.zip 归档，依赖 VS 2022、CMake、CPLEX 22.1 及第 18 轮脚本。需要恢复数据时先按 [V2 数据准备](../dvrp-history-v2/README.md)执行 -Action Prepare -Panel GH，切勿执行 V2 的 Run。

**只有决定开启整组独立测试时才执行以下命令。** V2 与 V3 预留同一批母本。它们只构成一次检验，V3 已在同一个程序中重跑 V 和 G。打开测试结果后不能再根据它们调整方案并将同一批称作未见测试。

~~~powershell
powershell.exe -NoProfile -File .\reference\benchmark-reference\dvrp-history-v3\run_full19.ps1 -Action Run
~~~

上述命令默认完成后自行重验。需限制单次新开进程时在末尾加 -MaxJobs 100。退出码 3 表示到达额度或主机忙，稍后重用同一条命令。脚本串行运行并校验已有任务回执。期间不要并跑其他求解器、重新构建或移动项目。完成后可用 -Action Check 从原始回执和路线重新检查。没有外部已知上界，参数为 --profile aligned --resource-mode full --stage-seconds 45。

## 判读正式结果

[八组配置](src/arms19.json)固定 A、G、V、FG、FH、FU、FC、FQ，顺序由[配对程序](../dvrp-history-v2/src/full18.py)轮换并在第二遍反转。A 按原调度规则录制，所有方法用相同的当前状态和历史输入回放。24 个母本对应 10 个坐标组，计划 1,790 个正时刻，至多 28,640 次回放，另有 24 次录制。每个阶段的实际客户数另记。

1. 在 build/hp19-evaluation/gh 先查 days.csv 和 summary.json 中的到达数、证优次数、错误和失证。录制提前停止会减少可比较状态。每个已记录的未证优状态计 45 秒，缺测不补零。
2. 在 comparison19.json 核对 primary 的 FU 对 A 及同条件 FH。节时按所有正时刻的配对得分求和比较，不含初始规划、录制、进程启动、模型加载和离线训练。FC、FQ 只作次要对照。强规则 FG 与 FU 的候选空间不同，需同时看 vs_FG_pct。
3. primary_pass 还要求 24 条轨迹完整、全部计划状态到达、相对 A 不丢证优、无错误、有网络调用、FU 节时至少 20%，且 (FH − FU) / (A − FU) 至少 50%。它是项目筛选条件，不能替代逐母本和逐坐标组检查。A 不慢于 FU 时不计算份额。FH 慢于 A 时份额可超过 100%，只表示该规则造成损失。
4. parents.csv、coordinates.csv 和 paired.csv 保留个体结果。发现数值异常、错误或不可行时，先排查，不作为节时证据。初始规划和自主整日耗时另报。

## 显式历史特征消融

[特征配对](src/features19.py)使用原来的两组开发状态，保留历史候选、当期对偶、预算及后续定价顺序。FU 对 FX 比较先选序列的网络，FM 对 FQ 比较具体动作网络。两组均为前者保留历史特征、后者重训时去除这些特征。只有 FU、FQ 出现在正式的八组配置中。新增两批数据不会改变已冻结的外测设计。

[分组复算](src/maskstats19.py)从逐次记录重算相对屏蔽版的节时、两遍结果以及逐一去掉母本后的变化。见 summary19.json 中 mask19a 和 mask19b 的 feature_effect。原始记录在本机 build/hp19-evidence/mask19.zip。
[跨披露复核](src/versions19.py)以六个开发母本的 r01 至 r03 存档状态按事件序号排序，各取居中的一个，偶数个时取靠前的一个。与前两组 r04 状态不重叠。该批同时包含配套规则和强规则，依然属于开发数据。统计见 versions19，原始日志在本机 build/hp19-evidence/versions19.zip。

## 证据位置

[逐次记录](evidence/trials.csv) · [批次与哈希](evidence/panels.json) · [分批汇总](evidence/summary19.json) · [共同工作量与分组分析](evidence/diagnostics19.json) · [首测](evidence/fresh/summary.json) · [同状态补充复测](evidence/supplement/summary.json)

familydev 和 bridge19 是两个开发状态集合。fresh 是外部抽样预试，supplement 复用同一批输入。其余批次用于开发、训练和诊断，不同版本的批次不可合计为独立测试。逐次表中的 checked 记录原始检查是否通过，表内不包含完整路线。原始回执、路径和早期探索数据保留在本机 build/hp19-evidence 的 audit19.zip 与 bridge19.zip。旧训练轨迹另见 build/hp18-evidence/audit18.zip。正式实验不读取上述记录。
