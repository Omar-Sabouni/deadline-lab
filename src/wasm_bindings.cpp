#include "deadlinelab/analysis.hpp"
#include "deadlinelab/priority_inversion.hpp"
#include "deadlinelab/scheduler.hpp"
#include "deadlinelab/types.hpp"
#include "analysis_report.hpp"

#include <emscripten/bind.h>
#include <emscripten/val.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#ifndef DEADLINELAB_VERSION
#define DEADLINELAB_VERSION "development"
#endif

namespace deadlinelab::wasm {
namespace {

using emscripten::val;

constexpr std::size_t kMaximumTasks = 32;
constexpr Time kMaximumHorizon = 100'000;
constexpr Time kMaximumTaskValue = 1'000'000'000;
constexpr std::size_t kMaximumOutputs = 200'000;

val null_value() { return val::null(); }

void push(val& array, const val& value) { array.call<void>("push", value); }

template <typename Number>
double js_number(Number value) {
    return static_cast<double>(value);
}

std::string js_type(const val& value) {
    return value.typeOf().as<std::string>();
}

bool is_missing(const val& value) {
    return value.isUndefined() || value.isNull();
}

val require_property(const val& object, const char* name) {
    const val value = object[name];
    if (is_missing(value)) {
        throw std::invalid_argument(std::string{"missing required field '"} +
                                    name + "'");
    }
    return value;
}

std::string require_string(const val& object, const char* name) {
    const val value = require_property(object, name);
    if (js_type(value) != "string") {
        throw std::invalid_argument(std::string{"field '"} + name +
                                    "' must be a string");
    }
    return value.as<std::string>();
}

Time require_integer(const val& object, const char* name, Time minimum,
                     Time maximum = kMaximumTaskValue) {
    const val field = require_property(object, name);
    if (js_type(field) != "number") {
        throw std::invalid_argument(std::string{"field '"} + name +
                                    "' must be a number");
    }
    const double number = field.as<double>();
    if (!std::isfinite(number) || std::floor(number) != number ||
        number < static_cast<double>(minimum) ||
        number > static_cast<double>(maximum)) {
        throw std::invalid_argument(
            std::string{"field '"} + name + "' must be an integer from " +
            std::to_string(minimum) + " to " + std::to_string(maximum));
    }
    return static_cast<Time>(number);
}

bool optional_boolean(const val& object, const char* name,
                      bool default_value) {
    const val field = object[name];
    if (is_missing(field)) {
        return default_value;
    }
    if (js_type(field) != "boolean") {
        throw std::invalid_argument(std::string{"field '"} + name +
                                    "' must be true or false");
    }
    return field.as<bool>();
}

Policy policy_from_wire(std::string_view policy) {
    if (policy == "rm") {
        return Policy::RateMonotonic;
    }
    if (policy == "edf") {
        return Policy::EarliestDeadlineFirst;
    }
    if (policy == "fp") {
        return Policy::FixedPriority;
    }
    if (policy == "fcfs") {
        return Policy::FirstComeFirstServed;
    }
    throw std::invalid_argument("policy must be 'rm', 'edf', 'fp', or 'fcfs'");
}

std::string policy_to_wire(Policy policy) {
    switch (policy) {
    case Policy::RateMonotonic:
        return "rm";
    case Policy::EarliestDeadlineFirst:
        return "edf";
    case Policy::FixedPriority:
        return "fp";
    case Policy::FirstComeFirstServed:
        return "fcfs";
    }
    throw std::invalid_argument("unknown scheduling policy value");
}

std::string outcome_to_wire(AnalysisOutcome outcome) {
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

std::vector<Task> tasks_from_wire(const val& input, Policy policy,
                                  bool& priority_column_present) {
    const val values = require_property(input, "tasks");
    if (!val::global("Array").call<bool>("isArray", values)) {
        throw std::invalid_argument("field 'tasks' must be an array");
    }
    const auto length = values["length"].as<std::size_t>();
    if (length == 0) {
        throw std::invalid_argument("at least one task is required");
    }
    if (length > kMaximumTasks) {
        throw std::invalid_argument("browser analysis is limited to 32 tasks");
    }

    std::vector<Task> tasks;
    tasks.reserve(length);
    priority_column_present = true;
    std::set<std::string> names;
    std::set<int> priorities;
    for (std::size_t index = 0; index < length; ++index) {
        const val value = values[index];
        if (is_missing(value) || js_type(value) != "object" ||
            val::global("Array").call<bool>("isArray", value)) {
            throw std::invalid_argument("every task must be an object");
        }

        Task task;
        task.name = require_string(value, "name");
        if (task.name.empty()) {
            throw std::invalid_argument("task names must not be empty");
        }
        if (!names.insert(task.name).second) {
            throw std::invalid_argument("duplicate task name '" + task.name +
                                        "'");
        }
        task.execution_time =
            require_integer(value, "executionTime", 1);
        task.period = require_integer(value, "period", 1);
        task.relative_deadline =
            require_integer(value, "relativeDeadline", 1);
        task.release_offset = require_integer(value, "releaseOffset", 0);

        const val priority_value = value["fixedPriority"];
        if (is_missing(priority_value)) {
            priority_column_present = false;
            if (policy == Policy::FixedPriority) {
                throw std::invalid_argument(
                    "every task needs fixedPriority for the FP policy");
            }
            task.fixed_priority = static_cast<int>(index + 1);
        } else {
            const Time priority =
                require_integer(value, "fixedPriority", 1,
                                static_cast<Time>(std::numeric_limits<int>::max()));
            task.fixed_priority = static_cast<int>(priority);
        }
        if (policy == Policy::FixedPriority &&
            !priorities.insert(task.fixed_priority).second) {
            throw std::invalid_argument(
                "fixed priorities must be unique; duplicate priority " +
                std::to_string(task.fixed_priority));
        }
        tasks.push_back(std::move(task));
    }
    return tasks;
}

val test_result_to_wire(const TestResult& result) {
    val output = val::object();
    output.set("applicable", result.applicable);
    output.set("schedulable", result.schedulable);
    output.set("outcome", outcome_to_wire(result.outcome));
    output.set("utilization", result.utilization);
    output.set("bound", result.bound);
    output.set("explanation", result.explanation);
    return output;
}

const Task* find_task(const std::vector<Task>& tasks, const std::string& name) {
    const auto task =
        std::find_if(tasks.begin(), tasks.end(), [&](const Task& candidate) {
            return candidate.name == name;
        });
    return task == tasks.end() ? nullptr : &*task;
}

bool response_time_available(const ResponseTimeResult& result) {
    return result.status == ResponseTimeStatus::Schedulable ||
           result.status == ResponseTimeStatus::DeadlineExceeded;
}

val response_time_to_wire(const ResponseTimeResult& result,
                          const std::vector<Task>& tasks) {
    val output = val::object();
    output.set("taskName", result.task_name);
    output.set("converged", result.converged);
    output.set("schedulable", result.schedulable);
    output.set("iterations", js_number(result.iterations));
    output.set("status", to_string(result.status));

    const Task* task = find_task(tasks, result.task_name);
    output.set("deadline", task ? js_number(task->relative_deadline) : 0.0);
    if (response_time_available(result)) {
        output.set("responseTime", js_number(result.response_time));
        output.set("slack",
                   task ? val(js_number(task->relative_deadline -
                                        result.response_time))
                        : null_value());
    } else {
        output.set("responseTime", null_value());
        output.set("slack", null_value());
    }
    return output;
}

val analysis_to_wire(const TaskSetAnalysis& analysis,
                     const std::vector<Task>& tasks) {
    val output = val::object();
    output.set("outcome", outcome_to_wire(analysis.outcome));
    output.set("method", "analytical");
    output.set("utilization", analysis.utilization);
    output.set("explanation", analysis.explanation);

    val assumptions = val::array();
    for (const std::string& assumption : analysis.assumptions) {
        push(assumptions, val(assumption));
    }
    output.set("assumptions", assumptions);

    val tests = val::object();
    tests.set("rm", test_result_to_wire(analysis.rm_utilization));
    tests.set("edf", test_result_to_wire(analysis.edf_utilization));
    output.set("tests", tests);

    val per_task = val::array();
    for (const ResponseTimeResult& result : analysis.response_times) {
        push(per_task, response_time_to_wire(result, tasks));
    }
    output.set("perTask", per_task);
    return output;
}

val headroom_to_wire(const WcetHeadroomResult& headroom) {
    val output = val::object();
    output.set("applicable", headroom.applicable);
    output.set("baselineOutcome", outcome_to_wire(headroom.baseline_outcome));
    output.set("explanation", headroom.explanation);

    val per_task = val::array();
    for (const TaskHeadroom& result : headroom.task_headroom) {
        val item = val::object();
        item.set("taskName", result.task_name);
        item.set("baselineExecutionTime",
                 js_number(result.baseline_execution_time));
        item.set("maximumProvenExecutionTime",
                 js_number(result.maximum_proven_execution_time));
        item.set("proofHeadroom", js_number(result.proof_headroom));
        item.set("boundaryFound", result.boundary_found);
        item.set("firstUnprovenExecutionTime",
                 result.boundary_found
                     ? val(js_number(result.first_unproven_execution_time))
                     : null_value());
        item.set("firstUnprovenOutcome",
                 result.boundary_found
                     ? val(outcome_to_wire(result.first_unproven_outcome))
                     : null_value());
        item.set("limitingTaskName",
                 result.limiting_task_name.empty()
                     ? null_value()
                     : val(result.limiting_task_name));
        item.set("limitingResponseTime",
                 result.limiting_response_time_available
                     ? val(js_number(result.limiting_response_time))
                     : null_value());
        item.set("limitingResponseTimeStatus",
                 result.limiting_response_time_available
                     ? val(to_string(result.limiting_response_time_status))
                     : null_value());
        item.set("explanation", result.explanation);
        push(per_task, item);
    }
    output.set("perTask", per_task);
    return output;
}

val task_statistics_to_wire(const std::string& task_name,
                            const TaskStatistics& statistics) {
    val output = val::object();
    output.set("taskName", task_name);
    output.set("releases", js_number(statistics.releases));
    output.set("completions", js_number(statistics.completions));
    output.set("deadlineMisses", js_number(statistics.deadline_misses));
    if (statistics.completions == 0) {
        output.set("averageResponseTime", null_value());
        output.set("worstResponseTime", null_value());
        output.set("maximumLateness", null_value());
    } else {
        output.set("averageResponseTime", statistics.average_response_time);
        output.set("worstResponseTime",
                   js_number(statistics.worst_response_time));
        output.set("maximumLateness", js_number(statistics.maximum_lateness));
    }
    output.set("pendingJobs", js_number(statistics.pending_jobs));
    output.set("oldestPendingAge", js_number(statistics.oldest_pending_age));
    output.set("maximumPendingTardiness",
               js_number(statistics.maximum_pending_tardiness));
    return output;
}

val simulation_to_wire(const SimulationResult& simulation,
                       bool include_events) {
    val output = val::object();
    output.set("horizon", js_number(simulation.horizon));
    output.set("simulatedUntil", js_number(simulation.simulated_until));
    output.set("traceLevel", "compact");
    output.set("terminationReason", to_string(simulation.termination_reason));
    output.set("truncated", simulation.truncated);

    const bool has_completion =
        std::any_of(simulation.per_task.begin(), simulation.per_task.end(),
                    [](const auto& entry) {
                        return entry.second.completions != 0;
                    });

    val metrics = val::object();
    metrics.set("cpuUtilization", simulation.cpu_utilization);
    metrics.set("preemptions", js_number(simulation.preemptions));
    metrics.set("contextSwitches", js_number(simulation.context_switches));
    metrics.set("deadlineMisses", js_number(simulation.deadline_misses));
    metrics.set("maximumLateness",
                has_completion ? val(js_number(simulation.maximum_lateness))
                               : null_value());
    metrics.set("pendingJobs", js_number(simulation.pending_jobs));
    metrics.set("oldestPendingAge", js_number(simulation.oldest_pending_age));
    metrics.set("maximumPendingTardiness",
                js_number(simulation.maximum_pending_tardiness));
    output.set("metrics", metrics);

    val per_task = val::array();
    for (const auto& [name, statistics] : simulation.per_task) {
        push(per_task, task_statistics_to_wire(name, statistics));
    }
    output.set("perTask", per_task);

    std::size_t emitted = 0;
    val slices = val::array();
    for (const RunSlice& slice : simulation.run_slices) {
        if (emitted == kMaximumOutputs) {
            break;
        }
        val item = val::object();
        item.set("start", js_number(slice.start));
        item.set("end", js_number(slice.end));
        item.set("taskName", slice.task_name);
        item.set("jobNumber", js_number(slice.job_number));
        push(slices, item);
        ++emitted;
    }
    output.set("slices", slices);

    val events = val::array();
    if (include_events) {
        for (const TraceEvent& event : simulation.trace) {
            if (emitted == kMaximumOutputs) {
                break;
            }
            val item = val::object();
            item.set("time", js_number(event.time));
            item.set("type", to_string(event.type));
            item.set("taskName", event.task_name);
            item.set("jobNumber", js_number(event.job_number));
            item.set("releaseTime", js_number(event.release_time));
            item.set("absoluteDeadline", js_number(event.absolute_deadline));
            item.set("remainingTime", js_number(event.remaining_time));
            item.set("detail", event.detail);
            push(events, item);
            ++emitted;
        }
    }
    output.set("events", events);
    output.set("outputTruncated",
               simulation.run_slices.size() +
                       (include_events ? simulation.trace.size() : 0) >
                   kMaximumOutputs);
    return output;
}

val inversion_mode_to_wire(const InversionResult& result) {
    val output = val::object();
    output.set("priorityInheritance", result.priority_inheritance);
    output.set("highTaskBlockingTime",
               js_number(result.high_task_blocking_time));
    val timeline = val::array();
    for (const InversionSlice& slice : result.timeline) {
        val item = val::object();
        item.set("start", js_number(slice.start));
        item.set("end", js_number(slice.end));
        item.set("actor", slice.actor);
        item.set("state", slice.state);
        push(timeline, item);
    }
    output.set("timeline", timeline);
    return output;
}

val priority_inversion_to_wire() {
    const InversionResult without_inheritance =
        run_priority_inversion_demo(false);
    const InversionResult with_inheritance = run_priority_inversion_demo(true);

    val output = val::object();
    output.set("withoutInheritance",
               inversion_mode_to_wire(without_inheritance));
    output.set("withInheritance", inversion_mode_to_wire(with_inheritance));
    output.set("blockingReduction",
               js_number(without_inheritance.high_task_blocking_time -
                         with_inheritance.high_task_blocking_time));
    return output;
}

val error_envelope(const char* code, const std::string& message,
                   bool recoverable) {
    val error = val::object();
    error.set("code", code);
    error.set("message", message);
    error.set("recoverable", recoverable);

    val envelope = val::object();
    envelope.set("ok", false);
    envelope.set("error", error);
    return envelope;
}

val run_deadline_lab(const val& input) {
    try {
        if (is_missing(input) || js_type(input) != "object" ||
            val::global("Array").call<bool>("isArray", input)) {
            throw std::invalid_argument("the engine request must be an object");
        }

        const std::string policy_name = require_string(input, "policy");
        const Policy policy = policy_from_wire(policy_name);
        bool priority_column_present = false;
        const std::vector<Task> tasks =
            tasks_from_wire(input, policy, priority_column_present);
        const Time horizon =
            require_integer(input, "horizon", 1, kMaximumHorizon);
        const bool include_events =
            optional_boolean(input, "includeEvents", true);
        const bool stop_on_first_miss =
            optional_boolean(input, "stopOnFirstMiss", false);

        const TaskSetAnalysis analysis = analyze_task_set(tasks, policy);
        const WcetHeadroomResult headroom =
            analyze_wcet_headroom(tasks, policy);

        SimulationOptions simulation_options;
        simulation_options.horizon = horizon;
        simulation_options.trace_level = TraceLevel::Compact;
        simulation_options.maximum_trace_events = kMaximumOutputs;
        simulation_options.stop_on_first_miss = stop_on_first_miss;
        const SimulationResult simulation =
            simulate(tasks, policy, simulation_options);

        detail::AnalysisReportDocument report;
        report.priority_column_present = priority_column_present;
        report.input_tasks = tasks;
        report.analysis = analysis;
        report.wcet_headroom = headroom;
        report.simulation = simulation;
        detail::ReportSerializationOptions report_options;
        report_options.source_label = "DeadlineLab Studio";
        const std::string report_json =
            detail::serialize_report_json(report, {}, report_options);

        val result = val::object();
        result.set("protocolVersion", "1.0");
        result.set("engineVersion", DEADLINELAB_VERSION);
        result.set("policy", policy_to_wire(policy));
        result.set("reportJson", report_json);
        result.set("analysis", analysis_to_wire(analysis, tasks));
        result.set("headroom", headroom_to_wire(headroom));
        result.set("simulation",
                   simulation_to_wire(simulation, include_events));
        result.set("priorityInversion", priority_inversion_to_wire());

        val envelope = val::object();
        envelope.set("ok", true);
        envelope.set("result", result);
        return envelope;
    } catch (const std::invalid_argument& error) {
        return error_envelope("VALIDATION_ERROR", error.what(), true);
    } catch (const std::exception& error) {
        return error_envelope("ENGINE_ERROR", error.what(), true);
    } catch (...) {
        return error_envelope("ENGINE_ERROR",
                              "the engine failed with an unknown error", false);
    }
}

std::string engine_version() { return DEADLINELAB_VERSION; }

} // namespace
} // namespace deadlinelab::wasm

EMSCRIPTEN_BINDINGS(deadlinelab_module) {
    emscripten::function("runDeadlineLab",
                         &deadlinelab::wasm::run_deadline_lab);
    emscripten::function("getDeadlineLabVersion",
                         &deadlinelab::wasm::engine_version);
}
