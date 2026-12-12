# DVRP夜间静态瓶颈批测工具

> 状态：实现中（工具可用，完整回归未完成）
>
> 最后更新：2026-12-12

**各轮性能报告统一放在[结果目录](../结果/README.md)，当前静态筛查见[性能测试汇总](../结果/DVRP性能测试汇总.md)。** 各轮内容分别保留，不强制合并。本文件只说明工具、命令、证据和停止规则，不逐轮复制结果表或维护“下一次跑什么”的计划。

## 1. 测试范围与默认配置

入口为 `packages_dvrp/application/dvrp/test/benchmark/run_dvrp_overnight.py`。测试完整100客户静态阶段：全部时间0公开、无外部起点、CPLEX、单线程、no-u，不测试动态多起点性能，也不运行原版RouteOpt。

current沿用aligned rev7、桶图/双向、ng8、单资源、软盒、K5、EXACT1000、ng自适应、枚举、池MIP关闭和现有割调度；实际生效项以CONFIG为准，不称为原版全部加速都已开启。默认55例（不含R208）并为六代表追加core/plain，共67次；显式all56＋no-controls为完整56例current，包括R208。

core是同源码16列/前向启发式并关闭ng自适应、枚举、池MIP的组合；plain只切为普通标签。它们不是旧提交，也不是单因素固定dual消融。

## 2. 运行命令

### 对照资源和分支设置（可选，静态 Solomon）

```powershell
python -B packages_dvrp/application/dvrp/test/benchmark/run_dvrp_overnight.py --cases c101,c201,c203,c104,c204,r101,r201,rc101,rc201 --no-controls --seconds 300 --routeopt-policy
python -B packages_dvrp/application/dvrp/test/benchmark/run_dvrp_overnight.py --cases r211 --no-controls --seconds 1800 --routeopt-policy
```

每条命令使用新批次。此选项只复现[代表实例实验](../结果/RouteOpt对齐迭代验证与速度结果.md)的 DVRP 参数，不重跑原版。按原版基准的 `family` 选择：C1/R1/RC1 检查两种资源并按容量切分，其余按时间切分且采用单资源松弛。两者均使用时间桶、聚合无向分支和非学习 BKF。输入文件名不进入生产选型。脚本在每例结束时核对 CONFIG；切换策略不能复用旧批次。

仓库根目录执行完整56例、每例五分钟：

```powershell
python -B packages_dvrp/application/dvrp/test/benchmark/run_dvrp_overnight.py --cases all56 --no-controls --seconds 300
```

### R103修复候选与用户验证入口

仅跑指定实例，例如半小时R103并先做RMP门禁：

```powershell
python -B packages_dvrp/application/dvrp/test/benchmark/run_dvrp_overnight.py --cases r103 --no-controls --seconds 1800 --validation rmp
```

`--cases`可传逗号分隔名称；`all/all55`排除R208，`all56`包含。每例时限允许3—1800秒，默认300秒；内部预算预留最多5秒输出，所以300对应295，1800对应1795。构建与验证门禁不计入单例求解预算。默认6GiB进程硬限、CPU mask=1；56例五分钟最坏求解4小时40分钟，默认67次最坏5小时35分钟。时间上限改变会改变实验条件，不混算倍率。

`--validation rmp`在同一冻结源码的独立测试构建中，先运行Python核查测试、RMP及cut/CG专项，失败不启动实例；不是完整回归。只准备不开始实例可加`--prepare-only`，若同时选门禁仍会运行门禁。

## 3. 冻结和构建是什么意思

自动新建`build/dvrp-overnight-时间戳/`，复制本次需要的当前源码（包括未提交更改）、输入、核查工具和程序；运行固定副本，不使用可能过期的旧exe。CPLEX根目录从本机cache查找，也可传`--cplex-root`。

Windows编译放在短路径`build/nb-随机名/`，由`prepare-xxx/build-location.json`记录。保留此目录和批次目录，避免MSBuild长路径失败；不要为续跑手工改冻结副本或覆盖exe。通常不传`--exe`，由工具从当前源码重新准备。

保护原版和实例，研究文档不在本工具性能输入保护范围内，可由另一对话编辑。若同时修改生产源码或CMake，不能把旧批次当新代码结果。

## 4. 中断与续跑

```powershell
python -B packages_dvrp/application/dvrp/test/benchmark/run_dvrp_overnight.py --output build/dvrp-overnight-实际时间戳 --resume
```

- 必须使用终端打印的真实目录。已ready批次只用其冻结程序，不重编译、不换参数；完成的最优/超时/资源限制不重跑。
- Ctrl+C的Interrupted尝试保留，续跑新建attempt重试；正常TimeLimit不是Interrupted。
- 源码/核查工具、程序、输入、参考、电源方案或机器不兼容会拒绝混批；修复后另建批次，不用resume绕过错误。
- 正确性/监控错误会停止批次，先审查；没有ready的失败准备会保留日志，重试时新建prepare，不删除旧证据。
- 不自动删未知锁或结束其他进程；强杀Python后先核对锁内PID。
- 插电、保持同一电源模式、避免游戏或其它求解并行。工具按GUID识别电源计划，不因中英文说明变化误判。运行期间请求防空闲睡眠，退出恢复；不改电源方案，也不阻止手动合盖/睡眠。

## 5. 输出与正确性边界

| 位置 | 含义 |
| --- | --- |
| `summary.md/json` | 状态、目标/界、独立核查、CONFIG、METRICS和初步诊断队列 |
| `runs/<实例>-current/attempt-xxx/` | 命令、退出码、进程预算、stdout/stderr及执行记录 |
| `checkpoint.json` | 可续跑检查点和证据摘要；不能手改 |
| `manifest.json` | 冻结源码/程序/输入/工具、机器/电源和配置哈希；HEAD不等于实际脏工作区版本 |
| `prepare-xxx/validation-*.log` | 可选门禁构建与测试记录，只有实际通过才写验证收据 |

真实路线独立核查覆盖、起点、容量、时间窗、返场和成本，不用生产验证器作为自己的oracle。状态、有效界和参考表仍另行检查；audit=True只说明见证可行，不保证最优。超时不派车，不表示不可行。

Error/NumericalUnresolved即使有可行见证仍停止审查；METRICS在状态审查之前解析，不再因为Error提前退出而误报缺失。真的缺失/重复指标仍拒绝。RMP的`RMP_VERIFY_RETRY`诊断和数值恢复方法见[主链导读](DVRP定价主链对齐实现与导读.md#r103校验修复2026-12-09专项验证通过)。

`IntegerGapClosed`与`LpConverged`不同：前者可能尚未取得根LP闭合收据，但有效界与独立整数见证已经闭合整数gap。不要仅据root_lp_closed=false把最优结果当根失败。

计时存在嵌套，不相加作独占百分比；缺项记NA，不由超时猜瓶颈。代码级原因仍须核对，不把提示队列当因果证明。

## 6. 实现与验证入口

数据流：`main → configuration/tasks → prepare → execute → evaluate/report`。prepare固定输入/程序，execute串行控制预算，evaluate调用独立核查并检查状态/配置，report不参与求解。

- 本脚本负责冻结、队列、进程、续跑和报告。
- `test_run_dvrp_overnight.py`覆盖参数、核查、异常指标、证据篡改与续跑。
- 复用`alignment_harness.build_candidate`、`run_alignment.assess`和`run_routeopt_baseline.run_process`，不修改原版源码。
- 各轮实际通过项和性能成绩只看[统一报告](../结果/DVRP性能测试汇总.md#5-之前几轮如何变化)；旧smoke不代替新版本完整回归。
