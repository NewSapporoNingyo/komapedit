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
#include "edit_batch.h"
#include "scenario_draft.h"
#include "edit_diagnostics.h"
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
    return map_commit_running_ ||
        pending_edit_ui_operation_.operation != PendingEditUiOperation::None;
}

App::GuiTiming::Trace* App::begin_edit_timing(const char* operation) noexcept {
    if (!edit_timing_) {
        edit_timing_.emplace();
        edit_timing_operation_ = operation;
        edit_timing_outcome_ = "failed";
        edit_timing_change_count_ = 0;
        edit_timing_started_with_scene_ = scene_preview_started_;
        edit_timing_wait_scene_frame_ = edit_timing_started_with_scene_ && window_visibility_.show_scene_preview_window;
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
        KME_ADD_LOG(LogSeverity::Info, "edit begin: id=" + id + " operation=" + operation +
                    " scene=" + (edit_timing_started_with_scene_ ? "on" : "off"));
        KME_ADD_LOG(LogSeverity::Info, last_edit_timing_.format(
            label, last_edit_seconds_, edit_timing_outcome_));
        set_program_status(edit_timing_outcome_ == "scene_refresh_failed"
            ? program_status_key_ : edit_timing_status_key_, format_double(last_edit_seconds_, 3));
    } catch (const std::bad_alloc&) {
        std::fputs("[WARN]komapedit: Edit timing output failed\n", stderr);
    }
}

void App::request_edit_ui_operation(PendingEditUiOperation operation) {
    if (operation == PendingEditUiOperation::None || edit_ui_operation_pending()) return;

    const bool apply_operation = operation == PendingEditUiOperation::ApplyPlanAlignment ||
        operation == PendingEditUiOperation::ApplyNewElement ||
        operation == PendingEditUiOperation::ApplyCreatorMessages ||
        operation == PendingEditUiOperation::ApplyOtherTrackRename;
    if (apply_operation && !edit_actions_available()) return;
    if (operation == PendingEditUiOperation::ApplyNewElement && !new_element_wizard_.open) {
        return;
    }
    if (operation == PendingEditUiOperation::ApplyOtherTrackRename &&
        (other_track_rename_.source_key.empty() || other_track_rename_.apply_key.empty())) {
        return;
    }
    const bool document_edit_available = edit_actions_available() || scenario_edit_actions_available();
    const bool history_action = operation == PendingEditUiOperation::Undo ||
        operation == PendingEditUiOperation::Redo;
    const bool has_redo = map_edit_history_cursor_ < map_edit_history_.size();
    if (!apply_operation && (!document_edit_available || load_state_.running ||
        !(has_unsaved_edit_state() || hot_edit_input_active_ || history_action ||
          (operation == PendingEditUiOperation::Revert && has_redo)))) return;

    PendingEditUiOperationState pending;
    pending.operation = operation;
    pending.progress_status_key = apply_operation || history_action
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
    if (pending_edit_ui_operation_.operation == PendingEditUiOperation::None ||
        !pending_edit_ui_operation_.progress_presented) {
        return;
    }

    PendingEditUiOperationState pending = std::move(pending_edit_ui_operation_);
    pending_edit_ui_operation_ = PendingEditUiOperationState{};

    switch (pending.operation) {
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
        if (live_map_edits_) {
            queued_document_save_ = pending.operation;
            if (!blocked_map_edit_) set_program_status("status.edit.waiting_to_save");
        } else {
            save_pending_document_changes();
        }
        break;
    case PendingEditUiOperation::SaveAndResolveClose:
        if (live_map_edits_) {
            queued_document_save_ = pending.operation;
            if (!blocked_map_edit_) set_program_status("status.edit.waiting_to_save");
        } else if (save_pending_document_changes(false)) {
            finish_pending_close_action();
        }
        break;
    case PendingEditUiOperation::Undo:
        request_map_history_action(MapEditAction::Undo);
        break;
    case PendingEditUiOperation::Redo:
        request_map_history_action(MapEditAction::Redo);
        break;
    case PendingEditUiOperation::Revert:
        if (live_map_edits_) request_map_history_action(MapEditAction::Revert);
        else revert_all_pending_edits();
        break;
    case PendingEditUiOperation::DiscardAndResolveClose:
        if (live_map_edits_ && pending_close_action_ == PendingCloseAction::DisableEditMode) {
            request_map_history_action(MapEditAction::Revert);
            auto reverted = std::move(map_edit_queue_.back().completed);
            map_edit_queue_.back().completed = [this, reverted = std::move(reverted)](bool ok) {
                reverted(ok);
                if (ok) finish_pending_close_action();
            };
        } else if (pending_close_action_ != PendingCloseAction::DisableEditMode ||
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
    clear_other_track_drafts();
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
    return scenario_preview_ && scenario_preview_baseline_ &&
        !scenario_drafts_equal(*scenario_preview_, *scenario_preview_baseline_);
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
        has_scenario_unsaved_changes() || plan_alignment_->dirty() || !other_track_drafts_.empty() ||
        map_edit_queue_busy() || inspector_.pending_z_rebase || !failed_map_edit_origins_.empty();
}

bool App::row_has_pending_edit(const std::string& edit_id) const {
    return !edit_id.empty() && pending_edit_changes_.find(edit_id) != pending_edit_changes_.end();
}

bool App::row_is_pending_delete(const std::string& edit_id) const {
    auto it = pending_edit_changes_.find(edit_id);
    return it != pending_edit_changes_.end() && it->second.operation == "delete";
}

bool App::edit_actions_available() const {
    return edit_mode_enabled_ && edit_registry_loaded_ && handle_ && has_model_ &&
        !load_state_.running && !map_commit_running_;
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
            KME_ADD_LOG(LogSeverity::Error, "2D alignment target is unavailable: " + id);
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
                KME_ADD_LOG(LogSeverity::Error, "2D alignment target " + id + ": " + error);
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
        clear_other_track_drafts();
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
        KME_ADD_LOG(LogSeverity::Info, "edit mode disabled");
        return;
    }

    set_program_status("status.edit.mode_enabled");
    KME_ADD_LOG(LogSeverity::Info, "edit mode enabled");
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

void App::stage_other_train_enable_edit(const std::string& edit_id, std::optional<std::string> time,
                                       std::optional<std::string> distance) {
    auto& draft = other_train_enable_drafts_[edit_id];
    if (time) draft.time = std::move(time);
    if (distance) draft.distance = std::move(distance);
    ++draft.revision;
    schedule_hot_edit(edit_id, [this, edit_id] { apply_other_train_enable_draft(edit_id); });
}

bool App::apply_other_train_enable_draft(const std::string& edit_id) {
    if (!edit_actions_available()) return false;
    const auto draft = other_train_enable_drafts_.find(edit_id);
    if (draft == other_train_enable_drafts_.end()) return false;

    size_t row_index = 0;
    if (!find_row_index_by_edit_id(model_.other_train_enables, edit_id, row_index)) return false;
    const auto original = original_edit_rows_.find(edit_id);
    const TableRow& baseline = original == original_edit_rows_.end()
        ? model_.other_train_enables[row_index] : original->second.row;

    MapEditLedger candidate = pending_edit_changes_;
    auto [entry, inserted] = candidate.try_emplace(edit_id);
    auto& change = entry->second;
    if (inserted) {
        change.change_id = "change-" + edit_id;
        change.edit_id = edit_id;
        change.row_kind = "otherTrain.enable";
        std::string error;
        const auto metadata = resolve_inspector_target_metadata(handle_, edit_id, change.row_kind, &error);
        if (!metadata) {
            KME_ADD_LOG(LogSeverity::Error, "Train.Enable edit target unavailable: " + error);
            set_program_status("status.edit.resolve_before_save");
            return false;
        }
        change.expected_source_hash = expected_source_hash_for_edit_target(
            model_, pending_edit_changes_, edit_id, metadata->expected_source_hash, metadata->source.file_path);
    }

    const auto requested_distance = [&change] {
        const auto value = change.field_changes.find("distance");
        return value == change.field_changes.end() ? std::string{} : value->second;
    };
    const auto previous_distance = requested_distance();
    const auto update_field = [&](const char* key, const std::optional<std::string>& text,
                                  MapElementNumericConstraint constraint) {
        if (!text) return true;
        MapElementEditFieldState field;
        field.key = key;
        field.original_value = table_cell(baseline, key);
        field.required = true;
        field.numeric_constraint = constraint;
        set_edit_field_buffer(field, *text);
        const auto value = validated_edit_form_value(field, change.row_kind, false);
        if (!value) return false;
        if (change.operation == "update" && *value == field.original_value) {
            change.field_changes.erase(key);
        } else {
            change.field_changes.insert_or_assign(key, *value);
        }
        return true;
    };
    if (!update_field("time", draft->second.time, MapElementNumericConstraint::None) ||
        !update_field("distance", draft->second.distance, MapElementNumericConstraint::Finite)) return false;
    if (requested_distance() != previous_distance) {
        change.distance_resolution_key.clear();
        change.distance_boundary_token.clear();
        change.distance_expression.clear();
        change.confirm_environment_mismatch = false;
    }
    if (change.operation == "update" && change.field_changes.empty()) candidate.erase(entry);
    return apply_edit_ledger_to_preview(candidate, std::nullopt, false, edit_id, false,
        [this, edit_id, revision = draft->second.revision](bool applied) {
            const auto current = other_train_enable_drafts_.find(edit_id);
            if (current == other_train_enable_drafts_.end()) failed_map_edit_origins_.erase(edit_id);
            else if (applied && current->second.revision == revision) other_train_enable_drafts_.erase(current);
        });
}

bool App::snapshot_local_preview_row(const std::string& edit_id, const std::string& row_kind) {
    if (edit_id.empty() || row_kind.empty()) return false;
    if (original_edit_rows_.find(edit_id) != original_edit_rows_.end()) return true;
    std::vector<TableRow>* rows = inspector_rows_for_kind(model_, row_kind);
    if (!rows) return false;
    size_t row_index = 0;
    if (!find_row_index_by_edit_id(*rows, edit_id, row_index)) return false;
    MapElementPreviewSnapshot original{row_kind, (*rows)[row_index], row_index, std::nullopt};
    if (row_kind == "otherTrack.change") original.other_track_control = model_.other_track_controls[row_index];
    original_edit_rows_.emplace(edit_id, std::move(original));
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

void App::refresh_local_preview_after_edits(
    const std::map<std::string, std::string>& targets, bool full_refresh) {
    if (targets.empty()) return;
    GuiTiming::Stage timing(kme::timing::GuiStage::RefreshLocal);
    if (targets.size() == 1 && targets.count("creator.message") != 0) {
        if (full_refresh) invalidate_table_cache();
        else refresh_creator_message_table_cache();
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
        invalidate_scene_preview_preserving_view();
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
            KME_ADD_LOG(LogSeverity::Warning, "3D scene marker refresh failed, scheduling full rebuild: " +
                    (error.empty() ? std::string("unknown error") : error));
            invalidate_scene_preview_preserving_view();
        }
    }
    timing.next(kme::timing::GuiStage::RefreshTablesMarkers);
    if (!full_refresh && targets.size() == 1 && has("speedlimit")) {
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
            if (edit_id.empty() || !update_scene_repeater_segment_from_model(edit_id)) {
                affects_scene_dynamic = true;
            }
        }
    }
    if (affects_scene_dynamic) {
        GuiTiming::Stage scene_timing(kme::timing::GuiStage::SceneDynamicContent);
        std::string error;
        if (!scene_preview_canvas_->refresh_scene_dynamic_content(model_, station_jump_index_, error)) {
            KME_ADD_LOG(LogSeverity::Warning, "3D scene dynamic refresh failed, scheduling full rebuild: " +
                    (error.empty() ? std::string("unknown error") : error));
            invalidate_scene_preview_preserving_view();
        }
    }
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
    if (!live_map_edits_ && (distance_resolution_workflow_.phase != DistanceResolutionPhase::None ||
                           distance_resolution_workflow_.retry_requested)) {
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
            KME_ADD_LOG(LogSeverity::Warning, "delete target metadata fallback: " + metadata_error);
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
            KME_ADD_LOG(LogSeverity::Warning, "unpaired BeginTransition cannot be deleted");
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
            KME_ADD_LOG(LogSeverity::Warning, "Repeater delete target is not a linked Begin statement: " +
                    request.edit_id);
            return false;
        }
        if (chain->begin_source_indices.size() == 1 &&
            request.repeater_mode != RepeaterDeleteMode::EntireChain) {
            KME_ADD_LOG(LogSeverity::Warning, "Repeater change-point delete requires multiple Begins");
            return false;
        }
        if (chain->selected_begin_index == 0 &&
            (request.repeater_mode == RepeaterDeleteMode::TrimToChangePoint ||
             request.repeater_mode == RepeaterDeleteMode::StartFromChangePoint)) {
            KME_ADD_LOG(LogSeverity::Warning, "Repeater delete mode is unavailable for the first Begin");
            return false;
        }

        std::vector<std::string> begin_edit_ids;
        begin_edit_ids.reserve(chain->begin_source_indices.size());
        for (size_t source_index : chain->begin_source_indices) {
            if (source_index >= model_.repeaters.size() ||
                model_.repeaters[source_index].edit_id.empty()) {
                KME_ADD_LOG(LogSeverity::Warning, "Repeater chain is missing editable Begin metadata");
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
                KME_ADD_LOG(LogSeverity::Warning, "Repeater chain is missing editable End metadata");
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
                        KME_ADD_LOG(LogSeverity::Warning, "Repeater trim metadata fallback: " + metadata_error);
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
    return apply_edit_ledger_to_preview(candidate, std::nullopt, true, {}, false,
        [this, request, repeater_chain_edit_ids = std::move(repeater_chain_edit_ids),
         related_delete_ids = std::move(related_delete_ids)](bool applied) {
        if (!applied) return;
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
    });
}

KvUtf8View edit_utf8_view(const std::string& text) {
    return {text.empty() ? nullptr : text.data(), static_cast<std::uint64_t>(text.size())};
}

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
        KME_ADD_LOG(LogSeverity::Error, "edit report version or size mismatch");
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
            KME_ADD_LOG(LogSeverity::Warning, edit_report_string(report, report.warnings[i]));
        }
    }
    bool repeater_key_conflict = false;
    bool other_track_key_conflict = false;
    const char* invalid_resource_list = nullptr;
    if (report.blocking_errors) {
        for (std::uint64_t i = 0; i < report.blocking_error_count; ++i) {
            const std::string message =
                edit_report_string(report, report.blocking_errors[i]);
            repeater_key_conflict = repeater_key_conflict ||
                message.rfind(
                    kme::edit_diagnostics::repeater_overlap, 0) == 0;
            other_track_key_conflict = other_track_key_conflict ||
                message.rfind(kme::edit_diagnostics::other_track_collision, 0) == 0;
            constexpr std::string_view list_prefix = kme::edit_diagnostics::resource_list_header_mismatch;
            const size_t list_error = message.find(list_prefix);
            if (list_error != std::string::npos) {
                const auto detail = std::string_view(message).substr(list_error + list_prefix.size());
                const auto kind = detail.substr(0, detail.find(':'));
                if (kind == "station") invalid_resource_list = "status.edit.not_station_list_file";
                else if (kind == "structure") invalid_resource_list = "status.edit.not_structure_list_file";
                else if (kind == "signal") invalid_resource_list = "status.edit.not_signal_aspect_list_file";
                else if (kind == "sound") invalid_resource_list = "status.edit.not_sound_list_file";
            }
            KME_ADD_LOG(LogSeverity::Error, message);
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
    } else if (!ok && invalid_resource_list) {
        set_program_status(invalid_resource_list);
    }
    if (ok) {
        std::string committed_state_error;
        if (!apply_committed_edit_state(model_, report, committed_state_error)) {
            KME_ADD_LOG(LogSeverity::Error, "saved edit metadata refresh failed; Reload is required: " +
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

namespace {

struct EditReportCopy {
    KvEditReportSnapshot view{};
    std::string strings;
    std::vector<KvStringRef> refs, files, warnings, errors;
    std::vector<KvDistanceBoundaryRow> boundaries;
    std::vector<KvEditCommittedFileRow> committed_files;
    std::vector<KvEditCommittedRow> committed_rows;
    std::vector<KvDistanceResolutionRow> resolutions;
    std::vector<KvEditPreviewRow> previews;
};

template<class T>
const T* copy_edit_report_rows(std::vector<T>& storage, const T* rows, uint64_t count) {
    if (!count) return nullptr;
    storage.assign(rows, rows + count);
    return storage.data();
}

std::shared_ptr<const KvEditReportSnapshot> own_edit_report(const KvEditReportSnapshot& report) {
    auto copy = std::make_shared<EditReportCopy>();
    if (report.string_size) copy->strings.assign(report.string_data, report.string_size);
    auto& view = copy->view;
    view = report;
    view.string_data = copy->strings.data();
    view.string_refs = copy_edit_report_rows(copy->refs, report.string_refs, report.string_ref_count);
    view.boundaries = copy_edit_report_rows(copy->boundaries, report.boundaries, report.boundary_count);
    view.changed_files = copy_edit_report_rows(copy->files, report.changed_files, report.changed_file_count);
    view.committed_files = copy_edit_report_rows(copy->committed_files, report.committed_files, report.committed_file_count);
    view.committed_rows = copy_edit_report_rows(copy->committed_rows, report.committed_rows, report.committed_row_count);
    view.warnings = copy_edit_report_rows(copy->warnings, report.warnings, report.warning_count);
    view.blocking_errors = copy_edit_report_rows(copy->errors, report.blocking_errors, report.blocking_error_count);
    view.resolution_requests = copy_edit_report_rows(copy->resolutions, report.resolution_requests, report.resolution_request_count);
    view.preview_snippets = copy_edit_report_rows(copy->previews, report.preview_snippets, report.preview_snippet_count);
    return std::shared_ptr<const KvEditReportSnapshot>(copy, &view);
}

}

void MapHandleDeleter::operator()(void* handle) const {
    kv_free(handle);
}

App::MapEditRefresh App::map_edit_refresh(const MapEditStep& step) {
    MapEditRefresh refresh;
    const auto field_value = [](const std::optional<MapElementPendingChange>& change,
                                const char* key) -> std::optional<std::string_view> {
        if (!change) return std::nullopt;
        const auto found = change->field_changes.find(key);
        if (found == change->field_changes.end()) return std::nullopt;
        return found->second;
    };
    for (const auto& item : step) {
        for (const auto* change : {&item.before, &item.after}) {
            if (!*change) continue;
            const auto& entry = **change;
            refresh.kinds.insert(entry.row_kind);
            refresh.full = refresh.full || entry.operation == "insert" ||
                entry.operation == "delete" || entry.row_kind == "include" ||
                entry.row_kind == "resourceList.load";
        }
        const auto& change = item.after ? *item.after : *item.before;
        if (change.row_kind == "repeater") {
            refresh.repeater_links = refresh.repeater_links ||
                field_value(item.before, "distance") != field_value(item.after, "distance") ||
                field_value(item.before, "repeaterKey") != field_value(item.after, "repeaterKey");
        }
    }
    refresh.alignment = refresh.kinds.count("curve") || refresh.kinds.count("gradient") ||
        refresh.kinds.count("otherTrack.change");
    return refresh;
}

App::PreparedMapEdit App::prepare_map_edit(KvEditReplay* replay,
        const MapEditLedger& ledger, const MapEditRefresh& refresh, const std::string& path) {
    PreparedMapEdit result;
    MapEditLogCapture log_capture(result.logs);
    try {
        GuiTiming::Stage timing(kme::timing::GuiStage::BackendBatch);
        TypedEditBatchStorage storage = typed_edit_batch(ledger);
        const KvEditBatch batch = storage.view();
        KvEditReportSnapshot report{};
        void* candidate = nullptr;
        timing.next(kme::timing::GuiStage::BackendApply);
        const int processed = kv_edit_replay_prepare_typed(replay, &batch, &candidate, &report, sizeof(report));
        result.handle.reset(candidate);
        if (!processed) throw std::runtime_error(kv_get_last_error());
        timing.next(kme::timing::GuiStage::BackendReport);
        result.report = own_edit_report(report);
        timing.finish();
        const bool signal = refresh.kinds.count("signal.aspect") != 0;
        const bool messages = refresh.kinds.count("creator.message") != 0;
        const bool train_enables = refresh.kinds.count("otherTrain.enable") != 0;
        const bool train_stops = refresh.kinds.count("otherTrain.stop") != 0;
        if (candidate && (refresh.full || refresh.alignment || refresh.repeater_links ||
                          signal || messages || train_enables || train_stops)) {
            GuiTiming::Stage prepare(kme::timing::GuiStage::SnapshotGet);
            KvMapSnapshot snapshot{};
            if (!kv_get_map_snapshot(candidate, KV_MAP_SNAPSHOT_VERSION, &snapshot, sizeof(snapshot))) {
                throw std::runtime_error(kv_get_last_error());
            }
            prepare.finish();
            if (refresh.full || refresh.alignment) {
                GuiTiming::Stage project(refresh.full ? kme::timing::GuiStage::SnapshotFullRefresh :
                                                       kme::timing::GuiStage::SnapshotPartialRefresh);
                result.model = hydrate_map_snapshot(snapshot, path, 0.0);
                if (refresh.full) normalize_station_preview_rows(*result.model);
            } else {
                if (refresh.repeater_links) result.repeater_rows = hydrate_repeater_rows(snapshot);
                if (signal) result.signal_aspects = hydrate_signal_aspect_rows(snapshot);
                if (messages) result.creator_messages = hydrate_creator_message_rows(snapshot);
                if (train_enables) {
                    result.other_train_enables = hydrate_other_train_enable_rows(snapshot);
                }
                if (train_stops) result.other_train_stops = hydrate_other_train_stop_rows(snapshot);
            }
        }
    } catch (const std::exception& error) {
        result.error = error.what();
        result.handle.reset();
    }
    return result;
}

App::PreparedMapEdit App::prepare_map_commit(MapHandle handle) {
    PreparedMapEdit result;
    result.handle = std::move(handle);
    MapEditLogCapture log_capture(result.logs);
    try {
        KvEditReportSnapshot report{};
        if (!kv_edit_commit_typed(result.handle.get(), &report, sizeof(report))) {
            throw std::runtime_error(kv_get_last_error());
        }
        result.report = own_edit_report(report);
    } catch (const std::exception& error) {
        result.error = error.what();
    }
    return result;
}

bool App::publish_map_edit(ActiveMapEdit& edit, PreparedMapEdit& result) {
    const auto& changes = edit.ledger;
    const auto& refresh = edit.refresh;
    EditTimingScope operation(*this, edit.intent.deleting ? "delete" : "apply");
    GuiTiming::Stage timing(kme::timing::GuiStage::PreviewBackup);
    edit_timing_change_count_ = changes.size();

    const auto originals = original_edit_rows_;
    for (const auto& item : edit.intent.step) {
        if (item.after && item.after->operation != "insert" &&
            inspector_rows_for_kind(model_, item.after->row_kind) &&
            !snapshot_local_preview_row(item.id, item.after->row_kind)) {
            original_edit_rows_ = originals;
            KME_ADD_LOG(LogSeverity::Error, "failed to capture local edit baseline: " + item.id);
            return false;
        }
    }

    std::map<std::string, std::string> targets;
    const auto note_target = [&](const std::string& kind, const std::string& id) {
        auto [entry, added] = targets.try_emplace(kind, id);
        if (!added && entry->second != id) entry->second.clear();
    };
    const auto uses_projection = [&](const std::string& kind) {
        return refresh.full || kind == "signal.aspect" || kind == "creator.message" ||
            kind == "otherTrain.enable" || kind == "otherTrain.stop" ||
            kind == "curve" || kind == "gradient" || kind == "otherTrack.change" ||
            (kind == "repeater" && refresh.repeater_links);
    };
    const auto needs_family_refresh = [](const MapElementPendingChange& change,
                                         const std::optional<MapElementPendingChange>& other) {
        return change.operation == "delete" ||
            (change.row_kind == "structure.put" && change.field_changes.count("structureKey")) ||
            (change.row_kind == "signal.put" && change.field_changes.count("signalAspectKey")) ||
            (change.row_kind == "repeater" &&
                std::any_of(change.field_changes.begin(), change.field_changes.end(), [&](const auto& field) {
                    if (field.first == "x" || field.first == "y" || field.first == "z") return false;
                    if (!other) return true;
                    const auto previous = other->field_changes.find(field.first);
                    return previous == other->field_changes.end() || previous->second != field.second;
                }));
    };
    std::vector<std::pair<TableRow*, TableRow>> row_backups;
    timing.next(kme::timing::GuiStage::PreviewRows);
    for (const auto& item : edit.intent.step) {
        const auto& change = item.after ? *item.after : *item.before;
        const std::string& kind = change.row_kind;
        if (uses_projection(kind)) {
            note_target(kind, {});
            continue;
        }
        const bool family = (item.before && needs_family_refresh(*item.before, item.after)) ||
                            (item.after && needs_family_refresh(*item.after, item.before));
        note_target(kind, family ? std::string{} : item.id);
        auto& rows = *inspector_rows_for_kind(model_, kind);
        size_t index = 0;
        if (find_row_index_by_edit_id(rows, item.id, index)) {
            row_backups.emplace_back(&rows[index], rows[index]);
        }
        const bool updated = item.after ? apply_local_preview_change(*item.after, false)
                                         : restore_local_preview_change(item.id, kind, false);
        if (!updated) {
            for (auto& backup : row_backups) *backup.first = std::move(backup.second);
            original_edit_rows_ = originals;
            KME_ADD_LOG(LogSeverity::Error, "failed to project validated edit: " + item.id);
            return false;
        }
    }

    timing.next(kme::timing::GuiStage::PreviewHydration);
    const bool train_enables = refresh.kinds.count("otherTrain.enable") != 0;
    const bool train_stops = refresh.kinds.count("otherTrain.stop") != 0;
    const bool replace_train_stops = refresh.full || train_stops;
    const int previous_train_scroll = other_train_stop_list_scroll_row_;
    const int previous_train_highlight = other_train_stop_list_highlight_row_;
    const PlanMarkerSelection previous_plan_selection = plan_marker_selection_;
    std::vector<TableRow> previous_train_stops;
    if (replace_train_stops) previous_train_stops = std::move(model_.other_train_stops);
    if (result.model) {
        MapModel& refreshed = *result.model;
        std::map<std::string, const OtherTrack*> previous_tracks;
        for (const auto& track : model_.other_tracks) previous_tracks.emplace(track.key, &track);
        for (auto& track : refreshed.other_tracks) {
            const auto previous = previous_tracks.find(track.key);
            if (previous == previous_tracks.end()) continue;
            track.visible = previous->second->visible;
            track.color = previous->second->color;
            if (previous->second->source_min != previous->second->range_min) {
                track.range_min = previous->second->range_min;
            }
            if (previous->second->source_max != previous->second->range_max) {
                track.range_max = previous->second->range_max;
            }
        }
        if (refresh.full) {
            std::swap(model_, refreshed);
        } else {
            model_.own = std::move(refreshed.own);
            model_.curve = std::move(refreshed.curve);
            model_.other_tracks = std::move(refreshed.other_tracks);
            model_.station_positions = std::move(refreshed.station_positions);
            model_.stations = std::move(refreshed.stations);
            model_.controlpoints = std::move(refreshed.controlpoints);
            model_.own_events = std::move(refreshed.own_events);
            model_.curve_rows = std::move(refreshed.curve_rows);
            model_.gradient_rows = std::move(refreshed.gradient_rows);
            model_.other_track_changes = std::move(refreshed.other_track_changes);
            model_.other_track_controls = std::move(refreshed.other_track_controls);
            model_.distance_origin = refreshed.distance_origin;
            model_.height_origin = refreshed.height_origin;
            model_.origin_angle = refreshed.origin_angle;
            model_.default_min = refreshed.default_min;
            model_.default_max = refreshed.default_max;
            std::copy(std::begin(refreshed.cp_arb), std::end(refreshed.cp_arb), std::begin(model_.cp_arb));
            if (refresh.kinds.count("signal.aspect")) model_.signal_aspects = std::move(refreshed.signal_aspects);
            if (refresh.kinds.count("creator.message")) model_.creator_messages = std::move(refreshed.creator_messages);
            if (train_enables) model_.other_train_enables = std::move(refreshed.other_train_enables);
            if (train_stops) model_.other_train_stops = std::move(refreshed.other_train_stops);
        }
    } else {
        if (result.signal_aspects) model_.signal_aspects = std::move(*result.signal_aspects);
        if (result.creator_messages) model_.creator_messages = std::move(*result.creator_messages);
        if (result.other_train_enables) model_.other_train_enables = std::move(*result.other_train_enables);
        if (result.other_train_stops) model_.other_train_stops = std::move(*result.other_train_stops);
    }
    if ((refresh.full || train_enables) && !other_train_enable_drafts_.empty()) {
        std::set<std::string_view> enable_ids;
        for (const auto& row : model_.other_train_enables) enable_ids.insert(row.edit_id);
        for (auto draft = other_train_enable_drafts_.begin(); draft != other_train_enable_drafts_.end();) {
            if (enable_ids.count(draft->first)) {
                ++draft;
            } else {
                failed_map_edit_origins_.erase(draft->first);
                draft = other_train_enable_drafts_.erase(draft);
            }
        }
    }
    if (refresh.repeater_links && !refresh.full) {
        const auto previous_rows = std::move(model_.repeaters);
        std::unordered_map<std::string_view, size_t> previous_indices;
        previous_indices.reserve(model_.repeater_links.segments.size());
        for (const auto& segment : model_.repeater_links.segments) {
            previous_indices.emplace(previous_rows[segment.begin_source_index].edit_id,
                                     segment.display_index - 1);
        }
        if (result.model) {
            model_.repeaters = std::move(result.model->repeaters);
            model_.repeater_links = std::move(result.model->repeater_links);
        } else {
            model_.repeaters = std::move(result.repeater_rows);
            model_.repeater_links = link_repeater_rows(model_.repeaters);
        }
        const auto previous_visibility = std::move(repeater_row_visible_);
        repeater_row_visible_.assign(model_.repeater_links.segments.size(), 0);
        const int previous_scroll = std::exchange(repeater_list_scroll_row_, -1);
        const int previous_highlight = std::exchange(repeater_list_highlight_row_, -1);
        for (const auto& segment : model_.repeater_links.segments) {
            const auto previous = previous_indices.find(model_.repeaters[segment.begin_source_index].edit_id);
            if (previous == previous_indices.end()) continue;
            const size_t index = segment.display_index - 1;
            const size_t old_index = previous->second;
            if (old_index < previous_visibility.size()) {
                repeater_row_visible_[index] = previous_visibility[old_index];
            }
            if (static_cast<int>(old_index) == previous_scroll) repeater_list_scroll_row_ = static_cast<int>(index);
            if (static_cast<int>(old_index) == previous_highlight) repeater_list_highlight_row_ = static_cast<int>(index);
        }
    }
    if (refresh.alignment) {
        for (const char* kind : {"curve", "gradient", "otherTrack.change"}) note_target(kind, {});
    }

    for (auto it = original_edit_rows_.begin(); it != original_edit_rows_.end();) {
        const auto pending = changes.find(it->first);
        if (pending == changes.end() || pending->second.operation == "insert") {
            it = original_edit_rows_.erase(it);
        } else {
            ++it;
        }
    }
    result.handle.reset(std::exchange(handle_, result.handle.release()));
    pending_edit_changes_ = std::move(edit.ledger);
    refresh_pending_edit_counts();
    timing.next(kme::timing::GuiStage::PreviewRefresh);
    refresh_local_preview_after_edits(targets, refresh.full || refresh.alignment);
    if (train_enables || replace_train_stops) {
        const auto remap_stop = [&](int index) -> int {
            if (index < 0 || !replace_train_stops) return index;
            const size_t old_index = static_cast<size_t>(index);
            size_t current_index = 0;
            if (old_index < previous_train_stops.size() &&
                !previous_train_stops[old_index].edit_id.empty() &&
                find_row_index_by_edit_id(model_.other_train_stops,
                                          previous_train_stops[old_index].edit_id, current_index)) {
                return static_cast<int>(current_index);
            }
            return -1;
        };
        other_train_stop_list_scroll_row_ = remap_stop(previous_train_scroll);
        other_train_stop_list_highlight_row_ = remap_stop(previous_train_highlight);
        if (previous_plan_selection.kind == PlanMarkerKind::OtherTrainStop) {
            const int index = remap_stop(static_cast<int>(previous_plan_selection.row_index));
            if (index >= 0) {
                plan_marker_selection_ = {PlanMarkerKind::OtherTrainStop, static_cast<size_t>(index)};
            } else {
                plan_marker_selection_.clear();
            }
        }
    }
    if (pending_edit_changes_.empty()) distance_resolution_choices_.clear();
    if (edit.intent.inspector &&
        (!live_map_edits_ || edit.intent.origin.empty() ||
         (inspector_.open && inspector_.edit_id == edit.intent.origin &&
          inspector_edit_version_ == edit.intent.inspector_version))) {
        pending_inspector_request_ = std::move(edit.intent.inspector);
    }
    if (edit.intent.alignment && (!live_map_edits_ ||
        plan_edit_version_ == edit.intent.alignment_version)) plan_alignment_->clear_drafts();
    set_program_status(edit.intent.deleting ? "status.edit.pending_delete" : "status.edit.applied_to_preview");
    timing.next(kme::timing::GuiStage::PreviewText);
    refresh_text_preview_from_working_copy();
    distance_resolution_attempt_history_.rejected_choices.clear();
    edit_timing_outcome_ = "success";
    return true;
}

bool App::check_save_drafts() {
    if (live_map_edits_ && !failed_map_edit_origins_.empty()) {
        set_program_status("status.edit.resolve_before_save");
        return false;
    }
    if (plan_alignment_->dirty()) {
        set_program_status(live_map_edits_ ? "status.edit.resolve_before_save" : "status.edit.apply_plan_before_save");
        return false;
    }
    if (!other_track_drafts_.empty()) {
        set_program_status("status.edit.resolve_before_save");
        return false;
    }
    if (has_unapplied_editable_list_drafts()) {
        KME_ADD_LOG(LogSeverity::Warning, "Save blocked by unapplied editable-list drafts");
        set_program_status(live_map_edits_ ? "status.edit.resolve_before_save" : "status.edit.apply_list_before_save");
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
        KME_ADD_LOG(LogSeverity::Error, std::string("edit save failed: ") + (err ? err : "unknown error"));
        return false;
    }

    return publish_map_commit(report, refresh_inspector, inspector_request);
}

bool App::publish_map_commit(const KvEditReportSnapshot& report, bool refresh_inspector,
                             const std::optional<MapElementInspectorRequest>& inspector_request) {
    GuiTiming::Stage timing(kme::timing::GuiStage::SaveMetadata);
    int committed_file_count = 0;
    if (!parse_and_log_edit_report(report, "[info]edit save committed",
                                   nullptr, nullptr, &committed_file_count)) {
        return false;
    }
    if (committed_file_count <= 0) {
        edit_memory_matches_pending_ledger_ = false;
        KME_ADD_LOG(LogSeverity::Error, "edit save returned no committed source files; "
                "the pending ledger was retained");
        return false;
    }
    distance_resolution_choices_.clear();
    distance_resolution_workflow_ = DistanceResolutionWorkflowState{};
    distance_resolution_attempt_history_ = DistanceResolutionAttemptHistory{};
    text_preview_.placement = TextPreviewPlacementState{};
    pending_edit_changes_.clear();
    map_edit_replay_.reset();
    map_edit_history_.clear();
    map_edit_history_cursor_ = 0;
    ++edit_working_revision_;
    refresh_pending_edit_counts();
    edit_memory_matches_pending_ledger_ = true;
    original_edit_rows_.clear();
    timing.next(kme::timing::GuiStage::SaveText);
    refresh_text_preview_from_working_copy();
    timing.next(kme::timing::GuiStage::SaveInspector);
    if (refresh_inspector && inspector_.open && !inspector_request) {
        inspector_.open = false;
    } else if (inspector_request) {
        open_element_inspector(*inspector_request);
    }
    set_program_status("status.edit.saved");
    refresh_creator_message_history(false);
    edit_timing_outcome_ = "success";
    return true;
}

bool App::save_pending_document_changes(bool refresh_inspector, bool map_saved) {
    EditTimingScope operation(*this, "save");
    if (load_state_.running || !(edit_actions_available() || scenario_edit_actions_available())) {
        return false;
    }
    if (!check_save_drafts()) return false;
    const bool map_dirty = has_pending_edits();
    const bool scenario_dirty = has_scenario_unsaved_changes();
    const bool scenario_route_warning_before_save = scenario_route_changed_;
    if (!map_dirty && !scenario_dirty && !map_saved) {
        edit_timing_outcome_ = "no_changes";
        return false;
    }

    if (map_dirty) {
        if (!edit_actions_available() || !commit_pending_map_edits(refresh_inspector)) return false;
        map_saved = true;
    }
    if (map_saved && scenario_dirty && scenario_route_changed_) {
        KME_ADD_LOG(LogSeverity::Warning,
                    "Scenario save deferred because its Route path changed after Map save.");
        set_program_status("status.scenario_save_deferred");
        edit_timing_outcome_ = "partial_success";
        return false;
    }
    if (!scenario_dirty) return true;
    edit_timing_outcome_ = "failed";
    if (!scenario_edit_actions_available() || !scenario_preview_) return false;

    try {
        const ScenarioPreview saved = save_scenario_draft(scenario_source_path_, *scenario_preview_);
        scenario_preview_ = saved;
        scenario_preview_baseline_ = saved;
        if (scenario_route_warning_before_save) {
            scenario_route_warning_persistent_ = true;
        }
        update_scenario_route_warning();
        KME_ADD_LOG(LogSeverity::Info, "Scenario saved: " + scenario_source_path_);
        set_program_status(scenario_route_changed_
                               ? "status.scenario_route_changed"
                               : "status.scenario_saved");
        edit_timing_outcome_ = "success";
    } catch (const std::exception& e) {
        KME_ADD_LOG(LogSeverity::Error, std::string("Scenario save failed: ") + e.what());
        if (map_saved) {
            KME_ADD_LOG(LogSeverity::Error, "Map was saved, Scenario was not saved; Scenario draft retained.");
            set_program_status("status.scenario_save_failed_after_map");
        } else {
            set_program_status("status.scenario_save_failed");
        }
        return false;
    }
    return true;
}

bool App::discard_pending_edits() {
    if (has_pending_edits() && !apply_edit_ledger_to_preview({}, std::nullopt, false)) return false;
    discard_edit_drafts();
    map_edit_history_.clear();
    map_edit_history_cursor_ = 0;
    return true;
}

void App::discard_edit_drafts() {
    clear_scene_placement_edit_target();
    distance_resolution_choices_.clear();
    distance_resolution_workflow_ = DistanceResolutionWorkflowState{};
    distance_resolution_attempt_history_ = DistanceResolutionAttemptHistory{};
    text_preview_.placement = TextPreviewPlacementState{};
    discard_all_editable_list_drafts();
    plan_alignment_->clear_drafts();
    clear_other_track_drafts();
    failed_map_edit_origins_.clear();
    failed_inspector_drafts_.clear();
    lighting_edit_ = {};
    new_element_wizard_ = {};
    hot_edit_submit_ = {};
    hot_edit_object_.clear();
    if (has_scenario_unsaved_changes()) revert_scenario_draft();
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
