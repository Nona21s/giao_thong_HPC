#include "engine.hpp"
#include "scenario_io.hpp"
#include "scenario_path.hpp"

#include <QCoreApplication>
#include <QString>

#include <chrono>
#include <algorithm>
#include <cstdint>
#include <exception>
#include <fstream>
#include <iomanip>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

namespace {

template <typename Number>
Number parse_number(const std::string& value, const std::string& option) {
    if constexpr (!std::is_floating_point<Number>::value) {
        if (!value.empty() && value.front() == '-') {
            throw std::invalid_argument("Invalid value for " + option + ": " + value);
        }
    }
    std::size_t parsed = 0;
    Number result{};
    try {
        if constexpr (std::is_floating_point<Number>::value) {
            result = static_cast<Number>(std::stod(value, &parsed));
        } else {
            const unsigned long long parsed_number = std::stoull(value, &parsed);
            if (parsed_number > static_cast<unsigned long long>(std::numeric_limits<Number>::max())) {
                throw std::out_of_range("numeric value is too large");
            }
            result = static_cast<Number>(parsed_number);
        }
    } catch (const std::exception&) {
        throw std::invalid_argument("Invalid value for " + option + ": " + value);
    }
    if (parsed != value.size()) {
        throw std::invalid_argument("Invalid value for " + option + ": " + value);
    }
    return result;
}

std::vector<std::uint32_t> parse_number_list(const std::string& value,
                                             const std::string& option) {
    std::vector<std::uint32_t> result;
    std::size_t start = 0;
    while (start <= value.size()) {
        const std::size_t separator = value.find(',', start);
        const std::size_t end = separator == std::string::npos ? value.size() : separator;
        if (end == start) {
            throw std::invalid_argument("Empty item in " + option + " list");
        }
        const std::uint32_t item =
            parse_number<std::uint32_t>(value.substr(start, end - start), option);
        if (std::find(result.begin(), result.end(), item) != result.end()) {
            throw std::invalid_argument("Duplicate value in " + option + " list: "
                                        + std::to_string(item));
        }
        result.push_back(item);
        if (separator == std::string::npos) {
            break;
        }
        start = separator + 1;
    }
    return result;
}

std::string csv_escape(const std::string& value) {
    std::string escaped = "\"";
    for (char character : value) {
        if (character == '"') {
            escaped += "\"\"";
        } else {
            escaped += character;
        }
    }
    escaped += '"';
    return escaped;
}

void print_help() {
    std::cout
        << "Usage: traffic_benchmark [--scenario FILE] [--all-scenarios]\n"
        << "                         [--grid-sizes N,N,...] [--threads N,N,...]\n"
        << "                         [--steps N] [--repetitions N] [--output FILE.csv]\n"
        << "Runs sequential and selected OpenMP thread counts and writes metrics to CSV.\n";
}

} // namespace

int main(int argc, char* argv[]) {
    QCoreApplication application(argc, argv);
    Q_UNUSED(application);
    try {
        QString scenario_file;
        std::string output_path = "benchmark.csv";
        std::uint64_t steps_override = 0;
        bool has_steps_override = false;
        std::uint32_t repetitions = 3;
        bool all_scenarios = false;
        bool has_grid_sizes = false;
        std::vector<std::uint32_t> grid_sizes;
        std::vector<std::uint32_t> thread_counts{4};

        for (int index = 1; index < argc; ++index) {
            const std::string argument(argv[index]);
            if (argument == "--help" || argument == "-h") {
                print_help();
                return 0;
            }
            if (argument == "--all-scenarios") {
                all_scenarios = true;
                continue;
            }
            if (argument != "--scenario" && argument != "--steps"
                && argument != "--repetitions" && argument != "--output"
                && argument != "--grid-sizes" && argument != "--threads") {
                throw std::invalid_argument("Unknown option: " + argument);
            }
            if (index + 1 >= argc) {
                throw std::invalid_argument("Missing value after " + argument);
            }
            const std::string value(argv[++index]);
            if (argument == "--scenario") {
                scenario_file = QString::fromLocal8Bit(value.c_str());
            } else if (argument == "--steps") {
                steps_override = parse_number<std::uint64_t>(value, argument);
                has_steps_override = true;
            } else if (argument == "--repetitions") {
                repetitions = parse_number<std::uint32_t>(value, argument);
            } else if (argument == "--grid-sizes") {
                grid_sizes = parse_number_list(value, argument);
                has_grid_sizes = true;
            } else if (argument == "--threads") {
                thread_counts = parse_number_list(value, argument);
            } else {
                output_path = value;
            }
        }
        if (repetitions == 0 || repetitions > 1000) {
            throw std::invalid_argument("repetitions must be between 1 and 1000");
        }
        for (std::uint32_t thread_count : thread_counts) {
            if (thread_count == 0 || thread_count > 64) {
                throw std::invalid_argument("OpenMP thread counts must be between 1 and 64");
            }
        }
        for (std::uint32_t grid_size : grid_sizes) {
            if (grid_size < 50 || grid_size > 500) {
                throw std::invalid_argument("grid sizes must be between 50 and 500");
            }
        }

        const auto scenarios = traffic::load_scenarios(
            traffic::resolve_scenario_path(scenario_file));
        const std::size_t scenario_count = all_scenarios ? scenarios.size() : 1;
        for (std::size_t scenario_index = 0; scenario_index < scenario_count; ++scenario_index) {
            const auto& scenario = scenarios[scenario_index];
            const std::vector<std::uint32_t> sizes = has_grid_sizes
                ? grid_sizes
                : std::vector<std::uint32_t>{scenario.config.grid_size};
            for (std::uint32_t grid_size : sizes) {
                traffic::SimulationConfig config = scenario.config;
                config.grid_size = grid_size;
                if (has_steps_override) {
                    config.steps = steps_override;
                }
                const std::string validation_error = traffic::validate_config(config);
                if (!validation_error.empty()) {
                    throw std::invalid_argument(scenario.name.toStdString() + ": "
                                                + validation_error);
                }
            }
        }

        std::ofstream output(output_path, std::ios::out | std::ios::trunc);
        if (!output) {
            throw std::runtime_error("Cannot write benchmark output: " + output_path);
        }
        output << "scenario,grid_size,mode,threads,repeat,steps,elapsed_ms,departed,"
                  "average_wait_ticks,average_queue,seed,state_hash\n";
        output << std::fixed << std::setprecision(4);
        std::uint64_t row_count = 0;
        for (std::size_t scenario_index = 0; scenario_index < scenario_count; ++scenario_index) {
            const auto& scenario = scenarios[scenario_index];
            const std::vector<std::uint32_t> sizes = has_grid_sizes
                ? grid_sizes
                : std::vector<std::uint32_t>{scenario.config.grid_size};
            for (std::uint32_t grid_size : sizes) {
                for (std::uint32_t repetition = 1; repetition <= repetitions; ++repetition) {
                    traffic::SimulationConfig config = scenario.config;
                    config.grid_size = grid_size;
                    if (has_steps_override) {
                        config.steps = steps_override;
                    }
                    traffic::SimulationEngine engine(config);
                    const auto start = std::chrono::steady_clock::now();
                    engine.run_steps(config.steps);
                    const auto end = std::chrono::steady_clock::now();
                    const double elapsed_ms =
                        std::chrono::duration<double, std::milli>(end - start).count();
                    output << csv_escape(scenario.name.toStdString()) << ',' << grid_size
                           << ",sequential,1," << repetition << ',' << engine.tick() << ','
                           << elapsed_ms << ',' << engine.metrics().departed() << ','
                           << engine.metrics().average_waiting_time() << ','
                           << engine.metrics().average_queue_length() << ',' << config.seed << ','
                           << engine.state_hash() << '\n';
                    ++row_count;
                }
                for (std::uint32_t thread_count : thread_counts) {
                    for (std::uint32_t repetition = 1; repetition <= repetitions; ++repetition) {
                        traffic::SimulationConfig config = scenario.config;
                        config.grid_size = grid_size;
                        config.use_openmp = true;
                        config.openmp_threads = thread_count;
                        if (has_steps_override) {
                            config.steps = steps_override;
                        }
                        traffic::SimulationEngine engine(config);
                        const auto start = std::chrono::steady_clock::now();
                        engine.run_steps(config.steps);
                        const auto end = std::chrono::steady_clock::now();
                        const double elapsed_ms =
                            std::chrono::duration<double, std::milli>(end - start).count();
                        output << csv_escape(scenario.name.toStdString()) << ',' << grid_size
                               << ",openmp," << thread_count << ',' << repetition << ','
                               << engine.tick() << ',' << elapsed_ms << ','
                               << engine.metrics().departed() << ','
                               << engine.metrics().average_waiting_time() << ','
                               << engine.metrics().average_queue_length() << ',' << config.seed
                               << ',' << engine.state_hash() << '\n';
                        ++row_count;
                    }
                }
            }
        }
        if (!output) {
            throw std::runtime_error("Failed while writing benchmark output: " + output_path);
        }
        std::cout << "Wrote " << row_count << " benchmark rows to " << output_path << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "traffic_benchmark: " << error.what() << '\n';
        return 1;
    }
}
