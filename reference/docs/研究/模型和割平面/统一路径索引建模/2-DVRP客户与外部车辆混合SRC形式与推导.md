# DVRP客户与外部车辆混合SRC形式与推导

> 状态：草案
>
> 最后更新：2026-12-07

## 1. 模型约束

采用 [DVRP集合划分模型V2](1-DVRP集合划分模型V2.md) 的记号。$N$ 为待规划客户集合，$K^E$ 为外部车辆集合，$\Omega$ 为全部可行路径集合。$\lambda_r$ 表示是否选择路径 $r$，$a_{ir}$ 表示路径 $r$ 是否服务客户 $i$，$b_{kr}$ 表示路径 $r$ 是否属于外部车辆 $k$。

客户覆盖等式为

$$
\sum_{r\in\Omega}a_{ir}\lambda_r=1, \qquad i\in N. \tag{1}
$$

外部车辆路径选择等式为

$$
\sum_{r\in\Omega}b_{kr}\lambda_r=1, \qquad k\in K^E. \tag{2}
$$

其中，$\lambda_r\in\{0,1\}$。原始车场路径的所有 $b_{kr}$ 均为零；每条外部路径仅有所属车辆的 $b_{kr}=1$，直接返场路径也包括在式（2）中。

## 2. 混合 SRC 的形式

选取非空客户集合 $C\subseteq N$、非空外部车辆集合 $D\subseteq K^E$，并对这些行统一使用有理乘子 $0<p<1$。对应的客户与外部车辆混合 SRC 为

$$
\boxed{ \sum_{r\in\Omega} \left\lfloor p\left( \sum_{i\in C}a_{ir} +\sum_{k\in D}b_{kr} \right) \right\rfloor\lambda_r \le \left\lfloor p(|C|+|D|)\right\rfloor. } \tag{3}
$$

对每条路径，先累计选中客户行和车辆行的系数，乘以 $p$，再向下取整。$\sum_{k\in D}b_{kr}$ 在路径属于 $D$ 中某辆车时为 1，其他情况为 0；单条路径的车辆部分至多贡献一个 $p$。右端则将全部选中行的右端加权后取整。

## 3. 从模型约束得到混合 SRC

**第一步：选取两类等式并加权求和。**

将 $C$ 中每条客户覆盖等式和 $D$ 中每条车辆选择等式均乘以 $p$，相加得到

$$
p\sum_{i\in C}\sum_{r\in\Omega}a_{ir}\lambda_r +p\sum_{k\in D}\sum_{r\in\Omega}b_{kr}\lambda_r =p(|C|+|D|). \tag{4}
$$

**第二步：按同一个路径变量合并系数。**

交换式（4）的求和顺序，得到

$$
\sum_{r\in\Omega} p\left( \sum_{i\in C}a_{ir} +\sum_{k\in D}b_{kr} \right)\lambda_r =p(|C|+|D|). \tag{5}
$$

**第三步：逐列取整，并利用整数性收紧右端。**

由于 $\lambda_r\ge0$ 且 $\lfloor x\rfloor\le x$，式（5）给出

$$
\sum_{r\in\Omega} \left\lfloor p\left( \sum_{i\in C}a_{ir} +\sum_{k\in D}b_{kr} \right) \right\rfloor\lambda_r \le p(|C|+|D|). \tag{6}
$$

对整数路径解，式（6）左端的系数和变量均为整数，所以整个左端为整数。将右端收紧为 $\lfloor p(|C|+|D|)\rfloor$，即得到式（3）。

标准定理与最优性保持推论见[有效性证明](3-DVRP客户与外部车辆混合SRC标准有效性证明.md)。
