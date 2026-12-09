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
#include "offscreen_device.h"
#include <chrono>
#include <filesystem>
#include <streambuf>
#include <thread>

struct ImGuiContext;
struct ImPlotContext;
struct MapModel;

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
std::string source_hash_for_path(const MapModel& model, const std::string& path);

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

struct HeadlessLoadOptions {
    std::string path;
    std::string output_path;
    int repeat = 1;
    double unit_distance = 25.0;
    std::string load_profile = "preview";
};

struct HeadlessCanvasImageOptions {
    std::string path;
    std::string output_dir;
    std::string output_path;
};

struct HeadlessLoadScenarioOptions {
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
};

struct HeadlessPlanBenchmarkOptions {
    std::string path;
    std::string output_path;
    int frames = 300;
    double unit_distance = 25.0;
    double pan_pixels = 8.0;
    double max_frame_ms = 16.667;
    std::string interaction = "pan";
    bool profile_stages = false;
};

struct HeadlessScene3DBenchmarkOptions {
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
};

struct HeadlessOpenBenchmarkOptions {
    std::string path;
    std::string output_path;
    int repeat = 1;
    double unit_distance = 25.0;
};

struct HeadlessTableCacheBenchmarkOptions {
    std::string path;
    std::string output_path;
    int repeat = 5;
    double unit_distance = 25.0;
};

struct HeadlessSceneCameraTransferOptions {
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    bool has_camera_distance = false;
    double camera_distance = 0.0;
};

struct HeadlessSourceAnchorOptions {
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
};

struct HeadlessEditRoundtripOptions {
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
};

struct HeadlessEditBenchmarkOptions {
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    int repeat = 5;
    bool scene = false;
    bool ui_frames = false;
};

struct HeadlessDistanceEditBatchOptions {
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    bool commit = false;
};

struct HeadlessAutoInsertDiagnosticsOptions {
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
};

struct HeadlessOwnTrackEditOptions {
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    bool route_only = false;
};

struct HeadlessOtherTrackEditOptions {
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    bool commit = false;
};

struct HeadlessStationListEditOptions {
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    bool commit = false;
};

struct HeadlessRepeaterEditBatchOptions {
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    bool commit = false;
};

struct HeadlessRepeaterKeyEditOptions {
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    bool commit = false;
};

struct HeadlessOtherTrackKeyEditOptions {
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    bool commit = false;
};

struct HeadlessSectionEditBatchOptions {
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    bool commit = false;
};

struct HeadlessInsertEditOptions {
    bool repeater_only = false;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    bool commit = false;
};

struct HeadlessIncludeDeleteOptions {
    int index = 0;
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    bool commit = false;
};

// --debug-headless-include-replace: rewrites one include statement's path
// argument. new_path is the literal source text to embed (the GUI computes
// relative-first text; the headless check proves the typed edit and reparse).
struct HeadlessIncludeReplaceOptions {
    int index = 0;
    std::string path;
    std::string new_path;
    std::string output_path;
    double unit_distance = 25.0;
    bool commit = false;
};

struct HeadlessIncludeImportCreateOptions {
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
};

struct HeadlessResourceListReplaceOptions {
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
};

struct HeadlessResourceListInsertOptions {
    std::string path;
    std::string kind;
    std::string output_path;
    double unit_distance = 25.0;
};

struct HeadlessNewFileWizardOptions {
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
};

struct HeadlessNewProjectOptions {
    std::string directory;
    std::string output_path;
};

struct HeadlessScenarioCreateOptions {
    std::string path;
    std::string route;
    std::string output_path;
};

struct HeadlessScenarioLifecycleOptions {
    std::string path;
    std::string output_path;
    int scenario_index = 0;
    double unit_distance = 25.0;
};

struct HeadlessCreatorMessageOptions {
    std::string path;
    std::string output_path;
    int scenario_index = 0;
    double unit_distance = 25.0;
};

struct HeadlessFreshResourceListWorkflowOptions {
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
};

struct HeadlessSignalAspectColumnsOptions {
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
};

struct HeadlessNewElementEditOptions {
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
    bool commit = false;
};

struct HeadlessPreTrainEditOptions {
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
};

struct HeadlessLightEditOptions {
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
};

struct HeadlessLegacyFogEditOptions {
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
};

struct HeadlessCurveParameterEditOptions {
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
};

struct HeadlessStationPutMarginEditOptions {
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
};

struct HeadlessSparseNewElementOptions {
    std::string path;
    std::string output_path;
    double unit_distance = 25.0;
};

struct HeadlessTableFindOptions {
    std::string output_path;
};

struct HeadlessTouchInputOptions {
    std::string output_path;
};

struct HeadlessSettingsPersistenceOptions {
    std::string output_path;
};

struct HeadlessDiagnosticsPopupBenchOptions {
    std::string output_path;
};

struct HeadlessSceneLoaderContractOptions {
    std::string output_path;
};

struct HeadlessResourceSafetyContractResult {
    bool image_layout = false;
    bool image_decode = false;
    bool numeric_conversion = false;
};

HeadlessResourceSafetyContractResult run_debug_resource_safety_contract(
    const std::string& valid_image_path,
    const std::string& missing_image_path);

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
