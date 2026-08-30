#include "deadlinelab/analysis.hpp"
#include "deadlinelab/io.hpp"
#include "deadlinelab/priority_inversion.hpp"
#include "deadlinelab/scheduler.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;
using deadlinelab::Task;
using deadlinelab::Time;

namespace {

struct Options {
    fs::path output{"results"};
    std::size_t sets_per_level{200};
    std::uint64_t seed{20260811ULL};
};

std::ofstream open_output(const fs::path& path) {
    std::ofstream output(path);
    if (!output) {
        throw std::runtime_error("cannot write " + path.string());
    }
    return output;
}

void close_output(std::ofstream& output, const fs::path& path) {
    output.close();
    if (!output) {
        throw std::runtime_error("cannot write " + path.string());
    }
}

std::uint64_t parse_unsigned_decimal(std::string_view value,
                                     std::string_view option) {
    std::uint64_t parsed = 0;
    const char* const begin = value.data();
    const char* const end = begin + value.size();
    const auto [position, error] = std::from_chars(begin, end, parsed, 10);

    if (value.empty() || error == std::errc::invalid_argument || position != end) {
        throw std::invalid_argument(std::string{option} +
                                    " must be an unsigned decimal integer");
    }
    if (error == std::errc::result_out_of_range) {
        throw std::invalid_argument(std::string{option} + " is out of range");
    }
    return parsed;
}

Options parse_options(int argc, char** argv) {
    Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto require_value = [&](const std::string& flag) -> std::string {
            if (++i >= argc) {
                throw std::invalid_argument("missing value after " + flag);
            }
            return argv[i];
        };
        if (arg == "--output") {
            options.output = require_value(arg);
        } else if (arg == "--sets") {
            const auto parsed = parse_unsigned_decimal(require_value(arg), arg);
            if (parsed == 0) {
                throw std::invalid_argument("--sets must be positive");
            }
            if (parsed > std::numeric_limits<std::size_t>::max()) {
                throw std::invalid_argument("--sets is out of range");
            }
            options.sets_per_level = static_cast<std::size_t>(parsed);
        } else if (arg == "--seed") {
            options.seed = parse_unsigned_decimal(require_value(arg), arg);
        } else if (arg == "--help" || arg == "-h") {
            std::cout << "Usage: deadlinelab_experiments [--output DIR] [--sets N] "
                         "[--seed N]\n";
            std::exit(0);
        } else {
            throw std::invalid_argument("unknown argument: " + arg);
        }
    }
    return options;
}

struct WideProduct {
    std::uint64_t low;
    std::uint64_t high;
};

WideProduct multiply_by_u32(std::uint64_t value, std::uint64_t multiplier) {
    // The experiment's largest bound is 90. Splitting the multiplicand into
    // 32-bit limbs gives the exact 128-bit product without compiler extensions.
    if (multiplier > std::numeric_limits<std::uint32_t>::max()) {
        throw std::logic_error("deterministic shuffle bound is too large");
    }
    constexpr std::uint64_t kLowMask = 0xffff'ffffULL;
    const std::uint64_t low_product = (value & kLowMask) * multiplier;
    const std::uint64_t high_product = (value >> 32U) * multiplier;
    const std::uint64_t low = low_product + (high_product << 32U);
    const std::uint64_t carry = low < low_product ? 1ULL : 0ULL;
    return {low, (high_product >> 32U) + carry};
}

std::uint64_t deterministic_bounded_random(std::mt19937_64& engine,
                                           std::uint64_t exclusive_bound) {
    if (exclusive_bound == 0) {
        throw std::logic_error("deterministic shuffle bound must be positive");
    }

    // Lemire's multiply-and-reject mapping is spelled out here because the
    // mapping performed by std::uniform_int_distribution is not standardized.
    const std::uint64_t threshold = (0ULL - exclusive_bound) % exclusive_bound;
    while (true) {
        const WideProduct product = multiply_by_u32(engine(), exclusive_bound);
        if (product.low >= threshold) {
            return product.high;
        }
    }
}

void deterministic_shuffle(std::vector<Time>& values, std::mt19937_64& engine) {
    if (values.size() < 2) {
        return;
    }

    // This fixed forward Fisher-Yates mapping is part of the experiment's
    // reproducibility contract. Pairing adjacent ranges preserves the original
    // checked-in sequence while avoiding std::shuffle's library-defined mapping.
    std::size_t index = 1;
    if (values.size() % 2 == 0) {
        const auto position = deterministic_bounded_random(engine, 2);
        std::swap(values[index], values[static_cast<std::size_t>(position)]);
        ++index;
    }

    while (index < values.size()) {
        const std::uint64_t first_bound = static_cast<std::uint64_t>(index + 1);
        const std::uint64_t second_bound = first_bound + 1;
        const std::uint64_t packed = deterministic_bounded_random(
            engine, first_bound * second_bound);
        const auto first_position = static_cast<std::size_t>(packed / second_bound);
        const auto second_position = static_cast<std::size_t>(packed % second_bound);
        std::swap(values[index], values[first_position]);
        ++index;
        std::swap(values[index], values[second_position]);
        ++index;
    }
}

std::vector<Task> generated_task_set(double target, std::uint64_t seed,
                                     std::size_t count = 5) {
    auto shares = deadlinelab::uunifast(count, target, seed);
    std::vector<Time> candidates{100, 125, 160, 200, 250, 320, 400, 500, 625, 800};
    std::mt19937_64 engine(seed ^ 0x9e3779b97f4a7c15ULL);
    deterministic_shuffle(candidates, engine);

    std::vector<Task> tasks;
    tasks.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const Time period = candidates[i];
        const Time execution = std::max<Time>(
            1, std::llround(shares[i] * static_cast<double>(period)));
        tasks.push_back(Task{"task_" + std::to_string(i + 1), execution, period,
                             period, 0, static_cast<int>(i + 1)});
    }
    return deadlinelab::assign_rate_monotonic_priorities(tasks);
}

bool all_response_times_schedulable(const std::vector<Task>& tasks) {
    const auto results = deadlinelab::fixed_priority_response_time_analysis(tasks);
    return std::all_of(results.begin(), results.end(), [](const auto& result) {
        return result.converged && result.schedulable;
    });
}

void write_schedulability_experiment(const Options& options) {
    const fs::path output_path = options.output / "schedulability.csv";
    std::ofstream out = open_output(output_path);
    out << "target_utilization,mean_realized_utilization,rm_schedulable_fraction,"
           "edf_schedulable_fraction,sample_count\n";
    out << std::fixed << std::setprecision(6);

    const std::vector<double> levels{0.20, 0.30, 0.40, 0.50, 0.60, 0.70,
                                     0.75, 0.80, 0.85, 0.90, 0.95, 0.98,
                                     1.00, 1.02, 1.05, 1.10, 1.20};
    for (std::size_t level_index = 0; level_index < levels.size(); ++level_index) {
        std::size_t rm_ok = 0;
        std::size_t edf_ok = 0;
        double realized_sum = 0.0;
        for (std::size_t sample = 0; sample < options.sets_per_level; ++sample) {
            const std::uint64_t sample_seed = options.seed + 1000003ULL * level_index
                                            + 7919ULL * sample;
            const auto tasks = generated_task_set(levels[level_index], sample_seed);
            realized_sum += deadlinelab::task_set_utilization(tasks);
            rm_ok += all_response_times_schedulable(tasks) ? 1U : 0U;
            const auto edf = deadlinelab::edf_implicit_deadline_test(tasks);
            edf_ok += (edf.applicable && edf.schedulable) ? 1U : 0U;
        }
        const double denominator = static_cast<double>(options.sets_per_level);
        out << levels[level_index] << ',' << realized_sum / denominator << ','
            << static_cast<double>(rm_ok) / denominator << ','
            << static_cast<double>(edf_ok) / denominator << ','
            << options.sets_per_level << '\n';
    }
    close_output(out, output_path);
}

std::size_t write_response_time_experiment(const Options& options) {
    const fs::path output_path = options.output / "response_times.csv";
    std::ofstream out = open_output(output_path);
    out << "task_set,task,predicted_response,simulated_response,deadline\n";

    const std::vector<double> targets{0.30, 0.40, 0.50, 0.60, 0.68, 0.72};
    std::size_t comparisons = 0;
    std::size_t agreeing = 0;
    for (std::size_t set_index = 0; set_index < targets.size(); ++set_index) {
        auto shares = deadlinelab::uunifast(4, targets[set_index],
                                             options.seed + 4241ULL * set_index);
        const std::vector<Time> periods{20, 40, 80, 160};
        std::vector<Task> tasks;
        for (std::size_t i = 0; i < periods.size(); ++i) {
            const Time execution = std::max<Time>(
                1, std::llround(shares[i] * static_cast<double>(periods[i])));
            tasks.push_back(Task{"S" + std::to_string(set_index + 1) + "_T" +
                                     std::to_string(i + 1),
                                 execution, periods[i], periods[i], 0,
                                 static_cast<int>(i + 1)});
        }
        tasks = deadlinelab::assign_rate_monotonic_priorities(tasks);
        const auto predictions = deadlinelab::fixed_priority_response_time_analysis(tasks);
        const auto simulation = deadlinelab::simulate(
            tasks, deadlinelab::Policy::RateMonotonic, 320);
        for (const auto& prediction : predictions) {
            if (!prediction.schedulable) {
                continue;
            }
            const auto stats = simulation.per_task.at(prediction.task_name);
            const auto task = std::find_if(tasks.begin(), tasks.end(), [&](const Task& item) {
                return item.name == prediction.task_name;
            });
            out << "set_" << set_index + 1 << ',' << prediction.task_name << ','
                << prediction.response_time << ',' << stats.worst_response_time << ','
                << task->relative_deadline << '\n';
            ++comparisons;
            agreeing += prediction.response_time == stats.worst_response_time ? 1U : 0U;
        }
    }
    close_output(out, output_path);

    const fs::path agreement_path = options.output / "response_agreement.txt";
    std::ofstream agreement = open_output(agreement_path);
    agreement << agreeing << '/' << comparisons << '\n';
    close_output(agreement, agreement_path);
    return agreeing;
}

std::vector<Task> above_bound_example() {
    // A harmonic implicit-deadline set with U=0.90. Its exact RTA result, rather
    // than the sufficient utilization bound, establishes schedulability.
    return deadlinelab::assign_rate_monotonic_priorities({
        {"fast_control", 20, 50, 50, 0, 0},
        {"mid_rate", 25, 100, 100, 0, 0},
        {"slow_service", 50, 200, 200, 0, 0},
    });
}

void write_task_csv(const std::vector<Task>& tasks, const fs::path& path) {
    std::ofstream out = open_output(path);
    out << "name,C,T,D,offset,priority\n";
    for (const auto& task : tasks) {
        out << task.name << ',' << task.execution_time << ',' << task.period << ','
            << task.relative_deadline << ',' << task.release_offset << ','
            << task.fixed_priority << '\n';
    }
    close_output(out, path);
}

void write_above_bound_experiment(const Options& options) {
    const auto tasks = above_bound_example();
    write_task_csv(tasks, options.output / "above_liu_layland_bound.csv");
    const auto bound = deadlinelab::liu_layland_bound(tasks.size());
    const auto utilization = deadlinelab::task_set_utilization(tasks);
    const auto simulation = deadlinelab::simulate(
        tasks, deadlinelab::Policy::RateMonotonic, 400);
    const fs::path output_path =
        options.output / "above_liu_layland_bound_result.csv";
    std::ofstream out = open_output(output_path);
    out << "utilization,liu_layland_bound,rta_schedulable,simulation_misses\n"
        << std::fixed << std::setprecision(6) << utilization << ',' << bound << ','
        << (all_response_times_schedulable(tasks) ? "true" : "false") << ','
        << simulation.deadline_misses << '\n';
    close_output(out, output_path);
}

std::vector<Task> robotics_workload() {
    // Synthetic examples only; these are not measurements from real hardware.
    return {
        {"IMU_sampling", 1, 10, 10, 0, 2},
        {"control_loop", 2, 20, 20, 0, 3},
        {"motor_communication", 2, 25, 25, 0, 4},
        {"safety_monitor", 1, 50, 50, 0, 1},
        {"telemetry_logging", 4, 100, 100, 7, 5},
    };
}

void write_robotics_run(const Options& options) {
    const auto result = deadlinelab::simulate(
        robotics_workload(), deadlinelab::Policy::RateMonotonic, 200);
    deadlinelab::write_trace_csv(result, options.output / "schedule_trace.csv");
    deadlinelab::write_summary_json(result, options.output / "summary.json");
}

void write_experiment_metadata(const Options& options, std::size_t agreements) {
    const auto above = above_bound_example();
    const auto above_sim = deadlinelab::simulate(
        above, deadlinelab::Policy::RateMonotonic, 400);
    const fs::path output_path = options.output / "experiment_summary.json";
    std::ofstream out = open_output(output_path);
    out << std::fixed << std::setprecision(6)
        << "{\n"
        << "  \"seed\": " << options.seed << ",\n"
        << "  \"sets_per_utilization_level\": " << options.sets_per_level << ",\n"
        << "  \"above_bound_example\": {\n"
        << "    \"utilization\": " << deadlinelab::task_set_utilization(above) << ",\n"
        << "    \"liu_layland_bound\": " << deadlinelab::liu_layland_bound(above.size()) << ",\n"
        << "    \"rta_schedulable\": "
        << (all_response_times_schedulable(above) ? "true" : "false") << ",\n"
        << "    \"simulation_deadline_misses\": " << above_sim.deadline_misses << "\n"
        << "  },\n"
        << "  \"response_time_exact_agreements\": " << agreements << "\n"
        << "}\n";
    close_output(out, output_path);
}

} // namespace

int main(int argc, char** argv) {
    try {
        const Options options = parse_options(argc, argv);
        fs::create_directories(options.output);
        write_schedulability_experiment(options);
        const auto agreements = write_response_time_experiment(options);
        write_above_bound_experiment(options);
        write_robotics_run(options);
        deadlinelab::write_priority_inversion_csv(
            {deadlinelab::run_priority_inversion_demo(false),
             deadlinelab::run_priority_inversion_demo(true)},
            options.output / "priority_inversion.csv");
        write_experiment_metadata(options, agreements);
        std::cout << "Wrote reproducible experiment data to " << options.output << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        return 1;
    }
}
