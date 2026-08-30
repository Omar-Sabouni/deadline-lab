#pragma once

#include "deadlinelab/analysis.hpp"
#include "deadlinelab/types.hpp"

#include <filesystem>
#include <optional>
#include <ostream>
#include <string>
#include <vector>

namespace deadlinelab::detail {

struct AnalysisReportDocument {
    std::filesystem::path input_path;
    bool priority_column_present{};
    std::vector<Task> input_tasks;
    TaskSetAnalysis analysis;
    std::optional<WcetHeadroomResult> wcet_headroom;
    std::optional<SimulationResult> simulation;
    std::optional<std::filesystem::path> trace_path;
};

struct ReportSerializationOptions {
    // Portable reports contain only source/artifact labels by default. This
    // explicit opt-in exists for local debugging, not for shared artifacts.
    bool include_absolute_paths{};
    std::optional<std::string> source_label;
};

void print_analysis_report(const AnalysisReportDocument& report,
                           std::ostream& output);
std::string serialize_report_json(
    const AnalysisReportDocument& report,
    const std::filesystem::path& report_path = {},
    const ReportSerializationOptions& options = {});
void write_analysis_report_json(const AnalysisReportDocument& report,
                                const std::filesystem::path& path,
                                const ReportSerializationOptions& options = {});

} // namespace deadlinelab::detail
