/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#include "cli_arguments.h"
#include "debug_headless.h"
#include "kme.h"

#include <limits>
#include <memory>
#include <utility>

namespace kme::cli {
namespace {

template<class Options, class Runner, class Configure>
void add_command(CLI::App& parent, const char* name, const char* description,
                 std::function<int()>& action, Runner run, Configure configure) {
    auto options = std::make_shared<Options>();
    auto& command = *parent.add_subcommand(name, description);
    command.add_option("--headless-output", options->output_path, "Write the diagnostic report to FILE")
        ->type_name("FILE");
    configure(command, *options);
    command.callback([options, &action, run] {
        action = [options, run] { return run(*options); };
    });
}

template<class Options>
void map_path(CLI::App& command, Options& options) {
    command.add_option("map-path", options.path, "BVE Map file")->required();
    positive_option(command, "--unit-distance", options.unit_distance, "Sampling interval in metres")
        ->capture_default_str();
}

template<class Options>
void commit_option(CLI::App& command, Options& options) {
    command.add_flag("--commit", options.commit, "Commit the validated test edits to disk");
}

template<class Options>
void scenario_options(CLI::App& command, Options& options, const char* input_name) {
    command.add_option(input_name, options.path, "BVE input file")->required();
    command.add_option("--scenario-index", options.scenario_index, "Zero-based Route candidate")
        ->check(CLI::Range(0, 1000000))->capture_default_str();
    positive_option(command, "--unit-distance", options.unit_distance, "Sampling interval in metres")
        ->capture_default_str();
}

template<class Options>
void load_profile(CLI::App& command, Options& options) {
    command.add_option("--load-profile", options.load_profile, "Snapshot load profile")
        ->check(CLI::IsMember({"preview", "edit"}))->capture_default_str();
}

template<class Options, class Runner>
void add_map_command(CLI::App& group, const char* name, const char* description,
                     std::function<int()>& action, Runner run) {
    add_command<Options>(group, name, description, action, run, map_path<Options>);
}

template<class Options, class Runner>
void add_commit_command(CLI::App& group, const char* name, const char* description,
                        std::function<int()>& action, Runner run) {
    add_command<Options>(group, name, description, action, run, [](auto& command, auto& options) {
        map_path(command, options);
        commit_option(command, options);
    });
}

template<class Options>
void add_report_command(CLI::App& group, const char* name, const char* description,
                        std::function<int()>& action, int (*run)(const Options&)) {
    add_command<Options>(group, name, description, action, run, [](auto&, auto&) {});
}

} // namespace

void add_debug_commands(CLI::App& root, std::function<int()>& action) {
    auto& debug = *root.add_subcommand("debug", "Debug validation, diagnostics and benchmarks");
    debug.require_subcommand(1);

    add_command<HeadlessLoadOptions>(debug, "load-map", "Load a Map and report snapshot evidence", action,
        run_headless_load_map, [](auto& command, auto& options) {
            map_path(command, options);
            load_profile(command, options);
            command.add_option("--repeat", options.repeat, "Number of loads")
                ->check(CLI::Range(1, 10000))->capture_default_str();
        });
    add_command<HeadlessLoadScenarioOptions>(debug, "load-scenario", "Load Scenario and Route data", action,
        run_headless_load_scenario, [](auto& command, auto& options) {
            scenario_options(command, options, "scenario-path");
            load_profile(command, options);
            command.add_flag("--expect-no-map", options.expect_no_map, "Require a Scenario with an unavailable Route");
            command.add_flag("--scenario-edit-roundtrip", options.scenario_edit_roundtrip,
                "Exercise Scenario draft save and reopen on a fixture");
        });
    add_command<HeadlessCanvasImageOptions>(debug, "canvas-export", "Validate the five PNG export views", action,
        [](const auto& options) {
            return App::run_debug_headless_canvas_export(options.path, options.output_dir, options.output_path);
        }, [](auto& command, auto& options) {
            command.add_option("map-path", options.path, "BVE Map file")->required();
            command.add_option("--output-dir", options.output_dir, "Existing image output directory")->required();
        });
    add_report_command(debug, "scene-loader-contract", "Validate the scene model loader", action,
        run_debug_headless_scene_loader_contract);
    add_report_command(debug, "diagnostics-popup-bench", "Benchmark the diagnostics popup", action,
        App::run_debug_headless_diagnostics_popup_benchmark);
    add_command<HeadlessTableFindOptions>(debug, "table-find", "Validate table find and unused searches", action,
        [](const auto& options) { return App::run_debug_headless_table_find(options.output_path); }, [](auto&, auto&) {});
    add_report_command(debug, "settings-persistence", "Validate settings persistence", action,
        run_debug_headless_settings_persistence);
    add_report_command(debug, "touch-input", "Validate touch input", action,
        run_debug_headless_touch_input);

    add_command<HeadlessTableCacheBenchmarkOptions>(debug, "table-cache-bench", "Benchmark table cache and drawing", action,
        App::run_debug_headless_table_cache_benchmark, [](auto& command, auto& options) {
            map_path(command, options);
            command.add_option("--repeat", options.repeat, "Number of repeats")
                ->check(CLI::Range(1, 100))->capture_default_str();
        });
    add_command<HeadlessScene3DBenchmarkOptions>(debug, "scene3d-bench", "Benchmark the 3D scene", action,
        [](const auto& o) {
            return App::run_debug_headless_scene3d_benchmark(o.path, o.frames, o.unit_distance,
                o.max_frame_ms, o.window_back_m, o.window_forward_m, o.scene_model_workers,
                o.disable_scene_texture_cache, o.profile_stages, o.interaction, o.output_path);
        }, [](auto& command, auto& o) {
            map_path(command, o);
            command.add_option("--frames", o.frames, "Measured frame count")
                ->check(CLI::Range(1, 100000))->capture_default_str();
            positive_option(command, "--max-frame-ms", o.max_frame_ms, "CPU frame p95 budget in milliseconds")
                ->capture_default_str();
            command.add_option("--window-back-m", o.window_back_m, "Rear visibility distance")
                ->check(finite_number())->check(CLI::NonNegativeNumber)->capture_default_str();
            positive_option(command, "--window-forward-m", o.window_forward_m, "Forward visibility distance")
                ->capture_default_str();
            command.add_option("--scene-model-workers", o.scene_model_workers, "Override the scene worker count")
                ->check(CLI::Range(1, 8));
            command.add_flag("--disable-scene-texture-cache", o.disable_scene_texture_cache, "Disable scene texture caching");
            command.add_flag("--profile-stages", o.profile_stages, "Report stage timings");
            command.add_option("--interaction", o.interaction, "Camera workload")
                ->check(CLI::IsMember({"stationary", "moving"}))->capture_default_str();
        });
    add_command<HeadlessSceneCameraTransferOptions>(debug, "scene-camera-transfer", "Validate camera transfer", action,
        [](const auto& o) {
            return App::run_debug_headless_scene_camera_transfer(o.path, o.unit_distance,
                o.has_camera_distance, o.camera_distance, o.output_path);
        }, [](auto& command, auto& options) {
            map_path(command, options);
            command.template add_option_function<double>("--camera-distance", [&options](double value) {
                options.has_camera_distance = true;
                options.camera_distance = value;
            }, "Override the camera mileage")->check(finite_number());
        });
    add_map_command<HeadlessSourceAnchorOptions>(debug, "source-anchors", "Validate physical source anchors", action,
        [](const auto& o) { return App::run_debug_headless_source_anchors(o.path, o.unit_distance, o.output_path); });
    add_commit_command<HeadlessStationListEditOptions>(debug, "station-list-edit", "Validate Station List editing", action,
        run_debug_headless_station_list_edit);
    add_commit_command<HeadlessDistanceEditBatchOptions>(debug, "distance-edit-batch", "Validate mileage edit batches", action,
        run_debug_headless_distance_edit_batch);
    add_command<HeadlessAutoInsertDiagnosticsOptions>(debug, "auto-insert-diagnostics", "Validate insertion-boundary diagnostics", action,
        App::run_debug_headless_auto_insert_diagnostics, [](auto& command, auto& options) {
            command.add_option("fixture-directory", options.path, "Directory of mileage insertion fixtures")->required();
            positive_option(command, "--unit-distance", options.unit_distance, "Sampling interval in metres")
                ->capture_default_str();
        });
    add_commit_command<HeadlessRepeaterEditBatchOptions>(debug, "repeater-edit-batch", "Validate Repeater edit batches", action,
        run_debug_headless_repeater_edit_batch);
    add_commit_command<HeadlessRepeaterKeyEditOptions>(debug, "repeater-key-edit", "Validate Repeater chain renaming", action,
        run_debug_headless_repeater_key_edit);
    add_commit_command<HeadlessOtherTrackKeyEditOptions>(debug, "other-track-key-edit", "Validate other-track renaming", action,
        App::run_debug_headless_other_track_key_edit);
    add_commit_command<HeadlessSectionEditBatchOptions>(debug, "section-edit-batch", "Validate Section edit batches", action,
        run_debug_headless_section_edit_batch);
    add_commit_command<HeadlessNewElementEditOptions>(debug, "new-element-edit", "Validate new-element wizard editing", action,
        App::run_debug_headless_new_element_edit);
    add_map_command<HeadlessLegacyFogEditOptions>(debug, "legacy-fog-edit", "Validate Legacy.Fog editing", action,
        App::run_debug_headless_legacy_fog_edit);
    add_map_command<HeadlessPreTrainEditOptions>(debug, "pretrain-edit", "Validate PreTrain editing", action,
        App::run_debug_headless_pretrain_edit);
    add_map_command<HeadlessLightEditOptions>(debug, "light-edit", "Validate lighting edits", action,
        App::run_debug_headless_light_edit);
    add_map_command<HeadlessCurveParameterEditOptions>(debug, "curve-parameter-edit", "Validate curve parameter editing", action,
        App::run_debug_headless_curve_parameter_edit);
    add_map_command<HeadlessStationPutMarginEditOptions>(debug, "station-put-margin-edit", "Validate Station.Put margin editing", action,
        App::run_debug_headless_station_put_margin_edit);
    add_map_command<HeadlessSparseNewElementOptions>(debug, "sparse-new-element", "Validate inserts with sparse mileage anchors", action,
        App::run_debug_headless_sparse_new_element);

    add_command<HeadlessInsertEditOptions>(debug, "insert-edit", "Validate typed insertion", action,
        run_debug_headless_insert_edit, [](auto& command, auto& options) {
            map_path(command, options);
            commit_option(command, options);
            command.add_flag("--repeater-only", options.repeater_only, "Limit the check to Repeater inserts");
        });
    const auto include_options = [](auto& command, auto& options) {
        map_path(command, options);
        commit_option(command, options);
        command.add_option("--index", options.index, "Zero-based Include index")
            ->check(CLI::Range(0, std::numeric_limits<int>::max()))->capture_default_str();
    };
    add_command<HeadlessIncludeDeleteOptions>(debug, "include-delete", "Validate Include deletion", action,
        run_debug_headless_include_delete, include_options);
    add_command<HeadlessIncludeReplaceOptions>(debug, "include-replace", "Validate Include replacement", action,
        run_debug_headless_include_replace, [include_options](auto& command, auto& options) {
            include_options(command, options);
            command.add_option("--new-path", options.new_path, "Replacement BVE path")->required()
                ->check(CLI::Validator([](std::string& path) -> std::string {
                    if (path.find('\'') != std::string::npos) return "path contains a single quote";
                    return {};
                }, "BVE_PATH"));
        });
    add_map_command<HeadlessResourceListReplaceOptions>(debug, "resource-list-replace", "Validate resource-list replacement", action,
        App::run_debug_headless_resource_list_replace);
    add_command<HeadlessResourceListInsertOptions>(debug, "resource-list-insert", "Validate resource-list row insertion", action,
        App::run_debug_headless_resource_list_insert, [](auto& command, auto& options) {
            map_path(command, options);
            command.add_option("--kind", options.kind, "Resource list family")->required()
                ->transform(CLI::CheckedTransformer({std::pair<std::string, std::string>{"structure", "structure"},
                                                    {"signal", "signal"}}, CLI::ignore_case));
        });
    add_map_command<HeadlessNewFileWizardOptions>(debug, "new-file-wizard", "Validate the new-file wizard", action,
        App::run_debug_headless_new_file_wizard);
    add_command<HeadlessNewProjectOptions>(debug, "new-project", "Validate a new map project", action,
        App::run_debug_headless_new_project, [](auto& command, auto& options) {
            command.add_option("directory", options.directory, "Existing fixture directory")->required();
        });
    add_command<HeadlessScenarioLifecycleOptions>(debug, "scenario-lifecycle", "Validate Scenario load and save workflows", action,
        App::run_debug_headless_scenario_lifecycle, [](auto& command, auto& options) {
            scenario_options(command, options, "scenario-path");
        });
    add_command<HeadlessCreatorMessageOptions>(debug, "creator-message", "Validate creator message workflows", action,
        App::run_debug_headless_creator_message, [](auto& command, auto& options) {
            scenario_options(command, options, "map-or-scenario-path");
        });
    add_command<HeadlessScenarioCreateOptions>(debug, "scenario-create", "Validate Scenario creation", action,
        App::run_debug_headless_scenario_create, [](auto& command, auto& options) {
            command.add_option("scenario-path", options.path, "New Scenario file")->required();
            command.add_option("--route", options.route, "Existing BVE Map file")->required()->check(CLI::ExistingFile);
        });
    add_map_command<HeadlessFreshResourceListWorkflowOptions>(debug, "fresh-resource-list-workflow", "Validate edits to new resource lists", action,
        App::run_debug_headless_fresh_resource_list_workflow);
    add_command<HeadlessSignalAspectColumnsOptions>(debug, "signal-aspect-columns", "Validate Signal aspect columns", action,
        App::run_debug_headless_signal_aspect_columns, [](auto& command, auto& options) {
            command.add_option("map-or-scenario-path", options.path, "BVE Map or Scenario file")->required();
            positive_option(command, "--unit-distance", options.unit_distance, "Sampling interval in metres")
                ->capture_default_str();
        });
    add_map_command<HeadlessIncludeImportCreateOptions>(debug, "include-import-create", "Validate Include import and creation", action,
        run_debug_headless_include_import_create);
    add_command<HeadlessEditBenchmarkOptions>(debug, "edit-bench", "Benchmark the production editing paths", action,
        App::run_debug_headless_edit_benchmark, [](auto& command, auto& options) {
            map_path(command, options);
            command.add_option("--repeat", options.repeat, "Number of repeats")
                ->check(CLI::Range(1, 100))->capture_default_str();
            command.template add_option_function<std::string>("--scene", [&options](const std::string& value) {
                options.scene = value == "on";
            }, "Include the 3D scene")->check(CLI::IsMember({"off", "on"}));
            command.add_flag("--ui-frames", options.ui_frames, "Measure GUI CPU frames");
        });
    add_map_command<HeadlessEditRoundtripOptions>(debug, "edit-roundtrip", "Validate the editing round trip", action,
        [](const auto& o) { return App::run_debug_headless_edit_roundtrip(o.path, o.unit_distance, o.output_path); });
    add_command<HeadlessOwnTrackEditOptions>(debug, "own-track-edit", "Validate own-track edits", action,
        App::run_debug_headless_own_track_edit, [](auto& command, auto& options) {
            map_path(command, options);
            command.add_flag("--route-only", options.route_only,
                             "Run the checks for the supplied map");
        });
    add_commit_command<HeadlessOtherTrackEditOptions>(debug, "other-track-edit", "Validate other-track edits", action,
        App::run_debug_headless_other_track_edit);
    add_command<HeadlessOpenBenchmarkOptions>(debug, "open-bench", "Benchmark the Map open workflow", action,
        App::run_debug_headless_open_benchmark, [](auto& command, auto& options) {
            map_path(command, options);
            command.add_option("--repeat", options.repeat, "Number of opens")
                ->check(CLI::Range(1, 10000))->capture_default_str();
        });
    add_command<HeadlessPlanBenchmarkOptions>(debug, "plan-bench", "Benchmark the 2D plan", action,
        [](const auto& o) {
            return App::run_debug_headless_plan_benchmark(o.path, o.frames, o.unit_distance, o.pan_pixels,
                o.max_frame_ms, o.output_path, o.profile_stages, o.interaction);
        }, [](auto& command, auto& options) {
            map_path(command, options);
            command.add_option("--frames", options.frames, "Measured frame count")
                ->check(CLI::Range(1, 100000))->capture_default_str();
            command.add_option("--pan-pixels", options.pan_pixels, "Pan distance in pixels")
                ->check(finite_number())->capture_default_str();
            positive_option(command, "--max-frame-ms", options.max_frame_ms, "CPU frame p95 budget in milliseconds")
                ->capture_default_str();
            command.add_option("--interaction", options.interaction, "Plan workload")
                ->check(CLI::IsMember({"pan", "measure-stationary", "measure-moving",
                    "edit-stationary", "edit-drag", "edit-wheel"}))->capture_default_str();
            command.add_flag("--profile-stages", options.profile_stages, "Report stage timings");
        });
}

} // namespace kme::cli
