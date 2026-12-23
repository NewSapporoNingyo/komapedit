/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Portions derived from kobushi-trackviewer, Copyright (c) 2021-2024
 * konawasabi. Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

namespace other_track_geometry {

using Arguments = std::array<std::optional<double>, 4>;

struct PositionFields {
    std::optional<std::size_t> x;
    std::optional<std::size_t> y;
};

struct Event {
    double distance = 0.0;
    std::string_view key;
    struct Value {
        std::optional<double> number;
        bool is_continue() const { return !number; }
        friend double as_number(const Value& value) { return *value.number; }
    } value;
    std::string_view flag;
};

struct StatementEvents {
    std::array<Event, 4> items;
    std::size_t count = 0;
    auto begin() const { return items.begin(); }
    auto end() const { return items.begin() + count; }
};

PositionFields position_fields(std::string_view method, std::size_t count);
StatementEvents statement_events(std::string_view method, const Arguments& arguments,
                                 double distance);
inline constexpr std::size_t columns = 8;
std::vector<double> sample(const std::vector<Event>& events, const double* own,
                           std::size_t rows, std::size_t stride);

} // namespace other_track_geometry
