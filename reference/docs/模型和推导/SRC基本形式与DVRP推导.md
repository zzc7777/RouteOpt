# SRC：基本形式与 DVRP 推导

> 状态：已完成（数学阅读说明，不新增模型或算法实现）
>
> 最后更新：2026-11-19

先读本文理解“约束为什么正确”，再读[当前实现说明](../实现说明/DVRP当前SRC实现说明.md)理解“程序怎样执行”。更完整的支配与数值下界条件见[技术附页](../设计/M1-标准BP-DVRP/12a-割平面正确性与验证.md)。

## 1. SRC 想解决什么

SRC 是 Subset-Row Cut，通常译为“子集行割”：选取一部分客户覆盖行，组合后利用整数性得到一条新约束。

它不修改容量、时间窗或真实派车规则，而是排除一部分“客户覆盖正确、但路线变量是小数”的 LP 解。完整路线集合上的基础 LP 本来也可能有这些分数解，并不只是初始列不够造成的。

例如三条路线分别访问 `a,b`、`a,c`、`b,c`，每条路线权重都是 0.5。每个客户的覆盖量都是 1，但这不是可以执行的整数派车方案。下面推导的 3SRC 可以切掉它。

## 2. 从基本集合划分模型出发

设客户集合为 $N$，可行路线集合为 $\Omega$。$\lambda_r$ 表示是否选择路线 $r$，$a_{ir}$ 表示路线访问客户 $i$ 的次数。

真实路线不重复访问客户，所以 $a_{ir}\in\{0,1\}$；讨论 ng 松弛路线时允许 $a_{ir}\in\mathbb Z_{\ge0}$。客户覆盖等式为：

$$
\sum_{r\in\Omega}a_{ir}\lambda_r=1,\qquad i\in N.
$$

整数问题要求 $\lambda_r\in\{0,1\}$；LP 中放松为 $\lambda_r\ge0$。以下有效性证明只需 $\lambda_r$ 是非负整数，比二元条件更一般。

选取非空客户基集 $C\subseteq N$、乘子 $0<p<1$，定义：

$$
m_C(r)=\sum_{i\in C}a_{ir},\qquad
\alpha_{C,p}(r)=\lfloor p\,m_C(r)\rfloor.
$$

$m_C(r)$ 是该路线对 $C$ 的访问次数总和；$\alpha$ 是新割中该路线的系数。$\lfloor x\rfloor$ 表示向下取整，例如 $\lfloor1.5\rfloor=1$。

## 3. 基本 SRC 的逐步证明

**第一步：把 $C$ 中客户的覆盖等式相加，再乘以 $p$。**

$$
\sum_{r\in\Omega}p\,m_C(r)\lambda_r=p|C|.
$$

**第二步：将每条路线的系数向下取整。** 因为 $\lambda_r\ge0$，减小系数不会增大左侧：

$$
L:=\sum_{r\in\Omega}\lfloor p\,m_C(r)\rfloor\lambda_r
\le\sum_{r\in\Omega}p\,m_C(r)\lambda_r=p|C|.
$$

**第三步：使用路线变量的整数性。** 每个系数和每个 $\lambda_r$ 都是整数，所以 $L$ 是整数。整数 $L\le p|C|$ 必然意味着 $L\le\lfloor p|C|\rfloor$。

因此得到有效不等式：

$$
\boxed{\sum_{r\in\Omega}\alpha_{C,p}(r)\lambda_r
\le\lfloor p|C|\rfloor.}
$$

这就是一次 Chvátal–Gomory 取整得到的 SRC。关键不是“对任意等式随便取整”，而是第二步使用非负性，第三步使用整数性。LP 中的 $\lambda_r$ 是小数时，$L$ 未必是整数，因而可能违反新约束——这正是割能加强 LP 的原因。

注意，系数是 $\lfloor p\,m_C(r)\rfloor$，然后再乘 $\lambda_r$；不是对 $p\,m_C(r)\lambda_r$ 整项取整。最终得到的仍是线性约束。

### 3.1 最常用的三客户、二分之一乘子

取 $C=\{a,b,c\}$、$p=1/2$，右端为 $\lfloor3/2\rfloor=1$。

| 一条 elementary 路线访问了几个 C 内客户 | 0 | 1 | 2 | 3 |
| --- | ---: | ---: | ---: | ---: |
| 割系数 $\lfloor m_C(r)/2\rfloor$ | 0 | 0 | 1 | 1 |

因此，在整数方案中，至多一条选中路线可以服务这三个客户中的至少两个。若有两条这样的路线，就至少需要四次服务，而三个客户每人只能服务一次。

对第1节的分数解，新割左侧为 $0.5+0.5+0.5=1.5>1$，所以它被排除。但 `ab` 一条路线加 `c` 一条路线的整数方案，左侧为 $1+0=1$，仍然保留。

“3SRC”的 3 指基集中有三个客户，不指三阶 Chvátal–Gomory 割，也不指用了三辆车。它不要求客户在路线中相邻；完整 SRC 只看访问次数。

### 3.2 更一般的行乘子

为各客户选不同的非负乘子 $u_i$，同理可得：

$$
\sum_r\left\lfloor\sum_i u_i a_{ir}\right\rfloor\lambda_r
\le\left\lfloor\sum_i u_i\right\rfloor.
$$

取 $u_i=p$（$i\in C$）、其余为零，就回到上述 SRC。当前代码没有实现一般非均匀乘子；这里用于说明推导来源，不表示已有能力。

## 4. 套到当前 DVRP 的多起点阶段

本节严格使用 [v4 模型](<DVRP 数学模型-v4.md>) 的符号。$N$ 仅包含本阶段待规划客户，不含已完成或当前承诺客户。原始起点路线为 $p\in\Omega^O$，外部起点 $k$ 的路线为 $r\in\Omega_k^E$。

为避免与路线索引 $p$ 混淆，下面把 SRC 乘子改记为 $\theta$。客户覆盖约束是：

$$
\sum_{k\in K^E}\sum_{r\in\Omega_k^E}e_{ir}^k\lambda_{kr}^E
+\sum_{p\in\Omega^O}o_{ip}\lambda_p^O=1,\quad i\in N.
$$

外部起点还有 $\sum_{r\in\Omega_k^E}\lambda_{kr}^E=1$。本次 SRC 只组合客户覆盖行，不组合这些外部起点行。

取 $C\subseteq N$，分别定义路线系数：

$$
\alpha_{kr}^E=\left\lfloor\theta\sum_{i\in C}e_{ir}^k\right\rfloor,
\qquad
\alpha_p^O=\left\lfloor\theta\sum_{i\in C}o_{ip}\right\rfloor.
$$

把 $C$ 中客户覆盖行相加并乘 $\theta$，得到：

$$
\sum_{k,r}\theta\!\left(\sum_{i\in C}e_{ir}^k\right)\lambda_{kr}^E
+\sum_p\theta\!\left(\sum_{i\in C}o_{ip}\right)\lambda_p^O=\theta|C|.
$$

系数向下取整后左侧不增；在整数派车方案中，它仍是整数。因此：

$$
\boxed{\sum_{k\in K^E}\sum_{r\in\Omega_k^E}\alpha_{kr}^E\lambda_{kr}^E
+\sum_{p\in\Omega^O}\alpha_p^O\lambda_p^O
\le\lfloor\theta|C|\rfloor.}
$$

这就是 DVRP 阶段的 SRC：**同一个客户基集对应一条跨所有起点路线的约束，而不是每个起点另加一份配额。** 每条路线仍保留自己的起点身份，没有合并路线变量。

### 4.1 一个同时满足外部起点等式的分数例子

假定下面三条路线都满足各自时间和容量限制：

| 路线 | 起点 | 访问客户 | LP 权重 | 3SRC 系数 |
| --- | --- | --- | ---: | ---: |
| $r_1$ | 外部起点 $k$ | a,b | 0.5 | 1 |
| $r_2$ | 外部起点 $k$ | a,c | 0.5 | 1 |
| $p_1$ | 原始起点 O | b,c | 0.5 | 1 |

客户 a、b、c 各覆盖1；外部起点 $k$ 的路线权重也恰好为1。基础 LP 的两类等式都满足，但跨起点 SRC 左侧为1.5、右侧为1，仍能切掉它。只分别检查各起点会漏掉这次跨起点的违反。

### 4.2 多起点带来的差异在哪里

- $T^k$、$R^k$、时间窗和返场期限决定哪些路线进入 $\Omega_k^E$，不改变上述取整证明。
- 外部直接返场路线没有待规划客户，所以系数为0；它仍参与外部起点的“恰好一条”约束。
- 外部起点即使位于某个客户坐标，也只是起点副本，不计作一次客户访问；承诺客户已在阶段外固定。
- 原始车场车辆数不限、固定剩余成本 $C_\tau^{\mathrm{fix}}$，均不出现在 SRC 推导中。
- 不需要额外先建弧流模型，也不因四种弧分支的聚合方式改变有效性；有效割对限制后的子域仍有效。
- 下一个动态阶段重新定义 $N$ 和路线集合。数学形式可复用，当前实现不跨阶段继承旧割对象。

## 5. ng-route 会重复访问，公式还成立吗

成立，但 $a_{ir}$ 必须按**访问次数**计，不能把出现多次的客户简单记为1。现有 ng 主问题的覆盖等式也是按次数建模。

前面的证明不要求 $a_{ir}\le1$，只要求客户行成立、路线变量为非负整数。因此在 ng 路线域上仍能得到有效割；它当然不会排除原始 elementary 整数解。

例如 $C=\{a\}$、$\theta=1/2$ 时右端为0，访问 a 两次的路线系数为1，完整1SRC迫使这条列的权重为0。它在纯 elementary 路线域里全是零系数，没有作用；在 ng 分数 LP 里却可能有用。

这不表示1SRC代替了所有 ng 加强。当前实现使用下面的有限记忆系数，不一定识别每一个重复访问环；最终派车仍独立检查不重复服务。

## 6. 从完整 SRC 到当前使用的 lm-SRC

完整 SRC 需要沿整条路线记住未凑成整数的部分。有限记忆版本给每条割设置 $C\subseteq M\subseteq N$：经过 $M$ 外的客户时，清空未进位的余数，但保留已经产生的整数系数。

把客户序列按 $M$ 外客户切成若干段，第 $t$ 段对 $C$ 的访问次数为 $z_t$，定义：

$$
\alpha_{C,M,\theta}(r)=\sum_t\lfloor\theta z_t\rfloor
\le\left\lfloor\theta\sum_tz_t\right\rfloor
=\alpha_{C,\theta}(r).
$$

不等式成立是因为每段向下取整后的和是整数，并且不超过 $\theta\sum_tz_t$。于是对任何真实整数方案：

$$
\sum_r\alpha_{C,M,\theta}(r)\lambda_r
\le\sum_r\alpha_{C,\theta}(r)\lambda_r
\le\lfloor\theta|C|\rfloor.
$$

所以 lm-SRC 是完整 SRC 的**有效弱化**，不是近似系数误差；$M=N$ 时二者相同。多起点情形只需把这里的 $\sum_r$ 展开成第4节的两类路线求和。

例如 $C=\{a,b,c\}$、路线 `a→x→b`、$\theta=1/2$：完整系数为1；若 $x\notin M$，两段各贡献 $\lfloor1/2\rfloor=0$，lm系数为0；把 x 纳入 M 后，系数恢复为1。因而完整 SRC 违反，不保证任意 M 对应的 lm-SRC 也违反，必须重新计算。

若 $M\subseteq M'$，原来的段只会合并，故 $\alpha_{C,M}\le\alpha_{C,M'}\le\alpha_C$。扩大记忆可加强割，但会增加定价负担；当前实现只扩大、不缩减。

## 7. 依据与边界

- 基本 SRC 与 lm-SRC 定义对应 Pecin 等（2017）第3节式(13)、(14)和算法1/2：[本地原文](<../../paper/Pecin 等 - 2017 - Improved branch-cut-and-price for capacitated vehicle routing.pdf/full.md>)；出版信息见[论文记录](https://repub.eur.nl/pub/117333)（DOI：10.1007/s12532-016-0108-8）。原文还讨论了更多基集大小和乘子，不能把它们当作当前代码已实现。
- 第4节是在本项目 v4 阶段模型上的展开证明，不宣称论文直接研究了本项目动态业务。
- 上述本地论文目录是用户参考材料，未纳入本次版本归档；其他工作副本缺少该目录时，可通过出版记录/DOI查阅，本文推导不依赖其参与构建。
- 数学证明采用精确算术。CPLEX 容差、dual符号、版本及路线检查是实现层的额外保护；测试通过不等于所有输入的形式化验证。
