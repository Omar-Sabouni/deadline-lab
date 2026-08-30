#pragma once

#include "deadlinelab/types.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace deadlinelab {

struct InversionSlice {
    Time start{};
    Time end{};
    std::string actor;
    std::string state;
};

struct InversionResult {
    bool priority_inheritance{};
    Time high_task_blocking_time{};
    std::vector<InversionSlice> timeline;
};

InversionResult run_priority_inversion_demo(bool priority_inheritance);
void write_priority_inversion_csv(const std::vector<InversionResult>& results,
                                  const std::filesystem::path& path);

} // namespace deadlinelab
