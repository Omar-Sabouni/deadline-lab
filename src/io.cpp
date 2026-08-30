#include "deadlinelab/io.hpp"

#include "task_csv_internal.hpp"
#include "text_encoding.hpp"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <limits>
#include <locale>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace deadlinelab {
namespace {

std::string trim(std::string value) {
    const auto first = std::find_if_not(value.begin(), value.end(),
                                        [](unsigned char character) {
                                            return std::isspace(character) != 0;
                                        });
    const auto last = std::find_if_not(value.rbegin(), value.rend(),
                                       [](unsigned char character) {
                                           return std::isspace(character) != 0;
                                       })
                          .base();
    if (first >= last) {
        return {};
    }
    return std::string(first, last);
}

std::string normalized_header(std::string value) {
    value = trim(std::move(value));
    value.erase(std::remove_if(value.begin(), value.end(),
                               [](unsigned char character) {
                                   return character == '_' || character == '-' ||
                                          std::isspace(character) != 0;
                               }),
                value.end());
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char character) {
                       return static_cast<char>(std::tolower(character));
                   });
    return value;
}

std::vector<std::string> parse_csv_row(const std::string& line,
                                       std::size_t line_number) {
    std::vector<std::string> fields;
    std::string field;
    bool quoted = false;
    bool after_quote = false;

    for (std::size_t index = 0; index < line.size(); ++index) {
        const char character = line[index];
        if (quoted) {
            if (character == '"') {
                if (index + 1 < line.size() && line[index + 1] == '"') {
                    field.push_back('"');
                    ++index;
                } else {
                    quoted = false;
                    after_quote = true;
                }
            } else {
                field.push_back(character);
            }
            continue;
        }

        if (after_quote) {
            if (character == ',') {
                fields.push_back(field);
                field.clear();
                after_quote = false;
            } else if (std::isspace(
                           static_cast<unsigned char>(character)) == 0) {
                throw std::runtime_error(
                    "CSV line " + std::to_string(line_number) +
                    ": unexpected character after closing quote");
            }
            continue;
        }

        if (character == ',') {
            fields.push_back(trim(field));
            field.clear();
        } else if (character == '"') {
            if (!trim(field).empty()) {
                throw std::runtime_error("CSV line " +
                                         std::to_string(line_number) +
                                         ": quote must begin a field");
            }
            field.clear();
            quoted = true;
        } else {
            field.push_back(character);
        }
    }

    if (quoted) {
        throw std::runtime_error("CSV line " + std::to_string(line_number) +
                                 ": unterminated quoted field");
    }
    fields.push_back(after_quote ? field : trim(field));
    return fields;
}

Time parse_time(const std::string& text, std::size_t line_number,
                std::string_view field_name) {
    if (text.empty()) {
        throw std::runtime_error("CSV line " + std::to_string(line_number) +
                                 ": empty " + std::string(field_name));
    }
    Time value{};
    const char* const begin = text.data();
    const char* const end = begin + text.size();
    const auto parsed = std::from_chars(begin, end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end) {
        throw std::runtime_error("CSV line " + std::to_string(line_number) +
                                 ": invalid integer " +
                                 std::string(field_name) + " '" + text + "'");
    }
    return value;
}

int parse_priority(const std::string& text, std::size_t line_number) {
    const Time value = parse_time(text, line_number, "fixed priority");
    if (value < std::numeric_limits<int>::min() ||
        value > std::numeric_limits<int>::max()) {
        throw std::runtime_error("CSV line " + std::to_string(line_number) +
                                 ": fixed priority is outside the int range");
    }
    return static_cast<int>(value);
}

std::string canonical_column(const std::string& raw) {
    const std::string name = normalized_header(raw);
    if (name == "name" || name == "task" || name == "taskname") {
        return "name";
    }
    if (name == "c" || name == "execution" || name == "executiontime" ||
        name == "wcet") {
        return "execution_time";
    }
    if (name == "t" || name == "period") {
        return "period";
    }
    if (name == "d" || name == "deadline" ||
        name == "relativedeadline") {
        return "relative_deadline";
    }
    if (name == "offset" || name == "releaseoffset" || name == "phase") {
        return "release_offset";
    }
    if (name == "priority" || name == "fixedpriority") {
        return "fixed_priority";
    }
    return {};
}

ParsedTaskCsv parse_task_csv_text_impl(std::string_view csv_text,
                                       bool priority_required) {
    if (!detail::is_valid_utf8(csv_text)) {
        throw std::runtime_error("task CSV input must be valid UTF-8");
    }

    std::istringstream input{std::string(csv_text)};
    input.imbue(std::locale::classic());
    std::map<std::string, std::size_t> columns;
    std::vector<Task> tasks;
    std::set<std::string> task_names;
    std::string line;
    std::size_t line_number = 0;
    bool have_header = false;

    while (std::getline(input, line)) {
        ++line_number;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const std::string non_space = trim(line);
        if (non_space.empty() || non_space.front() == '#') {
            continue;
        }

        auto fields = parse_csv_row(line, line_number);
        if (!have_header) {
            if (!fields.empty() && fields.front().size() >= 3 &&
                static_cast<unsigned char>(fields.front()[0]) == 0xefU &&
                static_cast<unsigned char>(fields.front()[1]) == 0xbbU &&
                static_cast<unsigned char>(fields.front()[2]) == 0xbfU) {
                fields.front().erase(0, 3);
            }
            for (std::size_t index = 0; index < fields.size(); ++index) {
                const std::string canonical = canonical_column(fields[index]);
                if (canonical.empty()) {
                    throw std::runtime_error("CSV line " +
                                             std::to_string(line_number) +
                                             ": unknown column '" +
                                             fields[index] + "'");
                }
                if (!columns.emplace(canonical, index).second) {
                    throw std::runtime_error("CSV line " +
                                             std::to_string(line_number) +
                                             ": duplicate column '" +
                                             fields[index] + "'");
                }
            }
            static const std::vector<std::string> required{
                "name", "execution_time", "period", "relative_deadline",
                "release_offset"};
            for (const auto& column : required) {
                if (!columns.contains(column)) {
                    throw std::runtime_error(
                        "task CSV is missing required column '" + column + "'");
                }
            }
            if (priority_required && !columns.contains("fixed_priority")) {
                throw std::runtime_error(
                    "task CSV is missing required column 'fixed_priority'");
            }
            have_header = true;
            continue;
        }

        if (fields.size() != columns.size()) {
            throw std::runtime_error(
                "CSV line " + std::to_string(line_number) + ": expected " +
                std::to_string(columns.size()) + " fields, got " +
                std::to_string(fields.size()));
        }
        const auto field = [&](const std::string& column) -> const std::string& {
            return fields.at(columns.at(column));
        };

        Task task;
        task.name = field("name");
        task.execution_time = parse_time(field("execution_time"), line_number,
                                         "execution time C");
        task.period = parse_time(field("period"), line_number, "period T");
        task.relative_deadline = parse_time(field("relative_deadline"),
                                            line_number,
                                            "relative deadline D");
        task.release_offset = parse_time(field("release_offset"), line_number,
                                         "release offset");
        if (columns.contains("fixed_priority")) {
            task.fixed_priority =
                parse_priority(field("fixed_priority"), line_number);
        }

        if (task.name.empty()) {
            throw std::runtime_error("CSV line " +
                                     std::to_string(line_number) +
                                     ": task name must not be empty");
        }
        if (task.execution_time <= 0 || task.period <= 0 ||
            task.relative_deadline <= 0 || task.release_offset < 0) {
            throw std::runtime_error(
                "CSV line " + std::to_string(line_number) +
                ": require C > 0, T > 0, D > 0, and release offset >= 0");
        }
        if (!task_names.insert(task.name).second) {
            throw std::runtime_error("CSV line " +
                                     std::to_string(line_number) +
                                     ": duplicate task name '" + task.name +
                                     "'");
        }
        tasks.push_back(std::move(task));
    }

    if (!input.eof()) {
        throw std::runtime_error("error while reading task CSV text");
    }
    if (!have_header) {
        throw std::runtime_error("task CSV has no header row");
    }
    if (tasks.empty()) {
        throw std::runtime_error("task CSV contains no tasks");
    }
    try {
        validate_task_set(tasks);
    } catch (const std::invalid_argument& error) {
        throw std::runtime_error(std::string{"invalid task CSV: "} +
                                 error.what());
    }
    return ParsedTaskCsv{std::move(tasks),
                         columns.contains("fixed_priority")};
}

std::string read_file_bytes(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("cannot open task CSV '" + path.string() + "'");
    }
    std::string contents((std::istreambuf_iterator<char>(input)),
                         std::istreambuf_iterator<char>());
    if (input.bad()) {
        throw std::runtime_error("error while reading task CSV '" +
                                 path.string() + "'");
    }
    return contents;
}

bool spreadsheet_formula_prefix(std::string_view value) {
    const auto first = std::find_if_not(value.begin(), value.end(),
                                        [](unsigned char character) {
                                            return character == ' ';
                                        });
    if (first == value.end()) {
        return false;
    }
    return *first == '=' || *first == '+' || *first == '-' || *first == '@' ||
           *first == '\t' || *first == '\r' || *first == '\n';
}

std::string spreadsheet_safe_cell(std::string_view value, TraceCsvMode mode) {
    if (mode == TraceCsvMode::RawMachine ||
        !spreadsheet_formula_prefix(value)) {
        return std::string(value);
    }
    return "'" + std::string(value);
}

std::string csv_escape(std::string_view value) {
    if (value.find_first_of(",\"\r\n") == std::string_view::npos) {
        return std::string(value);
    }
    std::string escaped{"\""};
    escaped.reserve(value.size() + 2);
    for (const char character : value) {
        if (character == '"') {
            escaped += "\"\"";
        } else {
            escaped.push_back(character);
        }
    }
    escaped.push_back('"');
    return escaped;
}

void require_finite(double value, std::string_view field) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string(field) +
                                    " must be a finite number");
    }
}

bool has_any_completion(const SimulationResult& result) {
    return std::any_of(result.per_task.begin(), result.per_task.end(),
                       [](const auto& entry) {
                           return entry.second.completions != 0;
                       });
}

} // namespace

ParsedTaskCsv parse_task_csv_text(std::string_view csv_text) {
    return parse_task_csv_text_impl(csv_text, false);
}

std::vector<Task> read_task_csv(const std::filesystem::path& path) {
    return parse_task_csv_text_impl(read_file_bytes(path), true).tasks;
}

namespace detail {

ParsedTaskCsv read_task_csv_for_cli(const std::filesystem::path& path) {
    return parse_task_csv_text(read_file_bytes(path));
}

} // namespace detail

std::string serialize_trace_csv(const SimulationResult& result,
                                TraceCsvMode mode) {
    switch (mode) {
    case TraceCsvMode::SpreadsheetSafe:
    case TraceCsvMode::RawMachine:
        break;
    default:
        throw std::invalid_argument("unknown trace CSV export mode");
    }
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << "time,event,task_name,job_number,release_time,absolute_deadline,"
              "remaining_time,detail\n";
    for (const auto& event : result.trace) {
        if (!detail::is_valid_utf8(event.task_name) ||
            !detail::is_valid_utf8(event.detail)) {
            throw std::invalid_argument(
                "trace task names and details must be valid UTF-8");
        }
        const auto task_name = spreadsheet_safe_cell(event.task_name, mode);
        const auto event_detail = spreadsheet_safe_cell(event.detail, mode);
        output << event.time << ',' << to_string(event.type) << ','
               << csv_escape(task_name) << ',' << event.job_number << ','
               << event.release_time << ',' << event.absolute_deadline << ','
               << event.remaining_time << ',' << csv_escape(event_detail)
               << '\n';
    }
    return output.str();
}

void write_trace_csv(const SimulationResult& result,
                     const std::filesystem::path& path, TraceCsvMode mode) {
    const std::string serialized = serialize_trace_csv(result, mode);
    detail::write_text_file_atomically(path, serialized, "trace CSV");
}

std::string serialize_summary_json(const SimulationResult& result) {
    require_finite(result.cpu_utilization, "simulation CPU utilization");
    for (const auto& [name, statistics] : result.per_task) {
        if (!detail::is_valid_utf8(name)) {
            throw std::invalid_argument(
                "summary task names must be valid UTF-8");
        }
        if (statistics.completions != 0) {
            require_finite(statistics.average_response_time,
                           "average response time");
        }
    }
    static_cast<void>(to_string(result.policy));
    static_cast<void>(to_string(result.trace_level));
    static_cast<void>(to_string(result.termination_reason));

    const bool any_completion = has_any_completion(result);
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << std::setprecision(17);
    output << "{\n"
           << "  \"policy\": \"" << to_string(result.policy) << "\",\n"
           << "  \"horizon\": " << result.horizon << ",\n"
           << "  \"simulated_until\": " << result.simulated_until << ",\n"
           << "  \"trace_level\": \"" << to_string(result.trace_level)
           << "\",\n"
           << "  \"termination_reason\": \""
           << to_string(result.termination_reason) << "\",\n"
           << "  \"truncated\": " << (result.truncated ? "true" : "false")
           << ",\n"
           << "  \"cpu_utilization\": " << result.cpu_utilization << ",\n"
           << "  \"preemptions\": " << result.preemptions << ",\n"
           << "  \"context_switches\": " << result.context_switches << ",\n"
           << "  \"deadline_misses\": " << result.deadline_misses << ",\n"
           << "  \"maximum_lateness\": ";
    if (any_completion) {
        output << result.maximum_lateness;
    } else {
        output << "null";
    }
    output << ",\n  \"pending_jobs\": " << result.pending_jobs
           << ",\n  \"oldest_pending_age\": ";
    if (result.pending_jobs != 0) {
        output << result.oldest_pending_age;
    } else {
        output << "null";
    }
    output << ",\n  \"maximum_pending_tardiness\": ";
    if (result.pending_jobs != 0) {
        output << result.maximum_pending_tardiness;
    } else {
        output << "null";
    }
    output << ",\n  \"tasks\": {\n";

    std::size_t emitted = 0;
    for (const auto& [name, statistics] : result.per_task) {
        output << "    \"" << detail::json_escape(name) << "\": {"
               << "\"releases\": " << statistics.releases << ", "
               << "\"completions\": " << statistics.completions << ", "
               << "\"deadline_misses\": " << statistics.deadline_misses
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
        if (++emitted != result.per_task.size()) {
            output << ',';
        }
        output << '\n';
    }
    output << "  }\n}\n";
    return output.str();
}

void write_summary_json(const SimulationResult& result,
                        const std::filesystem::path& path) {
    const std::string serialized = serialize_summary_json(result);
    detail::write_text_file_atomically(path, serialized, "summary JSON");
}

} // namespace deadlinelab
