#include "parallelschedulingsolver/algorithms/branch_and_bound_list_scheduling.hpp"

#include "parallelschedulingsolver/algorithms/local_search.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

using namespace parallelschedulingsolver;

namespace
{

/** Tolerance on the Lagrangian bounds. */
constexpr double TOLERANCE = 1e-6;

/** Due date of a job without due date: it is never tardy. */
constexpr Time NO_DUE_DATE = std::numeric_limits<Time>::max() / 4;

class BranchAndBoundListScheduling
{

public:

    BranchAndBoundListScheduling(
            const Instance& instance,
            const BranchAndBoundListSchedulingParameters& parameters,
            BranchAndBoundListSchedulingOutput& output,
            AlgorithmFormatter& algorithm_formatter):
        instance_(instance),
        parameters_(parameters),
        output_(output),
        algorithm_formatter_(algorithm_formatter) { }

    void run();

private:

    /*
     * Problem.
     */

    /** Check that the instance is supported. */
    void check_instance() const;

    /**
     * Remove the jobs that are on time in any list schedule (Tanaka and
     * Araki, 2008, Appendix B): a job of a list schedule completes at most
     * at sum_i p_i / m + (m - 1) p_j / m (Corollary 1).
     */
    void remove_on_time_jobs();

    /** Tardiness of job j completed at t. */
    Time tardiness(JobId job_id, Time t) const { return (std::max)((Time)0, t - due_dates_[job_id]); }

    /**
     * Solution of the instance from a priority list of the jobs of the
     * problem, followed by the removed jobs.
     */
    Solution build_solution(const std::vector<JobId>& list) const;

    void update_upper_bound(
            const std::vector<JobId>& list,
            const std::string& s);

    void update_upper_bound(
            const Solution& solution,
            const std::string& s);

    void update_lower_bound(
            Time bound,
            const std::string& s);

    /*
     * Lagrangian relaxation of the capacity constraints.
     */

    /**
     * Value of the Lagrangian relaxation for some multipliers, and the
     * start time of each job in its solution.
     */
    double lagrangian_relaxation(
            const std::vector<double>& multipliers,
            std::vector<Time>& start_times) const;

    /**
     * Priority list from the start times of a solution of the Lagrangian
     * relaxation (Tanaka and Araki, 2008, Section 4.1, after Luh et al.,
     * 1990).
     */
    std::vector<JobId> lagrangian_heuristic(const std::vector<Time>& start_times) const;

    /** Subgradient optimization at the root. */
    void subgradient_optimization();

    /*
     * Branch-and-bound.
     */

    /** True if job w can't be after job j (completed at C_j) on a machine. */
    bool dominated(
            JobId job_id_w,
            JobId job_id_j,
            Time completion_time_j,
            Time start_time_w) const;

    /** Machine available first. */
    MachineId next_machine() const
    {
        return std::min_element(machine_times_.begin(), machine_times_.end()) - machine_times_.begin();
    }

    void schedule(JobId job_id);

    void unschedule(JobId job_id);

    /**
     * Earliest start times of the unscheduled jobs, restricted by the
     * dominance conditions; -1 if a job can't be scheduled.
     */
    void earliest_start_times(std::vector<Time>& earliest_start_times) const;

    /** Lower bound of the total tardiness of the unscheduled jobs. */
    double lower_bound() const;

    /** Candidates for the next job of the list. */
    std::vector<JobId> candidates() const;

    void search();

    const Instance& instance_;

    const BranchAndBoundListSchedulingParameters& parameters_;

    BranchAndBoundListSchedulingOutput& output_;

    AlgorithmFormatter& algorithm_formatter_;

    /** Number of machines. */
    MachineId m_ = 0;

    /** Number of jobs of the problem (without the removed jobs). */
    JobId n_ = 0;

    /** Job of the instance of each job of the problem. */
    std::vector<JobId> instance_job_ids_;

    /** Removed jobs, in the order in which they are added at the end of the lists. */
    std::vector<JobId> removed_job_ids_;

    std::vector<Time> processing_times_;

    std::vector<Time> due_dates_;

    /** Latest start time of each job in a list schedule. */
    std::vector<Time> latest_start_times_;

    /** Largest completion time minus one. */
    Time t_max_ = 0;

    /** Jobs by shortest processing time first. */
    std::vector<JobId> spt_order_;

    /** Position of each job in 'spt_order_'. */
    std::vector<JobId> spt_ranks_;

    /** Multipliers of the root. */
    std::vector<double> multipliers_;

    /** Sum of the multipliers from t to t_max. */
    std::vector<double> multiplier_suffix_sums_;

    /**
     * For each job and each earliest start time r, the smallest value of
     * its Lagrangian subproblem with a start time in [r, E_j].
     */
    std::vector<std::vector<double>> best_costs_;

    /** Upper bound (value of the best schedule). */
    Time upper_bound_ = std::numeric_limits<Time>::max();

    /** Lower bound. */
    Time lower_bound_ = 0;

    /*
     * State of the search.
     */

    std::vector<Time> machine_times_;

    std::vector<std::vector<JobId>> machine_job_ids_;

    std::vector<Time> completion_times_;

    std::vector<char> scheduled_;

    std::vector<JobId> list_;

    Time current_tardiness_ = 0;

    bool end_ = false;

};

void BranchAndBoundListScheduling::check_instance() const
{
    if (instance_.objective() != Objective::TotalTardiness) {
        throw std::invalid_argument(
                FUNC_SIGNATURE + ": "
                "only the total tardiness objective is supported.");
    }
    if (instance_.has_setup_times()) {
        throw std::invalid_argument(
                FUNC_SIGNATURE + ": "
                "setup times are not supported.");
    }
    if (instance_.has_rejection_costs()) {
        throw std::invalid_argument(
                FUNC_SIGNATURE + ": "
                "rejection costs are not supported.");
    }
    for (JobId job_id = 0; job_id < instance_.number_of_jobs(); ++job_id) {
        const Job& job = instance_.job(job_id);
        if (job.release_date != 0) {
            throw std::invalid_argument(
                    FUNC_SIGNATURE + ": "
                    "release dates are not supported.");
        }
        if (job.weight != 1) {
            throw std::invalid_argument(
                    FUNC_SIGNATURE + ": "
                    "weights are not supported.");
        }
        for (MachineId machine_id = 1; machine_id < instance_.number_of_machines(); ++machine_id) {
            if (job.processing_times[machine_id] != job.processing_times[0]) {
                throw std::invalid_argument(
                        FUNC_SIGNATURE + ": "
                        "only identical machines are supported.");
            }
        }
    }
}

void BranchAndBoundListScheduling::remove_on_time_jobs()
{
    JobId n = instance_.number_of_jobs();
    std::vector<char> removed(n, 0);
    Time total = 0;
    for (JobId job_id = 0; job_id < n; ++job_id)
        total += instance_.job(job_id).processing_times[0];
    for (;;) {
        bool found = false;
        for (JobId job_id = 0; job_id < n; ++job_id) {
            if (removed[job_id])
                continue;
            const Job& job = instance_.job(job_id);
            Time p = job.processing_times[0];
            // d_j >= sum_i p_i / m + (m - 1) p_j / m.
            if (job.due_date < 0
                    || (double)m_ * job.due_date >= (double)total + (double)(m_ - 1) * p) {
                removed[job_id] = 1;
                total -= p;
                // The jobs removed later are before it in the list.
                removed_job_ids_.insert(removed_job_ids_.begin(), job_id);
                found = true;
                break;
            }
        }
        if (!found)
            break;
    }
    for (JobId job_id = 0; job_id < n; ++job_id) {
        if (removed[job_id])
            continue;
        const Job& job = instance_.job(job_id);
        instance_job_ids_.push_back(job_id);
        processing_times_.push_back(job.processing_times[0]);
        due_dates_.push_back((job.due_date < 0)? NO_DUE_DATE: job.due_date);
    }
    n_ = instance_job_ids_.size();
    output_.number_of_removed_jobs = removed_job_ids_.size();
}

Solution BranchAndBoundListScheduling::build_solution(const std::vector<JobId>& list) const
{
    SolutionBuilder solution_builder;
    solution_builder.set_instance(instance_);
    std::vector<Time> times(m_, 0);
    auto append = [&](JobId instance_job_id)
    {
        MachineId machine_id = std::min_element(times.begin(), times.end()) - times.begin();
        solution_builder.append_job_to_machine(machine_id, instance_job_id, times[machine_id]);
        times[machine_id] += instance_.job(instance_job_id).processing_times[machine_id];
    };
    for (JobId job_id: list)
        append(instance_job_ids_[job_id]);
    for (JobId job_id: removed_job_ids_)
        append(job_id);
    return solution_builder.build();
}

void BranchAndBoundListScheduling::update_upper_bound(
        const Solution& solution,
        const std::string& s)
{
    Time value = (Time)solution.objective_value();
    if (value >= upper_bound_)
        return;
    upper_bound_ = value;
    algorithm_formatter_.update_solution(solution, s);
}

void BranchAndBoundListScheduling::update_upper_bound(
        const std::vector<JobId>& list,
        const std::string& s)
{
    update_upper_bound(build_solution(list), s);
}

void BranchAndBoundListScheduling::update_lower_bound(
        Time bound,
        const std::string& s)
{
    bound = (std::min)(bound, upper_bound_);
    if (bound <= lower_bound_)
        return;
    lower_bound_ = bound;
    algorithm_formatter_.update_total_tardiness_bound(bound, s);
}

////////////////////////////////////////////////////////////////////////////////
////////////////////////////// Lagrangian relaxation ///////////////////////////
////////////////////////////////////////////////////////////////////////////////

double BranchAndBoundListScheduling::lagrangian_relaxation(
        const std::vector<double>& multipliers,
        std::vector<Time>& start_times) const
{
    // F(mu) = - m sum_t mu_t + sum_j min_{0 <= t <= E_j} (T_j(t + p_j) + sum_{s = t}^{t + p_j - 1} mu_s).
    std::vector<double> prefix_sums(t_max_ + 2, 0);
    for (Time t = 0; t <= t_max_; ++t)
        prefix_sums[t + 1] = prefix_sums[t] + multipliers[t];
    double value = -(double)m_ * prefix_sums[t_max_ + 1];
    start_times.assign(n_, 0);
    for (JobId job_id = 0; job_id < n_; ++job_id) {
        Time p = processing_times_[job_id];
        double best = std::numeric_limits<double>::infinity();
        for (Time t = 0; t <= latest_start_times_[job_id]; ++t) {
            double cost = tardiness(job_id, t + p) + prefix_sums[t + p] - prefix_sums[t];
            if (cost < best) {
                best = cost;
                start_times[job_id] = t;
            }
        }
        value += best;
    }
    return value;
}

std::vector<JobId> BranchAndBoundListScheduling::lagrangian_heuristic(
        const std::vector<Time>& start_times) const
{
    // Jobs by start time in the relaxation; each job on the machine
    // available first. When several jobs should have started before the
    // machine is available (conflict): a tardy one with the smallest
    // processing time if any, otherwise the one completed the closest to
    // its due date.
    std::vector<JobId> job_ids(n_);
    std::iota(job_ids.begin(), job_ids.end(), 0);
    std::sort(job_ids.begin(), job_ids.end(), [&start_times](JobId j1, JobId j2)
            {
                return start_times[j1] < start_times[j2];
            });
    std::vector<Time> times(m_, 0);
    std::vector<char> done(n_, 0);
    std::vector<JobId> list;
    for (JobId pos = 0; pos < n_; ++pos) {
        MachineId machine_id = std::min_element(times.begin(), times.end()) - times.begin();
        Time t = times[machine_id];
        JobId best_job_id = -1;
        bool best_tardy = false;
        for (JobId job_id: job_ids) {
            if (done[job_id] || start_times[job_id] >= t)
                continue;
            Time completion = t + processing_times_[job_id];
            bool tardy = (completion > due_dates_[job_id]);
            if (best_job_id == -1) {
                best_job_id = job_id;
                best_tardy = tardy;
                continue;
            }
            if (tardy != best_tardy) {
                if (tardy) {
                    best_job_id = job_id;
                    best_tardy = true;
                }
                continue;
            }
            if (tardy) {
                if (processing_times_[job_id] < processing_times_[best_job_id])
                    best_job_id = job_id;
            } else {
                Time slack = due_dates_[job_id] - completion;
                Time best_slack = due_dates_[best_job_id] - (t + processing_times_[best_job_id]);
                if (slack < best_slack)
                    best_job_id = job_id;
            }
        }
        if (best_job_id == -1) {
            // No conflict: the job of smallest start time.
            for (JobId job_id: job_ids) {
                if (!done[job_id]) {
                    best_job_id = job_id;
                    break;
                }
            }
        }
        done[best_job_id] = 1;
        list.push_back(best_job_id);
        times[machine_id] += processing_times_[best_job_id];
    }
    return list;
}

void BranchAndBoundListScheduling::subgradient_optimization()
{
    // Tanaka and Araki (2008), Section 4.1: initial multipliers 1, step size
    // parameter 2, divided by 0.99 after 20 iterations without improvement,
    // stop after 600 iterations without improvement or when the step size
    // parameter is smaller than 1e-4.
    std::vector<double> multipliers(t_max_ + 1, 1.0);
    multipliers_ = multipliers;
    double best_value = -std::numeric_limits<double>::infinity();
    double step_size_parameter = 2.0;
    Counter number_of_iterations_without_improvement = 0;
    std::vector<Time> start_times;
    for (;;) {
        if (parameters_.timer.needs_to_end())
            break;
        output_.number_of_subgradient_iterations++;
        double value = lagrangian_relaxation(multipliers, start_times);
        if (value > best_value + TOLERANCE) {
            best_value = value;
            multipliers_ = multipliers;
            number_of_iterations_without_improvement = 0;
            update_lower_bound((Time)std::ceil(value - TOLERANCE), "lagrangian relaxation");
        } else {
            number_of_iterations_without_improvement++;
            if (number_of_iterations_without_improvement % 20 == 0)
                step_size_parameter *= 0.99;
        }
        update_upper_bound(lagrangian_heuristic(start_times), "lagrangian heuristic");
        if ((double)upper_bound_ - best_value < 1 - TOLERANCE
                || number_of_iterations_without_improvement >= 600
                || step_size_parameter < 1e-4) {
            break;
        }

        // Subgradient: number of jobs in process at t minus m.
        std::vector<double> subgradient(t_max_ + 1, -(double)m_);
        for (JobId job_id = 0; job_id < n_; ++job_id)
            for (Time t = start_times[job_id]; t < start_times[job_id] + processing_times_[job_id]; ++t)
                subgradient[t] += 1;
        double norm = 0;
        for (double g: subgradient)
            norm += g * g;
        if (norm == 0)
            break;
        double step = step_size_parameter * ((double)upper_bound_ - value) / norm;
        for (Time t = 0; t <= t_max_; ++t)
            multipliers[t] = (std::max)(0.0, multipliers[t] + step * subgradient[t]);
    }
    output_.root_bound = best_value;
}

////////////////////////////////////////////////////////////////////////////////
///////////////////////////////// Branch-and-bound /////////////////////////////
////////////////////////////////////////////////////////////////////////////////

bool BranchAndBoundListScheduling::dominated(
        JobId job_id_w,
        JobId job_id_j,
        Time completion_time_j,
        Time start_time_w) const
{
    // Emmons' conditions (Tanaka and Araki, 2008, Corollary 2) broken by job
    // w after job j on the same machine, w started at 'start_time_w' or
    // before.
    Time p_w = processing_times_[job_id_w];
    Time p_j = processing_times_[job_id_j];
    Time d_w = due_dates_[job_id_w];
    Time d_j = due_dates_[job_id_j];
    if (p_w < p_j)
        return d_w <= (std::max)(completion_time_j, d_j);
    if (p_w > p_j)
        return d_j > (std::max)(start_time_w + p_w - p_j, d_w);
    return d_w < d_j;
}

void BranchAndBoundListScheduling::schedule(JobId job_id)
{
    MachineId machine_id = next_machine();
    machine_times_[machine_id] += processing_times_[job_id];
    completion_times_[job_id] = machine_times_[machine_id];
    machine_job_ids_[machine_id].push_back(job_id);
    scheduled_[job_id] = 1;
    list_.push_back(job_id);
    current_tardiness_ += tardiness(job_id, completion_times_[job_id]);
}

void BranchAndBoundListScheduling::unschedule(JobId job_id)
{
    MachineId machine_id = -1;
    for (MachineId k = 0; k < m_; ++k)
        if (!machine_job_ids_[k].empty() && machine_job_ids_[k].back() == job_id)
            machine_id = k;
    current_tardiness_ -= tardiness(job_id, completion_times_[job_id]);
    machine_job_ids_[machine_id].pop_back();
    machine_times_[machine_id] -= processing_times_[job_id];
    scheduled_[job_id] = 0;
    list_.pop_back();
}

void BranchAndBoundListScheduling::earliest_start_times(
        std::vector<Time>& earliest_start_times) const
{
    // Tanaka and Araki (2008), Section 4.4, (31): the smallest, over the
    // machines on which job u can be scheduled after the jobs of the
    // machine, of the availability of the machine and of d_j + p_j - p_u
    // for the jobs j of the machine with p_u > p_j and d_u < d_j.
    earliest_start_times.assign(n_, -1);
    Time t_min = *std::min_element(machine_times_.begin(), machine_times_.end());
    for (JobId job_id_u = 0; job_id_u < n_; ++job_id_u) {
        if (scheduled_[job_id_u])
            continue;
        if (!parameters_.dominance) {
            earliest_start_times[job_id_u] = t_min;
            continue;
        }
        Time p_u = processing_times_[job_id_u];
        Time d_u = due_dates_[job_id_u];
        Time best = -1;
        for (MachineId machine_id = 0; machine_id < m_; ++machine_id) {
            Time r = machine_times_[machine_id];
            bool allowed = true;
            for (JobId job_id_j: machine_job_ids_[machine_id]) {
                Time p_j = processing_times_[job_id_j];
                Time d_j = due_dates_[job_id_j];
                if ((p_u < p_j && d_u <= (std::max)(completion_times_[job_id_j], d_j))
                        || (p_u == p_j && d_u < d_j)) {
                    allowed = false;
                    break;
                }
                if (p_u > p_j && d_u < d_j)
                    r = (std::max)(r, d_j + p_j - p_u);
            }
            if (allowed && (best == -1 || r < best))
                best = r;
        }
        earliest_start_times[job_id_u] = best;
    }
}

double BranchAndBoundListScheduling::lower_bound() const
{
    // First bound: the tardiness of the jobs that are tardy in the shortest
    // processing time order (Tanaka and Araki, 2008, Section 4.4).
    double bound_spt = 0;
    {
        std::vector<Time> times = machine_times_;
        for (JobId job_id: spt_order_) {
            if (scheduled_[job_id])
                continue;
            MachineId machine_id = std::min_element(times.begin(), times.end()) - times.begin();
            Time completion = times[machine_id] + processing_times_[job_id];
            if (completion < due_dates_[job_id])
                continue;
            bound_spt += completion - due_dates_[job_id];
            times[machine_id] = completion;
        }
    }
    if (!parameters_.lagrangian_bound)
        return bound_spt;

    // Second bound: the Lagrangian relaxation of the capacity constraints
    // of the unscheduled jobs, with the multipliers of the root, for t at
    // least the smallest earliest start time:
    //     sum_u min_{r_u <= t <= E_u} (T_u(t + p_u) + sum_{s = t}^{t + p_u - 1} mu_s)
    //     - sum_{t >= r_min} mu_t Q_t,
    // with Q_t the number of machines available at t.
    std::vector<Time> earliest_starts;
    earliest_start_times(earliest_starts);
    double bound_lagrangian = 0;
    Time r_min = std::numeric_limits<Time>::max();
    for (JobId job_id = 0; job_id < n_; ++job_id) {
        if (scheduled_[job_id])
            continue;
        Time r = earliest_starts[job_id];
        if (r == -1 || r > latest_start_times_[job_id])
            return std::numeric_limits<double>::infinity();
        bound_lagrangian += best_costs_[job_id][r];
        r_min = (std::min)(r_min, r);
    }
    for (MachineId machine_id = 0; machine_id < m_; ++machine_id) {
        Time t = (std::max)(machine_times_[machine_id], r_min);
        if (t <= t_max_)
            bound_lagrangian -= multiplier_suffix_sums_[t];
    }
    return (std::max)(bound_spt, bound_lagrangian);
}

std::vector<JobId> BranchAndBoundListScheduling::candidates() const
{
    MachineId machine_id_next = next_machine();
    Time t = machine_times_[machine_id_next];

    // Symmetry: the jobs that start at the same time are on different
    // identical machines, and their order in the list doesn't change the
    // schedule (up to the indices of the machines): they are in the
    // shortest processing time order.
    JobId minimum_rank = 0;
    if (!list_.empty()) {
        JobId job_id_last = list_.back();
        if (completion_times_[job_id_last] - processing_times_[job_id_last] == t)
            minimum_rank = spt_ranks_[job_id_last] + 1;
    }

    std::vector<JobId> candidates;
    if (!parameters_.dominance) {
        for (JobId job_id: spt_order_)
            if (!scheduled_[job_id] && spt_ranks_[job_id] >= minimum_rank)
                candidates.push_back(job_id);
        return candidates;
    }

    // For each unscheduled job w, the number of machines other than the
    // next one on which it breaks a dominance condition (Rule 2), and
    // whether it breaks one on the next machine.
    std::vector<MachineId> number_of_blocked_machines(n_, 0);
    std::vector<char> blocked_next(n_, 0);
    for (JobId job_id_w = 0; job_id_w < n_; ++job_id_w) {
        if (scheduled_[job_id_w])
            continue;
        for (MachineId machine_id = 0; machine_id < m_; ++machine_id) {
            bool blocked = false;
            for (JobId job_id_j: machine_job_ids_[machine_id]) {
                if (dominated(job_id_w, job_id_j, completion_times_[job_id_j], latest_start_times_[job_id_w])) {
                    blocked = true;
                    break;
                }
            }
            if (machine_id == machine_id_next) {
                blocked_next[job_id_w] = blocked;
            } else if (blocked) {
                number_of_blocked_machines[job_id_w]++;
            }
        }
    }

    for (JobId job_id_u: spt_order_) {
        if (scheduled_[job_id_u] || spt_ranks_[job_id_u] < minimum_rank)
            continue;

        // Rule 1: job u can be scheduled after the jobs of the next machine.
        bool ok = true;
        for (JobId job_id_j: machine_job_ids_[machine_id_next]) {
            if (dominated(job_id_u, job_id_j, completion_times_[job_id_j], t)) {
                ok = false;
                break;
            }
        }
        if (!ok)
            continue;

        // Rule 2: no other unscheduled job breaks a dominance condition on
        // all the machines once job u is scheduled.
        Time completion_time_u = t + processing_times_[job_id_u];
        for (JobId job_id_w = 0; job_id_w < n_ && ok; ++job_id_w) {
            if (scheduled_[job_id_w] || job_id_w == job_id_u)
                continue;
            if (number_of_blocked_machines[job_id_w] != m_ - 1)
                continue;
            if (blocked_next[job_id_w]
                    || dominated(job_id_w, job_id_u, completion_time_u, latest_start_times_[job_id_w])) {
                ok = false;
            }
        }
        if (ok)
            candidates.push_back(job_id_u);
    }
    return candidates;
}

void BranchAndBoundListScheduling::search()
{
    output_.number_of_nodes++;
    if (output_.number_of_nodes % 1024 == 0 && parameters_.timer.needs_to_end())
        end_ = true;
    if (end_)
        return;
    if ((JobId)list_.size() == n_) {
        if (current_tardiness_ < upper_bound_)
            update_upper_bound(list_, "branch-and-bound");
        return;
    }

    // Fathoming test (Lemma 1): if all the unscheduled jobs are tardy in the
    // shortest processing time order, it is optimal. Its schedule is a
    // solution.
    {
        std::vector<Time> times = machine_times_;
        Time value = current_tardiness_;
        bool all_tardy = true;
        for (JobId job_id: spt_order_) {
            if (scheduled_[job_id])
                continue;
            MachineId machine_id = std::min_element(times.begin(), times.end()) - times.begin();
            times[machine_id] += processing_times_[job_id];
            if (times[machine_id] < due_dates_[job_id])
                all_tardy = false;
            value += tardiness(job_id, times[machine_id]);
        }
        if (value < upper_bound_) {
            std::vector<JobId> list = list_;
            for (JobId job_id: spt_order_)
                if (!scheduled_[job_id])
                    list.push_back(job_id);
            update_upper_bound(list, "shortest processing time");
        }
        if (all_tardy)
            return;
    }

    // Lower bound.
    double bound = current_tardiness_ + lower_bound();
    if (bound == std::numeric_limits<double>::infinity()
            || (Time)std::ceil(bound - TOLERANCE) >= upper_bound_) {
        return;
    }

    for (JobId job_id: candidates()) {
        schedule(job_id);
        search();
        unschedule(job_id);
        if (end_)
            return;
    }
}

void BranchAndBoundListScheduling::run()
{
    check_instance();
    m_ = instance_.number_of_machines();
    algorithm_formatter_.print_header();

    remove_on_time_jobs();
    if (n_ == 0) {
        update_upper_bound(std::vector<JobId>(), "on time jobs");
        update_lower_bound(0, "on time jobs");
        return;
    }
    Time total = std::accumulate(processing_times_.begin(), processing_times_.end(), (Time)0);
    latest_start_times_.resize(n_);
    t_max_ = 0;
    for (JobId job_id = 0; job_id < n_; ++job_id) {
        latest_start_times_[job_id] = (total - processing_times_[job_id]) / m_;
        t_max_ = (std::max)(t_max_, latest_start_times_[job_id] + processing_times_[job_id] - 1);
    }
    spt_order_.resize(n_);
    std::iota(spt_order_.begin(), spt_order_.end(), 0);
    std::stable_sort(spt_order_.begin(), spt_order_.end(), [this](JobId j1, JobId j2)
            {
                if (processing_times_[j1] != processing_times_[j2])
                    return processing_times_[j1] < processing_times_[j2];
                return due_dates_[j1] < due_dates_[j2];
            });
    spt_ranks_.resize(n_);
    for (JobId pos = 0; pos < n_; ++pos)
        spt_ranks_[spt_order_[pos]] = pos;

    // Shortest processing time order: optimal if all the jobs are tardy
    // (Corollary 3), or if all the jobs are on time.
    {
        Solution solution = build_solution(spt_order_);
        update_upper_bound(solution, "shortest processing time");
        bool all_tardy = true;
        std::vector<Time> times(m_, 0);
        for (JobId job_id: spt_order_) {
            MachineId machine_id = std::min_element(times.begin(), times.end()) - times.begin();
            times[machine_id] += processing_times_[job_id];
            if (times[machine_id] < due_dates_[job_id])
                all_tardy = false;
        }
        if (all_tardy || upper_bound_ == 0) {
            update_lower_bound(upper_bound_, "shortest processing time");
            return;
        }
    }

    // Earliest due dates, and the local search.
    std::vector<JobId> edd_order(n_);
    std::iota(edd_order.begin(), edd_order.end(), 0);
    std::stable_sort(edd_order.begin(), edd_order.end(), [this](JobId j1, JobId j2)
            {
                return due_dates_[j1] < due_dates_[j2];
            });
    update_upper_bound(edd_order, "earliest due date");
    if (parameters_.initial_local_search_number_of_restarts > 0) {
        std::mt19937_64 generator(0);
        LocalSearchParameters local_search_parameters;
        local_search_parameters.verbosity_level = 0;
        local_search_parameters.timer.set_time_limit(parameters_.timer.remaining_time());
        local_search_parameters.maximum_number_of_restarts
            = parameters_.initial_local_search_number_of_restarts;
        Solution initial_solution = output_.solution;
        LocalSearchOutput local_search_output = local_search(
                instance_,
                generator,
                &initial_solution,
                local_search_parameters);
        update_upper_bound(local_search_output.solution, "local search");
    }

    // Lagrangian relaxation at the root.
    if (parameters_.lagrangian_bound) {
        subgradient_optimization();
        if (upper_bound_ <= lower_bound_ || parameters_.timer.needs_to_end()) {
            update_lower_bound(lower_bound_, "lagrangian relaxation");
            return;
        }
        multiplier_suffix_sums_.assign(t_max_ + 2, 0);
        for (Time t = t_max_; t >= 0; --t)
            multiplier_suffix_sums_[t] = multiplier_suffix_sums_[t + 1] + multipliers_[t];
        std::vector<double> prefix_sums(t_max_ + 2, 0);
        for (Time t = 0; t <= t_max_; ++t)
            prefix_sums[t + 1] = prefix_sums[t] + multipliers_[t];
        best_costs_.resize(n_);
        for (JobId job_id = 0; job_id < n_; ++job_id) {
            Time p = processing_times_[job_id];
            Time e = latest_start_times_[job_id];
            best_costs_[job_id].assign(e + 1, 0);
            double best = std::numeric_limits<double>::infinity();
            for (Time t = e; t >= 0; --t) {
                double cost = tardiness(job_id, t + p) + prefix_sums[t + p] - prefix_sums[t];
                best = (std::min)(best, cost);
                best_costs_[job_id][t] = best;
            }
        }
    }

    // Depth-first search.
    machine_times_.assign(m_, 0);
    machine_job_ids_.assign(m_, {});
    completion_times_.assign(n_, 0);
    scheduled_.assign(n_, 0);
    search();
    if (!end_)
        update_lower_bound(upper_bound_, "branch-and-bound");
}

}

const BranchAndBoundListSchedulingOutput parallelschedulingsolver::branch_and_bound_list_scheduling(
        const Instance& instance,
        const BranchAndBoundListSchedulingParameters& parameters)
{
    BranchAndBoundListSchedulingOutput output(instance);
    AlgorithmFormatter algorithm_formatter(instance, parameters, output);
    algorithm_formatter.start("Branch-and-bound on the priority lists");

    BranchAndBoundListScheduling algorithm(instance, parameters, output, algorithm_formatter);
    algorithm.run();

    algorithm_formatter.end();
    return output;
}
