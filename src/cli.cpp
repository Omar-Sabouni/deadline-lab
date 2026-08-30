#include "analysis_report.hpp"
#include "task_csv_internal.hpp"
#include "text_encoding.hpp"

#include "deadlinelab/analysis.hpp"
#include "deadlinelab/io.hpp"
#include "deadlinelab/scheduler.hpp"
#include "deadlinelab/types.hpp"

#include <charconv>
#include <cwchar>
#include <exception>
#include <filesystem>
#include <iostream>
#include <locale>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifndef DEADLINELAB_VERSION
#define DEADLINELAB_VERSION "unknown"
#endif

namespace {

struct LegacyCliOptions {
    std::optional<std::filesystem::path> input;
    deadlinelab::Policy policy{deadlinelab::Policy::RateMonotonic};
    std::optional<deadlinelab::Time> horizon;
    std::filesystem::path trace{"schedule_trace.csv"};
    std::filesystem::path summary{"summary.json"};
    deadlinelab::TraceCsvMode trace_mode{
        deadlinelab::TraceCsvMode::SpreadsheetSafe};
    bool help{};
};

struct AnalyzeOptions {
    std::optional<std::filesystem::path> input;
    deadlinelab::Policy policy{deadlinelab::Policy::RateMonotonic};
    std::optional<deadlinelab::Time> horizon;
    std::optional<std::filesystem::path> trace;
    std::optional<std::filesystem::path> report;
    deadlinelab::TraceCsvMode trace_mode{
        deadlinelab::TraceCsvMode::SpreadsheetSafe};
    bool include_absolute_paths{};
    bool help{};
};

void print_main_usage(std::ostream& output, std::string_view program) {
    const auto safe_program = deadlinelab::detail::escape_terminal_text(program);
    output << "DeadlineLab deterministic periodic-task scheduler and analyzer\n\n"
           << "Usage:\n  " << safe_program << " --help\n  " << safe_program
           << " --version\n\n"
           << "Analysis:\n  " << safe_program
           << " analyze --input TASKS.csv --policy RM|EDF|FP|FCFS"
              " [--horizon T] [--trace TRACE.csv] [--report REPORT.json]\n\n"
           << "Legacy simulation:\n  " << safe_program
           << " --input TASKS.csv --policy RM|EDF|FP|FCFS --horizon T"
              " [--trace TRACE.csv] [--summary SUMMARY.json]\n\n"
           << "Use '" << safe_program
           << " analyze --help' for analysis options.\n";
}

void print_simulation_usage(std::ostream& output, std::string_view program) {
    const auto safe_program = deadlinelab::detail::escape_terminal_text(program);
    output << "DeadlineLab deterministic periodic-task scheduler\n\n"
           << "Usage:\n  " << safe_program
           << " --input TASKS.csv --policy RM|EDF|FP|FCFS --horizon T"
              " [--trace TRACE.csv] [--summary SUMMARY.json]\n\n"
           << "Options:\n"
           << "  --input PATH     Task-set CSV (required)\n"
           << "  --policy NAME    RM, EDF, FP, or FCFS (default: RM)\n"
           << "  --horizon T      Positive integer simulation horizon (required)\n"
           << "  --trace PATH     Trace CSV output (default: schedule_trace.csv)\n"
           << "  --raw-trace      Disable spreadsheet-formula neutralization\n"
           << "  --summary PATH   Summary JSON output (default: summary.json)\n"
           << "  -h, --help       Show this help\n";
}

void print_analyze_usage(std::ostream& output, std::string_view program) {
    const auto safe_program = deadlinelab::detail::escape_terminal_text(program);
    output << "DeadlineLab applicability-aware schedulability analysis\n\n"
           << "Usage:\n  " << safe_program
           << " analyze --input TASKS.csv --policy RM|EDF|FP|FCFS"
              " [--horizon T] [--trace TRACE.csv] [--report REPORT.json]\n\n"
           << "Options:\n"
           << "  --input PATH     Task-set CSV (required)\n"
           << "  --policy NAME    RM, EDF, FP, or FCFS (default: RM)\n"
           << "  --horizon T      Also run a finite simulation for T time units\n"
           << "  --trace PATH     Write simulation events; requires --horizon\n"
           << "  --raw-trace      Disable spreadsheet-formula neutralization\n"
           << "  --report PATH    Write a versioned, self-contained JSON report\n"
           << "  --include-absolute-paths\n"
           << "                   Include local absolute paths in the report\n"
           << "  -h, --help       Show this help\n\n"
           << "Exit status: 0 schedulable, 1 proven failure or observed miss,\n"
           << "             2 usage/runtime error, 3 inconclusive/not applicable.\n";
}

deadlinelab::Time parse_horizon(const std::string& text) {
    deadlinelab::Time value{};
    const char* begin = text.data();
    const char* end = begin + text.size();
    const auto parsed = std::from_chars(begin, end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end || value <= 0) {
        throw std::invalid_argument("--horizon must be a positive integer");
    }
    return value;
}

std::string next_value(int argc, char** argv, int& index,
                       const std::string& option) {
    if (index + 1 >= argc) {
        throw std::invalid_argument("missing value after " + option);
    }
    return argv[++index];
}

LegacyCliOptions parse_simulation_arguments(int argc, char** argv) {
    LegacyCliOptions options;
    for (int index = 1; index < argc; ++index) {
        const std::string argument = argv[index];
        if (argument == "-h" || argument == "--help") {
            options.help = true;
        } else if (argument == "--input") {
            options.input = next_value(argc, argv, index, argument);
        } else if (argument == "--policy") {
            options.policy = deadlinelab::parse_policy(
                next_value(argc, argv, index, argument));
        } else if (argument == "--horizon") {
            options.horizon =
                parse_horizon(next_value(argc, argv, index, argument));
        } else if (argument == "--trace") {
            options.trace = next_value(argc, argv, index, argument);
        } else if (argument == "--summary") {
            options.summary = next_value(argc, argv, index, argument);
        } else if (argument == "--raw-trace") {
            options.trace_mode = deadlinelab::TraceCsvMode::RawMachine;
        } else {
            throw std::invalid_argument("unknown argument '" + argument + "'");
        }
    }
    return options;
}

AnalyzeOptions parse_analyze_arguments(int argc, char** argv) {
    AnalyzeOptions options;
    for (int index = 2; index < argc; ++index) {
        const std::string argument = argv[index];
        if (argument == "-h" || argument == "--help") {
            options.help = true;
        } else if (argument == "--input") {
            options.input = next_value(argc, argv, index, argument);
        } else if (argument == "--policy") {
            options.policy = deadlinelab::parse_policy(
                next_value(argc, argv, index, argument));
        } else if (argument == "--horizon") {
            options.horizon =
                parse_horizon(next_value(argc, argv, index, argument));
        } else if (argument == "--trace") {
            options.trace = next_value(argc, argv, index, argument);
        } else if (argument == "--report") {
            options.report = next_value(argc, argv, index, argument);
        } else if (argument == "--raw-trace") {
            options.trace_mode = deadlinelab::TraceCsvMode::RawMachine;
        } else if (argument == "--include-absolute-paths") {
            options.include_absolute_paths = true;
        } else {
            throw std::invalid_argument("unknown analyze argument '" + argument +
                                        "'");
        }
    }
    return options;
}

void require_utf8_path(const std::filesystem::path& path, std::string_view label) {
    const auto encoded = path.u8string();
    const std::string bytes(reinterpret_cast<const char*>(encoded.data()),
                            encoded.size());
    if (!deadlinelab::detail::is_valid_utf8(bytes)) {
        throw std::invalid_argument(std::string(label) +
                                    " path must be valid UTF-8");
    }
}

std::filesystem::path resolve_path_components(
    const std::filesystem::path& path,
    const std::filesystem::path& requested,
    std::set<std::filesystem::path>& resolving_symlinks,
    int& symlink_depth) {
    std::filesystem::path current = path.root_path();
    constexpr int maximum_symlink_depth = 40;

    for (const auto& component : path.relative_path()) {
        if (component == ".") {
            continue;
        }
        if (component == "..") {
            current = current.parent_path();
            continue;
        }

        const auto candidate = current / component;
        std::error_code error;
        const auto status = std::filesystem::symlink_status(candidate, error);
        if (error || !std::filesystem::is_symlink(status)) {
            current = candidate;
            continue;
        }

        const auto symlink_path = candidate.lexically_normal();
        const auto [position, inserted] = resolving_symlinks.insert(symlink_path);
        if (!inserted) {
            throw std::invalid_argument(
                "symbolic-link cycle while resolving path '" +
                requested.string() + "'");
        }
        if (symlink_depth >= maximum_symlink_depth) {
            throw std::invalid_argument(
                "too many symbolic links while resolving path '" +
                requested.string() + "'");
        }
        ++symlink_depth;

        error.clear();
        const auto target = std::filesystem::read_symlink(candidate, error);
        if (error) {
            throw std::invalid_argument("cannot resolve symbolic-link path '" +
                                        requested.string() + "': " +
                                        error.message());
        }
        const auto target_path = target.is_absolute()
                                     ? target
                                     : candidate.parent_path() / target;
        current = resolve_path_components(target_path, requested,
                                          resolving_symlinks, symlink_depth);
        resolving_symlinks.erase(position);
    }

    return current;
}

std::filesystem::path resolved_path(const std::filesystem::path& path) {
    std::error_code error;
    auto absolute = path;
    if (!absolute.is_absolute()) {
        const auto working_directory = std::filesystem::current_path(error);
        if (!error) {
            absolute = working_directory / path;
        } else {
            error.clear();
            absolute = std::filesystem::absolute(path, error);
            if (error) {
                absolute = path;
            }
        }
    }
    std::set<std::filesystem::path> resolving_symlinks;
    int symlink_depth = 0;
    return resolve_path_components(absolute, path, resolving_symlinks,
                                   symlink_depth);
}

bool resolved_paths_equal(const std::filesystem::path& first,
                          const std::filesystem::path& second) {
#if defined(_WIN32)
    return ::_wcsicmp(first.c_str(), second.c_str()) == 0;
#else
    return first == second;
#endif
}

void reject_alias(const std::filesystem::path& first,
                  std::string_view first_label,
                  const std::filesystem::path& second,
                  std::string_view second_label) {
    std::error_code error;
    const bool equivalent = std::filesystem::equivalent(first, second, error);
    const auto resolved_first = resolved_path(first);
    const auto resolved_second = resolved_path(second);
    if ((!error && equivalent) ||
        resolved_paths_equal(resolved_first, resolved_second)) {
        throw std::invalid_argument(std::string(first_label) + " path '" +
                                    first.string() + "' aliases " +
                                    std::string(second_label) + " path");
    }
}

void validate_simulation_paths(const LegacyCliOptions& options) {
    require_utf8_path(*options.input, "input");
    require_utf8_path(options.trace, "trace");
    require_utf8_path(options.summary, "summary");
    reject_alias(*options.input, "input", options.trace, "trace");
    reject_alias(*options.input, "input", options.summary, "summary");
    reject_alias(options.trace, "trace", options.summary, "summary");
}

void validate_analyze_paths(const AnalyzeOptions& options) {
    require_utf8_path(*options.input, "input");
    if (options.trace) {
        require_utf8_path(*options.trace, "trace");
        reject_alias(*options.input, "input", *options.trace, "trace");
    }
    if (options.report) {
        require_utf8_path(*options.report, "report");
        reject_alias(*options.input, "input", *options.report, "report");
    }
    if (options.trace && options.report) {
        reject_alias(*options.trace, "trace", *options.report, "report");
    }
}

void require_fixed_priority_column(
    deadlinelab::Policy policy,
    const deadlinelab::detail::ParsedTaskCsv& input) {
    if (policy == deadlinelab::Policy::FixedPriority &&
        !input.priority_column_present) {
        throw std::invalid_argument(
            "FP requires a priority column with one unique integer per task");
    }
    if (policy == deadlinelab::Policy::FixedPriority) {
        std::set<int> priorities;
        for (const auto& task : input.tasks) {
            if (!priorities.insert(task.fixed_priority).second) {
                throw std::invalid_argument(
                    "FP requires unique priorities; duplicate priority " +
                    std::to_string(task.fixed_priority));
            }
        }
    }
}

std::string safe_path(const std::filesystem::path& path) {
    return deadlinelab::detail::escape_terminal_text(
        deadlinelab::detail::path_utf8(path));
}

int run_simulation(const LegacyCliOptions& options) {
    validate_simulation_paths(options);
    const auto input = deadlinelab::detail::read_task_csv_for_cli(*options.input);
    require_fixed_priority_column(options.policy, input);
    const auto result =
        deadlinelab::simulate(input.tasks, options.policy, *options.horizon);

    // Serialize every requested artifact before touching either destination.
    // Invalid aggregates therefore cannot truncate a previously valid file.
    const std::string trace =
        deadlinelab::serialize_trace_csv(result, options.trace_mode);
    const std::string summary = deadlinelab::serialize_summary_json(result);
    deadlinelab::detail::write_text_file_atomically(options.trace, trace,
                                                    "trace CSV");
    deadlinelab::detail::write_text_file_atomically(options.summary, summary,
                                                    "summary JSON");

    std::cout << "Policy: " << deadlinelab::to_string(result.policy) << '\n'
              << "Horizon: " << result.horizon << '\n'
              << "CPU utilization: " << result.cpu_utilization << '\n'
              << "Deadline misses: " << result.deadline_misses << '\n'
              << "Preemptions: " << result.preemptions << '\n'
              << "Context switches: " << result.context_switches << '\n'
              << "Trace: " << safe_path(options.trace) << '\n'
              << "Summary: " << safe_path(options.summary) << '\n';
    return result.deadline_misses == 0 ? 0 : 1;
}

int semantic_exit_status(const deadlinelab::detail::AnalysisReportDocument& report) {
    if (report.simulation && report.simulation->deadline_misses != 0) {
        return 1;
    }
    switch (report.analysis.outcome) {
    case deadlinelab::AnalysisOutcome::Schedulable:
        return 0;
    case deadlinelab::AnalysisOutcome::Unschedulable:
        return 1;
    case deadlinelab::AnalysisOutcome::Inconclusive:
    case deadlinelab::AnalysisOutcome::NotApplicable:
        return 3;
    }
    throw std::logic_error("unknown analysis outcome");
}

int run_analysis(const AnalyzeOptions& options) {
    validate_analyze_paths(options);
    const auto input = deadlinelab::detail::read_task_csv_for_cli(*options.input);
    require_fixed_priority_column(options.policy, input);

    deadlinelab::detail::AnalysisReportDocument document;
    document.input_path = *options.input;
    document.priority_column_present = input.priority_column_present;
    document.input_tasks = input.tasks;
    document.analysis = deadlinelab::analyze_task_set(input.tasks, options.policy);
    document.wcet_headroom =
        deadlinelab::analyze_wcet_headroom(input.tasks, options.policy);

    if (options.horizon) {
        deadlinelab::SimulationOptions simulation_options;
        simulation_options.horizon = *options.horizon;
        simulation_options.trace_level = options.trace
                                             ? deadlinelab::TraceLevel::Full
                                             : deadlinelab::TraceLevel::MetricsOnly;
        document.simulation = deadlinelab::simulate(
            input.tasks, options.policy, simulation_options);
    }

    std::optional<std::string> serialized_trace;
    if (options.trace) {
        document.trace_path = options.trace;
        serialized_trace = deadlinelab::serialize_trace_csv(
            *document.simulation, options.trace_mode);
    }

    deadlinelab::detail::ReportSerializationOptions report_options;
    report_options.include_absolute_paths = options.include_absolute_paths;
    std::optional<std::string> serialized_report;
    if (options.report) {
        serialized_report = deadlinelab::detail::serialize_report_json(
            document, *options.report, report_options);
    }

    if (options.trace) {
        deadlinelab::detail::write_text_file_atomically(
            *options.trace, *serialized_trace, "trace CSV");
    }
    if (options.report) {
        deadlinelab::detail::write_text_file_atomically(
            *options.report, *serialized_report, "report JSON");
    }
    deadlinelab::detail::print_analysis_report(document, std::cout);
    if (options.trace) {
        std::cout << "Trace: " << safe_path(*options.trace) << '\n';
    }
    if (options.report) {
        std::cout << "Report: " << safe_path(*options.report) << '\n';
    }
    return semantic_exit_status(document);
}

} // namespace

int main(int argc, char** argv) {
    try {
        std::cout.imbue(std::locale::classic());
        std::cerr.imbue(std::locale::classic());
        const std::string_view program = argc > 0 ? argv[0] : "deadlinelab";
        if (argc == 1) {
            print_main_usage(std::cout, program);
            return 2;
        }

        const std::string_view command = argv[1];
        if (command == "-h" || command == "--help") {
            print_main_usage(std::cout, program);
            return 0;
        }
        if (command == "--version") {
            std::cout << "DeadlineLab " DEADLINELAB_VERSION "\n";
            return 0;
        }

        if (command == "analyze") {
            const AnalyzeOptions options = parse_analyze_arguments(argc, argv);
            if (options.help) {
                print_analyze_usage(std::cout, program);
                return 0;
            }
            if (!options.input) {
                throw std::invalid_argument(
                    "--input is required (use 'analyze --help' for usage)");
            }
            if (options.trace && !options.horizon) {
                throw std::invalid_argument("--trace requires --horizon");
            }
            if (options.trace_mode == deadlinelab::TraceCsvMode::RawMachine &&
                !options.trace) {
                throw std::invalid_argument("--raw-trace requires --trace");
            }
            if (options.include_absolute_paths && !options.report) {
                throw std::invalid_argument(
                    "--include-absolute-paths requires --report");
            }
            return run_analysis(options);
        }

        const LegacyCliOptions options = parse_simulation_arguments(argc, argv);
        if (options.help) {
            print_simulation_usage(std::cout, program);
            return 0;
        }
        if (!options.input) {
            throw std::invalid_argument("--input is required (use --help for usage)");
        }
        if (!options.horizon) {
            throw std::invalid_argument(
                "--horizon is required (use --help for usage)");
        }
        return run_simulation(options);
    } catch (const std::exception& error) {
        std::cerr << "deadline-lab: "
                  << deadlinelab::detail::escape_terminal_text(error.what())
                  << '\n';
        return 2;
    }
}
