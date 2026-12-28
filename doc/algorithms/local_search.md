# Local search

`--algorithm local-search`, with `--seed` for the random generator.

Implementation of the unified iterated local search (UILS) of Kramer and Subramanian (2019). The code of the paper is not available; this implementation follows the description of the paper, and the details it doesn't give are listed below.

## Supported problems

* $R_m \mid r_j, s_{ijk} \mid \sum w_j C_j$: heuristic
* $R_m \mid r_j, s_{ijk} \mid \sum w_j T_j$: heuristic

The total weighted flow time is $\sum w_j (C_j - r_j)$, equivalent to $\sum w_j C_j$. The setup times are machine-dependent on unrelated machines, with a setup time for the first job of each machine. The algorithm throws an exception on the other objectives.

Kramer and Subramanian (2019) also consider earliness penalties, which are not part of the problems of this repository.

## Principle

Multi-start iterated local search:

```
for each restart (at most I_R):
    s ← initial solution
    s ← RVND(s)
    while the number of consecutive perturbations without improvement < I_ILS:
        s' ← RVND(perturbation(s))
        if f(s') < f(s): s ← s'
return the best solution found
```

The algorithm also stops at the time limit, and when the solution reaches the bound of the objective (a total tardiness of 0).

### Initial solutions

* Parallel machines: each job on a random machine, in a random order.
* Single machine, without release dates: at random, or with a greedy randomized earliest due date rule (one of them at random).
* Single machine, with release dates: greedy randomized earliest release date rule.

The greedy randomized rules are the constructive phase of GRASP: the next job is chosen at random among the remaining jobs whose due date (or release date) is at most $\min + \alpha (\max - \min)$.

### Local search: randomized variable neighborhood descent (RVND)

A neighborhood is chosen at random among the neighborhoods not explored yet, and its best move is applied if it improves the solution. After an improvement, all the neighborhoods can be chosen again. The local search stops when no neighborhood improves the solution.

The neighborhoods move blocks of consecutive jobs:

* $l$-block insertion intra-machine: move a block of $l$ jobs to another position of its machine;
* $(l, l')$-block swap intra-machine: swap a block of $l$ jobs with a block of $l'$ jobs of the same machine;
* $l$-block insertion inter-machine: move a block of $l$ jobs to a position of another machine;
* $(l, l')$-block swap inter-machine: swap a block of $l$ jobs with a block of $l'$ jobs of another machine.

The block sizes are the ones selected in the paper:

| | Single machine | Parallel machines |
| --- | --- | --- |
| Insertion intra-machine | $l \in \{1, 2, 3\}$ | $l \in \{1, 2\}$ |
| Swap intra-machine | $(1, 1)$ | $(1, 1)$ |
| Insertion inter-machine | | $l \in \{1, 2\}$ |
| Swap inter-machine | | $(1, 1)$, $(1, 2)$, $(1, 3)$, $(2, 2)$, $(2, 3)$, $(2, 4)$, $(3, 3)$, $(3, 4)$, $(4, 4)$ |

### Perturbations

* Single machine: one $(l, l')$-block swap intra-machine at random, with $l, l' \in \{2, \ldots, n / 4\}$.
* Parallel machines, one of these two at random:
  * multiple $(1, 1)$-insertion inter-machine: a job of a machine is moved to another machine, while a job of this other machine is moved to the first one, the machines, jobs and positions being chosen at random (both jobs are chosen before the move, so the job moved to the second machine can't be moved back);
  * multiple $(l, l')$-block insertion inter-machine: the same with blocks of $l \in \{1, 2\}$ and $l' \in \{2, 3\}$ jobs.

  They are repeated 1, 2 or 3 times.

### Parameters

* `--maximum-number-of-restarts` ($I_R$): 10 by default, as in the paper.
* `--maximum-number-of-perturbations-without-improvement` ($I_{ILS}$): by default $4 n$ without release dates and $n$ with release dates, as in the paper ($n$ for the problems with idle time).
* `--time-limit`: the paper limits the total time to 600 s.

## Move evaluation

The jobs of a machine start as early as possible, after the previous job and its setup, and after their release date. The setup of a job may be performed before its release date. Without earliness penalties, this is optimal for a given sequence, so the timing problem is trivial, even with release dates and setup times.

For each machine, the algorithm stores the completion times and the objective of the first $k$ jobs, for each $k$. A move is evaluated by scheduling the modified part of the sequence, starting from the stored values at the first modified position, and then the rest of the sequence, with three shortcuts:

* when the completion time of the modified part equals the stored completion time at the same position of the current solution, the rest of the schedule is unchanged, and its objective is read from the stored values;
* when it is larger, the objective of the rest is at least the one in the current solution (the objectives are regular), which gives a lower bound;
* the evaluation stops as soon as the objective is not better than the best move found.

With setup times, the setup of a job depends on the job before it, so the first two shortcuts only apply at a position when the previous job is the same as in the current solution: after the first job of the rest of the sequence, which is evaluated explicitly.

For the forward insertions within a machine, the jobs skipped by the block are scheduled incrementally, as in Algorithm 3 of the paper.

A move is thus evaluated in $O(n)$ time in the worst case, as in the "straightforward" evaluation of Section 4.2.2 of the paper, which the paper also uses with setup times.

### Without setup times and release dates

Without setup times and release dates, the jobs of a machine are processed without idle time, so a sequence of consecutive jobs of the current solution moved later by $\delta$ (or earlier, $\delta < 0$) costs a function of $\delta$ only, the function $g$ of Section 4.2.3 of the paper (extending Ergun and Orlin, 2006). For each machine and each position $q$, the algorithm stores this function for the jobs at positions $q, q+1, \ldots$:
* total weighted flow time: their cost plus $\delta$ times their total weight;
* total weighted tardiness: $\sum_{j: s_j < \delta} w_j (\delta - s_j)$, with $s_j = d_j - C_j$ the slack of job $j$ in the current solution. The slacks of positions $q, q+1, \ldots$ are stored in increasing order with the cumulated weights and weighted slacks, so the function is evaluated by a binary search, in $O(\log n)$ time. The lists of all the positions of a machine are built in $O(n^2)$ time (the list of position $q$ is the one of position $q+1$ plus one slack) after each move on this machine.

The end of a machine after the modified part is then evaluated in $O(\log n)$ time instead of $O(n)$, and the sequence of consecutive jobs between the two blocks of the backward insertions and of the swaps within a machine as the difference of two functions. A move is evaluated in $O(l + \log n)$ time, $l$ being the size of its blocks. As in the paper (which uses its $O(l)$ variant), the blocks are scheduled job by job, and the precomputation in a given order that makes the evaluations amortized $O(1)$ isn't implemented. The amortized $O(1)$ evaluations with setup times of Section 4.2.4 (extending Liao et al., 2012) aren't implemented either.

The moves evaluated are the same, so the solutions found are the same. Paired comparison, one restart with seed 0, CPU time (the machine was loaded by other computations), on the instances of Pessoa et al. (2010) ($P \mid\mid \sum w_j T_j$, instances 1, 16, 31, 46 and 61 of each class) and on generated instances with 100 jobs:

| Instances | Time before (s) | Time after (s) | Speedup |
| --- | --- | --- | --- |
| wt40, 2 machines | 0.10 to 0.55 | 0.08 to 0.49 | 1.1 to 1.5 |
| wt40, 4 machines | 0.13 to 0.31 | 0.12 to 0.31 | 1.0 to 1.1 |
| wt50, 2 machines | 0.23 to 1.05 | 0.15 to 1.01 | 1.0 to 1.7 |
| wt50, 4 machines | 0.31 to 1.41 | 0.29 to 1.36 | 1.0 to 1.2 |
| wt100, 2 machines | 4.97 to 38.55 | 2.08 to 17.21 | 1.8 to 3.1 |
| wt100, 4 machines | 4.04 to 51.31 | 2.45 to 27.93 | 1.3 to 2.0 |
| $P \mid\mid \sum w_j C_j$, 2 machines | 18.96 | 3.16 | 6.0 |
| $P \mid\mid \sum w_j C_j$, 4 machines | 22.45 | 6.22 | 3.6 |
| $R \mid\mid \sum w_j T_j$, 2 machines | 7.45 | 4.06 | 1.8 |
| $1 \mid\mid \sum w_j T_j$ | 6.25 | 5.21 | 1.2 |

The paper reports speedups of 1.0 to 1.5 on the instances wt40 and wt50 with 2 and 4 machines, 2.0 to 2.5 on wt100, and up to 4 with 200 jobs; with 10 machines, the evaluation of the paper is slower on wt40 and wt50.

## Details not given in the paper

* The value of $\alpha$ of the greedy randomized rules: drawn uniformly in $[0, 1]$ at each restart.
* The probability to start from a random solution rather than the greedy randomized rule, on a single machine without release dates: 1/2.
* The number of repetitions of the multiple insertion perturbations: drawn uniformly in $\{1, 2, 3\}$.
* The perturbation of a single machine when $n / 4 < 2$: blocks of one job.
* The value of $I_{ILS}$ with release dates and without earliness penalties: the paper adopts $I_{ILS} = n$ for the problems with idle time, mainly the earliness–tardiness problems, where idle time is inserted on purpose, and also calls idle time the waiting due to release dates (Section 4.2.1). This implementation uses $I_{ILS} = n$ whenever there are release dates.
* The algorithm also stops when the solution reaches the bound of the objective, which doesn't change the solution returned.

## Results

### $P \mid\mid \sum T_j$: instances of Tanaka and Araki (2008)

2,250 instances with 20 and 25 jobs and 2 to 10 machines, with their optimal values (benchmark `identical_tt_tanaka2008`). As in the paper, the algorithm was run 10 times on each instance (seeds 0 to 9), with the default parameters.

| | Kramer and Subramanian (2019) | This implementation |
| --- | --- | --- |
| Instances for which the best run is optimal | 2,250 | 2,250 |
| Runs reaching the optimal value | 22,465 / 22,500 | 22,449 / 22,500 |
| Average gap of the runs | 0.00 % | 0.001 % |
| Average time of a run | 0.4 s (Intel i7-2600 3.4 GHz) | 0.34 s (4 runs in parallel) |

Per group of 125 instances, the number of runs reaching the optimal value (out of 1,250):

| Group | Paper | This implementation | Group | Paper | This implementation |
| --- | --- | --- | --- | --- | --- |
| N20_M2 | 1250 | 1250 | N25_M2 | 1250 | 1250 |
| N20_M3 | 1250 | 1250 | N25_M3 | 1247 | 1239 |
| N20_M4 | 1250 | 1247 | N25_M4 | 1248 | 1248 |
| N20_M5 | 1250 | 1250 | N25_M5 | 1244 | 1238 |
| N20_M6 | 1250 | 1250 | N25_M6 | 1246 | 1247 |
| N20_M7 | 1250 | 1250 | N25_M7 | 1250 | 1250 |
| N20_M8 | 1244 | 1249 | N25_M8 | 1248 | 1243 |
| N20_M9 | 1247 | 1246 | N25_M9 | 1243 | 1244 |
| N20_M10 | 1248 | 1249 | N25_M10 | 1250 | 1249 |

The paper reports that each instance is solved to optimality in at least 9 of the 10 runs; with this implementation, 9 instances are solved in fewer than 9 runs (in 1 to 8 runs).

On a few instances, this implementation is less reliable than the one of the paper. With 100 seeds, `25_05_04_02_004` (25 jobs, 5 machines) is solved to optimality in 16 runs, and `25_03_02_02_001` (25 jobs, 3 machines) in 13 runs. On these instances:

* The local optima where the runs get stuck (365 instead of 362, and 157 instead of 155) are all different, and each machine is sequenced optimally (checked by dynamic programming): the runs are stuck on the assignment of the jobs to the machines.
* They are far from the optimal solutions: 11 to 15 of the 25 jobs are on another machine, for the best matching of the machines.
* No larger move improves them: block insertions and swaps of any size within and between machines, block reversals, cyclic exchanges of jobs between 3 machines.
* A brute-force check after each local search confirmed that the neighborhoods of the paper are explored completely (no improving move is missed).

The following variants of the details not given in the paper were tested (with a previous version of the multiple insertion perturbations, where the second job was chosen after the first move), without improving the results on the whole benchmark: accepting the solutions as good as the best solution of the restart, breaking the ties between the best moves of a neighborhood at random, 3 or 5 repetitions of the perturbations, and initial solutions built by list scheduling from a random order of the jobs. For example, with 3 repetitions and the acceptance of ties, 22,448 runs reach the optimal value (22,450 without), and 2 instances are never solved in 10 runs. The difference with the paper on these instances is thus not explained.

### $1 \mid s_{ij} \mid \sum w_j T_j$: instances of Cicirello (2003)

120 instances with 60 jobs, with the optimal values of Tanaka and Araki (2013) (benchmark `single_twt_setup_times_cicirello2003`). Kramer and Subramanian (2019) don't report results on these instances: they refer to the results of a simplified version of the algorithm (Subramanian et al., 2014), and say that UILS finds slightly better ones. The algorithm was run 10 times on each instance (seeds 0 to 9), with the default parameters and a time limit of 60 s. A run takes 13 s on average (4 runs in parallel); 8 runs out of 1,200 reach the time limit.

* The best run is optimal on 98 of the 120 instances, and 692 runs out of 1,200 reach the optimal value. No run goes below the optimal value.
* The instances with loose due dates (tardiness factor $\tau = 0.3$) are the hardest: on 17 of them, no run is optimal; the best run is 0.5 % to 13 % above the optimal value on 15 of them, 32 % on `wt_sds_24` (1,004 instead of 761), and 48 instead of 0 on `wt_sds_37`. On the 5 other instances never solved to optimality ($\tau = 0.6$ or $0.9$), the best run is less than 0.7 % above the optimal value.

Per group of 10 instances ($\tau$: tardiness factor, $R$: due date range, $\eta$: setup time severity), the number of instances on which the best run is optimal, the number of runs reaching the optimal value, and the gap of the sum of the average values to the sum of the optimal values:

| $\tau$ | $R$ | $\eta$ | Best run optimal | Runs optimal | Gap |
| --- | --- | --- | --- | --- | --- |
| 0.3 | 0.25 | 0.25 | 2 / 10 | 2 / 100 | 2.13 % |
| 0.3 | 0.25 | 0.75 | 3 / 10 | 27 / 100 | 8.93 % |
| 0.3 | 0.75 | 0.25 | 9 / 10 | 90 / 100 | 35.44 % (`wt_sds_24`) |
| 0.3 | 0.75 | 0.75 | 9 / 10 | 90 / 100 | optimal values 0; average value 12.3 |
| 0.6 | 0.25 | 0.25 | 9 / 10 | 36 / 100 | 0.22 % |
| 0.6 | 0.25 | 0.75 | 7 / 10 | 19 / 100 | 0.90 % |
| 0.6 | 0.75 | 0.25 | 10 / 10 | 92 / 100 | 0.00 % |
| 0.6 | 0.75 | 0.75 | 10 / 10 | 57 / 100 | 0.50 % |
| 0.9 | 0.25 | 0.25 | 9 / 10 | 67 / 100 | 0.01 % |
| 0.9 | 0.25 | 0.75 | 10 / 10 | 44 / 100 | 0.14 % |
| 0.9 | 0.75 | 0.25 | 10 / 10 | 89 / 100 | 0.01 % |
| 0.9 | 0.75 | 0.75 | 10 / 10 | 79 / 100 | 0.04 % |

### Other benchmarks of the paper

The instances of the other problems of the paper that are in the scope of this repository are not available any more at the addresses given in the paper:

* $P \mid\mid \sum w_j T_j$, instances of Rodrigues et al. (2008) (groups wt40, wt50, wt100): the website of the AlgoX group of the Federal University of Amazonas (`algox.icomp.ufam.edu.br`) doesn't answer, and the Internet Archive has the page listing the instances but not the archives.
* $R \mid\mid \sum w_j T_j$, instances of Şen and Bülbül (2015): the archive on the website of Kerem Bülbül (`people.sabanciuniv.edu/~bulbul`) returns an error 403, and it is not in the Internet Archive.

## Tests

* `test/algorithms/local_search_test.cpp`: the local search finds the optimal value of the total flow time and total tardiness test instances, with seed 0. The reference values come from brute force (`local_search_test.txt`, and `local_search_setup_times_test.txt` for the instances with setup times) and, for the total tardiness on parallel machines without setup times, from the time-indexed MILP (`local_search_parallel_tardiness_test.txt`).

## Source files

* [`include/parallelschedulingsolver/algorithms/local_search.hpp`](../../include/parallelschedulingsolver/algorithms/local_search.hpp), [`src/algorithms/local_search.cpp`](../../src/algorithms/local_search.cpp)

## References

* A. Kramer and A. Subramanian (2019). A unified heuristic and an annotated bibliography for a large class of earliness–tardiness scheduling problems. *Journal of Scheduling*, 22, 21–57. [doi:10.1007/s10951-017-0549-6](https://doi.org/10.1007/s10951-017-0549-6)
* S. Tanaka and M. Araki (2008). A branch-and-bound algorithm with Lagrangian relaxation to minimize total tardiness on identical parallel machines. *International Journal of Production Economics*, 113(1), 446–458. [doi:10.1016/j.ijpe.2007.10.006](https://doi.org/10.1016/j.ijpe.2007.10.006)
* V. A. Cicirello (2003). Weighted tardiness scheduling with sequence-dependent setups: a benchmark library. Technical report, Intelligent Coordination and Logistics Laboratory, Robotics Institute, Carnegie Mellon University.
* S. Tanaka and M. Araki (2013). An exact algorithm for the single-machine total weighted tardiness problem with sequence-dependent setup times. *Computers & Operations Research*, 40(1), 344–352. [doi:10.1016/j.cor.2012.07.004](https://doi.org/10.1016/j.cor.2012.07.004)
* C.-J. Liao, H.-H. Tsou and K.-L. Huang (2012). Neighborhood search procedures for single machine tardiness scheduling with sequence-dependent setups. *Theoretical Computer Science*, 434, 45–52. [doi:10.1016/j.tcs.2012.01.043](https://doi.org/10.1016/j.tcs.2012.01.043)
* Ö. Ergun and J. B. Orlin (2006). Fast neighborhood search for the single machine total weighted tardiness problem. *Operations Research Letters*, 34(1), 41–45. [doi:10.1016/j.orl.2005.01.010](https://doi.org/10.1016/j.orl.2005.01.010)
