/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#include "scenario_draft.h"
#include "kme.h"
#include "maploader.h"

#include <algorithm>
#include <memory>
#include <stdexcept>
#include <tuple>

namespace {

ScenarioPreview copy_scenario_draft(const KvScenarioSnapshot* snapshot) {
    if (!snapshot) throw std::runtime_error(kv_get_last_error());
    const std::unique_ptr<const KvScenarioSnapshot, decltype(&kv_free_scenario_snapshot)> owner(
        snapshot, kv_free_scenario_snapshot);
    return hydrate_scenario_snapshot(*owner);
}

KvUtf8View view(const std::string& text) {
    return {text.data(), static_cast<std::uint64_t>(text.size())};
}

std::vector<KvScenarioEditPathRow> candidate_views(const std::vector<ScenarioPreviewPath>& paths) {
    std::vector<KvScenarioEditPathRow> rows;
    rows.reserve(paths.size());
    for (const auto& path : paths) {
        rows.push_back({view(path.path), path.weight, path.has_explicit_weight ? 1u : 0u, 0u});
    }
    return rows;
}

} // namespace

ScenarioPreview load_scenario_draft(const std::string& path) {
    return copy_scenario_draft(kv_load_scenario_snapshot(path.c_str(), KV_SCENARIO_SNAPSHOT_VERSION));
}

ScenarioPreview save_scenario_draft(const std::string& path, const ScenarioPreview& draft) {
    const auto routes = candidate_views(draft.routes);
    const auto vehicles = candidate_views(draft.vehicles);
    KvScenarioEditDocument request{};
    request.version = KV_SCENARIO_EDIT_DOCUMENT_VERSION;
    request.structure_size = sizeof(request);
    request.expected_source_hash = view(draft.source_hash);
    request.title = view(draft.title);
    request.routes = routes.data();
    request.route_count = routes.size();
    request.route_title = view(draft.route_title);
    request.vehicles = vehicles.data();
    request.vehicle_count = vehicles.size();
    request.vehicle_title = view(draft.vehicle_title);
    request.author = view(draft.author);
    request.image = view(draft.image);
    request.comment = view(draft.comment);
    return copy_scenario_draft(kv_save_scenario_document(path.c_str(), &request));
}

bool scenario_drafts_equal(const ScenarioPreview& left, const ScenarioPreview& right) {
    const auto fields = [](const ScenarioPreview& draft) {
        return std::tie(draft.title, draft.route_title, draft.vehicle_title, draft.author,
                        draft.image, draft.comment);
    };
    const auto candidates_equal = [](const auto& a, const auto& b) {
        return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const auto& x, const auto& y) {
            return std::tie(x.path, x.weight, x.has_explicit_weight) ==
                   std::tie(y.path, y.weight, y.has_explicit_weight);
        });
    };
    return fields(left) == fields(right) && candidates_equal(left.routes, right.routes) &&
           candidates_equal(left.vehicles, right.vehicles);
}
