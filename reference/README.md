# 参考材料与项目文档

> 状态：已确认；最后更新：2026-12-19。

这里存放研究材料、Java参考实现、参考实例和项目文档；DVRP生产源码位于 `packages_dvrp/`，不在本目录开发。

## 实际目录与入口

| 目录 | 内容与用途 |
| --- | --- |
| [docs/](docs/README.md) | 当前任务、研究推导、求解器导读和实验结果；从文档地图进入 |
| [paper/](paper/) | 论文原文与解析材料；包含Markdown、PDF、图片和来源/版面元数据 |
| [dvrp/](dvrp/) | Java旧实现及其资源；只用于语义兼容处的参考和对照，不直接改写或作为C++生产代码 |
| [instance/](instance/) | 原始参考实例；生产DVRP八列TXT在 `packages_dvrp/application/dvrp/instance/` |
| [benchmark-reference/](benchmark-reference/) | benchmark参考表及说明，用于实验结果核查，不作为求解器已知上界输入 |

测试工具可以显式读取参考实例或benchmark表；不要把“参考材料”理解为所有构建/测试都完全不会访问，也不要把目录存在理解为已接入生产算法。

## Solomon benchmark 参考值

- [参考表](benchmark-reference/benchmark-reference.csv) 的 56 个距离值于 2026-11-27 对照 [CVRPLIB Solomon 表](https://galgos.inf.puc-rio.br/cvrplib/en/vrptw/instances)逐项核对，车辆数另按各条目的官方解文件统计。
- [2026-12-13 rev8](benchmark-reference/dvrp-alignment-20261213.json)、[rev9](benchmark-reference/dvrp-alignment-20261213-rev9.json)、[2026-12-14 rev10](benchmark-reference/dvrp-alignment-20261214-rev10.json) 保存无已知上界的性能模式逐例对照；口径见[结果报告](docs/结果/性能模式静态56例与RouteOpt同机对照.md)。
- 口径是最小总距离、欧氏距离逐弧截断到一位小数，不是先最少车辆再最短距离。`benchmark_vehicles` 是对应参考解使用的车辆数，不是实例车队上限，也不用于限制 DVRP 的原始车场车辆数。
- 本次仅修正 C206 的距离 `586.4 → 586.0`；其余 55 个距离及全部车辆数一致。[C206 官方解](https://galgos.inf.puc-rio.br/cvrplib/en/plot/394)
- 已冻结批次中的参考副本、清单和原始结果不随此表更新；遇到参考值更正须单独留痕复核，不能直接改写旧结果或绕过续跑完整性检查。

## SRC相关阅读入口

- [Jepsen等（2008）：Subset-Row Inequalities](<paper/Jepsen 等 - 2008 - Subset-Row Inequalities Applied to the Vehicle-Routing Problem with Time Windows.pdf/full.md>)：SRC原文解析；同目录保留原PDF、图片和解析元数据。
- [Pecin等（2017）：Improved branch-cut-and-price](<paper/Pecin 等 - 2017 - Improved branch-cut-and-price for capacitated vehicle routing.pdf/full.md>)：有限记忆等技术的参考材料；同目录保留图片和解析元数据。
- [DVRP与标准SRC的一致性证明](docs/研究/模型和割平面/分起点路径索引建模/补充-DVRP与标准SRC的一致性证明.md)、[客户与外部车辆混合SRC有效性证明](docs/研究/模型和割平面/统一路径索引建模/3-DVRP客户与外部车辆混合SRC标准有效性证明.md)：本项目推导。混合SRC尚未接入生产，不能把证明和隔离实验视为功能已实现。

上述两篇论文的130个材料文件已归档为 `35a49bd`；解析文本可能有OCR或公式识别误差，关键推导需与原文核对。模型冲突以[数学模型v4](<docs/研究/模型和割平面/分起点路径索引建模/1-DVRP 集合划分模型.md>)为当前业务依据。

## 保留边界

- 不因日常整理移动或改写原始论文、Java、实例及数学稿。本次用户明确授权研究目录分类迁移，仅更新路径/链接，不改公式或业务语义。
- 已完成功能进入 `docs/实现说明/`，历史实验按日期和配置区分，当前下一步以[计划总入口](docs/计划/README.md)为准；理论和AI方法进入[研究目录](docs/研究/README.md)。
- 实验原始日志和构建产物保留在被忽略的 `build/` 等目录，不混入源码提交，也不为整理而删除复现证据。
