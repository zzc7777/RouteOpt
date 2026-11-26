# Operations Research

![](images/c3a03761b8f9bef20ddc68213a8df7eec643bbc4e2e2a7c47c87386426c30320.jpg)

Publication details, including instructions for authors and subscription information: http://pubsonline.informs.org

# Subset-Row Inequalities Applied to the Vehicle-Routing Problem with Time Windows

Mads Jepsen, Bjørn Petersen, Simon Spoorendonk, David Pisinger,

To cite this article:

Mads Jepsen, Bjørn Petersen, Simon Spoorendonk, David Pisinger, (2008) Subset-Row Inequalities Applied to the Vehicle-Routing Problem with Time Windows. Operations Research 56(2):497-511. https://doi.org/10.1287/opre.1070.0449

Full terms and conditions of use: https://pubsonline.informs.org/Publications/Librarians-Portal/PubsOnLine-Terms-and-Conditions

This article may be used only for the purposes of research, teaching, and/or private study. Commercial use or systematic downloading (by robots or other automatic processes) is prohibited without explicit Publisher approval, unless otherwise noted. For more information, contact permissions@informs.org.

The Publisher does not warrant or guarantee the article's accuracy, completeness, merchantability, fitness for a particular purpose, or non-infringement. Descriptions of, or references to, products or publications, or inclusion of an advertisement in this article, neither constitutes nor implies a guarantee, endorsement, or support of claims made of that product, publication, or service.

Copyright © 2008, INFORMS

Please scroll down for article—it is on subsequent pages

## informs®

With 12,500 members from nearly 90 countries, INFORMS is the largest international association of operations research (O.R.) and analytics professionals and students. INFORMS provides unique networking and learning opportunities for individual professionals, and organizations of all types and sizes, to better understand and use O.R. and analytics tools and methods to transform strategic visions and achieve better outcomes.
For more information on INFORMS, its publications, membership, or meetings visit http://www.informs.org

# Subset-Row Inequalities Applied to the Vehicle-Routing Problem with Time Windows

Mads Jepsen, Bjørn Petersen, Simon Spoorendonk, David Pisinger
Department of Computer Science (DIKU), University of Copenhagen, DK-2100 Copenhagen ∅, Denmark
{mitzi@diku.dk, bjorn@diku.dk, spooren@diku.dk, pisinger@diku.dk}

This paper presents a branch-and-cut-and-price algorithm for the vehicle-routing problem with time windows. The standard Dantzig-Wolfe decomposition of the arc flow formulation leads to a set-partitioning problem as the master problem and an elementary shortest-path problem with resource constraints as the pricing problem. We introduce the subset-row inequalities, which are Chvatal-Gomory rank-1 cuts based on a subset of the constraints in the master problem. Applying a subset-row inequality in the master problem increases the complexity of the label-setting algorithm used to solve the pricing problem because an additional resource is added for each inequality. We propose a modified dominance criterion that makes it possible to dominate more labels by exploiting the step-like structure of the objective function of the pricing problem. Computational experiments have been performed on the Solomon benchmarks where we were able to close several instances. The results show that applying subset-row inequalities in the master problem significantly improves the lower bound and, in many cases, makes it possible to prove optimality in the root node.

Subject classifications: transportation: vehicle routing; programming: integer.

History: Received March 2006; revisions received August 2006, October 2006; accepted November 2006. Published online in Articles in Advance December 20, 2007.

## 1. Introduction

The vehicle-routing problem with time windows (VRPTW) can be described as follows: A set of customers, each with a demand, needs to be serviced by a number of vehicles all starting and ending at a central depot. Each customer must be visited exactly once within a given time window, and the capacity of the vehicles must not be exceeded. The objective is to service all customers traveling the least possible distance. In this paper, we consider a homogenous fleet, i.e., all vehicles are identical.

The standard Dantzig-Wolfe decomposition of the arc flow formulation of the VRPTW is to split the problem into a master problem (a set-partitioning problem) and a pricing problem (an elementary shortest-path problem with resource constraints (ESPPRC), where capacity and time are the constrained resources). A restricted master problem can be solved with delayed column generation and embedded in a branch-and-bound framework to ensure integrality. Applying cutting planes either in the master or the pricing problem leads to a branch-and-cut-and-price algorithm (BCP).

Kohl et al. (1999) implemented a successful BCP algorithm for the VRPTW by applying subtour elimination constraints and two-path cuts. Cook and Rich (1999) generalized the two-path cuts to the k-path cuts. Common for these BCP algorithms is that all applied cuts are valid inequalities for the VRPTW, i.e., the original arc flow formulation, and contain a structure making it possible to handle values of the dual variables in the pricing problem without increasing the complexity of the problem. Fukasawa et al. (2006) refer to this as a robust approach in their paper, where a range of valid inequalities for the capacitated vehicle-routing problem are used in a BCP algorithm. The topic of column generation and BCP algorithms has been surveyed by Barnhart et al. (1998) and Lubbecke and Desrosiers (2005).

Dror (1994) showed that the ESPPRC is strongly NP-hard, hence a relaxation of the ESPPRC was used as a pricing problem in earlier BCP approaches for the VRPTW. The relaxed pricing problem where nonelementary paths are allowed is denoted the shortest-path problem with resource constraints (SPPRC) and can be solved in pseudopolynomial time using a label-setting algorithm, which was initially done by Desrochers (1986). To improve lower bounds of the master problem, Desrochers et al. (1992) used two-cycle elimination, which was later extended by Irnich and Villeneuve (2006) to k-cycle elimination (k-cyc-SPPRC) where cycles containing k or less nodes are not permitted.

Beasley and Christofides (1989) proposed to solve the ESPPRC using Lagrangian relaxation. However, recently label-setting algorithms have become the most popular approach to solve the ESPPRC; see, e.g., Dumitrescu (2002) and Feillet et al. (2004). When solving the ESPPRC with a label-setting algorithm, a binary resource for each node is added, which increases the complexity of the algorithm compared to solving the SPPRC or the k-cyc-SPPRC. Righini and Salani (2004) developed a label-setting algorithm using the idea of Dijkstra's bidirectional shortest-path algorithm that expands both forward and backward from the depot and connects routes in the middle, thereby potentially reducing the running time of the algorithm. Furthermore, Righini and Salani (2005) and Boland et al. (2006) proposed a decremental state space algorithm that iteratively solves a SPPRC by applying resources that force nodes to be visited at most once. Recently, Chabrier (2005), Danna and Le Pape (2005), and Salani (2005) successfully solved several previously unsolved instances of the VRPTW from the benchmarks of Solomon (1987) using a label-setting algorithm for the ESPPRC.

In this paper, we extend the BCP framework to include valid inequalities for the master problem, more specifically by applying the subset-row (SR) inequalities to the set-partitioning master problem. Nemhauser and Park (1991) developed a similar BCP algorithm for the edge-coloring problem, but to our knowledge no such algorithms for the VRPTW have been presented. Applying the SR inequalities leads to an increased complexity of the pricing problem because each inequality is represented by an additional resource. To improve the performance of the label-setting algorithm, we introduce a modified dominance criterion that handles the reduced cost calculation in a reasonable way. Moreover, the SR inequalities potentially provide better lower bounds and smaller branch trees.

This paper is organized as follows. In §2, we give an overview of the Dantzig-Wolfe decomposition of the VRPTW and describe how to calculate the reduced cost of columns when column generation is used. In §3, we introduce the SR inequalities and show that the separation problem is NP-complete. In §4, we review the basics of a label-setting algorithm for solving the ESPPRC and show how to handle the modified pricing problem in the same label-setting algorithm. For details regarding label-setting algorithms (including bidirectionality), we refer to Desaulniers et al. (1998), Irnich and Desaulniers (2005), Irnich (2006), and Righini and Salani (2004). An algorithmic outline and computational results, using the Solomon benchmark instances, are presented in §5. Section 6 concludes the paper.

## 2. Decomposition

Let C be the set of customers; let the set of nodes be $V = C \cup \{o, o'\}$ , where $\{o\}$ denotes the depot at the start of the routes and $\{o'\}$ denotes the depot at the end; and let $E = \{(i, j): i, j \in V, i \neq j\}$ be the edges between the nodes. Let K be the set of vehicles with $|K|$ unbounded, each vehicle having capacity D, and let $d_i$ be the demand of customer $i \in C$ and $d_o = d_{o'} = 0$ . Let $a_i$ be the beginning and $b_i$ be the end of the time window for node $i \in V$ . Let $s_i$ be the service time for $i \in V$ and let $t_{ik}$ be the time vehicle $k \in K$ visits node $i \in V$ , if k visits i. Let $c_{ij}$ be the travel cost on edge $(i, j) \in E$ and let $x_{ijk}$ be a variable indicating whether vehicle $k \in K$ traverses edge $(i, j) \in E$ . Last, let $\tau_{ij} = c_{ij} + s_i > 0$ be the travel time on edge $(i, j) \in E$ plus the service time of customer i. The three-index flow model (Toth and Vigo 2002) for the VRPTW is

$$
\min \sum_ {k \in K} \sum_ {(i, j) \in E} c _ {i j} x _ {i j k}\tag{1}
$$

$$
\text { s.t. } \sum_ {k \in K} \sum_ {(i, j) \in \delta^ {+} (i)} x _ {i j k} = 1 \quad \forall i \in C,\tag{2}
$$

$$
\sum_ {(i, j) \in \delta^ {+} (o)} x _ {i j k} = \sum_ {(i, j) \in \delta^ {-} (o ^ {\prime})} x _ {i j k} = 1 \quad \forall k \in K,\tag{3}
$$

$$
\sum_ {(j, i) \in \delta^ {-} (i)} x _ {j i k} - \sum_ {(i, j) \in \delta^ {+} (i)} x _ {i j k} = 0 \quad \forall i \in C, \forall k \in K,\tag{4}
$$

$$
\sum_ {(i, j) \in E} d _ {i} x _ {i j k} \leqslant D \quad k \in K,\tag{5}
$$

$$
a _ {i} \leqslant t _ {i k} \leqslant b _ {i} \quad \forall i \in V, \forall k \in K,
$$

$$
x _ {i j k} \left(t _ {i k} + \tau_ {i j}\right) \leqslant t _ {j k} \quad \forall (i, j) \in E, \forall k \in K,\tag{6}
$$

$$
x _ {i j k} \in \{0, 1 \} \quad \forall (i, j) \in E, \forall k \in K.\tag{7}
$$

(8)

Here (2) ensures that every customer $i \in C$ is visited, while (3) ensures that each route starts and ends in the depot. Constraint (4) maintains flow conservation, while (5) ensures that the capacity of each vehicle is not exceeded. Constraints (6) and (7) ensure that the time windows are satisfied. Note that (7) together with the assumption that $\tau_{ij} > 0$ for all $(i, j) \in E$ eliminates subtours. The last constraints define the domain of the arc flow variables. Note that a zero-cost edge $x_{oo'k}$ between the start and end depot must be present for all vehicles for (3) to hold if not all vehicles are used.

The standard Dantzig-Wolfe decomposition of the VRPTW (see, e.g., Desrochers et al. 1992), leads to the following master problem:

$$
\min \sum_ {p \in P} \sum_ {(i, j) \in E} c _ {i j} \alpha_ {i j p} \lambda_ {p}
$$

$$
\text { s.t. } \sum_ {p \in P} \sum_ {(i, j) \in \delta^ {+} (i)} \alpha_ {i j p} \lambda_ {p} = 1 \quad \forall   i \in C,\tag{9}
$$

$$
\lambda_ {p} \in \{0, 1 \} \quad \forall p \in P,\tag{10}
$$

(11)

where P is the set of all feasible routes, the binary constant $\alpha_{ijp}$ is one if and only if edge $(i,j)$ is used by route $p\in P$ , and the binary variable $\lambda_{p}$ indicates whether route p is used. The master problem can be recognized as a set-partitioning problem, and the LP relaxation can be solved using delayed column generation. Let $\pi\in R$ be the dual variables of (10) and let $\pi_{0}=0$ . Then, the reduced cost of a route p is

$$
\bar {c} _ {p} = \sum_ {(i, j) \in E} c _ {i j} \alpha_ {i j p} - \sum_ {(i, j) \in E} \pi_ {j} \alpha_ {i j p} = \sum_ {(i, j) \in E} (c _ {i j} - \pi_ {j}) \alpha_ {i j p}.\tag{12}
$$

The pricing problem becomes an ESPPRC where the cost of each edge is $\bar{c}_{ij} = c_{ij} - \pi_j$ for all edges $(i, j) \in E$ . When applying cuts during column generation, we will distinguish between valid inequalities for the VRPTW constraints (2)–(8) and valid inequalities for the set-partitioning constraints (10) and (11).

Consider a valid inequality for the VRPTW constraints (2)-(8) in terms of the arc flow variables $x$ :

$$
\sum_ {k \in K} \sum_ {(i, j) \in E} \beta_ {i j} x _ {i j k} \leqslant \beta_ {0}.\tag{13}
$$

When decomposed into the master problem, inequality (13) is reformulated as

$$
\sum_ {p \in P} \sum_ {(i, j) \in E} \beta_ {i j} \alpha_ {i j p} \lambda_ {p} \leqslant \beta_ {0}.\tag{14}
$$

Let $\mu \leqslant 0$ be the dual variable of (14). The reduced cost of a column $p$ is then

$$
\begin{array}{r l} & {\bar {c} _ {p} = \sum_ {(i, j) \in E} c _ {i j} \alpha_ {i j p} - \sum_ {(i, j) \in E} \pi_ {j} \alpha_ {i j p} - \mu \sum_ {(i, j) \in E} \beta_ {i j} \alpha_ {i j p}} \\ & {\quad = \sum_ {(i, j) \in E} (c _ {i j} - \pi_ {j} - \mu \beta_ {i j}) \alpha_ {i j p}.} \end{array}\tag{15}
$$

Compared to (12), an additional coefficient $\mu\beta_{ij}$ is subtracted from the cost of edge $(i,j)$ , and the complexity of the pricing problem remains unchanged if we use the edge costs $\bar{c}_{ij}=c_{ij}-\pi_{j}-\mu\beta_{ij}$ .

Now, consider adding a valid inequality for the set-partitioning master problem (9)-(11) that cannot be written as a linear combination of the arc flow variables:

$$
\sum_ {p \in P} \beta_ {p} \lambda_ {p} \leqslant \beta_ {0}.\tag{16}
$$

Let $\sigma \leqslant 0$ be the dual variable of (16). The reduced cost of a column $p$ is

$$
\hat {c} _ {p} = \bar {c} _ {p} - \sigma \beta_ {p} = \sum_ {(i, j) \in E} \bar {c} _ {i j} \alpha_ {i j p} - \sigma \beta_ {p}.\tag{17}
$$

In addition to the reduced cost computed for a column p in (15), the cost $-\sigma\beta_{p}$ must be considered. To reflect the possible extra cost $-\sigma\beta_{p}$ , it might be necessary to modify the pricing problem by adding constraints or variables, thereby increasing its complexity.

## 3. Subset-Row Inequalities

The set of valid inequalities for the set-packing problem is a subset of the set of valid inequalities for the set-partitioning problem because the latter problem is a special case of the former. Two well-known valid inequalities for the set-packing problem are the clique and the odd-hole inequalities, where the first is known to be facet defining for the set-partitioning problem (Nemhauser and Wolsey 1988).

Because the master problem is a set-partitioning problem, it would be obvious to go in this direction when looking for valid inequalities for the master problem. Consider the separation of a clique or an odd-hole inequality. The undirected conflict graph $G'(P, E')$ is defined as follows: Each column is a vertex in $G'$ and the edge set is

given as

$$
\begin{array}{c} E ^ {\prime} = \bigg \{(p, q) \colon \sum_ {(i, j) \in \delta^ {+} (i)} \alpha_ {i j p} = 1 \wedge \sum_ {(i, j) \in \delta^ {+} (i)} \alpha_ {i j q} = 1, \\ i \in C,   p, q \in P,   p \neq q \bigg \}. \end{array}
$$

That is, an edge is present if the two columns p and q have coefficient one in the same row. In a VRPTW context it reads: Two routes are conflicting if they are visiting the same customer. A clique in $G'$ leads to the valid clique inequality

$$
\sum_ {p \in \hat {P}} \lambda_ {p} \leqslant 1,\tag{18}
$$

where $\hat{P} \subseteq P$ are the columns corresponding to the vertices of a clique in $G'$ . A cycle visiting an odd number of vertices P in $G'$ leads to the valid odd-hole inequality

$$
\sum_ {p \in \hat {P}} \lambda_ {p} \leqslant \left\lfloor \frac {| \hat {P} |}{2} \right\rfloor ,\tag{19}
$$

where $\hat{P} \subseteq P$ are the columns corresponding to the vertices visited on the cycle in $G'$ . However, when column generation is applied, it is not obvious how to reflect the reduced cost of (18) or (19) in the pricing problem because there is no specific knowledge of the columns of the master problem when solving the pricing problem.

Inspired by the above inequalities (18) and (19), we introduce the subset-row inequalities (SR inequalities). These inequalities are specifically linked to the rows (rather than the columns) of the set-packing problem, hence it is possible to identify the coefficient of a column in an SR inequality.

DEFINITION 1. Consider the set-packing structure

$$
X = \{\lambda \in \mathbb {B} ^ {| P |}: A \lambda \leqslant 1 \}\tag{20}
$$

with the set of rows M and columns P, and a $|M| \times |P|$ binary coefficient matrix A. The SR inequality is defined as

$$
\sum_ {p \in P} \left\lfloor \frac {1}{k} \sum_ {i \in S} \alpha_ {i p} \right\rfloor \lambda_ {p} \leqslant \left\lfloor \frac {| S |}{k} \right\rfloor ,\tag{21}
$$

where $S \subseteq M$ and $0 < k \leqslant |S|$ .

Example 1 illustrates some SR inequalities derived from the conflict graph of a set-packing problem.

EXAMPLE 1. SR inequalities derived from the conflict graph of a set-packing problem. In the LP-solution to $A\lambda \leqslant 1$ , all $\lambda$ variables are $\frac{1}{2}$ , which results in two violated SR inequalities:

\- With $n = 3$ and $k = 2$ due to variables $\lambda_1, \lambda_2,$ and $\lambda_3$ giving the set of rows $S = \{r_1, r_2, r_3\}$ .

\- With $n = 5$ and $k = 2$ due to variables $\lambda_1, \lambda_2, \lambda_3, \lambda_4$ , and $\lambda_5$ giving the set of rows $S = \{r_1, r_3, r_4, r_5, r_6\}$ .

Set-Packing Problem $A\lambda \leqslant 1$ .  
![](images/fb89f4cb4fb00032f65f73aa848a642588c4ff6d83790b5169e139d78739dff5.jpg)

![](images/b0e4d73c45c96e2fce60794d9d9ed6649799b91259aa2ec8b14ebd4cfd8a0180.jpg)

Given a column $p \in P$ , we need to have $\sum_{i \in S} \alpha_{ip} \geqslant k$ to get a nonzero coefficient of $\lambda_{p}$ in (21). For the master problem of VRPTW, the coefficient matrix can be translated as $\alpha_{ip} = \sum_{(i,j) \in \delta^{+}(i)} \alpha_{ijp}$ ; i.e., $\alpha_{ip}$ is the sum of all the outgoing edges of a customer i. Hence,

$$
\left\lfloor \frac {1}{k} \sum_ {i \in S} \alpha_ {i p} \right\rfloor = \left\lfloor \frac {1}{k} \sum_ {i \in S} \sum_ {(i, j) \in \delta^ {+} (i)} \alpha_ {i j p} \right\rfloor ,
$$

which is only one or larger when k or more customers of S are visited on route p.

PROPOSITION 1. The SR inequalities (21) are valid for the set-packing structure $X$ .

PROOF. The proof follows directly from Chavtal-Gomory's procedure to construct valid inequalities (Wolsey 1998). Scale the $|S|$ inequalities $\sum_{p\in P}\alpha_{ip}\lambda_p\leqslant 1$ for each row $i\in S\subseteq M$ from (20) with $1 / k\geqslant 0$ and add them:

$$
\sum_ {p \in P} \frac {1}{k} \sum_ {i \in S} \alpha_ {i p} \lambda_ {p} \leqslant \frac {| S |}{k}.
$$

Flooring on the left side and the right side leads to (21). $\square$

Observe that when the coefficient $\lfloor(1/K)\sum_{i\in S}\alpha_{ip}\rfloor$ evaluates to zero or one for all $p\in P$ and the right side $\lfloor|S|/k\rfloor=1$ , then the set of SR inequalities (21) is a subset of the clique inequalities (18).

From Definition 1, it is clear that the SR inequalities are Chvatal-Gomory rank-1 cuts; see Chvatal (1973). Eisenbrand (1999) has shown that the separation problem is $\mathcal{NP}$ -complete for general Chvatal-Gomory rank-1 cuts. However, in some special cases polynomial time separation is possible, e.g., the maximally violated mod- $k$ cuts for a fixed k by Caprara et al. (2000). Because the SR inequalities are another special case, the separation problem will be investigated further.

## 3.1. Separation of Subset-Row Inequalities

The separation problem of SR inequalities is defined as follows: Given the current LP-solution $\lambda$ where $\lambda_{p} < 1$ for all $p \in P$ , let n be the size of S. For some fixed values n and k where $1 < k \leqslant n$ , find the most violated SR inequality. Using the binary variable $x_{i}$ to denote whether $i \in S$ , this can be stated as

$$
\max \sum_ {p \in P} \left\lfloor \frac {1}{k} \sum_ {i \in M} a _ {i p} x _ {i} \right\rfloor \lambda_ {p} - \left\lfloor \frac {n}{k} \right\rfloor\tag{22}
$$

$$
\text { s.t. } \sum_ {i \in M} x _ {i} = n,\tag{23}
$$

$$
x _ {i} \in \{0, 1 \} \quad \forall i \in M.\tag{24}
$$

The corresponding decision problem SR-DECISION asks whether

$$
\sum_ {p \in P} \left\lfloor \frac {1}{k} \sum_ {i \in M} a _ {i p} x _ {i} \right\rfloor \lambda_ {p} \geqslant c\tag{25}
$$

is feasible subject to (23) and (24), where $1 \leqslant c < n$ and $c \in Z$ . Because we can multiply (25) by any coefficient $1/\gamma > 0$ , the coefficient bounds $\lambda_{p} < 1$ and c < n can be softened to

$$
\lambda_ {p} <   \frac {1}{\gamma}, \quad c <   \frac {n}{\gamma}.\tag{26}
$$

This leads to the following proposition.

PROPOSITION 2. The separation problem SR-DECISION is NP-complete.

PROOF. We will show the statement by reduction from 3-conjunctive normal form satisfiability (3CNF-SAT). Given an expression $\phi$ written in three-conjunctive normal form, the 3CNF-SAT problem asks whether there is an assignment of binary values to the variables such that $\phi$ evaluates to true. An expression is in three-conjunctive normal form when it consists of a collection of disjunctive clauses $C_1, \ldots, C_m$ of literals, where a literal is a variable $x_i$ or a negated variable $\neg x_i$ , and each clause contains exactly three literals.

Let $x_{1},\ldots ,x_{n}$ be the set of variables that occurs in the clause $\phi$ . We transform the 3CNF-SAT instance to a SR-DECISION instance by constructing a matrix $A = (a_{ij})$ with $2n + 3$ rows and $m + n + 1$ columns, i.e., $M = \{1,\dots ,2n + 3\}$ and $P = \{1,\dots ,m + n + 1\}$ .

The rows 1, ..., 2n of matrix A correspond to literals $x_{1}, \neg x_{1}, x_{2}, \neg x_{2}, \ldots, x_{n}, \neg x_{n}$ , while columns $j = 1, \ldots, m$ correspond to clauses $C_{1}, \ldots, C_{m}$ , and columns $j = m + 1, \ldots, m + n$ correspond to variables $x_{1}, \ldots, x_{n}$ .

We now define matrix $A$ as follows: For $j = 1, \ldots, m$ , let $a_{ij} = 1$ iff the corresponding literal appears in clause $C_j$ .

For $j=1,\ldots,n$ , let $a_{i,j+m}=1$ iff the corresponding literal is $x_{j}$ or $\neg x_{j}$ . For $j=m+n+1$ , let $a_{ij}=0$ . The last three rows of A are defined as follows: For $j=1,\ldots,m+n$ , let $a_{2n+1,j}=0$ , while $a_{2n+1,m+n+1}=1$ . For $j=1,\ldots,m+n+1$ , let $a_{2n+2,j}=a_{2n+3,j}=1$ . Finally, we set k=3, $\lambda_{p}=1$ for all $p\in P$ and $c=m+n+1$ . Note that all coefficients are within the bounds (26) for $\gamma$ sufficiently large. An example of the transformation is illustrated in Example 2.

EXAMPLE 2. Illustration of the transformation 3CNF-SAT to SR-DECISION. Given the 3CNF-SAT expression

$$
\phi = \left(x _ {1} \vee \neg x _ {1} \vee \neg x _ {2}\right) \wedge \left(x _ {3} \vee x _ {2} \vee x _ {4}\right) \wedge \left(\neg x _ {1} \vee \neg x _ {3} \vee \neg x _ {4}\right),
$$

the matrix $A = (a_{ij})$ becomes

<table><tr><td></td><td></td><td>1</td><td> $\cdots$ </td><td>m</td><td>m+1</td><td> $\cdots$ </td><td> $\cdots$ </td><td>m+n</td><td>m+n+1</td></tr><tr><td></td><td></td><td> $C_1$ </td><td> $\cdots$ </td><td> $C_m$ </td><td> $x_1$ </td><td> $\cdots$ </td><td> $\cdots$ </td><td> $x_n$ </td><td></td></tr><tr><td>1</td><td> $x_1$ </td><td>1</td><td></td><td></td><td>1</td><td></td><td></td><td></td><td></td></tr><tr><td>2</td><td> $\neg x_1$ </td><td>1</td><td></td><td>1</td><td>1</td><td></td><td></td><td></td><td></td></tr><tr><td></td><td> $x_2$ </td><td></td><td>1</td><td></td><td></td><td>1</td><td></td><td></td><td></td></tr><tr><td> $\vdots$ </td><td> $\neg x_2$ </td><td>1</td><td></td><td></td><td></td><td>1</td><td></td><td></td><td></td></tr><tr><td></td><td> $x_3$ </td><td></td><td>1</td><td></td><td></td><td></td><td>1</td><td></td><td></td></tr><tr><td></td><td> $\neg x_3$ </td><td></td><td></td><td>1</td><td></td><td></td><td>1</td><td></td><td></td></tr><tr><td></td><td> $x_4$ </td><td></td><td>1</td><td></td><td></td><td></td><td></td><td>1</td><td></td></tr><tr><td>2n</td><td> $\neg x_4$ </td><td></td><td></td><td>1</td><td></td><td></td><td></td><td>1</td><td></td></tr><tr><td>2n+1</td><td></td><td></td><td></td><td></td><td></td><td></td><td></td><td></td><td>1</td></tr><tr><td>2n+2</td><td></td><td>1</td><td>1</td><td>1</td><td>1</td><td>1</td><td>1</td><td>1</td><td>1</td></tr><tr><td>2n+3</td><td></td><td>1</td><td>1</td><td>1</td><td>1</td><td>1</td><td>1</td><td>1</td><td>1</td></tr></table>

while we set $k = 3$ , $\lambda_p = 1$ for $p \in P$ and $c = 8$ .

With the chosen constants, the SR-DECISION problem (25) reads

$$
\sum_ {p \in P} \left\lfloor \frac {1}{3} \sum_ {i \in M} a _ {i p} x _ {i} \right\rfloor \geqslant m + n + 1 = | P |,
$$

which is satisfied if and only if

$$
\sum_ {i \in M} a _ {i p} x _ {i} \geqslant 3 \quad \forall p \in P.
$$

Because the last three rows of $A$ always must be chosen, it is equivalent to

$$
\sum_ {i = 1} ^ {2 n} a _ {i p} x _ {i} \geqslant 1 \quad \forall p = 1, \dots , m + n.
$$

(i) Assume that there is a feasible assignment of binary values to $x_{1},\ldots,x_{n}$ such that $\phi$ evaluates to true in the 3CNF-SAT instance. In the corresponding SR-DECISION problem, choose row i if and only if the corresponding literal is true in $\phi$ . Because exactly n literals are true, we will in this way choose n rows. Because at least one literal is true in each clause and each column 1, $\ldots$ , m corresponds to a clause in A, we will get a contribution of at least one in each of these columns. Moreover, because exactly one of $x_{i}$ and $\neg x_{i}$ is true in $\phi$ , we will get a contribution of exactly one in column $m+1,\ldots,m+n$ . Hence, the corresponding SR-DECISION problem is true.

(ii) Assume, on the other hand, that SR-DECISION is true. Let $P' \subseteq P$ be the set of rows corresponding to the solution. By assumption, $|P'| = n$ . First, we notice that exactly one of the rows corresponding to the literals $x_i$ and $\neg x_i$ is chosen. This follows from the fact that we have n columns $m + 1, \ldots, m + n$ , which needs to be covered by n rows, and each row covers exactly one column. For each literal in $\phi$ , let $x_i$ or $\neg x_i$ be true if the corresponding row was chosen in SR-DECISION. Each variable will be well defined due to the above argument. Moreover, because the rows $P'$ must cover at least one $a_{pi} = 1$ for each column $j = 1, \ldots, m$ , we see that each clause in $\phi$ becomes true.
Because the reduction is polynomial, and SR-DECISION obviously is in NP, we have proved the statement. □

Example 3 shows that typical separation problems of SR inequalities actually possess the properties assumed in the NP-completeness proof.

EXAMPLE 3. To illustrate that the bounds (26) indeed are realistic, consider the case k = 3. Choose $\gamma = (m + n + 1)/\beta$ where $\beta = (n - 2)/3$ or $\beta = (n - 1)/3$ , depending on which of the expressions that evaluates to an integral value. The right side of (25) evaluates to

$$
c \cdot \frac {1}{\gamma} = (m + n + 1) \cdot \frac {\beta}{m + n + 1} = \beta ,
$$

where an integral value of $\beta$ gives

$$
\beta = \left\lfloor \frac {n}{3} \right\rfloor <   n.
$$

The value of $\lambda$ gives

$$
\lambda_ {p} \cdot \frac {1}{\gamma} = 1 \cdot \frac {\beta}{m + n + 1} \leqslant 1 \quad \forall p \in P.
$$

Hence, all bounds are valid according to the separation problem (22)-(24).

## 4. Label-Setting Algorithm

When solving the pricing problem, it is noted that finding a route with negative reduced cost corresponds to finding a negative cost path starting and ending at the depot, i.e., an ESPPRC. Our ESPPRC algorithm is based on standard label-setting techniques presented by, e.g., Beasley and Christofides (1989), Dumitrescu (2002), Feillet et al. (2004), Chabrier (2005), Danna and Le Pape (2005); hence, in the following we focus mainly on the dominance criteria used for handling the modifications stemming from the SR inequalities of the master problem.

The ESPPRC can be formally defined as: Given a weighted directed graph $G(V, E)$ with nodes V and edges E, and a set of resources R. For each edge $(i, j) \in E$ and resource $r \in R$ , three parameters are given: A lower limit $a_{r}(i, j)$ on the accumulation of resource r when traversing edge $(i, j) \in E$ ; an upper limit $b_{r}(i, j)$ on the accumulation of resource r when traversing edge $(i, j) \in E$ ; and finally, an amount $c_{r}(i, j)$ of resource r consumed by traversing edge $(i, j) \in E$ . The objective is to find a minimum cost path p from a source node $o \in V$ to a target node $o' \in V$ , where the accumulated resources of p satisfy the limits for all resources $r \in R$ . Without loss of generality, we assume that the limits must be satisfied at the start of each edge $(i, j)$ , i.e., before $c_{r}(i, j)$ has been consumed.

Remark that equivalent upper and lower limits and consumptions on the nodes can be “pushed” onto the edges, e.g., the ingoing edges of the node.

For the pricing problem of VRPTW, the resources are demand d, time t, a binary visit-counter for each customer $v \in C$ , and reduced cost $\bar{c}$ . Note that also the reduced cost is considered a resource. When considering the pricing problem of VRPTW, the consumptions and upper and lower limits of the resources at each edge $(i, j)$ in ESPPRC are

$$
a _ {d} (i, j) = 0, \quad b _ {d} (i, j) = D - d _ {j}, \quad c _ {d} (i, j) = d _ {j} \quad \forall (i, j) \in E,
$$

$$
a _ {t} (i, j) = a _ {i}, \quad b _ {t} (i, j) = b _ {i}, \quad c _ {t} (i, j) = \tau_ {i j} \quad \forall (i, j) \in E,
$$

$$
a _ {v} (i, j) = 0, \quad b _ {v} (i, j) = 1, \quad c _ {v} (i, j) = 1
$$

$$
\forall v \in V \colon v = j, \forall (i, j) \in E,
$$

$$
a _ {v} (i, j) = 0, \quad b _ {v} (i, j) = 1, \quad c _ {v} (i, j) = 0
$$

$$
\forall v \in V: v \neq j, \forall (i, j) \in E,
$$

$$
a _ {\bar {c}} (i, j) = - \infty , \quad b _ {\bar {c}} (i, j) = \infty , \quad c _ {\bar {c}} (i, j) = \bar {c} _ {i j} \quad \forall (i, j) \in E.
$$

In the label-setting algorithm, labels at node v represent partial paths from o to v. The following attributes for a label L are considered:

$\bar{v}(L)$ current end-node of the partial path represented by $L$ .

$\bar{c}(L)$ sum of the reduced cost along path $L$ .

$r(L)$ accumulated consumption of resource $r \in R$ along path L.

A feasible extension $\epsilon \in \mathcal{E}(L)$ of a label $L$ is a partial path starting in a node $\bar{v}(L) \in V$ and ending in the target node $o'$ , that does not violate any resources when concatenated with the partial path represented by $L$ .

In the following, it is assumed that all resources are bounded strongly from above, and weakly from below. This means that if the current resource accumulation of a label is below the lower limit on a given edge, it is allowed to fill up the resource to the lower limit, e.g., waiting for a time window to open. This means that two consecutive labels $L_{u}$ and $L_{v}$ that are related by an edge $(u,v)$ , i.e., $L_{u}$ is extended and creates $L_{v}$ , where $\bar{v}(L_{u}) = u$ and $\bar{v}(L_{v}) = v$ , must satisfy

$$
r (L _ {v}) \leqslant b _ {r} (u, v) \quad \forall r \in R,\tag{27}
$$

$$
r (L _ {v}) = \max \{r (L _ {u}) + c _ {r} (u, v), a _ {r} (u, v) \} \quad \forall r \in R.\tag{28}
$$

Here (27) demands that each label $L_{u}$ satisfies the upper limit $b_{r}(u,v)$ of resource r corresponding to edge $(u,v)$ , while (28) states that resource r at label $L_{v}$ corresponds to the resource consumption at label $L_{u}$ plus the amount consumed by traversing edge $(u, v)$ , respecting the lower limit $a_{r}(u, v)$ on edge $(u, v)$ .

A simple enumeration algorithm could be used to produce all these labels, but to limit the number of labels considered, dominance rules are introduced to fathom labels that do not lead to an optimal solution.

DEFINITION 2. A label $L_{i}$ dominates label $L_{j}$ if

$$
\bar {v} (L _ {i}) = \bar {v} (L _ {j}),\tag{29}
$$

$$
\bar {c} (L _ {i}) \leqslant \bar {c} (L _ {j}),
$$

$$
\mathscr {E} (L _ {j}) \subseteq \mathscr {E} (L _ {i}).\tag{30}
$$

(31)

In other words, the paths corresponding to labels $L_{i}$ and $L_{j}$ should end at the same node $\bar{v}(L_{i}) = \bar{v}(L_{j}) \in V$ , the path corresponding to label $L_{i}$ should cost no more than the path corresponding to label $L_{j}$ , and any feasible extension of $L_{j}$ is also a feasible extension of $L_{i}$ .

Feillet et al. (2004) suggested to consider the set of nodes that cannot be reached from a label $L_{i}$ and compare the set with the unreachable nodes of a label $L_{j}$ to determine if some extensions are impossible. In other words, update the node resources in an eager fashion instead of a lazy one. The following definition is a generalization of Feillet et al. (2004, Definition 3).

DEFINITION 3. Given a start node $o \in V$ , a label $L$ , and a node $u \in V$ where $\bar{v}(L) = u$ , a node $v \in V$ is considered unreachable if $v$ has already been visited on the path from $o$ to $u$ or if a resource window is violated, e.g.,

$$
\exists r \in R \quad r (L) + l _ {r} (u, v) > b _ {r} (v),
$$

where $l_{r}(u,v)$ is a lower bound on the consumption of resource r on all feasible paths from u to v. The node resources are then given as $v(L)=1$ indicates that node $v\in V$ is unreachable from node $\bar{v}(L)\in V$ , and $v(L)=0$ otherwise.

Determining if (31) holds can be quite cumbersome because the straightforward definition demands that we calculate all extensions of the two labels. Therefore, a sufficient criterion for (31) is sought that can be computed faster. If label $L_{i}$ has consumed fewer resources than label $L_{j}$ , then no resources are limiting the possibilities of extending $L_{i}$ compared to $L_{j}$ ; hence, the following proposition can be used as a relaxed version of the dominance criteria.

PROPOSITION 3 (DESAULNIERS ET AL. 1998). If all resource extension functions are nondecreasing, then label $L_{i}$ dominates label $L_{j}$ if

$$
\bar {v} (L _ {i}) = \bar {v} (L _ {j}),\tag{32}
$$

$$
\bar {c} (L _ {i}) \leqslant \bar {c} (L _ {j}),\tag{33}
$$

$$
r (L _ {i}) \leqslant r (L _ {j}) \quad \forall   r \in R.\tag{34}
$$

Using Proposition 3 as a dominance criterion is a relaxation of the dominance criteria of Definition 2 because only a subset of labels satisfying (29), (30), and (31) satisfies inequalities (32), (33), and (34).

## 4.1. Solving the Modified Pricing Problem

Consider some valid SR inequality of the form (21),

$$
\sum_ {p \in P} \left\lfloor \frac {1}{k} \sum_ {i \in S} \alpha_ {i p} \right\rfloor \lambda_ {p} \leqslant \left\lfloor \frac {| S |}{k} \right\rfloor ,
$$

where $S \subseteq M$ and $0 < k \leqslant |S|$ . Let $\sigma \leqslant 0$ be the corresponding dual variable when solving the master problem to LP-optimality. From (17), the reduced cost of a column in the VRPTW master problem is

$$
\begin{array}{r l} & {\hat {c} _ {p} = \bar {c} _ {p} - \sigma \Bigg \lfloor \frac {\sum_ {i \in S} \sum_ {(i , j) \in \delta^ {+} (i)} \alpha_ {i j p}}{k} \Bigg \rfloor} \\ & {\qquad = \sum_ {(i, j) \in E} \bar {c} _ {i j} \alpha_ {i j p} - \sigma \Bigg \lfloor \frac {\sum_ {i \in S} \sum_ {(i , j) \in \delta^ {+} (i)} \alpha_ {i j p}}{k} \Bigg \rfloor .} \end{array}\tag{35}
$$

We analyze how this additional cost can be handled in the label-setting algorithm for ESPPRC.

Let $V(L)$ be the nodes visited on the partial path of label L. The cost of a label L can then be expressed as

$$
\hat {c} (L) = \bar {c} (L) - \sigma \Bigg \lfloor \frac {| S \cap V (L) |}{k} \Bigg \rfloor .\tag{36}
$$

A new resource m can be used to compute the coefficient of penalty $\sigma$ for label L, i.e., $m(L)=|S\cap V(L)|$ , the number of customers involved in the cut. Note that the consumption of resource m is one for each outgoing edge of the involved customers. Therefore, the usual dominance criteria of Proposition 3 can be used. Note that in case $L_{i}$ dominates $L_{j}$ , $\bar{c}(L_{i})\leqslant\bar{c}(L_{j})$ and $m(L_{i})\leqslant m(L_{j})$ , so $\hat{c}(L_{i})\leqslant\hat{c}(L_{j})$ because $-\sigma>0$ . Hence, the penalty term must be considered only on the last edge to the target node to compute the reduced cost $\hat{c}(L)$ of path L. However, further labels can be eliminated by exploiting the structure of (36).

For a label $L$ , let

$$
\mathcal {T} (L) = | S \cap V (L) | \mathrm{mod} k
$$

be the number of visits made to S since the last penalty was paid for visiting k nodes in S. Recall $\mathcal{E}(L)$ as the set of feasible extensions from the label L to the target node $o'$ and note that when label $L_{i}$ dominates label $L_{j}$ , their common extensions are $\mathcal{E}(L_{j})$ due to (31). The following cost dominance criterion is obtained for a single SR inequality.

PROPOSITION 4. If $\mathcal{T}(L_i) \leqslant \mathcal{T}(L_j)$ , $\bar{v}(L_i) = \bar{v}(L_j)$ , $\hat{c}(L_i) \leqslant \hat{c}(L_j)$ , and $r(L_i) \leqslant r(L_j) \forall r \in R$ , then label $L_i$ dominates label $L_j$ .

PROOF. Consider any common extension $\epsilon\in\mathcal{E}(L_{j})$ . Because $\mathcal{T}(L_{i})\leqslant\mathcal{T}(L_{j})$ , the relation between the number of future penalties for the two labels when concatenated with

$\epsilon$ is

$$
\left\lfloor \frac {| S \cap \epsilon | + \mathcal {T} (L _ {i})}{k} \right\rfloor \leqslant \left\lfloor \frac {| S \cap \epsilon | + \mathcal {T} (L _ {j})}{k} \right\rfloor .
$$

This leads to the following relation between the costs:

$$
\begin{array}{c} \hat {c} (L _ {i} + \epsilon) = \hat {c} (L _ {i}) + \bar {c} (\epsilon) - \sigma \Bigg \lfloor \frac {| S \cap \epsilon | + \mathcal {T} (L _ {i})}{k} \Bigg \rfloor \\ \leqslant \hat {c} (L _ {j} + \epsilon) = \hat {c} (L _ {j}) + \bar {c} (\epsilon) - \sigma \Bigg \lfloor \frac {| S \cap \epsilon | + \mathcal {T} (L _ {j})}{k} \Bigg \rfloor . \end{array}
$$

Hence, label $L_{i}$ dominates label $L_{j}$ . $\square$

PROPOSITION 5. If $\mathcal{T}(L_i) > \mathcal{T}(L_j)$ , $\bar{v}(L_i) = \bar{v}(L_j)$ , $\hat{c}(L_i) - \sigma \leqslant \hat{c}(L_j)$ , and $r(L_i) \leqslant r(L_j) \forall r \in R$ , then label $L_i$ dominates label $L_j$ .

PROOF. Consider any common extension $\epsilon\in\mathcal{E}(L_{j})$ . Because $\mathcal{T}(L_{i})>\mathcal{T}(L_{j})$ , the relation between the number of future penalties for the two labels when concatenated with $\epsilon$ is

$$
\left\lfloor \frac {| S \cap \epsilon | + \mathcal {T} (L _ {i})}{k} \right\rfloor \geqslant \left\lfloor \frac {| S \cap \epsilon | + \mathcal {T} (L _ {j})}{k} \right\rfloor .\tag{37}
$$

Because $0 \leqslant \mathcal{T}(L_j) < \mathcal{T}(L_i) \leqslant k$ , it is clear that the left side of (37) is at most one unit larger than the right side, i.e., label $L_i$ will pay the penalty at most one more time than label $L_j$ . Hence,

$$
\left\lfloor \frac {| S \cap \epsilon | + \mathcal {T} (L _ {i})}{k} \right\rfloor - 1 \leqslant \left\lfloor \frac {| S \cap \epsilon | + \mathcal {T} (L _ {j})}{k} \right\rfloor .
$$

That is, the additional cost of extending $L_{i}$ with $\epsilon$ is at most $-\sigma$ more than extending $L_{j}$ with $\epsilon$ . This leads to the following relation between the costs:

$$
\begin{array}{l} \hat {c} (L _ {i} + \epsilon) = \hat {c} (L _ {i}) + \bar {c} (\epsilon) - \sigma \Bigg \lfloor \frac {| S \cap \epsilon | + \mathcal {T} (L _ {i})}{k} \Bigg \rfloor \\ \qquad = \hat {c} (L _ {i}) - \sigma + \bar {c} (\epsilon) - \sigma \bigg (\Bigg \lfloor \frac {| S \cap \epsilon | + \mathcal {T} (L _ {i})}{k} \Bigg \rfloor - 1 \bigg) \\ \qquad \leqslant \hat {c} (L _ {j}) + \bar {c} (\epsilon) - \sigma \Bigg \lfloor \frac {| S \cap \epsilon | + \mathcal {T} (L _ {j})}{k} \Bigg \rfloor \\ \qquad = \hat {c} (L _ {j} + \epsilon). \end{array}
$$

Hence, label $L_{i}$ dominates label $L_{j}$ . $\square$

Observe that if $\mathcal{T}(L_{i}) + |S \cap \epsilon| < k$ for all $\epsilon \in \mathcal{E}(L_{j})$ , it is not possible to visit S enough times to trigger a penalty, i.e., the temporary penalty to the cost of $L_{i}$ can be disregarded.

In the case of several SR inequalities, the new dominance criterion is as follows.

PROPOSITION 6. Let $Q = \{q: \sigma_q < 0 \land \mathcal{T}_q(L_i) > \mathcal{T}_q(L_j)\}$ . Then, label $L_i$ dominates label $L_j$ if

$$
\bar {v} (L _ {i}) = \bar {v} (L _ {j}),\tag{38}
$$

$$
\hat {c} (L _ {i}) - \sum_ {q \in Q} \sigma_ {q} \leqslant \hat {c} (L _ {j}),\tag{39}
$$

$$
r (L _ {i}) \leqslant r (L _ {j}) \quad \forall r \in R.\tag{40}
$$

PROOF. The validity of (39) follows directly from Propositions 4 and 5. The validity of (38) and (40) follows from Proposition 3. □

## 5. Computational Results

The BCP algorithm has been implemented using the BCP framework and the open-source linear programming solver CLP, both parts of the framework COIN (2005). All tests are run on an Intel $^{®}$ Pentium $^{®}$ 4 3.0-GHz PC with 4 GB of memory.

The benchmarks of Solomon (1987) follow a naming convention of DTm.n. The distribution D can be R, C, and RC, where the C instances have a clustered distribution of customers, the R instances have a random distribution of customers, and the RC instances are a mix of clustered and randomly distributed customers. The time window T is either 1 or 2, where instances of type 1 have tighter time windows than instances of type 2. The instance number is given by m and the number of customers is given by n.

The outline of the BCP algorithm presented in this paper is as follows.

Step 1. Choose an unprocessed branch node. If the lower bound is above the upper bound, then fathom the branch node.

Step 2. Solve the LP master problem.

Step 3. Solve the pricing problem heuristically. If columns with negative reduced cost have been found, then add them to the master problem and go back to Step 2.

Step 4. Solve the pricing problem to optimality. Update the lower bound. If the lower bound is above the upper bound, then fathom the branch node. If some new columns have been found, then add them to the master problem and go to Step 2.

Step 5. Separate the SR inequalities. If any violated cuts are found, then add them to the master problem and go to Step 2.

Step 6. If the LP solution is fractional, then branch and add the children to the set of unprocessed branch nodes. Mark the current node as processed and go to Step 1.

We allow a maximum of 400 variables and 50 cuts to be generated in each of Steps 3, 4, and 5. The pricing-problem heuristic is based on the label-setting algorithm, but a simpler heuristic dominance criterion is used. If a label $L_{i}$ dominates $L_{j}$ on cost, demand, and time, it is regarded as dominated and $L_{j}$ is discarded. That is, no concern is taken to the node resources. The separation of SR inequalities is done with a complete enumeration of all inequalities with $|S| = 3$ and $k = 2$ . Let $B$ be the set of basic variables in the current LP solution and $C$ be the set of customers; then the separation can be done in $O(|C|^3 |B|)$ . Preliminary tests showed that SR inequalities with different values of $n$ and $k$ seldom appeared in the VRPTW instances, hence no separation of these inequalities was done.

The branch tree is explored with a best-bound search strategy, i.e., the node with the lowest lower bound is chosen first, breaking ties based on the LP result of the strong branching. We have adapted the branching rule used by Fukasawa et al. (2006): For a subset of customers $S \subset C$ , the number of vehicles to visit that set is either two or greater than or equal to four, i.e.,

$$
\sum_ {k \in K} \sum_ {(i, j) \in \delta^ {+} (S)} (x _ {i j k} + x _ {j i k}) = 2
$$

and

$$
\sum_ {k \in K} \sum_ {(i, j) \in \delta^ {+} (S)} (x _ {i j k} + x _ {j i k}) \geqslant 4.
$$

We are using the cut library of Lysgaard (2003) to separate candidate sets for branching, which is an implementation of the heuristic methods described in Lysgaard et al. (2004).

## 5.1. Running Times

To give a fair comparison between running times of our algorithm and the two most recent algorithms presented by Irnich and Villeneuve (2006) and Chabrier (2005), the CPU speed is taken into account. This is done according to the CPU2000 benchmarks reported by the Standard Performance Evaluation Corporation (SPEC 2005). Table 1 gives the integer and floating point benchmark scores and a normalized value; e.g., our computations were carried out on a computer approximately twice as fast as that of Chabrier (2005).

A comparison of running times is shown in Table 2. To save space we report results only on what we consider hard instances, e.g., the Solomon instances that were closed by either Irnich and Villeneuve (2006) or Chabrier (2005) and by us.

Our algorithm outperforms those of Irnich and Villeneuve (2006) and Chabrier (2005) for 17 out of 22 instances. Seven of these instances were solved without any SR inequalities. In these cases, the faster running times were probably due to the bidirectional label-setting algorithm.

With the introduction of SR inequalities, our algorithm becomes competitive with the algorithm based on solving k-cyc-SPPRC (e.g., instances R104.100, RC104.100, RC107.100, RC108.100, and R211.50) and clearly outperforms the ESPPRC-based algorithm on the harder instances

Table 1. Comparison of computer speed.

<table><tr><td>Author(s)</td><td>CPU</td><td>SpecINT</td><td>SpecCFP</td><td>Normalized</td></tr><tr><td>Irnich and Villeneuve (2006)</td><td>P3 600 MHz*</td><td>295</td><td>204</td><td>0.23</td></tr><tr><td>Chabrier (2005)</td><td>P4 1.5 GHz</td><td>526</td><td>606</td><td>0.52</td></tr><tr><td>Jepsen et al. (this paper)</td><td>P4 3.0 GHz</td><td>1,099</td><td>1,077</td><td>1.00</td></tr></table>

Notes. Based on CPU2000 benchmarks from SPEC (2005).

\* Benchmarks are given for P3 650 MHz because no benchmarks were available for P3 600. The normalized value is an average of SpecINT and SpecCFP.

Table 2. Comparison of running times.

<table><tr><td>Instance</td><td>Irnich and Villeneuve (2006) Time (s)</td><td>Chabrier (2005) Time (s)</td><td>Jepsen et al. (this paper) Time (s)</td><td>Speedup</td></tr><tr><td>R104.100</td><td>268,106.0</td><td>—</td><td>32,343.9</td><td>1.9/—</td></tr><tr><td>RC104.100</td><td>986,809.0</td><td>—</td><td>65,806.8</td><td>3.4/—</td></tr><tr><td>RC107.100</td><td>42,770.7</td><td>—</td><td>153.8</td><td>64.0/—</td></tr><tr><td>RC108.100</td><td>71,263.0</td><td>—</td><td>3,365.0</td><td>4.9/—</td></tr><tr><td>R203.50</td><td>217.1</td><td>3,320.9</td><td>50.8</td><td>1.0/34.0</td></tr><tr><td>R204.25</td><td>123.1</td><td>171.6</td><td>7.5</td><td>3.8/11.9</td></tr><tr><td>R205.50</td><td>585.7</td><td>531.0</td><td>15.5</td><td>8.6/17.8</td></tr><tr><td>R206.50</td><td>22,455.3</td><td>4,656.1</td><td>190.9</td><td>27.1/12.7</td></tr><tr><td>R208.25</td><td>321.9</td><td>741.5</td><td>*2.9</td><td>25.5/133.0</td></tr><tr><td>R209.50</td><td>142.4</td><td>195.4</td><td>16.6</td><td>2.0/6.1</td></tr><tr><td>R210.50</td><td>11,551.4</td><td>65,638.6</td><td>*332.7</td><td>8.0/102.6</td></tr><tr><td>R211.50</td><td>21,323.0</td><td>—</td><td>10,543.8</td><td>0.5/—</td></tr><tr><td>RC202.50</td><td>241.6</td><td>13.0</td><td>*10.7</td><td>5.2/0.6</td></tr><tr><td>RC202.100</td><td>124,018.0</td><td>19,636.5</td><td>312.6</td><td>91.2/32.7</td></tr><tr><td>RC203.25</td><td>1,876.0</td><td>5.1</td><td>*0.7</td><td>616.4/3.8</td></tr><tr><td>RC203.50</td><td>54,229.2</td><td>4,481.5</td><td>*190.9</td><td>65.3/12.2</td></tr><tr><td>RC204.25</td><td>—</td><td>13.0</td><td>*2.0</td><td>—/3.4</td></tr><tr><td>RC205.50</td><td>52.6</td><td>10.6</td><td>*5.9</td><td>2.1/0.9</td></tr><tr><td>RC205.100</td><td>13,295.9</td><td>15,151.7</td><td>221.2</td><td>13.8/35.6</td></tr><tr><td>RC206.50</td><td>469.1</td><td>9.4</td><td>*8.2</td><td>13.2/0.6</td></tr><tr><td>RC207.50</td><td>—</td><td>71.1</td><td>*21.5</td><td>—/1.7</td></tr><tr><td>RC208.25</td><td>—</td><td>33,785.3</td><td>78.4</td><td>—/224.1</td></tr></table>

Notes. Speedup is calculated based on the normalized values in Table 1 and are versus Irnich and Villeneuve (2006) and Chabrier (2005), respectively. Results with (\*) are based on an algorithm without the SR inequalities. Results in bold indicate the fastest algorithm after normalization. (—) indicates that no running times were provided by the author(s) or that the instance was not solved.

(e.g., instances R210.50, RC202.100, RC205.100, and RC208.25). In some cases, when solving the C1 and C2 instances, the BCP algorithm tails off, leading to slow solution times or no solution at all. However, this must be seen in light of a simple implementation and with no use of other cutting planes than the SR inequalities.

## 5.2. Comparing Lower Bounds in the Root Node

Table 3 reports the lower bounds obtained in the root node of the master problem with and without SR inequalities and with best bounds obtained by Irnich and Villeneuve (2006) using k-cyc-SPPRC. Again, we report results only on what we consider the hard instances from Table 2 plus the instances closed by us.

As seen, the lower bounds obtained with SR inequalities are improved quite significantly for most of the instances. Moreover, in most cases the problems are solved without branching. Out of the 32 instances considered, the gap was closed in the root node in eight instances due to the ESPPRC and in an additional 16 instances due to the SR inequalities. However, one needs to take into account that the running time of solving the root node is increased due to the increased difficulty of the pricing problems.

Table 3. Comparison of root lower bounds.

<table><tr><td rowspan="2">Instance</td><td rowspan="2">UB</td><td colspan="2">Irnich and Villeneuve (2006)</td><td colspan="2">Jepsen et al. (this paper)</td></tr><tr><td>k</td><td>LB</td><td>LB(1)</td><td>LB(2)</td></tr><tr><td>R104.100</td><td>971.5</td><td>3</td><td>955.8</td><td>956.9</td><td>971.3</td></tr><tr><td>R108.100</td><td>932.1</td><td>4</td><td>913.9</td><td>913.6</td><td>932.1</td></tr><tr><td>R112.100</td><td>948.6</td><td>3</td><td>925.9</td><td>926.8</td><td>946.7</td></tr><tr><td>RC104.100</td><td>1,132.3</td><td>3</td><td>1,114.4</td><td>1,101.9</td><td>1,129.9</td></tr><tr><td>RC106.100</td><td>1,372.7</td><td>4</td><td>1,343.1</td><td>1,318.8</td><td>1,367.3</td></tr><tr><td>RC107.100</td><td>1,207.8</td><td>4</td><td>1,195.4</td><td>1,183.4</td><td>1,207.8</td></tr><tr><td>RC108.100</td><td>1,114.2</td><td>3</td><td>1,100.5</td><td>1,073.5</td><td>1,114.2</td></tr><tr><td>R202.100</td><td>1,029.6</td><td>0</td><td>933.5</td><td>1,022.3</td><td>1,027.3</td></tr><tr><td>R203.50</td><td>605.3</td><td>4</td><td>598.6</td><td>598.6</td><td>605.3</td></tr><tr><td>R203.100</td><td>870.8</td><td>2</td><td>847.1</td><td>867.0</td><td>870.8</td></tr><tr><td>R204.25</td><td>355.0</td><td>4</td><td>349.1</td><td>350.5</td><td>355.0</td></tr><tr><td>R205.50</td><td>690.1</td><td>4</td><td>682.8</td><td>682.9</td><td>690.1</td></tr><tr><td>R206.50</td><td>632.4</td><td>4</td><td>621.3</td><td>626.4</td><td>632.4</td></tr><tr><td>R207.50</td><td>575.5</td><td>4</td><td>557.4</td><td>564.1</td><td>575.5</td></tr><tr><td>R208.25</td><td>328.2</td><td>4</td><td>327.1</td><td>328.2</td><td>328.2</td></tr><tr><td>R209.50</td><td>600.6</td><td>4</td><td>599.9</td><td>599.9</td><td>600.6</td></tr><tr><td>R209.100</td><td>854.8</td><td>3</td><td>834.4</td><td>841.5</td><td>854.4</td></tr><tr><td>R210.50</td><td>645.6</td><td>4</td><td>633.1</td><td>636.1</td><td>645.3</td></tr><tr><td>R211.50</td><td>535.5</td><td>4</td><td>526.0</td><td>528.7</td><td>535.5</td></tr><tr><td>RC202.50</td><td>613.6</td><td>4</td><td>604.5</td><td>613.6</td><td>613.6</td></tr><tr><td>RC202.100</td><td>1,092.3</td><td>3</td><td>1,055.0</td><td>1,088.1</td><td>1,092.3</td></tr><tr><td>RC203.25</td><td>326.9</td><td>4</td><td>297.7</td><td>326.9</td><td>326.9</td></tr><tr><td>RC203.50</td><td>555.3</td><td>4</td><td>530.0</td><td>555.3</td><td>555.3</td></tr><tr><td>RC203.100</td><td>923.7</td><td>0</td><td>693.7</td><td>922.6</td><td>923.7</td></tr><tr><td>RC204.25</td><td>299.7</td><td>4</td><td>266.3</td><td>299.7</td><td>299.7</td></tr><tr><td>RC205.50</td><td>630.2</td><td>4</td><td>630.2</td><td>630.2</td><td>630.2</td></tr><tr><td>RC205.100</td><td>1,154.0</td><td>3</td><td>1,130.5</td><td>1,147.7</td><td>1,154.0</td></tr><tr><td>RC206.50</td><td>610.0</td><td>4</td><td>597.1</td><td>610.0</td><td>610.0</td></tr><tr><td>RC206.100</td><td>1,051.1</td><td>3</td><td>1,017.0</td><td>1,038.6</td><td>1,051.1</td></tr><tr><td>RC207.50</td><td>558.6</td><td>4</td><td>504.9</td><td>558.6</td><td>558.6</td></tr><tr><td>RC208.25</td><td>269.1</td><td>4</td><td>238.3</td><td>269.1</td><td>269.1</td></tr><tr><td>RC208.50</td><td>476.7</td><td>3</td><td>422.3</td><td>472.3</td><td>476.7</td></tr></table>

Notes. LB by Irnich and Villeneuve (2006) is the best lower bound obtained with k-cyc-SPPRC and valid inequalities, LB(1) is with ESPPRC, and LB(2) is with ESPPRC and SR inequalities. Lower bounds in bold indicate lower bounds equal to the upper bound. Instances in bold are the Solomon instances closed by us.

## 5.3. Closed Solomon Instances

Table 4 gives an overview of how many instances were solved for each class of the Solomon instances. We were able to close eight previously unsolved instances. We did not succeed in solving four previously solved instances (R204.50, C204.50, C204.100, and RC204.50).

Information on all solved Solomon instances can be found in Tables A.1–A.3 in Appendix A. Furthermore, Table 5 provides detailed information of the instances closed in this paper. The solutions can be found in Tables B.1–B.8 in Appendix B.

## 6. Concluding Remarks

The introduction of the SR inequalities significantly improved the results of the BCP algorithm. This made it possible to solve eight previously unsolved instances from the Solomon benchmarks.

Table 4. Summary of solved Solomon instances.

<table><tr><td rowspan="2">Class</td><td rowspan="2">No.</td><td colspan="2">25 customers</td><td colspan="2">50 customers</td><td colspan="2">100 customers</td></tr><tr><td>Prev.</td><td>Jepsen et al. (this paper)</td><td>Prev.</td><td>Jepsen et al. (this paper)</td><td>Prev</td><td>Jepsen et al. (this paper)</td></tr><tr><td>R1</td><td>12</td><td>12</td><td>12</td><td>12</td><td>12</td><td>10</td><td>12</td></tr><tr><td>C1</td><td>9</td><td>9</td><td>9</td><td>9</td><td>9</td><td>9</td><td>9</td></tr><tr><td>RC1</td><td>8</td><td>8</td><td>8</td><td>8</td><td>8</td><td>8</td><td>8</td></tr><tr><td>R2</td><td>11</td><td>11</td><td>11</td><td>9</td><td>9</td><td>1</td><td>4</td></tr><tr><td>C2</td><td>8</td><td>8</td><td>8</td><td>8</td><td>7</td><td>8</td><td>7</td></tr><tr><td>RC2</td><td>8</td><td>8</td><td>8</td><td>8</td><td>7</td><td>3</td><td>5</td></tr><tr><td>Summary</td><td>56</td><td>56</td><td>56</td><td>55</td><td>52</td><td>39</td><td>45</td></tr></table>

Notes. No. is the number of instances in that class, and for 25, 50, and 100 customers the two columns refer to the number of instances previously solved to optimality and the number of instances solved to optimality by us.

Except for four cases (R204.50, C204.50, and C204.100 solved with k-cyc-SPPRC by Irnich and Villeneuve 2006, and RC204.50 solved by Danna and Le Pape 2005), our BCP algorithm is competitive and in most cases superior to earlier algorithms within this field. With minor modifications in the definition of the conflict graph, the SR inequalities can be applied to the k-cyc-SPPRC algorithm using the same cost-modified dominance criteria as described in this paper. Preliminary results by Jepsen et al. (2005) have shown that the lower bounds obtained in a BCP algorithm for VRPTW using the k-cyc-SPPRC algorithm and SR inequalities are almost as good as those obtained using the approach presented in this paper. This seems to be a promising direction of research to solve large VRPTW instances because the ESPPRC algorithm is considerably slower than the k-cyc-SPPRC algorithm when the number of customers increases.

Moreover, we note that the SR inequalities can be applied to any set-packing problem. That is, they can be used in BCP algorithms for other problems with a set-packing problem master problem. One needs only to consider how the dual variables of the SR inequalities are handled in the pricing problems; however, this is not necessarily trivial and must be investigated for the individual pricing problems.

Adding SR inequalities to the master problem means that the pricing problem becomes a shortest-path problem with nonadditive nondecreasing constraints or objective function. By modifying the dominance criteria, we have shown that this is tractable in a label-setting algorithm. A further discussion of shortest-path problems with various nonadditive constraints can be found in Pisinger and Reinhardt (2006). The development of algorithms that efficiently handle nonadditive constraints is important to increase the number of valid inequalities that can be handled.

## Appendix A. Results on Solomon Instances

This appendix contains detailed information about solved Solomon instances. The first column of the tables is the instance name, then three columns for the branch-and-cut-and-price algorithm with ESPPRC, and with ESPPRC and SR inequalities follow. The columns are the lower bound in the root node, the number of branch tree nodes, and the total running time. A (—) means that the instance was not solved. The last two columns are the optimal upper bound and a reference to the authors who were the first to solve that instance—disregarding Desrochers et al. (1992), who solved many of the instances with a different calculation of the travel times, making it hard to compare with later solutions. The author legend is:

C: Chabrier (2005)

CR: Cook and Rich (1999)

DLP: Danna and Le Pape (2005)

IV: Irnich and Villeneuve (2006)

JPSP: Jepsen et al. (this paper)

KDMSS: Kohl et al. (1999)

KLM: Kallehauge et al. (2000)

L: Larsen (1999)

S: Salani (2005)

Table 5. Instances closed by Jepsen et al. (this paper).

<table><tr><td>Instance</td><td>UB</td><td>LB</td><td>Vehicles</td><td>Tree</td><td>LP</td><td> $Time_{root}$  (s)</td><td> $Time_{var}$  (s)</td><td> $Time_{LP}$  (s)</td><td>Time (s)</td></tr><tr><td>R108.100</td><td>932.1</td><td>932.1</td><td>10</td><td>1</td><td>132</td><td>5,911.71</td><td>5,796.04</td><td>77.36</td><td>5,911.74</td></tr><tr><td>R112.100</td><td>948.6</td><td>946.7</td><td>10</td><td>9</td><td>351</td><td>55,573.68</td><td>199,907.03</td><td>1,598.63</td><td>202,803.94</td></tr><tr><td>R202.100</td><td>1,029.6</td><td>1,027.3</td><td>8</td><td>13</td><td>514</td><td>974.51</td><td>730.04</td><td>4,810.47</td><td>8,282.38</td></tr><tr><td>R203.100</td><td>870.8</td><td>870.8</td><td>6</td><td>1</td><td>447</td><td>54,187.15</td><td>48,474.45</td><td>3,973.42</td><td>54,187.40</td></tr><tr><td>R207.50</td><td>575.5</td><td>575.5</td><td>3</td><td>1</td><td>107</td><td>34,406.92</td><td>34,282.47</td><td>118.69</td><td>34,406.96</td></tr><tr><td>R209.100</td><td>854.8</td><td>854.4</td><td>5</td><td>3</td><td>337</td><td>31,547.45</td><td>74,779.58</td><td>2,978.42</td><td>78,560.47</td></tr><tr><td>RC203.100</td><td>923.7</td><td>923.7</td><td>5</td><td>1</td><td>402</td><td>14,917.18</td><td>13,873.53</td><td>1,025.65</td><td>14,917.36</td></tr><tr><td>RC206.100</td><td>1,051.1</td><td>1,051.1</td><td>7</td><td>1</td><td>179</td><td>339.63</td><td>159.33</td><td>171.34</td><td>339.69</td></tr></table>

Notes. UB is the optimal solution found by us, LB is the lower bound at the root node, Vehicles is the number of vehicles in the solution, Tree is the number of branch nodes, LP is the number of LP iterations, $Time_{root}$ is the time solving the root node, $Time_{var}$ is the time spent solving the pricing problem, $Time_{LP}$ is the time spent solving LP problems, and Time is the total time.

Table A.1. Instances with 25 customers.

<table><tr><td rowspan="2">Instance</td><td colspan="3">With ESPPRC</td><td colspan="3">With ESPPRC and SR</td><td rowspan="2">UB</td><td rowspan="2">Ref.</td></tr><tr><td>LB</td><td>Tree</td><td>Time (s)</td><td>LB</td><td>Tree</td><td>Time (s)</td></tr><tr><td>R101</td><td>617.1</td><td>1</td><td>0.02</td><td>617.1</td><td>1</td><td>0.02</td><td>617.1</td><td>KDMSS</td></tr><tr><td>R102</td><td>546.4</td><td>3</td><td>0.13</td><td>547.1</td><td>1</td><td>0.09</td><td>547.1</td><td>KDMSS</td></tr><tr><td>R103</td><td>454.6</td><td>1</td><td>0.11</td><td>454.6</td><td>1</td><td>0.11</td><td>454.6</td><td>KDMSS</td></tr><tr><td>R104</td><td>416.9</td><td>1</td><td>0.12</td><td>416.9</td><td>1</td><td>0.12</td><td>416.9</td><td>KDMSS</td></tr><tr><td>R105</td><td>530.5</td><td>1</td><td>0.02</td><td>530.5</td><td>1</td><td>0.02</td><td>530.5</td><td>KDMSS</td></tr><tr><td>R106</td><td>457.3</td><td>5</td><td>0.29</td><td>465.4</td><td>1</td><td>0.10</td><td>465.4</td><td>KDMSS</td></tr><tr><td>R107</td><td>424.3</td><td>1</td><td>0.12</td><td>424.3</td><td>1</td><td>0.12</td><td>424.3</td><td>KDMSS</td></tr><tr><td>R108</td><td>396.9</td><td>3</td><td>0.31</td><td>397.3</td><td>1</td><td>0.24</td><td>397.3</td><td>KDMSS</td></tr><tr><td>R109</td><td>441.3</td><td>1</td><td>0.06</td><td>441.3</td><td>1</td><td>0.06</td><td>441.3</td><td>KDMSS</td></tr><tr><td>R110</td><td>438.4</td><td>17</td><td>1.16</td><td>444.1</td><td>3</td><td>0.29</td><td>444.1</td><td>KDMSS</td></tr><tr><td>R111</td><td>427.3</td><td>3</td><td>0.23</td><td>428.8</td><td>1</td><td>0.13</td><td>428.8</td><td>KDMSS</td></tr><tr><td>R112</td><td>387.1</td><td>13</td><td>1.19</td><td>393.0</td><td>1</td><td>0.52</td><td>393.0</td><td>KDMSS</td></tr><tr><td>C101</td><td>191.3</td><td>1</td><td>0.13</td><td>191.3</td><td>1</td><td>0.13</td><td>191.3</td><td>KDMSS</td></tr><tr><td>C102</td><td>190.3</td><td>1</td><td>0.53</td><td>190.3</td><td>1</td><td>0.53</td><td>190.3</td><td>KDMSS</td></tr><tr><td>C103</td><td>190.3</td><td>1</td><td>0.80</td><td>190.3</td><td>1</td><td>0.80</td><td>190.3</td><td>KDMSS</td></tr><tr><td>C104</td><td>186.9</td><td>1</td><td>3.29</td><td>186.9</td><td>1</td><td>3.29</td><td>186.9</td><td>KDMSS</td></tr><tr><td>C105</td><td>191.3</td><td>1</td><td>0.17</td><td>191.3</td><td>1</td><td>0.17</td><td>191.3</td><td>KDMSS</td></tr><tr><td>C106</td><td>191.3</td><td>1</td><td>0.14</td><td>191.3</td><td>1</td><td>0.14</td><td>191.3</td><td>KDMSS</td></tr><tr><td>C107</td><td>191.3</td><td>1</td><td>0.20</td><td>191.3</td><td>1</td><td>0.20</td><td>191.3</td><td>KDMSS</td></tr><tr><td>C108</td><td>191.3</td><td>1</td><td>0.37</td><td>191.3</td><td>1</td><td>0.37</td><td>191.3</td><td>KDMSS</td></tr><tr><td>C109</td><td>191.3</td><td>1</td><td>0.62</td><td>191.3</td><td>1</td><td>0.62</td><td>191.3</td><td>KDMSS</td></tr><tr><td>RC101</td><td>406.7</td><td>5</td><td>0.20</td><td>461.1</td><td>1</td><td>0.09</td><td>461.1</td><td>KDMSS</td></tr><tr><td>RC102</td><td>351.8</td><td>1</td><td>0.05</td><td>351.8</td><td>1</td><td>0.05</td><td>351.8</td><td>KDMSS</td></tr><tr><td>RC103</td><td>332.8</td><td>1</td><td>0.19</td><td>332.8</td><td>1</td><td>0.19</td><td>332.8</td><td>KDMSS</td></tr><tr><td>RC104</td><td>306.6</td><td>1</td><td>0.52</td><td>306.6</td><td>1</td><td>0.52</td><td>306.6</td><td>KDMSS</td></tr><tr><td>RC105</td><td>411.3</td><td>1</td><td>0.06</td><td>411.3</td><td>1</td><td>0.06</td><td>411.3</td><td>KDMSS</td></tr><tr><td>RC106</td><td>345.5</td><td>1</td><td>0.10</td><td>345.5</td><td>1</td><td>0.10</td><td>345.5</td><td>KDMSS</td></tr><tr><td>RC107</td><td>298.3</td><td>1</td><td>0.29</td><td>298.3</td><td>1</td><td>0.29</td><td>298.3</td><td>KDMSS</td></tr><tr><td>RC108</td><td>294.5</td><td>1</td><td>0.67</td><td>294.5</td><td>1</td><td>0.67</td><td>294.5</td><td>KDMSS</td></tr><tr><td>R201</td><td>460.1</td><td>3</td><td>0.44</td><td>463.3</td><td>1</td><td>0.27</td><td>463.3</td><td>CR + KLM</td></tr><tr><td>R202</td><td>410.5</td><td>1</td><td>0.61</td><td>410.5</td><td>1</td><td>0.61</td><td>410.5</td><td>CR + KLM</td></tr><tr><td>R203</td><td>391.4</td><td>1</td><td>0.80</td><td>391.4</td><td>1</td><td>0.80</td><td>391.4</td><td>CR + KLM</td></tr><tr><td>R204</td><td>350.5</td><td>19</td><td>18.40</td><td>355.0</td><td>1</td><td>7.51</td><td>355.0</td><td>IV + C</td></tr><tr><td>R205</td><td>390.6</td><td>3</td><td>1.62</td><td>393.0</td><td>1</td><td>1.06</td><td>393.0</td><td>CR + KLM</td></tr><tr><td>R206</td><td>373.6</td><td>3</td><td>1.67</td><td>374.4</td><td>1</td><td>0.93</td><td>374.4</td><td>CR + KLM</td></tr><tr><td>R207</td><td>360.1</td><td>5</td><td>4.03</td><td>361.6</td><td>1</td><td>1.39</td><td>361.6</td><td>KLM</td></tr><tr><td>R208</td><td>328.2</td><td>1</td><td>2.87</td><td>328.2</td><td>1</td><td>2.87</td><td>328.2</td><td>IV + C</td></tr><tr><td>R209</td><td>364.1</td><td>9</td><td>4.99</td><td>370.7</td><td>1</td><td>2.26</td><td>370.7</td><td>KLM</td></tr><tr><td>R210</td><td>404.2</td><td>3</td><td>1.52</td><td>404.6</td><td>1</td><td>1.04</td><td>404.6</td><td>CR + KLM</td></tr><tr><td>R211</td><td>341.4</td><td>29</td><td>38.17</td><td>350.9</td><td>1</td><td>22.62</td><td>350.9</td><td>KLM</td></tr><tr><td>C201</td><td>214.7</td><td>1</td><td>0.84</td><td>214.7</td><td>1</td><td>0.84</td><td>214.7</td><td>CR + L</td></tr><tr><td>C202</td><td>214.7</td><td>1</td><td>3.00</td><td>214.7</td><td>1</td><td>3.00</td><td>214.7</td><td>CR + L</td></tr><tr><td>C203</td><td>214.7</td><td>1</td><td>3.02</td><td>214.7</td><td>1</td><td>3.02</td><td>214.7</td><td>CR + L</td></tr><tr><td>C204</td><td>213.1</td><td>1</td><td>7.00</td><td>213.1</td><td>1</td><td>7.00</td><td>213.1</td><td>CR + KLM</td></tr><tr><td>C205</td><td>214.7</td><td>1</td><td>1.10</td><td>214.7</td><td>1</td><td>1.10</td><td>214.7</td><td>CR + L</td></tr><tr><td>C206</td><td>214.7</td><td>1</td><td>1.75</td><td>214.7</td><td>1</td><td>1.75</td><td>214.7</td><td>CR + L</td></tr><tr><td>C207</td><td>214.5</td><td>1</td><td>2.70</td><td>214.5</td><td>1</td><td>2.70</td><td>214.5</td><td>CR + L</td></tr><tr><td>C208</td><td>214.5</td><td>1</td><td>1.85</td><td>214.5</td><td>1</td><td>1.85</td><td>214.5</td><td>CR + L</td></tr><tr><td>RC201</td><td>360.2</td><td>1</td><td>0.25</td><td>360.2</td><td>1</td><td>0.25</td><td>360.2</td><td>CR + L</td></tr><tr><td>RC202</td><td>338.0</td><td>1</td><td>0.58</td><td>338.0</td><td>1</td><td>0.58</td><td>338.0</td><td>CR + KLM</td></tr><tr><td>RC203</td><td>326.9</td><td>1</td><td>0.72</td><td>326.9</td><td>1</td><td>0.72</td><td>326.9</td><td>IV + C</td></tr><tr><td>RC204</td><td>299.7</td><td>1</td><td>1.95</td><td>299.7</td><td>1</td><td>1.95</td><td>299.7</td><td>C</td></tr><tr><td>RC205</td><td>338.0</td><td>1</td><td>0.62</td><td>338.0</td><td>1</td><td>0.62</td><td>338.0</td><td>L + KLM</td></tr><tr><td>RC206</td><td>324.0</td><td>1</td><td>0.87</td><td>324.0</td><td>1</td><td>0.87</td><td>324.0</td><td>KLM</td></tr><tr><td>RC207</td><td>298.3</td><td>1</td><td>0.88</td><td>298.3</td><td>1</td><td>0.88</td><td>298.3</td><td>KLM</td></tr><tr><td>RC208</td><td>269.1</td><td>1</td><td>78.42</td><td>269.1</td><td>1</td><td>78.42</td><td>269.1</td><td>C</td></tr></table>

Table A.2. Instances with 50 customers.

<table><tr><td rowspan="2">Instance</td><td colspan="3">With ESPPRC</td><td colspan="3">With ESPPRC and SR</td><td rowspan="2">UB</td><td rowspan="2">Ref.</td></tr><tr><td>LB</td><td>Tree</td><td>Time (s)</td><td>LB</td><td>Tree</td><td>Time (s)</td></tr><tr><td>R101</td><td>1,043.4</td><td>3</td><td>0.14</td><td>1,044.0</td><td>1</td><td>0.09</td><td>1,044.0</td><td>KDMSS</td></tr><tr><td>R102</td><td>909.0</td><td>1</td><td>0.27</td><td>909.0</td><td>1</td><td>0.27</td><td>909.0</td><td>KDMSS</td></tr><tr><td>R103</td><td>769.3</td><td>13</td><td>4.98</td><td>772.9</td><td>1</td><td>2.02</td><td>772.9</td><td>KDMSS</td></tr><tr><td>R104</td><td>619.1</td><td>21</td><td>33.29</td><td>625.4</td><td>1</td><td>6.73</td><td>625.4</td><td>KDMSS</td></tr><tr><td>R105</td><td>892.2</td><td>29</td><td>2.78</td><td>893.7</td><td>5</td><td>1.15</td><td>899.3</td><td>KDMSS</td></tr><tr><td>R106</td><td>791.4</td><td>5</td><td>1.41</td><td>793.0</td><td>1</td><td>0.83</td><td>793.0</td><td>KDMSS</td></tr><tr><td>R107</td><td>707.3</td><td>11</td><td>5.56</td><td>711.1</td><td>1</td><td>4.76</td><td>711.1</td><td>KDMSS</td></tr><tr><td>R108</td><td>594.7</td><td>789</td><td>1,723.29</td><td>607.4</td><td>23</td><td>1,601.68</td><td>617.7</td><td>CR + KLM</td></tr><tr><td>R109</td><td>775.4</td><td>77</td><td>20.11</td><td>783.3</td><td>7</td><td>11.54</td><td>786.8</td><td>KDMSS</td></tr><tr><td>R110</td><td>695.1</td><td>9</td><td>3.38</td><td>697.0</td><td>1</td><td>1.46</td><td>697.0</td><td>KDMSS</td></tr><tr><td>R111</td><td>696.3</td><td>41</td><td>19.21</td><td>707.2</td><td>1</td><td>3.67</td><td>707.2</td><td>CR + KLM</td></tr><tr><td>R112</td><td>614.9</td><td>165</td><td>169.26</td><td>630.2</td><td>1</td><td>35.67</td><td>630.2</td><td>CR + KLM</td></tr><tr><td>C101</td><td>362.4</td><td>1</td><td>0.47</td><td>362.4</td><td>1</td><td>0.47</td><td>362.4</td><td>KDMSS</td></tr><tr><td>C102</td><td>361.4</td><td>1</td><td>1.59</td><td>361.4</td><td>1</td><td>1.59</td><td>361.4</td><td>KDMSS</td></tr><tr><td>C103</td><td>361.4</td><td>1</td><td>6.06</td><td>361.4</td><td>1</td><td>6.06</td><td>361.4</td><td>KDMSS</td></tr><tr><td>C104</td><td>358.0</td><td>1</td><td>1,564.88</td><td>358.0</td><td>1</td><td>1,564.88</td><td>358.0</td><td>KDMSS</td></tr><tr><td>C105</td><td>362.4</td><td>1</td><td>0.49</td><td>362.4</td><td>1</td><td>0.49</td><td>362.4</td><td>KDMSS</td></tr><tr><td>C106</td><td>362.4</td><td>1</td><td>0.69</td><td>362.4</td><td>1</td><td>0.69</td><td>362.4</td><td>KDMSS</td></tr><tr><td>C107</td><td>362.4</td><td>1</td><td>0.97</td><td>362.4</td><td>1</td><td>0.97</td><td>362.4</td><td>KDMSS</td></tr><tr><td>C108</td><td>362.4</td><td>1</td><td>1.55</td><td>362.4</td><td>1</td><td>1.55</td><td>362.4</td><td>KDMSS</td></tr><tr><td>C109</td><td>362.4</td><td>1</td><td>3.62</td><td>362.4</td><td>1</td><td>3.62</td><td>362.4</td><td>KDMSS</td></tr><tr><td>RC101</td><td>850.1</td><td>39</td><td>5.60</td><td>944.0</td><td>1</td><td>2.12</td><td>944.0</td><td>KDMSS</td></tr><tr><td>RC102</td><td>721.9</td><td>127</td><td>60.41</td><td>822.5</td><td>1</td><td>8.68</td><td>822.5</td><td>KDMSS</td></tr><tr><td>RC103</td><td>645.3</td><td>9</td><td>8.56</td><td>710.9</td><td>1</td><td>40.05</td><td>710.9</td><td>KDMSS</td></tr><tr><td>RC104</td><td>545.8</td><td>1</td><td>5.71</td><td>545.8</td><td>1</td><td>5.71</td><td>545.8</td><td>KDMSS</td></tr><tr><td>RC105</td><td>761.6</td><td>21</td><td>7.22</td><td>855.3</td><td>1</td><td>4.31</td><td>855.3</td><td>KDMSS</td></tr><tr><td>RC106</td><td>664.5</td><td>11</td><td>3.35</td><td>723.2</td><td>1</td><td>3.88</td><td>723.2</td><td>KDMSS</td></tr><tr><td>RC107</td><td>603.6</td><td>7</td><td>4.60</td><td>642.7</td><td>1</td><td>4.49</td><td>642.7</td><td>KDMSS</td></tr><tr><td>RC108</td><td>541.2</td><td>5</td><td>15.88</td><td>594.8</td><td>5</td><td>260.95</td><td>598.1</td><td>KDMSS</td></tr><tr><td>R201</td><td>791.9</td><td>1</td><td>4.97</td><td>791.9</td><td>1</td><td>4.97</td><td>791.9</td><td>CR + KLM</td></tr><tr><td>R202</td><td>698.5</td><td>1</td><td>9.88</td><td>698.5</td><td>1</td><td>9.88</td><td>698.5</td><td>CR + KLM</td></tr><tr><td>R203</td><td>598.6</td><td>25</td><td>355.99</td><td>605.3</td><td>1</td><td>50.80</td><td>605.3</td><td>IV + C</td></tr><tr><td>R204</td><td></td><td></td><td>—</td><td></td><td></td><td>—</td><td>506.4</td><td>IV</td></tr><tr><td>R205</td><td>682.9</td><td>35</td><td>118.12</td><td>690.1</td><td>1</td><td>15.45</td><td>690.1</td><td>IV + C</td></tr><tr><td>R206</td><td>626.4</td><td>47</td><td>288.00</td><td>632.4</td><td>1</td><td>190.86</td><td>632.4</td><td>IV + C</td></tr><tr><td>R207</td><td>564.1</td><td>141</td><td>15,400.44</td><td>575.5</td><td>1</td><td>34,406.96</td><td>575.5</td><td>JPSP</td></tr><tr><td>R208</td><td></td><td></td><td>—</td><td></td><td></td><td>—</td><td>—</td><td>—</td></tr><tr><td>R209</td><td>599.9</td><td>3</td><td>24.45</td><td>600.6</td><td>1</td><td>16.63</td><td>600.6</td><td>IV + C</td></tr><tr><td>R210</td><td>636.1</td><td>49</td><td>332.70</td><td>645.3</td><td>3</td><td>18,545.61</td><td>645.6</td><td>IV + C</td></tr><tr><td>R211</td><td>528.7</td><td>31</td><td>44,644.89</td><td>535.5</td><td>1</td><td>10,543.81</td><td>535.5</td><td>IV + DLP</td></tr><tr><td>C201</td><td>360.2</td><td>1</td><td>42.07</td><td>360.2</td><td>1</td><td>42.07</td><td>360.2</td><td>CR + L</td></tr><tr><td>C202</td><td>360.2</td><td>1</td><td>67.05</td><td>360.2</td><td>1</td><td>67.05</td><td>360.2</td><td>CR + KLM</td></tr><tr><td>C203</td><td>359.8</td><td>1</td><td>214.88</td><td>359.8</td><td>1</td><td>214.88</td><td>359.8</td><td>CR + KLM</td></tr><tr><td>C204</td><td></td><td></td><td>—</td><td></td><td></td><td>—</td><td>350.1</td><td>KLM</td></tr><tr><td>C205</td><td>359.8</td><td>1</td><td>64.18</td><td>359.8</td><td>1</td><td>64.18</td><td>359.8</td><td>CR + KLM</td></tr><tr><td>C206</td><td>359.8</td><td>1</td><td>38.91</td><td>359.8</td><td>1</td><td>38.91</td><td>359.8</td><td>CR + KLM</td></tr><tr><td>C207</td><td>359.6</td><td>1</td><td>72.81</td><td>359.6</td><td>1</td><td>72.81</td><td>359.6</td><td>CR + KLM</td></tr><tr><td>C208</td><td>350.5</td><td>1</td><td>55.79</td><td>350.5</td><td>1</td><td>55.79</td><td>350.5</td><td>CR + KLM</td></tr><tr><td>RC201</td><td>684.8</td><td>1</td><td>3.00</td><td>684.8</td><td>1</td><td>3.00</td><td>684.8</td><td>L + KLM</td></tr><tr><td>RC202</td><td>613.6</td><td>1</td><td>10.69</td><td>613.6</td><td>1</td><td>10.69</td><td>613.6</td><td>IV + C</td></tr><tr><td>RC203</td><td>555.3</td><td>1</td><td>190.88</td><td>555.3</td><td>1</td><td>190.88</td><td>555.3</td><td>IV + C</td></tr><tr><td>RC204</td><td></td><td></td><td>—</td><td></td><td></td><td>—</td><td>442.2</td><td>DLP</td></tr><tr><td>RC205</td><td>630.2</td><td>1</td><td>5.88</td><td>630.2</td><td>1</td><td>5.88</td><td>630.2</td><td>IV + C</td></tr><tr><td>RC206</td><td>610.0</td><td>1</td><td>8.17</td><td>610.0</td><td>1</td><td>8.17</td><td>610.0</td><td>IV + C</td></tr><tr><td>RC207</td><td>558.6</td><td>1</td><td>21.53</td><td>558.6</td><td>1</td><td>21.53</td><td>558.6</td><td>C</td></tr><tr><td>RC208</td><td></td><td></td><td>—</td><td>476.7</td><td>1</td><td>1,639.40</td><td>476.7</td><td>S</td></tr></table>

Table A.3. Instances with 100 customers.

<table><tr><td rowspan="2">Instance</td><td colspan="3">With ESPPRC</td><td colspan="3">With ESPPRC and SR</td><td rowspan="2">UB</td><td rowspan="2">Ref.</td></tr><tr><td>LB</td><td>Tree</td><td>Time (s)</td><td>LB</td><td>Tree</td><td>Time (s)</td></tr><tr><td>R101</td><td>1,631.2</td><td>57</td><td>20.08</td><td>1,634.0</td><td>3</td><td>1.87</td><td>1,637.7</td><td>KDMSS</td></tr><tr><td>R102</td><td>1,466.6</td><td>1</td><td>4.39</td><td>1,466.6</td><td>1</td><td>4.39</td><td>1,466.6</td><td>KDMSS</td></tr><tr><td>R103</td><td>1,206.8</td><td>19</td><td>55.78</td><td>1,208.7</td><td>1</td><td>23.85</td><td>1,208.7</td><td>CR + L</td></tr><tr><td>R104</td><td></td><td></td><td>—</td><td>971.3</td><td>3</td><td>32,343.92</td><td>971.5</td><td>IV</td></tr><tr><td>R105</td><td>1,346.2</td><td>113</td><td>126.96</td><td>1,355.2</td><td>5</td><td>43.12</td><td>1,355.3</td><td>KDMSS</td></tr><tr><td>R106</td><td>1,227.0</td><td>147</td><td>511.07</td><td>1,234.6</td><td>1</td><td>75.42</td><td>1,234.6</td><td>CR + KLM</td></tr><tr><td>R107</td><td></td><td></td><td>—</td><td>1,064.3</td><td>3</td><td>1,310.30</td><td>1,064.6</td><td>CR + KLM</td></tr><tr><td>R108</td><td></td><td></td><td>—</td><td>932.1</td><td>1</td><td>5,911.74</td><td>932.1</td><td>JPSP</td></tr><tr><td>R109</td><td></td><td></td><td>—</td><td>1,144.1</td><td>19</td><td>1,432.41</td><td>1,146.9</td><td>CR + KLM</td></tr><tr><td>R110</td><td></td><td></td><td>—</td><td>1,068.0</td><td>3</td><td>1,068.31</td><td>1,068.0</td><td>CR + KLM</td></tr><tr><td>R111</td><td></td><td></td><td>—</td><td>1,045.9</td><td>39</td><td>83,931.48</td><td>1,048.7</td><td>CR + KLM</td></tr><tr><td>R112</td><td></td><td></td><td>—</td><td>946.7</td><td>9</td><td>202,803.94</td><td>948.6</td><td>JPSP</td></tr><tr><td>C101</td><td>827.3</td><td>1</td><td>3.02</td><td>827.3</td><td>1</td><td>3.02</td><td>827.3</td><td>KDMSS</td></tr><tr><td>C102</td><td>827.3</td><td>1</td><td>12.92</td><td>827.3</td><td>1</td><td>12.92</td><td>827.3</td><td>KDMSS</td></tr><tr><td>C103</td><td>826.3</td><td>1</td><td>33.89</td><td>826.3</td><td>1</td><td>33.89</td><td>826.3</td><td>KDMSS</td></tr><tr><td>C104</td><td>822.9</td><td>1</td><td>4,113.09</td><td>822.9</td><td>1</td><td>4,113.09</td><td>822.9</td><td>KDMSS</td></tr><tr><td>C105</td><td>827.3</td><td>1</td><td>5.34</td><td>827.3</td><td>1</td><td>5.34</td><td>827.3</td><td>KDMSS</td></tr><tr><td>C106</td><td>827.3</td><td>1</td><td>7.15</td><td>827.3</td><td>1</td><td>7.15</td><td>827.3</td><td>KDMSS</td></tr><tr><td>C107</td><td>827.3</td><td>1</td><td>6.55</td><td>827.3</td><td>1</td><td>6.55</td><td>827.3</td><td>KDMSS</td></tr><tr><td>C108</td><td>827.3</td><td>1</td><td>14.46</td><td>827.3</td><td>1</td><td>14.46</td><td>827.3</td><td>KDMSS</td></tr><tr><td>C109</td><td>827.3</td><td>1</td><td>20.53</td><td>827.3</td><td>1</td><td>20.53</td><td>827.3</td><td>KDMSS</td></tr><tr><td>RC101</td><td>1,584.1</td><td>59</td><td>56.62</td><td>1,619.8</td><td>1</td><td>12.39</td><td>1,619.8</td><td>KDMSS</td></tr><tr><td>RC102</td><td></td><td></td><td>—</td><td>1,457.4</td><td>1</td><td>76.69</td><td>1,457.4</td><td>CR + KLM</td></tr><tr><td>RC103</td><td></td><td></td><td>—</td><td>1,257.7</td><td>3</td><td>2,705.78</td><td>1,258.0</td><td>CR + KLM</td></tr><tr><td>RC104</td><td></td><td></td><td>—</td><td>1,129.9</td><td>7</td><td>65,806.79</td><td>1,132.3</td><td>IV</td></tr><tr><td>RC105</td><td>1,472.0</td><td>191</td><td>309.83</td><td>1,513.7</td><td>1</td><td>26.73</td><td>1,513.7</td><td>KDMSS</td></tr><tr><td>RC106</td><td></td><td></td><td>—</td><td>1,367.3</td><td>37</td><td>15,891.55</td><td>1,372.7</td><td>S</td></tr><tr><td>RC107</td><td></td><td></td><td>—</td><td>1,207.8</td><td>1</td><td>153.80</td><td>1,207.8</td><td>IV</td></tr><tr><td>RC108</td><td></td><td></td><td>—</td><td>1,114.2</td><td>1</td><td>3,365.00</td><td>1,114.2</td><td>IV</td></tr><tr><td>R201</td><td></td><td></td><td>—</td><td>1,143.2</td><td>1</td><td>139.03</td><td>1,143.2</td><td>KLM</td></tr><tr><td>R202</td><td></td><td></td><td>—</td><td>1,027.3</td><td>13</td><td>8,282.38</td><td>1,029.6</td><td>JPSP</td></tr><tr><td>R203</td><td></td><td></td><td>—</td><td>870.8</td><td>1</td><td>54,187.40</td><td>870.8</td><td>JPSP</td></tr><tr><td>R204</td><td></td><td></td><td>—</td><td></td><td></td><td>—</td><td>—</td><td>—</td></tr><tr><td>R205</td><td></td><td></td><td>—</td><td></td><td></td><td>—</td><td>—</td><td>—</td></tr><tr><td>R206</td><td></td><td></td><td>—</td><td></td><td></td><td>—</td><td>—</td><td>—</td></tr><tr><td>R207</td><td></td><td></td><td>—</td><td></td><td></td><td>—</td><td>—</td><td>—</td></tr><tr><td>R208</td><td></td><td></td><td>—</td><td></td><td></td><td>—</td><td>—</td><td>—</td></tr><tr><td>R209</td><td></td><td></td><td>—</td><td>854.8</td><td>3</td><td>78,560.47</td><td>854.8</td><td>JPSP</td></tr><tr><td>R210</td><td></td><td></td><td>—</td><td></td><td></td><td>—</td><td>—</td><td>—</td></tr><tr><td>R211</td><td></td><td></td><td>—</td><td></td><td></td><td>—</td><td>—</td><td>—</td></tr><tr><td>C201</td><td>589.1</td><td>1</td><td>203.34</td><td>589.1</td><td>1</td><td>203.34</td><td>589.1</td><td>CR + KLM</td></tr><tr><td>C202</td><td>589.1</td><td>1</td><td>3,483.15</td><td>589.1</td><td>1</td><td>3,483.15</td><td>589.1</td><td>CR + KLM</td></tr><tr><td>C203</td><td>588.7</td><td>1</td><td>13,070.71</td><td>588.7</td><td>1</td><td>13,070.71</td><td>588.7</td><td>KLM</td></tr><tr><td>C204</td><td></td><td></td><td>—</td><td></td><td></td><td>—</td><td>588.1</td><td>IV</td></tr><tr><td>C205</td><td>586.4</td><td>1</td><td>416.56</td><td>586.4</td><td>1</td><td>416.56</td><td>586.4</td><td>CR + KLM</td></tr><tr><td>C206</td><td>586.0</td><td>1</td><td>594.92</td><td>586.0</td><td>1</td><td>594.92</td><td>586.0</td><td>CR + KLM</td></tr><tr><td>C207</td><td>585.8</td><td>1</td><td>1,240.97</td><td>585.8</td><td>1</td><td>1,240.97</td><td>585.8</td><td>CR + KLM</td></tr><tr><td>C208</td><td>585.8</td><td>1</td><td>555.27</td><td>585.8</td><td>1</td><td>555.27</td><td>585.8</td><td>KLM</td></tr><tr><td>RC201</td><td></td><td></td><td>—</td><td>1,261.7</td><td>3</td><td>229.27</td><td>1,261.8</td><td>KLM</td></tr><tr><td>RC202</td><td></td><td></td><td>—</td><td>1,092.3</td><td>1</td><td>312.57</td><td>1,092.3</td><td>IV + C</td></tr><tr><td>RC203</td><td>922.6</td><td>11</td><td>34,063.95</td><td>923.7</td><td>1</td><td>14,917.36</td><td>923.7</td><td>JPSP</td></tr><tr><td>RC204</td><td></td><td></td><td>—</td><td></td><td></td><td>—</td><td>—</td><td>—</td></tr><tr><td>RC205</td><td></td><td></td><td>—</td><td>1,154.0</td><td>1</td><td>221.24</td><td>1,154.0</td><td>IV + C</td></tr><tr><td>RC206</td><td></td><td></td><td>—</td><td>1,051.1</td><td>1</td><td>339.69</td><td>1,051.1</td><td>JPSP</td></tr><tr><td>RC207</td><td></td><td></td><td>—</td><td></td><td></td><td>—</td><td>—</td><td>—</td></tr><tr><td>RC208</td><td></td><td></td><td>—</td><td></td><td></td><td>—</td><td>—</td><td>—</td></tr></table>

## Appendix B. Solutions of Closed Solomon Instances

Table B.1. Solution of R108.100.

<table><tr><td>Cost</td><td>Route</td></tr><tr><td>8.8</td><td>53</td></tr><tr><td>119.2</td><td>70, 30, 20, 66, 65, 71, 35, 34, 78, 77, 28</td></tr><tr><td>105.4</td><td>92, 98, 91, 44, 14, 38, 86, 16, 61, 85,100, 37</td></tr><tr><td>84.1</td><td>2, 57, 15, 43, 42, 87, 97, 95, 94, 13, 58</td></tr><tr><td>106.5</td><td>73, 22, 41, 23, 67, 39, 56, 75, 74, 72, 21, 40</td></tr><tr><td>114.6</td><td>52, 88, 62, 19, 11, 64, 63, 90, 32, 10, 31</td></tr><tr><td>78.4</td><td>6, 96, 59, 99, 93, 5, 84, 17, 45, 83, 60, 89</td></tr><tr><td>107.3</td><td>26, 12, 80, 68, 29, 24, 55, 4, 25, 54</td></tr><tr><td>93.2</td><td>27, 69, 76, 3, 79, 9, 51, 81, 33, 50, 1</td></tr><tr><td>114.6</td><td>18, 7, 82, 8, 46, 36, 49, 47, 48</td></tr><tr><td>932.1</td><td>10</td></tr></table>

Notes. The left column is the cost of the routes and the total cost. The right column is a comma-separated list indicating the customers visited on the routes in the order of visit and the total number of routes.

Table B.4. Solution of R203.100.

<table><tr><td>Cost</td><td>Route</td></tr><tr><td>24.2</td><td>53, 40, 58</td></tr><tr><td>142.1</td><td>27, 69, 1, 76, 3, 79, 78, 81, 9, 66, 71, 35, 34, 29, 68, 77, 28</td></tr><tr><td>187.3</td><td>89, 18, 45, 46, 36, 47, 48, 19, 11, 62, 88, 7, 82, 8, 83, 60, 5, 84, 17, 61, 91, 100, 37, 98, 93, 59, 94</td></tr><tr><td>183.3</td><td>95, 92, 97, 42, 15, 43, 14, 44, 38, 86, 16, 85, 99, 96, 6, 87, 57, 41, 22, 74, 73, 2, 13</td></tr><tr><td>190.3</td><td>50, 33, 51, 71, 65, 20, 30, 32, 90, 63, 64, 49, 10, 70, 31, 52</td></tr><tr><td>143.6</td><td>26, 21, 72, 75, 39, 67, 23, 56, 4, 55, 25, 54, 24, 80, 12</td></tr><tr><td>870.8</td><td>6</td></tr></table>

Table B.2. Solution of R112.100.

<table><tr><td>Cost</td><td>Route</td></tr><tr><td>78.1</td><td>6, 94, 95, 87, 42, 43, 15, 57, 58</td></tr><tr><td>115.8</td><td>2, 41, 22, 75, 56, 23, 67, 39, 25, 55, 54</td></tr><tr><td>117.4</td><td>28, 76, 79, 78, 34, 35, 71, 65, 66, 20, 1</td></tr><tr><td>128.2</td><td>31, 62, 19, 11, 63, 64, 49, 36, 47, 48</td></tr><tr><td>62.8</td><td>53, 40, 21, 73, 74, 72, 4, 26</td></tr><tr><td>98.0</td><td>52, 88, 7, 82, 8, 46, 45, 17, 84, 5, 89</td></tr><tr><td>76.4</td><td>12, 80, 68, 24, 29, 3, 77, 50</td></tr><tr><td>100.5</td><td>61, 16, 86, 38, 14, 44, 91,100, 37, 59, 96</td></tr><tr><td>67.6</td><td>18, 83, 60, 99, 93, 85, 98, 92, 97, 13</td></tr><tr><td>103.8</td><td>27, 69, 33, 81, 9, 51, 30, 32, 90, 10, 70</td></tr><tr><td>948.6</td><td>10</td></tr></table>

Table B.5. Solution of R207.50.

<table><tr><td>Cost</td><td>Route</td></tr><tr><td>202.5</td><td>27, 31, 7, 48, 47, 36, 46, 45, 8, 18, 6, 37, 44, 14, 38, 16, 17, 5, 13</td></tr><tr><td>130.5</td><td>2, 42, 43, 15, 23, 39, 22, 41, 21, 40</td></tr><tr><td>242.5</td><td>28, 12, 3, 33, 50, 1, 30, 11, 49, 19, 10, 32, 20, 9, 35, 34, 29, 24, 25, 4, 26</td></tr><tr><td>575.5</td><td>3</td></tr></table>

Table B.3. Solution of R202.100.

<table><tr><td>Cost</td><td>Route</td></tr><tr><td>8.8</td><td>53</td></tr><tr><td>93.6</td><td>52, 62, 63, 90, 10, 32, 70</td></tr><tr><td>177.2</td><td>83, 45, 82, 48, 47, 36, 19, 11, 64, 49, 46, 17, 5, 60, 89</td></tr><tr><td>223.8</td><td>50, 33, 65, 71, 29, 76, 3, 79, 78, 81, 9, 51, 20, 66, 35, 34, 68, 77</td></tr><tr><td>140.2</td><td>27, 69, 1, 30, 31, 88, 7, 18, 8, 84, 86, 91, 100, 37, 98, 93, 59, 94</td></tr><tr><td>67.1</td><td>40, 73, 41, 22, 74, 2, 58</td></tr><tr><td>148.9</td><td>28, 26, 21, 72, 75, 39, 67, 23, 56, 4, 54, 55, 25, 24, 80, 12</td></tr><tr><td>170.0</td><td>95, 92, 42, 15, 14, 38, 44, 16, 61, 85, 99, 96, 6, 87, 57, 43, 97, 13</td></tr><tr><td>1,029.6</td><td>8</td></tr></table>

<table><tr><td colspan="2">Table B.6. Solution of R209.100.</td></tr><tr><td>Cost</td><td>Route</td></tr><tr><td>146.8</td><td>52, 7, 82, 83, 18, 6, 94, 13, 87, 57, 15, 43, 42, 97, 92, 37, 100, 91, 93, 96</td></tr><tr><td>198.7</td><td>95, 99, 59, 98, 85, 5, 84, 61, 16, 44, 14, 38, 86, 17, 45, 8, 46, 36, 49, 48, 60, 89</td></tr><tr><td>205.9</td><td>27, 69, 31, 88, 62, 47, 19, 11, 64, 63, 90, 30, 51, 71, 9, 81, 33, 79, 3, 77, 68, 80, 24, 54, 26</td></tr><tr><td>157.6</td><td>28, 12, 76, 29, 78, 34, 35, 65, 66, 20, 32, 10, 70, 1, 50</td></tr><tr><td>145.8</td><td>40, 2, 73, 21, 72, 75, 23, 67, 39, 25, 55, 4, 56, 74, 22, 41, 58, 53</td></tr><tr><td>854.8</td><td>5</td></tr></table>

Table B.7. Solution of RC203.100.

<table><tr><td>Cost</td><td>Route</td></tr><tr><td>139.4</td><td>81, 54, 72, 37, 36, 39, 42, 44, 41, 38, 40, 35, 43, 61, 68</td></tr><tr><td>172.8</td><td>90, 65, 83, 64, 85, 63, 89, 76, 23, 21, 48, 18, 19, 49, 22, 20, 51, 84, 56, 66</td></tr><tr><td>241.4</td><td>69, 98, 88, 53, 82, 99, 52, 86, 87, 9, 10, 47, 17, 13, 74, 59, 97, 75, 58, 77, 25, 24, 57</td></tr><tr><td>211.0</td><td>1, 3, 5, 45, 60, 12, 11, 15, 16, 14, 78, 73, 79, 7, 6, 8, 46, 4, 2, 55,100, 70</td></tr><tr><td>159.1</td><td>91, 92, 95, 62, 33, 32, 30, 27, 26, 28, 29, 31, 34, 50, 67, 94, 93, 71, 96, 80</td></tr><tr><td>923.7</td><td>5</td></tr></table>

Table B.8. Solution of RC206.100.

<table><tr><td>Cost</td><td>Route</td></tr><tr><td>8.4</td><td>90</td></tr><tr><td>186.6</td><td>81, 94, 67, 84, 85, 51, 76, 89, 48, 25, 77, 58, 74</td></tr><tr><td>168.6</td><td>92, 71, 72, 42, 39, 38, 36, 40, 44, 43, 41, 37, 35, 54, 93, 96</td></tr><tr><td>180.9</td><td>65, 83, 64, 95, 62, 63, 33, 30, 31, 29, 27, 28, 26, 32, 34, 50, 56, 91, 80</td></tr><tr><td>189.6</td><td>61, 2, 45, 5, 8, 7, 79, 73, 78, 53, 88, 6, 46, 4, 3, 1, 100, 70, 68</td></tr><tr><td>120.9</td><td>82, 99, 52, 86, 57, 23, 21, 18, 19, 49, 20, 22, 24, 66</td></tr><tr><td>196.1</td><td>69, 98, 12, 14, 47, 16, 15, 11, 59, 75, 97, 87, 9, 13, 10, 17, 60, 55</td></tr><tr><td>1,051.1</td><td>7</td></tr></table>

## Acknowledgments

The authors thank Jacques Desrosiers, HEC, Montreal, Canada, and the anonymous referees for valuable suggestions and corrections.

## References

Barnhart, C., E. L. Johnson, G. L. Nemhauser, M. W. P. Savelsbergh, P. H. Vance. 1998. Branch-and-price: Column generation for solving huge integer programs. Oper. Res. 46 316–329.

Beasley, J. E., N. Christofides. 1989. An algorithm for the resource constrained shortest path problem. Networks 19 379–394.

Boland, N., J. Dethridge, I. Dumitrescu. 2006. Accelerated label setting algorithms for the elementary resource constrained shortest path problem. Oper. Res. Lett. 34(1) 58–68.

Caprara, A., M. Fischetti, A. N. Letchford. 2000. On the separation of maximally violated mod-k cuts. Math. Programming 87(1) 37–56.

Chabrier, A. 2005. Vehicle routing problem with elementary shortest path based column generation. Comput. Oper. Res. 23(10) 2972–2990.

Chvatal, V. 1973. Edmonds polytopes and hierarchy of combinatorial problems. Discrete Math. 4 305–337.

COIN. 2005. COIN—COMputational Infrastructure for Operations Research. www.coin-or.org.

Cook, W., J. L. Rich. 1999. A parallel cutting plane algorithm for the vehicle routing problem with time windows. Technical Report TR99-04, Computational and Applied Mathematics, Rice University, Houston, TX.

Danna, E., C. Le Pape. 2005. Accelerating branch-and-price with local search: A case study on the vehicle routing problem with time windows. G. Desaulniers, J. Desrosiers, M. M. Solomon, eds. Column Generation, Chapter 3. Springer, New York, 90–130.

Desaulniers, G., J. Desrosiers, J. Ioachim, I. M. Solomon, F. Soumis, D. Villeneuve. 1998. A unified framework for deterministic time constrained vehicle routing and crew scheduling problems. T. G. Crainic, G. Laporte, eds. Fleet Management and Logistics. Kluwer, Norwell, MA, 57–93.

Desrochers, M. 1986. La fabrication d'horaires de travail pour les conducteurs d'autobus par une méthode de génération de colonnes. Ph.D. thesis, Université de Montréal, Montréal, Quebec, Canada.

Desrochers, M., J. Desrosiers, M. Solomon. 1992. A new optimization algorithm for the vehicle routing problem with time windows. Oper. Res. 40 342–354.

Dror, M. 1994. Note on the complexity of the shortest path models for column generation in VRPTW. Oper. Res. 42 977–979.

Dumitrescu, I. 2002. Constrained path and cycle problems. Ph.D. thesis, Department of Mathematics and Statistics, University of Melbourne, Melbourne, Australia.

Eisenbrand, F. 1999. Note on the membership problem for the elementary closure of a polyhedron. Combinatorica 19(2) 297–300.

Feillet, D., P. Dejax, M. Gendreau, C. Gueguen. 2004. An exact algorithm for the elementary shortest path problem with resource constraints: Application to some vehicle routing problems. Networks 44(3) 216–229.

Fukasawa, R., H. Longo, J. Lysgaard, M. Poggi de Aragão, M. Reis, E. Uchoa, R. F. Werneck. 2006. Robust branch-and-cut-and-price for the capacitated vehicle routing problem. Math. Programming 106(3) 491–511.

Irnich, S. 2006. Resource extension functions: Properties, inversion, and generalization to segments. Technical Report 2006-01, Deutsche Post Endowed Chair of Optimization of Distribution Networks, RWTH Aachen University, Aachen, Germany. www.dpor.rwth-aachen.de.

Irnich, S., G. Desaulniers. 2005. Shortest path problems with resource constraints. G. Desaulniers, J. Desrosiers, M. M. Solomon, eds. Column Generation, Chapter 2. Springer, New York, 33–65.

Irnich, S., D. Villeneuve. 2006. The shortest path problem with resource constraints and k-cycle elimination for $k \geqslant 3$ . INFORMS J. Comput. 18(3) 391–406.

Jepsen, M., B. Petersen, S. Spoorendonk. 2005. A branch-and-cut-and-price framework for the VRP applied on CVRP and VRPTW. Master's thesis, DIKU, University of Copenhagen, Copenhagen, Denmark.

Kallehauge, B., J. Larsen, O. B. G. Madsen. 2000. Lagrangean duality and non-differentiable optimization applied on routing with time windows—Experimental results. Technical Report IMM-REP-2001-9, Department of Mathematical Modelling, Technical University of Denmark, Lyngby, Denmark.

Kohl, N., J. Desrosiers, O. B. G. Madsen, M. M. Solomon, F. Soumis. 1999. 2-path cuts for the vehicle routing problem with time windows. Transportation Sci. 33(1) 101–116.

Larsen, J. 1999. Parallelization of the vehicle routing problem with time windows. Ph.D. thesis, Department of Mathematical Modelling, Technical University of Denmark, Lyngby, Denmark.

Lubbecke, M. E., J. Desrosiers. 2005. Selected topics in column generation. Oper. Res. 53(6) 1007–1023.

Lysgaard, J. 2003. CVRPSEP: A package of separation routines for the capacitated vehicle routing problem. www.asb.dk/\~lys.

Lysgaard, J., A. N. Letchford, R. W. Eglese. 2004. A new branch-and-cut algorithm for the capacitated vehicle problem. Math. Programming 100(2) 423–445.

Nemhauser, G., S. Park. 1991. A polyhedral approach to edge coloring. Oper. Res. Lett. 10 315–322.

Nemhauser, G. L., L. A. Wolsey. 1988. Integer and Combinatorial Optimization. John Wiley & Sons, Inc., New York.

Pisinger, D., L. B. Reinhardt. 2006. Multi-objective non-additive shortest path. Working paper, DIKU, University of Copenhagen, Copenhagen, Denmark.

Righini, G., M. Salani. 2004. Symmetry helps: Bounded bi-directional dynamic programming for the elementary shortest path problem with resource constraints. Technical Report 66, Note del Polo—Ricerca, Dipartimento di Tecnologie dell'Informazione, Università degli Studi di Milano, Milano, Italy.

Righini, G., M. Salani. 2005. New dynamic programming algorithms for the resource constrained shortest path problem. Technical Report 69, Note del Polo—Ricerca, Dipartimento di Tecnologie dell'Informazione, Università degli Studi di Milano, Milano, Italy.

Salani, M. 2005. Branch-and-price algorithms for vehicle routing problems. Ph.D. thesis, Università degli Studi di Milano, Facoltà di Scienza Matematiche, Fisiche e Naturali, Dipartimento di Technologie dell'Informazione, Milano, Italy.

Solomon, M. M. 1987. Algorithms for the vehicle routing and scheduling problem with time window constraints. Oper. Res. 35 234–265.

SPEC. 2005. Standard Performance Evaluation Corporation. www.spec.org.

Toth, P., D. Vigo. 2002. The Vehicle Routing Problem. SIAM Monographs on Discrete Mathematics and Applications, Vol. 9. SIAM, Philadelphia, PA.

Wolsey, L. A. 1998. Integer Programming. John Wiley & Sons, Inc., New York.