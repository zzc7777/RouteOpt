# DVRP 动态实例构造与复现

> 状态：已完成（实例生成与读取核验，不含完整动态求解）
>
> 最后更新：2026-12-16

## 1. 来源与研究口径

当前动态实验用 **`chen_xu_2006_event_v1`**。从 [Solomon 的 56 份 100 客户静态母本](../../instance/solomon-100/In/) 直接生成，不读取旧 Java 实例的披露时间。每个母本独立生成 20 条请求到达轨迹。每条轨迹是一个完整工作日，不是一个阶段，也不是一次求解器计时重复。

依据：Zhi-Long Chen & Hang Xu (2006), [Dynamic Column Generation for Dynamic Vehicle Routing with Time Windows](https://doi.org/10.1287/trsc.1050.0133), *Transportation Science*, 40(1), 74–88，[§5.1 生成规则 (a)–(d)](../../paper/Chen%202006%20MinerU/full.md)。静态母本来源：[Solomon (1987)](https://doi.org/10.1287/opre.35.2.254)。

论文采用周期决策，把两类规划期分别缩放为 1,200 和 2,400 秒。用统一时间单位表达其抽样思想：客户服务开始窗为 $[a_i,b_i]$，从车场到客户的时间为 $t_{0i}$，决策间隔为 $\Delta$，求解预留时间为 $\tau$，则

$$U_i^{CX}=\min\{a_i,\ b_i-t_{0i}-\Delta-\tau\}.$$

非正披露时刻对应初始订单；正上限时，在上限的后半段均匀抽样。**本项目借鉴这一构造方法，不声称复现原作者数据。** 我们按[事件驱动模型](../研究/模型和割平面/分起点路径索引建模/1-DVRP%20集合划分模型.md)在披露时立即重规划，计算耗时不推进仿真时钟。因此保留 Solomon 原时间单位，不减周期和计算缓冲，另显式检查服务后能否按时返场。求解器的墙钟限时不进入披露公式。

## 2. 每个订单如何生成

母本的车辆数、容量 $Q$ 和各行原七个数值不变。车场时间窗为 $[0,H]$，车场披露为 0；客户 $i$ 需求为 $q_i$，服务时长为 $s_i$。旅行时间采用[阶段数据实现](../../../packages_dvrp/application/dvrp/src/stage/src/stage_data.cpp)的欧氏距离截断到一位小数，往返对称。$b_i$ 限制开始服务，$H$ 限制返场。

1. 计算最晚可开始服务时间 $L_i=\min\{b_i,H-s_i-t_{i0}\}$。若 $q_i\notin[0,Q]$ 或 $\max\{a_i,t_{0i}\}>L_i$，即使在 0 时刻派一辆新车也无法服务，拒绝母本。
2. 以原始单位计算披露上限和第八列 `DISCLOSURE_TIME`：

$$
U_i=\min\{a_i,\ b_i-t_{0i},\ H-s_i-t_{0i}-t_{i0}\},\qquad
r_i=\begin{cases}
0,&U_i\le0,\\
\mathrm{Uniform}[U_i/2,U_i],&U_i>0.
\end{cases}
$$

3. 在 $r_i$ 立即派一辆待命车，开始服务时刻为 $\max\{a_i,r_i+t_{0i}\}\le L_i$，故满足窗和返场约束。保留旧计划、每个新请求另派一辆车即可构造可行延续。这依赖 v4 的不限待命车辆和不计仿真决策延迟；不代表算法一定在限时内完成，也不要求实际调度逐单派车。
4. 事件时刻是 $\{0\}\cup\{r_i\}$，同时披露合并。允许时刻 0 没有客户，不人为设定动态比例。正在执行的承诺、剩余容量和车辆专属外部起点由[动态层](DVRP动态状态与事件推进模块.md)在线生成，不写进母本。

**例：** [RC103](../../instance/solomon-100/In/rc103.txt) 客户 4 的窗为 $[141,171]$，服务 10，车场截止 240，往返各 36.0。因此 $U_4=\min(141,135,158)=135$，抽样范围 $[67.5,135]$。即使 135 才出发，171 开始服务，217 返场。此前周期缓冲试算得到的 122 不适用于这一版。

## 3. 从母本到可复现输入

生产数据在[独立目录](../../../packages_dvrp/application/dvrp/instance/chen_xu_2006_event_v1/)，按 [manifest.csv](../../../packages_dvrp/application/dvrp/instance/chen_xu_2006_event_v1/manifest.csv) 选取 `file`。不要按 `instance/` 根目录批量取数；[legacy_java/](../../../packages_dvrp/application/dvrp/instance/legacy_java/README.md) 的 434 份 TXT 来自旧 Java 转换，只用于历史回归。两个数据集都可由[八字段 reader](DVRP数据读取模块.md)读取，语法兼容不表示抽样方法相同。

[生成器](../../../packages_dvrp/application/dvrp/tools/generate_chen_xu_instances.py)只需 Python 3.10+ 标准库。执行顺序：

1. `main → generate → read_base`：按 C1、C2、R1、R2、RC1、RC2 的顺序选择母本。核对标题、车辆字段、101 行节点、七列整数和连续 ID；`bounds` 用整数十分位计算上限。整批先在内存中构造，母本不合格时报告母本和原因。
2. `generate → render`：默认主种子 42。每个母本、重复号分别计算 `SHA256("chen_xu_2006_event_v1:42:rc103:1")`（示例，ASCII、小写母本、十进制重复号不补零）。将摘要作为大端无符号整数初始化 Python `random.Random`。按客户 ID 递增，仅对正上限消耗一个 `random()` 值 $z$，写入 $U_i(1+z)/2$，按 Python 的 `:.6f` 格式保留六位小数；初始客户和车场写 0。此精度能精确表示所有区间端点。改变生成顺序或只抽一个母本不改变同一条轨迹。
3. `write_or_check`：输出 `<母本>_r<两位重复号>.txt` 与清单。TXT 使用 ASCII、LF 换行，文件首行是样本名；标准化空白，不改静态数值。清单记录版本、母本、重复号、相对文件名、主种子、抽样流摘要、初始/动态客户数、含 0 的不同事件数，以及母本（统一 LF）和输出的 SHA-256。清单不传给求解器。
4. 新目录才写入；已存在的目录只做文件集合与字节比较，差异时报错，不删除或覆盖。`--check` 不创建目录。非默认批次必须另设输出目录。若实验有意变更规则或种子，不能把结果并入这一版。

## 4. 数据分布与选例

| 初始客户 | 动态客户 | 母本数 | 轨迹数 | 每条轨迹的事件数（含 0） |
| ---: | ---: | ---: | ---: | ---: |
| 0 | 100 | 32 | 640 | 101 |
| 25 | 75 | 8 | 160 | 76 |
| 50 | 50 | 8 | 160 | 51 |
| 75 | 25 | 8 | 160 | 26 |

本批正披露时刻在同一轨迹内没有碰撞。20 次重复改变时刻，但初始集合由母本和上限决定，不随种子变化。原文描述的初始数分布不能直接套用。未来比较方法应共用相同轨迹，学习实验按母本划分，不能把同一母本的不同重复拆进训练集和测试集。

第一条建议用 [rc103_r01.txt](../../../packages_dvrp/application/dvrp/instance/chen_xu_2006_event_v1/rc103_r01.txt)：时刻 0 已知 50 个客户，另 50 个陆续披露。客户 4 的披露时刻为 108.123366。完整轨迹共有 51 个决策时刻；这个数不表示已成功求解了 51 个阶段。

## 5. 复现与验证

在仓库根目录运行。无参数时按默认配置生成正式目录；已存在则只核验。例中的 `build/cxev1-check/one` 是可选的独立单样本目录。

```powershell
python -B packages_dvrp/application/dvrp/tools/generate_chen_xu_instances.py --check
python -B packages_dvrp/application/dvrp/tools/generate_chen_xu_instances.py --cases rc103 --replicates 1 --output build/cxev1-check/one
python -B packages_dvrp/application/dvrp/test/test_chen_xu_instances.py -v
cmake -S packages_dvrp/application/dvrp -B build/cxev1-check -DBUILD_TESTING=ON
cmake --build build/cxev1-check --config Release --parallel 1
ctest --test-dir build/cxev1-check -C Release --output-on-failure
.\build\cxev1-check\Release\dvrp.exe .\packages_dvrp\application\dvrp\instance\chen_xu_2006_event_v1\rc103_r01.txt
```

2026-12-16：默认批次重算字节一致，单独生成的 RC103 第 1 份与全量样本一致。[Python 测试](../../../packages_dvrp/application/dvrp/test/test_chen_xu_instances.py) 4/4 通过，独立核对 112,000 条客户记录的母本字段、披露范围、容量和往返可行性，按实际披露向量检查轨迹不重复，并覆盖不可行母本和写入保护。[C++ 读取测试](../../../packages_dvrp/application/dvrp/test/read_data_test.cpp)分别读通新 1,120 份和旧 434 份；默认 Release CTest 33/33 通过。未启用求解器后端，未使用已知上界，未做性能测试。

发布版 `manifest.csv` SHA-256（LF）：`5801a94277e27a1181636664f01b1cead1456f80c98b726386de0fc12d0fe181`。
