/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 * The GUI uses Dear ImGui and ImPlot; see THIRD_PARTY_NOTICES.md.
 */

#ifdef _MSC_VER
#pragma execution_character_set("utf-8")
#endif

#ifndef WINVER
#define WINVER 0x0600
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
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

namespace {

constexpr char k_distance_jump_arrow[] = u8"→";

std::string_view source_file_name(std::string_view source_path) noexcept {
    const size_t separator = source_path.find_last_of("\\/");
    return separator == std::string_view::npos ? source_path : source_path.substr(separator + 1);
}

bool ends_with_cpp(std::string_view text) noexcept {
    constexpr std::string_view suffix = ".cpp";
    return text.size() >= suffix.size() && text.substr(text.size() - suffix.size()) == suffix;
}

std::string format_console_log(std::string_view source_path, LogSeverity severity,
                               std::string text) {
    std::string_view source_name = source_file_name(source_path);
    if (source_name.empty()) source_name = "unknown";

    const size_t closing_bracket = text.find(']');
    if (closing_bracket == std::string::npos) {
        const char* severity_prefix = severity == LogSeverity::Warning ? "[WARN]"
            : severity == LogSeverity::Error ? "[ERROR]" : "[INFO]";
        std::string formatted(severity_prefix);
        formatted.reserve(formatted.size() + source_name.size() + 2 + text.size());
        formatted.append(source_name.data(), source_name.size());
        formatted.append(": ");
        formatted.append(text);
        return formatted;
    }

    size_t payload_begin = closing_bracket + 1;
    while (payload_begin < text.size() &&
           (text[payload_begin] == ' ' || text[payload_begin] == '\t')) {
        ++payload_begin;
    }
    const size_t colon = text.find(':', payload_begin);
    const size_t whitespace = text.find_first_of(" \t\r\n", payload_begin);
    if (colon != std::string::npos &&
        (whitespace == std::string::npos || colon < whitespace) &&
        ends_with_cpp(std::string_view(text).substr(payload_begin, colon - payload_begin))) {
        payload_begin = colon + 1;
        while (payload_begin < text.size() &&
               (text[payload_begin] == ' ' || text[payload_begin] == '\t')) {
            ++payload_begin;
        }
    }

    std::string formatted;
    formatted.reserve(closing_bracket + 1 + source_name.size() + 2 + text.size() - payload_begin);
    formatted.append(text.data(), closing_bracket + 1);
    formatted.append(source_name.data(), source_name.size());
    formatted.append(": ");
    formatted.append(text.data() + payload_begin, text.size() - payload_begin);
    return formatted;
}

} // namespace

void App::add_log_at(std::string_view source_path, std::string text) {
    const LogSeverity severity = classify_log_severity(text);
    add_log_at(source_path, severity, std::move(text));
}

void App::add_log_at(std::string_view source_path, LogSeverity severity, std::string text) {
    append_log(severity, format_console_log(source_path, severity, std::move(text)));
}

void App::add_forwarded_log(std::string text) {
    const LogSeverity severity = classify_log_severity(text);
    append_log(severity, std::move(text));
}

void App::append_log(LogSeverity severity, std::string text) {
    {
        std::lock_guard<std::mutex> lock(log_mutex_);
        if (logs_.size() >= k_max_console_log_lines) {
            const LogSeverity dropped = logs_.front().severity;
            logs_.pop_front();
            if (dropped == LogSeverity::Error) {
                error_count_.fetch_sub(1, std::memory_order_relaxed);
            }
            if (dropped == LogSeverity::Warning) {
                warn_count_.fetch_sub(1, std::memory_order_relaxed);
            }
        }
        logs_.push_back({std::move(text), severity});
        if (severity == LogSeverity::Error) {
            error_count_.fetch_add(1, std::memory_order_relaxed);
        }
        if (severity == LogSeverity::Warning) {
            warn_count_.fetch_add(1, std::memory_order_relaxed);
        }
        ++log_revision_;
    }
    wake_main_window();
}

void App::refresh_diagnostics_snapshot() {
    std::lock_guard<std::mutex> lock(log_mutex_);
    if (diagnostics_snapshot_revision_ == log_revision_) return;
    std::vector<LogLine> next_snapshot;
    next_snapshot.reserve(static_cast<size_t>(
        std::max(0, error_count_.load(std::memory_order_relaxed)) +
        std::max(0, warn_count_.load(std::memory_order_relaxed))));
    for (const LogLine& line : logs_) {
        if (line.severity != LogSeverity::Info) next_snapshot.push_back(line);
    }
    diagnostics_snapshot_.swap(next_snapshot);
    diagnostics_snapshot_revision_ = log_revision_;
}

void App::set_program_status(const char* key, std::string_view elapsed_seconds) {
    program_status_key_ = key;
    program_status_elapsed_suffix_.clear();
    if (elapsed_seconds.empty()) return;

    program_status_elapsed_suffix_ = " (";
    program_status_elapsed_suffix_.append(elapsed_seconds);
    program_status_elapsed_suffix_ += "s)";
}

namespace {

bool write_csv_matrix(std::ostream& out, const Matrix& matrix, const char* header) {
    out << "#" << header << "\n";
    for (size_t r = 0; r < matrix.rows; ++r) {
        for (size_t c = 0; c < matrix.cols; ++c) {
            if (c) out << ",";
            out << std::fixed << std::setprecision(6) << matrix.at(r, c);
        }
        out << "\n";
    }
    out.flush();
    return static_cast<bool>(out);
}

} // namespace

bool App::export_csv_to_directory(const std::filesystem::path& dir, std::string& error) const {
    error.clear();
    std::string base = narrow_path(dir.filename());
    if (base.empty()) base = "kobushi";

    struct Output {
        std::filesystem::path path;
        const Matrix* matrix;
        const char* header;
        std::string owner;
    };
    std::vector<Output> outputs;
    outputs.reserve(model_.other_tracks.size() + 1);
    outputs.push_back({dir / utf8_to_wide(base + "_owntrack.csv"), &model_.own,
        "distance,x,y,z,direction,radius,gradient,interpolate_func,cant,center,gauge", "own track"});
    for (const auto& t : model_.other_tracks) {
        outputs.push_back({dir / utf8_to_wide(base + "_" + sanitize_filename(t.key) + ".csv"),
            &t.points, "distance,x,y,z,interpolate_func,cant,center,gauge", "other track '" + t.key + "'"});
    }
    // Compare Windows filenames before opening any target, including the own
    // track output. Sanitization and case folding may merge distinct keys.
    const auto filename_less = [](const std::wstring& left, const std::wstring& right) {
        return CompareStringOrdinal(left.c_str(), -1, right.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    };
    std::map<std::wstring, const Output*, decltype(filename_less)> names(filename_less);
    for (const Output& output : outputs) {
        const auto inserted = names.emplace(output.path.filename().wstring(), &output);
        if (!inserted.second) {
            error = "CSV output filename conflict between " + inserted.first->second->owner +
                " and " + output.owner + ": " + wide_to_utf8(output.path.wstring());
            return false;
        }
    }
    for (const Output& output : outputs) {
        std::ofstream out(output.path, std::ios::binary);
        if (!out) {
            error = "Failed to open CSV output: " + wide_to_utf8(output.path.wstring());
            return false;
        }
        const bool written = write_csv_matrix(out, *output.matrix, output.header);
        out.close();
        if (!written || !out) {
            error = "Failed to write CSV output: " + wide_to_utf8(output.path.wstring());
            return false;
        }
    }
    return true;
}

#ifndef NDEBUG
bool App::debug_csv_write_failure_contract() {
    class FailingBuffer : public std::streambuf {
    public:
        explicit FailingBuffer(bool fail_on_flush) : fail_on_flush_(fail_on_flush) {}
    private:
        bool fail_on_flush_;
        std::streamsize xsputn(const char*, std::streamsize count) override {
            return fail_on_flush_ ? count : 0;
        }
        int_type overflow(int_type value) override {
            return fail_on_flush_ ? traits_type::not_eof(value) : traits_type::eof();
        }
        int sync() override { return -1; }
    };
    for (bool fail_on_flush : {false, true}) {
        FailingBuffer buffer(fail_on_flush);
        std::ostream out(&buffer);
        if (write_csv_matrix(out, Matrix{{1.0}, 1, 1}, "distance")) return false;
    }
    return true;
}
#endif

void App::export_csv() {
    if (!has_model_) return;
    std::string folder = choose_folder_dialog();
    if (folder.empty()) return;
    std::string error;
    if (!export_csv_to_directory(std::filesystem::path(utf8_to_wide(folder)), error)) {
        KME_ADD_LOG(LogSeverity::Error, error);
        return;
    }
    KME_ADD_LOG("CSV exported: " + folder);
}

void App::setup_initial_dockspace(ImGuiID dockspace_id) {
    if (initial_dockspace_done_) return;
    initial_dockspace_done_ = true;
    if (has_saved_layout_) return;

    ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::DockBuilderRemoveNode(dockspace_id);
    ImGui::DockBuilderAddNode(dockspace_id, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspace_id, viewport->Size);

    ImGuiID dock_main = dockspace_id;
    ImGuiID dock_right = ImGui::DockBuilderSplitNode(dock_main, ImGuiDir_Right, 0.23f, nullptr, &dock_main);
    ImGuiID dock_console = ImGui::DockBuilderSplitNode(dock_right, ImGuiDir_Down, 0.32f, nullptr, &dock_right);
    dock_main_id_ = dock_main;
    dock_right_id_ = dock_right;
    ImGui::DockBuilderDockWindow("OtherTracks", dock_right);
    ImGui::DockBuilderDockWindow("CreatorMessages", dock_right);
    ImGui::DockBuilderDockWindow("StationList", dock_right);
    ImGui::DockBuilderDockWindow("Structures", dock_right);
    ImGui::DockBuilderDockWindow("StructuresPutBetween", dock_right);
    ImGui::DockBuilderDockWindow("StructureModels", dock_right);
    ImGui::DockBuilderDockWindow("OtherTrains", dock_right);
    ImGui::DockBuilderDockWindow("SoundList", dock_right);
    ImGui::DockBuilderDockWindow("Sound3DList", dock_right);
    ImGui::DockBuilderDockWindow("Repeaters", dock_right);
    ImGui::DockBuilderDockWindow("SignalAspects", dock_right);
    ImGui::DockBuilderDockWindow("Signals", dock_right);
    ImGui::DockBuilderDockWindow("Sections", dock_right);
    ImGui::DockBuilderDockWindow("Variables", dock_right);
    ImGui::DockBuilderDockWindow("ScenarioFile", dock_right);
    ImGui::DockBuilderDockWindow("Beacons", dock_right);
    ImGui::DockBuilderDockWindow("Irregularities", dock_right);
    ImGui::DockBuilderDockWindow("MapSounds", dock_right);
    ImGui::DockBuilderDockWindow("MapSound3D", dock_right);
    ImGui::DockBuilderDockWindow("RollingNoises", dock_right);
    ImGui::DockBuilderDockWindow("FlangeNoises", dock_right);
    ImGui::DockBuilderDockWindow("JointNoises", dock_right);
    ImGui::DockBuilderDockWindow("Backgrounds", dock_right);
    ImGui::DockBuilderDockWindow("Adhesions", dock_right);
    ImGui::DockBuilderDockWindow("CabIlluminance", dock_right);
    ImGui::DockBuilderDockWindow("Fogs", dock_right);
    ImGui::DockBuilderDockWindow("LegacyFogs", dock_right);
    ImGui::DockBuilderDockWindow("Lighting", dock_right);
    ImGui::DockBuilderDockWindow("DrawDistances", dock_right);
    ImGui::DockBuilderDockWindow("Console", dock_console);
    ImGui::DockBuilderDockWindow("FileStructureDiagram", dock_main);
    ImGui::DockBuilderDockWindow("TextPreview", dock_main);
    ImGui::DockBuilderDockWindow("ModelPreview3D", dock_main);
    ImGui::DockBuilderDockWindow("ScenePreview3D", dock_main);
    ImGui::DockBuilderDockWindow("Plots", dock_main);
    if (ImGuiDockNode* main_node = ImGui::DockBuilderGetNode(dock_main)) {
        main_node->SelectedTabId = ImHashStr("Plots");
    }
    focus_plots_next_ = true;
    ImGui::DockBuilderFinish(dockspace_id);
}

const auto& App::window_visibility_bindings() {
    static constexpr std::array bindings{
        std::pair{&WindowVisibilitySettings::show_othertracks_window, &App::show_othertracks_window_},
        std::pair{&WindowVisibilitySettings::show_station_list_window, &App::show_station_list_window_},
        std::pair{&WindowVisibilitySettings::show_structures_window, &App::show_structures_window_},
        std::pair{&WindowVisibilitySettings::show_structures_between_window, &App::show_structures_between_window_},
        std::pair{&WindowVisibilitySettings::show_structure_models_window, &App::show_structure_models_window_},
        std::pair{&WindowVisibilitySettings::show_other_trains_window, &App::show_other_trains_window_},
        std::pair{&WindowVisibilitySettings::show_sound_list_window, &App::show_sound_list_window_},
        std::pair{&WindowVisibilitySettings::show_sound_3d_list_window, &App::show_sound_3d_list_window_},
        std::pair{&WindowVisibilitySettings::show_repeaters_window, &App::show_repeaters_window_},
        std::pair{&WindowVisibilitySettings::show_signal_aspects_window, &App::show_signal_aspects_window_},
        std::pair{&WindowVisibilitySettings::show_signals_window, &App::show_signals_window_},
        std::pair{&WindowVisibilitySettings::show_sections_window, &App::show_sections_window_},
        std::pair{&WindowVisibilitySettings::show_variables_window, &App::show_variables_window_},
        std::pair{&WindowVisibilitySettings::show_creator_messages_window, &App::show_creator_messages_window_},
        std::pair{&WindowVisibilitySettings::show_beacons_window, &App::show_beacons_window_},
        std::pair{&WindowVisibilitySettings::show_irregularities_window, &App::show_irregularities_window_},
        std::pair{&WindowVisibilitySettings::show_map_sounds_window, &App::show_map_sounds_window_},
        std::pair{&WindowVisibilitySettings::show_map_sound_3d_window, &App::show_map_sound_3d_window_},
        std::pair{&WindowVisibilitySettings::show_rolling_noises_window, &App::show_rolling_noises_window_},
        std::pair{&WindowVisibilitySettings::show_flange_noises_window, &App::show_flange_noises_window_},
        std::pair{&WindowVisibilitySettings::show_joint_noises_window, &App::show_joint_noises_window_},
        std::pair{&WindowVisibilitySettings::show_backgrounds_window, &App::show_backgrounds_window_},
        std::pair{&WindowVisibilitySettings::show_adhesions_window, &App::show_adhesions_window_},
        std::pair{&WindowVisibilitySettings::show_cab_illuminance_window, &App::show_cab_illuminance_window_},
        std::pair{&WindowVisibilitySettings::show_fogs_window, &App::show_fogs_window_},
        std::pair{&WindowVisibilitySettings::show_legacy_fogs_window, &App::show_legacy_fogs_window_},
        std::pair{&WindowVisibilitySettings::show_lighting_window, &App::show_lighting_window_},
        std::pair{&WindowVisibilitySettings::show_draw_distances_window, &App::show_draw_distances_window_},
        std::pair{&WindowVisibilitySettings::show_speed_limits_window, &App::show_speed_limits_window_},
        std::pair{&WindowVisibilitySettings::show_file_structure_window, &App::show_file_structure_window_},
        std::pair{&WindowVisibilitySettings::show_console_window, &App::show_console_window_},
        std::pair{&WindowVisibilitySettings::show_plots_window, &App::show_plots_window_},
        std::pair{&WindowVisibilitySettings::show_model_preview_window, &App::show_model_preview_window_},
        std::pair{&WindowVisibilitySettings::show_scene_preview_window, &App::show_scene_preview_window_},
    };
    return bindings;
}

WindowVisibilitySettings App::current_window_visibility() const {
    WindowVisibilitySettings visibility;
    for (const auto& [stored, live] : window_visibility_bindings()) visibility.*stored = this->*live;
    return visibility;
}

void App::apply_window_visibility_settings(const WindowVisibilitySettings& visibility) {
    for (const auto& [stored, live] : window_visibility_bindings()) this->*live = visibility.*stored;
}

const auto& App::view_2d_bindings() {
    static constexpr std::array bindings{
        std::pair{&View2DSettings::show_stations, &App::show_stations_},
        std::pair{&View2DSettings::show_station_names, &App::show_station_names_},
        std::pair{&View2DSettings::show_station_mileage, &App::show_station_mileage_},
        std::pair{&View2DSettings::show_gradient_pos, &App::show_gradient_pos_},
        std::pair{&View2DSettings::show_gradient_values, &App::show_gradient_values_},
        std::pair{&View2DSettings::show_curve_values, &App::show_curve_values_},
        std::pair{&View2DSettings::show_curve_gauge_markers, &App::show_curve_gauge_markers_},
        std::pair{&View2DSettings::show_curve_center_markers, &App::show_curve_center_markers_},
        std::pair{&View2DSettings::show_curve_function_markers, &App::show_curve_function_markers_},
        std::pair{&View2DSettings::show_profile_other, &App::show_profile_other_},
        std::pair{&View2DSettings::show_speedlimits, &App::show_speedlimits_},
        std::pair{&View2DSettings::show_section_markers, &App::show_section_markers_},
        std::pair{&View2DSettings::show_irregularity_markers, &App::show_irregularity_markers_},
        std::pair{&View2DSettings::show_beacon_markers, &App::show_beacon_markers_},
        std::pair{&View2DSettings::show_pretrain_markers, &App::show_pretrain_markers_},
        std::pair{&View2DSettings::show_map_sound_markers, &App::show_map_sound_markers_},
        std::pair{&View2DSettings::show_map_sound_3d_markers, &App::show_map_sound_3d_markers_},
        std::pair{&View2DSettings::show_rolling_noise_markers, &App::show_rolling_noise_markers_},
        std::pair{&View2DSettings::show_flange_noise_markers, &App::show_flange_noise_markers_},
        std::pair{&View2DSettings::show_joint_noise_markers, &App::show_joint_noise_markers_},
        std::pair{&View2DSettings::show_background_markers, &App::show_background_markers_},
        std::pair{&View2DSettings::show_adhesion_markers, &App::show_adhesion_markers_},
        std::pair{&View2DSettings::show_cab_illuminance_markers, &App::show_cab_illuminance_markers_},
        std::pair{&View2DSettings::show_fog_markers, &App::show_fog_markers_},
        std::pair{&View2DSettings::show_draw_distance_markers, &App::show_draw_distance_markers_},
        std::pair{&View2DSettings::show_profile_graph, &App::show_profile_graph_},
        std::pair{&View2DSettings::show_radius_graph, &App::show_radius_graph_},
        std::pair{&View2DSettings::show_background_image, &App::bg_show_},
    };
    return bindings;
}

View2DSettings App::current_view_2d_settings() const {
    View2DSettings view;
    for (const auto& [stored, live] : view_2d_bindings()) view.*stored = this->*live;
    const Mode navigation_mode = mode_ == Mode::Edit || mode_ == Mode::NewAtMileage
        ? previous_navigation_mode_ : mode_;
    view.mode = navigation_mode == Mode::Measure ? 1 : 0;
    view.grid_mode = grid_mode_ == GridMode::Movable ? 1 : (grid_mode_ == GridMode::None ? 2 : 0);
    return view;
}

void App::apply_view_2d_settings(const View2DSettings& settings) {
    for (const auto& [stored, live] : view_2d_bindings()) this->*live = settings.*stored;
    mode_ = normalize_view_2d_mode(settings.mode) == 1 ? Mode::Measure : Mode::Pan;
    switch (normalize_grid_mode(settings.grid_mode)) {
        case 1:
            grid_mode_ = GridMode::Movable;
            break;
        case 2:
            grid_mode_ = GridMode::None;
            break;
        default:
            grid_mode_ = GridMode::Fixed;
            break;
    }
}

const auto& App::view_3d_bindings() {
    static constexpr auto bindings = std::tuple{
        std::pair{&View3DSettings::show_scene_owntrack_markers, &App::show_scene_owntrack_markers_},
        std::pair{&View3DSettings::show_scene_current_position_on_plan, &App::show_scene_current_position_on_plan_},
        std::pair{&View3DSettings::scene_fog_enabled, &App::scene_fog_enabled_},
        std::pair{&View3DSettings::scene_map_draw_distance_enabled, &App::scene_map_draw_distance_enabled_},
        std::pair{&View3DSettings::scene_auto_load_on_map_open, &App::scene_auto_load_on_map_open_},
        std::pair{&View3DSettings::scene_draw_distance_m, &App::scene_draw_distance_m_},
        std::pair{&View3DSettings::scene_edit_component_size_percent, &App::scene_edit_component_size_percent_},
        std::pair{&View3DSettings::scene_camera_speed_percent, &App::scene_camera_speed_percent_},
        std::pair{&View3DSettings::scene_performance_warning_enabled, &App::scene_performance_warning_enabled_},
        std::pair{&View3DSettings::scene_instance_warning_threshold, &App::scene_instance_warning_threshold_},
        std::pair{&View3DSettings::scene_instance_critical_warning_threshold, &App::scene_instance_critical_warning_threshold_},
    };
    return bindings;
}

View3DSettings App::current_view_3d_settings() const {
    View3DSettings view;
    std::apply([&](const auto&... binding) {
        ((view.*binding.first = this->*binding.second), ...);
    }, view_3d_bindings());
    return view;
}

void App::apply_view_3d_settings(const View3DSettings& settings) {
    std::apply([&](const auto&... binding) {
        ((this->*binding.second = settings.*binding.first), ...);
    }, view_3d_bindings());
    scene_draw_distance_m_ = clamp_scene_draw_distance(scene_draw_distance_m_);
    scene_edit_component_size_percent_ =
        clamp_scene_edit_component_size_percent(scene_edit_component_size_percent_);
    scene_camera_speed_percent_ = std::clamp(scene_camera_speed_percent_,
        k_min_scene_camera_speed_percent, k_max_scene_camera_speed_percent);
    normalize_scene_instance_warning_thresholds(
        scene_instance_warning_threshold_, scene_instance_critical_warning_threshold_);
    apply_scene_draw_distance_to_canvas(scene_draw_distance_m_);
    apply_scene_edit_component_size_to_canvas(scene_edit_component_size_percent_);
    apply_scene_fog_effect_to_canvas(scene_fog_enabled_);
    apply_scene_map_draw_distance_to_canvas(scene_map_draw_distance_enabled_);
    apply_scene_camera_speed_to_canvas(scene_camera_speed_percent_);
    apply_scene_performance_warning_to_canvas(
        scene_performance_warning_enabled_,
        scene_instance_warning_threshold_,
        scene_instance_critical_warning_threshold_);
}

void App::apply_scene_draw_distance_to_canvas(int distance_m) {
    if (scene_preview_canvas_) {
        scene_preview_canvas_->set_scene_window(k_scene_window_back_distance_m,
                                                static_cast<double>(clamp_scene_draw_distance(distance_m)));
    }
}

void App::apply_scene_edit_component_size_to_canvas(int size_percent) {
    if (scene_preview_canvas_) {
        scene_preview_canvas_->set_scene_edit_component_scale(
            static_cast<float>(clamp_scene_edit_component_size_percent(size_percent)) / 100.0f);
    }
}

void App::apply_scene_fog_effect_to_canvas(bool enabled) {
    if (scene_preview_canvas_) scene_preview_canvas_->set_scene_fog_enabled(enabled);
}

void App::apply_scene_map_draw_distance_to_canvas(bool enabled) {
    if (scene_preview_canvas_) scene_preview_canvas_->set_scene_map_draw_distance_enabled(enabled);
}

void App::apply_scene_camera_speed_to_canvas(int percent) {
    if (scene_preview_canvas_) scene_preview_canvas_->set_scene_camera_speed_percent(percent);
}

void App::apply_scene_performance_warning_to_canvas(bool enabled,
                                                    int warning_threshold,
                                                    int critical_warning_threshold) {
    normalize_scene_instance_warning_thresholds(warning_threshold, critical_warning_threshold);
    if (scene_preview_canvas_) {
        scene_preview_canvas_->set_scene_performance_warning(
            enabled,
            static_cast<size_t>(warning_threshold),
            static_cast<size_t>(critical_warning_threshold));
    }
}

void App::sync_scene_settings_dialog_state_from_current() {
    pending_scene_draw_distance_m_ = scene_draw_distance_m_;
    scene_draw_distance_before_dialog_m_ = scene_draw_distance_m_;
    pending_scene_edit_component_size_percent_ = scene_edit_component_size_percent_;
    scene_edit_component_size_before_dialog_percent_ = scene_edit_component_size_percent_;
    pending_scene_camera_speed_percent_ = scene_camera_speed_percent_;
    scene_camera_speed_percent_before_dialog_ = scene_camera_speed_percent_;
    pending_scene_fog_enabled_ = scene_fog_enabled_;
    scene_fog_enabled_before_dialog_ = scene_fog_enabled_;
    pending_scene_map_draw_distance_enabled_ = scene_map_draw_distance_enabled_;
    scene_map_draw_distance_enabled_before_dialog_ = scene_map_draw_distance_enabled_;
    pending_scene_auto_load_on_map_open_ = scene_auto_load_on_map_open_;
    scene_auto_load_on_map_open_before_dialog_ = scene_auto_load_on_map_open_;
    pending_scene_performance_warning_enabled_ = scene_performance_warning_enabled_;
    scene_performance_warning_enabled_before_dialog_ = scene_performance_warning_enabled_;
    pending_scene_instance_warning_threshold_ = scene_instance_warning_threshold_;
    scene_instance_warning_threshold_before_dialog_ = scene_instance_warning_threshold_;
    pending_scene_instance_critical_warning_threshold_ =
        scene_instance_critical_warning_threshold_;
    scene_instance_critical_warning_threshold_before_dialog_ =
        scene_instance_critical_warning_threshold_;
}

bool App::scene_settings_preview_differs_from_dialog_baseline() const {
    return pending_scene_draw_distance_m_ != scene_draw_distance_before_dialog_m_ ||
        pending_scene_edit_component_size_percent_ !=
            scene_edit_component_size_before_dialog_percent_ ||
        pending_scene_camera_speed_percent_ != scene_camera_speed_percent_before_dialog_ ||
        pending_scene_fog_enabled_ != scene_fog_enabled_before_dialog_ ||
        pending_scene_map_draw_distance_enabled_ !=
            scene_map_draw_distance_enabled_before_dialog_ ||
        pending_scene_auto_load_on_map_open_ !=
            scene_auto_load_on_map_open_before_dialog_ ||
        pending_scene_performance_warning_enabled_ !=
            scene_performance_warning_enabled_before_dialog_ ||
        pending_scene_instance_warning_threshold_ !=
            scene_instance_warning_threshold_before_dialog_ ||
        pending_scene_instance_critical_warning_threshold_ !=
            scene_instance_critical_warning_threshold_before_dialog_;
}

void App::restore_scene_settings_preview() {
    pending_scene_draw_distance_m_ = scene_draw_distance_before_dialog_m_;
    pending_scene_edit_component_size_percent_ =
        scene_edit_component_size_before_dialog_percent_;
    pending_scene_camera_speed_percent_ = scene_camera_speed_percent_before_dialog_;
    pending_scene_fog_enabled_ = scene_fog_enabled_before_dialog_;
    pending_scene_map_draw_distance_enabled_ =
        scene_map_draw_distance_enabled_before_dialog_;
    pending_scene_auto_load_on_map_open_ = scene_auto_load_on_map_open_before_dialog_;
    pending_scene_performance_warning_enabled_ =
        scene_performance_warning_enabled_before_dialog_;
    pending_scene_instance_warning_threshold_ =
        scene_instance_warning_threshold_before_dialog_;
    pending_scene_instance_critical_warning_threshold_ =
        scene_instance_critical_warning_threshold_before_dialog_;
    apply_scene_draw_distance_to_canvas(scene_draw_distance_m_);
    apply_scene_edit_component_size_to_canvas(scene_edit_component_size_percent_);
    apply_scene_camera_speed_to_canvas(scene_camera_speed_percent_);
    apply_scene_fog_effect_to_canvas(scene_fog_enabled_);
    apply_scene_map_draw_distance_to_canvas(scene_map_draw_distance_enabled_);
    apply_scene_performance_warning_to_canvas(
        scene_performance_warning_enabled_,
        scene_instance_warning_threshold_,
        scene_instance_critical_warning_threshold_);
}

void App::capture_runtime_settings() {
    settings_.window_visibility = current_window_visibility();
    settings_.view_2d = current_view_2d_settings();
    settings_.view_3d = current_view_3d_settings();
}

bool App::persist_user_settings() {
    capture_runtime_settings();
    return write_runtime_settings();
}

bool App::write_runtime_settings() {
    if (!save_user_settings(settings_)) {
        if (!settings_save_pending_) KME_ADD_LOG(LogSeverity::Warning, "[WARN]Failed to save settings; retrying.");
        settings_save_pending_ = true;
        settings_save_retry_at_ = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        return false;
    }
    last_saved_window_visibility_ = settings_.window_visibility;
    last_saved_view_2d_settings_ = settings_.view_2d;
    last_saved_view_3d_settings_ = settings_.view_3d;
    settings_save_pending_ = false;
    return true;
}

std::uint32_t App::idle_wait_timeout_ms() const {
    const bool layout_pending = ImGui::GetCurrentContext() && ImGui::GetIO().WantSaveIniSettings;
    const bool hot_edit_pending = hot_edit_submit_ && !hot_edit_input_active_ && !hot_edit_gesture_active_;
    if (!settings_save_pending_ && !layout_pending && !hot_edit_pending) return INFINITE;
    auto deadline = std::chrono::steady_clock::time_point::max();
    if (settings_save_pending_) deadline = settings_save_retry_at_;
    if (layout_pending) deadline = std::min(deadline, imgui_layout_save_retry_at_);
    if (hot_edit_pending) deadline = std::min(deadline, hot_edit_due_);
    const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(
        deadline - std::chrono::steady_clock::now()).count();
    return static_cast<std::uint32_t>(std::clamp<std::chrono::milliseconds::rep>(remaining, 0, 1000));
}

void App::service_pending_persistence(const std::filesystem::path& layout_path) {
    if (settings_save_pending_ && std::chrono::steady_clock::now() >= settings_save_retry_at_) {
        persist_user_settings();
    }
    if (!ImGui::GetCurrentContext()) return;
    ImGuiIO& io = ImGui::GetIO();
    const auto now = std::chrono::steady_clock::now();
    if (!io.WantSaveIniSettings || now < imgui_layout_save_retry_at_) return;
    if (save_imgui_layout(layout_path)) {
        io.WantSaveIniSettings = false;
        imgui_layout_save_retry_at_ = {};
    } else {
        if (imgui_layout_save_retry_at_ == std::chrono::steady_clock::time_point{}) {
            KME_ADD_LOG(LogSeverity::Warning, "Failed to save ImGui layout; retrying.");
        }
        imgui_layout_save_retry_at_ = now + std::chrono::seconds(1);
    }
}

void App::save_runtime_settings_if_changed() {
    capture_runtime_settings();
    const bool changed = settings_.window_visibility != last_saved_window_visibility_ ||
        settings_.view_2d != last_saved_view_2d_settings_ ||
        settings_.view_3d != last_saved_view_3d_settings_;
    if ((changed || settings_save_pending_) &&
        (!settings_save_pending_ || std::chrono::steady_clock::now() >= settings_save_retry_at_)) {
        write_runtime_settings();
    }
}

void App::render_menu() {
    if (!ImGui::BeginMainMenuBar()) return;
    const bool operation_pending = edit_ui_operation_pending();
    std::optional<RecentMapEntry> recent_document_to_open;
    if (ImGui::BeginMenu(tr("menu.file").c_str())) {
        if (ImGui::MenuItem(tr("menu.new_file").c_str(), nullptr, false,
                            !operation_pending)) {
            open_new_file_wizard();
        }
        if (ImGui::MenuItem(tr("menu.open").c_str(), "Ctrl+O", false,
                            !operation_pending)) {
            std::string p = open_map_dialog();
            if (!p.empty()) open_document(p, true);
        }
        if (ImGui::BeginMenu(tr("menu.recent_maps").c_str())) {
            if (recent_maps_.empty()) {
                ImGui::MenuItem(tr("menu.none").c_str(), nullptr, false, false);
            } else {
                for (size_t i = 0; i < recent_maps_.size(); ++i) {
                    const RecentMapEntry& entry = recent_maps_[i];
                    std::string label = display_name_from_path(entry.path) + "###recent_map_" + std::to_string(i);
                    if (ImGui::MenuItem(label.c_str(), nullptr, false,
                                        !operation_pending && !load_state_.running)) {
                        recent_document_to_open = entry;
                    }
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", entry.path.c_str());
                }
            }
            ImGui::Separator();
            if (ImGui::MenuItem(tr("menu.clear_recent_maps").c_str())) {
                recent_maps_.clear();
                save_history();
            }
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem(tr("menu.reload").c_str(), "F5", false,
                            !operation_pending && !load_state_.running &&
                            ((!scenario_source_path_.empty()) ||
                             (has_model_ && !file_path_.empty()) ||
                                          (model_preview_canvas_ && model_preview_canvas_->has_model())))) {
            reload_current_map_and_model_preview();
        }
        if (ImGui::MenuItem(tr("menu.export_csv").c_str(), nullptr, false, has_model_)) export_csv();
        if (ImGui::MenuItem(tr("menu.exit").c_str(), nullptr, false,
                            !operation_pending)) {
            request_exit();
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(tr("menu.options").c_str())) {
        if (ImGui::MenuItem(tr("menu.ui_settings").c_str())) {
            pending_font_size_ = font_size_;
            font_size_before_dialog_ = font_size_;
            pending_ui_component_size_ = ui_component_size_;
            ui_component_size_before_dialog_ = ui_component_size_;
            pending_theme_color_ = theme_color_;
            theme_color_before_dialog_ = theme_color_;
            popups_.ui_settings = true;
        }
        if (ImGui::BeginMenu(tr("menu.canvas_2d_settings").c_str())) {
            if (ImGui::MenuItem(tr("menu.canvas_element_sizes").c_str())) {
                pending_marker_size_percent_ = marker_size_percent_;
                marker_size_percent_before_dialog_ = marker_size_percent_;
                pending_canvas_line_widths_ = canvas_line_widths_;
                canvas_line_widths_before_dialog_ = canvas_line_widths_;
                popups_.canvas_element_sizes = true;
            }
            ImGui::Separator();
            if (ImGui::MenuItem(tr("menu.plotlimit").c_str(), nullptr, false, has_model_)) {
                plot_min_ = dmin_;
                plot_max_ = dmax_;
                popups_.range = true;
            }
            if (ImGui::MenuItem(tr("menu.controlpoints").c_str(), nullptr, false, has_model_)) {
                cp_start_ = model_.cp_arb[0];
                cp_end_ = model_.cp_arb[1];
                cp_interval_ = model_.cp_arb[2];
                popups_.control_points = true;
            }
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem(tr("menu.canvas_3d_settings").c_str())) {
            sync_scene_settings_dialog_state_from_current();
            popups_.canvas_3d_settings = true;
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(tr("menu.map_info").c_str())) {
        struct MapInfoMenuEntry {
            const char* label_key;
            bool App::*window_visible;
        };
        static constexpr std::array<MapInfoMenuEntry, 35> k_map_info_menu_entries = {{
            {"aux.station", nullptr},
            {"menu.map_info.station", &App::show_station_list_window_},
            {"aux.scenery", nullptr},
            {"menu.map_info.structures", &App::show_structures_window_},
            {"menu.map_info.structures_put_between", &App::show_structures_between_window_},
            {"menu.map_info.structure_models", &App::show_structure_models_window_},
            {"menu.map_info.repeaters", &App::show_repeaters_window_},
            {"menu.map_info.other_trains", &App::show_other_trains_window_},
            {"aux.track_geometry", nullptr},
            {"menu.map_info.othertracks", &App::show_othertracks_window_},
            {"menu.map_info.irregularities", &App::show_irregularities_window_},
            {"menu.map_info.adhesions", &App::show_adhesions_window_},
            {"aux.signal", nullptr},
            {"menu.map_info.signal_aspects", &App::show_signal_aspects_window_},
            {"menu.map_info.signals", &App::show_signals_window_},
            {"menu.map_info.sections", &App::show_sections_window_},
            {"menu.map_info.beacons", &App::show_beacons_window_},
            {"menu.map_info.speed_limits", &App::show_speed_limits_window_},
            {"aux.sound", nullptr},
            {"menu.map_info.sound_files", &App::show_sound_list_window_},
            {"menu.map_info.sound_3d_files", &App::show_sound_3d_list_window_},
            {"menu.map_info.map_sounds", &App::show_map_sounds_window_},
            {"menu.map_info.map_sound_3d", &App::show_map_sound_3d_window_},
            {"menu.map_info.rolling_noises", &App::show_rolling_noises_window_},
            {"menu.map_info.flange_noises", &App::show_flange_noises_window_},
            {"menu.map_info.joint_noises", &App::show_joint_noises_window_},
            {"aux.effects", nullptr},
            {"menu.map_info.backgrounds", &App::show_backgrounds_window_},
            {"menu.map_info.cab_illuminance", &App::show_cab_illuminance_window_},
            {"menu.map_info.fogs", &App::show_fogs_window_},
            {"menu.map_info.legacy_fogs", &App::show_legacy_fogs_window_},
            {"menu.map_info.lighting", &App::show_lighting_window_},
            {"menu.map_info.draw_distances", &App::show_draw_distances_window_},
            {"aux.other", nullptr},
            {"menu.map_info.variables", &App::show_variables_window_},
        }};
        bool has_category = false;
        for (const MapInfoMenuEntry& entry : k_map_info_menu_entries) {
            if (!entry.window_visible) {
                if (has_category) ImGui::Separator();
                ImGui::MenuItem(tr(entry.label_key).c_str(), nullptr, false, false);
                has_category = true;
                continue;
            }
            if (std::string_view(entry.label_key) == "menu.map_info.variables") {
                if (ImGui::MenuItem(tr("menu.map_info.scenario_file").c_str(), nullptr,
                                    show_scenario_file_window_,
                                    scenario_preview_.has_value())) {
                    show_scenario_file_window_ = true;
                    focus_scenario_file_next_ = true;
                }
            }
            bool& window_visible = this->*entry.window_visible;
            ImGui::MenuItem(tr(entry.label_key).c_str(), nullptr, &window_visible);
        }
        ImGui::EndMenu();
    }
    auto render_aux_info_menu_items = [&]() {
        ImGui::MenuItem(tr("aux.station").c_str(), nullptr, false, false);
        ImGui::MenuItem(tr("chk.station_pos").c_str(), nullptr, &show_stations_);
        ImGui::MenuItem(tr("chk.station_name").c_str(), nullptr, &show_station_names_);
        ImGui::MenuItem(tr("chk.station_mileage").c_str(), nullptr, &show_station_mileage_);
        ImGui::Separator();
        ImGui::MenuItem(tr("aux.track_geometry").c_str(), nullptr, false, false);
        ImGui::MenuItem(tr("chk.gradient_pos").c_str(), nullptr, &show_gradient_pos_);
        ImGui::MenuItem(tr("chk.gradient_val").c_str(), nullptr, &show_gradient_values_);
        ImGui::MenuItem(tr("chk.curve_val").c_str(), nullptr, &show_curve_values_);
        ImGui::MenuItem(tr("chk.curve_gauge_markers").c_str(), nullptr,
                        &show_curve_gauge_markers_);
        ImGui::MenuItem(tr("chk.curve_center_markers").c_str(), nullptr,
                        &show_curve_center_markers_);
        ImGui::MenuItem(tr("chk.curve_function_markers").c_str(), nullptr,
                        &show_curve_function_markers_);
        ImGui::MenuItem(tr("chk.irregularity_markers").c_str(), nullptr, &show_irregularity_markers_);
        ImGui::MenuItem(tr("chk.adhesion_markers").c_str(), nullptr, &show_adhesion_markers_);
        ImGui::Separator();
        ImGui::MenuItem(tr("aux.signal").c_str(), nullptr, false, false);
        ImGui::MenuItem(tr("chk.speedlimit").c_str(), nullptr, &show_speedlimits_);
        ImGui::MenuItem(tr("chk.section_markers").c_str(), nullptr,
                        &show_section_markers_);
        ImGui::MenuItem(tr("chk.beacon_markers").c_str(), nullptr, &show_beacon_markers_);
        ImGui::MenuItem(tr("chk.pretrain_markers").c_str(), nullptr, &show_pretrain_markers_);
        ImGui::Separator();
        ImGui::MenuItem(tr("aux.sound").c_str(), nullptr, false, false);
        ImGui::MenuItem(tr("chk.map_sound_markers").c_str(), nullptr, &show_map_sound_markers_);
        ImGui::MenuItem(tr("chk.map_sound_3d_markers").c_str(), nullptr, &show_map_sound_3d_markers_);
        ImGui::MenuItem(tr("chk.rolling_noise_markers").c_str(), nullptr, &show_rolling_noise_markers_);
        ImGui::MenuItem(tr("chk.flange_noise_markers").c_str(), nullptr, &show_flange_noise_markers_);
        ImGui::MenuItem(tr("chk.joint_noise_markers").c_str(), nullptr, &show_joint_noise_markers_);
        ImGui::Separator();
        ImGui::MenuItem(tr("aux.effects").c_str(), nullptr, false, false);
        ImGui::MenuItem(tr("chk.background_markers").c_str(), nullptr, &show_background_markers_);
        ImGui::MenuItem(tr("chk.cab_illuminance_markers").c_str(), nullptr, &show_cab_illuminance_markers_);
        ImGui::MenuItem(tr("chk.fog_markers").c_str(), nullptr, &show_fog_markers_);
        ImGui::MenuItem(tr("chk.draw_distance_markers").c_str(), nullptr, &show_draw_distance_markers_);
        ImGui::Separator();
        ImGui::MenuItem(tr("aux.scene_3d").c_str(), nullptr, false, false);
        if (ImGui::MenuItem(tr("chk.scene_owntrack_markers").c_str(), nullptr, &show_scene_owntrack_markers_)) {
            sync_scene_preview_track_visibility();
        }
        ImGui::MenuItem(tr("chk.scene_current_position_on_plan").c_str(), nullptr,
                        &show_scene_current_position_on_plan_, scene_preview_started_);
        ImGui::Separator();
        ImGui::MenuItem(tr("aux.other").c_str(), nullptr, false, false);
        ImGui::MenuItem(tr("frame.creator_messages").c_str(), nullptr,
                        &show_creator_messages_window_);
        if (ImGui::MenuItem(tr("frame.file_structure_diagram").c_str(), nullptr,
                            &show_file_structure_window_) && show_file_structure_window_) {
            focus_file_structure_next_ = true;
        }
        const bool can_preview_root = has_model_ && !model_.file_structure.empty() &&
            is_supported_text_preview_file(model_.file_structure.front().absolute_path);
        ImGui::BeginDisabled(!can_preview_root);
        if (ImGui::MenuItem(tr("frame.text_preview").c_str(), nullptr, text_preview_.open)) {
            open_text_preview(model_.file_structure.front().absolute_path, true);
        }
        ImGui::EndDisabled();
        ImGui::MenuItem(tr("chk.console_window").c_str(), nullptr, &show_console_window_);
    };

    if (ImGui::BeginMenu(tr("menu.view_2d").c_str())) {
        if (ImGui::MenuItem(tr("chk.view_2d_window").c_str(), nullptr, &show_plots_window_) && show_plots_window_) {
            focus_plots_next_ = true;
        }
        ImGui::Separator();
        ImGui::MenuItem(tr("frame.chart_visibility").c_str(), nullptr, false, false);
        if (ImGui::MenuItem(tr("chk.gradient_graph").c_str(), nullptr, &show_profile_graph_) && show_profile_graph_) reset_profile_axes_next_ = true;
        if (ImGui::MenuItem(tr("chk.curve_graph").c_str(), nullptr, &show_radius_graph_) && show_radius_graph_) reset_radius_axes_next_ = true;
        ImGui::MenuItem(tr("chk.gradient_pos").c_str(), nullptr, &show_gradient_pos_);
        ImGui::MenuItem(tr("chk.gradient_val").c_str(), nullptr, &show_gradient_values_);
        ImGui::MenuItem(tr("chk.prof_othert").c_str(), nullptr, &show_profile_other_);
        ImGui::Separator();
        ImGui::MenuItem(tr("frame.bgimage").c_str(), nullptr, false, false);
        if (ImGui::MenuItem(tr("button.import_bg").c_str())) {
            std::string p = open_image_dialog();
            if (!p.empty() && load_background_image(p)) {
                bg_show_ = true;
                sync_pending_background_values();
                save_current_background_to_history();
            }
        }
        ImGui::MenuItem(tr("chk.bgimg_show").c_str(), nullptr, &bg_show_);
        if (ImGui::MenuItem(tr("button.adjust_bg").c_str())) {
            if (!show_background_adjust_) sync_pending_background_values();
            show_background_adjust_ = true;
            focus_background_adjust_next_ = true;
        }
        if (ImGui::MenuItem(tr("button.align_to_station").c_str(), nullptr, false,
                            has_model_ && model_.stations.size() >= 2 && !bg_image_.path.empty())) {
            cancel_background_drag();
            align_pick1_.reset();
            align_pick2_.reset();
            pick_slot_ = 0;
            popups_.background_align = true;
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(tr("menu.view_3d").c_str())) {
        ImGui::MenuItem(tr("menu.structure_model_preview").c_str(), nullptr, &show_model_preview_window_);
        if (ImGui::MenuItem(tr("menu.scene_preview").c_str(), nullptr, &show_scene_preview_window_) &&
            show_scene_preview_window_) {
            focus_scene_preview_next_ = true;
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(tr("frame.aux_info").c_str())) {
        render_aux_info_menu_items();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(tr("menu.lang").c_str())) {
        auto set_language = [&](Language lang) {
            if (lang_ == lang) return;
            lang_ = lang;
            settings_.language = lang_;
            persist_user_settings();
        };
        if (ImGui::BeginMenu("中文")) {
            if (ImGui::MenuItem("简体", nullptr, lang_ == Language::Zh)) set_language(Language::Zh);
            if (ImGui::MenuItem("台湾繁體", nullptr, lang_ == Language::ZhTw)) set_language(Language::ZhTw);
            if (ImGui::MenuItem("香港繁體", nullptr, lang_ == Language::ZhHk)) set_language(Language::ZhHk);
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem("English", nullptr, lang_ == Language::En)) set_language(Language::En);
        if (ImGui::MenuItem("日本語", nullptr, lang_ == Language::Ja)) set_language(Language::Ja);
        if (ImGui::MenuItem("한국어", nullptr, lang_ == Language::Ko)) set_language(Language::Ko);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(tr("menu.help").c_str())) {
        if (ImGui::MenuItem(tr("menu.online_docs").c_str())) {
            ShellExecuteW(nullptr, L"open", L"https://github.com/NewSapporoNingyo/komapedit", nullptr, nullptr, SW_SHOWNORMAL);
        }
        if (ImGui::MenuItem(tr("menu.report_bugs").c_str())) {
            ShellExecuteW(nullptr, L"open", L"https://github.com/NewSapporoNingyo/komapedit/issues/new", nullptr, nullptr, SW_SHOWNORMAL);
        }
        if (ImGui::MenuItem(tr("menu.about").c_str())) popups_.about = true;
        ImGui::EndMenu();
    }
    ImGui::EndMainMenuBar();
    if (recent_document_to_open) {
        open_document(std::move(recent_document_to_open->path), true,
                      std::move(recent_document_to_open->background));
    }
}

void App::render_toolbar() {
    ImGuiStyle& style = ImGui::GetStyle();
    const ImVec4 toolbar_bg = main_bar_background_color();
    const bool operation_pending = edit_ui_operation_pending();

    const auto icon_size = toolbar_icons::size_for_dpi(ImGui::GetMainViewport()->DpiScale);
    const float button_height = toolbar_icons::button_size(icon_size).y;
    const float toolbar_padding_y = button_height * 0.25f;
    const float toolbar_height = button_height + toolbar_padding_y * 2.0f;
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings;
    ImGui::PushStyleColor(ImGuiCol_WindowBg, toolbar_bg);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(style.WindowPadding.x, toolbar_padding_y));
    bool visible = ImGui::BeginViewportSideBar("##MainToolbar", ImGui::GetMainViewport(), ImGuiDir_Up, toolbar_height, flags);
    if (visible) {
        auto render_section_separator = [&style]() {
            ImGui::SameLine(0.0f, style.ItemSpacing.x);
            ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
            ImGui::SameLine(0.0f, style.ItemSpacing.x);
        };

        ImGui::BeginDisabled(operation_pending);
        if (toolbar_icons_.button(toolbar_icons::Icon::Open, tr("button.open").c_str())) {
            std::string p = open_map_dialog();
            if (!p.empty()) open_document(p, true);
        }
        ImGui::EndDisabled();
        ImGui::SameLine();

        const bool can_reload = !operation_pending && !load_state_.running &&
            ((!scenario_source_path_.empty()) ||
             (has_model_ && !file_path_.empty()) ||
             (model_preview_canvas_ && model_preview_canvas_->has_model()));
        ImGui::BeginDisabled(!can_reload);
        if (toolbar_icons_.button(toolbar_icons::Icon::Reload, tr("button.reload").c_str())) {
            reload_current_map_and_model_preview();
        }
        ImGui::EndDisabled();

        ImGui::SameLine();
        const bool can_reload_geometry = !operation_pending && !load_state_.running &&
            ((!scenario_source_path_.empty()) || (has_model_ && !file_path_.empty()));
        ImGui::BeginDisabled(!can_reload_geometry);
        if (toolbar_icons_.button(toolbar_icons::Icon::ReloadGeometry, tr("button.reload_geometry").c_str())) {
            reload_current_map_geometry();
        }
        ImGui::EndDisabled();

        render_section_separator();
        bool requested_edit_mode = edit_mode_enabled_;
        ImGui::BeginDisabled(operation_pending);
        if (ImGui::Checkbox(tr("chk.edit_mode").c_str(), &requested_edit_mode)) {
            set_edit_mode_enabled(requested_edit_mode);
        }
        ImGui::EndDisabled();

        ImGui::SameLine();
        ImGui::BeginDisabled(operation_pending || !edit_actions_available());
        if (toolbar_icons_.button(toolbar_icons::Icon::AddMapElement, tr("button.add_map_element").c_str())) {
            open_new_element_wizard();
        }
        ImGui::EndDisabled();

        ImGui::SameLine();
        ImGui::BeginDisabled(operation_pending ||
                             !(edit_actions_available() || scenario_edit_actions_available()) ||
                             !(has_unsaved_edit_state() || hot_edit_input_active_));
        if (toolbar_icons_.button(toolbar_icons::Icon::Save, tr("button.save").c_str())) {
            request_edit_ui_operation(PendingEditUiOperation::Save);
        }
        ImGui::EndDisabled();

        ImGui::SameLine();
        ImGui::BeginDisabled(operation_pending || !edit_actions_available() ||
            (!map_edit_history_cursor_ && !map_edit_queue_busy()));
        if (toolbar_icons_.button(toolbar_icons::Icon::Undo, tr("button.undo").c_str())) {
            request_edit_ui_operation(PendingEditUiOperation::Undo);
        }
        ImGui::EndDisabled();

        ImGui::SameLine();
        ImGui::BeginDisabled(operation_pending || !edit_actions_available() ||
            map_edit_history_cursor_ == map_edit_history_.size());
        if (toolbar_icons_.button(toolbar_icons::Icon::Redo, tr("button.redo").c_str())) {
            request_edit_ui_operation(PendingEditUiOperation::Redo);
        }
        ImGui::EndDisabled();

        ImGui::SameLine();
        ImGui::BeginDisabled(operation_pending ||
                             !(edit_actions_available() || scenario_edit_actions_available()) ||
                             (!has_unsaved_edit_state() && map_edit_history_.empty()));
        if (toolbar_icons_.button(toolbar_icons::Icon::Revert, tr("button.revert_all").c_str())) {
            popups_.revert_all_edits_confirm = true;
        }
        ImGui::EndDisabled();

        render_section_separator();
        render_station_jump_combo();
        ImGui::SameLine(0.0f, style.ItemSpacing.x);
        render_distance_jump_control();
    }
    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void App::render_status_bar() {
    constexpr float k_font_scale = 0.80f;
    constexpr float k_height_scale = 1.20f;
    const float status_font_size = ImGui::GetFontSize() * k_font_scale;
    const float status_bar_height = status_font_size * k_height_scale;
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar |
                                   ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoNavInputs;

    ImGui::PushStyleColor(ImGuiCol_WindowBg, main_bar_background_color());
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(0.0f, 0.0f));
    const bool visible = ImGui::BeginViewportSideBar(
        "##MainStatusBar", ImGui::GetMainViewport(), ImGuiDir_Down, status_bar_height, flags);
    if (visible) {
        ImGui::SetWindowFontScale(k_font_scale);

        const int error_count = error_count_.load(std::memory_order_relaxed);
        const int warning_count = warn_count_.load(std::memory_order_relaxed);

        std::array<char, 32> error_text{};
        std::array<char, 32> warning_text{};
        std::snprintf(error_text.data(), error_text.size(), "Err %d", error_count);
        std::snprintf(warning_text.data(), warning_text.size(), "Warn %d", warning_count);
        const ImVec2 error_text_size = ImGui::CalcTextSize(error_text.data());
        const ImVec2 warning_text_size = ImGui::CalcTextSize(warning_text.data());
        const ImGuiStyle& style = ImGui::GetStyle();
        const float horizontal_padding = style.ItemSpacing.x;
        const float count_spacing = style.ItemInnerSpacing.x;
        const ImVec2 count_region_size(error_text_size.x + count_spacing + warning_text_size.x +
                                           horizontal_padding * 2.0f,
                                       status_bar_height);
        const ImVec2 count_region_min = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##StatusDiagnosticsButton", count_region_size);
        const bool count_region_hovered = ImGui::IsItemHovered();
        const bool open_diagnostics = ImGui::IsItemClicked();

        const ImU32 count_background = ImGui::GetColorU32(darkened_theme_color(theme_color_));
        ImDrawList* draw_list = ImGui::GetWindowDrawList();
        draw_list->AddRectFilled(count_region_min,
                                 ImVec2(count_region_min.x + count_region_size.x,
                                        count_region_min.y + count_region_size.y),
                                 count_background);
        const float text_y = count_region_min.y +
                             (status_bar_height - error_text_size.y) * 0.5f;
        const float error_text_x = count_region_min.x + horizontal_padding;
        const float warning_text_x = error_text_x + error_text_size.x + count_spacing;
        draw_list->AddText(ImVec2(error_text_x, text_y),
                           ImGui::GetColorU32(log_severity_color(LogSeverity::Error)),
                           error_text.data());
        draw_list->AddText(ImVec2(warning_text_x, text_y),
                           ImGui::GetColorU32(log_severity_color(LogSeverity::Warning)),
                           warning_text.data());
        if (count_region_hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (open_diagnostics) ImGui::OpenPopup("##StatusDiagnosticsPopup");

        constexpr std::array<char, 3> edit_symbols{'+', '-', 'M'};
        const std::array<size_t, 3> edit_counts{
            pending_edit_counts_.added, pending_edit_counts_.deleted, pending_edit_counts_.modified};
        std::array<std::array<char, 32>, 3> edit_count_text{};
        std::array<float, 3> edit_count_text_width{};
        float edit_count_width = horizontal_padding * 2.0f + count_spacing * 2.0f;
        for (size_t i = 0; i < edit_counts.size(); ++i) {
            auto& label = edit_count_text[i];
            std::snprintf(label.data(), label.size(), "%c %zu", edit_symbols[i], edit_counts[i]);
            edit_count_text_width[i] = ImGui::CalcTextSize(label.data()).x;
            edit_count_width += edit_count_text_width[i];
        }
        const ImVec2 edit_count_max(ImGui::GetWindowPos().x + ImGui::GetWindowWidth(),
                                    count_region_min.y + status_bar_height);
        const ImVec2 edit_count_min(edit_count_max.x - edit_count_width, count_region_min.y);
        draw_list->AddRectFilled(edit_count_min, edit_count_max, count_background);
        float edit_count_x = edit_count_min.x + horizontal_padding;
        const ImU32 edit_count_color = ImGui::GetColorU32(ImGuiCol_Text);
        for (size_t i = 0; i < edit_count_text.size(); ++i) {
            draw_list->AddText(ImVec2(edit_count_x, text_y), edit_count_color, edit_count_text[i].data());
            edit_count_x += edit_count_text_width[i] + count_spacing;
        }
        if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(edit_count_min, edit_count_max)) {
            ImGui::SetTooltip("%s", tr("status.edit.pending_counts").c_str());
        }

        ImGui::SameLine(0.0f, horizontal_padding);
        ImGui::SetCursorPosY((status_bar_height - status_font_size) * 0.5f);
        const ImVec2 status_text_min = ImGui::GetCursorScreenPos();
        const float status_text_right = std::max(status_text_min.x, edit_count_min.x - horizontal_padding);
        ImGui::PushClipRect(status_text_min, ImVec2(status_text_right, edit_count_max.y), true);
        // Route edits and saves do not reload the current map. Show the Route
        // warning while scenario_route_changed_ is set; a saved warning remains
        // until Scenario reload even if a draft restores the original paths.
        const char* displayed_status_key = scenario_route_changed_
            ? "status.scenario_route_changed" : program_status_key_;
        ImGui::TextUnformatted(tr(displayed_status_key).c_str());
        if (!program_status_elapsed_suffix_.empty()) {
            ImGui::SameLine(0.0f, 0.0f);
            ImGui::TextUnformatted(program_status_elapsed_suffix_.c_str());
        }
        ImGui::PopClipRect();
        if (pending_edit_ui_operation_.operation != PendingEditUiOperation::None &&
            std::string_view(program_status_key_) ==
                pending_edit_ui_operation_.progress_status_key) {
            pending_edit_ui_operation_.progress_rendered = true;
        }

        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        const ImVec2 popup_size(
            std::max(280.0f * dpi_scale_, std::min(720.0f * dpi_scale_, viewport->WorkSize.x * 0.60f)),
            std::max(160.0f * dpi_scale_, std::min(360.0f * dpi_scale_, viewport->WorkSize.y * 0.40f)));
        ImGui::SetNextWindowSize(popup_size, ImGuiCond_Appearing);
        if (ImGui::BeginPopup("##StatusDiagnosticsPopup")) {
            ImGui::SetWindowFontScale(1.0f);
            ImGui::TextUnformatted(tr("frame.errors_warnings").c_str());
            ImGui::Separator();
            ImGui::BeginChild("##StatusDiagnosticsList", ImVec2(0.0f, 0.0f), false,
                              ImGuiWindowFlags_HorizontalScrollbar);
            refresh_diagnostics_snapshot();
            if (diagnostics_snapshot_.empty()) {
                ImGui::TextDisabled("%s", tr("status.no_errors_warnings").c_str());
            } else {
                ImGuiListClipper clipper;
                clipper.Begin(static_cast<int>(diagnostics_snapshot_.size()));
                while (clipper.Step()) {
                    for (int index = clipper.DisplayStart;
                         index < clipper.DisplayEnd; ++index) {
                        const LogLine& line =
                            diagnostics_snapshot_[static_cast<size_t>(index)];
                        ImGui::TextColored(
                            log_severity_color(line.severity), "%s", line.text.c_str());
                    }
                }
            }
            ImGui::EndChild();
            ImGui::EndPopup();
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
}

void App::render_station_jump_combo() {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(tr("label.station_jump").c_str());
    ImGui::SameLine();

    const bool can_jump = has_model_ && !model_.stations.empty();
    std::string preview;
    const char* preview_text = "-";
    if (can_jump) {
        station_jump_index_ = std::clamp(station_jump_index_, 0, static_cast<int>(model_.stations.size()) - 1);
        preview = model_.stations[station_jump_index_].key + ", " + model_.stations[station_jump_index_].name;
        preview_text = preview.c_str();
    }

    ImGui::BeginDisabled(!can_jump);
    const ImGuiStyle& style = ImGui::GetStyle();
    const float reserved_width =
        distance_jump_control_width(tr("label.distance_jump").c_str(), k_distance_jump_arrow) + style.ItemSpacing.x;
    const float available_width = ImGui::GetContentRegionAvail().x;
    float combo_width = std::min(360.0f, available_width);
    if (available_width > reserved_width + 120.0f) {
        combo_width = std::min(360.0f, available_width - reserved_width);
    } else {
        combo_width = std::min(240.0f, std::max(80.0f, available_width * 0.5f));
    }
    ImGui::SetNextItemWidth(std::max(1.0f, combo_width));
    if (ImGui::BeginCombo("##toolbar_station", preview_text)) {
        for (int i = 0; i < static_cast<int>(model_.stations.size()); ++i) {
            std::string label = model_.stations[i].key + ", " + model_.stations[i].name;
            const bool selected = i == station_jump_index_;
            if (ImGui::Selectable(label.c_str(), selected)) {
                station_jump_index_ = i;
                const double distance = model_.stations[i].distance;
                jump_to_distance(distance);
            }
            if (selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
}

void App::render_distance_jump_control() {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(tr("label.distance_jump").c_str());
    ImGui::SameLine();

    const bool has_track = has_model_ && !model_.own.empty();
    double distance = 0.0;

    ImGui::BeginDisabled(!has_track);
    ImGui::SetNextItemWidth(distance_jump_input_width());
    const bool enter_pressed = ImGui::InputText(
        "##toolbar_distance_jump", distance_jump_input_, sizeof(distance_jump_input_),
        ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackCharFilter,
        distance_jump_input_filter);
    ImGui::EndDisabled();

    const bool valid_distance = parse_distance_jump_input(distance_jump_input_, distance);
    ImGui::SameLine();
    const bool can_jump = has_track && valid_distance;
    ImGui::BeginDisabled(!can_jump);
    const auto icon_size = toolbar_icons::size_for_dpi(ImGui::GetWindowDpiScale());
    const bool jump_pressed = ImGui::Button(k_distance_jump_arrow, ImVec2(0.0f, toolbar_icons::button_size(icon_size).y));
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("%s", tr("button.jump").c_str());
    }
    if (jump_pressed || (enter_pressed && can_jump)) {
        jump_to_distance(distance);
    }
    ImGui::EndDisabled();
}

void App::render_console() {
    if (!show_console_window_) return;
    std::string title = tr("frame.console") + "###Console";
    if (!ImGui::Begin(title.c_str(), &show_console_window_)) {
        ImGui::End();
        return;
    }
    if (toolbar_icons_.button(toolbar_icons::Icon::Clear, tr("button.clear").c_str())) {
        std::lock_guard<std::mutex> lock(log_mutex_);
        logs_.clear();
        ++log_revision_;
        error_count_.store(0, std::memory_order_relaxed);
        warn_count_.store(0, std::memory_order_relaxed);
    }
    ImGui::SameLine();
    if (toolbar_icons_.button(toolbar_icons::Icon::Copy, tr("button.copy").c_str())) {
        std::string console_text;
        {
            std::lock_guard<std::mutex> lock(log_mutex_);
            size_t text_size = logs_.empty() ? 0 : logs_.size() - 1;
            for (const auto& line : logs_) text_size += line.text.size();
            console_text.reserve(text_size);
            for (size_t i = 0; i < logs_.size(); ++i) {
                if (i > 0) console_text.push_back('\n');
                console_text.append(logs_[i].text);
            }
        }
        ImGui::SetClipboardText(console_text.c_str());
    }
    ImGui::SameLine();
    ImGui::TextColored(log_severity_color(LogSeverity::Error), "E %d",
                       error_count_.load(std::memory_order_relaxed));
    ImGui::SameLine();
    ImGui::TextColored(log_severity_color(LogSeverity::Warning), "W %d",
                       warn_count_.load(std::memory_order_relaxed));
    ImGui::Separator();
    ImGui::BeginChild("console_scroll", ImVec2(0, 0), true, ImGuiWindowFlags_HorizontalScrollbar);
    const bool was_at_bottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4.0f;
    const touch_input::TouchFrame& touch = touch_input::current_frame();
    ImGuiWindow* console_window = ImGui::GetCurrentWindow();
    ImRect console_rect(console_window->Pos, ImVec2(console_window->Pos.x + console_window->Size.x,
                                                   console_window->Pos.y + console_window->Size.y));
    const bool touch_vertical_scroll =
        touch.single_drag && touch.active_count == 1 && std::abs(touch.single_drag_delta.y) > 0.01f &&
        (console_rect.Contains(touch.single_start_pos) || console_rect.Contains(touch.single_pos));
    std::lock_guard<std::mutex> lock(log_mutex_);
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(logs_.size()));
    while (clipper.Step()) {
        for (int index = clipper.DisplayStart; index < clipper.DisplayEnd; ++index) {
            const LogLine& line = logs_[static_cast<size_t>(index)];
            ImGui::TextColored(
                log_severity_color(line.severity), "%s", line.text.c_str());
        }
    }
    if (was_at_bottom && !touch_vertical_scroll) ImGui::SetScrollHereY(1.0f);
    ImGui::EndChild();
    ImGui::End();
}

void App::handle_shortcuts() {
    if (!edit_ui_operation_pending() && ImGui::IsKeyPressed(ImGuiKey_F5, false)) {
        reload_current_map_and_model_preview();
    }
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_S)) {
        if (hot_edit_input_active_) ImGui::ClearActiveID();
        request_edit_ui_operation(PendingEditUiOperation::Save);
    }
}

void App::render() {
    process_pending_edit_ui_operation();
    const std::string plan_preview_error = plan_alignment_->poll();
    if (!plan_preview_error.empty()) KME_ADD_LOG("[error]2D alignment preview: " + plan_preview_error);
    touch_input::new_frame();
    poll_loader();
    poll_map_edit_queue();
    handle_shortcuts();
    hot_edit_input_active_ = false;
    render_menu();
    render_toolbar();
    render_status_bar();
    ImGuiID dockspace_id = ImGui::DockSpaceOverViewport(0, ImGui::GetMainViewport());
    setup_initial_dockspace(dockspace_id);
    render_othertracks_window();
    render_station_list_window();
    render_console();
    render_background_adjust_window();
    render_plots();
    render_file_structure_window();
    render_text_preview_window();
    render_model_preview_window();
    render_scene_preview_window();
    render_structures_window();
    render_structures_between_window();
    render_structure_models_window();
    render_other_trains_window();
    render_sound_list_window();
    render_sound_3d_list_window();
    render_repeaters_window();
    render_signal_aspects_window();
    render_signals_window();
    render_sections_window();
    render_variables_window();
    render_creator_messages_window();
    render_scenario_file_window();
    render_beacons_window();
    render_irregularities_window();
    render_map_sounds_window();
    render_map_sound_3d_window();
    render_rolling_noises_window();
    render_flange_noises_window();
    render_joint_noises_window();
    render_backgrounds_window();
    render_adhesions_window();
    render_cab_illuminance_window();
    render_fogs_window();
    render_legacy_fogs_window();
    render_lighting_window();
    render_draw_distances_window();
    render_speed_limits_window();
    process_pending_element_delete();
    process_pending_include_file_change();
    process_pending_resource_list_file_change();
    process_pending_include_file_insert();
    process_pending_new_file_create();
    process_pending_other_track_rename();
    process_pending_element_inspector();
    render_element_inspector();
    render_new_element_wizard();
    render_new_file_wizard();
    render_popups();
    render_creator_message_popup();
    process_distance_resolution_retry();
    if (auto completed = plan_alignment_->take_edit_completion()) {
        ++plan_edit_version_;
        schedule_hot_edit("plan:" + completed->first, [this] { apply_plan_alignment_drafts(); },
                          completed->second);
    }
    const bool gesture_active = plan_alignment_->dragging() || inspector_.scene_rotation_draft.has_value() ||
        inspector_.scene_translation_draft.has_value();
    if (hot_edit_gesture_active_ && !gesture_active) wake_main_window();
    hot_edit_gesture_active_ = gesture_active;
    flush_hot_edit(false);
    finish_edit_timing();
    touch_input::apply_touch_scroll_to_hovered_window();
    save_runtime_settings_if_changed();
}
