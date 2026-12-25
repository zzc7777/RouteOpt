# DVRP 客户与外部车辆混合 R1C 实现与使用

[需求](../需求/DVRP客户与外部车辆混合R1C需求.md) · [接口设计](../设计/DVRP混合R1C接入设计.md) · [分离方法](../研究/模型和割平面/统一路径索引建模/混合R1C/4-统一-混合R1C的分离方法.md) · [记忆构造](../研究/模型和割平面/统一路径索引建模/混合R1C/5a-统一-记忆构造与违反量保持.md) · [标签与定价](../研究/模型和割平面/统一路径索引建模/混合R1C/6-统一-标签与定价.md)

**默认关闭混合割。** 在 `aligned` 配置中，`--mixed-r1c on` 允许普通客户割与混合割联合分离，`--mixed-r1c only` 只允许含车辆乘子的混合割。六轨迹脚本默认在时刻 0 统一使用普通客户加权 lm-SRC，随后比较无割、普通和纯混合三组。

## 1. 构建与快速核对

在仓库根目录使用 PowerShell。以下为本机 Visual Studio 2022、CPLEX、Release 的独立构建目录。

```powershell
$src = 'packages_dvrp/application/dvrp'
$b = 'build/mixed-r1c'
cmake -S $src -B $b -G 'Visual Studio 17 2022' -A x64 -DROUTEOPT_SOLVER=CPLEX '-DCPLEX_ROOT=D:/Applications/Development Tools/CPLEX_Studio221/cplex' -DBUILD_TESTING=ON -DDVRP_BUILD_SOLVER=ON -DDVRP_BUILD_BP_SOLVER_TESTS=ON -DDVRP_BUILD_PRICING_TESTS=ON -DDVRP_BUILD_ROOT_CG_TESTS=ON -DDVRP_BUILD_RMP_TESTS=ON -DDVRP_BUILD_SIMULATION_TESTS=ON
cmake --build $b --config Release -j 6 --target dvrp_solve dvrp_mixed_r1c_test
ctest --test-dir $b -C Release --output-on-failure --no-tests=error -R '^dvrp_mixed_r1c_'
```

[动态测试输入](../../../packages_dvrp/application/dvrp/test/cuts/mixed_r1c_triangle.txt)的第一阶段只有一位客户。在时刻 5，新公开两位客户。原车完成承诺任务后剩余容量为 1。使用完整资源，关闭枚举和主动 RCC 分离，隔离混合割相对于普通客户加权 Rank-1 的作用。

```powershell
$solver = '.\build\mixed-r1c\Release\dvrp_solve.exe'
$sample = '.\packages_dvrp\application\dvrp\test\cuts\mixed_r1c_triangle.txt'
foreach ($mode in 'off','on') {
    & $solver $sample --profile aligned --resource-mode full --enumeration off --cuts lm --lm-scope per-start --mixed-r1c $mode --stage-seconds 10 |
        Select-String '^(STAGE |ROOT_CUT |METRICS |SUMMARY )|priced_mixed_r1c='
}
```

| 时刻 5 的阶段结果 | 普通客户加权 lm-SRC | 同配置另加混合 R1C |
| --- | ---: | ---: |
| 根节点定价下界，四舍五入 | 20 | 30 |
| 处理节点数 | 5 | 1 |
| 阶段可调整路径最优成本 | 30 | 30 |
| 全程实际行驶距离 | 40 | 40 |

三条半值列分别为外部车单独服务客户 2、外部车单独服务客户 3、原始车场同时服务两人。两客户行和一车辆行各乘 $1/2$ 时，三列的系数均为 1，违反量为 $1.5-1=0.5$。完整定价给出约 30 的下界，与已验证的整数解闭合。开启组在 CLI 中返回 `IntegerGapClosed`，此时 `root_lp_closed=false`，应读取 `root_lower_bound`。专项测试还用完整路径 LP、整数模型和手工安装同一割后收敛的列生成进行了核对。

**资源模式影响根下界。** 对同一输入，若改用 `aligned` 默认的 `--resource-mode single`，开关两组根下界均为 20，均处理 5 个节点。此时外部车辆容量在主问题中按列权重约束。外部车同时服务两人、外部车直接返场、原始车场服务两人各取 $0.5$，加权外部车载荷为 1，三列的混合割系数为 1、0、1，左端恰好为 1。这个分数解可以解释该模式下的差异，不能用于实际执行。

[时间窗测试输入](../../../packages_dvrp/application/dvrp/test/cuts/mixed_r1c_window.txt)将容量改为 3，承诺任务在 22 完成。两位新客户最迟在 30 开始服务，每次服务用时 10。原始车场路线可以在 15 和 25 开始服务，外部车即使在 22 开始第一次服务，第二次也要等到 32。因此在 `--cuts both` 下，`single` 与 `full` 两个模式都观察到了 20 到 30 的根下界变化及 5 到 1 的节点数变化。两份输入的所有配对运行均得到相同的阶段整数目标 30 和全程距离 40。

## 2. 配置与对照口径

| 选项 | 默认值 | 含义 |
| --- | --- | --- |
| `--mixed-r1c` | `off` | `on` 要求 `--cuts lm` 或 `--cuts both`。`only` 要求 `--cuts lm --resource-mode full`。两种模式均要求分起点记忆，省略 `--lm-scope` 时自动启用 `per-start` |
| `--mixed-pairs` | 8 | 每辆车保留的双向差集初始对上限，合并后不足时用全局同访和编号补齐 |
| `--mixed-width` | 32 | 三、四客户逐层扩展时保留的候选集合数上限 |
| `--mixed-updates` | 8 | 每轮可选混合行更新上限，包含旧行扩记忆。还受全局割配额和标签状态配额限制 |
| `--initial-cuts lm` | 不覆盖 | 仅时刻 0 使用普通客户 lm-SRC，覆盖混合开关及其选割策略 |
| `--mixed-selection compact` | 不开启 | 仅用于 `only` 组，在本轮筛除非零列系数和右端完全相同的重复候选。同违反量时优先记忆总量较小的割 |

三个数量参数须为正整数，仅开启混合割时使用。这些值是首版搜索预算，尚未调优。分起点配置沿用 RouteOpt 切割调度和双向桶图定价。**公平对照要在两组都显式指定 `--lm-scope per-start`**，否则同时改变了普通割的记忆策略。

## 3. 分离与记忆的执行顺序

1. [节点割循环](../../../packages_dvrp/application/dvrp/src/column_generation/src/node_refinement.cpp)在允许分离的节点和轮次，将本次已定价 LP 的列、变量值、已有割和工作预算传给 [separateLmSrcCuts](../../../packages_dvrp/application/dvrp/src/cuts/src/cut_controller.cpp)。客户使用阶段局部编号，车辆沿用稳定的 `startKey`。键 0 表示原始车场。每次使用当前 LP，不依赖上一阶段的整数解。
2. [Rank1Cuts::separate](../../../packages_dvrp/rank1_cuts/src/lm_src_controller.cpp)先重新检查已有行，再调用 [Mixed::discover](../../../packages_dvrp/rank1_cuts/src/mixed_r1c.cpp)。客户和车辆合计至多五行。两客户逐对检查，满足二元访问条件时用正值列的客户覆盖量及同访、两种单访的总量上界筛选。存在正值重复访问时，对相应客户对停用这项筛选。
3. `Support::expand` 从同一车辆两种互斥访问模式产生的客户对出发，逐层加客户。中间层只比较双向差集得分。目标层先排满足连通条件的候选，再按得分和客户编号排序，最后截断。客户同访统计覆盖全部起点，同一条列只计一次，无须路径上相邻。
4. `Evaluator::evaluate` 使用实际访问次数计算分子。对每个客户集合、行数组合与模板，遍历不重复的客户乘子分配。`match` 用至多三个车辆乘子位置的子集动态规划，逐车更新已占用位置的最大增益，每辆车最多使用一次。全部外部车都参与匹配，提供初始对的车可落选。匹配在给定客户及其乘子后最优，整个客户搜索仍是启发式。
5. `Mixed::growMemory` 对每个起点独立构图。完整前缀余数从该车分子或零开始。终值以上的余数、自身逆序对应强制记忆，其他逆序对生成冲突边。先保留基础客户、旧记忆和强制节点，再按剩余度数贪心覆盖并反向删冗余。无支持列的新起点只保留基础客户。该方法保证可行，不保证记忆最小。
6. 混合割新行或扩张行在分离时和提交时分别复核。每条非零列的有限记忆系数须等于完整系数，包括极小正值与求解器容差内的负值。复核后用原 LP 值重算违反量。记忆超限时放弃候选，超过硬截止时间时丢弃中断批次，软工作上限只允许发布已经完整验证的候选。

7. 纯混合组可显式开启 `--mixed-selection compact`。候选按真实违反量降序，同分优先各起点记忆客户数之和较小者，再按分母和候选到达次序。同一批中，右端和全部非零列整数系数完全相同的行只接受第一条通过配额检查的候选。本轮以外不沿用该筛选记录，未选中的行仍可在下一轮参与。详见[六个动态阶段的诊断](../结果/DVRP纯混合R1C选割与定价耗时诊断.md)。

## 4. 主问题、定价与终结

- [CutDefinition](../../../packages_dvrp/common/cuts/include/cut_data.hpp) 中 `vehicleWeights` 决定入选车辆与分子，`byStart` 决定不同起点的记忆规则。客户、车辆、各自分子和分母共同标识割。记忆扩张保留割 ID，[RMP](../../../packages_dvrp/application/dvrp/src/node/src/rmp_controller.cpp) 更新已有列，后续列通过同一系数函数加入。每条混合割共用一行、一个右端和一个对偶。
- [前向定价](../../../packages_dvrp/application/dvrp/src/pricing/src/labeling_common.cpp)在实际起点的标签中保存一次车辆分子。执行车等式的对偶仍单独扣除。后向从零开始，转移计划只在记忆兼容时共享。原有非负进位费用、余数支配补偿和[双向拼接](../../../packages_dvrp/application/dvrp/src/pricing/src/labeling_bidirectional.cpp)继续适用，起点直接接后缀的特殊路径也计算进位。直接返场系数为零。
- 普通客户割可独立转为弧记忆，混合割保持节点记忆。退割并集检查、记忆收缩与节点继承保留车辆身份。[改善域枚举](../../../packages_dvrp/application/dvrp/src/enumeration/src/node_enumeration.cpp)复用定价状态，[最终 MIP](../../../packages_dvrp/application/dvrp/src/heuristics/src/pool_mip.cpp)在完整取整前补入每列所属车辆的分子。

## 5. 批量配对命令与日志

### 5.1 三组速度对照

使用[三组对照脚本](../../../packages_dvrp/application/dvrp/test/cuts/run_mixed_r1c_comparison.py)。在仓库根目录运行，依赖 Python 标准库和第 1 节的 Release 目标。

```powershell
python -B packages_dvrp/application/dvrp/test/cuts/run_mixed_r1c_comparison.py --seconds 600
```

每条轨迹每组限时 600 秒，18 次串行求解最多约 3 小时。若要将**整批**限制在十分钟内，将 `--seconds 600` 换成 `--batch-seconds 600`，事先等分后每次 33 秒。整批预算不足以再运行一次时停止，剩余项不计为超时。短时试跑可能没有共同完成的轨迹。

| 组别 | 求解器选项 | 用途 |
| --- | --- | --- |
| off | `--cuts off --mixed-r1c off` | 无割基线 |
| lm | `--cuts lm --mixed-r1c off` | 普通客户加权 lm-SRC |
| mixed_only | `--cuts lm --mixed-r1c only` | 纯混合 R1C，正时刻无外部车辆时关闭割 |

三组统一使用 `--initial-cuts lm --profile aligned --resource-mode full --lm-scope per-start`，不输入已知上界，不启用 RCC。表中策略仅用于正时刻。历史 `--combined` 使用旧的三组配置，不统一时刻 0，混合组同时使用普通客户割，不能与纯混合对照混用。

脚本可追加 `--mixed-selection compact`，也可独立指定 `--mixed-updates N` 调节每轮更新上限。两者只传给 `mixed_only`，与 `--combined` 互斥。单独评价选割效果时保持 `--mixed-updates` 不变。脚本核对 CONFIG 中的请求参数和每阶段 STAGE_CUTS，发现策略不符时停止。

1. `samples` 在 [event_v1 清单](../../../packages_dvrp/application/dvrp/instance/chen_xu_2006_event_v1/manifest.csv)中固定选取 rc103、r102、c201、rc202、r201、c104 的第 1 条轨迹并核对文件摘要。每例连续跑三组，六种先后顺序各一次。以 rc103 为例，初始 50 客户，三组各自从零时刻开始，预期经历 51 个决策阶段。
2. `execute` 在单阶段时限之外按整条轨迹计时，到时终止当前求解进程，保留已刷新日志。`read_run` 核对 CONFIG、割统计、退出码、SUMMARY、已完成阶段数和服务人数。外层超时可能缺少最后一阶段的定价和割统计。
3. `report` 每次运行后更新 `build/mixed-r1c-bench/sample-only-时间戳/` 下的 `summary.md`、`runs.csv` 和 `stages.csv`。`plan.json` 保存输入与可执行文件摘要、预算和完整命令，另存各组的标准输出和错误日志。报告首表按实例比较三组的**动态求解时间**。重点看动态 `lm / mixed_only`，大于 1 表示纯混合组更快。各项加速比仅对两组都完整结束且该项耗时为正的轨迹取几何平均。静态加速比排除初始客户数为零的轨迹，仍保留其耗时记录。
4. 轨迹可能因等价解分化。脚本用 STAGE 和全部 START 记录的摘要核对动态状态，单列 lm 和 mixed_only 共同完成的同状态外部车辆阶段，并检查目标差异。`priced_mixed_stages` 统计根节点日志中出现混合割定价证据的阶段数，未记录不排除其他节点用割。

| `runs.csv` 时间字段 | 统计口径（秒） |
| --- | --- |
| `static_s` | 时刻 0 的初始规划求解时间，含空初始阶段 |
| `dynamic_s` | 所有正时刻阶段的求解时间之和，包括尚无外部车辆的阶段 |
| `solve_s` | 静态和动态两项求解时间之和 |
| `wall_s` | 整个进程耗时，包含启动、读入、求解、事件推进、日志和退出，限时按此项执行 |
| `completed_dynamic_s` | 已成功完成且有计时记录的动态阶段累计耗时，配合 `completed_dynamic_stages` 核对进度 |

`stages.csv` 的 `phase` 由 `STAGE time` 划分，阶段求解耗时取 `METRICS elapsed_seconds`。例如 rc103 的静态时间取第 0 阶段，动态时间累计第 1 至 50 阶段。未完成轨迹的 `dynamic_s` 和 `solve_s` 留空。动态阶段超时时保留已完成的静态时间。

可加 `--dry-run` 校验清单并打印计划，或用 `--smoke --seconds 10` 切换为两份三客户输入。六次冒烟已通过，结果保存在单独的 `smoke-only-时间戳` 目录。[离线测试](../../../packages_dvrp/application/dvrp/test/cuts/test_mixed_r1c_comparison.py)覆盖限时、配置核验、阶段分类、部分日志和配对统计。正式样本结果以实际运行的报告为准。

### 5.2 保留 RCC 的两组配对

下面的 PowerShell 命令按清单筛选轨迹，两组串行运行。可替换 `base` 和 `replicate` 范围。保持同一资源模式、普通客户割配置、机器负载与时限。**300 秒是单阶段时限**，整条轨迹可能包含许多阶段。该命令仅供后续运行，本次没有执行正式批测。

```powershell
$solver = (Resolve-Path '.\build\mixed-r1c\Release\dvrp_solve.exe').Path
$data = '.\packages_dvrp\application\dvrp\instance\chen_xu_2006_event_v1'
$out = New-Item -ItemType Directory -Path ("build\mixed-ab-" + (Get-Date -Format 'yyyyMMdd-HHmmss-fff')) -ErrorAction Stop
$files = Import-Csv (Join-Path $data 'manifest.csv') | Where-Object { $_.base -in 'rc103','r101' -and [int]$_.replicate -eq 1 }
$resource = 'single'
foreach ($item in $files) {
    $instance = Join-Path $data $item.file
    foreach ($mode in 'off','on') {
        $name = "$($item.base)-$($item.replicate)-$resource-$mode"
        $log = Join-Path $out.FullName "$name.log"
        $err = Join-Path $out.FullName "$name.err"
        & $solver $instance --profile aligned --resource-mode $resource --cuts both --lm-scope per-start --mixed-r1c $mode --stage-seconds 300 1> $log 2> $err
        $exitCode = $LASTEXITCODE
        Write-Host "$name exit=$exitCode log=$log"
        Select-String -LiteralPath $log -Pattern '^(SUMMARY|WALL) '
    }
}
```

| 记录 | 解释 |
| --- | --- |
| `CONFIG` | 核对资源模式、`lm_scope`、`mixed_r1c` 与三个预算。关闭时省略新增字段，保持原配置标识 |
| `METRICS` | 阶段各节点合计。混合搜索统计为 `mixed_evaluations`、`mixed_violated`、`mixed_selected` 和 `mixed_search_seconds`。计时只含新基础集合搜索和匹配，记忆、提交和后续定价另计 |
| `ROOT_CUT` | 根节点每轮的初始对数、模板评价次数、完整割违反候选数、混合入选数、整批更新数和回滚标志。`mixed_selected` 含扩记忆，不能当作最终保留的新行数 |
| `ROOT_PROGRESS` | 有精确定价证据且含混合行时，`priced_mixed_r1c` 报告其中的混合行数。`priced_lm` 包含普通及混合行。未出现混合统计时应同时检查是否有外部车、是否到达分离阶段 |
| `SUMMARY` 与 `WALL` | 每条轨迹是否完成、实际行驶距离及墙钟时间。须保留超时与未完成记录 |

完整轨迹可能因等价整数解的选择而产生不同后续状态。要比较某个阶段的根下界，应核对该阶段客户、起点、时间和剩余资源一致。单个固定列池的变化、精确定价后的根下界变化及整树耗时分别报告。

## 6. 验证范围

[专项测试](../../../packages_dvrp/application/dvrp/test/cuts/mixed_r1c_test.cpp)覆盖车辆身份、直接返场、ng 重复访问、前缀强制记忆、逆序冲突、记忆收缩、最窄候选扩展、条件最优分配、RMP 回填与新列、弧记忆转换隔离、双向定价、枚举和 BPC。用 24 组四客户支持列对照穷举，核对 96 个正违反的最优分配结果，其中 51 个涉及多辆车。该规模保留所有客户对，不能推断截断搜索的召回率。

本次使用 CPLEX Release，无已知上界。53 项测试全部通过，其中 11 项为混合割专项。以下为小规模回归清单，覆盖新功能及原有客户割、定价、列生成、分支和配置。未运行批量轨迹、Gurobi 对照或参数调优。

```powershell
cmake --build build/mixed-r1c --config Release -j 6 --target dvrp_mixed_r1c_test dvrp_solve dvrp_solver_profile_test dvrp_cut_pricing_test dvrp_cut_cg_test dvrp_cut_bp_test dvrp_node_enumeration_test dvrp_lm_src_test dvrp_rank1_default_test dvrp_arc_memory_test
ctest --test-dir build/mixed-r1c -C Release --output-on-failure --no-tests=error --timeout 90 -R '^dvrp_(mixed_r1c_.*|rank1_default_.*|lm_src_.*|solver_profile_.*|arc_memory_(automaton|construction|shrink|limits|separation)|cut_pricing_(lm_fixtures|lm_isolation|lm_dominance|lm_suffixes|prepared)|cut_cg_(lm_matrix|lm_memory|lm_automatic|lm_partial|rank1_manual|lm_ng_rebuild)|cut_bp_(fixtures|inheritance|routeopt_schedule)|node_enumeration_final_mip)$'
```
