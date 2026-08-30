#pragma once

#include "deadlinelab/types.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace deadlinelab {

enum class AnalysisOutcome {
    Schedulable,
    Unschedulable,
    Inconclusive,
    NotApplicable
};

enum class ResponseTimeStatus {
    Schedulable,
    DeadlineExceeded,
    ArithmeticOverflow,
    IterationLimit
};

struct TestResult {
    bool applicable{};
    bool schedulable{};
    double utilization{};
    double bound{};
    std::string explanation;
    AnalysisOutcome outcome{AnalysisOutcome::NotApplicable};
};

struct ResponseTimeResult {
    std::string task_name;
    bool converged{};
    bool schedulable{};
    Time response_time{};
    std::size_t iterations{};
    ResponseTimeStatus status{ResponseTimeStatus::IterationLimit};
};

struct AnalysisOptions {
    bool run_rm_utilization_test{true};
    bool run_edf_test{true};
    bool run_response_time_analysis{true};
    std::size_t maximum_response_time_iterations{1'000'000};
};

struct TaskSetAnalysis {
    Policy policy{Policy::RateMonotonic};
    double utilization{};
    AnalysisOutcome outcome{AnalysisOutcome::NotApplicable};
    TestResult rm_utilization;
    TestResult edf_utilization;
    std::vector<ResponseTimeResult> response_times;
    std::vector<std::string> assumptions;
    std::string explanation;
};

// The analytically proven WCET range for one task while every other task
// parameter remains fixed. A boundary with outcome Inconclusive means only
// that proof was lost; Unschedulable is a proof of deadline failure under the
// selected analytical model.
struct TaskHeadroom {
    std::string task_name;
    Time baseline_execution_time{};
    Time maximum_proven_execution_time{};
    Time proof_headroom{};
    bool boundary_found{};
    Time first_unproven_execution_time{};
    AnalysisOutcome first_unproven_outcome{AnalysisOutcome::NotApplicable};
    std::string limiting_task_name;
    bool limiting_response_time_available{};
    Time limiting_response_time{};
    ResponseTimeStatus limiting_response_time_status{
        ResponseTimeStatus::IterationLimit};
    std::string explanation;
};

struct WcetHeadroomResult {
    Policy policy{Policy::RateMonotonic};
    bool applicable{};
    AnalysisOutcome outcome{AnalysisOutcome::NotApplicable};
    AnalysisOutcome baseline_outcome{AnalysisOutcome::NotApplicable};
    std::vector<TaskHeadroom> task_headroom;
    std::string explanation;
};

std::string to_string(AnalysisOutcome outcome);
std::string to_string(ResponseTimeStatus status);

double task_set_utilization(const std::vector<Task>& tasks);
double liu_layland_bound(std::size_t task_count);
TestResult rate_monotonic_utilization_test(const std::vector<Task>& tasks);
TestResult edf_implicit_deadline_test(const std::vector<Task>& tasks);
std::vector<ResponseTimeResult> fixed_priority_response_time_analysis(
    const std::vector<Task>& tasks);
std::vector<ResponseTimeResult> fixed_priority_response_time_analysis(
    const std::vector<Task>& tasks, std::size_t maximum_iterations);

TaskSetAnalysis analyze_task_set(
    const std::vector<Task>& tasks, Policy policy,
    const AnalysisOptions& options = AnalysisOptions{});

WcetHeadroomResult analyze_wcet_headroom(
    const std::vector<Task>& tasks, Policy policy,
    const AnalysisOptions& options = AnalysisOptions{});

std::vector<double> uunifast(std::size_t task_count, double total_utilization,
                             std::uint64_t seed);

} // namespace deadlinelab
