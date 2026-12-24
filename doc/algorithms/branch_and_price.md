# Branch-and-price

`--algorithm branch-and-price`

Exact algorithm for parallel machines: the master problem of the [column generation](lagrangian_dual.md#column-generation) is solved at each node of a search tree, whose branching decisions restrict the completion times of the jobs, their groups of machines and their rejection. The tree is the one of [columngenerationsolver](https://github.com/fontanf/columngenerationsolver) (`columngenerationsolver::branch_and_price`: best-first search, strong branching, columns of the parent given to the children); this repository gives the pricing problem, the branching decisions, and the schedules of the leaves through the node callback.

## Supported problems

* $R_m \mid r_j, \mathit{rej} \mid \sum w_j C_j$: exact
* $R_m \mid r_j, \mathit{rej} \mid \sum w_j T_j$: exact

$\mathit{rej}$: rejection costs (a job may be rejected, its rejection cost being added to the objective). Without setup times (see [Setup times](#setup-times)). At most 255 jobs.

## Model

The machines are grouped by identical processing times (see [Parallel machines](lagrangian_dual.md#parallel-machines)); group $g$ has $m_g$ machines and a network, the one of the subproblem of a machine. A path of the network of group $g$ is a sequence of jobs processed from time 0 without idle time (with release dates, idle time is allowed before a job: see [Release dates](#release-dates)), completed by the horizon of the network, where no job is processed twice in three successive jobs (relaxation LR2); a job may be processed several times in a path otherwise. Master problem:

$$\min \sum_g \sum_{P \in \mathcal{P}_g} c(P) x_P + \sum_{j: e_j \ge 0} e_j y_j$$

$$\text{s.t.} \quad \sum_g \sum_{P \in \mathcal{P}_g} V_j(P) x_P + y_j = 1 \ \ \forall j, \qquad \sum_{P \in \mathcal{P}_g} x_P = m_g \ \ \forall g, \qquad x_P \in \mathbb{Z}_{\ge 0}, \ y_j \in \{0, 1\},$$

where $\mathcal{P}_g$ is the set of the paths of the network of group $g$, $c(P)$ the cost of path $P$ (the sum of the costs $f_j(C_j)$ of its jobs at their completion times), $V_j(P)$ the number of times job $j$ is in $P$, and $y_j$ the rejection of job $j$.

An integer solution is a schedule: each job $j$ has $V_j(P) x_P \le 1$, so it is in a single path, once, with $x_P = 1$; the paths of a group are processed by its $m_g$ machines (the empty path on the other ones). Conversely, a schedule is a solution if each of its machines processes its jobs from time 0 without idle time (with release dates, each job as early as possible) and by the horizon; some optimal schedule satisfies these conditions (the horizon is valid by the argument of [Parallel machines](lagrangian_dual.md#parallel-machines)).

The linear relaxation of the master is the Lagrangian dual of the [column generation](lagrangian_dual.md#column-generation): mean bound over optimal value 0.995 to 1.00 on the parallel test instances.

**Comparison with Kramer et al. (2020).** Their branch-and-price for $P \mid r_j \mid \sum w_j C_j$ solves the same set partitioning master, with the columns of an arc-flow graph: all the non-elementary schedules $S^+$, or those without 1-cycle $S^{1\text{-cycle}}$ (no job twice in a row; pricing with two labels with different last jobs at each time). Our paths also forbid the 2-cycles (no job twice in three successive jobs), so without release dates $Z(S^+) \le Z(S^{1\text{-cycle}}) \le Z(\text{LR2}) \le Z(S)$, where $S$ is the set of the elementary schedules: our relaxation dominates theirs. Their graph models the release dates with idle arcs to the next release date; ours allow idle time before any job, with the 2-cycles only forbidden between direct arcs (see [Release dates](#release-dates)), so the two relaxations are not comparable in general. Their branching is the one of van den Akker et al. (1999), as ours on the completion times.

The branch-and-price is meant as a dual algorithm: it is run with the optimal value as cutoff (`--total-tardiness-cutoff` or `--total-flow-time-cutoff`, `Instance::cutoff`), and proves that no schedule is better. The upper bound $UB$ is the smallest of the cutoff and of the value of the best of the list schedules of the jobs in the orders of the instance, of the weighted shortest processing times (smallest processing time over the machines) and of the earliest due dates. Without a cutoff, the search still finds an optimal schedule, through the [leaves](#leaves). The machine schedules of the initial solution and the empty path of each group are the first columns.

## Nodes

A node is defined by the branching decisions on the path from the root. Its networks are the root networks restricted by the decisions (states of a job removed), and the columns that violate a decision are excluded from its master (`PricingSolver::infeasible_columns`). Its linear relaxation is solved by `columngenerationsolver::column_generation`, with the decisions of the node (`branching_decisions`) and the columns of the relaxation solution of its parent; the pricing problem is the dynamic programming on the networks of the node. The restricted networks of the last nodes are kept, since the strong branching evaluates the children one after the other. The duals are smoothed (Wentges, `wentges_smoothing_parameter`, 0.5 by default, with the best bound as stability center); its self-adjusting variant and the automatic directional smoothing are options (`self_adjusting_wentges_smoothing`, `automatic_directional_smoothing`, false by default). The linear programs are solved by HiGHS, or CLP if HiGHS isn't available (`linear_programming_solver`: `highs` or `clp`). With `--verbosity-level 2`, the iterations of the column generation of the root are printed.

Two paths with the same jobs in different orders have the same coefficients in the job and convexity rows, but different costs and arcs: they are different columns (`PricingSolver::equal_extra` and `hash_extra` compare their sequences of jobs).

## Arc removal

An arc of a network is a job $i$ completed at $t$ followed by a job $j$ (completed at $t + p_j$); two techniques of Pessoa et al. (2010) remove arcs, which makes the pricing faster (the root bound didn't change on the instances of [Results](#results)).

**Interchange dominance** (Proposition 2, `interchange_dominance`, true by default). The orders $(i, j)$ with $i$ completed at $t$ and $(j, i)$ with $j$ completed at $t - p_i + p_j$ take the same interval: with $\Delta = f_i(t) + f_j(t + p_j) - f_j(t - p_i + p_j) - f_i(t + p_j)$, the arc of $(i, j)$ is removed if $\Delta > 0$, or if $\Delta = 0$ and $i > j$ (and the arc of $(j, i)$ if $\Delta < 0$). Swapping two adjacent jobs doesn't change the other jobs, and each swap decreases the cost, or keeps it and decreases the number of pairs in decreasing index order: some optimal schedule remains a path (`Network::remove_interchange_dominated_arcs`, applied to the root networks with the real costs, the networks of the feasibility phase included). With release dates, the arc of $(i, j)$ is only removed if $j$ can start at the start of $i$ ($r_j \le t - p_i$): the other order then respects the release dates. On the instances of Tanaka and Araki (2008), about 75% of the arcs.

**Fixing by reduced costs** (Section 3.1, `reduced_cost_fixing`, true by default). After the pricing of the optimality phase of a node, with multipliers $\pi$ (the duals of the job rows) and $L_g$ the length of the shortest path of the network of group $g$ (the empty path included), the Lagrangian bound is
$$LB(\pi) = \sum_j \pi_j + \sum_g m_g L_g + \sum_{j: e_j \ge 0} \min(0, e_j - \pi_j)$$
(the duals of the convexity rows cancel out; the rejections forbidden at the node excluded). A schedule with a machine of group $g$ processing an arc $a$ costs at least $LB(\pi) - L_g + L_g(a)$, where $L_g(a)$ is the length of the shortest path through $a$ (forward and backward labels), so the arcs with $LB(\pi) - L_g + L_g(a) > UB - 1 + \epsilon$ are removed (`Network::reduce`). The fixing is done when the Lagrangian bound improves the one of the last fixing of the node (like Pessoa et al., who fix with the improving stabilization centers). The networks of a node are copies (see [Nodes](#nodes)): the arcs fixed at a node are removed from its networks only, and those fixed at the root from the root networks, so from the networks of all the nodes. The networks of the feasibility phase are synchronized with the reduced ones (same arcs, zero costs).

The columns with a removed arc (interchange dominance or fixing) are removed from the master of the node, as the ones violating a branching decision (`PricingSolver::infeasible_columns`, with `Network::contains_path`): they can't be in a schedule better than $UB$, and the pricing, on the reduced networks, can't generate them. The value of the master then only bounds the schedules better than $UB$, so the root bound reported is the minimum of this value and $UB$.

## Cuts

The relaxation can combine paths in ways that no schedule can: it may use "half machines", or let several machines share the jobs in a way no schedule does. The cuts are inequalities that every schedule satisfies, but some relaxation solutions don't. Two families are separated, for a single group of $m \ge 2$ identical machines with horizon $T$:
* `cuts`: 0 none, 1 at the root, 2 at all the nodes (the default);
* `overload_elimination_cuts` and `rounded_capacity_cuts` enable each family (true by default).

### Entering and leaving times

Both families are written on a set $S$ of jobs, of total processing time $p(S)$, through the times at which the machines start and stop processing jobs of $S$. A machine **enters** $S$ at $q$ when a job of $S$ starts at $q$ at the start of the machine or right after a job not in $S$. It **leaves** $S$ at $q$ when a job of $S$ completes at $q$ and is followed by a job not in $S$ or by the end of the machine. $u_q$ (resp. $v_q$) is the number of machines entering (resp. leaving) $S$ at $q$. For example, with $S = \{A, B, C, D\}$, jobs of processing time 2, and $X$, $Y$, $Z$ of processing time 1:

```
            0   1   2   3   4   5   6
machine 1:  | X |   A   |   B   | Y |      enters S at 1, leaves S at 5
machine 2:  |   C   | Z |   D   |          enters S at 0, leaves at 2, enters at 3, leaves at 5
```

A machine processes the jobs of $S$ in blocks: each block starts when the machine enters $S$ and ends when it leaves it.

In a relaxation solution, $u_q$ and $v_q$ are the sums over the columns of their values times the number of times the column enters or leaves $S$ at $q$. They may then be fractional.

**Running example.** Two machines, three jobs $A$, $B$, $C$ of processing time 2, horizon $T = 6$, $S = \{A, B, C\}$, so $p(S) = 6$. The relaxation contains the solution

$$x_{(A,B)} = x_{(A,C)} = x_{(B,C)} = x_{()} = 1/2:$$

each job is in two of the paths of value 1/2, so it is processed once, and the four values sum to the 2 machines. No schedule gives it: it processes the three jobs with one and a half machines, each path finishing at time 4. Here $u_0 = 3/2$ and $v_4 = 3/2$. (On such small instances, the optimal solutions of the relaxation are integer: this solution only shows what the relaxation allows and the cuts remove.)

### Overload elimination cuts

Oliveira and Pessoa (2020), for the jobs that can't be rejected. Let $t_S \in \{1, \dots, \lfloor (p(S) - 1) / m \rfloor + 1\}$, and $r = p(S) - (m - 1)(t_S - 1)$.

**Statement in words.** Either a machine leaves $S$ at $r$ or later, or two machines leave $S$ at $t_S$ or later.

**Why every schedule satisfies it.** Suppose that all the machines but one stop processing $S$ before $t_S$. Each of them processes at most $t_S - 1$ units of $S$, so the remaining machine processes at least $p(S) - (m - 1)(t_S - 1) = r$ units, and completes its last job of $S$ at $r$ or later.

**Inequality.** A machine leaving $S$ at $r$ or later counts 2, one leaving it in $[t_S, r - 1]$ counts 1, and the total must be at least 2:

$$\sum_{q = t_S}^{r - 1} v_q + 2 \sum_{q = r}^{T} v_q - \sum_{q = \max(r - 1,\ T - p(S) + m (t_S - 1) + 1)}^{T - 1} u_q \ge 2.$$

The last sum lowers the count of the blocks of $S$ that start late. Theorem 1 of the paper (for the arc-time-indexed formulation, whose idle time is processed by unit idle arcs; our paths are some of its paths) shows that the inequality stays valid with it. Subtracting terms makes the inequality stronger.

**Example.** In the running example, $t_S \in \{1, 2, 3\}$. With $t_S = 1$, $r = 6$: either a machine processes the three jobs, until 6, or both machines process some of them.
* The schedule $\{(A, B), (C)\}$ leaves $S$ at 4 and at 2: $1 + 1 = 2$, satisfied.
* The schedule $\{(A, B, C), ()\}$ leaves $S$ at 6: $2$, satisfied.
* The fractional solution leaves $S$ at 4 three times with value 1/2: $3/2 < 2$, violated. Its machine and a half can't share the jobs like two real machines.

With $t_S = 2$, $r = 5$: if a machine stops processing $S$ before 2, it processes at most 1 unit of $S$, so the other one processes at least 5 units.

### Rounded capacity cuts

The homogeneous extended capacity cuts of Pessoa et al. (2010), with the rounding of Uchoa et al. (2008).

**Balance.** A block of $S$ is processed without idle time from its entering time to its leaving time, so its length is the leaving time minus the entering time. Summed over the blocks of all the machines:
$$\sum_q q\, v_q - \sum_q q\, u_q = p(S).$$
In the example of [Entering and leaving times](#entering-and-leaving-times): $(5 - 1) + (2 - 0) + (5 - 3) = 8 = p(S)$. The relaxation satisfies this equality too: it follows from the job rows.

**Rounding.** Multiply the balance by $r \in (0, 1]$, round the coefficients of the leaving times up and those of the entering times down. Since $u$ and $v$ are nonnegative integers in a schedule, the left side increases and becomes an integer, at least $r\, p(S)$, so at least $\lceil r\, p(S) \rceil$:
$$\sum_q \lceil r q \rceil\, v_q - \sum_q \lfloor r q \rfloor\, u_q \ge \lceil r\, p(S) \rceil.$$
In the relaxation, $u$ and $v$ may be fractional, and the left side may be any value of at least $r\, p(S)$.

**Example.** In the running example, with $r = 1/4$, the right-hand side is $\lceil 6 / 4 \rceil = 2$. Every path of the fractional solution enters $S$ at 0 and leaves it at 4, with coefficient $\lceil 4 / 4 \rceil - \lfloor 0 / 4 \rfloor = 1$: the left side is $3/2 < 2$, violated. With the schedule $\{(A, B), (C)\}$, it is $\lceil 4 / 4 \rceil + \lceil 2 / 4 \rceil = 2$.

### Cuts on the arcs: robustness

An arc of a network is a job completed at $q$ followed by another job (or the start, or the end, of the machine). Whether a machine enters or leaves $S$ at $q$ only depends on an arc: "job $i$ completed at $q$, then job $j$" leaves $S$ at $q$ if $i \in S$ and $j \notin S$, and enters it at $q$ if $i \notin S$ and $j \in S$. So the coefficient of a column in a cut is the sum of the coefficients of its arcs. In the pricing, the dual of a cut becomes a cost on the arcs (`ArcCosts` of the networks, used by the dynamic programming, the shortest paths and the reduction), and the networks don't change: the cuts are **robust**. The Lagrangian bound of the [fixing](#arc-removal) includes the duals of the cuts times their right-hand side. The coefficients of the overload elimination cuts are aggregated by job and pair of jobs; those of the rounded capacity cuts are staircases with many steps, so their costs are evaluated for each arc.

### Separation

The cuts are separated from the relaxation solution of a node (`separate_cuts`), with the aggregated $u$ and $v$ of a set $S$: the sums over the columns of positive value.

**Candidate sets.** The initial population of the genetic algorithm of Oliveira and Pessoa:
* the jobs are sorted by average completion time;
* the support graph has an edge between two jobs that are consecutive in a column of positive value;
* for each $k$, the candidate is the connected component of the $k$-th job in the support graph restricted to the first $k$ jobs.

**Overload elimination cuts.** For a set $S$, the most violated $t_S$ is computed in $O(T)$ from $u$ and $v$. Each candidate set is improved by a local search: insertion or removal of a job while the violation increases. The aggregated $u$ and $v$ are updated from the arcs of the job only.

**Rounded capacity cuts.** By the balance, the violation at $r$ is
$$\lceil r\, p(S) \rceil - \sum_{q \in L} \lceil r q \rceil v_q + \sum_{q \in E} \lfloor r q \rfloor u_q = \mathrm{up}(r\, p(S)) - \sum_{q \in L} \mathrm{up}(r q)\, v_q - \sum_{q \in E} \mathrm{down}(r q)\, u_q,$$
with $L$ (resp. $E$) the leaving (resp. entering) times of the columns of positive value, $\mathrm{up}(x) = \lceil x \rceil - x$ and $\mathrm{down}(x) = x - \lfloor x \rfloor$. In the running example, with $r = 1/4$: $\mathrm{up}(3/2) - \mathrm{up}(1) \cdot 3/2 = 1/2$.
* The violation is piecewise constant in $r$, so it is maximum on an interval starting at an increase: at a multiplier $a / q$ with $q \in E$, or just after a multiplier $a / p(S)$ (Proposition 4 of Uchoa et al.). Only those multipliers are evaluated.
* The losses are subtracted by decreasing weight until the violation can't exceed the best one: most of the multipliers are discarded by their first terms, or by $\mathrm{up}(r\, p(S))$ alone.
* The multipliers $a / q$ of the entering times $q$ of weight $u_q < 0.05$ are skipped. On the instances of [Results](#results), this is about 5 times faster, with a smaller best violation on 2 sets of 50 (by 0.02), and no violated cut lost.

The candidate sets of the rounded capacity cuts:
* the final sets of the overload elimination cuts, and the connected sets of the support graph (it is enough to consider them, Proposition 3 of Uchoa et al.), by increasing size from 2 to 10, until 300 sets are checked or 50 violated cuts are found;
* if no cut of either family is violated, a local search from these sets, by decreasing violation: insertion or removal of a job (of the set or adjacent to it in the support graph) while the cut is more violated, until 10 violated cuts are found. Its sets are not limited in size: the violated cuts that it finds on the instances of Pessoa et al. (2010) with 4 machines are on 30 to 46 jobs, with multipliers $k$ up to 905. A descent checks 20 to 40 sets, hence only when the enumeration fails. Stopping at the first violated cut gives many more cutting plane rounds, which cost more than the separation.

### Cutting plane rounds

The 50 most violated cuts of each family (violation at least 0.01) are returned. columngenerationsolver activates the 50 most violated ones at each cutting plane round (`maximum_number_of_cuts_per_round`), and solves the master again. The pricing is skipped in a round only once the value of the master gets back to the value of the previous round, since it is then optimal. The cuts that have slack at the relaxation solution of a round are removed once the relaxation has improved by 0.01% since their addition. The active cuts of a node are given to its children.

Two other separations were compared on the 17 instances of [Results](#results), and removed:
* the genetic algorithm of Oliveira and Pessoa: a population of 20 sets, 100 iterations of crossovers of two sets followed by the local search;
* a beam search, as the separation of the subset-row cuts of packingsolver: from the 50 pairs of consecutive jobs of largest value, growth by a neighbor job, beam width 10, then the local search on the 10 best sets.

The root bounds are the same on 15 instances and at most 0.18 larger on 2, without changing the rounded up bounds. The separation takes 10 to 100 times longer. In 60 s, the three separations solve 9 instances.

## Branching

From the relaxation solution $(x^*, y^*)$ of a node, for each job $j$:
* its rejection $y^*_j$;
* its mass on group $g$, $a_{jg} = \sum_{P \in \mathcal{P}_g} V_j(P) x^*_P$;
* the completion times of its occurrences in the columns of positive value, and $F_j(t) = \sum_P x^*_P \times$ (number of occurrences of $j$ in $P$ completed at $t$ or before).

The branching candidates (`PricingSolver::compute_branching_candidates`), each with two children:
1. **Rejection**, if $0 < y^*_j < 1$: $j$ is processed (the column $y_j$ is excluded) / $j$ is rejected (the states of $j$ are removed from all the networks, the columns containing $j$ are excluded).
2. **Group**, if there are several groups and $0 < a_{jg} < 1$: $j$ is on group $g$ (the states of $j$ are removed from the networks of the other groups) / $j$ isn't on group $g$ (the states of $j$ are removed from the network of $g$). The columns containing $j$ on a forbidden group are excluded.
3. **Completion time** (van den Akker et al., 1999; Kramer et al., 2020), if the smallest and largest completion times $a_j < b_j$ of the occurrences of $j$ in the relaxation solution differ: with $t = \lfloor (a_j + b_j) / 2 \rfloor$, $C_j \le t$ / $C_j \ge t + 1$. The states of $j$ completed outside the interval are removed from all the networks (`Network::restrict`), and the columns with an occurrence of $j$ completed outside it are excluded.

The score of a candidate is the smaller mass of its two children ($\min(y^*_j, 1 - y^*_j)$, $\min(a_{jg}, 1 - a_{jg})$, $\min(F_j(t), F_j(b_j) - F_j(t))$), and the strong branching of columngenerationsolver evaluates the best ones (`maximum_number_of_branching_candidates`, 5 by default, each child with at most `strong_branching_maximum_number_of_iterations` column generation iterations, 20 by default). Each child removes the occurrences of $j$ of positive value of one side, so the search is finite.

A path in which job $j$ occurs twice has two completion times of $j$, so the distribution of $j$ isn't concentrated, and the branching on its completion time separates them: when the completion time of $j$ is restricted to a single time, no path processes $j$ twice.

## Leaves

A node has no branching candidate when, in its relaxation solution, each job is either rejected ($y^*_j = 1$) or processed ($y^*_j = 0$) on a single group $g(j)$ with a single completion time $C_j$ (all its mass at $C_j$).

**The relaxation solution may still be fractional.** Example: two identical machines and four jobs $A, B, C, D$ of processing time 1. The paths $(A, B)$, $(C, D)$, $(A, D)$, $(C, B)$ complete $A$ and $C$ at 1, $B$ and $D$ at 2, and

$$x_{(A,B)} = x_{(C,D)} = x_{(A,D)} = x_{(C,B)} = 1/2$$

covers each job once with two machines: each job has a single completion time, but no column has value 1. Its cost is the one of the integer solutions $\{(A, B), (C, D)\}$ and $\{(A, D), (C, B)\}$, so the linear program may return it (degenerate optimum).

**An optimal schedule of the node is then built directly** (the conditions of Theorem 2 of van den Akker et al., 1999, as cited by Kramer et al., 2020: a fractional solution satisfying them is turned into an integer solution of the same cost):
1. The value of the relaxation is $\sum_{j \text{ processed}} f_j(C_j) + \sum_{j \text{ rejected}} e_j$: the cost of a column is the sum of the costs of its occurrences, and each processed job has mass 1, at $C_j$.
2. In group $g$, the processed jobs are the fixed intervals $[C_j - p_{jg}, C_j]$. At any time $t$, at most $m_g$ of them contain $t$: a column processes one job at a time, and the columns of group $g$ sum to $m_g$.
3. The intervals of an interval graph whose largest clique has $m_g$ elements can be colored with $m_g$ colors (interval graphs are perfect): sorted by start time, each interval is assigned to a machine of the group that is free at its start.
4. The schedule (each job started as early as possible on its machine) costs at most the value of the relaxation, which is a lower bound of the node: it is optimal for the node.

The schedule is a new upper bound, and the node needs no children. It is reported through the node callback of `columngenerationsolver::branch_and_price` (`node_callback`, called once a node is solved, before it is pruned or branched on): the callback detects a leaf from the relaxation solution, builds the schedule, and returns its value as new objective cutoff, and its columns (the job sequence of each machine) for the column pool. The bound of the node reaches the cutoff, so the node is pruned before its branching candidates are computed; no `Solution` of the master is built.

## Termination

The objective values are integers. With $UB$ the cutoff or the value of the best schedule (initial solution, integer relaxation solutions, leaf schedules), no node with a bound larger than $UB - 1$ contains a better schedule, so the objective cutoff of the search is $UB - 1 + \epsilon$: it is the input cutoff of the column generation (`column_generation_parameters.objective_cutoff`), and the node callback returns it when $UB$ is improved. The column generation of a node stops as soon as its bound reaches the cutoff, and the nodes whose bound reaches it are pruned. When no node remains (`optimal`), no schedule is better than $UB$: $UB$ is a lower bound, and the optimal value if it is the cutoff given as the optimal value, or the value of a schedule found.

Solutions: a leaf gives the schedule of [Leaves](#leaves) (an integer relaxation solution is a leaf); a solution found by columngenerationsolver gives the paths of each group on its machines.

The pricing problem is exact: for each group, the shortest path of the network of the node with the duals of the job rows as multipliers, its reduced cost (minus the dual of the convexity row) counted once for each machine of the group in the overcost. The shortest path may be the empty path (an idle machine): the convexity rows are equalities, so it is returned as a column too when its reduced cost is negative. columngenerationsolver solves each node in two phases: a feasibility phase with the costs of the columns equal to 0 (the children may exclude all the columns of their parent), whose pricing is the dynamic programming on copies of the networks with all the weights equal to 0, then the optimality phase.

## Results

Except the root bounds on the instances of Pessoa et al. (2010), the results below were measured with an initial local search (one restart of the [local search](local_search.md) from the list schedules), which gave the upper bound; it was removed since, the branch-and-price being run with the optimal value as cutoff.

Instances of Tanaka and Araki (2008), $P \mid\mid \sum T_j$, 4 instances of each of the classes `n=20/m=2`, `n=25/m=3`, `n=25/m=6` (tardiness factor 0.2, due date range 0.2), 60 s, 3 runs in parallel: 8 of the 12 instances are solved in less than 1 s (at the root, or a few nodes), the bound of the root being the value of the local search. On the 4 others, without cuts, the gap is the one of the linear relaxation: the bound improves by at most 2 during the search. Optimal values of `data/data_identical_tt.csv`; nodes in 60 s without and with the removal of arcs ([Arc removal](#arc-removal)), and with each technique alone, without cuts:

| Instance | Optimal value | Root bound | Bound (60 s) | Nodes, none | Interchange only | Fixing only | Both |
|---|---|---|---|---|---|---|---|
| `20_02_02_02_001` | 147 | 143.32 | 145 | 102 | 244 | 164 | 276 |
| `20_02_02_02_003` | 152 | 148.60 | 150 | 97 | 255 | 154 | 257 |
| `20_02_02_02_004` | 136 | 124.90 | 126 | 110 | 278 | 171 | 261 |
| `25_03_02_02_001` | 155 | 146.69 | 147 | 131 | 292 | 152 | 274 |

The root bounds are the same with and without the removal of arcs, which gives about 2.5 times more nodes, mostly by the interchange dominance (the fixing removes 15% to 30% of the remaining arcs at the root).

With the [cuts](#cuts) (and the removal of arcs), on the same instances, 60 s:

| Instance | Optimal value | Root bound | Bound | Value | Time (s) |
|---|---|---|---|---|---|
| `20_02_02_02_001` | 147 | 147.00 | 147 | 147 | 0.2 |
| `20_02_02_02_003` | 152 | 152.00 | 152 | 152 | 0.2 |
| `20_02_02_02_004` | 136 | 133.00 | 133 | 136 | > 60 |
| `25_03_02_02_001` | 155 | 153.07 | 154 | 157 | > 60 |

The cutting plane rounds depend on the order in which the cuts are found: with an earlier version of the separation (the same sets, the cuts evaluated from scratch), the root bound of `20_02_02_02_004` was 133.23 and the instance was solved in 9 s.

On the 13 instances with 25 jobs that the [branch-and-bound on the priority lists](branch_and_bound_list_scheduling.md) doesn't solve in 60 s, 60 s: 6 are solved (`25_03_02_02_005` in 0.2 s, `25_03_04_06_004` in 0.9 s, `25_04_02_02_005` in 0.1 s, `25_04_04_04_002` in 1.3 s, `25_05_04_02_003` in 5.0 s, `25_10_06_04_004` in 0.2 s), among which 2 of the 6 that it doesn't solve in 600 s; on the 7 others, the bounds after 60 s are 1 to 5 below the optimal values (148 to 557), and on 2 of them the value found isn't optimal (157 instead of 155, 311 instead of 306). With the cuts at the root only, the root bounds are the same, and the bounds after 60 s are smaller by 1 on 3 of the 7 instances not solved.

**Root bounds on the instances of Pessoa et al. (2010)** ($P \mid\mid \sum w_j T_j$, `data/pessoa2010`, the 25 instances of each class with 40 and 50 jobs, 2 and 4 machines), `--cuts 1 --stop-after-root 1`, with the best known values as cutoffs (`python3 scripts/run_benchmarks.py identical_twt_pessoa2010 branch-and-price --cutoff --options "--cuts 1 --stop-after-root 1"`), 600 s, 3 runs in parallel. The machine was loaded by another computation (4 of its 6 cores), so the root times below are overestimated: they are about 50% longer than with the previous version measured on the idle machine, while on 12 instances with 4 machines, run alternately with the previous version on the loaded machine, they are 59.5 s in total instead of 89.6 s. Gap: mean of $(BKS - \lceil LB \rceil) / \lceil LB \rceil$ with the best known values; Pessoa et al.: their root bounds on the same instances (their root times on a Xeon E5410 2.33 GHz with CPLEX 11.1, mean over the class).

| Class | Roots in 600 s | Gap | Gap Pessoa et al. | Closed (gap 0) | Root time, mean (max) | Pessoa et al. root time, mean |
|---|---|---|---|---|---|---|
| n=40, m=2 | 23 | 0.002% | 0.000% | 22 (Pessoa et al. 23) | 31.1 s (459 s) | 64.5 s |
| n=40, m=4 | 25 | 0.153% | 0.202% | 15 (Pessoa et al. 14) | 5.1 s (20 s) | 22.2 s |
| n=50, m=2 | 22 | 0.064% | 0.070% | 18 (Pessoa et al. 19) | 80.5 s (568 s) | 223 s |
| n=50, m=4 | 25 | 0.288% | 0.285% | 13 (Pessoa et al. 13) | 11.8 s (48 s) | 79.8 s |

Some hard roots of Pessoa et al. (16 to 28 cutting plane rounds, 382 to 1110 s) are solved in 600 s, with bounds larger than theirs: `wt50-2m-61` (13650.8 in 568 s, theirs 13619 in 661 s), `wt50-2m-86` (12446.1 in 291 s, theirs 12427 in 999 s), and `wt50-2m-91` (47334.9 in 528 s, theirs 47330). The 5 roots not solved in 600 s (`wt40-2m-61`, `wt40-2m-66`, `wt50-2m-31`, `wt50-2m-41`, `wt50-2m-116`) spend most of their time in the linear programs, except `wt50-2m-31`, in the separation: the cuts are dense (up to 450 nonzeros per column on 40 job rows, 75% of the matrix), and the master is built again at each cutting plane round.

Before columngenerationsolver skipped the pricing of a cutting plane round only at the optimum of the master (see [Cutting plane rounds](#cutting-plane-rounds)), the comparison was always true: 85% to 95% of the rounds of these roots didn't call the pricing, and their cuts were separated from solutions that weren't optimal for the master. Calling the pricing then solves `wt50-2m-86` in 207 s instead of 336 s, with the same bound, and improves the bounds reached in 600 s on 3 of the 5 roots not solved.

The cuts that are slack at the relaxation solution of a cutting plane round are removed once the relaxation has improved by 0.01% since their addition (columngenerationsolver). With 1%, the previous default, no cut was removed at the roots, the linear programs had up to 590 rows, and the 2 machine roots took 3363 s in the linear programs instead of 2756 s; with 0.01%, there are more cutting plane rounds (1701 instead of 1136 on the 50 instances with 2 machines), `wt40-2m-16` is solved in 77 s instead of more than 600 s, `wt40-2m-36` is closed (10713 instead of 10707.1), `wt50-2m-86` is solved in 330 s instead of 530 s, but `wt50-2m-31` in more than 600 s instead of 588 s; the root times on 4 machines are 8% longer. The bounds of the other roots differ by less than 1, with the same rounded up bound except `wt40-4m-41` (17639 instead of 17638).

Without the local search of the rounded capacity cuts, the root bounds are smaller on 27 of the 94 instances whose roots are solved by both versions (with a smaller rounded up bound on 22), and larger on 2 (by less than 0.8, with the same rounded up bound); on 4 machines, the gaps are 0.224% and 0.299%, the root times 2.4 s and 4.4 s. Without the skip of the light entering terms (with the 1% removal), the separation takes 2831 s on the 50 instances with 2 machines instead of 599 s.

## Release dates

The networks of the machines with release dates are described in [the time-indexed dynamic programming](dynamic_programming_time_indexed.md#release-dates): job $j$ completes at $r_j + p_j$ or later, and idle time is allowed before any job, so that a job restricted by the branching to complete at $t$ or later can start at $t - p_j$ after an idle time. The pricing returns the completion times of the path, which are those of the column. The horizon is the one of Kramer et al. (2020), $r_{\max} + \lfloor (\sum_j p_j + (m - 1) p_{\max}) / m \rfloor$ on $m$ identical machines (see [Parallel machines](lagrangian_dual.md#parallel-machines)). The objective is the weighted flow time $\sum w_j (C_j - r_j)$ of the repository, which differs from the weighted completion time $\sum w_j C_j$ of Kramer et al. by the constant $\sum w_j r_j$.

**Cuts.** An idle time between job $i$ completed at $t$ and job $j$ started at $s > t$ ends a block: for a set $S$, the machine leaves $S$ at $t$ if $i \in S$, and enters it at $s$ if $j \in S$ (as the end and the start of a machine). The idle arc then has the cost of an arc from $i$ to the sink at $t$ plus the cost of an arc from the source to $j$ at $s$, which keeps the prefix minimum of the dynamic programming. The balance of the [rounded capacity cuts](#rounded-capacity-cuts) and the argument of the [overload elimination cuts](#overload-elimination-cuts) hold with idle time: a machine processing at least $r$ units of $S$ still leaves $S$ at $r$ or later.

**Leaves.** The intervals $[C_j - p_j, C_j]$ start at $r_j$ or later, and a column still processes one job at a time, so the schedule of the [interval coloring](#leaves) respects the release dates.

**Results.** Instances `identical_release_dates_twft_kramer2020` of Kramer et al. (2020) (see [the benchmarks](../benchmarks.md)) of their Table 3: $p_{\max} = 100$, $n \in \{20, 50\}$, the instance $k = 1$ for each $\alpha$, with the value of the local search as cutoff (optimal on the 45 instances solved), 600 s, 3 runs in parallel on a shared machine. Root gap: mean of $(UB - LB) / UB$ at the root, with the values of $\sum w_j C_j$ (the flow time plus $\sum w_j r_j$), as the gap $\mathit{gap}_{lp}$ of Kramer et al.; in parentheses, theirs.

| $n$ | $m$ | Solved | Root gap | Time, mean (max) | Nodes (total) |
|---|---|---|---|---|---|
| 20 | 2 | 6 / 6 (6) | 0.053% (0.055%) | 0.5 s (0.9 s) | 8 |
| 20 | 3 | 6 / 6 (6) | 0.020% (0.023%) | 0.3 s (0.6 s) | 12 |
| 20 | 5 | 6 / 6 (6) | 0.051% (0.054%) | 0.2 s (0.5 s) | 18 |
| 20 | 10 | 6 / 6 (6) | 0.000% (0.000%) | 0.1 s (0.1 s) | 6 |
| 50 | 2 | 4 / 6 (4) | 0.049% (0.059%) | 211.3 s (600.0 s) | 192 |
| 50 | 3 | 5 / 6 (6) | 0.050% (0.054%) | 123.0 s (600.0 s) | 283 |
| 50 | 5 | 6 / 6 (6) | 0.026% (0.026%) | 92.6 s (371.1 s) | 908 |
| 50 | 10 | 6 / 6 (6) | 0.003% (0.003%) | 2.6 s (3.9 s) | 20 |

The root gaps are those of Kramer et al. up to the cuts, which close part of the gap with 2 and 3 machines: their tables are probably on the instances $k = 1$. Kramer et al. solve 46 of the 48 instances in 1800 s. The unsolved instances are `N50_M2_R0_1`, `N50_M2_R4_1` and `N50_M3_R2_1`, with final bounds of 77368, 25983 and 19051 (flow time) for the cutoffs 77395, 26147 and 19094. The instances solved depend on the path of the tree search: with the previous version of columngenerationsolver (same root bounds), `N50_M2_R0_1` was solved in 35 s (5 nodes) and `N50_M5_R0_1` was not solved in 600 s.

## Setup times

With sequence-dependent setup times, a path processes its jobs with the setup times between successive jobs, so the leaf argument fails: the intervals of a group don't contain the setup times, which depend on the order of the jobs on each machine, and a coloring of the intervals isn't a schedule with these setup times. A further branching on the successive jobs ($j$ is processed right after $i$ / isn't; arcs of the networks removed) would be needed, as in the arc-time-indexed formulation of Pessoa et al. (2010). Instances with setup times are rejected (`std::invalid_argument`) for now.

## Tests

`test/algorithms/branch_and_price_test.cpp`, on the instances without setup times of `test/algorithms/lagrangian_dual_parallel_test.txt` (identical and unrelated machines) and of `test/algorithms/successive_sublimation_dynamic_programming_test.txt` (single machine), optimal values by brute force:
* the optimal value and its proof, with the default setting, without the interchange dominance, the fixing by reduced costs and the cuts, with the cuts at the root only, and with the rounded capacity cuts only; the branching, the interchange dominance and the fixing occur on some instances; the removal of arcs doesn't decrease the bound of the root; with the optimal value as cutoff, the proof;
* random instances with 7 jobs on 2 or 3 identical machines (total (weighted) tardiness and total weighted completion time, generation of Fisher, 1976), with the same settings: the optimal value (brute force) and its proof; the cuts are separated on some instances (also checked once on 600 random instances with 2 to 4 machines);
* the example of [Leaves](#leaves): the optimal value and its proof;
* with rejection costs for the jobs of even id (instances with at most 6 jobs), with the default setting and without the arc removal and the cuts: the optimal value (brute force) and its proof;
* random instances with release dates, 7 jobs on 1 to 3 identical machines (total (weighted) tardiness and total weighted flow time), with the same settings: the optimal value (brute force) and its proof, and the proof with the optimal value as cutoff; idle time occurs in some optimal schedules, and the cuts are separated on some instances;
* the single machine instances with release dates of the tests (total (weighted) flow time and tardiness): the optimal value and its proof;
* 200 jobs of processing time 1 on 40 identical machines (total weighted flow time): the optimal value (jobs by decreasing weight) and its proof;
* instances with setup times, with the makespan objective, with 256 jobs: `std::invalid_argument`.

## Source files

* `include/parallelschedulingsolver/algorithms/branch_and_price.hpp`
* `src/algorithms/branch_and_price.cpp`

## References

* A. Kramer, M. Dell'Amico, D. Feillet and M. Iori (2020). Scheduling jobs with release dates on identical parallel machines by minimizing the total weighted completion time. *Computers & Operations Research*, 123, 105018. [doi:10.1016/j.cor.2020.105018](https://doi.org/10.1016/j.cor.2020.105018)
* J. M. van den Akker, J. A. Hoogeveen and S. L. van de Velde (1999). Parallel machine scheduling by column generation. *Operations Research*, 47(6), 862–872. [doi:10.1287/opre.47.6.862](https://doi.org/10.1287/opre.47.6.862)
* D. Oliveira and A. Pessoa (2020). An improved branch-cut-and-price algorithm for parallel machine scheduling problems. *INFORMS Journal on Computing*, 32(1), 90–100. [doi:10.1287/ijoc.2018.0854](https://doi.org/10.1287/ijoc.2018.0854)
* A. Pessoa, E. Uchoa, M. Poggi de Aragão and R. Rodrigues (2010). Exact algorithm over an arc-time-indexed formulation for parallel machine scheduling problems. *Mathematical Programming Computation*, 2, 259–290. [doi:10.1007/s12532-010-0019-z](https://doi.org/10.1007/s12532-010-0019-z)
* S. Tanaka and M. Araki (2008). A branch-and-bound algorithm with Lagrangian relaxation to minimize total tardiness on identical parallel machines. *International Journal of Production Economics*, 113(1), 446–458. [doi:10.1016/j.ijpe.2007.10.006](https://doi.org/10.1016/j.ijpe.2007.10.006)
