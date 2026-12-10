# DVRP 手工 RCC 与割接口（C0）

> 状态：已完成（C0；完整 cuts 功能仍在进行中）
>
> 最后更新：2026-11-18；源码基线：`9bacf14`，本轮未 commit/push。

## 1. 当前能做什么

给定客户集合 S，程序计算一条 RCC，将它加入多起点 RMP，并把对应对偶传给普通/桶图定价。列生成闭合后，返回包含割贡献的有效 LP 下界。

**本页只描述C0基础接口。** 自动寻找S及CVRPSEP适配见[C1模块](DVRP自动RCC分离模块.md)，lm-SRC见[C2模块](DVRP节点记忆lm-SRC模块.md)，生产调度与当前验证状态见[C3模块](DVRP生产割调度模块.md)。`dvrp_solve`默认行为不变；生产BP通过`nodeCg.cuts`配置，直接传手工割仍拒绝。RF＋cuts同样拒绝。

完整范围已实现并合入[C3说明](DVRP生产割调度模块.md)；稳定接口见[设计12第9节](../设计/M1-标准BP-DVRP/12-割平面文件与接口.md)，数学依据见[证明](../设计/M1-标准BP-DVRP/12a-割平面正确性与验证.md)。实际执行顺序见[方法导读](DVRP手工RCC流程与方法导读.md)。

## 2. 使用与文件

已有 C++ 根 CG 接口增加一个可选字段，不新增 CLI 参数：

```cpp
RootCgOptions options(PricingBackend::BucketGraph);
options.manualRccSets = {{3, 5, 8}}; // 原始客户 ID，不是局部数组下标
auto result = DVRP_RootCgController{}.solve(stage, options);
```

空列表表示不启用手工割。返回值仍是 CG 结果，不是整数路线或 `StageSolution`。直接调用 RMP/pricing 时，先在同一个 `StageSolveSession` 创建 `CutState`，通过 `RmpOptions.cuts` / `bindCuts` 传递；不能把另一个阶段对象的割混入。

新增 3 个生产头文件、2 个生产实现文件：

| 位置（相对 `packages_dvrp/`） | 职责 |
| --- | --- |
| `common/cuts/include/cut_data.hpp` | CutId、RCC 定义，纯值契约 |
| `rounded_cap_cuts/include/rcc_controller.hpp`、`src/rcc_controller.cpp` | 整数 RHS、内部连接计数；裁剪适配原版 RCC_FORM_1 |
| `application/dvrp/src/cuts/include/cut_controller.hpp`、`src/cut_controller.cpp` | 原 ID 转局部 ID、不可变快照、系数和 dual 校验 |

已有 RMP、CG、pricing、stage、node 和 CMake 做必要接线；普通/桶图没有复制为两套 cuts 算法。测试在 `test/cuts/`，3 个 cpp 和 1 个共用独立 oracle 头文件。

## 3. 核心行为

- RCC 为 `Σ internalConnections(S,r) λr <= |S| - ceil(demand(S)/Q)`；Q 是标准容量，不是某辆外部车的剩余容量。
- 起点、返回节点不属于客户集合；空路线系数为 0。ng 重复经过内部连接，按实际次数计数。
- 新割行使用 `<=`，不分配人工变量；客户、外部起点、ng 的 1 侧分支等式行才有人工变量。真实列的 LP 偏移不再等于总行数。
- Phase-I/II 均扣割对偶；Phase-I 仍只优化人工量，不把其下界当作距离。
- 割状态按节点只读共享；添加集合产生新版本，重复集合不增加 ID。路线库不保存跨版本的割系数。
- ng 重建保留割定义，重新算列系数，并作废旧 LP/dual/定价证明。基础桶图可以缓存，旧标签与 rc 界不能缓存复用。
- 对 solver 返回的微小正 `<=` 行 dual，投影为 0 后重新核对 rc、互补关系和加权 dual 目标；明显正值报错，微小负值不丢弃。外部传入 pricing 的正 dual 仍直接拒绝。

## 4. 一个验收结果

3 个客户需求均为 1、容量 Q=2，坐标相同且距原车场 10。每条非空路线成本 20。

无割时，三条双客户路线各取 0.5，LP=30；手工加入 S=全部客户、RHS=1 的 RCC 后，这个分数方案被排除，**LP=40**，与此例整数最优一致。固定成本为 7 时，总下界为 47。这不表示一般 RCC 都能消除整数间隙。

另测 Phase-I：初始只有三条双客户路线时，加割后人工量为 1；定价找到单客户列后人工量降为 0。不能因为初始列不足就误报阶段不可行。

## 5. 验证与复现

构建采用 Windows / MSVC 19.44、C++20、CPLEX 22.1，单线程 solver，无已知上界。以下均为本轮实际执行结果，不沿用历史通过记录。

| 验证 | 本轮结果 |
| --- | --- |
| 全功能 Release | 237/237（原 223 项＋新增 14 项，实际重跑） |
| 全功能 Debug | 237/237 |
| 默认 reader / 动态测试 | 26/26，包含 434 个实例读取及参数/退出码 |
| 无 solver 算法 Release / ASAN | 各 91/91 |
| solver 应用路径 ASAN | 8/8；不插桩闭源 CPLEX |
| `BUILD_TESTING=OFF` 独立生产 CLI | 5种分支×2后端，三事件实际距离均28；help/错误参数/输入/不可行/中断退出码通过 |

新增独立验证固定种子 **20261118**：

- 100 个最多 5 客户、3 外部起点阶段：四弧策略 × 两后端 × ng 开关 × Phase-I/II，共 3,200 次精确定价，与独立有限路线全集逐项比较最小 rc，并复核返回路线；部分样例另查 LIGHT/HEAVY 不能发布精确证明。
- 100 阶段 × 四策略 × 两后端 × ng 开关，共 1,600 次受限 CG，与独立完整 LP 核对；无分支阶段另以独立原模型完整 MIP 检查下界不超过整数值。
- 四客户需求/容量组合共36,552份整数路线分区、548,280次RCC有效性检查；非连续ID、起点key与客户ID同值、外部空路线、重复经过及整数溢出边界。
- 实际读取 solver 矩阵，核对行 sense/RHS、人工列个数和真实列偏移；父/兄弟快照、模型释放、ng 重建、中断重试、零时间/标签/图/路线库/迭代上限。
- 随机样例 50 曾因约 `8e-15` 的正 cut dual 被拒绝；已保存输入并添加固定 `numeric` 回归。投影后重新做全部数值校验，不修改预期 LP 值。

独立 oracle 自己计算集合、RHS、路线系数和约束矩阵，不调用生产 RCC 系数器；原有单路径 MIP、BP、动态闭环等测试作为无割回归。这里没有新增带割 BP/动态闭环实验，也不宣称覆盖 CPLEX 内部故障或证明所有输入正确。

复现 C0 专项（已有全功能构建）：

```powershell
cmake --build build/cuts-c0-20261118/full --config Release
ctest --test-dir build/cuts-c0-20261118/full -C Release -R '^dvrp_cut_' --output-on-failure
```

仅需 C0 测试的独立构建：

```powershell
cmake -S packages_dvrp/application/dvrp -B build/dvrp-cuts -G "Visual Studio 17 2022" -A x64 -DDVRP_BUILD_PRICING_TESTS=ON -DDVRP_BUILD_ROOT_CG_TESTS=ON -DCPLEX_ROOT="D:/Applications/Development Tools/CPLEX_Studio221/cplex"
cmake --build build/dvrp-cuts --config Release
ctest --test-dir build/dvrp-cuts -C Release -R '^dvrp_cut_' --output-on-failure
```

本地证据在 `build/cuts-c0-20261118/`：`validate.ps1`/配置和构建日志、`*-tests.log`、各构建的 `Testing/Temporary/LastTest.log`、失败随机输入及 `protected.json`。该目录是未提交构建产物；源码测试和上述命令才是可版本管理的复现入口。

原版正式复测位于 `original-runtime-check/`：C204不带 `-u` 得到588.1，墙钟114.23秒，路线独立核查通过；R204在180秒外部截止未完成，已停止，没有可核查见证，不算通过。并行构建/测试期间运行，不作速度比较。6,328个受保护文件哈希前后一致，包括原版 `packages/`、Java和实例。

首轮缺模型资源导致原版启动失败，另一次参数把两个文件名串在一起；分别保留在 `build/refactor-20261110/c0-regression-20261118/` 和本目录 `original-regression/`，不计作有效算法实验。正式复测复制可执行文件、DLL和model资源至build运行目录，不改原版文件：

```powershell
./packages_dvrp/application/dvrp/test/refactor/run_scale_comparison.ps1 -Output build/cuts-original-recheck -Seconds 180 -Families 'c204,r204' -Sizes 100 -Modes routeopt -FixedSubset -DvrpExe build/cuts-c0-20261118/full/Release/dvrp_refactor_test.exe
```

只把该脚本的 `routeopt` 运行作为本轮原版回归；其元数据中的历史DVRP profile文本不用于描述当前新增cuts。

## 6. 后续与限制

C0已提交为`e26e5a5`；后续C1/C2/C3分别负责分离、lm-SRC和生产调度。本页保留C0验收证据，最新完整BP验证见[C3报告](../结果/DVRP生产割调度验证与速度结果.md)；手工例下界提高不保证运行提速。
