# 混合 R1C 候选扩展的离线复算

[证明与结果](../../docs/结果/DVRP混合R1C行连通性与候选扩展对照.md) · [汇总表](summary.csv)

本目录独立于生产 BPC。项目基准提交为 `3199591`，另有并行窗口的本地修改。主对照读历史支持列，未构建或调用生产求解器。运行环境为 Windows、MSVC 2022、Python 3.12.3、NumPy 1.26.4、SciPy 1.14.1，LP 使用 HiGHS 双单纯形，不输入已知上界。分离预算按评价次数给出。基本路径枚举沿用原工具的 200 万次递归与 20 秒保护，客户割至多 64 轮、每轮至多 16 条，未发生截断。其他离线程序无单例时限。

## 复算

建议将本目录复制到临时工作目录后运行，避免覆盖附带的 CSV。无需联网。启用断言，在 Visual Studio 开发者命令行下执行以下命令。

```powershell
cl.exe /nologo /O2 /EHsc /std:c++17 oracle.cpp
python -B compare.py --replay
python -B aggregate.py
python -B timing.py
python -B ties.py
python -B extra.py
python -B seed_check.py
```

其他平台可用 `c++ -std=c++17 -O3 oracle.cpp -o oracle` 编译。程序以当前目录保存结果。在完整项目中，还可以将第二行替换为 `python -B compare.py "D:\Documents\Projects\Research\Papers\RouteOpt"`，重新枚举小规模路线和求解 LP。此时请保留随附的 history.json 与 trace.json 以便在原本地日志缺失时读取。求解器版本和数值容差可能影响最优 LP 解的选择。

## 数据与任务

- [history.json](history.json) 源于本地 `build/lm-ca-beast-20261217-000754/C8all.trace` 和 `C9all.trace`。每段 PASS 内仅取 COL 的起点、序列、LP 权重，客户编号是阶段本地编号。源文件 SHA-256 在 compare.py 的 historical 函数中校验。点号 9-15 表示阶段 9 第 15 次分离。外部车序列允许为空。重复访问按次数。
- [trace.json](trace.json) 保存 `build/lm-fixed-1217/stage.txt` 中第 49、50 阶段输入。该文件的 SHA-256 也在代码中校验。
- [supports.json](supports.json) 保存 178 个小规模阶段的无割、客户割后最优 LP 点。56 个受控阶段按 run_large.controlled_stage 使用每个来源的 r01 文件。120 个合成阶段使用种子 240001 至 240120，容量 9，需求 2 至 4，3 辆外部车具有不同的起点、出发时间和剩余容量。具体时窗、距离和抽样参数在 load_stages 中。已验证所有枚举列的时间、载重和成本。积分点不参与搜索统计。
- [compare.py](compare.py) 的 features 对每车保留最多 3 个正分客户对，汇总去重，对重复客户补同访份额最大的伙伴；不足 3 对时按同访份额、客户编号补齐。初始对至多取预算 B 对。双向差集分数四舍五入至 11 位，集合得分至 10 位，平分时取字典序。三客户中间层至多留 B 个。最大违反量以数值阈值 1e−7 判断。所有规则在同一 LP 点使用同一初始对。
- [oracle.cpp](oracle.cpp) 对客户计次向量相同的行归类，限制每类可取数不超过实际重数。穷尽所有可行的类别多重集合及客户分子排列。给定客户分配后，一车取增益最大者，两车先取第一位置的最佳车，再比较保留该车配第二位置的最佳剩余车与交换后的最优值。原始车场不分配车辆乘子。compare.py 的 verify_oracle 对所有小规模候选、历史点的各模板最优候选和等距抽样候选作独立全排列核验。
- 固定预算主试验通过预先计算的真值表对已选集合计分，排名无权查看这些数值。局部搜索模式先评价 B/2 个初始集合，按违反量从高到低搜索字典序单客户替换，以首次严格改善更新。重复评价免费，余额用原候选补齐。timing.py 独立进行同预算现场评价，先预热、交替顺序、同点核对最优值，未将读盘、编译和真值核对计入耗时。

## 输出

- `detail.csv` 为完整逐项记录，由 compare.py 生成。summary.csv 按样本、状态、组成、模板、预算、局部搜索和方法汇总。positive_tasks 为正违反任务数，found 为发现任务数，best 为最优命中数，loss 为平均非负最大违反量损失，positive_sets 与 hits 为全部及已命中的正违反集合数，recall 为二者的比率。分母为 0 的行仅作占位。各层小计均含相同任务，不可累加。
- beam 为原逐层方法，last 只对末层作连通优先排序。flat、graph、round、combined 分别为直接补齐后使用原得分、连通优先、初始对轮转、连通优先再轮转。轮转时每个初始对依序提供一个未重复的候选，直到预算用完。
- aggregate.py 汇总跨模板最强值与配对胜负。timing.csv 为现场评分计时。ties.csv 为初始编号及五组编号置换，seeds.csv 为事后放宽正分客户对截断的对照。extra.py 复算两客户一车对照及 9-15 的漏检原因。
