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
#include "../canvas2d/canvas2d_alignment.h"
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

bool App::edit_ui_operation_pending() const {
    return pending_edit_ui_operation_.operation != PendingEditUiOperation::None;
}

App::GuiTiming::Trace* App::begin_edit_timing(const char* operation) noexcept {
    if (!edit_timing_) {
        edit_timing_.emplace();
        edit_timing_operation_ = operation;
        edit_timing_outcome_ = "failed";
        edit_timing_change_count_ = 0;
        edit_timing_started_with_scene_ = scene_preview_started_;
        edit_timing_wait_scene_frame_ = edit_timing_started_with_scene_ && show_scene_preview_window_;
        ++edit_timing_sequence_;
    }
    ++edit_timing_depth_;
    return &*edit_timing_;
}

void App::end_edit_timing() noexcept {
    if (--edit_timing_depth_ == 0) {
        edit_timing_status_key_ = program_status_key_;
        if (!pending_inspector_request_ && !edit_timing_wait_scene_frame_) edit_timing_->stop();
    }
}

void App::finish_edit_timing() noexcept {
    if (!edit_timing_ || edit_timing_depth_ != 0 ||
        pending_inspector_request_ || edit_timing_wait_scene_frame_) return;
    edit_timing_->stop();
    last_edit_seconds_ = edit_timing_->seconds();
    last_edit_timing_ = std::move(*edit_timing_);
    edit_timing_.reset();
    try {
        const std::string operation(edit_timing_operation_);
        const std::string id = std::to_string(edit_timing_sequence_);
        const std::string label = "gui." + operation + " id=" + id +
            " changes=" + std::to_string(edit_timing_change_count_) +
            " scene=" + (scene_preview_started_ ? "on" : "off");
        KME_ADD_LOG("[info]edit begin: id=" + id + " operation=" + operation +
                    " scene=" + (edit_timing_started_with_scene_ ? "on" : "off"));
        KME_ADD_LOG("[info]" + last_edit_timing_.format(
            label, last_edit_seconds_, edit_timing_outcome_));
        set_program_status(edit_timing_outcome_ == "scene_refresh_failed"
            ? program_status_key_ : edit_timing_status_key_, format_double(last_edit_seconds_, 3));
    } catch (const std::exception&) {
        std::fputs("[WARN]komapedit: Edit timing output failed\n", stderr);
    }
}

void App::request_edit_ui_operation(PendingEditUiOperation operation) {
    if (operation == PendingEditUiOperation::None || edit_ui_operation_pending()) return;

    const bool apply_operation = operation == PendingEditUiOperation::ApplyInspector ||
        operation == PendingEditUiOperation::ApplyPlanAlignment ||
        operation == PendingEditUiOperation::ApplyNewElement ||
        operation == PendingEditUiOperation::ApplyCreatorMessages ||
        operation == PendingEditUiOperation::ApplyOtherTrackRename;
    if (apply_operation && !edit_actions_available()) return;
    if (operation == PendingEditUiOperation::ApplyInspector &&
        (!inspector_.open || inspector_.edit_id.empty())) {
        return;
    }
    if (operation == PendingEditUiOperation::ApplyNewElement && !new_element_wizard_.open) {
        return;
    }
    if (operation == PendingEditUiOperation::ApplyOtherTrackRename &&
        (other_track_rename_.source_key.empty() || other_track_rename_.apply_key.empty())) {
        return;
    }
    const bool document_edit_available = edit_actions_available() || scenario_edit_actions_available();
    if (!apply_operation &&
        (!document_edit_available || load_state_.running || !has_unsaved_edit_state())) return;

    PendingEditUiOperationState pending;
    pending.operation = operation;
    pending.progress_status_key = apply_operation
        ? "status.edit.applying"
        : (operation == PendingEditUiOperation::Revert ||
           operation == PendingEditUiOperation::DiscardAndResolveClose)
            ? "status.edit.reverting"
            : "status.edit.saving";
    pending.previous_status_key = program_status_key_;
    pending.previous_status_elapsed_suffix = program_status_elapsed_suffix_;
    pending_edit_ui_operation_ = std::move(pending);
    set_program_status(pending_edit_ui_operation_.progress_status_key);
    wake_main_window();
}

void App::process_pending_edit_ui_operation() {
    if (!edit_ui_operation_pending() ||
        !pending_edit_ui_operation_.progress_presented) {
        return;
    }

    PendingEditUiOperationState pending = std::move(pending_edit_ui_operation_);
    pending_edit_ui_operation_ = PendingEditUiOperationState{};

    switch (pending.operation) {
    case PendingEditUiOperation::ApplyInspector:
        apply_inspector_changes();
        break;
    case PendingEditUiOperation::ApplyPlanAlignment:
        apply_plan_alignment_drafts();
        break;
    case PendingEditUiOperation::ApplyNewElement:
        apply_new_element_insert();
        break;
    case PendingEditUiOperation::ApplyCreatorMessages:
        apply_creator_message_drafts();
        break;
    case PendingEditUiOperation::ApplyOtherTrackRename:
        apply_other_track_rename();
        break;
    case PendingEditUiOperation::Save:
        save_pending_document_changes();
        break;
    case PendingEditUiOperation::SaveAndResolveClose:
        if (save_pending_document_changes(false)) finish_pending_close_action();
        break;
    case PendingEditUiOperation::Revert:
        revert_all_pending_edits();
        break;
    case PendingEditUiOperation::DiscardAndResolveClose:
        if (pending_close_action_ != PendingCloseAction::DisableEditMode ||
            discard_pending_edits()) {
            finish_pending_close_action();
        }
        break;
    case PendingEditUiOperation::None:
        break;
    }

    if (std::string_view(program_status_key_) == pending.progress_status_key) {
        program_status_key_ = pending.previous_status_key;
        program_status_elapsed_suffix_ =
            std::move(pending.previous_status_elapsed_suffix);
    }
    if (edit_timing_) {
        // Preserve the final UI result when timing waits for a later scene frame.
        edit_timing_status_key_ = program_status_key_;
    }
    finish_edit_timing();
}

void App::clear_pending_edit_state() {
    plan_alignment_->clear_drafts();
    clear_scene_placement_edit_target();
    pending_edit_ui_operation_ = PendingEditUiOperationState{};
    pending_edit_changes_.clear();
    refresh_pending_edit_counts();
    edit_memory_matches_pending_ledger_ = true;
    original_edit_rows_.clear();
    distance_resolution_choices_.clear();
    distance_resolution_workflow_ = DistanceResolutionWorkflowState{};
    distance_resolution_attempt_history_ = DistanceResolutionAttemptHistory{};
    text_preview_.placement = TextPreviewPlacementState{};
    inspector_ = MapElementInspectorState{};
    lighting_edit_ = LightingEditState{};
    pending_inspector_request_.reset();
    pending_delete_request_.reset();
    pending_other_track_rename_request_.reset();
    other_track_rename_ = OtherTrackRenameState{};
    new_element_wizard_ = NewElementWizardState{};
    discard_all_editable_list_drafts();
}

void App::refresh_pending_edit_counts() {
    pending_edit_counts_ = {};
    for (const auto& entry : pending_edit_changes_) {
        const std::string& operation = entry.second.operation;
        if (operation == "insert") {
            ++pending_edit_counts_.added;
        } else if (operation == "delete") {
            ++pending_edit_counts_.deleted;
        } else {
            ++pending_edit_counts_.modified;
        }
    }
}

bool App::has_pending_edits() const {
    return !pending_edit_changes_.empty();
}

bool App::has_scenario_unsaved_changes() const {
    if (!scenario_preview_ || !scenario_preview_baseline_) return false;
    const ScenarioPreview& current = *scenario_preview_;
    const ScenarioPreview& baseline = *scenario_preview_baseline_;
    const auto paths_equal = [](const std::vector<ScenarioPreviewPath>& a,
                                const std::vector<ScenarioPreviewPath>& b) {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i) {
            if (a[i].path != b[i].path ||
                a[i].has_explicit_weight != b[i].has_explicit_weight ||
                a[i].weight != b[i].weight) return false;
        }
        return true;
    };
    return current.title != baseline.title ||
        !paths_equal(current.routes, baseline.routes) ||
        current.route_title != baseline.route_title ||
        !paths_equal(current.vehicles, baseline.vehicles) ||
        current.vehicle_title != baseline.vehicle_title ||
        current.author != baseline.author || current.image != baseline.image ||
        current.comment != baseline.comment;
}

bool App::scenario_edit_actions_available() const {
    return edit_mode_enabled_ && !scenario_source_path_.empty() &&
        scenario_preview_.has_value() && scenario_preview_baseline_.has_value() &&
        !load_state_.running;
}

void App::update_scenario_route_warning() {
    if (!scenario_preview_) return;
    std::vector<std::string> signature;
    signature.reserve(scenario_preview_->routes.size());
    for (const ScenarioPreviewPath& row : scenario_preview_->routes) signature.push_back(row.path);
    const bool changed = signature != scenario_loaded_route_signature_;
    if (changed) {
        if (!scenario_route_changed_ && !scenario_route_warning_logged_) {
            KME_ADD_LOG(LogSeverity::Warning,
                        "Warning: Scenario map path changed; reload to load the latest map.");
            scenario_route_warning_logged_ = true;
        }
        set_program_status("status.scenario_route_changed");
        scenario_route_changed_ = true;
    } else if (scenario_route_warning_persistent_) {
        // Saving Route changes does not reload the map currently in memory.
        // Keep its warning until the Scenario is reloaded, even if a later
        // draft restores the original Route signature.
        scenario_route_changed_ = true;
        set_program_status("status.scenario_route_changed");
    } else {
        if (scenario_route_changed_) {
            set_program_status("status.edit.mode_enabled");
        }
        scenario_route_changed_ = false;
        scenario_route_warning_logged_ = false;
    }
}

void App::revert_scenario_draft() {
    if (scenario_preview_baseline_) scenario_preview_ = *scenario_preview_baseline_;
    update_scenario_route_warning();
}

std::string App::current_document_entry_path() const {
    return scenario_source_path_.empty() ? file_path_ : scenario_source_path_;
}

bool App::has_unsaved_edit_state() const {
    return has_pending_edits() || has_unapplied_editable_list_drafts() ||
        has_scenario_unsaved_changes() || plan_alignment_->dirty();
}

bool App::row_has_pending_edit(const std::string& edit_id) const {
    return !edit_id.empty() && pending_edit_changes_.find(edit_id) != pending_edit_changes_.end();
}

bool App::row_is_pending_delete(const std::string& edit_id) const {
    auto it = pending_edit_changes_.find(edit_id);
    return it != pending_edit_changes_.end() && it->second.operation == "delete";
}

bool App::edit_actions_available() const {
    return edit_mode_enabled_ && edit_registry_loaded_ && handle_ && has_model_ && !load_state_.running;
}

bool App::plan_alignment_actions_available() const {
    return edit_actions_available() && !edit_ui_operation_pending() &&
        distance_resolution_workflow_.phase == DistanceResolutionPhase::None &&
        !distance_resolution_workflow_.retry_requested;
}

bool App::apply_plan_alignment_drafts() {
    if (!plan_alignment_actions_available() || !plan_alignment_->dirty() ||
        plan_alignment_->dragging()) return false;
    plan_alignment_->set_source(model_, plan_data_source_revision_, repeater_marker_cache_);
    auto changes = pending_edit_changes_;
    for (const auto& [id, draft] : plan_alignment_->drafts()) {
        const auto* target = plan_alignment_->target(id);
        if (!target || (draft.radius && !target->radius) ||
            (draft.gradient && !target->gradient) || row_is_pending_delete(id)) {
            KME_ADD_LOG("[error]2D alignment target is unavailable: " + id);
            set_program_status("status.edit.distance_resolution_blocked");
            return false;
        }
        auto [entry, inserted] = changes.try_emplace(id);
        MapElementPendingChange& change = entry->second;
        if (inserted) {
            std::string error;
            const std::string kind(target->row_kind);
            const auto metadata = resolve_inspector_target_metadata(handle_, id, kind, &error);
            if (!metadata) {
                KME_ADD_LOG("[error]2D alignment target " + id + ": " + error);
                set_program_status("status.edit.distance_resolution_blocked");
                return false;
            }
            change.change_id = "change-" + id;
            change.edit_id = id;
            change.row_kind = kind;
            change.expected_source_hash = metadata->expected_source_hash;
        }
        const auto baseline = original_edit_rows_.find(id);
        const auto set_field = [&](const char* field, double value) {
            if (baseline != original_edit_rows_.end() &&
                table_cell_number(baseline->second.row, field) == value) {
                change.field_changes.erase(field);
            } else {
                std::ostringstream text;
                text << std::setprecision(std::numeric_limits<double>::max_digits10) << value;
                change.field_changes[field] = text.str();
            }
        };
        if (draft.distance && *draft.distance != target->distance) {
            set_field("distance", *draft.distance);
            change.distance_resolution_key.clear();
            change.distance_boundary_token.clear();
            change.distance_expression.clear();
            change.confirm_environment_mismatch = false;
        }
        if (draft.radius && *draft.radius != *target->radius) set_field("radius", *draft.radius);
        if (draft.gradient && draft.gradient->value() != *target->gradient) {
            set_field("gradient", draft.gradient->value());
        }
        if (change.operation == "update" && change.field_changes.empty()) changes.erase(entry);
    }
    return apply_edit_ledger_to_preview(changes, std::nullopt, false, {}, true);
}

void App::set_edit_mode_enabled(bool enabled) {
    if (enabled == edit_mode_enabled_) return;
    if (enabled && !settings_.edit_mode_warning_suppressed) {
        edit_mode_warning_dont_show_ = false;
        popups_.edit_mode_warning = true;
        wake_main_window();
        return;
    }
    if (!enabled && has_unsaved_edit_state()) {
        request_close_action(PendingCloseAction::DisableEditMode);
        return;
    }

    apply_edit_mode_enabled(enabled);
}

void App::apply_edit_mode_enabled(bool enabled) {
    edit_mode_enabled_ = enabled;
    settings_.edit_mode_enabled = edit_mode_enabled_;
    persist_user_settings();

    if (!edit_mode_enabled_) {
        if (mode_ == Mode::Edit || mode_ == Mode::NewAtMileage) {
            set_2d_mode(previous_navigation_mode_);
        }
        plan_alignment_->clear_drafts();
        clear_scene_placement_edit_target();
        inspector_.open = false;
        pending_inspector_request_.reset();
        distance_resolution_choices_.clear();
        distance_resolution_workflow_ = DistanceResolutionWorkflowState{};
        distance_resolution_attempt_history_ = DistanceResolutionAttemptHistory{};
        text_preview_.placement = TextPreviewPlacementState{};
        discard_all_editable_list_drafts();
        edit_memory_matches_pending_ledger_ = pending_edit_changes_.empty();
        set_program_status("status.edit.mode_disabled");
        KME_ADD_LOG("[info]edit mode disabled");
        return;
    }

    set_program_status("status.edit.mode_enabled");
    KME_ADD_LOG("[info]edit mode enabled");
    if (has_model_ && !file_path_.empty() && !edit_registry_loaded_ && !load_state_.running) {
        begin_edit_metadata_load();
    }
}

void App::request_close_action(PendingCloseAction action) {
    if (action == PendingCloseAction::None || edit_ui_operation_pending()) return;
    if (has_unsaved_edit_state()) {
        pending_close_action_ = action;
        popups_.close_unsaved_confirm = true;
        wake_main_window();
        return;
    }

    if (action == PendingCloseAction::DisableEditMode) {
        apply_edit_mode_enabled(false);
    } else if (action == PendingCloseAction::ExitApplication) {
        PostQuitMessage(0);
    }
}

void App::request_exit() {
    request_close_action(PendingCloseAction::ExitApplication);
}

bool App::snapshot_local_preview_row(const std::string& edit_id, const std::string& row_kind) {
    if (edit_id.empty() || row_kind.empty()) return false;
    if (original_edit_rows_.find(edit_id) != original_edit_rows_.end()) return true;
    std::vector<TableRow>* rows = inspector_rows_for_kind(model_, row_kind);
    if (!rows) return false;
    size_t row_index = 0;
    if (!find_row_index_by_edit_id(*rows, edit_id, row_index)) return false;
    original_edit_rows_[edit_id] = MapElementPreviewSnapshot{row_kind, (*rows)[row_index], row_index};
    return true;
}

bool App::restore_local_preview_change(const std::string& edit_id, const std::string& row_kind,
                                       bool refresh_preview) {
    auto snapshot = original_edit_rows_.find(edit_id);
    if (snapshot == original_edit_rows_.end()) return true;
    const std::string effective_row_kind = row_kind.empty() ? snapshot->second.row_kind : row_kind;
    std::vector<TableRow>* rows = inspector_rows_for_kind(model_, effective_row_kind);
    if (!rows) return false;

    size_t row_index = 0;
    if (find_row_index_by_edit_id(*rows, edit_id, row_index)) {
        (*rows)[row_index] = snapshot->second.row;
    } else {
        size_t insert_index = std::min(snapshot->second.row_index, rows->size());
        rows->insert(rows->begin() + static_cast<std::ptrdiff_t>(insert_index), snapshot->second.row);
    }
    bool requires_full_scene_refresh = false;
    auto pending = pending_edit_changes_.find(edit_id);
    if (pending != pending_edit_changes_.end()) {
        requires_full_scene_refresh =
            (effective_row_kind == "structure.put" &&
             pending->second.field_changes.find("structureKey") !=
                 pending->second.field_changes.end()) ||
            (effective_row_kind == "signal.put" &&
             pending->second.field_changes.find("signalAspectKey") !=
                 pending->second.field_changes.end());
    }
    original_edit_rows_.erase(snapshot);
    if (refresh_preview) {
        refresh_local_preview_after_edit(
            effective_row_kind, requires_full_scene_refresh ? std::string{} : edit_id);
    }
    return true;
}

bool App::apply_local_preview_change(const MapElementPendingChange& change,
                                     bool refresh_preview) {
    if (change.edit_id.empty() || change.row_kind.empty()) return false;
    std::vector<TableRow>* rows = inspector_rows_for_kind(model_, change.row_kind);
    if (!rows) return false;

    size_t row_index = 0;
    const bool row_found = find_row_index_by_edit_id(*rows, change.edit_id, row_index);
    if (!row_found && change.operation != "delete") return false;
    if (row_found && !snapshot_local_preview_row(change.edit_id, change.row_kind)) return false;

    if (change.operation == "delete") {
        if (row_found) rows->erase(rows->begin() + static_cast<std::ptrdiff_t>(row_index));
        if (refresh_preview) refresh_local_preview_after_edit(change.row_kind);
        return true;
    }

    if (change.operation != "update" || !row_found) return false;
    TableRow& row = (*rows)[row_index];
    // The ledger is replayed from its baseline, including fields removed by a
    // later Apply. Mirror the backend reset before applying its sparse fields.
    row = original_edit_rows_.at(change.edit_id).row;
    for (const auto& field : change.field_changes) {
        if (field.first == "comment") {
            row.resource_comments.clear();
            if (!field.second.empty()) row.resource_comments.push_back(field.second);
            continue;
        }
        set_inspector_row_field_value(
            row, change.row_kind, field.first, field.second,
            model_.distance_origin);
    }
    if ((change.row_kind == "structure.model" ||
         change.row_kind == "sound.list" ||
         change.row_kind == "sound3D.list") &&
        change.field_changes.find("filePath") != change.field_changes.end()) {
        row.cells["resolvedFilePath"] = resolve_list_asset_path(
            row.source.file_path, table_cell(row, "filePath"));
    }
    const bool requires_full_scene_refresh =
        (change.row_kind == "structure.put" &&
         change.field_changes.find("structureKey") != change.field_changes.end()) ||
        (change.row_kind == "signal.put" &&
         change.field_changes.find("signalAspectKey") != change.field_changes.end());
    if (refresh_preview) {
        refresh_local_preview_after_edit(
            change.row_kind, requires_full_scene_refresh ? std::string{} : change.edit_id);
    }
    return true;
}

bool map_element_inspector_field_forced_read_only(
    std::string_view row_kind, std::string_view field_key) noexcept {
    return row_kind == "otherTrack.change" && field_key == "trackKey";
}

std::string structure_model_path_for_key(const MapModel& model,
                                         const std::string& structure_key) {
    if (structure_key.empty()) return {};
    for (const TableRow& row : model.structure_models) {
        if (resource_key_values_equal(
                table_cell(row, "structureKey"), structure_key)) {
            return table_cell(row, "resolvedFilePath");
        }
    }
    return {};
}

Canvas3DPlacementEditTarget scene_edit_target_from_row(
    const TableRow& row, Canvas3DSceneEditKind kind, std::string model_path) {
    Canvas3DPlacementEditTarget target;
    target.kind = kind;
    target.edit_id = row.edit_id;
    target.model_path = std::move(model_path);
    target.track_key = table_cell(row, "trackKey");
    target.put_between_track_key1 = table_cell(row, "trackKey1");
    target.put_between_track_key2 = table_cell(row, "trackKey2");
    target.put_between_flag =
        kme::truncating_int_or_zero(table_cell_number(row, "flag")) & 1;
    target.distance = table_cell_number(row, "distance");
    target.x = table_cell_number(row, "x");
    target.y = table_cell_number(row, "y");
    target.z = table_cell_number(row, "z");
    target.rx = table_cell_number(row, "rx");
    target.ry = table_cell_number(row, "ry");
    target.rz = table_cell_number(row, "rz");
    target.tilt = table_cell_number(row, "tilt");
    target.span = table_cell_number(row, "span");
    return target;
}

bool App::update_scene_placement_instance_from_model(const std::string& edit_id,
                                                     const std::string& row_kind) {
    if (!scene_preview_started_ || !scene_preview_canvas_) return true;
    const bool signal = row_kind == "signal.put";
    const bool put_between = row_kind == "structure.between";
    const std::vector<TableRow>& rows = signal ? model_.signals
        : put_between ? model_.structures_between : model_.structures;
    size_t row_index = 0;
    if (!find_row_index_by_edit_id(rows, edit_id, row_index)) return false;
    std::string model_path;
    if (put_between) {
        model_path = structure_model_path_for_key(
            model_, table_cell(rows[row_index], "structureKey"));
        if (model_path.empty()) return false;
    }
    return scene_preview_canvas_->update_scene_placement_instance(
        scene_edit_target_from_row(
            rows[row_index],
            signal ? Canvas3DSceneEditKind::Signal
                : put_between ? Canvas3DSceneEditKind::StructurePutBetween
                              : Canvas3DSceneEditKind::Structure,
            std::move(model_path)));
}

bool App::update_scene_repeater_segment_from_model(const std::string& edit_id) {
    if (!scene_preview_started_ || !scene_preview_canvas_) return true;
    size_t row_index = 0;
    if (!find_row_index_by_edit_id(model_.repeaters, edit_id, row_index)) return false;
    return scene_preview_canvas_->update_scene_repeater_segment(
        scene_edit_target_from_row(model_.repeaters[row_index],
                                   Canvas3DSceneEditKind::Repeater));
}

void App::refresh_local_preview_after_edit(const std::string& row_kind,
                                           const std::string& edit_id) {
    refresh_local_preview_after_edits({{row_kind, edit_id}});
}

void App::refresh_local_preview_after_edits(const std::map<std::string, std::string>& targets) {
    if (targets.empty()) return;
    GuiTiming::Stage timing(kme::timing::GuiStage::RefreshLocal);
    if (targets.size() == 1 && targets.count("creator.message") != 0) {
        invalidate_table_cache();
        return;
    }
    const auto has = [&](const char* kind) { return targets.count(kind) != 0; };
    if (has("station.put") || has("station.list")) {
        normalize_station_preview_rows(model_);
    }
    if (has("cabIlluminance.change")) {
        normalize_cab_illuminance_preview_rows(model_);
    }
    if (has("speedlimit")) rebuild_speed_limit_runtime_cache(model_);
    const bool alignment_changed = has("curve") || has("gradient") || has("otherTrack.change");
    if ((has("include") || alignment_changed) && scene_preview_started_ && scene_preview_canvas_) {
        scene_preview_dirty_ = true;
        scene_preview_preserve_models_on_rebuild_ = true;
        scene_preview_preserve_camera_on_rebuild_ = true;
    }
    Canvas3DSceneMapRefreshOptions map_refresh;
    map_refresh.route_stations = has("station.put") || has("station.list");
    static constexpr std::array<const char*, 22> k_marker_row_kinds = {
        "station.put", "station.list", "irregularity.change", "beacon.put",
        "preTrain.pass",
        "mapSound.play", "mapSound3D.put", "rollingNoise.change",
        "flangeNoise.change", "jointNoise.play", "background.change",
        "adhesion.change", "cabIlluminance.change", "fog.change",
        "legacyFog.change",
        "drawDistance.change", "speedlimit", "section.begin",
        "section.speedLimit", "curve", "gradient",
        "otherTrack.change",
    };
    map_refresh.markers = std::any_of(
        k_marker_row_kinds.begin(), k_marker_row_kinds.end(),
        [&](const char* candidate) { return has(candidate); });
    map_refresh.fog = has("fog.change") || has("legacyFog.change");
    map_refresh.draw_distances = has("drawDistance.change");
    map_refresh.speed_limits = has("speedlimit");
    map_refresh.section_signals = has("section.begin") || has("section.speedLimit");
    if ((map_refresh.route_stations || map_refresh.markers || map_refresh.fog ||
         map_refresh.draw_distances || map_refresh.speed_limits ||
         map_refresh.section_signals) &&
        scene_preview_started_ && scene_preview_canvas_ && !scene_preview_dirty_) {
        std::string error;
        GuiTiming::Stage scene_timing(kme::timing::GuiStage::SceneMapContent);
        if (!scene_preview_canvas_->refresh_scene_map_content(model_, map_refresh, error)) {
            KME_ADD_LOG("[warn]3D scene marker refresh failed, scheduling full rebuild: " +
                    (error.empty() ? std::string("unknown error") : error));
            scene_preview_dirty_ = true;
            scene_preview_preserve_models_on_rebuild_ = true;
            scene_preview_preserve_camera_on_rebuild_ = true;
        }
    }
    timing.next(kme::timing::GuiStage::RefreshTablesMarkers);
    if (targets.size() == 1 && has("speedlimit")) {
        refresh_speed_limit_table_cache();
        rebuild_speed_limit_marker_overlay_cache();
    } else {
        invalidate_table_cache();
        rebuild_marker_overlay_cache();
    }
    sync_marker_visibility_sizes();
    timing.next(kme::timing::GuiStage::ScenePlacements);
    // The scheduled rebuild consumes the complete updated model. Updating the
    // outgoing scene here would rebuild its markers/chunks only to discard them.
    if (!scene_preview_started_ || !scene_preview_canvas_ || scene_preview_dirty_) return;

    bool affects_scene_dynamic = has("structure.model") || has("background.change");
    for (const auto& target : targets) {
        const std::string& row_kind = target.first;
        const std::string& edit_id = target.second;
        if (row_kind == "structure.put" || row_kind == "structure.between" || row_kind == "signal.put") {
            if (edit_id.empty() || !update_scene_placement_instance_from_model(edit_id, row_kind)) {
                affects_scene_dynamic = true;
            }
        } else if (row_kind == "repeater") {
            const auto pending = pending_edit_changes_.find(edit_id);
            const bool position_only = pending != pending_edit_changes_.end() &&
                !pending->second.field_changes.empty() &&
                std::all_of(pending->second.field_changes.begin(),
                            pending->second.field_changes.end(),
                            [](const auto& field) {
                                return field.first == "x" || field.first == "y" || field.first == "z";
                            });
            if (!position_only || !update_scene_repeater_segment_from_model(edit_id)) {
                affects_scene_dynamic = true;
            }
        }
    }
    if (affects_scene_dynamic) {
        GuiTiming::Stage scene_timing(kme::timing::GuiStage::SceneDynamicContent);
        std::string error;
        if (!scene_preview_canvas_->refresh_scene_dynamic_content(model_, station_jump_index_, error)) {
            KME_ADD_LOG("[warn]3D scene dynamic refresh failed, scheduling full rebuild: " +
                    (error.empty() ? std::string("unknown error") : error));
            scene_preview_dirty_ = true;
            scene_preview_preserve_models_on_rebuild_ = true;
            scene_preview_preserve_camera_on_rebuild_ = true;
        }
    }
}

void normalize_station_preview_rows(MapModel& model) {
    std::stable_sort(model.station_list_rows.begin(), model.station_list_rows.end(),
                     [](const TableRow& a, const TableRow& b) {
                         double da = table_cell_number(a, "_distance");
                         double db = table_cell_number(b, "_distance");
                         if (da != db) return da < db;
                         return table_cell_number(a, "_order") < table_cell_number(b, "_order");
                     });

    model.station_names.clear();
    for (const TableRow& definition : model.station_definition_rows) {
        const std::string key = ascii_lower(table_cell(definition, "stationKey"));
        if (!key.empty()) {
            model.station_names[key] = table_cell(definition, "stationName");
        }
    }
    model.station_positions.clear();
    model.stations.clear();
    std::set<std::string> seen;
    size_t own_row = 0;
    for (size_t i = 0; i < model.station_list_rows.size(); ++i) {
        TableRow& row = model.station_list_rows[i];
        double distance = table_cell_number(row, "_distance");
        row.cells["rowNumber"] = std::to_string(i + 1);
        row.cells["dist"] = format_double(distance - model.distance_origin, 0);

        std::string key = table_cell(row, "posKey");
        if (key.empty()) continue;
        Station station;
        station.key = key;
        auto station_name = model.station_names.find(ascii_lower(key));
        station.name = station_name == model.station_names.end() ? key : station_name->second;
        if (station.name.empty()) station.name = key;
        row.cells["stationName"] = station.name;
        station.distance = distance;
        station.mileage = distance - model.distance_origin;
        if (!model.own.empty()) {
            while (own_row + 1 < model.own.rows && model.own.at(own_row, 0) < distance) ++own_row;
            if (own_row >= model.own.rows) own_row = model.own.rows - 1;
            station.x = model.own.at(own_row, 1);
            station.y = model.own.at(own_row, 2);
            station.z = model.own.at(own_row, 3);
        }
        model.station_positions.push_back(station);
        if (seen.insert(key).second) model.stations.push_back(std::move(station));
    }
    bind_station_position_edit_ids(model);
}

int inspector_request_match_score(const TableRow& row,
                                  const MapElementInspectorRequest& request) {
    int score = 0;
    bool source_matched = false;
    if (!request.source_file.empty() && row.source.file_path == request.source_file) {
        source_matched = true;
        score += 100;
        if (request.line > 0 && row.source.line > 0) {
            int line_delta = std::abs(row.source.line - request.line);
            if (line_delta == 0) {
                score += 40;
            } else if (line_delta == 1) {
                score += 30;
            } else if (line_delta <= 3) {
                score += 10;
            } else {
                score -= std::min(line_delta, 30);
            }
        }
        if (request.column > 0 && row.source.column == request.column) score += 5;
    }

    int matched_fields = 0;
    for (const auto& field : request.field_values) {
        const std::string row_value = trim_gui_ascii_copy(
            inspector_row_field_value(row, request.row_kind, field.first));
        if (row_value == field.second) {
            score += 8;
            ++matched_fields;
        } else {
            score -= 3;
        }
    }

    const int required_field_matches = request.field_values.size() <= 1 ? 1 : 2;
    if (!source_matched && matched_fields < required_field_matches) return std::numeric_limits<int>::min();
    return score;
}

const TableRow* find_model_row_for_inspector_request(const MapModel& model,
                                                     const MapElementInspectorRequest& request,
                                                     std::string& resolved_edit_id,
                                                     size_t& resolved_row_index) {
    const std::vector<TableRow>* rows = inspector_rows_for_kind(model, request.row_kind);
    if (!rows) return nullptr;

    for (const TableRow& row : *rows) {
        if (!request.edit_id.empty() && row.edit_id == request.edit_id) {
            resolved_edit_id = request.edit_id;
            resolved_row_index = static_cast<size_t>(&row - rows->data());
            return &row;
        }
    }

    if (request.source_file.empty() && request.field_values.empty()) return nullptr;

    const TableRow* best = nullptr;
    int best_score = std::numeric_limits<int>::min();
    bool ambiguous = false;
    for (const TableRow& row : *rows) {
        if (row.edit_id.empty()) continue;
        int score = inspector_request_match_score(row, request);
        if (score > best_score) {
            best = &row;
            best_score = score;
            ambiguous = false;
        } else if (score == best_score) {
            ambiguous = true;
        }
    }

    if (!best || ambiguous || best_score == std::numeric_limits<int>::min()) return nullptr;
    resolved_edit_id = best->edit_id;
    resolved_row_index = static_cast<size_t>(best - rows->data());
    return best;
}

bool App::delete_element_target(const MapElementDeleteRequest& request) {
    EditTimingScope operation(*this, "delete");
    GuiTiming::Stage timing(kme::timing::GuiStage::DeletePrepareApply);
    if (!edit_actions_available() || request.edit_id.empty() ||
        !row_kind_supports_delete(request.row_kind)) {
        return false;
    }
    if (distance_resolution_workflow_.phase != DistanceResolutionPhase::None ||
        distance_resolution_workflow_.retry_requested) {
        cancel_distance_resolution_workflow();
    }
    std::map<std::string, MapElementPendingChange> candidate = pending_edit_changes_;
    std::set<std::string> repeater_chain_edit_ids;
    std::set<std::string> related_delete_ids;
    auto make_delete_change = [&](const std::string& edit_id, const std::string& row_kind) {
        MapElementDeleteRequest target_request = request;
        target_request.edit_id = edit_id;
        target_request.row_kind = row_kind;
        MapElementPendingChange change;
        change.change_id = "delete-" + edit_id;
        change.edit_id = edit_id;
        change.row_kind = row_kind;
        change.operation = "delete";
        std::string metadata_error;
        change.expected_source_hash = delete_expected_source_hash(
            model_, pending_edit_changes_, handle_, target_request, &metadata_error);
        if (!metadata_error.empty()) {
            KME_ADD_LOG("[warn]delete target metadata fallback: " + metadata_error);
        }
        return change;
    };
    auto cancel_insert_or_add_delete = [&](const std::string& edit_id,
                                           const std::string& row_kind) {
        const auto pending = candidate.find(edit_id);
        if (pending != candidate.end() &&
            pending->second.operation == "insert") {
            // The row does not exist on the disk baseline. Removing its insert
            // from the complete replay ledger is the source-backed equivalent
            // of deleting it before Save.
            candidate.erase(pending);
            return;
        }
        candidate[edit_id] = make_delete_change(edit_id, row_kind);
    };

    if (request.row_kind == "curve" || request.row_kind == "gradient") {
        const std::vector<TableRow>& rows = request.row_kind == "curve"
            ? model_.curve_rows : model_.gradient_rows;
        size_t selected_index = 0;
        if (!find_row_index_by_edit_id(rows, request.edit_id, selected_index)) return false;
        const TableRow* primary = &rows[selected_index];
        const std::string primary_edit_id = table_cell(*primary, "_primaryEditId");
        if (!primary_edit_id.empty()) {
            if (!find_row_index_by_edit_id(rows, primary_edit_id, selected_index)) return false;
            primary = &rows[selected_index];
        } else if (ascii_lower(table_cell(*primary, "method")).find("begintransition") !=
                   std::string::npos) {
            KME_ADD_LOG("[warn]unpaired BeginTransition cannot be deleted");
            return false;
        }
        related_delete_ids.insert(primary->edit_id);
        cancel_insert_or_add_delete(primary->edit_id, request.row_kind);
        const std::string transition_edit_id = table_cell(*primary, "_transitionEditId");
        if (!transition_edit_id.empty()) {
            related_delete_ids.insert(transition_edit_id);
            cancel_insert_or_add_delete(transition_edit_id, request.row_kind);
        }
    } else if (request.row_kind == "repeater") {
        const std::optional<RepeaterDeleteChain> chain =
            repeater_delete_chain_for_edit_id(model_, request.edit_id);
        if (!chain || chain->begin_source_indices.empty() ||
            chain->selected_begin_index >= chain->begin_source_indices.size()) {
            KME_ADD_LOG("[warn]Repeater delete target is not a linked Begin statement: " +
                    request.edit_id);
            return false;
        }
        if (chain->begin_source_indices.size() == 1 &&
            request.repeater_mode != RepeaterDeleteMode::EntireChain) {
            KME_ADD_LOG("[warn]Repeater change-point delete requires multiple Begins");
            return false;
        }
        if (chain->selected_begin_index == 0 &&
            (request.repeater_mode == RepeaterDeleteMode::TrimToChangePoint ||
             request.repeater_mode == RepeaterDeleteMode::StartFromChangePoint)) {
            KME_ADD_LOG("[warn]Repeater delete mode is unavailable for the first Begin");
            return false;
        }

        std::vector<std::string> begin_edit_ids;
        begin_edit_ids.reserve(chain->begin_source_indices.size());
        for (size_t source_index : chain->begin_source_indices) {
            if (source_index >= model_.repeaters.size() ||
                model_.repeaters[source_index].edit_id.empty()) {
                KME_ADD_LOG("[warn]Repeater chain is missing editable Begin metadata");
                return false;
            }
            const std::string& edit_id = model_.repeaters[source_index].edit_id;
            begin_edit_ids.push_back(edit_id);
            repeater_chain_edit_ids.insert(edit_id);
        }
        std::optional<std::string> end_edit_id;
        if (chain->end_source_index) {
            if (*chain->end_source_index >= model_.repeaters.size() ||
                model_.repeaters[*chain->end_source_index].edit_id.empty()) {
                KME_ADD_LOG("[warn]Repeater chain is missing editable End metadata");
                return false;
            }
            end_edit_id = model_.repeaters[*chain->end_source_index].edit_id;
            repeater_chain_edit_ids.insert(*end_edit_id);
        }

        const auto add_delete = [&](const std::string& edit_id) {
            cancel_insert_or_add_delete(edit_id, "repeater");
        };
        const size_t selected = chain->selected_begin_index;
        switch (request.repeater_mode) {
            case RepeaterDeleteMode::EntireChain:
                for (const std::string& edit_id : begin_edit_ids) add_delete(edit_id);
                if (end_edit_id) add_delete(*end_edit_id);
                break;
            case RepeaterDeleteMode::ChangePoint:
                add_delete(begin_edit_ids[selected]);
                break;
            case RepeaterDeleteMode::TrimToChangePoint: {
                MapElementDeleteRequest target_request = request;
                target_request.edit_id = begin_edit_ids[selected];
                target_request.row_kind = "repeater";
                const auto pending = candidate.find(target_request.edit_id);
                if (pending != candidate.end() &&
                    pending->second.operation == "insert") {
                    MapElementPendingChange change = pending->second;
                    std::map<std::string, std::string> end_fields;
                    for (const char* key : {"distance", "repeaterKey"}) {
                        const auto field = change.field_changes.find(key);
                        if (field != change.field_changes.end()) {
                            end_fields.emplace(field->first, field->second);
                        }
                    }
                    end_fields.emplace("method", "End");
                    change.field_changes = std::move(end_fields);
                    change.repeater_pair_id.clear();
                    change.confirm_repeater_change_point = false;
                    candidate[target_request.edit_id] = std::move(change);
                } else {
                    MapElementPendingChange change;
                    change.change_id = "repeater-trim-" + target_request.edit_id;
                    change.edit_id = target_request.edit_id;
                    change.row_kind = "repeater";
                    change.operation = "update";
                    change.field_changes.emplace("method", "End");
                    std::string metadata_error;
                    change.expected_source_hash = delete_expected_source_hash(
                        model_, pending_edit_changes_, handle_, target_request, &metadata_error);
                    if (!metadata_error.empty()) {
                        KME_ADD_LOG("[warn]Repeater trim metadata fallback: " + metadata_error);
                    }
                    candidate[change.edit_id] = std::move(change);
                }
                for (size_t index = selected + 1; index < begin_edit_ids.size(); ++index) {
                    add_delete(begin_edit_ids[index]);
                }
                if (end_edit_id) add_delete(*end_edit_id);
                break;
            }
            case RepeaterDeleteMode::StartFromChangePoint:
                for (size_t index = 0; index < selected; ++index) add_delete(begin_edit_ids[index]);
                break;
        }
    } else {
        cancel_insert_or_add_delete(request.edit_id, request.row_kind);
    }

    timing.next(kme::timing::GuiStage::DeleteApply);
    if (apply_edit_ledger_to_preview(candidate, std::nullopt, true)) {
        const bool close_repeater_inspector = inspector_.open && inspector_.row_kind == "repeater" &&
            repeater_chain_edit_ids.find(inspector_.edit_id) != repeater_chain_edit_ids.end();
        if (close_repeater_inspector ||
            (inspector_.open && related_delete_ids.find(inspector_.edit_id) !=
                                  related_delete_ids.end()) ||
            (inspector_.open && inspector_.edit_id == request.edit_id)) {
            clear_scene_placement_edit_target();
            inspector_ = MapElementInspectorState{};
            pending_inspector_request_.reset();
        }
        set_program_status("status.edit.pending_delete");
        return true;
    }
    return false;
}

KvUtf8View edit_utf8_view(const std::string& text) {
    return {text.empty() ? nullptr : text.data(), static_cast<std::uint64_t>(text.size())};
}

struct TypedEditBatchStorage {
    std::vector<KvEditChange> changes;
    std::vector<KvEditField> fields;

    KvEditBatch view() const {
        return {changes.empty() ? nullptr : changes.data(),
                static_cast<std::uint64_t>(changes.size()),
                fields.empty() ? nullptr : fields.data(),
                static_cast<std::uint64_t>(fields.size())};
    }
};

TypedEditBatchStorage typed_edit_batch(
    const std::map<std::string, MapElementPendingChange>& inputs) {
    // KvUtf8View is non-owning. Keep the reserved field name in static
    // storage instead of creating a temporary std::string from a literal.
    static constexpr KvUtf8View k_insert_row_kind_field_name{
        "rowKind", sizeof("rowKind") - 1};
    static constexpr KvUtf8View k_repeater_pair_id_field_name{
        "repeaterPairId", sizeof("repeaterPairId") - 1};
    const auto is_ordered_source_insert = [](
        const MapElementPendingChange& change) {
        return change.operation == "insert" &&
            (change.row_kind == "station.list" ||
             change.row_kind == "structure.model" ||
             change.row_kind == "signal.aspect" ||
             change.row_kind == "sound.list" ||
             change.row_kind == "sound3D.list" ||
             change.row_kind == "creator.message");
    };
    std::vector<const MapElementPendingChange*> ordered;
    ordered.reserve(inputs.size());
    for (const auto& input : inputs) ordered.push_back(&input.second);
    std::map<std::pair<std::string, std::string>, std::vector<size_t>>
        insert_groups;
    for (size_t index = 0; index < ordered.size(); ++index) {
        const MapElementPendingChange& change = *ordered[index];
        if (is_ordered_source_insert(change)) {
            insert_groups[{change.target_file_path, change.insert_before_edit_id}]
                .push_back(index);
        }
    }
    for (auto& entry : insert_groups) {
        std::vector<size_t>& indices = entry.second;
        std::stable_sort(indices.begin(), indices.end(), [&](size_t left, size_t right) {
            const MapElementPendingChange& a = *ordered[left];
            const MapElementPendingChange& b = *ordered[right];
            if (a.source_insert_order != b.source_insert_order) {
                return a.source_insert_order < b.source_insert_order;
            }
            return a.change_id < b.change_id;
        });
        std::vector<const MapElementPendingChange*> members;
        members.reserve(indices.size());
        for (size_t index : indices) members.push_back(ordered[index]);
        std::sort(indices.begin(), indices.end());
        for (size_t index = 0; index < indices.size(); ++index) {
            ordered[indices[index]] = members[index];
        }
    }
    TypedEditBatchStorage storage;
    storage.changes.reserve(inputs.size());
    size_t field_count = 0;
    for (const MapElementPendingChange* source : ordered) {
        field_count += source->field_changes.size();
        if (source->operation == "insert") ++field_count;
        if (!source->repeater_pair_id.empty()) ++field_count;
    }
    storage.fields.reserve(field_count);
    for (const MapElementPendingChange* source_pointer : ordered) {
        const MapElementPendingChange& source = *source_pointer;
        KvEditChange change{};
        change.change_id = edit_utf8_view(source.change_id);
        change.edit_id = edit_utf8_view(source.edit_id);
        if (source.operation == "update") change.operation = KV_EDIT_UPDATE;
        else if (source.operation == "insert") change.operation = KV_EDIT_INSERT;
        else if (source.operation == "delete") change.operation = KV_EDIT_DELETE;
        else throw std::runtime_error("unsupported GUI edit operation: " + source.operation);
        if (source.confirm_environment_mismatch) {
            change.flags |= KV_EDIT_CHANGE_CONFIRM_ENVIRONMENT_MISMATCH;
        }
        if (source.confirm_repeater_change_point) {
            change.flags |= KV_EDIT_CHANGE_CONFIRM_REPEATER_CHANGE_POINT;
        }
        change.fields.offset = static_cast<std::uint64_t>(storage.fields.size());
        change.fields.count = static_cast<std::uint64_t>(source.field_changes.size());
        if (source.operation == "insert") ++change.fields.count;
        if (!source.repeater_pair_id.empty()) ++change.fields.count;
        if (source.operation == "insert") {
            // The maploader derives insert row kinds from this reserved field
            // and pops it before any typed edit processing runs.
            storage.fields.push_back({k_insert_row_kind_field_name,
                                      edit_utf8_view(source.row_kind)});
        }
        if (!source.repeater_pair_id.empty()) {
            storage.fields.push_back({k_repeater_pair_id_field_name,
                                      edit_utf8_view(source.repeater_pair_id)});
        }
        for (const auto& field : source.field_changes) {
            storage.fields.push_back({edit_utf8_view(field.first), edit_utf8_view(field.second)});
        }
        change.replacement_statement = edit_utf8_view(source.replacement_statement);
        change.target_file_path = edit_utf8_view(source.target_file_path);
        change.expected_source_hash = edit_utf8_view(source.expected_source_hash);
        change.insert_before_edit_id = edit_utf8_view(source.insert_before_edit_id);
        change.distance_resolution_key = edit_utf8_view(source.distance_resolution_key);
        change.distance_boundary_token = edit_utf8_view(source.distance_boundary_token);
        change.distance_expression = edit_utf8_view(source.distance_expression);
        storage.changes.push_back(change);
    }
    return storage;
}

static std::string_view edit_report_text(const KvEditReportSnapshot& report, KvStringRef ref) {
    if (!report.string_data || ref.offset > report.string_size ||
        ref.length > report.string_size - ref.offset) {
        return {};
    }
    return {report.string_data + ref.offset, static_cast<size_t>(ref.length)};
}

std::string edit_report_string(const KvEditReportSnapshot& report, KvStringRef ref) {
    return std::string(edit_report_text(report, ref));
}

bool App::validate_resource_list_file_change_candidate(
    const std::map<std::string, MapElementPendingChange>& changes,
    ResourceListKind kind) {
    if (!edit_actions_available()) return false;
    TypedEditBatchStorage batch_storage = typed_edit_batch(changes);
    const KvEditBatch batch = batch_storage.view();
    KvEditReportSnapshot report{};
    if (!kv_edit_dry_run_typed(handle_, &batch, &report, sizeof(report))) {
        const char* error = kv_get_last_error();
        KME_ADD_LOG(std::string("[error]resource-list replacement dry run failed: ") +
                (error && *error ? error : "unknown error"));
        return false;
    }

    const char* header_error = nullptr;
    const char* status_key = nullptr;
    switch (kind) {
    case ResourceListKind::Station:
        header_error = "resource-list-header-mismatch:station";
        status_key = "status.edit.not_station_list_file";
        break;
    case ResourceListKind::Structure:
        header_error = "resource-list-header-mismatch:structure";
        status_key = "status.edit.not_structure_list_file";
        break;
    case ResourceListKind::Signal:
        header_error = "resource-list-header-mismatch:signal";
        status_key = "status.edit.not_signal_aspect_list_file";
        break;
    case ResourceListKind::Sound:
    case ResourceListKind::Sound3D:
        header_error = "resource-list-header-mismatch:sound";
        status_key = "status.edit.not_sound_list_file";
        break;
    case ResourceListKind::Count:
        return false;
    }
    bool header_mismatch = false;
    if (report.blocking_errors) {
        for (std::uint64_t i = 0; i < report.blocking_error_count; ++i) {
            const std::string message = edit_report_string(
                report, report.blocking_errors[i]);
            header_mismatch = header_mismatch ||
                message.find(header_error) != std::string::npos;
        }
    }
    if (!parse_and_log_edit_report(report, {})) {
        if (header_mismatch) set_program_status(status_key);
        return false;
    }
    return true;
}

bool edit_report_span_valid(KvSpan span, std::uint64_t size) {
    return span.offset <= size && span.count <= size - span.offset;
}

DistanceResolutionRequest distance_resolution_request_from_typed(
    const KvEditReportSnapshot& report, const KvDistanceResolutionRow& input) {
    DistanceResolutionRequest request;
    request.resolution_key = edit_report_string(report, input.resolution_key);
    request.reason = edit_report_string(report, input.reason);
    request.source_file = edit_report_string(report, input.source_file);
    request.target_distance = format_double(input.target_distance, 6);
    request.variable_name = edit_report_string(report, input.variable_name);
    request.suggested_expression = edit_report_string(report, input.suggested_expression);
    request.insertion_preview = edit_report_string(report, input.insertion_preview);
    request.can_confirm_reuse = input.can_confirm_reuse != 0;
    request.source_section_first_line = input.source_section_first_line;
    request.source_section_last_line = input.source_section_last_line;
    request.source_section_direction = edit_report_string(
        report, input.source_section_direction);
    auto append_strings = [&](KvSpan span, std::vector<std::string>& output) {
        if (!edit_report_span_valid(span, report.string_ref_count) ||
            (span.count != 0 && !report.string_refs)) return;
        output.reserve(static_cast<size_t>(span.count));
        for (std::uint64_t i = 0; i < span.count; ++i) {
            output.push_back(edit_report_string(report, report.string_refs[span.offset + i]));
        }
    };
    append_strings(input.include_stack, request.include_stack);
    append_strings(input.affected_edit_ids, request.affected_edit_ids);
    if (edit_report_span_valid(input.allowed_boundaries, report.boundary_count) &&
        (input.allowed_boundaries.count == 0 || report.boundaries)) {
        request.allowed_boundaries.reserve(static_cast<size_t>(input.allowed_boundaries.count));
        for (std::uint64_t i = 0; i < input.allowed_boundaries.count; ++i) {
            const KvDistanceBoundaryRow& source =
                report.boundaries[input.allowed_boundaries.offset + i];
            request.allowed_boundaries.push_back({edit_report_string(report, source.token),
                                                   source.line, source.column,
                                                   source.recommended != 0});
        }
    }
    return request;
}

bool apply_committed_edit_state(MapModel& model, const KvEditReportSnapshot& report,
                                std::string& error) {
    if (report.committed_file_count == 0) return true;
    if (!report.committed_files || (report.committed_row_count != 0 && !report.committed_rows)) {
        error = "edit commit report is missing committed metadata";
        return false;
    }

    struct RowIndex {
        std::vector<const KvEditCommittedRow*> by_position;
        std::unordered_map<std::string_view, const KvEditCommittedRow*> by_id;
        size_t count = 0;
    };
    std::unordered_map<std::string_view, RowIndex> indices;
    size_t row_count = 0;
    for (const auto& family : k_edit_metadata_table_rows) {
        if (!family.editable) continue;
        const size_t count = (model.*family.member).size();
        indices[family.label].by_position.resize(count);
        row_count += count;
    }
    for (std::uint64_t i = 0; i < report.committed_row_count; ++i) {
        const auto& item = report.committed_rows[i];
        const auto kind = edit_report_text(report, item.row_kind);
        const auto found = indices.find(kind);
        if (found == indices.end()) continue;
        RowIndex& index = found->second;
        if (item.row_index >= index.by_position.size() || index.by_position[item.row_index]) {
            error = "edit commit row mapping is invalid for " + std::string(kind);
            return false;
        }
        index.by_position[item.row_index] = &item;
        ++index.count;
        const auto id = edit_report_text(report, item.edit_id);
        if (!id.empty() && !index.by_id.emplace(id, &item).second) {
            error = "edit commit contains a duplicate editId for " + std::string(kind) + ": " +
                std::string(id);
            return false;
        }
    }

    std::vector<std::pair<TableRow*, EditSourceInfo>> row_updates;
    row_updates.reserve(row_count);
    for (const auto& family : k_edit_metadata_table_rows) {
        if (!family.editable) continue;
        auto& rows = model.*family.member;
        const RowIndex& index = indices.at(family.label);
        if (index.count != rows.size()) {
            error = std::string("edit commit row count mismatch for ") + family.label;
            return false;
        }
        for (size_t i = 0; i < rows.size(); ++i) {
            TableRow& row = rows[i];
            const KvEditCommittedRow* item = index.by_position[i];
            if (!row.edit_id.empty()) {
                const auto found = index.by_id.find(row.edit_id);
                if (found == index.by_id.end()) {
                    error = std::string("edit commit lost stable row identity for ") +
                        family.label + ": " + row.edit_id;
                    return false;
                }
                item = found->second;
            } else if (!edit_report_text(report, item->edit_id).empty()) {
                error = std::string("edit commit could not bind row metadata for ") + family.label;
                return false;
            }
            row_updates.emplace_back(&row, EditSourceInfo{
                edit_report_string(report, item->file_path), item->line, item->column,
                edit_report_string(report, item->raw_text_preview)});
        }
    }

    std::unordered_map<std::string_view, EditSourceFileInfo*> files;
    files.reserve(model.edit_files.size());
    for (auto& file : model.edit_files) files.emplace(file.file_path, &file);
    struct FileUpdate {
        EditSourceFileInfo* file;
        std::string source_hash;
        size_t byte_length;
    };
    std::vector<FileUpdate> file_updates;
    file_updates.reserve(files.size());
    for (std::uint64_t i = 0; i < report.committed_file_count; ++i) {
        const auto& item = report.committed_files[i];
        const auto found = files.find(edit_report_text(report, item.file_path));
        if (found != files.end()) {
            file_updates.push_back({found->second, edit_report_string(report, item.source_hash),
                                    static_cast<size_t>(item.byte_length)});
        }
    }

    for (auto& update : row_updates) update.first->source = std::move(update.second);
    for (auto& update : file_updates) {
        update.file->source_hash = std::move(update.source_hash);
        update.file->byte_length = update.byte_length;
    }
    return true;
}

bool apply_committed_edit_report_to_model(MapModel& model,
                                          const KvEditReportSnapshot& report,
                                          std::string& error_message) {
    error_message.clear();
    if (report.version != KV_EDIT_REPORT_SNAPSHOT_VERSION ||
        report.structure_size < sizeof(KvEditReportSnapshot)) {
        error_message = "edit commit report version or size mismatch";
        return false;
    }
    if (!report.ok) {
        error_message = "edit commit report is not successful";
        return false;
    }
    return apply_committed_edit_state(model, report, error_message);
}

bool App::parse_and_log_edit_report(const KvEditReportSnapshot& report,
                                    const std::string& success_prefix,
                                    int* update_count,
                                    int* delete_count,
                                    int* changed_file_count,
                                    std::vector<DistanceResolutionRequest>* resolution_requests) {
    if (resolution_requests) resolution_requests->clear();
    if (report.version != KV_EDIT_REPORT_SNAPSHOT_VERSION ||
        report.structure_size < sizeof(KvEditReportSnapshot)) {
        KME_ADD_LOG("[error]edit report version or size mismatch");
        return false;
    }
    // A recoverable request from another group cannot make a blocked batch
    // applicable. Never open a manual workflow alongside a blocking error.
    if (resolution_requests && report.blocking_error_count == 0 &&
        report.resolution_request_count != 0 &&
        report.resolution_requests) {
        resolution_requests->reserve(static_cast<size_t>(report.resolution_request_count));
        for (std::uint64_t i = 0; i < report.resolution_request_count; ++i) {
            DistanceResolutionRequest request = distance_resolution_request_from_typed(
                report, report.resolution_requests[i]);
            if (!request.resolution_key.empty()) resolution_requests->push_back(std::move(request));
        }
    }
    if (report.warnings) {
        for (std::uint64_t i = 0; i < report.warning_count; ++i) {
            KME_ADD_LOG("[warn]" + edit_report_string(report, report.warnings[i]));
        }
    }
    bool repeater_key_conflict = false;
    bool other_track_key_conflict = false;
    if (report.blocking_errors) {
        for (std::uint64_t i = 0; i < report.blocking_error_count; ++i) {
            const std::string message =
                edit_report_string(report, report.blocking_errors[i]);
            repeater_key_conflict = repeater_key_conflict ||
                message.rfind(
                    "Repeater key overlaps another Repeater interval", 0) == 0;
            other_track_key_conflict = other_track_key_conflict ||
                message.rfind("Other-track key already exists in map", 0) == 0;
            KME_ADD_LOG("[error]" + message);
        }
    }
    if (report.blocking_error_count != 0) {
        distance_resolution_choices_.clear();
        distance_resolution_workflow_ = DistanceResolutionWorkflowState{};
        text_preview_.placement = TextPreviewPlacementState{};
        set_program_status("status.edit.distance_resolution_blocked");
    }
    const int updates = report.update_count;
    const int deletes = report.delete_count;
    const int files = static_cast<int>(std::min<std::uint64_t>(
        report.changed_file_count, static_cast<std::uint64_t>(std::numeric_limits<int>::max())));
    if (update_count) *update_count = updates;
    if (delete_count) *delete_count = deletes;
    if (changed_file_count) *changed_file_count = files;
    bool ok = report.ok != 0 && report.blocking_error_count == 0;
    if (!ok && repeater_key_conflict) {
        set_program_status("status.edit.repeater_key_conflict");
    } else if (!ok && other_track_key_conflict) {
        set_program_status("status.edit.other_track_key_conflict");
    }
    if (ok) {
        std::string committed_state_error;
        if (!apply_committed_edit_state(model_, report, committed_state_error)) {
            KME_ADD_LOG("[error]saved edit metadata refresh failed; Reload is required: " +
                    committed_state_error);
            clear_pending_edit_state();
            edit_registry_loaded_ = false;
            ok = false;
        }
    }
    if (ok && !success_prefix.empty()) {
        KME_ADD_LOG(success_prefix + ": updates=" + std::to_string(updates) +
                ", deletes=" + std::to_string(deletes) +
                ", files=" + std::to_string(files));
    }
    return ok;
}

bool App::sync_edit_memory_with_ledger(
    const std::map<std::string, MapElementPendingChange>& changes,
    std::vector<DistanceResolutionRequest>* resolution_requests) {
    if (resolution_requests) resolution_requests->clear();
    if (!edit_actions_available()) return false;

    GuiTiming::Stage timing(kme::timing::GuiStage::BackendReset);

    if (!kv_edit_reset_memory(handle_)) {
        edit_memory_matches_pending_ledger_ = false;
        const char* err = kv_get_last_error();
        KME_ADD_LOG(std::string("[error]edit memory reset failed: ") +
                (err ? err : "unknown error"));
        return false;
    }
    edit_memory_matches_pending_ledger_ = changes.empty();
    if (changes.empty()) {
        KME_ADD_LOG("[info]edit memory reset to disk baseline");
        return true;
    }

    timing.next(kme::timing::GuiStage::BackendBatch);
    TypedEditBatchStorage batch_storage = typed_edit_batch(changes);
    const KvEditBatch batch = batch_storage.view();
    KvEditReportSnapshot report{};
    timing.next(kme::timing::GuiStage::BackendApply);
    if (!kv_edit_apply_to_memory_typed(handle_, &batch, &report, sizeof(report))) {
        edit_memory_matches_pending_ledger_ = false;
        const char* err = kv_get_last_error();
        KME_ADD_LOG(std::string("[error]edit memory apply failed: ") +
                (err ? err : "unknown error"));
        return false;
    }

    timing.next(kme::timing::GuiStage::BackendReport);
    if (!parse_and_log_edit_report(report, "[info]edit memory updated",
                                   nullptr, nullptr, nullptr, resolution_requests)) {
        edit_memory_matches_pending_ledger_ = false;
        return false;
    }
    edit_memory_matches_pending_ledger_ = true;
    return true;
}

bool App::apply_edit_ledger_to_preview(const std::map<std::string, MapElementPendingChange>& changes,
                                       std::optional<MapElementInspectorRequest> reload_request,
                                       bool applying_delete,
                                       std::string resolution_origin_edit_id,
                                       bool applying_plan_alignment) {
    EditTimingScope operation(*this, applying_delete ? "delete" : "apply");
    GuiTiming::Stage timing(kme::timing::GuiStage::PreviewBackup);
    edit_timing_change_count_ = changes.size();
    if (!edit_actions_available()) return false;
    prepare_distance_resolution_operation(changes);
    const bool ended_batch = !pending_edit_changes_.empty() && changes.empty();
    const bool reapplies_inspector_change = reload_request.has_value();

    // The backend working copy and the locally patched table rows form one
    // preview transaction. Back up only the row kinds touched by either ledger
    // so a local lookup failure cannot leave a validated backend candidate that
    // Save would commit while the GUI still shows the previous ledger.
    std::set<std::string> affected_row_kinds;
    for (const auto& entry : pending_edit_changes_) {
        if (!entry.second.row_kind.empty()) affected_row_kinds.insert(entry.second.row_kind);
    }
    for (const auto& entry : changes) {
        if (!entry.second.row_kind.empty()) affected_row_kinds.insert(entry.second.row_kind);
    }
    std::map<std::string, std::vector<TableRow>> row_backups;
    for (const std::string& row_kind : affected_row_kinds) {
        if (std::vector<TableRow>* rows = inspector_rows_for_kind(model_, row_kind)) {
            row_backups.emplace(row_kind, *rows);
        }
    }
    const auto snapshot_backup = original_edit_rows_;
    // Keep the disk-relative originals across partial and full hydration. New
    // inserts have no baseline row; their insert operation owns all fields.
    for (const auto& entry : changes) {
        if (entry.second.operation != "insert" &&
            inspector_rows_for_kind(model_, entry.second.row_kind) &&
            !snapshot_local_preview_row(entry.first, entry.second.row_kind)) {
            original_edit_rows_ = snapshot_backup;
            KME_ADD_LOG("[error]failed to capture local edit baseline: " + entry.first);
            return false;
        }
    }

    timing.next(kme::timing::GuiStage::PreviewBackend);
    std::vector<DistanceResolutionRequest> resolution_requests;
    if (!sync_edit_memory_with_ledger(changes, &resolution_requests)) {
        GuiTiming::Stage rollback_timing(kme::timing::GuiStage::PreviewRollback);
        original_edit_rows_ = snapshot_backup;
        if (!pending_edit_changes_.empty()) {
            sync_edit_memory_with_ledger(pending_edit_changes_);
        }
        if (!resolution_requests.empty()) {
            edit_timing_outcome_ = "needs_source_choice";
            begin_distance_resolution_workflow(
                changes, std::move(reload_request), applying_delete,
                std::move(resolution_origin_edit_id), resolution_requests, applying_plan_alignment);
        }
        return false;
    }

    auto rollback_local_preview = [&]() {
        GuiTiming::Stage rollback_timing(kme::timing::GuiStage::PreviewRollback);
        for (auto& backup : row_backups) {
            if (std::vector<TableRow>* rows =
                    inspector_rows_for_kind(model_, backup.first)) {
                *rows = std::move(backup.second);
            }
        }
        original_edit_rows_ = snapshot_backup;
        std::map<std::string, std::string> rollback_targets;
        for (const std::string& row_kind : affected_row_kinds) rollback_targets.emplace(row_kind, "");
        refresh_local_preview_after_edits(rollback_targets);

        edit_memory_matches_pending_ledger_ = false;
        if (!sync_edit_memory_with_ledger(pending_edit_changes_)) {
            KME_ADD_LOG("[error]failed to restore maploader working copy after "
                    "a local preview error; Save is blocked");
        }
        refresh_text_preview_from_working_copy();
        return false;
    };

    timing.next(kme::timing::GuiStage::PreviewHydration);
    const bool signal_aspects_hydrated =
        affected_row_kinds.find("signal.aspect") !=
        affected_row_kinds.end();
    const bool creator_messages_hydrated =
        affected_row_kinds.count("creator.message") != 0;
    const bool alignment_hydrated =
        affected_row_kinds.find("curve") != affected_row_kinds.end() ||
        affected_row_kinds.find("gradient") != affected_row_kinds.end() ||
        affected_row_kinds.find("otherTrack.change") != affected_row_kinds.end();
    const auto ledger_contains_insert = [](const auto& ledger) {
        return std::any_of(
            ledger.begin(), ledger.end(),
            [](const auto& entry) { return entry.second.operation == "insert"; });
    };
    const auto ledger_contains_include_edit = [](const auto& ledger) {
        return std::any_of(ledger.begin(), ledger.end(), [](const auto& entry) {
            return entry.second.row_kind == "include" &&
                (entry.second.operation == "delete" ||
                 entry.second.operation == "update");
        });
    };
    const auto ledger_contains_resource_list_load_edit = [](const auto& ledger) {
        return std::any_of(ledger.begin(), ledger.end(), [](const auto& entry) {
            return entry.second.row_kind == "resourceList.load" &&
                entry.second.operation == "update";
        });
    };
    const bool full_insert_hydration =
        ledger_contains_insert(changes) ||
        ledger_contains_insert(pending_edit_changes_) ||
        ledger_contains_include_edit(changes) ||
        ledger_contains_include_edit(pending_edit_changes_) ||
        ledger_contains_resource_list_load_edit(changes) ||
        ledger_contains_resource_list_load_edit(pending_edit_changes_);
    const auto hydrate_preview_snapshot = [&](const KvMapSnapshot& snapshot) {
        MapModel refreshed = hydrate_map_snapshot(snapshot, model_.path, 0.0);
        std::map<std::string, const OtherTrack*> previous_tracks;
        for (const OtherTrack& track : model_.other_tracks) {
            previous_tracks[track.key] = &track;
        }
        for (OtherTrack& track : refreshed.other_tracks) {
            const auto previous = previous_tracks.find(track.key);
            if (previous == previous_tracks.end()) continue;
            track.visible = previous->second->visible;
            track.color = previous->second->color;
            track.range_min = previous->second->range_min;
            track.range_max = previous->second->range_max;
        }
        return refreshed;
    };
    if (!full_insert_hydration &&
        (signal_aspects_hydrated || alignment_hydrated || creator_messages_hydrated)) {
        GuiTiming::Stage partial_refresh(kme::timing::GuiStage::SnapshotPartialRefresh);
        KvMapSnapshot snapshot{};
        GuiTiming::Stage snapshot_fetch(kme::timing::GuiStage::SnapshotGet);
        const bool snapshot_loaded = kv_get_map_snapshot(
                handle_, KV_MAP_SNAPSHOT_VERSION,
                &snapshot, sizeof(snapshot)) != 0;
        snapshot_fetch.finish();
        if (!snapshot_loaded ||
            snapshot.version != KV_MAP_SNAPSHOT_VERSION ||
            snapshot.structure_size < sizeof(KvMapSnapshot) ||
            (signal_aspects_hydrated && snapshot.signal_aspect_count != 0 &&
             !snapshot.signal_aspects) ||
            (creator_messages_hydrated && snapshot.creator_message_count != 0 &&
             !snapshot.creator_messages) ||
            (alignment_hydrated &&
             ((snapshot.curve_count != 0 && !snapshot.curves) ||
              (snapshot.gradient_count != 0 && !snapshot.gradients) ||
              (snapshot.other_track_change_count != 0 &&
               !snapshot.other_track_changes)))) {
            const char* error = kv_get_last_error();
            KME_ADD_LOG(
                "[error]failed to refresh typed rows from the "
                "validated working copy" +
                std::string(error && *error
                    ? ": " + std::string(error)
                    : std::string{}));
            return rollback_local_preview();
        }
        if (signal_aspects_hydrated) {
            model_.signal_aspects = hydrate_signal_aspect_rows(snapshot);
        }
        if (creator_messages_hydrated) {
            model_.creator_messages = hydrate_creator_message_rows(snapshot);
        }
        if (alignment_hydrated) {
            MapModel refreshed = hydrate_preview_snapshot(snapshot);
            model_.own = std::move(refreshed.own);
            model_.curve = std::move(refreshed.curve);
            model_.other_tracks = std::move(refreshed.other_tracks);
            model_.controlpoints = std::move(refreshed.controlpoints);
            model_.own_events = std::move(refreshed.own_events);
            model_.curve_rows = std::move(refreshed.curve_rows);
            model_.gradient_rows = std::move(refreshed.gradient_rows);
            model_.other_track_changes = std::move(refreshed.other_track_changes);
            model_.distance_origin = refreshed.distance_origin;
            model_.height_origin = refreshed.height_origin;
            model_.origin_angle = refreshed.origin_angle;
            model_.default_min = refreshed.default_min;
            model_.default_max = refreshed.default_max;
            for (size_t i = 0; i < 3; ++i) model_.cp_arb[i] = refreshed.cp_arb[i];
            normalize_station_preview_rows(model_);
        }
    }

    if (full_insert_hydration) {
        // An insert creates rows with brand-new edit ids, so the local
        // row-patching loops below cannot target them. Re-hydrate the whole
        // model from the validated working-copy snapshot; every pending
        // change of the batch is already reflected in it.
        GuiTiming::Stage full_refresh(kme::timing::GuiStage::SnapshotFullRefresh);
        KvMapSnapshot snapshot{};
        GuiTiming::Stage snapshot_fetch(kme::timing::GuiStage::SnapshotGet);
        const bool snapshot_loaded = kv_get_map_snapshot(
                handle_, KV_MAP_SNAPSHOT_VERSION,
                &snapshot, sizeof(snapshot)) != 0;
        snapshot_fetch.finish();
        if (!snapshot_loaded ||
            snapshot.version != KV_MAP_SNAPSHOT_VERSION ||
            snapshot.structure_size < sizeof(KvMapSnapshot)) {
            const char* error = kv_get_last_error();
            KME_ADD_LOG(
                "[error]failed to refresh the model after element "
                "insertion" +
                std::string(error && *error
                    ? ": " + std::string(error)
                    : std::string{}));
            return rollback_local_preview();
        }
        model_ = hydrate_preview_snapshot(snapshot);
        normalize_station_preview_rows(model_);
    }

    timing.next(kme::timing::GuiStage::PreviewRows);
    std::map<std::string, std::string> refresh_targets;
    auto note_refresh_target = [&](const std::string& row_kind, const std::string& edit_id,
                                   bool force_full_refresh) {
        auto entry = refresh_targets.emplace(row_kind, force_full_refresh ? std::string{} : edit_id);
        if (!entry.second && (force_full_refresh || entry.first->second != edit_id)) {
            entry.first->second.clear();
        }
    };
    auto needs_full_refresh = [](const MapElementPendingChange& change) {
        return change.operation == "delete" ||
            (change.row_kind == "structure.put" && change.field_changes.count("structureKey") != 0) ||
            (change.row_kind == "signal.put" && change.field_changes.count("signalAspectKey") != 0) ||
            (change.row_kind == "repeater" &&
             std::any_of(change.field_changes.begin(), change.field_changes.end(),
                         [](const auto& field) {
                             return field.first != "x" && field.first != "y" && field.first != "z";
                         }));
    };
    if (signal_aspects_hydrated) {
        note_refresh_target("signal.aspect", std::string{}, true);
    }
    if (creator_messages_hydrated) {
        note_refresh_target("creator.message", std::string{}, true);
    }
    if (alignment_hydrated) {
        note_refresh_target("curve", std::string{}, true);
        note_refresh_target("gradient", std::string{}, true);
        note_refresh_target("otherTrack.change", std::string{}, true);
    }
    if (full_insert_hydration) {
        for (const std::string& row_kind : affected_row_kinds) {
            note_refresh_target(row_kind, std::string{}, true);
        }
    }

    for (const auto& kv : pending_edit_changes_) {
        if (changes.find(kv.first) != changes.end()) continue;
        if ((signal_aspects_hydrated && kv.second.row_kind == "signal.aspect") ||
            (creator_messages_hydrated && kv.second.row_kind == "creator.message") ||
            (alignment_hydrated &&
             (kv.second.row_kind == "curve" || kv.second.row_kind == "gradient" ||
              kv.second.row_kind == "otherTrack.change")) ||
            full_insert_hydration) {
            continue;
        }
        if (!restore_local_preview_change(kv.first, kv.second.row_kind, false)) {
            KME_ADD_LOG("[error]failed to restore local edit preview: " + kv.first);
            return rollback_local_preview();
        }
        note_refresh_target(kv.second.row_kind, kv.first, needs_full_refresh(kv.second));
    }

    for (const auto& kv : changes) {
        if ((signal_aspects_hydrated && kv.second.row_kind == "signal.aspect") ||
            (creator_messages_hydrated && kv.second.row_kind == "creator.message") ||
            (alignment_hydrated &&
             (kv.second.row_kind == "curve" || kv.second.row_kind == "gradient" ||
              kv.second.row_kind == "otherTrack.change")) ||
            full_insert_hydration) {
            continue;
        }
        if (!apply_local_preview_change(kv.second, false)) {
            KME_ADD_LOG("[error]failed to apply local edit preview: " + kv.first);
            return rollback_local_preview();
        }
        // A reverted resource field is absent from the new baseline-relative
        // ledger, but its previous preview still needs a dynamic refresh.
        const auto previous = pending_edit_changes_.find(kv.first);
        const bool force_full_refresh = needs_full_refresh(kv.second) ||
            (previous != pending_edit_changes_.end() && needs_full_refresh(previous->second));
        note_refresh_target(kv.second.row_kind, kv.first, force_full_refresh);
    }
    for (auto original = original_edit_rows_.begin(); original != original_edit_rows_.end();) {
        const auto pending = changes.find(original->first);
        if (pending == changes.end() || pending->second.operation == "insert") {
            original = original_edit_rows_.erase(original);
        } else {
            ++original;
        }
    }
    pending_edit_changes_ = changes;
    refresh_pending_edit_counts();
    timing.next(kme::timing::GuiStage::PreviewRefresh);
    refresh_local_preview_after_edits(refresh_targets);
    if (ended_batch) {
        distance_resolution_choices_.clear();
    }
    if (reload_request) {
        pending_inspector_request_ = std::move(reload_request);
    } else if (applying_delete && inspector_.open) {
        set_program_status("status.edit.pending_delete");
    } else if (!pending_edit_changes_.empty() && inspector_.open) {
        set_program_status("status.edit.applied_to_preview");
    }
    if (reapplies_inspector_change) set_program_status("status.edit.applied_to_preview");
    if (applying_plan_alignment) {
        plan_alignment_->clear_drafts();
        set_program_status("status.edit.applied_to_preview");
    }
    timing.next(kme::timing::GuiStage::PreviewText);
    refresh_text_preview_from_working_copy();
    distance_resolution_attempt_history_.rejected_choices.clear();
    edit_timing_outcome_ = "success";
    return true;
}

bool App::check_save_drafts() {
    if (plan_alignment_->dirty()) {
        set_program_status("status.edit.apply_plan_before_save");
        return false;
    }
    if (has_unapplied_editable_list_drafts()) {
        KME_ADD_LOG("[warning]Save blocked by unapplied editable-list drafts");
        set_program_status("status.edit.apply_list_before_save");
        return false;
    }
    return true;
}

bool App::save_pending_edits(bool refresh_inspector) {
    EditTimingScope operation(*this, "save");
    if (!edit_actions_available() || !check_save_drafts()) return false;
    if (!has_pending_edits()) {
        edit_timing_outcome_ = "no_changes";
        return false;
    }
    return commit_pending_map_edits(refresh_inspector);
}

bool App::commit_pending_map_edits(bool refresh_inspector) {
    GuiTiming::Stage timing(kme::timing::GuiStage::SavePrepare);

    if (!edit_memory_matches_pending_ledger_) {
        std::vector<DistanceResolutionRequest> replay_requests;
        if (!sync_edit_memory_with_ledger(pending_edit_changes_, &replay_requests)) {
            KME_ADD_LOG("[error]edit save blocked because the pending ledger "
                    "could not be restored to the maploader working copy");
            return false;
        }
    }

    const bool inspector_target_deleted = inspector_.open && row_is_pending_delete(inspector_.edit_id);
    if (inspector_.scene_rotation_draft) clear_scene_placement_edit_target();
    std::optional<MapElementInspectorRequest> inspector_request;
    if (refresh_inspector && inspector_.open && !inspector_target_deleted) {
        inspector_request = make_inspector_reload_request(inspector_);
    }

    // Apply/Revert/Delete keep the maploader working copy synchronized with the
    // pending ledger. Save is only the disk-write boundary; resetting, replaying,
    // or rebuilding the GUI model here would parse the same map state again.
    edit_timing_change_count_ = pending_edit_changes_.size();
    timing.next(kme::timing::GuiStage::SaveCommit);
    KvEditReportSnapshot report{};
    if (!kv_edit_commit_typed(handle_, &report, sizeof(report))) {
        const char* err = kv_get_last_error();
        KME_ADD_LOG(std::string("[error]edit save failed: ") + (err ? err : "unknown error"));
        return false;
    }

    timing.next(kme::timing::GuiStage::SaveMetadata);
    int committed_file_count = 0;
    if (!parse_and_log_edit_report(report, "[info]edit save committed",
                                   nullptr, nullptr, &committed_file_count)) {
        return false;
    }
    if (committed_file_count <= 0) {
        edit_memory_matches_pending_ledger_ = false;
        KME_ADD_LOG("[error]edit save returned no committed source files; "
                "the pending ledger was retained");
        return false;
    }
    distance_resolution_choices_.clear();
    distance_resolution_workflow_ = DistanceResolutionWorkflowState{};
    distance_resolution_attempt_history_ = DistanceResolutionAttemptHistory{};
    text_preview_.placement = TextPreviewPlacementState{};
    pending_edit_changes_.clear();
    refresh_pending_edit_counts();
    edit_memory_matches_pending_ledger_ = true;
    original_edit_rows_.clear();
    timing.next(kme::timing::GuiStage::SaveText);
    refresh_text_preview_from_working_copy();
    timing.next(kme::timing::GuiStage::SaveInspector);
    if (refresh_inspector && inspector_target_deleted) {
        inspector_.open = false;
    } else if (inspector_request) {
        open_element_inspector(*inspector_request);
    }
    set_program_status("status.edit.saved");
    refresh_creator_message_history(false);
    edit_timing_outcome_ = "success";
    return true;
}

bool App::save_pending_document_changes(bool refresh_inspector) {
    EditTimingScope operation(*this, "save");
    if (load_state_.running || !(edit_actions_available() || scenario_edit_actions_available())) {
        return false;
    }
    if (!check_save_drafts()) return false;
    const bool map_dirty = has_pending_edits();
    const bool scenario_dirty = has_scenario_unsaved_changes();
    const bool scenario_route_warning_before_save = scenario_route_changed_;
    if (!map_dirty && !scenario_dirty) {
        edit_timing_outcome_ = "no_changes";
        return false;
    }

    if (map_dirty) {
        if (!edit_actions_available() || !commit_pending_map_edits(refresh_inspector)) return false;
        if (scenario_dirty && scenario_route_changed_) {
            KME_ADD_LOG(LogSeverity::Warning,
                        "Scenario save deferred because its Route path changed after Map save.");
            set_program_status("status.scenario_save_deferred");
            edit_timing_outcome_ = "partial_success";
            return false;
        }
    }
    if (!scenario_dirty) return true;
    edit_timing_outcome_ = "failed";
    if (!scenario_edit_actions_available() || !scenario_preview_) return false;

    ScenarioPreview& draft = *scenario_preview_;
    std::vector<KvScenarioEditPathRow> routes;
    routes.reserve(draft.routes.size());
    for (const ScenarioPreviewPath& row : draft.routes) {
        routes.push_back({KvUtf8View{row.path.data(), static_cast<uint64_t>(row.path.size())},
                          row.weight, row.has_explicit_weight ? 1u : 0u, 0u});
    }
    std::vector<KvScenarioEditPathRow> vehicles;
    vehicles.reserve(draft.vehicles.size());
    for (const ScenarioPreviewPath& row : draft.vehicles) {
        vehicles.push_back({KvUtf8View{row.path.data(), static_cast<uint64_t>(row.path.size())},
                            row.weight, row.has_explicit_weight ? 1u : 0u, 0u});
    }
    const auto view = [](const std::string& value) {
        return KvUtf8View{value.data(), static_cast<uint64_t>(value.size())};
    };
    KvScenarioEditDocument request{};
    request.version = KV_SCENARIO_EDIT_DOCUMENT_VERSION;
    request.structure_size = sizeof(request);
    request.expected_source_hash = view(draft.source_hash);
    request.title = view(draft.title);
    request.routes = routes.empty() ? nullptr : routes.data();
    request.route_count = routes.size();
    request.route_title = view(draft.route_title);
    request.vehicles = vehicles.empty() ? nullptr : vehicles.data();
    request.vehicle_count = vehicles.size();
    request.vehicle_title = view(draft.vehicle_title);
    request.author = view(draft.author);
    request.image = view(draft.image);
    request.comment = view(draft.comment);

    const KvScenarioSnapshot* snapshot = kv_save_scenario_document(
        scenario_source_path_.c_str(), &request);
    if (!snapshot) {
        const char* error = kv_get_last_error();
        KME_ADD_LOG(std::string("[error]Scenario save failed: ") +
                    (error && *error ? error : "maploader failed"));
        if (map_dirty) {
            KME_ADD_LOG("[error]Map was saved, Scenario was not saved; Scenario draft retained.");
            set_program_status("status.scenario_save_failed_after_map");
        } else {
            set_program_status("status.scenario_save_failed");
        }
        return false;
    }
    const std::unique_ptr<const KvScenarioSnapshot, decltype(&kv_free_scenario_snapshot)> snapshot_owner(
        snapshot, &kv_free_scenario_snapshot);
    try {
        const ScenarioPreview saved = hydrate_scenario_snapshot(*snapshot);
        scenario_preview_ = saved;
        scenario_preview_baseline_ = saved;
        if (scenario_route_warning_before_save) {
            scenario_route_warning_persistent_ = true;
        }
        update_scenario_route_warning();
        KME_ADD_LOG("[info]Scenario saved: " + scenario_source_path_);
        set_program_status(scenario_route_changed_
                               ? "status.scenario_route_changed"
                               : "status.scenario_saved");
        edit_timing_outcome_ = "success";
    } catch (const std::exception& e) {
        KME_ADD_LOG(std::string("[error]Scenario save snapshot was invalid: ") + e.what());
        set_program_status("status.scenario_save_failed");
        return false;
    }
    return true;
}

bool App::discard_pending_edits() {
    if (has_pending_edits() && !apply_edit_ledger_to_preview({}, std::nullopt, false)) return false;
    clear_scene_placement_edit_target();
    distance_resolution_choices_.clear();
    distance_resolution_workflow_ = DistanceResolutionWorkflowState{};
    distance_resolution_attempt_history_ = DistanceResolutionAttemptHistory{};
    text_preview_.placement = TextPreviewPlacementState{};
    discard_all_editable_list_drafts();
    plan_alignment_->clear_drafts();
    if (has_scenario_unsaved_changes()) revert_scenario_draft();
    return true;
}

bool App::revert_all_pending_edits() {
    if (!(edit_actions_available() || scenario_edit_actions_available()) ||
        !has_unsaved_edit_state()) return false;

    std::optional<MapElementInspectorRequest> inspector_request;
    if (inspector_.open && !inspector_.edit_id.empty()) {
        MapElementInspectorRequest request;
        request.edit_id = inspector_.edit_id;
        request.row_kind = inspector_.row_kind;
        request.source_file = inspector_.source_file;
        request.line = inspector_.line;
        request.column = inspector_.column;
        inspector_request = std::move(request);
    }

    if (!discard_pending_edits()) return false;

    if (inspector_request && !open_element_inspector(*inspector_request)) {
        inspector_ = MapElementInspectorState{};
        pending_inspector_request_.reset();
    }
    set_program_status("status.edit.reverted");
    return true;
}

bool App::resolve_pending_close_action(bool save_changes) {
    const PendingCloseAction action = pending_close_action_;
    if (action == PendingCloseAction::None) return true;

    if (save_changes) {
        request_edit_ui_operation(PendingEditUiOperation::SaveAndResolveClose);
        return false;
    }
    request_edit_ui_operation(PendingEditUiOperation::DiscardAndResolveClose);
    return false;
}

void App::finish_pending_close_action() {
    const PendingCloseAction action = pending_close_action_;
    pending_close_action_ = PendingCloseAction::None;
    if (action == PendingCloseAction::DisableEditMode) {
        apply_edit_mode_enabled(false);
    } else if (action == PendingCloseAction::ExitApplication) {
        PostQuitMessage(0);
    }
}
