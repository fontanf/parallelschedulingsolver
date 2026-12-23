#include "tests.hpp"
#include "parallelschedulingsolver/algorithms/branch_and_price.hpp"
#include "parallelschedulingsolver/algorithms/brute_force.hpp"
#include "parallelschedulingsolver/algorithms/time_indexed_network.hpp"

#include "parallelschedulingsolver/instance_builder.hpp"

#include <algorithm>
#include <random>

using namespace parallelschedulingsolver;

namespace
{

/**
 * Instances without setup times: identical and unrelated machines, and a
 * single machine.
 */
std::vector<TestInstancePath> test_instance_paths()
{
    std::vector<TestInstancePath> paths;
    for (const std::string& file: {
            "lagrangian_dual_parallel_test.txt",
            "successive_sublimation_dynamic_programming_test.txt"}) {
        for (const TestInstancePath& files: get_test_instance_paths(get_path({"test", "algorithms", file})))
            if (files.instance_path.find("setup") == std::string::npos)
                paths.push_back(files);
    }
    return paths;
}

BranchAndPriceParameters default_parameters()
{
    BranchAndPriceParameters parameters;
    parameters.verbosity_level = 0;
    return parameters;
}

/**
 * The settings of the tests: the default one; without the interchange
 * dominance, the reduced cost fixing and the cuts; with the cuts at the root
 * only; with the rounded capacity cuts only.
 */
std::vector<BranchAndPriceParameters> settings()
{
    std::vector<BranchAndPriceParameters> settings;
    for (int setting = 0; setting < 4; ++setting) {
        BranchAndPriceParameters parameters = default_parameters();
        if (setting == 1) {
            parameters.interchange_dominance = false;
            parameters.reduced_cost_fixing = false;
            parameters.cuts = 0;
        }
        if (setting == 2)
            parameters.cuts = 1;
        if (setting == 3)
            parameters.overload_elimination_cuts = false;
        settings.push_back(parameters);
    }
    return settings;
}

/**
 * Random instance on identical machines (the generation of Fisher, 1976):
 * processing times in [1, 10], due dates in
 * [P (1 - tau - R / 2) / m, P (1 - tau + R / 2) / m], weights in [1, 3] or 1.
 */
Instance random_instance(
        Objective objective,
        JobId number_of_jobs,
        MachineId number_of_machines,
        double tau,
        double range,
        bool weighted,
        std::mt19937_64& generator,
        double release_dates_factor = 0)
{
    // Uniform integer in [a, b], from the output of the generator, which is
    // the same on all the platforms (unlike std::uniform_int_distribution).
    auto uniform = [&generator](Time a, Time b)
    {
        return a + (Time)(generator() % (uint64_t)(b - a + 1));
    };
    std::vector<Time> processing_times(number_of_jobs);
    Time total = 0;
    for (Time& p: processing_times) {
        p = uniform(1, 10);
        total += p;
    }
    Time d_min = (std::max)((Time)0, (Time)(total * (1 - tau - range / 2) / number_of_machines));
    Time d_max = (std::max)(d_min, (Time)(total * (1 - tau + range / 2) / number_of_machines));
    InstanceBuilder instance_builder;
    instance_builder.set_objective(objective);
    instance_builder.set_number_of_machines(number_of_machines);
    for (JobId job_id = 0; job_id < number_of_jobs; ++job_id) {
        instance_builder.add_job();
        for (MachineId machine_id = 0; machine_id < number_of_machines; ++machine_id)
            instance_builder.set_job_processing_time(job_id, machine_id, processing_times[job_id]);
        Time due_date = uniform(d_min, d_max);
        if (objective == Objective::TotalTardiness)
            instance_builder.set_job_due_date(job_id, due_date);
        if (weighted)
            instance_builder.set_job_weight(job_id, uniform(1, 3));
        if (release_dates_factor > 0) {
            instance_builder.set_job_release_date(
                    job_id,
                    uniform(0, (Time)(release_dates_factor * total / number_of_machines)));
        }
    }
    return instance_builder.build();
}

/** The instance with a cutoff of its objective (see 'Instance::cutoff'). */
Instance with_cutoff(
        const Instance& instance,
        Time cutoff)
{
    InstanceBuilder instance_builder;
    instance_builder.set_objective(instance.objective());
    MachineId m = instance.number_of_machines();
    instance_builder.set_number_of_machines(m);
    JobId n = instance.number_of_jobs();
    for (JobId job_id = 0; job_id < n; ++job_id) {
        const Job& job = instance.job(job_id);
        instance_builder.add_job();
        for (MachineId machine_id = 0; machine_id < m; ++machine_id)
            instance_builder.set_job_processing_time(job_id, machine_id, job.processing_times[machine_id]);
        if (job.release_date > 0)
            instance_builder.set_job_release_date(job_id, job.release_date);
        if (job.due_date >= 0)
            instance_builder.set_job_due_date(job_id, job.due_date);
        instance_builder.set_job_weight(job_id, job.weight);
        if (job.rejection_cost >= 0)
            instance_builder.set_job_rejection_cost(job_id, job.rejection_cost);
    }
    switch (instance.objective()) {
    case Objective::Makespan:
        instance_builder.set_makespan_cutoff(cutoff);
        break;
    case Objective::TotalFlowTime:
        instance_builder.set_total_flow_time_cutoff(cutoff);
        break;
    case Objective::TotalTardiness:
        instance_builder.set_total_tardiness_cutoff(cutoff);
        break;
    case Objective::MaximumLateness:
        instance_builder.set_maximum_lateness_cutoff(cutoff);
        break;
    case Objective::Throughput:
        instance_builder.set_throughput_cutoff(cutoff);
        break;
    }
    return instance_builder.build();
}

/** Copy of an instance with rejection costs for the jobs of even id. */
Instance with_rejection_costs(const Instance& instance)
{
    InstanceBuilder instance_builder;
    instance_builder.set_objective(instance.objective());
    MachineId m = instance.number_of_machines();
    instance_builder.set_number_of_machines(m);
    JobId n = instance.number_of_jobs();
    for (JobId job_id = 0; job_id < n; ++job_id) {
        const Job& job = instance.job(job_id);
        instance_builder.add_job();
        for (MachineId machine_id = 0; machine_id < m; ++machine_id)
            instance_builder.set_job_processing_time(job_id, machine_id, job.processing_times[machine_id]);
        if (job.due_date >= 0)
            instance_builder.set_job_due_date(job_id, job.due_date);
        if (job.release_date > 0)
            instance_builder.set_job_release_date(job_id, job.release_date);
        instance_builder.set_job_weight(job_id, job.weight);
        if (job_id % 2 == 0)
            instance_builder.set_job_rejection_cost(job_id, 5 + 23 * job_id);
    }
    return instance_builder.build();
}

}

GTEST_ALLOW_UNINSTANTIATED_PARAMETERIZED_TEST(ExactAlgorithmTest);
GTEST_ALLOW_UNINSTANTIATED_PARAMETERIZED_TEST(ScheduleTest);

TEST(BranchAndPrice, UnsupportedInstances)
{
    Instance makespan = build_instance(Objective::Makespan, 2, {{{1, 1}, 0, 1}});
    EXPECT_THROW(branch_and_price(makespan, default_parameters()), std::invalid_argument);
    InstanceBuilder instance_builder;
    instance_builder.set_objective(Objective::TotalTardiness);
    instance_builder.set_number_of_machines(1);
    instance_builder.add_job();
    instance_builder.set_job_processing_time(0, 0, 1);
    instance_builder.add_job();
    instance_builder.set_job_processing_time(1, 0, 1);
    instance_builder.set_setup_time(0, 0, 1, 1);
    Instance setup_times = instance_builder.build();
    EXPECT_THROW(branch_and_price(setup_times, default_parameters()), std::invalid_argument);
    // More jobs than the masks of the networks support.
    Instance too_many_jobs = build_instance(
            Objective::TotalFlowTime,
            1,
            std::vector<TestJob>(time_indexed::MAXIMUM_NUMBER_OF_JOBS + 1, {{1}}));
    EXPECT_THROW(branch_and_price(too_many_jobs, default_parameters()), std::invalid_argument);
}

TEST(BranchAndPrice, Exact)
{
    // The optimal value and its proof, with each setting, and the proof with
    // the optimal value as cutoff. The removal of arcs doesn't decrease the
    // bound of the root.
    Counter number_of_branchings = 0;
    Counter number_of_dominated_arcs = 0;
    Counter number_of_root_fixed_arcs = 0;
    for (const TestInstancePath& files: test_instance_paths()) {
        const Instance instance = get_instance(files);
        std::vector<double> root_bounds;
        Counter setting = 0;
        for (const BranchAndPriceParameters& parameters: settings()) {
            BranchAndPriceOutput output = branch_and_price(instance, parameters);
            EXPECT_TRUE(output.solution.feasible()) << setting << " " << files.instance_path;
            EXPECT_EQ(output.solution.objective_value(), files.objective_value) << setting << " " << files.instance_path;
            EXPECT_EQ(output.bound(), files.objective_value) << setting << " " << files.instance_path;
            EXPECT_LE(output.root_bound, files.objective_value + 1e-6) << setting << " " << files.instance_path;
            if (output.number_of_nodes > 1)
                number_of_branchings++;
            number_of_dominated_arcs += output.number_of_dominated_arcs;
            number_of_root_fixed_arcs += output.number_of_root_fixed_arcs;
            root_bounds.push_back(output.root_bound);
            setting++;
        }
        EXPECT_GE(root_bounds[0], root_bounds[1] - 1e-6) << files.instance_path;
        BranchAndPriceOutput output = branch_and_price(
                with_cutoff(instance, files.objective_value),
                default_parameters());
        EXPECT_EQ(output.bound(), files.objective_value) << files.instance_path;
    }
    // The branching and the removal of arcs occur on some instances.
    EXPECT_GT(number_of_branchings, 0);
    EXPECT_GT(number_of_dominated_arcs, 0);
    EXPECT_GT(number_of_root_fixed_arcs, 0);
}

TEST(BranchAndPrice, RandomInstances)
{
    // Random instances with 7 jobs on 2 or 3 identical machines, total
    // (weighted) tardiness and total weighted completion time: the optimal
    // value (brute force) and its proof, with each setting. The cuts are
    // separated on some instances.
    std::mt19937_64 generator(0);
    Counter number_of_cuts = 0;
    for (Counter instance_id = 0; instance_id < 48; ++instance_id) {
        MachineId m = 2 + instance_id % 2;
        double tau = (instance_id / 2 % 2 == 0)? 0.2: 0.6;
        double range = (instance_id / 4 % 2 == 0)? 0.2: 0.8;
        bool weighted = (instance_id / 8 % 2 == 1);
        Objective objective = (instance_id / 16 == 2)?
            Objective::TotalFlowTime:
            Objective::TotalTardiness;
        Instance instance = random_instance(objective, 7, m, tau, range, weighted, generator);
        BruteForceParameters brute_force_parameters;
        brute_force_parameters.verbosity_level = 0;
        double optimal_value = brute_force(instance, brute_force_parameters).solution.objective_value();
        Counter setting = 0;
        for (const BranchAndPriceParameters& parameters: settings()) {
            BranchAndPriceOutput output = branch_and_price(instance, parameters);
            EXPECT_EQ(output.solution.objective_value(), optimal_value) << setting << " " << instance_id;
            EXPECT_EQ(output.bound(), optimal_value) << setting << " " << instance_id;
            EXPECT_LE(output.root_bound, optimal_value + 1e-6) << setting << " " << instance_id;
            number_of_cuts += output.number_of_cuts;
            setting++;
        }
    }
    EXPECT_GT(number_of_cuts, 0);
}

TEST(BranchAndPrice, ReleaseDates)
{
    // Random instances with release dates, 7 jobs on 1 to 3 identical
    // machines, total (weighted) tardiness and total weighted completion
    // time: the optimal value (brute force) and its proof, with each setting,
    // and the proof with the optimal value as cutoff. The idle time and the
    // cuts occur on some instances.
    std::mt19937_64 generator(1);
    Counter number_of_cuts = 0;
    Counter number_of_idle_solutions = 0;
    for (Counter instance_id = 0; instance_id < 36; ++instance_id) {
        MachineId m = 1 + instance_id % 3;
        double release_dates_factor = (instance_id / 3 % 2 == 0)? 0.5: 1.5;
        bool weighted = (instance_id / 6 % 2 == 1);
        Objective objective = (instance_id / 12 == 2)?
            Objective::TotalFlowTime:
            Objective::TotalTardiness;
        Instance instance = random_instance(
                objective, 7, m, 0.4, 0.6, weighted, generator, release_dates_factor);
        BruteForceParameters brute_force_parameters;
        brute_force_parameters.verbosity_level = 0;
        Solution optimal_solution = brute_force(instance, brute_force_parameters).solution;
        double optimal_value = optimal_solution.objective_value();
        for (MachineId machine_id = 0; machine_id < m; ++machine_id) {
            Time t = 0;
            for (const auto& scheduled_job: optimal_solution.machine(machine_id).jobs) {
                if (scheduled_job.start > t)
                    number_of_idle_solutions++;
                t = scheduled_job.start + instance.job(scheduled_job.job_id).processing_times[machine_id];
            }
        }
        Counter setting = 0;
        for (const BranchAndPriceParameters& parameters: settings()) {
            BranchAndPriceOutput output = branch_and_price(instance, parameters);
            EXPECT_TRUE(output.solution.feasible()) << setting << " " << instance_id;
            EXPECT_EQ(output.solution.objective_value(), optimal_value) << setting << " " << instance_id;
            EXPECT_EQ(output.bound(), optimal_value) << setting << " " << instance_id;
            EXPECT_LE(output.root_bound, optimal_value + 1e-6) << setting << " " << instance_id;
            number_of_cuts += output.number_of_cuts;
            setting++;
        }
        BranchAndPriceOutput output = branch_and_price(
                with_cutoff(instance, optimal_value),
                default_parameters());
        EXPECT_EQ(output.bound(), optimal_value) << instance_id;

        // With rejection costs.
        if (instance_id % 6 == 0) {
            Instance instance_rejection = with_rejection_costs(instance);
            double optimal_value_rejection = brute_force(instance_rejection, brute_force_parameters).solution.objective_value();
            BranchAndPriceOutput output_rejection = branch_and_price(instance_rejection, default_parameters());
            EXPECT_EQ(output_rejection.solution.objective_value(), optimal_value_rejection) << instance_id;
            EXPECT_EQ(output_rejection.bound(), optimal_value_rejection) << instance_id;
        }
    }
    EXPECT_GT(number_of_cuts, 0);
    EXPECT_GT(number_of_idle_solutions, 0);
}

TEST(BranchAndPrice, SingleMachineReleaseDates)
{
    // Single machine instances with release dates of the tests (total
    // (weighted) flow time and tardiness): the optimal value and its proof.
    Counter number_of_instances = 0;
    for (const TestInstancePath& files: get_test_instance_paths(
                get_path({"test", "algorithms", "brute_force_test.txt"}))) {
        if (files.instance_path.find("_single_release_dates/") == std::string::npos)
            continue;
        if (files.instance_path.find("flow_time") == std::string::npos
                && files.instance_path.find("tardiness") == std::string::npos) {
            continue;
        }
        const Instance instance = get_instance(files);
        BranchAndPriceOutput output = branch_and_price(instance, default_parameters());
        EXPECT_EQ(output.solution.objective_value(), files.objective_value) << files.instance_path;
        EXPECT_EQ(output.bound(), files.objective_value) << files.instance_path;
        number_of_instances++;
    }
    EXPECT_GT(number_of_instances, 0);
}

TEST(BranchAndPrice, FractionalLeaf)
{
    // Two identical machines and four jobs of processing time 1: in the
    // relaxation, each job may have a single completion time while the
    // columns are fractional; the optimal value is 1 + 1 + 2 + 2.
    Instance instance = build_instance(
            Objective::TotalFlowTime,
            2,
            {{{1, 1}}, {{1, 1}}, {{1, 1}}, {{1, 1}}});
    BranchAndPriceOutput output = branch_and_price(instance, default_parameters());
    EXPECT_EQ(output.solution.objective_value(), 6);
    EXPECT_EQ(output.bound(), 6);
}

TEST(BranchAndPrice, ManyJobs)
{
    // 200 jobs of processing time 1 on 40 identical machines, of weights 1,
    // 2 and 3: the jobs of an optimal schedule are processed by decreasing
    // weight, 40 at a time. The masks of the networks have more than two
    // words: the source and the sink are the element 200.
    JobId number_of_jobs = 200;
    MachineId number_of_machines = 40;
    std::vector<TestJob> jobs;
    std::vector<Time> weights;
    for (JobId job_id = 0; job_id < number_of_jobs; ++job_id) {
        Time weight = 1 + job_id % 3;
        jobs.push_back({std::vector<Time>(number_of_machines, 1), 0, -1, weight});
        weights.push_back(weight);
    }
    std::sort(weights.rbegin(), weights.rend());
    Time optimal_value = 0;
    for (JobId pos = 0; pos < number_of_jobs; ++pos)
        optimal_value += weights[pos] * (pos / number_of_machines + 1);
    Instance instance = build_instance(Objective::TotalFlowTime, number_of_machines, jobs);
    BranchAndPriceOutput output = branch_and_price(instance, default_parameters());
    EXPECT_EQ(output.solution.objective_value(), optimal_value);
    EXPECT_EQ(output.bound(), optimal_value);
}

TEST(BranchAndPrice, RejectionCosts)
{
    // Instances with at most 6 jobs, with rejection costs: the optimal
    // value (brute force) and its proof.
    for (const TestInstancePath& files: test_instance_paths()) {
        const Instance instance_without_rejection = get_instance(files);
        if (instance_without_rejection.number_of_jobs() > 6)
            continue;
        Instance instance = with_rejection_costs(instance_without_rejection);
        BruteForceParameters brute_force_parameters;
        brute_force_parameters.verbosity_level = 0;
        double optimal_value = brute_force(instance, brute_force_parameters).solution.objective_value();
        // The default setting and the one without the arc removal and the
        // cuts (the cuts only contain jobs that can't be rejected).
        for (Counter setting: {0, 1}) {
            BranchAndPriceOutput output = branch_and_price(instance, settings()[setting]);
            EXPECT_TRUE(output.solution.feasible()) << setting << " " << files.instance_path;
            EXPECT_EQ(output.solution.objective_value(), optimal_value) << setting << " " << files.instance_path;
            EXPECT_EQ(output.bound(), optimal_value) << setting << " " << files.instance_path;
        }
    }
}
