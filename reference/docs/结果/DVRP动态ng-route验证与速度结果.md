# DVRP 动态 ng-route 验证与速度结果

> 状态：已完成（原版RC201/100异常已定位为CPLEX状态码误判；本报告保留修复前实验，不是全部对标通过）
>
> 最后更新：2026-11-15；冻结对照：`93f0c08`；本次按用户要求归档并推送，原版修复另行提交。下文“未commit/push”表示实验当时的状态。

最新结论见第6节：扩大实验后ng有明显收益，也有退化；剩余瓶颈包含列生成循环和重复读取/校验。RC201/100专项已确认：CPLEX实际求出1261.8，但原版用LP状态1判断MIP状态101，漏读新解并错误闭合至1262.2。仅副本验证接受101后恢复1261.8；正式原版不改，旧错误结果不能用于性能基准。第1—5节保留11月14日历史验证。

后续状态：用户已授权正式原版的独立修复，见 [CPLEX 最终 MIP 状态处理](../实现说明/RouteOpt原版CPLEX最终MIP状态处理.md)。本报告各节“原版不改/未修”表示这些实验发生时的状态；不改写历史结果，也不把新修复视为已重跑本报告全部对标。

## 1. 测试对象和口径

对应[ng模块](../实现说明/DVRP动态ng-route模块.md)、[详细导读](../实现说明/DVRP动态ng-route流程与方法导读.md)和[设计10及证明](../设计/M1-标准BP-DVRP/10-动态ng-route文件接口与正确性.md)。只启用已确认的单向、计次、有界ng和单调加强；RF及CLI默认仍无ng。没有双向、cuts、消弧或整数解启发式。

Windows、MSVC 19.44、C++20、CPLEX 22.1，solver线程1；性能串行运行，不与构建/CTest并行，不输入已知上界。冻结版本从`93f0c08`导出至`build/ng-route/baseline-src`，单独编译，不修改原版`packages/`。

全部原始日志位于`build/ng-route/`，不提交构建产物；脚本、固定随机种子和生成规则随源码保留。测试覆盖范围内未见未解释的目标、可行性或有效界冲突，不把测试通过称为所有输入的数学证明。

## 2. 最终构建矩阵

2026-11-15归档前重检：Release重新构建`dvrp_ng_pricing_test`及`dvrp_ng_solver_test`，运行`ctest --test-dir build/dvrp-refactor -C Release --output-on-failure -j 1 -R '^(dvrp_ng_|dvrp_(bp_tree|reference|root_cg|rmp)_status$)'`，17/17通过（12.72秒）。此次未重跑下方完整矩阵或性能实验；原版`packages/`无源码差异。

最终代码实际重跑旧203项，并加入13项ng测试。以`validation-verified/`为准，不拿早期调试批次代替最终验证。

| 配置 | 实际结果 | 覆盖边界 |
| --- | --- | --- |
| 完整Release | 216/216 | CPLEX、reader、动态、RMP、CG、BP、原独立MIP及新ng |
| 完整Debug | 216/216 | 同上 |
| 默认无solver | 26/26 | 原reader/动态等默认入口 |
| 无solver算法Release | 85/85 | 两后端、RF/弧、ng内核和树契约 |
| 无solver MSVC ASAN | 85/85 | 含ng内存/回溯；不覆盖CPLEX库内部 |
| BUILD_TESTING=OFF生产构建 | 通过 | 五策略×两后端的10次原CLI三事件运行均距离28；CLI未开启ng |

reader的434个生产TXT读取仍在原测试内；不是434次BP求解。原启发式开/关24次三事件比较也重跑通过。

复现：先按[基础重构验证](DVRP基础架构重构验证结果.md)配置既有六个build目录，然后执行：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File packages_dvrp/application/dvrp/test/refactor/run_layered_validation.ps1 -Output build/ng-rerun-validation
```

每种配置的完整CMakeCache、build和CTest日志保存在该输出目录。全功能须开启REFERENCE_SOLVER、RMP、PRICING、ROOT_CG、BRANCHING、BRANCHING_CG、BP、BP_SOLVER、SIMULATION测试及SOLVER开关，后端CPLEX。无solver算法仅开PRICING、BRANCHING、BP_TESTS；ASAN额外使用`/fsanitize=address /Zi`并设置MSVC ASAN运行库PATH。脚本会拒绝覆盖旧目录。

## 3. 新增正确性证据

新增`test/ng/ng_oracle.hpp`、`ng_pricing_test.cpp`和`ng_solver_test.cpp`。独立oracle用有界游走枚举和独立投影/资源传播，不调用生产ng过滤或支配来生成答案；完整ng LP用于核对松弛，完整elementary MIP用于核对最终真实最优解。

| 项目 | 实际检查 |
| --- | --- |
| 随机定价 | 种子20261114；100阶段、四策略、小邻域1/2，前10阶段另测满记忆；两Phase×两后端×三层，共5280次；EXACT最小rc对全集，启发式候选逐条核查且无证明 |
| 支配后缀 | 16180次可延续后缀核对，其中13268次为不同前缀间的非平凡比较 |
| 随机BP | 种子20261114；100阶段×四策略×两后端×启发式开/关×无ng/小ng/满记忆，共4800次，与全集MIP核对 |
| 手工BP | 5组实例，共240次配置交叉；覆盖分数LP、外部起点、空阶段及不可行等 |
| 受限CG | 种子891114；50阶段×四策略×两后端×启发式开/关，共800次；关闭普通加强，比较相同固定ng域的完整LP |
| 动态闭环 | 手工三事件8种ng组合均距离28；新增64次随机动态运行、192阶段逐一与MIP核查，不要求不同等价阶段解产生相同后续总距离 |
| 加强真实触发 | 专项累计普通加强2、必要加强5、满记忆退路2；核查旧列失效、父快照不变和有效旧标量下界保留 |

计数按一次最终配置执行统计，不把Release/Debug重复运行加倍包装。随机失败会保存输入；生产不调用枚举或MIP作为补救。

重要反例：在无向ab=1行下，`O-a-b-a-D`取0.5、`O-b-D`取0.5、`O-c-D`取1，客户行与分支行同时成立。ng LP的正列不能再逐条套旧1侧强制邻接；内部资源/成本复核与最终整数路线复核分开。这个反例与随机动态用例共同覆盖该边界。

还检查：零需求/零服务/零旅行时间下n次访问上限；重复覆盖与连接系数；所有分支dual；模型世代和ng版本；相同stageId但不同实际阶段；兄弟不同顺序；继承列过滤；普通加强停下仍可分支；流量大于1必要消环；满记忆退路；Phase-I重启。

中断覆盖零/极小时间、标签、图、节点、路线库、CG轮数及重建后停止，确认候选/证明不泄漏、已有有效界保留、失败后可重试、动态阶段失败不提交部分状态。这是应用层确定性测试，不声称触发了CPLEX内部所有异常或真实超时状态。

## 4. 三组串行速度对照

三组分别为：冻结elementary（旧逐列分支过滤）、新显式分支行＋满记忆、初始8/普通上限16的动态ng。启发式、批量16、标签20万、同一输入/线程/预算一致；满记忆组用于区分改用显式分支行与放松访问记忆的影响。

主批输入：C101/20、C101/25、C201/15、R101/50、RC101/20的原ID前缀静态子集，以及6/12客户、2外部起点的合成阶段。披露全0仅用于静态子集，原TXT不改；测试START行不是生产输入格式。

```powershell
git -c safe.directory=C:/Users/zczhang/Documents/Codex/2026-07-16/zhengzhong-you-routeopt-https-github-com/Cpp/RouteOpt archive --format=zip --output=build/ng-route/baseline.zip 93f0c08 packages_dvrp
Expand-Archive build/ng-route/baseline.zip build/ng-route/baseline-src
cmake -S build/ng-route/baseline-src/packages_dvrp/application/dvrp -B build/ng-route/baseline -DDVRP_BUILD_BP_SOLVER_TESTS=ON "-DCPLEX_ROOT=D:/Applications/Development Tools/CPLEX_Studio221/cplex"
cmake --build build/ng-route/baseline --config Release --target dvrp_refactor_test
python packages_dvrp/application/dvrp/test/ng/run_ng_performance.py --output build/ng-route/performance --seconds 10 --repeats 3
```

主批按四策略×两后端×三组×三次×七例，共504次。重复轮次交替正反顺序；独立检查返回路线的容量、时间窗、客户/外部覆盖、返场和距离。输入/可执行文件哈希、CPU标识及每次状态、界、时间、峰值内存、标签、支配、建图、列数、加强和分支行数均保存在metadata/results/log中。

主批504次完成，504份整数见证均独立核查通过。冻结组162最优/6超时，满记忆组154最优/14超时，ng组155最优/13超时；没有目标或有效界冲突。所有超时均来自12客户多起点例，已有成本308见证仍不等于证最优。

下表为三次程序内秒数中位数；括号为最优次数，超时样本也保留在统计中，不能据其截断时间计算加速比。

| 实例、策略、后端 | 冻结elementary | 显式行＋满记忆 | 动态ng |
| --- | --- | --- | --- |
| C101/20、专属有向、桶图 | 0.046（3/3） | 0.071（3/3） | 0.027（3/3） |
| C101/25、专属有向、普通 | 0.091（3/3） | 0.068（3/3） | 0.051（3/3） |
| R101/50、专属有向、普通 | 0.104（3/3） | 0.118（3/3） | 0.081（3/3） |
| RC101/20、专属有向、普通 | 0.283（3/3） | 0.217（3/3） | 0.175（3/3） |
| RC101/20、专属有向、桶图 | 0.409（3/3） | 0.549（3/3） | 0.479（3/3） |
| RC101/20、聚合无向、桶图 | 0.585（3/3） | 0.976（3/3） | 0.893（3/3） |
| 12客户2外部、专属有向、普通 | 6.620（3/3） | 9.203（2/3） | 9.404（2/3） |
| 12客户2外部、专属无向、桶图 | 8.723（3/3） | 10.001（0/3） | 10.001（0/3） |
| 12客户2外部、聚合有向、普通 | 10.001（0/3） | 10.000（0/3） | 10.001（0/3） |
| 12客户2外部、聚合无向、普通 | 0.825（3/3） | 1.580（3/3） | 1.545（3/3） |
| 12客户2外部、聚合无向、桶图 | 1.290（3/3） | 1.271（3/3） | 1.245（3/3） |

完整56组配置三次明细均在`performance/results.jsonl`，未只保留上表。该主批闭合LP未出现正支撑重复，普通/必要加强次数为0；仍能通过较小记忆影响支配，例如C101/20专属有向桶图标签数由4626变为3603。不能把该收益称为“反复动态消环带来的收益”；消环接线证据来自第3节专项及后续补测。

有些多起点例无可利用的重复松弛（容量本身限制路线长度），新增分支行和模型处理反而更贵。满记忆组也可明显慢于冻结组，说明不是所有差异都由ng松弛造成。亚秒样本受计时/机器状态影响，3次结果不构成稳定的普遍加速承诺。

补测`stress/`使用C201/25及C201/50、每次3秒、每配置1次，共48次：冻结8最优/8超时，满记忆8最优/8超时，ng12最优/4超时；28份见证独立核查。C201/25三组均完成，成本214.7；C201/50仅ng普通标签四策略完成，成本360.2、2.117～2.185秒，其他配置超时且无整数见证。所有已返回有效界均与已知见证相容，没有把超时解释为不可行。该50客户最优性来自完整ng定价与BP数值界，不是独立全集枚举证明；冻结组在3秒内没有给出整数最优值可对照。

```powershell
python packages_dvrp/application/dvrp/test/ng/run_ng_performance.py --output build/ng-route/stress --cases c201:25,c201:50 --seconds 3 --repeats 1
```

两批合计552次、499最优/53超时、532份整数见证核查通过。两批各4171个受保护文件哈希未变。补测也没有触发闭合正支撑消环；不要据此宣称动态加强比固定ng更快。本轮确认的是完整功能接线和这些预算下的对照结果，默认值仍关闭，不自动替换旧算法。

## 5. 原版回归与限制

原版C204/R204另行串行运行，复制程序、DLL和model资源到隔离目录，不改原源码，不用-u：C204最优588.1、程序105.1秒/进程105.62秒，3条路线独立核查成本588.1；R204在180.19秒外部截止，未取得最终解或证明，不报告不可行或回归通过。历史标签扩容风险仍保留。本批另对4171个受保护文件前后哈希核查，无变化；见`original-regression/integrity.json`及两份日志。

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File packages_dvrp/application/dvrp/test/refactor/run_scale_comparison.ps1 -Output build/ng-route/original-regression -Families c204,r204 -Sizes 100 -Modes routeopt -FixedSubset -Seconds 180
```

本轮不是五分钟规模扫描，也不是完整100客户动态求解能力证明。ng可能削弱下界、增加列生成/分支行和重建开销；普通/必要加强和满记忆退路可能消耗预算。浮点容差和CPLEX数值求解不等于有理数精确证明。Gurobi、RF+ng和多线程不在此次验证范围。

## 6. 2026-11-15：扩大实验与原因诊断

### 6.1 范围和证据

本次新增146次运行，不与前述552次相加宣传通过率。串行、CPLEX单线程、不带-u；仅测试入口和隔离副本改变，生产算法/默认值不改。筛查15秒，参数消融20秒，原版30秒，异常复现60秒；没有把未完成当不可行。遇到原版最优性矛盾后停止扩大性能矩阵，只完成异常复核及已准备的DVRP计时；没有继续五分钟扩表或三次重复统计。

| 批次（均在`build/ng-diagnosis/`） | 运行数 | 结果与限制 |
| --- | --- | --- |
| screen | 72 | 六类C101/C201/R101/R201/RC101/RC201，各30/50/100客户；专属有向弧×两后端×无ng/默认ng。无ng17最优/19超时，ng25最优/11超时 |
| ablation | 30 | C201/50、RC201/50、RC101/30及两组28客户+2外部起点；普通标签，六配置；18最优/12超时 |
| profile | 6 | 仅给RMP副本加计时；C201/50、RC201/50、RC101/30，两后端；4最优/2超时 |
| routeopt | 36 | 9个静态子集/完整实例×原程序/默认副本/固定ng/满记忆；33次报告最优、3次超时，但含下述矛盾，整批一致性检查失败 |
| routeopt-mismatch-repro | 2 | 原程序和固定ng副本重复出现1262.2与1261.8；检查再次失败，按预期保留失败证据 |

DVRP共108次，64最优/44超时，77份返回整数方案独立核查通过，未见DVRP已完成目标或有效界冲突。原版/副本35份方案本身均可行，但“方案可行”不等于其最优性声明正确。每批各4171个保护文件前后SHA256一致，原`packages/`、Java及原始实例未修改。

测试入口扩展后实际运行`ctest --test-dir build/dvrp-refactor -C Release -R 'ng_|refactor' --output-on-failure`，86/86通过；计时副本另跑`fixtures`，160次小BP核查通过。本轮没有重跑整套Debug/ASAN，不用历史216/216替代本轮执行。

多起点例由Solomon前30客户中移出首尾两个客户，将其位置、ready+service和75%/50%标准容量用作两个外部起点；剩余28客户。它们是受控阶段快照，不声称来自某次真实动态轨迹。原实例不改；测试START行不属于生产TXT格式。

### 6.2 ng是否有效：必须区分小记忆和动态加强

以下是本轮单次程序计时，不是三次中位数，不外推通用加速比；超时项不拿截断秒数计算精确倍率。

| 实例、后端 | 对照 | 默认ng | 判断 |
| --- | --- | --- | --- |
| C101/100，普通 | 无ng 5.703秒 | 1.684秒 | 同为827.3；约3.4倍，未加强，主要是小记忆定价收益 |
| C101/100，桶图 | 无ng 4.423秒 | 1.284秒 | 同为827.3；未加强 |
| C201/50，普通 | 无ng15秒未完成 | 2.080秒 | 360.2；未加强 |
| R201/50，普通 | 无ng15秒未完成 | 1.153秒 | 791.9；未加强 |
| RC201/50，普通 | 固定ng8 6.595秒、9节点 | 1.899秒、1节点 | 同为684.8；加强2次，确有动态加强收益 |
| 28客户2外部起点（RC201），普通 | 满记忆8.705秒 | 3.107秒 | 同为528.9；未加强 |

RC201/50把初始邻域改成1/4后，20秒均未完成，累计普通加强26/29次（按全树累计，单节点仍最多3次）。28客户2外部RC201例改为邻域1，57次加强、7.972秒，比默认8更慢。说明“更小的记忆”和“更多加强”会削弱初始下界、增加分支/重建，不能越激进越好。

`fixed8`只关闭普通加强，必要正确性加强仍保留；上述RC201/50固定组必要次数也为0，所以可以直接比较普通动态加强。原版的fixed组则完全跳过根节点动态ng过程，两者不能混为同一实验开关。

上轮多为亚秒小例，而且容量2的合成例不能产生3次及以上客户访问，无法评价消环收益。本轮并不支持“ng没接上/基本无效”的判断；也不支持所有实例都会快。

### 6.3 已定位的实现层开销

`lp_seconds`实际包含CPLEX优化、取解、逐列校验及保存结果。计时副本仅在这些调用外加时钟，不删检查、不改变路线/对偶/支配，结果与未计时版一致。

| 默认ng运行 | 总秒数 | CPLEX optimize | 读取/校验/保存LP结果 |
| --- | --- | --- | --- |
| C201/50，普通 | 2.180 | 0.595 | 0.451 |
| C201/50，桶图 | 8.967 | 2.507 | 2.868 |
| RC201/50，普通 | 1.888 | 0.268 | 0.238 |
| RC101/30，普通（超时） | 15.001 | 2.151 | 2.420 |

另外，C201/50桶图有739次LIGHT、1次HEAVY、1次EXACT；最终EXACT仅约0.009秒，而RMP共求742轮。C201/100普通版15秒超时时476次定价全为LIGHT，尚未得到一次EXACT证据。ng再加速最终精确定价，也解决不了这部分循环开销。

源码对应：`DVRP_RmpController::readOptimal`每轮为全部列重新构造`rowIndices`并校验；CG每轮复制全量列快照，并调用`StageSolveSession::remember`重新登记整批列。前者已有分段计时，后两者仅确认存在重复处理，尚未分别量化，不把总时间差额全归给它们。

不能简单关掉启发式：C201/50和RC201/50改成纯EXACT，20秒均未完成。更合适的候选优化是阶段级LIGHT预算/进展判断、列生成稳定化，以及缓存不变稀疏系数和增量数据处理；继续保留必要LP校验和最终独立路线复核。本轮没有实现这些改变。

### 6.4 与原版的对照，不能只归因于ng

副本源码逐项核对，只有5个文件与原版不同：输出目录、配置/总时间打印、固定/满记忆ng开关、启发式/稳定化实验开关；除明确选择的ng开关外，其他保持原配置。补丁保存于`test/ng/routeopt_ng_diagnosis.patch`，只应用到`build/`副本；默认副本与原程序的本轮结果一致。

| 静态实例 | 原版默认 | 固定ng8副本 | 满记忆副本 |
| --- | --- | --- | --- |
| C101/100 | 0.5秒 | 0.5秒 | 0.5秒 |
| C201/50 | 4.7秒 | 4.7秒 | 17.3秒 |
| C201/100 | 3.3秒 | 3.4秒 | 15.4秒 |
| R201/100 | 13.4秒 | 27.9秒 | 30秒外部截止 |
| RC101/100 | 8.8秒 | 10.7秒 | 30秒外部截止 |
| RC201/50 | 1.7秒 | 1.2秒 | 0.4秒 |

原版报告时间保留其0.1秒精度，进程墙钟另存日志。这里也出现ng有收益、动态加强无收益、甚至满记忆更快的不同情况；RC201/100因矛盾排除在性能表之外。

原版不是“本实现+ng”：还有双向扩展/拼接、稳定化、列清理、消弧、cuts、枚举、强分支/L2B等相互作用。其VRPTW配置为SINGLE_RESOURCE，DVRP当前支配比较时间和容量。原版还有`ceil(总需求/容量)`车辆数下界行，它对合法整数解冗余，却可能强化LP；DVRP没有该行。因此完整算法时间差不能当作ng一项的因果证据。原版动态ng还会先缩减邻域、DSSR恢复、按成本决定增强/回滚；当前DVRP只单调加强且逐次重建，这些是已确认的实现边界，不是遗漏开关。

### 6.5 RC201/100异常原因：最终MIP状态码误判

**原版RC201/100两次报告`UB=LB=1262.2`，默认实验副本也报1262.2；固定ng副本两次返回1261.8可行方案。** 脚本的最优值一致性断言因此失败，没有更改预期值或标为通过。

除普通独立路线检查外，`audit_routeopt_counterexample.py`用整数计算距离十分之一值`isqrt(100*(dx²+dy²))`、整数时间传播，重新证明100客户恰好覆盖一次，9条路线容量/时间窗/返场可行，也满足原版车辆数下界2，总成本12618/10。证据在`build/ng-diagnosis/rc201-counterexample.json`。这足以否定1262.2的全局最优性，**不等于独立证明1261.8全局最优**。

用户随后授权专项定位。仅在build副本的`src/main/src/solve_mip.cpp`加入观测和可选判断开关，另跑4次，已经定位原因；不需要更改ng、割、消弧、枚举或定价。

| 副本运行 | MIP原始状态／目标 | 应用层最终结果 |
| --- | --- | --- |
| 动态ng保持开启，只打印不改变判断 | 101／1261.8，MIP best bound也是1261.8 | 仍错误报告1262.2 |
| 同一程序，仅在最终MIP取解处接受101 | 101／1261.8 | 正常更新为1261.8；重复两次一致 |
| 关闭动态ng，仍保留旧判断 | 最终MIP为103；之前CG已更新UB到1261.8 | 1261.8；绕开了漏读新解的触发条件 |

原版代码中的直接因果链：

1. `packages/common/solver_interface/include/solver_cplex.hpp:34`将`SOLVER_OPTIMAL`设为`CPX_STAT_OPTIMAL`。本机CPLEX头文件明确LP最优为1、MIP最优`CPXMIP_OPTIMAL`为101。
2. `Solver::getStatus`直接返回`CPXgetstat`，没有把101转换成1。
3. `packages/application/cvrp/src/main/src/solve_mip.cpp:60`仍以`status == SOLVER_OPTIMAL`判断MIP是否成功。101不等于1，因而不调用`updateIntegerSolution`，CPLEX新解1261.8被漏读，应用仍持有旧UB1262.2。
4. 同文件`BbNode::solveMIP`在检查状态之前已设`if_terminate=true`；BBT删除节点后，`packages/branching/bbt/include/bbt_controller.hpp:258`在树空时令LB=UB，于是把旧值1262.2误报为全局最优。

实际观测行：`raw_status=101 expected_status=1 solver_objective=1261.8 solver_bound=1261.8 application_ub=1262.2 terminated=1`。9条MIP路线已输出并独立复核，接受101后输出的路线再次通过整数十分之一距离和时间核查。**本例不是ng把正确路线排除了，也不是CPLEX没找到它。** Gurobi的本地接口使用统一状态2，不能把此CPLEX适配问题推广到全部后端。

证据在`build/ng-status-diagnosis/paired/`和`confirm/`；前者故意保留旧错误判断与正确读取的对照，一致性断言按预期失败，后者两配置均1261.8通过。两批各4171个保护文件哈希不变。DVRP的`Solver::classifyStatus(raw,mip)`已区分LP/MIP，生产BP也不依赖原版枚举后MIP终结路径；本轮重跑16项状态/对照/树测试全部通过，不宣称全量回归重跑。

正式原版仍未修复。未来若修，不能把公共`SOLVER_OPTIMAL`简单改为101（会破坏LP判断）；应分别处理LP/MIP状态，并在获得合适证明后才终结节点。状态102、时限、有解/无解及异常不能一概视作已证明最优。本轮只针对101做副本因果验证，不声称完整状态修复或全部枚举正确性证明；原R204风险保留。

### 6.6 复现入口与下一步

本轮驱动位于`packages_dvrp/application/dvrp/test/ng/`：`run_ng_diagnosis.py`、`run_routeopt_ng_diagnosis.py`、`audit_routeopt_counterexample.py`；既有`dvrp_refactor_test`增加测试专用邻域/轮数/启发式参数。参数、输入与程序哈希、每次统计、原始日志、保护哈希在各批目录；没有新增生产CLI参数。

```powershell
cmake --build build/dvrp-refactor --config Release --target dvrp_refactor_test
python packages_dvrp/application/dvrp/test/ng/run_ng_diagnosis.py --output build/ng-rerun-screen --cases c101:100,c201:50,rc201:50 --profiles none,ng8 --seconds 15
python packages_dvrp/application/dvrp/test/ng/run_ng_diagnosis.py --output build/ng-rerun-ablation --cases rc201:50,ext-rc201:30 --profiles full,ng8,fixed8,ng1,ng4,exact8 --backends plain --seconds 20
python packages_dvrp/application/dvrp/test/ng/run_routeopt_ng_diagnosis.py --output build/ng-rerun-original --cases rc201:100 --profiles original,fixed --seconds 60
```

原版驱动默认使用本机已有隔离副本`build/routeopt-comparison-20261028/original`及其`compile/bin/Release/cvrp.exe`，不重新构建原`packages/`。从干净环境复现时：把原packages导出到新的build子目录，仅向副本应用上述补丁，以`ROUTEOPT_SOLVER=CPLEX`、`LABEL_ASSIGN_OVERRIDE=320000`构建；用驱动的`--copy-source`和`--copy-exe`传入新位置。补丁内其他开关默认关闭，本轮没有运行noheur/nostab组。异常复现命令应以一致性失败退出，不能把退出1包装成成功。

分段计时用`rmp_timing.patch`仅修改复制到build中的RMP文件，`rmp_profile/CMakeLists.txt`将这一个副本替换进测试目标；配置传`DIAGNOSTIC_RMP_SOURCE`绝对路径及CPLEX_ROOT。本机目标为`build/ng-diagnosis/profile-build/bin/Release/dvrp_refactor_test.exe`，驱动通过`--exe`选择。补丁已做只读`git apply --check`，不会应用到生产源文件。

专项复现需在五文件诊断副本上再应用`test/ng/routeopt_mip_status_diagnosis.patch`，只用于build副本，再构建cvrp。驱动会核对六个且仅六个副本源码差异。`status-observe`只观测；`status-accept`仅在最终MIP取解处额外接受CPXMIP_OPTIMAL；`status-fixed`仅关闭动态ng。所有开关均不属于生产CLI。

```powershell
python packages_dvrp/application/dvrp/test/ng/run_routeopt_ng_diagnosis.py --output build/status-rerun-paired --cases rc201:100 --profiles status-observe,status-accept --seconds 60
python packages_dvrp/application/dvrp/test/ng/run_routeopt_ng_diagnosis.py --output build/status-rerun-confirm --cases rc201:100 --profiles status-accept,status-fixed --seconds 60
ctest --test-dir build/dvrp-refactor -C Release -R 'dvrp_reference|dvrp_bp_tree_status' --output-on-failure
```

第一条预期因1262.2/1261.8矛盾退出1，第二条一致性通过；原始结果不改写。独立整数证据见`build/ng-status-diagnosis/recovered-witness.json`，CTest日志同目录。本轮未修改原版或DVRP生产算法，未commit/push。下一步需用户确认是否仅在对标副本正式修复完整状态处理后再做性能比较；DVRP优化方向仍是重复LP处理和分层CG控制。未执行的三次重复/五分钟扫描不算已验证。
