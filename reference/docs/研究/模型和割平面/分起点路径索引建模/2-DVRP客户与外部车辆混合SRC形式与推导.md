# DVRP客户与外部车辆混合SRC形式与推导

> 状态：草案
>
> 最后更新：2026-12-07

## 1. 模型约束

采用 [DVRP 集合划分模型](<1-DVRP 集合划分模型.md>) 的记号。$N$ 为待规划客户集合，$K^E$ 为外部车辆集合，$\Omega^O$ 为原始车场路径集合，$\Omega_k^E$ 为外部车辆 $k$ 的路径集合。两类路径在本文中均以 $r$ 编号。

$\lambda_r^O$ 表示是否选择原始路径 $r$，$\lambda_{kr}^E$ 表示车辆 $k$ 是否选择路径 $r$；$o_{ir}$、$e_{ir}^k$ 分别表示这两类路径是否服务客户 $i$。

客户覆盖等式为

$$
\sum_{r\in\Omega^O}o_{ir}\lambda_r^O +\sum_{k\in K^E}\sum_{r\in\Omega_k^E}e_{ir}^k\lambda_{kr}^E =1, \qquad i\in N. \tag{1}
$$

外部车辆路径选择等式为

$$
\sum_{r\in\Omega_k^E}\lambda_{kr}^E=1, \qquad k\in K^E. \tag{2}
$$

其中，两类路径变量均取 0 或 1。$\Omega_k^E$ 包括车辆 $k$ 的直接返场路径；原始车场待命车辆数量不限，不建立相应车辆选择等式。

## 2. 混合 SRC 的形式

选取非空客户集合 $C\subseteq N$、非空外部车辆集合 $D\subseteq K^E$，并对这些行统一使用有理乘子 $0<p<1$。对应的客户与外部车辆混合 SRC 为

$$
\boxed{ \sum_{r\in\Omega^O} \left\lfloor p\sum_{i\in C}o_{ir}\right\rfloor\lambda_r^O + \sum_{k\in K^E}\sum_{r\in\Omega_k^E} \left\lfloor p\left(\sum_{i\in C}e_{ir}^k+\mathbf1[k\in D]\right) \right\rfloor\lambda_{kr}^E \le \left\lfloor p(|C|+|D|)\right\rfloor. } \tag{3}
$$

原始路径只累计选中客户行的权重。外部车辆 $k$ 的路径还在其所属车辆的选择行中出现一次，因此在 $k\in D$ 时额外累计一个 $p$，再与客户贡献共同取整。两类路径的贡献相加后共同受一个右端约束。

## 3. 从模型约束得到混合 SRC

**第一步：选取两类等式并加权求和。**

将 $C$ 中每条客户覆盖等式和 $D$ 中每条车辆选择等式均乘以 $p$，相加得到

$$
p\sum_{i\in C}\left( \sum_{r\in\Omega^O}o_{ir}\lambda_r^O +\sum_{k\in K^E}\sum_{r\in\Omega_k^E}e_{ir}^k\lambda_{kr}^E \right) +p\sum_{k\in D}\sum_{r\in\Omega_k^E}\lambda_{kr}^E =p(|C|+|D|). \tag{4}
$$

**第二步：按同一个路径变量合并系数。**

对原始路径，合并后的系数为 $p\sum_{i\in C}o_{ir}$。对外部车辆 $k$ 的路径，系数为 $p(\sum_{i\in C}e_{ir}^k+\mathbf1[k\in D])$。因此式（4）写为

$$
\sum_{r\in\Omega^O} p\sum_{i\in C}o_{ir}\lambda_r^O + \sum_{k\in K^E}\sum_{r\in\Omega_k^E} p\left(\sum_{i\in C}e_{ir}^k+\mathbf1[k\in D]\right)\lambda_{kr}^E =p(|C|+|D|). \tag{5}
$$

**第三步：逐列取整，并利用整数性收紧右端。**

两类路径变量均非负。对式（5）中每个变量的系数向下取整，左端不会增大，故

$$
\sum_{r\in\Omega^O} \left\lfloor p\sum_{i\in C}o_{ir}\right\rfloor\lambda_r^O + \sum_{k\in K^E}\sum_{r\in\Omega_k^E} \left\lfloor p\left(\sum_{i\in C}e_{ir}^k+\mathbf1[k\in D]\right) \right\rfloor\lambda_{kr}^E \le p(|C|+|D|). \tag{6}
$$

对整数路径解，式（6）左端的系数和变量均为整数，所以整个左端为整数。将右端收紧为 $\lfloor p(|C|+|D|)\rfloor$，即得到式（3）。

标准定理与最优性保持推论见[有效性证明](3-DVRP客户与外部车辆混合SRC标准有效性证明.md)。
