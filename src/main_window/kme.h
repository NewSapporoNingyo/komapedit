/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 * The GUI uses Dear ImGui and ImPlot; see THIRD_PARTY_NOTICES.md.
 */

#pragma once

#include "canvas_export.h"
#include "multilanguage.h"
#include "operation_timing.h"
#include "repeater_linkage.h"
#include "toolbar_icons.h"
#include "../canvas2d/canvas2d_background.h"
#include "../shared/other_track_geometry.h"

#include "imgui.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <future>
#include <iosfwd>
#include <limits>
#include <memory>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

struct ID3D11Device;
struct ID3D11ShaderResourceView;
class Canvas3D;
enum class Canvas3DPlacementGizmoMode;
enum class Canvas3DSceneMarkerListKind : std::uint8_t;
struct Canvas3DPlacementDragUpdate;
struct Canvas3DPlacementEditTarget;
struct Canvas3DSceneMarkerVisibility;
struct Canvas3DSceneUiText;
struct KvEditReportSnapshot;
struct KvEditReplay;
struct KvMapSnapshot;
namespace canvas2d {
class AlignmentEditor;
struct AlignmentReprojection;
struct PlanScreenTransform;
}
template <typename T>
inline void release_com(T*& pointer) {
    if (pointer) {
        pointer->Release();
        pointer = nullptr;
    }
}

#ifndef NDEBUG
extern std::ostream* g_debug_plan_benchmark_log;
struct HeadlessOpenBenchmarkOptions;
struct HeadlessTableCacheBenchmarkOptions;
struct HeadlessEditBenchmarkOptions;
struct HeadlessOwnTrackEditOptions;
struct HeadlessOtherTrackEditOptions;
struct HeadlessCreatorMessageOptions;
struct HeadlessOtherTrackKeyEditOptions;
struct HeadlessNewElementEditOptions;
struct HeadlessLightEditOptions;
struct HeadlessPreTrainEditOptions;
struct HeadlessLegacyFogEditOptions;
struct HeadlessCurveParameterEditOptions;
struct HeadlessStationPutMarginEditOptions;
struct HeadlessSparseNewElementOptions;
struct HeadlessAutoInsertDiagnosticsOptions;
struct HeadlessResourceListReplaceOptions;
struct HeadlessResourceListInsertOptions;
struct HeadlessNewFileWizardOptions;
struct HeadlessNewProjectOptions;
struct HeadlessScenarioCreateOptions;
struct HeadlessScenarioLifecycleOptions;
struct HeadlessFreshResourceListWorkflowOptions;
struct HeadlessSignalAspectColumnsOptions;
struct HeadlessDiagnosticsPopupBenchOptions;
#endif


inline constexpr float k_default_font_size = 18.0f;
inline constexpr float k_min_font_size = 6.0f;
inline constexpr float k_max_font_size = 32.0f;
inline constexpr float k_default_ui_component_size = 100.0f;
inline constexpr float k_min_ui_component_size = 50.0f;
inline constexpr float k_max_ui_component_size = 200.0f;
inline constexpr float k_default_station_marker_size = 4.0f;
inline constexpr float k_default_marker_size_percent = 100.0f;
inline constexpr float k_min_marker_size_percent = 20.0f;
inline constexpr float k_max_marker_size_percent = 1000.0f;
inline constexpr int k_marker_size_percent_step = 10;
inline constexpr float k_default_own_track_line_width_px = 2.0f;
inline constexpr float k_default_other_track_line_width_px = 1.5f;
inline constexpr float k_default_chart_marker_line_width_px = 1.0f;
inline constexpr float k_default_background_grid_line_width_px = 1.0f;
inline constexpr float k_min_canvas_line_width_px = 1.0f;
inline constexpr float k_max_canvas_line_width_px = 20.0f;
inline constexpr float k_canvas_line_width_step_px = 0.5f;
inline constexpr int k_default_scene_draw_distance_m = 1200;
inline constexpr int k_min_scene_draw_distance_m = 200;
inline constexpr int k_max_scene_draw_distance_m = 10000;
inline constexpr int k_scene_draw_distance_step_m = 100;
inline constexpr int k_default_scene_edit_component_size_percent = 100;
inline constexpr int k_min_scene_edit_component_size_percent = 50;
inline constexpr int k_max_scene_edit_component_size_percent = 500;
inline constexpr int k_scene_edit_component_size_step_percent = 10;
inline constexpr int k_default_scene_camera_speed_percent = 100;
inline constexpr int k_min_scene_camera_speed_percent = 50;
inline constexpr int k_max_scene_camera_speed_percent = 400;
inline constexpr int k_scene_camera_speed_step_percent = 10;
inline constexpr bool k_default_scene_performance_warning_enabled = true;
inline constexpr int k_default_scene_instance_warning_threshold = 3000;
inline constexpr int k_default_scene_instance_critical_warning_threshold = 5000;
inline constexpr int k_min_scene_instance_warning_threshold = 1000;
inline constexpr int k_max_scene_instance_warning_threshold = 8000;
inline constexpr int k_scene_instance_warning_threshold_step = 200;
inline constexpr double k_scene_window_back_distance_m = 100.0;
inline constexpr bool k_default_scene_fog_enabled = true;
inline constexpr bool k_default_scene_map_draw_distance_enabled = true;
inline constexpr bool k_default_scene_auto_load_on_map_open = false;
inline constexpr size_t k_max_recent_maps = 10;
inline constexpr size_t k_max_console_log_lines = 100000;
inline constexpr const char* k_own_track_lookup_aliases[] = {"", "0", "1", "\\", "own", "main"};

struct KmeByteHash64 {
    std::uint64_t value = 14695981039346656037ULL;
    void byte(unsigned char input) {
        value = (value ^ input) * 1099511628211ULL;
    }
    void integer(std::uint64_t input) {
        for (unsigned shift = 0; shift < 64; shift += 8)
            byte(static_cast<unsigned char>((input >> shift) & 0xffu));
    }
    void bytes(std::string_view input) {
        for (unsigned char ch : input) byte(ch);
    }
};

inline std::string trim_ascii(const std::string& text) {
    size_t first = 0;
    while (first < text.size() && std::isspace(static_cast<unsigned char>(text[first]))) ++first;
    size_t last = text.size();
    while (last > first && std::isspace(static_cast<unsigned char>(text[last - 1]))) --last;
    return text.substr(first, last - first);
}

inline constexpr unsigned char ascii_lower(unsigned char ch) noexcept {
    return ch >= 'A' && ch <= 'Z' ? static_cast<unsigned char>(ch + ('a' - 'A')) : ch;
}

inline std::string ascii_lower(std::string text) {
    for (char& ch : text) ch = static_cast<char>(ascii_lower(static_cast<unsigned char>(ch)));
    return text;
}

inline bool blank_ascii(const std::string& text) {
    return text.find_first_not_of(" \t\r\n") == std::string::npos;
}

inline std::string normalize_track_lookup_key(std::string key) {
    key.erase(std::remove_if(key.begin(), key.end(), [](unsigned char ch) {
        return std::isspace(ch) != 0;
    }), key.end());
    return ascii_lower(std::move(key));
}

inline double angle_lerp(double a, double b, double t) {
    const double delta = std::atan2(std::sin(b - a), std::cos(b - a));
    return a + delta * t;
}

inline std::string trim_gui_ascii_copy(const std::string& text) {
    const size_t first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const size_t last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

inline std::string normalize_train_lookup_key(const std::string& key) {
    return ascii_lower(trim_gui_ascii_copy(key));
}

inline bool is_own_track_lookup_alias(const std::string& normalized_key) {
    for (const char* alias : k_own_track_lookup_aliases) {
        if (normalized_key == alias) return true;
    }
    return false;
}

inline bool is_own_track_placement_key(const std::string& normalized_key) {
    return normalized_key.empty() || normalized_key == "0" ||
        normalized_key == "''" || normalized_key == "'0'";
}

struct CanvasLineWidthSettings {
    float own_track_px = k_default_own_track_line_width_px;
    float other_track_px = k_default_other_track_line_width_px;
    float chart_marker_px = k_default_chart_marker_line_width_px;
    float background_grid_px = k_default_background_grid_line_width_px;
};

std::wstring utf8_to_wide(const std::string& text);
std::string wide_to_utf8(const std::wstring& text);
bool is_canvas_left_click(ImGuiID input_id);
void set_crosshair_cursor();
void set_move_cursor();
std::string format_double(double value, int precision = 6);
float clamp_font_size(float value);
float clamp_ui_component_size(float value);
float clamp_marker_size_percent(float value);
float marker_size_scale_from_percent(float value);
float clamp_canvas_line_width(float value, float fallback);
CanvasLineWidthSettings clamp_canvas_line_widths(CanvasLineWidthSettings value);
int clamp_scene_draw_distance(double value);
int clamp_scene_edit_component_size_percent(double value);
int clamp_scene_instance_warning_threshold(double value, int fallback);
void normalize_scene_instance_warning_thresholds(int& warning_threshold,
                                                 int& critical_warning_threshold);
ImVec4 default_theme_color();
inline float clamp_color_component(float value) {
    if (!std::isfinite(value)) return 0.0f;
    return std::clamp(value, 0.0f, 1.0f);
}
inline ImVec4 clamp_theme_color(ImVec4 color) {
    color.x = clamp_color_component(color.x);
    color.y = clamp_color_component(color.y);
    color.z = clamp_color_component(color.z);
    color.w = 1.0f;
    return color;
}
std::string theme_color_to_string(const ImVec4& color);
std::string display_name_from_path(const std::string& path);
void open_parent_directory_in_explorer(const std::string& file_path,
                                       std::string* error = nullptr);

struct Matrix {
    std::vector<double> data;
    size_t rows = 0;
    size_t cols = 0;

    double at(size_t r, size_t c) const {
        return data[r * cols + c];
    }

    bool empty() const {
        return rows == 0 || cols == 0;
    }
};

template <typename TrackBuffer>
inline double track_buffer_tangent(const TrackBuffer& points, size_t row) {
    if (points.rows < 2 || points.cols < 3) return 0.0;
    size_t first = row == 0 ? 0 : row - 1;
    size_t last = row + 1 < points.rows ? row + 1 : row;
    if (first == last && last + 1 < points.rows) ++last;
    if (first == last) return 0.0;
    const double dx = points.at(last, 1) - points.at(first, 1);
    const double dy = points.at(last, 2) - points.at(first, 2);
    if (std::abs(dx) < 1e-9 && std::abs(dy) < 1e-9) return 0.0;
    return std::atan2(dy, dx);
}

struct TrackEvent {
    double distance = 0.0;
    std::string key;
    std::string flag;
    bool value_number = false;
    double number = 0.0;
    std::string text;
    size_t source_row_index = std::numeric_limits<size_t>::max();
    int source_order = 0;
    bool continues = false;
};

struct OwnTrackEditMarker {
    double d = 0.0;
    double x = 0.0;
    double y = 0.0;
    std::string label;
    std::string edit_id;
    std::string target_edit_id;
    std::string row_kind;
    size_t row_index = 0;
    bool gradient = false;
    bool transition = false;
    bool paired = false;
};

struct OtherTrack {
    std::string key;
    Matrix points;
    bool visible = false;
    double range_min = 0.0;
    double range_max = 0.0;
    ImVec4 color = ImVec4(0.2f, 0.7f, 1.0f, 1.0f);
    std::vector<size_t> change_rows;
    double source_min = 0.0;
    double source_max = 0.0;
};

struct OtherTrackControl {
    double distance = 0.0;
    size_t track_index = 0;
    size_t parameter_count = 0;
    other_track_geometry::Arguments arguments;
    other_track_geometry::PositionFields position;
};

struct Station {
    std::string key;
    std::string name;
    std::string edit_id;
    double distance = 0.0;
    double mileage = 0.0;
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

struct SpeedLimit {
    double distance = 0.0;
    bool has_speed = false;
    double speed = 0.0;
    int order = 0;
    size_t row_index = 0;
};

enum class ResourceListKind : std::uint8_t {
    Station,
    Structure,
    Signal,
    Sound,
    Sound3D,
    Count,
};

struct ResourceListSource {
    bool present = false;
    std::string edit_id;
    std::string evaluated_path;
    std::string raw_argument;
    std::string resolved_path;
    std::string source_file_path;
    int order = 0;
};

struct EditSourceInfo {
    std::string file_path;
    int line = 0;
    int column = 0;
    std::string raw_text_preview;
};

inline constexpr size_t k_no_file_structure_parent = static_cast<size_t>(-1);

struct FileStructureNode {
    size_t parent_index = k_no_file_structure_parent;
    std::string include_path;
    std::string absolute_path;
    std::string display_name;
    bool is_valid = true;
};

struct FileStructureDiagramGroupLayout {
    size_t parent_index = k_no_file_structure_parent;
    bool draw_border = false;
    ImVec2 min;
    ImVec2 max;
};

struct FileStructureDiagramLayoutCache {
    std::uint64_t source_revision = 0;
    size_t node_count = 0;
    float font_size = 0.0f;
    ImVec2 frame_padding;
    ImVec2 item_spacing;
    ImVec2 window_padding;
    float node_height = 0.0f;
    std::vector<ImVec2> text_sizes;
    std::vector<float> node_widths;
    std::vector<ImVec2> node_positions;
    std::vector<FileStructureDiagramGroupLayout> groups;
    ImVec2 content_size;
};

struct TextPreviewLineRange {
    size_t begin = 0;
    size_t end = 0;
};

enum class TextPreviewSelectionKind { None, Line };

struct TextPreviewSelection {
    TextPreviewSelectionKind kind = TextPreviewSelectionKind::None;
    // Line uses a zero-based line index.
    size_t index = 0;
};

struct DistanceResolutionBoundary {
    std::string token;
    int line = 0;
    int column = 0;
    bool recommended = false;
};

struct DistanceResolutionRequest {
    std::string resolution_key;
    std::string reason;
    std::string source_file;
    std::vector<std::string> include_stack;
    std::string target_distance;
    std::string variable_name;
    std::string suggested_expression;
    std::string insertion_preview;
    bool can_confirm_reuse = false;
    int source_section_first_line = 0;
    int source_section_last_line = 0;
    std::string source_section_direction;
    std::vector<DistanceResolutionBoundary> allowed_boundaries;
    std::vector<std::string> affected_edit_ids;
};

struct TextPreviewPlacementState {
    bool active = false;
    std::string resolution_key;
    std::string insertion_preview;
    std::vector<DistanceResolutionBoundary> allowed_boundaries;
    std::string selected_boundary_token;
    int scroll_to_line = 0;
    bool scroll_pending = false;
};

struct TextPreviewState {
    bool open = false;
    bool focus_next = false;
    bool parser_source = false;
    std::string file_path;
    std::string encoding;
    std::string text;
    std::vector<TextPreviewLineRange> lines;
    std::string error;
    TextPreviewSelection selection;
    TextPreviewPlacementState placement;
    const ImFont* measured_font = nullptr;
    float measured_font_size = 0.0f;
    float max_text_width = 0.0f;
};

struct EditSourceFileInfo {
    std::string file_path;
    std::string display_path;
    std::string encoding;
    std::string newline;
    std::string source_hash;
    size_t byte_length = 0;
};

struct EditStatementInfo {
    std::string edit_id;
    std::string statement_kind;
    EditSourceInfo source;
    std::string raw_text;
    std::string raw_arguments;
    std::string distance_expression;
    double distance_value = 0.0;
    int global_order = 0;
    std::string first_evaluated_value;
};

struct EditElementInfo {
    std::string edit_id;
    std::string row_kind;
    size_t row_index = 0;
    std::string source_file_path;
    int global_order = 0;
};

struct TableRow {
    std::map<std::string, std::string> cells;
    std::string edit_id;
    EditSourceInfo source;
    std::vector<std::string> resource_comments;
    std::vector<std::string> repeater_keys;
};

struct TableColumnDef {
    const char* key;
    const char* header;
    float width = 0.0f;
};

struct EditableListDisplayRow {
    size_t logical_row = 0;
    size_t structure_field_offset = 0;
    size_t structure_field_count = 0;
    std::string sequence;
    bool secondary = false;
};

struct CachedTableRow {
    std::vector<std::string> cells;
    std::string edit_id;
    EditSourceInfo source;
    std::string open_path;
    std::string tooltip_text;
    size_t editable_field_count = 0;
    size_t primary_structure_field_count = 0;
    size_t secondary_structure_field_count = 0;
    size_t repeater_chain_begin_index = 0;
    size_t repeater_chain_begin_count = 1;
    bool invalid_track_key = false;
    std::vector<std::string> resource_comments;
    std::string glare_comment_tooltip;
};

struct CachedRepeaterRow : CachedTableRow {
    std::vector<std::string> structure_keys;
};

struct CachedOtherTrainStopGroup {
    std::string train_key;
    std::optional<CachedTableRow> enable;
    bool has_definition = false;
    std::vector<size_t> row_indices;
};

struct CachedVariableRow {
    bool group_header = false;
    std::string name;
    std::string value;
    std::string expression;
    std::string file_path;
    std::string file_name;
};

struct CreatorMessageTableLayout {
    bool valid = false;
    ImFont* font = nullptr;
    float font_size = 0.0f;
    float width = 0.0f;
    ImVec2 padding;
    float frame_height = 0.0f;
    Language language = Language::Zh;
    std::vector<std::string> text;
    std::vector<float> offsets;
};

struct TableUiCache {
    bool valid = false;
    const ImFont* font = nullptr;
    float font_size = 0.0f;
    float cell_padding_x = 0.0f;
    float dpi_scale = 0.0f;
    Language language = Language::En;
    std::vector<CachedTableRow> station_position_rows;
    std::vector<CachedTableRow> station_definition_rows;
    std::vector<CachedTableRow> structure_rows;
    std::vector<CachedTableRow> structure_between_rows;
    std::vector<CachedTableRow> structure_model_rows;
    std::vector<CachedTableRow> other_train_rows;
    std::vector<CachedTableRow> other_train_stop_rows;
    std::vector<CachedOtherTrainStopGroup> other_train_stop_groups;
    std::vector<CachedTableRow> section_begin_rows;
    std::vector<CachedTableRow> section_speed_limit_rows;
    size_t section_begin_value_columns = 0;
    size_t section_speed_limit_value_columns = 0;
    std::vector<std::string> section_begin_value_headers;
    std::vector<std::string> section_speed_limit_value_headers;
    bool has_multiline_variable_values = false;
    std::vector<CachedVariableRow> variable_rows;
    std::vector<CachedTableRow> creator_message_rows;
    CreatorMessageTableLayout creator_message_layout;
    std::vector<CachedRepeaterRow> repeater_rows;
    std::vector<CachedTableRow> signal_aspect_rows;
    std::vector<EditableListDisplayRow> signal_aspect_display_rows;
    std::vector<CachedTableRow> signal_rows;
    std::vector<CachedTableRow> beacon_rows;
    std::vector<CachedTableRow> irregularity_rows;
    std::vector<CachedTableRow> map_sound_rows;
    std::vector<CachedTableRow> map_sound_3d_rows;
    std::vector<CachedTableRow> rolling_noise_rows;
    std::vector<CachedTableRow> flange_noise_rows;
    std::vector<CachedTableRow> joint_noise_rows;
    std::vector<CachedTableRow> background_rows;
    std::vector<CachedTableRow> adhesion_rows;
    std::vector<CachedTableRow> cab_illuminance_rows;
    std::vector<CachedTableRow> fog_rows;
    std::vector<CachedTableRow> legacy_fog_rows;
    std::vector<CachedTableRow> draw_distance_rows;
    std::vector<CachedTableRow> speed_limit_rows;
    std::vector<CachedTableRow> sound_list_rows;
    std::vector<CachedTableRow> sound_3d_list_rows;
    float structure_file_path_width = 200.0f;
    float structure_between_file_path_width = 200.0f;
    float structure_model_file_path_width = 200.0f;
    float other_train_distance_width = 110.0f;
    float other_train_file_path_width = 200.0f;
    float other_train_stop_distance_width = 110.0f;
    float other_train_stop_file_path_width = 200.0f;
    float signal_distance_width = 110.0f;
    float signal_file_path_width = 200.0f;
    float beacon_distance_width = 110.0f;
    float beacon_file_path_width = 200.0f;
    size_t signal_aspect_structure_key_columns = 0;
    std::vector<std::string> signal_aspect_column_headers;
    std::vector<float> signal_aspect_column_widths;
    float sound_list_file_path_width = 200.0f;
    float sound_list_buffer_count_width = 80.0f;
    float sound_3d_list_file_path_width = 200.0f;
    float sound_3d_list_buffer_count_width = 80.0f;
    float repeater_distance_width = 110.0f;
    float repeater_interval_width = 70.0f;
    float repeater_file_path_width = 200.0f;
    float irregularity_distance_width = 110.0f;
    float irregularity_file_path_width = 200.0f;
    float map_sound_distance_width = 110.0f;
    float map_sound_file_path_width = 200.0f;
    float map_sound_3d_distance_width = 110.0f;
    float map_sound_3d_file_path_width = 200.0f;
    float rolling_noise_distance_width = 110.0f;
    float rolling_noise_file_path_width = 200.0f;
    float flange_noise_distance_width = 110.0f;
    float flange_noise_file_path_width = 200.0f;
    float joint_noise_distance_width = 110.0f;
    float joint_noise_file_path_width = 200.0f;
    float background_distance_width = 110.0f;
    float background_file_path_width = 200.0f;
    float adhesion_distance_width = 110.0f;
    float adhesion_file_path_width = 200.0f;
    float cab_illuminance_distance_width = 110.0f;
    float cab_illuminance_file_path_width = 200.0f;
    float fog_distance_width = 110.0f;
    float fog_file_path_width = 200.0f;
    float legacy_fog_distance_width = 110.0f;
    float legacy_fog_file_path_width = 200.0f;
    float draw_distance_distance_width = 110.0f;
    float draw_distance_file_path_width = 200.0f;
    float speed_limit_distance_width = 110.0f;
    float speed_limit_file_path_width = 200.0f;
};

const std::string& table_cell(const TableRow& row, const std::string& key);
std::string format_other_track_change_label(const TableRow& row, std::string_view parameters,
                                            bool scene_board);
std::vector<TableRow> hydrate_creator_message_rows(const KvMapSnapshot& snapshot);
double table_cell_number(const TableRow& row, const std::string& key);
repeater_linkage::Linkage link_repeater_rows(
    const std::vector<TableRow>& rows);
std::vector<std::string> section_row_values(const TableRow& row);
std::string join_table_values(const std::vector<std::string>& values,
                              std::string_view separator);
struct MapModel;
void annotate_scene_track_key_warnings(MapModel& model);

struct MapModel {
    std::string path;
    std::vector<TableRow> creator_messages;
    std::vector<FileStructureNode> file_structure;
    std::uint64_t file_structure_revision = 0;
    std::vector<EditSourceFileInfo> edit_files;
    std::vector<EditStatementInfo> edit_statements;
    std::vector<EditElementInfo> edit_elements;
    Matrix own;
    Matrix curve;
    std::vector<OtherTrack> other_tracks;
    std::vector<Station> station_positions;
    std::vector<Station> stations;
    std::map<std::string, std::string> station_names;
    std::vector<TrackEvent> own_events;
    std::vector<TableRow> curve_rows;
    std::vector<TableRow> gradient_rows;
    std::vector<TableRow> other_track_changes;
    std::vector<OtherTrackControl> other_track_controls;
    std::vector<SpeedLimit> speedlimits;
    std::vector<TableRow> speed_limit_rows;
    std::vector<double> controlpoints;
    std::vector<TableRow> station_list_rows;
    std::vector<TableRow> station_definition_rows;
    std::vector<TableRow> structures;
    std::vector<TableRow> structure_models;
    std::vector<TableRow> other_trains;
    std::vector<TableRow> other_train_enables;
    std::vector<TableRow> other_train_stops;
    std::vector<TableRow> other_train_structure_keys;
    std::vector<TableRow> other_train_sound_3d_keys;
    std::vector<TableRow> sound_list;
    std::vector<TableRow> sound_3d_list;
    std::vector<TableRow> structures_between;
    std::vector<TableRow> repeaters;
    repeater_linkage::Linkage repeater_links;
    std::vector<TableRow> signal_aspects;
    std::vector<TableRow> signals;
    std::vector<TableRow> section_begins;
    std::vector<TableRow> section_speed_limits;
    std::vector<TableRow> beacons;
    std::vector<TableRow> pretrains;
    std::vector<TableRow> irregularities;
    std::vector<TableRow> map_sounds;
    std::vector<TableRow> map_sound_3d;
    std::vector<TableRow> rolling_noises;
    std::vector<TableRow> flange_noises;
    std::vector<TableRow> joint_noises;
    std::vector<TableRow> backgrounds;
    std::vector<TableRow> adhesions;
    std::vector<TableRow> cab_illuminance;
    std::vector<TableRow> fogs;
    std::vector<TableRow> legacy_fogs;
    std::vector<TableRow> light_ambient;
    std::vector<TableRow> light_diffuse;
    std::vector<TableRow> light_direction;
    std::vector<TableRow> draw_distances;
    std::vector<TableRow> variable_assignments;
    std::array<ResourceListSource,
               static_cast<size_t>(ResourceListKind::Count)> resource_list_sources;
    std::vector<std::string> scene_track_key_warnings;
    double distance_origin = 0.0;
    double height_origin = 0.0;
    double origin_angle = 0.0;
    double default_min = 0.0;
    double default_max = 0.0;
    double cp_arb[3] = {0.0, 0.0, 25.0};
    double buffer_copy_seconds = 0.0;
    double snapshot_build_seconds = 0.0;
    double snapshot_hydrate_seconds = 0.0;
    bool has_cp_arb = false;
};

struct EditMetadataTableRows {
    const char* label;
    std::vector<TableRow> MapModel::* member;
    bool editable = true;
};

inline constexpr std::array<EditMetadataTableRows, 39> k_edit_metadata_table_rows = {{
    {"curve", &MapModel::curve_rows},
    {"gradient", &MapModel::gradient_rows},
    {"otherTrack.change", &MapModel::other_track_changes},
    {"station.put", &MapModel::station_list_rows},
    {"station.list", &MapModel::station_definition_rows},
    {"structure.put", &MapModel::structures},
    {"structure.between", &MapModel::structures_between},
    {"structure.model", &MapModel::structure_models},
    {"otherTrain.definition", &MapModel::other_trains, false},
    {"otherTrain.enable", &MapModel::other_train_enables},
    {"otherTrain.stop", &MapModel::other_train_stops},
    {"otherTrain.structureKey", &MapModel::other_train_structure_keys, false},
    {"otherTrain.sound3DKey", &MapModel::other_train_sound_3d_keys, false},
    {"signal.aspect", &MapModel::signal_aspects},
    {"signal.put", &MapModel::signals},
    {"beacon.put", &MapModel::beacons},
    {"preTrain.pass", &MapModel::pretrains},
    {"sound.list", &MapModel::sound_list},
    {"sound3D.list", &MapModel::sound_3d_list},
    {"repeater", &MapModel::repeaters},
    {"irregularity.change", &MapModel::irregularities},
    {"mapSound.play", &MapModel::map_sounds},
    {"mapSound3D.put", &MapModel::map_sound_3d},
    {"rollingNoise.change", &MapModel::rolling_noises},
    {"flangeNoise.change", &MapModel::flange_noises},
    {"jointNoise.play", &MapModel::joint_noises},
    {"background.change", &MapModel::backgrounds},
    {"adhesion.change", &MapModel::adhesions},
    {"cabIlluminance.change", &MapModel::cab_illuminance},
    {"fog.change", &MapModel::fogs},
    {"legacyFog.change", &MapModel::legacy_fogs},
    {"light.ambient", &MapModel::light_ambient},
    {"light.diffuse", &MapModel::light_diffuse},
    {"light.direction", &MapModel::light_direction},
    {"drawDistance.change", &MapModel::draw_distances},
    {"speedlimit", &MapModel::speed_limit_rows},
    {"section.begin", &MapModel::section_begins},
    {"section.speedLimit", &MapModel::section_speed_limits},
    {"creator.message", &MapModel::creator_messages},
}};

template <typename Model>
auto inspector_rows_for_kind(Model& model, std::string_view row_kind)
    -> decltype(&model.structure_models) {
    for (const auto& rows : k_edit_metadata_table_rows) {
        if (rows.editable && row_kind == rows.label) return &(model.*rows.member);
    }
    return nullptr;
}

bool find_row_index_by_edit_id(const std::vector<TableRow>& rows,
                               const std::string& edit_id,
                               size_t& row_index);

struct TrackPoint {
    double d = 0.0;
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double theta = 0.0;
    double radius = 0.0;
    double gradient = 0.0;
};

struct Section {
    double start = 0.0;
    double end = 0.0;
    double value = 0.0;
    std::string label;
};

struct PlanStation {
    Station station;
    double x = 0.0;
    double y = 0.0;
    size_t row_index = 0;
    std::string mileage_label;
};

struct PlanSpeed {
    double d = 0.0;
    double x = 0.0;
    double y = 0.0;
    double theta = 0.0;
    bool has_speed = false;
    double speed = 0.0;
    std::string edit_id;
    size_t row_index = 0;
    std::string label;
};

struct PlanCurveInterpolateMarker {
    double d = 0.0;
    double x = 0.0;
    double y = 0.0;
    double theta = 0.0;
    double radius = 0.0;
    std::string edit_id;
    size_t row_index = std::numeric_limits<size_t>::max();
    std::string label;
};

struct PlanMarker {
    double d = 0.0;
    double x = 0.0;
    double y = 0.0;
    std::string label;
    std::string edit_id;
    size_t row_index = 0;
};

using PlanCurveParameterMarker = PlanMarker;

struct OtherTrackChangeMarker : PlanMarker {
    size_t track_index = 0;
    double elevation = 0.0;
};

enum class OtherTrackDragSurface { Plan, Profile, Scene };

using OtherTrackDragFields = std::array<std::optional<double>, 3>;

struct OtherTrackDraft {
    OtherTrackDragFields fields;
    std::uint64_t revision = 0;
    std::string plan_label;
    std::string scene_label;
};

struct OtherTrackDrag {
    OtherTrackDragSurface surface;
    size_t row_index;
    std::string edit_id;
    OtherTrackDragFields start;
    std::optional<OtherTrackDraft> previous;
    ImVec2 mouse;
    double distance_per_pixel = 0.0;
    double height_per_pixel = 0.0;
    size_t segment = 0;
    std::pair<double, double> plan_pointer_origin{};
};

struct OtherTrackPreview {
    Matrix points;
    double first = 0.0;
    double last = 0.0;
    std::vector<std::pair<std::string, double>> moved_markers;
    std::vector<std::pair<std::string, std::string>> marker_labels;
};

struct OtherTrackPreviewResult {
    std::uint64_t source_revision = 0;
    std::uint64_t draft_revision = 0;
    std::map<size_t, OtherTrackPreview> tracks;
};

using PlanStructureMarker = PlanMarker;
using PlanRepeaterMarker = PlanMarker;
using PlanSignalMarker = PlanMarker;
using PlanSectionMarker = PlanMarker;
using PlanBeaconMarker = PlanMarker;
using PlanPreTrainMarker = PlanMarker;
using PlanIrregularityMarker = PlanMarker;
using PlanMapSoundMarker = PlanMarker;
using PlanMapSound3DMarker = PlanMarker;
using PlanRollingNoiseMarker = PlanMarker;
using PlanFlangeNoiseMarker = PlanMarker;
using PlanJointNoiseMarker = PlanMarker;
using PlanBackgroundMarker = PlanMarker;
using PlanAdhesionMarker = PlanMarker;
using PlanCabIlluminanceMarker = PlanMarker;
using PlanFogMarker = PlanMarker;
using PlanLegacyFogMarker = PlanMarker;
using PlanDrawDistanceMarker = PlanMarker;

struct PlanOtherTrainStopMarker {
    double d = 0.0;
    double x = 0.0;
    double y = 0.0;
    double theta = 0.0;
    std::string label;
    std::string edit_id;
    size_t row_index = 0;
    size_t definition_row_index = 0;
    bool reverse_direction = false;
};
enum class PlanMarkerKind {
    None,
    Station,
    Structure,
    Repeater,
    Signal,
    Section,
    Beacon,
    PreTrain,
    OtherTrainStop,
    Irregularity,
    MapSound,
    MapSound3D,
    RollingNoise,
    FlangeNoise,
    JointNoise,
    Background,
    Adhesion,
    CabIlluminance,
    Fog,
    LegacyFog,
    DrawDistance,
    SpeedLimit,
    Curve,
    Gradient,
    CurveGauge,
    CurveCenter,
    CurveFunction,
    OtherTrackChange
};

struct PlanMarkerSelection {
    PlanMarkerKind kind = PlanMarkerKind::None;
    size_t row_index = 0;

    bool matches(PlanMarkerKind other_kind, size_t other_row_index) const {
        return kind == other_kind && row_index == other_row_index;
    }

    void clear() {
        kind = PlanMarkerKind::None;
        row_index = 0;
    }
};

struct PlanContextMenuEntry {
    PlanMarkerKind kind = PlanMarkerKind::None;
    size_t row_index = 0;
    std::string edit_id;
    std::string row_kind;
    std::optional<OwnTrackEditMarker> own_track_marker;
};

struct PlanContextSourceInfo {
    std::string file_position;
    std::string statement;
};

struct PlanRepeaterSegment {
    struct Chunk {
        std::vector<TrackPoint> points;
        double d_min = 0.0;
        double d_max = 0.0;
        double x_min = 0.0;
        double y_min = 0.0;
        double x_max = 0.0;
        double y_max = 0.0;
        bool bounds_valid = false;
    };

    std::vector<Chunk> chunks;
    TrackPoint first_point;
    TrackPoint last_point;
    double d_min = 0.0;
    double d_max = 0.0;
    double x_min = 0.0;
    double y_min = 0.0;
    double x_max = 0.0;
    double y_max = 0.0;
    bool endpoints_valid = false;
    bool bounds_valid = false;
};

struct RepeaterOverlayRow {
    std::optional<PlanRepeaterMarker> begin_marker;
    std::optional<PlanRepeaterMarker> end_marker;
    PlanRepeaterSegment segment;
};

struct OtherTrainPathOverlay {
    std::vector<TrackPoint> points;
    std::string label;
    size_t definition_row_index = 0;
    double d_min = 0.0;
    double d_max = 0.0;
    bool reverse_direction = false;
};

struct PlanData {
    std::vector<TrackPoint> own;
    size_t visible_repeater_count = 0;
    std::vector<PlanStation> stations;
    std::vector<PlanSpeed> speedlimits;
    std::vector<PlanStructureMarker> structure_markers;
    std::vector<PlanRepeaterMarker> repeater_markers;
    std::vector<PlanSignalMarker> signal_markers;
    std::vector<PlanSectionMarker> section_markers;
    std::vector<PlanBeaconMarker> beacon_markers;
    std::vector<PlanPreTrainMarker> pretrain_markers;
    std::vector<PlanOtherTrainStopMarker> other_train_stop_markers;
    std::vector<OtherTrainPathOverlay> other_train_paths;
    std::vector<PlanIrregularityMarker> irregularity_markers;
    std::vector<PlanMapSoundMarker> map_sound_markers;
    std::vector<PlanMapSound3DMarker> map_sound_3d_markers;
    std::vector<PlanRollingNoiseMarker> rolling_noise_markers;
    std::vector<PlanFlangeNoiseMarker> flange_noise_markers;
    std::vector<PlanJointNoiseMarker> joint_noise_markers;
    std::vector<PlanBackgroundMarker> background_markers;
    std::vector<PlanAdhesionMarker> adhesion_markers;
    std::vector<PlanCabIlluminanceMarker> cab_illuminance_markers;
    std::vector<PlanFogMarker> fog_markers;
    std::vector<PlanLegacyFogMarker> legacy_fog_markers;
    std::vector<PlanDrawDistanceMarker> draw_distance_markers;
    std::vector<PlanCurveParameterMarker> curve_gauge_markers;
    std::vector<PlanCurveParameterMarker> curve_center_markers;
    std::vector<PlanCurveParameterMarker> curve_function_markers;
    std::vector<OwnTrackEditMarker> curve_edit_markers;
    std::vector<OwnTrackEditMarker> gradient_edit_markers;
    std::vector<Section> curve_sections;
    std::vector<Section> transition_sections;
    std::vector<PlanCurveInterpolateMarker> curve_interpolate_markers;
    std::vector<OtherTrackChangeMarker> other_track_change_markers;
    double origin_angle = 0.0;
    double xmin = -1.0;
    double ymin = -1.0;
    double xmax = 1.0;
    double ymax = 1.0;
};

struct ProfileOther {
    size_t track_index = 0;
    std::string key;
    std::vector<double> x;
    std::vector<double> y;
    ImVec4 color;
};

struct LabelPoint {
    double x = 0.0;
    double y = 0.0;
    std::string text;
};

struct ProfileData {
    std::vector<double> own_x;
    std::vector<double> own_y;
    std::vector<double> curve_x;
    std::vector<double> curve_y;
    std::vector<ProfileOther> other;
    std::vector<Station> stations;
    std::vector<std::string> station_mileage_labels;
    std::vector<LabelPoint> gradient_points;
    std::vector<LabelPoint> gradient_labels;
    std::vector<LabelPoint> radius_labels;
    std::vector<OwnTrackEditMarker> gradient_edit_markers;
    std::vector<OtherTrackChangeMarker> other_track_changes;
    double ymin = -5.0;
    double ymax = 5.0;
};

struct TextureImage {
    ID3D11ShaderResourceView* srv = nullptr;
    std::vector<unsigned char> pixels_rgba;
    int width = 0;
    int height = 0;
    double brightness = 100.0;
    std::string path;

    void release();
};

enum class LogSeverity : std::uint8_t {
    Info,
    Warning,
    Error,
};

struct LogLine {
    std::string text;
    LogSeverity severity = LogSeverity::Info;
};

struct WindowVisibilitySettings {
    bool show_othertracks_window = true;
    bool show_station_list_window = false;
    bool show_structures_window = false;
    bool show_structures_between_window = false;
    bool show_structure_models_window = false;
    bool show_other_trains_window = false;
    bool show_sound_list_window = false;
    bool show_sound_3d_list_window = false;
    bool show_repeaters_window = false;
    bool show_signal_aspects_window = false;
    bool show_signals_window = false;
    bool show_sections_window = false;
    bool show_variables_window = false;
    bool show_creator_messages_window = false;
    bool show_beacons_window = false;
    bool show_irregularities_window = false;
    bool show_map_sounds_window = false;
    bool show_map_sound_3d_window = false;
    bool show_rolling_noises_window = false;
    bool show_flange_noises_window = false;
    bool show_joint_noises_window = false;
    bool show_backgrounds_window = false;
    bool show_adhesions_window = false;
    bool show_cab_illuminance_window = false;
    bool show_fogs_window = false;
    bool show_legacy_fogs_window = false;
    bool show_lighting_window = false;
    bool show_draw_distances_window = false;
    bool show_speed_limits_window = false;
    bool show_file_structure_window = false;
    bool show_console_window = true;
    bool show_plots_window = true;
    bool show_model_preview_window = true;
    bool show_scene_preview_window = true;

    bool operator==(const WindowVisibilitySettings& other) const;

    bool operator!=(const WindowVisibilitySettings& other) const {
        return !(*this == other);
    }
};

inline constexpr bool k_default_station_aux_info_visible = true;
inline constexpr bool k_default_non_station_aux_info_visible = false;

struct View2DSettings {
    bool show_stations = k_default_station_aux_info_visible;
    bool show_station_names = k_default_station_aux_info_visible;
    bool show_station_mileage = k_default_station_aux_info_visible;
    bool show_gradient_pos = true;
    bool show_gradient_values = true;
    bool show_curve_values = k_default_non_station_aux_info_visible;
    bool show_curve_gauge_markers = k_default_non_station_aux_info_visible;
    bool show_curve_center_markers = k_default_non_station_aux_info_visible;
    bool show_curve_function_markers = k_default_non_station_aux_info_visible;
    bool show_profile_other = false;
    bool show_speedlimits = k_default_non_station_aux_info_visible;
    bool show_section_markers = k_default_non_station_aux_info_visible;
    bool show_irregularity_markers = k_default_non_station_aux_info_visible;
    bool show_beacon_markers = k_default_non_station_aux_info_visible;
    bool show_pretrain_markers = k_default_non_station_aux_info_visible;
    bool show_map_sound_markers = k_default_non_station_aux_info_visible;
    bool show_map_sound_3d_markers = k_default_non_station_aux_info_visible;
    bool show_rolling_noise_markers = k_default_non_station_aux_info_visible;
    bool show_flange_noise_markers = k_default_non_station_aux_info_visible;
    bool show_joint_noise_markers = k_default_non_station_aux_info_visible;
    bool show_background_markers = k_default_non_station_aux_info_visible;
    bool show_adhesion_markers = k_default_non_station_aux_info_visible;
    bool show_cab_illuminance_markers = k_default_non_station_aux_info_visible;
    bool show_fog_markers = k_default_non_station_aux_info_visible;
    bool show_draw_distance_markers = k_default_non_station_aux_info_visible;
    bool show_profile_graph = true;
    bool show_radius_graph = true;
    bool show_background_image = true;
    int mode = 0;
    int grid_mode = 0;

    bool operator==(const View2DSettings& other) const;

    bool operator!=(const View2DSettings& other) const {
        return !(*this == other);
    }
};

struct View3DSettings {
    bool show_scene_owntrack_markers = k_default_non_station_aux_info_visible;
    bool show_scene_current_position_on_plan = k_default_non_station_aux_info_visible;
    bool scene_fog_enabled = k_default_scene_fog_enabled;
    bool scene_map_draw_distance_enabled = k_default_scene_map_draw_distance_enabled;
    bool scene_auto_load_on_map_open = k_default_scene_auto_load_on_map_open;
    int scene_draw_distance_m = k_default_scene_draw_distance_m;
    int scene_edit_component_size_percent = k_default_scene_edit_component_size_percent;
    int scene_camera_speed_percent = k_default_scene_camera_speed_percent;
    bool scene_performance_warning_enabled = k_default_scene_performance_warning_enabled;
    int scene_instance_warning_threshold = k_default_scene_instance_warning_threshold;
    int scene_instance_critical_warning_threshold =
        k_default_scene_instance_critical_warning_threshold;

    bool operator==(const View3DSettings& other) const;

    bool operator!=(const View3DSettings& other) const {
        return !(*this == other);
    }
};

struct UserSettings {
    Language language = Language::Zh;
    float font_size = k_default_font_size;
    float ui_component_size = k_default_ui_component_size;
    float marker_size_percent = k_default_marker_size_percent;
    CanvasLineWidthSettings canvas_line_widths;
    ImVec4 theme_color = default_theme_color();
    bool edit_mode_enabled = false;
    bool edit_mode_warning_suppressed = false;
    WindowVisibilitySettings window_visibility;
    View2DSettings view_2d;
    View3DSettings view_3d;
    std::filesystem::path path;
};

struct TableFindState {
    std::string query;
    std::string committed;
    std::vector<size_t> matches;
    std::vector<unsigned char> row_matches;
    std::vector<unsigned char> unused_row_matches;
    size_t unused_count = 0;
    size_t unused_total = 0;
    int current = -1;
    int scroll_row = -1;
    bool has_run = false;
    bool exact = false;
    bool panel_expanded = true;
    bool unused_has_run = false;
    std::uint64_t draft_revision = 0;
};

enum class MapElementNumericConstraint {
    None,
    Finite,
    Tilt,
    Door,
    CurveFunction,
    Truncate3,
    Negative,
    Positive,
};

struct MapElementNumericChoice {
    int value;
    const char* description_key;
};

struct MapElementNumericChoiceSet {
    const MapElementNumericChoice* choices = nullptr;
    size_t count = 0;
};

struct NewElementFieldSpec {
    const char* key;
    const char* label;
    MapElementNumericConstraint constraint = MapElementNumericConstraint::None;
    bool required = true;
    const char* default_value = "";
    bool optional_insertion_argument = false;
};

enum class NewElementTemplateCategory {
    Scenery,
    Station,
    TrackGeometry,
    OtherTrack,
    OtherTrain,
    Signal,
    Sound,
    Effects,
    Other,
};

struct NewElementTemplate {
    const char* id;
    NewElementTemplateCategory category;
    int category_order = 0;
    std::string_view row_kind;
    std::string_view method;
    const char* syntax;
    const char* usage_key;
    bool section_values = false;
    std::vector<NewElementFieldSpec> fields;
    bool fixed_distance_zero = false;
};

enum class MapElementKeySource {
    None,
    Structure,
    Track,
    Sound,
    Sound3D,
    SignalAspect,
    Train,
};

struct MapElementEditFieldState {
    std::string key;
    std::string backend_key;
    std::string target_edit_id;
    std::string expected_source_hash;
    std::string label;
    std::string original_value;
    std::string source_distance_string;
    std::string value;
    MapElementNumericConstraint numeric_constraint = MapElementNumericConstraint::None;
    MapElementKeySource key_source = MapElementKeySource::None;
    bool required = true;
    bool read_only = false;
    bool disabled = false;
    // New-element templates use this to make a trailing source argument
    // optional without introducing a second form-state model.
    bool optional_insertion_argument = false;
    bool requires_signal_full_form = false;
};

struct LightingStatementEditState {
    std::string edit_id;
    std::string row_kind;
    std::string expected_source_hash;
    std::vector<MapElementEditFieldState> fields;
};

struct LightingEditState {
    LightingStatementEditState ambient;
    LightingStatementEditState diffuse;
    LightingStatementEditState direction;
};

struct MapElementPendingChange {
    std::string change_id;
    std::string edit_id;
    std::string row_kind;
    std::string operation = "update";
    std::map<std::string, std::string> field_changes;
    std::string replacement_statement;
    std::string target_file_path;
    std::string expected_source_hash;
    std::string insert_before_edit_id;
    std::uint64_t source_insert_order = 0;
    std::string distance_resolution_key;
    std::string distance_boundary_token;
    std::string distance_expression;
    std::string repeater_pair_id;
    bool confirm_environment_mismatch = false;
    bool confirm_repeater_change_point = false;
};

using MapEditLedger = std::map<std::string, MapElementPendingChange>;

struct MapEditLedgerEntry {
    std::string id;
    std::optional<MapElementPendingChange> before;
    std::optional<MapElementPendingChange> after;
};

using MapEditStep = std::vector<MapEditLedgerEntry>;

struct MapElementPreviewSnapshot {
    std::string row_kind;
    TableRow row;
    size_t row_index = 0;
    std::optional<OtherTrackControl> other_track_control;
};

struct RepeaterInspectorDraft {
    bool coordinate_offsets_enabled = false;
    std::vector<std::pair<std::string, std::string>> fields;
};

// Each Properties/Edit window owns one session. The current UI presents one
// window, but keeping Repeater drafts here avoids a process-global draft cache
// when independent inspector windows are added later.
struct MapElementInspectorSessionState {
    std::map<std::string, RepeaterInspectorDraft> repeater_drafts;
};

struct SceneRotationDraft {
    std::string field_key;
    std::string start_text;
    double start_degrees = 0.0;
};

struct MapElementInspectorState {
    bool open = false;
    std::string edit_id;
    std::string row_kind;
    size_t model_row_index = std::numeric_limits<size_t>::max();
    std::uint64_t model_row_source_revision = 0;
#ifndef NDEBUG
    std::uint64_t model_row_cache_scans = 0;
#endif
    std::string source_file;
    std::string source_file_name;
    std::string expected_source_hash;
    std::string source_distance_string;
    int line = 0;
    int column = 0;
    std::string raw_statement;
    std::string statement_kind;
    std::string end_source_file;
    std::string end_source_file_name;
    std::string end_expected_source_hash;
    std::string end_source_distance_string;
    std::string end_raw_statement;
    int end_line = 0;
    int end_column = 0;
    std::string repeater_boundary_kind;
    std::string repeater_previous_begin_edit_id;
    std::string repeater_next_begin_edit_id;
    size_t repeater_scene_row_index = 0;
    bool repeater_has_multiple_begins = false;
    bool source_zero_offset_method = false;
    bool coordinate_offsets_enabled = false;
    bool coordinate_offset_discard_prompt_requested = false;
    double reviewed_z_offset = 0.0;
    std::optional<double> pending_z_rebase;
    bool source_signal_short_form = false;
    bool signal_full_form_conversion_draft = false;
    bool signal_full_form_prompt_requested = false;
    std::string pending_signal_full_form_field;
    std::string pending_signal_full_form_value;
    std::optional<Canvas3DPlacementGizmoMode> scene_gizmo_mode;
    std::optional<SceneRotationDraft> scene_rotation_draft;
    std::optional<std::pair<std::string, std::string>> scene_translation_draft;
    std::vector<MapElementEditFieldState> fields;
    std::vector<std::string> owned_edit_ids;
    std::vector<std::string> repeater_chain_edit_ids;
    std::vector<std::string> repeater_structure_keys_original;
    std::vector<std::string> section_values_original;
    MapElementInspectorSessionState session;
};

struct MapElementInspectorRequest {
    std::string edit_id;
    std::string row_kind;
    std::string source_file;
    int line = 0;
    int column = 0;
    std::map<std::string, std::string> field_values;
    std::optional<MapElementInspectorSessionState> inspector_session;

    MapElementInspectorRequest() = default;
    MapElementInspectorRequest(std::string requested_edit_id, std::string requested_row_kind)
        : edit_id(std::move(requested_edit_id)), row_kind(std::move(requested_row_kind)) {}
};

struct WizardUsageLayout {
    ImFont* font = nullptr;
    float font_size = 0.0f;
    float width = 0.0f;
    float dpi = 0.0f;
    std::unordered_map<std::string, std::vector<std::string>> lines;
};

struct NewElementWizardState {
    WizardUsageLayout usage_layout;
    bool open = false;
    int selected_template = 0;
    std::string target_file_path;
    bool target_candidates_built = false;
    std::vector<std::string> target_file_candidates;
    int built_template = -1;
    std::string built_target_file;
    std::optional<double> distance_prefill;
    bool repeater_add_begin = true;
    bool repeater_add_end = true;
    bool repeater_change_point_prompt_requested = false;
    bool repeater_extra_end_prompt_requested = false;
    bool confirm_repeater_change_point_once = false;
    bool own_track_add_start = true;
    bool own_track_add_end = true;
    bool own_track_start_add_transition = true;
    bool own_track_end_add_transition = true;
    bool own_track_curve_add_cant = true;
    std::optional<MapElementInspectorRequest> return_inspector_request;
    bool close_after_successful_apply = false;
    bool apply_then_open_created_element = false;
    bool awaiting_validation = false;
    MapElementInspectorState form;
};

enum class NewFileKind : std::uint8_t {
    Map,
    Structure,
    Signal,
    Sound,
    Sound3D,
    Station,
    Scenario,
    Project,
};

// Wizard draft for the eight official BveTs Scenario 2.00 fields. Empty
// values omit their rows. Route/Vehicle use one candidate with default weight
// 1; Image is a single path. Weighted multi-candidate editing belongs to the
// Scenario File tab, not to file creation.
struct NewFileScenarioDraft {
    std::string title;
    std::string route;
    std::string route_title;
    std::string vehicle;
    std::string vehicle_title;
    std::string author;
    std::string image;
    std::string comment;
};

struct NewFileWizardState {
    WizardUsageLayout usage_layout;
    bool open = false;
    int selected_template = 0;
    bool use_csv_extension = false;
    bool target_candidates_built = false;
    std::vector<std::string> target_file_candidates;
    std::string target_file_path;
    std::string file_name;
    std::string project_name;
    std::string directory;
    NewFileScenarioDraft scenario_draft;
};

struct NewFileCreateRequest {
    NewFileKind kind = NewFileKind::Map;
    std::string file_name;
    std::string directory;
    std::string target_file_path;
    bool use_csv_extension = false;
    bool load_after_create = false;
    NewFileScenarioDraft scenario_draft;
};

enum class RepeaterDeleteMode {
    EntireChain,
    ChangePoint,
    TrimToChangePoint,
    StartFromChangePoint,
};

struct MapElementDeleteRequest {
    std::string edit_id;
    std::string row_kind;
    RepeaterDeleteMode repeater_mode = RepeaterDeleteMode::EntireChain;
};

// Deferred "change included file" request from the file structure diagram.
// The parent file owns the include statement; the node path only feeds the
// file picker's initial directory.
struct IncludeFileChangeRequest {
    std::string edit_id;
    std::string node_absolute_path;
};

// Deferred import/new-child-map request from a file structure node. The
// selected node is the physical source file that receives the new Include.
struct IncludeFileInsertRequest {
    std::string target_file_path;
    bool create_new_file = false;
};

struct ResourceListFileChangeRequest {
    ResourceListKind kind = ResourceListKind::Structure;
    std::string edit_id;
    std::string source_file_path;
    std::string current_evaluated_path;
    std::string current_resolved_path;
    std::string selected_source_path;
    std::string selected_resolved_path;
    std::string fallback_reason;
    bool confirmed_discard = false;
};

struct OtherTrackRenameState {
    bool popup_requested = false;
    std::string source_key;
    std::string draft_key;
    std::string apply_key;
};

struct ScenarioRoutePickItem {
    std::string route_text;
    std::string resolved_path;
};

struct BackgroundHistory;

// Only view preferences cross a document reset; geometry stays in MapModel.
struct MapViewRestoreState {
    struct OtherTrackSettings {
        bool visible;
        ImVec4 color;
        double range_min;
        double range_max;
    };
    std::map<std::string, OtherTrackSettings> other_tracks;
    using OtherTrainDefinitionKey = std::array<std::string, 6>;
    std::string other_train_map_key;
    std::map<OtherTrainDefinitionKey, std::vector<unsigned char>> other_train_visibility;
    bool has_cp = false;
    std::array<double, 3> cp{0.0, 0.0, 25.0};
    View2D plan_view;
    std::optional<double> measure_distance;
    std::string measure_text;
};

// Pending multi-candidate Route choice for one opened BVE Scenario file.
// The dialog shows each candidate's original relative-path text while the
// load itself always uses the resolved absolute map path.
struct ScenarioRoutePickState {
    bool popup_requested = false;
    bool notify_creator_messages = false;
    std::string scenario_path;
    std::vector<ScenarioRoutePickItem> items;
    int selected = 0;
    bool preserve_settings = false;
    bool record_history = false;
    std::shared_ptr<BackgroundHistory> background_to_restore;
    bool preserve_scene_preview_models = false;
    bool preserve_scene_preview_camera = false;
    std::optional<MapViewRestoreState> view_to_restore;
};

struct ScenarioPreviewPath {
    std::string path;
    double weight = 1.0;
    bool has_explicit_weight = false;
};

// App-owned copy of a maploader Scenario snapshot. It remains independent of
// the map handle so a Scenario with no usable Route can still be previewed.
struct ScenarioPreview {
    std::string source_hash;
    uint32_t present_fields = 0;
    std::string title;
    std::vector<ScenarioPreviewPath> routes;
    std::string route_title;
    std::vector<ScenarioPreviewPath> vehicles;
    std::string vehicle_title;
    std::string author;
    std::string image;
    std::string comment;
};

struct KvScenarioSnapshot;
struct KvStringRef;
std::optional<std::string_view> snapshot_string_view(
    const char* data, std::uint64_t size, KvStringRef reference);
ScenarioPreview hydrate_scenario_snapshot(const KvScenarioSnapshot& snapshot);

bool map_element_inspector_field_forced_read_only(
    std::string_view row_kind, std::string_view field_key) noexcept;

struct InspectorTargetMetadata {
    std::string row_kind;
    size_t row_index = 0;
    int elements_for_statement = 0;
    std::string statement_kind;
    std::string source_hash;
    std::string expected_source_hash;
    EditSourceInfo source;
    std::string raw_statement;
    std::string raw_arguments;
    std::string source_distance_string;
    double distance_value = 0.0;
    uint32_t flags = 0;
};

std::optional<InspectorTargetMetadata> resolve_inspector_target_metadata(
    void* handle, const std::string& edit_id,
    const std::string& expected_row_kind,
    std::string* error_message = nullptr);

bool apply_committed_edit_report_to_model(MapModel& model,
                                          const KvEditReportSnapshot& report,
                                          std::string& error_message);

struct DistanceResolutionChoice {
    std::string boundary_token;
    std::string distance_expression;
    bool confirm_environment_mismatch = false;
};

enum class DistanceResolutionPhase {
    None,
    ConfirmAction,
    EditExpression,
    SelectBoundary,
};

struct DistanceResolutionWorkflowState {
    DistanceResolutionPhase phase = DistanceResolutionPhase::None;
    bool popup_requested = false;
    bool retry_requested = false;
    DistanceResolutionRequest request;
    std::map<std::string, MapElementPendingChange> candidate_changes;
    std::optional<MapElementInspectorRequest> reload_request;
    bool applying_delete = false;
    bool applying_plan_alignment = false;
    std::string origin_edit_id;
    // The other groups' manual choices are part of this context. A failed
    // expression at one boundary must not reject it at another boundary.
    std::string attempt_context;
    std::string submitted_choice_key;
    std::array<char, 1024> expression_buffer{};
};

struct DistanceResolutionAttemptHistory {
    // Stable source hashes and structured batch fields; reset/replay revisions
    // change during retries and therefore cannot identify this operation.
    std::string operation_key;
    std::map<std::string, std::set<std::string>> rejected_choices;
};

// A target slot is one physical source line. Its payload can come from another
// slot after a row move; this lets the typed-edit layer replace the target with
// the source row's full raw template while retaining stable target edit IDs.
inline constexpr std::array<const char*, 13> k_station_list_field_names = {
    "stationKey", "stationName", "arrivalTime", "depertureTime", "stoppageTime",
    "defaultTime", "signalFlag", "alightingTime", "passengers", "arrivalSoundKey",
    "depertureSoundKey", "doorReopen", "stuckInDoor"
};

inline constexpr std::array<const char*, 2> k_structure_model_field_names = {
    "structureKey", "filePath"
};

inline constexpr std::array<const char*, 3> k_sound_file_field_names = {
    "soundKey", "filePath", "bufferCount"
};

struct EditableListSpec {
    const char* row_kind = "";
    const char* change_prefix = "";
    const char* const* field_names = nullptr;
    size_t field_count = 0;
    size_t cache_column_offset = 0;
    int path_field = -1;
    bool numbered_structure_key_fields = false;
};

inline constexpr EditableListSpec k_station_definition_edit_spec = {
    "station.list", "station-list-", k_station_list_field_names.data(),
    k_station_list_field_names.size(), 0, -1, false
};
inline constexpr EditableListSpec k_structure_model_edit_spec = {
    "structure.model", "structure-model-", k_structure_model_field_names.data(),
    k_structure_model_field_names.size(), 1, 1, false
};
inline constexpr EditableListSpec k_sound_list_edit_spec = {
    "sound.list", "sound-list-", k_sound_file_field_names.data(),
    k_sound_file_field_names.size(), 1, 1, false
};
inline constexpr EditableListSpec k_sound_3d_list_edit_spec = {
    "sound3D.list", "sound3d-list-", k_sound_file_field_names.data(),
    k_sound_file_field_names.size(), 1, 1, false
};
inline constexpr EditableListSpec k_signal_aspect_edit_spec = {
    "signal.aspect", "signal-aspect-", nullptr, 0, 1, -1, true
};

struct EditableListDraftRow {
    std::string target_edit_id;
    std::string local_draft_id;
    std::string target_source_file;
    int target_line = 0;
    int target_column = 0;
    std::vector<std::string> original_values;
    std::string payload_edit_id;
    std::string payload_source_file;
    int payload_line = 0;
    int payload_column = 0;
    std::string payload_raw_statement;
    std::vector<std::string> values;
    std::string resolved_path;
    bool inserted = false;
    bool deleted = false;
    size_t primary_structure_field_count = 0;
    size_t secondary_structure_field_count = 0;
    size_t original_primary_structure_field_count = 0;
    size_t original_secondary_structure_field_count = 0;
    bool secondary_row_deleted = false;
    bool secondary_row_added = false;
    std::vector<std::string> original_comments;
    std::vector<std::string> comments;
    std::string glare_comment_tooltip;
};

struct EditableListEditState {
    int selected_row = -1;
    int selected_column = -1;
    bool selected_secondary_row = false;
    int editing_column = -1;
    std::string editing_edit_id;
    std::string editing_baseline;
    std::string edit_buffer;
    bool edit_buffer_fresh = false;
    bool rows_initialized = false;
    std::uint64_t next_local_draft_id = 1;
    std::uint64_t revision = 0;
    std::optional<std::uint64_t> submitted_revision;
    std::vector<EditableListDraftRow> rows;
    std::vector<EditableListDisplayRow> display_rows;
    size_t structure_key_columns = 0;
};

enum class SignalAspectColumnAction { Append, RemoveLast, TrimTrailing, AlignAll };
inline constexpr size_t k_signal_aspect_visible_key_limit = 509;

struct SignalAspectColumnTarget {
    std::string edit_id;
    bool secondary = false;
    size_t original_count = 0;
    size_t new_count = 0;
    std::string last_value;
    std::string payload_edit_id;
    std::string aspect_key;
};

struct SignalAspectColumnConfirmation {
    std::vector<SignalAspectColumnTarget> targets;
    bool popup_requested = true;
    bool all_rows = false;
    size_t populated_cells = 0;
    bool includes_hidden_cells = false;
};

// A context-menu action that changes editable-list draft structure. Actions are
// recorded during table rendering and executed after EndTable() because
// inserting/moving/erasing draft rows would invalidate pointers the render
// loop is still using.
struct DeferredEditableListAction {
    enum class Kind {
        InsertAbove,
        InsertBelow,
        MoveUp,
        MoveDown,
        ClearCell,
        DeleteRow,
        ChooseFile,
        AddGlare,
        DeleteGlare,
        AppendSignalCell,
        RemoveLastSignalCell,
        TrimSignalCells,
        EditComment,
        DeleteComment,
    };
    EditableListEditState* edit = nullptr;
    const EditableListSpec* spec = nullptr;
    Kind kind = Kind::InsertBelow;
    int visible_row = -1;
    int field_column = -1;
    bool select_secondary = false;
    int display_column = -1;
    size_t comment_index = 0;
};

struct EditableListCommentDialog {
    EditableListEditState* edit;
    const EditableListSpec* spec;
    std::string edit_id;
    size_t comment_index;
    std::string text;
    bool popup_requested = true;
};

const std::string& resource_list_comment(const std::vector<std::string>& comments,
                                         size_t index);
std::string make_glare_comment_tooltip(const std::vector<std::string>& comments);
bool editable_list_row_has_draft(const EditableListDraftRow& row);
const std::string& editable_list_row_identity(const EditableListDraftRow& row);
std::string editable_list_field_name(const EditableListSpec& spec,
                                     size_t field_index);
bool move_editable_list_draft_row(
    std::vector<EditableListDraftRow>& rows,
    int visible_row, int direction);
bool clear_editable_list_draft_cell(
    std::vector<EditableListDraftRow>& rows,
    int visible_row, int column);
bool delete_editable_list_draft_row(
    std::vector<EditableListDraftRow>& rows,
    int visible_row);
void rebuild_editable_list_display_rows(
    EditableListEditState& edit,
    const EditableListSpec& spec);
bool build_editable_list_pending_changes(
    const EditableListSpec& spec,
    const std::vector<EditableListDraftRow>& rows,
    const std::map<std::string, MapElementPendingChange>& existing_changes,
    const std::map<std::string, MapElementPreviewSnapshot>& original_rows,
    std::map<std::string, MapElementPendingChange>& candidate_changes,
    std::string& error_message);

struct BackgroundHistory {
    bool has_image = false;
    std::string image_path;
    double x = 0.0;
    double y = 0.0;
    double width = 0.0;
    double height = 0.0;
    double rotation_deg = 0.0;
    double brightness = 100.0;
};

struct RecentMapEntry {
    std::string path;
    BackgroundHistory background;
};

struct CreatorMessageHistory {
    std::string path;
    bool has_messages = false;
    bool suppressed = false;
};

struct HistoryState {
    std::vector<RecentMapEntry> recent_maps;
    std::vector<CreatorMessageHistory> creator_messages;
};

struct CreatorMessageDraft {
    std::string edit_id;
    std::string original_content;
    std::string content;
    bool deleted = false;
};

struct OtherTrainEnableDraft {
    std::optional<std::string> time;
    std::optional<std::string> distance;
    std::uint64_t revision = 0;
};

struct CreatorMessageCellEdit {
    std::string edit_id;
    std::string baseline;
    std::string buffer;
    bool fresh = false;
};

struct CreatorMessagePopupState {
    bool requested = false;
    bool suppressed = false;
    size_t index = 0;
    std::string map_path;
    std::vector<std::string> contents;
};

struct MapHandleDeleter {
    void operator()(void* handle) const;
};
using MapHandle = std::unique_ptr<void, MapHandleDeleter>;

class App {
public:
    using GuiTiming = kme::timing::GuiTiming;
#ifndef NDEBUG
    static int run_debug_headless_edit_benchmark(const HeadlessEditBenchmarkOptions& options);
    static int run_debug_headless_creator_message(const HeadlessCreatorMessageOptions& options);
#endif
    explicit App(ID3D11Device* device, UserSettings settings, float dpi_scale, bool viewports_enabled, bool has_saved_layout);
    ~App();

    void render();
    void complete_canvas_image_export();
    // The calling session owns a CanvasImageContext and an initialized COM apartment.
    bool export_canvas_image(const CanvasImageRequest& request, std::string& error);
    friend class CanvasImageRenderer;
    void add_log_at(std::string_view source_path, std::string text);
    void add_log_at(std::string_view source_path, LogSeverity severity, std::string text);
    void add_forwarded_log(std::string text);
    void append_log(LogSeverity severity, std::string text);
    void refresh_diagnostics_snapshot();
    void request_exit();
    void enable_live_map_edits() { live_map_edits_ = true; }
    bool on_frame_presented();
    std::uint32_t idle_wait_timeout_ms() const;
    void service_pending_persistence(const std::filesystem::path& layout_path);
#ifndef NDEBUG
    static int run_debug_headless_canvas_export(const std::string& path,
                                                 const std::string& output_dir,
                                                 const std::string& output_path);
    static int run_debug_headless_plan_benchmark(const std::string& path, int frames,
                                                 double unit_distance, double pan_pixels,
                                                 double max_frame_ms, const std::string& output_path,
                                                 bool profile_stages,
                                                 const std::string& interaction);
    static int run_debug_headless_open_benchmark(const HeadlessOpenBenchmarkOptions& options);
    static int run_debug_headless_table_cache_benchmark(
        const HeadlessTableCacheBenchmarkOptions& options);
    static int run_debug_headless_diagnostics_popup_benchmark(
        const HeadlessDiagnosticsPopupBenchOptions& options);
    static int run_debug_headless_scene3d_benchmark(const std::string& path, int frames,
                                                    double unit_distance, double max_frame_ms,
                                                    double window_back_m, double window_forward_m,
                                                    int scene_model_workers,
                                                    bool disable_scene_texture_cache,
                                                    bool profile_stages,
                                                    const std::string& interaction,
                                                    const std::string& output_path);
    static int run_debug_headless_scene_camera_transfer(const std::string& path, double unit_distance,
                                                        bool has_camera_distance, double camera_distance,
                                                        const std::string& output_path);
    static int run_debug_headless_source_anchors(const std::string& path, double unit_distance,
                                                 const std::string& output_path);
    static int run_debug_headless_edit_roundtrip(const std::string& path, double unit_distance,
                                                 const std::string& output_path);
    static int run_debug_headless_own_track_edit(
        const HeadlessOwnTrackEditOptions& options);
    static int run_debug_headless_other_track_edit(
        const HeadlessOtherTrackEditOptions& options);
    static int run_debug_headless_other_track_key_edit(
        const HeadlessOtherTrackKeyEditOptions& options);
    static int run_debug_headless_new_element_edit(
        const HeadlessNewElementEditOptions& options);
    static int run_debug_headless_light_edit(
        const HeadlessLightEditOptions& options);
    static int run_debug_headless_pretrain_edit(
        const HeadlessPreTrainEditOptions& options);
    static int run_debug_headless_legacy_fog_edit(
        const HeadlessLegacyFogEditOptions& options);
    static int run_debug_headless_curve_parameter_edit(
        const HeadlessCurveParameterEditOptions& options);
    static int run_debug_headless_station_put_margin_edit(
        const HeadlessStationPutMarginEditOptions& options);
    static int run_debug_headless_sparse_new_element(
        const HeadlessSparseNewElementOptions& options);
    static int run_debug_headless_auto_insert_diagnostics(
        const HeadlessAutoInsertDiagnosticsOptions& options);
    static int run_debug_headless_resource_list_replace(
        const HeadlessResourceListReplaceOptions& options);
    static int run_debug_headless_resource_list_insert(
        const HeadlessResourceListInsertOptions& options);
    static int run_debug_headless_new_file_wizard(
        const HeadlessNewFileWizardOptions& options);
    static int run_debug_headless_new_project(const HeadlessNewProjectOptions& options);
    static int run_debug_headless_scenario_create(
        const HeadlessScenarioCreateOptions& options);
    static int run_debug_headless_scenario_lifecycle(
        const HeadlessScenarioLifecycleOptions& options);
    static int run_debug_headless_fresh_resource_list_workflow(
        const HeadlessFreshResourceListWorkflowOptions& options);
    static int run_debug_headless_signal_aspect_columns(
        const HeadlessSignalAspectColumnsOptions& options);
    static int run_debug_headless_table_find(const std::string& output_path);
    static bool debug_section_inspector_lifecycle(std::ostream& out);
    static bool debug_curve_interpolate_contract(double unit_distance, std::ostream& out);
    static bool debug_plan_alignment_contract(double unit_distance, std::ostream& out);
    static bool debug_other_track_drag_contract(double unit_distance, std::ostream& out);
    static bool debug_csv_write_failure_contract();
    static bool debug_background_texture_contract(
        ID3D11Device* device, const std::string& image_path, std::ostream& out, bool test_pointer_drag);
    static bool debug_repeater_overview_indices();
    ImVec2 debug_other_track_change_marker_screen_position(
        const OtherTrackChangeMarker& marker, double model_angle,
        ImVec2 origin, ImVec2 size) const;
#endif

private:
#ifndef NDEBUG
    static void debug_check_pending_edit_counts(const std::filesystem::path& map_path,
                                                const std::filesystem::path& other_map_path,
                                                double unit_distance, std::ostream& out);
#endif
    class EditTimingScope {
    public:
        EditTimingScope(App& app, const char* operation)
            : app_(app), activation_(app.begin_edit_timing(operation)) {}
        ~EditTimingScope() { activation_.reset(); app_.end_edit_timing(); }
    private:
        App& app_;
        GuiTiming::Activation activation_;
    };
    GuiTiming::Trace* begin_edit_timing(const char* operation) noexcept;
    GuiTiming::Trace* active_edit_timing() noexcept { return edit_timing_ ? &*edit_timing_ : nullptr; }
    void end_edit_timing() noexcept;
    void finish_edit_timing() noexcept;
    std::optional<GuiTiming::Trace> edit_timing_;
    GuiTiming::Trace last_edit_timing_;
    double last_edit_seconds_ = 0.0;
    unsigned edit_timing_depth_ = 0;
    bool edit_timing_wait_scene_frame_ = false;
    bool edit_timing_started_with_scene_ = false;
    size_t edit_timing_change_count_ = 0;
    std::uint64_t edit_timing_sequence_ = 0;
    std::string_view edit_timing_operation_;
    std::string_view edit_timing_outcome_;
    const char* edit_timing_status_key_ = "status.ready";
    ID3D11Device* device_ = nullptr;
    toolbar_icons::Cache toolbar_icons_;
    float dpi_scale_ = 1.0f;
    bool viewports_enabled_ = false;
    Translation i18n_;
    UserSettings settings_;
    WindowVisibilitySettings window_visibility_;
    View2DSettings view_2d_;
    View3DSettings view_3d_;
    Language lang_ = Language::Zh;
    float font_size_ = k_default_font_size;
    float pending_font_size_ = k_default_font_size;
    float font_size_before_dialog_ = k_default_font_size;
    float ui_component_size_ = k_default_ui_component_size;
    float pending_ui_component_size_ = k_default_ui_component_size;
    float ui_component_size_before_dialog_ = k_default_ui_component_size;
    float marker_size_percent_ = k_default_marker_size_percent;
    float pending_marker_size_percent_ = k_default_marker_size_percent;
    float marker_size_percent_before_dialog_ = k_default_marker_size_percent;
    CanvasLineWidthSettings canvas_line_widths_;
    CanvasLineWidthSettings pending_canvas_line_widths_;
    CanvasLineWidthSettings canvas_line_widths_before_dialog_;
    int pending_scene_draw_distance_m_ = k_default_scene_draw_distance_m;
    int scene_draw_distance_before_dialog_m_ = k_default_scene_draw_distance_m;
    int pending_scene_edit_component_size_percent_ = k_default_scene_edit_component_size_percent;
    int scene_edit_component_size_before_dialog_percent_ = k_default_scene_edit_component_size_percent;
    bool pending_scene_fog_enabled_ = k_default_scene_fog_enabled;
    bool scene_fog_enabled_before_dialog_ = k_default_scene_fog_enabled;
    bool pending_scene_map_draw_distance_enabled_ = k_default_scene_map_draw_distance_enabled;
    bool scene_map_draw_distance_enabled_before_dialog_ = k_default_scene_map_draw_distance_enabled;
    bool pending_scene_auto_load_on_map_open_ = k_default_scene_auto_load_on_map_open;
    bool scene_auto_load_on_map_open_before_dialog_ = k_default_scene_auto_load_on_map_open;
    int pending_scene_camera_speed_percent_ = k_default_scene_camera_speed_percent;
    int scene_camera_speed_percent_before_dialog_ = k_default_scene_camera_speed_percent;
    bool pending_scene_performance_warning_enabled_ = k_default_scene_performance_warning_enabled;
    bool scene_performance_warning_enabled_before_dialog_ =
        k_default_scene_performance_warning_enabled;
    int pending_scene_instance_warning_threshold_ = k_default_scene_instance_warning_threshold;
    int scene_instance_warning_threshold_before_dialog_ =
        k_default_scene_instance_warning_threshold;
    int pending_scene_instance_critical_warning_threshold_ =
        k_default_scene_instance_critical_warning_threshold;
    int scene_instance_critical_warning_threshold_before_dialog_ =
        k_default_scene_instance_critical_warning_threshold;
    ImVec4 theme_color_ = default_theme_color();
    ImVec4 pending_theme_color_ = default_theme_color();
    ImVec4 theme_color_before_dialog_ = default_theme_color();
    WindowVisibilitySettings last_saved_window_visibility_;
    View2DSettings last_saved_view_2d_settings_;
    View3DSettings last_saved_view_3d_settings_;
    bool settings_save_pending_ = false;
    std::chrono::steady_clock::time_point settings_save_retry_at_{};
    std::chrono::steady_clock::time_point imgui_layout_save_retry_at_{};
    std::filesystem::path history_path_;
    std::vector<RecentMapEntry> recent_maps_;
    std::vector<CreatorMessageHistory> creator_message_history_;
    CreatorMessagePopupState creator_message_popup_;
    std::map<std::string, CreatorMessageDraft> creator_message_drafts_;
    TableFindState creator_message_find_;
    std::string creator_message_selected_id_;
    CreatorMessageCellEdit creator_message_cell_edit_;
    std::uint64_t creator_message_edit_revision_ = 0;

    void* handle_ = nullptr;
    MapModel model_;
    bool has_model_ = false;
    std::string file_path_;
    bool edit_mode_enabled_ = false;
    bool edit_mode_warning_dont_show_ = false;
    bool edit_registry_loaded_ = false;
    std::map<std::string, OtherTrainEnableDraft> other_train_enable_drafts_;
    std::map<std::string, MapElementPendingChange> pending_edit_changes_;
    struct PendingEditCounts {
        size_t added = 0;
        size_t deleted = 0;
        size_t modified = 0;
    } pending_edit_counts_;
    bool edit_memory_matches_pending_ledger_ = true;
    std::map<std::string, MapElementPreviewSnapshot> original_edit_rows_;
    std::map<std::string, DistanceResolutionChoice> distance_resolution_choices_;
    DistanceResolutionWorkflowState distance_resolution_workflow_;
    DistanceResolutionAttemptHistory distance_resolution_attempt_history_;
    MapElementInspectorState inspector_;
    LightingEditState lighting_edit_;
    std::optional<MapElementInspectorRequest> pending_inspector_request_;
    std::optional<MapElementDeleteRequest> pending_delete_request_;
    std::optional<IncludeFileChangeRequest> pending_include_file_change_request_;
    std::optional<IncludeFileInsertRequest> pending_include_file_insert_request_;
    std::optional<NewFileCreateRequest> pending_new_file_create_request_;
    std::optional<ResourceListFileChangeRequest>
        pending_resource_list_file_change_request_;
    std::optional<std::string> pending_other_track_rename_request_;
    OtherTrackRenameState other_track_rename_;
    // Deferred editable-list context-menu actions: recorded while the ImGui
    // table/popup is rendering, executed after EndTable() so draft vectors are
    // never mutated mid-render.
    std::vector<DeferredEditableListAction> pending_editable_list_actions_;
    std::optional<EditableListCommentDialog> editable_list_comment_dialog_;
    std::optional<SignalAspectColumnConfirmation> signal_aspect_column_confirmation_;
    NewElementWizardState new_element_wizard_;
    NewFileWizardState new_file_wizard_;
    EditableListEditState station_definition_edit_;
    EditableListEditState structure_model_edit_;
    EditableListEditState signal_aspect_edit_;
    EditableListEditState sound_list_edit_;
    EditableListEditState sound_3d_list_edit_;

    std::deque<LogLine> logs_;
    std::mutex log_mutex_;
    std::uint64_t log_revision_ = 0;
    std::uint64_t diagnostics_snapshot_revision_ =
        std::numeric_limits<std::uint64_t>::max();
    std::vector<LogLine> diagnostics_snapshot_;
    std::atomic<int> error_count_{0};
    std::atomic<int> warn_count_{0};
    const char* program_status_key_ = "status.ready";
    std::string program_status_elapsed_suffix_;
    enum class PendingEditUiOperation {
        None,
        ApplyPlanAlignment,
        ApplyNewElement,
        ApplyOtherTrackRename,
        ApplyCreatorMessages,
        Save,
        SaveAndResolveClose,
        Undo,
        Redo,
        Revert,
        DiscardAndResolveClose,
    };
    struct PendingEditUiOperationState {
        PendingEditUiOperation operation = PendingEditUiOperation::None;
        const char* progress_status_key = nullptr;
        const char* previous_status_key = "status.ready";
        std::string previous_status_elapsed_suffix;
        bool progress_rendered = false;
        bool progress_presented = false;
    };
    PendingEditUiOperationState pending_edit_ui_operation_;

    using EditCompletion = std::function<void(bool)>;
    enum class MapEditAction { Apply, Undo, Redo, Revert, Save };
    struct QueuedMapEdit {
        MapEditAction action = MapEditAction::Apply;
        MapEditStep step;
        std::optional<MapElementInspectorRequest> inspector;
        std::string origin;
        EditCompletion completed;
        bool deleting = false;
        bool alignment = false;
        bool confirm_replacement = false;
        std::optional<MapElementInspectorState> inspector_draft;
        std::uint64_t inspector_version = 0;
        std::uint64_t alignment_version = 0;
        std::chrono::steady_clock::time_point submitted = std::chrono::steady_clock::now();
    };
    struct MapEditRefresh {
        std::set<std::string> kinds;
        bool full = false;
        bool alignment = false;
        bool repeater_links = false;
    };
    class MapEditLogCapture {
    public:
        explicit MapEditLogCapture(std::vector<std::string>& logs) noexcept;
        ~MapEditLogCapture() noexcept;
        MapEditLogCapture(const MapEditLogCapture&) = delete;
        MapEditLogCapture& operator=(const MapEditLogCapture&) = delete;
    };
    struct PreparedMapEdit {
        MapHandle handle;
        std::shared_ptr<const KvEditReportSnapshot> report;
        std::optional<MapModel> model;
        std::vector<TableRow> repeater_rows;
        std::optional<std::vector<TableRow>> signal_aspects;
        std::optional<std::vector<TableRow>> creator_messages;
        std::optional<std::vector<TableRow>> other_train_enables;
        std::optional<std::vector<TableRow>> other_train_stops;
        std::vector<std::string> logs;
        std::string error;
    };
    struct ActiveMapEdit {
        QueuedMapEdit intent;
        MapEditLedger ledger;
        MapEditRefresh refresh;
        std::uint64_t generation;
        std::uint64_t revision;
    };
    bool live_map_edits_ = false;
    bool map_commit_running_ = false;
#ifndef NDEBUG
    bool debug_fail_map_commit_start_ = false;
#endif
    std::uint64_t edit_document_generation_ = 0;
    std::uint64_t edit_working_revision_ = 0;
    std::shared_ptr<KvEditReplay> map_edit_replay_;
    std::deque<QueuedMapEdit> map_edit_queue_;
    std::optional<ActiveMapEdit> active_map_edit_;
    std::optional<QueuedMapEdit> blocked_map_edit_;
    std::optional<PreparedMapEdit> replacement_candidate_;
    std::optional<bool> replacement_decision_;
    std::future<PreparedMapEdit> map_edit_future_;
    std::thread map_edit_worker_;
    std::vector<MapEditStep> map_edit_history_;
    size_t map_edit_history_cursor_ = 0;
    std::uint64_t map_insert_sequence_ = 0;
    std::optional<PendingEditUiOperation> queued_document_save_;
    std::set<std::string> failed_map_edit_origins_;
    std::map<std::string, MapElementInspectorState> failed_inspector_drafts_;

    struct LoadResult {
        bool ok = false;
        bool notify_creator_messages = false;
        bool preserve_settings = false;
        bool record_history = false;
        bool full_edit_registry = false;
        std::string load_profile = "preview";
        bool preserve_scene_preview_models = false;
        bool preserve_scene_preview_camera = false;
        bool edit_metadata_only = false;
        std::optional<MapViewRestoreState> view_to_restore;
        std::optional<BackgroundHistory> background_to_restore;
        MapHandle handle;
        MapModel model;
        std::string path;
        std::string error;
        std::chrono::steady_clock::time_point started_at;
        double elapsed_seconds = 0.0;
        double maploader_seconds = 0.0;
        double model_build_seconds = 0.0;
    };
    struct LoadModelOptions {
        bool full_edit_registry = false;
        std::string load_profile = "preview";
    };
    struct PendingDocumentOpen {
        std::string path;
        bool notify_creator_messages = false;
        bool record_history = false;
        std::optional<BackgroundHistory> background_to_restore;
        bool preserve_settings = false;
        bool preserve_scene_preview_models = false;
        bool preserve_scene_preview_camera = false;
    };
    struct AsyncLoadState {
        std::thread worker;
        std::atomic<bool> running{false};
        std::mutex result_mutex;
        std::optional<LoadResult> pending_result;
        std::optional<std::chrono::steady_clock::time_point> pending_started_at;
#ifndef NDEBUG
        std::atomic<bool> debug_pause_after_publish{false};
#endif
    };
    AsyncLoadState load_state_;

    double dmin_ = 0.0;
    double dmax_ = 0.0;
    double plot_min_ = 0.0;
    double plot_max_ = 0.0;
    double cp_start_ = 0.0;
    double cp_end_ = 0.0;
    double cp_interval_ = 25.0;
    double unit_distance_ = 25.0;


    enum class GridMode { Fixed, Movable, None };
    enum class Mode { Pan, Measure, Edit, NewAtMileage };
    std::unique_ptr<canvas2d::AlignmentEditor> plan_alignment_;
    std::map<std::string, OtherTrackDraft> other_track_drafts_;
    std::optional<OtherTrackDrag> other_track_drag_;
    std::optional<std::string> other_track_edit_completion_;
    std::string other_track_selection_;
    std::uint64_t other_track_draft_revision_ = 0;
    std::uint64_t scene_other_track_preview_revision_ = 0;
    std::uint64_t scene_other_track_preview_source_ = 0;
    OtherTrackPreviewResult other_track_preview_;
    std::shared_ptr<const Matrix> other_track_preview_own_;
    std::uint64_t other_track_preview_source_ = 0;
    std::future<OtherTrackPreviewResult> other_track_preview_future_;
    std::thread other_track_preview_worker_;
    GridMode grid_mode_ = GridMode::Fixed;
    Mode mode_ = Mode::Pan;
    Mode previous_navigation_mode_ = Mode::Pan;

    View2D plan_view_;
    bool keep_plan_view_ = false;
    double plan_height_ = 0.68;
    double graph_split_ = 0.52;

    std::optional<double> measure_distance_;
    std::string measure_text_;
    bool focus_profile_next_ = false;
    double focus_profile_distance_ = 0.0;
    bool focus_radius_next_ = false;
    double focus_radius_distance_ = 0.0;
    double profile_x_span_ = 0.0;
    double radius_x_span_ = 0.0;
    bool profile_x_zoom_pending_ = false;
    double profile_x_zoom_min_ = 0.0;
    double profile_x_zoom_max_ = 0.0;
    bool profile_y_zoom_pending_ = false;
    double profile_y_zoom_min_ = 0.0;
    double profile_y_zoom_max_ = 0.0;
    bool radius_x_zoom_pending_ = false;
    double radius_x_zoom_min_ = 0.0;
    double radius_x_zoom_max_ = 0.0;
    bool profile_plot_rect_valid_ = false;
    ImVec2 profile_plot_pos_ = ImVec2(0.0f, 0.0f);
    ImVec2 profile_plot_size_ = ImVec2(0.0f, 0.0f);
    std::array<double, 4> profile_plot_limits_{};
    bool reset_profile_axes_next_ = true;
    bool reset_radius_axes_next_ = true;

    bool show_scenario_file_window_ = false;
    bool focus_structures_next_ = false;
    bool focus_structures_between_next_ = false;
    bool focus_other_trains_next_ = false;
    bool focus_repeaters_next_ = false;
    bool focus_signal_aspects_next_ = false;
    bool focus_signals_next_ = false;
    bool focus_sections_next_ = false;
    bool focus_beacons_next_ = false;
    bool focus_irregularities_next_ = false;
    bool focus_map_sounds_next_ = false;
    bool focus_map_sound_3d_next_ = false;
    bool focus_rolling_noises_next_ = false;
    bool focus_flange_noises_next_ = false;
    bool focus_joint_noises_next_ = false;
    bool focus_backgrounds_next_ = false;
    bool focus_adhesions_next_ = false;
    bool focus_cab_illuminance_next_ = false;
    bool focus_fogs_next_ = false;
    bool focus_legacy_fogs_next_ = false;
    bool focus_draw_distances_next_ = false;
    bool focus_speed_limits_next_ = false;
    bool focus_scenario_file_next_ = false;
    bool focus_file_structure_next_ = false;
    bool focus_model_preview_next_ = false;
    bool focus_scene_preview_next_ = false;
    bool focus_plots_next_ = true;
    struct PopupState {
        bool range = false;
        bool control_points = false;
        bool background_align = false;
        bool about = false;
        bool ui_settings = false;
        bool canvas_element_sizes = false;
        bool canvas_3d_settings = false;
        bool reload_unsaved_confirm = false;
        bool open_document_unsaved_confirm = false;
        bool close_unsaved_confirm = false;
        bool revert_all_edits_confirm = false;
        bool edit_mode_warning = false;
        bool resource_list_file_change_confirm = false;
        std::string about_text;
    };
    enum class PendingReloadAction { None, MapAndModelPreview, GeometryOnly };
    enum class PendingCloseAction { None, DisableEditMode, ExitApplication };
    PopupState popups_;
    ScenarioRoutePickState scenario_route_pick_;
    std::optional<ScenarioPreview> scenario_preview_;
    std::optional<ScenarioPreview> scenario_preview_baseline_;
    std::string scenario_source_path_;
    std::vector<std::string> scenario_loaded_route_signature_;
    bool scenario_route_changed_ = false;
    bool scenario_route_warning_logged_ = false;
    bool scenario_route_warning_persistent_ = false;
    std::optional<PendingDocumentOpen> pending_document_open_;
    PendingReloadAction pending_reload_action_ = PendingReloadAction::None;
    PendingCloseAction pending_close_action_ = PendingCloseAction::None;
    bool has_saved_layout_ = false;
    bool initial_dockspace_done_ = false;
    ImGuiID dock_right_id_ = 0;
    ImGuiID dock_main_id_ = 0;
    TableUiCache table_cache_;
    FileStructureDiagramLayoutCache file_structure_layout_cache_;
    std::vector<std::string> file_structure_include_edit_ids_;
    std::uint64_t file_structure_include_ids_revision_ = 0;
    void* file_structure_include_ids_handle_ = nullptr;
    bool file_structure_include_ids_current_ = false;
    TextPreviewState text_preview_;
    TableFindState structure_model_find_;
    TableFindState signal_aspect_find_;
    TableFindState sound_file_find_;
    TableFindState sound_3d_file_find_;
    std::vector<std::optional<PlanStructureMarker>> structure_marker_cache_;
    std::shared_ptr<const std::vector<RepeaterOverlayRow>> repeater_marker_cache_ =
        std::make_shared<const std::vector<RepeaterOverlayRow>>();
    std::vector<std::optional<PlanSignalMarker>> signal_marker_cache_;
    std::vector<std::optional<PlanSectionMarker>> section_marker_cache_;
    std::vector<std::optional<PlanBeaconMarker>> beacon_marker_cache_;
    std::vector<std::optional<PlanPreTrainMarker>> pretrain_marker_cache_;
    std::vector<std::optional<PlanOtherTrainStopMarker>> other_train_stop_marker_cache_;
    std::vector<OtherTrainPathOverlay> other_train_path_cache_;
    std::vector<unsigned char> other_train_path_visible_;
    std::vector<std::optional<PlanIrregularityMarker>> irregularity_marker_cache_;
    std::vector<std::optional<PlanMapSoundMarker>> map_sound_marker_cache_;
    std::vector<std::optional<PlanMapSound3DMarker>> map_sound_3d_marker_cache_;
    std::vector<std::optional<PlanRollingNoiseMarker>> rolling_noise_marker_cache_;
    std::vector<std::optional<PlanFlangeNoiseMarker>> flange_noise_marker_cache_;
    std::vector<std::optional<PlanJointNoiseMarker>> joint_noise_marker_cache_;
    std::vector<std::optional<PlanBackgroundMarker>> background_marker_cache_;
    std::vector<std::optional<PlanAdhesionMarker>> adhesion_marker_cache_;
    std::vector<std::optional<PlanCabIlluminanceMarker>> cab_illuminance_marker_cache_;
    std::vector<std::optional<PlanFogMarker>> fog_marker_cache_;
    std::vector<std::optional<PlanLegacyFogMarker>> legacy_fog_marker_cache_;
    std::vector<std::optional<PlanDrawDistanceMarker>> draw_distance_marker_cache_;
    std::vector<PlanCurveParameterMarker> curve_parameter_marker_cache_;
    std::vector<std::optional<PlanMarker>> speed_limit_marker_cache_;
    std::vector<OwnTrackEditMarker> own_track_edit_marker_cache_;
    std::vector<OtherTrackChangeMarker> other_track_change_marker_cache_;
    std::vector<unsigned char> structure_row_visible_;
    std::vector<unsigned char> repeater_row_visible_;
    std::vector<unsigned char> signal_row_visible_;
    struct PlanDataCache {
        bool valid = false;
        std::uint64_t source_revision = 0;
        std::uint64_t alignment_marker_revision = 0;
        bool has_model = false;
        double distance_min = 0.0;
        double distance_max = 0.0;
        Mode mode = Mode::Pan;
        bool fitted = false;
        double scale = 1.0;
        bool show_curve_values = false;
        bool show_gradient_positions = false;
        bool edit_mode_enabled = false;
        std::uint32_t marker_visibility_mask = 0;
        std::vector<unsigned char> structure_row_visible;
        std::vector<unsigned char> repeater_row_visible;
        std::vector<unsigned char> signal_row_visible;
        std::vector<unsigned char> other_train_path_visible;
        PlanData data;
        std::uint64_t generation = 0;
#ifndef NDEBUG
        std::uint64_t rebuild_count = 0;
#endif
    };
    PlanDataCache plan_data_cache_;
    struct MeasureHitTestCell {
        long long x = 0;
        long long y = 0;

        bool operator==(const MeasureHitTestCell& other) const noexcept {
            return x == other.x && y == other.y;
        }
    };
    struct MeasureHitTestCellHash {
        size_t operator()(const MeasureHitTestCell& cell) const noexcept {
            const std::uint64_t x = static_cast<std::uint64_t>(cell.x);
            const std::uint64_t y = static_cast<std::uint64_t>(cell.y);
            const std::uint64_t mixed =
                x * 0x9e3779b97f4a7c15ULL ^
                (y + 0x9e3779b97f4a7c15ULL + (x << 6) + (x >> 2));
            return static_cast<size_t>(mixed);
        }
    };
    struct MeasureHitTestCache {
        std::uint64_t plan_generation = std::numeric_limits<std::uint64_t>::max();
        double scale = 0.0;
        std::unordered_map<MeasureHitTestCell, std::vector<size_t>,
                           MeasureHitTestCellHash> cells;
        std::vector<size_t> unindexed_points;
#ifndef NDEBUG
        std::uint64_t rebuild_count = 0;
#endif
    };
    MeasureHitTestCache measure_hit_test_cache_;
#ifndef NDEBUG
    bool debug_measure_validate_bruteforce_ = false;
    bool debug_measure_force_bruteforce_ = false;
    bool debug_measure_used_spatial_index_ = false;
    bool debug_measure_validation_passed_ = true;
    std::uint64_t debug_measure_query_count_ = 0;
#endif
    struct ProfileDataCacheKey {
        struct OtherTrackState {
            std::string key;
            bool visible = false;
            double range_min = 0.0, range_max = 0.0;
            std::array<float, 4> color{};
        };
        std::uint64_t source_revision = 0;
        std::uint64_t alignment_revision = 0;
        std::uint64_t alignment_marker_revision = 0;
        bool has_model = false;
        double distance_min = 0.0, distance_max = 0.0;
        bool show_other = false;
        Language language = Language::Zh;
        std::vector<OtherTrackState> other_tracks;
    };
    struct ProfileDataCache {
        std::optional<ProfileDataCacheKey> key;
        ProfileData data;
#ifndef NDEBUG
        std::uint64_t rebuild_count = 0;
#endif
    };
    ProfileDataCache profile_data_cache_;
    std::uint64_t plan_data_source_revision_ = 0;
    int structure_list_scroll_row_ = -1;
    int structure_list_highlight_row_ = -1;
    int repeater_list_scroll_row_ = -1;
    int repeater_list_highlight_row_ = -1;
    int signal_list_scroll_row_ = -1;
    int signal_list_highlight_row_ = -1;
    int section_list_scroll_row_ = -1;
    int section_list_highlight_row_ = -1;
    int other_train_stop_list_scroll_row_ = -1;
    int other_train_stop_list_highlight_row_ = -1;
    int beacon_list_scroll_row_ = -1;
    int beacon_list_highlight_row_ = -1;
    int irregularity_list_scroll_row_ = -1;
    int irregularity_list_highlight_row_ = -1;
    int map_sound_list_scroll_row_ = -1;
    int map_sound_list_highlight_row_ = -1;
    int map_sound_3d_list_scroll_row_ = -1;
    int map_sound_3d_list_highlight_row_ = -1;
    int rolling_noise_list_scroll_row_ = -1;
    int rolling_noise_list_highlight_row_ = -1;
    int flange_noise_list_scroll_row_ = -1;
    int flange_noise_list_highlight_row_ = -1;
    int joint_noise_list_scroll_row_ = -1;
    int joint_noise_list_highlight_row_ = -1;
    int background_list_scroll_row_ = -1;
    int background_list_highlight_row_ = -1;
    int adhesion_list_scroll_row_ = -1;
    int adhesion_list_highlight_row_ = -1;
    int cab_illuminance_list_scroll_row_ = -1;
    int cab_illuminance_list_highlight_row_ = -1;
    int fog_list_scroll_row_ = -1;
    int fog_list_highlight_row_ = -1;
    int legacy_fog_list_scroll_row_ = -1;
    int legacy_fog_list_highlight_row_ = -1;
    int draw_distance_list_scroll_row_ = -1;
    int draw_distance_list_highlight_row_ = -1;
    int speed_limit_list_scroll_row_ = -1;
    int speed_limit_list_highlight_row_ = -1;
    std::vector<PlanContextMenuEntry> plan_context_menu_entries_;
    std::vector<PlanContextMenuEntry> profile_context_menu_entries_;
    PlanMarkerSelection plan_marker_selection_;
    std::optional<ImVec2> plan_focus_arrow_;
    double plan_focus_arrow_until_ = 0.0;
    std::unique_ptr<Canvas3D> model_preview_canvas_;
    std::unique_ptr<Canvas3D> scene_preview_canvas_;
    std::optional<CanvasImageView> canvas_image_view_;
    CanvasImageFrame canvas_image_frame_;
    bool canvas_image_waiting_for_dock_ = false;
    ImVec4 model_preview_bg_color_ = ImVec4(0.0f, 0.0f, 0.0f, 1.0f);
    bool model_preview_show_reference_grid_ = false;
    bool scene_preview_started_ = false;
    bool scene_preview_dirty_ = true;
    bool scene_preview_preserve_models_on_rebuild_ = false;
    bool scene_preview_preserve_camera_on_rebuild_ = false;
    std::optional<std::chrono::steady_clock::time_point> pending_scene_preview_started_at_;

    TextureImage bg_image_;
    canvas2d::BackgroundTransform bg_transform_{0.0, 0.0, 5000.0, 5000.0, 0.0};
    double bg_brightness_ = 100.0;
    canvas2d::BackgroundTransform pending_bg_transform_ = bg_transform_;
    double pending_bg_brightness_ = 100.0;
    bool show_background_adjust_ = false;
    bool focus_background_adjust_next_ = false;
    std::optional<canvas2d::BackgroundDrag> bg_drag_;
    bool bg_left_consumed_ = false;
    int station_jump_index_ = 0;
    char distance_jump_input_[32] = {};
    int align_station1_ = 0;
    int align_station2_ = 1;
    std::optional<ImVec2> align_pick1_;
    std::optional<ImVec2> align_pick2_;
    int pick_slot_ = 0;

    const std::string& tr(std::string_view key) const { return i18n_.get(lang_, key); }

    static void log_callback(const char* message);

    void stop_loader();
    std::optional<LoadResult> take_pending_load_result();
    void discard_pending_load_result();
    void publish_load_result(LoadResult result);
    MapViewRestoreState capture_map_view_state() const;
    void handle_loader_start_failure(const std::string& error);
    void poll_loader();
    void set_program_status(const char* key, std::string_view elapsed_seconds = {});
    bool edit_ui_operation_pending() const;
    void request_edit_ui_operation(PendingEditUiOperation operation);
    void process_pending_edit_ui_operation();
    void finish_pending_load_timing(std::chrono::steady_clock::time_point finished_at);
    void finish_pending_load_timing_after_plan_data_ready();
    void open_document(std::string path, bool record_history = false,
                       std::optional<BackgroundHistory> background_to_restore = std::nullopt);
    void perform_open_document(PendingDocumentOpen request);
    void reset_document_for_open(bool preserve_scene_preview = false);
    void begin_map_load(std::string path, bool preserve_settings, bool record_history = false,
                        std::optional<BackgroundHistory> background_to_restore = std::nullopt,
                        bool preserve_scene_preview_models = false,
                        bool preserve_scene_preview_camera = false,
                        std::optional<MapViewRestoreState> view_to_restore = std::nullopt,
                        bool notify_creator_messages = false, bool start_log_session = true);
    void apply_load_result(LoadResult result);
    void adopt_map_load_data(LoadResult& result);
#ifndef NDEBUG
    void adopt_headless_map(LoadResult& result, double unit_distance);
#endif
    void begin_edit_metadata_load();
    void apply_edit_metadata_result(LoadResult result);
    void regenerate_geometry();
    static LoadResult load_map_worker(std::string path, double unit_distance, bool has_cp, double cp_start, double cp_end, double cp_step);
    static LoadResult load_map_worker(std::string path, double unit_distance, bool has_cp, double cp_start, double cp_end, double cp_step,
                                      LoadModelOptions options);
    static MapModel build_model_from_handle(void* handle, const std::string& path,
                                            LoadModelOptions options);
    void clear_pending_edit_state();
    void refresh_pending_edit_counts();
    bool has_pending_edits() const;
    bool parse_and_log_edit_report(const KvEditReportSnapshot& report,
                                   const std::string& success_prefix,
                                   int* update_count = nullptr,
                                   int* delete_count = nullptr,
                                   int* changed_file_count = nullptr,
                                   std::vector<DistanceResolutionRequest>* resolution_requests = nullptr);
    bool apply_edit_ledger_to_preview(const std::map<std::string, MapElementPendingChange>& changes,
                                      std::optional<MapElementInspectorRequest> reload_request,
                                      bool applying_delete,
                                      std::string resolution_origin_edit_id = {},
                                      bool applying_plan_alignment = false,
                                      EditCompletion completed = {},
                                      bool confirm_replacement = false);
    MapEditLedger projected_map_edit_ledger(const std::string& origin) const;
    static MapEditRefresh map_edit_refresh(const MapEditStep& step);
    static PreparedMapEdit prepare_map_edit(KvEditReplay* replay, const MapEditLedger& ledger,
                                           const MapEditRefresh& refresh, const std::string& path);
    static PreparedMapEdit prepare_map_commit(MapHandle handle);
    bool publish_map_edit(ActiveMapEdit& edit, PreparedMapEdit& result);
    bool consume_map_edit(ActiveMapEdit edit, PreparedMapEdit result);
    void poll_map_edit_queue();
    void invalidate_map_edit_queue();
    void request_map_history_action(MapEditAction action);
    bool map_edit_queue_busy() const;
    void finish_resource_replacement(bool confirm);
    void reject_map_edit(const QueuedMapEdit& edit);
    bool retry_map_edit(const MapEditLedger& ledger);
    void start_map_commit(bool refresh_inspector);
    void finish_map_commit(ActiveMapEdit edit, PreparedMapEdit result);
    bool publish_map_commit(const KvEditReportSnapshot& report, bool refresh_inspector,
                            const std::optional<MapElementInspectorRequest>& inspector);
    void schedule_hot_edit(std::string object, std::function<void()> submit, bool immediate = false);
    void stage_inspector_hot_edit(bool immediate = false);
    void stage_other_train_enable_edit(const std::string& edit_id, std::optional<std::string> time,
                                       std::optional<std::string> distance);
    bool apply_other_train_enable_draft(const std::string& edit_id);
    void stage_list_hot_edit(EditableListEditState& edit, const EditableListSpec& spec,
                             const std::string& row_id = {});
    void flush_hot_edit(bool force);
    bool hot_edit_input_active_ = false;
    bool hot_edit_gesture_active_ = false;
    std::uint64_t inspector_edit_version_ = 0;
    std::uint64_t plan_edit_version_ = 0;
    std::uint64_t lighting_edit_version_ = 0;
    std::string hot_edit_object_;
    std::function<void()> hot_edit_submit_;
    std::chrono::steady_clock::time_point hot_edit_due_{};
    void begin_distance_resolution_workflow(
        const std::map<std::string, MapElementPendingChange>& changes,
        std::optional<MapElementInspectorRequest> reload_request,
        bool applying_delete,
        std::string origin_edit_id,
        const std::vector<DistanceResolutionRequest>& requests,
        bool applying_plan_alignment = false);
    void prepare_distance_resolution_operation(
        const std::map<std::string, MapElementPendingChange>& changes);
    bool distance_resolution_choice_rejected(const DistanceResolutionChoice& choice) const;
    bool apply_distance_resolution_choice(const DistanceResolutionChoice& choice);
    void select_distance_resolution_boundary(const std::string& token);
    void confirm_distance_resolution_boundary();
    void cancel_distance_resolution_workflow();
    void process_distance_resolution_retry();
    bool apply_local_preview_change(const MapElementPendingChange& change,
                                    bool refresh_preview = true);
    bool restore_local_preview_change(const std::string& edit_id, const std::string& row_kind,
                                      bool refresh_preview = true);
    bool snapshot_local_preview_row(const std::string& edit_id, const std::string& row_kind);
    void refresh_local_preview_after_edit(const std::string& row_kind,
                                          const std::string& edit_id = {});
    void refresh_local_preview_after_edits(const std::map<std::string, std::string>& targets,
                                           bool full_refresh = false);
    void request_element_inspector(const std::string& edit_id, const std::string& row_kind);
    void process_pending_element_inspector();
    void request_element_delete(const std::string& edit_id, const std::string& row_kind,
                                RepeaterDeleteMode repeater_mode = RepeaterDeleteMode::EntireChain);
    void process_pending_element_delete();
    void request_include_file_change(const std::string& edit_id,
                                     const std::string& node_absolute_path);
    void process_pending_include_file_change();
    void request_resource_list_file_change(ResourceListKind kind);
    void process_pending_resource_list_file_change();
    void request_include_file_insert(const std::string& target_file_path,
                                     bool create_new_file);
    void process_pending_include_file_insert();
    void request_new_file_create(NewFileCreateRequest request);
    void process_pending_new_file_create();
    void create_new_project(const NewFileCreateRequest& request,
                            const std::filesystem::path& directory);
    bool stage_new_file_reference(NewFileKind kind,
                                  const std::string& target_file_path,
                                  const std::string& selected_file);
    std::string open_include_file_dialog(
        const std::string& initial_directory,
        const char* title_key = "dialog.select_include_file",
        const char* filter_key = "dialog.filter.map_files");
    std::string save_include_file_dialog(const std::string& initial_directory);
    void request_other_track_rename(const std::string& track_key);
    void process_pending_other_track_rename();
    bool apply_other_track_rename();
    bool delete_element_target(const MapElementDeleteRequest& request);
    bool open_element_inspector(const MapElementInspectorRequest& request);
    bool open_element_inspector(const std::string& edit_id, const std::string& row_kind);
    bool row_has_pending_edit(const std::string& edit_id) const;
    bool row_is_pending_delete(const std::string& edit_id) const;
    ImU32 editable_row_bg_color(const std::string& edit_id, ImU32 highlight) const;
    bool edit_actions_available() const;
    void set_edit_mode_enabled(bool enabled);
    void apply_edit_mode_enabled(bool enabled);
    void request_close_action(PendingCloseAction action);
    bool resolve_pending_close_action(bool save_changes);
    void finish_pending_close_action();
    bool discard_pending_edits();
    void discard_edit_drafts();
    bool revert_all_pending_edits();
    void apply_inspector_changes();
    void resolve_inspector_z_rebase(bool adjust_distance);
    bool apply_lighting_changes(const std::string& target = {});
    void sync_lighting_edit_state();
    bool has_unsaved_edit_state() const;
    bool has_unapplied_editable_list_drafts() const;
    bool has_editable_list_drafts(const EditableListEditState& edit) const;
    bool initialize_editable_list_draft_rows(EditableListEditState& edit,
                                             const EditableListSpec& spec);
    void commit_editable_list_active_edit(EditableListEditState& edit,
                                          const EditableListSpec& spec);
    void discard_all_editable_list_drafts();
    bool move_editable_list_row(EditableListEditState& edit,
                                const EditableListSpec& spec,
                                int visible_row, int direction);
    bool insert_editable_list_row(EditableListEditState& edit,
                                  const EditableListSpec& spec,
                                  int visible_row, bool above);
    bool append_empty_list_row_draft(EditableListEditState& edit,
                                     const EditableListSpec& spec);
    void run_pending_editable_list_actions();
    void start_editable_list_comment_action(const DeferredEditableListAction& action);
    bool finish_editable_list_comment_dialog(bool accept);
    void render_editable_list_comment_dialog();
    bool clear_editable_list_cell(EditableListEditState& edit,
                                  const EditableListSpec& spec,
                                  int visible_row, int column);
    bool choose_editable_list_file(EditableListEditState& edit,
                                   const EditableListSpec& spec,
                                   int visible_row);
    bool delete_editable_list_row(EditableListEditState& edit,
                                  const EditableListSpec& spec,
                                  int visible_row);
    bool delete_editable_list_secondary_row(
        EditableListEditState& edit,
        const EditableListSpec& spec,
        int visible_row);
    bool add_editable_list_secondary_row(EditableListEditState& edit,
                                         const EditableListSpec& spec,
                                         int visible_row);
    void apply_editable_list_drafts(EditableListEditState& edit,
                                    const EditableListSpec& spec);
    bool request_signal_aspect_column_action(SignalAspectColumnAction action,
                                             int visible_row = -1,
                                             bool secondary = false);
    bool resolve_signal_aspect_column_confirmation(bool confirmed);
    bool apply_signal_aspect_column_targets(
        const std::vector<SignalAspectColumnTarget>& targets);
    void rebind_other_editable_list_drafts(const EditableListEditState* applied);
    void reset_editable_list_find_results(const EditableListSpec& spec);
    bool navigate_repeater_inspector(bool toward_next);
    bool sync_scene_placement_edit_from_inspector();
    void apply_scene_placement_drag_update(const Canvas3DPlacementDragUpdate& update);
    bool update_scene_placement_instance_from_model(const std::string& edit_id,
                                                    const std::string& row_kind);
    bool update_scene_repeater_segment_from_model(const std::string& edit_id);
    void restore_scene_rotation_draft();
    void clear_scene_placement_edit_target();
    bool save_pending_edits(bool refresh_inspector = true);
    bool check_save_drafts();
    std::optional<std::string> validated_edit_form_value(
        MapElementEditFieldState& field, std::string_view row_kind, bool canonicalize_all);
    bool commit_pending_map_edits(bool refresh_inspector);
    bool save_pending_document_changes(bool refresh_inspector = true, bool map_saved = false);
    bool has_scenario_unsaved_changes() const;
    bool scenario_edit_actions_available() const;
    void update_scenario_route_warning();
    void revert_scenario_draft();
    std::string current_document_entry_path() const;
    void render_element_inspector();
    bool render_map_element_field_control(MapElementEditFieldState& field,
                                          float width,
                                          std::string_view row_kind = {});
    void render_map_element_field_inputs(
        MapElementInspectorState& inspector,
        bool render_optional_insertion_argument_toggles = false);
    void render_repeater_structure_keys_edit_ui(MapElementInspectorState& inspector);
    void render_section_values_edit_ui(MapElementInspectorState& inspector);
    void render_new_element_wizard();
    void open_new_element_wizard(std::optional<double> distance_prefill = std::nullopt);
    bool open_new_element_wizard_for_template(std::string_view template_id,
                                              std::string_view train_key = {});
    void render_new_file_wizard();
    void open_new_file_wizard(std::optional<NewFileKind> template_kind = std::nullopt);
    bool can_use_resource_key_in_new_element_wizard(
        MapElementKeySource key_source) const;
    bool use_resource_key_in_new_element_wizard(
        MapElementKeySource key_source, std::string_view key);
    bool prepare_repeater_wizard_from_inspector(std::string& repeater_key);
    void open_repeater_end_wizard_from_inspector();
    void open_repeater_change_point_wizard_from_inspector();
    void finish_new_element_wizard_after_successful_apply();
    void apply_new_element_wizard_distance_prefill();
    void rebuild_new_element_wizard_form();
    bool apply_new_element_insert();

    void handle_shortcuts();
    void render_menu();
    void render_canvas_image_menu();
    int begin_canvas_image_capture(CanvasImageView view) const;
    void end_canvas_image_capture(int first_index, ImVec2 min, ImVec2 max);
    std::filesystem::path choose_canvas_image_path(std::string& error);
    void render_toolbar();
    void render_status_bar();
    void render_mode_grid_controls();
    bool plan_alignment_actions_available() const;
    bool apply_plan_alignment_drafts();
    OtherTrackDragFields other_track_values(size_t row_index) const;
    std::optional<double> other_track_draft_field(size_t row_index,
                                                 std::string_view key) const;
    bool begin_other_track_drag(size_t row_index, OtherTrackDragSurface surface,
                                ImVec2 mouse = {});
    void update_other_track_drag(double distance_delta, double x_delta, double y_delta);
    bool update_other_track_mouse_drag(double distance_delta, double x_delta, double y_delta);
    void finish_other_track_drag();
    void cancel_other_track_drag();
    void clear_other_track_drafts();
    void select_other_track_change(size_t row_index);
    bool apply_other_track_draft(const std::string& edit_id);
    void poll_other_track_preview();
    void sync_scene_other_track_preview();
    const OtherTrackPreview* other_track_preview(size_t track_index) const;
    std::pair<double, double> other_track_display_range(size_t track_index) const;
    TrackPoint position_other_track_marker(const OtherTrackChangeMarker& marker) const;
    const std::string& other_track_marker_label(const OtherTrackChangeMarker& marker) const;
    void render_station_jump_combo();
    void render_distance_jump_control();
    void render_console();
    void reset_plot_axes();
    void render_plots();
    void render_plan_canvas(ImVec2 size, bool offscreen = false);
    std::optional<double> nearest_plan_measure_distance(
        ImVec2 origin, ImVec2 size, ImVec2 mouse);
    std::vector<PlanContextMenuEntry> collect_plan_context_entries(
        const PlanData& data, const std::vector<PlanCurveInterpolateMarker>* interpolate_markers,
        const canvas2d::PlanScreenTransform& hit_transform, ImVec2 mouse, ImVec2 origin, ImVec2 size,
        float marker_canvas_margin, double marker_hover_radius_squared,
        bool enabled) const;
    void render_profile_plot(const ProfileData& data, ImVec2 size, const ChartImageView* image = nullptr);
    void render_radius_plot(const ProfileData& data, ImVec2 size, const ChartImageView* image = nullptr);
    void render_plot_mileage(ImGuiID plot_id, bool include_profile, bool include_radius);
    void render_plan_marker_context_menu(
        const char* popup_id,
        const std::vector<PlanContextMenuEntry>& entries);
    PlanContextSourceInfo plan_context_source_for(
        const PlanContextMenuEntry& entry) const;
    void render_othertracks_window();
    void render_station_list_window();
    bool render_resource_list_header(ResourceListKind kind, NewFileKind new_file_kind);
    void render_editable_list_table(const char* table_id,
                                    const TableColumnDef* columns,
                                    int column_count,
                                    const std::vector<CachedTableRow>& cached_rows,
                                    EditableListEditState& edit,
                                    const EditableListSpec& spec,
                                    float path_column_width = 0.0f,
                                    float last_column_width = 0.0f,
                                    TableFindState* find_state = nullptr,
                                    const std::vector<std::string>*
                                        cached_column_headers = nullptr,
                                    const std::vector<float>*
                                        cached_column_widths = nullptr,
                                    const std::vector<EditableListDisplayRow>*
                                        cached_display_rows = nullptr);
    void render_structure_rows_window(bool put_between);
    void render_structures_window();
    void render_structures_between_window();
    void render_structure_models_window();
    void render_other_trains_window();
    void render_sound_file_find_panel(bool is_3d);
    void render_sound_list_window();
    void render_sound_3d_list_window();
    void render_repeaters_window();
    void render_signal_aspects_window();
    void render_signals_window();
    void render_sections_window();
    void render_variables_window();
    void render_creator_messages_window();
    void render_creator_message_popup();
    bool has_creator_message_drafts() const;
    void clear_creator_message_drafts();
    bool set_creator_message_draft(const std::string& edit_id, std::string content, bool deleted);
    bool begin_creator_message_cell_edit(const std::string& edit_id);
    bool commit_creator_message_cell_edit();
    bool stage_creator_message_delete(const std::string& edit_id);
    void run_creator_message_find();
    void ensure_creator_message_layout(float width);
    bool apply_creator_message_drafts();
    void refresh_creator_message_history(bool request_popup);
    void confirm_creator_message_popup();
    void render_scenario_file_window();
    void render_beacons_window();
    void render_irregularities_window();
    void render_map_sounds_window();
    void render_map_sound_3d_window();
    void render_rolling_noises_window();
    void render_flange_noises_window();
    void render_joint_noises_window();
    void render_backgrounds_window();
    void render_adhesions_window();
    void render_cab_illuminance_window();
    void render_fogs_window();
    void render_legacy_fogs_window();
    void render_lighting_window();
    void render_draw_distances_window();
    void render_speed_limits_window();
    void render_file_structure_window();
    void render_source_file_context_menu(const char* popup_id,
                                         const std::string& file_path,
                                         const std::string& include_edit_id = {},
                                         const std::string& parent_file_path = {},
                                         const std::string& include_path = {},
                                         bool file_is_valid = true);
    const std::vector<std::string>& file_structure_include_edit_ids();
    static bool is_supported_text_preview_file(const std::string& file_path);
    void open_text_preview(const std::string& file_path,
                           bool parser_confirmed_source = false);
    bool load_text_preview_content(TextPreviewState& preview);
    void refresh_text_preview_from_working_copy();
    void open_text_preview_for_distance_resolution(const DistanceResolutionRequest& request);
    void refresh_text_preview_after_map_load();
    void render_text_preview_window();
    void render_model_preview_window();
    void render_scene_preview_window();
    Canvas3DSceneUiText scene_preview_ui_text() const;
    void preview_structure_model(const std::string& path);
    void open_model_preview_file();
    void reload_model_preview();
    void start_scene_preview();
    void stop_scene_preview();
    double rebuild_scene_preview(bool preserve_loaded_models = false, bool preserve_camera = false);
    void invalidate_scene_preview_preserving_view();
    void finish_pending_scene_preview_load_timing();
    void reload_scene_preview_models();
    void sync_scene_preview_track_visibility();
    void sync_scene_preview_marker_visibility();
    Canvas3DSceneMarkerVisibility current_scene_marker_visibility() const;
    void perform_reload_current_map_and_model_preview();
    void perform_reload_current_map_geometry();
    bool confirm_reload_if_unsaved(PendingReloadAction action);
    void execute_pending_reload_action();
    void reload_current_map_and_model_preview();
    void reload_current_map_geometry();
    void render_popups();
    void render_scenario_route_pick_popup();
    void confirm_scenario_route_selection();
    void setup_initial_dockspace(ImGuiID dockspace_id);
    const WindowVisibilitySettings& current_window_visibility() const;
    void apply_window_visibility_settings(const WindowVisibilitySettings& visibility);
    View2DSettings current_view_2d_settings() const;
    void apply_view_2d_settings(const View2DSettings& settings);
    const View3DSettings& current_view_3d_settings() const;
    void apply_view_3d_settings(const View3DSettings& settings);
    void apply_scene_draw_distance_to_canvas(int distance_m);
    void apply_scene_edit_component_size_to_canvas(int size_percent);
    void apply_scene_fog_effect_to_canvas(bool enabled);
    void apply_scene_map_draw_distance_to_canvas(bool enabled);
    void apply_scene_camera_speed_to_canvas(int percent);
    void apply_scene_performance_warning_to_canvas(bool enabled,
                                                   int warning_threshold,
                                                   int critical_warning_threshold);
    void sync_scene_settings_dialog_state_from_current();
    bool scene_settings_preview_differs_from_dialog_baseline() const;
    void restore_scene_settings_preview();
    void save_runtime_settings_if_changed();
    bool persist_user_settings();
    void capture_runtime_settings();
    bool write_runtime_settings();
    void invalidate_table_cache();
    void ensure_table_cache();
    void refresh_speed_limit_table_cache();
    void reset_speed_limit_navigation();
    void refresh_creator_message_table_cache();
    void reset_structure_model_find_results();
    void run_structure_model_find();
    void run_unused_structure_model_search();
    void find_structure_model_for_structure_key(const std::string& structure_key);
    void step_structure_model_find(int delta);
    std::string structure_model_find_status_text() const;
    void reset_signal_aspect_find_results();
    void run_signal_aspect_find();
    void run_unused_signal_aspect_search();
    void find_signal_aspect_for_signal_aspect_key(const std::string& signal_aspect_key);
    void step_signal_aspect_find(int delta);
    std::string signal_aspect_find_status_text() const;
    void reset_sound_file_find_results(bool is_3d);
    void run_sound_file_find(bool is_3d);
    void run_unused_sound_file_search(bool is_3d);
    void find_sound_file_for_sound_key(const std::string& sound_key, bool is_3d);
    void step_sound_file_find(bool is_3d, int delta);
    std::string sound_file_find_status_text(bool is_3d) const;
    void rebuild_marker_overlay_cache();
    void rebuild_speed_limit_marker_overlay_cache();
    void reset_marker_visibility();
    void sync_marker_visibility_sizes();
    void locate_structure_row_on_plan(size_t row_index);
    void locate_structure_row_in_list(size_t row_index);
    void locate_structure_row_in_scene_preview(size_t row_index);
    void locate_repeater_row_on_plan(size_t row_index);
    void locate_repeater_row_in_list(size_t row_index);
    void locate_repeater_row_in_scene_preview(size_t row_index);
    void locate_signal_row_on_plan(size_t row_index);
    void locate_signal_row_in_list(size_t row_index);
    void locate_signal_row_in_scene_preview(size_t row_index);
    struct StandardMarkerNavigation;
    static const StandardMarkerNavigation* standard_marker_navigation(Canvas3DSceneMarkerListKind kind);
    void locate_marker_row_on_plan(Canvas3DSceneMarkerListKind kind, size_t row_index);
    void locate_marker_row_in_list(Canvas3DSceneMarkerListKind kind, size_t row_index);
    void locate_scene_marker_row_in_scene_preview(Canvas3DSceneMarkerListKind kind, size_t row_index);
    void locate_other_train_stop_row_on_plan(size_t row_index);
    void locate_other_train_stop_row_in_list(size_t row_index);
    bool can_locate_scene_preview_row() const;

    double current_plan_origin_angle() const;
    const canvas2d::AlignmentReprojection* alignment_reprojection() const;
    PlanData build_plan_data() const;
    void fit_plan_view(const PlanData& data, ImVec2 size);
    const PlanData& current_plan_data();
    ProfileData build_profile_data() const;
    const ProfileData& current_profile_data();
    size_t nearest_own_index(double distance) const;
    std::optional<TrackPoint> track_info_at(double distance) const;
    std::optional<SpeedLimit> speed_at(double distance) const;
    bool is_2d_mileage_mode() const { return mode_ == Mode::Measure || mode_ == Mode::NewAtMileage; }
    void clear_measure();
    void set_2d_mode(Mode mode);
    void update_measure(double distance);
    void center_plan_at_distance(double distance);
    void focus_plan_at_distance(double distance);
    std::optional<ImVec2> plan_point_from_model_xy(double x, double y) const;
    void focus_plan_at_model_point(double x, double y, std::optional<double> distance = std::nullopt);
    void request_plot_focus(double distance, bool include_profile, bool include_radius);
    void jump_to_distance(double distance);
    bool export_csv_to_directory(const std::filesystem::path& dir, std::string& error) const;
    void export_csv();
    void save_history();
    void upsert_recent_map(const std::string& path,
                           const std::optional<BackgroundHistory>& background);
    void touch_recent_map(const std::string& path);
    void save_current_background_to_history();
    BackgroundHistory current_background_history() const;
    void sync_pending_background_values();
    void apply_pending_background_values(bool save_history_entry);
    void render_background_adjust_window();
    void close_background_adjust();
    void cancel_background_drag();
    bool apply_background_history(const BackgroundHistory& background);
    void clear_background_image();
    bool load_background_image(const std::string& path, bool reset_parameters = true);
    const canvas2d::BackgroundTransform& displayed_background_transform() const;
    std::optional<ImVec2> background_uv_from_world(ImVec2 world) const;
    std::optional<canvas2d::BackgroundQuad> draw_background(ImDrawList* draw, ImVec2 origin,
                                                           ImVec2 size) const;
    bool background_handles_available() const;
    bool process_background_drag(ImVec2 origin, ImVec2 size, float handle_scale,
                                 bool hovered, bool mouse_input);
    void draw_background_handles(ImDrawList* draw, const canvas2d::BackgroundQuad& quad,
                                 float handle_scale, bool hovered) const;
#ifndef NDEBUG
    bool debug_background_drag_contract(const std::filesystem::path& directory, std::ostream& out);
#endif
    void apply_background_alignment();
    std::string choose_windows_file(
        std::initializer_list<std::pair<std::wstring_view, const wchar_t*>> filters,
        const std::string& initial_directory = {}, const wchar_t* title = nullptr,
        unsigned long filter_index = 0, const wchar_t* save_extension = nullptr,
        std::string* export_error = nullptr);
    std::string open_map_dialog();
    std::string open_map_dialog(const std::string& initial_directory,
                                const char* title_key = "dialog.select_scenario_file");
    std::string open_image_dialog();
    std::string open_image_dialog(const std::string& initial_directory,
                                  const char* title_key = "dialog.select_scenario_image");
    std::string open_editable_list_file_dialog(
        const EditableListSpec& spec,
        const std::string& initial_directory);
    std::string open_model_file_dialog(const std::string& initial_directory);
    std::string choose_folder_dialog(const char* title_key = "dialog.select_export_folder");
};

// Internal main-window translation-unit seams. These remain executable-local
// helpers; they do not participate in either DLL ABI.
struct KvMapSnapshot;
enum class Canvas3DSceneEditKind;

extern App* g_app;
void wake_main_window();

bool load_application_fonts(ImFontAtlas& fonts, float dpi_scale);
LogSeverity classify_log_severity(std::string_view text) noexcept;
ImVec4 main_bar_background_color();
ImVec4 darkened_theme_color(ImVec4 color) noexcept;
ImVec4 log_severity_color(LogSeverity severity) noexcept;
std::string format_elapsed_seconds_value(double elapsed_seconds);
const std::string& edit_field_buffer_text(const MapElementEditFieldState& field);
void set_edit_field_buffer(MapElementEditFieldState& field, const std::string& value);
bool parse_gui_edit_number(const std::string& text, double* parsed_value = nullptr);
std::optional<double> parse_complete_finite_number(const std::string& text);
MapElementNumericChoiceSet map_element_numeric_choices(
    MapElementNumericConstraint constraint);
int gui_numeric_choice_option_index(double value, MapElementNumericConstraint constraint);
int gui_numeric_choice_option_index(const std::string& text,
                                    MapElementNumericConstraint constraint);
void render_inline_wrapped_text(const char* label, const std::string& value);
double truncate_gui_thousandths(double value);
std::string format_gui_transform_number(double value);
MapElementEditFieldState* find_inspector_field(MapElementInspectorState& inspector,
                                                const std::string& key);
const MapElementEditFieldState* find_inspector_field(
    const MapElementInspectorState& inspector, const std::string& key);
bool validate_and_canonicalize_edit_field(MapElementEditFieldState& field,
                                          bool canonicalize);
bool row_kind_has_source_distance_string(const std::string& row_kind);
MapElementNumericConstraint structure_edit_numeric_constraint(const std::string& key);
std::uint64_t file_structure_revision(const std::vector<FileStructureNode>& nodes);

struct ListAssetSourcePathResult {
    std::string source_path;
    std::string resolved_path;
    std::string fallback_reason;
};

std::string resolve_list_asset_path(const std::string& list_file,
                                    const std::string& source_path);
ListAssetSourcePathResult make_list_asset_source_path(
    const std::string& list_file, const std::string& selected_file);
std::string list_asset_picker_initial_directory(const std::string& resolved_file,
                                                const std::string& list_file);
bool create_utf8_bve_file_exclusive(const std::filesystem::path& path,
                                    std::string_view content,
                                    std::string& error, bool validate_scenario = false);
bool create_utf8_bve_map_file_exclusive(const std::filesystem::path& path,
                                        std::string& error);
// Builds the official BveTs Scenario 2.00 file body for a new file from the
// wizard draft. Returns false and fills |error| when a value cannot be
// represented in a single-path official Scenario file.
bool build_new_scenario_file_content(const NewFileScenarioDraft& draft,
                                     std::string& content,
                                     std::string& error);
std::string_view new_bve_file_header(NewFileKind kind);
std::string_view new_file_resource_list_kind(NewFileKind kind);
std::optional<ResourceListKind> resource_list_kind_for_new_file(NewFileKind kind);
bool new_file_resource_list_is_already_referenced(
    const MapModel& model,
    const std::map<std::string, MapElementPendingChange>& changes,
    NewFileKind kind);
const char* resource_list_name_translation_key(ResourceListKind kind);
std::vector<TableRow> hydrate_repeater_rows(const KvMapSnapshot& snapshot);
std::vector<TableRow> hydrate_other_train_enable_rows(const KvMapSnapshot& snapshot);
std::vector<TableRow> hydrate_other_train_stop_rows(const KvMapSnapshot& snapshot);
std::vector<TableRow> hydrate_signal_aspect_rows(const KvMapSnapshot& snapshot);
void bind_station_position_edit_ids(MapModel& model);
void rebuild_speed_limit_runtime_cache(MapModel& model);
void annotate_own_track_transition_links(MapModel& model);
void normalize_cab_illuminance_preview_rows(MapModel& model);
MapModel hydrate_map_snapshot(const KvMapSnapshot& snapshot,
                              const std::string& path,
                              double snapshot_call_seconds);

bool row_kind_supports_delete(const std::string& row_kind);

struct RepeaterDeleteChain {
    std::vector<size_t> begin_source_indices;
    std::optional<size_t> end_source_index;
    size_t selected_begin_index = 0;
};

std::optional<RepeaterDeleteChain> repeater_delete_chain_for_edit_id(
    const MapModel& model, const std::string& edit_id);
std::string expected_source_hash_for_edit_target(
    const MapModel& model,
    const std::map<std::string, MapElementPendingChange>& pending_changes,
    const std::string& edit_id,
    const std::string& preferred_hash,
    const std::string& source_file_path);
std::string delete_expected_source_hash(
    const MapModel& model,
    const std::map<std::string, MapElementPendingChange>& pending_changes,
    void* handle,
    const MapElementDeleteRequest& request,
    std::string* metadata_error);
std::string inspector_row_field_value(const TableRow& row,
                                      const std::string& row_kind,
                                      const std::string& field_key);
void set_inspector_row_field_value(TableRow& row,
                                   const std::string& row_kind,
                                   const std::string& field_key,
                                   const std::string& value,
                                   double distance_origin);
bool resource_key_values_equal(std::string_view left, std::string_view right) noexcept;
bool track_key_values_equal(std::string_view left, std::string_view right) noexcept;
const TableRow* find_model_row_for_inspector_request(
    const MapModel& model,
    const MapElementInspectorRequest& request,
    std::string& resolved_edit_id,
    size_t& resolved_row_index);
std::string structure_model_path_for_key(const MapModel& model,
                                         const std::string& structure_key);
Canvas3DPlacementEditTarget scene_edit_target_from_row(
    const TableRow& row,
    Canvas3DSceneEditKind kind,
    std::string model_path = {});
bool environment_edit_fields_complete(const MapElementInspectorState& values,
                                      std::string_view row_kind, bool full_fog);
void normalize_station_preview_rows(MapModel& model);

bool is_repeater_structure_key_field(const MapElementEditFieldState& field);
bool is_coordinate_offset_field(std::string_view field);
bool is_section_values_field(std::string_view field);
bool is_section_values_field(const MapElementEditFieldState& field);
void reindex_repeater_structure_key_fields(MapElementInspectorState& inspector);
MapElementEditFieldState make_repeater_structure_key_field(
    const MapElementInspectorState& inspector, size_t index, const std::string& value);
void reindex_section_values_fields(MapElementInspectorState& inspector);
MapElementEditFieldState make_section_values_field(
    const MapElementInspectorState& inspector, size_t index, const std::string& value);
void set_inspector_coordinate_offsets_enabled(MapElementInspectorState& inspector,
                                              bool enabled);
bool inspector_coordinate_offsets_are_zero(const MapElementInspectorState& inspector);
MapElementInspectorRequest make_inspector_reload_request(
    const MapElementInspectorState& inspector);
const EditSourceFileInfo* find_model_source_file(const MapModel& model,
                                                 const std::string& path);
MapElementKeySource map_element_key_source_for_field(
    std::string_view row_kind, std::string_view field_key) noexcept;
void set_repeater_structure_keys(TableRow& row, std::vector<std::string> keys);
void replace_repeater_structure_key_fields(
    MapElementInspectorState& inspector,
    const std::vector<std::string>& structure_keys);
void normalize_optional_insertion_argument_enablement(
    MapElementInspectorState& inspector);
bool set_optional_insertion_argument_enabled(
    MapElementInspectorState& inspector, std::string_view field_key, bool included);

std::vector<std::string> new_element_target_candidates(const MapModel& model);
std::vector<std::string> new_file_reference_target_candidates(const MapModel& model);
void update_repeater_wizard_field_enablement(NewElementWizardState& wizard);
std::string own_track_curve_method(const NewElementWizardState& wizard);
void update_own_track_wizard_field_enablement(NewElementWizardState& wizard);

float distance_jump_input_width();
float distance_jump_control_width(const char* label, const char* button_label);
int distance_jump_input_filter(ImGuiInputTextCallbackData* data);
bool parse_distance_jump_input(const char* text, double& distance);

const std::vector<NewElementTemplate>& new_element_templates();

// C++17 has no standard source-location facility. Keep direct App logging at
// the call site so the Console always receives the current implementation file.
#define KME_ADD_LOG(...) add_log_at(__FILE__, __VA_ARGS__)
