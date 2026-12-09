#include "config.hpp"
#include "engine.hpp"
#include "grid.hpp"
#include "model.hpp"

#include <array>
#include <exception>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void test_configuration_validation() {
    traffic::SimulationConfig config;
    require(traffic::validate_config(config).empty(), "default configuration should be valid");
    require(config.grid_size == 500, "default world should be a 500 by 500 grid");
    require(config.max_speed == 5, "default maximum speed should be five cells per tick");
    require(config.random_slowdown_probability == 0.1,
            "default NaSch slowdown probability should be 0.1");
    require(config.openmp_threads == 0,
            "OpenMP thread count should default to the runtime setting");

    config.arrival_rate = 1.1;
    require(!traffic::validate_config(config).empty(), "arrival rate above 1 should be rejected");

    config.arrival_rate = 0.2;
    config.grid_size = 49;
    require(!traffic::validate_config(config).empty(), "grid smaller than 50 should be rejected");

    config.grid_size = 500;
    config.random_slowdown_probability = -0.1;
    require(!traffic::validate_config(config).empty(), "negative slowdown probability should be rejected");

    config.random_slowdown_probability = 0.1;
    config.openmp_threads = 65;
    require(!traffic::validate_config(config).empty(), "more than 64 OpenMP threads should be rejected");
    config.openmp_threads = 0;
    require(traffic::validate_config(config).empty(), "runtime-default OpenMP threads should be valid");
}

void test_grid_is_two_dimensional() {
    traffic::Grid grid(500, 0.0, 7);
    require(grid.size() == 500, "grid width should be 500 cells");
    require(grid.cells().size() == 250000, "grid should store all 250000 cells");
    require(grid.vehicle_count() == 0, "empty grid should contain no vehicles");
    grid.cell(0, 0) = traffic::Vehicle{0, 1, 0, traffic::Approach::North};
    require(grid.vehicle_count() == 1 && grid.stopped_count() == 1,
            "public whole-grid counters should preserve their existing semantics");
    require(grid.road_vehicle_count() == 0 && grid.road_stopped_count() == 0,
            "road-only counters should ignore cells outside valid routes");
}

void test_turn_paths_are_connected_and_exit_on_their_selected_arms() {
    const std::uint32_t size = 50;
    const std::uint32_t center = size / 2;
    for (traffic::Approach approach : traffic::all_approaches) {
        for (traffic::Turn turn : traffic::all_turns) {
            const auto path = traffic::Grid::path(approach, turn, size);
            require(!path.empty(), "every movement should have a path");
            std::vector<bool> visited(static_cast<std::size_t>(size) * size, false);
            for (std::size_t index = 0; index < path.size(); ++index) {
                const auto point = path[index];
                require(point.first < size && point.second < size,
                        "turn path must stay inside the grid");
                const std::size_t offset =
                    static_cast<std::size_t>(point.second) * size + point.first;
                require(!visited[offset], "turn path must not revisit a cell");
                visited[offset] = true;
                if (index > 0) {
                    const auto previous = path[index - 1];
                    const std::uint32_t distance =
                        (point.first > previous.first ? point.first - previous.first
                                                       : previous.first - point.first)
                        + (point.second > previous.second ? point.second - previous.second
                                                          : previous.second - point.second);
                    require(distance == 1, "adjacent path cells must be connected");
                }
            }

            std::size_t exit_arm = traffic::index_of(approach);
            if (turn == traffic::Turn::Left) {
                exit_arm = (exit_arm + 1) % 4;
            } else if (turn == traffic::Turn::Straight) {
                exit_arm = (exit_arm + 2) % 4;
            } else {
                exit_arm = (exit_arm + 3) % 4;
            }
            const auto exit = path.back();
            switch (static_cast<traffic::Approach>(exit_arm)) {
            case traffic::Approach::North:
                require(exit.second == 0, "northbound movement should exit at the north edge");
                break;
            case traffic::Approach::East:
                require(exit.first == size - 1, "eastbound movement should exit at the east edge");
                break;
            case traffic::Approach::South:
                require(exit.second == size - 1, "southbound movement should exit at the south edge");
                break;
            case traffic::Approach::West:
                require(exit.first == 0, "westbound movement should exit at the west edge");
                break;
            }
            require(path[center - 3] == traffic::Grid::position(
                        approach, center - 3, size),
                    "all turn paths should share the same approach lane");
        }
    }
}

void test_fixed_signal_cycle() {
    traffic::SimulationConfig config;
    config.north_south_green_ticks = 2;
    config.east_west_green_ticks = 3;
    require(traffic::phase_at(0, config) == traffic::SignalPhase::NorthSouth, "cycle should start N/S green");
    require(traffic::phase_at(1, config) == traffic::SignalPhase::NorthSouth, "N/S phase duration should be honored");
    require(traffic::phase_at(2, config) == traffic::SignalPhase::EastWest, "E/W phase should follow N/S");
    require(traffic::phase_at(4, config) == traffic::SignalPhase::EastWest, "E/W phase duration should be honored");
    require(traffic::phase_at(5, config) == traffic::SignalPhase::NorthSouth, "signal cycle should repeat");
}

void test_red_signal_holds_vehicles() {
    traffic::SimulationConfig config;
    config.grid_size = 50;
    config.steps = 1;
    config.arrival_rate = 0.0;
    config.initial_density = 1.0;
    traffic::SimulationEngine engine(config);

    const std::uint32_t stop_progress = config.grid_size / 2 - 4;
    const traffic::Position east_stop = engine.grid().position(traffic::Approach::East, stop_progress);
    const auto vehicle_before = engine.grid().cell(east_stop.first, east_stop.second);
    require(vehicle_before.has_value(), "initial density should place an eastbound approach vehicle");

    engine.step();

    const traffic::Position east_after = engine.grid().position(traffic::Approach::East, stop_progress);
    const auto& stopped = engine.grid().cell(east_after.first, east_after.second);
    require(stopped.has_value(), "red signal should keep the front vehicle before the crossing");
    require(stopped->speed == 0, "red signal should stop the vehicle");
    require(stopped->waiting_ticks == 1, "stopped vehicle should accrue one waiting tick");
}

void test_green_signal_releases_front_vehicle() {
    traffic::SimulationConfig config;
    config.grid_size = 50;
    config.steps = 1;
    config.arrival_rate = 0.0;
    config.initial_density = 1.0;
    config.random_slowdown_probability = 0.0;
    traffic::SimulationEngine engine(config);

    engine.step();

    const std::uint32_t crossing_progress = config.grid_size / 2 - 3;
    const traffic::Position north_crossing =
        engine.grid().position(traffic::Approach::North, crossing_progress);
    require(engine.grid().cell(north_crossing.first, north_crossing.second).has_value(),
            "green signal should let a north approach vehicle enter the crossing");
}

void test_nasch_acceleration_and_slowdown() {
    traffic::SimulationConfig config;
    config.grid_size = 50;
    config.arrival_rate = 1.0;
    config.initial_density = 0.0;
    config.random_slowdown_probability = 0.0;
    traffic::SimulationEngine engine(config);

    const std::uint64_t vehicle_id = (1ULL << 63U) | 0x200000000ULL;
    engine.run_steps(4);

    bool reached_expected_speed = false;
    for (const auto& cell : engine.grid().cells()) {
        if (cell.has_value() && cell->id == vehicle_id) {
            reached_expected_speed = cell->speed == 3;
            break;
        }
    }
    require(reached_expected_speed,
            "vehicle should accelerate by one cell per tick under free-flow NaSch conditions");

    config.random_slowdown_probability = 1.0;
    traffic::SimulationEngine slowed(config);
    slowed.step();
    slowed.step();
    const auto& stopped = slowed.grid().cell(
        traffic::Grid::path(traffic::Approach::North, traffic::Turn::Straight,
                           config.grid_size).front().first,
        traffic::Grid::path(traffic::Approach::North, traffic::Turn::Straight,
                           config.grid_size).front().second);
    require(stopped.has_value() && stopped->id == vehicle_id && stopped->speed == 0,
            "slowdown probability of one should stop the vehicle deterministically");
}

void test_seed_reproducibility() {
    traffic::SimulationConfig config;
    config.grid_size = 100;
    config.steps = 160;
    config.seed = 987654;

    traffic::SimulationEngine first(config);
    traffic::SimulationEngine second(config);
    first.run_steps(config.steps);
    second.run_steps(config.steps);

    require(first.state_hash() == 18302933733561955995ULL,
            "optimized engine should preserve the baseline fixed-seed state hash");
    require(first.state_hash() == second.state_hash(), "same seed should reproduce the same state");
    require(first.metrics().departed() == second.metrics().departed(),
            "same seed should reproduce throughput");
    require(first.metrics().average_waiting_time() == second.metrics().average_waiting_time(),
            "same seed should reproduce average wait");
}

void test_turning_vehicles_complete_their_routes() {
    traffic::SimulationConfig config;
    config.grid_size = 50;
    config.steps = 250;
    config.arrival_rate = 0.08;
    config.initial_density = 0.0;
    config.random_slowdown_probability = 0.0;
    config.north_south_green_ticks = 10;
    config.east_west_green_ticks = 10;
    traffic::SimulationEngine engine(config);
    std::array<bool, 3> observed_turns{};

    for (std::uint64_t tick = 0; tick < config.steps; ++tick) {
        engine.step();
        for (const auto& cell : engine.grid().cells()) {
            if (cell.has_value()) {
                observed_turns[traffic::index_of(cell->turn)] = true;
            }
        }
    }

    require(observed_turns[traffic::index_of(traffic::Turn::Left)]
                && observed_turns[traffic::index_of(traffic::Turn::Straight)]
                && observed_turns[traffic::index_of(traffic::Turn::Right)],
            "arriving vehicles should use all three turn choices");
    require(engine.metrics().departed() > 0,
            "vehicles should complete their selected paths and leave the grid");
}

void test_openmp_matches_sequential() {
    traffic::SimulationConfig sequential_config;
    sequential_config.grid_size = 100;
    sequential_config.steps = 250;
    sequential_config.seed = 13579;
    traffic::SimulationEngine sequential(sequential_config);
    sequential.run_steps(sequential_config.steps);
    for (std::uint32_t thread_count : {1U, 2U, 4U, 8U}) {
        traffic::SimulationConfig parallel_config = sequential_config;
        parallel_config.use_openmp = true;
        parallel_config.openmp_threads = thread_count;
        traffic::SimulationEngine parallel(parallel_config);
        parallel.run_steps(parallel_config.steps);

        require(sequential.grid().same_state(parallel.grid()),
                "OpenMP and sequential modes should have identical cell state");
        require(sequential.state_hash() == parallel.state_hash(),
                "OpenMP and sequential modes should have identical state hashes");
        require(sequential.metrics().departed() == parallel.metrics().departed(),
                "OpenMP and sequential modes should have identical throughput");
        require(sequential.metrics().average_waiting_time()
                    == parallel.metrics().average_waiting_time(),
                "OpenMP and sequential modes should have identical average wait");
    }
}

void test_crossing_never_duplicates_vehicles() {
    traffic::SimulationConfig config;
    config.grid_size = 50;
    config.steps = 150;
    config.arrival_rate = 1.0;
    config.initial_density = 1.0;
    config.north_south_green_ticks = 3;
    config.east_west_green_ticks = 3;
    traffic::SimulationEngine engine(config);
    std::array<std::array<std::vector<traffic::Position>, 3>, 4> paths;
    for (traffic::Approach approach : traffic::all_approaches) {
        for (traffic::Turn turn : traffic::all_turns) {
            paths[traffic::index_of(approach)][traffic::index_of(turn)] =
                traffic::Grid::path(approach, turn, config.grid_size);
        }
    }

    for (std::uint64_t tick = 0; tick < config.steps; ++tick) {
        engine.step();
        std::unordered_map<std::uint64_t, std::size_t> vehicle_offsets;
        std::size_t offset = 0;
        for (const auto& cell : engine.grid().cells()) {
            if (cell.has_value()) {
                const auto inserted = vehicle_offsets.emplace(cell->id, offset);
                if (!inserted.second) {
                    const std::size_t first = inserted.first->second;
                    throw std::runtime_error("vehicle " + std::to_string(cell->id)
                        + " duplicated at tick " + std::to_string(tick + 1)
                        + " first x=" + std::to_string(first % config.grid_size)
                        + " y=" + std::to_string(first / config.grid_size)
                        + " x=" + std::to_string(offset % config.grid_size)
                        + " y=" + std::to_string(offset / config.grid_size));
                }
                const auto& path =
                    paths[traffic::index_of(cell->approach)][traffic::index_of(cell->turn)];
                require(cell->progress < path.size(),
                        "vehicle progress should remain within its selected route");
                require(path[cell->progress]
                            == traffic::Position{
                                static_cast<std::uint32_t>(offset % config.grid_size),
                                static_cast<std::uint32_t>(offset / config.grid_size)},
                        "vehicle position should match its selected route progress");
            }
            ++offset;
        }
    }
}

void test_empty_scenario_stays_empty() {
    traffic::SimulationConfig config;
    config.grid_size = 50;
    config.steps = 40;
    config.arrival_rate = 0.0;
    config.initial_density = 0.0;
    traffic::SimulationEngine engine(config);
    engine.run_steps(config.steps);
    require(engine.grid().vehicle_count() == 0, "zero density and zero arrivals should remain empty");
    require(engine.metrics().departed() == 0, "empty scenario should have no throughput");
    require(engine.metrics().average_queue_length() == 0.0, "empty scenario should have zero queue");
}

} // namespace

int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests{
        {"configuration validation", test_configuration_validation},
        {"two-dimensional grid", test_grid_is_two_dimensional},
        {"connected turn paths", test_turn_paths_are_connected_and_exit_on_their_selected_arms},
        {"fixed signal cycle", test_fixed_signal_cycle},
        {"red signal", test_red_signal_holds_vehicles},
        {"green signal", test_green_signal_releases_front_vehicle},
        {"NaSch acceleration and slowdown", test_nasch_acceleration_and_slowdown},
        {"seed reproducibility", test_seed_reproducibility},
        {"turning route completion", test_turning_vehicles_complete_their_routes},
        {"OpenMP parity", test_openmp_matches_sequential},
        {"crossing vehicle uniqueness", test_crossing_never_duplicates_vehicles},
        {"empty scenario", test_empty_scenario_stays_empty}
    };

    std::size_t failed = 0;
    for (const auto& test : tests) {
        try {
            test.second();
            std::cout << "[PASS] " << test.first << '\n';
        } catch (const std::exception& error) {
            ++failed;
            std::cerr << "[FAIL] " << test.first << ": " << error.what() << '\n';
        }
    }
    std::cout << tests.size() - failed << '/' << tests.size() << " tests passed\n";
    return failed == 0 ? 0 : 1;
}
