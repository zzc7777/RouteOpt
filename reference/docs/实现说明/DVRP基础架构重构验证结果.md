# DVRP 基础架构重构验证结果

> 状态：已完成（R204原版回归限时未完成，缺测项和限制见正文）
>
> 最后更新：2026-11-10

## 1. 对照口径

冻结提交为 `3c4bb20`，通过 `git archive` 导出到 `build/refactor-20261110/baseline/` 独立编译；实验时新版本为同一提交上的未提交R0—R3变更。随后按用户要求将源码、测试和报告纳入本地整理提交，不push；原 `packages/`、Java、原始实例不修改。

本机Windows、MSVC 14.44/VS2022、CMake、CPLEX 22.1，solver单线程，无已知上界。默认Release优化 `/O2 /Ob2 /DNDEBUG`；编译保留 `/EHsc`，`/MP2`仅影响编译并行，不启用算法多线程。所有日志根目录是 `build/refactor-20261110/`。

## 2. 验证层次与实际记录

| 检查 | 记录 |
| --- | --- |
| 冻结旧版全部CTest | 177/177，`baseline-ctest.log` |
| 纯阶段契约切片 | 178/178，`r1-ctest.log` |
| 会话/继承切片 | 179/179，`r2-final-ctest.log` |
| 缓存/工作区切片 | 179/179，`r3-cache-eh-ctest.log` |
| 新版完整Release / Debug | 各182/182，`final-{release,debug}-ctest.log` |
| 本地提交前Release复验（2026-11-10） | 重新构建并串行重跑182/182通过；`build/dvrp-refactor/precommit-20261110-ctest.log`（相对仓库根目录） |
| 默认无solver | 26/26，`default-ctest.log` |
| 无solver算法测试 | 71/71，`nosolver-ctest.log` |
| 无solver MSVC ASAN | 71/71，`asan-ctest.log`；不覆盖CPLEX内部 |
| 独立生产BUILD_TESTING=OFF | 已构建；三事件四组合各3次运行完成，实际距离28；`standalone-build.log`及`performance/new-dynamic-*.log` |

原177项并未删除；新增5项CTest包含阶段数据、节点会话、随机32配置、手工32配置、缓存/批量专测，原动态events测试扩为32配置。一个CTest可能执行多次求解，不能把182项和3200次BP混为同一计数。

100个新增阶段使用固定种子20261109，最多5客户、3外部起点，RF/专属有向弧×普通/桶图×继承开关×缓存开关×K=1/16共3200次，全部通过。每阶段用独立全集LP/MIP作oracle；冻结旧版同一驱动另跑4组合，共400次通过。单列/不继承/不缓存配置与旧版的400份状态及目标对照无差异；日志为`new-random.log`、`frozen-random.log`。不逐字比较路线、dual或节点数。失败时驱动会保存带种子、配置及完整阶段字段的 `refactor-failure-*.txt`；本轮无新增随机失败样例。

原定价随机、支配后缀、单路径MIP、随机动态等测试保留；枚举和MIP仅给期望答案，不给生产BP供应列。手工验证包括LP30/IP40、三事件距离28、20客户6外部起点、失败阶段不提交状态。

专项覆盖：同数字身份不同数据/限制、源点资源不同、兄弟节点顺序与冷暖对照、父列全禁、RouteId与模型列ID错位、独立RMP1003客户、零路线库预算、构造失败重试、模型先于环境释放、缓存预算下降/配置变化/中断重试、批次确实输出多条及最小见证、Phase变化和标签复用。

## 3. 复现入口

全功能配置需开启以下CMake选项，均不改变原静态构建：

```powershell
$switches = 'REFERENCE_SOLVER','RMP_TESTS','PRICING_TESTS','ROOT_CG_TESTS',
  'BRANCHING_TESTS','BRANCHING_CG_TESTS','BP_TESTS','BP_SOLVER_TESTS',
  'SOLVER','SIMULATION_TESTS'
$flags = $switches | ForEach-Object { '-DDVRP_BUILD_' + $_ + '=ON' }
cmake -S packages_dvrp/application/dvrp -B build/dvrp-refactor @flags `
  '-DCPLEX_ROOT=D:/Applications/Development Tools/CPLEX_Studio221/cplex' `
  '-DCMAKE_CXX_FLAGS=/DWIN32 /D_WINDOWS /GR /EHsc /MP2'
cmake --build build/dvrp-refactor --config Release --parallel 4
ctest --test-dir build/dvrp-refactor -C Release --output-on-failure -j 1
# Debug同样构建和CTest，只将配置名改为Debug。
```

默认构建使用全新目录，不开启任何DVRP测试/solver开关。无solver算法/ASAN只开启PRICING_TESTS、BRANCHING_TESTS、BP_TESTS；ASAN另加 `/fsanitize=address /Zi` 及链接 `/DEBUG`，运行时把MSVC `bin/Hostx64/x64` 放入PATH。缺DLL的首次启动已停止，不计通过；修正后实际运行记录见上表。

`test/refactor/refactor_consistency_test.cpp` 同时支持 `random`、`fixtures` 和 `performance file seconds rf|arc plain|bucket`。冻结版驱动仅定义 `DVRP_FROZEN_BASELINE` 并链接冻结源码；可复用构建入口已保存为[test/refactor/frozen/CMakeLists.txt](../../../packages_dvrp/application/dvrp/test/refactor/frozen/CMakeLists.txt)。它不修改旧算法，只读取公开结果统计。冻结步骤如下（本机若Git要求safe.directory，逐命令指定，不改全局配置）：

```powershell
git archive --format=zip --output=build/refactor-20261110/baseline.zip 3c4bb20 packages_dvrp
Expand-Archive build/refactor-20261110/baseline.zip build/refactor-20261110/baseline
cmake -S packages_dvrp/application/dvrp/test/refactor/frozen `
  -B build/refactor-20261110/frozen-repro-build `
  '-DCPLEX_ROOT=D:/Applications/Development Tools/CPLEX_Studio221/cplex'
cmake --build build/refactor-20261110/frozen-repro-build --config Release --target frozen_refactor_test --parallel 4
./build/refactor-20261110/frozen-repro-build/Release/frozen_refactor_test.exe random
```

性能运行脚本：[run_performance.ps1](../../../packages_dvrp/application/dvrp/test/refactor/run_performance.ps1)，从仓库根执行，例如：

```powershell
./packages_dvrp/application/dvrp/test/refactor/run_performance.ps1 `
  -Executable build/dvrp-refactor/Release/dvrp_refactor_test.exe `
  -Families rc101 -Sizes 20 -Seconds 30 -Tag my-rc101-20
```

脚本生成独立八列静态前缀TXT，不覆写原实例；运行四组合并检查每条返回路线的覆盖、容量、时间窗和成本。日志/JSONL含输入和可执行文件哈希、预算、状态、界、时间、标签、支配、内存采样等。旧版公开结果没有图构建次数，因此该项记null，不用估算值冒充实测。

## 4. 性能与原版静态回归

已串行完成120次静态运行：每个版本60次，其中48次Optimal、12次TimeLimit。96份整数见证全部通过独立覆盖/容量/时间窗/成本检查；最优目标值无差异。R101/50预算60秒，其余30秒，均不用-u。下表为3次时间中位数，单位秒，单元格是旧版→新版：

| 静态前缀子集 | RF＋普通 | RF＋桶图 | 专属弧＋普通 | 专属弧＋桶图 | 最优目标 |
| --- | --- | --- | --- | --- | --- |
| C101/15 | 4.486→3.100 | 3.985→2.584 | 4.468→3.109 | 3.982→2.578 | 141.6 |
| C101/20 | 均30秒超时 | 均30秒超时 | 均30秒超时 | 均30秒超时 | 未证明 |
| R101/20 | 0.0456→0.0105 | 0.1091→0.0129 | 0.0461→0.0107 | 0.1098→0.0128 | 510.3 |
| R101/50 | 45.190→2.746 | 42.688→2.177 | 38.550→2.683 | 35.768→2.147 | 1044.0 |
| RC101/20 | 7.346→0.517 | 6.973→0.523 | 7.288→0.434 | 8.790→0.428 | 382.2 |

新旧版本各另跑20客户＋6外部起点、三事件动态例的4组合×3次，共24次阶段运行与24次动态运行，分别得到路线成本40与实际距离28。

实际复用证据及取舍：

- C101/15的CG轮次由72降至16；桶图仅成功构建1次、命中14次；新加列由70增至216，批量列不是免费收益。
- R101/50的RF＋桶图轮次427→31，继承635列，成功构图1次、命中27次；节点仍为3个。不是靠漏掉分支节点加速。
- RC101/20的专属弧＋桶图继承1956列，构图1次、命中63次；轮次1610→77。路线/dual改变允许节点数不同。
- C101/20均卡在根节点首轮定价，尚没有可供复用的父列；这部分仍未解决，不把新架构解释为100客户性能保证。
- 20客户＋6起点的普通RF小例，中位数0.002715→0.002799秒，略慢约0.000084秒；桶图0.016552→0.005109秒。前者量级很小，可能来自计时噪声，不能宣称每个案例都加速。
- C101/15专属弧桶图的工作集采样中位数10.5→10.8MiB，普通RF为10.0→10.3MiB；没有隐去这些上升。R101/50专属弧桶图约13.8→10.7MiB。短于100ms的程序可能采样不到，原日志0表示缺测，不表示零内存；汇总CSV用空值表示缺测。

原始证据在`performance/<old|new>-r<1|2|3>-<实例>-<规模>/`；`performance/all-results.csv`记录每次状态/界/LP、建图、搜索耗时/轮次/新增继承列/标签/支配/内存，`performance/summary.csv`为中位数摘要，`performance-summary.log`为核对结果。老版无图次数计数器，该字段未测；新计数器和专项测试证明缓存实际被使用。工作集是采样值，并非分配字节的硬上限。

原版2496个受跟踪文件最终哈希全部一致，见`original-integrity-final.json`。第一次在空测试目录运行缺少原版默认依赖的相对`model/`资源，进程异常退出，记录在`static-original/`，不计为算法回归通过。复制模型资源到隔离目录后，原exe不改源码重跑：C204不带-u得到588.1，程序106.8秒，整数路线独立核查通过；R204在180秒外部截止未完成，已停止，未得到可独立核查的最终路线，不报告原版回归全部通过。有效回归日志位于`static-original-with-models/`，复用原Release程序、原缓存配置LABEL_ASSIGN_OVERRIDE=320000、CPLEX、单线程，不使用-u。旧R204未完成/标签扩容风险保留。

## 5. 证据的限制

这些是覆盖内的计算证据，不是所有输入的数学证明。原版回归、真实solver时限、应用层确定性停止、ASAN检查范围分别记录。批量加列可能改变等成本阶段路线，普通动态实例后续总距离不同不自动表示错误；须核查实际轨迹。阶段最优也不等于预知未来的全程最优。
