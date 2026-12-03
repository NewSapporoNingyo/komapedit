/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 * The GUI uses Dear ImGui and ImPlot; see THIRD_PARTY_NOTICES.md.
 */

#ifdef _MSC_VER
#pragma execution_character_set("utf-8")
#endif

#include "kme.h"
#include "app_settings.h"
#include "debug_headless.h"
#include "touch_input.h"

#include "canvas3D.h"
#include "maploader.h"
#include "numeric_safety.h"
#include "own_track_transition_linkage.h"
#include "repeater_linkage.h"
#include "text_decoder.h"
#include "resource.h"

#include "imgui.h"
#include "imgui_internal.h"
#include "misc/cpp/imgui_stdlib.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include "implot.h"

#include <windows.h>
#if defined(_MSC_VER) && !defined(NDEBUG)
#include <crtdbg.h>
#endif
#include <commdlg.h>
#include <d3d11.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wincodec.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

void App::stop_loader() {
    if (load_state_.worker.joinable()) load_state_.worker.join();
}

std::optional<App::LoadResult> App::take_pending_load_result() {
    std::lock_guard<std::mutex> lock(load_state_.result_mutex);
    return std::exchange(load_state_.pending_result, std::nullopt);
}

void App::discard_pending_load_result() {
    take_pending_load_result();
}

void App::publish_load_result(LoadResult result) {
    {
        std::lock_guard<std::mutex> lock(load_state_.result_mutex);
        load_state_.pending_result = std::move(result);
        load_state_.running = false;
    }
#ifndef NDEBUG
    while (load_state_.debug_pause_after_publish.load()) std::this_thread::yield();
#endif
    wake_main_window();
}

namespace {

MapViewRestoreState::OtherTrainDefinitionKey other_train_definition_key(const TableRow& row) {
    return {normalize_train_lookup_key(table_cell(row, "trainKey")),
            ascii_lower(table_cell(row, "sourceFilePath")),
            ascii_lower(table_cell(row, "resolvedFilePath")),
            table_cell(row, "trackKey"), table_cell(row, "direction"), table_cell(row, "distance")};
}

}  // namespace

MapViewRestoreState App::capture_map_view_state() const {
    MapViewRestoreState state;
    for (const auto& track : model_.other_tracks) {
        state.other_tracks.emplace(track.key, MapViewRestoreState::OtherTrackSettings{
            track.visible, track.color, track.range_min, track.range_max});
    }
    if (!other_train_path_visible_.empty()) {
        state.other_train_map_key = normalized_path_key(file_path_);
        for (size_t index = other_train_path_visible_.size(); index != 0; --index) {
            const size_t row_index = index - 1;
            state.other_train_visibility[other_train_definition_key(model_.other_trains[row_index])]
                .push_back(other_train_path_visible_[row_index]);
        }
    }
    state.has_cp = has_model_ && model_.has_cp_arb;
    std::copy(std::begin(model_.cp_arb), std::end(model_.cp_arb), state.cp.begin());
    state.plan_view = plan_view_;
    state.measure_distance = measure_distance_;
    state.measure_text = measure_text_;
    return state;
}

void App::handle_loader_start_failure(const std::string& error) {
    load_state_.running = false;
    load_state_.pending_started_at.reset();
    set_program_status("status.map_load_failed");
    KME_ADD_LOG(LogSeverity::Error,
            "[ERROR]failed to start map loader: " + error);
}

void App::poll_loader() {
    if (auto result = take_pending_load_result()) apply_load_result(std::move(*result));
}

bool App::on_frame_presented() {
    if (pending_edit_ui_operation_.operation == PendingEditUiOperation::None) return false;
    if (pending_edit_ui_operation_.progress_rendered) {
        pending_edit_ui_operation_.progress_presented = true;
        pending_edit_ui_operation_.progress_rendered = false;
    }
    return true;
}

void App::open_document(std::string path, bool record_history,
                        std::optional<BackgroundHistory> background_to_restore) {
    if (path.empty() || load_state_.running || edit_ui_operation_pending()) return;
    PendingDocumentOpen request;
    request.path = std::move(path);
    request.notify_creator_messages = true;
    request.record_history = record_history;
    request.background_to_restore = std::move(background_to_restore);
    if (has_unsaved_edit_state()) {
        pending_document_open_ = std::move(request);
        popups_.open_document_unsaved_confirm = true;
        wake_main_window();
        return;
    }
    perform_open_document(std::move(request));
}

void App::reset_document_for_open(bool preserve_scene_preview) {
    invalidate_map_edit_queue();
    stop_loader();
    discard_pending_load_result();
    if (handle_) {
        kv_free(handle_);
        handle_ = nullptr;
    }
    model_ = MapModel{};
    has_model_ = false;
    file_path_.clear();
    edit_registry_loaded_ = false;
    clear_pending_edit_state();
    creator_message_popup_ = CreatorMessagePopupState{};
    pending_include_file_change_request_.reset();
    pending_include_file_insert_request_.reset();
    pending_new_file_create_request_.reset();
    pending_resource_list_file_change_request_.reset();
    new_file_wizard_ = NewFileWizardState{};
    pending_document_open_.reset();
    popups_.resource_list_file_change_confirm = false;
    scenario_route_pick_ = ScenarioRoutePickState{};
    scenario_preview_.reset();
    scenario_preview_baseline_.reset();
    scenario_source_path_.clear();
    scenario_loaded_route_signature_.clear();
    scenario_route_changed_ = false;
    scenario_route_warning_logged_ = false;
    scenario_route_warning_persistent_ = false;
    show_scenario_file_window_ = false;
    focus_scenario_file_next_ = false;
    invalidate_table_cache();
    file_structure_layout_cache_ = FileStructureDiagramLayoutCache{};
    file_structure_include_edit_ids_.clear();
    file_structure_include_ids_revision_ = 0;
    file_structure_include_ids_handle_ = nullptr;
    file_structure_include_ids_current_ = false;
    text_preview_ = TextPreviewState{};
    rebuild_marker_overlay_cache();
    reset_marker_visibility();
    dmin_ = dmax_ = plot_min_ = plot_max_ = 0.0;
    cp_start_ = cp_end_ = 0.0;
    cp_interval_ = 25.0;
    plan_view_.fitted = false;
    clear_measure();
    reset_plot_axes();
    clear_background_image();
    scene_preview_dirty_ = true;
    scene_preview_preserve_models_on_rebuild_ = false;
    scene_preview_preserve_camera_on_rebuild_ = false;
    pending_scene_preview_started_at_.reset();
    if (scene_preview_canvas_ && !preserve_scene_preview) scene_preview_canvas_->clear_scene();
    {
        std::lock_guard<std::mutex> lock(log_mutex_);
        logs_.clear();
        ++log_revision_;
        error_count_.store(0, std::memory_order_relaxed);
        warn_count_.store(0, std::memory_order_relaxed);
    }
    set_program_status("status.ready");
}

void App::perform_open_document(PendingDocumentOpen request) {
    if (request.path.empty() || load_state_.running || edit_ui_operation_pending()) return;
    std::optional<MapViewRestoreState> view_to_restore;
    if (request.preserve_settings) view_to_restore = capture_map_view_state();
    reset_document_for_open(request.preserve_scene_preview_models ||
                            request.preserve_scene_preview_camera);

    if (kv_probe_file_kind(request.path.c_str()) != KV_FILE_KIND_SCENARIO) {
        begin_map_load(std::move(request.path), request.preserve_settings, request.record_history,
                       std::move(request.background_to_restore),
                       request.preserve_scene_preview_models,
                       request.preserve_scene_preview_camera, std::move(view_to_restore),
                       request.notify_creator_messages, false);
        return;
    }

    const KvScenarioSnapshot* snapshot = kv_load_scenario_snapshot(
        request.path.c_str(), KV_SCENARIO_SNAPSHOT_VERSION);
    if (!snapshot) {
        const char* error = kv_get_last_error();
        set_program_status("status.map_load_failed");
        KME_ADD_LOG(LogSeverity::Error,
                std::string("Failed to load scenario preview: ") +
                    (error && *error ? error : "maploader failed"));
        return;
    }
    std::unique_ptr<const KvScenarioSnapshot, decltype(&kv_free_scenario_snapshot)> snapshot_owner(
        snapshot, &kv_free_scenario_snapshot);
    try {
        scenario_preview_ = hydrate_scenario_snapshot(*snapshot);
        scenario_preview_baseline_ = scenario_preview_;
        scenario_source_path_ = request.path;
        scenario_loaded_route_signature_.clear();
        for (const ScenarioPreviewPath& row : scenario_preview_->routes) {
            scenario_loaded_route_signature_.push_back(row.path);
        }
        scenario_route_changed_ = false;
        scenario_route_warning_logged_ = false;
        scenario_route_warning_persistent_ = false;
        if (request.record_history) touch_recent_map(request.path);
    } catch (const std::exception& e) {
        set_program_status("status.map_load_failed");
        KME_ADD_LOG(LogSeverity::Error,
                std::string("Failed to read scenario preview: ") + e.what());
        return;
    }
    snapshot_owner.reset();

    uint64_t candidate_count = 0;
    const KvScenarioRouteCandidate* candidates =
        kv_resolve_scenario_routes(request.path.c_str(), &candidate_count);
    if (!candidates || candidate_count == 0 ||
        candidate_count > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
        const char* error = kv_get_last_error();
        set_program_status("status.scenario_loaded");
        KME_ADD_LOG(LogSeverity::Warning,
                std::string("Scenario route is unavailable: ") +
                    (error && *error ? error : "maploader failed") +
                    "; Scenario-only editing remains available.");
        kv_free_scenario_candidates(candidates);
        return;
    }

    std::vector<ScenarioRoutePickItem> items;
    items.reserve(static_cast<size_t>(candidate_count));
    for (uint64_t i = 0; i < candidate_count; ++i) {
        items.push_back(ScenarioRoutePickItem{candidates[i].route_text,
                                              candidates[i].resolved_path});
    }
    kv_free_scenario_candidates(candidates);
    if (items.size() == 1) {
        const ScenarioRoutePickItem& item = items.front();
        begin_map_load(item.resolved_path, request.preserve_settings, request.record_history,
                       std::move(request.background_to_restore),
                       request.preserve_scene_preview_models,
                       request.preserve_scene_preview_camera, std::move(view_to_restore),
                       request.notify_creator_messages, false);
        KME_ADD_LOG("Opened via scenario: " + request.path);
        KME_ADD_LOG("Resolved route: " + item.route_text + " -> " + item.resolved_path);
        return;
    }

    scenario_route_pick_.popup_requested = true;
    scenario_route_pick_.scenario_path = request.path;
    scenario_route_pick_.items = std::move(items);
    scenario_route_pick_.selected = 0;
    scenario_route_pick_.preserve_settings = request.preserve_settings;
    scenario_route_pick_.record_history = request.record_history;
    scenario_route_pick_.notify_creator_messages = request.notify_creator_messages;
    scenario_route_pick_.preserve_scene_preview_models = request.preserve_scene_preview_models;
    scenario_route_pick_.preserve_scene_preview_camera = request.preserve_scene_preview_camera;
    scenario_route_pick_.view_to_restore = std::move(view_to_restore);
    if (request.background_to_restore) {
        scenario_route_pick_.background_to_restore =
            std::make_shared<BackgroundHistory>(*request.background_to_restore);
    }
    KME_ADD_LOG("Opened scenario: " + request.path);
    wake_main_window();
}

void App::begin_map_load(std::string path, bool preserve_settings, bool record_history,
                         std::optional<BackgroundHistory> background_to_restore,
                         bool preserve_scene_preview_models,
                         bool preserve_scene_preview_camera,
                         std::optional<MapViewRestoreState> view_to_restore,
                         bool notify_creator_messages, bool start_log_session) {
    if (path.empty() || load_state_.running || edit_ui_operation_pending()) return;
    invalidate_map_edit_queue();
    auto load_started_at = std::chrono::steady_clock::now();
    close_background_adjust();

    if (preserve_settings && !view_to_restore) view_to_restore = capture_map_view_state();

    stop_loader();
    discard_pending_load_result();
    if (start_log_session) {
        std::lock_guard<std::mutex> lock(log_mutex_);
        logs_.clear();
        ++log_revision_;
        error_count_.store(0, std::memory_order_relaxed);
        warn_count_.store(0, std::memory_order_relaxed);
    }

    load_state_.running = true;
    load_state_.pending_started_at.reset();
    set_program_status("status.map_loading");
    KME_ADD_LOG(std::string("Start loading file: ") + path);

    bool has_cp = view_to_restore && view_to_restore->has_cp;
    double cp0 = has_cp ? view_to_restore->cp[0] : 0.0;
    double cp1 = has_cp ? view_to_restore->cp[1] : 0.0;
    double cp2 = has_cp ? view_to_restore->cp[2] : 25.0;
    LoadModelOptions load_options;
    load_options.full_edit_registry = false;
    load_options.load_profile = "preview";

    try {
        load_state_.worker = std::thread([this, path, has_cp, cp0, cp1, cp2,
                               view_to_restore = std::move(view_to_restore), preserve_settings,
                               record_history, background_to_restore, load_started_at,
                               preserve_scene_preview_models,
                               preserve_scene_preview_camera, notify_creator_messages, load_options]() mutable {
            LoadResult result = load_map_worker(path, unit_distance_, has_cp, cp0, cp1, cp2, load_options);
            result.started_at = load_started_at;
            result.preserve_settings = preserve_settings;
            result.record_history = record_history;
            result.notify_creator_messages = notify_creator_messages;
            result.preserve_scene_preview_models = preserve_scene_preview_models;
            result.preserve_scene_preview_camera = preserve_scene_preview_camera;
            result.background_to_restore = background_to_restore;
            result.view_to_restore = std::move(view_to_restore);
            if (result.ok && result.view_to_restore) {
                for (auto& t : result.model.other_tracks) {
                    auto it = result.view_to_restore->other_tracks.find(t.key);
                    if (it != result.view_to_restore->other_tracks.end()) {
                        t.visible = it->second.visible;
                        t.color = it->second.color;
                        t.range_min = it->second.range_min;
                        t.range_max = it->second.range_max;
                    }
                }
            }
            publish_load_result(std::move(result));
        });
    } catch (const std::exception& e) {
        handle_loader_start_failure(e.what());
    }
}

void App::begin_edit_metadata_load() {
    if (!has_model_ || file_path_.empty() || edit_registry_loaded_ || load_state_.running) return;
    auto load_started_at = std::chrono::steady_clock::now();
    const bool has_cp = model_.has_cp_arb;
    const double cp0 = has_cp ? model_.cp_arb[0] : 0.0;
    const double cp1 = has_cp ? model_.cp_arb[1] : 0.0;
    const double cp2 = has_cp ? model_.cp_arb[2] : 25.0;

    stop_loader();
    discard_pending_load_result();
    load_state_.running = true;
    load_state_.pending_started_at.reset();
    set_program_status("status.edit.loading_metadata");
    KME_ADD_LOG("[info]loading edit metadata");

    LoadModelOptions load_options;
    load_options.full_edit_registry = true;
    load_options.load_profile = "edit";
    std::string path = file_path_;

    try {
        load_state_.worker = std::thread([this, path, has_cp, cp0, cp1, cp2, load_started_at, load_options]() mutable {
            LoadResult result = load_map_worker(path, unit_distance_, has_cp, cp0, cp1, cp2, load_options);
            result.started_at = load_started_at;
            result.edit_metadata_only = true;
            publish_load_result(std::move(result));
        });
    } catch (const std::exception& e) {
        handle_loader_start_failure(e.what());
    }
}

void App::adopt_map_load_data(LoadResult& result) {
    kv_free(std::exchange(handle_, result.handle.release()));
    model_ = std::move(result.model);
    edit_registry_loaded_ = result.full_edit_registry;
}

#ifndef NDEBUG
void App::adopt_headless_map(LoadResult& result, double unit_distance) {
    adopt_map_load_data(result);
    file_path_ = result.path;
    unit_distance_ = unit_distance;
    has_model_ = true;
    edit_mode_enabled_ = true;
    edit_memory_matches_pending_ledger_ = true;
    dmin_ = model_.default_min;
    dmax_ = model_.default_max;
}
#endif

void App::apply_load_result(LoadResult result) {
    if (result.edit_metadata_only) {
        apply_edit_metadata_result(std::move(result));
        return;
    }
    if (!result.ok) {
        load_state_.pending_started_at.reset();
        pending_scene_preview_started_at_.reset();
        set_program_status("status.map_load_failed");
        KME_ADD_LOG(LogSeverity::Error, "Error during loading: " + result.error);
        return;
    }
    adopt_map_load_data(result);
    // A full disk load creates a new maploader identity session. Never keep an
    // inspector request or pending ledger whose stable editIds belong to the
    // replaced handle, including an ordinary same-file Reload with no changes.
    clear_pending_edit_state();
    invalidate_table_cache();
    has_model_ = true;
    rebuild_marker_overlay_cache();
    reset_marker_visibility();
    if (result.view_to_restore && !result.view_to_restore->other_train_visibility.empty() &&
        result.view_to_restore->other_train_map_key == normalized_path_key(result.path)) {
        auto& visibility = result.view_to_restore->other_train_visibility;
        for (size_t index = 0; index < model_.other_trains.size(); ++index) {
            const auto saved = visibility.find(other_train_definition_key(model_.other_trains[index]));
            if (saved == visibility.end()) continue;
            other_train_path_visible_[index] = saved->second.back();
            saved->second.pop_back();
            if (saved->second.empty()) visibility.erase(saved);
        }
    }
    scene_preview_dirty_ = true;
    scene_preview_preserve_models_on_rebuild_ =
        scene_preview_started_ && result.preserve_scene_preview_models;
    scene_preview_preserve_camera_on_rebuild_ =
        scene_preview_started_ && result.preserve_scene_preview_camera;
    if (!scene_preview_started_) {
        scene_preview_canvas_->clear_scene();
    }
    file_path_ = result.path;
    refresh_text_preview_after_map_load();
    dmin_ = model_.default_min;
    dmax_ = model_.default_max;
    plot_min_ = dmin_;
    plot_max_ = dmax_;
    cp_start_ = model_.cp_arb[0];
    cp_end_ = model_.cp_arb[1];
    cp_interval_ = model_.cp_arb[2];
    if (result.view_to_restore) {
        plan_view_ = result.view_to_restore->plan_view;
        measure_distance_ = result.view_to_restore->measure_distance;
        measure_text_ = std::move(result.view_to_restore->measure_text);
    }
    if (!result.preserve_settings) {
        plan_view_.fitted = false;
        clear_measure();
    }
    reset_plot_axes();
    std::ostringstream timing;
    timing << std::fixed << std::setprecision(3)
           << "profile=" << result.load_profile
           << ", maploader=" << result.maploader_seconds << "s"
           << ", model=" << result.model_build_seconds << "s"
           << ", snapshot_build=" << model_.snapshot_build_seconds << "s"
           << ", snapshot_hydrate=" << model_.snapshot_hydrate_seconds << "s"
           << ", buffer copy=" << model_.buffer_copy_seconds << "s";
    KME_ADD_LOG("Load timing: " + timing.str());
    for (const std::string& warning : model_.scene_track_key_warnings) add_forwarded_log(warning);
    KME_ADD_LOG("Map loaded: " + result.path);
    set_program_status("status.map_loaded");
    if (result.background_to_restore) {
        apply_background_history(*result.background_to_restore);
    } else if (!result.preserve_settings) {
        clear_background_image();
    }
    if (result.record_history) {
        touch_recent_map(scenario_source_path_.empty() ? result.path : scenario_source_path_);
    }
    refresh_creator_message_history(result.notify_creator_messages);
    if (view_3d_.scene_auto_load_on_map_open && !scene_preview_started_) {
        start_scene_preview();
    }
    load_state_.pending_started_at = result.started_at;
    if (!window_visibility_.show_plots_window) finish_pending_load_timing_after_plan_data_ready();
    if (edit_mode_enabled_ && has_model_ && !file_path_.empty() &&
        !edit_registry_loaded_ && !load_state_.running) {
        begin_edit_metadata_load();
    }
}

bool source_file_hashes_match(const MapModel& current, const MapModel& edit_model,
                              std::string& error) {
    if (current.edit_files.size() != edit_model.edit_files.size()) {
        error = "source file set changed since preview load";
        return false;
    }
    std::map<std::string_view, std::string_view> current_hashes;
    for (const EditSourceFileInfo& file : current.edit_files) {
        current_hashes[file.file_path] = file.source_hash;
    }
    for (const EditSourceFileInfo& file : edit_model.edit_files) {
        auto it = current_hashes.find(file.file_path);
        if (it == current_hashes.end()) {
            error = "edit metadata includes a source file that is not in the current preview: " + file.file_path;
            return false;
        }
        if (it->second != file.source_hash) {
            error = "source file changed since preview load: " + file.file_path;
            return false;
        }
    }
    return true;
}

bool table_row_count_matches(const char* label,
                             const std::vector<TableRow>& current,
                             const std::vector<TableRow>& edit_rows,
                             std::string& error) {
    if (current.size() == edit_rows.size()) return true;
    error = std::string("edit metadata row count mismatch for ") + label +
        ": preview=" + std::to_string(current.size()) +
        ", edit=" + std::to_string(edit_rows.size());
    return false;
}

bool edit_metadata_row_counts_match(const MapModel& current, const MapModel& edit_model,
                                    std::string& error) {
    for (const EditMetadataTableRows& rows : k_edit_metadata_table_rows) {
        if (!table_row_count_matches(rows.label, current.*(rows.member),
                                     edit_model.*(rows.member), error)) {
            return false;
        }
    }
    if (current.own_events.size() != edit_model.own_events.size()) {
        error = "edit metadata event count mismatch for own_track";
        return false;
    }
    for (size_t i = 0; i < current.own_events.size(); ++i) {
        const TrackEvent& preview = current.own_events[i];
        const TrackEvent& edited = edit_model.own_events[i];
        if (preview.distance != edited.distance || preview.key != edited.key ||
            preview.flag != edited.flag || preview.value_number != edited.value_number ||
            preview.number != edited.number || preview.text != edited.text ||
            preview.continues != edited.continues) {
            error = "edit metadata event value mismatch for own_track at index " +
                std::to_string(i);
            return false;
        }
        if (edited.key == "radius" && edited.flag == "i" &&
            (edited.source_row_index >= edit_model.curve_rows.size() ||
             table_cell(edit_model.curve_rows[edited.source_row_index], "method") !=
                 "Curve.Interpolate")) {
            error = "edit metadata is missing the Curve.Interpolate event source";
            return false;
        }
    }
    return true;
}

void merge_table_row_edit_metadata(std::vector<TableRow>& current,
                                   std::vector<TableRow>& edit_rows) {
    for (size_t i = 0; i < current.size(); ++i) {
        current[i].edit_id = std::move(edit_rows[i].edit_id);
        current[i].source = std::move(edit_rows[i].source);
    }
}

void merge_edit_metadata(MapModel& current, MapModel&& edit_model) {
    current.edit_files = std::move(edit_model.edit_files);
    current.edit_statements = std::move(edit_model.edit_statements);
    current.edit_elements = std::move(edit_model.edit_elements);
    for (size_t i = 0; i < current.resource_list_sources.size(); ++i) {
        current.resource_list_sources[i].edit_id =
            std::move(edit_model.resource_list_sources[i].edit_id);
    }
    for (size_t i = 0; i < current.own_events.size(); ++i) {
        current.own_events[i].source_row_index =
            edit_model.own_events[i].source_row_index;
        current.own_events[i].source_order = edit_model.own_events[i].source_order;
    }
    for (const auto& rows : k_edit_metadata_table_rows) {
        merge_table_row_edit_metadata(current.*rows.member, edit_model.*rows.member);
    }
    for (auto member : {&MapModel::sound_list, &MapModel::sound_3d_list}) {
        auto& current_rows = current.*member;
        auto& editable_rows = edit_model.*member;
        for (size_t i = 0; i < current_rows.size(); ++i) {
            current_rows[i].cells.at("bufferCount") =
                std::move(editable_rows[i].cells.at("bufferCount"));
        }
    }
    annotate_own_track_transition_links(current);
    bind_station_position_edit_ids(current);
}

void App::apply_edit_metadata_result(LoadResult result) {
    if (!result.ok) {
        set_program_status("status.map_loaded");
        KME_ADD_LOG("[error]edit metadata load failed: " + result.error);
        return;
    }
    std::string error;
    if (!has_model_ || result.path != file_path_) {
        error = "edit metadata entry path no longer matches the current preview";
    } else if (!source_file_hashes_match(model_, result.model, error)) {
        // error set by helper
    } else if (!edit_metadata_row_counts_match(model_, result.model, error)) {
        // error set by helper
    }
    if (!error.empty()) {
        set_program_status("status.map_loaded");
        KME_ADD_LOG("[warn]edit metadata discarded: " + error);
        KME_ADD_LOG("[warn]reload from disk before editing this map");
        return;
    }

    if (handle_) kv_free(handle_);
    handle_ = result.handle.release();
    distance_resolution_choices_.clear();
    distance_resolution_workflow_ = DistanceResolutionWorkflowState{};
    distance_resolution_attempt_history_ = DistanceResolutionAttemptHistory{};
    text_preview_.placement = TextPreviewPlacementState{};
    edit_memory_matches_pending_ledger_ = pending_edit_changes_.empty();
    merge_edit_metadata(model_, std::move(result.model));
    edit_registry_loaded_ = true;
    invalidate_table_cache();
    rebuild_marker_overlay_cache();
    sync_marker_visibility_sizes();
    if (scene_preview_started_ && scene_preview_canvas_) {
        std::string scene_error;
        if (!scene_preview_canvas_->refresh_scene_dynamic_content(model_, station_jump_index_, scene_error)) {
            KME_ADD_LOG("[warn]3D scene dynamic metadata refresh failed, scheduling full rebuild: " +
                    (scene_error.empty() ? std::string("unknown error") : scene_error));
            scene_preview_dirty_ = true;
            scene_preview_preserve_models_on_rebuild_ = true;
            scene_preview_preserve_camera_on_rebuild_ = true;
        } else if (!scene_preview_canvas_->refresh_scene_route_stations(model_, scene_error)) {
            KME_ADD_LOG("[warn]3D scene marker metadata refresh failed, scheduling full rebuild: " +
                    (scene_error.empty() ? std::string("unknown error") : scene_error));
            scene_preview_dirty_ = true;
            scene_preview_preserve_models_on_rebuild_ = true;
            scene_preview_preserve_camera_on_rebuild_ = true;
        }
    }
    KME_ADD_LOG("[info]edit metadata loaded");
    set_program_status(edit_mode_enabled_ ? "status.edit.mode_enabled" : "status.map_loaded");
}

void App::finish_pending_load_timing(std::chrono::steady_clock::time_point finished_at) {
    if (!load_state_.pending_started_at) return;

    double elapsed_seconds = std::chrono::duration<double>(
        finished_at - *load_state_.pending_started_at).count();
    load_state_.pending_started_at.reset();

    const std::string elapsed = format_elapsed_seconds_value(elapsed_seconds);
    KME_ADD_LOG("Map loaded in " + elapsed + "s");
    set_program_status("status.map_loaded", elapsed);
}

void App::regenerate_geometry() {
    if (!handle_ || load_state_.running || map_edit_queue_busy()) return;
    if (!kv_generate_geometry(handle_, unit_distance_, 1, cp_start_, cp_end_, cp_interval_)) {
        const char* err = kv_get_last_error();
        KME_ADD_LOG(std::string("[ERROR]") + (err ? err : "geometry failed"));
        return;
    }
    map_edit_replay_.reset();
    std::map<std::string, MapViewRestoreState::OtherTrackSettings> old_other;
    for (const auto& t : model_.other_tracks) {
        old_other[t.key] = {t.visible, t.color, t.range_min, t.range_max};
    }
    try {
        LoadModelOptions options;
        options.full_edit_registry = edit_registry_loaded_;
        MapModel updated = build_model_from_handle(handle_, file_path_, options);
        for (auto& t : updated.other_tracks) {
            auto it = old_other.find(t.key);
            if (it != old_other.end()) {
                t.visible = it->second.visible;
                t.color = it->second.color;
                t.range_min = it->second.range_min;
                t.range_max = it->second.range_max;
            }
        }
        model_ = std::move(updated);
        edit_registry_loaded_ = options.full_edit_registry;
        invalidate_table_cache();
        rebuild_marker_overlay_cache();
        sync_marker_visibility_sizes();
        scene_preview_dirty_ = true;
        model_.has_cp_arb = true;
        model_.cp_arb[0] = cp_start_;
        model_.cp_arb[1] = cp_end_;
        model_.cp_arb[2] = cp_interval_;
        dmin_ = plot_min_;
        dmax_ = plot_max_;
        reset_plot_axes();
        for (const std::string& warning : model_.scene_track_key_warnings) add_forwarded_log(warning);
        KME_ADD_LOG("Geometry regenerated by maploader");
    } catch (const std::exception& e) {
        KME_ADD_LOG(std::string("[ERROR]") + e.what());
    }
}

App::LoadResult App::load_map_worker(std::string path, double unit_distance, bool has_cp, double cp_start, double cp_end, double cp_step) {
    return load_map_worker(std::move(path), unit_distance, has_cp, cp_start, cp_end, cp_step, LoadModelOptions{});
}

App::LoadResult App::load_map_worker(std::string path, double unit_distance, bool has_cp, double cp_start, double cp_end, double cp_step,
                                      LoadModelOptions options) {
    if (options.full_edit_registry) options.load_profile = "edit";
    if (options.load_profile.empty()) options.load_profile = "preview";
    auto started_at = std::chrono::steady_clock::now();
    auto elapsed_seconds = [&]() {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - started_at).count();
    };
    LoadResult out;
    out.path = path;
    out.full_edit_registry = options.full_edit_registry;
    out.load_profile = options.load_profile;
    auto maploader_started_at = std::chrono::steady_clock::now();
    unsigned load_flags = options.full_edit_registry ? KV_LOAD_EDIT_METADATA : KV_LOAD_PREVIEW;
    MapHandle handle(kv_load_map_ex(path.c_str(), unit_distance, load_flags));
    auto maploader_finished_at = std::chrono::steady_clock::now();
    out.maploader_seconds = std::chrono::duration<double>(maploader_finished_at - maploader_started_at).count();
    if (!handle) {
        const char* err = kv_get_last_error();
        out.error = err ? err : "maploader failed";
        out.elapsed_seconds = elapsed_seconds();
        return out;
    }
    if (has_cp) {
        if (!kv_generate_geometry(handle.get(), unit_distance, 1, cp_start, cp_end, cp_step)) {
            const char* err = kv_get_last_error();
            out.error = err ? err : "geometry failed";
            out.elapsed_seconds = elapsed_seconds();
            return out;
        }
    }
    try {
        auto model_started_at = std::chrono::steady_clock::now();
        out.model = build_model_from_handle(handle.get(), path, options);
        out.model_build_seconds = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - model_started_at).count();
        if (has_cp) {
            out.model.has_cp_arb = true;
            out.model.cp_arb[0] = cp_start;
            out.model.cp_arb[1] = cp_end;
            out.model.cp_arb[2] = cp_step;
        }
        out.handle = std::move(handle);
        out.ok = true;
        out.elapsed_seconds = elapsed_seconds();
    } catch (const std::exception& e) {
        out.error = e.what();
        out.elapsed_seconds = elapsed_seconds();
    }
    return out;
}

MapModel App::build_model_from_handle(void* handle, const std::string& path,
                                      LoadModelOptions options) {
    KvMapSnapshot snapshot{};
    const auto snapshot_started_at = std::chrono::steady_clock::now();
    if (!kv_get_map_snapshot(handle, KV_MAP_SNAPSHOT_VERSION,
                             &snapshot, sizeof(snapshot))) {
        const char* error = kv_get_last_error();
        throw std::runtime_error(std::string("kv_get_map_snapshot failed") +
            (error && *error ? ": " + std::string(error) : std::string{}));
    }
    if (snapshot.version != KV_MAP_SNAPSHOT_VERSION ||
        snapshot.structure_size < sizeof(KvMapSnapshot)) {
        throw std::runtime_error("map snapshot version or structure size mismatch");
    }
    if (options.full_edit_registry &&
        (snapshot.capabilities & KV_MAP_CAP_EDIT_METADATA) == 0) {
        throw std::runtime_error("map snapshot does not contain edit metadata");
    }
    const double snapshot_call_seconds = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - snapshot_started_at).count();
    return hydrate_map_snapshot(snapshot, path, snapshot_call_seconds);

}
