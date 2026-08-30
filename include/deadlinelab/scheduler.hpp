#pragma once

#include "deadlinelab/types.hpp"

#include <vector>

namespace deadlinelab {

std::vector<Task> assign_rate_monotonic_priorities(const std::vector<Task>& tasks);
SimulationResult simulate(const std::vector<Task>& tasks, Policy policy, Time horizon);
SimulationResult simulate(const std::vector<Task>& tasks, Policy policy,
                          const SimulationOptions& options);

} // namespace deadlinelab
