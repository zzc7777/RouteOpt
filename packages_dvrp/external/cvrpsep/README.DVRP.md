# DVRP CVRPSEP RCC subset

Status: implemented; updated 2026-11-18. Source: RouteOpt commit e26e5a5,
`packages/external/cvrpsep/`. Upstream copyright and CPL-1.0 license are
preserved in the copied files and License.txt. This is an independently built
DVRP copy, not a link to the original RouteOpt library.

## Local changes

- Only the RCC transitive dependency closure is built. No comb, multistar,
  hypotour or other separators are enabled.
- Every for/while condition in executable code polls a caller-owned work/deadline
  budget. The maximum-flow backward goto also polls. Recursion in SCC/graph
  routines reaches these checks. These are cooperative limits, not real-time OS guarantees.
- MemGet/MemReGet/MemFree use a guarded call-local allocation registry. A failed
  or cancelled call frees all registered blocks, including partially constructed
  graphs/matrices. Allocation/registry failures become exceptions, not asserts.
  The byte budget measures library payload; registry and C++ input/output storage
  still need normal process memory. Reallocation uses allocate/copy/free.
- Sort's process-lifetime heap scratch is replaced by fixed thread-local arrays.
  Otherwise a completed scope would free the arrays while StacksAllocated
  incorrectly remained set. SCC scratch pointers/counters are also thread-local,
  overwritten on each call. Production remains serial; nested calls are rejected.
- Four maximum-flow assertion paths throw diagnostics.
- Output remains in the build tree; target is `dvrp_cvrpsep`. Default reader
  builds do not build or link this library.

No CVRPSEP feasibility flag, RHS, or violation value is a DVRP certificate.
The adapter derives RHS and violations again from the original stage/LP.
Unsupported zero-demand/range/self-loop input safely skips this heuristic.

## Poll audit

Original executable loop conditions instrumented before the allocation-wrapper
replacement (includes six matrix allocation/free loops in memmod):

- capsep.cpp: 16
- compcuts.cpp: 19
- compress.cpp: 26
- cutbase.cpp: 8
- fcapfix.cpp: 40
- grsearch.cpp: 46
- mxf.cpp: 47
- sort.cpp: 40
- cnstrmgr.cpp: 37
- basegrph.cpp: 25
- memmod.cpp: 6
- strngcmp.cpp: 4

All backward goto sites were reviewed: only mxf BeginMainLoop goes backward and
it explicitly polls; the remaining gotos exit a block or advance to cleanup.
Repeated-call ASAN and every normal allocation/poll prefix on a nontrivial
six-customer graph test failure cleanup. Tests do not prove every third-party
input path safe. See `application/dvrp/test/cuts/cut_separation_test.cpp`.

## Original file SHA256

- `capsep.cpp`: `26ffc7d1469ad6c37805d92171a1b2f33b6dd5b6fb821e370f217f6b55a0acc7`
- `capsep.h`: `35722408155cbf210c00b1ff9f084f303d4c5eebb968f377700a7c346b5f66c9`
- `compcuts.cpp`: `821a4bc74f6bedf0ee748938d457929833161f13d762f27b2c54a14cc3be2ed4`
- `compcuts.h`: `f9c9b1a0798bdfe155aa2c77f941fb771d5b6bf4b98187f477fb2bb553ac96d4`
- `compress.cpp`: `a28a97f22a82b508b8d9c49e8800ae2ed36342bae858f5dc38b62ba63ad40daa`
- `compress.h`: `1e3aef8de0b478e0fe01161d29e461ed56d79ce997d753ed73a5de589a5c4cba`
- `cutbase.cpp`: `c17b464a88e7941b439ec14f24cb6c738d614d6b1e63ce73f93dd212a32406ac`
- `cutbase.h`: `60afaf970a172cfa6ce09341823ca870efac6763a8bfba6446f56d69a69d7be6`
- `fcapfix.cpp`: `8a837bd20b49af839b1bf84f8d08458255f64469b8c7e4e7ec3f6f139e9cbb2e`
- `fcapfix.h`: `9a4020744185124432f7daa6b7eee04c7ce8d4fc5839576313550de9324d7e50`
- `grsearch.cpp`: `28fe9675a336dd99433b3b8a61b0e229cfbbe42df61d993baec12db08d9a1c1a`
- `grsearch.h`: `be3aa9eb9e04ec99ec64795ab2410c71289b4b476c78fce22bbc59eb5c251071`
- `mxf.cpp`: `b1ec097b96f50b039d251cb2049192d12550fae5b76acf5227e169416e1956c8`
- `mxf.h`: `1aee99d8d05d32db7e5cbe4bd28476e34c82072bb7b9a4409339efa019c12e5a`
- `sort.cpp`: `78727e08be8ca4e5b8c6a1a8e0edcc39e21f819bd042611191243da15b957f74`
- `sort.h`: `f6e551cd286c6f4df461238898160c683d30b80161196e374f8f06ebfaa1d952`
- `cnstrmgr.cpp`: `dba05fba75d6392c9e1613a055b9d48dff417183a2e9faa5316eb25828b5f4bb`
- `cnstrmgr.h`: `1cf1ab734d9ddeed933a5de62ac1ef9d5f2fedd329ac1ae96f6fe12355f3fae4`
- `basegrph.cpp`: `c5da917f741f5f6a303e5569285ae8c8ef06dcde390e23922d3e54f44049c4c7`
- `basegrph.h`: `d3b151aee1ee771dcdcfc08a4dba87a3d7fc773a0f8147740aa9f74e4f15e385`
- `memmod.cpp`: `30c31853a70690594da3507f58613f9a03266040587a3026ddd752d125324498`
- `memmod.h`: `7f97b53aa445f334aa97322a94ae965598d3c731fff4c6302e99abdcdd75da0d`
- `strngcmp.cpp`: `cfd7a89cf8dbc29f14f6bb9c0fb34a99b0111d6474c7bb4cd397f7716eca2da9`
- `strngcmp.h`: `216fb185c3b3887daed0c489f0d180d2f1d47bc6e88f7c2dfd51a497467a96e2`
- `License.txt`: `cf0249fc80fcc5d690bef1d498af0f4c892eac98c05dbe3d685f393aea304a2f`
- `README.TXT`: `93cc80b19eab90df28c75966c0c258b544814361c5181dbfefb339a4169eaec9`
