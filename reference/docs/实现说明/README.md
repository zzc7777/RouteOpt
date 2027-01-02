# DVRP 实现说明

> 状态：已确认 · 最后更新：2027-01-01

[文档地图](../README.md) · [研究计划](../计划/README.md) · [实验结果](../结果/README.md) · [RouteOpt 组件差距](../计划/RouteOpt组件补全计划.md)

在仓库根目录运行命令。应用目录为 [packages_dvrp/application/dvrp](../../../packages_dvrp/application/dvrp/)，与原版 `packages/` 分开。每个主题只维护一个主要入口，历史实验配置不代表当前默认值。

## 按执行顺序读代码

| 任务 | 入口 |
| --- | --- |
| 输入与事件 | [生成实例](DVRP动态实例构造与复现.md) · [读取与校验](DVRP数据读取模块.md) · [状态推进与固定承诺](DVRP动态状态与事件推进模块.md) · [运行动态 BP](DVRP动态BP闭环与命令行模块.md) |
| 配置与会话 | [配置开关和指标](DVRP统一求解配置与观测模块.md) · [CPLEX / Gurobi](DVRP双求解器接口与验证说明.md) · [求解主链](DVRP性能主链架构与方法导读.md) · [阶段会话和路线身份](DVRP基础架构流程与方法导读.md) |
| 主问题 | [多起点 RMP](DVRP多起点RMP流程与方法导读.md) · [列生成与数值界](DVRP根节点列生成流程与方法导读.md) · [增量数据和计时](DVRP列生成数据处理流程与方法导读.md) · [模型、基继承和清列](DVRP模型基继承与列池清理模块与方法导读.md) |
| 定价 | [前向标签](DVRP多起点定价流程与方法导读.md) · [双向拼接](DVRP双向精确定价流程与方法导读.md) · [LIGHT / HEAVY](DVRP分层启发式定价流程与方法导读.md) · [启发式平滑](DVRP对偶平滑模块与方法导读.md) · [aligned 策略](DVRP定价主链对齐实现与导读.md) |
| 跨阶段定价研究 | [历史图启发式定价导读](DVRP历史图启发式定价隔离实验导读.md) · [学习与强规则对照](../结果/DVRP历史图自适应迁移与学习迭代验证.md) · 仅限隔离构建 · [历史图缺口补全](DVRP历史图缺口补全实验导读.md) · [初图优先顺序](DVRP历史定价图优先顺序实验导读.md) · [有序历史路线定价图](DVRP有序历史路线定价图实验导读.md) |
| 跨阶段定价实验 | [历史路线族与图注意力网络](DVRP跨阶段路线族定价隔离实验.md) · [第 18 轮结果](../结果/DVRP跨阶段定价第18轮重构验证.md) · [评测入口](../../benchmark-reference/dvrp-history-v2/README.md) |
| 跨阶段历史路线选择 | [学习选择与提前精确定价](DVRP历史路线选择与提前精确定价隔离实验.md) · [第 19 轮结果](../结果/DVRP跨阶段定价第19轮验证.md) · [评测入口](../../benchmark-reference/dvrp-history-v3/README.md) |
| 连续动态求解 | [状态、历史交接与计时](DVRP连续动态实例与跨阶段启发式定价.md) · [第 20 轮结果](../结果/DVRP跨阶段定价第20轮连续求解.md) · [运行入口](../../benchmark-reference/dvrp-history-v4/README.md) |
| 夜间分组验证 | [第 21 轮实例交错与配对](DVRP跨阶段定价夜间运行与配对.md) · [运行与停止](../../benchmark-reference/dvrp-history-v5/README.md) |
| 历史列保序调整 | [第 28 轮图网络在旧列内为新客腾位](DVRP历史列保序调整与新客接入.md) · [同输入与连续验证](../结果/DVRP跨阶段定价第28轮结构化修复验证.md) · [复算与夜间验证](../../benchmark-reference/dvrp-history-v11/README.md) |
| 上期路线修复 | [第 27 轮网络直接修改旧列](DVRP历史路线的图网络直接修复.md) · [代码与复算](../../benchmark-reference/dvrp-history-v10/README.md) |
| 上期路线修复 | [第 26 轮保序修复](DVRP上期路线保序修复与报价.md) · [研究入口](../../benchmark-reference/dvrp-history-v9/README.md) |
| 上期列编辑 | [第 25 轮启发式定价](DVRP上期列编辑启发式定价.md) · [验证结果](../结果/DVRP跨阶段定价第25轮列编辑验证.md) · [运行入口](../../benchmark-reference/dvrp-history-v8/README.md) |
| 上期路线修复 | [第 24 轮启发式定价与两车修复](DVRP上期路线修复与启发式定价.md) · [验证结果](../结果/DVRP跨阶段定价第24轮路线修复验证.md) · [运行入口](../../benchmark-reference/dvrp-history-v7/README.md) |
| 跨阶段图定价 | [第 22 轮图评分、路线生成及筛列边界](DVRP跨阶段定价图与成组路线生成.md) · [固定与连续验证](../结果/DVRP跨阶段定价第22轮整阶段验证.md) · [第 23 轮数量对照及旧版 CMD](DVRP跨阶段定价CMD运行与核验.md) · [AI 定价交互演示](DVRP跨阶段AI启发式定价交互演示.html) |
| 松弛与剪枝 | [ng-route](DVRP动态ng-route流程与方法导读.md) · [缩减与回滚](DVRP动态ng记忆缩减与回滚.md) · [安全消弧与 jump arcs](DVRP安全消弧与jump-arcs模块与方法导读.md) |
| 割平面 | [混合 R1C、纯混合选割与三组速度对照](DVRP混合R1C实现与使用.md) · [通用分离的阶段回放](DVRP混合R1C实现与使用.md#9-通用分离的阶段回放) · [RCC 系数](DVRP手工RCC流程与方法导读.md) · [RCC 分离](DVRP自动RCC分离流程与方法导读.md) · [普通 lm-SRC 的共享及分起点记忆](DVRP当前SRC实现说明.md) · [节点记忆](DVRP节点记忆lm-SRC流程与方法导读.md) · [弧记忆](DVRP弧记忆Rank1与记忆缩减模块与方法导读.md) · [割调度](DVRP生产割调度流程与方法导读.md) · [活动割管理](DVRP活动割管理.md) |
| 搜索树 | [BP 树与整数恢复](DVRP共同BP搜索树与整数恢复流程与方法导读.md) · [RF 与受限 LP](DVRP双策略分支流程与方法导读.md) · [四种弧分支](DVRP四种弧分支流程与方法导读.md) · [试探、历史与 BKF](DVRP强分支历史评分与BKF模块与方法导读.md) |
| 上界与收尾 | [中途见证](DVRP列生成中途整数见证.md) · [限时列池 MIP](DVRP限时列池整数上界启发式.md) · [改善域枚举与最终 MIP](DVRP改善域路线枚举与最终MIP.md) |

## 验证入口

- 独立核对：[小实例完整 LP/MIP](DVRP小实例集合划分对照求解器.md) · [单路线定价 MIP](DVRP定价MIP独立对照测试.md)。模型或定价正确不等于整树速度改善。
- 研究对照：[混合 SRC 固定列池批测](DVRP混合SRC较大阶段批测说明.md)。这是研究工具，不是生产求解器开关。
- 静态复测：[固定原版](RouteOpt固定性能基线测试工具.md) · [配对](DVRP静态瓶颈配对测试工具.md) · [夜间筛查](DVRP夜间静态瓶颈批测工具.md) · [C203 / R211 隔离诊断](C203隔离日志对比工具.md)。
- 第一阶段去冗余：[改动边界及 A/B 命令](../计划/RouteOpt组件补全计划.md) · [隔离对照脚本](../../../packages_dvrp/application/dvrp/test/benchmark/run_phase1_compare.py)（待用户运行）。
- 原版修复记录：[双向标签扩容](RouteOpt双向标签扩容修复与速度复现.md) · [CPLEX 最终 MIP 状态](RouteOpt原版CPLEX最终MIP状态处理.md)。

专项测试由 [CMakeLists.txt](../../../packages_dvrp/application/dvrp/CMakeLists.txt) 控制。动态求解构建见[命令行](DVRP动态BP闭环与命令行模块.md)，下面给出 CPLEX 的阶段回归示例。请先按本机安装路径设置 `CPLEX_ROOT`；初次运行使用独立构建目录。

```powershell
cmake -S packages_dvrp/application/dvrp -B build/dvrp-review -DBUILD_TESTING=ON -DROUTEOPT_SOLVER=CPLEX "-DCPLEX_ROOT=$env:CPLEX_ROOT" `
  -DDVRP_BUILD_REFERENCE_SOLVER=ON -DDVRP_BUILD_RMP_TESTS=ON -DDVRP_BUILD_PRICING_TESTS=ON `
  -DDVRP_BUILD_ROOT_CG_TESTS=ON -DDVRP_BUILD_BRANCHING_TESTS=ON -DDVRP_BUILD_BRANCHING_CG_TESTS=ON `
  -DDVRP_BUILD_BP_TESTS=ON -DDVRP_BUILD_BP_SOLVER_TESTS=ON -DDVRP_BUILD_SOLVER=ON -DDVRP_BUILD_SIMULATION_TESTS=ON
cmake --build build/dvrp-review --config Release --parallel 8
ctest --test-dir build/dvrp-review -C Release --output-on-failure
```

只核对定价、分支或割时，先用 `ctest --test-dir build/dvrp-review -C Release -N` 列出已生成的测试，再用 `-R` 筛选。算法以当前代码和回归为准，实验版本与局限查[结果目录](../结果/README.md)。
