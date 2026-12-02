"""Generate instances as those of Kramer et al. (2020) for P|r_j|sum w_j C_j.

The instances of the paper are not public; these ones follow its generation
scheme, a generalization of the one of Nessah et al. (2008): the processing
times are uniform in [1, p_max], the weights in [1, w_max], and the release
dates in [0, alpha n p_mean / m], where p_mean = (1 + p_max) / 2 is the mean
processing time (50.5 in the papers, whose formula is given for p_max = 100;
scaling it with p_max for p_max = 1000 is an assumption of this script), for
    alpha in {0.2, 0.6, 1.0, 1.5, 2.0, 3.0},
    p_max in {100, 1000},
    w_max = 10,
    n in {20, 50, 100, 125, 150, 200},
    m in {2, 3, 5, 10},
5 instances for each combination: 1440 instances. All the values are
integers (the release dates are rounded down).

Instance k in {1, ..., 5} is written in
data/kramer2020/pmax=<p_max>/n=<n>/m=<m>/n<n>-m<m>-a<alpha>-p<p_max>-<k>.json.

A. Kramer, M. Dell'Amico, D. Feillet, M. Iori (2020). Scheduling jobs with
release dates on identical parallel machines by minimizing the total weighted
completion time. Computers & Operations Research, 123, 105018.

R. Nessah, F. Yalaoui, C. Chu (2008). A branch-and-bound algorithm to
minimize total weighted completion time on identical parallel machines with
job release dates. Computers & Operations Research, 35(4), 1176-1190.
"""

import json
import pathlib
import random


DIRECTORY = pathlib.Path("data") / "kramer2020"

ALPHAS = [0.2, 0.6, 1.0, 1.5, 2.0, 3.0]
MAXIMUM_PROCESSING_TIMES = [100, 1000]
MAXIMUM_WEIGHT = 10
NUMBERS_OF_JOBS = [20, 50, 100, 125, 150, 200]
NUMBERS_OF_MACHINES = [2, 3, 5, 10]
NUMBER_OF_INSTANCES = 5

generator = random.Random(0)
for p_max in MAXIMUM_PROCESSING_TIMES:
    p_mean = (1 + p_max) / 2
    for n in NUMBERS_OF_JOBS:
        for m in NUMBERS_OF_MACHINES:
            for alpha in ALPHAS:
                for k in range(1, NUMBER_OF_INSTANCES + 1):
                    release_date_max = alpha * n * p_mean / m
                    jobs = []
                    for _ in range(n):
                        p = generator.randint(1, p_max)
                        jobs.append({
                            "processing_times": [p] * m,
                            "weight": generator.randint(1, MAXIMUM_WEIGHT),
                            "release_date": int(generator.uniform(
                                0, release_date_max)),
                        })
                    instance = {
                        "objective": "Total flow time",
                        "number_of_machines": m,
                        "jobs": jobs,
                    }
                    path = (DIRECTORY
                            / f"pmax={p_max}" / f"n={n}" / f"m={m}"
                            / f"n{n}-m{m}-a{alpha}-p{p_max}-{k}.json")
                    path.parent.mkdir(parents=True, exist_ok=True)
                    with open(path, "w") as file:
                        json.dump(instance, file, indent=4, sort_keys=True)
                        file.write("\n")
