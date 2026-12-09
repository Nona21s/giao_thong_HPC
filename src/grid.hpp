#pragma once

#include "rng.hpp"
#include "types.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <vector>

namespace traffic {

using RouteTable = std::array<std::array<std::vector<Position>, 3>, 4>;

class Grid {
public:
    Grid(std::uint32_t size, double initial_density, std::uint64_t seed)
        : size_(size), cells_(static_cast<std::size_t>(size) * size) {
        const RouteTable paths = routes(size_);
        const std::uint32_t entry_progress = size_ / 2 - 3;
        for (Approach approach : all_approaches) {
            for (Turn turn : all_turns) {
                const auto& route = paths[index_of(approach)][index_of(turn)];
                for (const Position point : route) {
                    road_offsets_.push_back(
                        static_cast<std::size_t>(point.second) * size_ + point.first);
                }
            }
        }
        std::sort(road_offsets_.begin(), road_offsets_.end());
        road_offsets_.erase(std::unique(road_offsets_.begin(), road_offsets_.end()),
                            road_offsets_.end());

        for (Approach approach : all_approaches) {
            for (std::uint32_t progress = 0; progress < entry_progress; ++progress) {
                const std::uint64_t key = 0x100000000ULL
                    + static_cast<std::uint64_t>(index_of(approach)) * size_ + progress;
                if (rng::event(seed, key, initial_density)) {
                    const Turn turn = turn_from_sample(
                        rng::unit_interval(seed, key ^ 0x400000000ULL));
                    const Position point =
                        paths[index_of(approach)][index_of(turn)][progress];
                    auto& target = cell(point.first, point.second);
                    if (!target.has_value()) {
                        target = Vehicle{0, key, 0, approach, turn, progress};
                    }
                }
            }
        }
    }

    std::uint32_t size() const noexcept {
        return size_;
    }

    static Position position(Approach approach, std::uint32_t progress,
                             std::uint32_t size) noexcept {
        const std::uint32_t center = size / 2;
        switch (approach) {
        case Approach::North: return {center - 2, progress};
        case Approach::East: return {size - 1 - progress, center - 2};
        case Approach::South: return {size - 1 - (center - 2), size - 1 - progress};
        case Approach::West: return {progress, size - 1 - (center - 2)};
        }
        return {};
    }

    Position position(Approach approach, std::uint32_t progress) const noexcept {
        return position(approach, progress, size_);
    }

    static std::vector<Position> path(Approach approach, Turn turn,
                                      std::uint32_t size) {
        const std::uint32_t center = size / 2;
        std::vector<Position> result;
        result.reserve(static_cast<std::size_t>(size) + 12);

        for (std::uint32_t y = 0; y <= center - 3; ++y) {
            result.push_back({center - 2, y});
        }

        switch (turn) {
        case Turn::Right:
            result.push_back({center - 2, center - 2});
            result.push_back({center - 3, center - 2});
            for (std::uint32_t x = center - 3; x > 0; --x) {
                result.push_back({x - 1, center - 2});
            }
            break;
        case Turn::Straight:
            for (std::uint32_t y = center - 2; y < size; ++y) {
                result.push_back({center - 2, y});
            }
            break;
        case Turn::Left:
            result.push_back({center - 2, center - 2});
            for (std::uint32_t x = center - 1; x <= center + 2; ++x) {
                result.push_back({x, center - 2});
            }
            for (std::uint32_t y = center - 1; y <= center + 2; ++y) {
                result.push_back({center + 2, y});
            }
            for (std::uint32_t x = center + 3; x < size; ++x) {
                result.push_back({x, center + 2});
            }
            break;
        }

        for (std::size_t rotation = 0; rotation < index_of(approach); ++rotation) {
            for (auto& point : result) {
                point = {size - 1 - point.second, point.first};
            }
        }
        return result;
    }

    static RouteTable routes(std::uint32_t size) {
        RouteTable result;
        for (Approach approach : all_approaches) {
            for (Turn turn : all_turns) {
                result[index_of(approach)][index_of(turn)] = path(approach, turn, size);
            }
        }
        return result;
    }

    const std::optional<Vehicle>& cell(std::uint32_t x, std::uint32_t y) const {
        return cells_.at(offset(x, y));
    }

    std::optional<Vehicle>& cell(std::uint32_t x, std::uint32_t y) {
        return cells_.at(offset(x, y));
    }

    const std::vector<std::optional<Vehicle>>& cells() const noexcept {
        return cells_;
    }

    const std::vector<std::size_t>& road_offsets() const noexcept {
        return road_offsets_;
    }

    static bool in_crossing(Approach, std::uint32_t progress,
                            std::uint32_t size) noexcept {
        const std::uint32_t center = size / 2;
        return progress >= center - 3 && progress <= center + 3;
    }

    void clear() noexcept {
        for (auto& current_cell : cells_) {
            current_cell.reset();
        }
    }

    void clear_road_cells() noexcept {
        for (std::size_t offset : road_offsets_) {
            cells_[offset].reset();
        }
    }

    void swap(Grid& other) noexcept {
        cells_.swap(other.cells_);
    }

    std::size_t vehicle_count() const noexcept {
        std::size_t count = 0;
        for (const auto& current_cell : cells_) {
            count += current_cell.has_value() ? 1U : 0U;
        }
        return count;
    }

    std::size_t road_vehicle_count() const noexcept {
        std::size_t count = 0;
        for (std::size_t offset : road_offsets_) {
            count += cells_[offset].has_value() ? 1U : 0U;
        }
        return count;
    }

    std::size_t stopped_count() const noexcept {
        std::size_t count = 0;
        for (const auto& current_cell : cells_) {
            count += current_cell.has_value() && current_cell->speed == 0 ? 1U : 0U;
        }
        return count;
    }

    std::size_t road_stopped_count() const noexcept {
        std::size_t count = 0;
        for (std::size_t offset : road_offsets_) {
            const auto& current_cell = cells_[offset];
            count += current_cell.has_value() && current_cell->speed == 0 ? 1U : 0U;
        }
        return count;
    }

    bool same_state(const Grid& other) const noexcept {
        return size_ == other.size_ && cells_ == other.cells_;
    }

private:
    std::size_t offset(std::uint32_t x, std::uint32_t y) const {
        if (x >= size_ || y >= size_) {
            throw std::out_of_range("Grid coordinates are outside the configured grid");
        }
        return static_cast<std::size_t>(y) * size_ + x;
    }

    std::uint32_t size_;
    std::vector<std::optional<Vehicle>> cells_;
    std::vector<std::size_t> road_offsets_;
};

} // namespace traffic
