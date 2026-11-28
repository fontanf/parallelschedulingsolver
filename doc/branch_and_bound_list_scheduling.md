# Branch-and-bound on the priority lists

`--algorithm branch-and-bound-list-scheduling`

Exact algorithm of Tanaka and Araki (2008) for $P \mid\mid \sum T_j$: a depth-first branch-and-bound on the priority lists of the jobs, with the dominance conditions of Emmons (1969) and a Lagrangian relaxation of the time-indexed capacity constraints.

## Supported problems

Single machine or identical parallel machines, total tardiness (all the weights equal to 1), without release dates, setup times nor rejection costs. A job without due date is never tardy.

## Principle

The total tardiness is a non-decreasing function of the completion times, so some optimal schedule is the list schedule $D(L)$ of a priority list $L$: each job, in the order of $L$, on the machine available first (the one of smallest index in case of tie), without idle time. In a list schedule, a job completes at most at $\sum_i p_i / m + (m - 1) p_j / m$ (Corollary 1), so it starts at most at $E_j = \lfloor (\sum_i p_i - p_j) / m \rfloor$.

**Removal of the on time jobs** (Appendix B). A job $j$ with $d_j \ge \sum_i p_i / m + (m - 1) p_j / m$ is on time in any list schedule: it is removed and added at the end of the lists, and the test is repeated on the other jobs.

**Dominance** (Corollary 2, from Emmons, 1969). Some optimal list schedule satisfies, for each pair of jobs $j$ before $k$ on a same machine: $d_k > \max(C_j, d_j)$ if $p_j > p_k$; $d_j \le \max(C_k - p_j, d_k)$ if $p_j < p_k$; $d_j \le d_k$ if $p_j = p_k$.

**Search.** Depth-first, by fixing the jobs of the list from the first to the last: the next job is scheduled on the machine available first. A job is a candidate for the next position if:
* Rule 1: it satisfies the dominance conditions with the jobs of this machine;
* Rule 2: once it is scheduled, no unscheduled job $w$ breaks a dominance condition on all the machines (with $E_w$ as start time of $w$ for the second condition);
* symmetry: if the previous job of the list starts at the same time (on another machine, identical), its rank in the shortest processing time order is larger (the order of the jobs that start at the same time doesn't change the schedule, up to the indices of the machines). This rule isn't in the paper.

The candidates are tried in the shortest processing time order.

**Fathoming** (Lemma 1). The unscheduled jobs are scheduled in the shortest processing time order after the partial schedule: it is a solution, and if all these jobs are tardy (or just in time), it is optimal for the node.

**Lower bounds** of the total tardiness of the unscheduled jobs (Section 4.4), the largest of:
* the total tardiness of the jobs that are tardy when the jobs are scheduled in the shortest processing time order, the on time ones being skipped;
* the Lagrangian relaxation (Luh et al., 1990) of the capacity constraints of the time-indexed formulation (at most $Q_t$ jobs in process at $t$, $Q_t$ the number of machines available at $t$), with the multipliers $\mu_t$ of the root:
  $$\sum_{u} \min_{r_u \le t \le E_u} \Big(T_u(t + p_u) + \sum_{s = t}^{t + p_u - 1} \mu_s\Big) - \sum_{t \ge r_{\min}} \mu_t Q_t,$$
  computed in $O(n)$ from the values of the subproblem of each job for each earliest start time, stored at the root. The earliest start time $r_u$ of job $u$ is restricted by the dominance conditions (31): the smallest, over the machines on which $u$ satisfies the first and third conditions, of the availability of the machine and of $d_j + p_j - p_u$ for its jobs $j$ with $p_u > p_j$ and $d_u < d_j$. A node is pruned if a job can't be scheduled ($r_u > E_u$, or no machine).

**Root.** The upper bound is the best of the list schedules of the shortest processing times and of the earliest due dates, improved by the [local search](local_search.md) (`initial_local_search_number_of_restarts`, 1 by default; the paper uses a local search from the shortest processing time schedule and from the KPM heuristic of Koulamas, 1994). If all the jobs are tardy, or all on time, in the shortest processing time schedule, it is optimal. The multipliers are optimized by subgradient (Section 4.1): initial multipliers 1, step size $\lambda (UB - F(\mu)) / \|g\|^2$ with $\lambda = 2$ initially, multiplied by 0.99 every 20 iterations without improvement, until $UB - F < 1$, 600 iterations without improvement, or $\lambda < 10^{-4}$. At each iteration, a schedule is built from the start times of the relaxation (Lagrangian heuristic: the jobs by start time on the machine available first; in case of conflict, a tardy job with the smallest processing time, otherwise the job completed the closest to its due date).

Parameters: `dominance` (Rules 1 and 2 and the earliest start times, true by default) and `lagrangian_bound` (true by default), for the tests.

Output: the solution and the bound, the number of removed jobs, the Lagrangian bound of the root, the number of subgradient iterations and of nodes.

## Results

Instances of Tanaka and Araki (2008) (`data/tanaka2008`, benchmark `identical_tt_tanaka2008`), 125 instances for each number of jobs $n$ and of machines $m$; time limit 60 s, 3 runs in parallel. Average and maximum times in seconds, compared to those of the paper (Pentium 4, 2.4 GHz, no time limit). All the values found are the optimal values of `data/data_identical_tt.csv`, and no wrong bound is proved.

| $n$ | $m$ | Average | Maximum | Paper average | Paper maximum | Not solved in 60 s |
|---|---|---|---|---|---|---|
| 20 | 2 | 0.17 | 0.68 | 0.66 | 2.28 | 0 |
| 20 | 3 | 0.18 | 4.85 | 0.41 | 4.47 | 0 |
| 20 | 4 | 0.10 | 4.78 | 0.21 | 4.42 | 0 |
| 20 | 5 | 0.05 | 0.25 | 0.11 | 0.66 | 0 |
| 20 | 6 | 0.03 | 0.23 | 0.08 | 0.57 | 0 |
| 20 | 7 | 0.03 | 0.22 | 0.06 | 0.50 | 0 |
| 20 | 8 | 0.02 | 0.20 | 0.04 | 0.39 | 0 |
| 20 | 9 | 0.04 | 1.62 | 0.15 | 10.89 | 0 |
| 20 | 10 | 0.02 | 0.43 | 0.05 | 0.70 | 0 |
| 25 | 2 | 0.88 | 21.68 | 1.61 | 14.95 | 0 |
| 25 | 3 | ≥ 3.21 | > 60 | 21.59 | 885.13 | 5 |
| 25 | 4 | ≥ 2.30 | > 60 | 53.22 | 4703.30 | 4 |
| 25 | 5 | ≥ 2.05 | > 60 | 15.96 | 1719.27 | 3 |
| 25 | 6 | 0.46 | 42.31 | 0.47 | 31.90 | 0 |
| 25 | 7 | 0.13 | 3.64 | 0.22 | 3.24 | 0 |
| 25 | 8 | 0.10 | 1.77 | 0.16 | 1.18 | 0 |
| 25 | 9 | 0.26 | 13.31 | 0.25 | 16.30 | 0 |
| 25 | 10 | ≥ 0.70 | > 60 | 0.10 | 3.84 | 1 |

With 600 s, 7 of the 13 instances not solved in 60 s are solved (in 59 to 549 s), among which the one with 10 machines (59 s); the 6 others (`25_03_02_02_001`, `25_03_02_02_005`, `25_04_02_02_001`, `25_04_04_04_002`, `25_04_04_04_004`, `25_05_02_02_001`) have the optimal value but not its proof after 600 s (about $10^6$ nodes per second).

Without the symmetry rule, 14 of the instances with 20 jobs aren't solved in 60 s (8 to 10 machines mostly): the first jobs of the list, on the machines available at time 0, are in any order.

## Tests

`test/algorithms/branch_and_bound_list_scheduling_test.cpp`:
* the total tardiness test instances on a single machine and on identical machines (optimal values by brute force), with the default parameters, without local search, without dominance, without Lagrangian bound: the optimal value and its proof;
* random instances with 7 jobs and 1 to 3 machines (the generation of Fisher, 1976, with processing times in [1, 10]), with each setting: the optimal value (brute force) and its proof; the branching and the removal of the on time jobs occur on some instances;
* unsupported instances (release dates, objective, unrelated machines, weights, rejection costs).

## Source files

* `include/parallelschedulingsolver/algorithms/branch_and_bound_list_scheduling.hpp`
* `src/algorithms/branch_and_bound_list_scheduling.cpp`

## References

* S. Tanaka and M. Araki (2008). A branch-and-bound algorithm with Lagrangian relaxation to minimize total tardiness on identical parallel machines. *International Journal of Production Economics*, 113(1), 446–458. [doi:10.1016/j.ijpe.2007.10.006](https://doi.org/10.1016/j.ijpe.2007.10.006)
* H. Emmons (1969). One-machine sequencing to minimize certain functions of job tardiness. *Operations Research*, 17, 701–715.
* P. B. Luh, D. J. Hoitomt, E. Max and K. R. Pattipati (1990). Schedule generation and reconfiguration for parallel machines. *IEEE Transactions on Robotics and Automation*, 6, 687–696.
