/*
 * Copyright (c) 2026 Sapporo_ningyo
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#include "kme.h"
#include "maploader.h"
#include "../canvas2d/canvas2d_alignment.h"

#include <iomanip>
#include <locale>
#include <sstream>
#include <tuple>

namespace {

auto edit_values(const MapElementPendingChange& value) {
    return std::tie(value.change_id, value.edit_id, value.row_kind, value.operation,
        value.field_changes, value.replacement_statement, value.target_file_path,
        value.expected_source_hash, value.insert_before_edit_id, value.source_insert_order,
        value.distance_resolution_key, value.distance_boundary_token, value.distance_expression,
        value.repeater_pair_id, value.confirm_environment_mismatch, value.confirm_repeater_change_point);
}

MapEditStep edit_step(const MapEditLedger& before, const MapEditLedger& after) {
    MapEditStep step;
    for (const auto& [id, old] : before) {
        const auto next = after.find(id);
        if (next == after.end()) {
            step.push_back({id, old, {}});
        } else if (edit_values(old) != edit_values(next->second)) {
            step.push_back({id, old, next->second});
        }
    }
    for (const auto& [id, next] : after) {
        if (!before.count(id)) step.push_back({id, {}, next});
    }
    return step;
}

void set_ledger_entry(MapEditLedger& ledger, const std::string& id,
                      const std::optional<MapElementPendingChange>& change) {
    if (change) ledger[id] = *change;
    else ledger.erase(id);
}

bool rebase_edit_step(MapEditLedger& ledger, const MapEditStep& step) {
    for (const auto& item : step) {
        auto current = ledger.find(item.id);
        const auto* before = item.before ? &*item.before : nullptr;
        const auto* after = item.after ? &*item.after : nullptr;
        if (after && after->operation == "update" && current != ledger.end() &&
            current->second.operation == "delete") return false;
        const bool updates_fields = (!before || before->operation == "update") &&
                                   (!after || after->operation == "update");
        const bool updates_insert = before && after &&
            before->operation == "insert" && after->operation == "insert";
        if (current == ledger.end() || !(updates_fields || updates_insert) ||
            (updates_insert && current->second.operation != "insert")) {
            set_ledger_entry(ledger, item.id, item.after);
            continue;
        }
        auto& merged = current->second;
        if (before) {
            for (const auto& field : before->field_changes) {
                if (!after || !after->field_changes.count(field.first)) {
                    merged.field_changes.erase(field.first);
                }
            }
        }
        if (after) {
            for (const auto& field : after->field_changes) {
                if (before) {
                    const auto old = before->field_changes.find(field.first);
                    if (old != before->field_changes.end() && old->second == field.second) continue;
                }
                merged.field_changes[field.first] = field.second;
            }
            if (!before || std::tie(before->distance_resolution_key, before->distance_boundary_token,
                                   before->distance_expression, before->confirm_environment_mismatch) !=
                           std::tie(after->distance_resolution_key, after->distance_boundary_token,
                                   after->distance_expression, after->confirm_environment_mismatch)) {
                merged.distance_resolution_key = after->distance_resolution_key;
                merged.distance_boundary_token = after->distance_boundary_token;
                merged.distance_expression = after->distance_expression;
                merged.confirm_environment_mismatch = after->confirm_environment_mismatch;
            }
            if (updates_insert) {
                merged.insert_before_edit_id = after->insert_before_edit_id;
                merged.source_insert_order = after->source_insert_order;
            }
        }
        if (merged.operation == "update" && merged.field_changes.empty()) ledger.erase(current);
    }
    return true;
}

}

bool App::map_edit_queue_busy() const {
    return !map_edit_queue_.empty() || blocked_map_edit_ || replacement_candidate_ ||
        (active_map_edit_ && active_map_edit_->generation == edit_document_generation_) ||
        hot_edit_submit_ || map_commit_running_;
}

void App::invalidate_map_edit_queue() {
    ++edit_document_generation_;
    edit_working_revision_ = 0;
    map_edit_queue_.clear();
    blocked_map_edit_.reset();
    replacement_candidate_.reset();
    replacement_decision_.reset();
    if (!map_edit_future_.valid()) active_map_edit_.reset();
    map_edit_replay_.reset();
    map_edit_history_.clear();
    map_edit_history_cursor_ = 0;
    map_insert_sequence_ = 0;
    queued_document_save_.reset();
    failed_map_edit_origins_.clear();
    failed_inspector_drafts_.clear();
    hot_edit_submit_ = {};
    hot_edit_object_.clear();
}

void App::schedule_hot_edit(std::string object, std::function<void()> submit, bool immediate) {
    if (!live_map_edits_) return;
    if (hot_edit_submit_ && object != hot_edit_object_) flush_hot_edit(true);
    hot_edit_object_ = std::move(object);
    hot_edit_submit_ = std::move(submit);
    hot_edit_due_ = std::chrono::steady_clock::now() +
        (immediate ? std::chrono::milliseconds(0) : std::chrono::milliseconds(300));
    wake_main_window();
}

void App::flush_hot_edit(bool force) {
    if (!hot_edit_submit_ || (!force && (hot_edit_input_active_ || hot_edit_gesture_active_ ||
        std::chrono::steady_clock::now() < hot_edit_due_))) return;
    auto submit = std::exchange(hot_edit_submit_, {});
    hot_edit_object_.clear();
    submit();
}

void App::stage_inspector_hot_edit(bool immediate) {
    if (!live_map_edits_ || !inspector_.open) return;
    ++inspector_edit_version_;
    schedule_hot_edit("inspector:" + inspector_.edit_id, [this] { apply_inspector_changes(); }, immediate);
}

MapEditLedger App::projected_map_edit_ledger(const std::string& origin) const {
    MapEditLedger previous = pending_edit_changes_;
    if (live_map_edits_ && !origin.empty()) {
        if (active_map_edit_ && active_map_edit_->generation == edit_document_generation_ &&
            active_map_edit_->intent.origin == origin) {
            rebase_edit_step(previous, active_map_edit_->intent.step);
        }
        for (const auto& queued : map_edit_queue_) {
            if (queued.origin == origin) rebase_edit_step(previous, queued.step);
        }
    }
    return previous;
}

bool App::apply_edit_ledger_to_preview(const MapEditLedger& changes,
        std::optional<MapElementInspectorRequest> inspector, bool deleting,
        std::string origin, bool alignment, EditCompletion completed, bool confirm_replacement) {
    if (!edit_actions_available()) return false;
    QueuedMapEdit edit;
    const auto previous = projected_map_edit_ledger(origin);
    edit.step = edit_step(previous, changes);
    edit.inspector = std::move(inspector);
    edit.origin = std::move(origin);
    edit.completed = std::move(completed);
    edit.deleting = deleting;
    edit.alignment = alignment;
    edit.confirm_replacement = confirm_replacement;
    edit.inspector_version = inspector_edit_version_;
    edit.alignment_version = plan_edit_version_;
    if (live_map_edits_ && inspector_.open && edit.origin == inspector_.edit_id) {
        edit.inspector_draft = inspector_;
    }
    if (edit.step.empty()) {
        failed_map_edit_origins_.erase(edit.origin);
        failed_inspector_drafts_.erase(edit.origin);
        if (edit.completed) edit.completed(true);
        edit_timing_outcome_ = "no_changes";
        set_program_status("status.edit.no_changes");
        return true;
    }
    if (live_map_edits_) {
        map_edit_queue_.push_back(std::move(edit));
        wake_main_window();
        return true;
    }
    EditTimingScope timing(*this, deleting ? "delete" : "apply");
    if (!map_edit_replay_) map_edit_replay_.reset(kv_edit_replay_create(handle_), kv_edit_replay_free);
    if (!map_edit_replay_) {
        KME_ADD_LOG(LogSeverity::Error, kv_get_last_error());
        return false;
    }
    prepare_distance_resolution_operation(changes);
    ActiveMapEdit active{std::move(edit), changes, {}, edit_document_generation_, edit_working_revision_};
    active.refresh = map_edit_refresh(active.intent.step);
    auto result = prepare_map_edit(map_edit_replay_.get(), active.ledger, active.refresh, file_path_);
    return consume_map_edit(std::move(active), std::move(result));
}

bool App::apply_other_track_draft(const std::string& edit_id) {
    if (!edit_actions_available()) return false;
    const auto draft = other_track_drafts_.find(edit_id);
    if (draft == other_track_drafts_.end()) return false;
    size_t index;
    if (!find_row_index_by_edit_id(model_.other_track_changes, edit_id, index)) return false;
    static const std::string kind = "otherTrack.change";
    auto candidate = projected_map_edit_ledger(edit_id);
    auto [entry, inserted] = candidate.try_emplace(edit_id);
    auto& change = entry->second;
    if (inserted) {
        std::string error;
        const auto target = resolve_inspector_target_metadata(handle_, edit_id, kind, &error);
        if (!target) {
            KME_ADD_LOG(LogSeverity::Error, "Other-track edit target unavailable: " + error);
            set_program_status("status.edit.resolve_before_save");
            return false;
        }
        change.change_id = "change-" + edit_id;
        change.edit_id = edit_id;
        change.row_kind = kind;
        change.expected_source_hash = expected_source_hash_for_edit_target(
            model_, pending_edit_changes_, edit_id, target->expected_source_hash, target->source.file_path);
    }
    const auto original = original_edit_rows_.find(edit_id);
    const auto& control = model_.other_track_controls[index];
    const auto& baseline = original == original_edit_rows_.end()
        ? control : *original->second.other_track_control;
    const auto write = [&](const std::string& key, double value, std::optional<double> applied) {
        if (change.operation == "update" && value == applied) {
            change.field_changes.erase(key);
        } else {
            std::ostringstream number;
            number.imbue(std::locale::classic());
            number << std::setprecision(std::numeric_limits<double>::digits10) << value;
            std::string text = number.str();
            double restored;
            if (!parse_gui_edit_number(text, &restored) || restored != value) {
                number.str(std::string{});
                number << std::setprecision(std::numeric_limits<double>::max_digits10) << value;
                text = number.str();
            }
            change.field_changes[key] = std::move(text);
        }
    };
    const auto& fields = draft->second.fields;
    if (fields[0]) {
        const auto previous = change.field_changes.find("distance");
        const auto previous_value = previous == change.field_changes.end()
            ? std::string{} : previous->second;
        write("distance", *fields[0], baseline.distance);
        const auto next = change.field_changes.find("distance");
        if ((next == change.field_changes.end() ? std::string{} : next->second) != previous_value) {
            change.distance_resolution_key.clear();
            change.distance_boundary_token.clear();
            change.distance_expression.clear();
            change.confirm_environment_mismatch = false;
        }
    }
    if (fields[1]) {
        const size_t parameter = *control.position.x;
        write("parameter" + std::to_string(parameter), *fields[1], baseline.arguments[parameter]);
    }
    if (fields[2]) {
        const size_t parameter = *control.position.y;
        write("parameter" + std::to_string(parameter), *fields[2], baseline.arguments[parameter]);
    }
    if (change.operation == "update" && change.field_changes.empty()) candidate.erase(entry);
    const auto selected = inspector_.open && inspector_.edit_id == edit_id
        ? std::make_optional(MapElementInspectorRequest{edit_id, kind}) : std::nullopt;
    return apply_edit_ledger_to_preview(candidate, selected, false, edit_id, false,
        [this, edit_id, revision = draft->second.revision](bool ok) {
            const auto current = other_track_drafts_.find(edit_id);
            if (ok && current != other_track_drafts_.end() && current->second.revision == revision) {
                other_track_drafts_.erase(current);
                ++other_track_draft_revision_;
            }
        });
}

void App::reject_map_edit(const QueuedMapEdit& edit) {
    if (live_map_edits_) {
        if (!edit.origin.empty()) failed_map_edit_origins_.insert(edit.origin);
        if (edit.inspector_draft) failed_inspector_drafts_[edit.origin] = *edit.inspector_draft;
        queued_document_save_.reset();
    }
    if (edit.completed) edit.completed(false);
}

bool App::retry_map_edit(const MapEditLedger& ledger) {
    if (!blocked_map_edit_) return false;
    auto edit = std::move(*blocked_map_edit_);
    blocked_map_edit_.reset();
    edit.step = edit_step(pending_edit_changes_, ledger);
    map_edit_queue_.push_front(std::move(edit));
    wake_main_window();
    return true;
}

bool App::consume_map_edit(ActiveMapEdit active, PreparedMapEdit result) {
    if (active.generation != edit_document_generation_ || active.revision != edit_working_revision_) {
        return false;
    }
    for (const auto& log : result.logs) add_forwarded_log(log);
    auto& edit = active.intent;
    if (!result.error.empty()) {
        KME_ADD_LOG(LogSeverity::Error, "map edit failed: " + result.error);
        set_program_status("status.edit.distance_resolution_blocked");
        reject_map_edit(edit);
        return false;
    }
    std::vector<DistanceResolutionRequest> requests;
    if (!parse_and_log_edit_report(*result.report, "[info]map edit validated",
                                   nullptr, nullptr, nullptr, &requests)) {
        if (!requests.empty()) {
            edit_timing_outcome_ = "needs_source_choice";
            begin_distance_resolution_workflow(active.ledger, edit.inspector, edit.deleting,
                                               edit.origin, requests, edit.alignment);
            if (live_map_edits_) {
                if (distance_resolution_workflow_.phase != DistanceResolutionPhase::None ||
                    distance_resolution_workflow_.retry_requested) {
                    blocked_map_edit_ = std::move(edit);
                } else {
                    reject_map_edit(edit);
                }
            }
        } else {
            reject_map_edit(edit);
        }
        return false;
    }
    if (edit.confirm_replacement) {
        active_map_edit_ = std::move(active);
        replacement_candidate_ = std::move(result);
        popups_.resource_list_file_change_confirm = true;
        return false;
    }
    if (!publish_map_edit(active, result)) {
        reject_map_edit(edit);
        return false;
    }
    ++edit_working_revision_;
    switch (edit.action) {
    case MapEditAction::Apply:
        map_edit_history_.resize(map_edit_history_cursor_);
        map_edit_history_.push_back(std::move(edit.step));
        ++map_edit_history_cursor_;
        break;
    case MapEditAction::Undo:
        --map_edit_history_cursor_;
        set_program_status("status.edit.undone");
        break;
    case MapEditAction::Redo:
        ++map_edit_history_cursor_;
        set_program_status("status.edit.redone");
        break;
    case MapEditAction::Revert:
        map_edit_history_.clear();
        map_edit_history_cursor_ = 0;
        break;
    case MapEditAction::Save:
        break;
    }
    failed_map_edit_origins_.erase(edit.origin);
    failed_inspector_drafts_.erase(edit.origin);
    if (live_map_edits_) {
        const double seconds = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - edit.submitted).count();
        KME_ADD_LOG(LogSeverity::Info, "map edit queue to publication: " + format_double(seconds, 3) + " s");
    }
    if (edit.completed) edit.completed(true);
    if (edit_timing_) edit_timing_status_key_ = program_status_key_;
    return true;
}

void App::finish_resource_replacement(bool confirm) {
    replacement_decision_ = confirm;
    wake_main_window();
}

void App::request_map_history_action(MapEditAction action) {
    if (action == MapEditAction::Revert) {
        if (blocked_map_edit_) cancel_distance_resolution_workflow();
        hot_edit_submit_ = {};
        hot_edit_object_.clear();
    } else {
        flush_hot_edit(true);
    }
    QueuedMapEdit edit;
    edit.action = action;
    if (action == MapEditAction::Revert) {
        edit.completed = [this](bool ok) {
            if (!ok) return;
            discard_edit_drafts();
            map_edit_history_.clear();
            map_edit_history_cursor_ = 0;
            if (inspector_.open) {
                const MapElementInspectorRequest request{inspector_.edit_id, inspector_.row_kind};
                inspector_.open = false;
                pending_inspector_request_ = request;
            }
            set_program_status("status.edit.reverted");
        };
    }
    map_edit_queue_.push_back(std::move(edit));
    wake_main_window();
}

void App::poll_map_edit_queue() {
    if (map_edit_future_.valid()) {
        if (hot_edit_gesture_active_ && !map_commit_running_) return;
        if (map_edit_future_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        auto result = map_edit_future_.get();
        map_edit_worker_.join();
        auto active = std::move(*active_map_edit_);
        active_map_edit_.reset();
        if (active.intent.action == MapEditAction::Save) {
            finish_map_commit(std::move(active), std::move(result));
        } else {
            consume_map_edit(std::move(active), std::move(result));
        }
    }
    if (replacement_candidate_) {
        if (!replacement_decision_) return;
        const bool confirmed = *std::exchange(replacement_decision_, {});
        auto active = std::move(*active_map_edit_);
        auto result = std::move(*replacement_candidate_);
        active_map_edit_.reset();
        replacement_candidate_.reset();
        if (confirmed) {
            active.intent.confirm_replacement = false;
            consume_map_edit(std::move(active), std::move(result));
        } else {
            reject_map_edit(active.intent);
        }
    }
    if (blocked_map_edit_ || load_state_.running) return;
    while (!map_edit_queue_.empty()) {
        auto intent = std::move(map_edit_queue_.front());
        map_edit_queue_.pop_front();
        MapEditLedger ledger = pending_edit_changes_;
        const auto action = intent.action;
        if (action == MapEditAction::Revert) {
            ledger.clear();
        } else if (action == MapEditAction::Undo) {
            if (!map_edit_history_cursor_) continue;
            for (const auto& entry : map_edit_history_[map_edit_history_cursor_ - 1]) {
                set_ledger_entry(ledger, entry.id, entry.before);
            }
        } else if (action == MapEditAction::Redo) {
            if (map_edit_history_cursor_ == map_edit_history_.size()) continue;
            for (const auto& entry : map_edit_history_[map_edit_history_cursor_]) {
                set_ledger_entry(ledger, entry.id, entry.after);
            }
        } else if (!rebase_edit_step(ledger, intent.step)) {
            KME_ADD_LOG(LogSeverity::Error, "map edit targets a row deleted by an earlier edit");
            set_program_status("status.edit.distance_resolution_blocked");
            reject_map_edit(intent);
            continue;
        }
        intent.step = edit_step(pending_edit_changes_, ledger);
        if ((action == MapEditAction::Undo || action == MapEditAction::Redo) && inspector_.open) {
            const auto selected = ledger.find(inspector_.edit_id);
            const auto& owned_ids = inspector_.owned_edit_ids;
            if ((selected == ledger.end() || selected->second.operation != "delete") &&
                std::any_of(intent.step.begin(), intent.step.end(), [&](const auto& item) {
                    return std::find(owned_ids.begin(), owned_ids.end(), item.id) != owned_ids.end();
                })) {
                intent.inspector = MapElementInspectorRequest{inspector_.edit_id, inspector_.row_kind};
            }
        }
        if (intent.step.empty()) {
            failed_map_edit_origins_.erase(intent.origin);
            if (intent.completed) intent.completed(true);
            continue;
        }
        if (!map_edit_replay_) map_edit_replay_.reset(kv_edit_replay_create(handle_), kv_edit_replay_free);
        if (!map_edit_replay_) {
            KME_ADD_LOG(LogSeverity::Error, kv_get_last_error());
            reject_map_edit(intent);
            continue;
        }
        prepare_distance_resolution_operation(ledger);
        auto refresh = map_edit_refresh(intent.step);
        active_map_edit_.emplace(ActiveMapEdit{std::move(intent), ledger, refresh,
            edit_document_generation_, edit_working_revision_});
        std::promise<PreparedMapEdit> promise;
        auto future = promise.get_future();
        try {
            map_edit_worker_ = std::thread([promise = std::move(promise),
                replay = map_edit_replay_, path = file_path_,
                ledger = std::move(ledger), refresh = std::move(refresh)]() mutable {
                promise.set_value(prepare_map_edit(replay.get(), ledger, refresh, path));
                wake_main_window();
            });
        } catch (const std::system_error& error) {
            KME_ADD_LOG(LogSeverity::Error, "failed to start map edit worker: " + std::string(error.what()));
            reject_map_edit(active_map_edit_->intent);
            active_map_edit_.reset();
            continue;
        }
        map_edit_future_ = std::move(future);
        set_program_status(queued_document_save_ ? "status.edit.waiting_to_save" : "status.edit.applying");
        return;
    }
    if (queued_document_save_ && !hot_edit_gesture_active_) {
        flush_hot_edit(true);
        if (map_edit_queue_.empty() && !inspector_.pending_z_rebase) {
            start_map_commit(*queued_document_save_ != PendingEditUiOperation::SaveAndResolveClose);
        }
    }
}

void App::start_map_commit(bool refresh_inspector) {
    if (!check_save_drafts()) {
        queued_document_save_.reset();
        return;
    }
    if (!has_pending_edits()) {
        const auto action = *std::exchange(queued_document_save_, {});
        if (save_pending_document_changes(refresh_inspector) &&
            action == PendingEditUiOperation::SaveAndResolveClose) finish_pending_close_action();
        return;
    }
    if (!edit_actions_available()) {
        queued_document_save_.reset();
        return;
    }

    QueuedMapEdit intent;
    intent.action = MapEditAction::Save;
    if (refresh_inspector && inspector_.open && !row_is_pending_delete(inspector_.edit_id)) {
        intent.inspector = make_inspector_reload_request(inspector_);
    }
    std::shared_ptr<MapHandle> working;
    const auto report_start_failure = [&](const char* message) {
        if (working && *working) handle_ = working->release();
        active_map_edit_.reset();
        queued_document_save_.reset();
        set_program_status("status.edit.save_failed");
        KME_ADD_LOG(LogSeverity::Error, "failed to start map save worker: " + std::string(message));
    };
    try {
        working = std::make_shared<MapHandle>();
        std::promise<PreparedMapEdit> promise;
        auto future = promise.get_future();
        active_map_edit_.emplace(ActiveMapEdit{std::move(intent), {}, {},
            edit_document_generation_, edit_working_revision_});
        working->reset(std::exchange(handle_, nullptr));
#ifndef NDEBUG
        if (std::exchange(debug_fail_map_commit_start_, false)) {
            throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again));
        }
#endif
        map_edit_worker_ = std::thread([working, promise = std::move(promise)]() mutable {
            promise.set_value(prepare_map_commit(std::move(*working)));
            wake_main_window();
        });
        map_edit_future_ = std::move(future);
    } catch (const std::system_error& error) {
        report_start_failure(error.what());
        return;
    } catch (const std::bad_alloc& error) {
        report_start_failure(error.what());
        return;
    }
    map_commit_running_ = true;
    set_program_status("status.edit.saving");
}

void App::finish_map_commit(ActiveMapEdit active, PreparedMapEdit result) {
    const auto action = *std::exchange(queued_document_save_, {});
    map_commit_running_ = false;
    handle_ = result.handle.release();
    for (const auto& log : result.logs) add_forwarded_log(log);
    const bool refresh_inspector = action != PendingEditUiOperation::SaveAndResolveClose;
    if (!result.error.empty()) {
        KME_ADD_LOG(LogSeverity::Error, "map save failed: " + result.error);
        set_program_status("status.edit.save_failed");
        return;
    }
    EditTimingScope operation(*this, "save");
    if (!publish_map_commit(*result.report, refresh_inspector, active.intent.inspector)) {
        set_program_status("status.edit.save_failed");
        return;
    }
    if (save_pending_document_changes(refresh_inspector, true) && !refresh_inspector) {
        finish_pending_close_action();
    }
}
