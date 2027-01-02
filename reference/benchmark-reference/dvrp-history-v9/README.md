# 第 26 轮 · 从上期真实列保序修复

本目录用于隔离研究，与第 25 轮已冻结的求解器、模型及外测分开。离线诊断与拟合仅使用已登记的训练母本，在线开发验证使用另行登记的验证母本。参见[需求](../../docs/需求/DVRP上期路线成对修复验证需求.md)及[方法说明](../../docs/实现说明/DVRP上期路线保序修复与报价.md)。

### 在仓库根目录运行

```powershell
$h = 'reference/benchmark-reference/dvrp-history-v9'
python -B "$h/coverage26.py"
python -B "$h/order26.py" selfcheck
python -B "$h/component26.py" selfcheck
python -B "$h/exchange26.py" selfcheck
python -B "$h/family26.py" build
python -B "$h/family26.py" test
```

编译和小规模穷举只需本地 C++17 工具链及 CMake。Python 沿用第 25 轮研究环境。读取训练归档还需第 25 轮的 `repeatp` 特征导出与本机 `build/hp22` 的训练快照及价格记录。缺少原始文件或哈希不符时应先恢复原归档。

```powershell
python -B "$h/diagnostics26.py"
```

依次检查新客影响的旧路线、单客移交与交换、连续片段、原生提交列的保序见证、编译与穷举、灵活起点与插入、强制至少保留两位旧客的对照。可在末尾指定一个或多个任务 `component moves blocks structure build flexible strict`。日志和源码摘要各自写到 `build/hp26/diagnostics` 的新子目录下。它不启动求解器。为避免干扰其他实验的计时，在两场计时之间运行。

`passes.csv` 和 `added.bin` 未包含在旧训练数据的原始签名内。用当期签名文件核对可比价格、调用层级、根定价总时长、列和资源。新生成的哈希仅固定本次审计所读字节。标有 `hindsight` 的结果使用事后价格，不能作为算法计时。

### 只在训练区检查初次修复

在数值 Python 环境中执行，另需 SciPy。离线检查会遍历已登记的 502 个训练事件，按母本分为 17 个拟合、6 个内部验证。以下取 `$h` 为上面的相对目录。针对新源码另起研究名，避免混用旧缓存。

```powershell
python -B "$h/credit26.py" selfcheck
python -B "$h/mechanism26.py" test
python -B "$h/study26.py" encoder targets oracle mechanism --dataset balance1
```

`oracle` 只估计离线构造值对初始线性主问题的影响。`mechanism` 检查分数互补修复和给定修复计划的零权换基机会。它们均不用于表示实际节时。若目标值得继续试验，导出图特征，切换到 PyTorch 环境训练，再切回数值环境比较。示例模型名为 `project1`。

```powershell
python -B "$h/study26.py" graph --dataset balance1
# PyTorch 环境
python -B "$h/study26.py" fit --model project1 --dataset balance1
# 数值 Python
python -B "$h/study26.py" audit --model project1 --dataset balance1
```

### 独立程序与验证

调用第 25 轮冻结内核的源码生成函数，只在内存中增加初始化入口。另行编译到 `build/hp26-core`，使用本机与上一轮相同的 CPLEX。其余产物放到 `build/hp26`。不要与第 25 轮或其他求解器同时计时。实验启动前检查供电、可用内存、空间与其他求解器进程。在 `build/hp26` 下放置名为 `STOP` 的文件可在下一次调用前暂停。

- `A` 原算法。`P` 仅投影上期列。`R` 和 `N` 分别是第 25 轮匹配规则和原图网络。两者有初始化及后续报价。
- `plan` 仅提交修复后的计划、插入前旧路线与单客和空返。`ref` 再用历史参照生成保序修复。`net` 将参照加上学习改变量。`guide` 只加该改变量的 90%。四种都只参与初始化。
- `direct` 与 `rank` 使用第 25 轮原来可行的直接编辑，仅初始化，分别用手工和原图网络排序。此处不另补插入前的旧路线。

```powershell
python -B "$h/build26.py" --check
python -B "$h/build26.py"
python -B "$h/run26.py" samplecheck --kind trace --passes 1 --methods A plan ref net guide
python -B "$h/run26.py" sample16 --rep 16 --count 2 --methods A P R N plan ref net
python -B "$h/run26.py" sample16 --rep 16 --count 2 --methods A P R N plan ref net --verify
python -B "$h/score26.py" sample16 --candidate net --controls A P R plan ref
python -B "$h/power26.py" --path build/hp26/runs/sample16 --guard 90
```

`--kind trace` 只做单遍，验证与训练一致的特征、推理、母列出处、资源、启动基和无历史回退。不能与计时结果混用。`--kind fixed` 为默认，使用已登记的 6 个 Solomon 百客验证母本。在到达的序列上等距抽取中点，`--count 0` 为所有到达状态。`--kind day` 基于各自实际调度推进，不能拿来和固定输入直接作差。计时两遍逆序，报告按输入平均再汇总，未证优按 45 秒，初始时刻另计。每个运行名只能对应一份输入与模型、程序摘要。

### 复核已有方法的选择空间

以下工具仅读取已完成的数据。内部训练诊断和外部固定输入明细分开。它们检查的都是旧运行的配对时间，不能据此训练新方法或当作上线节时。

```powershell
python -B "$h/switch26.py"
python -B "$h/decision26.py"
```

第一项仅检查第 25 轮早期 `training_pairs/extend2`。第二项复核已完成的 GH、windows 固定输入表和 GH 连续结果，使用当次归档摘要。完整的原始凭据验证仍以 `run-ai25.cmd verify gh`、`run-ai25.cmd verify windows` 与 `run-ai25.cmd verify gh --continuous` 为准。若表格或摘要变化，保持旧版报告原样并检查输入来源。

`opportunities26.py test` 是旧序、起点与前后段插入的独立小例检查。后续全量诊断尚未作为结果使用。
