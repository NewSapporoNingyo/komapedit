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
#include "datatable_internal.h"
#include "touch_input.h"

#include "canvas3D.h"
#include "text_decoder.h"
#include "imgui.h"
#include "misc/cpp/imgui_stdlib.h"
#include "repeater_linkage.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <initializer_list>
#include <map>
#include <string>
#include <system_error>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

using namespace datatable_internal;

namespace {
using PendingTableEdits = std::map<std::string, MapElementPendingChange>;

template <size_t N, typename RenderSpecialCellFn>
void render_event_table(const PendingTableEdits& pending_edits,
                        const char* table_id,
                        const TableColumnDef (&columns)[N],
                        int distance_column,
                        int file_path_column,
                        const std::vector<CachedTableRow>& rows,
                        float distance_width,
                        float file_path_width,
                        const std::string& file_name_header,
                        const std::string& open_menu_label,
                        int& scroll_row,
                        int& highlight_row,
                        ImU32 highlight_color,
                        RenderSpecialCellFn render_special_cell) {
    if (!ImGui::BeginTable(table_id, static_cast<int>(N),
                           ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                           ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollX |
                           ImGuiTableFlags_ScrollY)) {
        return;
    }
    for (int column = 0; column < static_cast<int>(N); ++column) {
        float width = columns[column].width;
        if (column == distance_column) width = distance_width;
        if (column == file_path_column) width = file_path_width;
        const char* header = column == file_path_column
            ? file_name_header.c_str()
            : columns[column].header;
        ImGui::TableSetupColumn(
            header, width > 0.0f ? ImGuiTableColumnFlags_WidthFixed : 0, width);
    }
    setup_fixed_table_header();
    ImGui::TableHeadersRow();
    ImGuiListClipper clipper;
    const int row_count = static_cast<int>(rows.size());
    if (scroll_row >= row_count) scroll_row = -1;
    if (highlight_row >= row_count) highlight_row = -1;
    const int scroll_target_row = scroll_row;
    clipper.Begin(row_count);
    if (scroll_target_row >= 0 && scroll_target_row < row_count) {
        clipper.IncludeItemByIndex(scroll_target_row);
    }
    while (clipper.Step()) {
        for (int row_index = clipper.DisplayStart; row_index < clipper.DisplayEnd; ++row_index) {
            const CachedTableRow& row = rows[static_cast<size_t>(row_index)];
            ImGui::TableNextRow();
            const ImU32 color = pending_row_bg_color(pending_edits, row.edit_id,
                row_index == highlight_row ? highlight_color : 0);
            if (color != 0) ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, color);
            if (row_index == scroll_target_row) {
                ImGui::SetScrollHereY(0.5f);
                scroll_row = -1;
            }
            ImGui::PushID(row_index);
            for (int column = 0; column < static_cast<int>(N); ++column) {
                ImGui::TableSetColumnIndex(column);
                const std::string& value = row.cells[static_cast<size_t>(column)];
                if (render_special_cell(row_index, column, value)) continue;
                if (value.empty()) continue;
                if (column == file_path_column) {
                    render_file_path_cell_with_context(
                        value, row.open_path, open_menu_label,
                        row.tooltip_text.empty() ? row.open_path : row.tooltip_text);
                } else {
                    ImGui::TextUnformatted(value.c_str());
                }
            }
            ImGui::PopID();
        }
    }
    ImGui::EndTable();
}

template <size_t N, typename CanLocateFn, typename LocateFn, typename LocateSceneFn,
          typename CanEditFn, typename EditFn, typename DeleteFn>
void render_change_point_table(const PendingTableEdits& pending_edits,
                               const char* table_id,
                               const TableColumnDef (&columns)[N],
                               int distance_column,
                               int file_path_column,
                               const std::vector<CachedTableRow>& rows,
                               float distance_width,
                               float file_path_width,
                               const std::string& file_name_header,
                               const std::string& locate_on_plan_label,
                               const std::string& locate_in_scene_label,
                               const std::string& open_menu_label,
                               int& scroll_row,
                               int& highlight_row,
                               ImU32 highlight_color,
                               CanLocateFn can_locate,
                               LocateFn locate_row_on_plan,
                               bool can_locate_scene,
                               LocateSceneFn locate_row_in_scene,
                               const std::string& properties_label,
                               const std::string& delete_label,
                               CanEditFn can_edit_row,
                               EditFn edit_row,
                               DeleteFn delete_row,
                               bool double_click_opens = false) {
    render_event_table(pending_edits,
        table_id, columns, distance_column, file_path_column, rows,
        distance_width, file_path_width, file_name_header, open_menu_label,
        scroll_row, highlight_row, highlight_color,
        [&](int row_index, int column, const std::string& value) {
            if (column != distance_column) return false;
            const size_t marker_index = static_cast<size_t>(row_index);
            const bool can_edit = can_edit_row(marker_index);
            const TextCellContextAction action = render_text_cell_with_context_actions(
                value,
                locate_on_plan_label, can_locate(marker_index),
                locate_in_scene_label, can_locate_scene,
                properties_label, can_edit,
                delete_label, can_edit);
            dispatch_text_cell_action(action,
                [&] { locate_row_on_plan(marker_index); },
                [&] { locate_row_in_scene(marker_index); },
                [&] { edit_row(marker_index); },
                [&] { delete_row(marker_index); });
            if (double_click_opens && ImGui::IsItemHovered() &&
                ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                edit_row(marker_index);
            }
            return true;
        });
}
template <size_t N, typename CanLocateFn, typename LocateFn, typename LocateSceneFn, typename FindFn,
          typename CanEditFn, typename EditFn, typename DeleteFn>
void render_map_sound_event_table(const PendingTableEdits& pending_edits,
                                  const char* table_id,
                                  const TableColumnDef (&columns)[N],
                                  int distance_column,
                                  int sound_key_column,
                                  int file_path_column,
                                  const std::vector<CachedTableRow>& rows,
                                  float distance_width,
                                  float file_path_width,
                                  const std::string& file_name_header,
                                  const std::string& locate_on_plan_label,
                                  const std::string& locate_in_scene_label,
                                  const std::string& find_menu_label,
                                  const std::string& open_menu_label,
                                  int& scroll_row,
                                  int& highlight_row,
                                  ImU32 highlight_color,
                                  CanLocateFn can_locate,
                                  LocateFn locate_row_on_plan,
                                  bool can_locate_scene,
                                  LocateSceneFn locate_row_in_scene,
                                  FindFn find_sound_file,
                                  const std::string& properties_label,
                                  const std::string& delete_label,
                                  CanEditFn can_edit_row,
                                  EditFn edit_row,
                                  DeleteFn delete_row) {
    render_event_table(pending_edits,
        table_id, columns, distance_column, file_path_column, rows,
        distance_width, file_path_width, file_name_header, open_menu_label,
        scroll_row, highlight_row, highlight_color,
        [&](int row_index, int column, const std::string& value) {
            if (column == distance_column) {
                const size_t marker_index = static_cast<size_t>(row_index);
                const bool can_edit = can_edit_row(marker_index);
                ImGui::PushID(column);
                const TextCellContextAction action = render_text_cell_with_context_actions(
                    value,
                    locate_on_plan_label, can_locate(marker_index),
                    locate_in_scene_label, can_locate_scene,
                    properties_label, can_edit,
                    delete_label, can_edit);
                ImGui::PopID();
                dispatch_text_cell_action(action,
                    [&] { locate_row_on_plan(marker_index); },
                    [&] { locate_row_in_scene(marker_index); },
                    [&] { edit_row(marker_index); },
                    [&] { delete_row(marker_index); });
                return true;
            }
            if (column == sound_key_column) {
                ImGui::PushID(column);
                const bool should_find = render_text_cell_with_context(
                    value, find_menu_label, !blank_ascii(value));
                ImGui::PopID();
                if (should_find) find_sound_file(value);
                return true;
            }
            return false;
        });
}
} // namespace

void App::render_beacons_window() {
    if (!window_visibility_.show_beacons_window) return;
    const ScopedTableWindow window(tr("frame.beacons") + "###Beacons", window_visibility_.show_beacons_window, dock_right_id_, &focus_beacons_next_);
    if (!window.show_map_rows(has_model_)) return;
    ensure_table_cache();
    const auto& rows = table_cache_.beacon_rows;
    render_change_point_table(pending_edit_changes_,
        "beacons", k_beacon_columns, k_beacon_distance_column, k_beacon_file_path_column,
        rows, table_cache_.beacon_distance_width, table_cache_.beacon_file_path_width,
        tr("column.file_name"), tr("menu.locate_on_plan"), tr("menu.locate_in_scene_preview"),
        tr("menu.open_in_explorer"), beacon_list_scroll_row_, beacon_list_highlight_row_,
        table_row_highlight_color(theme_color_),
        [&](size_t index) { return index < beacon_marker_cache_.size() && beacon_marker_cache_[index].has_value(); },
        [this](size_t index) { locate_marker_row_on_plan(Canvas3DSceneMarkerListKind::Beacon, index); },
        can_locate_scene_preview_row(),
        [this](size_t index) { locate_scene_marker_row_in_scene_preview(Canvas3DSceneMarkerListKind::Beacon, index); },
        tr("dialog.element_properties"), tr("button.delete"),
        [&](size_t index) { return edit_actions_available() && !rows[index].edit_id.empty(); },
        [&](size_t index) { request_element_inspector(rows[index].edit_id, "beacon.put"); },
        [&](size_t index) { request_element_delete(rows[index].edit_id, "beacon.put"); },
        false);
}

void App::render_irregularities_window() {
    if (!window_visibility_.show_irregularities_window) return;
    const ScopedTableWindow window(tr("frame.irregularities") + "###Irregularities", window_visibility_.show_irregularities_window, dock_right_id_, &focus_irregularities_next_);
    if (!window.show_map_rows(has_model_)) return;
    ensure_table_cache();
    const auto& rows = table_cache_.irregularity_rows;
    render_change_point_table(pending_edit_changes_,
        "irregularities", k_irregularity_columns, k_irregularity_distance_column, k_irregularity_file_path_column,
        rows, table_cache_.irregularity_distance_width, table_cache_.irregularity_file_path_width,
        tr("column.file_name"), tr("menu.locate_on_plan"), tr("menu.locate_in_scene_preview"),
        tr("menu.open_in_explorer"), irregularity_list_scroll_row_, irregularity_list_highlight_row_,
        table_row_highlight_color(theme_color_),
        [&](size_t index) { return index < irregularity_marker_cache_.size() && irregularity_marker_cache_[index].has_value(); },
        [this](size_t index) { locate_marker_row_on_plan(Canvas3DSceneMarkerListKind::Irregularity, index); },
        can_locate_scene_preview_row(),
        [this](size_t index) { locate_scene_marker_row_in_scene_preview(Canvas3DSceneMarkerListKind::Irregularity, index); },
        tr("dialog.element_properties"), tr("button.delete"),
        [&](size_t index) { return edit_actions_available() && !rows[index].edit_id.empty(); },
        [&](size_t index) { request_element_inspector(rows[index].edit_id, "irregularity.change"); },
        [&](size_t index) { request_element_delete(rows[index].edit_id, "irregularity.change"); },
        true);
}

void App::render_rolling_noises_window() {
    if (!window_visibility_.show_rolling_noises_window) return;
    const ScopedTableWindow window(tr("frame.rolling_noises") + "###RollingNoises", window_visibility_.show_rolling_noises_window, dock_right_id_, &focus_rolling_noises_next_);
    if (!window.show_map_rows(has_model_)) return;
    ensure_table_cache();
    render_change_point_table(pending_edit_changes_,
        "rolling_noises", k_rolling_noise_columns,
        k_rolling_noise_distance_column, k_rolling_noise_file_path_column,
        table_cache_.rolling_noise_rows,
        table_cache_.rolling_noise_distance_width,
        table_cache_.rolling_noise_file_path_width,
        tr("column.file_name"),
        tr("menu.locate_on_plan"),
        tr("menu.locate_in_scene_preview"),
        tr("menu.open_in_explorer"),
        rolling_noise_list_scroll_row_,
        rolling_noise_list_highlight_row_,
        table_row_highlight_color(theme_color_),
        [this](size_t marker_index) {
            return marker_index < rolling_noise_marker_cache_.size() &&
                rolling_noise_marker_cache_[marker_index].has_value();
        },
        [this](size_t marker_index) { locate_marker_row_on_plan(Canvas3DSceneMarkerListKind::RollingNoise, marker_index); },
        can_locate_scene_preview_row(),
        [this](size_t marker_index) {
            locate_scene_marker_row_in_scene_preview(
                Canvas3DSceneMarkerListKind::RollingNoise, marker_index);
        },
        tr("dialog.element_properties"), tr("button.delete"),
        [this](size_t row) {
            return edit_actions_available() && row < model_.rolling_noises.size() &&
                !model_.rolling_noises[row].edit_id.empty();
        },
        [this](size_t row) {
            request_element_inspector(model_.rolling_noises[row].edit_id, "rollingNoise.change");
        },
        [this](size_t row) {
            request_element_delete(model_.rolling_noises[row].edit_id, "rollingNoise.change");
        });
}

void App::render_map_sounds_window() {
    if (!window_visibility_.show_map_sounds_window) return;
    const ScopedTableWindow window(tr("frame.map_sounds") + "###MapSounds", window_visibility_.show_map_sounds_window, dock_right_id_, &focus_map_sounds_next_);
    if (!window.show_map_rows(has_model_)) return;
    ensure_table_cache();
    render_map_sound_event_table(pending_edit_changes_,
        "map_sounds", k_map_sound_columns,
        k_map_sound_distance_column, k_map_sound_key_column, k_map_sound_file_path_column,
        table_cache_.map_sound_rows,
        table_cache_.map_sound_distance_width,
        table_cache_.map_sound_file_path_width,
        tr("column.file_name"),
        tr("menu.locate_on_plan"),
        tr("menu.locate_in_scene_preview"),
        tr("menu.find_in_sound_files"),
        tr("menu.open_in_explorer"),
        map_sound_list_scroll_row_,
        map_sound_list_highlight_row_,
        table_row_highlight_color(theme_color_),
        [this](size_t marker_index) {
            return marker_index < map_sound_marker_cache_.size() &&
                map_sound_marker_cache_[marker_index].has_value();
        },
        [this](size_t marker_index) { locate_marker_row_on_plan(Canvas3DSceneMarkerListKind::MapSound, marker_index); },
        can_locate_scene_preview_row(),
        [this](size_t marker_index) {
            locate_scene_marker_row_in_scene_preview(
                Canvas3DSceneMarkerListKind::MapSound, marker_index);
        },
        [this](const std::string& sound_key) { find_sound_file_for_sound_key(sound_key, false); },
        tr("dialog.element_properties"), tr("button.delete"),
        [this](size_t row) {
            return edit_actions_available() && row < model_.map_sounds.size() &&
                !model_.map_sounds[row].edit_id.empty();
        },
        [this](size_t row) {
            request_element_inspector(model_.map_sounds[row].edit_id, "mapSound.play");
        },
        [this](size_t row) {
            request_element_delete(model_.map_sounds[row].edit_id, "mapSound.play");
        });
}

void App::render_map_sound_3d_window() {
    if (!window_visibility_.show_map_sound_3d_window) return;
    const ScopedTableWindow window(tr("frame.map_sound_3d") + "###MapSound3D", window_visibility_.show_map_sound_3d_window, dock_right_id_, &focus_map_sound_3d_next_);
    if (!window.show_map_rows(has_model_)) return;
    ensure_table_cache();
    render_map_sound_event_table(pending_edit_changes_,
        "map_sound_3d", k_map_sound_columns,
        k_map_sound_distance_column, k_map_sound_key_column, k_map_sound_file_path_column,
        table_cache_.map_sound_3d_rows,
        table_cache_.map_sound_3d_distance_width,
        table_cache_.map_sound_3d_file_path_width,
        tr("column.file_name"),
        tr("menu.locate_on_plan"),
        tr("menu.locate_in_scene_preview"),
        tr("menu.find_in_sound_3d_files"),
        tr("menu.open_in_explorer"),
        map_sound_3d_list_scroll_row_,
        map_sound_3d_list_highlight_row_,
        table_row_highlight_color(theme_color_),
        [this](size_t marker_index) {
            return marker_index < map_sound_3d_marker_cache_.size() &&
                map_sound_3d_marker_cache_[marker_index].has_value();
        },
        [this](size_t marker_index) { locate_marker_row_on_plan(Canvas3DSceneMarkerListKind::MapSound3D, marker_index); },
        can_locate_scene_preview_row(),
        [this](size_t marker_index) {
            locate_scene_marker_row_in_scene_preview(
                Canvas3DSceneMarkerListKind::MapSound3D, marker_index);
        },
        [this](const std::string& sound_key) { find_sound_file_for_sound_key(sound_key, true); },
        tr("dialog.element_properties"), tr("button.delete"),
        [this](size_t row) {
            return edit_actions_available() && row < model_.map_sound_3d.size() &&
                !model_.map_sound_3d[row].edit_id.empty();
        },
        [this](size_t row) {
            request_element_inspector(model_.map_sound_3d[row].edit_id, "mapSound3D.put");
        },
        [this](size_t row) {
            request_element_delete(model_.map_sound_3d[row].edit_id, "mapSound3D.put");
        });
}

void App::render_flange_noises_window() {
    if (!window_visibility_.show_flange_noises_window) return;
    const ScopedTableWindow window(tr("frame.flange_noises") + "###FlangeNoises", window_visibility_.show_flange_noises_window, dock_right_id_, &focus_flange_noises_next_);
    if (!window.show_map_rows(has_model_)) return;
    ensure_table_cache();
    render_change_point_table(pending_edit_changes_,
        "flange_noises", k_flange_noise_columns,
        k_flange_noise_distance_column, k_flange_noise_file_path_column,
        table_cache_.flange_noise_rows,
        table_cache_.flange_noise_distance_width,
        table_cache_.flange_noise_file_path_width,
        tr("column.file_name"),
        tr("menu.locate_on_plan"),
        tr("menu.locate_in_scene_preview"),
        tr("menu.open_in_explorer"),
        flange_noise_list_scroll_row_,
        flange_noise_list_highlight_row_,
        table_row_highlight_color(theme_color_),
        [this](size_t marker_index) {
            return marker_index < flange_noise_marker_cache_.size() &&
                flange_noise_marker_cache_[marker_index].has_value();
        },
        [this](size_t marker_index) { locate_marker_row_on_plan(Canvas3DSceneMarkerListKind::FlangeNoise, marker_index); },
        can_locate_scene_preview_row(),
        [this](size_t marker_index) {
            locate_scene_marker_row_in_scene_preview(
                Canvas3DSceneMarkerListKind::FlangeNoise, marker_index);
        },
        tr("dialog.element_properties"), tr("button.delete"),
        [this](size_t row) {
            return edit_actions_available() && row < model_.flange_noises.size() &&
                !model_.flange_noises[row].edit_id.empty();
        },
        [this](size_t row) {
            request_element_inspector(model_.flange_noises[row].edit_id, "flangeNoise.change");
        },
        [this](size_t row) {
            request_element_delete(model_.flange_noises[row].edit_id, "flangeNoise.change");
        });
}

void App::render_joint_noises_window() {
    if (!window_visibility_.show_joint_noises_window) return;
    const ScopedTableWindow window(tr("frame.joint_noises") + "###JointNoises", window_visibility_.show_joint_noises_window, dock_right_id_, &focus_joint_noises_next_);
    if (!window.show_map_rows(has_model_)) return;
    ensure_table_cache();
    render_change_point_table(pending_edit_changes_,
        "joint_noises", k_joint_noise_columns,
        k_joint_noise_distance_column, k_joint_noise_file_path_column,
        table_cache_.joint_noise_rows,
        table_cache_.joint_noise_distance_width,
        table_cache_.joint_noise_file_path_width,
        tr("column.file_name"),
        tr("menu.locate_on_plan"),
        tr("menu.locate_in_scene_preview"),
        tr("menu.open_in_explorer"),
        joint_noise_list_scroll_row_,
        joint_noise_list_highlight_row_,
        table_row_highlight_color(theme_color_),
        [this](size_t marker_index) {
            return marker_index < joint_noise_marker_cache_.size() &&
                joint_noise_marker_cache_[marker_index].has_value();
        },
        [this](size_t marker_index) { locate_marker_row_on_plan(Canvas3DSceneMarkerListKind::JointNoise, marker_index); },
        can_locate_scene_preview_row(),
        [this](size_t marker_index) {
            locate_scene_marker_row_in_scene_preview(
                Canvas3DSceneMarkerListKind::JointNoise, marker_index);
        },
        tr("dialog.element_properties"), tr("button.delete"),
        [this](size_t row) {
            return edit_actions_available() && row < model_.joint_noises.size() &&
                !model_.joint_noises[row].edit_id.empty();
        },
        [this](size_t row) {
            request_element_inspector(model_.joint_noises[row].edit_id, "jointNoise.play");
        },
        [this](size_t row) {
            request_element_delete(model_.joint_noises[row].edit_id, "jointNoise.play");
        });
}

void App::render_backgrounds_window() {
    if (!window_visibility_.show_backgrounds_window) return;
    const ScopedTableWindow window(tr("frame.backgrounds") + "###Backgrounds", window_visibility_.show_backgrounds_window, dock_right_id_, &focus_backgrounds_next_);
    if (!window.show_map_rows(has_model_)) return;
    ensure_table_cache();
    const bool can_locate_scene_preview = can_locate_scene_preview_row();
    render_event_table(pending_edit_changes_,
        "backgrounds", k_background_columns,
        k_background_distance_column, k_background_file_path_column,
        table_cache_.background_rows,
        table_cache_.background_distance_width,
        table_cache_.background_file_path_width,
        tr("column.file_name"), tr("menu.open_in_explorer"),
        background_list_scroll_row_, background_list_highlight_row_,
        table_row_highlight_color(theme_color_),
        [this, can_locate_scene_preview](int row_index, int column,
                                         const std::string& value) {
            const size_t marker_index = static_cast<size_t>(row_index);
            if (column == k_background_distance_column) {
                const bool can_locate = marker_index < background_marker_cache_.size() &&
                    background_marker_cache_[marker_index].has_value();
                const bool can_edit = edit_actions_available() &&
                    marker_index < model_.backgrounds.size() &&
                    !model_.backgrounds[marker_index].edit_id.empty();
                const TextCellContextAction action = render_text_cell_with_context_actions(
                    value,
                    tr("menu.locate_on_plan"), can_locate,
                    tr("menu.locate_in_scene_preview"), can_locate_scene_preview,
                    tr("dialog.element_properties"), can_edit,
                    tr("button.delete"), can_edit);
                const auto& edit_id = table_cache_.background_rows[marker_index].edit_id;
                dispatch_text_cell_action(action,
                    [&] { locate_marker_row_on_plan(Canvas3DSceneMarkerListKind::Background, marker_index); },
                    [&] { locate_scene_marker_row_in_scene_preview(Canvas3DSceneMarkerListKind::Background, marker_index); },
                    [&] { request_element_inspector(edit_id, "background.change"); },
                    [&] { request_element_delete(edit_id, "background.change"); });
                return true;
            }
            if (column == k_background_structure_key_column && !value.empty()) {
                ImGui::PushID("background_structure_key");
                const bool should_find = render_text_cell_with_context(
                    value, tr("menu.find_in_structure_models"), !blank_ascii(value));
                ImGui::PopID();
                if (should_find) find_structure_model_for_structure_key(value);
                return true;
            }
            return false;
        });
}

void App::render_adhesions_window() {
    if (!window_visibility_.show_adhesions_window) return;
    const ScopedTableWindow window(tr("frame.adhesions") + "###Adhesions", window_visibility_.show_adhesions_window, dock_right_id_, &focus_adhesions_next_);
    if (!window.show_map_rows(has_model_)) return;
    ensure_table_cache();
    render_change_point_table(pending_edit_changes_,
        "adhesions", k_adhesion_columns,
        k_adhesion_distance_column, k_adhesion_file_path_column,
        table_cache_.adhesion_rows,
        table_cache_.adhesion_distance_width,
        table_cache_.adhesion_file_path_width,
        tr("column.file_name"), tr("menu.locate_on_plan"),
        tr("menu.locate_in_scene_preview"), tr("menu.open_in_explorer"),
        adhesion_list_scroll_row_, adhesion_list_highlight_row_,
        table_row_highlight_color(theme_color_),
        [this](size_t row) {
            return row < adhesion_marker_cache_.size() &&
                adhesion_marker_cache_[row].has_value();
        },
        [this](size_t row) { locate_marker_row_on_plan(Canvas3DSceneMarkerListKind::Adhesion, row); },
        can_locate_scene_preview_row(),
        [this](size_t row) {
            locate_scene_marker_row_in_scene_preview(
                Canvas3DSceneMarkerListKind::Adhesion, row);
        },
        tr("dialog.element_properties"), tr("button.delete"),
        [this](size_t row) {
            return edit_actions_available() && row < model_.adhesions.size() &&
                !model_.adhesions[row].edit_id.empty();
        },
        [this](size_t row) {
            request_element_inspector(model_.adhesions[row].edit_id, "adhesion.change");
        },
        [this](size_t row) {
            request_element_delete(model_.adhesions[row].edit_id, "adhesion.change");
        });
}

void App::render_cab_illuminance_window() {
    if (!window_visibility_.show_cab_illuminance_window) return;
    const ScopedTableWindow window(tr("frame.cab_illuminance") + "###CabIlluminance", window_visibility_.show_cab_illuminance_window, dock_right_id_, &focus_cab_illuminance_next_);
    if (!window.show_map_rows(has_model_)) return;
    ensure_table_cache();
    render_change_point_table(pending_edit_changes_,
        "cab_illuminance", k_cab_illuminance_columns,
        k_cab_illuminance_distance_column, k_cab_illuminance_file_path_column,
        table_cache_.cab_illuminance_rows,
        table_cache_.cab_illuminance_distance_width,
        table_cache_.cab_illuminance_file_path_width,
        tr("column.file_name"), tr("menu.locate_on_plan"),
        tr("menu.locate_in_scene_preview"), tr("menu.open_in_explorer"),
        cab_illuminance_list_scroll_row_, cab_illuminance_list_highlight_row_,
        table_row_highlight_color(theme_color_),
        [this](size_t row) {
            return row < cab_illuminance_marker_cache_.size() &&
                cab_illuminance_marker_cache_[row].has_value();
        },
        [this](size_t row) { locate_marker_row_on_plan(Canvas3DSceneMarkerListKind::CabIlluminance, row); },
        can_locate_scene_preview_row(),
        [this](size_t row) {
            locate_scene_marker_row_in_scene_preview(
                Canvas3DSceneMarkerListKind::CabIlluminance, row);
        },
        tr("dialog.element_properties"), tr("button.delete"),
        [this](size_t row) {
            return edit_actions_available() && row < model_.cab_illuminance.size() &&
                !model_.cab_illuminance[row].edit_id.empty();
        },
        [this](size_t row) {
            request_element_inspector(model_.cab_illuminance[row].edit_id,
                                      "cabIlluminance.change");
        },
        [this](size_t row) {
            request_element_delete(model_.cab_illuminance[row].edit_id,
                                   "cabIlluminance.change");
        });
}

void App::render_fogs_window() {
    if (!window_visibility_.show_fogs_window) return;
    const ScopedTableWindow window(tr("frame.fogs") + "###Fogs", window_visibility_.show_fogs_window, dock_right_id_, &focus_fogs_next_);
    if (!window.show_map_rows(has_model_)) return;
    ensure_table_cache();
    render_change_point_table(pending_edit_changes_,
        "fogs", k_fog_columns,
        k_fog_distance_column, k_fog_file_path_column,
        table_cache_.fog_rows,
        table_cache_.fog_distance_width,
        table_cache_.fog_file_path_width,
        tr("column.file_name"), tr("menu.locate_on_plan"),
        tr("menu.locate_in_scene_preview"), tr("menu.open_in_explorer"),
        fog_list_scroll_row_, fog_list_highlight_row_,
        table_row_highlight_color(theme_color_),
        [this](size_t row) {
            return row < fog_marker_cache_.size() &&
                fog_marker_cache_[row].has_value();
        },
        [this](size_t row) { locate_marker_row_on_plan(Canvas3DSceneMarkerListKind::Fog, row); },
        can_locate_scene_preview_row(),
        [this](size_t row) {
            locate_scene_marker_row_in_scene_preview(
                Canvas3DSceneMarkerListKind::Fog, row);
        },
        tr("dialog.element_properties"), tr("button.delete"),
        [this](size_t row) {
            return edit_actions_available() && row < model_.fogs.size() &&
                !model_.fogs[row].edit_id.empty();
        },
        [this](size_t row) {
            request_element_inspector(model_.fogs[row].edit_id, "fog.change");
        },
        [this](size_t row) {
            request_element_delete(model_.fogs[row].edit_id, "fog.change");
        });
}

void App::render_legacy_fogs_window() {
    if (!window_visibility_.show_legacy_fogs_window) return;
    const ScopedTableWindow window(tr("frame.legacy_fogs") + "###LegacyFogs", window_visibility_.show_legacy_fogs_window, dock_right_id_, &focus_legacy_fogs_next_);
    if (!window.show_map_rows(has_model_)) return;
    ensure_table_cache();
    render_change_point_table(pending_edit_changes_,
        "legacyFogs", k_legacy_fog_columns,
        k_legacy_fog_distance_column, k_legacy_fog_file_path_column,
        table_cache_.legacy_fog_rows,
        table_cache_.legacy_fog_distance_width,
        table_cache_.legacy_fog_file_path_width,
        tr("column.file_name"), tr("menu.locate_on_plan"),
        tr("menu.locate_in_scene_preview"), tr("menu.open_in_explorer"),
        legacy_fog_list_scroll_row_, legacy_fog_list_highlight_row_,
        table_row_highlight_color(theme_color_),
        [this](size_t row) {
            return row < legacy_fog_marker_cache_.size() &&
                legacy_fog_marker_cache_[row].has_value();
        },
        [this](size_t row) { locate_marker_row_on_plan(Canvas3DSceneMarkerListKind::LegacyFog, row); },
        can_locate_scene_preview_row(),
        [this](size_t row) {
            locate_scene_marker_row_in_scene_preview(
                Canvas3DSceneMarkerListKind::LegacyFog, row);
        },
        tr("dialog.element_properties"), tr("button.delete"),
        [this](size_t row) {
            return edit_actions_available() && row < model_.legacy_fogs.size() &&
                !model_.legacy_fogs[row].edit_id.empty();
        },
        [this](size_t row) {
            request_element_inspector(model_.legacy_fogs[row].edit_id, "legacyFog.change");
        },
        [this](size_t row) {
            request_element_delete(model_.legacy_fogs[row].edit_id, "legacyFog.change");
        });
}

void App::sync_lighting_edit_state() {
    const auto bind = [this](LightingStatementEditState& state,
                             const std::vector<TableRow>& rows,
                             const char* row_kind,
                             std::initializer_list<const char*> field_keys) {
        if (rows.size() != 1 || rows.front().edit_id.empty()) {
            state = LightingStatementEditState{};
            return;
        }

        const TableRow& row = rows.front();
        const TableRow* original_row = &row;
        const auto original = original_edit_rows_.find(row.edit_id);
        if (original != original_edit_rows_.end() &&
            original->second.row_kind == row_kind) {
            original_row = &original->second.row;
        }

        bool rebuild = state.edit_id != row.edit_id || state.row_kind != row_kind ||
            state.fields.size() != field_keys.size();
        if (!rebuild) {
            size_t index = 0;
            for (const char* key : field_keys) {
                if (state.fields[index].original_value != table_cell(*original_row, key)) {
                    rebuild = true;
                    break;
                }
                ++index;
            }
        }
        if (!rebuild) return;

        LightingStatementEditState next;
        next.edit_id = row.edit_id;
        next.row_kind = row_kind;
        const EditSourceFileInfo* source_file =
            find_model_source_file(model_, row.source.file_path);
        next.expected_source_hash = expected_source_hash_for_edit_target(
            model_, pending_edit_changes_, row.edit_id,
            source_file ? source_file->source_hash : std::string{},
            row.source.file_path);
        for (const char* key : field_keys) {
            MapElementEditFieldState field;
            field.key = key;
            field.backend_key = key;
            field.target_edit_id = row.edit_id;
            field.expected_source_hash = next.expected_source_hash;
            field.label = key;
            field.original_value = table_cell(*original_row, key);
            field.numeric_constraint = MapElementNumericConstraint::Finite;
            field.required = true;
            set_edit_field_buffer(field, table_cell(row, key));
            next.fields.push_back(std::move(field));
        }
        state = std::move(next);
    };

    bind(lighting_edit_.ambient, model_.light_ambient, "light.ambient",
         {"red", "green", "blue"});
    bind(lighting_edit_.diffuse, model_.light_diffuse, "light.diffuse",
         {"red", "green", "blue"});
    bind(lighting_edit_.direction, model_.light_direction, "light.direction",
         {"pitch", "yaw"});
}

bool App::apply_lighting_changes(const std::string& target) {
    if (!edit_actions_available()) return false;
    sync_lighting_edit_state();

    std::map<std::string, MapElementPendingChange> candidate = pending_edit_changes_;
    const auto apply_statement = [this, &candidate, &target](LightingStatementEditState& state) {
        if (state.edit_id.empty() || state.row_kind.empty()) return true;
        if (!target.empty() && state.edit_id != target) return true;

        MapElementPendingChange update;
        update.change_id = "change-" + state.edit_id;
        update.edit_id = state.edit_id;
        update.row_kind = state.row_kind;
        update.operation = "update";
        update.expected_source_hash = expected_source_hash_for_edit_target(
            model_, pending_edit_changes_, state.edit_id, state.expected_source_hash, {});

        for (MapElementEditFieldState& field : state.fields) {
            auto value = validated_edit_form_value(field, state.row_kind, false);
            if (!value) return false;
            if (*value != field.original_value) {
                update.field_changes[field.backend_key.empty() ? field.key : field.backend_key] = std::move(*value);
            }
        }

        const auto existing = pending_edit_changes_.find(state.edit_id);
        if (existing != pending_edit_changes_.end() &&
            existing->second.operation == "insert") {
            if (!update.field_changes.empty()) {
                MapElementPendingChange merged = existing->second;
                for (const auto& field : update.field_changes) {
                    merged.field_changes[field.first] = field.second;
                }
                candidate[state.edit_id] = std::move(merged);
            }
            return true;
        }

        candidate.erase(state.edit_id);
        if (!update.field_changes.empty()) {
            candidate[state.edit_id] = std::move(update);
        }
        return true;
    };

    if (!apply_statement(lighting_edit_.ambient) ||
        !apply_statement(lighting_edit_.diffuse) ||
        !apply_statement(lighting_edit_.direction)) {
        if (live_map_edits_) failed_map_edit_origins_.insert("light:" + target);
        return false;
    }
    return apply_edit_ledger_to_preview(candidate, std::nullopt, false, "light:" + target, false,
        [this, revision = lighting_edit_version_, target](bool applied) {
        if (!applied || revision != lighting_edit_version_) return;
        for (auto* form : {&lighting_edit_.ambient, &lighting_edit_.diffuse, &lighting_edit_.direction}) {
            if (target.empty() || form->edit_id == target) *form = {};
        }
    });
}

void App::render_lighting_window() {
    if (!window_visibility_.show_lighting_window) return;
    if (dock_right_id_) ImGui::SetNextWindowDockID(dock_right_id_, ImGuiCond_FirstUseEver);
    std::string title = tr("frame.lighting") + "###Lighting";
    if (!ImGui::Begin(title.c_str(), &window_visibility_.show_lighting_window)) {
        ImGui::End();
        return;
    }
    if (!has_model_) {
        ImGui::TextDisabled("-");
        ImGui::End();
        return;
    }

    sync_lighting_edit_state();

    static constexpr std::array<const char*, 3> k_color_parameter_labels = {
        "red", "green", "blue",
    };
    static constexpr std::array<const char*, 2> k_direction_parameter_labels = {
        "pitch", "yaw",
    };
    const auto render_group = [this](const char* statement, const char* template_id,
                                     const auto& parameter_labels,
                                     const std::vector<TableRow>& rows,
                                     LightingStatementEditState& state) {
        const TableRow* row = rows.size() == 1 ? &rows.front() : nullptr;
        const bool editable_row = row && !row->edit_id.empty() &&
            state.edit_id == row->edit_id && state.fields.size() == parameter_labels.size();

        ImGui::PushID(statement);
        ImGui::TextUnformatted(statement);
        ImGui::SameLine();
        ImGui::BeginDisabled(!edit_actions_available() || !row || row->edit_id.empty());
        if (ImGui::SmallButton(tr("button.delete").c_str())) {
            request_element_delete(row->edit_id, template_id);
        }
        ImGui::EndDisabled();

        for (size_t index = 0; index < parameter_labels.size(); ++index) {
            ImGui::PushID(static_cast<int>(index));
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(parameter_labels[index]);
            ImGui::SameLine();
            if (editable_row) {
                MapElementEditFieldState& field = state.fields[index];
                const bool changed = edit_field_buffer_text(field) != field.original_value;
                if (changed) {
                    ImGui::PushStyleColor(
                        ImGuiCol_FrameBg, ImVec4(0.28f, 0.23f, 0.08f, 1.0f));
                }
                ImGui::BeginDisabled(!edit_actions_available());
                if (render_map_element_field_control(
                    field, std::max(160.0f, ImGui::GetContentRegionAvail().x))) {
                    ++lighting_edit_version_;
                }
                if (ImGui::IsItemActive()) hot_edit_input_active_ = true;
                ImGui::EndDisabled();
                if (ImGui::IsItemDeactivatedAfterEdit()) {
                    schedule_hot_edit("light:" + state.edit_id,
                        [this, id = state.edit_id] { apply_lighting_changes(id); });
                }
                if (changed) ImGui::PopStyleColor();
            } else {
                std::string value = row ? table_cell(*row, parameter_labels[index]) : std::string{};
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::BeginDisabled();
                ImGui::InputText("##value", &value);
                ImGui::EndDisabled();
            }
            ImGui::PopID();
        }

        if (!row) {
            ImGui::TextDisabled("%s", tr("label.light_statement_missing").c_str());
            ImGui::BeginDisabled(!edit_actions_available());
            if (ImGui::Button(tr("button.new").c_str())) {
                open_new_element_wizard_for_template(template_id);
            }
            ImGui::EndDisabled();
        }
        ImGui::PopID();
    };

    render_group("Light.Ambient", "light.ambient", k_color_parameter_labels,
                 model_.light_ambient, lighting_edit_.ambient);
    ImGui::Separator();
    render_group("Light.Diffuse", "light.diffuse", k_color_parameter_labels,
                 model_.light_diffuse, lighting_edit_.diffuse);
    ImGui::Separator();
    render_group("Light.Direction", "light.direction", k_direction_parameter_labels,
                 model_.light_direction, lighting_edit_.direction);
    ImGui::End();
}

void App::render_draw_distances_window() {
    if (!window_visibility_.show_draw_distances_window) return;
    const ScopedTableWindow window(tr("frame.draw_distances") + "###DrawDistances", window_visibility_.show_draw_distances_window, dock_right_id_, &focus_draw_distances_next_);
    if (!window.show_map_rows(has_model_)) return;
    ensure_table_cache();
    render_change_point_table(pending_edit_changes_,
        "draw_distances", k_draw_distance_columns,
        k_draw_distance_distance_column, k_draw_distance_file_path_column,
        table_cache_.draw_distance_rows,
        table_cache_.draw_distance_distance_width,
        table_cache_.draw_distance_file_path_width,
        tr("column.file_name"),
        tr("menu.locate_on_plan"),
        tr("menu.locate_in_scene_preview"),
        tr("menu.open_in_explorer"),
        draw_distance_list_scroll_row_,
        draw_distance_list_highlight_row_,
        table_row_highlight_color(theme_color_),
        [this](size_t marker_index) {
            return marker_index < draw_distance_marker_cache_.size() &&
                draw_distance_marker_cache_[marker_index].has_value();
        },
        [this](size_t marker_index) { locate_marker_row_on_plan(Canvas3DSceneMarkerListKind::DrawDistance, marker_index); },
        can_locate_scene_preview_row(),
        [this](size_t marker_index) {
            locate_scene_marker_row_in_scene_preview(
                Canvas3DSceneMarkerListKind::DrawDistance, marker_index);
        },
        tr("dialog.element_properties"), tr("button.delete"),
        [this](size_t row) {
            return edit_actions_available() && row < model_.draw_distances.size() &&
                !model_.draw_distances[row].edit_id.empty();
        },
        [this](size_t row) {
            request_element_inspector(model_.draw_distances[row].edit_id, "drawDistance.change");
        },
        [this](size_t row) {
            request_element_delete(model_.draw_distances[row].edit_id, "drawDistance.change");
        });
}

void App::render_speed_limits_window() {
    if (!window_visibility_.show_speed_limits_window) return;
    const ScopedTableWindow window(tr("frame.speed_limits") + "###SpeedLimits", window_visibility_.show_speed_limits_window, dock_right_id_, &focus_speed_limits_next_);
    if (!window.show_map_rows(has_model_)) return;
    ensure_table_cache();
    render_change_point_table(pending_edit_changes_,
        "speed_limits", k_speed_limit_columns,
        k_speed_limit_distance_column, k_speed_limit_file_path_column,
        table_cache_.speed_limit_rows,
        table_cache_.speed_limit_distance_width,
        table_cache_.speed_limit_file_path_width,
        tr("column.file_name"), tr("menu.locate_on_plan"),
        tr("menu.locate_in_scene_preview"), tr("menu.open_in_explorer"),
        speed_limit_list_scroll_row_, speed_limit_list_highlight_row_,
        table_row_highlight_color(theme_color_),
        [this](size_t row) {
            return row < speed_limit_marker_cache_.size() &&
                speed_limit_marker_cache_[row].has_value();
        },
        [this](size_t row) { locate_marker_row_on_plan(Canvas3DSceneMarkerListKind::SpeedLimit, row); },
        can_locate_scene_preview_row(),
        [this](size_t row) {
            locate_scene_marker_row_in_scene_preview(
                Canvas3DSceneMarkerListKind::SpeedLimit, row);
        },
        tr("dialog.element_properties"), tr("button.delete"),
        [this](size_t row) {
            return edit_actions_available() && row < model_.speed_limit_rows.size() &&
                !model_.speed_limit_rows[row].edit_id.empty();
        },
        [this](size_t row) {
            request_element_inspector(model_.speed_limit_rows[row].edit_id, "speedlimit");
        },
        [this](size_t row) {
            request_element_delete(model_.speed_limit_rows[row].edit_id, "speedlimit");
        });
}

