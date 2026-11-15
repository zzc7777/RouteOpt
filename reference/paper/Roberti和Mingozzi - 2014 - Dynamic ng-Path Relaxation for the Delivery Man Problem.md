# Dynamic ng-Path Relaxation for the Delivery Man Problem

Roberto Roberti 

Department of Electrical, Electronic and Information Engineering “Guglielmo Marconi” (DEI), University of Bologna, Bologna 40136, Italy, roberto.roberti6@unibo.it 

Aristide Mingozzi 

Department of Mathematics, University of Bologna, Cesena 47521, Italy, aristide.mingozzi@unibo.it 

he ng-path relaxation was introduced by Baldacci, Mingozzi, and Roberti [Baldacci R, Mingozzi A, Roberti R (2011) New route relaxation and pricing strategies for the vehicle routing problem. Oper. Res. 59(5):1269–1283] for computing tight lower bounds to vehicle routing problems by solving a relaxation of the set-partitioning formulation, where routes are not necessarily elementary and can contain predefined subtours. The strength of the achieved lower bounds depends on the subtours that routes can perform. In this paper, we introduce a new general bounding procedure called dynamic ng-path relaxation that enhances the one of Baldacci, Mingozzi, and Roberti (2011) by iteratively redefining the subtours that routes can perform. We apply the bounding procedure on the well-known delivery man problem, which is a generalization of the traveling salesman problem where costs for traversing arcs depend on their positions along the tour. The proposed bounding procedure is based on column generation and computes a sequence of nondecreasing lower bounds to the problem. The final lower bound is used to solve the problem to optimality with a simple dynamic programming recursion. An extensive computational analysis on benchmark instances from the TSPLIB shows that the new bounding procedure yields better lower bounds than those provided by the method of Baldacci, Mingozzi, and Roberti (2011). Furthermore, the proposed exact method outperforms other exact methods recently presented in the literature and is able to close five open instances with up to 150 vertices. 

Keywords: column generation; state-space relaxation; traveling salesman problem 

History: Received: November 2012; revision received: February 2013; accepted: March 2013. Published online in Articles in Advance July 30, 2013. 

## 1. Introduction

The delivery man problem (DMP) is a generalization of the well-known traveling salesman problem (TSP), where the objective is to find a Hamiltonian circuit (a tour) such that the sum of all distances along the circuit from the initial vertex 0 to all vertices (including 0) is minimum. 

A directed graph $G = ( V _ { 0 } , A )$ is given. The arc set $V _ { 0 }$ contains n + 1 vertices and is defined as $V _ { 0 } = \{ 0 \} \cup V ,$ where vertex 0 represents the initial and final vertex of the tour and set $V = \{ 1 , \ldots , n \}$ represents n vertices to visit. The arc set A is defined as $A = \{ ( i , j ) \colon i ,$ $j \in V _ { 0 } , i \neq j \}$ . A positive cost $d _ { i j } ,$ representing the distance/cost to go from vertex i to vertex $j ,$ is associated with each arc $( i , j ) \in A$ . The DMP is to find a least-cost tour $( 0 = i _ { 0 } , i _ { 1 } , i _ { 2 } , \ldots , i _ { n } , i _ { n + 1 } = 0 )$ , where the cost of a tour is computed as $\textstyle \sum _ { j = 1 } ^ { n + 1 } \sum _ { k = 0 } ^ { J - 1 } d _ { i _ { k } i _ { k + 1 } }$ or, equivalently, as $\begin{array} { r } { \sum _ { k = 1 } ^ { n + 1 } ( n - k + 2 ) d _ { i _ { k - 1 } i _ { k } } . } \end{array}$ 

The DMP is NP-hard in the strong sense. Its complexity was studied in Rinnooy Kan (1976), Sahni and Gonzalez (1976), and Afrati et al. (1986). 

The DMP is also known in the literature as traveling salesman problem with cumulative costs (Bianco, Mingozzi, and Ricciardelli 1993), minimum latency problem (Blum et al. 1994), traveling deliveryman problem (Tsitsiklis 1992), school bus driver problem (Chaudhuri et al. 2003), and traveling repairman problem (Afrati et al. 1986). The DMP arises in customer-oriented distribution systems, where the average arrival time at the various customers locations must be minimized. Real-life applications of the DMP can be found in machine-scheduling problems (Rinnooy Kan 1976), routing of automated guided vehicles in a flexible manufacturing system (Simchi-Levi and Berman 1991), home delivery services (Méndez-Díaz, Zabala, and Lucena 2008), and logistics for emergency relief (Campbell, Vandenbussche, and Hermann 2008). 

## 1.1. Literature Review

A large number of works that deal with the DMP can be found in the literature. In some studies, the problem has been considered as a special case of the timedependent traveling salesman problem (TDTSP), which is a generalization of the DMP where the cost of an arc does not depend on its position along the tour but on the time it is traversed. In some other studies, the DMP objective function is defined as the sum of all distances along the circuit from the initial vertex 0 to all vertices without considering the final vertex 0; this is clearly a special case of the DMP considered in this paper. In this section, we mainly review models and exact algorithms proposed for both the DMP and the TDTSP. 

Picard and Queyranne (1978) stated the TDTSP as a scheduling problem and proposed three formulations for the problem, where the first one requires $n ^ { 3 }$ binary variables and $n ^ { 2 }$ linear constraints, the second one is related to the quadratic assignment problem, and the third is an integer linear program based on a multipartite graph. Another formulation requiring $n ^ { 3 }$ variables and n linear constraints was introduced by Fox, Gavish, and Graves (1980) for the TDTSP. 

Lucena (1990) presented a branch-and-bound algorithm for the TDTSP based on a scheme to derive lower bounds that split the lower bounds into a number of components and optimized each of these components. Computational tests are performed on the DMP. Fischetti, Laporte, and Martello (1993) provided a new integer linear programming formulation and a bounding scheme for the DMP. An enumerative algorithm able to solve instances with up to 60 vertices is described. Bianco, Mingozzi, and Ricciardelli (1993) proposed two exact algorithms and a heuristic procedure based on dynamic programming (DP) for the DMP. The exact algorithms were able to solve to optimality instances with up to 35 vertices and provided lower bounds for instances with up to 60 vertices, within 3% from optimality. 

A classification of formulations for the TDTSP and a new formulation derived from a quadratic assignment model are provided by Gouveia and Voß (1995). Vander Wiel and Sahinidis (1996) applied Benders’ decomposition to a mixed-integer linear programming formulation for solving the TDTSP. 

Bigras, Gamache, and Savard (2008) considered scheduling problems on a single machine in a sequence-dependent setup environment. Several integer programming formulations of varying size and strength and an exact branch-and-bound algorithm are proposed. Computational experiments are conducted on DMP instances with up to 50 vertices. 

In Méndez-Díaz, Zabala, and Lucena (2008), a new integer programming formulation for the DMP is introduced. The strength of its linear programming relaxation is evaluated. Computational results are presented for a cutting plane algorithm that uses some families of valid inequalities for the proposed formulation. 

Godinho, Gouveia, and Pesneau (2014) presented a new formulation for the TDTSP by starting from the formulation proposed by Picard and Queyranne (1978). The linear programming relaxation of the new model provides lower bounds close to optimality for DMP instances with up to 50 vertices, although computing times are longer. 

Abeledo et al. (2013) studied the polytope associated with the formulation proposed by Picard and Queyranne (1978) for the TDTSP. Several classes of facet-defining valid inequalities are identified and embedded into a branch-and-cut-and-price algorithm able to solve all but three DMP instances from the literature with up to 107 vertices. 

A few metaheuristics for the DMP have recently been proposed by Ngueveu, Prins, and Calvo (2010); Salehipour et al. (2011); Silva et al. (2012); and Mladenovi´c, Uroševi´c, and Hanafi (2013). 

## 1.2. Contribution of This Paper

In this paper, we present an exact method for the DMP based on an extension of the ng-path relaxation introduced for the vehicle-routing problem by Baldacci, Mingozzi, and Roberti (2011) and for the traveling salesman problem with time windows (TSPTW) by Baldacci, Mingozzi, and Roberti (2012). We describe a new general bounding procedure, called dynamic ng-path (or simply Dng-Path) relaxation, that iteratively redefines the reduced state-space graph associated with the ng-path relaxation to improve the value of the lower bound. The Dng-Path relaxation provides tighter lower bounds than the ng-path relaxation of Baldacci, Mingozzi, and Roberti (2012). The optimal DMP solution is then obtained by a straightforward DP recursion that uses bounding functions and effective dominance rules to reduce the statespace graph. These bounding functions make use of the Dng-Path relaxation proposed in this paper. Computational results on benchmark instances from the literature show that the proposed algorithm outperforms all exact methods published in the literature thus far. 

This paper is organized as follows: In §2, we introduce the Dng-Path relaxation. In §3, we describe a mathematical formulation for the DMP. The new bounding procedure based on the Dng-Path relaxation for the DMP is illustrated in §4. A simple exact method for solving the DMP to optimality is presented in §5. An arc reduction technique to speed up the solution process is proposed in §6. Section 7 illustrates the computational results achieved by the proposed exact method. Some conclusions are drawn in §8. 

## 2. Dynamic ng-Path Relaxation

In this section, we introduce the Dng-Path relaxation and describe it in the DMP. We illustrate the relations of the Dng-Path relaxation with the state-space relaxation originally proposed by Christofides, Mingozzi, and Toth (1981) and the ng-path relaxation used in Baldacci, Mingozzi, and Roberti (2011) and Baldacci, Mingozzi, and Roberti (2012). 

Let $c _ { i j } ^ { k }$ be the cost for traversing arc $( i , j ) \in A$ in position $k , \stackrel { \prime } { 1 } \leq k \leq n + 1$ , defined as $c _ { i j } ^ { k } = ( n - k + 2 ) d _ { i j } .$ 

A forward path $P = ( 0 = i _ { 0 } , i _ { 1 } , \dots , i _ { l _ { P } - 1 } , i _ { l _ { P } } )$ is a path in graph G that starts from vertex 0, traverses $l _ { P }$ arcs $( l _ { P } \leq n )$ , and ends at vertex $i _ { l _ { P } } \in V . \mathrm { A }$ cost $c ( P )$ defined as $\begin{array} { r } { c ( { P } ) = \sum _ { k = 1 } ^ { l _ { P } } c _ { i _ { k - 1 } i _ { k } } ^ { k } } \end{array}$ is associated with each forward path $P . \ \mathrm { \sf ~ A }$ forward path is elementary if no vertex is visited more than once. Let $F ( S , i )$ be the cost of a least-cost elementary forward path that visits the subset of vertices $S \subseteq V$ and ends at vertex $i \in V .$ Using a well-known DP recursion to compute functions ${ \mathsf { \bar { F } } } ( S , i ) , S \subseteq V .$ , and $i \in V .$ , the cost $z ^ { * }$ of an optimal DMP solution is given by 

$$
z ^ {*} = \min _ {i \in V} \{F (V, i) + c _ {i 0} ^ {n + 1} \}.
$$

Solving the DMP with such a DP recursion is not doable for medium- and large-sized instances because the number of states exponentially grows with the number of vertices n. 

Christofides, Mingozzi, and Toth (1981) proposed a general relaxation method, whereby the state-space graph associated with a given DP recursion is relaxed (i.e., the number of states is reduced) in such a way that the solution of the DP recursion in the reduced graph provides a lower bound to the optimal solution value of the original recursion. Such a relaxation is defined by a mapping function $g ( S )$ from the domain of states $( S , i ) , \bar { S \subseteq { V , i \in V } }$ , to a space of smaller cardinality $( g ( S ) , i )$ 

To solve the DMP, Bianco, Mingozzi, and Ricciardelli (1993) investigated the mapping function $g ( S ) =$ S containing all states $( k , i ) , \bar { 1 } \leq \bar { k } \leq n , i \in \mathcal { V }$ . In this relaxed space, called k-path relaxation, for each cardinality $k \stackrel { \cdot } { = } | S | .$ , function $f ( g ( S ) , i ) = f ( k , i )$ corresponds to the cost of a least-cost—not necessarily elementary—forward path of graph G of cardinality k that starts from vertex 0 and ends at vertex $i \in \dot { V }$ Functions $f ( k , i )$ can be computed with a DP recursion of complexity $O ( n ^ { 3 } )$ . For each k and $i , f ( k , i )$ provides a valid lower bound on $F ( S , i ) .$ , where $i \in V$ and $S \subseteq V , | S | = k$ . Therefore, a valid lower bound LB1 on $z ^ { * }$ is given by 

$$
L B 1 = \min _ {i \in V} \{F (n, i) + c _ {i 0} ^ {n + 1} \}.
$$

Because the tour, called n-tour, corresponding to lower bound LB1 can contain loops, Bianco, Mingozzi, and Ricciardelli (1993) computed a better lower bound by penalizing, in a Lagrangean fashion, every vertex $i \stackrel { \cdot } { \in } V$ not visited exactly once with a penalty $\lambda _ { i }$ and by solving the Lagrangean dual problem $\mathrm { m a x } _ { \pmb { \lambda } \in \mathbb { R } ^ { n } } \{ L \ ' B 1 ( \pmb { \lambda } ) \}$ 9 with subgradient optimization. 

The k-path relaxation does not, in general, allow any detailed knowledge of the path of cost $f ( k , i )$ so additional conditions to ensure that such a path provides a feasible solution to the original problem cannot easily be imposed. To alleviate this drawback, Baldacci, Mingozzi, and Roberti (2011) introduced the ng-path relaxation. This state-space relaxation partitions the set of all possible k-paths ending at vertex i according to a mapping function that associates with each k-path a subset of the visited vertices depending on the order in which the vertices are visited. The subset of vertices associated with each ng-path is used in the DP recursion to impose partial elementarity. The ng-path relaxation can briefly be described as follows. 

Let $N _ { i } \subseteq V$ be a subset of vertices associated with vertex $i \in V$ such that $N _ { i } \ni i .$ . With a forward path $P = ( 0 = i _ { 0 } , i _ { 1 } , \dots , i _ { l _ { P } - 1 } , i _ { l _ { P } } )$ , we associate a set ${ \Pi } _ { P } \subseteq V$ defined as 

$$
\Pi_ {P} = \left\{i _ {k} \colon i _ {k} \in \bigcap_ {r = k + 1} ^ {l _ {p}} N _ {i _ {r}}, k = 1, \ldots , l _ {P} - 1 \right\} \cup \{i _ {l _ {P}} \}.
$$

A forward ng-path $( N G , k , i )$ is not necessarily an elementary forward path $P = ( 0 , i _ { 1 } , \ldots , i _ { k - 1 } , i _ { k } { \overset { \cdot } { = } } i )$ that traverses k arcs, ends at vertex $i \in V ,$ and such that $N G = \Pi _ { P } ,$ and $i \notin \Pi _ { P ^ { \prime } } ,$ where P<sup>0</sup> is the path $P ^ { \prime } =$ $( 0 , i _ { 1 } , \ldots , i _ { k - 1 } )$ obtained from path P by removing the last arc $( i _ { k - 1 } , i _ { k } )$ and $P ^ { \prime }$ is a forward ng-path. We define ng-tour as a circuit obtained by adding, to an ng-path $( N G , n , i )$ , arc $( i , 0 ) ;$ the cost of an ng-tour is equal to the cost of ng-path $( N G , n , i )$ plus $c _ { i 0 } ^ { n + 1 }$ Notice that any DMP solution is an ng-tour. 

Let $f ( N G , k , i )$ be the cost of a least-cost forward ng-path $( N G , k , i )$ . The DP recursion for computing functions $f ( N G , k , i )$ is defined on a state-space graph whose vertex set is given by $\mathcal { S } = \{ ( N G , \hat { k } , i ) \colon \breve { i } \in \mathbf { \bar { \boldsymbol { V } } } ,$ $1 \leq k \leq n , N G \subseteq N _ { i } { \mathrm { ~ s . t . ~ } } N _ { i } \ni i \}$ and the immediate predecessors of state $( N G , k , i ) \in \mathcal { S }$ are the states of the set ë $^ { - 1 } ( N G , k , i ) = \{ ( N G ^ { \prime } , k - 1 , j ) \colon ( j , i ) \in A , N G ^ { \prime } \subseteq$ $N _ { j }$ s.t. $N G ^ { \prime } \ni j$ and $N G ^ { \prime } \cap N _ { i } = N G \backslash \{ i \} \backslash$ . The DP recursion for computing functions $f ( N G , k , i )$ , for each state $( N G , k , \hat { i } ) \in \mathcal { S } .$ , is as follows: 

$$
\begin{array}{l} f (N G, k, i) \\ = \min _ {(N G ^ {\prime}, k ^ {\prime}, j) \in \Psi^ {- 1} (N G, k, i)} \{f (N G ^ {\prime}, k ^ {\prime}, j) + c _ {j i} ^ {k} \}, \end{array}\tag{1}
$$

where the initialization $f ( \varnothing , 0 , 0 ) = 0$ is required. 

Therefore, a valid lower bound on the DMP is given by 

$$
L B 2 = \min _ {(N G, n, i) \in \mathscr {S}} \{f (N G, n, i) + c _ {i 0} ^ {n + 1} \}.\tag{2}
$$

Lower bound LB2 strongly depends on the sets $N _ { i } , ~ i \in V$ . Notice that if ${ \cal N } _ { i } = \{ i \} , \hat { i } \in V ,$ then the ngpath relaxation coincides with the k-path relaxation, and lower bound LB2 is equal to lower bound LB1. If $N _ { i } = V , i \in V$ , then LB2 is the optimal DMP solution cost. Whenever $\left| N _ { i } \right| > 1 , i \in V .$ , it is quite easy to show that $f ( N G , k , i ) \geq f ( k , i )$ , for each $( \bar { N } G , k , i ) \check { \mathbf { \Psi } } \in \mathcal { S } .$ , and lower bound LB2 is greater than or equal to lower bound LB1. 

Assuming that the cardinality of set $N _ { i }$ for each vertex $i \in V$ is equal to some value $\Delta ,$ , the complexity for computing lower bound LB2 is $O ( 2 ^ { \Delta } n ^ { 3 } )$ . Therefore, the choice of the sets $N _ { i }$ must be a trade-off between the computing time and the quality of lower bound LB2. The criterion proposed by Baldacci, Mingozzi, and Roberti (2012) to define the sets $N _ { i }$ consists of including, in the set $N _ { i } ,$ the $\Delta ^ { 2 }$ -nearest neighbors to vertex $i ,$ where $\Delta ^ { 2 }$ is a parameter (say, $\Delta ^ { 2 } = \stackrel { \sim } { 1 } 5 )$ 

Notice that the ng-tour corresponding to lower bound LB2 can still contain loops as can occur to the n-tour associated with lower bound LB1. In particular, the loops of an ng-tour depend on the sets $N _ { i }$ as stated in the following proposition. 

Proposition 1. An 4NG1 k1 i5-path $P = ( 0 , i _ { 1 } , \ldots ,$ $i _ { r } , \ldots , i _ { k - 1 } , i _ { k } )$ cannot contain the loop $C = ( i _ { r } , \ldots , i _ { k - 1 } ,$ $i _ { k } = i _ { r } ) \ i f i _ { r } \in N _ { i _ { s } }$ , for each $s = r + 1 , \ldots , k - 1$ 

Proof. Consider the path $P ^ { \prime } = ( 0 , i _ { 1 } , \ldots , i _ { r } ,$ $\dots , i _ { k - 1 } )$ obtained from path P by removing the last vertex $i _ { k } .$ . Because $i _ { r } \in N _ { i _ { s } } ,$ , for each $s = r + 1 .$ $\cdots , k - 1 .$ , then $i _ { r } \in \Pi _ { P ^ { \prime } }$ and $P ^ { \prime }$ corresponds to the an $( N G ^ { \prime } , k - 1 , i _ { k - 1 } )$ -path such that $N G ^ { \prime } \ni i _ { r }$ . Therefore, the state $( N G ^ { \prime } , \dot { k \mathrm { ~ - ~ } } 1 , i _ { k - 1 } ) \notin \Psi ^ { - 1 } ( N G , k , i _ { k } )$ because $N G ^ { \prime } \cap N _ { i _ { k } } \neq N G \backslash \{ i _ { k } = i _ { r } \}$ .  

Proposition 1 suggests a method for computing the sets $N _ { i } , ~ i \in V .$ , that we call Dng-Path relaxation. The method iteratively computes lower bound LB2 by using different sets ${ \dot { N _ { i } } } , i \in { \dot { V } } .$ At some iteration $h ,$ we indicate by $N _ { i } ^ { h } , i \in V$ the sets $N _ { i }$ used, and by $l b ^ { h }$ the lower bound LB2 achieved. We use two parameters $\Delta ^ { 1 }$ and $\Delta ^ { 2 }$ that indicate the initial and maximum cardinality of the sets $N _ { i } ^ { h }$ , respectively. 

Dng-Path Relaxation 

1. Set $h  1 .$ , and initialize the set $N _ { i } ^ { 1 } , i \in V .$ , equal to the ã<sup>1</sup>-nearest neighbors to i with respect to cost matrix $[ d _ { i j } ]$ (we assume $d _ { i i } = 0$ so as to include vertex i in the set $N _ { i } )$ . 

2. Compute functions $f ( N G , k , i )$ and lower bound $l b ^ { h } = L B 2$ (see expressions (1) and (2)). 

3. Identify a subtour $s ^ { h } = ( i _ { r } , i _ { r + 1 } , \ldots , i _ { r + \beta } = i _ { r } )$ of smallest cardinality contained in the ng-tour of cost $l b ^ { h }$ given by expression (2) such that $\vert N _ { i } ^ { h } \vert < \Delta ^ { 2 }$ for each vertex $i \stackrel { - } { \in } \{ i _ { r + 1 } ^ { - } , \ldots , i _ { r + \beta - 1 } \}$ if $i _ { r } \notin N _ { i } ^ { h }$ . If such a subtour does not exist, then stop. 

4. Set $N _ { i } ^ { h + 1 }  N _ { i } ^ { h } \cup \{ i _ { r } \}$ , for each vertex $i \in$ $\{ i _ { r + 1 } , \ldots , i _ { r + \beta - 1 } \} .$ . Set $h  h + 1$ , and return to step 2. 

Notice that the lower bound achieved at iteration h is greater than or equal to the one achieved at the previous iteration $h - \bar { 1 }$ . The Dng-Path relaxation experimentally achieves much better lower bounds than the ones provided by setting the sets $N _ { i }$ as proposed by Baldacci, Mingozzi, and Roberti (2012) using $\Delta ^ { 1 } = \Delta ^ { \top }$ as shown by the following example. 

![](images/3e177ed0e242a49d2e7f67997ef9e62624334c2a2e59ab09fbc162ad9897b63f.jpg)



Figure 1 With the Method of Baldacci, Mingozzi, and Roberti (2012), by Setting $\Delta ^ { 2 } = 6 ,$ a Least-Cost ng-Tour is 401 41 51 31 91 81 71 21 51 31 05 of Cost 13,012


In Figures 1–5, we compare the method of Baldacci, Mingozzi, and Roberti (2012) with the Dng-Path relaxation on a Euclidean instance with 10 vertices, whose optimal solution cost is 13,323. We set $\Delta ^ { 2 } = 6 .$ 

Figure 1 shows that, with the method of Baldacci, Mingozzi, and Roberti (2012), each set $N _ { i }$ contains the six-nearest neighbors to vertex $i \in V$ . Lower bound LB2 is 13,012, corresponding to the ng-tour 401 41 51 31 91 81 71 21 51 31 05. Notice that vertex 5 can be visited twice because 5 does not belong to the sets $N _ { 9 } ,$ $N _ { 8 } ,$ , and $N _ { 7 }$ . Similarly, vertex 3 is visited twice because 3 does not belong to the set $N _ { 2 }$ 

The execution of the Dng-Path relaxation is illustrated in Figures 2–5: 

• At the first iteration (see Figure 2), by setting $\Delta ^ { 1 } = 4$ , the sets $N _ { i }$ contain the four-nearest neighbors to vertex i. A least-cost tour is $( 0 , 4 , 5 , 3 , 9 .$ 81 71 41 51 31 05 that contains subtour 441 51 31 91 81 71 45 because vertex 4 does not belong to the sets $N _ { 7 } , \ N _ { 8 } ,$ and $N _ { 9 }$ 

![](images/8e39c31fd28772b847adb5bcc1478ef8f4e6d8a502c5f091d426663c4f3c5461.jpg)



Figure 2 First Iteration of the Dng-Path Relaxation Note. A least-cost ng-tour is 401 41 51 31 91 81 71 41 51 31 05 of cost 121191.


![](images/65958af8309def63bee17e551c17631e6faf2e14ce43c98ad73598a849e12861.jpg)



Figure 3 Second Iteration of the Dng-Path Relaxation Note. A least-cost ng-tour is 401 41 51 31 91 81 71 21 41 51 05 of cost 121707.


• At the second iteration (see Figure 3), the sets $N _ { 7 } ,$ $N _ { 8 } ,$ and $N _ { 9 }$ contain vertex 4. A least-cost ng-tour is 401 41 51 31 91 81 71 21 41 51 05 of cost 12,707, where subtour 441 51 31 91 81 71 21 45 is allowed because the set $N _ { 2 }$ does not contain vertex 4. 

• Figure 4 shows the third iteration, where a least-cost ng-tour is 401 41 51 31 91 81 71 21 51 31 05 of cost 13,012. Subtour 451 31 91 81 71 21 55 is made possible because vertex 5 does not belong to the sets $N _ { 2 } , N _ { 7 } , N _ { 8 } ,$ or N . Notice that lower bound LB2 is now the same as achieved with the method of Baldacci, Mingozzi, and Roberti (2012) (see Figure 1), but sets $N _ { i }$ contain much fewer vertices. 

• At the fourth and last iteration (see Figure 5), lb<sup>4</sup> is the optimal solution cost because it corresponds to the ng-tour 401 41 51 31 91 81 71 21 61 11 05 that is elementary. 

The final lower bound achieved by the Dng-Path relaxation can easily be improved by applying Lagrangean relaxation at step 2 as described in Bianco, Mingozzi, and Ricciardelli (1993). Baldacci, Mingozzi, and Roberti (2012) observed that a lower bound of the same quality can efficiently be achieved 

![](images/0f4196a6eca93cb45ac765671ff79251c0d677e88a988b4a8689b6a51f1ee305.jpg)


$$
\begin{array}{r l} & N _ {1} = \{1, 2, 4, 6 \} \\ & N _ {2} = \{2, 4, 7, 8, 9 \} \\ & N _ {3} = \{3, 4, 5, 7 \} \\ & N _ {4} = \{3, 4, 5, 7 \} \\ & N _ {5} = \{3, 4, 5, 7 \} \\ & N _ {6} = \{1, 2, 6, 7 \} \\ & N _ {7} = \{2, 4, 7, 8, 9 \} \\ & N _ {8} = \{2, 4, 7, 8, 9 \} \\ & N _ {9} = \{2, 4, 7, 8, 9 \} \end{array}\tag{⑥
①}
$$

$$
l b ^ {3} = 1 3, 0 1 2
$$


Figure 4 Third Iteration of the Dng-Path Relaxation Note. A least-cost ng-tour is 401 41 51 31 91 81 71 21 51 31 05 of cost 131012.


![](images/809f496493f02f2457a83f353f06c93b31b27577b8e31c05b72ea3bc4568a8a6.jpg)



Figure 5 Last Iteration of the Dng-Path Relaxation Note. The least-cost ng-tour 401 41 51 31 91 81 71 21 61 11 05 is elementary, and 13,323 is the optimal solution cost.


by solving the linear relaxation of a set partitioninglike formulation with exponentially many variables. This is described in the following section. In $\ S 4 ,$ we describe how such a formulation can be used to improve the lower bound yielded by the Dng-Path relaxation. 

## 3. Mathematical Formulation

In this section, we describe a set partitioning-like formulation of the DMP with an exponential number of variables, each corresponding to an ng-tour, whose linear relaxation provides tight lower bounds to the problem and can efficiently be solved by column generation. 

Let $\mathcal { T }$ be the index set of all ng-tours defined by given sets $N _ { i } , i \in V ,$ and let $c _ { t }$ be the cost of ng-tour $t \in { \mathcal { T } }$ defined as in $\ S 2 .$ . Moreover, let $a _ { i t }$ be an integer coefficient that indicates the number of times ng-tour $t \in { \mathcal { T } }$ visits vertex $i \in V$ 

Notice that any feasible DMP solution (i.e., any Hamiltonian circuit of graph G) is an ng-tour and belongs to the set T, but the set $\mathcal { T }$ also comprises nonelementary circuits composed of n + 1 arcs. 

The DMP can be formulated as follows: 

$$
(F) \quad z ^ {*} = \min \sum_ {t \in \mathcal {T}} c _ {t} x _ {t}\tag{3}
$$

$$
\mathrm{s.t.} \sum_ {t \in \mathcal {T}} a _ {i t} x _ {t} = 1 i \in V,\tag{4}
$$

$$
\sum_ {t \in \mathcal {T}} x _ {t} = 1,\tag{5}
$$

$$
x _ {t} \in \{0, 1 \} t \in \mathcal {T}.\tag{6}
$$

The objective function (3) asks for minimizing the cost of the selected ng-tour. Constraints (4) force that each vertex $i \in V$ is visited exactly once, whereas constraint (5) forces to choose exactly an ng-tour. Constraints (6) impose integrality on the variables. Because we define formulation (3)–(6) on a set $\mathcal { T }$ of ng-tours, each one visiting exactly n vertices, constraint (5) is redundant, but it would not be redundant if such a feature were not imposed on the tours of the set $\mathcal { T }$ 

In the following, we indicate with LF the linear relaxation of problem $F \ ( { \mathrm { i . e . } }$ , problem obtained from F by replacing constraints (6) with constraints $0 \leq x _ { t } \leq 1 .$ $t \in \mathcal { T } \bar { ) }$ and with $\mathbf { u } = \{ u _ { 0 } , u _ { 1 } , \ldots , u _ { n } \}$ the vector of dual variables of problem $L F ,$ where variable $u _ { i } \in \mathbb { R }$ is associated with constraint (4) of vertex $i \in V$ and variable $u _ { 0 } \in \mathbb { R }$ with constraint (5). 

Notice that problem F could be directly defined on a set $\mathcal { T }$ containing feasible DMP solutions only. Unfortunately, in this case, computing a lower bound to the DMP by solving problem LF would ask to apply a column generation method where the pricing problem is the DMP itself. On the other hand, if the set T is defined as before, problem $L F$ can consistently be solved through column generation because the pricing problem can efficiently be addressed with DP. 

## 4. A Lower Bound Based on Dng-Path Relaxation and Column Generation Relaxation and Column Generation

In this section, we describe a new bounding procedure for computing lower bounds to the DMP that combines the Dng-Path relaxation described in §2 with a lower bound, to compute at step 2, that uses column generation for solving problem LF described in $\ S 3 .$ 

To describe the bounding procedure, we need some further notation. At iteration $h ,$ the set of ng-tours defined by the sets $N _ { i } ^ { h } , ~ i \in V ,$ is indicated with ${ \mathcal { T } } ^ { h }$ Problem $\dot { L } F$ obtained by replacing the set $\mathcal { T }$ with the set ${ \mathcal { T } } ^ { h }$ is indicated with $L \hat { F } ^ { h }$ . The lower bound computed at iteration h is $l b ^ { h }$ , and the corresponding nearoptimal $L F ^ { h }$ dual solution is $\mathbf { u } ^ { h }$ 

The bounding procedure starts with some initial sets $N _ { i } ^ { 1 }$ and performs a number of macroiterations until some stopping criterion is met. At iteration $h ,$ a near-optimal $\setminus \boldsymbol { F } ^ { h }$ dual solution $\mathbf { u } ^ { h }$ of cost $l b ^ { h }$ is computed by a column generation algorithm, where the restricted master problem, $\widehat { L F } ^ { h }$ , corresponds to problem $L F ^ { h }$ where the set of columns ${ \mathcal { T } } ^ { h }$ is replaced by a small subset of columns ${ \hat { \mathcal { T } } } ^ { h } \subseteq { \mathcal { T } } ^ { h }$ . Problem $\widehat { L F } ^ { h }$ is solved with a dual-ascent heuristic, and the pricing problem with a $\mathrm { D P }$ recursion. At the end of each iteration, a subtour contained in the ng-tours of the set ${ \hat { \mathcal { T } } } ^ { h }$ is chosen, and the sets $N _ { i } ^ { h + 1 }$ are defined to eliminate such a subtour. Each set $\dot { N } _ { i } ^ { h + 1 }$ is obtained from the set $N _ { i } ^ { h }$ by adding at most a customer if this is needed to eliminate the identified subtours as indicated by Proposition 1. 

The bounding procedure Dng-Path can be summarized as follows. We indicate with $l b ^ { * }$ and $\mathbf { u } ^ { * }$ the best lower bound achieved and the corresponding dual solution, respectively. 

Dng-Path Relaxation for the DMP: 

1. Set $h  1 , l b ^ { * }  \bar { 0 } _ { \cdot }$ , and $\mathbf { u ^ { * } }  \mathbf { 0 }$ . Initialize the sets $N _ { i } ^ { 1 } , i \in V ,$ , and the set of columns ${ \hat { \mathcal { I } } } ^ { 1 }$ of the restricted master problem ${ \widehat { L F } } ^ { 1 }$ 

2. Compute a feasible $L F ^ { h }$ dual solution $\mathbf { u } ^ { h }$ of cost $l b ^ { h }$ by column generation. If $l b ^ { h } > l b ^ { * }$ , then set $l b ^ { * } $ $l b ^ { h }$ and $\mathbf { u } ^ { * }  \mathbf { u } ^ { h }$ 

3. Identify a subtour that can be contained in the ng-tours of the set ${ \hat { \mathcal { T } } } ^ { h }$ . If the stopping criterion is met, stop. 

4. Define the sets $N _ { i } ^ { h + 1 }$ , and initialize the set of columns $\hat { \mathcal { T } } ^ { h + 1 }$ of the restricted master problem $\widehat { L F } ^ { h + 1 }$ Set $h  h + 1$ . Return to step 2. 

In the following sections, the single components of the bounding procedure are described in detail. 

## 4.1. Step 1 1

The sets $N _ { i } ^ { 1 } , i \in V .$ , are initialized with the $\Delta ^ { 1 }$ -nearest neighbors (according to costs $[ d _ { i j } ] )$ of vertex i. Therefore, the set $N _ { i } ^ { 1 } , i \in \bar { V } .$ , is such that conditions $| N _ { i } ^ { 1 } | =$ $\Delta ^ { 1 }$ and max $\begin{array} { r } { { \bf \Phi } _ { j \in N _ { i } ^ { 1 } } \{ d _ { i j } \} \le \operatorname* { m i n } _ { j \in V \backslash N _ { i } ^ { 1 } } \{ d _ { i j } \} } \end{array}$ hold, where we assume $d _ { i i } = \stackrel { \cdot } { 0 } , \stackrel { \cdot } { i } \in \stackrel { \cdot } { V }$ to impose $i \in N _ { i } ,$ for each $i \in V$ 

The restricted master problem ${ \widehat { L F } } ^ { 1 }$ is initialized by simply adding a feasible DMP solution to the set of columns ${ \hat { \mathcal { I } } } ^ { 1 }$ . Such a feasible solution can be found by running one of the heuristic algorithms proposed in the literature. We implemented the heuristic proposed by Silva et al. (2012), which is a metaheuristic based on a greedy randomized approach for constructing an initial solution and iterated variable neighborhood descent with random neighborhood ordering for improving the solution. On all instances used in the computational experiments provided in $\ S 7 ,$ this algorithm systematically yields optimal solutions (or solutions very close to the optimal ones) in a few seconds of computing time. 

## 4.2. Step 2

At step 2 of Dng-Path, a feasible $L F ^ { h }$ dual solution $\boldsymbol { \mathbf { u } } ^ { h }$ of cost $l b ^ { h }$ must be found. We propose a column generation algorithm that heuristically solves the restricted master problem $\widehat { L F } ^ { h }$ with a dual-ascent procedure and generates columns with a DP recursion. Details on the two aspects are provided in the following §4.2.1 and 4.2.2, respectively. 

4.2.1. Solving the Restricted Master Problem. Instead of solving the restricted problem $\widehat { L F } ^ { h }$ using the simplex, we use the dual-ascent heuristic for the set-partitioning problem proposed by Baldacci, Mingozzi, and Roberti (2011). In our computational experience, this heuristic has shown to be at least $2 { - } \hat { 3 }$ times faster, on average, than the simplex algorithm. The main reasons are the oscillation of the dual variables from one iteration to the next and the degeneracy that characterizes simplex-based column generation algorithms, which usually takes hundreds of iterations to converge to the desidered lower bound. In most simplex-based column generation algorithms (see, for example, Abeledo et al. 2013), special stabilization techniques are necessary to alleviate these drawbacks. The dual-ascent heuristic is based on the following result (for all the details, the reader is referred to Baldacci, Mingozzi, and Roberti 2011). 

Let $\boldsymbol { \mathsf { \lambda } } = ( \lambda _ { 0 } , \lambda _ { 1 } , \ldots , \lambda _ { n } )$ be a vector of $n + 1$ penalties, where penalties $\lambda _ { i } \in \mathbb { R } , i \in V .$ , are associated with constraints (4) and penalty $\lambda _ { 0 } \in$  with constraint (5). A feasible $\widehat { L F } ^ { h }$ dual solution u $\in \mathbb { R } ^ { n + 1 }$ of cost $l b ^ { h } ( { \pmb \lambda } ) =$ $u _ { 0 } + \textstyle \sum _ { i \in V } u _ { i }$ can be obtained as follows: 

$$
\begin{array}{l} u _ {0} = \lambda_ {0} \quad \text {and} \\ u _ {i} = \lambda_ {i} + \frac {1}{n} \cdot \min _ {t \in \mathcal {F} ^ {h}: a _ {i t} \geq 1} \bigg \{c _ {t} - \lambda_ {0} - \sum_ {i \in V} a _ {i k} \lambda_ {i} \bigg \}, \\ i \in V. \end{array}\tag{7}
$$

To find a near-optimal $\widehat { L F } ^ { h }$ dual solution uˆ of cost $l b ^ { h } ( \hat { { \bf \Phi } } )$ , corresponding to penalty vector $\hat { \lambda } ,$ an a priori defined number Maxit1 of subgradient iterations is performed to modify the penalty vector Ë. The dual solution uˆ corresponds to the one giving the highest value $l b ^ { h } ( \hat { { \bf \Phi } } )$ over the Maxit1 iterations. 

The penalty vector Ë is modified, from an iteration to the following one, according to the observation that a valid subgradient of function $l b ^ { h } ( { \pmb \Lambda } )$ at point Ë can be computed by associating with the current vector u a not necessarily feasible $\widehat { L F } ^ { h }$ solution x, such that $\begin{array} { r } { l b ^ { h } ( \widehat { \mathbf { \widehat { A } } } ) = \sum _ { t \in \widehat { \mathcal { T } } ^ { h } } c _ { t } \overline { { x } } _ { t } , } \end{array}$ defined as follows. Let $t ( i ) \in \hat { \mathcal { T } } ^ { h } ,$ $i \in V ,$ , be the index of the tour producing u in expressions (7). Define variables $\xi _ { t } ^ { i } \in \mathsf { \bar { \{ 0 , 1 \} } } , t \in \mathsf { \bar { \mathcal { T } } } ^ { h } , i \in V ,$ and set for each $i \in V , \xi _ { t ( i ) } ^ { i } = 1$ and $\xi _ { t } ^ { i } = 0 , t \in \hat { \mathcal { T } } ^ { h } \backslash \{ t ( i ) \}$ . The solution x is computed as $\begin{array} { r } { x _ { t } = \sum _ { i \in V } a _ { i t } \xi _ { t } ^ { i } / n , t \in \hat { \mathcal { T } } ^ { h } } \end{array}$ . Let $\alpha _ { i } , i \in V ,$ and $\alpha _ { 0 }$ denote the values of the left-hand side of constraints (4) and (5) with respect to solution $\mathbf { x , }$ respectively. The values of $\alpha _ { i } , i \in { \bar { V } } ,$ and $\alpha _ { 0 }$ are used to update the penalty vector Ë by means of the usual subgradient expressions. 

This method provides a near-optimal dual solution $\hat { \mathbf { u } } ,$ of cost $l \dot { b } ^ { h } ( \hat { { \mathbf { \lambda } } } )$ , of the restricted master problem $\widehat { L F } ^ { h }$ . To determine if uˆ is a feasible dual solution of problem $L F ^ { h }$ , the existence of columns of negative reduced cost, with respect to $\hat { \mathbf { u } } ,$ is checked by solving the pricing problem as described in the following section. We indicate by xˆ the solution x computed with respect to uˆ as described earlier. 

4.2.2. Solving the Pricing Problem. Given a near-optimal dual solution uˆ , of cost $l b ^ { h } ( \hat { { \bf \Phi } } )$ , of the restricted master problem $\widehat { L F } ^ { h }$ , the pricing problem consists of determining whether negative reducedcost ng-tours of the set ${ \check { \mathcal { T } } } ^ { h }$ exist. In particular, we wish to find an ng-tour of minimum reduced cost. If such a tour exists, then this is added to the set ${ \hat { \mathcal { T } } } ^ { h }$ , and a new iteration of column generation is required to find a feasible dual solution $\mathbf { u } ^ { \top }$ of problem $L F ^ { \hat { h } }$ (see step 2). Otherwise, uˆ is a feasible dual solution of problem $L F ^ { h } ;$ thus, $\mathbf { u } ^ { h }$ is set equal to ${ \hat { \mathbf { u } } } , l b ^ { h }$ equal to $l b ^ { h } ( \hat { { \bf \Phi } } )$ , and the bounding procedure continues with step 3. 

Let $\begin{array} { r } { \hat { c } _ { i j } ^ { k } = c _ { i j } ^ { \check { k } } - \frac { 1 } { 2 } ( \hat { u } _ { i } + \hat { u } _ { j } ) } \end{array}$ be the reduced cost, with respect to uˆ , for traversing arc $( i , j ) \in A$ in position $k , \ \overset { \cdot } { 1 } \leq k \leq n + 1$ . To compute the cost as a least-cost ng-tour with respect to cost matrix $[ \hat { c } _ { i j } ^ { k } ] ,$ , we first compute functions $\bar { f } ( N G , k , i )$ , for each $( \dot { N } G , k , i ) \in \mathcal { S } ,$ , as defined by expression (1) by replacing $c _ { j i } ^ { k }$ with $\hat { c } _ { j i . } ^ { k }$ , and then determine the cost of a least-cost ng-tour $t \in \mathcal { T } ^ { h }$ by expression (2), where $c _ { i 0 } ^ { n + 1 }$ is replaced with $\hat { c } _ { i 0 } ^ { n + 1 }$ 

For more details on ng-tours and a thorough discussion on computational issues, the reader is referred to Baldacci, Mingozzi, and Roberti (2012). 

## 4.3. Step 3

Given the feasible $L F ^ { h }$ dual solution $\mathbf { u } ^ { h } .$ , computed at iteration $h ,$ step 3 identifies a subtour that can be contained in the ng-tours of the set ${ \hat { \mathcal { T } } } ^ { h }$ to improve lower bound $l b ^ { h }$ by restricting the set of ng-tours considered. Based on different computational experiments, we found it convenient to choose the subtour to eliminate, as follows. 

First, we identify an ng-tour $t ^ { h } \in \hat { \mathcal { I } } ^ { h }$ having the highest “primal” value $\hat { x }$ as defined in §4.2.1 with respect to the dual solution uˆ $( = \mathbf { u } ^ { h } )$ computed at step $2 \ ( \mathrm { i . e . , \ } t ^ { h } = \arg \operatorname* { m a x } _ { t \in \hat { \mathcal { T } } ^ { h } } \{ \hat { x } _ { t } \} )$ 

Then, we detect which subtours (if any) contained in the ng-tour $t ^ { h }$ are eligible for elimination; that is, for each subtour $( i _ { r } , i _ { r + 1 } , \ldots , i _ { r + \beta } = i _ { r } )$ of ng-tour $t ^ { h } ,$ we check if each set $N _ { i } , i \in \{ i _ { r + 1 } , \cdot \dots , i _ { r + \beta - 1 } \} ,$ such that $i _ { r } \notin N _ { i }$ satisfies condition $\left| N _ { i } \right| < \Delta ^ { 2 } .$ , where $\Delta ^ { 2 }$ is the parameter imposing a maximum cardinality on the sets $N _ { i } .$ 

Finally, the subtour to eliminate, $s ^ { h } = ( i _ { r } , i _ { r + 1 } , \ldots ,$ ${ \dot { \iota } } _ { r + \beta } = { \dot { \iota } } _ { r } \dot { ) }$ , is chosen among the eligible subtours previously detected as the one of minimum cardinality. 

The bounding procedure stops whenever no eligible subtours are identified. This may happen if the ng-tour $t ^ { h }$ is either Hamiltonian or none of its subtours can be eliminated because of the maximum cardinality imposed on the sets $N _ { i } ^ { h }$ by parameter $\Delta ^ { 2 }$ 

## 4.4. Step 4

At iteration $h ,$ the definition of the sets $N _ { i } ^ { h + 1 }$ for the following iteration is made in such a way that subtour $s ^ { h } = ( i _ { r } , \breve { i } _ { r + 1 } , \ldots , i _ { r + \beta } = i _ { r } )$ cannot be part of any ngtour of the $\sec { \hat { \mathcal { T } } } h + 1$ . This is achieved by setting ${ \bar { N } } _ { i } ^ { h + 1 } =$ $N _ { i } ^ { h } \cup \{ i _ { r } \}$ for each vertex $i \in \{ i _ { k + 1 } , \dots , i _ { k + \beta - 1 } \}$ 

The initial set of columns $\hat { \mathcal { T } } ^ { h + 1 }$ of the restricted master problem $\widehat { L F } ^ { h + 1 }$ is obtained from the set of columns ${ \hat { \mathcal { T } } } ^ { h }$ by removing all ng-tours containing the subtour $s ^ { h }$ identified at step 3. This means that the set $\hat { \mathcal { T } } ^ { h + 1 }$ is initialized as $\hat { \mathcal { T } } ^ { h + 1 } = \mathcal { T } ^ { h + 1 } \cap \hat { \mathcal { T } } ^ { h }$ 

## 5. An Exact Method for the DMP

In this section, we describe an exact method for solving the DMP. The method is a simple DP recursion that makes use of lower bound $l b ^ { * }$ , computed with the Dng-Path relaxation, and its corresponding dual solution $\mathbf { u } ^ { * }$ to limit the state-space graph. 

Given the LF dual solution $\mathbf { u } ^ { * }$ of cost $l b ^ { * }$ and the reduced cost $c _ { i j } ^ { * k } = c _ { i j } ^ { k } - { \textstyle \frac { 1 } { 2 } } ( u _ { i } ^ { * } + u _ { j } ^ { * } )$ for traversing arc $( i , j ) \in A$ in position $\bar { 1 } \leq \bar { k } \leq n + 1 ,$ , the optimal solution cost $z ^ { * }$ of the DMP can be computed as 

$$
z ^ {*} = l b ^ {*} + \min _ {i \in V} \{F ^ {*} (V, i) + c _ {i 0} ^ {* n + 1} \},\tag{8}
$$

where $F ^ { * } ( V , i )$ is the reduced cost of a least-cost elementary forward path that starts from vertex $0 ,$ visits all vertices of the set $V ,$ , and ends at vertex $i \in V .$ Let $\mathcal { W }$ be the set defined as ${ \mathcal { W } } = \{ ( S , i ) \colon S \subseteq V , i \in V \}$ Function $F ^ { * } ( S , i )$ , for each $( S , i ) \in \mathcal { W }$ , can be computed with the following DP recursion: 

$$
\begin{array}{l} F ^ {*} (S, i) \\ = \min _ {(S ^ {\prime}, j) \in \mathscr {W}: | S ^ {\prime} | = | S | - 1, i \notin S ^ {\prime}, (j, i) \in A} \{F ^ {*} (S ^ {\prime}, j) + c _ {j i} ^ {* | S |} \}, \end{array}\tag{9}
$$

where the initialization ${ \cal F } ^ { * } ( \emptyset , 0 ) = 0 ,$ , and ${ \cal F } ^ { * } ( \emptyset , i ) = \infty ,$ $i \in V ,$ is required. 

Because the size of the set $\mathcal { W }$ is exponential in $n ,$ strong rules must be applied to limit the number of functions $F ^ { * } ( S , i )$ to compute, so that as many paths as possible corresponding to unpromising functions $F ^ { * } ( \bar { S } , i )$ are ignored. 

Let us define a backward path $B = ( i _ { l _ { B } } , i _ { l _ { B } - 1 } , \ldots ,$ $i _ { 1 } , i _ { 0 } = 0 )$ as a path in graph G that starts from vertex $i \in V .$ , traverses $l _ { B }$ arcs $( l _ { B } \leq n )$ , and ends at vertex 0. With each backward path $B ,$ we associate a set $\Pi _ { B } \subseteq V$ defined as $\begin{array} { r } { \Pi _ { B } = \{ i _ { k } \colon i _ { k } \in \bigcap _ { r = k + 1 } ^ { l _ { B } } N _ { i _ { r } } , k = 1 , \ldots , } \end{array}$ $l _ { B } - 1 \} \cup \{ i _ { l _ { B } } \}$ . Like forward ng-paths, a backward ng-path 4NG1 k1 i5 is not necessarily an elementary backward path $B = ( i = i _ { k } , i _ { k - 1 } , \ldots , i _ { 1 } , i _ { 0 } = 0 )$ that starts from vertex $i \in V$ , traverses k arcs, and such that $N G = \Pi _ { B } ,$ and $i \notin \Pi _ { B ^ { \prime } }$ , where $B ^ { \prime }$ is the path $B ^ { \prime } = ( i _ { k - 1 } , \dots , i _ { 1 } , i _ { 0 } = 0 )$ and is a backward ng-path. 

With each backward ng-path B, let us associate the reduced cost $c ^ { * } ( B )$ , with respect to 6c<sup>∗</sup>7, defined as $\begin{array} { r } { c ^ { * } ( B ) = \sum _ { k = 1 } ^ { l _ { B } } c _ { i _ { k } i _ { k - 1 } } ^ { * n + 2 - k } } \end{array}$ . Let $\begin{array} { r } { \mathcal { S } = \{ ( N G , k , i ) \colon i \in V , 1 \leq } \end{array}$ $k \leq n , \ N G \subseteq \mathring { N } _ { i } ^ { \sim } N _ { i } \ni i \}$ (as defined in $\ S 2 ) ,$ and let $f ^ { - 1 } ( N G , k , i ) , ~ ( \dot { N } G , k , i ) \in \mathcal { S } ,$ , be the cost of a leastcost backward ng-path $( N G , k , i )$ with respect to the reduced cost matrix $[ c _ { i j } ^ { * k } ]$ . Functions $f ^ { - 1 } ( N G , k , i )$ can be computed by adapting DP recursion (1). 

A valid lower bound lb4S1 i5 (see Baldacci, Mingozzi, and Roberti 2012) to the reduced cost, with respect to 6c<sup>∗</sup>7, of any tour that can be generated by propagating an elementary forward path $P = ( S , i )$ ${ \bar { ( } } S , { \bar { i } } ) \in { \mathcal { W } }$ , is given by 

$$
l b (S, i) = F ^ {*} (S, i) + \min _ {N G \subseteq N _ {i}, N G \cap S = \{i \}} \left\{f ^ {- 1} (N G, n - | S | + 1, i) \right\}.
$$

The following rule can be applied to eliminate elementary forward paths that, if propagated, cannot lead to any optimal DMP solution. 

Fathoming Rule 1. Let $z _ { U B }$ be an upper bound to the optimal solution cost of the DMP. Any elementary forward path $P = ( S , i )$ such that $l b ^ { * } + l b ( S , i ) \geq z _ { U B }$ cannot lead to any optimal DMP solution of cost smaller than $z _ { U B }$ 

Proof. See Baldacci, Mingozzi, and Roberti (2011).  

The exact method we propose computes expression (8) by DP recursion (9) and by using, along with standard dominance rules, Fathoming Rule 1 to limit the state-space graph, where upper bound $z _ { U B }$ corresponds to the upper bound computed at step 1 of the Dng-Path bounding procedure. 

## 6. Arc Reduction

Most of the computing time spent by Dng-Path bounding procedure is taken to solve the pricing problem at step $2 \ ( \mathrm { i . e . } ,$ to compute expression (1)). In this section, we describe a procedure (hereafter called ArcRed) for speeding up the computation of (1) by limiting the cardinality of the sets $\Psi ^ { - 1 } ( N G , k , i )$ based on determining whether arc $( i , j ) \in A$ can be traversed in position $k$ in any optimal DMP solution. Procedure ArcRed is called in between steps 2 and 3 of Dng-Path bounding procedure every $\Delta ^ { A \acute { R } }$ iterations, where $\Delta ^ { A R }$ is a parameter. 

Given the $L F ^ { h }$ dual solution ${ \bf { u } } ^ { h } { \bf { \Sigma } } ( = \hat { \bf { u } } )$ , we define the reduced cost $\hat { c } _ { i j } ^ { k }$ for traversing arc $( i , j ) \in A ,$ in position $k , \ 1 { \leq } k { \leq } n { + } 1$ , as $\begin{array} { r } { \hat { c } _ { i j } ^ { k } { = } c _ { i j } ^ { k } { - } \frac { 1 } { 2 } ( \hat { u } _ { i } { + } \hat { u } _ { j } ) } \end{array}$ . Let $\begin{array} { r } { \hat { c } ( P ) = \sum _ { k = 1 } ^ { l _ { P } } \hat { c } _ { i _ { k - 1 } i _ { k } } ^ { k } } \end{array}$ and $\begin{array} { r } { { \hat { c } } ( B ) = \sum _ { k = 1 } ^ { l _ { B } } { \hat { c } } _ { i _ { k } i _ { k - 1 } } ^ { n + 2 - k } } \end{array}$ be the reduced costs of any forward path P and backward path $B ,$ respectively. 

As defined in §§2 and 5, let $f ( N G , k , i )$ and $f ^ { - 1 } ( N G , k , i )$ be the reduced cost of a least-cost forward and backward ng-path $( N G , k , i )$ , respectively, that can be computed with recursion (1). 

Let $\Theta _ { f } ( k , i )$ be the reduced cost, with respect to uˆ , of a minimum-cost forward ng-path that ends at vertex $i \in V$ and traverses k arcs, $1 \leq k \leq n ,$ computed as 

$$
\Theta_ {f} (k, i) = \min _ {N G \subseteq N _ {i}: N G \ni i} f (N G, k, i).
$$

Similarly, let $\Theta _ { b } ( k , i )$ be the reduced cost, with respect to $\hat { \mathbf { u } } ,$ of a minimum-cost backward ng-path that starts from vertex i ∈ V and traverses k arcs, $1 \leq$ $k \leq n ,$ computed as 

$$
\Theta_ {b} (k, i) = \min _ {N G \subseteq N _ {i}: N G \ni i} f ^ {- 1} (N G, k, i).
$$

A valid lower bound $\widehat { l b } ( i , j , k )$ on the reduced cost, with respect to 6cˆ7, of any DMP solution that traverses arc $( i , j ) \in A , i , j \neq 0 .$ , in position k, $2 \leq k \leq n ,$ , can be computed as follows: 

$$
\widehat {l b} (i, j, k) = \Theta_ {f} (k - 1, i) + \hat {c} _ {i j} ^ {k} + \Theta_ {b} (n + 1 - k, j).
$$

As a consequence, if at iteration h of the Dng-Path bounding procedure, the following condition 

$$
l b ^ {h} + \widehat {l b} (i, j, k) \geq z _ {U B},\tag{10}
$$

where $z _ { U B }$ is the upper bound to the DMP computed at step 1 of Dng-Path, holds for some $( i , j ) \in A _ { \cdot }$ ${ \bar { 2 } } \leq k \leq n ,$ we can conclude that arc $( i , j )$ cannot be traversed in position k in any optimal DMP solution of cost less than $z _ { U B } .$ 

Procedure ArcRed tests condition (10) for each arc $( i , j ) \in A$ and each position $2 \leq k \leq n$ and states that all those couples arc/position that satisfy such a condition are not considered when computing expression (1) from iteration h+1 on. 

## 7. Computational Results

This section reports on the computational performance of the exact algorithm (hereafter called RM) 

presented in §5 and the Dng-Path bounding procedure presented in §4. All algorithms were implemented in C and compiled with Visual Studio 2010 64-bit. The runs were conducted on a single core of an Intel Xeon X7350@2.93 GHz server equipped with 16 GB of RAM running under Windows 2008. 

RM is compared with the branch-and-cut-and-price of Abeledo et al. (2013) (hereafter called AFPU), who conducted their experiments on a single core of an Intel i5 CPU M430@2.27 GHz machine with 8 GB of RAM running under a 64-bit version of the Linux OS. 

Table 1 compares the performance of AFPU and RM on the 22 instances from the TSPLIB (http:// comopt.ifi.uni-heidelberg.de/software/TSPLIB95/) used in Abeledo et al. (2013). On these 22 instances, RM was run with the following parameter setting: $M a x i t 1 { = } 1 5 0 , \Delta ^ { 1 } { = } 6 , \Delta ^ { 2 } { = } 1 6 , \Delta ^ { A R } { = } \dot { 1 } 0$ 

Table 1 reports the following data: the instance name (Inst) and the best-known upper bound $( z ^ { \ast } ) ;$ the gap at the root note (gap), the number of remaining arcs (arcs), the number of nodes (nds), and the total computing time $( \mathfrak { t } _ { \mathfrak { t o t } } )$ in seconds of AFPU; for RM, lower bound lb<sup>1</sup> with the corresponding gap (gap<sup>1</sup>), lower bound lb<sup>∗</sup> with the corresponding gap (gap<sup>∗</sup>), the number of iterations of the Dng-Path bounding procedure (h), the maximum cardinality of the sets $\mathbf { \dot { \boldsymbol { N } } } _ { i } ^ { h }$ (N<sup>h</sup>), the arcs left (arcs) after running ArcRed at the last iteration, the computing time in seconds of Dng-Path $( \mathfrak { t } _ { | \mathfrak { b } ^ { * } } )$ , the number of states of the final DP recursion (8) (states), and the total computing time $( \mathfrak { t } _ { \mathfrak { t o t } } )$ of RM. A dash in column states indicates that lower bound lb<sup>∗</sup> corresponds to an optimal DMP solution. The last three rows of Table 1 indicate the average and maximum values over the different columns and the number of instances solved by the compared exact methods. The best-known upper bound $\bar { z ^ { * } }$ always corresponds to the optimal solution value except for instances rat99 and eil101, where the reported upper bounds are taken from the literature and were also computed at step 1 of the Dng-Path bounding procedure. The optimality of upper bound 9761965 of instance kroD100 was proved by RM. A “mo” in column “states” means that the final DP recursion runs out of memory (i.e., requires more than 10<sup>8</sup> states). 


Table 1 Computational Results on 22 Instances from the TSPLIB Used by Abeledo et al. (2013)


<table><tr><td rowspan="2">Inst</td><td rowspan="2"><eq>z^*</eq></td><td colspan="4">AFPU</td><td colspan="10">Proposed method</td></tr><tr><td>gap</td><td>arcs</td><td>nds</td><td><eq>t_{tot}</eq></td><td><eq>lb^1</eq></td><td><eq>gap^1</eq></td><td><eq>lb^*</eq></td><td><eq>gap^*</eq></td><td>h</td><td><eq>|N_i^h|</eq></td><td>arcs</td><td><eq>t_{lb^*}</eq></td><td>states</td><td><eq>t_{tot}</eq></td></tr><tr><td>dantzig42</td><td>12,528</td><td>0.00</td><td>0</td><td>1</td><td>28</td><td>12,465</td><td>0.50</td><td>12,528</td><td>0.00</td><td>8</td><td>8</td><td>351</td><td>5</td><td>—</td><td>5</td></tr><tr><td>swiss42</td><td>22,327</td><td>0.00</td><td>0</td><td>1</td><td>20</td><td>22,121</td><td>0.92</td><td>22,327</td><td>0.00</td><td>3</td><td>7</td><td>354</td><td>3</td><td>—</td><td>3</td></tr><tr><td>att48</td><td>209,320</td><td>0.00</td><td>0</td><td>1</td><td>103</td><td>207,978</td><td>0.64</td><td>209,320</td><td>0.00</td><td>10</td><td>8</td><td>769</td><td>7</td><td>—</td><td>7</td></tr><tr><td>gr48</td><td>102,378</td><td>0.00</td><td>0</td><td>1</td><td>76</td><td>101,071</td><td>1.28</td><td>102,378</td><td>0.00</td><td>37</td><td>15</td><td>1,688</td><td>15</td><td>—</td><td>15</td></tr><tr><td>hk48</td><td>247,926</td><td>0.39</td><td>2 K</td><td>3</td><td>124</td><td>245,266</td><td>1.07</td><td>247,926</td><td>0.00</td><td>27</td><td>15</td><td>1,744</td><td>19</td><td>—</td><td>19</td></tr><tr><td>eil51</td><td>10,178</td><td>0.00</td><td>0</td><td>1</td><td>33</td><td>10,097</td><td>0.80</td><td>10,178</td><td>0.00</td><td>19</td><td>9</td><td>193</td><td>10</td><td>—</td><td>10</td></tr><tr><td>berlin52</td><td>143,721</td><td>0.00</td><td>0</td><td>1</td><td>104</td><td>141,235</td><td>1.73</td><td>143,721</td><td>0.00</td><td>18</td><td>10</td><td>621</td><td>10</td><td>—</td><td>10</td></tr><tr><td>brazil58</td><td>512,361</td><td>0.00</td><td>0</td><td>1</td><td>633</td><td>497,438</td><td>2.91</td><td>512,361</td><td>0.00</td><td>33</td><td>14</td><td>2,301</td><td>36</td><td>—</td><td>36</td></tr><tr><td>st70</td><td>20,557</td><td>0.32</td><td>9 K</td><td>3</td><td>2,895</td><td>20,238</td><td>1.55</td><td>20,557</td><td>0.00</td><td>65</td><td>15</td><td>2,427</td><td>61</td><td>—</td><td>61</td></tr><tr><td>eil76</td><td>17,976</td><td>0.00</td><td>0</td><td>1</td><td>223</td><td>17,866</td><td>0.61</td><td>17,976</td><td>0.00</td><td>40</td><td>10</td><td>633</td><td>91</td><td>—</td><td>91</td></tr><tr><td>pr76</td><td>3,455,242</td><td>1.51</td><td>48 K</td><td>221</td><td>58,045</td><td>3,361,005</td><td>2.73</td><td>3,423,016</td><td>0.93</td><td>131</td><td>16</td><td>35,803</td><td>169</td><td>72,128,848</td><td>223</td></tr><tr><td>gr96</td><td>2,097,170</td><td>1.03</td><td>70 K</td><td>392</td><td>160,250</td><td>2,048,477</td><td>2.32</td><td>2,087,792</td><td>0.45</td><td>112</td><td>16</td><td>42,851</td><td>365</td><td>3,841,734</td><td>369</td></tr><tr><td>rat99</td><td><eq>57,986^b</eq></td><td>1.31</td><td>163 K</td><td>369</td><td>tl</td><td>56,974</td><td>1.75</td><td>57,541</td><td>0.77</td><td>161</td><td>16</td><td>130,405</td><td>540</td><td>mo</td><td>—</td></tr><tr><td>kroA100</td><td>983,128</td><td>0.97</td><td>94 K</td><td>411</td><td>106,336</td><td>965,903</td><td>1.75</td><td>980,428</td><td>0.27</td><td>129</td><td>16</td><td>56,309</td><td>679</td><td>2,248,055</td><td>688</td></tr><tr><td>kroB100</td><td>986,008</td><td>0.10</td><td>15 K</td><td>5</td><td>7,684</td><td>978,933</td><td>0.72</td><td>986,008</td><td>0.00</td><td>76</td><td>12</td><td>2,331</td><td>197</td><td>—</td><td>197</td></tr><tr><td>kroC100</td><td>961,324</td><td>0.66</td><td>63 K</td><td>73</td><td>39,559</td><td>930,206</td><td>3.24</td><td>957,564</td><td>0.39</td><td>115</td><td>16</td><td>62,908</td><td>409</td><td>17,328,582</td><td>428</td></tr><tr><td>kroD100</td><td><eq>976,965^a</eq></td><td>3.75</td><td>402 K</td><td>172</td><td>tl</td><td>944,972</td><td>3.27</td><td>972,814</td><td>0.42</td><td>159</td><td>16</td><td>66,174</td><td>708</td><td>10,395,263</td><td>729</td></tr><tr><td>kroE100</td><td>971,266</td><td>0.84</td><td>69 K</td><td>217</td><td>117,965</td><td>956,458</td><td>1.52</td><td>971,266</td><td>0.00</td><td>106</td><td>16</td><td>5,428</td><td>266</td><td>—</td><td>266</td></tr><tr><td>rd100</td><td>340,047</td><td>0.35</td><td>0</td><td>19</td><td>18,582</td><td>336,041</td><td>1.18</td><td>339,919</td><td>0.04</td><td>132</td><td>16</td><td>11,030</td><td>317</td><td>2,993</td><td>317</td></tr><tr><td>eil101</td><td><eq>27,513^b</eq></td><td>2.00</td><td>267 K</td><td>76</td><td>tl</td><td>26,741</td><td>2.81</td><td>27,235</td><td>1.01</td><td>195</td><td>16</td><td>228,931</td><td>630</td><td>mo</td><td>—</td></tr><tr><td>lin105</td><td>603,910</td><td>0.00</td><td>0</td><td>1</td><td>6,317</td><td>596,071</td><td>1.30</td><td>603,910</td><td>0.00</td><td>43</td><td>11</td><td>545</td><td>154</td><td>—</td><td>154</td></tr><tr><td>pr107</td><td>2,026,626</td><td>0.00</td><td>0</td><td>1</td><td>9,947</td><td>2,000,310</td><td>1.30</td><td>2,026,626</td><td>0.00</td><td>53</td><td>10</td><td>1,737</td><td>246</td><td>—</td><td>246</td></tr><tr><td>Avg</td><td></td><td>0.60</td><td></td><td></td><td>27,838</td><td></td><td>1.63</td><td></td><td>0.19</td><td></td><td></td><td>29,797</td><td>224</td><td></td><td>194</td></tr><tr><td>Max</td><td></td><td>3.75</td><td></td><td></td><td>160,250</td><td></td><td>3.27</td><td></td><td>1.01</td><td></td><td></td><td>228,931</td><td>708</td><td></td><td>729</td></tr><tr><td>Solved</td><td>(22)</td><td>10</td><td></td><td></td><td>19</td><td></td><td></td><td></td><td>14</td><td></td><td></td><td></td><td></td><td></td><td>20</td></tr></table>


<sup>a</sup>Optimality proven by the proposed method. 



<sup>b</sup>Best-known upper bounds—instance is still open. 



Table 2 Computational Results on 18 Instances Used by Bigras, Gamache, and Savard (2008)


<table><tr><td rowspan="2">Inst</td><td rowspan="2"><eq>z^*</eq></td><td colspan="3">AFPU</td><td colspan="10">Proposed method</td></tr><tr><td>gap</td><td>nds</td><td><eq>t_{tot}</eq></td><td><eq>lb^1</eq></td><td><eq>gap^1</eq></td><td><eq>lb^*</eq></td><td><eq>gap^*</eq></td><td>h</td><td><eq>|N_i^h|</eq></td><td>arcs</td><td><eq>t_{lb^*}</eq></td><td>states</td><td><eq>t_{tot}</eq></td></tr><tr><td>gr17</td><td>12,994</td><td>0.00</td><td>1</td><td>2</td><td>10,584</td><td>18.55</td><td>12,994</td><td>0.00</td><td>9</td><td>10</td><td>509</td><td>3</td><td>—</td><td>3</td></tr><tr><td>gr21</td><td>24,345</td><td>0.00</td><td>1</td><td>4</td><td>24,145</td><td>0.82</td><td>24,345</td><td>0.00</td><td>2</td><td>7</td><td>140</td><td>3</td><td>—</td><td>3</td></tr><tr><td>gr24</td><td>13,795</td><td>0.00</td><td>1</td><td>4</td><td>12,245</td><td>11.24</td><td>13,795</td><td>0.00</td><td>3</td><td>7</td><td>360</td><td>3</td><td>—</td><td>3</td></tr><tr><td>bayg29</td><td>22,230</td><td>0.00</td><td>1</td><td>15</td><td>21,892</td><td>1.52</td><td>22,230</td><td>0.00</td><td>26</td><td>10</td><td>419</td><td>5</td><td>—</td><td>5</td></tr><tr><td>bays29</td><td>26,862</td><td>0.00</td><td>1</td><td>7</td><td>26,379</td><td>1.80</td><td>26,862</td><td>0.00</td><td>13</td><td>9</td><td>133</td><td>4</td><td>—</td><td>4</td></tr><tr><td>rbg016a</td><td>744</td><td>0.00</td><td>1</td><td>2</td><td>687</td><td>7.66</td><td>744</td><td>0.00</td><td>2</td><td>7</td><td>466</td><td>3</td><td>—</td><td>3</td></tr><tr><td>rbg031a</td><td>2,476</td><td>0.00</td><td>1</td><td>23</td><td>2,476</td><td>0.00</td><td>2,476</td><td>0.00</td><td>12</td><td>9</td><td>140</td><td>5</td><td>—</td><td>5</td></tr><tr><td>rbg050b</td><td>5,497</td><td>0.22</td><td>61</td><td>2,068</td><td>5,451</td><td>0.84</td><td>5,489</td><td>0.15</td><td>126</td><td>16</td><td>3,911</td><td>95</td><td>511,629</td><td>95</td></tr><tr><td>dTSP40.0</td><td>10,311</td><td>0.82</td><td>13</td><td>670</td><td>10,145</td><td>1.61</td><td>10,297</td><td>0.14</td><td>45</td><td>16</td><td>3,266</td><td>15</td><td>923</td><td>15</td></tr><tr><td>dTSP40.1</td><td>9,807</td><td>0.00</td><td>1</td><td>82</td><td>9,800</td><td>0.07</td><td>9,807</td><td>0.00</td><td>5</td><td>10</td><td>421</td><td>5</td><td>—</td><td>5</td></tr><tr><td>dTSP40.2</td><td>9,525</td><td>0.00</td><td>1</td><td>75</td><td>9,303</td><td>2.33</td><td>9,525</td><td>0.00</td><td>22</td><td>12</td><td>232</td><td>7</td><td>—</td><td>7</td></tr><tr><td>dTSP40.3</td><td>9,156</td><td>0.00</td><td>1</td><td>36</td><td>9,156</td><td>0.00</td><td>9,156</td><td>0.00</td><td>1</td><td>6</td><td>634</td><td>3</td><td>—</td><td>3</td></tr><tr><td>dTSP40.4</td><td>9,079</td><td>0.00</td><td>1</td><td>31</td><td>8,376</td><td>7.74</td><td>9,079</td><td>0.00</td><td>10</td><td>9</td><td>715</td><td>5</td><td>—</td><td>5</td></tr><tr><td>dTSP50.0</td><td>12,680</td><td>0.00</td><td>1</td><td>61</td><td>12,653</td><td>0.21</td><td>12,680</td><td>0.00</td><td>4</td><td>8</td><td>404</td><td>6</td><td>—</td><td>6</td></tr><tr><td>dTSP50.1</td><td>12,853</td><td>0.00</td><td>1</td><td>275</td><td>12,716</td><td>1.07</td><td>12,853</td><td>0.00</td><td>47</td><td>14</td><td>1,175</td><td>19</td><td>—</td><td>19</td></tr><tr><td>dTSP50.2</td><td>12,357</td><td>0.00</td><td>1</td><td>78</td><td>12,349</td><td>0.06</td><td>12,357</td><td>0.00</td><td>2</td><td>7</td><td>210</td><td>4</td><td>—</td><td>4</td></tr><tr><td>dTSP50.3</td><td>12,722</td><td>0.00</td><td>1</td><td>138</td><td>12,625</td><td>0.76</td><td>12,722</td><td>0.00</td><td>16</td><td>8</td><td>583</td><td>11</td><td>—</td><td>11</td></tr><tr><td>dTSP50.4</td><td>13,289</td><td>0.00</td><td>1</td><td>819</td><td>13,065</td><td>1.69</td><td>13,289</td><td>0.00</td><td>31</td><td>10</td><td>1,144</td><td>13</td><td>—</td><td>13</td></tr><tr><td>Avg</td><td></td><td>0.06</td><td></td><td>244</td><td></td><td>3.22</td><td></td><td>0.02</td><td></td><td></td><td>826</td><td>12</td><td></td><td>12</td></tr><tr><td>Max</td><td></td><td>0.82</td><td></td><td>2,068</td><td></td><td>18.55</td><td></td><td>0.15</td><td></td><td></td><td>3,911</td><td>95</td><td></td><td>95</td></tr><tr><td>Solved</td><td>(18)</td><td>16</td><td></td><td>18</td><td></td><td></td><td></td><td>16</td><td></td><td></td><td></td><td></td><td></td><td>18</td></tr></table>

Table 1 shows that RM was able to solve 20 out of 22 instances, one more than AFPU, and is significantly faster than AFPU. Even though the lower bounds computed on the two open instances (rat99 and eil101) are good, they are not tight enough to close the gap with the final DP recursion. We also tried to run Dng-Path with parameter $\Delta ^ { 2 }$ equal to $^ { 2 6 , }$ but the achieved lower bounds, 57,682 (99.48%) and 27,271 (99.12%), were still too weak to close the instances. On these two instances, a more sophisticated exact method is necessary. Table 1 also shows that the lower bounds provided by Dng-Path are, on average, 0.19% from optimality and are considerably better than the lower bounds at the root node of AFPU. Of the 20 instances solved to optimality, 14 were already solved by Dng-Path with no need to resort to the final DP recursion (8). 

Table 2 reports the computational performance of AFPU and RM on the 18 instances used by Bigras, Gamache, and Savard (2008). Columns are the same as in Table 1 except for column arcs for AFPU that are not reported in Abeledo et al. (2013). The parameter setting of RM was the same used on the 22 instances of Table 1. Table 2 shows that all 18 instances were closed by both methods, but RM is significantly faster. 

In Table 3, the computational results of RM on 11 large instances from the TSPLIB are reported, with n ranging from 120 to 152. The parameter setting used was Maxit1=150, ã<sup>1</sup> =6, ã<sup>2</sup> =23, $\Delta ^ { A R } = 1 0 .$ . The best-known upper bounds reported in column $z ^ { * }$ are marked with an asterisk if they were proven to be optimal and are marked with a circle if they were computed at step 1 of the Dng-Path bounding procedure and/or were obtained by running the heuristic of Silva et al. (2012) (Subramanian 2012). Four instances were solved to optimality by RM. The average gap left by Dng-Path is 0.67%, with a maximum gap of 2.63% on instance pr152. Table 3 also shows that both the number of iterations and the average computing time per iteration are higher with respect to those of Table 1. Nonetheless, the bottleneck of the algorithm is represented by the DP recursion used to close the final gap; on difficult instances, such as those of Table $^ { 3 , }$ a branch-and-price algorithm would likely perform better than the proposed simple DP recursion. 


Table 3 Computational Results on 11 Large Instances from the TSPLIB


<table><tr><td rowspan="2">Inst</td><td rowspan="2"><eq>z^*</eq></td><td colspan="10">Proposed method</td></tr><tr><td><eq>lb^1</eq></td><td><eq>gap^1</eq></td><td><eq>lb^*</eq></td><td><eq>gap^*</eq></td><td>h</td><td><eq>|N_i^h|</eq></td><td>arcs</td><td><eq>t_{lb^*}</eq></td><td>states</td><td><eq>t_{tot}</eq></td></tr><tr><td>gr120</td><td><eq>363,454^b</eq></td><td>351,822</td><td>3.20</td><td>360,460</td><td>0.82</td><td>418</td><td>23</td><td>424,105</td><td>4,685</td><td>mo</td><td>—</td></tr><tr><td>pr124</td><td><eq>3,154,346^a</eq></td><td>2,872,305</td><td>8.94</td><td>3,154,346</td><td>0.00</td><td>276</td><td>22</td><td>110,606</td><td>14,080</td><td>—</td><td>14,080</td></tr><tr><td>bier127</td><td><eq>4,545,005^a</eq></td><td>4,484,691</td><td>1.33</td><td>4,545,005</td><td>0.00</td><td>93</td><td>11</td><td>296,481</td><td>723</td><td>—</td><td>723</td></tr><tr><td>ch130</td><td><eq>349,874^b</eq></td><td>340,236</td><td>2.75</td><td>348,015</td><td>0.53</td><td>336</td><td>23</td><td>231,052</td><td>2,385</td><td>mo</td><td>—</td></tr><tr><td>pr136</td><td><eq>6,199,268^b</eq></td><td>5,865,264</td><td>5.39</td><td>6,160,253</td><td>0.63</td><td>600</td><td>23</td><td>661,975</td><td>17,190</td><td>mo</td><td>—</td></tr><tr><td>gr137</td><td><eq>4,061,498^b</eq></td><td>3,935,828</td><td>3.09</td><td>4,025,358</td><td>0.89</td><td>363</td><td>23</td><td>335,661</td><td>7,844</td><td>mo</td><td>—</td></tr><tr><td>pr144</td><td><eq>3,846,137^a</eq></td><td>3,482,616</td><td>9.45</td><td>3,841,847</td><td>0.11</td><td>251</td><td>23</td><td>146,447</td><td>8,043</td><td>84,222</td><td>8,061</td></tr><tr><td>ch150</td><td><eq>444,424^a</eq></td><td>437,392</td><td>1.58</td><td>444,118</td><td>0.07</td><td>263</td><td>23</td><td>97,750</td><td>2,585</td><td>281,300</td><td>2,588</td></tr><tr><td>kroA150</td><td><eq>1,831,766^b</eq></td><td>1,791,168</td><td>2.22</td><td>1,818,024</td><td>0.75</td><td>445</td><td>23</td><td>432,024</td><td>5,187</td><td>mo</td><td>—</td></tr><tr><td>kroB150</td><td><eq>1,793,204^b</eq></td><td>1,707,678</td><td>4.77</td><td>1,775,914</td><td>0.96</td><td>614</td><td>23</td><td>800,765</td><td>20,120</td><td>mo</td><td>—</td></tr><tr><td>pr152</td><td><eq>5,064,566^b</eq></td><td>4,571,590</td><td>9.73</td><td>4,931,382</td><td>2.63</td><td>360</td><td>19</td><td>1,114,669</td><td>31,218</td><td>mo</td><td>—</td></tr><tr><td>Avg</td><td></td><td></td><td>4.77</td><td></td><td>0.67</td><td></td><td></td><td>422,867</td><td>10,369</td><td></td><td>6,363</td></tr><tr><td>Max</td><td></td><td></td><td>9.73</td><td></td><td>2.63</td><td></td><td></td><td>1,114,669</td><td>31,218</td><td></td><td>14,080</td></tr><tr><td>Solved</td><td>(11)</td><td></td><td></td><td></td><td>2</td><td></td><td></td><td></td><td></td><td></td><td>4</td></tr></table>


<sup>a</sup>Optimality proven by the proposed method. 



<sup>b</sup>Best-known upper bound found at step 2 of Dng-Path and/or with the method of Silva et al. (2012) (Subramanian 2012)—instance is still open. 


In Table $^ { 4 , }$ we compare, on the 22 instances of Table 1, the performance of Dng-Path bounding procedure with two different parameter settings. The first one is the same used in Table 1 (i.e., Maxit1=150, $\Delta ^ { 1 } = 6 , \Delta ^ { 2 } = 1 6 , \Delta ^ { A R } = 1 0 )$ . The second one is Maxit1= 150, $\Delta ^ { 1 } = 1 6 , \Delta ^ { 2 } = 1 6 , \Delta ^ { A R } = 1 0$ , which corresponds to the method described by Baldacci, Mingozzi, and Roberti (2012) (marked as ng-Path). 


Table 4 Comparison Between ng-Path Relaxation and Dng-Path


Table 4 shows that with the Dng-Path relaxation the gap left is 0.19%, whereas the gap left with the ng-Path relaxation is 0.55%, but the average computing time taken by the Dng-Path relaxation is about twice as much. Because of the better lower bounds achieved, the Dng-Path relaxation was able to solve 20 out of 22 instances, five more than the ng-Path relaxation. 

<table><tr><td rowspan="2">Inst</td><td rowspan="2"><eq>z^*</eq></td><td colspan="5">ng-Path</td><td colspan="5">Dng-Path</td></tr><tr><td><eq>lb^*</eq></td><td><eq>gap^*</eq></td><td><eq>t_{lb^*}</eq></td><td>states</td><td><eq>t_{tot}</eq></td><td><eq>lb^*</eq></td><td><eq>gap^*</eq></td><td><eq>t_{lb^*}</eq></td><td>states</td><td><eq>t_{tot}</eq></td></tr><tr><td>dantzig42</td><td>12,528</td><td>12,528</td><td>0.00</td><td>6</td><td>—</td><td>6</td><td>12,528</td><td>0.00</td><td>5</td><td>—</td><td>5</td></tr><tr><td>swiss42</td><td>22,327</td><td>22,327</td><td>0.00</td><td>6</td><td>—</td><td>6</td><td>22,327</td><td>0.00</td><td>3</td><td>—</td><td>3</td></tr><tr><td>att48</td><td>209,320</td><td>209,320</td><td>0.00</td><td>31</td><td>—</td><td>31</td><td>209,320</td><td>0.00</td><td>7</td><td>—</td><td>7</td></tr><tr><td>gr48</td><td>102,378</td><td>102,223</td><td>0.15</td><td>11</td><td>808</td><td>11</td><td>102,378</td><td>0.00</td><td>15</td><td>—</td><td>15</td></tr><tr><td>hk48</td><td>247,926</td><td>246,020</td><td>0.77</td><td>13</td><td>57,714</td><td>13</td><td>247,926</td><td>0.00</td><td>19</td><td>—</td><td>19</td></tr><tr><td>eil51</td><td>10,178</td><td>10,178</td><td>0.00</td><td>10</td><td>—</td><td>10</td><td>10,178</td><td>0.00</td><td>10</td><td>—</td><td>10</td></tr><tr><td>berlin52</td><td>143,721</td><td>142,644</td><td>0.75</td><td>69</td><td>13,943</td><td>70</td><td>143,721</td><td>0.00</td><td>10</td><td>—</td><td>10</td></tr><tr><td>brazil58</td><td>512,361</td><td>512,361</td><td>0.00</td><td>43</td><td>—</td><td>43</td><td>512,361</td><td>0.00</td><td>36</td><td>—</td><td>36</td></tr><tr><td>st70</td><td>20,557</td><td>20,500</td><td>0.28</td><td>25</td><td>6,237</td><td>25</td><td>20,557</td><td>0.00</td><td>61</td><td>—</td><td>61</td></tr><tr><td>eil76</td><td>17,976</td><td>17,976</td><td>0.00</td><td>77</td><td>—</td><td>77</td><td>17,976</td><td>0.00</td><td>91</td><td>—</td><td>91</td></tr><tr><td>pr76</td><td>3,455,242</td><td>3,387,482</td><td>1.96</td><td>65</td><td>mo</td><td>—</td><td>3,423,016</td><td>0.93</td><td>169</td><td>72,128,848</td><td>223</td></tr><tr><td>gr96</td><td>2,097,170</td><td>2,075,808</td><td>1.02</td><td>126</td><td>mo</td><td>—</td><td>2,087,792</td><td>0.45</td><td>365</td><td>3,841,734</td><td>369</td></tr><tr><td>rat99</td><td>57,986</td><td>57,325</td><td>1.14</td><td>157</td><td>mo</td><td>—</td><td>57,541</td><td>0.77</td><td>540</td><td>mo</td><td>—</td></tr><tr><td>kroA100</td><td>983,128</td><td>974,315</td><td>0.90</td><td>160</td><td>mo</td><td>—</td><td>980,428</td><td>0.27</td><td>679</td><td>2,248,055</td><td>688</td></tr><tr><td>kroB100</td><td>986,008</td><td>984,649</td><td>0.14</td><td>157</td><td>16,474</td><td>158</td><td>986,008</td><td>0.00</td><td>197</td><td>—</td><td>197</td></tr><tr><td>kroC100</td><td>961,324</td><td>946,932</td><td>1.50</td><td>158</td><td>mo</td><td>—</td><td>957,564</td><td>0.39</td><td>409</td><td>17,328,582</td><td>428</td></tr><tr><td>kroD100</td><td>976,965</td><td>964,356</td><td>1.29</td><td>163</td><td>mo</td><td>—</td><td>972,814</td><td>0.42</td><td>708</td><td>10,395,263</td><td>729</td></tr><tr><td>kroE100</td><td>971,266</td><td>968,646</td><td>0.27</td><td>161</td><td>1,313,440</td><td>163</td><td>971,266</td><td>0.00</td><td>266</td><td>—</td><td>266</td></tr><tr><td>rd100</td><td>340,047</td><td>338,558</td><td>0.44</td><td>151</td><td>1,113,410</td><td>154</td><td>339,919</td><td>0.04</td><td>317</td><td>2,993</td><td>317</td></tr><tr><td>eil101</td><td>27,513</td><td>27,123</td><td>1.42</td><td>215</td><td>mo</td><td>—</td><td>27,235</td><td>1.01</td><td>630</td><td>mo</td><td>—</td></tr><tr><td>lin105</td><td>603,910</td><td>603,821</td><td>0.01</td><td>286</td><td>400</td><td>287</td><td>603,910</td><td>0.00</td><td>154</td><td>—</td><td>154</td></tr><tr><td>pr107</td><td>2,026,626</td><td>2,026,626</td><td>0.00</td><td>441</td><td>—</td><td>441</td><td>2,026,626</td><td>0.00</td><td>246</td><td>—</td><td>246</td></tr><tr><td>Avg</td><td></td><td></td><td>0.55</td><td>115</td><td></td><td>100</td><td></td><td>0.19</td><td>224</td><td></td><td>194</td></tr><tr><td>Max</td><td></td><td></td><td>1.96</td><td>441</td><td></td><td>441</td><td></td><td>1.01</td><td>708</td><td></td><td>729</td></tr><tr><td>Solved</td><td>(22)</td><td></td><td>7</td><td></td><td></td><td>15</td><td></td><td>14</td><td></td><td></td><td>20</td></tr></table>

## 8. Conclusions

In this paper, we have presented a new statespace relaxation method for dynamic programming that enhances the ng-path relaxation proposed by Baldacci, Mingozzi, and Roberti (2011). The new method, called dynamic ng-path (Dng-Path) relaxation, iteratively expands the ng-path state-space graph in such a way that, at each iteration, it does not contain some of the loops produced at the previous iteration. This method has been applied for solving the delivery man problem (DMP). 

The computational results indicate that the new lower bound strictly dominates the one achievable using the method proposed by Baldacci, Mingozzi, and Roberti (2011) and by Abeledo et al. (2013). The Dng-Path relaxation has been implemented in an exact method for the DMP that is a straightforward adaptation of the algorithm proposed by Baldacci, Mingozzi, and Roberti (2012) for the traveling salesman problem with time windows. The computational results on instances from the literature show that the proposed method outperforms the exact method of Abeledo et al. (2013) and is able to close five open instances with up to 152 vertices. 

## Acknowledgments

The authors thank Anand Subramanian for providing them with the upper bounds achieved on the 11 instances of Table 3 by the heuristic proposed in Silva et al. (2012). The authors also thank the referees for their valuable comments that improved the presentation of the paper. 

## References



Abeledo H, Fukasawa R, Pessoa A, Uchoa E (2013) The time dependent traveling salesman problem: Polyhedra and algorithm. Math. Programming Comput. 5(1):27–55. 





Afrati F, Cosmadakis S, Papadimitriou CH, Papageorgiou G, Papakostantinou N (1986) The complexity of the traveling repairman problem. Theoret. Informatics Appl. 20(1):79–87. 





Baldacci R, Mingozzi A, Roberti R (2011) New route relaxation and pricing strategies for the vehicle routing problem. Oper. Res. 59(5):1269–1283. 





Baldacci R, Mingozzi A, Roberti R (2012) New state-space relaxations for solving the traveling salesman problem with time windows. INFORMS J. Comput. 24(3):356–371. 





Bianco L, Mingozzi A, Ricciardelli S (1993) The traveling salesman problem with cumulative costs. Networks 23(2):81–91. 





Bigras L-P, Gamache M, Savard G (2008) The time-dependent traveling salesman problem and single machine scheduling 





problems with sequence dependent setup times. Discrete Optim. 5(4):685–699. 





Blum A, Chalasanit P, Pulleyblank B, Raghavan P, Sudan M (1994) The minimum latency problem. Proc. Sympos. Theory Comput. (ACM, New York), 163–171. 





Campbell AM, Vandenbussche D, Hermann W (2008) Routing for relief efforts. Transportation Sci. 42(2):127–145. 





Chaudhuri K, Godfrey B, Rao S, Talwar K (2003) Paths, trees, and minimum latency tours. Proc. 44th Annual IEEE Sympos. Foundations Comput. Sci., FOCS 2003 (IEEE Computer Society, Washington, DC), 36–45. 





Christofides N, Mingozzi A, Toth P (1981) State-space relaxation procedures for the computation of bounds to routing problems. Networks 11(2):145–164. 





Fischetti M, Laporte G, Martello S (1993) The delivery man problem and cumulative matroids. Oper. Res. 41(6):1055–1064. 





Fox KR, Gavish B, Graves SC (1980) An n-constraint formulation of the (time-dependent) traveling salesman problem. Oper. Res. 28(4):1018–1021. 





Godinho MT, Gouveia L, Pesneau P (2014) Natural and extended formulations for the time-dependent traveling salesman problem. Discrete Appl. Math. 164(1):138–153. 





Gouveia L, Voß S (1995) A classification of formulations for the (time-dependent) traveling salesman problem. Eur. J. Oper. Res. 83(1):69–82. 





Lucena A (1990) Time-dependent traveling salesman problem—The deliveryman case. Networks 20(6):753–763. 





Méndez-Díaz I, Zabala P, Lucena A (2008) A new formulation for the traveling deliveryman problem. Discrete Appl. Math. 156(17):3223–3237. 





Mladenovi´c N, Uroševi´c D, Hanafi S (2013) Variable neighborhood search for the travelling deliveryman problem. 4OR: Quart. J. Oper. Res. 11(1):57–73. 





Ngueveu S, Prins C, Calvo RW (2010) An effective memetic algorithm for the cumulative capacitated vehicle routing problem. Comput. Oper. Res. 37(11):1877–1885. 





Picard J-C, Queyranne M (1978) The time-dependent traveling salesman problem and its application to the tardiness problem in one-machine scheduling. Oper. Res. 26(1):86–110. 





Rinnooy Kan AHG (1976) Machine Scheduling Problems (Martinus Nijhoff, The Hague, The Netherlands). 





Sahni S, Gonzalez T (1976) P-complete approximation problems. J. Assoc. Comput. Machinery 23(3):555–565. 





Salehipour A, Sörensen K, Goos P, Bräysy O (2011) Efficient GRASP+VND and GRASP+VNS metaheuristics for the traveling repairman problem. 4OR: Quart. J. Oper. Res. 9(2):189–209. 





Silva MM, Subramanian A, Vidal T, Ochi LS (2012) A simple and effective metaheuristic for the minimum latency problem. Eur. J. Oper. Res. 221(3):513–520. 





Simchi-Levi D, Berman O (1991) Minimizing the total flow time of n jobs on a network. IIE Trans. 23(3):236–244. 





Subramanian A (2012) Upper bounds achieved on 11 instances by the heuristic proposed in Silva et al. (2012) provided via personal communication with the authors, April 18. 





Tsitsiklis JN (1992) Special cases of traveling salesman and repairman problems with time windows. Networks 22(3):263–282. 





Vander Wiel RJ, Sahinidis NV (1996) An exact solution approach for the time-dependent traveling-salesman problem. Naval Res. Logist. 43(6):797–820. 



C<sub>opy</sub>ri<sub>g</sub>ht 20 1 4 b<sub>y</sub> INFORMS <sub>a</sub>ll ri<sub>g</sub>ht<sub>s</sub> r<sub>ese</sub>r<sub>ve</sub>d<sub>.</sub> C<sub>opy</sub>ri<sub>g</sub>ht <sub>o</sub>f Tr<sub>a</sub>n<sub>spo</sub>rt<sub>a</sub>ti<sub>o</sub>n S<sub>c</sub>i<sub>e</sub>n<sub>ce</sub> i<sub>s</sub> th<sub>e</sub> <sub>p</sub>r<sub>ope</sub>rt<sub>y</sub> <sub>o</sub>f INFORMS <sub>:</sub> In<sub>s</sub>tit<sub>u</sub>t<sub>e</sub> f<sub>o</sub>r O<sub>pe</sub>r<sub>a</sub>ti<sub>o</sub>n<sub>s</sub> R<sub>esea</sub>r<sub>c</sub>h <sub>a</sub>nd it<sub>s</sub> <sub>co</sub>nt<sub>e</sub>nt m<sub>ay</sub> n<sub>o</sub>t b<sub>e</sub> <sub>cop</sub>i<sub>e</sub>d <sub>o</sub>r <sub>ema</sub>il<sub>e</sub>d t<sub>o mu</sub>lti<sub>p</sub>l<sub>e s</sub>it<sub>es or pos</sub>t<sub>e</sub>d t<sub>o a</sub> li<sub>s</sub>t<sub>serv w</sub>ith<sub>ou</sub>t th<sub>e copyr</sub>i<sub>g</sub>ht h<sub>o</sub>ld<sub>er</sub><sup>'</sup><sub>s express wr</sub>itt<sub>en</sub> <sub>perm</sub>i<sub>s s</sub>i<sub>on .</sub> H<sub>owever,</sub> <sub>users</sub> <sub>may</sub> <sub>pr</sub>i<sub>n</sub>t<sub>,</sub> d<sub>own</sub>l<sub>oa</sub>d<sub>,</sub> <sub>or</sub> <sub>ema</sub>il <sub>ar</sub>ti<sub>c</sub>l<sub>es</sub> f<sub>or</sub> i<sub>n</sub>di<sub>v</sub>id<sub>ua</sub>l <sub>use .</sub> 