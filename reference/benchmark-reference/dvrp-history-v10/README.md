# 第 27 轮 · 从上一个动态阶段的路线直接做修复

> 状态 已完成隔离实现和小样本复核 · 2027-01-01 · 不连接生产

[看一次修复与算法](../../docs/实现说明/DVRP历史路线的图网络直接修复.md) · [看完整阶段结果](../../docs/结果/DVRP跨阶段定价第27轮直接修复验证.md) · [试验边界](../../docs/需求/DVRP跨阶段图网络直接修复验证需求.md)

## 只看数据

在本目录运行。第一行只需 Python 标准库。第二行还需原机器的本地日志。均不启动求解器。

```powershell
python -B summary27.py
python -B summary27.py --check-local
```

[timings27.json](timings27.json) 每种方法保存两行，分别对应正序和反序，均按 `order` 对齐。数值为 100 纳秒的整数倍，除以一千万得到秒。每个输入附待规划人数、文件摘要和已核对的最优成本。存档只收录全组证优、固定输入、无时间罚分的本轮小样本。带失败或超时的其他实验必须走原始协议。摘要与本机日志核对用途不同，摘要不能代替求解证据。

## 核对已有运行

本地原始材料在仓库根目录 `build/hp27`。旧档案、可执行文件、训练权重、编译目录和原始日志不随 Git 分发。项目其他目录还需 [v8 的冻结内核与训练归档](../dvrp-history-v8/README.md)、[v9 的历史读取和验证代码](../dvrp-history-v9/README.md)及前期冻结清单。运行记录带绝对路径和文件摘要。只有本项目的源代码不足以在新机器重建旧批次的原始回执。

```powershell
python -B build27.py --verify
python -B live_build27.py --verify
python -B queue_build27.py --verify
python -B cross_build27.py --verify
python -B archive27.py
python -B run27.py check3 --kind trace --model margin1 --passes 1 --methods A R rule whole fixed direct --verify
python -B run27.py pilot16 --verify
python -B run27.py alt16 --model margin1 --verify
python -B live_run27.py active1 --kind trace --passes 1 --methods A R manual static lock react --verify
python -B live_run27.py pricing16 --verify
python -B queue_run27.py listcheck --kind trace --passes 1 --methods A R manual whole fixed edit joint jointwhole --verify
python -B queue_run27.py menu16 --methods A P R N manual whole fixed edit joint jointwhole single --verify
python -B cross_run27.py crossed --kind trace --passes 1 --methods A R manual point fixed edit early joint --verify
python -B cross_run27.py swap16 --verify
```

`check1` 遇自然无历史状态时校验中止，修正后另取名 `check2`。之后计时入口去掉了错误禁止提前完整定价的一个检查项。`archive27.py` 比较原始驱动与归档、确认仅这一项不同，按旧回执复核跟踪。其余验证应保留上面的参数和顺序。若去掉 `--verify` 且输出不存在，运行驱动会实际求解。不要复用旧目录名启动新试验。

```powershell
python -B report27.py pilot16 --candidate direct --match fixed --controls A P R rule
python -B report27.py alt16 --candidate direct --match fixed --controls A P R rule
python -B report27.py pricing16 --candidate react --match lock --controls A P R manual
python -B report27.py menu16 --candidate joint --match manual --controls A P R manual
python -B report27.py swap16 --candidate point --match manual --controls A P R manual
python -B tags27.py
```

`report27.py` 输出两遍、逐母本、留一母本及分项时间。只在同一批内比较。`tags27.py` 核验启动列摘要，对齐报价差异，回算普通 LP 与已记录方案逐事件事后选择的结果。电源检查在仓库根路径下运行，替换不同批次的目录名。

```powershell
python -B reference/benchmark-reference/dvrp-history-v10/power27.py --path build/hp27/runs/swap16 --since 2026-12-31T12:00+08:00
```

## 如需从已固定的训练归档重建

以下是已做步骤和次序。仅在具备前置数据、输出目录未占用的独立副本执行。构建环境为 Windows、CMake、MSVC、CPLEX Studio 22.1、Release。本机驱动使用 Python 3.12.4、NumPy 1.26.4、SciPy 1.13.1、Numba 0.59.1 和 psutil 5.9.0。训练用独立环境的 PyTorch 2.6.0+cu124 和 RTX 4060 Laptop。训练入口可选 `--device cpu`，其他环境的计时和训练字节不保证相同。先构建基本程序和提取训练区，再制作不同监督。操作前确认没有占用目标目录的其他求解。

```powershell
python -B contracts27.py
python -B build27.py
python -B native27.py
python -B export27.py visits1
python -B label27.py demo1 --graph visits1 --kind native
python -B advantage27.py gap1
python -B live_labels27.py clock1
python -B joint27.py basis1
python -B teach27.py shield1
$Train = 'D:\Applications\anaconda3\envs\drl4seru\python.exe'
& $Train -B learn27.py conv1 --labels demo1
& $Train -B learn27.py margin1 --labels gap1
& $Train -B live_train27.py current1 --initial gap1 --dataset clock1
& $Train -B learn27.py team1 --labels basis1
& $Train -B learn27.py shieldnet1 --labels shield1
python -B live_build27.py
python -B queue_build27.py
python -B cross_build27.py
```

`conv1` 模仿实际提交，`margin1` 重点学习超过直接继承的编辑，`current1` 响应当前主问题价格，`team1` 侧重多次重新优化时实际用到的列，`shieldnet1` 学习压缩后仍有助于限制后续价格的编辑。图导出只处理上期列及已知事件。每次推理只用所选网络。不同监督不会串联。单批训练不调用生产求解器。

## 只做方法核验

从本目录调用。下面的离线分析依赖已固定的输入和模型，部分命令会求若干小型普通 LP。完整方向检查比基本一致性检查耗时长，均不再启动动态分支定价。

```powershell
python -B tracecompare27.py --name check2
python -B marginal27.py active1
python -B response27.py conv1 margin1
python -B switch27.py
python -B together27.py --limit 4
python -B screen27.py conv1 margin1 team1
python -B face27.py --self-test
python -B face27.py
python -B face27.py --fit-check
python -B budget27.py
python -B verifybudget27.py
python -B teach27.py shield1 --verify
python -B verifybudget27.py --model shieldnet1
python -B verifybudget27.py --fidelity shieldnet1
python -B verifybudget27.py --equivalent shieldnet1
```

`face27.py` 检查等目标最优价格集合及单列能否排除给定方向，默认是训练内验的 24 个状态。`--fit-check` 从 17 个拟合母本各取一个待规划人数处在中位位置的状态。两组不合计。`budget27.py` 改为与实际启动相同的基础列，按名额限制每个动作，逐个重求目标值和价格上限。脚本中的离线参照使用事后提交的列，不能直接在线使用。`verifybudget27.py` 无参数核对 C++ 启动数据，带模型时先核对训练来源，再进行同口径筛选。`--fidelity` 仅核对当前模型能否复现教师的指令与区间。`--equivalent` 允许来自另一母序、同起点同覆盖且不更贵的列。

原始证据分放在 `build/hp27/{native,graph,imitation,quotes,models,actors,runs,revisions}`。训练的二进制输入和监督各有摘要。计时的计划、原始回执、配对明细和汇总分别见 `runs/<批次>/{plan.json,p*/b*/*/receipt.json,trials.csv,paired.json}`。跟踪结果见 `runs/<跟踪批次>/{witness.csv,witness}`。四个构建目录为 `hp27-core`、`hp27-priced-core`、`hp27-list-core` 和 `hp27-cross-core`，各有 `digests.json`。
