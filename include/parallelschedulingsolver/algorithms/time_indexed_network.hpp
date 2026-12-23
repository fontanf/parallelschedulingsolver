/**
 * Network of the successive sublimation dynamic programming (SSDP) algorithm
 * of Tanaka and Araki (2013) for 1 | s_ij | sum f_j(C_j).
 *
 * A node v_it corresponds to the completion of job i at time t. An arc from
 * v_{j,t - s_ji - p_i} to v_it corresponds to job i processed right after job
 * j, and its length is f_i(t) - mu_i. Without idle time, a schedule is a path
 * from the source (time 0) to the sink.
 *
 * With release dates, job i can't complete before r_i + p_i, and idle time
 * is allowed before any job: a state v_it may also be reached from any state
 * completed before t - p_i, or from the source (the machine idle from time
 * 0), through an idle arc. Such paths with unnecessary idle time cost more
 * than the same jobs without it, but they are needed once the completion
 * times are restricted (branching). Across an idle arc, only the jobs on
 * both sides must differ: the constraint on three successive jobs doesn't
 * apply. Release dates are not supported with modifiers nor setup times.
 *
 * With state-space modifiers on a set of jobs M (Tanaka et al., 2009), a node
 * (a state) is v^b_it, where b is the set of jobs of M processed up to and
 * including job i: the jobs of M are processed exactly once on the paths
 * from the source to the sink. With M empty, it is the network of the
 * relaxation (LR2) of Tanaka and Araki (2013).
 *
 * The constraints on three successive nodes (no job twice in three
 * successive jobs, i.e. no 2-cycle) are imposed by the dynamic programming:
 * each state stores the shortest and the second shortest paths with
 * different predecessors (forward) or successors (backward).
 *
 * The network is stored explicitly, but the arcs are only stored as the set
 * of the jobs of the predecessors of each state: the predecessor state
 * through job j is determined by the state.
 */

#pragma once

#if defined(_MSC_VER)
#include <intrin.h>
#endif

#include "parallelschedulingsolver/solution.hpp"

#include "optimizationtools/utils/timer.hpp"

#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <vector>

namespace parallelschedulingsolver
{
namespace time_indexed
{

constexpr double INF = std::numeric_limits<double>::infinity();


/** Number of trailing zero bits of a nonzero word. */
inline int count_trailing_zeros(uint64_t word)
{
#if defined(_MSC_VER)
    unsigned long index;
    _BitScanForward64(&index, word);
    return (int)index;
#else
    return __builtin_ctzll(word);
#endif
}

/** Number of 64-bit words of a mask. */
constexpr int MASK_NUMBER_OF_WORDS = 4;

/** Maximum number of jobs of a problem: a mask has one more element. */
constexpr JobId MAXIMUM_NUMBER_OF_JOBS = 64 * MASK_NUMBER_OF_WORDS - 1;

/**
 * Set of jobs, with one more element (the source or the sink); at most
 * MAXIMUM_NUMBER_OF_JOBS jobs.
 */
struct Mask
{
    std::array<uint64_t, MASK_NUMBER_OF_WORDS> words = {};

    bool get(JobId job_id) const { return (words[job_id >> 6] >> (job_id & 63)) & 1; }

    void set(JobId job_id) { words[job_id >> 6] |= ((uint64_t)1 << (job_id & 63)); }

    void reset(JobId job_id) { words[job_id >> 6] &= ~((uint64_t)1 << (job_id & 63)); }

    bool empty() const
    {
        for (uint64_t word: words)
            if (word != 0)
                return false;
        return true;
    }

    /** Number of elements. */
    JobId size() const
    {
        JobId size = 0;
        for_each([&size](JobId) { size++; });
        return size;
    }

    bool operator==(const Mask& mask) const { return words == mask.words; }

    bool operator!=(const Mask& mask) const { return words != mask.words; }

    bool operator<(const Mask& mask) const { return words < mask.words; }

    bool operator>(const Mask& mask) const { return words > mask.words; }

    Mask operator&(const Mask& mask) const
    {
        Mask result;
        for (int word_id = 0; word_id < MASK_NUMBER_OF_WORDS; ++word_id)
            result.words[word_id] = words[word_id] & mask.words[word_id];
        return result;
    }

    Mask operator|(const Mask& mask) const
    {
        Mask result;
        for (int word_id = 0; word_id < MASK_NUMBER_OF_WORDS; ++word_id)
            result.words[word_id] = words[word_id] | mask.words[word_id];
        return result;
    }

    /** Elements of this mask that are not in 'mask'. */
    Mask minus(const Mask& mask) const
    {
        Mask result;
        for (int word_id = 0; word_id < MASK_NUMBER_OF_WORDS; ++word_id)
            result.words[word_id] = words[word_id] & ~mask.words[word_id];
        return result;
    }

    /** True if all the elements of 'mask' are in this mask. */
    bool contains(const Mask& mask) const { return mask.minus(*this).empty(); }

    /** Call f(job_id) for each element, in increasing order. */
    template <typename F>
    void for_each(F f) const
    {
        for (int word_id = 0; word_id < MASK_NUMBER_OF_WORDS; ++word_id) {
            uint64_t word = words[word_id];
            while (word != 0) {
                int bit = count_trailing_zeros(word);
                f((JobId)(64 * word_id + bit));
                word &= word - 1;
            }
        }
    }
};

/**
 * Problem solved by the network: the jobs of the instance without the jobs
 * removed in preprocessing, indexed from 0 to n - 1.
 */
struct Problem
{
    /** Number of jobs. */
    JobId number_of_jobs = 0;

    /** Job of the instance of each job. */
    std::vector<JobId> instance_job_ids;

    /**
     * Jobs of the instance removed in preprocessing (zero cost jobs), in the
     * order in which they are scheduled, after the other jobs.
     */
    std::vector<JobId> removed_job_ids;

    std::vector<Time> processing_times;

    /** Setup times, indexed by (job_id_1 + 1) * n + job_id_2, -1 for the first job. */
    std::vector<Time> setup_times;

    std::vector<Time> weights;

    std::vector<Time> due_dates;

    /** Release dates. */
    std::vector<Time> release_dates;

    /** True if some jobs have a positive release date. */
    bool has_release_dates = false;

    /** Rejection costs; -1 if the job must be scheduled. */
    std::vector<Time> rejection_costs;

    /** True if some jobs can be rejected. */
    bool has_rejection_costs = false;

    /** Jobs that must be scheduled. */
    Mask mandatory_jobs;

    /**
     * Total weighted tardiness if true, total weighted flow time
     * sum_j w_j (C_j - r_j) otherwise.
     */
    bool tardiness = true;

    /**
     * True if the problem is the subproblem of a machine of a parallel
     * machine instance (build_machine_problem): all the jobs are optional
     * (rejection cost 0), since they may be processed on other machines.
     */
    bool machine_subproblem = false;

    /**
     * Lower bound of the makespan; 0 if some jobs can be rejected (the
     * empty schedule is then a path of the relaxation).
     */
    Time minimum_makespan = 0;

    /** Upper bound of the makespan. */
    Time maximum_makespan = 0;

    /**
     * Processing time plus the smallest setup time before the job, for the
     * constraint propagation.
     */
    std::vector<Time> extended_processing_times;

    Time setup_time(JobId job_id_1, JobId job_id_2) const { return setup_times[(job_id_1 + 1) * number_of_jobs + job_id_2]; }

    /** Cost f_i(t) of job i completed at t. */
    Time cost(JobId job_id, Time t) const
    {
        if (tardiness) {
            if (due_dates[job_id] < 0 || t <= due_dates[job_id])
                return 0;
            return weights[job_id] * (t - due_dates[job_id]);
        }
        return weights[job_id] * (t - release_dates[job_id]);
    }

    /** Total cost of a sequence of jobs, each started as early as possible. */
    Time sequence_cost(const std::vector<JobId>& sequence) const;

    /** Completion times of a sequence of jobs, each started as early as possible. */
    std::vector<Time> completion_times(const std::vector<JobId>& sequence) const;
};

/**
 * Build the problem of an instance: single machine, total (weighted)
 * tardiness or total (weighted) completion time, with release dates or with
 * setup times.
 *
 * If 'remove_zero_cost_jobs', the zero cost jobs that can be moved to the end
 * of any schedule without increasing its cost (Section 5.1 of Tanaka and
 * Araki, 2013) are removed, one at a time. The bounds of the makespan are
 * computed with the assignment relaxation of the asymmetric traveling
 * salesman problem of the setup times.
 *
 * Throw std::invalid_argument if the instance is not supported, or if the
 * problem has more than MAXIMUM_NUMBER_OF_JOBS jobs.
 */
std::shared_ptr<const Problem> build_problem(
        const Instance& instance,
        bool remove_zero_cost_jobs = true);

/**
 * Subproblem of a machine of an instance with parallel machines (or a single
 * machine): the jobs of the instance (none removed), with their processing
 * times, release dates and the setup times of the machine, all optional
 * (rejection cost 0, no lower bound of the makespan), since they may be
 * processed on other machines or rejected. The rejection costs of the
 * instance are not part of the subproblem.
 *
 * Upper bound of the makespan: the one of a single machine; if all the
 * machines are identical, (L + (m - 1) q) / m, where L is the sum over the
 * jobs of the processing time plus the largest setup time before the job, and
 * q the largest of these terms (the last job of a machine of some optimal
 * schedule can't complete later than at the end of any other machine); with
 * release dates, plus the largest release date (all the jobs are released
 * then; Kramer et al., 2020).
 *
 * Throw std::invalid_argument if the instance is not supported, or if it has
 * more than MAXIMUM_NUMBER_OF_JOBS jobs.
 */
std::shared_ptr<const Problem> build_machine_problem(
        const Instance& instance,
        MachineId machine_id);

/** True if two machines have the same processing times and setup times. */
bool identical_machines(
        const Instance& instance,
        MachineId machine_id_1,
        MachineId machine_id_2);

/**
 * Groups of identical machines: each group contains the machines identical to
 * its first machine, by increasing id.
 */
std::vector<std::vector<MachineId>> identical_machine_groups(const Instance& instance);

/**
 * Schedule of all the jobs in the order of a sequence of jobs of the
 * instance, each on the machine where it completes first, as early as
 * possible.
 */
Solution list_schedule(
        const Instance& instance,
        const std::vector<JobId>& sequence);

/**
 * Initial solution: the best of the schedules of all the jobs in the order of
 * the problem, of the weighted shortest processing times, of the earliest
 * due dates and of the earliest release dates. On a single machine, the problem is the one of the instance
 * (build_problem); on the subproblem of a machine (build_machine_problem), the
 * jobs are list scheduled, and the processing time of a job is its smallest
 * one.
 */
Solution initial_solution(
        const Instance& instance,
        const Problem& problem);

/**
 * Solution of an instance from the sequence of the jobs of each machine, each
 * job as early as possible; the other jobs are rejected.
 */
Solution build_parallel_solution(
        const Instance& instance,
        const std::vector<std::vector<JobId>>& machine_sequences);

/**
 * Solution of the instance from a sequence of jobs of the problem, followed
 * by the removed jobs, each job as early as possible.
 */
Solution build_solution(
        const Instance& instance,
        const Problem& problem,
        const std::vector<JobId>& sequence);

/**
 * Shortest and second shortest path lengths with different neighbor jobs:
 * the predecessor in the forward direction, the successor in the backward
 * direction.
 */
struct Labels
{
    double best = INF;

    double second = INF;

    int16_t best_job = -1;

    int16_t second_job = -1;

    void reset() { *this = Labels(); }

    /** Add a path of a given length through a given neighbor job. */
    void add(double value, JobId job_id)
    {
        if (job_id == best_job) {
            if (value < best)
                best = value;
        } else if (value < best) {
            second = best;
            second_job = best_job;
            best = value;
            best_job = job_id;
        } else if (job_id == second_job) {
            if (value < second)
                second = value;
        } else if (value < second) {
            second = value;
            second_job = job_id;
        }
    }

    /** Add the paths of other labels. */
    void merge(const Labels& labels)
    {
        if (labels.best_job != -1)
            add(labels.best, labels.best_job);
        if (labels.second_job != -1)
            add(labels.second, labels.second_job);
    }

    /** Shortest path length whose neighbor job is not job_id. */
    double excluding(JobId job_id) const { return (best_job != job_id)? best: second; }

    /** Neighbor job of the shortest path whose neighbor job is not job_id. */
    JobId excluding_job(JobId job_id) const { return (best_job != job_id)? best_job: second_job; }
};

struct State
{
    /** Jobs of M processed up to and including the job of the state. */
    Mask mask;

    /** Jobs of the predecessors (arcs); element n: the source. */
    Mask predecessors;

    /**
     * True if the state can be reached through an idle arc: from any state
     * completed before the start of its job, or from the source (only with
     * release dates).
     */
    bool idle = false;

    /** True if the arc to the sink exists. */
    bool sink = false;

    /** False if the state is to be removed. */
    bool alive = true;
};

enum class Direction { Forward, Backward };

/**
 * Costs of the arcs of a network, added to the costs of the jobs (e.g. the
 * duals of cuts on the arcs).
 */
class ArcCosts
{

public:

    virtual ~ArcCosts() = default;

    /**
     * Cost of the arc from job_id_prev to job_id at time t, the completion
     * time of job_id_prev and the start of job_id; job_id_prev or job_id is
     * the number of jobs for the source or the sink. An arc from the source
     * at t > 0 is the start of job_id after an idle time, and an arc to the
     * sink is also the end of a job followed by an idle time: an idle arc
     * from job i completed at t to job j started at s costs
     * cost(i, n, t) + cost(n, j, s).
     */
    virtual double cost(
            JobId job_id_prev,
            JobId job_id,
            Time t) const = 0;
};

class Network
{

public:

    /** Create an empty network. */
    Network(const std::shared_ptr<const Problem>& problem):
        problem_(problem),
        bucket_starts_((problem->maximum_makespan + 1) * problem->number_of_jobs + 1, 0) { }

    /*
     * Getters.
     */

    const Problem& problem() const { return *problem_; }

    const std::shared_ptr<const Problem>& problem_pointer() const { return problem_; }

    /**
     * Replace the problem by a problem with other costs (same jobs,
     * processing times, setup times and horizon), e.g. the problem with zero
     * costs of the feasibility phase of a column generation.
     */
    void set_problem(const std::shared_ptr<const Problem>& problem)
    {
        problem_ = problem;
        invalidate_labels();
    }

    /** Jobs with state-space modifiers (M). */
    const Mask& modifiers() const { return modifiers_; }

    Counter number_of_states() const { return states_.size(); }

    /**
     * Cost of the arc to the sink from a state with a given mask: the sum of
     * the rejection costs minus the multipliers of the jobs of M that are not
     * in the mask; INF if one of them must be scheduled.
     */
    double sink_cost(
            const Mask& mask,
            const std::vector<double>& multipliers) const
    {
        Mask not_processed = modifiers_.minus(mask);
        if (not_processed.empty())
            return 0;
        if (!(problem_->mandatory_jobs & not_processed).empty())
            return INF;
        double cost = 0;
        not_processed.for_each([&](JobId job_id)
        {
            cost += problem_->rejection_costs[job_id] - multipliers[job_id];
        });
        return cost;
    }

    /**
     * Constant term of the lower bound of the paths: the sum of the
     * multipliers, plus min(0, rejection cost - multiplier) for each job not
     * in M that can be rejected.
     */
    double constant_term(const std::vector<double>& multipliers) const
    {
        double constant = 0;
        for (JobId job_id = 0; job_id < problem_->number_of_jobs; ++job_id) {
            constant += multipliers[job_id];
            if (!modifiers_.get(job_id) && problem_->rejection_costs[job_id] >= 0) {
                constant += (std::min)(
                        0.0,
                        problem_->rejection_costs[job_id] - multipliers[job_id]);
            }
        }
        return constant;
    }

    /**
     * Length of the empty path (from the source to the sink, without job);
     * INF if it isn't a path of the network.
     */
    double empty_path_length(const std::vector<double>& multipliers) const
    {
        if (problem_->minimum_makespan > 0 || problem_->number_of_jobs == 0)
            return INF;
        return sink_cost(Mask(), multipliers);
    }

    /** Number of states of each job. */
    std::vector<Counter> number_of_states_by_job() const;

    /** Number of states of a job by completion time. */
    std::vector<Counter> number_of_states_by_time(JobId job_id) const;

    /** Smallest and largest completion times of each job in the network. */
    void time_windows(
            std::vector<Time>& earliest_completion_times,
            std::vector<Time>& latest_completion_times) const;

    /** Memory used, in bytes. */
    double memory() const
    {
        return (double)states_.capacity() * (sizeof(State) + 2 * sizeof(Labels))
            + (double)bucket_starts_.capacity() * sizeof(int64_t);
    }

    /** Direction of the labels computed last. */
    Direction labels_direction() const { return labels_direction_; }

    /**
     * True if the labels of the given direction have been computed with
     * these multipliers, and the network hasn't been modified since.
     */
    bool labels_up_to_date(
            Direction direction,
            const std::vector<double>& multipliers) const
    {
        int d = (direction == Direction::Forward)? 0: 1;
        return labels_valid_[d] && labels_multipliers_[d] == multipliers;
    }

    /**
     * True if some completion times have been restricted (restrict), in this
     * network or in the networks it has been generated from: the paths of the
     * network are then not all the schedules of the problem.
     */
    bool restricted() const { return restricted_; }

    /**
     * Smallest threshold of the reductions and generations of this network
     * and of the networks it has been generated from: all the schedules of
     * cost at most this threshold are paths of the network (unless it is
     * restricted). INF if none.
     */
    double cutoff() const { return cutoff_; }

    /*
     * Dynamic programming on the current network.
     */

    /**
     * Set the costs of the arcs (nullptr: none), used by the dynamic
     * programming, the shortest paths and the reduction (not by the
     * generation); the labels are invalidated.
     */
    void set_arc_costs(const std::shared_ptr<const ArcCosts>& arc_costs)
    {
        arc_costs_ = arc_costs;
        invalidate_labels();
    }

    /** Compute the forward labels. */
    void compute_forward_labels(const std::vector<double>& multipliers);

    /** Compute the backward labels. */
    void compute_backward_labels(const std::vector<double>& multipliers);

    /**
     * Length of the shortest path (without the sum of the multipliers),
     * from the labels of the given direction; INF if the network is empty.
     */
    double shortest_path_length(
            Direction direction,
            const std::vector<double>& multipliers) const;

    /**
     * Sequence of jobs of the shortest path, from the labels of the given
     * direction, and the completion times of its jobs if 'completion_times'
     * isn't nullptr.
     */
    std::vector<JobId> shortest_path(
            Direction direction,
            const std::vector<double>& multipliers,
            std::vector<Time>* completion_times = nullptr) const;

    /*
     * Network reduction.
     */

    /**
     * Remove the arcs (and the states) whose lower bound of the length of the
     * paths through them (including the sum of the multipliers) is larger
     * than 'threshold'. Both the forward and the backward labels must have
     * been computed with the same multipliers.
     */
    void reduce(
            const std::vector<double>& multipliers,
            double sum_of_multipliers,
            double threshold);

    /**
     * Remove the arcs dominated by the interchange of two adjacent jobs
     * (Pessoa et al., 2010, Proposition 2), with the costs of 'cost_problem'
     * (same jobs and processing times as the problem of the network): job i
     * completed at t then job j, and job j then job i completed at
     * t + p_j, take the same interval; the arc of the most expensive order is
     * removed (in case of tie, the one whose first job has the largest
     * index). Some optimal schedule remains a path, but not all the
     * schedules: the network is then restricted. With release dates, an arc
     * is only removed if the other order respects them.
     *
     * Without modifiers nor setup times.
     */
    void remove_interchange_dominated_arcs(const Problem& cost_problem);

    /** Number of arcs between two jobs. */
    Counter number_of_arcs() const;

    /**
     * True if the network contains the path of the jobs completed at the
     * given times, with its arcs from the source and to the sink.
     */
    bool contains_path(
            const std::vector<JobId>& jobs,
            const std::vector<Time>& completion_times) const;

    /**
     * Constraint propagation (Tanaka and Fujikuma, 2012): time windows from
     * the network, consistency tests, removal of the nodes outside the time
     * windows and direct elimination. Nothing is done with release dates.
     */
    void propagate_constraints();

    /** Only keep the states of job_id completed in [t_min, t_max]. */
    void restrict(
            JobId job_id,
            Time t_min,
            Time t_max);

    /*
     * Generation.
     */

    /**
     * Generate the network with the modifiers of this network plus the
     * given jobs, in the given direction, with the labels of this direction.
     * Not with release dates.
     *
     * The labels of the other direction of this network must have been
     * computed with the same multipliers: an arc of the new network is not
     * generated if the lower bound of the length of the paths through it is
     * larger than 'threshold'.
     *
     * Return false if the memory used by both networks exceeds
     * 'maximum_memory' or if the time limit is reached.
     */
    bool generate(
            Network& new_network,
            const Mask& new_modifiers,
            Direction direction,
            const std::vector<double>& multipliers,
            double sum_of_multipliers,
            double threshold,
            double maximum_memory,
            const optimizationtools::Timer* timer) const;

    /**
     * Initial network (M empty) with all the states reachable from the
     * source and from which the sink is reachable.
     */
    static Network initial_network(const std::shared_ptr<const Problem>& problem);

private:

    /*
     * Private methods.
     */

    int64_t bucket_id(JobId job_id, Time t) const { return t * problem_->number_of_jobs + job_id; }

    /** Index of the state of job_id completed at t with a given mask; -1 if none. */
    int64_t find(JobId job_id, Time t, const Mask& mask) const;

    /** Add a state at the end of the states. */
    void push_state(
            const State& state,
            const Labels& forward,
            const Labels& backward)
    {
        states_.push_back(state);
        forward_labels_.push_back(forward);
        backward_labels_.push_back(backward);
    }

    /** Mask of the predecessor of a state of job_id with a given mask. */
    Mask predecessor_mask(const Mask& mask, JobId job_id) const
    {
        Mask mask_2 = mask;
        if (modifiers_.get(job_id))
            mask_2.reset(job_id);
        return mask_2;
    }

    /**
     * Mask of the successor job_id of a state with a given mask; false if
     * job_id is in M and already processed.
     */
    bool successor_mask(const Mask& mask, JobId job_id, Mask& successor_mask) const
    {
        successor_mask = mask;
        if (modifiers_.get(job_id)) {
            if (mask.get(job_id))
                return false;
            successor_mask.set(job_id);
        }
        return true;
    }

    /** Record that the labels of a direction are computed with these multipliers. */
    void set_labels_up_to_date(
            Direction direction,
            const std::vector<double>& multipliers)
    {
        int d = (direction == Direction::Forward)? 0: 1;
        labels_valid_[d] = true;
        labels_multipliers_[d] = multipliers;
    }

    /** Record that the labels are not valid anymore (states removed). */
    void invalidate_labels()
    {
        labels_valid_[0] = false;
        labels_valid_[1] = false;
    }

    /** Cost of an arc (see ArcCosts), 0 without arc costs. */
    double arc_cost(
            JobId job_id_prev,
            JobId job_id,
            Time t) const
    {
        return (arc_costs_ == nullptr)? 0: arc_costs_->cost(job_id_prev, job_id, t);
    }

    /** Remove the states that are not on a path from the source to the sink. */
    void clean();

    /** Remove the states that are not alive. */
    void compact();

    /**
     * Key of the labels of the paths through an idle arc: the neighbor job
     * across an idle arc doesn't constrain the next one.
     */
    JobId idle_key() const { return problem_->number_of_jobs + 1; }

    /**
     * For each time t, the forward labels of the paths ending at time t or
     * before, followed by an idle arc (including the arc to the idle arc),
     * keyed by their last job (the source, n, for the machine idle from time
     * 0).
     */
    std::vector<Labels> idle_forward_labels() const;

    /*
     * Private attributes.
     */

    std::shared_ptr<const Problem> problem_;

    Mask modifiers_;

    /** States, sorted by time, job and mask. */
    std::vector<State> states_;

    /**
     * Forward labels of the states: paths from the source, including the
     * cost of the job of the state.
     */
    std::vector<Labels> forward_labels_;

    /**
     * Backward labels of the states: paths to the sink, excluding the cost
     * of the job of the state.
     */
    std::vector<Labels> backward_labels_;

    /** Start of the states of each (time, job) in 'states_'. */
    std::vector<int64_t> bucket_starts_;

    Direction labels_direction_ = Direction::Forward;

    /** Multipliers of the labels of each direction (forward, backward). */
    std::vector<double> labels_multipliers_[2];

    /** True if the labels of each direction are valid for labels_multipliers_. */
    bool labels_valid_[2] = {false, false};

    /** See restricted(). */
    bool restricted_ = false;

    /** See cutoff(). */
    double cutoff_ = INF;

    /** Costs of the arcs (see set_arc_costs). */
    std::shared_ptr<const ArcCosts> arc_costs_;

    /** Labels by bucket, for the dynamic programming without modifiers. */
    std::vector<Labels> dense_labels_;

};

}
}
