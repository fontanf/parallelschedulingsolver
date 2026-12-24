# Benchmark instances

The benchmark instances of the repository, with their origin, the problems they were designed for, and how they were generated. They are listed in the CSV files `data/data_<problem>.csv`, with their format, a time limit, the best known solution value and bound, and the results reported in the literature.

| Benchmark | Problem | Instances | Jobs | Machines | Reference values | CSV file |
| --- | --- | --- | --- | --- | --- | --- |
| `identical_release_dates_twft_kramer2020` | $P \mid r_j \mid \sum w_j C_j$ | 2,160 | 20 to 200 | 2 to 10 | local search (all) | `data/data_identical_release_dates_twft.csv` |
| `identical_tt_tanaka2008` | $P \mid\mid \sum T_j$ | 2,250 | 20, 25 | 2 to 10 | optimal (all) | `data/data_identical_tt.csv` |
| `identical_twt_pessoa2010` | $P \mid\mid \sum w_j T_j$ | 150 | 40, 50, 100 | 2, 4 | optimal (135), best known (15) | `data/data_identical_twt.csv` |
| `single_twt_setup_times_cicirello2003` | $1 \mid s_{ij} \mid \sum w_j T_j$ | 120 | 60 | 1 | optimal (all) | `data/data_single_twt_setup_times.csv` |
| `unrelated_makespan_setup_times_vallada2011` | $R \mid s_{ijk} \mid C_{\max}$ | 1,640 | 6 to 250 | 2 to 30 | optimal (640 small), best known (1,000 large) | `data/data_unrelated_makespan_setup_times.csv` |

## Running the benchmarks

Download the instances (the archives are listed in `data/data.json`):
```shell
python3 scripts/download_data.py --archives tanaka2008
```

Run an algorithm on a benchmark (the results are written in `benchmark_results/<benchmark>/<name>/`):
```shell
python3 scripts/run_benchmarks.py identical_tt_tanaka2008 local-search --name local-search_seed0 --options "--seed 0"
```
The time limits of the CSV file can be scaled with `--time-limit-factor`.

Compare the runs with the reference values, per instance and per group of instances:
```shell
streamlit run scripts/process_benchmarks.py
```

The test instances, generated for the unit tests, are described in [tests.md](tests.md).

## Kramer et al. (2020): $P \mid r_j \mid \sum w_j C_j$

* Archive `kramer2020`, format `kramer2020`, `data/data_identical_release_dates_twft.csv`.
* Origin: the instances of Kramer et al. (2020), https://github.com/ahkramer/PrwC (`Instances_PrwC_KDFI2020.rar`, directory `Instances_2020_ok`, with its `Readme.txt`), copied unchanged.
* Designed for: total weighted completion time on identical parallel machines with release dates. The objective of the repository is the total weighted flow time $\sum w_j (C_j - r_j)$, which differs from $\sum w_j C_j$ by the constant $\sum w_j r_j$.
* Size: $n \in \{20, 50, 100, 125, 150, 200\}$ jobs, $m \in \{2, 3, 5, 10\}$ machines, $\alpha \in \{0.2, 0.6, 1.0, 1.5, 2.0, 3.0\}$, $p_{\max} \in \{10, 100, 1000\}$, 5 instances for each combination, 2,160 in total. Path: `kramer2020/p_max_<p_max>/<n>/N<n>_M<m>_R<z>_<k>.dat` (`N<n>` instead of `<n>` for $p_{\max} = 100$), with $z \in \{0, 2, 4, 6, 8, 9\}$ for the six values of $\alpha$ and $k \in \{1, \dots, 5\}$. The paper only uses the 1,440 instances with $p_{\max} \in \{100, 1000\}$; its Tables 1 and 2 (column generation) give averages over the 30 instances (6 values of $\alpha$, 5 instances each) of each $(n, m)$, and its other tables (branch-and-price and MILP models) over 6 instances of each $(n, m)$, one for each value of $\alpha$ (the paper doesn't say which ones).
* Generation (a generalization of the scheme of Nessah et al., 2008): the processing times are uniform in $[1, p_{\max}]$, the weights in $[1, 10]$, and the release dates in $[0, \alpha\, n\, 50.5 / m]$, 50.5 being the mean processing time for $p_{\max} = 100$. Observed in the files: the release dates are in $[1, \alpha\, n\, \bar{p} / m]$ (up to a rounding), with $\bar{p} = 5.5$ for $p_{\max} = 10$, and $\bar{p} = 50.5$ for both $p_{\max} = 100$ and $p_{\max} = 1000$, as in the paper: the release dates of the instances with $p_{\max} = 1000$ are small compared to the processing times.
* Format: a line `n m alpha`, then a line `p_j r_j w_j` for each job (Windows line endings). The 10 files `p_max_10/20/N20_M2_R0_<k>.dat` and `p_max_10/20/N20_M2_R2_<k>.dat` contain a second instance with the same header after the first one; the reader ignores the lines after the $n$ jobs.
* Reference values: the value of the [local search](algorithms/local_search.md) (seed 0) with the time limit of the iterated local search of Kramer et al., $n / 5$ s, which gives their initial upper bound. They give the cutoffs of the dual algorithms (`--cutoff`).
* Time limit of the CSV file: 1800 s, as Kramer et al.

## Tanaka and Araki (2008): $P \mid\mid \sum T_j$

* Archive `tanaka2008`, format `tanaka2008`, `data/data_identical_tt.csv`.
* Origin: the instances of the branch-and-bound algorithm with Lagrangian relaxation of Tanaka and Araki (2008), distributed by S. Tanaka under the Apache License 2.0 (`data/tanaka2008/LICENSE.TXT`).
* Designed for: total tardiness on identical parallel machines, without release dates nor setup times. The jobs have unit weights.
* Size: $n \in \{20, 25\}$ jobs, $m \in \{2, \dots, 10\}$ machines; for each $(n, m)$, 5 instances for each of the 25 combinations of the due date parameters, i.e. 125 instances, and 2,250 in total. Path: `tanaka2008/n=<n>/m=<m>/<n>_<m>_<tau>_<RDD>_<instance>.dat`.
* Generation: integer processing times uniform in $[1, 100]$; due dates by the rule of Potts and Van Wassenhove (1985) with the total processing time divided by the number of machines, uniform in $[P(1 - \tau - RDD/2),\ P(1 - \tau + RDD/2)]$ with $P = \sum_j p_j / m$, for the tardiness factor $\tau \in \{0.2, 0.4, 0.6, 0.8, 1.0\}$ and the relative range of due dates $RDD \in \{0.2, 0.4, 0.6, 0.8, 1.0\}$ (given in the first line of each file). A large $\tau$ gives tight due dates; due dates can be 0. These rules hold on all the instances.
* Reference values: the optimal values of Tanaka and Araki (2008), with the running times of their algorithm (column `tanaka2008 / Time`).
* Time limit of the CSV file: 10 s (a choice of the repository, not of the paper).
* Results in the repository: [local search](algorithms/local_search.md).

## Pessoa et al. (2010): $P \mid\mid \sum w_j T_j$

* Archive `pessoa2010`, format `json`, `data/data_identical_twt.csv`.
* Origin: the instances of the branch-cut-and-price algorithms of Pessoa et al. (2010) and Oliveira and Pessoa (2020), derived from the instances of $1 \mid\mid \sum w_j T_j$ of the OR-Library (Potts and Van Wassenhove, 1985; files `wt40.txt`, `wt50.txt` and `wt100.txt` of https://people.brunel.ac.uk/~mastjjb/jeb/orlib/wtinfo.html, copied in `data/pessoa2010/orlib/`).
* Designed for: total weighted tardiness on identical parallel machines, without release dates nor setup times.
* Size: $n \in \{40, 50, 100\}$ jobs, $m \in \{2, 4\}$ machines, 25 instances for each $(n, m)$, 150 in total. Path: `pessoa2010/n=<n>/m=<m>/wt<n>-<m>m-<k>.json`, $k \in \{1, 6, \dots, 121\}$.
* Generation (`scripts/generate_pessoa2010.py`): the first instance of each group of five OR-Library instances (numbers 1, 6, ..., 121; the 25 groups are the 25 combinations of the due date parameters), with the due dates divided by $m$ and rounded down. In the OR-Library instances, the processing times are uniform in $[1, 100]$, the weights in $[1, 10]$, and the due dates are generated as for the instances of Tanaka and Araki (2008), with the total processing time $P = \sum_j p_j$ (Potts and Van Wassenhove, 1985).
* Reference values: Tables 1 to 6 of Pessoa et al. (2010): the optimal values (when unknown, 15 instances with 100 jobs, the best known value and, as bound, their root bound); the value of their initial heuristic (`pessoa2010 / Upper bound`), the bound of their first column generation (`pessoa2010 / First LP bound`) and their root bound with the extended capacity cuts (`pessoa2010 / Root bound`). The first LP bounds of `wt40-4m-96` (54158, above the optimal value 36266) and of `wt100-4m-26` (143, above the optimal value 141) are probably typos of the paper. Oliveira and Pessoa (2020) solve 146 of the 150 instances, but their values (online supplement) are not in the CSV file.
* Time limit of the CSV file: 600 s (a choice of the repository).
* No result in the repository yet.

## Cicirello (2003): $1 \mid s_{ij} \mid \sum w_j T_j$

* Archive `cicirello2003`, format `cicirello2003`, `data/data_single_twt_setup_times.csv`.
* Origin: the benchmark library of Cicirello (2003), MIT License (`data/cicirello2003/LICENSE`); see https://www.cicirello.org/datasets/wtsds/.
* Designed for: total weighted tardiness on a single machine with sequence-dependent setup times, as a benchmark for heuristics and stochastic search. Cicirello's best known values were improved by many heuristics, then proved optimal by Tanaka and Araki (2013).
* Size: 60 jobs; 10 instances for each of the 12 combinations of the parameters, i.e. 120 instances `wt_sds_<1..120>.instance`.
* Generation: procedure of Lee, Bhaskaran and Pinedo (1997), whose instances were not public, with three parameters: the due date tightness factor $\tau \in \{0.3, 0.6, 0.9\}$, the due date range factor $R \in \{0.25, 0.75\}$ and the setup time severity factor $\eta \in \{0.25, 0.75\}$. The parameters of each instance are given in its header. Observed in the files:
  * processing times in $[50, 150]$ (mean $\bar p = 100$);
  * weights in $[0, 10]$: some jobs have a zero weight;
  * setup times in $[0, 2 \bar s]$ with $\bar s = \eta \bar p$ (25 or 75), including the setup time of the first job (line `-1 j s` of the file);
  * the makespan estimate $C_{\max} = n(\bar p + 0.3 \bar s)$ (6,450 or 7,350), the mean due date $\bar d = (1 - \tau) C_{\max}$, and due dates uniform in $[(1 - R) \bar d, \bar d]$ with probability $\tau$ and in $[\bar d, \bar d + R (C_{\max} - \bar d)]$ otherwise (a fraction $\tau$ of the due dates is below $\bar d$).
* Instances by parameters: 1–40 have $\tau = 0.3$ (loose due dates), 41–80 $\tau = 0.6$, 81–120 $\tau = 0.9$ (tight); within each group of 40, $(R, \eta) = (0.25, 0.25), (0.25, 0.75), (0.75, 0.25), (0.75, 0.75)$ for blocks of 10. Many loose instances have an optimal value of 0 (22 of the 40), and they are the hardest for exact algorithms: Tanaka and Araki (2013) needed the improvements of their Section 5, and up to several weeks for two of them.
* Reference values: the optimal values of Tanaka and Araki (2013).
* Time limit of the CSV file: 60 s (a choice of the repository).
* Results in the repository: [local search](algorithms/local_search.md), [successive sublimation dynamic programming](algorithms/successive_sublimation_dynamic_programming.md).

## Vallada and Ruiz (2011): $R \mid s_{ijk} \mid C_{\max}$

* Archive `vallada2011`, format `vallada2011`, `data/data_unrelated_makespan_setup_times.csv`.
* Origin: the instances of the genetic algorithm of Vallada and Ruiz (2011).
* Designed for: makespan on unrelated parallel machines with machine- and sequence-dependent setup times.
* Size:
  * small: $n \in \{6, 8, 10, 12\}$ jobs, $m \in \{2, 3, 4, 5\}$ machines, 640 instances;
  * large: $n \in \{50, 100, 150, 200, 250\}$ jobs, $m \in \{10, 15, 20, 25, 30\}$ machines, 1,000 instances.

  10 instances for each combination of $n$, $m$ and the range of the setup times. Path: `vallada2011/<small|large>/I_<n>_<m>_S_1-<s_max>_<instance>.txt`.
* Generation: integer processing times uniform in $[1, 100]$ (observed in the files), setup times uniform in $[1, s_{\max}]$ with $s_{\max} \in \{9, 49, 99, 124\}$, i.e. setup times of about 10%, 50%, 100% and 125% of the processing times. The files also give a setup time of 0 between a job and itself, which is not used. There is no setup time before the first job of a machine.
* Reference values: the optimal values of the small instances and the best known values of the large instances given by Vallada and Ruiz (2011). The best known values of the large instances date from 2011 and have been improved since.
* Time limit of the CSV file: $n \cdot (m / 2) \cdot 50$ ms, the stopping criterion of Vallada and Ruiz (2011) with $t = 50$.
* No algorithm of the repository supports the makespan with setup times yet (see the [roadmap](roadmap.md)).

## References

* A. Kramer, M. Dell'Amico, D. Feillet and M. Iori (2020). Scheduling jobs with release dates on identical parallel machines by minimizing the total weighted completion time. *Computers & Operations Research*, 123, 105018. [doi:10.1016/j.cor.2020.105018](https://doi.org/10.1016/j.cor.2020.105018)
* R. Nessah, F. Yalaoui and C. Chu (2008). A branch-and-bound algorithm to minimize total weighted completion time on identical parallel machines with job release dates. *Computers & Operations Research*, 35(4), 1176–1190. [doi:10.1016/j.cor.2006.07.010](https://doi.org/10.1016/j.cor.2006.07.010)
* S. Tanaka and M. Araki (2008). A branch and bound algorithm with Lagrangian relaxation to minimize total tardiness on identical parallel machines. *International Journal of Production Economics*, 113(1), 446–458. [doi:10.1016/j.ijpe.2007.10.006](https://doi.org/10.1016/j.ijpe.2007.10.006)
* C. N. Potts and L. N. Van Wassenhove (1985). A branch and bound algorithm for the total weighted tardiness problem. *Operations Research*, 33(2), 363–377. [doi:10.1287/opre.33.2.363](https://doi.org/10.1287/opre.33.2.363)
* A. Pessoa, E. Uchoa, M. Poggi de Aragão and R. Rodrigues (2010). Exact algorithm over an arc-time-indexed formulation for parallel machine scheduling problems. *Mathematical Programming Computation*, 2, 259–290. [doi:10.1007/s12532-010-0019-z](https://doi.org/10.1007/s12532-010-0019-z)
* D. Oliveira and A. Pessoa (2020). An improved branch-cut-and-price algorithm for parallel machine scheduling problems. *INFORMS Journal on Computing*, 32(1), 90–100. [doi:10.1287/ijoc.2018.0854](https://doi.org/10.1287/ijoc.2018.0854)
* V. A. Cicirello (2003). Weighted tardiness scheduling with sequence-dependent setups: a benchmark library. Technical report, Intelligent Coordination and Logistics Laboratory, Robotics Institute, Carnegie Mellon University.
* Y. H. Lee, K. Bhaskaran and M. Pinedo (1997). A heuristic to minimize the total weighted tardiness with sequence-dependent setups. *IIE Transactions*, 29(1), 45–52. [doi:10.1080/07408179708966311](https://doi.org/10.1080/07408179708966311)
* S. Tanaka and M. Araki (2013). An exact algorithm for the single-machine total weighted tardiness problem with sequence-dependent setup times. *Computers & Operations Research*, 40(1), 344–352. [doi:10.1016/j.cor.2012.07.004](https://doi.org/10.1016/j.cor.2012.07.004)
* E. Vallada and R. Ruiz (2011). A genetic algorithm for the unrelated parallel machine scheduling problem with sequence dependent setup times. *European Journal of Operational Research*, 211(3), 612–622. [doi:10.1016/j.ejor.2011.01.011](https://doi.org/10.1016/j.ejor.2011.01.011)
