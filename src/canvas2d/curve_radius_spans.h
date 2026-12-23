/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

namespace canvas2d {

struct CurveRadiusEvent {
    double distance;
    double radius;
    bool explicit_radius;
    std::string_view flag;
};

template<class Event, class ReadEvent, class Visit>
void visit_curve_radius_spans(const std::vector<const Event*>& events, double route_end,
                              ReadEvent read, Visit visit) {
    double inherited = 0.0;
    for (std::size_t index = 0; index < events.size(); ++index) {
        const CurveRadiusEvent from = read(*events[index]);
        if (from.explicit_radius) inherited = from.radius;
        const std::size_t next = index + 1;
        if (next == events.size()) {
            visit(from, route_end, inherited, inherited, false, *events[index]);
            continue;
        }
        const CurveRadiusEvent to = read(*events[next]);
        const bool transition = to.explicit_radius && (to.flag == "i" || from.flag == "bt");
        visit(from, to.distance, inherited, transition ? to.radius : inherited, transition,
              *events[transition ? next : index]);
    }
}

} // namespace canvas2d
