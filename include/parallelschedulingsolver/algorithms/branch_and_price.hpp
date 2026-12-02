/**
 * Branch-and-price for parallel machines on the time-indexed formulation.
 *
 * The master problem is the one of the column generation (see
 * column_generation.hpp), with integer variables: a column is a path of the
 * network of a group of identical machines (the subproblem of a machine), a
 * convexity row by group (its number of machines), and the rejection of each
 * job with a rejection cost. It is solved at each node of the branch-and-price
 * of columngenerationsolver, with the branching rules:
 * - the rejection of a job (processed / rejected);
 * - the group of a job, if there are several groups (on the group / not on
 *   the group);
 * - the completion time of a job (at most t / at least t + 1), for the job
 *   with completion times in the relaxation solution, splitting them in the
 *   middle (van den Akker et al., 1999; Kramer et al., 2020).
 * The arcs of the networks dominated by the interchange of two adjacent jobs
 * are removed (Pessoa et al., 2010, Proposition 2), and, during the column
 * generation of each node, the arcs of the networks of the node through which
 * no path can lead to a schedule better than the upper bound (fixing by
 * reduced costs, Pessoa et al., 2010, Section 3.1); the arcs fixed at the root
 * are removed from the networks of all the nodes.
 * On a single group of identical machines, the overload elimination cuts of
 * Oliveira and Pessoa (2020) and the rounded capacity cuts of Pessoa et al.
 * (2010) are separated (by default at all the nodes).
 * When none applies (each job rejected, or on a single group with a single
 * completion time), an optimal schedule of the node is built by interval
 * coloring; it is reported through the node callback of
 * columngenerationsolver, as objective cutoff (its value minus one, the
 * objective values being integers).
 *
 * Single machine or identical or unrelated parallel machines, total
 * (weighted) tardiness or total (weighted) completion time, without release
 * dates, without setup times, with or without rejection costs.
 *
 * Requires an LP solver (HiGHS or CLP).
 *
 * J. M. van den Akker, J. A. Hoogeveen, S. L. van de Velde (1999). Parallel
 * machine scheduling by column generation. Operations Research, 47(6),
 * 862-872.
 *
 * A. Pessoa, E. Uchoa, M. Poggi de Aragão, R. Rodrigues (2010). Exact
 * algorithm over an arc-time-indexed formulation for parallel machine
 * scheduling problems. Mathematical Programming Computation, 2, 259-290.
 *
 * D. Oliveira, A. Pessoa (2020). An improved branch-cut-and-price algorithm
 * for parallel machine scheduling problems. INFORMS Journal on Computing,
 * 32(1), 90-100.
 *
 * A. Kramer, M. Dell'Amico, D. Feillet, M. Iori (2020). Scheduling jobs with
 * release dates on identical parallel machines by minimizing the total
 * weighted completion time. Computers & Operations Research, 123, 105018.
 */

#pragma once

#include "parallelschedulingsolver/algorithm_formatter.hpp"

namespace parallelschedulingsolver
{

struct BranchAndPriceParameters: Parameters
{
    /**
     * Maximum number of branching candidates evaluated by strong branching
     * at each node (-1: no limit).
     */
    Counter maximum_number_of_branching_candidates = 5;

    /**
     * Maximum number of column generation iterations of the strong
     * branching evaluation of a child (-1: no limit).
     */
    Counter strong_branching_maximum_number_of_iterations = 20;

    /** Wentges smoothing parameter of the column generation. */
    double wentges_smoothing_parameter = 0.5;

    /** Self-adjusting Wentges smoothing of the column generation. */
    bool self_adjusting_wentges_smoothing = false;

    /** Automatic directional smoothing of the column generation. */
    bool automatic_directional_smoothing = false;

    /** Remove the arcs dominated by the interchange of two adjacent jobs. */
    bool interchange_dominance = true;

    /** Fix the arcs by reduced costs. */
    bool reduced_cost_fixing = true;

    /**
     * Cuts on the arcs (single group of identical machines): 0: none; 1: at
     * the root; 2: at all the nodes.
     */
    int cuts = 2;

    /** Overload elimination cuts (Oliveira and Pessoa, 2020). */
    bool overload_elimination_cuts = true;

    /** Rounded capacity cuts (Pessoa et al., 2010). */
    bool rounded_capacity_cuts = true;

    /** Maximum number of cutting plane iterations of a node (-1: no limit). */
    Counter maximum_number_of_cutting_plane_iterations = -1;

    /** Maximum number of cuts activated at each cutting plane round. */
    Counter maximum_number_of_cuts_per_round = 50;

    /** Stop once the root is solved (for the experiments on the root bound). */
    bool stop_after_root = false;

    /**
     * Linear programming solver of the column generation ("highs" or "clp";
     * empty: HiGHS if available, else CLP).
     */
    std::string linear_programming_solver = "";

    virtual int format_width() const override { return 37; }

    virtual void format(std::ostream& os) const override
    {
        Parameters::format(os);
        int width = format_width();
        os
            << std::setw(width) << std::left << "Max. number of branching candidates: " << maximum_number_of_branching_candidates << std::endl
            << std::setw(width) << std::left << "Strong branching max. iterations: " << strong_branching_maximum_number_of_iterations << std::endl
            << std::setw(width) << std::left << "Wentges smoothing parameter: " << wentges_smoothing_parameter << std::endl
            << std::setw(width) << std::left << "Self-adjusting Wentges smoothing: " << self_adjusting_wentges_smoothing << std::endl
            << std::setw(width) << std::left << "Automatic directional smoothing: " << automatic_directional_smoothing << std::endl
            << std::setw(width) << std::left << "Interchange dominance: " << interchange_dominance << std::endl
            << std::setw(width) << std::left << "Reduced cost fixing: " << reduced_cost_fixing << std::endl
            << std::setw(width) << std::left << "Cuts: " << cuts << std::endl
            << std::setw(width) << std::left << "Overload elimination cuts: " << overload_elimination_cuts << std::endl
            << std::setw(width) << std::left << "Rounded capacity cuts: " << rounded_capacity_cuts << std::endl
            << std::setw(width) << std::left << "Max. cutting plane iterations: " << maximum_number_of_cutting_plane_iterations << std::endl
            << std::setw(width) << std::left << "Max. cuts per round: " << maximum_number_of_cuts_per_round << std::endl
            << std::setw(width) << std::left << "Stop after root: " << stop_after_root << std::endl
            << std::setw(width) << std::left << "Linear programming solver: " << linear_programming_solver << std::endl
            ;
    }

    virtual nlohmann::json to_json() const override
    {
        nlohmann::json json = Parameters::to_json();
        json.merge_patch({
                {"MaximumNumberOfBranchingCandidates", maximum_number_of_branching_candidates},
                {"StrongBranchingMaximumNumberOfIterations", strong_branching_maximum_number_of_iterations},
                {"WentgesSmoothingParameter", wentges_smoothing_parameter},
                {"SelfAdjustingWentgesSmoothing", self_adjusting_wentges_smoothing},
                {"AutomaticDirectionalSmoothing", automatic_directional_smoothing},
                {"InterchangeDominance", interchange_dominance},
                {"ReducedCostFixing", reduced_cost_fixing},
                {"Cuts", cuts},
                {"OverloadEliminationCuts", overload_elimination_cuts},
                {"RoundedCapacityCuts", rounded_capacity_cuts},
                {"MaximumNumberOfCuttingPlaneIterations", maximum_number_of_cutting_plane_iterations},
                {"MaximumNumberOfCutsPerRound", maximum_number_of_cuts_per_round},
                {"StopAfterRoot", stop_after_root},
                {"LinearProgrammingSolver", linear_programming_solver}});
        return json;
    }
};

struct BranchAndPriceOutput: Output
{
    BranchAndPriceOutput(
            const Instance& instance):
        Output(instance) { }

    /** Bound of the linear relaxation of the root. */
    double root_bound = 0;

    /** Number of nodes. */
    Counter number_of_nodes = 0;

    /** Maximum depth. */
    Counter maximum_depth = 0;

    /**
     * Number of nodes whose schedule is built from the relaxation solution
     * (no branching rule applies).
     */
    Counter number_of_leaves = 0;

    /** Number of column generation iterations. */
    Counter number_of_column_generation_iterations = 0;

    /** Number of arcs between two jobs of the initial networks. */
    Counter number_of_arcs = 0;

    /** Number of arcs removed by the interchange dominance. */
    Counter number_of_dominated_arcs = 0;

    /** Number of arcs fixed by reduced costs at the root. */
    Counter number_of_root_fixed_arcs = 0;

    /** Number of reduced cost fixings (at all the nodes). */
    Counter number_of_fixings = 0;

    /** Number of separated cuts (at all the nodes). */
    Counter number_of_cuts = 0;

    /** Number of calls to the separation. */
    Counter number_of_separations = 0;

    /** Time spent in the separation. */
    double separation_time = 0;

    /** Time at which the root is solved. */
    double root_time = 0;

    /** Time spent solving the linear programs of the master. */
    double lp_time = 0;

    /** Time spent building the linear programs of the master. */
    double lp_construction_time = 0;

    /** Time spent in the pricing. */
    double pricing_time = 0;

    virtual int format_width() const override { return 31; }

    virtual void format(std::ostream& os) const override
    {
        Output::format(os);
        int width = format_width();
        os
            << std::setw(width) << std::left << "Root bound: " << root_bound << std::endl
            << std::setw(width) << std::left << "Number of nodes: " << number_of_nodes << std::endl
            << std::setw(width) << std::left << "Maximum depth: " << maximum_depth << std::endl
            << std::setw(width) << std::left << "Number of leaves: " << number_of_leaves << std::endl
            << std::setw(width) << std::left << "Column generation iterations: " << number_of_column_generation_iterations << std::endl
            << std::setw(width) << std::left << "Number of arcs: " << number_of_arcs << std::endl
            << std::setw(width) << std::left << "Dominated arcs: " << number_of_dominated_arcs << std::endl
            << std::setw(width) << std::left << "Arcs fixed at the root: " << number_of_root_fixed_arcs << std::endl
            << std::setw(width) << std::left << "Reduced cost fixings: " << number_of_fixings << std::endl
            << std::setw(width) << std::left << "Separated cuts: " << number_of_cuts << std::endl
            << std::setw(width) << std::left << "Separations: " << number_of_separations << std::endl
            << std::setw(width) << std::left << "Separation time: " << separation_time << std::endl
            << std::setw(width) << std::left << "Root time: " << root_time << std::endl
            << std::setw(width) << std::left << "LP time: " << lp_time << std::endl
            << std::setw(width) << std::left << "LP construction time: " << lp_construction_time << std::endl
            << std::setw(width) << std::left << "Pricing time: " << pricing_time << std::endl
            ;
    }

    virtual nlohmann::json to_json() const override
    {
        nlohmann::json json = Output::to_json();
        json.merge_patch({
                {"RootBound", root_bound},
                {"NumberOfNodes", number_of_nodes},
                {"MaximumDepth", maximum_depth},
                {"NumberOfLeaves", number_of_leaves},
                {"NumberOfColumnGenerationIterations", number_of_column_generation_iterations},
                {"NumberOfArcs", number_of_arcs},
                {"NumberOfDominatedArcs", number_of_dominated_arcs},
                {"NumberOfRootFixedArcs", number_of_root_fixed_arcs},
                {"NumberOfFixings", number_of_fixings},
                {"NumberOfCuts", number_of_cuts},
                {"NumberOfSeparations", number_of_separations},
                {"SeparationTime", separation_time},
                {"RootTime", root_time},
                {"LpTime", lp_time},
                {"LpConstructionTime", lp_construction_time},
                {"PricingTime", pricing_time},
                });
        return json;
    }
};

const BranchAndPriceOutput branch_and_price(
        const Instance& instance,
        const BranchAndPriceParameters& parameters = {});

}
