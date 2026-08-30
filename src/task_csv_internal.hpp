#pragma once

#include "deadlinelab/io.hpp"

#include <filesystem>
#include <vector>

namespace deadlinelab::detail {

using ParsedTaskCsv = ::deadlinelab::ParsedTaskCsv;

// CLI input accepts the priority column as optional so policies that derive or
// ignore priorities do not force users to supply a meaningless value. The
// public read_task_csv API intentionally retains its strict six-column contract.
ParsedTaskCsv read_task_csv_for_cli(const std::filesystem::path& path);

} // namespace deadlinelab::detail
