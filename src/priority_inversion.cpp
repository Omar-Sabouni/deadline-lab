#include "deadlinelab/priority_inversion.hpp"

#include <algorithm>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace deadlinelab {
namespace {

enum class TaskState { Pending, Ready, Blocked, Complete };

struct DemoTask {
    std::string name;
    int base_priority{}; // Lower values denote higher priorities.
    Time release{};
    Time remaining{};
    Time critical_remaining{};
    bool uses_mutex{};
    bool finished_with_mutex{};
    bool owns_mutex{};
    TaskState state{TaskState::Pending};
    Time blocked_since{-1};
    Time accumulated_blocking{};
};

std::string csv_field(const std::string& value) {
    if (value.find_first_of(",\"\r\n") == std::string::npos) {
        return value;
    }

    std::string escaped;
    escaped.reserve(value.size() + 2);
    escaped.push_back('"');
    for (const char character : value) {
        if (character == '"') {
            escaped.push_back('"');
        }
        escaped.push_back(character);
    }
    escaped.push_back('"');
    return escaped;
}

int effective_priority(const std::vector<DemoTask>& tasks, std::size_t index,
                       bool priority_inheritance) {
    int priority = tasks[index].base_priority;
    if (!priority_inheritance || !tasks[index].owns_mutex) {
        return priority;
    }

    for (const DemoTask& waiter : tasks) {
        if (waiter.state == TaskState::Blocked) {
            priority = std::min(priority, waiter.base_priority);
        }
    }
    return priority;
}

void add_slice(std::vector<InversionSlice>& timeline,
               std::vector<std::size_t>& latest_slice, std::size_t actor_index,
               Time start, Time end, std::string state) {
    const std::size_t no_slice = std::numeric_limits<std::size_t>::max();
    const std::size_t previous = latest_slice[actor_index];
    if (previous != no_slice && timeline[previous].end == start &&
        timeline[previous].state == state) {
        timeline[previous].end = end;
        return;
    }

    latest_slice[actor_index] = timeline.size();
    timeline.push_back(
        InversionSlice{start, end, {}, std::move(state)});
}

bool all_complete(const std::vector<DemoTask>& tasks) {
    return std::all_of(tasks.begin(), tasks.end(), [](const DemoTask& task) {
        return task.state == TaskState::Complete;
    });
}

} // namespace

InversionResult run_priority_inversion_demo(bool priority_inheritance) {
    // Synthetic demonstration parameters, expressed in abstract integer time units.
    // Low owns the mutex during its first four units of execution. High also needs
    // the mutex, while Medium performs four units of unrelated work.
    std::vector<DemoTask> tasks{
        {"Low", 3, 0, 6, 4, true},
        {"Medium", 2, 2, 4, 0, false},
        {"High", 1, 1, 2, 1, true},
    };

    InversionResult result;
    result.priority_inheritance = priority_inheritance;

    const std::size_t no_task = std::numeric_limits<std::size_t>::max();
    std::size_t mutex_owner = no_task;
    std::vector<std::size_t> latest_slice(
        tasks.size(), std::numeric_limits<std::size_t>::max());

    constexpr Time maximum_demo_time = 100;
    for (Time now = 0; now < maximum_demo_time && !all_complete(tasks); ++now) {
        for (DemoTask& task : tasks) {
            if (task.state == TaskState::Pending && task.release == now) {
                task.state = TaskState::Ready;
            }
        }

        std::size_t selected = no_task;
        while (true) {
            selected = no_task;
            for (std::size_t index = 0; index < tasks.size(); ++index) {
                if (tasks[index].state != TaskState::Ready) {
                    continue;
                }
                if (selected == no_task) {
                    selected = index;
                    continue;
                }

                const int candidate_priority =
                    effective_priority(tasks, index, priority_inheritance);
                const int selected_priority =
                    effective_priority(tasks, selected, priority_inheritance);
                if (candidate_priority < selected_priority ||
                    (candidate_priority == selected_priority &&
                     std::pair{tasks[index].release, tasks[index].name} <
                         std::pair{tasks[selected].release,
                                   tasks[selected].name})) {
                    selected = index;
                }
            }

            if (selected == no_task) {
                break;
            }

            DemoTask& candidate = tasks[selected];
            const bool needs_to_acquire =
                candidate.uses_mutex && !candidate.finished_with_mutex &&
                !candidate.owns_mutex;
            if (!needs_to_acquire) {
                break;
            }
            if (mutex_owner == no_task) {
                mutex_owner = selected;
                candidate.owns_mutex = true;
                break;
            }

            candidate.state = TaskState::Blocked;
            candidate.blocked_since = now;
            // Selecting again in the same instant models a failed lock attempt as
            // taking no execution time. With inheritance enabled, the next
            // selection observes the owner's newly inherited priority.
        }

        for (std::size_t index = 0; index < tasks.size(); ++index) {
            DemoTask& task = tasks[index];
            if (task.state == TaskState::Pending ||
                task.state == TaskState::Complete) {
                continue;
            }

            std::string state;
            if (index == selected) {
                const int current_priority =
                    effective_priority(tasks, index, priority_inheritance);
                if (current_priority < task.base_priority) {
                    state = "running_inherited";
                } else if (task.owns_mutex) {
                    state = "running_mutex";
                } else {
                    state = "running";
                }
            } else if (task.state == TaskState::Blocked) {
                state = "blocked_mutex";
            } else {
                state = "ready";
            }

            add_slice(result.timeline, latest_slice, index, now, now + 1,
                      std::move(state));
            result.timeline[latest_slice[index]].actor = task.name;
        }

        if (selected == no_task) {
            continue;
        }

        DemoTask& running = tasks[selected];
        --running.remaining;
        if (running.owns_mutex) {
            --running.critical_remaining;
            if (running.critical_remaining == 0) {
                running.owns_mutex = false;
                running.finished_with_mutex = true;
                mutex_owner = no_task;

                for (DemoTask& task : tasks) {
                    if (task.state != TaskState::Blocked) {
                        continue;
                    }
                    task.state = TaskState::Ready;
                    task.accumulated_blocking += now + 1 - task.blocked_since;
                    task.blocked_since = -1;
                }
            }
        }

        if (running.remaining == 0) {
            if (running.owns_mutex) {
                throw std::logic_error(
                    "priority-inversion demo task completed while holding mutex");
            }
            running.state = TaskState::Complete;
        }
    }

    if (!all_complete(tasks)) {
        throw std::logic_error(
            "priority-inversion demonstration did not terminate");
    }

    const auto high = std::find_if(tasks.begin(), tasks.end(),
                                   [](const DemoTask& task) {
                                       return task.name == "High";
                                   });
    if (high == tasks.end()) {
        throw std::logic_error("priority-inversion demo has no High task");
    }
    result.high_task_blocking_time = high->accumulated_blocking;

    std::stable_sort(result.timeline.begin(), result.timeline.end(),
                     [](const InversionSlice& left,
                        const InversionSlice& right) {
                         if (left.start != right.start) {
                             return left.start < right.start;
                         }
                         return left.actor < right.actor;
                     });
    return result;
}

void write_priority_inversion_csv(const std::vector<InversionResult>& results,
                                  const std::filesystem::path& path) {
    const std::filesystem::path parent = path.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent);
    }

    std::ofstream output(path);
    if (!output) {
        throw std::runtime_error("unable to open priority-inversion CSV: " +
                                 path.string());
    }

    output << "mode,start,end,actor,state,blocking_time\n";
    for (const InversionResult& result : results) {
        const std::string mode = result.priority_inheritance
                                     ? "priority_inheritance"
                                     : "normal";
        for (const InversionSlice& slice : result.timeline) {
            output << csv_field(mode) << ',' << slice.start << ',' << slice.end
                   << ',' << csv_field(slice.actor) << ','
                   << csv_field(slice.state) << ','
                   << result.high_task_blocking_time << '\n';
        }
    }

    output.close();
    if (!output) {
        throw std::runtime_error("failed while writing priority-inversion CSV: " +
                                 path.string());
    }
}

} // namespace deadlinelab
