#include "deadlinelab/types.hpp"

#include "text_encoding.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <set>
#include <stdexcept>
#include <string_view>

namespace deadlinelab {
namespace {

std::string normalized(std::string value) {
    value.erase(std::remove_if(value.begin(), value.end(), [](unsigned char ch) {
                    return std::isspace(ch) != 0 || ch == '-' || ch == '_';
                }),
                value.end());
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

bool has_disallowed_name_code_point(std::string_view name) {
    for (std::size_t index = 0; index < name.size();) {
        const auto lead = static_cast<unsigned char>(name[index]);
        std::uint32_t code_point{};
        std::size_t length{};
        if (lead <= 0x7fU) {
            code_point = lead;
            length = 1;
        } else if (lead <= 0xdfU) {
            code_point = static_cast<std::uint32_t>(lead & 0x1fU) << 6U;
            code_point |= static_cast<unsigned char>(name[index + 1]) & 0x3fU;
            length = 2;
        } else if (lead <= 0xefU) {
            code_point = static_cast<std::uint32_t>(lead & 0x0fU) << 12U;
            code_point |= static_cast<std::uint32_t>(
                              static_cast<unsigned char>(name[index + 1]) &
                              0x3fU)
                          << 6U;
            code_point |= static_cast<unsigned char>(name[index + 2]) & 0x3fU;
            length = 3;
        } else {
            code_point = static_cast<std::uint32_t>(lead & 0x07U) << 18U;
            code_point |= static_cast<std::uint32_t>(
                              static_cast<unsigned char>(name[index + 1]) &
                              0x3fU)
                          << 12U;
            code_point |= static_cast<std::uint32_t>(
                              static_cast<unsigned char>(name[index + 2]) &
                              0x3fU)
                          << 6U;
            code_point |= static_cast<unsigned char>(name[index + 3]) & 0x3fU;
            length = 4;
        }

        const bool invisible_format =
            code_point == 0x00adU || code_point == 0x180eU ||
            (code_point >= 0xfff9U && code_point <= 0xfffbU);
        const bool noncharacter =
            (code_point >= 0xfdd0U && code_point <= 0xfdefU) ||
            (code_point & 0xffffU) == 0xfffeU ||
            (code_point & 0xffffU) == 0xffffU;
        if (detail::is_terminal_format_control(
                static_cast<char32_t>(code_point)) ||
            invisible_format || noncharacter) {
            return true;
        }
        index += length;
    }
    return false;
}

} // namespace

std::string to_string(Policy policy) {
    switch (policy) {
    case Policy::RateMonotonic:
        return "RM";
    case Policy::EarliestDeadlineFirst:
        return "EDF";
    case Policy::FirstComeFirstServed:
        return "FCFS";
    case Policy::FixedPriority:
        return "FP";
    }
    throw std::invalid_argument("unknown scheduling policy value");
}

std::string to_string(EventType event) {
    switch (event) {
    case EventType::Release:
        return "release";
    case EventType::Start:
        return "start";
    case EventType::Execute:
        return "execute";
    case EventType::Preemption:
        return "preemption";
    case EventType::Completion:
        return "completion";
    case EventType::DeadlineMiss:
        return "deadline_miss";
    }
    throw std::invalid_argument("unknown trace event value");
}

std::string to_string(TraceLevel trace_level) {
    switch (trace_level) {
    case TraceLevel::MetricsOnly:
        return "metrics_only";
    case TraceLevel::Compact:
        return "compact";
    case TraceLevel::Full:
        return "full";
    }
    throw std::invalid_argument("unknown trace level value");
}

std::string to_string(SimulationTerminationReason reason) {
    switch (reason) {
    case SimulationTerminationReason::HorizonReached:
        return "horizon_reached";
    case SimulationTerminationReason::FirstDeadlineMiss:
        return "first_deadline_miss";
    case SimulationTerminationReason::TraceLimitReached:
        return "trace_limit_reached";
    }
    throw std::invalid_argument("unknown simulation termination reason value");
}

Policy parse_policy(const std::string& value) {
    const auto name = normalized(value);
    if (name == "rm" || name == "ratemonotonic") {
        return Policy::RateMonotonic;
    }
    if (name == "edf" || name == "earliestdeadlinefirst") {
        return Policy::EarliestDeadlineFirst;
    }
    if (name == "fcfs" || name == "fifo" || name == "firstcomefirstserved") {
        return Policy::FirstComeFirstServed;
    }
    if (name == "fp" || name == "fixed" || name == "fixedpriority") {
        return Policy::FixedPriority;
    }
    throw std::invalid_argument("unknown scheduling policy '" + value +
                                "' (expected RM, EDF, FP, or FCFS)");
}

void validate_policy(Policy policy) {
    switch (policy) {
    case Policy::RateMonotonic:
    case Policy::EarliestDeadlineFirst:
    case Policy::FirstComeFirstServed:
    case Policy::FixedPriority:
        return;
    }
    throw std::invalid_argument("unknown scheduling policy value");
}

void validate_task_set(const std::vector<Task>& tasks) {
    std::set<std::string> names;
    for (const auto& task : tasks) {
        if (task.name.empty()) {
            throw std::invalid_argument("task names must not be empty");
        }
        if (!detail::is_valid_utf8(task.name)) {
            throw std::invalid_argument("task names must be valid UTF-8");
        }
        if (has_disallowed_name_code_point(task.name)) {
            throw std::invalid_argument(
                "task name contains a disallowed control character");
        }
        if (!names.insert(task.name).second) {
            throw std::invalid_argument("duplicate task name '" + task.name + "'");
        }
        if (task.execution_time <= 0) {
            throw std::invalid_argument("task '" + task.name +
                                        "' must have execution time C > 0");
        }
        if (task.period <= 0) {
            throw std::invalid_argument("task '" + task.name +
                                        "' must have period T > 0");
        }
        if (task.relative_deadline <= 0) {
            throw std::invalid_argument("task '" + task.name +
                                        "' must have relative deadline D > 0");
        }
        if (task.release_offset < 0) {
            throw std::invalid_argument("task '" + task.name +
                                        "' must have release offset >= 0");
        }
    }
}

void validate_fixed_priorities(const std::vector<Task>& tasks) {
    std::set<int> priorities;
    for (const auto& task : tasks) {
        if (!priorities.insert(task.fixed_priority).second) {
            throw std::invalid_argument(
                "fixed-priority scheduling requires unique priorities; duplicate "
                "priority " +
                std::to_string(task.fixed_priority));
        }
    }
}

} // namespace deadlinelab
