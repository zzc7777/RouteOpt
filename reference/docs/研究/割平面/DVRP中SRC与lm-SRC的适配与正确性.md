# DVRP 中 SRC 与 lm-SRC 的适配与正确性

> 状态：已完成（数学讨论稿）
>
> 最后更新：2026-11-24

本文重点不是重新介绍 SRC，而是说明它和节点记忆 lm-SRC 如何用于 [DVRP 数学模型 v4](<../模型/DVRP 集合划分模型.md>)。各节先给结论，再给必要公式与简短证明；代码支持范围另见[当前实现说明](../../实现说明/DVRP当前SRC实现说明.md)。

若只需向老师讨论核心证明，先读[一致性证明简版](DVRP与标准SRC的一致性证明.md)；本文保留逐项解释与补充论证，两者使用同一模型和结论。

**核心结论：** 多起点不改变割的取整原理；定价需要保留起点身份、资源和起点对偶；SRC 与 lm-SRC 的补偿支配在同一起点内仍可成立，但须分别使用正确的余数状态。

## 1. DVRP 阶段的必要记号

固定决策时刻 $\tau$。$N$ 仅含已公开、未完成且不属于当前承诺任务的客户。先保留 v4 中两类路线的区别，不提前合并记号：

| 起点 | 路线集合 | 出发时间与可用容量 | 路线选择要求 |
| --- | --- | --- | --- |
| 原始起点 | $\Omega^O$ | $\tau,Q$ | 每条路线至少服务一个客户，路线数量不限 |
| 外部起点 $k\in K^E$ | $\Omega_k^E$ | $T^k,R^k$ | 恰好选一条，可直接返场 |

其中 $i$ 是客户编号，$r$ 是路线编号，$k$ 是执行中车辆及其外部起点的编号，$K^E$ 是这些车辆的集合。上标 $O$ 区分原始起点，$E$ 区分外部起点，不表示乘方。

原始路线变量 $\lambda_r^O=1$ 表示选择该路线，覆盖系数 $o_{ir}=1$ 表示该路线服务客户 $i$；外部路线变量 $\lambda_{kr}^E=1$ 表示车辆 $k$ 选择路线 $r$，覆盖系数 $e_{ir}^k=1$ 表示该路线服务客户 $i$。未选择或未覆盖时相应值为 0。**覆盖系数由路线决定，是已知参数；路线变量才是主问题需要求的量。** LP 松弛允许路线变量取非负分数。原始路线索引统一写成 $r$，仅为避免 v4 中的路线索引 $p$ 与割乘子 $p$ 混淆。

全部路线满足客户时间窗、各自容量和共同返场期限 $H$。固定成本 $C_\tau^{\mathrm{fix}}$ 不影响路线选择，也不进入割系数；ng-route 的计次区别见第 4 节。

## 2. SRC 如何适配 DVRP？

### 2.1 原始 VRPTW：客户覆盖约束及其 SRC

**结论：SRC 所依赖的是客户覆盖等式；这里先列出标准单车场形式作为对照。**

设 $\Omega$ 为标准 VRPTW 的可行路线集合，$a_i^r$ 表示路线 $r$ 是否服务客户 $i$，$\lambda_r$ 为路线选择变量。其客户覆盖约束为：

$$
\sum_{r\in\Omega}a_i^r\lambda_r=1,\qquad i\in N.
\tag{1}
$$

式 (1) 中，$a_i^r\lambda_r$ 是路线 $r$ 对客户 $i$ 的覆盖贡献；对所有路线求和后等于 1，表示该客户恰好被覆盖一次。LP 中可以由多条分数权重路线共同凑成 1，不表示实际执行时把客户拆给多辆车。

对 $C\subseteq N$ 和有理数 $0<p<1$，对应的 SRC 为：

$$
\boxed{
\sum_{r\in\Omega}\left\lfloor p\sum_{i\in C}a_i^r\right\rfloor\lambda_r
\le\lfloor p|C|\rfloor.
}
\tag{2}
$$

式 (2) 各项的含义为：

| 符号或表达式 | 含义 |
| --- | --- |
| $C$、$\lvert C\rvert$ | 这条割选取的客户子集及其客户数，不是车场集合 |
| $p$ | 构造这条割时选定的统一乘子，不是概率，也不是主问题变量 |
| $\sum_{i\in C}a_i^r$ | 路线 $r$ 服务了多少个属于 $C$ 的客户 |
| $\lfloor p\sum_{i\in C}a_i^r\rfloor$ | 上述数量乘 $p$ 后向下取整，得到路线 $r$ 在这条割中的固定系数 |
| $\lfloor p\sum_{i\in C}a_i^r\rfloor\lambda_r$ | 该路线的割系数乘选择权重；外层求和汇总所有路线的贡献 |
| $\lfloor p\lvert C\rvert\rfloor$ | 这条割允许的总贡献上限，不是车辆数上限或容量上限 |

例如 $p=1/2$ 时，一条路线服务 $C$ 中的 2 个客户，其割系数为 1；若 LP 中该路线的 $\lambda_r=0.5$，则它对割左端贡献 0.5。取整的是已知系数，不是 $\lambda_r$。

车辆数等其他主问题约束不参与这条 SRC 的推导。常用 3SRC 取 $|C|=3,p=1/2$。

### 2.2 我们的 DVRP：两类路线约束及其 SRC

**结论：客户可以由原始路线或外部路线服务，但两者加起来仍必须恰好覆盖一次。因此，割也应汇总两类路线，而不是给每个起点分别分配一份右端。**

保持 v4 的记号，阶段约束为：

$$
\sum_{r\in\Omega^O}o_{ir}\lambda_r^O+\sum_{k\in K^E}\sum_{r\in\Omega_k^E}e_{ir}^k\lambda_{kr}^E=1,\qquad i\in N.
\tag{3a}
$$

$$
\sum_{r\in\Omega_k^E}\lambda_{kr}^E=1,\qquad k\in K^E.
\tag{3b}
$$

式 (3a)、(3b) 的物理含义是：

- **第一条：客户唯一服务。** 每个待规划客户必须恰好由一辆车服务；可以交给原始车场新派出的车辆，也可以交给执行中的外部车辆，不能遗漏或重复服务。
- **第二条：外部车辆后续任务唯一。** 每辆执行中的外部车辆必须恰好安排一条后续路线，可以继续服务客户，也可以直接返回车场。

对应的 DVRP-SRC 为：

$$
\boxed{\sum_{r\in\Omega^O}\left\lfloor p\sum_{i\in C}o_{ir}\right\rfloor\lambda_r^O+\sum_{k\in K^E}\sum_{r\in\Omega_k^E}\left\lfloor p\sum_{i\in C}e_{ir}^k\right\rfloor\lambda_{kr}^E\le\lfloor p|C|\rfloor.}
\tag{4}
$$

式 (4) 的结构与客户覆盖式对应，但将覆盖系数替换成了割系数：

| 项 | 含义 |
| --- | --- |
| 左端第一项 | 每条原始车场路线统计对 $C$ 的访问数，乘 $p$ 并取整，再乘该路线的 $\lambda_r^O$，最后求和 |
| 左端第二项 | 对每辆外部车辆的每条候选路线做同样的计算，乘 $\lambda_{kr}^E$ 后，汇总所有外部车辆的贡献 |
| 右端 $\lfloor p\lvert C\rvert\rfloor$ | 两类路线共同遵守的一个上限，不是原始车场和每个外部起点各有一份上限 |

每条路线单独取整，再汇总贡献。外部起点副本不是待服务客户，不能计入 $C$；外部直接返场路线的系数为 0。

### 2.3 为什么能这样迁移，最后为什么形式相同？

**结论：先由 DVRP 自身的客户行证明 (4) 有效，再统一列的记号；不是因为两条公式看起来相同，就认为适配正确。**

**第一步：验证 DVRP 的割。** 任取原 DVRP 阶段模型的一个可行整数路线解，下面直接展开 (4) 的完整左端，证明这个解一定满足该割，从而说明加割不会排除任何合法整数方案。推导分为四步，前三步不需要路线变量为整数，只有最后一步使用整数性。

**（a）逐路线去掉向下取整，得到左端的上界。**

对任意数 $x$ 都有 $\lfloor x\rfloor\le x$；乘以非负数后，不等号方向不变。路线变量 $\lambda_r^O,\lambda_{kr}^E\ge0$，因此每条路线都满足“取整后的系数乘路线变量，不超过未取整的系数乘路线变量”。对全部原始路线和外部路线求和，得到：

$$
\sum_{r\in\Omega^O}\left\lfloor p\sum_{i\in C}o_{ir}\right\rfloor\lambda_r^O+\sum_{k\in K^E}\sum_{r\in\Omega_k^E}\left\lfloor p\sum_{i\in C}e_{ir}^k\right\rfloor\lambda_{kr}^E\le\sum_{r\in\Omega^O}\left(p\sum_{i\in C}o_{ir}\right)\lambda_r^O+\sum_{k\in K^E}\sum_{r\in\Omega_k^E}\left(p\sum_{i\in C}e_{ir}^k\right)\lambda_{kr}^E.
$$

这里没有对路线变量取整，也没有把所有路线合并后再取整；只是逐个将割系数替换成不小于它的数。即使路线变量是 LP 中的分数，这个不等式仍然成立。

**（b）交换求和顺序，把“按路线统计”改成“按客户统计”。**

将公共乘子 $p$ 提出，并利用求和的分配律，上一式右端等于：

$$
p\sum_{r\in\Omega^O}\sum_{i\in C}o_{ir}\lambda_r^O+p\sum_{k\in K^E}\sum_{r\in\Omega_k^E}\sum_{i\in C}e_{ir}^k\lambda_{kr}^E=p\sum_{i\in C}\left(\sum_{r\in\Omega^O}o_{ir}\lambda_r^O+\sum_{k\in K^E}\sum_{r\in\Omega_k^E}e_{ir}^k\lambda_{kr}^E\right).
$$

前一种写法先看每条路线覆盖了 $C$ 中哪些客户；后一种写法先固定一个客户 $i$，再看所有原始路线和外部路线一共给了它多少覆盖量。统计对象没有变化，所以这一步是等式，不是放松约束。

**（c）代入客户覆盖等式，得到割左端不超过 $p|C|$。**

由 (3a)，对每个 $i\in C$，括号内正好是该客户的总覆盖量，等于 1：

$$
\underbrace{\sum_{r\in\Omega^O}o_{ir}\lambda_r^O+\sum_{k\in K^E}\sum_{r\in\Omega_k^E}e_{ir}^k\lambda_{kr}^E}_{\text{客户 }i\text{ 的总覆盖量}}=1.
$$

因此 $C$ 中每个客户贡献一个 1，共有 $|C|$ 个客户，故：

$$
\sum_{r\in\Omega^O}\left\lfloor p\sum_{i\in C}o_{ir}\right\rfloor\lambda_r^O+\sum_{k\in K^E}\sum_{r\in\Omega_k^E}\left\lfloor p\sum_{i\in C}e_{ir}^k\right\rfloor\lambda_{kr}^E\le p\sum_{i\in C}1=p|C|.
$$

这正是多起点适配的关键：客户由哪个起点的车辆服务可以不同，但**跨全部起点的覆盖量始终等于 1**。所以右端仍按客户数 $|C|$ 计算，不需要乘起点数量，也不按车辆剩余容量调整。

**（d）利用整数路线解，将右端进一步收紧为 $\lfloor p|C|\rfloor$。**

式 (4) 左端每条路线的割系数已经向下取整，因此是整数；在原可行整数解中，路线变量又是 0 或 1。因此各项“整数系数乘路线变量”都是整数，整个左端也一定是整数。

一个整数如果不超过 $p|C|$，就一定不超过“不大于 $p|C|$ 的最大整数”，也就是：

$$
\boxed{\sum_{r\in\Omega^O}\left\lfloor p\sum_{i\in C}o_{ir}\right\rfloor\lambda_r^O+\sum_{k\in K^E}\sum_{r\in\Omega_k^E}\left\lfloor p\sum_{i\in C}e_{ir}^k\right\rfloor\lambda_{kr}^E\le\lfloor p|C|\rfloor.}
$$

例如 $p=1/2$、$|C|=3$ 时，前三步只得到割左端不超过 1.5；再由整个左端为整数，才能推出它不超过 1。这就得到 DVRP-SRC (4)。

**为什么它能切掉分数解？** 对 LP 分数解，割系数虽然仍是整数，但乘上分数路线变量后，整个左端不一定是整数，不能使用最后一步。例如左端等于 1.5 时，不违反前三步的上界，却违反新增割要求的“不超过 1”。所以该割保留全部合法整数解，同时可能排除部分分数解。

综上，证明依赖的是**路线变量非负、客户覆盖等式和整数解的整数性**。它不使用外部起点选择等式，也不要求各起点的出发时间、容量相同；这些条件仍负责限定可行路线和车辆安排，并没有被删除。

**第二步：统一记号。** 令 $K=\{0\}\cup K^E$，$\Omega_0=\Omega^O$、$\Omega_k=\Omega_k^E$。将各起点的路线放入一个带起点身份的不交并 $\Omega$，并作如下对应：

| 路线来源 | 统一变量 $\lambda_r$ | 统一系数 $a_i^r$ | 统一成本 $c_r$ |
| --- | --- | --- | --- |
| 原始起点 $k(r)=0$ | $\lambda_r^O$ | $o_{ir}$ | $c_r^O$ |
| 外部起点 $k(r)=k$ | $\lambda_{kr}^E$ | $e_{ir}^k$ | $c_{kr}^E$ |

这里统一后的 $r$ 已包含起点身份。同一客户序列从不同起点出发仍是不同列，不能合并变量。由这个逐列对应，DVRP 的客户覆盖行和 SRC 分别变成：

$$
\sum_{r\in\Omega}a_i^r\lambda_r=1,\qquad i\in N.
\tag{5a}
$$

$$
\sum_{r\in\Omega}\left\lfloor p\sum_{i\in C}a_i^r\right\rfloor\lambda_r\le\lfloor p|C|\rfloor.
\tag{5b}
$$

它们与 (1)、(2) **形式相同，但路线集合含义不同**：标准 VRPTW 的列来自同一车场，本 DVRP 的列来自多个具有不同资源的起点。外部起点约束仍是 $\sum_{r\in\Omega_k}\lambda_r=1$，没有因统一记号而消失。

以下检验数和支配采用这套统一记号，避免反复展开两类路线。

### 2.4 检验数：增加外部起点对偶，割成本仍逐路线计算

**结论：多起点增加的是起点对偶项，不是另一套 SRC 系数。**

设客户行对偶为 $\pi_i$，外部起点行对偶为 $\mu_k$，约定 $\mu_0=0$。多条割用 $s\in\mathcal S$ 编号，记
$\alpha_s(r)=\lfloor p_s\sum_{i\in C_s}a_i^r\rfloor$、$b_s=\lfloor p_s|C_s|\rfloor$，其对偶 $\sigma_s\le0$。路线检验数为：

$$
\boxed{\bar c_r=c_r-\sum_{i\in N}\pi_i a_i^r-\mu_{k(r)}
-\sum_{s\in\mathcal S}\sigma_s\alpha_s(r).}
\tag{6}
$$

**依据：** 该列在客户行的系数为 $a_i^r$，在所属外部起点行的系数为 1，在割行的系数为 $\alpha_s(r)$；依次从目标系数中扣除“对偶乘列系数”即得 (6)。这里只展示这些行，若有其他割或显式分支行，仍须计入其对偶贡献。

**为什么 SRC 的对偶项形式不变？** 标准单车场与 DVRP 的 SRC 统一后都写成 $\sum_{r\in\Omega}\alpha_s(r)\lambda_r\le b_s$，其中 $\alpha_s(r)=\lfloor p_s\sum_{i\in C_s}a_i^r\rfloor$。因此，对同一基集和乘子，路线在割行中的系数仍按同一规则计算，检验数中的贡献仍为 $-\sigma_s\alpha_s(r)$；不会因为路线来自外部起点，就多乘一个起点系数。每条 SRC 是跨全部起点的一条约束，所以在同一次 LP 求解中，各起点的路线使用这条割的同一个对偶 $\sigma_s$，而不是每个起点各有一个 SRC 对偶。最小化方向及割的“$\le$”方向也未改变，故仍有 $\sigma_s\le0$。

**但这不表示 SRC 的对偶数值不变。** 对偶值由整个当前 LP 决定。DVRP 的路线集合、路线成本以及新增的外部起点等式，都可能改变最优对偶值；即使割的形式相同，单车场求出的 $\sigma_s$ 与 DVRP 求出的 $\sigma_s$ 也不必相等。这里沿用同一符号只是表示同一种约束的对偶，不能直接沿用单车场的数值。因此，准确说法是：**保留 SRC 系数和对偶贡献的计算形式，在当前 DVRP 主问题中重新求出对偶值。**

对前向标签，每个起点分别初始化：时间为 $\tau$ 或 $T^k$，后续载重从 0 累计且上限为 $Q$ 或 $R^k$，起始检验数扣除 $\mu_k$ 一次。每条割的余数 $f_s\in[0,1)$ 从 0 开始；经过客户 $j$ 时，令 $d_s(j)=\mathbf1[j\in C_s]$：

$$
\Delta\alpha_s=\lfloor f_s+p_s d_s(j)\rfloor,
\qquad f'_s=f_s+p_s d_s(j)-\Delta\alpha_s.
\tag{7}
$$

标签检验数增加 $-\sigma_s\Delta\alpha_s$。这些进位累计后恰好等于整条路线的 $\alpha_s(r)$；完整 SRC 在基集外不清除余数。外部直接返场路线的检验数为 $c_r-\mu_k$（不计其他行）。

### 2.5 支配：同一起点内保留资源条件和余数补偿

**结论：外部起点的不同时间和容量不要求更换补偿公式；关键是只在同一起点、同一子问题内比较，并保证可行后缀不丢失。**

令 $t(L)$ 为服务完成时间，$q(L)$ 为从本阶段起点起新增的载重，$V(L)$ 为已访问客户集，$g(L)$ 为已计入起点对偶和割费用的前缀检验数。对同终点的 elementary 标签 A、B，常用条件为：

$$
t(A)\le t(B),\qquad q(A)\le q(B),\qquad V(A)\subseteq V(B),
\qquad
\boxed{g(A)-\sum_{s:f_s(A)>f_s(B)}\sigma_s\le g(B).}
\tag{8}
$$

前三项利用时间、容量传播的单调性保证后缀可行；还须兼容分支义务等附加状态。以下成本证明要求共同后缀的非 SRC 新增成本相同。于是 (8) 是 A 支配 B 的充分条件，不是必要条件。

**为什么补偿足够？** 共同后缀对割 $s$ 再访问基集 $z_s$ 次，其新增系数为 $\lfloor f_s+p_s z_s\rfloor$。若 $f_s(A)\le f_s(B)$，A 不会净多进位；否则余数差小于 1，A 至多净多一次进位，即多付 $-\sigma_s$。逐割补足这项最坏差额后，(8) 保证 A 的完成检验数仍不大于 B。

同一起点的 $-\mu_k$ 在比较中相抵。不同起点即使坐标相同，也可能具有不同资源和路线归属，不能仅据 (8) 跨起点删除标签。

## 3. lm-SRC 如何适配 DVRP？

### 3.1 记忆定义与有效性：每条路线独立分段取整

**结论：同一条割可对所有起点使用共同的记忆集，但每条路线的余数独立初始化、独立推进。有限记忆只会弱化完整 SRC，因此仍然有效。**

对割 $s$ 选择 $C_s\subseteq M_s\subseteq N$。访问 $M_s$ 外客户时清除未进位余数，已经累计的整数系数保留。令 $z_{s\ell}(r)$ 为路线第 $\ell$ 个记忆内片段对 $C_s$ 的访问次数，定义：

$$
\widetilde\alpha_s(r)=\sum_\ell\lfloor p_s z_{s\ell}(r)\rfloor,
\qquad
\boxed{\sum_{r\in\Omega}\widetilde\alpha_s(r)\lambda_r\le b_s.}
\tag{9}
$$

**有效性的关键一步：**

$$
0\le\widetilde\alpha_s(r)
\le\left\lfloor p_s\sum_\ell z_{s\ell}(r)\right\rfloor
=\alpha_s(r).
$$

因为变量非负，lm 左端不超过完整 SRC 左端，故对原整数解仍满足同一右端。这个论证逐路线成立，与路线属于哪个起点无关。

注意，这不是在使用完整 SRC 的主问题中近似计算检验数：**主问题和定价必须同时使用 $\widetilde\alpha_s(r)$。** 两辆车各自的半份余数不能合并进位。

### 3.2 检验数：仅替换割系数，起点项不变

**结论：沿用 (6) 的行列关系，将完整系数换成 lm 系数即可；改变的是标签如何累计该系数。**

$$
\bar c_r^{\mathrm{lm}}=c_r-\sum_{i\in N}\pi_i a_i^r-\mu_{k(r)}
-\sum_{s\in\mathcal S}\sigma_s\widetilde\alpha_s(r).
\tag{10}
$$

每条路线仍从 $f_s=0$ 开始。访问客户 $j$ 时更新如下：

| 客户位置 | 新余数 $f'_s$ | 新增系数 $\Delta\widetilde\alpha_s$ |
| --- | --- | --- |
| $j\in C_s$ | $f_s+p_s-\lfloor f_s+p_s\rfloor$ | $\lfloor f_s+p_s\rfloor$ |
| $j\in M_s\setminus C_s$ | $f_s$ | 0 |
| $j\notin M_s$ | 0 | 0 |

每次向标签检验数加入 $-\sigma_s\Delta\widetilde\alpha_s$。每个片段的进位总数正好是 $\lfloor p_s z_{s\ell}(r)\rfloor$，故累计结果与 (9)、(10) 一致。返场不对不足 1 的余数另行进位。

外部起点所在的承诺客户已排除在 $N$ 外，其历史访问不能带入余数；直接返场路线的所有 lm 系数为 0。

### 3.3 支配：公式相同，证明需考虑共同重置

**结论：在 2.5 节相同的可行性与成本前提下，仍可使用 (8)，但 $f_s$ 和 $g$ 必须按 lm 规则计算。**

**为什么成立？** 对每条割，考察共同后缀第一次访问 $M_s$ 外客户之前的部分。此前和完整 SRC 一样，余数不同至多导致一次净进位差；到达该客户后，两标签余数同时归零，此后的共同后缀产生完全相同的割费用。若始终没有离开记忆集，则直接退化为完整 SRC 的证明。因此每条割的最坏额外费用仍不超过 $-\sigma_s\mathbf1[f_s(A)>f_s(B)]$，(8) 足以补偿。

已付费用不会在重置时消失，而是保留在 $g$ 中。同终点若位于 $M_s$ 外，该割的两个余数都为 0，不再要求补偿；这正是有限记忆可能改善支配的原因。但割更弱也可能扩大分支树，不能据此保证整体提速。

### 3.4 记忆选择：保证有效，不等于保留当前违反量

**结论：任意满足 $C_s\subseteq M_s\subseteq N$ 的记忆集都产生有效割；若还想保留当前完整 SRC 的违反量，则要照顾所有起点的正权重路线。**

设当前 LP 解为 $\lambda^*$。一个充分条件是：

$$
\widetilde\alpha_s(r)=\alpha_s(r)
\quad\text{对所有 }r\in\Omega\text{ 且 }\lambda_r^*>0.
\tag{11}
$$

在 $p_s=1/2$ 时，可按 Pecin 的构造从 $M_s=C_s$ 出发：对每条正权重路线，将第 1—2 次、第 3—4 次等成对基集访问之间的客户加入记忆，再跨所有起点的这些路线取并集。

**保证：** 每对访问均留在同一片段，产生一次进位，保留完整系数 $\lfloor m_s(r)/2\rfloor$，其中 $m_s(r)=\sum_{i\in C_s}a_i^r$；未配对的最后一次访问不影响系数。故满足 (11)，当前解上的左端与违反量不变。这里跨起点合并的是记忆集合，不是车辆余数。

这不证明记忆全局最小，也不保证未来所有路线的系数都与完整 SRC 相同。若只处理部分路线或截断记忆，必须重新计算实际 lm 违反量。

此外，固定 $C_s,p_s$ 时，扩大 $M_s$ 只会合并记忆片段；由 $\lfloor x\rfloor+\lfloor y\rfloor\le\lfloor x+y\rfloor$，路线系数不减。因此记忆越大，割不弱；$M_s=N$ 恢复完整 SRC，但定价未必更快。

## 4. 适配边界与讨论结论

| 问题 | 本 DVRP 的处理 |
| --- | --- |
| 多起点是否改变割的有效性？ | 不改变客户行取整及逐列弱化的证明；同一割跨全部起点求和 |
| 外部车辆已用容量与未来出发时间放在哪里？ | 放入该起点的可行路线域和标签初始资源，不改变割右端 |
| 外部起点、承诺客户是否计入割？ | 不计；割基集和记忆集只取当前待规划客户 |
| 起点不同是否需要不同支配公式？ | 同一起点内可共用公式；本文不提供跨起点支配结论 |
| 新动态阶段能否直接沿用旧割？ | 本文结论针对固定阶段；客户集变化后须重新定义或验证，不能无条件沿用 |

**与 ng-route 配合时：** 将 $a_i^r$ 解释为访问次数，而非是否出现。割的有效性和余数证明仍成立；支配的后缀可行性改用同一 ng 配置下的禁止记忆包含关系，若限制总访问次数，还要比较该资源。ng 记忆约束路线访问，lm 记忆计算割系数，两者不能混用，lm-SRC 也不保证排除所有重复访问。最终执行路线仍须满足 v4 的 elementary 要求。

**支配结论的范围：** 本文讨论前向标签、节点记忆及固定弧成本的 DVRP。额外分支状态、其他非加性割、载重相关弧成本或消弧机制，需要单独验证后缀条件，不能仅套用 (8)；双向拼接与弧记忆不在本文范围内。

## 参考依据

- Jepsen et al. (2008), *Subset-Row Inequalities Applied to the Vehicle-Routing Problem with Time Windows*：[本地原文](<../../../paper/Jepsen 等 - 2008 - Subset-Row Inequalities Applied to the Vehicle-Routing Problem with Time Windows.pdf/b50f2a41-f199-4e7b-b8ac-4f22afd398c4_origin.pdf>) §3 的 SRC，§4.1 的补偿支配。其基本乘子为正整数倒数；本文用统一乘子 $p$ 表示。
- Pecin et al. (2017), *Improved branch-cut-and-price for capacitated vehicle routing*：[本地转换稿](<../../../paper/Pecin 等 - 2017 - Improved branch-cut-and-price for capacitated vehicle routing.pdf/full.md>) §3 式 (13)/(14)、Algorithms 1/2 和 §4.1.1。本文采用其节点记忆、系数更新与记忆构造思路；资源支配前提按本 DVRP 明确列出，不照搬原文载重相关定价的条件。
- [DVRP 数学模型 v4](<../模型/DVRP 集合划分模型.md>)：业务语义与阶段约束的依据。本文多起点结论是据此作出的适配论证，不是前两篇论文直接研究该动态模型的结论。
