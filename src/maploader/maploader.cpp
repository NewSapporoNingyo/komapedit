/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Portions of the map parsing and track-geometry design are derived from or
 * reimplemented with reference to kobushi-trackviewer, Copyright (c) 2021-2024
 * konawasabi, licensed under Apache License 2.0.
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#define MAPLOADER_EXPORTS
#include "maploader_internal.h"
#include "edit_diagnostics.h"

#include "c_api.h"
#include "diagnostics.h"
#include "scenario_route.h"
#include "text_decoder.h"

#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <new>

struct KvEditReplay {
    std::string entry_path;
    kme::maploader::detail::MapParseOptions options;
    double unit_distance;
    bool has_distribution;
    std::array<double, 3> distribution;
    std::unordered_map<std::string, std::string> disk_hashes;
    std::unordered_map<std::string, std::string> disk_ids;
    std::unique_ptr<kme::maploader::detail::MapContext> baseline;
    std::unique_ptr<kme::maploader::detail::EditReportSnapshotStorage> report;
    std::uint64_t report_revision = 0;
    uint64_t content_revision;
    uint64_t geometry_revision;
    uint64_t scene_revision;
};

namespace {

using kme::maploader::copy_c_string;
using kme::maploader::last_error_c_str;
using kme::maploader::path_from_utf8;
using kme::maploader::path_to_utf8;
using kme::maploader::set_last_error;
using kme::maploader::set_log_callback;
using kme::maploader::detail::MapContext;
using kme::maploader::detail::MapEditChange;
using kme::maploader::detail::MapEditReport;
using kme::maploader::detail::MapParseOptions;
using kme::maploader::detail::SourceTextOverrides;

std::unique_ptr<MapContext> load_replay_baseline(const KvEditReplay& replay) {
    auto baseline = kme::maploader::detail::parse_map_context(
        path_from_utf8(replay.entry_path), replay.unit_distance, SourceTextOverrides{},
        replay.has_distribution, replay.distribution, replay.options);
    bool same_sources = baseline->source_files.size() == replay.disk_hashes.size();
    for (const auto& source : baseline->source_files) {
        const auto expected = replay.disk_hashes.find(source.source_key);
        same_sources = same_sources && expected != replay.disk_hashes.end() &&
            expected->second == source.source_hash;
    }
    if (!same_sources) {
        throw std::runtime_error("source files changed externally; full Reload is required before editing");
    }
    baseline->native_element_edit_id_to_stable = replay.disk_ids;
    baseline->disk_native_element_edit_id_to_stable = replay.disk_ids;
    baseline->disk_source_hashes_for_stable_ids = replay.disk_hashes;
    return baseline;
}

MapParseOptions parse_options_from_load_flags(unsigned flags) {
    MapParseOptions options;
    const bool preview = (flags & KV_LOAD_PREVIEW) != 0;
    const bool edit_metadata = (flags & KV_LOAD_EDIT_METADATA) != 0;
    options.collect_edit_metadata = edit_metadata || !preview;
    return options;
}

size_t checked_scenario_size_add(size_t left, size_t right) {
    if (right > std::numeric_limits<size_t>::max() - left) throw std::bad_alloc();
    return left + right;
}

size_t checked_scenario_size_mul(size_t left, size_t right) {
    if (left != 0 && right > std::numeric_limits<size_t>::max() / left) {
        throw std::bad_alloc();
    }
    return left * right;
}

char* append_scenario_string(char*& cursor, const std::string& value, bool nul_terminated) {
    const size_t bytes = value.size() + static_cast<size_t>(nul_terminated);
    char* start = cursor;
    std::memcpy(start, value.c_str(), bytes);
    cursor += bytes;
    return start;
}

const KvScenarioSnapshot* allocate_scenario_snapshot(
    const kme::maploader::detail::ScenarioDocument& document) {
    size_t string_bytes = 0;
    auto add_string = [&](const std::string& value) {
        string_bytes = checked_scenario_size_add(string_bytes, value.size());
    };
    add_string(document.title);
    for (const auto& row : document.routes) add_string(row.path_text);
    add_string(document.route_title);
    for (const auto& row : document.vehicles) add_string(row.path_text);
    add_string(document.vehicle_title);
    add_string(document.author);
    add_string(document.image);
    add_string(document.comment);
    add_string(document.source_hash);

    const size_t route_bytes = checked_scenario_size_mul(
        document.routes.size(), sizeof(KvScenarioPathWeightRow));
    const size_t vehicle_bytes = checked_scenario_size_mul(
        document.vehicles.size(), sizeof(KvScenarioPathWeightRow));
    size_t allocation_bytes = checked_scenario_size_add(sizeof(KvScenarioSnapshot), route_bytes);
    allocation_bytes = checked_scenario_size_add(allocation_bytes, vehicle_bytes);
    allocation_bytes = checked_scenario_size_add(allocation_bytes, string_bytes);

    char* block = static_cast<char*>(std::malloc(allocation_bytes));
    if (!block) throw std::bad_alloc();
    auto* snapshot = reinterpret_cast<KvScenarioSnapshot*>(block);
    auto* route_rows = reinterpret_cast<KvScenarioPathWeightRow*>(
        block + sizeof(KvScenarioSnapshot));
    auto* vehicle_rows = reinterpret_cast<KvScenarioPathWeightRow*>(
        block + sizeof(KvScenarioSnapshot) + route_bytes);
    char* string_data = block + sizeof(KvScenarioSnapshot) + route_bytes + vehicle_bytes;
    char* cursor = string_data;
    const auto copy_string = [&](const std::string& value) {
        KvStringRef reference{
            static_cast<uint64_t>(cursor - string_data),
            static_cast<uint64_t>(value.size())};
        append_scenario_string(cursor, value, false);
        return reference;
    };
    const auto write_rows = [&](const auto& entries, KvScenarioPathWeightRow* rows) {
        for (size_t i = 0; i < entries.size(); ++i) {
            const auto& entry = entries[i];
            rows[i] = {copy_string(entry.path_text), entry.weight,
                       entry.has_explicit_weight ? 1u : 0u, 0};
        }
        return entries.empty() ? nullptr : rows;
    };

    *snapshot = KvScenarioSnapshot{};
    snapshot->version = KV_SCENARIO_SNAPSHOT_VERSION;
    snapshot->structure_size = sizeof(KvScenarioSnapshot);
    snapshot->string_data = string_data;
    snapshot->string_size = string_bytes;
    snapshot->title = copy_string(document.title);
    snapshot->routes = write_rows(document.routes, route_rows);
    snapshot->route_count = document.routes.size();
    snapshot->route_title = copy_string(document.route_title);
    snapshot->vehicles = write_rows(document.vehicles, vehicle_rows);
    snapshot->vehicle_count = document.vehicles.size();
    snapshot->vehicle_title = copy_string(document.vehicle_title);
    snapshot->author = copy_string(document.author);
    snapshot->image = copy_string(document.image);
    snapshot->comment = copy_string(document.comment);
    snapshot->source_hash = copy_string(document.source_hash);
    snapshot->present_fields = document.present_fields;
    snapshot->reserved2 = 0;
    return snapshot;
}

template<class Run>
int run_timed_edit(const char* name, Run&& run) {
    using Timing = kme::timing::MapTiming;
    Timing::Trace trace;
    const char* outcome = "failed";
    int result = 0;
    try {
        Timing::Activation activation(&trace);
        outcome = run();
        result = 1;
        trace.stop();
    } catch (const std::exception& error) {
        trace.stop();
        set_last_error(error.what());
    } catch (...) {
        trace.stop();
        set_last_error("unknown maploader error");
    }

    try {
        KME_MAPLOADER_LOG_INFO(trace.format(name, trace.seconds(), outcome));
    } catch (const std::exception&) {
        std::fputs("[WARN]maploader.cpp: Edit timing output failed\n", stderr);
    }
    return result;
}

} // namespace

extern "C" {

KV_API void kv_set_log_callback(KvLogCallback callback) {
    set_log_callback(callback);
}

KV_API uint32_t kv_api_version(void) {
    return KV_MAPLOADER_API_VERSION;
}

KV_API void* kv_load_map_ex(const char* path, double unit_distance, unsigned flags) {
    try {
        if (!path) throw std::runtime_error("path is null");
        std::filesystem::path map_path = path_from_utf8(path);
        MapParseOptions options = parse_options_from_load_flags(flags);
        auto ctx = kme::maploader::detail::parse_map_context(
            map_path, unit_distance, SourceTextOverrides{}, false, {0.0, 0.0, 0.0}, options);
        KME_MAPLOADER_LOG_INFO(path_to_utf8(map_path.filename()) +
                               (options.collect_edit_metadata ? " loaded (edit)" : " loaded (preview)"));
        return ctx.release();
    } catch (const std::exception& e) {
        set_last_error(e.what());
        KME_MAPLOADER_LOG_ERROR(e.what());
        return nullptr;
    } catch (...) {
        set_last_error("unknown maploader error");
        return nullptr;
    }
}

KV_API int kv_generate_geometry(void* handle, double unit_distance,
                                int has_arbitrary_distribution,
                                double arbitrary_start,
                                double arbitrary_end,
                                double arbitrary_step) {
    try {
        if (!handle) throw std::runtime_error("handle is null");
        auto* ctx = static_cast<MapContext*>(handle);
        if (has_arbitrary_distribution != 0) {
            kme::maploader::detail::validate_control_point_distribution(
                arbitrary_start, arbitrary_end, arbitrary_step);
        }
        kme::maploader::detail::invalidate_map_snapshot(*ctx, false, true);
        kme::maploader::detail::invalidate_scene_geometry_snapshot(*ctx, true);
        kme::maploader::detail::generate_geometry(*ctx, unit_distance, has_arbitrary_distribution != 0,
                                                  arbitrary_start, arbitrary_end, arbitrary_step);
        return 1;
    } catch (const std::exception& e) {
        set_last_error(e.what());
        KME_MAPLOADER_LOG_ERROR(e.what());
        return 0;
    } catch (...) {
        set_last_error("unknown maploader error");
        return 0;
    }
}

KV_API int kv_generate_scene_geometry(void* handle, double unit_distance,
                                      double min_step, double max_step,
                                      double max_angle_degrees,
                                      double max_chord_error) {
    try {
        if (!handle) throw std::runtime_error("handle is null");
        auto* ctx = static_cast<MapContext*>(handle);
        kme::maploader::detail::generate_scene_geometry(
            *ctx, unit_distance, min_step, max_step, max_angle_degrees, max_chord_error);
        return 1;
    } catch (const std::exception& e) {
        set_last_error(e.what());
        KME_MAPLOADER_LOG_ERROR(e.what());
        return 0;
    } catch (...) {
        set_last_error("unknown maploader error");
        return 0;
    }
}

KV_API int kv_get_map_snapshot(void* handle, uint32_t version,
                               KvMapSnapshot* out_snapshot, uint64_t out_size) {
    try {
        if (!handle) throw std::runtime_error("handle is null");
        if (!out_snapshot) throw std::runtime_error("map snapshot output is null");
        if (version != KV_MAP_SNAPSHOT_VERSION) {
            throw std::runtime_error("unsupported map snapshot version");
        }
        if (out_size < sizeof(KvMapSnapshot)) {
            throw std::runtime_error("map snapshot output is too small");
        }
        auto* ctx = static_cast<MapContext*>(handle);
        *out_snapshot = kme::maploader::detail::build_map_snapshot(*ctx);
        if (!ctx->load_timing_logged) {
            kme::maploader::detail::log_load_timing(*ctx);
            ctx->load_timing_logged = true;
        }
        return 1;
    } catch (const std::exception& e) {
        set_last_error(e.what());
        return 0;
    } catch (...) {
        set_last_error("unknown maploader error");
        return 0;
    }
}

KV_API int kv_get_scene_geometry_snapshot(void* handle, uint32_t version,
                                          KvSceneGeometrySnapshot* out_snapshot,
                                          uint64_t out_size) {
    try {
        if (!handle) throw std::runtime_error("handle is null");
        if (!out_snapshot) throw std::runtime_error("scene snapshot output is null");
        if (version != KV_SCENE_GEOMETRY_SNAPSHOT_VERSION) {
            throw std::runtime_error("unsupported scene snapshot version");
        }
        if (out_size < sizeof(KvSceneGeometrySnapshot)) {
            throw std::runtime_error("scene snapshot output is too small");
        }
        auto* ctx = static_cast<MapContext*>(handle);
        if (!ctx->scene_geometry_valid) {
            throw std::runtime_error("scene geometry has not been generated");
        }
        *out_snapshot = kme::maploader::detail::build_scene_geometry_snapshot(*ctx);
        return 1;
    } catch (const std::exception& e) {
        set_last_error(e.what());
        return 0;
    } catch (...) {
        set_last_error("unknown maploader error");
        return 0;
    }
}

KV_API int kv_get_edit_target_typed(void* handle, KvUtf8View edit_id,
                                    KvEditTargetSnapshot* out_target,
                                    uint64_t out_size) {
    try {
        if (!handle) throw std::runtime_error("handle is null");
        if (!out_target) throw std::runtime_error("edit target output is null");
        if (out_size < sizeof(KvEditTargetSnapshot)) {
            throw std::runtime_error("edit target output is too small");
        }
        if (edit_id.length != 0 && !edit_id.data) {
            throw std::runtime_error("editId data is null");
        }
        if (edit_id.length > static_cast<std::uint64_t>(std::numeric_limits<size_t>::max())) {
            throw std::runtime_error("editId is too large");
        }
        std::string id(edit_id.data ? edit_id.data : "", static_cast<size_t>(edit_id.length));
        auto* ctx = static_cast<MapContext*>(handle);
        *out_target = kme::maploader::detail::build_edit_target_snapshot(*ctx, id);
        return 1;
    } catch (const std::exception& e) {
        set_last_error(e.what());
        return 0;
    } catch (...) {
        set_last_error("unknown maploader error");
        return 0;
    }
}

KV_API const char* kv_get_source_text(void* handle, const char* file_path) {
    try {
        if (!handle) throw std::runtime_error("handle is null");
        auto* ctx = static_cast<MapContext*>(handle);
        return copy_c_string(kme::maploader::detail::current_source_text(
            *ctx, file_path ? file_path : ""));
    } catch (const std::exception& e) {
        set_last_error(e.what());
        return nullptr;
    } catch (...) {
        set_last_error("unknown maploader error");
        return nullptr;
    }
}

KV_API int kv_probe_file_kind(const char* path) {
    try {
        if (!path) throw std::runtime_error("path is null");
        return static_cast<int>(kme::maploader::detail::probe_bve_file_kind(
            path_from_utf8(path)));
    } catch (const std::exception& e) {
        set_last_error(e.what());
        return KV_FILE_KIND_UNKNOWN;
    } catch (...) {
        set_last_error("unknown maploader error");
        return KV_FILE_KIND_UNKNOWN;
    }
}

KV_API const KvScenarioRouteCandidate* kv_resolve_scenario_routes(
    const char* scenario_path, uint64_t* out_count) {
    try {
        if (!scenario_path) throw std::runtime_error("scenario path is null");
        if (!out_count) throw std::runtime_error("candidate count output is null");
        std::vector<kme::maploader::detail::ScenarioRouteCandidate> candidates =
            kme::maploader::detail::resolve_scenario_route_candidates(
                path_from_utf8(scenario_path));
        if (candidates.empty()) {
            throw std::runtime_error("scenario has no Route entry");
        }

        // One allocation holds the candidate array and every string so the
        // caller releases the whole result with a single free call.
        size_t string_bytes = 0;
        for (const auto& candidate : candidates) {
            string_bytes = checked_scenario_size_add(string_bytes, candidate.route_text.size() + 1);
            string_bytes = checked_scenario_size_add(string_bytes, candidate.resolved_path.size() + 1);
        }
        const size_t array_bytes = checked_scenario_size_mul(candidates.size(), sizeof(KvScenarioRouteCandidate));
        char* block = static_cast<char*>(std::malloc(checked_scenario_size_add(array_bytes, string_bytes)));
        if (!block) throw std::bad_alloc();
        auto* out_array = reinterpret_cast<KvScenarioRouteCandidate*>(block);
        char* cursor = block + array_bytes;
        for (size_t i = 0; i < candidates.size(); ++i) {
            out_array[i].route_text = append_scenario_string(cursor, candidates[i].route_text, true);
            out_array[i].resolved_path = append_scenario_string(cursor, candidates[i].resolved_path, true);
        }
        *out_count = candidates.size();
        return out_array;
    } catch (const std::exception& e) {
        set_last_error(e.what());
        return nullptr;
    } catch (...) {
        set_last_error("unknown maploader error");
        return nullptr;
    }
}

KV_API void kv_free_scenario_candidates(const KvScenarioRouteCandidate* candidates) {
    std::free(const_cast<KvScenarioRouteCandidate*>(candidates));
}

KV_API const KvScenarioSnapshot* kv_load_scenario_snapshot(
    const char* scenario_path, uint32_t version) {
    try {
        if (!scenario_path) throw std::runtime_error("scenario path is null");
        if (version != KV_SCENARIO_SNAPSHOT_VERSION) {
            throw std::runtime_error("unsupported scenario snapshot version");
        }
        return allocate_scenario_snapshot(
            kme::maploader::detail::load_scenario_document(path_from_utf8(scenario_path)));
    } catch (const std::exception& e) {
        set_last_error(e.what());
        return nullptr;
    } catch (...) {
        set_last_error("unknown maploader error");
        return nullptr;
    }
}

KV_API const KvScenarioSnapshot* kv_save_scenario_document(
    const char* scenario_path, const KvScenarioEditDocument* input) {
    try {
        if (!scenario_path) throw std::runtime_error("scenario path is null");
        if (!input) throw std::runtime_error("scenario edit document is null");
        if (input->version != KV_SCENARIO_EDIT_DOCUMENT_VERSION ||
            input->structure_size < sizeof(KvScenarioEditDocument)) {
            throw std::runtime_error("unsupported scenario edit document version or size");
        }
        const auto copy_view = [](KvUtf8View view, const char* name) {
            if (view.length != 0 && !view.data) {
                throw std::runtime_error(std::string("scenario ") + name + " view is null");
            }
            if (view.length > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
                throw std::runtime_error(std::string("scenario ") + name + " view is too large");
            }
            return std::string(view.data ? view.data : "", static_cast<size_t>(view.length));
        };
        kme::maploader::detail::ScenarioEditRequest request;
        request.expected_source_hash = copy_view(input->expected_source_hash, "expected hash");
        request.title = copy_view(input->title, "Title");
        request.route_title = copy_view(input->route_title, "RouteTitle");
        request.vehicle_title = copy_view(input->vehicle_title, "VehicleTitle");
        request.author = copy_view(input->author, "Author");
        request.image = copy_view(input->image, "Image");
        request.comment = copy_view(input->comment, "Comment");
        if (input->route_count != 0 && !input->routes) {
            throw std::runtime_error("scenario Route rows are null");
        }
        if (input->vehicle_count != 0 && !input->vehicles) {
            throw std::runtime_error("scenario Vehicle rows are null");
        }
        if (input->route_count > static_cast<uint64_t>(std::numeric_limits<size_t>::max()) ||
            input->vehicle_count > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
            throw std::runtime_error("scenario candidate count is too large");
        }
        request.routes.reserve(static_cast<size_t>(input->route_count));
        for (uint64_t i = 0; i < input->route_count; ++i) {
            const KvScenarioEditPathRow& row = input->routes[i];
            if (row.has_explicit_weight > 1u) {
                throw std::runtime_error("scenario Route explicit-weight flag is invalid");
            }
            request.routes.push_back({copy_view(row.path, "Route path"), row.weight,
                                      row.has_explicit_weight != 0});
        }
        request.vehicles.reserve(static_cast<size_t>(input->vehicle_count));
        for (uint64_t i = 0; i < input->vehicle_count; ++i) {
            const KvScenarioEditPathRow& row = input->vehicles[i];
            if (row.has_explicit_weight > 1u) {
                throw std::runtime_error("scenario Vehicle explicit-weight flag is invalid");
            }
            request.vehicles.push_back({copy_view(row.path, "Vehicle path"), row.weight,
                                        row.has_explicit_weight != 0});
        }
        return allocate_scenario_snapshot(
            kme::maploader::detail::save_scenario_document(
                path_from_utf8(scenario_path), request));
    } catch (const std::exception& e) {
        set_last_error(e.what());
        KME_MAPLOADER_LOG_ERROR(e.what());
        return nullptr;
    } catch (...) {
        set_last_error("unknown maploader error");
        return nullptr;
    }
}

KV_API void kv_free_scenario_snapshot(const KvScenarioSnapshot* snapshot) {
    std::free(const_cast<KvScenarioSnapshot*>(snapshot));
}

KV_API int kv_edit_dry_run_typed(void* handle, const KvEditBatch* batch,
                                 KvEditReportSnapshot* out_report,
                                 uint64_t out_size) {
    return run_timed_edit("dll.dry_run", [&] {
        if (!handle) throw std::runtime_error("handle is null");
        if (!batch) throw std::runtime_error("edit batch is null");
        if (!out_report) throw std::runtime_error("edit report output is null");
        if (out_size < sizeof(KvEditReportSnapshot)) {
            throw std::runtime_error("edit report output is too small");
        }
        auto* ctx = static_cast<MapContext*>(handle);
        ctx->edit_report_snapshot.reset();
        ctx->edit_target_snapshot.reset();
        kme::timing::MapTiming::Stage conversion(kme::timing::MapStage::BatchConvert);
        std::vector<MapEditChange> changes = kme::maploader::detail::copy_edit_batch(*batch);
        conversion.finish();
        MapEditReport report = kme::maploader::detail::plan_staged_edit_batch(*ctx, changes);
        *out_report = kme::maploader::detail::build_edit_report_snapshot(
            ctx->edit_report_snapshot, ctx->edit_report_revision, report);
        return report.ok() ? "success" : "blocked";
    });
}

KV_API int kv_edit_apply_to_memory_typed(void* handle, const KvEditBatch* batch,
                                         KvEditReportSnapshot* out_report,
                                         uint64_t out_size) {
    return run_timed_edit("dll.apply", [&] {
        if (!handle) throw std::runtime_error("handle is null");
        if (!batch) throw std::runtime_error("edit batch is null");
        if (!out_report) throw std::runtime_error("edit report output is null");
        if (out_size < sizeof(KvEditReportSnapshot)) {
            throw std::runtime_error("edit report output is too small");
        }
        auto* ctx = static_cast<MapContext*>(handle);
        ctx->edit_report_snapshot.reset();
        ctx->edit_target_snapshot.reset();
        kme::timing::MapTiming::Stage conversion(kme::timing::MapStage::BatchConvert);
        std::vector<MapEditChange> changes = kme::maploader::detail::copy_edit_batch(*batch);
        conversion.finish();
        MapEditReport report = kme::maploader::detail::plan_staged_edit_batch(*ctx, changes);
        if (report.ok()) {
            try {
                kme::maploader::detail::apply_edit_report_to_memory(*ctx, report);
            } catch (const std::exception& e) {
                report.blocking_errors.push_back(std::string("edited cache reload failed: ") + e.what());
            }
        }
        *out_report = kme::maploader::detail::build_edit_report_snapshot(
            ctx->edit_report_snapshot, ctx->edit_report_revision, report);
        return report.ok() ? "success" : "blocked";
    });
}

KV_API int kv_edit_reset_memory(void* handle) {
    return run_timed_edit("dll.reset", [&] {
        if (!handle) throw std::runtime_error("handle is null");
        auto* ctx = static_cast<MapContext*>(handle);
        ctx->edit_report_snapshot.reset();
        ctx->edit_target_snapshot.reset();
        kme::maploader::detail::reset_memory_edits(*ctx);
        return "success";
    });
}

KV_API int kv_edit_apply_typed(void* handle, const KvEditBatch* batch,
                               KvEditReportSnapshot* out_report,
                               uint64_t out_size) {
    return run_timed_edit("dll.direct_apply", [&] {
        if (!handle) throw std::runtime_error("handle is null");
        if (!batch) throw std::runtime_error("edit batch is null");
        if (!out_report) throw std::runtime_error("edit report output is null");
        if (out_size < sizeof(KvEditReportSnapshot)) {
            throw std::runtime_error("edit report output is too small");
        }
        auto* ctx = static_cast<MapContext*>(handle);
        ctx->edit_report_snapshot.reset();
        ctx->edit_target_snapshot.reset();
        kme::timing::MapTiming::Stage conversion(kme::timing::MapStage::BatchConvert);
        std::vector<MapEditChange> changes = kme::maploader::detail::copy_edit_batch(*batch);
        conversion.finish();
        MapEditReport report = kme::maploader::detail::plan_staged_edit_batch(*ctx, changes);
        if (report.ok()) {
            kme::maploader::detail::finalize_direct_disk_apply(*ctx, report);
        }
        *out_report = kme::maploader::detail::build_edit_report_snapshot(
            ctx->edit_report_snapshot, ctx->edit_report_revision, report);
        return report.ok() ? "success" : "blocked";
    });
}

KV_API int kv_edit_commit_typed(void* handle, KvEditReportSnapshot* out_report,
                                uint64_t out_size) {
    return run_timed_edit("dll.save", [&] {
        if (!handle) throw std::runtime_error("handle is null");
        if (!out_report) throw std::runtime_error("edit report output is null");
        if (out_size < sizeof(KvEditReportSnapshot)) {
            throw std::runtime_error("edit report output is too small");
        }
        auto* ctx = static_cast<MapContext*>(handle);
        ctx->edit_report_snapshot.reset();
        ctx->edit_target_snapshot.reset();
        MapEditReport report = kme::maploader::detail::commit_memory_edits(*ctx);
        *out_report = kme::maploader::detail::build_edit_report_snapshot(
            ctx->edit_report_snapshot, ctx->edit_report_revision, report);
        return report.ok() ? "success" : "blocked";
    });
}

KV_API KvEditReplay* kv_edit_replay_create(const void* handle) {
    KvEditReplay* result = nullptr;
    run_timed_edit("dll.replay.create", [&] {
        if (!handle) throw std::runtime_error("map handle is null");
        const auto& map = *static_cast<const MapContext*>(handle);
        if (!map.parse_options.collect_edit_metadata) {
            throw std::runtime_error("edit replay requires an edit-enabled map");
        }
        auto replay = std::make_unique<KvEditReplay>();
        replay->entry_path = map.entry_file_path;
        replay->options = map.parse_options;
        replay->unit_distance = map.unit_distance;
        replay->has_distribution = map.cp_arbdistribution_explicit;
        replay->distribution = map.cp_arbdistribution;
        replay->disk_ids = map.disk_native_element_edit_id_to_stable;
        replay->disk_hashes = map.disk_source_hashes_for_stable_ids;
        if (replay->disk_hashes.empty()) {
            for (const auto& source : map.source_files) {
                replay->disk_hashes.emplace(source.source_key, source.source_hash);
            }
        }
        replay->content_revision = map.content_revision;
        replay->geometry_revision = map.geometry_revision;
        replay->scene_revision = map.scene_revision;
        result = replay.release();
        return "success";
    });
    return result;
}

KV_API int kv_edit_replay_prepare_typed(KvEditReplay* replay, const KvEditBatch* batch,
                                       void** out_candidate, KvEditReportSnapshot* out_report,
                                       uint64_t out_size) {
    return run_timed_edit("dll.replay.prepare", [&] {
        using namespace kme::maploader::detail;
        if (!out_candidate || !out_report || out_size < sizeof(KvEditReportSnapshot)) {
            throw std::runtime_error("edit replay output is missing or too small");
        }
        *out_candidate = nullptr;
        *out_report = {};
        if (!replay || !batch) throw std::runtime_error("edit replay or batch is null");
        replay->report.reset();
        const std::vector<MapEditChange> changes = copy_edit_batch(*batch);
        MapEditReport report;
        std::unique_ptr<MapContext> candidate;
        if (changes.empty()) {
            candidate = load_replay_baseline(*replay);
            report.full_reparse_ok = true;
        } else {
            if (!replay->baseline) {
                replay->baseline = load_replay_baseline(*replay);
            } else {
                for (const auto& source : replay->baseline->source_files) {
                    const auto bytes = kme::maploader::read_binary_file(path_from_utf8(source.file_path));
                    if (hex64(stable_hash64(bytes)) != source.source_hash) {
                        throw std::runtime_error(std::string(kme::edit_diagnostics::source_changed) + source.file_path);
                    }
                }
            }
            report = plan_staged_edit_batch(*replay->baseline, changes);
            if (report.ok()) {
                candidate = std::make_unique<MapContext>(std::move(*report.validated_context));
            }
        }
        *out_report = build_edit_report_snapshot(replay->report, replay->report_revision, report);
        if (!candidate) return "blocked";
        candidate->content_revision = ++replay->content_revision;
        candidate->geometry_revision = ++replay->geometry_revision;
        candidate->scene_revision = ++replay->scene_revision;
        *out_candidate = candidate.release();
        return "success";
    });
}

KV_API void kv_edit_replay_free(KvEditReplay* replay) {
    delete replay;
}

KV_API const char* kv_get_last_error(void) {
    return last_error_c_str();
}

KV_API void kv_free(void* handle) {
    delete static_cast<MapContext*>(handle);
}

KV_API void kv_free_string(const char* text) {
    std::free(const_cast<char*>(text));
}

}
