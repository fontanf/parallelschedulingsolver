#include "parallelschedulingsolver/algorithms/branch_and_price.hpp"

#include "parallelschedulingsolver/algorithms/time_indexed_network.hpp"

#if defined(HIGHS_FOUND) || defined(CLP_FOUND)
#include "columngenerationsolver/algorithms/branch_and_price.hpp"
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <deque>
#include <map>
#include <set>

using namespace parallelschedulingsolver;
using namespace parallelschedulingsolver::time_indexed;

#if defined(HIGHS_FOUND) || defined(CLP_FOUND)

namespace
{

namespace cgs = columngenerationsolver;

/** Tolerance on the values of the columns and on the bounds. */
constexpr double TOLERANCE = 1e-6;

/**
 * Margin of the objective cutoff: the objective values are integers, so no
 * node with a bound larger than UB - 1 contains a schedule better than UB.
 */
constexpr double CUTOFF_MARGIN = 1e-4;

/** Information of a column of the master problem. */
struct ColumnInfo
{
    /** Group of the path; -1 for the rejection of a job. */
    Counter group_id = -1;

    /** Jobs of the path, in order; the job, for a rejection. */
    std::vector<JobId> jobs;

    /** Completion time of each job of the path. */
    std::vector<Time> completion_times;
};

const ColumnInfo& column_info(const cgs::Column& column)
{
    return *std::static_pointer_cast<const ColumnInfo>(column.extra);
}

/**
 * Call f(i, j, t) for each arc of a path: from job i completed at t to job j
 * started at t; i is the source (n) for the first job, j the sink (n) for
 * the last job. An idle time between job i completed at t and job j started
 * at s > t (release dates) is an arc from i to the sink at t followed by an
 * arc from the source to j at s (see time_indexed::ArcCosts).
 */
template <typename F>
void for_each_arc(
        const ColumnInfo& info,
        const std::vector<Time>& processing_times,
        JobId n,
        F f)
{
    if (info.jobs.empty())
        return;
    Time t = 0;
    for (size_t pos = 0; pos < info.jobs.size(); ++pos) {
        JobId job_id = info.jobs[pos];
        JobId job_id_prev = (pos == 0)? n: info.jobs[pos - 1];
        Time start = info.completion_times[pos] - processing_times[job_id];
        if (start > t) {
            if (job_id_prev != n)
                f(job_id_prev, n, t);
            f(n, job_id, start);
        } else {
            f(job_id_prev, job_id, t);
        }
        t = info.completion_times[pos];
    }
    f(info.jobs.back(), n, info.completion_times.back());
}

enum class ArcCutType
{
    OverloadElimination,
    RoundedCapacity,
};

/**
 * Cut on the arcs of the networks, for a single group of identical machines
 * and a set S of jobs that must be processed, of total processing time p(S),
 * with v_q the number of paths leaving S at q (a job of S completed at q
 * followed by a job not in S or the end) and u_q the number of paths
 * entering S at q (a job of S started at q after a job not in S or the
 * start): sum_q leaving(q) v_q + sum_q entering(q) u_q >= lower bound.
 *
 * Overload elimination cut (Oliveira and Pessoa, 2020), for m >= 2
 * identical machines, horizon T, a set S of jobs that must be processed, of
 * total processing time p(S), and t_S in [1, floor((p(S) - 1) / m) + 1]:
 * with r = p(S) - (m - 1)(t_S - 1), v_q the number of paths leaving S at q (a
 * job of S completed at q followed by a job not in S or the end) and u_q the
 * number of paths entering S at q (a job of S started at q after a job not in
 * S or the start),
 *     sum_{q = t_S}^{r - 1} v_q + 2 sum_{q >= r} v_q
 *     - sum_{q = max(r - 1, T - p(S) + m (t_S - 1) + 1)}^{T - 1} u_q >= 2.
 * (Some machine completes its last job of S at r or later, or two machines
 * complete one at t_S or later.)
 *
 * Rounded capacity cut (homogeneous extended capacity cut of Pessoa et al.,
 * 2010, with the rounding of Uchoa et al., 2008), for a multiplier k / tau in
 * (0, 1): the integer solutions satisfy sum_q q v_q - sum_q q u_q = p(S)
 * (each block of jobs of S on a machine takes their processing time, the
 * paths having no idle time) with v and u nonnegative integers; multiplied
 * by k / tau and rounded:
 *     sum_q ceil(k q / tau) v_q - sum_q floor(k q / tau) u_q
 *     >= ceil(k p(S) / tau).
 */
struct ArcCut
{
    ArcCutType type = ArcCutType::OverloadElimination;

    /** Jobs of S. */
    Mask jobs;

    /** Multiplier k / tau of the rounded capacity cut. */
    Time k = 1;

    Time tau = 0;

    /** t_S. */
    Time t_s = 0;

    /** r. */
    Time r = 0;

    /** First time with coefficient -1 for the paths entering S. */
    Time q0 = 0;

    /** Horizon T. */
    Time horizon = 0;

    /** Coefficient of a path leaving S at q. */
    double leaving(Time q) const
    {
        if (type == ArcCutType::RoundedCapacity)
            return (double)((k * q + tau - 1) / tau);
        return (q < t_s)? 0: (q < r)? 1: 2;
    }

    /** Coefficient of a path entering S at q. */
    double entering(Time q) const
    {
        if (type == ArcCutType::RoundedCapacity)
            return -(double)(k * q / tau);
        return (q >= q0 && q <= horizon - 1)? -1: 0;
    }

    /** Coefficient of an arc (i or j equal to n: the source or the sink). */
    double coefficient(JobId i, JobId j, Time q, JobId n) const
    {
        bool in_i = (i < n && jobs.get(i));
        bool in_j = (j < n && jobs.get(j));
        if (in_i == in_j)
            return 0;
        return (in_j)? entering(q): leaving(q);
    }
};

const ArcCut& arc_cut(const cgs::Cut& cut)
{
    return *std::static_pointer_cast<const ArcCut>(cut.extra);
}

/** Coefficient of a column in a cut. */
double cut_coefficient(
        const ArcCut& cut,
        const cgs::Column& column,
        const std::vector<Time>& processing_times,
        JobId n)
{
    if (column.extra == nullptr)
        return 0;
    const ColumnInfo& info = column_info(column);
    if (info.group_id == -1)
        return 0;
    double coefficient = 0;
    for_each_arc(info, processing_times, n, [&](JobId i, JobId j, Time q)
    {
        coefficient += cut.coefficient(i, j, q, n);
    });
    return coefficient;
}

/** Arc of a column of positive value of a relaxation solution. */
struct SupportArc
{
    JobId i;
    JobId j;
    Time q;
    double value;
};

/**
 * Most violated overload elimination cut of a set of jobs (its t_S), from
 * the numbers of paths of the relaxation solution leaving and entering the
 * set at each time, updated when a job is added or removed (from the arcs of
 * the job only).
 */
class OverloadEliminationSetEvaluator
{

public:

    OverloadEliminationSetEvaluator(
            const std::vector<SupportArc>& arcs,
            const std::vector<std::vector<int64_t>>& job_arcs,
            const std::vector<Time>& processing_times,
            JobId number_of_jobs,
            MachineId number_of_machines,
            Time horizon):
        arcs_(arcs),
        job_arcs_(job_arcs),
        processing_times_(processing_times),
        n_(number_of_jobs),
        m_(number_of_machines),
        horizon_(horizon),
        v_(horizon + 2, 0),
        u_(horizon + 2, 0),
        prefix_v_(horizon + 2, 0),
        prefix_u_(horizon + 2, 0) { }

    /** Empty set. */
    void reset()
    {
        jobs_ = Mask();
        total_processing_time_ = 0;
        std::fill(v_.begin(), v_.end(), 0.0);
        std::fill(u_.begin(), u_.end(), 0.0);
    }

    const Mask& jobs() const { return jobs_; }

    /** Total processing time of the set. */
    Time total_processing_time() const { return total_processing_time_; }

    /** Number of paths leaving the set at q. */
    double leaving(Time q) const { return v_[q]; }

    /** Number of paths entering the set at q. */
    double entering(Time q) const { return u_[q]; }

    /** Add or remove a job. */
    void toggle(JobId job_id)
    {
        for (int64_t arc_id: job_arcs_[job_id])
            add(arcs_[arc_id], -1);
        if (jobs_.get(job_id)) {
            jobs_.reset(job_id);
            total_processing_time_ -= processing_times_[job_id];
        } else {
            jobs_.set(job_id);
            total_processing_time_ += processing_times_[job_id];
        }
        for (int64_t arc_id: job_arcs_[job_id])
            add(arcs_[arc_id], 1);
    }

    /** Left-hand side of the most violated cut of the set, and its t_S. */
    double evaluate(Time& t_s_best)
    {
        double sum_v = 0;
        double sum_u = 0;
        for (Time q = 0; q <= horizon_; ++q) {
            prefix_v_[q] = sum_v;
            prefix_u_[q] = sum_u;
            sum_v += v_[q];
            sum_u += u_[q];
        }
        prefix_v_[horizon_ + 1] = sum_v;
        prefix_u_[horizon_ + 1] = sum_u;
        auto range = [this](const std::vector<double>& prefix, Time q_min, Time q_max)
        {
            q_min = (std::max)(q_min, (Time)0);
            q_max = (std::min)(q_max, horizon_);
            return (q_min > q_max)? 0.0: prefix[q_max + 1] - prefix[q_min];
        };
        double lhs_best = INF;
        Time p = total_processing_time_;
        Time t_s_max = (p - 1) / m_ + 1;
        for (Time t_s = 1; t_s <= t_s_max; ++t_s) {
            Time r = p - (m_ - 1) * (t_s - 1);
            Time q0 = (std::max)(r - 1, horizon_ - p + m_ * (t_s - 1) + 1);
            double lhs = range(prefix_v_, t_s, r - 1)
                + 2 * range(prefix_v_, r, horizon_)
                - range(prefix_u_, q0, horizon_ - 1);
            if (lhs < lhs_best) {
                lhs_best = lhs;
                t_s_best = t_s;
            }
        }
        return lhs_best;
    }

private:

    void add(const SupportArc& arc, double sign)
    {
        bool in_i = (arc.i < n_ && jobs_.get(arc.i));
        bool in_j = (arc.j < n_ && jobs_.get(arc.j));
        if (in_i && !in_j)
            v_[arc.q] += sign * arc.value;
        if (!in_i && in_j)
            u_[arc.q] += sign * arc.value;
    }

    const std::vector<SupportArc>& arcs_;

    const std::vector<std::vector<int64_t>>& job_arcs_;

    const std::vector<Time>& processing_times_;

    JobId n_;

    MachineId m_;

    Time horizon_;

    Mask jobs_;

    Time total_processing_time_ = 0;

    std::vector<double> v_;

    std::vector<double> u_;

    std::vector<double> prefix_v_;

    std::vector<double> prefix_u_;

};

/**
 * Costs of the arcs from the duals of the cuts: minus the sum of the duals
 * times the coefficients. The coefficient of a cut on an arc from i to j at q
 * is [i not in S, j in S] entering(q) + [i in S, j not in S] leaving(q), so
 * the sum is E_j(q) + L_i(q) - P_ij(q), with E_j (resp. L_i) the sum over the
 * cuts containing j (resp. i) of the dual times entering(q) (resp.
 * leaving(q)), and P_ij the sum over the cuts containing i and j of the dual
 * times (entering(q) + leaving(q)). E and L are stored by job and time, and
 * P, piecewise constant (the coefficients are step functions), by its
 * breakpoints for each pair of jobs: the cost of an arc doesn't depend on the
 * number of overload elimination cuts. The rounded capacity cuts, whose
 * coefficients are staircases with many steps, are evaluated for each arc.
 */
class CutArcCosts: public ArcCosts
{

public:

    CutArcCosts(
            JobId number_of_jobs,
            Time horizon):
        n_(number_of_jobs),
        horizon_(horizon),
        entering_(number_of_jobs * (horizon + 1), 0),
        leaving_(number_of_jobs * (horizon + 1), 0),
        pairs_(number_of_jobs * number_of_jobs) { }

    /** Add a cut with its dual. */
    void add(const std::shared_ptr<const cgs::Cut>& cut, double dual)
    {
        cuts_.push_back(cut);
        const ArcCut& arc_cut_ = arc_cut(*cut);
        if (arc_cut_.type == ArcCutType::OverloadElimination) {
            cut_duals_.push_back({&arc_cut_, dual});
        } else {
            direct_cut_duals_.push_back({&arc_cut_, dual});
        }
    }

    /** Compute the costs, once all the cuts are added. */
    void build()
    {
        // Differences of E and L between successive times.
        std::vector<double> entering_differences(n_ * (horizon_ + 2), 0);
        std::vector<double> leaving_differences(n_ * (horizon_ + 2), 0);
        auto add_difference = [this](std::vector<double>& differences, JobId job_id, Time q, double value)
        {
            if (q <= horizon_)
                differences[job_id * (horizon_ + 2) + (std::max)(q, (Time)0)] += value;
        };
        std::vector<JobId> jobs;
        for (const auto& p: cut_duals_) {
            const ArcCut& cut = *p.first;
            double dual = p.second;
            jobs.clear();
            cut.jobs.for_each([&jobs](JobId job_id) { jobs.push_back(job_id); });
            bool entering = (cut.q0 <= cut.horizon - 1);
            for (JobId job_id: jobs) {
                // entering: -1 on [q0, T - 1].
                if (entering) {
                    add_difference(entering_differences, job_id, cut.q0, -dual);
                    add_difference(entering_differences, job_id, cut.horizon, dual);
                }
                // leaving: 1 on [t_S, r - 1], 2 from r.
                add_difference(leaving_differences, job_id, cut.t_s, dual);
                add_difference(leaving_differences, job_id, cut.r, dual);
            }
            // entering + leaving, for the pairs of jobs of the cut.
            for (JobId job_id_1: jobs) {
                for (JobId job_id_2: jobs) {
                    if (job_id_1 == job_id_2)
                        continue;
                    auto& breakpoints = pairs_[job_id_1 * n_ + job_id_2];
                    if (entering) {
                        breakpoints.push_back({cut.q0, -dual});
                        breakpoints.push_back({cut.horizon, dual});
                    }
                    breakpoints.push_back({cut.t_s, dual});
                    breakpoints.push_back({cut.r, dual});
                }
            }
        }
        for (JobId job_id = 0; job_id < n_; ++job_id) {
            double value_entering = 0;
            double value_leaving = 0;
            for (Time q = 0; q <= horizon_; ++q) {
                value_entering += entering_differences[job_id * (horizon_ + 2) + q];
                value_leaving += leaving_differences[job_id * (horizon_ + 2) + q];
                entering_[job_id * (horizon_ + 1) + q] = value_entering;
                leaving_[job_id * (horizon_ + 1) + q] = value_leaving;
            }
        }
        // Breakpoints sorted by time, with the cumulated values.
        for (auto& breakpoints: pairs_) {
            if (breakpoints.empty())
                continue;
            std::sort(breakpoints.begin(), breakpoints.end());
            std::vector<std::pair<Time, double>> merged;
            double value = 0;
            for (const auto& p: breakpoints) {
                value += p.second;
                if (!merged.empty() && merged.back().first == p.first) {
                    merged.back().second = value;
                } else {
                    merged.push_back({p.first, value});
                }
            }
            breakpoints = merged;
        }
    }

    virtual double cost(
            JobId job_id_prev,
            JobId job_id,
            Time t) const override
    {
        double sum = 0;
        if (job_id < n_)
            sum += entering_[job_id * (horizon_ + 1) + t];
        if (job_id_prev < n_)
            sum += leaving_[job_id_prev * (horizon_ + 1) + t];
        if (job_id < n_ && job_id_prev < n_) {
            const auto& breakpoints = pairs_[job_id_prev * n_ + job_id];
            if (!breakpoints.empty()) {
                auto it = std::upper_bound(
                        breakpoints.begin(),
                        breakpoints.end(),
                        std::pair<Time, double>(t, std::numeric_limits<double>::infinity()));
                if (it != breakpoints.begin())
                    sum -= std::prev(it)->second;
            }
        }
        for (const auto& p: direct_cut_duals_)
            sum += p.second * p.first->coefficient(job_id_prev, job_id, t, n_);
        return -sum;
    }

    /** Cost of an arc, as the sum over the cuts (for the checks). */
    double cost_sum(
            JobId job_id_prev,
            JobId job_id,
            Time t) const
    {
        double cost = 0;
        for (const auto& p: cut_duals_)
            cost -= p.second * p.first->coefficient(job_id_prev, job_id, t, n_);
        for (const auto& p: direct_cut_duals_)
            cost -= p.second * p.first->coefficient(job_id_prev, job_id, t, n_);
        return cost;
    }

private:

    JobId n_;

    Time horizon_;

    /** Cuts (owned). */
    std::vector<std::shared_ptr<const cgs::Cut>> cuts_;

    /** Overload elimination cuts, aggregated in E, L and P. */
    std::vector<std::pair<const ArcCut*, double>> cut_duals_;

    /** Other cuts, evaluated for each arc. */
    std::vector<std::pair<const ArcCut*, double>> direct_cut_duals_;

    /** E_j(q), by job and time. */
    std::vector<double> entering_;

    /** L_i(q), by job and time. */
    std::vector<double> leaving_;

    /** Breakpoints (time, value from this time) of P_ij, by pair of jobs. */
    std::vector<std::vector<std::pair<Time, double>>> pairs_;

};

enum class DecisionType
{
    Processed,
    Rejected,
    OnGroup,
    NotOnGroup,
    CompletionAtMost,
    CompletionAtLeast,
};

/** Branching decision on a job. */
struct Decision
{
    DecisionType type;

    JobId job_id;

    /** Group (OnGroup, NotOnGroup). */
    Counter group_id = -1;

    /** Time (CompletionAtMost, CompletionAtLeast). */
    Time time = -1;
};

/** Restrictions of the jobs at a node, from its branching decisions. */
struct Restrictions
{
    Restrictions(
            JobId number_of_jobs,
            Counter number_of_groups,
            Time horizon):
        rejection(number_of_jobs, -1),
        allowed_groups(number_of_jobs, std::vector<char>(number_of_groups, 1)),
        earliest(number_of_jobs, 0),
        latest(number_of_jobs, horizon) { }

    /** -1: free; 0: processed; 1: rejected. */
    std::vector<int8_t> rejection;

    /** Groups on which each job may be processed. */
    std::vector<std::vector<char>> allowed_groups;

    /** Smallest completion time of each job. */
    std::vector<Time> earliest;

    /** Largest completion time of each job. */
    std::vector<Time> latest;

    /** Key of the restrictions, for the cache of the networks. */
    std::vector<int64_t> key() const
    {
        std::vector<int64_t> key;
        for (JobId job_id = 0; job_id < (JobId)rejection.size(); ++job_id) {
            key.push_back(rejection[job_id]);
            for (char allowed: allowed_groups[job_id])
                key.push_back(allowed);
            key.push_back(earliest[job_id]);
            key.push_back(latest[job_id]);
        }
        return key;
    }

    /** True if a job can be processed on a group, completed at a time. */
    bool allowed(
            JobId job_id,
            Counter group_id,
            Time t) const
    {
        return rejection[job_id] != 1
            && allowed_groups[job_id][group_id]
            && t >= earliest[job_id]
            && t <= latest[job_id];
    }
};

/** Networks of a node, for the real costs and for the zero costs. */
struct NodeNetworks
{
    std::vector<std::shared_ptr<Network>> networks;

    std::vector<std::shared_ptr<Network>> zero_cost_networks;

    /** Lagrangian bound of the last reduced cost fixing of the networks. */
    double fixing_bound = -std::numeric_limits<double>::infinity();
};

class BranchAndPrice;

class PricingSolver: public cgs::PricingSolver
{

public:

    PricingSolver(BranchAndPrice& branch_and_price):
        branch_and_price_(branch_and_price) { }

    virtual PricingOutput solve_pricing(
            bool solve_feasibility,
            const std::vector<std::pair<std::shared_ptr<const cgs::Column>, cgs::Value>>& fixed_columns,
            const std::vector<std::shared_ptr<const cgs::BranchingDecision>>& branching_decisions,
            const std::unordered_set<std::shared_ptr<const cgs::Column>>& tabu,
            const std::vector<cgs::Value>& duals,
            const std::vector<std::pair<std::shared_ptr<const cgs::Cut>, cgs::Value>>& cut_duals,
            PricingType pricing_type,
            cgs::Value overcost_goal) override;

    virtual std::vector<std::shared_ptr<const cgs::Column>> infeasible_columns(
            const std::vector<std::shared_ptr<const cgs::Column>>& columns,
            const std::vector<std::pair<std::shared_ptr<const cgs::Column>, cgs::Value>>& fixed_columns,
            const std::vector<std::shared_ptr<const cgs::BranchingDecision>>& branching_decisions) const override;

    virtual std::vector<cgs::BranchingCandidate> compute_branching_candidates(
            const cgs::Solution& solution) override;

    virtual std::vector<std::shared_ptr<const cgs::Cut>> separate_cuts(
            const cgs::Solution& solution) override;

    virtual cgs::Value coefficient(
            const cgs::Cut& cut,
            const cgs::Column& column) const override;

    virtual bool equal_extra(
            const cgs::Column& column_1,
            const cgs::Column& column_2) const override;

    virtual std::size_t hash_extra(const cgs::Column& column) const override;

private:

    BranchAndPrice& branch_and_price_;

};

class BranchAndPrice
{

public:

    BranchAndPrice(
            const Instance& instance,
            const BranchAndPriceParameters& parameters,
            BranchAndPriceOutput& output,
            AlgorithmFormatter& algorithm_formatter):
        instance_(instance),
        parameters_(parameters),
        output_(output),
        algorithm_formatter_(algorithm_formatter) { }

    void run();

    JobId number_of_jobs() const { return instance_.number_of_jobs(); }

    Counter number_of_groups() const { return machine_ids_.size(); }

    MachineId multiplicity(Counter group_id) const { return machine_ids_[group_id].size(); }

    /** Largest horizon of the networks. */
    Time horizon() const { return horizon_; }

    /** Restrictions of a node. */
    Restrictions restrictions(
            const std::vector<std::shared_ptr<const cgs::BranchingDecision>>& branching_decisions) const;

    /** Networks of a node (cached). */
    NodeNetworks& node_networks(const Restrictions& restrictions);

    /**
     * Fixing by reduced costs of the networks of a node, with the
     * multipliers of the last pricing and the lengths of the shortest paths
     * of the groups (forward labels computed), if its Lagrangian bound
     * improves the one of the last fixing of the node. At the root, the
     * networks of the root are replaced by the reduced ones.
     */
    void fix_arcs(
            NodeNetworks& node_networks,
            const Restrictions& restrictions,
            bool root,
            const std::vector<double>& multipliers,
            const std::vector<std::pair<std::shared_ptr<const cgs::Cut>, cgs::Value>>& cut_duals,
            const std::vector<double>& lengths);

    /** Separation of the overload elimination cuts. */
    std::vector<std::shared_ptr<const cgs::Cut>> separate_arc_cuts(
            const cgs::Solution& solution);

    /** Processing times of the jobs on the machines of a group. */
    const std::vector<Time>& processing_times(Counter group_id) const
    {
        return networks_[group_id]->problem().processing_times;
    }

    /**
     * Column of a path of the network of a group, with the completion times
     * of its jobs (empty: each job started as early as possible).
     */
    std::shared_ptr<const cgs::Column> column(
            Counter group_id,
            const std::vector<JobId>& path,
            const std::vector<Time>& completion_times = {}) const;

    /**
     * Mass of the relaxation solution of a node for each job: its rejection,
     * its mass on each group, and the completion times of its occurrences.
     */
    struct Masses
    {
        std::vector<double> rejection;

        std::vector<std::vector<double>> groups;

        /** (completion time, value) of the occurrences of each job. */
        std::vector<std::vector<std::pair<Time, double>>> occurrences;
    };

    Masses masses(const cgs::Solution& solution) const;

    /** Node callback: build the schedule of a leaf. */
    cgs::BranchAndPriceNodeCallbackOutput node_callback(
            const cgs::BranchAndPriceNodeCallbackInput& input);

    /** Objective cutoff of the upper bound. */
    double objective_cutoff() const { return (double)upper_bound_ - 1 + CUTOFF_MARGIN; }

private:

    void update_upper_bound(
            const Solution& solution,
            const std::string& s);

    void update_lower_bound(
            Time bound,
            const std::string& s);

    const Instance& instance_;

    const BranchAndPriceParameters& parameters_;

    BranchAndPriceOutput& output_;

    AlgorithmFormatter& algorithm_formatter_;

    /** Machines of each group of identical machines. */
    std::vector<std::vector<MachineId>> machine_ids_;

    /** Group of each machine. */
    std::vector<Counter> machine_group_ids_;

    /** Network of the subproblem of a machine of each group. */
    std::vector<std::shared_ptr<Network>> networks_;

    /** Same networks with all the costs equal to 0 (feasibility phase). */
    std::vector<std::shared_ptr<Network>> zero_cost_networks_;

    /** Largest horizon of the networks. */
    Time horizon_ = 0;

    /** Networks of the last nodes. */
    std::map<std::vector<int64_t>, NodeNetworks> cache_;

    /** Keys of 'cache_', in insertion order. */
    std::deque<std::vector<int64_t>> cache_keys_;

    /** Upper bound (value of the best schedule). */
    Time upper_bound_ = 0;

    /** Lower bound. */
    Time lower_bound_ = 0;

    /** True to stop the branch-and-price (stop_after_root). */
    bool stop_ = false;

};

////////////////////////////////////////////////////////////////////////////////
///////////////////////////////// Pricing solver ///////////////////////////////
////////////////////////////////////////////////////////////////////////////////

cgs::PricingSolver::PricingOutput PricingSolver::solve_pricing(
        bool solve_feasibility,
        const std::vector<std::pair<std::shared_ptr<const cgs::Column>, cgs::Value>>&,
        const std::vector<std::shared_ptr<const cgs::BranchingDecision>>& branching_decisions,
        const std::unordered_set<std::shared_ptr<const cgs::Column>>&,
        const std::vector<cgs::Value>& duals,
        const std::vector<std::pair<std::shared_ptr<const cgs::Cut>, cgs::Value>>& cut_duals,
        PricingType,
        cgs::Value)
{
    // Exact pricing: for each group, the shortest path of its network with
    // the duals of the job rows as multipliers; in the feasibility phase,
    // with all the costs equal to 0. The reduced cost of the path of a group
    // is counted once for each of its machines.
    JobId n = branch_and_price_.number_of_jobs();
    Counter number_of_groups = branch_and_price_.number_of_groups();
    Restrictions restrictions = branch_and_price_.restrictions(branching_decisions);
    NodeNetworks& node_networks = branch_and_price_.node_networks(restrictions);
    std::vector<double> multipliers(duals.begin(), duals.begin() + n);
    std::vector<double> lengths(number_of_groups);
    // Duals of the cuts: costs on the arcs.
    std::shared_ptr<CutArcCosts> arc_costs;
    for (const auto& p: cut_duals) {
        if (p.second == 0)
            continue;
        if (arc_costs == nullptr)
            arc_costs = std::make_shared<CutArcCosts>(n, branch_and_price_.horizon());
        arc_costs->add(p.first, p.second);
    }
    if (arc_costs != nullptr)
        arc_costs->build();
    PricingOutput output;
    output.overcost = 0;
    output.lagrangian_column_values.assign(n + number_of_groups, 0);
    for (Counter group_id = 0; group_id < number_of_groups; ++group_id) {
        Network& network = (solve_feasibility)?
            *node_networks.zero_cost_networks[group_id]:
            *node_networks.networks[group_id];
        network.set_arc_costs(arc_costs);
        network.compute_forward_labels(multipliers);
        double length = network.shortest_path_length(Direction::Forward, multipliers);
        lengths[group_id] = length;
        std::vector<Time> completion_times;
        std::vector<JobId> path = network.shortest_path(
                Direction::Forward,
                multipliers,
                &completion_times);
        double reduced_cost = length - duals[n + group_id];
        MachineId multiplicity = branch_and_price_.multiplicity(group_id);
        output.overcost += multiplicity * reduced_cost;
        for (JobId job_id: path)
            output.lagrangian_column_values[job_id] += multiplicity;
        output.lagrangian_column_values[n + group_id] += multiplicity;
        // The empty path (an idle machine) is a column too: the machine rows
        // are equalities, and the bound includes it.
        if (reduced_cost < -TOLERANCE)
            output.columns.push_back(branch_and_price_.column(group_id, path, completion_times));
    }
    if (!solve_feasibility) {
        branch_and_price_.fix_arcs(
                node_networks,
                restrictions,
                branching_decisions.empty(),
                multipliers,
                cut_duals,
                lengths);
    }
    return output;
}

std::vector<std::shared_ptr<const cgs::Column>> PricingSolver::infeasible_columns(
        const std::vector<std::shared_ptr<const cgs::Column>>& columns,
        const std::vector<std::pair<std::shared_ptr<const cgs::Column>, cgs::Value>>&,
        const std::vector<std::shared_ptr<const cgs::BranchingDecision>>& branching_decisions) const
{
    Restrictions restrictions = branch_and_price_.restrictions(branching_decisions);
    const NodeNetworks& node_networks = branch_and_price_.node_networks(restrictions);
    std::vector<std::shared_ptr<const cgs::Column>> infeasible_columns;
    for (const auto& column: columns) {
        if (column->extra == nullptr)
            continue;
        const ColumnInfo& info = column_info(*column);
        bool infeasible = false;
        if (info.group_id == -1) {
            // Rejection of a job that must be processed.
            infeasible = (restrictions.rejection[info.jobs[0]] == 0);
        } else {
            for (size_t pos = 0; pos < info.jobs.size() && !infeasible; ++pos) {
                infeasible = !restrictions.allowed(
                        info.jobs[pos],
                        info.group_id,
                        info.completion_times[pos]);
            }
            // Path with an arc removed from the network of the node (arc
            // removal, reduced cost fixing): it can't be part of a schedule
            // better than the upper bound.
            if (!infeasible) {
                infeasible = !node_networks.networks[info.group_id]->contains_path(
                        info.jobs,
                        info.completion_times);
            }
        }
        if (infeasible)
            infeasible_columns.push_back(column);
    }
    return infeasible_columns;
}

// Two paths with the same jobs have the same rows (and possibly the same
// cost) but may differ by their completion times: different arcs, so
// different coefficients in the cuts, and different branching decisions and
// fixings ruling them out.
bool PricingSolver::equal_extra(
        const cgs::Column& column_1,
        const cgs::Column& column_2) const
{
    if (column_1.extra == nullptr || column_2.extra == nullptr)
        return column_1.extra == column_2.extra;
    const ColumnInfo& info_1 = column_info(column_1);
    const ColumnInfo& info_2 = column_info(column_2);
    return info_1.group_id == info_2.group_id
        && info_1.jobs == info_2.jobs
        && info_1.completion_times == info_2.completion_times;
}

std::size_t PricingSolver::hash_extra(const cgs::Column& column) const
{
    if (column.extra == nullptr)
        return 0;
    const ColumnInfo& info = column_info(column);
    std::size_t hash = std::hash<Counter>()(info.group_id);
    for (Time completion_time: info.completion_times)
        optimizationtools::hash_combine(hash, std::hash<Time>()(completion_time));
    return hash;
}

std::vector<std::shared_ptr<const cgs::Cut>> PricingSolver::separate_cuts(
        const cgs::Solution& solution)
{
    return branch_and_price_.separate_arc_cuts(solution);
}

cgs::Value PricingSolver::coefficient(
        const cgs::Cut& cut,
        const cgs::Column& column) const
{
    // The cuts are only separated with a single group of machines.
    return cut_coefficient(
            arc_cut(cut),
            column,
            branch_and_price_.processing_times(0),
            branch_and_price_.number_of_jobs());
}

std::vector<cgs::BranchingCandidate> PricingSolver::compute_branching_candidates(
        const cgs::Solution& solution)
{
    JobId n = branch_and_price_.number_of_jobs();
    Counter number_of_groups = branch_and_price_.number_of_groups();
    BranchAndPrice::Masses masses = branch_and_price_.masses(solution);
    std::vector<cgs::BranchingCandidate> candidates;
    auto add_candidate = [&candidates](
            const Decision& decision_1,
            const Decision& decision_2,
            const std::string& name_1,
            const std::string& name_2,
            double score)
    {
        cgs::BranchingCandidate candidate;
        candidate.score = score;
        for (const auto& p: {std::make_pair(decision_1, name_1), std::make_pair(decision_2, name_2)}) {
            auto branching_decision = std::make_shared<cgs::BranchingDecision>();
            branching_decision->name = p.second;
            branching_decision->extra = std::make_shared<Decision>(p.first);
            candidate.branching_decisions.push_back(branching_decision);
        }
        candidates.push_back(candidate);
    };
    for (JobId job_id = 0; job_id < n; ++job_id) {
        std::string job = std::to_string(job_id);

        // Rejection.
        double y = masses.rejection[job_id];
        if (y > TOLERANCE && y < 1 - TOLERANCE) {
            add_candidate(
                    {DecisionType::Processed, job_id},
                    {DecisionType::Rejected, job_id},
                    "processed " + job,
                    "rejected " + job,
                    (std::min)(y, 1 - y));
        }

        // Group.
        if (number_of_groups > 1) {
            for (Counter group_id = 0; group_id < number_of_groups; ++group_id) {
                double a = masses.groups[job_id][group_id];
                if (a > TOLERANCE && a < 1 - TOLERANCE) {
                    add_candidate(
                            {DecisionType::OnGroup, job_id, group_id},
                            {DecisionType::NotOnGroup, job_id, group_id},
                            "job " + job + " on group " + std::to_string(group_id),
                            "job " + job + " not on group " + std::to_string(group_id),
                            (std::min)(a, 1 - a));
                }
            }
        }

        // Completion time: split the completion times of the job in the
        // relaxation solution in the middle.
        const auto& occurrences = masses.occurrences[job_id];
        if (occurrences.empty())
            continue;
        Time a = occurrences[0].first;
        Time b = occurrences[0].first;
        for (const auto& p: occurrences) {
            a = (std::min)(a, p.first);
            b = (std::max)(b, p.first);
        }
        if (a == b)
            continue;
        Time t = (a + b) / 2;
        double mass_left = 0;
        double mass = 0;
        for (const auto& p: occurrences) {
            mass += p.second;
            if (p.first <= t)
                mass_left += p.second;
        }
        add_candidate(
                {DecisionType::CompletionAtMost, job_id, -1, t},
                {DecisionType::CompletionAtLeast, job_id, -1, t + 1},
                "C" + job + " <= " + std::to_string(t),
                "C" + job + " >= " + std::to_string(t + 1),
                (std::min)(mass_left, mass - mass_left));
    }
    if (candidates.empty()) {
        // The node callback prunes the nodes without branching candidate.
        throw std::logic_error(
                FUNC_SIGNATURE + ": "
                "no branching candidate.");
    }
    return candidates;
}

////////////////////////////////////////////////////////////////////////////////
///////////////////////////////// Branch-and-price /////////////////////////////
////////////////////////////////////////////////////////////////////////////////

Restrictions BranchAndPrice::restrictions(
        const std::vector<std::shared_ptr<const cgs::BranchingDecision>>& branching_decisions) const
{
    Restrictions restrictions(number_of_jobs(), number_of_groups(), horizon_);
    for (const auto& branching_decision: branching_decisions) {
        const Decision& decision = *std::static_pointer_cast<const Decision>(branching_decision->extra);
        JobId job_id = decision.job_id;
        switch (decision.type) {
        case DecisionType::Processed:
            restrictions.rejection[job_id] = 0;
            break;
        case DecisionType::Rejected:
            restrictions.rejection[job_id] = 1;
            break;
        case DecisionType::OnGroup:
            for (Counter group_id = 0; group_id < number_of_groups(); ++group_id)
                if (group_id != decision.group_id)
                    restrictions.allowed_groups[job_id][group_id] = 0;
            break;
        case DecisionType::NotOnGroup:
            restrictions.allowed_groups[job_id][decision.group_id] = 0;
            break;
        case DecisionType::CompletionAtMost:
            restrictions.latest[job_id] = (std::min)(restrictions.latest[job_id], decision.time);
            break;
        case DecisionType::CompletionAtLeast:
            restrictions.earliest[job_id] = (std::max)(restrictions.earliest[job_id], decision.time);
            break;
        }
    }
    return restrictions;
}

NodeNetworks& BranchAndPrice::node_networks(const Restrictions& restrictions)
{
    std::vector<int64_t> key = restrictions.key();
    auto it = cache_.find(key);
    if (it != cache_.end())
        return it->second;

    // Copies of the networks of the root, without the states of the jobs
    // that are rejected, on a forbidden group, or completed outside their
    // interval.
    NodeNetworks node_networks;
    auto restrict = [this, &restrictions](const Network& network_root, Counter group_id)
    {
        auto network = std::make_shared<Network>(network_root);
        for (JobId job_id = 0; job_id < number_of_jobs(); ++job_id) {
            if (restrictions.rejection[job_id] == 1
                    || !restrictions.allowed_groups[job_id][group_id]) {
                network->restrict(job_id, 1, 0);
            } else if (restrictions.earliest[job_id] > 0
                    || restrictions.latest[job_id] < horizon_) {
                network->restrict(
                        job_id,
                        restrictions.earliest[job_id],
                        restrictions.latest[job_id]);
            }
        }
        return network;
    };
    for (Counter group_id = 0; group_id < number_of_groups(); ++group_id) {
        node_networks.networks.push_back(restrict(*networks_[group_id], group_id));
        node_networks.zero_cost_networks.push_back(restrict(*zero_cost_networks_[group_id], group_id));
    }

    // The networks of the last nodes are kept: the strong branching
    // evaluates the children one after the other, and the nodes are solved
    // again when they are popped.
    const size_t cache_size = 32;
    if (cache_keys_.size() >= cache_size) {
        cache_.erase(cache_keys_.front());
        cache_keys_.pop_front();
    }
    cache_keys_.push_back(key);
    return cache_.emplace(key, std::move(node_networks)).first->second;
}

void BranchAndPrice::fix_arcs(
        NodeNetworks& node_networks,
        const Restrictions& restrictions,
        bool root,
        const std::vector<double>& multipliers,
        const std::vector<std::pair<std::shared_ptr<const cgs::Cut>, cgs::Value>>& cut_duals,
        const std::vector<double>& lengths)
{
    if (!parameters_.reduced_cost_fixing)
        return;
    JobId n = number_of_jobs();

    // Lagrangian bound of the multipliers of the job rows (the duals of the
    // convexity rows cancel out): the sum of the multipliers, the duals of
    // the cuts times their right-hand sides, the shortest paths of the
    // machines (with the costs of the cuts on the arcs) and the negative
    // reduced costs of the rejections.
    double bound = 0;
    for (const auto& p: cut_duals) {
        if (p.second == 0)
            continue;
        // The cuts are '>=' constraints: a negative dual gives no bound.
        if (p.second < 0)
            return;
        bound += p.second * p.first->lower_bound;
    }
    for (JobId job_id = 0; job_id < n; ++job_id) {
        bound += multipliers[job_id];
        Time rejection_cost = instance_.job(job_id).rejection_cost;
        if (rejection_cost >= 0 && restrictions.rejection[job_id] != 0)
            bound += (std::min)(0.0, rejection_cost - multipliers[job_id]);
    }
    for (Counter group_id = 0; group_id < number_of_groups(); ++group_id) {
        if (lengths[group_id] == INF)
            return;
        bound += multiplicity(group_id) * lengths[group_id];
    }
    if (bound <= node_networks.fixing_bound + TOLERANCE)
        return;
    node_networks.fixing_bound = bound;
    output_.number_of_fixings++;

    // A schedule with a path through an arc on a machine of a group costs at
    // least the bound, minus the shortest path of the group, plus the length
    // of the shortest path through the arc: the arc is removed if it is
    // larger than the objective cutoff.
    for (Counter group_id = 0; group_id < number_of_groups(); ++group_id) {
        Network& network = *node_networks.networks[group_id];
        network.compute_backward_labels(multipliers);
        network.reduce(multipliers, bound - lengths[group_id], objective_cutoff());
        // The columns with a removed arc are removed from the linear program
        // (see 'PricingSolver::infeasible_columns'): the feasibility phase
        // must not generate them either.
        Network& zero_cost_network = *node_networks.zero_cost_networks[group_id];
        std::shared_ptr<const Problem> zero_cost_problem = zero_cost_network.problem_pointer();
        zero_cost_network = network;
        zero_cost_network.set_problem(zero_cost_problem);
        if (root) {
            Counter number_of_arcs = networks_[group_id]->number_of_arcs();
            *networks_[group_id] = network;
            *zero_cost_networks_[group_id] = zero_cost_network;
            output_.number_of_root_fixed_arcs += number_of_arcs - network.number_of_arcs();
        }
    }
}

std::vector<std::shared_ptr<const cgs::Cut>> BranchAndPrice::separate_arc_cuts(
        const cgs::Solution& solution)
{
    // Valid for a single group of at least 2 identical machines, with the
    // jobs that must be processed.
    std::vector<std::shared_ptr<const cgs::Cut>> cuts;
    if (number_of_groups() != 1 || multiplicity(0) < 2)
        return cuts;
    auto start = std::chrono::steady_clock::now();
    JobId n = number_of_jobs();
    MachineId m = multiplicity(0);
    const Problem& problem = networks_[0]->problem();
    Time horizon = problem.maximum_makespan;

    // Arcs of the columns of positive value, the arcs of each job, the
    // average completion time of each job, and the support graph (jobs
    // consecutive in a column).
    std::vector<SupportArc> support_arcs;
    std::vector<double> average_completion_times(n, 0);
    std::vector<std::vector<char>> adjacent(n, std::vector<char>(n, 0));
    for (const auto& p: solution.columns()) {
        if (p.second < TOLERANCE || p.first->extra == nullptr)
            continue;
        const ColumnInfo& info = column_info(*p.first);
        if (info.group_id == -1)
            continue;
        for (size_t pos = 0; pos < info.jobs.size(); ++pos)
            average_completion_times[info.jobs[pos]] += p.second * info.completion_times[pos];
        for_each_arc(info, problem.processing_times, n, [&](JobId i, JobId j, Time q)
        {
            support_arcs.push_back({i, j, q, p.second});
            if (i < n && j < n) {
                adjacent[i][j] = 1;
                adjacent[j][i] = 1;
            }
        });
    }
    std::vector<std::vector<int64_t>> job_arcs(n);
    for (int64_t arc_id = 0; arc_id < (int64_t)support_arcs.size(); ++arc_id) {
        const SupportArc& arc = support_arcs[arc_id];
        if (arc.i < n)
            job_arcs[arc.i].push_back(arc_id);
        if (arc.j < n)
            job_arcs[arc.j].push_back(arc_id);
    }
    std::vector<JobId> eligible_jobs;
    for (JobId job_id = 0; job_id < n; ++job_id)
        if (instance_.job(job_id).rejection_cost < 0)
            eligible_jobs.push_back(job_id);
    if (eligible_jobs.empty())
        return cuts;
    OverloadEliminationSetEvaluator evaluator(
            support_arcs,
            job_arcs,
            problem.processing_times,
            n,
            m,
            horizon);

    // Local search: insertion or removal of a job, while the cut is more
    // violated; the final set is recorded if its cut is violated.
    const double minimum_violation = 1e-2;
    std::map<std::pair<Mask, Time>, double> violated_cuts;
    auto local_search = [&](const Mask& jobs) -> Mask
    {
        evaluator.reset();
        jobs.for_each([&evaluator](JobId job_id) { evaluator.toggle(job_id); });
        Time t_s = 0;
        double lhs = evaluator.evaluate(t_s);
        for (;;) {
            double lhs_best = lhs;
            JobId job_id_best = -1;
            for (JobId job_id: eligible_jobs) {
                evaluator.toggle(job_id);
                Time t_s_new = 0;
                double lhs_new = (evaluator.jobs().empty())? INF: evaluator.evaluate(t_s_new);
                evaluator.toggle(job_id);
                if (lhs_new < lhs_best - TOLERANCE) {
                    lhs_best = lhs_new;
                    job_id_best = job_id;
                }
            }
            if (job_id_best == -1)
                break;
            evaluator.toggle(job_id_best);
            lhs = lhs_best;
        }
        lhs = evaluator.evaluate(t_s);
        if (lhs < 2 - minimum_violation)
            violated_cuts[{evaluator.jobs(), t_s}] = lhs;
        return evaluator.jobs();
    };

    // Initial sets (Oliveira and Pessoa, 2020): with the jobs sorted by
    // average completion time, for each k, the connected component of the
    // k-th job in the support graph induced by the first k jobs.
    std::vector<JobId> sorted_jobs = eligible_jobs;
    std::sort(sorted_jobs.begin(), sorted_jobs.end(), [&](JobId job_id_1, JobId job_id_2)
            {
                return average_completion_times[job_id_1] < average_completion_times[job_id_2];
            });
    std::set<Mask> initial_sets;
    Mask prefix;
    for (JobId job_id: sorted_jobs) {
        prefix.set(job_id);
        Mask component;
        component.set(job_id);
        std::vector<JobId> stack = {job_id};
        while (!stack.empty()) {
            JobId job_id_cur = stack.back();
            stack.pop_back();
            prefix.for_each([&](JobId job_id_next)
            {
                if (adjacent[job_id_cur][job_id_next] && !component.get(job_id_next)) {
                    component.set(job_id_next);
                    stack.push_back(job_id_next);
                }
            });
        }
        initial_sets.insert(component);
    }
    // Overload elimination cuts: local search from the initial sets.
    std::set<Mask> candidate_sets = initial_sets;
    if (parameters_.overload_elimination_cuts) {
        for (const Mask& jobs: initial_sets)
            candidate_sets.insert(local_search(jobs));
    }

    // Rounded capacity cuts (Uchoa et al., 2008): for each candidate set,
    // the most violated multiplier r = k / tau in (0, 1]. With L (resp. E)
    // the times at which paths leave (resp. enter) the set, the violation
    //     ceil(r p(S)) - sum_{q in L} ceil(r q) v_q + sum_{q in E} floor(r q) u_q
    // only changes at the multipliers a / q (q in L, E) and a / p(S), so it is
    // maximum at one of them (their Proposition 4). The candidate sets are the
    // sets of the overload elimination cuts, and the connected sets of the
    // support graph (it is enough to consider them, their Proposition 3), by
    // increasing size from 2 to 10, until 300 sets are checked or 50
    // violated cuts are found.
    std::map<std::pair<Mask, std::pair<Time, Time>>, double> violated_rounded_capacity_cuts;
    if (parameters_.rounded_capacity_cuts) {
        // Most violated multiplier k / tau of the cut of a set, by the
        // rounding losses: with the balance
        //     sum_{q in L} q v_q - sum_{q in E} q u_q = p(S)
        // of the paths, the violation at r is
        //     up(r p(S)) - sum_{q in L} up(r q) v_q - sum_{q in E} down(r q) u_q
        // with up(x) = ceil(x) - x and down(x) = x - floor(x). It is
        // piecewise constant, hence maximum on an interval starting at an
        // increase: at a multiplier a / q (q in E, the floor increases at
        // r >= a / q), or just after a / p(S) (the ceil increases for
        // r > a / p(S)); only those are evaluated (see below for the
        // entering terms), the losses being
        // subtracted by decreasing weight until the violation can't exceed
        // 'threshold' (most of the multipliers are discarded by their first
        // terms, or by up(r p(S)) alone). Returns the violation if it exceeds
        // 'threshold' (k_best = -1 otherwise). Compared with a sweep of all
        // the multipliers (about 60000 on 50 jobs and 2 machines), it skips
        // the decreases (at a / q, q in L) and needs no merge.
        struct Term
        {
            Time q;
            double weight;
            bool leaving;
        };
        std::vector<Term> terms;
        auto evaluate_rounded_capacity_cut = [&](const Mask& jobs, double threshold, Time& k_best, Time& tau_best) -> double
        {
            evaluator.reset();
            jobs.for_each([&evaluator](JobId job_id) { evaluator.toggle(job_id); });
            Time p = evaluator.total_processing_time();
            terms.clear();
            for (Time q = 1; q <= horizon; ++q) {
                double v = evaluator.leaving(q);
                double u = evaluator.entering(q);
                if (v > TOLERANCE)
                    terms.push_back({q, v, true});
                if (u > TOLERANCE)
                    terms.push_back({q, u, false});
            }
            std::sort(terms.begin(), terms.end(), [](const Term& term_1, const Term& term_2)
                    {
                        return term_1.weight > term_2.weight;
                    });
            double violation_best = threshold;
            k_best = -1;
            tau_best = -1;
            // At r = 1, the violation is 0 (the balance).
            if (0 > violation_best) {
                violation_best = 0;
                k_best = 1;
                tau_best = 1;
            }
            // Violation at a / b (b > 0), or just after it if 'after', whose
            // up(r p(S)) is 'g', if it exceeds violation_best.
            auto evaluate_multiplier = [&](Time a, Time b, bool after, double g) -> double
            {
                double limit = g - violation_best - TOLERANCE;
                double loss = 0;
                for (const Term& term: terms) {
                    Time remainder = (a * term.q) % b;
                    double fraction = 0;
                    if (term.leaving) {
                        fraction = (after)? (double)(b - remainder) / b: (double)((b - remainder) % b) / b;
                    } else {
                        fraction = (double)remainder / b;
                    }
                    loss += term.weight * fraction;
                    if (loss >= limit)
                        return -INF;
                }
                return g - loss;
            };
            // Just after a / p(S).
            Time a_after = -1;
            for (Time a = 0; a < p; ++a) {
                double violation = evaluate_multiplier(a, p, true, 1.0);
                if (violation > violation_best) {
                    violation_best = violation;
                    a_after = a;
                }
            }
            // At a / q, q in E, the weight of q being at least 0.05: the
            // violation at a / q exceeds the one just before by about u_q
            // (and the other terms at a / q), so the light terms only give
            // slightly more violated cuts than the intervals before them,
            // while each of them has q multipliers (on the instances of
            // Pessoa et al. (2010) with 50 jobs and 2 machines: about 5
            // times faster, the best violation of 2 sets out of 50 smaller
            // by 0.02, no violated cut lost).
            for (const Term& term: terms) {
                if (term.leaving)
                    continue;
                if (term.weight < 0.05)
                    continue;
                Time b = term.q;
                for (Time a = 1; a < b; ++a) {
                    double g = (double)((b - (a * p) % b) % b) / b;
                    if (g <= violation_best + TOLERANCE)
                        continue;
                    double violation = evaluate_multiplier(a, b, false, g);
                    if (violation > violation_best) {
                        violation_best = violation;
                        k_best = a;
                        tau_best = b;
                        a_after = -1;
                    }
                }
            }
            if (a_after != -1) {
                // A multiplier of the interval: the next one after
                // a_after / p(S), of denominator p(S) or a time of a term.
                k_best = a_after + 1;
                tau_best = p;
                for (const Term& term: terms) {
                    Time b = term.q;
                    Time a = (a_after * b) / p + 1;
                    if (a * tau_best < k_best * b) {
                        k_best = a;
                        tau_best = b;
                    }
                }
            }
            return (k_best == -1)? threshold: violation_best;
        };
        // Records the cut of a set if it is violated; returns its violation
        // and its multiplier k_best / tau_best.
        auto check = [&](const Mask& jobs, double threshold, Time& k_best, Time& tau_best) -> double
        {
            double violation_best = evaluate_rounded_capacity_cut(jobs, threshold, k_best, tau_best);
            if (k_best != -1 && violation_best > minimum_violation) {
                Time a = k_best;
                Time b = tau_best;
                while (b != 0) {
                    Time c = a % b;
                    a = b;
                    b = c;
                }
                violated_rounded_capacity_cuts[{jobs, {k_best / a, tau_best / a}}] = violation_best;
            }
            return violation_best;
        };
        // Connected sets by increasing size.
        Counter number_of_checked_sets = 0;
        // At most n^2 sets in Uchoa et al. (2008); 300 here, the checks of
        // more sets didn't give better root bounds on the instances of
        // Pessoa et al. (2010) with 4 machines, and the sweep of a set is
        // longer than with their capacities (its multipliers have the times
        // as denominators).
        Counter maximum_number_of_checked_sets = (std::min)(
                (Counter)300,
                (Counter)eligible_jobs.size() * (Counter)eligible_jobs.size());
        std::set<Mask> level;
        for (JobId job_id_1: eligible_jobs) {
            for (JobId job_id_2: eligible_jobs) {
                if (job_id_1 < job_id_2 && adjacent[job_id_1][job_id_2]) {
                    Mask jobs;
                    jobs.set(job_id_1);
                    jobs.set(job_id_2);
                    level.insert(jobs);
                }
            }
        }
        for (JobId size = 2; size <= 10 && !level.empty(); ++size) {
            for (const Mask& jobs: level) {
                if (number_of_checked_sets >= maximum_number_of_checked_sets
                        || violated_rounded_capacity_cuts.size() >= 50) {
                    break;
                }
                number_of_checked_sets++;
                Time k = -1;
                Time tau = -1;
                check(jobs, minimum_violation, k, tau);
            }
            if (number_of_checked_sets >= maximum_number_of_checked_sets
                    || violated_rounded_capacity_cuts.size() >= 50) {
                break;
            }
            std::set<Mask> next_level;
            for (const Mask& jobs: level) {
                jobs.for_each([&](JobId job_id)
                {
                    for (JobId job_id_next: eligible_jobs) {
                        if (adjacent[job_id][job_id_next] && !jobs.get(job_id_next)) {
                            Mask jobs_next = jobs;
                            jobs_next.set(job_id_next);
                            next_level.insert(jobs_next);
                        }
                    }
                });
                if ((Counter)next_level.size() >= maximum_number_of_checked_sets)
                    break;
            }
            level = next_level;
        }
        // Local search from the candidate sets, if no cut is violated so
        // far: insertion or removal of a job (of the set or adjacent to it
        // in the support graph), while the cut is more violated. Unlike the
        // enumeration, the sets are not limited in size: the violated cuts
        // found are mostly on large sets (30 to 46 jobs on the instances of
        // Pessoa et al. (2010) with 40 and 50 jobs and 4 machines). A
        // descent checks about 20 to 40 sets, hence only when the cheaper
        // separations fail; the starts are taken by
        // decreasing violation, and it stops once 10 violated cuts are found
        // (with 1, the many more rounds cost more than the separation).
        if (violated_cuts.empty() && violated_rounded_capacity_cuts.empty()) {
            std::set<Mask> visited_sets;
            // The starts by decreasing violation.
            std::vector<std::pair<double, Mask>> starts;
            for (const Mask& jobs_start: candidate_sets) {
                Time k = -1;
                Time tau = -1;
                starts.push_back({evaluate_rounded_capacity_cut(jobs_start, -INF, k, tau), jobs_start});
            }
            std::sort(starts.begin(), starts.end(), [](const auto& p1, const auto& p2)
                    {
                        return (p1.first != p2.first)? p1.first > p2.first: p1.second < p2.second;
                    });
            for (const auto& start: starts) {
                const Mask& jobs_start = start.second;
                if (violated_rounded_capacity_cuts.size() >= 10
                        || parameters_.timer.needs_to_end()) {
                    break;
                }
                Mask jobs = jobs_start;
                if (!visited_sets.insert(jobs).second)
                    continue;
                for (;;) {
                    Time k = -1;
                    Time tau = -1;
                    double violation = check(jobs, -INF, k, tau);
                    if (k == -1)
                        break;
                    Mask neighbors;
                    jobs.for_each([&](JobId job_id)
                    {
                        neighbors.set(job_id);
                        for (JobId job_id_next: eligible_jobs)
                            if (adjacent[job_id][job_id_next])
                                neighbors.set(job_id_next);
                    });
                    double violation_best = violation;
                    JobId job_id_best = -1;
                    neighbors.for_each([&](JobId job_id)
                    {
                        Mask jobs_new = jobs;
                        if (jobs_new.get(job_id)) {
                            jobs_new.reset(job_id);
                        } else {
                            jobs_new.set(job_id);
                        }
                        if (jobs_new.empty() || !visited_sets.insert(jobs_new).second)
                            return;
                        Time k_new = -1;
                        Time tau_new = -1;
                        double violation_new = evaluate_rounded_capacity_cut(jobs_new, violation_best, k_new, tau_new);
                        if (violation_new > violation_best + TOLERANCE) {
                            violation_best = violation_new;
                            job_id_best = job_id;
                        }
                    });
                    if (job_id_best == -1)
                        break;
                    if (jobs.get(job_id_best)) {
                        jobs.reset(job_id_best);
                    } else {
                        jobs.set(job_id_best);
                    }
                }
            }
        }
    }

    // The most violated cuts.
    std::vector<std::pair<std::pair<Mask, Time>, double>> sorted_cuts(
            violated_cuts.begin(),
            violated_cuts.end());
    std::sort(sorted_cuts.begin(), sorted_cuts.end(), [](const auto& p1, const auto& p2)
            {
                return (p1.second != p2.second)? p1.second < p2.second: p1.first < p2.first;
            });
    const size_t maximum_number_of_cuts = 50;
    if (sorted_cuts.size() > maximum_number_of_cuts)
        sorted_cuts.resize(maximum_number_of_cuts);
    for (const auto& p: sorted_cuts) {
        auto extra = std::make_shared<ArcCut>();
        extra->jobs = p.first.first;
        extra->t_s = p.first.second;
        Time total_processing_time = 0;
        extra->jobs.for_each([&](JobId job_id) { total_processing_time += problem.processing_times[job_id]; });
        extra->r = total_processing_time - (m - 1) * (extra->t_s - 1);
        extra->q0 = (std::max)(extra->r - 1, horizon - total_processing_time + m * (extra->t_s - 1) + 1);
        extra->horizon = horizon;
        auto cut = std::make_shared<cgs::Cut>();
        cut->name = "overload elimination";
        cut->robust = true;
        cut->lower_bound = 2;
        cut->upper_bound = std::numeric_limits<double>::infinity();
        cut->extra = extra;
        cuts.push_back(cut);
    }
    std::vector<std::pair<std::pair<Mask, std::pair<Time, Time>>, double>> sorted_rounded_capacity_cuts(
            violated_rounded_capacity_cuts.begin(),
            violated_rounded_capacity_cuts.end());
    std::sort(sorted_rounded_capacity_cuts.begin(), sorted_rounded_capacity_cuts.end(), [](const auto& p1, const auto& p2)
            {
                return (p1.second != p2.second)? p1.second > p2.second: p1.first < p2.first;
            });
    if (sorted_rounded_capacity_cuts.size() > maximum_number_of_cuts)
        sorted_rounded_capacity_cuts.resize(maximum_number_of_cuts);
    for (const auto& p: sorted_rounded_capacity_cuts) {
        auto extra = std::make_shared<ArcCut>();
        extra->type = ArcCutType::RoundedCapacity;
        extra->jobs = p.first.first;
        extra->k = p.first.second.first;
        extra->tau = p.first.second.second;
        extra->horizon = horizon;
        Time total_processing_time = 0;
        extra->jobs.for_each([&](JobId job_id) { total_processing_time += problem.processing_times[job_id]; });
        auto cut = std::make_shared<cgs::Cut>();
        cut->name = "rounded capacity";
        cut->robust = true;
        cut->lower_bound = (double)((extra->k * total_processing_time + extra->tau - 1) / extra->tau);
        cut->upper_bound = std::numeric_limits<double>::infinity();
        cut->extra = extra;
        cuts.push_back(cut);
    }
    output_.number_of_cuts += cuts.size();
    output_.number_of_separations++;
    output_.separation_time += std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    return cuts;
}

std::shared_ptr<const cgs::Column> BranchAndPrice::column(
        Counter group_id,
        const std::vector<JobId>& path,
        const std::vector<Time>& completion_times) const
{
    JobId n = number_of_jobs();
    const Problem& problem = networks_[group_id]->problem();
    auto info = std::make_shared<ColumnInfo>();
    info->group_id = group_id;
    info->jobs = path;
    info->completion_times = (completion_times.empty())?
        problem.completion_times(path):
        completion_times;
    std::vector<double> occurrences(n, 0);
    for (JobId job_id: path)
        occurrences[job_id] += 1;
    auto column = std::make_shared<cgs::Column>();
    column->objective_coefficient = 0;
    for (size_t pos = 0; pos < path.size(); ++pos)
        column->objective_coefficient += problem.cost(path[pos], info->completion_times[pos]);
    for (JobId job_id = 0; job_id < n; ++job_id)
        if (occurrences[job_id] != 0)
            column->elements.push_back({job_id, occurrences[job_id]});
    column->elements.push_back({n + group_id, 1});
    column->extra = info;
    return column;
}

BranchAndPrice::Masses BranchAndPrice::masses(const cgs::Solution& solution) const
{
    JobId n = number_of_jobs();
    Masses masses;
    masses.rejection.assign(n, 0);
    masses.groups.assign(n, std::vector<double>(number_of_groups(), 0));
    masses.occurrences.assign(n, {});
    for (const auto& p: solution.columns()) {
        double value = p.second;
        if (value < TOLERANCE || p.first->extra == nullptr)
            continue;
        const ColumnInfo& info = column_info(*p.first);
        if (info.group_id == -1) {
            masses.rejection[info.jobs[0]] += value;
            continue;
        }
        for (size_t pos = 0; pos < info.jobs.size(); ++pos) {
            JobId job_id = info.jobs[pos];
            masses.groups[job_id][info.group_id] += value;
            masses.occurrences[job_id].push_back({info.completion_times[pos], value});
        }
    }
    return masses;
}

cgs::BranchAndPriceNodeCallbackOutput BranchAndPrice::node_callback(
        const cgs::BranchAndPriceNodeCallbackInput& input)
{
    cgs::BranchAndPriceNodeCallbackOutput output;
    if (input.depth == 0) {
        // The columns with an arc removed by reduced cost fixing are removed
        // from the linear program: its value only bounds the schedules
        // better than the upper bound.
        output_.root_bound = (std::min)(
                input.relaxation_solution.objective_value(),
                (double)upper_bound_);
        output_.root_time = parameters_.timer.elapsed_time();
        if (parameters_.stop_after_root)
            stop_ = true;
    }

    // Leaf: each job is rejected, or processed on a single group with a
    // single completion time.
    JobId n = number_of_jobs();
    Masses masses = this->masses(input.relaxation_solution);
    std::vector<Counter> job_group_ids(n, -1);
    std::vector<Time> completion_times(n, -1);
    for (JobId job_id = 0; job_id < n; ++job_id) {
        double y = masses.rejection[job_id];
        if (y > TOLERANCE && y < 1 - TOLERANCE)
            return output;
        if (y >= 1 - TOLERANCE)
            continue;
        for (Counter group_id = 0; group_id < number_of_groups(); ++group_id) {
            if (masses.groups[job_id][group_id] > TOLERANCE) {
                if (job_group_ids[job_id] != -1)
                    return output;
                job_group_ids[job_id] = group_id;
            }
        }
        for (const auto& p: masses.occurrences[job_id]) {
            if (completion_times[job_id] != -1 && p.first != completion_times[job_id])
                return output;
            completion_times[job_id] = p.first;
        }
    }

    // The jobs of each group are fixed intervals, at most as many at any
    // time as the machines of the group: interval coloring, the jobs by
    // start time, each on a machine free at its start.
    std::vector<std::vector<JobId>> machine_sequences(instance_.number_of_machines());
    for (Counter group_id = 0; group_id < number_of_groups(); ++group_id) {
        const Problem& problem = networks_[group_id]->problem();
        std::vector<JobId> job_ids;
        for (JobId job_id = 0; job_id < n; ++job_id)
            if (job_group_ids[job_id] == group_id)
                job_ids.push_back(job_id);
        auto start = [&problem, &completion_times](JobId job_id)
        {
            return completion_times[job_id] - problem.processing_times[job_id];
        };
        std::sort(job_ids.begin(), job_ids.end(), [&start](JobId job_id_1, JobId job_id_2)
                {
                    return start(job_id_1) < start(job_id_2);
                });
        std::vector<Time> free_times(multiplicity(group_id), 0);
        for (JobId job_id: job_ids) {
            MachineId machine_pos = -1;
            for (MachineId pos = 0; pos < multiplicity(group_id); ++pos) {
                if (free_times[pos] <= start(job_id)
                        && (machine_pos == -1 || free_times[pos] > free_times[machine_pos])) {
                    machine_pos = pos;
                }
            }
            if (machine_pos == -1) {
                throw std::logic_error(
                        FUNC_SIGNATURE + ": "
                        "interval coloring failed.");
            }
            machine_sequences[machine_ids_[group_id][machine_pos]].push_back(job_id);
            free_times[machine_pos] = completion_times[job_id];
        }
    }
    output_.number_of_leaves++;
    update_upper_bound(build_parallel_solution(instance_, machine_sequences), "leaf");

    // The node is pruned: its bound is its value, at least the upper bound.
    output.objective_cutoff = objective_cutoff();
    for (MachineId machine_id = 0; machine_id < instance_.number_of_machines(); ++machine_id)
        if (!machine_sequences[machine_id].empty())
            output.columns.push_back(column(machine_group_ids_[machine_id], machine_sequences[machine_id]));
    return output;
}

void BranchAndPrice::update_upper_bound(
        const Solution& solution,
        const std::string& s)
{
    if (!solution.feasible())
        return;
    algorithm_formatter_.update_solution(solution, s);
    Time value = (Time)solution.objective_value();
    if (value < upper_bound_)
        upper_bound_ = value;
}

void BranchAndPrice::update_lower_bound(
        Time bound,
        const std::string& s)
{
    bound = (std::min)(bound, upper_bound_);
    if (bound <= lower_bound_)
        return;
    lower_bound_ = bound;
    if (instance_.objective() == Objective::TotalTardiness) {
        algorithm_formatter_.update_total_tardiness_bound(bound, s);
    } else {
        algorithm_formatter_.update_total_flow_time_bound(bound, s);
    }
}

void BranchAndPrice::run()
{
    if (instance_.has_setup_times()) {
        throw std::invalid_argument(
                FUNC_SIGNATURE + ": "
                "setup times are not supported.");
    }
    MachineId m = instance_.number_of_machines();
    JobId n = instance_.number_of_jobs();

    // Groups of identical machines and their networks.
    machine_ids_ = identical_machine_groups(instance_);
    machine_group_ids_.assign(m, -1);
    for (Counter group_id = 0; group_id < number_of_groups(); ++group_id) {
        for (MachineId machine_id: machine_ids_[group_id])
            machine_group_ids_[machine_id] = group_id;
        std::shared_ptr<const Problem> problem = build_machine_problem(instance_, machine_ids_[group_id][0]);
        auto zero_cost_problem = std::make_shared<Problem>(*problem);
        std::fill(zero_cost_problem->weights.begin(), zero_cost_problem->weights.end(), 0);
        networks_.push_back(std::make_shared<Network>(Network::initial_network(problem)));
        zero_cost_networks_.push_back(std::make_shared<Network>(Network::initial_network(zero_cost_problem)));
        output_.number_of_arcs += networks_.back()->number_of_arcs();
        if (parameters_.interchange_dominance) {
            // Same arcs in both networks: the dominance of the real costs.
            Counter number_of_arcs = networks_.back()->number_of_arcs();
            networks_.back()->remove_interchange_dominated_arcs(*problem);
            zero_cost_networks_.back()->remove_interchange_dominated_arcs(*problem);
            output_.number_of_dominated_arcs += number_of_arcs - networks_.back()->number_of_arcs();
        }
        horizon_ = (std::max)(horizon_, problem->maximum_makespan);
    }
    algorithm_formatter_.print_header();

    // Upper bound: the list schedules (also the initial columns), and the
    // cutoff of the instance. The branch-and-price is meant as a dual
    // algorithm: with the optimal value as cutoff, it proves its optimality.
    Solution initial_solution = time_indexed::initial_solution(instance_, networks_[0]->problem());
    upper_bound_ = (Time)initial_solution.objective_value();
    algorithm_formatter_.update_solution(initial_solution, "initial solution");
    if (n == 0) {
        update_lower_bound(0, "no job");
        return;
    }
    // The supported objectives are minimized.
    if (instance_.cutoff() < upper_bound_)
        upper_bound_ = instance_.cutoff();

    // Master problem: a row for each job and a convexity row for each group
    // of identical machines (its number of machines).
    cgs::Model model;
    model.objective_sense = optimizationtools::ObjectiveDirection::Minimize;
    for (JobId job_id = 0; job_id < n; ++job_id) {
        cgs::Row row;
        row.lower_bound = 1;
        row.upper_bound = 1;
        row.coefficient_lower_bound = 0;
        row.coefficient_upper_bound = horizon_;
        model.rows.push_back(row);
    }
    for (Counter group_id = 0; group_id < number_of_groups(); ++group_id) {
        cgs::Row row;
        row.lower_bound = multiplicity(group_id);
        row.upper_bound = multiplicity(group_id);
        row.coefficient_lower_bound = 0;
        row.coefficient_upper_bound = 1;
        model.rows.push_back(row);
    }
    // Rejection of the jobs with a rejection cost.
    for (JobId job_id = 0; job_id < n; ++job_id) {
        Time rejection_cost = instance_.job(job_id).rejection_cost;
        if (rejection_cost < 0)
            continue;
        auto info = std::make_shared<ColumnInfo>();
        info->jobs = {job_id};
        auto column = std::make_shared<cgs::Column>();
        column->type = cgs::VariableType::Integer;
        column->lower_bound = 0;
        column->upper_bound = 1;
        column->objective_coefficient = rejection_cost;
        column->elements.push_back({job_id, 1});
        column->extra = info;
        model.static_columns.push_back(column);
    }
    model.pricing_solver = std::unique_ptr<PricingSolver>(new PricingSolver(*this));

    cgs::BranchAndPriceParameters bp_parameters;
    // The log of the branch-and-price of columngenerationsolver from
    // verbosity level 2.
    bp_parameters.verbosity_level = (parameters_.verbosity_level >= 2)? 1: 0;
    bp_parameters.timer = parameters_.timer;
    bp_parameters.timer.add_end_boolean(&stop_);
    bp_parameters.maximum_number_of_branching_candidates = parameters_.maximum_number_of_branching_candidates;
    bp_parameters.strong_branching_maximum_number_of_iterations = parameters_.strong_branching_maximum_number_of_iterations;
    cgs::ColumnGenerationParameters& cg_parameters = bp_parameters.column_generation_parameters;
#if defined(HIGHS_FOUND)
    cg_parameters.solver_name = cgs::SolverName::Highs;
#else
    cg_parameters.solver_name = cgs::SolverName::CLP;
#endif
    if (!parameters_.linear_programming_solver.empty())
        cg_parameters.solver_name = cgs::s2lps(parameters_.linear_programming_solver);
    cg_parameters.static_wentges_smoothing_parameter = parameters_.wentges_smoothing_parameter;
    cg_parameters.wentges_smoothing_best_bound_center = true;
    cg_parameters.self_adjusting_wentges_smoothing = parameters_.self_adjusting_wentges_smoothing;
    cg_parameters.automatic_directional_smoothing = parameters_.automatic_directional_smoothing;
    cg_parameters.objective_cutoff = objective_cutoff();
    cg_parameters.maximum_number_of_cutting_plane_iterations = parameters_.maximum_number_of_cutting_plane_iterations;
    cg_parameters.maximum_number_of_robust_cuts_per_round = parameters_.maximum_number_of_cuts_per_round;
    if (parameters_.cuts == 1) {
        bp_parameters.cutting_planes = cgs::Activation::Initial;
    } else if (parameters_.cuts == 2) {
        bp_parameters.cutting_planes = cgs::Activation::Always;
    }

    // Initial columns: the machines of the initial solution and the empty
    // path of each group.
    for (MachineId machine_id = 0; machine_id < m; ++machine_id) {
        std::vector<JobId> sequence;
        for (const auto& scheduled_job: initial_solution.machine(machine_id).jobs)
            sequence.push_back(scheduled_job.job_id);
        if (!sequence.empty())
            bp_parameters.initial_columns.push_back(column(machine_group_ids_[machine_id], sequence));
    }
    for (Counter group_id = 0; group_id < number_of_groups(); ++group_id)
        bp_parameters.initial_columns.push_back(column(group_id, {}));

    bp_parameters.node_callback = [this](const cgs::BranchAndPriceNodeCallbackInput& input)
    {
        return node_callback(input);
    };
    bp_parameters.new_bound_callback = [this](const cgs::Output& output)
    {
        if (output.bound != -std::numeric_limits<double>::infinity())
            update_lower_bound((Time)std::ceil(output.bound - TOLERANCE), "branch-and-price");
    };

    cgs::BranchAndPriceOutput bp_output = cgs::branch_and_price(model, bp_parameters);
    if (bp_output.solution.feasible()) {
        // Integer solution found by columngenerationsolver (the integer
        // relaxation solutions are also leaves, built by the node callback).
        std::vector<std::vector<JobId>> machine_sequences(m);
        std::vector<MachineId> positions(number_of_groups(), 0);
        for (const auto& p: bp_output.solution.columns()) {
            const ColumnInfo& info = column_info(*p.first);
            if (info.group_id == -1)
                continue;
            for (Counter copy = 0; copy < (Counter)std::round(p.second); ++copy) {
                MachineId machine_id = machine_ids_[info.group_id][positions[info.group_id]++];
                machine_sequences[machine_id] = info.jobs;
            }
        }
        update_upper_bound(build_parallel_solution(instance_, machine_sequences), "branch-and-price");
    }
    output_.number_of_nodes = bp_output.number_of_nodes;
    output_.maximum_depth = bp_output.maximum_depth;
    output_.number_of_column_generation_iterations = bp_output.number_of_column_generation_iterations;
    output_.lp_time = bp_output.time_lpsolve;
    output_.lp_construction_time = bp_output.time_lp_construction;
    output_.pricing_time = bp_output.time_pricing;
    // A node with an integer relaxation solution is a leaf: its schedule is
    // built by the node callback, which prunes it.
    if (bp_output.optimal) {
        // No schedule better than the upper bound.
        update_lower_bound(upper_bound_, "branch-and-price");
        // Root pruned by the cutoff before the node callback.
        if (bp_output.number_of_nodes <= 1 && output_.root_time == 0) {
            output_.root_bound = (std::min)(bp_output.bound, (double)upper_bound_);
            output_.root_time = parameters_.timer.elapsed_time();
        }
    } else if (bp_output.bound != -std::numeric_limits<double>::infinity()) {
        // Infinite if the linear program without the columns with an arc
        // removed by reduced cost fixing is infeasible.
        double bound = (std::min)(bp_output.bound, (double)upper_bound_);
        update_lower_bound((Time)std::ceil(bound - TOLERANCE), "branch-and-price");
    }
}

}

#endif

const BranchAndPriceOutput parallelschedulingsolver::branch_and_price(
        const Instance& instance,
        const BranchAndPriceParameters& parameters)
{
    BranchAndPriceOutput output(instance);
    AlgorithmFormatter algorithm_formatter(instance, parameters, output);
    algorithm_formatter.start("Branch-and-price");

#if defined(HIGHS_FOUND) || defined(CLP_FOUND)
    BranchAndPrice algorithm(instance, parameters, output, algorithm_formatter);
    algorithm.run();
#else
    throw std::invalid_argument(
            FUNC_SIGNATURE + ": "
            "branch-and-price requires an LP solver (HiGHS or CLP).");
#endif

    algorithm_formatter.end();
    return output;
}
