# DVRP 实例：当前实验与历史回归

**新动态实验只用 [chen_xu_2006_event_v1/](chen_xu_2006_event_v1/)。** 按 [manifest.csv](chen_xu_2006_event_v1/manifest.csv) 的 `file` 列相对于清单目录取文件。不要扫描 `instance/*.txt` 或递归混用两批数据。

- 当前：56 个 Solomon 静态母本，每个 20 份披露轨迹，共 1,120 份。例：[rc103_r01.txt](chen_xu_2006_event_v1/rc103_r01.txt)，初始 50 个客户，含时刻 0 共 51 个事件。详见[方法与复现](../../../../reference/docs/实现说明/DVRP动态实例构造与复现.md)。
- 已停用：[legacy_java/](legacy_java/README.md) 收录旧 Java Excel 转换的 434 份 TXT，只用于读取回归和历史实验复现。`convert_xlsx_instances.py` 默认写入该目录。

在仓库根目录核验发布版（不写入）：

```powershell
python -B packages_dvrp/application/dvrp/tools/generate_chen_xu_instances.py --check
```
