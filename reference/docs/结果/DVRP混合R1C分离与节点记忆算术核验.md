# DVRP 混合 R1C 分离与节点记忆算术核验

> 状态：已完成（数学规则的小规模独立核对） · 最后更新：2026-12-23

[两套推导与阅读顺序](../研究/模型和割平面/README.md) · [当前普通客户割实现](../实现说明/DVRP当前SRC实现说明.md)

本次使用 Python 3.12.3 标准库，不调用生产系数函数、求解器或实例文件。两个模型只改变列的索引，核对时用“起点、客户序列、LP 值”识别一列。下方整数运算没有随机抽样。

## 1. 核对了什么

| 对象 | 两种独立计算 | 结果 |
| --- | --- | --- |
| 固定客户的选车 | 枚举每一种车与乘子的分配，和按增量截断后匹配的最优值比较 | 46,656 种覆盖配置、279,936 种分配，最优值全部一致 |
| 车辆乘子转移 | 对有正违反的分配，直接转移乘子并复算，核对第 4.6 节命题 5 | 3,984 个正违反分配，两辆入选车共 7,968 次上界检查通过 |
| 记忆与系数 | 整体求和取整、逐步清零进位、完整余数下降次数及图约束相互核对 | 122,850 组路径与初值，491,400 组记忆选择全部一致 |
| 双向拼接 | 每个切分位置单独正扫、反扫，再补一次余数进位，与整列正扫比较 | 2,785,320 次检查一致，包含空前缀与空后缀 |
| 两组 LP 例子 | 复算等式和全记忆系数，枚举每个起点的全部补记方案并核对最小解 | 本报告中 main 与 more 两组输入的违反量分别为 0.5 和 0.25，构造后均保持 |

### 分离测试的范围

取三客户、三辆外部车和原始车场，客户分子固定为 $2,2,1$，剩余分子 $3,1$ 分配到不同的外部车，分母为 5。每个起点预留两个 LP 值为 0.5 的位置。每个客户放到两个位置，允许重合，因此每个客户覆盖量为 1。每位客户有 36 种放法，总共 $36^3=46\,656$ 种，其中 24,704 种至少有一个客户在同一位置出现两次。原始车场空位置省略，外部车空位置对应直接返场。不同放法可能给出等价配置，计数按放法统计。

对每个配置，直接代入整条割计算所有六种车辆分配。另行计算车辆增量，各乘子位置仅保留前两辆车，解两位置匹配后核对最优值。车辆转移检查在每辆车上按列的**出现份额**选一个最大者，割系数按**实际次数**计算。

### 记忆与拼接测试的范围

分母取 3、4、5。客户 1 和 2 遍历不同的正分子，其余客户 3、4 的分子为零。车辆初值遍历从 0 至分母减一的所有整数。序列长度从 0 到 5，允许任意重复。基础客户全部记住，客户 3、4 的四种记忆取法全部检查。两个 LP 例子另用三位基础客户及各自的非基础客户，枚举各起点的补记集合。

**边界。** 这些是算术输入，未要求每种重复访问都可由某个实际 ng 邻域、时间窗和车辆资源生成。核验没有测量客户集合搜索的召回率、实际标签支配或剪枝、完整列生成下界和 BPC 速度。特定范围的枚举用于检查推导与例子，普遍结论依赖正文的证明。

## 2. 复算方法

将下面两个 Python 代码块分别运行即可，二者互相独立。使用普通 Python 解释器并开启断言，不带 `-O` 参数。第一段用 LP 值的两倍计算，第二段中的两个 LP 算例用 LP 值的四倍计算。

### 2.1 分离与转移

```python
from itertools import combinations_with_replacement, permutations, product

def check_separation():
    # A、B、E 和原始车场各两个 0.5 的位置。每个客户投放两次，位置可重合。
    # 原始车场空位置省略，车辆空位置当作直接返场。
    places = list(combinations_with_replacement(range(8), 2))
    assignments = list(permutations(range(3), 2))
    S = 2+2+1+3+1
    D = 2*(S//5)
    n = rep = positive = bounds = 0
    for placement in product(places, repeat=3):
        n += 1
        rep += any(a == b for a,b in placement)
        X = [[(a==t)+(b==t) for t in range(8)] for a,b in placement]
        z = [2*a+2*b+c for a,b,c in zip(*X)]
        base = sum(v//5 for v in z)
        gain = [[sum((z[t]+w)//5 - z[t]//5 for t in (2*k, 2*k+1))
                 for k in range(3)] for w in (3,1)]
        top = [sorted(range(3), key=lambda k: -row[k])[:2] for row in gain]
        best = max(base+gain[0][k]+gain[1][l]-D
                   for k in top[0] for l in top[1] if k!=l)
        values = []
        for k,l in assignments:
            w = [3 if t//2==k else 1 if t//2==l else 0 for t in range(8)]
            V = sum((v+a)//5 for v,a in zip(z,w))-D
            assert V == base+gain[0][k]+gain[1][l]-D
            values.append(V)
            if V>0:
                positive += 1
                for car, weight in ((k,3),(l,1)):
                    pair = [2*car,2*car+1]
                    i = max(range(3),key=lambda j: sum(X[j][t]>0 for t in pair))
                    def only(a,b):
                        return sum(X[a][t]>0 and X[b][t]==0 for t in pair)
                    score = sum(min(only(i,j),only(j,i)) for j in range(3) if i!=j)
                    # 原样转移乘子，暂不扣整数部分，右端相同。所有违反量均乘以 2。
                    transfer = sum((z[t]+w[t]+weight*(X[i][t]-(t in pair)))//5
                                   for t in range(8))-D
                    assert V <= transfer + score
                    bounds += 1
        assert best==max(values)
    print("placements, repeated, assignments, positive, bounds =",
          n, rep, n*len(assignments), positive, bounds)

check_separation()
```

### 2.2 记忆、拼接及 LP 算例

```python
from itertools import product, permutations, combinations

def scan(path, u, q, h, mem):
    a, s = 0, h
    for i in path:
        if i not in mem:
            s = 0
        else:
            carry, s = divmod(s + u.get(i, 0), q)
            a += carry
    return a, s

def graph(path, u, q, h):
    # 直接用前缀求和，独立于逐步扫描
    T = [h + sum(u.get(i, 0) for i in path[:t])
         for t in range(len(path)+1)]
    a, end = divmod(T[-1], q)
    rec = [(i, T[t] % q) for t, i in enumerate(path) if i not in u]
    force = {i for i, v in rec if v > end}
    edges = set()
    for (i, v), (j, w) in combinations(rec, 2):
        if v > w:
            if i == j:
                force.add(i)
            else:
                edges.add(frozenset((i, j)))
    return a, end, rec, force, edges

def subsets(xs):
    return [set(s) for n in range(len(xs)+1) for s in combinations(xs, n)]

def check_paths():
    paths = memories = joins = 0
    for q in (3, 4, 5):
        for a, b in permutations(range(1, q), 2):
            u = {1:a, 2:b}
            for n in range(6):
                for path in product((1, 2, 3, 4), repeat=n):
                    for h in range(q):
                        paths += 1
                        full, end, rec, force, E = graph(path, u, q, h)
                        for extra in subsets([3, 4]):
                            memories += 1
                            M = set(u) | extra
                            lm = scan(path, u, q, h, M)[0]
                            r = [0] + [v for i, v in rec if i not in M] + [end]
                            assert full-lm == sum(x > y for x,y in zip(r, r[1:]))
                            ok = force <= M and all(e & M for e in E)
                            assert (lm == full) == ok
                            for t in range(n+1):
                                f, x = scan(path[:t], u, q, h, M)
                                g, y = scan(path[t:][::-1], u, q, 0, M)
                                assert f + g + (x+y)//q == lm
                                joins += 1
    print("paths, memories, joins =", paths, memories, joins)

# 当前列用 (起点, 客户序列, LP值的四倍) 表示，0 为原始车场
main = [('A','413',2), ('A','2',2), ('B','124',2), ('B','',2), ('0','3',2)]
more = [('A','413',1), ('A','2',1), ('A','51372',1), ('A','61372',1),
        ('B','124',1), ('B','',3), ('0','3',1), ('0','4567',2), ('0','56',1)]

def check_lp(rows, expected, expected_A):
    u, h = {'1':2, '2':2, '3':1}, {'0':0, 'A':3, 'B':1}
    N = sorted(set(''.join(p for k,p,x in rows)))
    assert all(sum(x*p.count(i) for k,p,x in rows)==4 for i in N)
    assert all(sum(x for k,p,x in rows if k==v)==4 for v in 'AB')
    rhs4 = 4*((sum(u.values())+sum(h.values()))//5)
    vf = vl = -rhs4
    for v in '0AB':
        group = [(p,x) for k,p,x in rows if k==v]
        F, E = set(), set()
        for p,x in group:
            a, _, _, force, edges = graph(p,u,5,h[v])
            vf += x*a
            F.update(force)
            E.update(edges)
        good = []
        for extra in subsets([i for i in N if i not in u]):
            M = set(u) | extra
            ok = all(scan(p,u,5,h[v],M)[0] ==
                     (h[v]+sum(u.get(i,0) for i in p))//5 for p,x in group)
            assert ok == (F <= M and all(e & M for e in E))
            if ok:
                good.append(extra)
        opt = [s for s in good if len(s)==len(good[0])]
        assert opt == [set(expected_A if v=='A' else '')]
        vl += sum(x*scan(p,u,5,h[v],set(u)|opt[0])[0] for p,x in group)
    assert vf == vl == expected
    print("full, lm =", vf/4, vl/4)

check_paths()
check_lp(main, 2, '4')
check_lp(more, 1, '47')
```

## 3. 本次输出

```text
placements, repeated, assignments, positive, bounds = 46656 24704 279936 3984 7968
paths, memories, joins = 122850 491400 2785320
full, lm = 0.5 0.5
full, lm = 0.25 0.25
```
