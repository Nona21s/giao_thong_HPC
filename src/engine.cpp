#include "engine.hpp"

#include "rng.hpp"

#include <algorithm>
#include <array>
#include <numeric>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef _OPENMP
#include <omp.h>
#endif

namespace traffic {
namespace {

SimulationConfig checked_config(SimulationConfig config) {
    const std::string error = validate_config(config);
    if (!error.empty()) {
        throw std::invalid_argument(error);
    }
#ifndef _OPENMP
    if (config.use_openmp) {
        throw std::runtime_error("OpenMP was requested, but this build does not include OpenMP support");
    }
#endif
    return config;
}

bool inside_intersection(const Vehicle& vehicle,
                         const RouteTable& paths,
                         std::uint32_t size) {
    const auto& path = paths[index_of(vehicle.approach)][index_of(vehicle.turn)];
    if (vehicle.progress >= path.size()) {
        return false;
    }
    const Position point = path[vehicle.progress];
    const std::uint32_t center = size / 2;
    return point.first >= center - 3 && point.first <= center + 3
        && point.second >= center - 3 && point.second <= center + 3;
}

} // namespace

SimulationEngine::SimulationEngine(SimulationConfig config)
    : config_(checked_config(config)),
      current_(config_.grid_size, config_.initial_density, config_.seed),
      next_(config_.grid_size, 0.0, config_.seed),
      paths_(Grid::routes(config_.grid_size)),
      reserved_(static_cast<std::size_t>(config_.grid_size) * config_.grid_size, 0) {
    plans_.reserve(current_.road_offsets().size());
    order_.reserve(current_.road_offsets().size());
}

void SimulationEngine::step() {
    next_.clear_road_cells();
    std::array<std::uint64_t, 4> departures{};
    std::array<std::uint64_t, 4> departure_waits{};
    const SignalPhase phase = phase_at(tick_, config_);
    const std::uint32_t size = config_.grid_size;
    const std::uint32_t entry_progress = size / 2 - 3;
    plans_.clear();
    const auto& cells = current_.cells();
    const auto& road_offsets = current_.road_offsets();
    for (std::size_t offset : road_offsets) {
        if (!cells[offset].has_value()) {
            continue;
        }
        plans_.push_back({*cells[offset], 0});
    }

    int effective_threads = 1;
#ifdef _OPENMP
    effective_threads = config_.openmp_threads == 0
        ? omp_get_max_threads()
        : static_cast<int>(config_.openmp_threads);
#endif
#ifdef _OPENMP
#pragma omp parallel for schedule(static) num_threads(effective_threads) if(config_.use_openmp)
#endif
    for (int plan_index = 0; plan_index < static_cast<int>(plans_.size()); ++plan_index) {
        MovePlan& plan = plans_[static_cast<std::size_t>(plan_index)];
        Vehicle& vehicle = plan.vehicle;
        const auto& path = paths_[index_of(vehicle.approach)][index_of(vehicle.turn)];
        std::uint32_t speed = std::min(vehicle.speed + 1U, config_.max_speed);
        const std::uint64_t random_key = 0x300000000ULL
            ^ (tick_ * 0x9e3779b97f4a7c15ULL) ^ vehicle.id;
        if (speed > 0
            && rng::event(config_.seed, random_key, config_.random_slowdown_probability)) {
            --speed;
        }

        for (std::uint32_t distance = 1; distance <= speed; ++distance) {
            const std::uint64_t ahead = static_cast<std::uint64_t>(vehicle.progress) + distance;
            if (ahead >= path.size()) {
                break;
            }
            const Position ahead_point = path[static_cast<std::size_t>(ahead)];
            if (current_.cell(ahead_point.first, ahead_point.second).has_value()) {
                speed = distance - 1;
                break;
            }
        }

        if (vehicle.progress < entry_progress && !is_green(vehicle.approach, phase)) {
            const std::uint32_t distance_to_stop =
                entry_progress - 1 - vehicle.progress;
            speed = std::min(speed, distance_to_stop);
        }
        plan.speed = speed;
    }

    order_.resize(plans_.size());
    std::iota(order_.begin(), order_.end(), 0);
    std::sort(order_.begin(), order_.end(),
              [this, phase, size](std::size_t left, std::size_t right) {
        const Vehicle& a = plans_[left].vehicle;
        const Vehicle& b = plans_[right].vehicle;
        const bool a_inside = inside_intersection(a, paths_, size);
        const bool b_inside = inside_intersection(b, paths_, size);
        if (a_inside != b_inside) {
            return a_inside;
        }
        const bool a_green = is_green(a.approach, phase);
        const bool b_green = is_green(b.approach, phase);
        if (a_green != b_green) {
            return a_green;
        }
        if (a.progress != b.progress) {
            return a.progress > b.progress;
        }
        if (a.approach != b.approach) {
            return index_of(a.approach) < index_of(b.approach);
        }
        return a.id < b.id;
    });

    for (std::size_t offset : road_offsets) {
        reserved_[offset] = 0;
    }
    for (std::size_t plan_index : order_) {
        MovePlan& plan = plans_[plan_index];
        Vehicle vehicle = plan.vehicle;
        const std::size_t direction_index = index_of(vehicle.approach);
        const auto& path = paths_[direction_index][index_of(vehicle.turn)];
        std::uint32_t speed = plan.speed;

        for (std::uint32_t distance = 1; distance <= speed; ++distance) {
            const std::uint64_t destination_progress =
                static_cast<std::uint64_t>(vehicle.progress) + distance;
            if (destination_progress >= path.size()) {
                break;
            }
            const Position point = path[static_cast<std::size_t>(destination_progress)];
            const std::size_t offset = static_cast<std::size_t>(point.second) * size + point.first;
            if (reserved_[offset] != 0) {
                speed = distance - 1;
                break;
            }
        }

        const std::uint32_t last_path_step = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(speed,
                path.size() - 1U - vehicle.progress));
        for (std::uint32_t distance = 1; distance <= last_path_step; ++distance) {
            const Position point = path[vehicle.progress + distance];
            reserved_[static_cast<std::size_t>(point.second) * size + point.first] = 1;
        }

        if (static_cast<std::uint64_t>(vehicle.progress) + speed >= path.size()) {
            ++departures[direction_index];
            departure_waits[direction_index] += vehicle.waiting_ticks;
            continue;
        }

        if (speed == 0) {
            ++vehicle.waiting_ticks;
        }
        vehicle.speed = speed;
        vehicle.progress += speed;
        const Position destination = path[vehicle.progress];
        next_.cell(destination.first, destination.second) = vehicle;
    }

    for (Approach direction : all_approaches) {
        const std::size_t direction_index = index_of(direction);
        const std::uint64_t arrival_key = 0x200000000ULL
            + tick_ * 4ULL + direction_index;
        const auto& entrance_path = paths_[direction_index][index_of(Turn::Straight)];
        const Position entrance = entrance_path.front();
        auto& entrance_cell = next_.cell(entrance.first, entrance.second);
        if (!entrance_cell.has_value()
            && rng::event(config_.seed, arrival_key, config_.arrival_rate)) {
            const Turn turn = turn_from_sample(
                rng::unit_interval(config_.seed, arrival_key ^ 0x400000000ULL));
            entrance_cell = Vehicle{
                0, arrival_key | (1ULL << 63U), 0, direction, turn, 0
            };
        }
    }

    for (std::size_t direction = 0; direction < departures.size(); ++direction) {
        metrics_.record_departures(departures[direction], departure_waits[direction]);
    }
    current_.swap(next_);
    metrics_.record_queue(static_cast<std::uint64_t>(current_.road_stopped_count()));
    ++tick_;
}

void SimulationEngine::run_steps(std::uint64_t count) {
    for (std::uint64_t step_index = 0; step_index < count; ++step_index) {
        step();
    }
}

const SimulationConfig& SimulationEngine::config() const noexcept {
    return config_;
}

const Grid& SimulationEngine::grid() const noexcept {
    return current_;
}

const TrafficMetrics& SimulationEngine::metrics() const noexcept {
    return metrics_;
}

std::uint64_t SimulationEngine::tick() const noexcept {
    return tick_;
}

SignalPhase SimulationEngine::current_phase() const noexcept {
    return phase_at(tick_, config_);
}

std::uint64_t SimulationEngine::state_hash() const noexcept {
    std::uint64_t hash = 14695981039346656037ULL;
    const auto mix_byte = [&hash](std::uint8_t byte) {
        hash ^= byte;
        hash *= 1099511628211ULL;
    };

    for (unsigned int shift = 0; shift < 64; shift += 8) {
        mix_byte(static_cast<std::uint8_t>((tick_ >> shift) & 0xffU));
    }
    for (unsigned int shift = 0; shift < 32; shift += 8) {
        mix_byte(static_cast<std::uint8_t>((config_.grid_size >> shift) & 0xffU));
    }
    for (const auto& cell : current_.cells()) {
        mix_byte(cell.has_value() ? 1U : 0U);
        if (!cell.has_value()) {
            continue;
        }
        for (unsigned int shift = 0; shift < 64; shift += 8) {
            mix_byte(static_cast<std::uint8_t>((cell->id >> shift) & 0xffU));
            mix_byte(static_cast<std::uint8_t>((cell->waiting_ticks >> shift) & 0xffU));
        }
        for (unsigned int shift = 0; shift < 32; shift += 8) {
            mix_byte(static_cast<std::uint8_t>((cell->speed >> shift) & 0xffU));
            mix_byte(static_cast<std::uint8_t>((cell->progress >> shift) & 0xffU));
        }
        mix_byte(static_cast<std::uint8_t>(cell->approach));
        mix_byte(static_cast<std::uint8_t>(cell->turn));
    }
    return hash;
}

} // namespace traffic
