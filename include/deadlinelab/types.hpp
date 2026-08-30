#pragma once

#include <cstdint>
#include <limits>
#include <map>
#include <string>
#include <vector>

namespace deadlinelab {

using Time = std::int64_t;

struct Task {
    std::string name;
    Time execution_time{};
    Time period{};
    Time relative_deadline{};
    Time release_offset{};
    int fixed_priority{}; // Lower numeric values are higher priorities.
};

enum class Policy {
    RateMonotonic,
    EarliestDeadlineFirst,
    FirstComeFirstServed,
    FixedPriority
};

enum class EventType {
    Release,
    Start,
    Execute,
    Preemption,
    Completion,
    DeadlineMiss
};

enum class TraceLevel {
    MetricsOnly,
    Compact,
    Full
};

enum class SimulationTerminationReason {
    HorizonReached,
    FirstDeadlineMiss,
    TraceLimitReached
};

struct TraceEvent {
    Time time{};
    EventType type{};
    std::string task_name;
    std::uint64_t job_number{};
    Time release_time{};
    Time absolute_deadline{};
    Time remaining_time{};
    std::string detail;
};

struct RunSlice {
    Time start{};
    Time end{};
    std::string task_name;
    std::uint64_t job_number{};
};

struct SimulationOptions {
    Time horizon{};
    TraceLevel trace_level{TraceLevel::Full};
    std::size_t maximum_trace_events{
        std::numeric_limits<std::size_t>::max()};
    bool stop_on_first_miss{};
};

struct TaskStatistics {
    std::size_t releases{};
    std::size_t completions{};
    std::size_t deadline_misses{};
    double average_response_time{};
    Time worst_response_time{};
    Time maximum_lateness{};
    std::size_t pending_jobs{};
    Time oldest_pending_age{};
    Time maximum_pending_tardiness{};
};

struct SimulationResult {
    Policy policy{Policy::RateMonotonic};
    Time horizon{};
    std::vector<TraceEvent> trace;
    std::map<std::string, TaskStatistics> per_task;
    double cpu_utilization{};
    std::size_t preemptions{};
    std::size_t context_switches{};
    std::size_t deadline_misses{};
    Time maximum_lateness{};
    TraceLevel trace_level{TraceLevel::Full};
    std::vector<RunSlice> run_slices;
    Time simulated_until{};
    SimulationTerminationReason termination_reason{
        SimulationTerminationReason::HorizonReached};
    bool truncated{};
    std::size_t pending_jobs{};
    Time oldest_pending_age{};
    Time maximum_pending_tardiness{};
};

std::string to_string(Policy policy);
std::string to_string(EventType event);
std::string to_string(TraceLevel trace_level);
std::string to_string(SimulationTerminationReason reason);
Policy parse_policy(const std::string& value);
void validate_policy(Policy policy);
void validate_task_set(const std::vector<Task>& tasks);
void validate_fixed_priorities(const std::vector<Task>& tasks);

} // namespace deadlinelab
