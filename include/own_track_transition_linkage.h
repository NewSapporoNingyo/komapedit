/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#pragma once

#include <algorithm>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

// Curve/Gradient BeginTransition belongs to the next source-order statement
// that consumes it. Keep this model-independent so parser validation, editing,
// and every canvas use exactly the same pairing semantics.
namespace own_track_transition_linkage {

enum class EventKind {
    CurveBeginTransition,
    CurveBegin,
    CurveBeginCircular,
    CurveEnd,
    CurveOther,
    GradientBeginTransition,
    GradientBegin,
    GradientEnd,
};

struct Event {
    size_t source_index = 0;
    int order = 0;
    int argument_count = 0;
    EventKind kind = EventKind::CurveOther;
};

struct Pair {
    size_t transition_source_index = 0;
    size_t primary_source_index = 0;
};

struct Linkage {
    std::vector<Pair> pairs;
    std::vector<size_t> orphan_transition_source_indices;
};

inline bool consumes_curve_transition(const Event& event) {
    return (event.kind == EventKind::CurveBegin && event.argument_count == 2) ||
        event.kind == EventKind::CurveBeginCircular ||
        event.kind == EventKind::CurveEnd;
}

inline bool consumes_gradient_transition(const Event& event) {
    return event.kind == EventKind::GradientBegin ||
        event.kind == EventKind::GradientEnd;
}

struct PairingState {
    enum class Action { None, Begin, Consume };
    struct Step {
        Action action;
        std::optional<size_t> previous;
    };

    Step advance(const Event& event) {
        if (event.kind == EventKind::CurveBeginTransition) {
            return {Action::Begin, std::exchange(curve, event.source_index)};
        }
        if (event.kind == EventKind::GradientBeginTransition) {
            return {Action::Begin, std::exchange(gradient, event.source_index)};
        }
        if (consumes_curve_transition(event)) {
            return {Action::Consume, std::exchange(curve, std::nullopt)};
        }
        if (consumes_gradient_transition(event)) {
            return {Action::Consume, std::exchange(gradient, std::nullopt)};
        }
        return {Action::None, std::nullopt};
    }

    std::optional<size_t> curve;
    std::optional<size_t> gradient;
};

inline Linkage pair_transitions(std::vector<Event> events) {
    std::stable_sort(events.begin(), events.end(), [](const Event& left, const Event& right) {
        if (left.order != right.order) return left.order < right.order;
        return left.source_index < right.source_index;
    });

    Linkage result;
    PairingState state;
    for (const Event& event : events) {
        const auto step = state.advance(event);
        if (!step.previous) continue;
        if (step.action == PairingState::Action::Begin) {
            result.orphan_transition_source_indices.push_back(*step.previous);
        } else {
            result.pairs.push_back(Pair{*step.previous, event.source_index});
        }
    }
    if (state.curve) result.orphan_transition_source_indices.push_back(*state.curve);
    if (state.gradient) result.orphan_transition_source_indices.push_back(*state.gradient);
    return result;
}

} // namespace own_track_transition_linkage
