/**
 * Branch-and-bound on the priority lists for P || sum T_j (Tanaka and Araki,
 * 2008).
 *
 * Some optimal schedule is the list schedule of a priority list: each job, in
 * the order of the list, on the machine available first. The algorithm
 * searches the lists depth-first, fixing the jobs from the first to the
 * last, with:
 * - the removal of the jobs that are on time in any list schedule;
 * - the branch restrictions of the dominance conditions of Emmons (1969)
 *   between two jobs of a machine (Rules 1 and 2);
 * - a fathoming test: if all the unscheduled jobs are tardy in the list
 *   schedule of the shortest processing time order, it is optimal;
 * - two lower bounds of the unscheduled jobs: the tardiness of the jobs that
 *   are tardy in the shortest processing time order, and the Lagrangian
 *   relaxation of the time-indexed capacity constraints (at most m jobs in
 *   process at each time), with the multipliers of the root (subgradient
 *   optimization) and the earliest start times restricted by the dominance
 *   conditions.
 *
 * Identical parallel machines (or a single machine), total tardiness (all the
 * weights equal to 1), without release dates, setup times nor rejection
 * costs.
 *
 * S. Tanaka, M. Araki (2008). A branch-and-bound algorithm with Lagrangian
 * relaxation to minimize total tardiness on identical parallel machines.
 * International Journal of Production Economics, 113(1), 446-458.
 */

#pragma once

#include "parallelschedulingsolver/algorithm_formatter.hpp"

namespace parallelschedulingsolver
{

struct BranchAndBoundListSchedulingParameters: Parameters
{
    /**
     * Number of restarts of the local search for the initial solution (0:
     * the best of the list schedules of the shortest processing times and of
     * the earliest due dates).
     */
    Counter initial_local_search_number_of_restarts = 1;

    /** Branch restrictions and earliest start times by the dominance conditions. */
    bool dominance = true;

    /** Lagrangian lower bound. */
    bool lagrangian_bound = true;


    virtual int format_width() const override { return 37; }

    virtual void format(std::ostream& os) const override
    {
        Parameters::format(os);
        int width = format_width();
        os
            << std::setw(width) << std::left << "Initial local search restarts: " << initial_local_search_number_of_restarts << std::endl
            << std::setw(width) << std::left << "Dominance: " << dominance << std::endl
            << std::setw(width) << std::left << "Lagrangian bound: " << lagrangian_bound << std::endl
            ;
    }

    virtual nlohmann::json to_json() const override
    {
        nlohmann::json json = Parameters::to_json();
        json.merge_patch({
                {"InitialLocalSearchNumberOfRestarts", initial_local_search_number_of_restarts},
                {"Dominance", dominance},
                {"LagrangianBound", lagrangian_bound}});
        return json;
    }
};

struct BranchAndBoundListSchedulingOutput: Output
{
    BranchAndBoundListSchedulingOutput(
            const Instance& instance):
        Output(instance) { }

    /** Number of jobs removed by the preprocessing (always on time). */
    JobId number_of_removed_jobs = 0;

    /** Lagrangian bound of the root. */
    double root_bound = 0;

    /** Number of subgradient iterations at the root. */
    Counter number_of_subgradient_iterations = 0;

    /** Number of nodes. */
    Counter number_of_nodes = 0;

    virtual int format_width() const override { return 31; }

    virtual void format(std::ostream& os) const override
    {
        Output::format(os);
        int width = format_width();
        os
            << std::setw(width) << std::left << "Removed jobs: " << number_of_removed_jobs << std::endl
            << std::setw(width) << std::left << "Root bound: " << root_bound << std::endl
            << std::setw(width) << std::left << "Subgradient iterations: " << number_of_subgradient_iterations << std::endl
            << std::setw(width) << std::left << "Number of nodes: " << number_of_nodes << std::endl
            ;
    }

    virtual nlohmann::json to_json() const override
    {
        nlohmann::json json = Output::to_json();
        json.merge_patch({
                {"NumberOfRemovedJobs", number_of_removed_jobs},
                {"RootBound", root_bound},
                {"NumberOfSubgradientIterations", number_of_subgradient_iterations},
                {"NumberOfNodes", number_of_nodes},
                });
        return json;
    }
};

const BranchAndBoundListSchedulingOutput branch_and_bound_list_scheduling(
        const Instance& instance,
        const BranchAndBoundListSchedulingParameters& parameters = {});

}
