# DVRP 列生成数据处理：验证与速度结果

> 状态：已完成（保留困难超时、R204未完成与工具覆盖限制）
>
> 最后更新：2026-11-16；冻结基线：`fd2b22d`；实验完成时未提交，随后按用户要求纳入本轮 commit/push；原始 build 日志不入库。

## 1. 实验口径

只优化当前模型的固定行信息、路线登记和 LP 列快照；不改模型、定价、分支、ng/default/CLI。接口和行为见[模块说明](../实现说明/DVRP列生成数据处理优化模块.md)及[方法导读](../实现说明/DVRP列生成数据处理流程与方法导读.md)。

环境：Windows、MSVC 19.44、C++20、CPLEX 22.1；使用现有 `build/dvrp-refactor` 的全开关配置。独立旧版从 `git archive fd2b22d packages_dvrp` 解出到 `build/cg-data-20261116/baseline`，不改旧生产源码。

三种二进制严格区分：

- **baseline**：未修改的旧生产源码。
- **observed**：只加计时/计数的旧逻辑，未加入三项优化；用于拆解开销。
- **current**：本次优化后版本，保留相同诊断字段。

正式速度实验单线程、串行、三次重复、相同输入/资源预算，不使用已知上界；第二次反转版本运行顺序。静态真实子集按原客户 ID 前缀、披露全0、无外部起点。`external20` 是20客户＋6外部起点的手工阶段，不冒充真实动态生成状态。真实披露时间的闭环另测。

## 2. 正确性与构建

| 实际执行 | 结果 |
| --- | --- |
| 改动前既有 Release 测试 | 216/216 |
| 当前全功能 Release | 223/223，约50.25秒 |
| 当前全功能 Debug | 223/223，约293.39秒 |
| 默认无solver | 26/26，含434个原实例读取 |
| 无solver算法配置 | 85/85 |
| 无solver MSVC ASAN | 85/85，不覆盖CPLEX内部 |
| 新增solver应用路径 MSVC ASAN | 七组全部通过，含1800次随机BP及Release分配故障；不插桩CPLEX内部 |
| `BUILD_TESTING=OFF`生产CLI | 六组CLI检查通过；五种分支×两后端三事件均为28 |
| 新随机阶段（种子20261116） | 100阶段×18配置；旧Release、新Release、新Debug各1800次，逐案状态/最优目标一致 |

原216项实际重跑，含有限游走ng LP、独立单路径MIP、受限CG、兄弟节点、继承、预算/中断和动态随机对照；不把历史通过次数累加成本次新增证据。新随机组最多5客户、3外部起点，对照独立完整路线MIP；ng邻域1/2，三组均实际触发281次加强。

新增七组 `dvrp_cg_data_*`：

1. 独立统计每条路线覆盖/连接次数，与 `inspectModel` 从CPLEX读出的实际系数比较；包含外部空路线、重复客户、同数字客户/起点key、显式分支行、Phase切换和非法批次。
2. span/vector登记一致，重复、空尾段、满路线库时复用旧ID、超限停止。
3. 快照逐步追加、Phase变化不复制旧列、结果独立拥有、跨节点拒绝；Release遍历10个更新分配失败位置及初次构造失败。
4. 加列后迭代上限停止：旧lambda只对应旧列；登记触发资源上限不延期。
5. 必要ng加强、满记忆退路及旧列过滤实际触发；重建中断清空旧快照并保留有效标量下界；同一会话重试通过。
6. 上述100×18随机BP，不使用生产缓存计算oracle答案。
7. 独立物理路线重放：从原始节点信息计算行驶/服务、跨阶段承诺前缀、覆盖和总需求、事件区间距离；三事件总距离28。

覆盖限制：MSVC Debug 迭代器会在部分 noexcept 移动中分配内部代理，全局分配故障注入可触发运行库终止。因此这项全分配点注入在Release执行，Debug检查正常/中断行为；不宣称覆盖CPLEX或C++运行库内部全部内存耗尽。最初ASAN因运行库不在PATH而未启动，修正PATH后85项重新实际通过；启动失败不计作通过。

## 3. 三次中位数：主要实例

均开启ng8与现有分层启发式、专属有向弧、内部30秒/外部35秒。72次（4阶段×2后端×3版本×3次）全部最优，72份整数路线通过独立核查。

| 阶段 / 后端 | 旧版秒 | 新版秒 | 新版相对旧版 |
| --- | ---: | ---: | ---: |
| C201/50 普通 | 2.098 | 1.417 | 耗时减少32.5% |
| C201/50 桶图 | 10.320 | 4.258 | 耗时减少58.7% |
| RC201/50 普通 | 1.990 | 1.584 | 耗时减少20.4% |
| RC201/50 桶图 | 3.342 | 2.777 | 耗时减少16.9% |
| C101/100 普通 | 1.756 | 1.325 | 耗时减少24.6% |
| C101/100 桶图 | 1.345 | 1.109 | 耗时减少17.6% |
| 手工20客户6外部 / 普通 | 0.003208 | 0.003274 | 略慢；毫秒级波动 |
| 手工20客户6外部 / 桶图 | 0.006234 | 0.006369 | 略慢；毫秒级波动 |

这些是进程内BP求解时间，不含启动开销；完整墙钟另在JSON记录。目标分别为360.2、684.8、827.3、40。主要实例新旧CG轮数、标签数相同；RC201/50都加强两次。没有以删除检查或改变最优目标换速度。

## 4. C201/50桶图：省掉了什么

以下为只计时旧逻辑 `observed` 与新版的三次中位数；不能把拆分项与总 `lp_seconds` 再重复相加。

| 指标 | observed | current |
| --- | ---: | ---: |
| CG轮数 | 742 | 742 |
| CPLEX优化秒 | 2.800 | 2.677 |
| 取值秒 | 0.0240 | 0.0230 |
| 数值复核秒 | 3.113 | 0.407 |
| 阶段路线登记秒 | 2.534 | 0.0453 |
| LP快照维护秒 | 0.569 | 0.0137 |
| 累计验证列数 | 3,228,769 | 3,228,769 |
| 累计登记输入列数 | 3,228,719 | 6,464 |
| 累计快照复制列数 | 3,228,769 | 6,464 |
| 固定行序列构造数 | 3,235,233 | 6,464 |

这里是单模型节点，无ng重建，所以累计计数可直接对应最终6464列。其他有重建的实验不能把“模型累计值”跨轮相加；脚本的 `prepared_*_peak` 取各模型记录最大值。

该例新增缓存108933个行条目。按本机Release的24字节vector元数据＋4字节行号粗估约0.56MiB，不含分配器开销/预留容量。进程采样峰值工作集旧20.74MiB、新21.17MiB；缓存有成本，不宣称内存也一定下降。10ms采样对毫秒级小例可能漏掉退出前峰值，不宜比较其细小内存差异。

## 5. 困难组、动态闭环和原版保护

困难组内部15秒/外部20秒，两版本×两后端×两实例×三次=24次，全部TimeLimit，均无整数见证，不能当成不可行或最优：

| 实例/后端 | 旧版 → 新版节点数中位数 | 下界中位数旧 → 新 | 解释 |
| --- | ---: | ---: | --- |
| R201/100 普通 | 1 → 1 | 0 → 0 | 未闭合根LP；定价调用423 → 435仍未完成 |
| R201/100 桶图 | 1 → 1 | 0 → 0 | 约14.96秒用于标签搜索，LP仅约0.002秒，优化数据整理无明显帮助 |
| RC101/45 普通 | 333 → 418 | 840.1333 → 844.3833 | 同预算能处理更多节点，但没有证得最优 |
| RC101/45 桶图 | 347 → 410 | 831.4667 → 833.8333 | 同上；进程采样内存中位数18.35 → 19.62MiB |

这是短预算边界筛查，不是新的五分钟规模结论。受限时间改变搜索进度，下界/列数不要求相同；没有独立全集解的大例只报告已输出证据，不宣称证明所有输出界绝对正确。

无ng控制组为R101/20、两后端、新旧三次，共12次全最优且见证通过，目标510.3。普通0.007140 → 0.007006秒、桶图0.009178 → 0.008939秒，毫秒级差异不作强性能结论。

真实动态组使用原 `c101_D_25_E_25.txt` 的前20客户，保留披露时间，每阶段30秒；两后端、新旧各三次=12次全完成，每次19阶段、最多4外部起点。228个执行阶段按独立物理路线重放核查，最终实际距离均431.7；普通耗时中位数0.019742 → 0.019228秒，桶图0.020806 → 0.020645秒。该小例不能证明大规模动态场景性能。

正式DVRP实验合计108次静态阶段（84最优、24超时）＋12次动态闭环；84份静态整数见证和12份完整动态轨迹通过独立核查，无已完成目标或可比较的界冲突。一般动态等成本路线可能导致后续距离不同，本轮此例没有出现，不能提升成通用一致性要求。

原版C204不带`-u`得到588.1，程序89.4秒、墙钟89.81秒；按整数十分之一距离、客户覆盖、容量、时间窗和返场独立核查通过。R204在180秒外部截止时仍未完成，进程已停止，不算通过、不报告不可行，也没有可核查整数见证。不是本轮数据优化修复了原版R204风险。

三批静态性能实验和最终检查，各4178个受保护文件hash均未变化，范围为原`packages/`、Java reference、参考原实例及DVRP原实例；另与插桩前保护快照比较一致。本次原版仅运行回归，没有源码变动。

## 6. 复现与原始证据

本轮所有构建/实验日志位于忽略目录 `build/cg-data-20261116/`，不提交二进制或完整终端输出：

- `baseline-release.log`、`release.log/debug.log`、对应 `*-detail.log`：旧/新完整回归。
- `default.log/nosolver.log/asan.log`：非solver配置；ASAN运行前在PATH前加MSVC `14.44.35207/bin/Hostx64/x64`，以加载 `clang_rt.asan_dynamic-x86_64.dll`。
- `asan-solver.log`、`build-asan-solver.log`、`run_solver_asan.ps1`：以`/fsanitize=address /Zi /MP2`编译新增测试及其RMP/CG/BP应用源码，单独运行七组；独立目录仅构建所需目标，CPLEX动态库不在插桩范围。
- `random-baseline/`、`baseline-random.log`、`random-comparison.json`：新测试源码对接未修改旧生产源码的1800例及逐案比较；该CMake入口仅构建对应专用目标，CTest用 `-R '^frozen_cg_data_random$'`，不把未构建的旧子目录目标计为已跑。
- `observed/instrumentation.patch`：先插桩后优化的观察版差异；`observe-runs/`是早期预跑，与编译重叠，**不纳入正式速度统计**。
- `performance-main/`：逐次日志、JSONL、输入/二进制/生产源码hash、线程/预算和保护文件检查。
- `performance-hard/`、`performance-nong/`、`dynamic/`：困难短预算、无ng和真实披露轨迹；`static/`为不带已知上界的原版回归。
- `acceptance-commands.json`：正式串行实验的完整参数；`run_acceptance.py`为本轮组合命令记录，不是生产入口。
- `protected-final.json`、`delivery-check.json`：最终文件保护、六个生产文件范围及文档链接核查；最终代码无原版/Java/实例差异。

独立构建时使用应用CMake，并开启既有全量测试选项；常用验证命令：

```powershell
cmake -S packages_dvrp/application/dvrp -B build/dvrp-refactor `
  -DCPLEX_ROOT="D:/Applications/Development Tools/CPLEX_Studio221/cplex" `
  -DDVRP_BUILD_REFERENCE_SOLVER=ON -DDVRP_BUILD_RMP_TESTS=ON `
  -DDVRP_BUILD_PRICING_TESTS=ON -DDVRP_BUILD_ROOT_CG_TESTS=ON `
  -DDVRP_BUILD_BRANCHING_TESTS=ON -DDVRP_BUILD_BRANCHING_CG_TESTS=ON `
  -DDVRP_BUILD_BP_TESTS=ON -DDVRP_BUILD_BP_SOLVER_TESTS=ON `
  -DDVRP_BUILD_SIMULATION_TESTS=ON -DDVRP_BUILD_SOLVER=ON
cmake --build build/dvrp-refactor --config Release -j 6
ctest --test-dir build/dvrp-refactor -C Release --output-on-failure
cmake --build build/dvrp-refactor --config Debug -j 6
ctest --test-dir build/dvrp-refactor -C Debug --output-on-failure
```

性能驱动仍是 `packages_dvrp/application/dvrp/test/ng/run_ng_diagnosis.py`，新增可选 `--compare-exe`、`--observed-exe`；只影响测试入口，不新增求解CLI参数。示例省略长绝对路径：

```text
--cases c201:50,rc201:50,c101:100,external20 --profiles ng8
--strategies arc --backends plain,bucket --repeats 3
--seconds 30 --wall-seconds 35
--exe <current> --compare-exe <baseline> --observed-exe <observed>
--output build/<new-directory>
```

这些测试是覆盖范围内的证据，不是所有输入的数学正确性证明；未加入Gurobi适配，也不自动修改默认ng或替用户确认M1演示验收。
