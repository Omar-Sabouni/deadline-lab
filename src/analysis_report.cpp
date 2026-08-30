#include "analysis_report.hpp"

#include "deadlinelab/scheduler.hpp"
#include "text_encoding.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iomanip>
#include <locale>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#ifndef DEADLINELAB_VERSION
#define DEADLINELAB_VERSION "unknown"
#endif

#ifndef DEADLINELAB_BUILD_COMMIT
#define DEADLINELAB_BUILD_COMMIT "unknown"
#endif

namespace deadlinelab::detail {
namespace {

void require_utf8(std::string_view value, std::string_view field) {
    if (!is_valid_utf8(value)) {
        throw std::invalid_argument(std::string(field) +
                                    " must be valid UTF-8");
    }
}

void require_finite(double value, std::string_view field) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string(field) +
                                    " must be a finite number");
    }
}

void write_json_string(std::ostream& output, std::string_view value) {
    output << '"' << json_escape(value) << '"';
}

std::string absolute_path_label(const std::filesystem::path& path) {
    std::error_code error;
    const auto absolute = std::filesystem::absolute(path, error);
    return path_utf8(error ? path.lexically_normal()
                           : absolute.lexically_normal());
}

std::string portable_path_label(const std::filesystem::path& path) {
    if (path.empty()) {
        return {};
    }
    const auto filename = path.filename();
    return path_utf8(filename.empty() ? path.lexically_normal() : filename);
}

std::string report_path_label(const std::filesystem::path& path,
                              const ReportSerializationOptions& options) {
    return options.include_absolute_paths ? absolute_path_label(path)
                                          : portable_path_label(path);
}

std::string input_source_label(const AnalysisReportDocument& report,
                               const ReportSerializationOptions& options) {
    if (options.source_label) {
        return *options.source_label;
    }
    const std::string label = portable_path_label(report.input_path);
    return label.empty() ? "in_memory.csv" : label;
}

void validate_report(const AnalysisReportDocument& report,
                     const std::filesystem::path& report_path,
                     const ReportSerializationOptions& options) {
    require_utf8(input_source_label(report, options), "input source label");
    if (!report.input_path.empty()) {
        require_utf8(report_path_label(report.input_path, options),
                     "input path label");
    }
    if (!report_path.empty()) {
        require_utf8(report_path_label(report_path, options),
                     "report path label");
    }
    if (report.trace_path) {
        require_utf8(report_path_label(*report.trace_path, options),
                     "trace path label");
    }
    for (const Task& task : report.input_tasks) {
        require_utf8(task.name, "task name");
    }
    require_finite(report.analysis.utilization, "analysis utilization");
    require_utf8(report.analysis.explanation, "analysis explanation");
    for (const auto& assumption : report.analysis.assumptions) {
        require_utf8(assumption, "analysis assumption");
    }
    require_utf8(report.analysis.rm_utilization.explanation,
                 "RM test explanation");
    require_utf8(report.analysis.edf_utilization.explanation,
                 "EDF test explanation");
    for (const auto& response : report.analysis.response_times) {
        require_utf8(response.task_name, "response-time task name");
    }
    if (report.wcet_headroom) {
        require_utf8(report.wcet_headroom->explanation,
                     "WCET headroom explanation");
        for (const auto& item : report.wcet_headroom->task_headroom) {
            require_utf8(item.task_name, "WCET headroom task name");
            require_utf8(item.limiting_task_name,
                         "WCET headroom limiting task name");
            require_utf8(item.explanation, "WCET headroom task explanation");
        }
    }
    if (report.simulation) {
        require_finite(report.simulation->cpu_utilization,
                       "simulation CPU utilization");
        for (const auto& [name, statistics] : report.simulation->per_task) {
            require_utf8(name, "simulation task name");
            if (statistics.completions != 0) {
                require_finite(statistics.average_response_time,
                               "average response time");
            }
        }
        for (const auto& slice : report.simulation->run_slices) {
            require_utf8(slice.task_name, "run-slice task name");
        }
    }

    static_cast<void>(to_string(report.analysis.policy));
    static_cast<void>(to_string(report.analysis.outcome));
}

const TestResult* utilization_test_for(const TaskSetAnalysis& analysis) {
    switch (analysis.policy) {
    case Policy::RateMonotonic:
        return &analysis.rm_utilization;
    case Policy::EarliestDeadlineFirst:
        return &analysis.edf_utilization;
    case Policy::FirstComeFirstServed:
    case Policy::FixedPriority:
        return nullptr;
    }
    throw std::logic_error("unknown policy while selecting utilization test");
}

std::string utilization_test_name(Policy policy) {
    switch (policy) {
    case Policy::RateMonotonic:
        return "liu_layland";
    case Policy::EarliestDeadlineFirst:
        return "edf_implicit_deadline";
    case Policy::FirstComeFirstServed:
    case Policy::FixedPriority:
        throw std::logic_error("policy has no utilization test");
    }
    throw std::logic_error("unknown policy while naming utilization test");
}

std::string priority_interpretation(const AnalysisReportDocument& report) {
    switch (report.analysis.policy) {
    case Policy::RateMonotonic:
        return "derived_rate_monotonic";
    case Policy::FixedPriority:
        return "supplied_fixed_priority";
    case Policy::EarliestDeadlineFirst:
    case Policy::FirstComeFirstServed:
        return report.priority_column_present ? "supplied_but_ignored"
                                              : "not_supplied";
    }
    throw std::logic_error("unknown policy while describing priorities");
}

std::vector<Task> effective_tasks(const AnalysisReportDocument& report) {
    if (report.analysis.policy == Policy::RateMonotonic) {
        return assign_rate_monotonic_priorities(report.input_tasks);
    }
    return report.input_tasks;
}

const Task& find_task(const std::vector<Task>& tasks, const std::string& name) {
    const auto task = std::find_if(tasks.begin(), tasks.end(),
                                   [&](const Task& item) {
                                       return item.name == name;
                                   });
    if (task == tasks.end()) {
        throw std::logic_error("analysis result references unknown task '" +
                               name + "'");
    }
    return *task;
}

void write_input_tasks(std::ostream& output,
                       const AnalysisReportDocument& report) {
    output << "    \"tasks\": [\n";
    for (std::size_t index = 0; index < report.input_tasks.size(); ++index) {
        const Task& task = report.input_tasks[index];
        output << "      {\"name\": ";
        write_json_string(output, task.name);
        output << ", \"execution_time\": " << task.execution_time
               << ", \"period\": " << task.period
               << ", \"relative_deadline\": " << task.relative_deadline
               << ", \"release_offset\": " << task.release_offset
               << ", \"fixed_priority\": ";
        if (report.priority_column_present) {
            output << task.fixed_priority;
        } else {
            output << "null";
        }
        output << '}';
        if (index + 1 != report.input_tasks.size()) {
            output << ',';
        }
        output << '\n';
    }
    output << "    ]\n";
}

void write_utilization_test(std::ostream& output,
                            const AnalysisReportDocument& report) {
    const TestResult* test = utilization_test_for(report.analysis);
    output << "    \"utilization_test\": ";
    if (test == nullptr) {
        output << "null,\n";
        return;
    }
    require_finite(test->utilization, "utilization-test utilization");
    require_finite(test->bound, "utilization-test bound");
    output << "{\"kind\": ";
    write_json_string(output, utilization_test_name(report.analysis.policy));
    output << ", \"outcome\": ";
    write_json_string(output, to_string(test->outcome));
    output << ", \"utilization_approx\": " << test->utilization
           << ", \"bound_approx\": " << test->bound
           << ", \"explanation\": ";
    write_json_string(output, test->explanation);
    output << "},\n";
}

void write_response_times(std::ostream& output,
                          const AnalysisReportDocument& report) {
    const auto tasks = effective_tasks(report);
    output << "    \"response_time_analysis\": [\n";
    for (std::size_t index = 0;
         index < report.analysis.response_times.size(); ++index) {
        const auto& response = report.analysis.response_times[index];
        const Task& task = find_task(tasks, response.task_name);
        output << "      {\"task\": ";
        write_json_string(output, response.task_name);
        output << ", \"effective_priority\": " << task.fixed_priority
               << ", \"deadline\": " << task.relative_deadline
               << ", \"status\": ";
        write_json_string(output, to_string(response.status));
        output << ", \"response_time\": " << response.response_time
               << ", \"iterations\": " << response.iterations << '}';
        if (index + 1 != report.analysis.response_times.size()) {
            output << ',';
        }
        output << '\n';
    }
    output << "    ]\n";
}

void write_headroom(std::ostream& output,
                    const std::optional<WcetHeadroomResult>& headroom) {
    output << "    \"wcet_headroom\": ";
    if (!headroom) {
        output << "null\n";
        return;
    }
    output << "{\n      \"policy\": ";
    write_json_string(output, to_string(headroom->policy));
    output << ",\n      \"applicable\": "
           << (headroom->applicable ? "true" : "false")
           << ",\n      \"outcome\": ";
    write_json_string(output, to_string(headroom->outcome));
    output << ",\n      \"baseline_outcome\": ";
    write_json_string(output, to_string(headroom->baseline_outcome));
    output << ",\n      \"explanation\": ";
    write_json_string(output, headroom->explanation);
    output << ",\n      \"tasks\": [\n";
    for (std::size_t index = 0; index < headroom->task_headroom.size();
         ++index) {
        const auto& item = headroom->task_headroom[index];
        output << "        {\"task_name\": ";
        write_json_string(output, item.task_name);
        output << ", \"baseline_execution_time\": "
               << item.baseline_execution_time
               << ", \"maximum_proven_execution_time\": "
               << item.maximum_proven_execution_time
               << ", \"proof_headroom\": " << item.proof_headroom
               << ", \"boundary_found\": "
               << (item.boundary_found ? "true" : "false")
               << ", \"first_unproven_execution_time\": ";
        if (item.boundary_found) {
            output << item.first_unproven_execution_time;
        } else {
            output << "null";
        }
        output << ", \"first_unproven_outcome\": ";
        if (item.boundary_found) {
            write_json_string(output, to_string(item.first_unproven_outcome));
        } else {
            output << "null";
        }
        output << ", \"limiting_task\": ";
        if (item.limiting_task_name.empty()) {
            output << "null";
        } else {
            write_json_string(output, item.limiting_task_name);
        }
        output << ", \"limiting_response_time\": ";
        if (item.limiting_response_time_available) {
            output << item.limiting_response_time;
        } else {
            output << "null";
        }
        output << ", \"limiting_response_time_status\": ";
        if (item.limiting_response_time_available) {
            write_json_string(output,
                              to_string(item.limiting_response_time_status));
        } else {
            output << "null";
        }
        output << ", \"explanation\": ";
        write_json_string(output, item.explanation);
        output << '}';
        if (index + 1 != headroom->task_headroom.size()) {
            output << ',';
        }
        output << '\n';
    }
    output << "      ]\n    }\n";
}

bool has_any_completion(const SimulationResult& simulation) {
    return std::any_of(simulation.per_task.begin(), simulation.per_task.end(),
                       [](const auto& entry) {
                           return entry.second.completions != 0;
                       });
}

void write_run_slices(std::ostream& output,
                      const SimulationResult& simulation) {
    output << "    \"run_slices\": [\n";
    for (std::size_t index = 0; index < simulation.run_slices.size(); ++index) {
        const auto& slice = simulation.run_slices[index];
        output << "      {\"start\": " << slice.start << ", \"end\": "
               << slice.end << ", \"task_name\": ";
        write_json_string(output, slice.task_name);
        output << ", \"job_number\": " << slice.job_number << '}';
        if (index + 1 != simulation.run_slices.size()) {
            output << ',';
        }
        output << '\n';
    }
    output << "    ]\n";
}

void write_simulation(std::ostream& output,
                      const std::optional<SimulationResult>& simulation) {
    output << "  \"simulation\": ";
    if (!simulation) {
        output << "null,\n";
        return;
    }

    const bool any_completion = has_any_completion(*simulation);
    output << "{\n"
           << "    \"horizon\": " << simulation->horizon << ",\n"
           << "    \"simulated_until\": " << simulation->simulated_until
           << ",\n"
           << "    \"trace_level\": ";
    write_json_string(output, to_string(simulation->trace_level));
    output << ",\n    \"termination_reason\": ";
    write_json_string(output, to_string(simulation->termination_reason));
    output << ",\n    \"truncated\": "
           << (simulation->truncated ? "true" : "false")
           << ",\n    \"trace_event_count\": " << simulation->trace.size()
           << ",\n    \"cpu_utilization\": " << simulation->cpu_utilization
           << ",\n    \"preemptions\": " << simulation->preemptions
           << ",\n    \"context_switches\": " << simulation->context_switches
           << ",\n    \"deadline_misses\": " << simulation->deadline_misses
           << ",\n    \"maximum_lateness\": ";
    if (any_completion) {
        output << simulation->maximum_lateness;
    } else {
        output << "null";
    }
    output << ",\n    \"pending_jobs\": " << simulation->pending_jobs
           << ",\n    \"oldest_pending_age\": ";
    if (simulation->pending_jobs != 0) {
        output << simulation->oldest_pending_age;
    } else {
        output << "null";
    }
    output << ",\n    \"maximum_pending_tardiness\": ";
    if (simulation->pending_jobs != 0) {
        output << simulation->maximum_pending_tardiness;
    } else {
        output << "null";
    }
    output << ",\n    \"tasks\": {\n";

    std::size_t emitted = 0;
    for (const auto& [name, statistics] : simulation->per_task) {
        output << "      ";
        write_json_string(output, name);
        output << ": {\"releases\": " << statistics.releases
               << ", \"completions\": " << statistics.completions
               << ", \"deadline_misses\": " << statistics.deadline_misses
               << ", \"average_response_time\": ";
        if (statistics.completions != 0) {
            output << statistics.average_response_time;
        } else {
            output << "null";
        }
        output << ", \"worst_response_time\": ";
        if (statistics.completions != 0) {
            output << statistics.worst_response_time;
        } else {
            output << "null";
        }
        output << ", \"maximum_lateness\": ";
        if (statistics.completions != 0) {
            output << statistics.maximum_lateness;
        } else {
            output << "null";
        }
        output << ", \"pending_jobs\": " << statistics.pending_jobs
               << ", \"oldest_pending_age\": ";
        if (statistics.pending_jobs != 0) {
            output << statistics.oldest_pending_age;
        } else {
            output << "null";
        }
        output << ", \"maximum_pending_tardiness\": ";
        if (statistics.pending_jobs != 0) {
            output << statistics.maximum_pending_tardiness;
        } else {
            output << "null";
        }
        output << '}';
        if (++emitted != simulation->per_task.size()) {
            output << ',';
        }
        output << '\n';
    }
    output << "    },\n";
    write_run_slices(output, *simulation);
    output << "  },\n";
}

void write_tool_metadata(std::ostream& output) {
    output << "  \"tool_version\": \"" DEADLINELAB_VERSION "\",\n"
           << "  \"engine_version\": \"" DEADLINELAB_VERSION "\",\n"
           << "  \"build_commit\": ";
    const std::string_view commit = DEADLINELAB_BUILD_COMMIT;
    if (commit.empty() || commit == "unknown") {
        output << "null,\n";
    } else {
        write_json_string(output, commit);
        output << ",\n";
    }
}

} // namespace

void print_analysis_report(const AnalysisReportDocument& report,
                           std::ostream& output) {
    output.imbue(std::locale::classic());
    output << std::setprecision(10)
           << "Policy: " << to_string(report.analysis.policy) << '\n'
           << "Priority interpretation: " << priority_interpretation(report)
           << '\n'
           << "Nominal utilization (approx): " << report.analysis.utilization
           << '\n'
           << "Analysis: " << to_string(report.analysis.outcome) << '\n'
           << escape_terminal_text(report.analysis.explanation) << '\n';

    if (const TestResult* test = utilization_test_for(report.analysis)) {
        output << "Utilization test: " << to_string(test->outcome) << " - "
               << escape_terminal_text(test->explanation) << '\n';
    }

    if (!report.analysis.response_times.empty()) {
        const auto tasks = effective_tasks(report);
        std::size_t task_width = 4;
        std::vector<std::string> safe_names;
        safe_names.reserve(report.analysis.response_times.size());
        for (const auto& response : report.analysis.response_times) {
            safe_names.push_back(escape_terminal_text(response.task_name));
            task_width = std::max(task_width, safe_names.back().size());
        }
        output << "Response-time analysis:\n  " << std::left
               << std::setw(static_cast<int>(task_width)) << "Task"
               << "  Priority  Response  Deadline  Status\n";
        for (std::size_t index = 0;
             index < report.analysis.response_times.size(); ++index) {
            const auto& response = report.analysis.response_times[index];
            const Task& task = find_task(tasks, response.task_name);
            output << "  " << std::left
                   << std::setw(static_cast<int>(task_width)) << safe_names[index]
                   << "  " << std::right << std::setw(8) << task.fixed_priority
                   << "  " << std::setw(8) << response.response_time << "  "
                   << std::setw(8) << task.relative_deadline << "  "
                   << to_string(response.status) << '\n';
        }
    }

    if (report.wcet_headroom) {
        output << "WCET proof headroom: "
               << to_string(report.wcet_headroom->outcome) << " - "
               << escape_terminal_text(report.wcet_headroom->explanation)
               << '\n';
        for (const auto& item : report.wcet_headroom->task_headroom) {
            output << "  " << escape_terminal_text(item.task_name) << ": C="
                   << item.baseline_execution_time << ", proven through C="
                   << item.maximum_proven_execution_time;
            if (item.boundary_found) {
                output << ", proof lost at C="
                       << item.first_unproven_execution_time;
            }
            output << '\n';
        }
    }

    if (report.simulation) {
        output << "Simulation horizon: " << report.simulation->horizon << '\n'
               << "Observed CPU utilization: "
               << report.simulation->cpu_utilization << '\n'
               << "Deadline misses: " << report.simulation->deadline_misses
               << '\n'
               << "Pending jobs at horizon: "
               << report.simulation->pending_jobs << '\n';
    }
}

std::string serialize_report_json(
    const AnalysisReportDocument& report,
    const std::filesystem::path& report_path,
    const ReportSerializationOptions& options) {
    validate_report(report, report_path, options);
    const std::string source_label = input_source_label(report, options);

    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << std::setprecision(17);
    output << "{\n  \"schema_version\": 2,\n";
    write_tool_metadata(output);
    output << "  \"policy\": ";
    write_json_string(output, to_string(report.analysis.policy));
    output << ",\n  \"input\": {\n    \"path\": ";
    if (report.input_path.empty()) {
        output << "null";
    } else {
        write_json_string(output,
                          report_path_label(report.input_path, options));
    }
    output << ",\n    \"source_label\": ";
    write_json_string(output, source_label);
    output << ",\n    \"provenance\": {\"kind\": ";
    write_json_string(output,
                      report.input_path.empty() ? "in_memory" : "file");
    output << ", \"source_label\": ";
    write_json_string(output, source_label);
    output << "}";
    output << ",\n    \"absolute_paths_included\": "
           << (options.include_absolute_paths ? "true" : "false")
           << ",\n    \"priority_column_present\": "
           << (report.priority_column_present ? "true" : "false")
           << ",\n    \"priority_interpretation\": ";
    write_json_string(output, priority_interpretation(report));
    output << ",\n    \"nominal_utilization_approx\": "
           << report.analysis.utilization << ",\n";
    write_input_tasks(output, report);
    output << "  },\n  \"analysis\": {\n    \"outcome\": ";
    write_json_string(output, to_string(report.analysis.outcome));
    output << ",\n    \"explanation\": ";
    write_json_string(output, report.analysis.explanation);
    output << ",\n    \"assumptions\": [";
    for (std::size_t index = 0; index < report.analysis.assumptions.size();
         ++index) {
        if (index != 0) {
            output << ", ";
        }
        write_json_string(output, report.analysis.assumptions[index]);
    }
    output << "],\n";
    write_utilization_test(output, report);
    write_response_times(output, report);
    output << ",\n";
    write_headroom(output, report.wcet_headroom);
    output << "  },\n";
    write_simulation(output, report.simulation);
    output << "  \"artifacts\": {\"report\": ";
    if (report_path.empty()) {
        output << "null";
    } else {
        write_json_string(output, report_path_label(report_path, options));
    }
    output << ", \"trace\": ";
    if (report.trace_path) {
        write_json_string(output,
                          report_path_label(*report.trace_path, options));
    } else {
        output << "null";
    }
    output << "}\n}\n";
    return output.str();
}

void write_analysis_report_json(const AnalysisReportDocument& report,
                                const std::filesystem::path& path,
                                const ReportSerializationOptions& options) {
    if (path.empty()) {
        throw std::invalid_argument("report path must not be empty");
    }
    const std::string serialized = serialize_report_json(report, path, options);
    write_text_file_atomically(path, serialized, "report JSON");
}

} // namespace deadlinelab::detail
