#include "tests.hpp"
#include "parallelschedulingsolver/algorithms/branch_and_bound_list_scheduling.hpp"
#include "parallelschedulingsolver/algorithms/brute_force.hpp"

#include "parallelschedulingsolver/instance_builder.hpp"

#include <random>

using namespace parallelschedulingsolver;

namespace
{

/** Total tardiness instances on a single machine or identical machines. */
std::vector<TestInstancePath> test_instance_paths()
{
    std::vector<TestInstancePath> paths;
    for (const std::string& file: {"brute_force_test.txt", "lagrangian_dual_parallel_test.txt"}) {
        for (const TestInstancePath& files: get_test_instance_paths(get_path({"test", "algorithms", file}))) {
            if (files.instance_path.find("/total_tardiness_single/") != std::string::npos
                    || files.instance_path.find("/total_tardiness_identical/") != std::string::npos) {
                paths.push_back(files);
            }
        }
    }
    return paths;
}

/** The settings of the tests. */
std::vector<BranchAndBoundListSchedulingParameters> settings()
{
    std::vector<BranchAndBoundListSchedulingParameters> settings;
    for (int setting = 0; setting < 4; ++setting) {
        BranchAndBoundListSchedulingParameters parameters;
        parameters.verbosity_level = 0;
        if (setting == 1)
            parameters.initial_local_search_number_of_restarts = 0;
        if (setting == 2) {
            parameters.initial_local_search_number_of_restarts = 0;
            parameters.dominance = false;
        }
        if (setting == 3) {
            parameters.initial_local_search_number_of_restarts = 0;
            parameters.lagrangian_bound = false;
        }
        settings.push_back(parameters);
    }
    return settings;
}

/**
 * Random instance of P || sum T_j (Fisher, 1976): processing times in
 * [1, 10], due dates in [P (1 - tau - R / 2) / m, P (1 - tau + R / 2) / m].
 */
Instance random_instance(
        JobId number_of_jobs,
        MachineId number_of_machines,
        double tau,
        double range,
        std::mt19937_64& generator)
{
    std::uniform_int_distribution<Time> distribution_p(1, 10);
    std::vector<Time> processing_times(number_of_jobs);
    Time total = 0;
    for (Time& p: processing_times) {
        p = distribution_p(generator);
        total += p;
    }
    Time d_min = (std::max)((Time)0, (Time)(total * (1 - tau - range / 2) / number_of_machines));
    Time d_max = (std::max)(d_min, (Time)(total * (1 - tau + range / 2) / number_of_machines));
    std::uniform_int_distribution<Time> distribution_d(d_min, d_max);
    InstanceBuilder instance_builder;
    instance_builder.set_objective(Objective::TotalTardiness);
    instance_builder.set_number_of_machines(number_of_machines);
    for (JobId job_id = 0; job_id < number_of_jobs; ++job_id) {
        instance_builder.add_job();
        for (MachineId machine_id = 0; machine_id < number_of_machines; ++machine_id)
            instance_builder.set_job_processing_time(job_id, machine_id, processing_times[job_id]);
        instance_builder.set_job_due_date(job_id, distribution_d(generator));
    }
    return instance_builder.build();
}

double brute_force_value(const Instance& instance)
{
    BruteForceParameters parameters;
    parameters.verbosity_level = 0;
    return brute_force(instance, parameters).solution.objective_value();
}

}

GTEST_ALLOW_UNINSTANTIATED_PARAMETERIZED_TEST(ExactAlgorithmTest);
GTEST_ALLOW_UNINSTANTIATED_PARAMETERIZED_TEST(ScheduleTest);

TEST(BranchAndBoundListScheduling, UnsupportedInstances)
{
    BranchAndBoundListSchedulingParameters parameters;
    parameters.verbosity_level = 0;
    Instance release_dates = build_instance(Objective::TotalTardiness, 2, {{{1, 1}, 1, 1}});
    EXPECT_THROW(branch_and_bound_list_scheduling(release_dates, parameters), std::invalid_argument);
    Instance flow_time = build_instance(Objective::TotalFlowTime, 2, {{{1, 1}, 0, 1}});
    EXPECT_THROW(branch_and_bound_list_scheduling(flow_time, parameters), std::invalid_argument);
    Instance unrelated = build_instance(Objective::TotalTardiness, 2, {{{1, 2}, 0, 1}});
    EXPECT_THROW(branch_and_bound_list_scheduling(unrelated, parameters), std::invalid_argument);
    Instance weights = build_instance(Objective::TotalTardiness, 2, {{{1, 1}, 0, 1, 2}});
    EXPECT_THROW(branch_and_bound_list_scheduling(weights, parameters), std::invalid_argument);
    Instance rejection_costs = build_instance(Objective::TotalTardiness, 2, {{{1, 1}, 0, 1, 1, 3}});
    EXPECT_THROW(branch_and_bound_list_scheduling(rejection_costs, parameters), std::invalid_argument);
}

TEST(BranchAndBoundListScheduling, Exact)
{
    // The optimal value and its proof, with each setting.
    for (const TestInstancePath& files: test_instance_paths()) {
        const Instance instance = get_instance(files);
        Counter setting = 0;
        for (const BranchAndBoundListSchedulingParameters& parameters: settings()) {
            BranchAndBoundListSchedulingOutput output = branch_and_bound_list_scheduling(instance, parameters);
            EXPECT_TRUE(output.solution.feasible()) << setting << " " << files.instance_path;
            EXPECT_EQ(output.solution.objective_value(), files.objective_value) << setting << " " << files.instance_path;
            EXPECT_EQ(output.bound(), files.objective_value) << setting << " " << files.instance_path;
            setting++;
        }
    }
}

TEST(BranchAndBoundListScheduling, RandomInstances)
{
    // Random instances with 7 jobs, 1 to 3 machines and the parameters of
    // Fisher (1976): the optimal value (brute force) and its proof, with
    // each setting. The branching and the removal of the on time jobs occur
    // on some instances.
    std::mt19937_64 generator(0);
    Counter number_of_branchings = 0;
    Counter number_of_removals = 0;
    for (Counter instance_id = 0; instance_id < 60; ++instance_id) {
        MachineId m = 1 + instance_id % 3;
        double tau = (instance_id / 3 % 2 == 0)? 0.2: 0.6;
        double range = (instance_id / 6 % 2 == 0)? 0.2: 0.8;
        Instance instance = random_instance(7, m, tau, range, generator);
        double optimal_value = brute_force_value(instance);
        Counter setting = 0;
        for (const BranchAndBoundListSchedulingParameters& parameters: settings()) {
            BranchAndBoundListSchedulingOutput output = branch_and_bound_list_scheduling(instance, parameters);
            EXPECT_EQ(output.solution.objective_value(), optimal_value) << setting << " " << instance_id;
            EXPECT_EQ(output.bound(), optimal_value) << setting << " " << instance_id;
            if (output.number_of_nodes > 1)
                number_of_branchings++;
            if (output.number_of_removed_jobs > 0)
                number_of_removals++;
            setting++;
        }
    }
    EXPECT_GT(number_of_branchings, 0);
    EXPECT_GT(number_of_removals, 0);
}
