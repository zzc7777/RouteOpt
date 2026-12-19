# DVRP客户与外部车辆混合SRC标准有效性证明

> 状态：草案
>
> 最后更新：2026-12-07

本文采用 [DVRP集合划分模型V2](1-DVRP集合划分模型V2.md) 的符号，证明[混合SRC形式与推导](2-DVRP客户与外部车辆混合SRC形式与推导.md)中的不等式对全部整数可行解有效，并给出整数最优性保持的推论。

## 1. 有效性定理

**定理。** 固定一个动态阶段。对任意非空客户集合 $C\subseteq N$、非空外部车辆集合 $D\subseteq K^E$ 和有理乘子 $0<p<1$，下列混合 SRC 对该阶段模型的所有整数可行解均成立：

$$
\boxed{\sum_{r\in\Omega}\left\lfloor p\left(\sum_{i\in C}a_{ir}+\sum_{k\in D}b_{kr}\right)\right\rfloor\lambda_r\le\left\lfloor p(|C|+|D|)\right\rfloor.}\tag{1}
$$

**证明。** 任取原模型的一个整数可行解 $\hat\lambda$。由可行性，它满足客户覆盖等式和外部车辆路径选择等式：

$$
\sum_{r\in\Omega}a_{ir}\hat\lambda_r=1,\qquad i\in N.\tag{2}
$$

$$
\sum_{r\in\Omega}b_{kr}\hat\lambda_r=1,\qquad k\in K^E.\tag{3}
$$

将 $C$ 中的式（2）与 $D$ 中的式（3）分别乘以 $p$ 后相加，并按路径变量合并系数，得到

$$
\sum_{r\in\Omega}p\left(\sum_{i\in C}a_{ir}+\sum_{k\in D}b_{kr}\right)\hat\lambda_r=p(|C|+|D|).\tag{4}
$$

记式（1）左端在 $\hat\lambda$ 处的值为 $L(\hat\lambda)$。由于 $\hat\lambda_r\ge0$ 且 $\lfloor x\rfloor\le x$，由式（4）有

$$
L(\hat\lambda)=\sum_{r\in\Omega}\left\lfloor p\left(\sum_{i\in C}a_{ir}+\sum_{k\in D}b_{kr}\right)\right\rfloor\hat\lambda_r\le p(|C|+|D|).\tag{5}
$$

每个取整系数均为整数，且 $\hat\lambda_r\in\{0,1\}$，所以 $L(\hat\lambda)$ 为整数。因此式（5）进一步给出

$$
L(\hat\lambda)\le\left\lfloor p(|C|+|D|)\right\rfloor.\tag{6}
$$

这正是式（1）在 $\hat\lambda$ 处成立。由于 $\hat\lambda$ 是任意选取的整数可行解，式（1）对原模型的全部整数可行解均成立。证毕。

## 2. 整数最优性保持

**推论。** 加入任意一组上述混合 SRC 后，原模型的整数可行解集合保持不变。若原模型存在整数最优解，且目标函数不变，则原整数最优值和全部整数最优解均被保留。

**证明。** 设原模型的整数可行解集合为 $F$，加入这些割后的整数可行解集合为 $F_{\mathrm{cut}}$。

由于新增约束，$F_{\mathrm{cut}}\subseteq F$。另一方面，由有效性定理，每个 $\lambda\in F$ 都满足新增割，因此 $F\subseteq F_{\mathrm{cut}}$。于是

$$
F_{\mathrm{cut}}=F.\tag{7}
$$

记原目标函数为 $f(\lambda)=C_\tau^{\mathrm{fix}}+\sum_{r\in\Omega}c_r\lambda_r$。若原模型存在整数最优解，则

$$
\min_{\lambda\in F_{\mathrm{cut}}}f(\lambda)=\min_{\lambda\in F}f(\lambda).\tag{8}
$$

两个模型的整数可行解集合和目标函数均相同，故全部整数最优解也相同。证毕。
