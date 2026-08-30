#pragma once

#include "deadlinelab/types.hpp"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace deadlinelab {

struct ParsedTaskCsv {
    std::vector<Task> tasks;
    bool priority_column_present{};
};

// Parses UTF-8 CSV held in memory. Unlike read_task_csv(), the priority column
// is optional so browser uploads and policies that derive priorities can share
// the same parser as the CLI.
ParsedTaskCsv parse_task_csv_text(std::string_view csv_text);

// The historical file API intentionally retains its strict six-column
// contract. Use parse_task_csv_text() when the priority column may be absent.
std::vector<Task> read_task_csv(const std::filesystem::path& path);

enum class TraceCsvMode {
    SpreadsheetSafe,
    RawMachine
};

std::string serialize_trace_csv(
    const SimulationResult& result,
    TraceCsvMode mode = TraceCsvMode::SpreadsheetSafe);
void write_trace_csv(
    const SimulationResult& result, const std::filesystem::path& path,
    TraceCsvMode mode = TraceCsvMode::SpreadsheetSafe);

std::string serialize_summary_json(const SimulationResult& result);
void write_summary_json(const SimulationResult& result, const std::filesystem::path& path);

} // namespace deadlinelab
