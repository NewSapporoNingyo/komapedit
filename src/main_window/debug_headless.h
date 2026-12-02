/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#pragma once

#include <iosfwd>
#include <string>
#include <string_view>
#include <vector>

#ifndef NDEBUG
#include <chrono>
#include <filesystem>
#include <streambuf>
#include <thread>

struct ImGuiContext;
struct ImPlotContext;

class HeadlessGuiContext {
public:
    HeadlessGuiContext();
    ~HeadlessGuiContext();
    HeadlessGuiContext(const HeadlessGuiContext&) = delete;
    HeadlessGuiContext& operator=(const HeadlessGuiContext&) = delete;
private:
    ImGuiContext* imgui_;
    ImPlotContext* implot_;
};

class HeadlessFailingOutputBuffer final : public std::streambuf {
public:
    explicit HeadlessFailingOutputBuffer(bool fail_on_flush) : fail_on_flush_(fail_on_flush) {}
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

enum class HeadlessOutputMode { Binary, TextWithBom, BinaryWithBom, QuietBinary };
std::ostream* open_headless_output(std::ofstream& file, const std::string& path,
                                   HeadlessOutputMode mode = HeadlessOutputMode::Binary);
std::string read_headless_file_bytes(const std::filesystem::path& path,
                                     const char* missing_file_prefix = nullptr);

struct HeadlessSceneWarmup {
    int waiting_frames;
    bool completed;
    std::chrono::steady_clock::time_point finished_at;
};

template<class Render, class Ready>
HeadlessSceneWarmup warm_headless_scene(std::chrono::steady_clock::time_point started,
                                        Render&& render, Ready&& ready) {
    for (int waiting_frames = 0; ; ++waiting_frames) {
        render();
        const bool completed = ready();
        const auto finished_at = std::chrono::steady_clock::now();
        if (completed || finished_at - started >= std::chrono::seconds(120)) {
            return {waiting_frames, completed, finished_at};
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

struct ID3D11Device;
struct ID3D11DeviceContext;

bool create_headless_d3d_device(ID3D11Device*& device, ID3D11DeviceContext*& context, const char*& driver);

class ScopedComApartment {
public:
    ScopedComApartment();
    ~ScopedComApartment();
    ScopedComApartment(const ScopedComApartment&) = delete;
    ScopedComApartment& operator=(const ScopedComApartment&) = delete;

    bool ready() const;

private:
    long result_;
};

struct HeadlessLoadOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    int repeat = 1;
    double unit_distance = 25.0;
    std::string load_profile = "preview";
    std::string error;
};

struct HeadlessCanvasImageOptions {
    bool requested = false;
    std::string path;
    std::string output_dir;
    std::string output_path;
    std::string error;
};

struct HeadlessLoadScenarioOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    int scenario_index = 0;
    double unit_distance = 25.0;
    std::string load_profile = "preview";
    // Expected degraded state: the scenario preview must load but no map may
    // load, because Route resolution is unavailable or the resolved target is
    // not a valid map. Marks the unavailable stage in the output.
    bool expect_no_map = false;
    bool scenario_edit_roundtrip = false;
    std::string error;
};

struct HeadlessPlanBenchmarkOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    int frames = 300;
    double unit_distance = 25.0;
    double pan_pixels = 8.0;
    double max_frame_ms = 16.667;
    std::string interaction = "pan";
    bool profile_stages = false;
    std::string error;
};

struct HeadlessScene3DBenchmarkOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    int frames = 300;
    double unit_distance = 25.0;
    double max_frame_ms = 16.67;
    double window_back_m = 100.0;
    double window_forward_m = 1200.0;
    int scene_model_workers = 0;
    bool disable_scene_texture_cache = false;
    bool profile_stages = false;
    std::string interaction = "stationary";
    std::string error;
};

struct HeadlessOpenBenchmarkOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    int repeat = 1;
    double unit_distance = 25.0;
    std::string error;
};

struct HeadlessTableCacheBenchmarkOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    int repeat = 5;
    double unit_distance = 25.0;
    std::string error;
};

struct HeadlessSceneCameraTransferOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    bool has_camera_distance = false;
    double camera_distance = 0.0;
    std::string error;
};

struct HeadlessSourceAnchorOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    std::string error;
};

struct HeadlessEditRoundtripOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    std::string error;
};

struct HeadlessEditBenchmarkOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    int repeat = 5;
    bool scene = false;
    bool ui_frames = false;
    std::string error;
};
HeadlessEditBenchmarkOptions parse_headless_edit_benchmark_options(const std::vector<std::string>& args);

struct HeadlessDistanceEditBatchOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    bool commit = false;
    std::string error;
};

struct HeadlessAutoInsertDiagnosticsOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    std::string error;
};

struct HeadlessOwnTrackEditOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    std::string error;
};

struct HeadlessOtherTrackEditOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    bool commit = false;
    std::string error;
};

struct HeadlessStationListEditOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    bool commit = false;
    std::string error;
};

struct HeadlessRepeaterEditBatchOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    bool commit = false;
    std::string error;
};

struct HeadlessRepeaterKeyEditOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    bool commit = false;
    std::string error;
};

struct HeadlessOtherTrackKeyEditOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    bool commit = false;
    std::string error;
};

struct HeadlessSectionEditBatchOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    bool commit = false;
    std::string error;
};

struct HeadlessInsertEditOptions {
    bool requested = false;
    bool repeater_only = false;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    bool commit = false;
    std::string error;
};

struct HeadlessIncludeDeleteOptions {
    bool requested = false;
    int index = 0;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    bool commit = false;
    std::string error;
};

// --debug-headless-include-replace: rewrites one include statement's path
// argument. new_path is the literal source text to embed (the GUI computes
// relative-first text; the headless check proves the typed edit and reparse).
struct HeadlessIncludeReplaceOptions {
    bool requested = false;
    int index = 0;
    std::string path;
    std::string new_path;
    std::string output_path;
    double unit_distance = 25.0;
    bool commit = false;
    std::string error;
};

struct HeadlessIncludeImportCreateOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    std::string error;
};

struct HeadlessResourceListReplaceOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    std::string error;
};

struct HeadlessResourceListInsertOptions {
    bool requested = false;
    std::string path;
    std::string kind;
    std::string output_path;
    double unit_distance = 25.0;
    std::string error;
};

struct HeadlessNewFileWizardOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    std::string error;
};

struct HeadlessNewProjectOptions {
    bool requested = false;
    std::string directory;
    std::string output_path;
    std::string error;
};

struct HeadlessScenarioCreateOptions {
    bool requested = false;
    std::string path;
    std::string route;
    std::string output_path;
    std::string error;
};

struct HeadlessScenarioLifecycleOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    int scenario_index = 0;
    double unit_distance = 25.0;
    std::string error;
};

struct HeadlessCreatorMessageOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    int scenario_index = 0;
    double unit_distance = 25.0;
    std::string error;
};

struct HeadlessFreshResourceListWorkflowOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    std::string error;
};

struct HeadlessSignalAspectColumnsOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    std::string error;
};

struct HeadlessNewElementEditOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    bool commit = false;
    std::string error;
};

struct HeadlessPreTrainEditOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    std::string error;
};

struct HeadlessLightEditOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    std::string error;
};

struct HeadlessLegacyFogEditOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    std::string error;
};

struct HeadlessCurveParameterEditOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    std::string error;
};

struct HeadlessStationPutMarginEditOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    std::string error;
};

struct HeadlessSparseNewElementOptions {
    bool requested = false;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    std::string error;
};

struct HeadlessTableFindOptions {
    bool requested = false;
    std::string output_path;
    std::string error;
};

struct HeadlessTouchInputOptions {
    bool requested = false;
    std::string output_path;
    std::string error;
};

struct HeadlessSettingsPersistenceOptions {
    bool requested = false;
    std::string output_path;
    std::string error;
};

struct HeadlessDiagnosticsPopupBenchOptions {
    bool requested = false;
    std::string output_path;
    std::string error;
};

struct HeadlessSceneLoaderContractOptions {
    bool requested = false;
    std::string output_path;
    std::string error;
};

struct HeadlessResourceSafetyContractResult {
    bool image_layout = false;
    bool image_decode = false;
    bool numeric_conversion = false;
};

HeadlessResourceSafetyContractResult run_debug_resource_safety_contract(
    const std::string& valid_image_path,
    const std::string& missing_image_path);

std::vector<std::string> command_line_args_utf8();
bool is_headless_load_map_command(std::string_view arg);
HeadlessLoadOptions parse_headless_load_options(const std::vector<std::string>& args);
HeadlessCanvasImageOptions parse_headless_canvas_image_options(const std::vector<std::string>& args);
HeadlessLoadScenarioOptions parse_headless_load_scenario_options(
    const std::vector<std::string>& args);
HeadlessPlanBenchmarkOptions parse_headless_plan_benchmark_options(const std::vector<std::string>& args);
HeadlessOpenBenchmarkOptions parse_headless_open_benchmark_options(const std::vector<std::string>& args);
HeadlessTableCacheBenchmarkOptions parse_headless_table_cache_benchmark_options(
    const std::vector<std::string>& args);
HeadlessScene3DBenchmarkOptions parse_headless_scene3d_benchmark_options(const std::vector<std::string>& args);
HeadlessSceneCameraTransferOptions parse_headless_scene_camera_transfer_options(const std::vector<std::string>& args);
HeadlessSourceAnchorOptions parse_headless_source_anchor_options(const std::vector<std::string>& args);
HeadlessEditRoundtripOptions parse_headless_edit_roundtrip_options(const std::vector<std::string>& args);
HeadlessOwnTrackEditOptions parse_headless_own_track_edit_options(
    const std::vector<std::string>& args);
HeadlessOtherTrackEditOptions parse_headless_other_track_edit_options(
    const std::vector<std::string>& args);
HeadlessDistanceEditBatchOptions parse_headless_distance_edit_batch_options(
    const std::vector<std::string>& args);
HeadlessAutoInsertDiagnosticsOptions parse_headless_auto_insert_diagnostics_options(
    const std::vector<std::string>& args);
HeadlessStationListEditOptions parse_headless_station_list_edit_options(
    const std::vector<std::string>& args);
HeadlessRepeaterEditBatchOptions parse_headless_repeater_edit_batch_options(
    const std::vector<std::string>& args);
HeadlessRepeaterKeyEditOptions parse_headless_repeater_key_edit_options(
    const std::vector<std::string>& args);
HeadlessOtherTrackKeyEditOptions parse_headless_other_track_key_edit_options(
    const std::vector<std::string>& args);
HeadlessSectionEditBatchOptions parse_headless_section_edit_batch_options(
    const std::vector<std::string>& args);
HeadlessInsertEditOptions parse_headless_insert_edit_options(
    const std::vector<std::string>& args);
HeadlessIncludeDeleteOptions parse_headless_include_delete_options(
    const std::vector<std::string>& args);
HeadlessIncludeReplaceOptions parse_headless_include_replace_options(
    const std::vector<std::string>& args);
HeadlessIncludeImportCreateOptions parse_headless_include_import_create_options(
    const std::vector<std::string>& args);
HeadlessResourceListReplaceOptions parse_headless_resource_list_replace_options(
    const std::vector<std::string>& args);
HeadlessResourceListInsertOptions parse_headless_resource_list_insert_options(
    const std::vector<std::string>& args);
HeadlessNewFileWizardOptions parse_headless_new_file_wizard_options(
    const std::vector<std::string>& args);
HeadlessNewProjectOptions parse_headless_new_project_options(
    const std::vector<std::string>& args);
HeadlessScenarioCreateOptions parse_headless_scenario_create_options(
    const std::vector<std::string>& args);
HeadlessScenarioLifecycleOptions parse_headless_scenario_lifecycle_options(
    const std::vector<std::string>& args);
HeadlessCreatorMessageOptions parse_headless_creator_message_options(
    const std::vector<std::string>& args);
HeadlessFreshResourceListWorkflowOptions
parse_headless_fresh_resource_list_workflow_options(
    const std::vector<std::string>& args);
HeadlessSignalAspectColumnsOptions parse_headless_signal_aspect_columns_options(
    const std::vector<std::string>& args);
HeadlessNewElementEditOptions parse_headless_new_element_edit_options(
    const std::vector<std::string>& args);
HeadlessLightEditOptions parse_headless_light_edit_options(
    const std::vector<std::string>& args);
HeadlessPreTrainEditOptions parse_headless_pretrain_edit_options(
    const std::vector<std::string>& args);
HeadlessLegacyFogEditOptions parse_headless_legacy_fog_edit_options(
    const std::vector<std::string>& args);
HeadlessCurveParameterEditOptions parse_headless_curve_parameter_edit_options(
    const std::vector<std::string>& args);
HeadlessStationPutMarginEditOptions parse_headless_station_put_margin_edit_options(
    const std::vector<std::string>& args);
HeadlessSparseNewElementOptions parse_headless_sparse_new_element_options(
    const std::vector<std::string>& args);
HeadlessTableFindOptions parse_headless_table_find_options(const std::vector<std::string>& args);
HeadlessTouchInputOptions parse_headless_touch_input_options(const std::vector<std::string>& args);
HeadlessSettingsPersistenceOptions parse_headless_settings_persistence_options(
    const std::vector<std::string>& args);
HeadlessDiagnosticsPopupBenchOptions parse_headless_diagnostics_popup_bench_options(
    const std::vector<std::string>& args);
HeadlessSceneLoaderContractOptions parse_headless_scene_loader_contract_options(
    const std::vector<std::string>& args);
int run_headless_load_map(const HeadlessLoadOptions& options);
int run_headless_load_scenario(const HeadlessLoadScenarioOptions& options);
int run_debug_headless_distance_edit_batch(const HeadlessDistanceEditBatchOptions& options);
int run_debug_headless_station_list_edit(const HeadlessStationListEditOptions& options);
int run_debug_headless_repeater_edit_batch(const HeadlessRepeaterEditBatchOptions& options);
int run_debug_headless_repeater_key_edit(const HeadlessRepeaterKeyEditOptions& options);
int run_debug_headless_section_edit_batch(const HeadlessSectionEditBatchOptions& options);
int run_debug_headless_insert_edit(const HeadlessInsertEditOptions& options);
int run_debug_headless_include_delete(const HeadlessIncludeDeleteOptions& options);
int run_debug_headless_include_replace(const HeadlessIncludeReplaceOptions& options);
int run_debug_headless_include_import_create(
    const HeadlessIncludeImportCreateOptions& options);
int run_debug_headless_touch_input(const HeadlessTouchInputOptions& options);
int run_debug_headless_settings_persistence(
    const HeadlessSettingsPersistenceOptions& options);
int run_debug_headless_scene_loader_contract(
    const HeadlessSceneLoaderContractOptions& options);
#endif
