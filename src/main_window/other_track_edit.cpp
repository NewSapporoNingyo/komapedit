/*
 * Copyright (c) 2026 Sapporo_ningyo
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#include "kme.h"
#include "../canvas2d/canvas2d_marker_cache.h"
#include "imgui_internal.h"

namespace {

using canvas2d::sample_matrix_track_point;

double stepped_offset(double displacement, double step) {
    return std::round(displacement / step) * step;
}

Matrix preview_own_samples(const Matrix& own, std::vector<double> extra) {
    std::sort(extra.begin(), extra.end());
    extra.erase(std::unique(extra.begin(), extra.end()), extra.end());
    Matrix result{{}, 0, own.cols};
    result.data.reserve((own.rows + extra.size()) * own.cols);
    auto additional = extra.begin();
    for (size_t row = 0; row < own.rows; ++row) {
        const double distance = own.at(row, 0);
        while (additional != extra.end() && *additional < distance) {
            const auto point = sample_matrix_track_point(own, *additional++, true);
            auto& data = result.data;
            const size_t index = data.size();
            data.resize(index + own.cols);
            data[index] = point->d;
            data[index + 1] = point->x;
            data[index + 2] = point->y;
            data[index + 3] = point->z;
            data[index + 4] = point->theta;
        }
        if (additional != extra.end() && *additional == distance) ++additional;
        const auto first = own.data.begin() + row * own.cols;
        result.data.insert(result.data.end(), first, first + own.cols);
    }
    result.rows = result.data.size() / result.cols;
    return result;
}

struct ChangedTrack {
    std::vector<other_track_geometry::Event> events;
    std::vector<std::pair<std::string, double>> moved_markers;
    std::vector<std::pair<std::string, std::string>> marker_labels;
};

OtherTrackPreview sample_changed_track(const Matrix& own, ChangedTrack& track) {
    auto& events = track.events;
    std::stable_sort(events.begin(), events.end(), [](const auto& a, const auto& b) {
        return a.distance < b.distance;
    });
    const bool one_distance = events.front().distance == events.back().distance;
    const double first = one_distance ? own.at(0, 0) : events.front().distance;
    const double last = one_distance ? own.at(own.rows - 1, 0) : events.back().distance;
    if (!track.moved_markers.empty()) {
        std::vector<double> distances;
        distances.reserve(track.moved_markers.size());
        for (const auto& moved : track.moved_markers) distances.push_back(moved.second);
        const auto samples = preview_own_samples(own, std::move(distances));
        return {{other_track_geometry::sample(events, samples.data.data(), samples.rows, samples.cols),
                 samples.rows, other_track_geometry::columns},
                first, last, std::move(track.moved_markers), std::move(track.marker_labels)};
    }
    return {{other_track_geometry::sample(events, own.data.data(), own.rows, own.cols),
             own.rows, other_track_geometry::columns},
            first, last, {}, std::move(track.marker_labels)};
}

} // namespace

std::string format_other_track_change_label(const TableRow& row, std::string_view parameters,
                                            bool scene_board) {
    const auto& key = table_cell(row, "trackKey");
    std::string_view method = table_cell(row, "method");
    if (method.compare(0, 6, "Track.") == 0) method.remove_prefix(6);
    std::string label;
    label.reserve(key.size() + method.size() + parameters.size() + 10);
    if (!scene_board) {
        label.append("Track[").append(key).append("].").append(method);
        label.append("(").append(parameters).push_back(')');
        return label;
    }

    label.append(key).append("\n").append(method).push_back('\n');
    bool comma_pending = false;
    for (const char character : parameters) {
        if (character == ',') {
            comma_pending = true;
            continue;
        }
        if (comma_pending) {
            if (std::isspace(static_cast<unsigned char>(character))) continue;
            label.push_back(' ');
            comma_pending = false;
        }
        label.push_back(character);
    }
    return label;
}

OtherTrackDragFields App::other_track_values(size_t row_index) const {
    const auto& row = model_.other_track_changes[row_index];
    const auto& control = model_.other_track_controls[row_index];
    OtherTrackDragFields values{control.distance, std::nullopt, std::nullopt};
    const auto& position = control.position;
    if (position.x) values[1] = control.arguments[*position.x];
    if (position.y) values[2] = control.arguments[*position.y];
    const bool missing_x = position.x && !values[1];
    const bool missing_y = position.y && !values[2];
    if (missing_x || missing_y) {
        const auto own = sample_matrix_track_point(model_.own, control.distance, true);
        const auto other = sample_matrix_track_point(
            model_.other_tracks[control.track_index].points, control.distance, false);
        if (own && other) {
            if (missing_x) values[1] = (other->y - own->y) * std::cos(own->theta) -
                                      (other->x - own->x) * std::sin(own->theta);
            if (missing_y) values[2] = other->z - own->z;
        }
    }
    if (const auto draft = other_track_drafts_.find(row.edit_id); draft != other_track_drafts_.end()) {
        for (size_t axis = 0; axis < values.size(); ++axis) {
            if (draft->second.fields[axis]) values[axis] = draft->second.fields[axis];
        }
    }
    return values;
}

std::optional<double> App::other_track_draft_field(size_t row_index, std::string_view key) const {
    const auto draft = other_track_drafts_.find(model_.other_track_changes[row_index].edit_id);
    if (draft == other_track_drafts_.end()) return std::nullopt;
    if (key == "distance") return draft->second.fields[0];
    const auto& fields = model_.other_track_controls[row_index].position;
    if (fields.x && key == (*fields.x == 0 ? "parameter0" : "parameter1")) {
        return draft->second.fields[1];
    }
    if (fields.y && key == (*fields.y == 0 ? "parameter0" : "parameter1")) {
        return draft->second.fields[2];
    }
    return std::nullopt;
}

void App::select_other_track_change(size_t row_index) {
    plan_marker_selection_ = {PlanMarkerKind::OtherTrackChange, row_index};
    other_track_selection_ = model_.other_track_changes[row_index].edit_id;
}

bool App::begin_other_track_drag(size_t row_index, OtherTrackDragSurface surface, ImVec2 mouse) {
    if (other_track_drag_ || !plan_alignment_actions_available() || model_.own.rows < 2) return false;
    const auto& id = model_.other_track_changes[row_index].edit_id;
    if (id.empty() || row_is_pending_delete(id)) return false;
    auto values = other_track_values(row_index);
    if (*values[0] < std::max(0.0, model_.own.at(0, 0)) ||
        *values[0] > model_.own.at(model_.own.rows - 1, 0)) return false;
    if (surface == OtherTrackDragSurface::Plan) values[2].reset();
    if (surface == OtherTrackDragSurface::Profile) values[1].reset();
    const auto previous = other_track_drafts_.find(id);
    other_track_drag_ = OtherTrackDrag{surface, row_index, id, values,
        previous == other_track_drafts_.end() ? std::nullopt : std::make_optional(previous->second),
        mouse};
    select_other_track_change(row_index);
    return true;
}

void App::update_other_track_drag(double distance_delta, double x_delta, double y_delta) {
    const auto& drag = *other_track_drag_;
    const double origin = *drag.start[0];
    const double min_step = std::ceil(std::max(0.0, model_.own.at(0, 0)) - origin);
    const double max_step = std::floor(model_.own.at(model_.own.rows - 1, 0) - origin);
    const double metres = drag.surface == OtherTrackDragSurface::Scene ? 0.001 : 1.0;
    const std::array<double, 3> offsets{
        std::clamp(stepped_offset(distance_delta, 1.0), min_step, max_step),
        stepped_offset(x_delta, metres), stepped_offset(y_delta, metres)};
    OtherTrackDragFields fields = drag.previous ? drag.previous->fields : OtherTrackDragFields{};
    for (size_t axis = 0; axis < fields.size(); ++axis) {
        if (drag.start[axis] && offsets[axis] != 0.0) fields[axis] = *drag.start[axis] + offsets[axis];
    }
    const auto current = other_track_drafts_.find(drag.edit_id);
    if (current != other_track_drafts_.end() && current->second.fields == fields) return;
    if (fields == OtherTrackDragFields{}) {
        if (current != other_track_drafts_.end()) other_track_drafts_.erase(current);
        else return;
        ++other_track_draft_revision_;
    } else {
        const auto& row = model_.other_track_changes[drag.row_index];
        const auto& control = model_.other_track_controls[drag.row_index];
        std::string parameters;
        for (size_t index = 0; index < control.parameter_count; ++index) {
            if (index != 0) parameters += ", ";
            if (control.position.x == index && fields[1]) parameters += format_double(*fields[1]);
            else if (control.position.y == index && fields[2]) parameters += format_double(*fields[2]);
            else parameters += table_cell(row, "parameter" + std::to_string(index));
        }
        other_track_drafts_[drag.edit_id] = {fields, ++other_track_draft_revision_,
            format_other_track_change_label(row, parameters, false),
            format_other_track_change_label(row, parameters, true)};
    }
    wake_main_window();
}

bool App::update_other_track_mouse_drag(double distance_delta, double x_delta, double y_delta) {
    if (!other_track_drag_) return false;
    const bool released = ImGui::IsMouseReleased(ImGuiMouseButton_Left);
    const bool held = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::GetIO().AppFocusLost ||
        !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) || (!held && !released)) {
        cancel_other_track_drag();
    } else {
        if (ImGui::IsMouseDragPastThreshold(ImGuiMouseButton_Left)) {
            update_other_track_drag(distance_delta, x_delta, y_delta);
        }
        if (released) finish_other_track_drag();
        else set_move_cursor();
    }
    return true;
}

void App::finish_other_track_drag() {
    const auto drag = std::exchange(other_track_drag_, std::nullopt);
    const auto current = other_track_drafts_.find(drag->edit_id);
    if (current == other_track_drafts_.end()) return;
    if (drag->previous && drag->previous->fields == current->second.fields) {
        current->second = *drag->previous;
        return;
    }
    other_track_edit_completion_ = drag->edit_id;
}

void App::cancel_other_track_drag() {
    if (!other_track_drag_) return;
    auto drag = std::exchange(other_track_drag_, std::nullopt);
    if (drag->previous) other_track_drafts_[drag->edit_id] = *drag->previous;
    else other_track_drafts_.erase(drag->edit_id);
    ++other_track_draft_revision_;
    wake_main_window();
}

void App::clear_other_track_drafts() {
    other_track_drag_.reset();
    other_track_drafts_.clear();
    other_track_edit_completion_.reset();
    other_track_selection_.clear();
    ++other_track_draft_revision_;
    other_track_preview_own_.reset();
    other_track_preview_ = {};
}

void App::poll_other_track_preview() {
    if (other_track_preview_future_.valid() &&
        other_track_preview_future_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        other_track_preview_worker_.join();
        auto result = other_track_preview_future_.get();
        if (result.source_revision == plan_data_source_revision_ &&
            result.draft_revision == other_track_draft_revision_) {
            other_track_preview_ = std::move(result);
        }
    }
    if (other_track_drafts_.empty()) {
        other_track_preview_.tracks.clear();
        other_track_preview_.source_revision = plan_data_source_revision_;
        other_track_preview_.draft_revision = other_track_draft_revision_;
        other_track_preview_own_.reset();
        return;
    }
    if (other_track_preview_future_.valid() ||
        (other_track_preview_.source_revision == plan_data_source_revision_ &&
         other_track_preview_.draft_revision == other_track_draft_revision_)) return;

    std::map<size_t, ChangedTrack> work;
    for (const auto& [edit_id, draft] : other_track_drafts_) {
        size_t index;
        if (find_row_index_by_edit_id(model_.other_track_changes, edit_id, index)) {
            const auto& control = model_.other_track_controls[index];
            auto& track = work[control.track_index];
            if (draft.fields[0]) track.moved_markers.emplace_back(edit_id, *draft.fields[0]);
            if (draft.fields[1] || draft.fields[2]) {
                track.marker_labels.emplace_back(edit_id, draft.scene_label);
            }
        }
    }
    for (auto& [index, work_track] : work) {
        for (const size_t row_index : model_.other_tracks[index].change_rows) {
            const auto& row = model_.other_track_changes[row_index];
            auto control = model_.other_track_controls[row_index];
            if (const auto draft = other_track_drafts_.find(row.edit_id); draft != other_track_drafts_.end()) {
                const auto& fields = draft->second.fields;
                if (fields[0]) control.distance = *fields[0];
                if (fields[1]) control.arguments[*control.position.x] = fields[1];
                if (fields[2]) control.arguments[*control.position.y] = fields[2];
            }
            const auto statement = other_track_geometry::statement_events(
                row.cells.at("method"), control.arguments, control.distance);
            work_track.events.insert(work_track.events.end(), statement.begin(), statement.end());
        }
    }

    if (!other_track_preview_own_ || other_track_preview_source_ != plan_data_source_revision_) {
        other_track_preview_own_ = std::make_shared<const Matrix>(model_.own);
        other_track_preview_source_ = plan_data_source_revision_;
    }
    std::promise<OtherTrackPreviewResult> promise;
    auto future = promise.get_future();
    other_track_preview_worker_ = std::thread(
        [promise = std::move(promise), own = other_track_preview_own_, work = std::move(work),
         source_revision = plan_data_source_revision_, draft_revision = other_track_draft_revision_]() mutable {
            OtherTrackPreviewResult result{source_revision, draft_revision, {}};
            for (auto& [index, track] : work) {
                result.tracks.emplace(index, sample_changed_track(*own, track));
            }
            promise.set_value(std::move(result));
            wake_main_window();
        });
    other_track_preview_future_ = std::move(future);
}

const OtherTrackPreview* App::other_track_preview(size_t track_index) const {
    if (other_track_preview_.source_revision != plan_data_source_revision_ ||
        other_track_drafts_.empty()) return nullptr;
    const auto track = other_track_preview_.tracks.find(track_index);
    return track == other_track_preview_.tracks.end() ? nullptr : &track->second;
}

std::pair<double, double> App::other_track_display_range(size_t index) const {
    const auto& track = model_.other_tracks[index];
    const auto* preview = other_track_preview(index);
    if (!preview) return {track.range_min, track.range_max};
    return {track.range_min == track.source_min ? preview->first : track.range_min,
            track.range_max == track.source_max ? preview->last : track.range_max};
}

TrackPoint App::position_other_track_marker(const OtherTrackChangeMarker& marker) const {
    TrackPoint result{marker.d, marker.x, marker.y, marker.elevation};
    if (const auto* preview = other_track_preview(marker.track_index)) {
        const auto moved = std::lower_bound(preview->moved_markers.begin(), preview->moved_markers.end(),
            marker.edit_id, [](const auto& entry, const auto& id) { return entry.first < id; });
        const double distance = moved != preview->moved_markers.end() && moved->first == marker.edit_id
            ? moved->second : marker.d;
        if (const auto point = sample_matrix_track_point(preview->points, distance, false)) result = *point;
    }
    if (const auto* alignment = alignment_reprojection()) alignment->pose_at(result.d).move(result);
    return result;
}

const std::string& App::other_track_marker_label(const OtherTrackChangeMarker& marker) const {
    const auto draft = other_track_drafts_.find(marker.edit_id);
    return draft == other_track_drafts_.end() ? marker.label : draft->second.plan_label;
}
