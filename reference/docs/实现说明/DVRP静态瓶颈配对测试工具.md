# DVRP 静态瓶颈配对测试工具

> 状态：已完成（脚本与短测通过；用户已完成六例三轮正式批次）
>
> 最后更新：2026-12-02

## 1. 解决什么问题

对当前 DVRP 和固定 RouteOpt 跑同一组完整 100 客户静态实例，回答「总时间差多少、主要花在 LP、定价、割还是搜索树」。本工具不改算法，不增加求解预算，不以组件数量代替性能证据。

固定六例：C101、C201、R101、R201、RC101、RC201。全部客户时间零已知、没有外部起点，仍有容量和时间窗。这不是动态多起点性能实验。

## 2. 怎么运行

在项目根目录运行：

```powershell
python packages_dvrp/application/dvrp/test/benchmark/run_static_gap.py
```

默认新建带时间戳的 `build/static-gap-...` 目录，自动冻结、构建并开始测试。六例 × 两套程序 × 三轮＝36次，每次最多五分钟，**最坏求解时间约三小时**，另加准备和构建。保持接电、同一电源模式，不并行跑其他计算。

快速筛查可加 `--repeats 1`，共12次、最多约一小时。短冒烟可用 `--cases c101 --repeats 1 --seconds 15`；短测不等于五分钟实验。

终端会打印真实输出目录。Ctrl+C 正常退出后，在同一目录续跑：

```powershell
python packages_dvrp/application/dvrp/test/benchmark/run_static_gap.py --output build/static-gap-实际时间戳 --resume
```

`--resume` 自动使用保存的实例、轮数和预算，不能改变配置；完成过的运行不会再跑，被中断的一次保留日志并另开尝试。准备未完成时会保留旧日志、重新冻结/构建；准备已完成后绝不重建。硬杀 Python 可能留下锁，此时先检查记录PID是否仍运行，不直接删运行中的锁。

只准备用 `--prepare-only`，只核验并重生成报告用 `--report-only --output ...`。第一次准备需要本机已有 `build/dvrp-gap-20261129` 原版归档及其指向的冻结构建目录；缺失时明确报错，不悄悄改用当前原版程序。CPLEX 路径默认从现有 CMake cache 获取，也可用 `--cplex-root` 指定。

## 3. 固定配置

两边均为 CPLEX、Release、单线程、无已知上界，外部300秒/6GiB；DVRP内部299秒，留出结果导出时间。硬截止受进程调度及退出清理影响，可能略超过300秒。

| 对象 | 配置 |
| --- | --- |
| RouteOpt | 固定 `routeopt-baseline-20261129`；C1/R1/RC1为容量主资源，C2/R2/RC2为单主资源；64万初始标签且可扩容；家族割记忆参数不混用 |
| DVRP | 起点专属有向弧、桶图、双向EXACT、ng8、分层定价、批量16列、全树RCC和加权Rank-1、400万标签硬限制 |
| 已启用机制 | A01中途见证、A02活动割管理（lm配额16）、A03有效软限供列（32次，首批早停关），父路线继承、桶图缓存 |
| 保持关闭 | A04平滑、A05列池MIP、A06安全消弧、A09分支试探、A10模型/基复用；A08仍用节点记忆且不缩减 |

这不是「所有可选开关全开」，而是一套可复现的当前工作配置。原版部分机制没有完整对齐，资源和模型表示也非逐项相同：例如原版车辆数下界、资源分层与DVRP不同。运行时保存实际配置回显，不能把速度差直接归因于某一个组件。

这份 **CPLEX/no-u配对诊断** 不替换既有 **Gurobi/给定参考上界/700秒主基准**，不混算倍率。

## 4. 运行流程与实际方法

入口为[run_static_gap.py](../../../packages_dvrp/application/dvrp/test/benchmark/run_static_gap.py)，原版验证在[static_gap_baseline.py](../../../packages_dvrp/application/dvrp/test/benchmark/static_gap_baseline.py)，统计输出由[既有测试driver](../../../packages_dvrp/application/dvrp/test/refactor/refactor_consistency_test.cpp)提供。[脚本单测](../../../packages_dvrp/application/dvrp/test/benchmark/test_run_static_gap.py)不调用生产路线校验。

`main → prepare → execute → assess_dvrp/原版assess → summary`。

1. `config` 接收实例、次数和预算，排除重复实例、非法数值及恢复时改参。
2. `verify_and_copy_routeopt` 核对固定tag、归档清单、原版生产源码及运行时哈希；只允许声明的家族配置差异。复制已经核验的程序到新批次，不修改或原地编译 `packages/`。
3. `prepare` 复制当前 `packages_dvrp` 源码，包括未提交的新文件；对快照独立构建 `dvrp_refactor_test`。记录HEAD和文件哈希，不能用HEAD号假装包含未提交功能。最终原子写入 `ready.json` 后才允许求解。
4. 输入转换保留 Solomon 前七列，为DVRP节点行追加披露0。例如C101仍为一个车场加100客户；原版读原七列副本，DVRP读八列副本，独立比较两者物理数据相同。
5. `schedule/execute` 按实例配对串行运行，每轮交替先跑原版或DVRP。进程监视器执行时间与内存保护，每次保留独立目录和命令。恢复只运行尚未完成的项，不覆盖旧日志。
6. `assess_dvrp` 与原版 `assess` 独立核查客户覆盖、容量、时间窗、返场和距离；检查最优状态、上下界及参考值。`cross_errors` 再检查各程序/轮次的界是否超过已验证可行方案。
7. `summary` 每完成一次即更新检查点、JSON和中文报告。只有两边所有重复都证得最优，才报告中位时间倍率，避免只统计成功样本。

例如 C101 两边都输出827.3时，工具仍逐条检查路线，不能只比较目标数字。如果DVRP超时但保留合法路线，记录为「未完成、有核查见证」，不计最优完成；若原版最优声明与这个可行方案冲突，立即停止并要求核查。

## 5. 结果怎么看

先看 `summary.md`，再保留或提供 `summary.json`。需要深入定位时再看 `runs/` 的原始日志。

- `manifest.json`：源码、程序、输入、配置、依赖和主机证据；`ready.json`：准备完成标记。
- `checkpoint.json`：可恢复的权威完成记录；`results.jsonl`：逐次机器可读记录。
- `summary.md/json`：完成数、UB/LB、独立核查、参考比较、成对中位时间和瓶颈线索。
- `runs/<实例-程序-轮次-尝试>/`：命令、stdout/stderr、进程数据、核查结果。

重点指标：根节点耗时和LP、首次整数见证时间、LIGHT/HEAVY/EXACT耗时、LP相关耗时、前后向标签数、支配与拼接次数/耗时、割提交数和记忆峰值、CG轮次、节点数和进程峰值内存。全部原始SOLVE字段进入JSON。

测试driver求解前输出 `PROFILE`；求解后输出 `DIAG_NODE` 和最多20000条 `DIAG_ITER`，`DIAG_TRACE` 明确有无截断。它们只观测已有结果，不参与定价或改变选择。`root_seconds` 是根节点总处理时间，不是纯CG时间；逐轮elapsed是节点CG本地时钟，不能当全局时间线。

各细项计时可能嵌套，不能全部相加。程序求解时间不含末尾轨迹打印，外部墙钟包含进程启动/输出。原版未提供统一精确细项的地方留空；外部强制终止也可能没有最终统计。表中「最大已测耗时项」只是定位线索，不是组件导致退化的因果证明。

## 6. 验证与限制

2026-12-01实际验证：新增30项脚本测试与原基线工具37项全部通过；冻结源码Release构建成功，既有fixtures的160次BP/独立全集对照通过；15秒预算下C101两程序均最优827.3、路线核查与参考匹配通过。完成后真实`--resume`为Pending 0，不构建、不重跑；原版/Java/实例/参考共4184个受保护文件无变化。

证据在 `build/static-gap-smoke-final-20261201/`，包含 `harness-tests.log`、`fixtures.log`、构建日志、manifest、两次求解和 `workspace-integrity.json`。较早 `static-gap-smoke-20261201` 在工具开发时触发脚本哈希变化保护，保留其记录，不作为最终验证通过批次。锁竞争也已实际拒绝同目录并发运行。

脚本交付轮没有代跑六例长实验，也没有重跑完整算法回归：生产算法未修改，只新增批测脚本/原版核验助手/单测并扩展既有测试driver的统计输出。单次C101冒烟不作为速度提升结论。

2026-12-02用户已完成 `build/static-gap-20261202-013049`：36/36最优且路线/参考核查通过，六例三次重复；[正式分析](../结果/DVRP五分钟规模与RouteOpt对标结果.md#当前固定配置三轮配对2026-12-02)记录同批倍率与瓶颈，不以本节历史短测代替正式结果。本次只读复核结果并更新文档，没有新增求解或算法改动。

重启或修改工作区算法不会改变已准备批次的程序；但核查脚本本身、冻结产物或电源/主机设置改变时，续跑会拒绝混用，需新批次。所有历史数据保留，不自动删除、commit或push。
