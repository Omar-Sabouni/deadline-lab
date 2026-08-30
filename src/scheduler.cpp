#include "deadlinelab/scheduler.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace deadlinelab {
namespace {

using JobId = std::uint64_t;

struct Job {
    JobId id{};
    std::size_t task_index{};
    std::uint64_t number{};
    Time release{};
    Time deadline{};
    Time remaining{};
    bool started{};
    bool missed{};
};

struct ReadyKey {
    Time primary{};
    Time release{};
    std::string task_name;
    std::uint64_t job_number{};
    JobId id{};

    friend bool operator<(const ReadyKey& lhs, const ReadyKey& rhs) {
        return std::tie(lhs.primary, lhs.release, lhs.task_name,
                        lhs.job_number, lhs.id) <
               std::tie(rhs.primary, rhs.release, rhs.task_name,
                        rhs.job_number, rhs.id);
    }
};

void validate_trace_level(TraceLevel trace_level) {
    switch (trace_level) {
    case TraceLevel::MetricsOnly:
    case TraceLevel::Compact:
    case TraceLevel::Full:
        return;
    }
    throw std::invalid_argument("unknown trace level value");
}

TraceEvent make_event(Time time, EventType type, const Task& task,
                      const Job& job, std::string detail = {}) {
    return TraceEvent{time,
                      type,
                      task.name,
                      job.number,
                      job.release,
                      job.deadline,
                      job.remaining,
                      std::move(detail)};
}

ReadyKey make_ready_key(const Job& job, const Task& task, Policy policy) {
    Time primary = 0;
    switch (policy) {
    case Policy::RateMonotonic:
    case Policy::FixedPriority:
        primary = static_cast<Time>(task.fixed_priority);
        break;
    case Policy::EarliestDeadlineFirst:
        primary = job.deadline;
        break;
    case Policy::FirstComeFirstServed:
        primary = job.release;
        break;
    }
    return ReadyKey{primary, job.release, task.name, job.number, job.id};
}

} // namespace

std::vector<Task> assign_rate_monotonic_priorities(const std::vector<Task>& tasks) {
    validate_task_set(tasks);

    std::vector<Task> assigned = tasks;
    std::vector<std::size_t> order(assigned.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        order[i] = i;
    }
    std::stable_sort(order.begin(), order.end(), [&](std::size_t lhs,
                                                      std::size_t rhs) {
        return std::tie(assigned[lhs].period, assigned[lhs].name, lhs) <
               std::tie(assigned[rhs].period, assigned[rhs].name, rhs);
    });

    for (std::size_t rank = 0; rank < order.size(); ++rank) {
        if (rank >= static_cast<std::size_t>(std::numeric_limits<int>::max())) {
            throw std::overflow_error("too many tasks to assign integer priorities");
        }
        assigned[order[rank]].fixed_priority = static_cast<int>(rank + 1);
    }
    return assigned;
}

SimulationResult simulate(const std::vector<Task>& tasks, Policy policy,
                          Time horizon) {
    SimulationOptions options;
    options.horizon = horizon;
    options.trace_level = TraceLevel::Full;
    return simulate(tasks, policy, options);
}

SimulationResult simulate(const std::vector<Task>& input_tasks, Policy policy,
                          const SimulationOptions& options) {
    validate_policy(policy);
    validate_trace_level(options.trace_level);
    validate_task_set(input_tasks);
    if (policy == Policy::FixedPriority) {
        validate_fixed_priorities(input_tasks);
    }
    if (options.horizon <= 0) {
        throw std::invalid_argument("simulation horizon must be greater than zero");
    }

    const std::vector<Task> tasks =
        policy == Policy::RateMonotonic
            ? assign_rate_monotonic_priorities(input_tasks)
            : input_tasks;

    SimulationResult result;
    result.policy = policy;
    result.horizon = options.horizon;
    result.trace_level = options.trace_level;
    for (const auto& task : tasks) {
        result.per_task.emplace(task.name, TaskStatistics{});
    }

    std::vector<long double> response_time_sums(tasks.size(), 0.0L);
    std::vector<bool> task_has_completion(tasks.size(), false);
    bool result_has_completion = false;
    std::vector<std::uint64_t> next_job_number(tasks.size(), 1);
    std::vector<std::optional<Time>> next_releases;
    next_releases.reserve(tasks.size());
    for (const auto& task : tasks) {
        next_releases.emplace_back(task.release_offset);
    }

    std::map<JobId, Job> active_jobs;
    std::set<ReadyKey> ready_jobs;
    using DeadlineEntry = std::pair<Time, JobId>;
    std::set<DeadlineEntry> deadlines;

    JobId next_job_id = 1;
    std::optional<JobId> running;
    std::optional<JobId> last_interval_job;
    Time busy_time = 0;
    Time time = 0;
    bool terminated = false;

    auto terminate_for_trace_limit = [&](Time at) {
        if (!terminated) {
            terminated = true;
            result.termination_reason =
                SimulationTerminationReason::TraceLimitReached;
            result.truncated = true;
            result.simulated_until = at;
        }
    };

    auto event_is_retained = [&](EventType type) {
        if (options.trace_level == TraceLevel::MetricsOnly) {
            return false;
        }
        return options.trace_level == TraceLevel::Full ||
               type != EventType::Execute;
    };

    auto ensure_event_capacity = [&](EventType type, Time at) {
        if (!event_is_retained(type)) {
            return true;
        }
        if (result.trace.size() >= options.maximum_trace_events) {
            terminate_for_trace_limit(at);
            return false;
        }
        return true;
    };

    auto emit_event = [&](TraceEvent event) {
        if (!event_is_retained(event.type)) {
            return true;
        }
        if (!ensure_event_capacity(event.type, event.time)) {
            return false;
        }
        result.trace.push_back(std::move(event));
        return true;
    };

    auto append_run_slice = [&](Time start, Time end, const Task& task,
                                const Job& job) {
        if (options.trace_level == TraceLevel::MetricsOnly || start == end) {
            return true;
        }
        if (!result.run_slices.empty()) {
            auto& previous = result.run_slices.back();
            if (previous.end == start && previous.task_name == task.name &&
                previous.job_number == job.number) {
                previous.end = end;
                return true;
            }
        }
        if (result.run_slices.size() >= options.maximum_trace_events) {
            terminate_for_trace_limit(start);
            return false;
        }
        result.run_slices.push_back(
            RunSlice{start, end, task.name, job.number});
        return true;
    };

    auto finish_job = [&](JobId id, Time completion_time) {
        const auto found = active_jobs.find(id);
        if (found == active_jobs.end()) {
            throw std::logic_error("selected job disappeared before completion");
        }
        Job& job = found->second;
        const Task& task = tasks[job.task_index];

        static_cast<void>(emit_event(make_event(
            completion_time, EventType::Completion, task, job, "job completed")));

        auto& statistics = result.per_task.at(task.name);
        ++statistics.completions;
        const Time response_time = completion_time - job.release;
        response_time_sums[job.task_index] +=
            static_cast<long double>(response_time);
        statistics.worst_response_time =
            std::max(statistics.worst_response_time, response_time);
        const Time lateness = completion_time - job.deadline;
        if (!task_has_completion[job.task_index]) {
            statistics.maximum_lateness = lateness;
            task_has_completion[job.task_index] = true;
        } else {
            statistics.maximum_lateness =
                std::max(statistics.maximum_lateness, lateness);
        }
        if (!result_has_completion) {
            result.maximum_lateness = lateness;
            result_has_completion = true;
        } else {
            result.maximum_lateness = std::max(result.maximum_lateness, lateness);
        }

        ready_jobs.erase(make_ready_key(job, task, policy));
        deadlines.erase(DeadlineEntry{job.deadline, job.id});
        active_jobs.erase(found);
        if (running && *running == id) {
            running.reset();
        }
    };

    auto record_deadline_misses = [&](Time at) {
        while (!deadlines.empty() && deadlines.begin()->first <= at) {
            const JobId id = deadlines.begin()->second;
            deadlines.erase(deadlines.begin());
            const auto found = active_jobs.find(id);
            if (found == active_jobs.end() || found->second.missed) {
                continue;
            }

            Job& job = found->second;
            job.missed = true;
            const Task& task = tasks[job.task_index];
            auto& statistics = result.per_task.at(task.name);
            ++statistics.deadline_misses;
            ++result.deadline_misses;
            static_cast<void>(emit_event(make_event(
                at, EventType::DeadlineMiss, task, job,
                "job unfinished at its absolute deadline")));
            if (terminated) {
                return;
            }
            if (options.stop_on_first_miss) {
                terminated = true;
                result.termination_reason =
                    SimulationTerminationReason::FirstDeadlineMiss;
                result.truncated = at < options.horizon;
                result.simulated_until = at;
                return;
            }
        }
    };

    auto next_release_after_now = [&]() -> std::optional<Time> {
        std::optional<Time> next;
        for (const auto& release : next_releases) {
            if (release && *release > time && (!next || *release < *next)) {
                next = release;
            }
        }
        return next;
    };

    while (!terminated) {
        // Completions at this boundary have already been removed, so a job that
        // completes exactly at its deadline is not marked late.
        record_deadline_misses(time);
        if (terminated) {
            break;
        }
        if (time >= options.horizon) {
            result.termination_reason =
                SimulationTerminationReason::HorizonReached;
            result.simulated_until = options.horizon;
            break;
        }

        // Releases at the same boundary retain input-task order, matching the
        // legacy trace's deterministic ordering.
        for (std::size_t task_index = 0; task_index < tasks.size(); ++task_index) {
            if (!next_releases[task_index] ||
                *next_releases[task_index] != time) {
                continue;
            }
            const Task& task = tasks[task_index];
            if (task.relative_deadline >
                std::numeric_limits<Time>::max() - time) {
                throw std::overflow_error("absolute deadline overflow for task '" +
                                          task.name + "'");
            }
            if (next_job_id == std::numeric_limits<JobId>::max() ||
                next_job_number[task_index] ==
                    std::numeric_limits<std::uint64_t>::max()) {
                throw std::overflow_error("job identifier overflow for task '" +
                                          task.name + "'");
            }

            const JobId id = next_job_id++;
            Job job{id,
                    task_index,
                    next_job_number[task_index]++,
                    time,
                    time + task.relative_deadline,
                    task.execution_time,
                    false,
                    false};
            const auto [inserted, unique] = active_jobs.emplace(id, std::move(job));
            if (!unique) {
                throw std::logic_error("duplicate internal job identifier");
            }
            Job& released = inserted->second;
            ready_jobs.insert(make_ready_key(released, task, policy));
            deadlines.emplace(released.deadline, released.id);
            ++result.per_task.at(task.name).releases;

            if (task.period <= std::numeric_limits<Time>::max() - time) {
                next_releases[task_index] = time + task.period;
            } else {
                next_releases[task_index].reset();
            }

            static_cast<void>(emit_event(make_event(
                time, EventType::Release, task, released, "periodic release")));
            if (terminated) {
                break;
            }
        }
        if (terminated) {
            break;
        }

        std::optional<JobId> selected;
        if (policy == Policy::FirstComeFirstServed && running &&
            active_jobs.find(*running) != active_jobs.end()) {
            selected = running;
        } else if (!ready_jobs.empty()) {
            selected = ready_jobs.begin()->id;
        }

        if (running && selected != running &&
            active_jobs.find(*running) != active_jobs.end()) {
            Job& old_job = active_jobs.at(*running);
            const Task& old_task = tasks[old_job.task_index];
            const std::string replacement =
                selected ? tasks[active_jobs.at(*selected).task_index].name
                         : std::string("idle");
            ++result.preemptions;
            static_cast<void>(emit_event(make_event(
                time, EventType::Preemption, old_task, old_job,
                "preempted by " + replacement)));
            if (terminated) {
                break;
            }
        }

        if (selected && last_interval_job &&
            *last_interval_job != *selected) {
            ++result.context_switches;
        }
        running = selected;

        if (!selected) {
            // An idle interval breaks the adjacency used by the legacy
            // context-switch metric.
            last_interval_job.reset();
            Time next_time = options.horizon;
            if (const auto release = next_release_after_now()) {
                next_time = std::min(next_time, *release);
            }
            if (next_time <= time) {
                throw std::logic_error("simulation failed to advance while idle");
            }
            time = next_time;
            continue;
        }

        Job& selected_job = active_jobs.at(*selected);
        const Task& selected_task = tasks[selected_job.task_index];
        if (!selected_job.started) {
            selected_job.started = true;
            static_cast<void>(emit_event(make_event(
                time, EventType::Start, selected_task, selected_job,
                "first dispatch")));
            if (terminated) {
                break;
            }
        }

        Time next_time = options.horizon;
        if (const auto release = next_release_after_now()) {
            next_time = std::min(next_time, *release);
        }
        if (!deadlines.empty()) {
            next_time = std::min(next_time, deadlines.begin()->first);
        }
        const Time available = next_time - time;
        if (selected_job.remaining <= available) {
            next_time = time + selected_job.remaining;
        }
        if (next_time <= time) {
            throw std::logic_error("simulation failed to advance while running");
        }

        if (options.trace_level == TraceLevel::Full) {
            Time cursor = time;
            while (cursor < next_time && !terminated) {
                Job& job = active_jobs.at(*selected);
                const Task& task = tasks[job.task_index];
                if (!ensure_event_capacity(EventType::Execute, cursor)) {
                    break;
                }
                if (!append_run_slice(cursor, cursor + 1, task, job)) {
                    break;
                }
                --job.remaining;
                ++busy_time;
                result.trace.push_back(make_event(
                    cursor, EventType::Execute, task, job,
                    "executed during [" + std::to_string(cursor) + "," +
                        std::to_string(cursor + 1) + ")"));
                last_interval_job = *selected;
                ++cursor;
                if (job.remaining == 0) {
                    finish_job(*selected, cursor);
                    break;
                }
            }
            time = cursor;
        } else {
            Job& job = active_jobs.at(*selected);
            const Task& task = tasks[job.task_index];
            if (!append_run_slice(time, next_time, task, job)) {
                break;
            }
            const Time duration = next_time - time;
            job.remaining -= duration;
            busy_time += duration;
            last_interval_job = *selected;
            time = next_time;
            if (job.remaining == 0) {
                finish_job(*selected, time);
            }
        }
    }

    result.simulated_until = time;
    for (const auto& [id, job] : active_jobs) {
        static_cast<void>(id);
        const Task& task = tasks[job.task_index];
        auto& statistics = result.per_task.at(task.name);
        ++statistics.pending_jobs;
        ++result.pending_jobs;
        const Time age = time - job.release;
        statistics.oldest_pending_age =
            std::max(statistics.oldest_pending_age, age);
        result.oldest_pending_age = std::max(result.oldest_pending_age, age);
        const Time tardiness = time > job.deadline ? time - job.deadline : 0;
        statistics.maximum_pending_tardiness =
            std::max(statistics.maximum_pending_tardiness, tardiness);
        result.maximum_pending_tardiness =
            std::max(result.maximum_pending_tardiness, tardiness);
    }

    for (std::size_t task_index = 0; task_index < tasks.size(); ++task_index) {
        auto& statistics = result.per_task.at(tasks[task_index].name);
        if (statistics.completions != 0) {
            statistics.average_response_time = static_cast<double>(
                response_time_sums[task_index] /
                static_cast<long double>(statistics.completions));
        }
    }
    if (time > 0) {
        result.cpu_utilization =
            static_cast<double>(busy_time) / static_cast<double>(time);
    }
    return result;
}

} // namespace deadlinelab
