# DVRP生产割调度模块（C3）

> 状态：已完成（默认关闭；实际验证范围及性能退化见报告）
>
> 最后更新：2026-11-30（A02接线见独立说明；下方C3实测为历史记录）

> 2026-12-10增量（未编译/测试）：aligned rev5改为原版式收益/尾效应调度、6/10秒EXACT软限、Node→Arc及上一割轮回滚，旧额度调度保留为显式控制。当前配置、具体方法和门禁统一见[主链导读N3/N4](DVRP定价主链对齐实现与导读.md)，下方C3成绩不覆盖增量。

## 1. 做了什么

现在生产 BP 可以在一个节点完成精确列生成后，自动找RCC或节点记忆Rank-1，提交后重新列生成，再进行整数恢复或分支。C2初版是lm-1SRC/3SRC，当前默认范围扩展见[内核说明](DVRP节点记忆lm-SRC模块.md)及[本轮验证](../结果/DVRP默认范围Rank1验证与速度结果.md)。C3把分离/提交接进现有节点循环，没有另建搜索树，也没有改变动态调度规则。

先读本文了解开关和边界；想跟着代码走，读[流程与方法导读](DVRP生产割调度流程与方法导读.md)。数学有效性、reduced cost 和支配证明仍以[技术附页](../设计/M1-标准BP-DVRP/12a-割平面正确性与验证.md)为准。

## 2. 如何使用

通过 C++ 选项开启，生产 CLI 没有新增参数，默认仍关闭：

```cpp
BpOptions options(BranchStrategy::StartDirectedArc, PricingBackend::BucketGraph);
options.nodeCg.cuts.mode = CutMode::Both;
options.nodeCg.cuts.scope = CutScope::RootOnly;
auto result = DVRP_BpController{}.solve(stage, options);
```

| 选项 | 含义 |
| --- | --- |
| `Off` | 不自动找新割；节点已有的继承割仍执行 |
| `Rcc` / `LmSrc` / `Both` | 自动尝试对应割；不保证一定找到违反割 |
| `RootOnly` | 只在根节点找新割，子节点保留父割 |
| `EveryNode` | 每个节点都可在预算内增加或加强割 |

四种弧分支、普通标签/桶图、ng 开/关共用这一套流程；RF+cuts 明确拒绝。外部空路线的割系数为零，客户覆盖和外部起点等式不变。动态求解器接受相同 `BpOptions`，每个阶段重新创建会话，不跨阶段继承割。

## 3. 一次加割的边界

1. 只在 Cost 阶段人工量为零、EXACT 已完成并核查下界后尝试分离；必要的 ng 加强仍先执行。
2. separator 返回与当前 LP、分支、ng 和割版本绑定的候选；提交端再次核查，成功才发布不可变快照。
3. `Both` 先尝试 RCC；成功后优先 lm。每次只提交一种割的一批候选，立即重求，避免用旧 LP 连续提交两个批次。
4. 保留合法路线和已有有效标量下界，清空旧 LP/dual/闭合证据，重新建立 Phase-I/II；必须重新精确定价才能结束节点。
5. 父节点完成后，两子节点共享父割只读快照。子节点的新增/记忆扩大生成新快照，不能改变父亲或兄弟。

后续A02增加活动管理：满配额时可退出连续两次严格松弛且近零dual的割，每节点最多一次/四条，重新建立模型和精确定价，再使用原分离器补充。开关、接口、观测与测试见[活动割管理](DVRP活动割管理.md)。不是默认配额扩到32，也不改变数学有效性或派车规则。

默认每节点最多 3 个成功批次、每批 8 项更新；活动 RCC 最多 32、lm 最多 16，lm 记忆最多 32 个客户。分离与提交复核合计工作上限 2,000,000，CVRPSEP 调用分配上限 64 MiB。ng/割重建都不重新计这些额度。

软额度只停止找更多割，可以基于原有已闭合 LP 继续 BP。硬超时、库资源失败或提交错误停止当前求解；新割提交后如果重求中断，不能回用旧闭合结论。动态阶段即使已有整数见证，超时也不派车。

当前调度为Both中的另一族保留剩余额度的1/4；RCC仍为提交复核预留自身额度的1/8，lm按列池/访问量/已有行估计提交工作，并在高阶搜索时为后续轮次保留机会。未使用工作继续留在节点总池。未提交的SoftLimit可继续另一族；lm的Partial候选必须在提交端重新核查，成功后同样重求Phase-I/II和EXACT。总预算、轮次和割配额不增加。具体方法见[导读第4节](DVRP生产割调度流程与方法导读.md#4-nextcuts-做什么)，首次优化271项证据仍在[历史报告](../结果/DVRP现有lm-SRC分离优化验证与速度结果.md)；本轮协调验证单独记录，不以历史通过数代替。

## 4. 文件职责和输出

C3 没有新增生产文件；改动集中在既有接口：

| 位置 | 职责 |
| --- | --- |
| `column_generation/root_cg_controller` | `CutOptions`、分离/重求循环、批次记录 |
| `node/node_state`、`cuts/cut_controller` | 深度、不可变快照和提交工作计数 |
| `branch_and_price/bp_controller` | 子节点继承、树级汇总；仍使用原树管理器 |
| `branch_and_price/integer_recovery` | 拒收割版本不一致的闭合证据 |
| `simulation/simulation_controller` | 日志和阶段统计；不改派车状态机 |

`RootCgResult`/`BpNodeRecord` 保存批次族、结果、旧/新 revision、更新数、工作量和时间。`BpResult.cutStatistics` 汇总调用/提交/新增/记忆更新；`inherited` 是各已求节点继承割数量的总和，不是全树不同割数。`active` 和 `maxMemory` 为节点峰值，不是把各节点割数相加。`seconds` 包含分离、提交复核及A02活动检查；`managementSeconds` 是其中的子项，不重复相加。重建及再定价耗时仍在LP/定价统计中。动态 `SOLVE` 日志输出这些指标。

## 5. 验证与限制

实际验证记录见[C3验证与速度结果](../结果/DVRP生产割调度验证与速度结果.md)，包括独立全集 MIP、同域同割全集 LP、继承隔离、超时、动态物理轨迹及构建回归。

本轮Release267/267；6400次随机BP对照通过，另有实际继承树与动态中断专项。256次正式静态实验227最优、21超时、8资源上限，231份整数见证独立核查；42次真实披露闭环798阶段通过。R101/100桶图根lm的三次中位时间9.28→5.05秒，全树lm反而15.01秒。仅说明这些实例上的收益和代价，不构成普遍提速保证。C0—C3已完成需求合并到各模块说明，不保留平行需求。

不同启动列可能令退化 LP 返回不同支撑，从而选出不同割。只要求最终整数最优相同、界有效；比较 CG 数值时必须固定同一个路线域和割集合，不能强求自动选割后的 LP 值相同。

C3历史首版不含高阶/非等乘子，现支持基集上限5默认模板、双向EXACT及A02受控割退出；调度轮次和预算没有扩大。仍不含弧记忆、记忆MIP、自动回滚、跨阶段热启动、安全消弧、枚举或L2B。割可能缩小树，也可能增加定价开销，不能把接线解释为所有实例更快或RouteOpt加速全部迁完。

## 6. 终端运行完整 Solomon 56 实例

[run_solomon56.py](../../../packages_dvrp/application/dvrp/test/cuts/run_solomon56.py) 是测试脚本，不是新生产 CLI。需要 Python 3.10+，仅用标准库。默认使用现有 CPLEX 构建目录 `build/cuts-c2-20261118/full`，自动配置并增量构建 Release 的 `dvrp_refactor_test`，随后将程序和 DLL 复制到本轮输出目录；不依赖历史冻结程序。首次构建目录不存在时需 Visual Studio 2022 和 CPLEX，可用 `--cplex-root` 指定安装位置。

在仓库根目录运行，无割和加割分开执行，保持其余参数相同：

```powershell
# 今天：关闭 cuts，完整56个实例，每个最多5分钟
python packages_dvrp/application/dvrp/test/cuts/run_solomon56.py --cuts off

# 明天：根节点自动 RCC + lm-SRC；父割继续传给子节点
python packages_dvrp/application/dvrp/test/cuts/run_solomon56.py --cuts both

# 中途 Ctrl+C 后，原命令追加 --resume；已记录的超时/资源停止也跳过
python packages_dvrp/application/dvrp/test/cuts/run_solomon56.py --cuts off --resume
```

默认固定为 100 客户、所有披露时间 0、无外部起点、专属有向弧、普通标签、ng 初始邻域8、分层启发式、单线程。不使用已知上界，参考表不传给求解器。每实例内部299秒、外部300秒；最坏求解时间约4小时40分钟，另加构建/核查开销。关闭系统自动睡眠，不同时运行其它耗时实验；操作系统截止有调度延迟，不是硬实时保证。

`--backend bucket` 可另跑桶图；`--cuts lm` 只开lm；`--scope tree` 改为全树加割。**首次比较建议固定后端、范围和标签预算，不同时改变多个开关。** 按2026-11-19用户要求，本脚本默认每起点每次定价上限改为 **400万保留标签**（包含失活但用于回溯的记录），不是一次预分配400万；可用 `--max-labels 200000` 重测旧预算，允许范围1..4000000。生产 `PricingOptions` 默认仍20万，其他测试旧调用不变。10万路线、1万节点/CG迭代及Windows 6GiB进程工作集保护保持；触及资源上限不等于用满五分钟，也不等于不可行。

默认结果目录为 `build/solomon56-<cuts>-<backend>-<scope>-labels<数量>/`，如 `build/solomon56-off-bucket-root-labels4000000/`。旧20万实验目录原样保留，不用 `--resume` 把它接成400万实验。已有目录不会覆盖；重复实验用 `--output build/另一个名称`。续跑要求配置（含标签预算）、源码、输入、参考表及已保存二进制/日志指纹一致，不能在改算法后拼接旧批次。若在首次构建期间中断、尚未生成metadata，应选新目录；崩溃留下run.lock时先确认旧进程已停止再处理锁，不要并发写同一批次。

```powershell
# 400万上限、桶图、无割，保留旧批次重新测试；脚本自动增量编译
python packages_dvrp/application/dvrp/test/cuts/run_solomon56.py --cuts off --backend bucket
```

| 产物 | 如何阅读 |
| --- | --- |
| `summary.md` / `summary.json` | 每例更新完成数量、最优/超时/资源上限、可行见证及核查异常 |
| `results.csv` | 逐实例耗时、UB/LB、参考距离、核查结果、车辆数和节点数，可用于汇报 |
| `results.jsonl`、每例 `.log/.err` | 完整命令、统计及路线证据；JSONL每例刷新落盘 |
| `metadata.json` / `integrity.json` | 配置、提交、源码/输入/二进制指纹及运行前后检查 |

独立路线复核检查每客户恰好一次、容量、时间窗、返场期限和重新计算成本。最优计数还要求BP正常退出、有限UB/LB与间隙闭合。与 `reference/benchmark-reference/benchmark-reference.csv` **仅比较距离，不限制车辆数**；参考吻合不是独立最优性证明。参考差异会标记待核对，不调整预期值。超时但有解单独计数；外部强制停止可能没有输出见证。CSV被Excel占用时会提示，JSONL仍保存。

退出码：0为批次正常跑完（允许求解超时/资源上限）；2表示配置、构建、核查或参考差异待检查；130表示用户中断。判断成功数量看summary，不仅看脚本退出码。

本工具15项无solver测试通过，覆盖56文件/参考表、输入保留、错误见证、非有限界、最优与参考分离、真实子进程截止、Ctrl+C清理和部分续跑。6次短预算真实BP运行：无割普通C101/R101最优、RC101超时；lm桶图C101/R101最优；组合根普通R101最优；5份整数见证均通过核查及参考比较。日志位于 `build/solomon56-smoke-{off,lm-bucket,both}-20261119/`。这不是完整56例长跑结果，本轮未重跑生产267项回归，生产算法没有变化。

400万调整后工具测试 **17/17**：新增预算输入/传递/实际回显、错误值及变更预算拒绝续跑检查；Release测试入口重编译。12秒外部短测C101最优827.3且核查通过，C103内部11秒超时而非原20万限制，日志在 `build/solomon56-labels4m-smoke-20261119/`。另实际检查旧8参数入口仍回显20万、预算1返回ResourceLimit、非法预算拒绝及400万+Both入口正常求解。没有运行400万完整56例，也未重跑267项；不能据此承诺400万会更快。

```powershell
python packages_dvrp/application/dvrp/test/cuts/test_run_solomon56.py
```

执行方法与上下游见[导读第11节](DVRP生产割调度流程与方法导读.md#11-solomon-56-脚本怎样调用现有算法)。
