# DVRP 与标准 SRC 的一致性证明

> 状态：已完成（数学讨论稿·简版）
>
> 最后更新：2026-11-24

**核心结论：固定一个 DVRP 阶段后，其 SRC 就是标准 SRC 构造在该阶段客户覆盖矩阵上的直接应用，并非一种新的割。保留路线起点身份后，两者的系数定义、右端及取整证明完全一致。**

这里的“一致”指割的数学构造，不表示单车场与 DVRP 的路线集合、完整可行域、对偶数值或最优目标相同。本文以 [v4 模型](<../模型/DVRP 集合划分模型.md>) 为依据，只保留核心证明及必要推论；逐项解释见[详细稿](DVRP中SRC与lm-SRC的适配与正确性.md)，不讨论具体软件的车辆数约束。

## 1. 标准 SRC：作为比较基准

设 $N$ 为客户集，$\Omega$ 为可行 elementary 路线集合，$a_i^r\in\{0,1\}$ 表示路线 $r$ 是否服务客户 $i$，$\lambda_r\in\{0,1\}$ 表示是否选择该路线。客户覆盖约束为：

$$
\sum_{r\in\Omega}a_i^r\lambda_r=1,\qquad i\in N.
\tag{1}
$$

固定非空基集 $C\subseteq N$ 和有理乘子 $0<p<1$，标准 SRC 为：

$$
\boxed{\sum_{r\in\Omega}\left\lfloor p\sum_{i\in C}a_i^r\right\rfloor\lambda_r\le\lfloor p|C|\rfloor.}
\tag{2}
$$

该构造只读取客户覆盖矩阵的列系数，不读取路线的车场、出发时间或容量；这些信息通过 $\Omega$ 限定哪些列可用。Jepsen 的倒数乘子形式是其特例；这里采用 Pecin 的统一乘子 $p$ 记号。

## 2. 核心定理：DVRP-SRC 与标准 SRC 是同一构造

固定动态时刻 $\tau$，$N$ 仅包含已公开、未完成且不属于当前承诺任务的客户。沿用 v4：$\Omega^O$ 为原始起点路线集，$\Omega_k^E$ 为外部起点 $k\in K^E$ 的路线集；为避免与割乘子 $p$ 混淆，两类路线均以 $r$ 编号。客户行与外部起点行分别为：

$$
\sum_{r\in\Omega^O}o_{ir}\lambda_r^O+\sum_{k\in K^E}\sum_{r\in\Omega_k^E}e_{ir}^k\lambda_{kr}^E=1,\qquad i\in N.
\tag{3}
$$

$$
\sum_{r\in\Omega_k^E}\lambda_{kr}^E=1,\qquad k\in K^E.
\tag{4}
$$

其中 $o_{ir},e_{ir}^k$ 是客户覆盖系数，路线变量均为 0–1 变量。出发时间、剩余容量和返场期限已包含在各自的路线集合中。

**定理。** 对任意上述 $C,p$，下式对每个 DVRP 可行整数解有效，且它正是标准 SRC (2) 在 DVRP 客户覆盖矩阵上的实例：

$$
\boxed{\sum_{r\in\Omega^O}\left\lfloor p\sum_{i\in C}o_{ir}\right\rfloor\lambda_r^O+\sum_{k\in K^E}\sum_{r\in\Omega_k^E}\left\lfloor p\sum_{i\in C}e_{ir}^k\right\rfloor\lambda_{kr}^E\le\lfloor p|C|\rfloor.}
\tag{5}
$$

下面给出两种证明：第一种通过逐列对应说明它就是标准 SRC；第二种不统一路线记号，直接从 DVRP 的两类路线约束推导。

### 2.1 证明一：逐列对应到标准 SRC

**第一步：建立不丢失信息的逐列对应。** 令 $K=\{0\}\cup K^E$、$\Omega_0=\Omega^O$、$\Omega_k=\Omega_k^E$，定义带起点标记的路线集合：

$$
\Omega^D=\bigcup_{k\in K}\bigl(\{k\}\times\Omega_k\bigr).
$$

把原始列记为 $(0,r)$，外部列记为 $(k,r)$，作以下对应：

| DVRP 中的列 | 统一路线变量 | 统一客户系数 |
| --- | --- | --- |
| 原始路线 $r\in\Omega^O$ | $\lambda_{(0,r)}=\lambda_r^O$ | $a_i^{(0,r)}=o_{ir}$ |
| 外部路线 $r\in\Omega_k^E$ | $\lambda_{(k,r)}=\lambda_{kr}^E$ | $a_i^{(k,r)}=e_{ir}^k$ |

这是列索引的一一重命名，不是合并变量。同一客户序列从不同起点出发，仍是不同列。此后用 $r\in\Omega^D$ 简记带起点身份的完整列索引，式 (3) 恰好变成 $\sum_{r\in\Omega^D}a_i^r\lambda_r=1$；这与 (1) 具有相同的客户覆盖结构。

**第二步：应用标准 SRC 的取整证明。** 任取一个 DVRP 可行整数解。由 $\lfloor x\rfloor\le x$、$\lambda_r\ge0$ 以及客户覆盖等式，有：

$$
\sum_{r\in\Omega^D}\left\lfloor p\sum_{i\in C}a_i^r\right\rfloor\lambda_r\le p\sum_{i\in C}\sum_{r\in\Omega^D}a_i^r\lambda_r=p|C|.
\tag{6}
$$

左端的每个取整系数为整数，路线变量也为整数，故整个左端为整数。因此可将右端向下取整，得到：

$$
\sum_{r\in\Omega^D}\left\lfloor p\sum_{i\in C}a_i^r\right\rfloor\lambda_r\le\lfloor p|C|\rfloor.
\tag{7}
$$

**第三步：还原 DVRP 记号，确认逐项一致。** 按第一步的对应展开 (7)，原始列的系数就是 $\lfloor p\sum_{i\in C}o_{ir}\rfloor$，外部列的系数就是 $\lfloor p\sum_{i\in C}e_{ir}^k\rfloor$，右端仍为 $\lfloor p|C|\rfloor$，恰好得到 (5)。这不仅证明其有效，也证明它与标准 SRC 使用完全相同的系数映射和右端构造。证毕。

### 2.2 证明二：直接展开 DVRP 的两类路线

本证明保留 $\lambda_r^O,\lambda_{kr}^E$ 和 $o_{ir},e_{ir}^k$，不使用统一路线集合 $\Omega^D$。任取一个 DVRP 可行整数解。

**第一步：逐路线去掉向下取整，得到上界。** 由 $\lfloor x\rfloor\le x$ 及两类路线变量非负，有：

$$
\sum_{r\in\Omega^O}\left\lfloor p\sum_{i\in C}o_{ir}\right\rfloor\lambda_r^O+\sum_{k\in K^E}\sum_{r\in\Omega_k^E}\left\lfloor p\sum_{i\in C}e_{ir}^k\right\rfloor\lambda_{kr}^E\le p\sum_{r\in\Omega^O}\sum_{i\in C}o_{ir}\lambda_r^O+p\sum_{k\in K^E}\sum_{r\in\Omega_k^E}\sum_{i\in C}e_{ir}^k\lambda_{kr}^E.
$$

**第二步：交换求和顺序，代入客户覆盖约束。** 上式右端等于：

$$
p\sum_{i\in C}\left(\sum_{r\in\Omega^O}o_{ir}\lambda_r^O+\sum_{k\in K^E}\sum_{r\in\Omega_k^E}e_{ir}^k\lambda_{kr}^E\right)=p\sum_{i\in C}1=p|C|.
$$

其中括号内正是式 (3) 中客户 $i$ 跨全部起点的覆盖量，等于 1。因此式 (5) 的完整左端不超过 $p|C|$。

**第三步：使用整数性完成取整。** 左端各割系数均为整数，两类路线变量也均为整数，故左端为整数。由其不超过 $p|C|$，必有其不超过 $\lfloor p|C|\rfloor$，即得 (5)。

对照标准 SRC (2)，上述构造仍是对同一组客户行使用乘子 $p$，将每一列的加权覆盖系数向下取整，再利用整数性将右端收紧。原始列和外部列采用完全相同的系数规则，没有引入起点相关乘子或额外右端。因此得到的正是标准 SRC 构造，而不是另一种多起点专用割。证毕。

**两种证明的关系。** 证明一突出“客户覆盖矩阵与列系数的对应”；证明二突出“直接从 DVRP 约束得到有效不等式”。两者是同一取整原理的两种证明路径，不是依赖不同数学原理的两种割。

两种证明都没有使用外部起点行 (4)，也不要求各起点的时间、容量相同。保留这些额外约束只会进一步限制可行解，不会破坏已经证明的割有效性。**同一条割跨所有起点汇总，并不为每个起点分别配置一份右端。** 外部直接返场列的覆盖系数全为零，所以 SRC 系数也为零。

## 3. 简短推论：哪些形式可以沿用？

以下固定当前 LP 和割集合，记 $\alpha_s(r)=\lfloor p_s\sum_{i\in C_s}a_i^r\rfloor$、$b_s=\lfloor p_s|C_s|\rfloor$。检验数由行列系数直接推出；支配和有限记忆还需下面明确给出的状态条件，不能仅凭公式外形相同就省略这些条件。

### 3.1 检验数：SRC 项相同，外部路线另有起点项

设客户对偶为 $\pi_i$，SRC 对偶为 $\sigma_s\le0$。仅考虑客户行与 SRC 时，标准单车场检验数为：

$$
\bar c_r^{\mathrm{VRPTW}}=c_r-\sum_{i\in N}\pi_i a_i^r-\sum_s\sigma_s\alpha_s(r).
$$

DVRP 增加外部起点行的对偶 $\mu_k$，于是：

$$
\bar c_r^{\mathrm{DVRP}}=c_r-\sum_{i\in N}\pi_i a_i^r-\mu_{k(r)}-\sum_s\sigma_s\alpha_s(r),\qquad \mu_0=0.
$$

**理由：** 定理已确认 SRC 的列系数仍为 $\alpha_s(r)$，所以其贡献仍为 $-\sigma_s\alpha_s(r)$；外部路线在所属起点行中的系数为 1，故只额外扣除一次 $\mu_k$。同一条 SRC 对全部起点只有一个对偶。这里相同的是计算形式，不是不同模型求得的对偶数值；其他割或显式分支行的贡献须另外计入。

### 3.2 SRC 支配：在同一起点内沿用补偿规则

考虑同一起点、同一子问题、同终点的前向 elementary 标签 A、B。令 $t,q,V,g,f_s$ 分别为服务完成时间、后续累计需求、已访问客户集、前缀检验数和 SRC 余数。固定弧成本、允许等待，并保证分支等附加状态兼容以及共同后缀的非 SRC 新增成本相同。以下仍是充分支配条件：

$$
t(A)\le t(B),\qquad q(A)\le q(B),\qquad V(A)\subseteq V(B),\qquad g(A)-\sum_{s:f_s(A)>f_s(B)}\sigma_s\le g(B).
$$

**简证：** 同起点共用 $\tau,Q$ 或 $T^k,R^k$，前三项保证 B 的可行后缀也可接到 A。因系数定义相同，每条割仍采用余数 $f_s\in[0,1)$；共同后缀再访问基集 $z_s$ 次时，有：

$$
\lfloor f_s(A)+p_s z_s\rfloor-\lfloor f_s(B)+p_s z_s\rfloor\le\mathbf1[f_s(A)>f_s(B)].
$$

乘以非负的 $-\sigma_s$ 并对割求和，即得上式补偿足以覆盖最坏新增成本差。$g(A),g(B)$ 内的同一起点项 $-\mu_k$ 相抵。因此沿用的是原支配证明；**DVRP 改变初始资源，不改变这一差额界，但本结论不授权跨起点支配。**

### 3.3 lm-SRC：相同的逐路线弱化及余数重置

选取 $C_s\subseteq M_s\subseteq N$。每条路线从余数 0 开始，离开 $M_s$ 时只清除余数，保留已产生的整数系数。记第 $\ell$ 个记忆内片段对基集的访问次数为 $z_{s\ell}(r)$，则仍定义：

$$
\widetilde\alpha_s(r)=\sum_\ell\lfloor p_s z_{s\ell}(r)\rfloor,\qquad \sum_{r\in\Omega^D}\widetilde\alpha_s(r)\lambda_r\le b_s.
$$

**有效性简证：** 每次基集访问恰好属于一个片段，因此：

$$
0\le\widetilde\alpha_s(r)\le\left\lfloor p_s\sum_\ell z_{s\ell}(r)\right\rfloor=\alpha_s(r).
$$

由路线变量非负及核心定理，lm-SRC 左端不超过有效的完整 SRC 左端，故仍有效。此证明逐路线成立，与起点无关。主问题与定价都将 $\alpha_s$ 替换为 $\widetilde\alpha_s$，检验数中的起点项不变。

**支配简证：** 在 3.2 节的同一起点及后缀条件下，共同后缀首次离开同一记忆集之前，仍适用上述至多一次净进位差；离开时两个余数同时归零，之后割费用完全相同。因此保留同一补偿规则，但 $f_s,g$ 必须按 lm 规则计算。

DVRP 只需额外明确：记忆集只包含当前待规划客户；承诺客户的历史访问不带入余数；各路线独立初始化、不跨车辆合并余数。若要求保留当前完整 SRC 的违反量，记忆选择还须涵盖所有起点的正权重路线，而不只是原始起点的路线。

## 4. 结论与范围

**DVRP 并未改变 SRC 的数学构造。检验数的 SRC 项直接由该一致性推出；补充同起点资源与后缀条件后，原补偿支配可沿用；采用同一节点记忆规则后，lm-SRC 的弱化证明及支配也可沿用。外部起点对偶和初始资源属于阶段模型的变化，而不是 SRC 本身的变化。**

本稿以 v4 的 elementary 路线说明。若用于 ng 松弛，客户系数应按访问次数计算，割的取整与弱化证明仍成立；但支配须改用 ng 记忆和相应资源条件，不能直接把 $V$ 的包含关系原样照搬。结论限于固定阶段的前向标签和节点记忆，不代表跨阶段割、双向拼接或弧记忆已得到证明。

参考：[Jepsen et al. (2008) §3、§4.1](<../../../paper/Jepsen 等 - 2008 - Subset-Row Inequalities Applied to the Vehicle-Routing Problem with Time Windows.pdf/full.md>)；[Pecin et al. (2017) §3 式 (13)/(14)、Algorithm 1](<../../../paper/Pecin 等 - 2017 - Improved branch-cut-and-price for capacitated vehicle routing.pdf/full.md>)。本文的多起点适配论证基于 v4，不是上述论文直接研究该动态模型的结论。
