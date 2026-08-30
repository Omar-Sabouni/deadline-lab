#include "deadlinelab/analysis.hpp"
#include "deadlinelab/io.hpp"
#include "deadlinelab/priority_inversion.hpp"
#include "deadlinelab/scheduler.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <limits>
#include <locale>
#include <random>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

using deadlinelab::EventType;
using deadlinelab::Policy;
using deadlinelab::Task;

namespace {

struct TestCase {
    std::string name;
    std::function<void()> body;
};

std::vector<TestCase>& tests() {
    static std::vector<TestCase> cases;
    return cases;
}

struct Register {
    Register(std::string name, std::function<void()> body) {
        tests().push_back({std::move(name), std::move(body)});
    }
};

class TemporaryDirectory {
  public:
    TemporaryDirectory() {
        std::mt19937_64 random(std::random_device{}());
        const auto parent = std::filesystem::temp_directory_path();
        for (int attempt = 0; attempt < 100; ++attempt) {
            path_ = parent /
                    ("deadlinelab-tests-" + std::to_string(random()));
            std::error_code error;
            if (std::filesystem::create_directory(path_, error)) {
                return;
            }
            if (error && error != std::errc::file_exists) {
                throw std::runtime_error("cannot create test directory: " +
                                         error.message());
            }
        }
        throw std::runtime_error("cannot create a unique test directory");
    }

    ~TemporaryDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    TemporaryDirectory(const TemporaryDirectory&) = delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;

    const std::filesystem::path& path() const { return path_; }

  private:
    std::filesystem::path path_;
};

const std::filesystem::path& test_directory() {
    static const TemporaryDirectory directory;
    return directory.path();
}

#define DL_JOIN_IMPL(a, b) a##b
#define DL_JOIN(a, b) DL_JOIN_IMPL(a, b)
#define TEST(name)                                                               \
    static void DL_JOIN(test_, __LINE__)();                                      \
    static Register DL_JOIN(reg_, __LINE__)(name, DL_JOIN(test_, __LINE__));     \
    static void DL_JOIN(test_, __LINE__)()

#define CHECK(condition)                                                         \
    do {                                                                         \
        if (!(condition)) {                                                      \
            throw std::runtime_error(std::string("CHECK failed: ") + #condition \
                                     + " at line " + std::to_string(__LINE__)); \
        }                                                                        \
    } while (false)

const deadlinelab::TraceEvent* first_event(const deadlinelab::SimulationResult& result,
                                           EventType type) {
    for (const auto& event : result.trace) {
        if (event.type == type) {
            return &event;
        }
    }
    return nullptr;
}

void check_same_simulation_statistics(
    const deadlinelab::SimulationResult& left,
    const deadlinelab::SimulationResult& right) {
    CHECK(left.policy == right.policy);
    CHECK(left.horizon == right.horizon);
    CHECK(left.cpu_utilization == right.cpu_utilization);
    CHECK(left.preemptions == right.preemptions);
    CHECK(left.context_switches == right.context_switches);
    CHECK(left.deadline_misses == right.deadline_misses);
    CHECK(left.maximum_lateness == right.maximum_lateness);
    CHECK(left.simulated_until == right.simulated_until);
    CHECK(left.termination_reason == right.termination_reason);
    CHECK(left.truncated == right.truncated);
    CHECK(left.pending_jobs == right.pending_jobs);
    CHECK(left.oldest_pending_age == right.oldest_pending_age);
    CHECK(left.maximum_pending_tardiness == right.maximum_pending_tardiness);
    CHECK(left.per_task.size() == right.per_task.size());
    for (const auto& [name, left_task] : left.per_task) {
        const auto& right_task = right.per_task.at(name);
        CHECK(left_task.releases == right_task.releases);
        CHECK(left_task.completions == right_task.completions);
        CHECK(left_task.deadline_misses == right_task.deadline_misses);
        CHECK(left_task.average_response_time == right_task.average_response_time);
        CHECK(left_task.worst_response_time == right_task.worst_response_time);
        CHECK(left_task.maximum_lateness == right_task.maximum_lateness);
        CHECK(left_task.pending_jobs == right_task.pending_jobs);
        CHECK(left_task.oldest_pending_age == right_task.oldest_pending_age);
        CHECK(left_task.maximum_pending_tardiness ==
              right_task.maximum_pending_tardiness);
    }
}

void check_same_trace(const deadlinelab::SimulationResult& left,
                      const deadlinelab::SimulationResult& right) {
    CHECK(left.trace.size() == right.trace.size());
    for (std::size_t index = 0; index < left.trace.size(); ++index) {
        const auto& left_event = left.trace[index];
        const auto& right_event = right.trace[index];
        CHECK(left_event.time == right_event.time);
        CHECK(left_event.type == right_event.type);
        CHECK(left_event.task_name == right_event.task_name);
        CHECK(left_event.job_number == right_event.job_number);
        CHECK(left_event.release_time == right_event.release_time);
        CHECK(left_event.absolute_deadline == right_event.absolute_deadline);
        CHECK(left_event.remaining_time == right_event.remaining_time);
        CHECK(left_event.detail == right_event.detail);
    }
}

TEST("single task executes and completes") {
    const auto result = deadlinelab::simulate(
        {{"solo", 2, 10, 10, 0, 1}}, Policy::RateMonotonic, 10);
    CHECK(result.per_task.at("solo").releases == 1);
    CHECK(result.per_task.at("solo").completions == 1);
    CHECK(result.per_task.at("solo").worst_response_time == 2);
    CHECK(std::abs(result.per_task.at("solo").average_response_time - 2.0) < 1e-12);
    CHECK(result.per_task.at("solo").maximum_lateness == -8);
    CHECK(result.maximum_lateness == -8);
    CHECK(result.deadline_misses == 0);
    CHECK(std::abs(result.cpu_utilization - 0.2) < 1e-12);
}

TEST("equal-key scheduling is deterministic") {
    const std::vector<Task> tasks{{"bravo", 1, 10, 10, 0, 1},
                                  {"alpha", 1, 10, 10, 0, 1}};
    const auto first = deadlinelab::simulate(tasks, Policy::EarliestDeadlineFirst, 3);
    const auto second = deadlinelab::simulate(tasks, Policy::EarliestDeadlineFirst, 3);
    CHECK(first.trace.size() == second.trace.size());
    for (std::size_t i = 0; i < first.trace.size(); ++i) {
        CHECK(first.trace[i].time == second.trace[i].time);
        CHECK(first.trace[i].type == second.trace[i].type);
        CHECK(first.trace[i].task_name == second.trace[i].task_name);
        CHECK(first.trace[i].job_number == second.trace[i].job_number);
    }
    const auto* start = first_event(first, EventType::Start);
    CHECK(start != nullptr);
    CHECK(start->task_name == "alpha");
}

TEST("rate monotonic task preempts a longer-period task") {
    const std::vector<Task> tasks{{"slow", 5, 20, 20, 0, 2},
                                  {"fast", 1, 4, 4, 2, 1}};
    const auto result = deadlinelab::simulate(tasks, Policy::RateMonotonic, 10);
    const auto* event = first_event(result, EventType::Preemption);
    CHECK(event != nullptr);
    CHECK(event->task_name == "slow");
    CHECK(event->time == 2);
    CHECK(result.preemptions >= 1);
}

TEST("rate monotonic assignment follows period and deterministic ties") {
    const auto assigned = deadlinelab::assign_rate_monotonic_priorities({
        {"slow", 1, 20, 20, 0, 99},
        {"zeta", 1, 5, 5, 0, 99},
        {"alpha", 1, 5, 5, 0, 99},
    });
    int slow = 0;
    int zeta = 0;
    int alpha = 0;
    for (const auto& task : assigned) {
        if (task.name == "slow") slow = task.fixed_priority;
        if (task.name == "zeta") zeta = task.fixed_priority;
        if (task.name == "alpha") alpha = task.fixed_priority;
    }
    CHECK(alpha < zeta);
    CHECK(zeta < slow);
}

TEST("EDF dispatches the earliest absolute deadline") {
    const auto result = deadlinelab::simulate(
        {{"later", 1, 20, 20, 0, 1}, {"earlier", 1, 10, 10, 0, 2}},
        Policy::EarliestDeadlineFirst, 3);
    const auto* start = first_event(result, EventType::Start);
    CHECK(start != nullptr);
    CHECK(start->task_name == "earlier");
}

TEST("fixed-priority policy uses supplied priorities and preempts") {
    const auto result = deadlinelab::simulate(
        {{"low", 3, 20, 20, 0, 2}, {"high", 1, 5, 5, 1, 1}},
        Policy::FixedPriority, 6);
    const auto* preemption = first_event(result, EventType::Preemption);
    CHECK(preemption != nullptr);
    CHECK(preemption->task_name == "low");
    CHECK(preemption->time == 1);
    CHECK(deadlinelab::parse_policy("fixed-priority") == Policy::FixedPriority);
    CHECK(deadlinelab::to_string(Policy::FixedPriority) == "FP");
}

TEST("unfinished job produces one deadline miss") {
    const auto result = deadlinelab::simulate(
        {{"overrun", 3, 2, 2, 0, 1}}, Policy::RateMonotonic, 3);
    CHECK(result.deadline_misses == 1);
    CHECK(result.per_task.at("overrun").deadline_misses == 1);
    const auto* miss = first_event(result, EventType::DeadlineMiss);
    CHECK(miss != nullptr);
    CHECK(miss->time == 2);
}

TEST("deadline at the final horizon boundary is checked") {
    const auto result = deadlinelab::simulate(
        {{"boundary_overrun", 3, 10, 2, 0, 1}}, Policy::RateMonotonic, 2);
    CHECK(result.deadline_misses == 1);
    const auto* miss = first_event(result, EventType::DeadlineMiss);
    CHECK(miss != nullptr);
    CHECK(miss->time == 2);
}

TEST("FCFS baseline does not preempt the running job") {
    const auto result = deadlinelab::simulate(
        {{"first", 3, 20, 20, 0, 2}, {"later", 1, 5, 5, 1, 1}},
        Policy::FirstComeFirstServed, 5);
    CHECK(result.preemptions == 0);
    const auto* completion = first_event(result, EventType::Completion);
    CHECK(completion != nullptr);
    CHECK(completion->task_name == "first");
    CHECK(completion->time == 3);
}

TEST("trace modes preserve metrics and the legacy full trace") {
    const std::vector<Task> tasks{{"slow", 5, 20, 20, 0, 2},
                                  {"fast", 1, 4, 4, 2, 1}};
    const auto legacy =
        deadlinelab::simulate(tasks, Policy::RateMonotonic, 12);

    deadlinelab::SimulationOptions full_options;
    full_options.horizon = 12;
    full_options.trace_level = deadlinelab::TraceLevel::Full;
    const auto full =
        deadlinelab::simulate(tasks, Policy::RateMonotonic, full_options);
    check_same_simulation_statistics(legacy, full);
    check_same_trace(legacy, full);
    CHECK(full.termination_reason ==
          deadlinelab::SimulationTerminationReason::HorizonReached);
    CHECK(!full.truncated);

    auto compact_options = full_options;
    compact_options.trace_level = deadlinelab::TraceLevel::Compact;
    const auto compact =
        deadlinelab::simulate(tasks, Policy::RateMonotonic, compact_options);
    check_same_simulation_statistics(full, compact);
    CHECK(!compact.run_slices.empty());
    CHECK(std::none_of(compact.trace.begin(), compact.trace.end(),
                       [](const auto& event) {
                           return event.type == EventType::Execute;
                       }));
    CHECK(std::all_of(compact.run_slices.begin(), compact.run_slices.end(),
                      [](const auto& slice) {
                          return slice.start < slice.end &&
                                 !slice.task_name.empty();
                      }));

    auto metrics_options = full_options;
    metrics_options.trace_level = deadlinelab::TraceLevel::MetricsOnly;
    metrics_options.maximum_trace_events = 0;
    const auto metrics =
        deadlinelab::simulate(tasks, Policy::RateMonotonic, metrics_options);
    check_same_simulation_statistics(full, metrics);
    CHECK(metrics.trace.empty());
    CHECK(metrics.run_slices.empty());
}

TEST("simulation reports pending backlog at the horizon") {
    deadlinelab::SimulationOptions options;
    options.horizon = 5;
    options.trace_level = deadlinelab::TraceLevel::MetricsOnly;
    const auto result = deadlinelab::simulate(
        {{"overrun", 3, 2, 2, 0, 1}}, Policy::RateMonotonic, options);
    CHECK(result.simulated_until == 5);
    CHECK(result.pending_jobs == 2);
    CHECK(result.oldest_pending_age == 3);
    CHECK(result.maximum_pending_tardiness == 1);
    const auto& task = result.per_task.at("overrun");
    CHECK(task.pending_jobs == result.pending_jobs);
    CHECK(task.oldest_pending_age == result.oldest_pending_age);
    CHECK(task.maximum_pending_tardiness == result.maximum_pending_tardiness);
}

TEST("simulation limits stop deterministically and identify truncation") {
    const std::vector<Task> tasks{{"overrun", 3, 2, 2, 0, 1}};

    deadlinelab::SimulationOptions event_limit;
    event_limit.horizon = 10;
    event_limit.maximum_trace_events = 3;
    const auto limited =
        deadlinelab::simulate(tasks, Policy::RateMonotonic, event_limit);
    CHECK(limited.trace.size() == event_limit.maximum_trace_events);
    CHECK(limited.termination_reason ==
          deadlinelab::SimulationTerminationReason::TraceLimitReached);
    CHECK(limited.truncated);
    CHECK(limited.simulated_until < event_limit.horizon);

    deadlinelab::SimulationOptions first_miss;
    first_miss.horizon = 10;
    first_miss.stop_on_first_miss = true;
    const auto stopped =
        deadlinelab::simulate(tasks, Policy::RateMonotonic, first_miss);
    CHECK(stopped.deadline_misses == 1);
    CHECK(stopped.simulated_until == 2);
    CHECK(stopped.termination_reason ==
          deadlinelab::SimulationTerminationReason::FirstDeadlineMiss);
    CHECK(stopped.truncated);
}

TEST("simulation rejects unknown policies") {
    bool rejected = false;
    try {
        static_cast<void>(deadlinelab::simulate(
            {{"invalid_policy", 1, 5, 5, 0, 1}},
            static_cast<Policy>(999), 5));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    CHECK(rejected);
}

TEST("summary uses null for an empty completion sample") {
    const auto result = deadlinelab::simulate(
        {{"not_released", 1, 10, 10, 50, 1}}, Policy::RateMonotonic, 5);
    const auto path = test_directory() / "empty-summary.json";
    deadlinelab::write_summary_json(result, path);
    std::ifstream input(path);
    const std::string json((std::istreambuf_iterator<char>(input)),
                           std::istreambuf_iterator<char>());
    CHECK(json.find("\"maximum_lateness\": null") != std::string::npos);
    CHECK(json.find("\"average_response_time\": null") != std::string::npos);
    CHECK(json.find("\"worst_response_time\": null") != std::string::npos);
}

TEST("trace writer emits the documented schema and context-switch metric") {
    const auto result = deadlinelab::simulate(
        {{"alpha", 1, 10, 10, 0, 1}, {"bravo", 1, 10, 10, 0, 2}},
        Policy::RateMonotonic, 3);
    CHECK(result.context_switches == 1);
    const auto path = test_directory() / "trace-schema.csv";
    deadlinelab::write_trace_csv(result, path);
    std::ifstream input(path);
    std::string header;
    std::getline(input, header);
    CHECK(header == "time,event,task_name,job_number,release_time,"
                    "absolute_deadline,remaining_time,detail");
}

TEST("public CSV reader retains its required priority-column contract") {
    const auto path = test_directory() / "public-five-column.csv";
    {
        std::ofstream output(path);
        output << "name,C,T,D,offset\nsolo,1,5,5,0\n";
    }
    bool rejected = false;
    try {
        static_cast<void>(deadlinelab::read_task_csv(path));
    } catch (const std::exception& error) {
        rejected = std::string(error.what()).find("fixed_priority") !=
                   std::string::npos;
    }
    CHECK(rejected);
}

TEST("in-memory CSV parsing shares optional-priority semantics") {
    const auto without_priority = deadlinelab::parse_task_csv_text(
        "# Uploaded browser scenario\n"
        "name,C,T,D,offset\n"
        "control,2,20,20,0\n");
    CHECK(!without_priority.priority_column_present);
    CHECK(without_priority.tasks.size() == 1);
    CHECK(without_priority.tasks.front().name == "control");
    CHECK(without_priority.tasks.front().execution_time == 2);

    const auto with_priority = deadlinelab::parse_task_csv_text(
        "name,C,T,D,offset,priority\n"
        "control,2,20,20,0,3\n");
    CHECK(with_priority.priority_column_present);
    CHECK(with_priority.tasks.front().fixed_priority == 3);
}

TEST("trace CSV is spreadsheet-safe by default with an explicit raw mode") {
    const auto result = deadlinelab::simulate(
        {{"=2+3", 1, 10, 10, 0, 1}}, Policy::RateMonotonic, 2);
    const auto safe = deadlinelab::serialize_trace_csv(result);
    const auto raw = deadlinelab::serialize_trace_csv(
        result, deadlinelab::TraceCsvMode::RawMachine);
    CHECK(safe.find(",'=2+3,") != std::string::npos);
    CHECK(raw.find(",=2+3,") != std::string::npos);
    CHECK(raw.find(",'=2+3,") == std::string::npos);
}

TEST("non-finite summary data is rejected without replacing an artifact") {
    auto result = deadlinelab::simulate(
        {{"finite", 1, 10, 10, 0, 1}}, Policy::RateMonotonic, 2);
    result.cpu_utilization = std::numeric_limits<double>::infinity();

    const auto path = test_directory() / "preserved-summary.json";
    {
        std::ofstream output(path, std::ios::binary);
        output << "preserve me";
    }
    bool rejected = false;
    try {
        deadlinelab::write_summary_json(result, path);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    CHECK(rejected);
    std::ifstream input(path, std::ios::binary);
    const std::string contents((std::istreambuf_iterator<char>(input)),
                               std::istreambuf_iterator<char>());
    CHECK(contents == "preserve me");
}

TEST("summary JSON is independent of the process numeric locale") {
    class CommaDecimalPoint final : public std::numpunct<char> {
      protected:
        char do_decimal_point() const override { return ','; }
    };

    const auto result = deadlinelab::simulate(
        {{"half", 1, 10, 10, 0, 1}}, Policy::RateMonotonic, 2);
    const auto previous = std::locale::global(
        std::locale(std::locale::classic(), new CommaDecimalPoint));
    std::string json;
    try {
        json = deadlinelab::serialize_summary_json(result);
    } catch (...) {
        std::locale::global(previous);
        throw;
    }
    std::locale::global(previous);
    CHECK(json.find("\"cpu_utilization\": 0.5") != std::string::npos);
}

TEST("known fixed-priority response times") {
    const auto results = deadlinelab::fixed_priority_response_time_analysis({
        {"T1", 1, 4, 4, 0, 1},
        {"T2", 2, 5, 5, 0, 2},
        {"T3", 2, 10, 10, 0, 3},
    });
    CHECK(results.size() == 3);
    CHECK(results[0].response_time == 1);
    CHECK(results[1].response_time == 3);
    CHECK(results[2].response_time == 8);
    CHECK(results[2].schedulable);
}

TEST("Liu-Layland bound has the known values") {
    CHECK(std::abs(deadlinelab::liu_layland_bound(1) - 1.0) < 1e-12);
    CHECK(std::abs(deadlinelab::liu_layland_bound(2) - 0.8284271247461903) < 1e-12);
    CHECK(deadlinelab::liu_layland_bound(10) > std::log(2.0));
}

TEST("RM and EDF utilization tests preserve applicability semantics") {
    const std::vector<Task> above_bound{
        {"fast", 20, 50, 50, 0, 1},
        {"middle", 25, 100, 100, 0, 2},
        {"slow", 50, 200, 200, 0, 3},
    };
    const auto rm = deadlinelab::rate_monotonic_utilization_test(above_bound);
    CHECK(rm.applicable);
    CHECK(!rm.schedulable);
    CHECK(rm.explanation.find("inconclusive") != std::string::npos);
    const auto rta = deadlinelab::fixed_priority_response_time_analysis(above_bound);
    CHECK(std::all_of(rta.begin(), rta.end(), [](const auto& result) {
        return result.schedulable;
    }));

    const auto edf_at_capacity = deadlinelab::edf_implicit_deadline_test(
        {{"a", 1, 2, 2, 0, 1}, {"b", 1, 2, 2, 0, 2}});
    CHECK(edf_at_capacity.applicable);
    CHECK(edf_at_capacity.schedulable);
    const auto edf_over_capacity = deadlinelab::edf_implicit_deadline_test(
        {{"a", 3, 4, 4, 0, 1}, {"b", 3, 5, 5, 0, 2}});
    CHECK(edf_over_capacity.applicable);
    CHECK(!edf_over_capacity.schedulable);
    const auto constrained = deadlinelab::edf_implicit_deadline_test(
        {{"not_implicit", 1, 5, 4, 0, 1}});
    CHECK(!constrained.applicable);
}

TEST("analysis exposes proof strength as explicit outcomes") {
    const std::vector<Task> above_bound{
        {"fast", 20, 50, 50, 0, 1},
        {"middle", 25, 100, 100, 0, 2},
        {"slow", 50, 200, 200, 0, 3},
    };
    const auto rm = deadlinelab::analyze_task_set(
        above_bound, Policy::RateMonotonic);
    CHECK(rm.rm_utilization.outcome ==
          deadlinelab::AnalysisOutcome::Inconclusive);
    CHECK(rm.outcome == deadlinelab::AnalysisOutcome::Schedulable);
    CHECK(rm.response_times.size() == above_bound.size());

    const auto constrained = deadlinelab::analyze_task_set(
        {{"constrained", 1, 5, 4, 0, 1}},
        Policy::EarliestDeadlineFirst);
    CHECK(constrained.outcome ==
          deadlinelab::AnalysisOutcome::NotApplicable);

    const auto fcfs = deadlinelab::analyze_task_set(
        {{"baseline", 1, 5, 5, 0, 1}}, Policy::FirstComeFirstServed);
    CHECK(fcfs.outcome == deadlinelab::AnalysisOutcome::NotApplicable);

    bool rejected_policy = false;
    try {
        static_cast<void>(deadlinelab::analyze_task_set(
            {{"invalid_policy", 1, 5, 5, 0, 1}},
            static_cast<Policy>(999)));
    } catch (const std::invalid_argument&) {
        rejected_policy = true;
    }
    CHECK(rejected_policy);
}

TEST("analysis and simulation enforce the same task-set safety rules") {
    const std::vector<Task> duplicate_names{
        {"duplicate", 1, 5, 5, 0, 1},
        {"duplicate", 1, 7, 7, 0, 2},
    };
    bool analysis_rejected = false;
    try {
        static_cast<void>(deadlinelab::analyze_task_set(
            duplicate_names, Policy::RateMonotonic));
    } catch (const std::invalid_argument&) {
        analysis_rejected = true;
    }
    CHECK(analysis_rejected);

    bool simulation_rejected = false;
    try {
        static_cast<void>(deadlinelab::simulate(
            duplicate_names, Policy::RateMonotonic, 10));
    } catch (const std::invalid_argument&) {
        simulation_rejected = true;
    }
    CHECK(simulation_rejected);

    bool control_name_rejected = false;
    try {
        static_cast<void>(deadlinelab::analyze_task_set(
            {{"unsafe\x1bname", 1, 5, 5, 0, 1}},
            Policy::RateMonotonic));
    } catch (const std::invalid_argument&) {
        control_name_rejected = true;
    }
    CHECK(control_name_rejected);

    bool simulation_control_name_rejected = false;
    try {
        static_cast<void>(deadlinelab::simulate(
            {{"unsafe\x1bname", 1, 5, 5, 0, 1}},
            Policy::RateMonotonic, 5));
    } catch (const std::invalid_argument&) {
        simulation_control_name_rejected = true;
    }
    CHECK(simulation_control_name_rejected);

    bool duplicate_priority_rejected = false;
    try {
        static_cast<void>(deadlinelab::analyze_task_set(
            {{"a", 1, 5, 5, 0, 1}, {"b", 1, 7, 7, 0, 1}},
            Policy::FixedPriority));
    } catch (const std::invalid_argument&) {
        duplicate_priority_rejected = true;
    }
    CHECK(duplicate_priority_rejected);
}

TEST("WCET headroom finds the robotics proof boundary") {
    const std::vector<Task> robotics{
        {"IMU_sampling", 1, 10, 10, 0, 2},
        {"control_loop", 2, 20, 20, 0, 3},
        {"motor_communication", 2, 25, 25, 0, 4},
        {"safety_monitor", 1, 50, 50, 0, 1},
        {"telemetry_logging", 4, 100, 100, 7, 5},
    };

    const auto rm = deadlinelab::analyze_wcet_headroom(
        robotics, Policy::RateMonotonic);
    CHECK(rm.applicable);
    CHECK(rm.baseline_outcome == deadlinelab::AnalysisOutcome::Schedulable);
    const auto rm_control = std::find_if(
        rm.task_headroom.begin(), rm.task_headroom.end(), [](const auto& item) {
            return item.task_name == "control_loop";
        });
    CHECK(rm_control != rm.task_headroom.end());
    CHECK(rm_control->maximum_proven_execution_time == 15);
    CHECK(rm_control->proof_headroom == 13);
    CHECK(rm_control->boundary_found);
    CHECK(rm_control->first_unproven_execution_time == 16);
    CHECK(rm_control->first_unproven_outcome ==
          deadlinelab::AnalysisOutcome::Inconclusive);
    CHECK(!rm_control->limiting_task_name.empty());
    CHECK(rm_control->limiting_response_time_available);
    CHECK(rm_control->limiting_response_time_status ==
          deadlinelab::ResponseTimeStatus::DeadlineExceeded);

    const auto edf = deadlinelab::analyze_wcet_headroom(
        robotics, Policy::EarliestDeadlineFirst);
    const auto edf_control = std::find_if(
        edf.task_headroom.begin(), edf.task_headroom.end(), [](const auto& item) {
            return item.task_name == "control_loop";
        });
    CHECK(edf_control != edf.task_headroom.end());
    CHECK(edf_control->maximum_proven_execution_time == 15);
    CHECK(edf_control->first_unproven_execution_time == 16);
    CHECK(edf_control->first_unproven_outcome ==
          deadlinelab::AnalysisOutcome::Unschedulable);

    auto stressed = robotics;
    stressed[1].execution_time = 12;
    CHECK(deadlinelab::simulate(stressed, Policy::RateMonotonic, 200)
              .deadline_misses == 0);
    CHECK(deadlinelab::simulate(stressed, Policy::FirstComeFirstServed, 200)
              .deadline_misses == 2);
    stressed[1].execution_time = 16;
    CHECK(deadlinelab::simulate(stressed, Policy::RateMonotonic, 200)
              .deadline_misses == 3);
}

TEST("WCET headroom distinguishes proof failure and unsupported baselines") {
    const auto proven_failure = deadlinelab::analyze_wcet_headroom(
        {{"only", 1, 4, 4, 0, 1}}, Policy::RateMonotonic);
    CHECK(proven_failure.applicable);
    CHECK(proven_failure.task_headroom.size() == 1);
    CHECK(proven_failure.task_headroom.front().maximum_proven_execution_time == 4);
    CHECK(proven_failure.task_headroom.front().first_unproven_execution_time == 5);
    CHECK(proven_failure.task_headroom.front().first_unproven_outcome ==
          deadlinelab::AnalysisOutcome::Unschedulable);

    const auto failed_baseline = deadlinelab::analyze_wcet_headroom(
        {{"overloaded", 6, 5, 5, 0, 1}}, Policy::RateMonotonic);
    CHECK(!failed_baseline.applicable);
    CHECK(failed_baseline.baseline_outcome ==
          deadlinelab::AnalysisOutcome::Unschedulable);
    CHECK(failed_baseline.task_headroom.empty());

    const auto unsupported = deadlinelab::analyze_wcet_headroom(
        {{"baseline", 1, 5, 5, 0, 1}}, Policy::FirstComeFirstServed);
    CHECK(!unsupported.applicable);
    CHECK(unsupported.outcome == deadlinelab::AnalysisOutcome::NotApplicable);
    CHECK(unsupported.task_headroom.empty());

    constexpr auto maximum = std::numeric_limits<deadlinelab::Time>::max();
    const auto domain_limit = deadlinelab::analyze_wcet_headroom(
        {{"maximum", maximum, maximum, maximum, 0, 1}},
        Policy::RateMonotonic);
    CHECK(domain_limit.applicable);
    CHECK(domain_limit.task_headroom.size() == 1);
    CHECK(domain_limit.task_headroom.front().maximum_proven_execution_time ==
          maximum);
    CHECK(!domain_limit.task_headroom.front().boundary_found);
    CHECK(domain_limit.task_headroom.front().proof_headroom == 0);
}

TEST("EDF capacity decision does not rely on rounded display utilization") {
    constexpr deadlinelab::Time period = 1'000'000'000'000'000'000LL;
    const auto result = deadlinelab::edf_implicit_deadline_test({
        {"over_capacity", period + 1, period, period, 0, 1},
    });
    CHECK(result.applicable);
    CHECK(!result.schedulable);
    CHECK(result.outcome == deadlinelab::AnalysisOutcome::Unschedulable);

    const auto exact_capacity = deadlinelab::edf_implicit_deadline_test({
        {"a", 1, 2, 2, 0, 1}, {"b", 1, 2, 2, 0, 2},
    });
    CHECK(exact_capacity.outcome == deadlinelab::AnalysisOutcome::Schedulable);
}

TEST("response-time iteration limit is inconclusive rather than failure") {
    const auto results = deadlinelab::fixed_priority_response_time_analysis(
        {{"high", 2, 3, 3, 0, 1}, {"low", 2, 100, 100, 0, 2}}, 1);
    CHECK(results.size() == 2);
    CHECK(results[0].status == deadlinelab::ResponseTimeStatus::Schedulable);
    CHECK(results[1].status == deadlinelab::ResponseTimeStatus::IterationLimit);
    CHECK(!results[1].schedulable);
    CHECK(!results[1].converged);

    deadlinelab::AnalysisOptions options;
    options.maximum_response_time_iterations = 1;
    const auto analysis = deadlinelab::analyze_task_set(
        {{"high", 2, 3, 3, 0, 1}, {"low", 2, 100, 100, 0, 2}},
        Policy::FixedPriority, options);
    CHECK(analysis.outcome == deadlinelab::AnalysisOutcome::Inconclusive);
}

TEST("RTA failure with staggered fixed offsets is not an instance proof") {
    const std::vector<Task> staggered{
        {"high", 5, 10, 5, 5, 1},
        {"low", 5, 10, 5, 0, 2},
    };
    const auto response_times =
        deadlinelab::fixed_priority_response_time_analysis(staggered);
    CHECK(response_times[1].status ==
          deadlinelab::ResponseTimeStatus::DeadlineExceeded);

    const auto analysis = deadlinelab::analyze_task_set(
        staggered, Policy::FixedPriority);
    CHECK(analysis.outcome == deadlinelab::AnalysisOutcome::Inconclusive);
    const auto simulation = deadlinelab::simulate(
        staggered, Policy::FixedPriority, 40);
    CHECK(simulation.deadline_misses == 0);

    const auto synchronous = deadlinelab::analyze_task_set(
        {{"high", 5, 10, 5, 0, 1}, {"low", 5, 10, 5, 0, 2}},
        Policy::FixedPriority);
    CHECK(synchronous.outcome == deadlinelab::AnalysisOutcome::Unschedulable);

    const auto execution_exceeds_deadline = deadlinelab::analyze_task_set(
        {{"overrun", 6, 10, 5, 1, 1}, {"other", 1, 20, 20, 0, 2}},
        Policy::FixedPriority);
    CHECK(execution_exceeds_deadline.outcome ==
          deadlinelab::AnalysisOutcome::Unschedulable);
}

TEST("checked arithmetic overflow remains an inconclusive analysis result") {
    constexpr auto maximum = std::numeric_limits<deadlinelab::Time>::max();
    constexpr auto execution = maximum / 3 + 1;
    const std::vector<Task> fixed_priority_tasks{
        {"a", execution, maximum, maximum, 0, 1},
        {"b", execution, maximum, maximum, 0, 2},
        {"c", execution, maximum, maximum, 0, 3},
    };
    const auto response_times =
        deadlinelab::fixed_priority_response_time_analysis(fixed_priority_tasks);
    CHECK(response_times.size() == 3);
    CHECK(response_times[0].status ==
          deadlinelab::ResponseTimeStatus::Schedulable);
    CHECK(response_times[1].status ==
          deadlinelab::ResponseTimeStatus::Schedulable);
    CHECK(response_times[2].status ==
          deadlinelab::ResponseTimeStatus::ArithmeticOverflow);
    CHECK(!response_times[2].schedulable);
    CHECK(!response_times[2].converged);

    const auto fixed_priority_analysis = deadlinelab::analyze_task_set(
        fixed_priority_tasks, Policy::FixedPriority);
    CHECK(fixed_priority_analysis.outcome ==
          deadlinelab::AnalysisOutcome::Inconclusive);

    const auto edf = deadlinelab::edf_implicit_deadline_test({
        {"a", 1, 3'037'000'499LL, 3'037'000'499LL, 0, 1},
        {"b", 1, 3'037'000'501LL, 3'037'000'501LL, 0, 2},
        {"c", 1, 3'037'000'507LL, 3'037'000'507LL, 0, 3},
    });
    CHECK(edf.applicable);
    CHECK(!edf.schedulable);
    CHECK(edf.outcome == deadlinelab::AnalysisOutcome::Inconclusive);
}

TEST("UUniFast preserves requested utilization") {
    const auto shares = deadlinelab::uunifast(8, 0.87, 123456);
    double sum = 0.0;
    for (double share : shares) {
        CHECK(share >= 0.0);
        sum += share;
    }
    CHECK(std::abs(sum - 0.87) < 1e-12);
    CHECK(shares == deadlinelab::uunifast(8, 0.87, 123456));
}

TEST("analysis and synchronous simulation agree") {
    const auto tasks = deadlinelab::assign_rate_monotonic_priorities({
        {"A", 1, 4, 4, 0, 0}, {"B", 2, 10, 10, 0, 0}});
    const auto analysis = deadlinelab::fixed_priority_response_time_analysis(tasks);
    const auto simulation = deadlinelab::simulate(tasks, Policy::RateMonotonic, 40);
    for (const auto& prediction : analysis) {
        CHECK(prediction.schedulable);
        CHECK(simulation.per_task.at(prediction.task_name).worst_response_time
              == prediction.response_time);
    }
}

TEST("priority inheritance reduces high-priority blocking") {
    const auto normal = deadlinelab::run_priority_inversion_demo(false);
    const auto inherited = deadlinelab::run_priority_inversion_demo(true);
    CHECK(normal.high_task_blocking_time > inherited.high_task_blocking_time);
    CHECK(normal.high_task_blocking_time == 7);
    CHECK(inherited.high_task_blocking_time == 3);
    CHECK(!normal.timeline.empty());
    CHECK(!inherited.timeline.empty());
}

} // namespace

int main() {
    std::size_t failures = 0;
    for (const auto& test : tests()) {
        try {
            test.body();
            std::cout << "[PASS] " << test.name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cerr << "[FAIL] " << test.name << ": " << error.what() << '\n';
        }
    }
    std::cout << (tests().size() - failures) << '/' << tests().size()
              << " tests passed\n";
    return failures == 0 ? 0 : 1;
}
