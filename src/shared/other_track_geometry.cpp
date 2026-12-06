/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Portions derived from kobushi-trackviewer, Copyright (c) 2021-2024
 * konawasabi. Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#include "other_track_geometry.h"
#include "track_event_cursor.h"

#include <cmath>

namespace other_track_geometry {

PositionFields position_fields(std::string_view method, std::size_t count) {
    if (method == "Track.Position") return {0, 1};
    if (count && method == "Track.X.Interpolate") return {0, std::nullopt};
    if (count && method == "Track.Y.Interpolate") return {std::nullopt, 0};
    return {};
}

StatementEvents statement_events(std::string_view method, const Arguments& args,
                                 double distance) {
    StatementEvents result{};
    const auto add = [&](std::string_view key, std::optional<double> value,
                         std::string_view flag = {}) {
        result.items[result.count++] = {distance, key, {value}, flag};
    };
    if (method == "Track.Position") {
        add("x.position", args[0].value_or(0.0));
        add("x.radius", args[2].value_or(0.0));
        add("y.position", args[1].value_or(0.0));
        add("y.radius", args[3].value_or(0.0));
    } else if (method == "Track.X.Interpolate") {
        add("x.position", args[0]);
        add("x.radius", args[1]);
    } else if (method == "Track.Y.Interpolate") {
        add("y.position", args[0]);
        add("y.radius", args[1]);
    } else if (method == "Track.Gauge" || method == "Track.Cant.SetGauge") {
        add("gauge", args[0]);
    } else if (method == "Track.Cant.SetCenter") {
        add("center", args[0]);
    } else if (method == "Track.Cant.SetFunction") {
        add("interpolate_func", args[0].value_or(0.0) == 0.0 ? 0.0 : 1.0);
    } else if (method == "Track.Cant.BeginTransition") {
        add("cant", std::nullopt, "bt");
    } else if (method == "Track.Cant.End") {
        add("cant", 0.0, "i");
    } else {
        add("cant", args[0], "i");
    }
    return result;
}

namespace {

double relative_position(double length, double radius, double a, double b, double along) {
    if (length == 0.0) return b;
    if (radius != 0.0) {
        const double sine = std::sqrt(length * length + (b - a) * (b - a)) / (2.0 * radius);
        if (std::fabs(sine) <= 1.0) {
            const double angle = std::asin(sine) - std::atan((b - a) / length);
            const double x0 = radius * std::sin(angle);
            const double y0 = a + radius * std::cos(angle);
            return y0 - radius * std::cos(std::asin((along - x0) / radius));
        }
    }
    return (b - a) / length * along + a;
}

using own_track_geometry::TrackPointer;

struct Channel {
    TrackPointer<Event> cursor;
    double previous;
    double next;

    Channel(const std::vector<Event>& events, std::string_view key, double initial = 0.0)
        : cursor(events, key),
          previous(cursor.next() < 0 ? initial :
                   cursor.event(cursor.next()).value.number.value_or(initial)),
          next(previous) {}

    void advance_before(double distance) {
        while (cursor.over_nextpoint(distance)) {
            cursor.seeknext();
            previous = next;
            if (cursor.next() >= 0) {
                next = cursor.event(cursor.next()).value.number.value_or(previous);
            }
        }
    }

    void advance_at(double distance) {
        while (cursor.on_nextpoint(distance)) {
            cursor.seeknext();
            previous = next;
            if (cursor.next() >= 0) {
                next = cursor.event(cursor.next()).value.number.value_or(previous);
            }
        }
    }

    double position(double distance, double radius) const {
        if (cursor.last() < 0 || cursor.next() < 0) return previous;
        const double first = cursor.event(cursor.last()).distance;
        const double last = cursor.event(cursor.next()).distance;
        return relative_position(last - first, radius, previous, next, distance - first);
    }
};

} // namespace

std::vector<double> sample(const std::vector<Event>& events, const double* own,
                           std::size_t rows, std::size_t stride) {
    Channel x(events, "x.position");
    Channel rx(events, "x.radius");
    Channel y(events, "y.position");
    Channel ry(events, "y.radius");
    Channel function(events, "interpolate_func", 1.0);
    Channel center(events, "center");
    Channel gauge(events, "gauge");
    Channel cant(events, "cant");
    own_track_geometry::CantProcessor cant_processor(cant.cursor, cant.previous);

    std::vector<double> result;
    result.reserve(rows * columns);
    for (std::size_t row = 0; row < rows; ++row) {
        const double* point = own + row * stride;
        const double distance = point[0];
        x.advance_before(distance);
        rx.advance_before(distance);
        y.advance_before(distance);
        ry.advance_before(distance);
        function.advance_at(distance);
        center.advance_at(distance);
        gauge.advance_at(distance);

        const double lateral = x.position(distance, rx.previous);
        const double height = y.position(distance, ry.previous);
        const bool sine = function.previous == 0.0;
        result.insert(result.end(), {
            distance, point[1] - std::sin(point[4]) * lateral,
            point[2] + std::cos(point[4]) * lateral, point[3] + height,
            function.previous, cant_processor.process(distance, sine),
            center.previous, gauge.previous});
    }
    return result;
}

} // namespace other_track_geometry
