# DVRP 文档地图

> 状态：已确认 · 最后更新：2026-12-20

[当前任务](计划/README.md) · [JOC 研究路线](计划/JOC研究路线与优先级.md) · [研究推导](研究/README.md) · [代码导读](实现说明/README.md) · [实验结果](结果/README.md)

## 从问题出发

| 想做什么 | 从这里开始 |
| --- | --- |
| 理解动态问题 | [业务模型与事件规则](研究/模型和割平面/分起点路径索引建模/1-DVRP%20集合划分模型.md) → [事件推进和承诺任务](实现说明/DVRP动态状态与事件推进模块.md) |
| 跑第一条动态轨迹 | [实例构造](实现说明/DVRP动态实例构造与复现.md) → [样本清单](../../packages_dvrp/application/dvrp/instance/chen_xu_2006_event_v1/manifest.csv) → [rc103_r01.txt](../../packages_dvrp/application/dvrp/instance/chen_xu_2006_event_v1/rc103_r01.txt) → [运行和停止条件](实现说明/DVRP动态BP闭环与命令行模块.md) |
| 研究割平面 | [模型、分离与证明](研究/模型和割平面/README.md) · [混合割分离演示](研究/模型和割平面/4b-DVRP混合割分离交互演示.html) · [普通 lm-SRC 实现](实现说明/DVRP当前SRC实现说明.md) · [分起点对照](结果/DVRP分起点lm-SRC记忆并集退割对照.md) |
| 核对定价推导 | [集合划分模型的对偶](研究/定价与标签/多图统一表示/DVRP集合划分模型的对偶推导.md) · [标签支配规则及证明](研究/定价与标签/多图统一表示/DVRP标签支配规则及证明.md) |
| 研究跨阶段复用 | [AI 与动态优化](研究/AI与动态优化/README.md) · [非学习基线和信息边界](计划/JOC研究路线与优先级.md#6-动态ai先解决哪一个问题) |
| 看求解器或复现实验 | [主调用链](实现说明/DVRP性能主链架构与方法导读.md) · [运行配置](实现说明/DVRP统一求解配置与观测模块.md) · [组件差距与去冗余对照](计划/RouteOpt组件补全计划.md) · [静态 rev10 验收](结果/性能模式静态56例与RouteOpt同机对照.md#106-rev10-验收结论) |

## 使用边界

- 新实验只用 `chen_xu_2006_event_v1`；[旧 Java 实例](../../packages_dvrp/application/dvrp/instance/legacy_java/README.md)只做历史回归。输入检查用 [dvrp](实现说明/DVRP数据读取模块.md)，实际求解用 `dvrp_solve`。
- `packages_dvrp/` 是独立实现，`packages/` 是原版。理论推导、固定列池实验、生产算法和完整动态验证分别看待；静态结果不能代替动态结果。
- 按[协作约定](../../AGENTS.md)维护分目录索引。当前任务只在计划入口更新，复现命令归实现说明，实验数字和版本归结果。这里不再重复逐文件清单。
