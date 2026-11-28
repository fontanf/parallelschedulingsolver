"""Generate the instances of Pessoa et al. (2010) for P||sum w_j T_j.

From the instances of 1||sum w_j T_j of the OR-Library (Potts and Van
Wassenhove, 1985; files data/pessoa2010/orlib/wt<n>.txt: for each of the 125
instances, the n processing times, the n weights and the n due dates), for
n in {40, 50, 100} and m in {2, 4}: the first instance of each group of five
(numbers 1, 6, ..., 121), with the due dates divided by m and rounded down.
Instance k with n jobs and m machines is written in
data/pessoa2010/n=<n>/m=<m>/wt<n>-<m>m-<k>.json.

A. Pessoa, E. Uchoa, M. Poggi de Aragão, R. Rodrigues (2010). Exact
algorithm over an arc-time-indexed formulation for parallel machine
scheduling problems. Mathematical Programming Computation, 2, 259-290.
"""

import json
import pathlib


DIRECTORY = pathlib.Path("data") / "pessoa2010"

for n in [40, 50, 100]:
    with open(DIRECTORY / "orlib" / f"wt{n}.txt", "r") as file:
        values = [int(value) for value in file.read().split()]
    assert len(values) == 125 * 3 * n
    for k in range(1, 126, 5):
        offset = (k - 1) * 3 * n
        processing_times = values[offset:offset + n]
        weights = values[offset + n:offset + 2 * n]
        due_dates = values[offset + 2 * n:offset + 3 * n]
        for m in [2, 4]:
            instance = {
                "objective": "Total tardiness",
                "number_of_machines": m,
                "jobs": [
                    {
                        "processing_times": [processing_times[j]] * m,
                        "weight": weights[j],
                        "due_date": due_dates[j] // m,
                        "release_date": 0,
                    }
                    for j in range(n)
                ],
            }
            path = DIRECTORY / f"n={n}" / f"m={m}" / f"wt{n}-{m}m-{k}.json"
            path.parent.mkdir(parents=True, exist_ok=True)
            with open(path, "w") as file:
                json.dump(instance, file, indent=4, sort_keys=True)
                file.write("\n")
