#include "deadlinelab/analysis.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cmath>
#include <limits>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>

namespace deadlinelab {
namespace {

constexpr std::size_t kMaximumResponseTimeIterations = 1'000'000;

enum class ExactCapacityResult { AtOrBelow, Above, ArithmeticOverflow };

std::string task_label(const Task& task) {
    return task.name.empty() ? std::string{"<unnamed>"} : task.name;
}

long double utilization_as_long_double(const std::vector<Task>& tasks) {
    long double utilization = 0.0L;
    for (const Task& task : tasks) {
        utilization += static_cast<long double>(task.execution_time) /
                       static_cast<long double>(task.period);
    }
    return utilization;
}

bool has_implicit_deadlines(const std::vector<Task>& tasks) {
    return std::all_of(tasks.begin(), tasks.end(), [](const Task& task) {
        return task.relative_deadline == task.period;
    });
}

bool has_constrained_deadlines(const std::vector<Task>& tasks) {
    return std::all_of(tasks.begin(), tasks.end(), [](const Task& task) {
        return task.relative_deadline > 0 &&
               task.relative_deadline <= task.period;
    });
}

bool has_common_release_offset(const std::vector<Task>& tasks) {
    return tasks.empty() ||
           std::all_of(tasks.begin() + 1, tasks.end(), [&](const Task& task) {
               return task.release_offset == tasks.front().release_offset;
           });
}

bool has_execution_deadline_failure(const std::vector<Task>& tasks) {
    return std::any_of(tasks.begin(), tasks.end(), [](const Task& task) {
        return task.execution_time > task.relative_deadline;
    });
}

bool checked_multiply(std::uint64_t left, std::uint64_t right,
                      std::uint64_t& product) {
    if (left != 0 && right > std::numeric_limits<std::uint64_t>::max() / left) {
        return false;
    }
    product = left * right;
    return true;
}

bool checked_add(std::uint64_t left, std::uint64_t right,
                 std::uint64_t& sum) {
    if (right > std::numeric_limits<std::uint64_t>::max() - left) {
        return false;
    }
    sum = left + right;
    return true;
}

// Compare nonnegative fractions exactly without cross multiplication. The
// continued-fraction form uses only division and remainder, so it cannot
// overflow even when the inputs are close to uint64_t's limit.
int compare_fractions(std::uint64_t left_numerator,
                      std::uint64_t left_denominator,
                      std::uint64_t right_numerator,
                      std::uint64_t right_denominator) {
    bool reverse = false;
    for (;;) {
        const std::uint64_t left_quotient =
            left_numerator / left_denominator;
        const std::uint64_t right_quotient =
            right_numerator / right_denominator;
        if (left_quotient != right_quotient) {
            const int comparison = left_quotient < right_quotient ? -1 : 1;
            return reverse ? -comparison : comparison;
        }

        const std::uint64_t left_remainder =
            left_numerator % left_denominator;
        const std::uint64_t right_remainder =
            right_numerator % right_denominator;
        if (left_remainder == 0 || right_remainder == 0) {
            if (left_remainder == right_remainder) {
                return 0;
            }
            const int comparison = left_remainder == 0 ? -1 : 1;
            return reverse ? -comparison : comparison;
        }

        left_numerator = left_denominator;
        left_denominator = left_remainder;
        right_numerator = right_denominator;
        right_denominator = right_remainder;
        reverse = !reverse;
    }
}

ExactCapacityResult compare_exact_utilization_to_capacity(
    const std::vector<Task>& tasks) {
    std::uint64_t total_numerator = 0;
    std::uint64_t total_denominator = 1;

    for (const Task& task : tasks) {
        const auto execution = static_cast<std::uint64_t>(task.execution_time);
        const auto period = static_cast<std::uint64_t>(task.period);
        if (execution == 0) {
            continue;
        }

        // First compare this term with the exact remaining capacity. This can
        // prove U > 1 even if constructing the next reduced sum would overflow.
        const std::uint64_t remaining_numerator =
            total_denominator - total_numerator;
        const int capacity_comparison =
            compare_fractions(execution, period, remaining_numerator,
                              total_denominator);
        if (capacity_comparison > 0) {
            return ExactCapacityResult::Above;
        }
        if (capacity_comparison == 0) {
            total_numerator = 1;
            total_denominator = 1;
            continue;
        }

        const std::uint64_t term_divisor = std::gcd(execution, period);
        const std::uint64_t term_numerator = execution / term_divisor;
        const std::uint64_t term_denominator = period / term_divisor;
        const std::uint64_t denominator_divisor =
            std::gcd(total_denominator, term_denominator);
        const std::uint64_t left_multiplier =
            term_denominator / denominator_divisor;
        const std::uint64_t right_multiplier =
            total_denominator / denominator_divisor;

        std::uint64_t left_numerator{};
        std::uint64_t right_numerator{};
        std::uint64_t next_numerator{};
        std::uint64_t next_denominator{};
        if (!checked_multiply(total_numerator, left_multiplier,
                              left_numerator) ||
            !checked_multiply(term_numerator, right_multiplier,
                              right_numerator) ||
            !checked_add(left_numerator, right_numerator, next_numerator) ||
            !checked_multiply(total_denominator, left_multiplier,
                              next_denominator)) {
            return ExactCapacityResult::ArithmeticOverflow;
        }

        const std::uint64_t sum_divisor =
            std::gcd(next_numerator, next_denominator);
        total_numerator = next_numerator / sum_divisor;
        total_denominator = next_denominator / sum_divisor;
    }

    return ExactCapacityResult::AtOrBelow;
}

std::vector<Task> assign_analysis_rate_monotonic_priorities(
    const std::vector<Task>& tasks) {
    if (tasks.size() >
        static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw std::overflow_error(
            "too many tasks to assign integer rate-monotonic priorities");
    }

    std::vector<Task> assigned = tasks;
    std::vector<std::size_t> order(tasks.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](std::size_t left,
                                                     std::size_t right) {
        return std::tie(assigned[left].period, assigned[left].name, left) <
               std::tie(assigned[right].period, assigned[right].name, right);
    });
    for (std::size_t rank = 0; rank < order.size(); ++rank) {
        assigned[order[rank]].fixed_priority = static_cast<int>(rank + 1);
    }
    return assigned;
}

AnalysisOutcome response_time_outcome(
    const std::vector<ResponseTimeResult>& response_times) {
    if (response_times.empty()) {
        return AnalysisOutcome::NotApplicable;
    }

    bool inconclusive = false;
    for (const ResponseTimeResult& result : response_times) {
        if (result.status == ResponseTimeStatus::DeadlineExceeded) {
            return AnalysisOutcome::Unschedulable;
        }
        if (result.status == ResponseTimeStatus::ArithmeticOverflow ||
            result.status == ResponseTimeStatus::IterationLimit) {
            inconclusive = true;
        }
    }
    return inconclusive ? AnalysisOutcome::Inconclusive
                        : AnalysisOutcome::Schedulable;
}

void validate_rta_task_set(const std::vector<Task>& tasks) {
    validate_task_set(tasks);
    validate_fixed_priorities(tasks);
    for (const Task& task : tasks) {
        if (task.relative_deadline > task.period) {
            throw std::invalid_argument(
                "task '" + task_label(task) +
                "' has D > T; this implementation's simple RTA requires D <= T");
        }
    }
}

const ResponseTimeResult* limiting_response_time(
    const TaskSetAnalysis& analysis) {
    const auto deadline_failure = std::find_if(
        analysis.response_times.begin(), analysis.response_times.end(),
        [](const ResponseTimeResult& result) {
            return result.status == ResponseTimeStatus::DeadlineExceeded;
        });
    if (deadline_failure != analysis.response_times.end()) {
        return &*deadline_failure;
    }

    const auto inconclusive = std::find_if(
        analysis.response_times.begin(), analysis.response_times.end(),
        [](const ResponseTimeResult& result) {
            return result.status == ResponseTimeStatus::ArithmeticOverflow ||
                   result.status == ResponseTimeStatus::IterationLimit;
        });
    return inconclusive == analysis.response_times.end() ? nullptr
                                                          : &*inconclusive;
}

struct WorkloadEvaluation {
    Time value{};
    bool overflow{};
};

WorkloadEvaluation response_time_workload(const Task& task,
                                          const std::vector<Task>& tasks,
                                          Time response_time) {
    const Time maximum = std::numeric_limits<Time>::max();
    Time workload = task.execution_time;

    for (const Task& interferer : tasks) {
        if (interferer.fixed_priority >= task.fixed_priority ||
            interferer.execution_time == 0 || response_time == 0) {
            continue;
        }

        const Time jobs = response_time / interferer.period +
                          (response_time % interferer.period == 0 ? 0 : 1);
        if (jobs > maximum / interferer.execution_time) {
            return {maximum, true};
        }
        const Time interference = jobs * interferer.execution_time;
        if (workload > maximum - interference) {
            return {maximum, true};
        }
        workload += interference;
    }

    return {workload, false};
}

double deterministic_open_unit_interval(std::mt19937_64& engine) {
    // mt19937_64 is standardized. Converting its upper 53 bits ourselves avoids
    // implementation-defined differences in uniform_real_distribution.
    constexpr double kTwoToThe53 = 9'007'199'254'740'992.0;
    const double midpoint =
        (static_cast<double>(engine() >> 11U) + 0.5) / kTwoToThe53;
    // At the extreme upper endpoint, round-to-nearest can turn the half-step
    // expression into exactly 1.0. Keep the sample strictly inside (0, 1).
    return midpoint < 1.0 ? midpoint : std::nextafter(1.0, 0.0);
}

} // namespace

std::string to_string(AnalysisOutcome outcome) {
    switch (outcome) {
    case AnalysisOutcome::Schedulable:
        return "schedulable";
    case AnalysisOutcome::Unschedulable:
        return "unschedulable";
    case AnalysisOutcome::Inconclusive:
        return "inconclusive";
    case AnalysisOutcome::NotApplicable:
        return "not_applicable";
    }
    throw std::invalid_argument("unknown analysis outcome value");
}

std::string to_string(ResponseTimeStatus status) {
    switch (status) {
    case ResponseTimeStatus::Schedulable:
        return "schedulable";
    case ResponseTimeStatus::DeadlineExceeded:
        return "deadline_exceeded";
    case ResponseTimeStatus::ArithmeticOverflow:
        return "arithmetic_overflow";
    case ResponseTimeStatus::IterationLimit:
        return "iteration_limit";
    }
    throw std::invalid_argument("unknown response-time status value");
}

double task_set_utilization(const std::vector<Task>& tasks) {
    validate_task_set(tasks);
    return static_cast<double>(utilization_as_long_double(tasks));
}

double liu_layland_bound(std::size_t task_count) {
    if (task_count == 0) {
        return 0.0;
    }

    const long double count = static_cast<long double>(task_count);
    const long double bound =
        count * std::expm1(std::log(2.0L) / count);
    return static_cast<double>(bound);
}

TestResult rate_monotonic_utilization_test(const std::vector<Task>& tasks) {
    validate_task_set(tasks);
    TestResult result;
    result.bound = liu_layland_bound(tasks.size());

    if (tasks.empty()) {
        result.explanation =
            "Not applicable: the Liu-Layland bound is stated for at least one task.";
        return result;
    }

    result.utilization = static_cast<double>(utilization_as_long_double(tasks));

    if (!has_implicit_deadlines(tasks)) {
        result.explanation =
            "Not applicable: the Liu-Layland utilization bound used here requires "
            "implicit deadlines (D = T) for every task.";
        return result;
    }

    result.applicable = true;
    const long double utilization = utilization_as_long_double(tasks);
    const long double count = static_cast<long double>(tasks.size());
    const long double bound =
        count * std::expm1(std::log(2.0L) / count);
    const long double comparison_scale =
        std::max({1.0L, std::fabs(utilization), std::fabs(bound)});
    const long double guard =
        64.0L * std::numeric_limits<double>::epsilon() * (count + 1.0L) *
        comparison_scale;

    // For one task the bound is exactly one, so the integer input admits an
    // exact comparison. For n > 1 the irrational bound is evaluated
    // numerically; reserve a guard band instead of making a platform-sensitive
    // claim at the boundary.
    result.schedulable =
        tasks.size() == 1
            ? tasks.front().execution_time <= tasks.front().period
            : utilization < bound - guard;

    if (result.schedulable) {
        result.outcome = AnalysisOutcome::Schedulable;
        result.explanation =
            "Sufficient test passed: U <= n(2^(1/n)-1), so the task set is "
            "schedulable with rate-monotonic priorities under the independent, "
            "preemptive single-core task model with no blocking or overhead.";
    } else if (tasks.size() > 1 && std::fabs(utilization - bound) <= guard) {
        result.outcome = AnalysisOutcome::Inconclusive;
        result.explanation =
            "Inconclusive: utilization is inside the conservative numeric guard "
            "band around the Liu-Layland bound, so no platform-dependent "
            "schedulability claim is made. Response-time analysis can provide a "
            "definitive result for supported task sets.";
    } else {
        result.outcome = AnalysisOutcome::Inconclusive;
        result.explanation =
            "Sufficient test did not pass. This result is inconclusive: task sets "
            "above the Liu-Layland bound can still be schedulable. The bound assumes "
            "independent implicit-deadline tasks, rate-monotonic priorities, a "
            "preemptive single core, and no blocking or overhead.";
    }
    return result;
}

TestResult edf_implicit_deadline_test(const std::vector<Task>& tasks) {
    validate_task_set(tasks);
    TestResult result;
    result.bound = 1.0;

    if (tasks.empty()) {
        result.explanation =
            "Not applicable: the EDF utilization test is reported only for nonempty "
            "task sets.";
        return result;
    }

    result.utilization = static_cast<double>(utilization_as_long_double(tasks));

    if (!has_implicit_deadlines(tasks)) {
        result.explanation =
            "Not applicable: U <= 1 is the EDF test used here only when every task "
            "has an implicit deadline (D = T).";
        return result;
    }

    result.applicable = true;
    switch (compare_exact_utilization_to_capacity(tasks)) {
    case ExactCapacityResult::AtOrBelow:
        result.schedulable = true;
        result.outcome = AnalysisOutcome::Schedulable;
        result.explanation =
            "EDF implicit-deadline test passed: exact rational utilization is U "
            "<= 1. Under the independent, preemptive single-core task model with "
            "no blocking or overhead, this condition is necessary and sufficient.";
        break;
    case ExactCapacityResult::Above:
        result.outcome = AnalysisOutcome::Unschedulable;
        result.explanation =
            "EDF implicit-deadline test failed: exact rational utilization is U "
            "> 1, so this task set is infeasible under the independent, "
            "preemptive single-core task model with no blocking or overhead.";
        break;
    case ExactCapacityResult::ArithmeticOverflow:
        result.outcome = AnalysisOutcome::Inconclusive;
        result.explanation =
            "Inconclusive: checked rational arithmetic overflowed while comparing "
            "EDF utilization with capacity; no floating-point schedulability claim "
            "is made.";
        break;
    }
    return result;
}

std::vector<ResponseTimeResult> fixed_priority_response_time_analysis(
    const std::vector<Task>& tasks) {
    return fixed_priority_response_time_analysis(
        tasks, kMaximumResponseTimeIterations);
}

std::vector<ResponseTimeResult> fixed_priority_response_time_analysis(
    const std::vector<Task>& tasks, std::size_t maximum_iterations) {
    validate_rta_task_set(tasks);

    std::vector<const Task*> priority_order;
    priority_order.reserve(tasks.size());
    for (const Task& task : tasks) {
        priority_order.push_back(&task);
    }
    std::sort(priority_order.begin(), priority_order.end(),
              [](const Task* left, const Task* right) {
                  return left->fixed_priority < right->fixed_priority;
              });

    std::vector<ResponseTimeResult> results;
    results.reserve(tasks.size());

    for (const Task* task_pointer : priority_order) {
        const Task& task = *task_pointer;
        ResponseTimeResult result;
        result.task_name = task.name;
        result.response_time = task.execution_time;

        if (result.response_time > task.relative_deadline) {
            result.schedulable = false;
            result.status = ResponseTimeStatus::DeadlineExceeded;
            results.push_back(result);
            continue;
        }

        for (std::size_t iteration = 1;
             iteration <= maximum_iterations; ++iteration) {
            const WorkloadEvaluation next =
                response_time_workload(task, tasks, result.response_time);
            result.iterations = iteration;

            if (next.overflow) {
                result.response_time = next.value;
                result.status = ResponseTimeStatus::ArithmeticOverflow;
                break;
            }

            if (next.value == result.response_time) {
                result.converged = true;
                result.schedulable = next.value <= task.relative_deadline;
                result.status = result.schedulable
                                    ? ResponseTimeStatus::Schedulable
                                    : ResponseTimeStatus::DeadlineExceeded;
                break;
            }

            result.response_time = next.value;
            if (result.response_time > task.relative_deadline) {
                // The recurrence is monotone for this task model; once it exceeds
                // D, no later fixed point can make the task schedulable.
                result.status = ResponseTimeStatus::DeadlineExceeded;
                break;
            }
        }

        results.push_back(result);
    }

    return results;
}

TaskSetAnalysis analyze_task_set(const std::vector<Task>& tasks, Policy policy,
                                 const AnalysisOptions& options) {
    // Validate enum and task invariants before doing any arithmetic so every
    // policy reports malformed public input consistently.
    validate_policy(policy);
    validate_task_set(tasks);
    if (policy == Policy::FixedPriority) {
        validate_fixed_priorities(tasks);
    }

    TaskSetAnalysis analysis;
    analysis.policy = policy;
    analysis.utilization = task_set_utilization(tasks);
    analysis.rm_utilization.bound = liu_layland_bound(tasks.size());
    analysis.rm_utilization.explanation =
        "Not applicable: the RM utilization test was not selected.";
    analysis.edf_utilization.bound = 1.0;
    analysis.edf_utilization.explanation =
        "Not applicable: the EDF utilization test was not selected.";

    if (policy != Policy::FirstComeFirstServed) {
        analysis.assumptions = {
            "Tasks are independent and have known worst-case execution times.",
            "Scheduling uses one preemptive processor with no blocking or "
            "scheduling overhead.",
            "Analytical tests assume zero release jitter and no task "
            "self-suspensions.",
            "Release offsets define simulation phasing; analytical sufficient "
            "proofs do not rely on favorable input offsets.",
            "Periods, deadlines, and execution times use the same integral time "
            "unit.",
        };
    }

    switch (policy) {
    case Policy::RateMonotonic: {
        analysis.assumptions.push_back(
            "Rate-monotonic priorities are derived from ascending task periods; "
            "ties are ordered deterministically by task name and input order.");
        analysis.assumptions.push_back(
            "Response-time analysis supports constrained deadlines (D <= T).");
        analysis.assumptions.push_back(
            "Response-time analysis uses the critical instant and intentionally "
            "ignores release offsets; a passing result covers every phasing.");
        analysis.assumptions.push_back(
            "When input offsets differ, a critical-instant deadline failure does "
            "not prove that the supplied fixed phasing misses a deadline.");

        if (options.run_rm_utilization_test) {
            analysis.rm_utilization =
                rate_monotonic_utilization_test(tasks);
        } else {
            analysis.rm_utilization.explanation =
                "Not applicable: the RM utilization test was disabled by the "
                "analysis options.";
        }

        AnalysisOutcome rta_outcome = AnalysisOutcome::NotApplicable;
        bool phase_dependent_rta_failure = false;
        if (options.run_response_time_analysis && !tasks.empty() &&
            has_constrained_deadlines(tasks)) {
            analysis.response_times = fixed_priority_response_time_analysis(
                assign_analysis_rate_monotonic_priorities(tasks),
                options.maximum_response_time_iterations);
            rta_outcome = response_time_outcome(analysis.response_times);
            phase_dependent_rta_failure =
                rta_outcome == AnalysisOutcome::Unschedulable &&
                !has_common_release_offset(tasks) &&
                !has_execution_deadline_failure(tasks);
            if (phase_dependent_rta_failure) {
                rta_outcome = AnalysisOutcome::Inconclusive;
            }
        }

        if (rta_outcome == AnalysisOutcome::Unschedulable) {
            analysis.outcome = AnalysisOutcome::Unschedulable;
            analysis.explanation =
                "Response-time analysis proved that at least one task exceeds "
                "its deadline under derived rate-monotonic priorities.";
        } else if (rta_outcome == AnalysisOutcome::Schedulable) {
            analysis.outcome = AnalysisOutcome::Schedulable;
            analysis.explanation =
                "Every task passed response-time analysis under derived "
                "rate-monotonic priorities.";
        } else if (analysis.rm_utilization.outcome ==
                   AnalysisOutcome::Schedulable) {
            analysis.outcome = AnalysisOutcome::Schedulable;
            analysis.explanation =
                "The Liu-Layland utilization test provides a sufficient "
                "schedulability proof under rate-monotonic priorities.";
        } else if (phase_dependent_rta_failure) {
            analysis.outcome = AnalysisOutcome::Inconclusive;
            analysis.explanation =
                "Critical-instant response-time analysis finds a deadline "
                "failure under worst-case synchronous phasing, but the supplied "
                "release offsets differ, so it does not prove that this fixed-"
                "phase task set misses a deadline.";
        } else if (rta_outcome == AnalysisOutcome::Inconclusive ||
                   analysis.rm_utilization.outcome ==
                       AnalysisOutcome::Inconclusive) {
            analysis.outcome = AnalysisOutcome::Inconclusive;
            analysis.explanation =
                "The enabled RM analyses did not establish a definitive result.";
        } else {
            analysis.explanation = tasks.empty()
                                       ? "Not applicable: the task set is empty."
                                       : "Not applicable: enabled RM analyses do "
                                         "not support this deadline model.";
        }
        break;
    }

    case Policy::EarliestDeadlineFirst:
        analysis.assumptions.push_back(
            "The EDF utilization criterion requires implicit deadlines (D = T).");
        if (options.run_edf_test) {
            analysis.edf_utilization = edf_implicit_deadline_test(tasks);
            analysis.outcome = analysis.edf_utilization.outcome;
            analysis.explanation = analysis.edf_utilization.explanation;
        } else {
            analysis.edf_utilization.explanation =
                "Not applicable: the EDF utilization test was disabled by the "
                "analysis options.";
            analysis.explanation = analysis.edf_utilization.explanation;
        }
        break;

    case Policy::FixedPriority:
        analysis.assumptions.push_back(
            "Lower numeric fixed-priority values denote higher priorities.");
        analysis.assumptions.push_back(
            "Response-time analysis supports constrained deadlines (D <= T).");
        analysis.assumptions.push_back(
            "Response-time analysis uses the critical instant and intentionally "
            "ignores release offsets; a passing result covers every phasing.");
        analysis.assumptions.push_back(
            "When input offsets differ, a critical-instant deadline failure does "
            "not prove that the supplied fixed phasing misses a deadline.");
        if (options.run_response_time_analysis && !tasks.empty() &&
            has_constrained_deadlines(tasks)) {
            analysis.response_times = fixed_priority_response_time_analysis(
                tasks, options.maximum_response_time_iterations);
            analysis.outcome = response_time_outcome(analysis.response_times);
            const bool phase_dependent_rta_failure =
                analysis.outcome == AnalysisOutcome::Unschedulable &&
                !has_common_release_offset(tasks) &&
                !has_execution_deadline_failure(tasks);
            if (phase_dependent_rta_failure) {
                analysis.outcome = AnalysisOutcome::Inconclusive;
            }
            switch (analysis.outcome) {
            case AnalysisOutcome::Schedulable:
                analysis.explanation =
                    "Every task passed fixed-priority response-time analysis.";
                break;
            case AnalysisOutcome::Unschedulable:
                analysis.explanation =
                    "Response-time analysis proved that at least one task exceeds "
                    "its deadline under the supplied fixed priorities.";
                break;
            case AnalysisOutcome::Inconclusive:
                analysis.explanation = phase_dependent_rta_failure
                    ? "Critical-instant response-time analysis finds a deadline "
                      "failure under worst-case synchronous phasing, but the "
                      "supplied release offsets differ, so it does not prove "
                      "that this fixed-phase task set misses a deadline."
                    : "Fixed-priority response-time analysis stopped without a "
                      "definitive result for at least one task.";
                break;
            case AnalysisOutcome::NotApplicable:
                break;
            }
        } else {
            analysis.explanation = tasks.empty()
                                       ? "Not applicable: the task set is empty."
                                       : "Not applicable: fixed-priority "
                                         "response-time analysis is disabled or "
                                         "does not support this deadline model.";
        }
        break;

    case Policy::FirstComeFirstServed:
        analysis.explanation =
            "Not applicable: no analytical schedulability test is implemented "
            "for FCFS.";
        break;

    default:
        throw std::invalid_argument("unknown scheduling policy for analysis");
    }

    return analysis;
}

WcetHeadroomResult analyze_wcet_headroom(
    const std::vector<Task>& tasks, Policy policy,
    const AnalysisOptions& options) {
    // analyze_task_set performs the public input validation before returning a
    // baseline result. Keeping the baseline call authoritative also guarantees
    // that headroom honors disabled tests and iteration limits in options.
    const TaskSetAnalysis baseline = analyze_task_set(tasks, policy, options);

    WcetHeadroomResult result;
    result.policy = policy;
    result.baseline_outcome = baseline.outcome;

    if (policy == Policy::FirstComeFirstServed) {
        result.explanation =
            "Not applicable: WCET proof headroom requires an analytical "
            "schedulability test, and none is implemented for FCFS.";
        return result;
    }

    if (baseline.outcome != AnalysisOutcome::Schedulable) {
        result.explanation =
            "Not applicable: WCET proof headroom requires a baseline top-level "
            "outcome of schedulable; the baseline outcome is " +
            to_string(baseline.outcome) + ".";
        return result;
    }

    result.applicable = true;
    result.outcome = AnalysisOutcome::Schedulable;
    result.task_headroom.reserve(tasks.size());

    for (std::size_t task_index = 0; task_index < tasks.size(); ++task_index) {
        const Task& baseline_task = tasks[task_index];
        TaskHeadroom entry;
        entry.task_name = baseline_task.name;
        entry.baseline_execution_time = baseline_task.execution_time;
        entry.maximum_proven_execution_time = baseline_task.execution_time;

        // C > D is always outside the proven range for every analytical model
        // implemented here. It therefore supplies a checked upper boundary.
        // If D is already Time's maximum, maximum itself is the only possible
        // ceiling and may be the last proven value with no representable C+1.
        const Time maximum = std::numeric_limits<Time>::max();
        const Time ceiling = baseline_task.relative_deadline == maximum
                                 ? maximum
                                 : baseline_task.relative_deadline + 1;

        if (ceiling <= baseline_task.execution_time) {
            entry.explanation =
                "The baseline is proven at the largest representable integer "
                "WCET, so no first unproven budget exists in the Time domain.";
            result.task_headroom.push_back(std::move(entry));
            continue;
        }

        auto evaluate = [&](Time execution_time) {
            std::vector<Task> candidate_tasks = tasks;
            candidate_tasks[task_index].execution_time = execution_time;
            return analyze_task_set(candidate_tasks, policy, options);
        };

        Time proven = baseline_task.execution_time;
        Time unproven = ceiling;
        TaskSetAnalysis boundary_analysis = evaluate(unproven);

        if (boundary_analysis.outcome == AnalysisOutcome::Schedulable) {
            // This is possible only at Time's maximum. There is no larger
            // representable integer budget at which to seek proof loss.
            entry.maximum_proven_execution_time = unproven;
            entry.proof_headroom = unproven - baseline_task.execution_time;
            entry.explanation =
                "The task set remains analytically proven through the largest "
                "representable integer WCET; no first unproven budget exists.";
            result.task_headroom.push_back(std::move(entry));
            continue;
        }

        // Search the inclusive [proven, unproven] integer interval. The
        // subtraction is safe because validated execution times are positive
        // and the two endpoints are ordered; adding half that distance cannot
        // exceed unproven.
        while (unproven - proven > 1) {
            const Time middle = proven + (unproven - proven) / 2;
            TaskSetAnalysis middle_analysis = evaluate(middle);
            if (middle_analysis.outcome == AnalysisOutcome::Schedulable) {
                proven = middle;
            } else {
                unproven = middle;
                boundary_analysis = std::move(middle_analysis);
            }
        }

        entry.maximum_proven_execution_time = proven;
        entry.proof_headroom = proven - baseline_task.execution_time;
        entry.boundary_found = true;
        entry.first_unproven_execution_time = unproven;
        entry.first_unproven_outcome = boundary_analysis.outcome;
        entry.limiting_task_name = baseline_task.name;

        if (const ResponseTimeResult* limiting =
                limiting_response_time(boundary_analysis)) {
            entry.limiting_task_name = limiting->task_name;
            entry.limiting_response_time_available = true;
            entry.limiting_response_time = limiting->response_time;
            entry.limiting_response_time_status = limiting->status;
        }

        if (entry.first_unproven_outcome == AnalysisOutcome::Unschedulable) {
            entry.explanation =
                "The next integer WCET produces a proven analytical deadline "
                "failure under the selected model.";
        } else if (entry.first_unproven_outcome ==
                   AnalysisOutcome::Inconclusive) {
            entry.explanation =
                "The next integer WCET loses analytical proof; this is not by "
                "itself proof of a deadline failure.";
        } else {
            entry.explanation =
                "The next integer WCET is outside the selected analysis model, "
                "so no schedulability claim is made.";
        }

        result.task_headroom.push_back(std::move(entry));
    }

    result.explanation =
        "Proof headroom varies one task's integer WCET at a time while holding "
        "all other inputs fixed. It is an analytical proof margin under the "
        "selected task model, not a measured hardware timing margin.";
    return result;
}

std::vector<double> uunifast(std::size_t task_count, double total_utilization,
                             std::uint64_t seed) {
    if (!std::isfinite(total_utilization) || total_utilization < 0.0) {
        throw std::invalid_argument(
            "UUniFast requires a finite, nonnegative total utilization");
    }
    if (task_count == 0) {
        if (total_utilization == 0.0) {
            return {};
        }
        throw std::invalid_argument(
            "UUniFast cannot distribute positive utilization across zero tasks");
    }

    std::vector<double> shares(task_count, 0.0);
    if (total_utilization == 0.0) {
        return shares;
    }

    std::mt19937_64 engine(seed);
    double remaining_sum = total_utilization;
    for (std::size_t index = 0; index + 1 < task_count; ++index) {
        const std::size_t remaining_tasks = task_count - index - 1;
        const double random = deterministic_open_unit_interval(engine);
        const double next_sum =
            remaining_sum *
            std::pow(random, 1.0 / static_cast<double>(remaining_tasks));
        shares[index] = remaining_sum - next_sum;
        remaining_sum = next_sum;
    }
    shares.back() = remaining_sum;

    // Correct only the final floating-point summation residue. This does not
    // change the UUniFast distribution and keeps the returned total as close as
    // possible to the requested value under ordinary left-to-right summation.
    double observed_sum = 0.0;
    for (double share : shares) {
        observed_sum += share;
    }
    shares.back() += total_utilization - observed_sum;

    return shares;
}

} // namespace deadlinelab
