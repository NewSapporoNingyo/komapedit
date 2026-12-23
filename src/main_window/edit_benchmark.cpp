/*
 * Copyright (c) 2026 Sapporo_ningyo
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */
#include "kme.h"
#include "app_settings.h"
#include "debug_headless.h"
#include "canvas3D.h"
#include "maploader.h"
#include "text_decoder.h"
#include "implot.h"
#include <windows.h>
#include <d3d11.h>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <stdexcept>

#ifndef NDEBUG
namespace {
namespace fs = std::filesystem;

fs::path benchmark_path(const std::string& path) { return fs::path(utf8_to_wide(path)); }
std::string benchmark_bytes(const fs::path& path) {
    return kme::maploader::read_binary_file(path);
}
std::uint64_t benchmark_hash(const std::string& bytes) {
    std::uint64_t value = 14695981039346656037ull;
    for (unsigned char byte : bytes) { value ^= byte; value *= 1099511628211ull; }
    return value;
}
bool benchmark_contains(const fs::path& root, const fs::path& path) {
    const auto relative = path.lexically_normal().lexically_relative(root.lexically_normal());
    return !relative.empty() && !relative.is_absolute() && *relative.begin() != "..";
}
void require_benchmark(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}
// Independent regular-file copies preserve every relative reference, including
// model textures. Never create links to the protected originals.
class BenchmarkCopy {
public:
    explicit BenchmarkCopy(const fs::path& source) {
        require_benchmark(source != source.root_path(), "refusing to copy a drive root");
        root_ = fs::temp_directory_path() / ("komapedit-edit-bench-" +
            std::to_string(GetCurrentProcessId()) + "-" +
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        require_benchmark(fs::create_directory(root_), "temporary benchmark directory collision");
        try {
            for (const auto& entry : fs::recursive_directory_iterator(source)) {
                const DWORD attributes = GetFileAttributesW(entry.path().c_str());
                require_benchmark(attributes != INVALID_FILE_ATTRIBUTES &&
                    (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0,
                    "benchmark copy refuses reparse points: " + wide_to_utf8(entry.path().wstring()));
                const fs::path target = root_ / entry.path().lexically_relative(source);
                if (entry.is_directory()) fs::create_directories(target);
                else if (entry.is_regular_file()) fs::copy_file(entry.path(), target);
                else throw std::runtime_error("unsupported benchmark copy entry");
            }
        } catch (...) { cleanup(); throw; }
    }
    ~BenchmarkCopy() { cleanup(); }
    const fs::path& root() const { return root_; }
private:
    void cleanup() noexcept {
        std::error_code error;
        fs::path parent = fs::temp_directory_path(error);
        if (!parent.has_filename()) parent = parent.parent_path();
        if (!error && !root_.empty() && root_.parent_path() == parent &&
            root_.filename().wstring().find(L"komapedit-edit-bench-") == 0) {
            fs::remove_all(root_, error);
        }
    }
    fs::path root_;
};
}

int App::run_debug_headless_edit_benchmark(const HeadlessEditBenchmarkOptions& options) {
    std::ofstream file;
    std::ostream* out = open_headless_output(file, options.output_path, HeadlessOutputMode::QuietBinary);
    if (!out) return 1;
    *out << "command=debug-headless-edit-bench build=Debug scene=" << (options.scene ? "on" : "off")
         << " repeat=" << options.repeat << " unit_distance=" << options.unit_distance
         << " window_back_m=100 window_forward_m=1200 canvas=1260x680\n"
         << "input=" << options.path << "\n";
    out->flush();

    const HRESULT apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    int result_code = 0;
    std::map<std::string, std::string> protected_sources;
    std::map<std::string, std::vector<double>> measurements;
    fs::path copy_root_used;
    try {
        require_benchmark(SUCCEEDED(apartment) || apartment == RPC_E_CHANGED_MODE, "COM initialization failed");
        if (options.scene || options.ui_frames) {
            D3D_FEATURE_LEVEL level{};
            require_benchmark(SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &device, &level, &context)),
                "hardware Direct3D device creation failed");
        }
        HeadlessGuiContext gui;
        if (options.ui_frames) ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;

        LoadResult initial = load_map_worker(options.path, options.unit_distance,
            false, 0, 0, options.unit_distance, LoadModelOptions{true});
        require_benchmark(initial.ok, "input load failed: " + initial.error);
        const fs::path input_map = benchmark_path(initial.model.file_structure.front().absolute_path);
        fs::path source_root = input_map.parent_path();
        auto include_path = [&](const std::string& text) {
            if (text.empty()) return;
            const fs::path path = benchmark_path(text).lexically_normal();
            while (!benchmark_contains(source_root, path) && source_root != source_root.root_path()) {
                source_root = source_root.parent_path();
            }
            require_benchmark(source_root != source_root.root_path(), "route dependencies have no bounded common directory");
        };
        for (const auto& source : initial.model.edit_files) {
            protected_sources.emplace(source.file_path, benchmark_bytes(benchmark_path(source.file_path)));
            include_path(source.file_path);
        }
        for (const auto& row : initial.model.structure_models) include_path(table_cell(row, "resolvedFilePath"));
        for (const auto& row : initial.model.sound_list) include_path(table_cell(row, "resolvedFilePath"));
        initial.handle.reset();
        *out << "copy_source_root=" << wide_to_utf8(source_root.wstring()) << "\n";
        out->flush();

        auto run = [&](const std::string& map_path, const fs::path* writable_root, int iteration) {
            LoadResult loaded = load_map_worker(map_path, options.unit_distance,
                false, 0, 0, options.unit_distance, LoadModelOptions{true});
            require_benchmark(loaded.ok, "benchmark load failed: " + loaded.error);
            UserSettings settings;
            settings.language = Language::En;
            App app(device, settings, 1.0f, false, false);
            app.adopt_headless_map(loaded, options.unit_distance);
            app.cp_interval_ = options.unit_distance;
            app.rebuild_marker_overlay_cache();
            app.reset_marker_visibility();
            const std::string map_source_path = app.model_.file_structure.front().absolute_path;
            std::map<std::string, std::string> disk_before;
            for (const auto& source : app.model_.edit_files) {
                if (writable_root) require_benchmark(benchmark_contains(*writable_root, benchmark_path(source.file_path)),
                    "copy still refers to an original source; Save prohibited: " + source.file_path);
                disk_before.emplace(source.file_path, benchmark_bytes(benchmark_path(source.file_path)));
            }
            auto render = [&]() {
                ImGui::NewFrame();
                ImGui::SetNextWindowPos(ImVec2(0, 0));
                ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
                ImGui::Begin("EditBenchmark", nullptr, ImGuiWindowFlags_NoSavedSettings);
                app.scene_preview_canvas_->render_scene_preview(ImVec2(1260, 680));
                ImGui::End();
                ImGui::EndFrame();
            };
            auto settle = [&]() {
                if (!options.scene) return;
                const auto started = std::chrono::steady_clock::now();
                const auto warmup = warm_headless_scene(started, render, [&] {
                    return !app.scene_preview_canvas_->scene_stats().loading;
                });
                require_benchmark(warmup.completed, "model loading timed out");
                for (int frame = 0; frame < 5; ++frame) render();
            };
            if (options.scene) {
                app.scene_preview_started_ = true;
                app.window_visibility_.show_scene_preview_window = true;
                app.scene_preview_canvas_->set_scene_window(100, 1200);
                ImGui::NewFrame();
                app.rebuild_scene_preview(false, false);
                ImGui::EndFrame();
                if (app.scene_preview_dirty_) {
                    std::lock_guard<std::mutex> lock(app.log_mutex_);
                    for (const auto& line : app.logs_) *out << line.text << "\n";
                }
                require_benchmark(!app.scene_preview_dirty_, "initial scene build failed");
                app.scene_preview_canvas_->jump_scene_camera_to_distance(app.dmin_ + 500.0);
                settle();
            }
            *out << "workload iteration=" << iteration << " writable=" << (writable_root ? 1 : 0)
                 << " sources=" << disk_before.size() << " statements=" << app.model_.edit_statements.size()
                 << " structures=" << app.model_.structures.size() << " repeaters=" << app.model_.repeaters.size()
                 << " tracks=" << app.model_.other_tracks.size();
            if (options.scene) {
                const auto stats = app.scene_preview_canvas_->scene_stats();
                *out << " models_ready=" << stats.model_ready_count << " models_failed=" << stats.model_failed_count
                     << " instances=" << stats.instance_count << " camera=" << stats.camera_distance;
            }
            *out << "\n";

            auto target = [&](const std::string& kind, const char* field, const char* method) {
                const auto* rows = inspector_rows_for_kind(app.model_, kind);
                require_benchmark(rows != nullptr, "missing row family: " + kind);
                for (const auto& row : *rows) {
                    if (row.edit_id.empty() || (!std::string(method).empty() &&
                        ascii_lower(table_cell(row, "method")) != method)) continue;
                    app.open_element_inspector({row.edit_id, kind});
                    if ((kind == "repeater" || kind == "structure.put") &&
                        app.inspector_.source_zero_offset_method) continue;
                    const auto* value = find_inspector_field(app.inspector_, field);
                    if (!value || value->read_only || value->disabled) continue;
                    bool form_valid = true;
                    for (auto existing : app.inspector_.fields) {
                        if (!existing.read_only &&
                            ((existing.required && trim_gui_ascii_copy(edit_field_buffer_text(existing)).empty()) ||
                             !validate_and_canonicalize_edit_field(existing, false))) {
                            *out << "target_skipped kind=" << kind << " field=" << existing.key << " reason=invalid_baseline_form\n";
                            form_valid = false;
                            break;
                        }
                    }
                    if (form_valid) return row.edit_id;
                }
                throw std::runtime_error("no writable benchmark target: " + kind + "." + field);
            };
            const std::string structure = target("structure.put", "x", "");
            const std::string repeater = target("repeater", "x", "");
            const std::string gauge = target("curve", "radius", "curve.setgauge");
            *out << "targets structure=" << structure << " repeater=" << repeater << " gauge=" << gauge << "\n";
            const auto camera = app.scene_preview_canvas_->scene_camera_pose();

            if (options.ui_frames) {
                constexpr int warmup_frames = 5;
                constexpr int measured_frames = 240;
                constexpr auto period = std::chrono::microseconds(16667);
                const auto frame = [&] {
                    ImGui::NewFrame();
                    app.render();
                    ImGui::Render();
                    app.on_frame_presented();
                };
                for (int i = 0; i < warmup_frames; ++i) frame();
                require_benchmark(app.open_element_inspector({structure, "structure.put"}),
                                  "frame benchmark could not open the Structure Inspector");
                using GizmoMode = Canvas3DPlacementGizmoMode;
                if (options.scene) {
                    require_benchmark(app.sync_scene_placement_edit_from_inspector() &&
                        app.scene_preview_canvas_->set_scene_placement_gizmo_mode(GizmoMode::Rotate),
                        "could not select the rotation gizmo");
                    app.inspector_.scene_gizmo_mode = GizmoMode::Rotate;
                }
                auto& x = *find_inspector_field(app.inspector_, "x");
                set_edit_field_buffer(x, format_double(std::stod(edit_field_buffer_text(x)) + 0.125, 6));
                const auto submitted = std::chrono::steady_clock::now();
                app.enable_live_map_edits();
                app.stage_inspector_hot_edit(true);
                bool published = false;
                for (int i = 0; i < measured_frames; ++i) {
                    const auto start = std::chrono::steady_clock::now();
                    frame();
                    const auto end = std::chrono::steady_clock::now();
                    measurements["ui_frame_cpu"].push_back(
                        std::chrono::duration<double, std::milli>(end - start).count());
                    if (!published && app.has_pending_edits()) {
                        published = true;
                        measurements["submit_to_publication"].push_back(
                            std::chrono::duration<double, std::milli>(end - submitted).count());
                    }
                    std::this_thread::sleep_until(start + period);
                }
                require_benchmark(published && benchmark_bytes(benchmark_path(map_source_path)) ==
                    disk_before.at(map_source_path), "frame benchmark did not publish a memory edit");
                if (options.scene) {
                    require_benchmark(app.sync_scene_placement_edit_from_inspector() &&
                        app.scene_preview_canvas_->scene_placement_gizmo_mode() == GizmoMode::Rotate,
                        "hot publication reset the active rotation gizmo");
                    require_benchmark(app.open_element_inspector({repeater, "repeater"}) &&
                        app.sync_scene_placement_edit_from_inspector() &&
                        app.scene_preview_canvas_->scene_placement_gizmo_mode() == GizmoMode::Translate,
                        "a new target did not start in translation mode");
                    *out << "gizmo_mode_after_publication=PASS\n";
                }
                return;
            }

            auto complete = [&](const char* name) {
                app.process_pending_element_inspector();
                if (options.scene && app.scene_preview_dirty_) {
                    app.rebuild_scene_preview(app.scene_preview_preserve_models_on_rebuild_,
                                              app.scene_preview_preserve_camera_on_rebuild_);
                    require_benchmark(!app.scene_preview_dirty_, "edit scene rebuild failed");
                }
                if (options.scene) {
                    GuiTiming::Activation activation(app.active_edit_timing());
                    GuiTiming::Stage stage(kme::timing::GuiStage::SceneFirstFrame);
                    render();
                    app.edit_timing_wait_scene_frame_ = false;
                }
                app.finish_edit_timing();
                {
                    std::lock_guard<std::mutex> lock(app.log_mutex_);
                    for (const auto& line : app.logs_) {
                        if (line.text.find("edit timing:") != std::string::npos || line.severity == LogSeverity::Error)
                            *out << line.text << "\n";
                    }
                    app.logs_.clear();
                }
                out->flush();
                require_benchmark(!app.edit_timing_, "operation timing did not finish");
                require_benchmark(app.edit_timing_outcome_ == "success", std::string("edit failed: ") + name +
                    " outcome=" + std::string(app.edit_timing_outcome_) + " status=" + app.program_status_key_);
                require_benchmark(!app.program_status_elapsed_suffix_.empty(), "status elapsed time missing");
                for (const char* stage : {"table.invalidate", "plan.markers", "snapshot.hydrate",
                                          "scene.map_content", "scene.dynamic_content", "scene.rebuild"}) {
                    require_benchmark(app.last_edit_timing_.count(stage) <= 1,
                        std::string("repeated transaction work: ") + stage);
                }
                if (app.last_edit_timing_.count("scene.rebuild")) {
                    require_benchmark(app.last_edit_timing_.count("scene.map_content") == 0 &&
                        app.last_edit_timing_.count("scene.dynamic_content") == 0,
                        "full scene rebuild repeated a local refresh");
                }
                if (options.scene) {
                    const auto after = app.scene_preview_canvas_->scene_camera_pose();
                    require_benchmark(camera.valid && after.valid &&
                        std::abs(camera.distance - after.distance) < 1e-9 &&
                        std::abs(camera.x - after.x) < 1e-9 && std::abs(camera.y - after.y) < 1e-9 &&
                        std::abs(camera.z - after.z) < 1e-9 && std::abs(camera.theta - after.theta) < 1e-9 &&
                        std::abs(camera.pitch - after.pitch) < 1e-9, "edit changed the camera pose");
                    const auto stats = app.scene_preview_canvas_->scene_stats();
                    require_benchmark(!stats.loading && stats.model_ready_count > 0 &&
                        stats.model_ready_count + stats.model_failed_count == stats.model_path_count,
                        "edit reloaded models instead of reusing the completed initial load");
                }
                *out << "sample iteration=" << iteration << " case=" << name
                     << " writable=" << (writable_root ? 1 : 0)
                     << " total_ms=" << std::fixed << std::setprecision(3) << app.last_edit_seconds_ * 1000.0 << "\n";
                if (writable_root) measurements[name].push_back(app.last_edit_seconds_ * 1000.0);
                out->flush();
                const auto settle_started = std::chrono::steady_clock::now();
                settle();
                if (options.scene) *out << "async_settle case=" << name << " excluded_from_total_ms="
                    << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - settle_started).count() << "\n";
            };
            auto apply = [&](const std::string& id, const std::string& kind, const char* field, double delta, const char* name) {
                app.open_element_inspector({id, kind});
                auto* value = find_inspector_field(app.inspector_, field);
                require_benchmark(value && !value->read_only, "Inspector field unavailable");
                const double before = std::stod(edit_field_buffer_text(*value));
                set_edit_field_buffer(*value, format_double(before + delta, 6));
                app.apply_inspector_changes();
                complete(name);
                const auto* rows = inspector_rows_for_kind(app.model_, kind);
                const auto found = std::find_if(rows->begin(), rows->end(), [&](const TableRow& row) { return row.edit_id == id; });
                require_benchmark(found != rows->end(), "stable edit ID lost after Apply");
                app.open_element_inspector({id, kind});
                const auto* actual = find_inspector_field(app.inspector_, field);
                require_benchmark(actual && std::abs(std::stod(edit_field_buffer_text(*actual)) - before - delta) < 1e-6,
                    "edited value differs from requested value");
                if (options.scene && (kind == "structure.put" || kind == "repeater")) {
                    require_benchmark(app.scene_preview_canvas_->debug_check_scene_edit_target(
                        scene_edit_target_from_row(*found, kind == "repeater"
                            ? Canvas3DSceneEditKind::Repeater : Canvas3DSceneEditKind::Structure)),
                        "scene placement or cached transform differs from the edited row");
                }
            };
            apply(structure, "structure.put", "x", 0.125, "first_apply");
            apply(structure, "structure.put", "x", 0.125, "repeat_apply");
            apply(repeater, "repeater", "x", 0.125, "repeater_apply");
            apply(gauge, "curve", "radius", 0.001, "geometry_mixed_apply");
            app.request_element_delete(structure, "structure.put");
            app.process_pending_element_delete();
            complete("pending_delete");
            require_benchmark(app.row_is_pending_delete(structure), "deletion missing from ledger");
            for (const auto& source : disk_before) require_benchmark(
                benchmark_bytes(benchmark_path(source.first)) == source.second, "memory edit wrote a source file");
            *out << "memory_sources_unchanged=1\n";
            if (writable_root) {
                for (const auto& source : app.model_.edit_files) require_benchmark(
                    benchmark_contains(*writable_root, benchmark_path(source.file_path)), "Save target escaped temporary root");
                require_benchmark(app.save_pending_document_changes(), "Save failed");
                complete("save");
                require_benchmark(app.pending_edit_changes_.empty(), "Save retained ledger");
                apply(repeater, "repeater", "x", 0.125, "post_save_apply");
            }
            require_benchmark(app.discard_pending_edits(), "Revert failed");
            app.process_pending_element_inspector();
            if (options.scene && app.scene_preview_dirty_) app.rebuild_scene_preview(true, true);
            if (options.scene) {
                GuiTiming::Activation activation(app.active_edit_timing());
                GuiTiming::Stage stage(kme::timing::GuiStage::SceneFirstFrame);
                render();
                app.edit_timing_wait_scene_frame_ = false;
            }
            app.finish_edit_timing();
            require_benchmark(app.pending_edit_changes_.empty(), "Revert retained ledger");
            LoadResult reloaded = load_map_worker(map_path, options.unit_distance, false, 0, 0,
                options.unit_distance, LoadModelOptions{true});
            require_benchmark(reloaded.ok, "fresh reload failed");
            require_benchmark(reloaded.model.structures.size() == app.model_.structures.size(), "reload row count mismatch");
            for (const char* kind : {"structure.put", "repeater", "curve", "gradient", "otherTrack.change"}) {
                const auto* expected = inspector_rows_for_kind(reloaded.model, kind);
                const auto* actual = inspector_rows_for_kind(app.model_, kind);
                require_benchmark(expected && actual && expected->size() == actual->size(), "reload family mismatch");
                for (size_t row = 0; row < expected->size(); ++row) {
                    for (const auto& field : (*expected)[row].cells) {
                        // A fresh disk load has a new identity session; source metadata and
                        // edit linkage may differ. Compare row order and semantic cells.
                        if (!field.first.empty() && field.first.front() == '_') continue;
                        if (field.first == "filePath" || field.first == "line" || field.first == "column" ||
                            field.first == "order" || field.first == "rowNumber") continue;
                        require_benchmark(table_cell((*actual)[row], field.first.c_str()) == field.second,
                            std::string("reload preview value mismatch: ") + kind + "." + field.first);
                    }
                }
            }
            *out << "reload=PASS\n";
        };

        const auto run_lifecycle_contracts = [&] {
        run(options.path, nullptr, 0);
        BenchmarkCopy copy(source_root);
        copy_root_used = copy.root();
        const fs::path copied_map = copy.root() / input_map.lexically_relative(source_root);
        const std::string copied_path = wide_to_utf8(copied_map.wstring());
        *out << "copy_root=" << wide_to_utf8(copy.root().wstring()) << "\n";
        for (int iteration = 1; iteration <= options.repeat; ++iteration) {
            // Restore only independent source copies outside the timed region.
            for (const auto& source : protected_sources) {
                const fs::path destination = copy.root() / benchmark_path(source.first).lexically_normal().lexically_relative(source_root);
                require_benchmark(benchmark_contains(copy.root(), destination), "fixture restore escaped temporary root");
                std::ofstream restore(destination, std::ios::binary | std::ios::trunc);
                restore.write(source.second.data(), static_cast<std::streamsize>(source.second.size()));
                restore.close();
                require_benchmark(static_cast<bool>(restore), "fixture source restore failed");
            }
            run(copied_path, &copy.root(), iteration);
        }

        // A mixed insert/alignment batch used to hydrate the full snapshot twice.
        // Keep this deterministic regression outside the measured real-route runs.
        const fs::path fixture_path = copy.root() / "komapedit-refresh-contract.txt";
        require_benchmark(!fs::exists(fixture_path), "refresh fixture already exists");
        const std::string fixture_text = "BveTs Map 2.02:utf-8\r\n0;\r\nCurve.SetGauge(1.435);\r\n"
            "Curve.Begin(300);\r\nGradient.Begin(0);\r\n100;\r\nCurve.End();\r\n"
            "300;\r\n300;\r\n400;\r\nDrawDistance.Change(500);\r\n500;\r\n"
            "Structure.Load('komapedit-placement-models.csv');\r\n"
            "600;\r\nRepeater['span'].Begin('0',0,0,7.25,0,0,0,0,0,10,'pole');\r\n"
            "605;\r\nRepeater['other'].Begin0('0',0,0,10,'pole');\r\n611;\r\n"
            "615;\r\nRepeater['other'].End();\r\n640;\r\nRepeater['span'].End();\r\n650;\r\n"
            "693;\r\n700;\r\nStructure['pole'].Put('0',0,0,1,0,0,0,0,0);\r\n800;\r\n";
        {
            std::ofstream fixture(fixture_path, std::ios::binary);
            fixture << fixture_text;
            require_benchmark(static_cast<bool>(fixture), "refresh fixture creation failed");
            std::ofstream models(copy.root() / "komapedit-placement-models.csv", std::ios::binary);
            models << "BveTs Structure List 2.00:utf-8\r\npole,komapedit-placement-pole.obj\r\n";
            std::ofstream pole(copy.root() / "komapedit-placement-pole.obj", std::ios::binary);
            pole << "v -0.5 0 0\nv 0.5 0 0\nv 0 3 0\nf 1 2 3\n";
        }
        const std::string fixture_name = wide_to_utf8(fixture_path.wstring());
        LoadResult fixture_load = load_map_worker(fixture_name, options.unit_distance,
            false, 0, 0, options.unit_distance, LoadModelOptions{true});
        require_benchmark(fixture_load.ok, "refresh fixture load failed");
        UserSettings fixture_settings;
        App fixture_app(device, fixture_settings, 1.0f, false, false);
        fixture_app.adopt_headless_map(fixture_load, options.unit_distance);
        const auto fixture_check = [&](bool condition, const char* message) {
            if (!condition) {
                std::lock_guard<std::mutex> lock(fixture_app.log_mutex_);
                for (const auto& line : fixture_app.logs_) *out << line.text << "\n";
            }
            require_benchmark(condition, message);
        };
        const auto curve = std::find_if(fixture_app.model_.curve_rows.begin(), fixture_app.model_.curve_rows.end(),
            [](const auto& row) { return ascii_lower(table_cell(row, "method")) == "curve.begin"; });
        require_benchmark(curve != fixture_app.model_.curve_rows.end(), "refresh fixture curve missing");
        const size_t gradient_count = fixture_app.model_.gradient_rows.size();
        MapElementPendingChange update;
        update.change_id = update.edit_id = curve->edit_id;
        update.row_kind = "curve";
        update.operation = "update";
        update.field_changes = {{"radius", "400"}};
        MapElementPendingChange insert;
        insert.change_id = insert.edit_id = "edit-bench-insert-gradient";
        insert.row_kind = "gradient";
        insert.operation = "insert";
        insert.target_file_path = fixture_name;
        insert.field_changes = {{"method", "Gradient.Begin"}, {"distance", "150"}, {"gradient", "5"}};
        std::map<std::string, MapElementPendingChange> mixed{{update.edit_id, update}, {insert.edit_id, insert}};
        fixture_check(fixture_app.apply_edit_ledger_to_preview(mixed, std::nullopt, false), "mixed fixture Apply failed");
        fixture_app.finish_edit_timing();
        const auto& trace = fixture_app.last_edit_timing_;
        fixture_check(trace.count("snapshot.hydrate") == 1 && trace.count("snapshot.full_refresh") == 1 &&
            trace.count("snapshot.partial_refresh") == 0 && trace.count("table.invalidate") == 1 &&
            trace.count("plan.markers") == 1, "mixed insert repeated full/partial hydration or refresh");
        fixture_check(fixture_app.model_.gradient_rows.size() == gradient_count + 1,
            "mixed insert missing from preview");
        auto invalid = mixed;
        invalid.at(update.edit_id).field_changes["radius"] = "invalid";
        const bool applied_invalid = fixture_app.apply_edit_ledger_to_preview(invalid, std::nullopt, false);
        fixture_app.finish_edit_timing();
        fixture_check(!applied_invalid &&
            fixture_app.edit_timing_outcome_ == "failed" && !fixture_app.edit_timing_ &&
            fixture_app.edit_memory_matches_pending_ledger_, "failed Apply did not restore the validated ledger");
        fixture_check(fixture_app.pending_edit_changes_.at(update.edit_id).field_changes.at("radius") == "400" &&
            fixture_app.model_.gradient_rows.size() == gradient_count + 1,
            "failed Apply changed the previous preview");
        fixture_check(fixture_app.discard_pending_edits() && fixture_app.pending_edit_changes_.empty() &&
            fixture_app.model_.gradient_rows.size() == gradient_count && benchmark_bytes(fixture_path) == fixture_text,
            "mixed insert Revert did not restore the baseline");
        fixture_app.finish_edit_timing();
        const bool saved_without_changes = fixture_app.save_pending_document_changes();
        fixture_app.finish_edit_timing();
        fixture_check(!saved_without_changes &&
            fixture_app.edit_timing_outcome_ == "no_changes" && !fixture_app.edit_timing_,
            "empty Save did not finish with no_changes");
        *out << "refresh_contract=PASS full_partial_exclusive=1 batched_refresh=1 failure_restore=1 revert=1 no_changes=1\n";

        fixture_app.enable_live_map_edits();
        bool rendered_saving_status = false;
        const auto drain_queue = [&] {
            const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(15);
            do {
                fixture_app.poll_map_edit_queue();
                if (fixture_app.map_commit_running_ && !rendered_saving_status) {
                    ImGui::NewFrame();
                    fixture_app.render_status_bar();
                    ImGui::EndFrame();
                    rendered_saving_status = true;
                }
                if (fixture_app.map_edit_future_.valid()) {
                    fixture_app.map_edit_future_.wait_for(std::chrono::milliseconds(2));
                }
            } while ((!fixture_app.map_edit_queue_.empty() || fixture_app.map_edit_future_.valid() ||
                      fixture_app.queued_document_save_) && !fixture_app.blocked_map_edit_ &&
                      std::chrono::steady_clock::now() < end);
            fixture_check(!fixture_app.map_edit_future_.valid() &&
                          (!fixture_app.queued_document_save_ || fixture_app.blocked_map_edit_),
                          "map edit queue did not reach its completion boundary");
        };
        const auto submit_radius = [&](const char* value) {
            auto next = fixture_app.pending_edit_changes_;
            auto change = update;
            change.field_changes.at("radius") = value;
            next[update.edit_id] = std::move(change);
            fixture_check(fixture_app.apply_edit_ledger_to_preview(next, std::nullopt, false,
                          "fixture-curve"), "could not queue the curve edit");
        };
        const auto radius_is = [&](double value) {
            const auto& rows = fixture_app.model_.curve_rows;
            const auto found = std::find_if(rows.begin(), rows.end(),
                [&](const auto& row) { return row.edit_id == update.edit_id; });
            return found != rows.end() && std::abs(table_cell_number(*found, "radius") - value) < 1e-6;
        };
        fixture_app.schedule_hot_edit(update.edit_id, [&] { submit_radius("380"); });
        fixture_app.schedule_hot_edit(update.edit_id, [&] { submit_radius("390"); });
        fixture_app.flush_hot_edit(false);
        fixture_check(fixture_app.map_edit_queue_.empty(), "object debounce submitted before the deadline");
        fixture_app.hot_edit_due_ = std::chrono::steady_clock::now();
        fixture_app.flush_hot_edit(false);
        fixture_app.poll_map_edit_queue();
        fixture_check(radius_is(300.0) && fixture_app.map_edit_future_.valid() &&
            benchmark_bytes(fixture_path) == fixture_text, "worker published before completion");
        submit_radius("410");
        drain_queue();
        fixture_check(radius_is(410.0) && fixture_app.map_edit_history_cursor_ == 2,
                      "same-object debounce and serial edits did not yield two transactions");
        fixture_app.request_map_history_action(MapEditAction::Undo);
        drain_queue();
        fixture_check(radius_is(390.0), "Undo did not restore the previous edit");
        fixture_app.request_map_history_action(MapEditAction::Undo);
        drain_queue();
        fixture_check(radius_is(300.0) && fixture_app.pending_edit_changes_.empty(),
                      "second Undo did not restore the disk baseline");
        fixture_app.request_map_history_action(MapEditAction::Redo);
        drain_queue();
        fixture_check(radius_is(390.0), "Redo did not replay the selected edit");
        submit_radius("invalid");
        fixture_app.queued_document_save_ = PendingEditUiOperation::Save;
        drain_queue();
        fixture_check(radius_is(390.0) && fixture_app.map_edit_history_.size() == 2 &&
            benchmark_bytes(fixture_path) == fixture_text, "invalid edit changed the published branch or saved");
        submit_radius("420");
        drain_queue();
        fixture_check(radius_is(420.0) && fixture_app.map_edit_history_.size() == 2 &&
            fixture_app.map_edit_history_cursor_ == 2, "new successful edit retained the old redo branch");
        fixture_app.request_map_history_action(MapEditAction::Revert);
        drain_queue();
        fixture_check(radius_is(300.0) && fixture_app.pending_edit_changes_.empty() &&
            fixture_app.map_edit_history_.empty(), "Revert All did not clear the ledger and history");

        MapElementPendingChange move;
        move.edit_id = move.change_id = fixture_app.model_.draw_distances.front().edit_id;
        move.row_kind = "drawDistance.change";
        move.operation = "update";
        move.field_changes = {{"distance", "300"}};
        const auto submit_move = [&] {
            fixture_check(fixture_app.apply_edit_ledger_to_preview(
                {{move.edit_id, move}}, std::nullopt, false, move.edit_id), "could not queue the mileage edit");
            fixture_app.queued_document_save_ = PendingEditUiOperation::Save;
            drain_queue();
            fixture_check(fixture_app.blocked_map_edit_ && fixture_app.queued_document_save_ &&
                fixture_app.map_edit_history_.empty() && benchmark_bytes(fixture_path) == fixture_text,
                "ambiguous mileage edit did not hold the Save request at the queue head");
        };
        submit_move();
        fixture_app.cancel_distance_resolution_workflow();
        fixture_check(!fixture_app.queued_document_save_ &&
                      fixture_app.failed_map_edit_origins_.count(move.edit_id) == 1,
                      "cancelling mileage selection did not end Save and retain the failed edit");
        submit_move();
        submit_radius("430");
        fixture_app.poll_map_edit_queue();
        fixture_check(radius_is(300.0) && fixture_app.map_edit_queue_.size() == 1 &&
            benchmark_bytes(fixture_path) == fixture_text, "pending mileage selection released a later edit");
        const auto& boundaries = fixture_app.distance_resolution_workflow_.request.allowed_boundaries;
        fixture_check(!boundaries.empty() && fixture_app.apply_distance_resolution_choice(
            DistanceResolutionChoice{boundaries.front().token, {}, false}), "mileage boundary choice failed");
        fixture_app.process_distance_resolution_retry();
        drain_queue();
        const auto saved_source = benchmark_bytes(fixture_path);
        fixture_check(saved_source.find("Curve.Begin(430)") != std::string::npos &&
            table_cell_number(fixture_app.model_.draw_distances.front(), "distance") == 300.0 &&
            fixture_app.pending_edit_changes_.empty() && fixture_app.map_edit_history_.empty(),
            "Save did not wait and establish a new baseline");
        fixture_check(rendered_saving_status, "background Save did not render its status bar");
        submit_radius("440");
        drain_queue();
        {
            std::ofstream external(fixture_path, std::ios::binary | std::ios::app);
            external << "# external edit\r\n";
        }
        fixture_app.queued_document_save_ = PendingEditUiOperation::Save;
        drain_queue();
        fixture_check(radius_is(440.0) && fixture_app.map_edit_history_cursor_ == 1 &&
            benchmark_bytes(fixture_path) == saved_source + "# external edit\r\n",
            "external-change failure did not preserve the history and source bytes");
        {
            std::ofstream external(fixture_path, std::ios::binary | std::ios::trunc);
            external << saved_source;
        }
        submit_radius("450");
        fixture_app.poll_map_edit_queue();
        fixture_check(fixture_app.map_edit_future_.valid(), "stale-result fixture did not start");
        fixture_app.invalidate_map_edit_queue();
        drain_queue();
        fixture_check(radius_is(440.0) && fixture_app.map_edit_history_.empty() &&
            benchmark_bytes(fixture_path) == saved_source, "obsolete candidate reached publication");
        submit_radius("460");
        drain_queue();
        void* const working_handle = fixture_app.handle_;
        const auto history_cursor = fixture_app.map_edit_history_cursor_;
        fixture_app.debug_fail_map_commit_start_ = true;
        fixture_app.queued_document_save_ = PendingEditUiOperation::Save;
        drain_queue();
        fixture_check(working_handle && fixture_app.handle_ == working_handle &&
            radius_is(460.0) && fixture_app.has_pending_edits() &&
            fixture_app.map_edit_history_cursor_ == history_cursor &&
            !fixture_app.active_map_edit_ && !fixture_app.queued_document_save_ &&
            benchmark_bytes(fixture_path) == saved_source,
            "Save launch failure lost the working copy or edit history");
        fixture_app.queued_document_save_ = PendingEditUiOperation::Save;
        drain_queue();
        fixture_check(radius_is(460.0) && !fixture_app.has_pending_edits() &&
            fixture_app.map_edit_history_.empty() &&
            benchmark_bytes(fixture_path).find("Curve.Begin(460)") != std::string::npos,
            "Save retry after launch failure failed");
        *out << "hot_edit_queue_contract=PASS debounce history branch validation mileage save_wait save_failure generation launch_retry\n";

        if (options.scene) {
            const std::string before_placement_edits = benchmark_bytes(fixture_path);
            const std::string repeater = fixture_app.model_.repeaters.front().edit_id;
            const std::string structure = fixture_app.model_.structures.front().edit_id;
            ImGui::NewFrame();
            fixture_app.start_scene_preview();
            ImGui::EndFrame();
            auto& canvas = *fixture_app.scene_preview_canvas_;
            fixture_check(canvas.has_scene() && !fixture_app.scene_preview_dirty_ &&
                          canvas.jump_scene_camera_to_distance(590.0),
                          "placement fixture scene could not start");
            const auto render_scene = [&] {
                ImGui::NewFrame();
                ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
                ImGui::Begin("PlacementEditContract", nullptr, ImGuiWindowFlags_NoSavedSettings);
                canvas.render_scene_preview(ImVec2(1260, 680));
                ImGui::End();
                ImGui::EndFrame();
            };
            const auto warmed = warm_headless_scene(std::chrono::steady_clock::now(), render_scene,
                [&] { return !canvas.scene_stats().loading; });
            fixture_check(warmed.completed && canvas.scene_stats().model_ready_count == 1,
                          "placement fixture model could not load");
            const auto drag_z = [&](Canvas3DSceneEditKind kind, double value,
                                    Canvas3DSceneDragTarget target = Canvas3DSceneDragTarget::Placement) {
                Canvas3DPlacementDragUpdate drag;
                drag.kind = kind;
                drag.edit_id = fixture_app.inspector_.edit_id;
                drag.target = target;
                drag.axis = Canvas3DSceneDragAxis::Z;
                drag.z = value;
                drag.repeater_end_distance = value;
                drag.phase = Canvas3DSceneDragPhase::Begin;
                fixture_app.apply_scene_placement_drag_update(drag);
                drag.phase = Canvas3DSceneDragPhase::Finish;
                fixture_app.apply_scene_placement_drag_update(drag);
                fixture_app.flush_hot_edit(false);
            };
            const auto publish = [&] {
                fixture_app.flush_hot_edit(false);
                drain_queue();
                fixture_check(!fixture_app.blocked_map_edit_ &&
                    fixture_app.failed_map_edit_origins_.empty() &&
                    !fixture_app.inspector_.pending_z_rebase, "placement edit did not publish");
                fixture_app.sync_scene_placement_edit_from_inspector();
                render_scene();
                fixture_app.process_pending_element_inspector();
            };
            const auto check_repeater = [&](double begin, double end, double z, size_t count) {
                const auto& model = fixture_app.model_;
                const auto link = std::find_if(model.repeater_links.segments.begin(),
                    model.repeater_links.segments.end(), [&](const auto& segment) {
                        return model.repeaters[segment.begin_source_index].edit_id == repeater;
                    });
                fixture_check(link != model.repeater_links.segments.end(), "Repeater Begin lost its identity");
                const auto& row = model.repeaters[link->begin_source_index];
                auto target = scene_edit_target_from_row(row, Canvas3DSceneEditKind::Repeater);
                target.has_repeater_end_distance = true;
                target.repeater_end_distance = end;
                fixture_check(link->begin_distance == begin && link->end_distance == end &&
                    target.distance == begin && target.z == z &&
                    fixture_app.repeater_row_visible_.at(link->display_index - 1) == 1 &&
                    canvas.scene_stats().instance_count == count + 2 &&
                    canvas.debug_check_scene_edit_target(target), "published Repeater scene differs from the edit");
            };
            const auto check_structure = [&](double distance, double z) {
                const auto& row = fixture_app.model_.structures.front();
                const auto target = scene_edit_target_from_row(row, Canvas3DSceneEditKind::Structure);
                fixture_check(row.edit_id == structure && target.distance == distance && target.z == z &&
                    canvas.debug_check_scene_edit_target(target), "published Structure scene differs from the edit");
            };
            const auto repeater_kind = Canvas3DSceneEditKind::Repeater;
            const auto structure_kind = Canvas3DSceneEditKind::Structure;
            const auto end_drag = Canvas3DSceneDragTarget::RepeaterEndDistance;
            fixture_check(fixture_app.open_element_inspector(repeater, "repeater"), "Repeater Inspector did not open");
            fixture_app.repeater_row_visible_ = {1, 0};
            drag_z(repeater_kind, 650.0, end_drag);
            publish();
            check_repeater(600.0, 650.0, 7.25, 5);
            fixture_check(fixture_app.pending_edit_changes_.size() == 1 &&
                fixture_app.pending_edit_changes_.count(repeater) == 0,
                "End drag edited the Begin statement");
            fixture_app.request_map_history_action(MapEditAction::Undo);
            publish();
            check_repeater(600.0, 640.0, 7.25, 4);
            fixture_app.request_map_history_action(MapEditAction::Redo);
            publish();
            check_repeater(600.0, 650.0, 7.25, 5);

            drag_z(repeater_kind, -6.25);
            fixture_check(fixture_app.inspector_.pending_z_rebase == -6.25, "Repeater Z prompt did not open");
            fixture_app.resolve_inspector_z_rebase(false);
            publish();
            check_repeater(600.0, 650.0, -6.25, 5);
            fixture_check(fixture_app.map_edit_history_cursor_ == 2, "Repeater No added more than one edit");
            drag_z(repeater_kind, 640.0, end_drag);
            publish();
            check_repeater(600.0, 640.0, -6.25, 4);
            fixture_app.request_map_history_action(MapEditAction::Revert);
            publish();
            check_repeater(600.0, 640.0, 7.25, 4);

            drag_z(repeater_kind, 11.375);
            fixture_check(fixture_app.inspector_.pending_z_rebase == 11.375, "Repeater rebase prompt did not open");
            fixture_app.resolve_inspector_z_rebase(true);
            publish();
            check_repeater(611.0, 640.0, 0.375, 3);
            fixture_check(fixture_app.map_edit_history_cursor_ == 1, "Repeater Yes added more than one edit");
            fixture_app.request_map_history_action(MapEditAction::Undo);
            publish();
            check_repeater(600.0, 640.0, 7.25, 4);
            fixture_app.request_map_history_action(MapEditAction::Redo);
            publish();
            check_repeater(611.0, 640.0, 0.375, 3);

            fixture_check(fixture_app.open_element_inspector(structure, "structure.put"), "Structure Inspector did not open");
            drag_z(structure_kind, 5.0);
            publish();
            check_structure(700.0, 5.0);
            drag_z(structure_kind, -5.0);
            publish();
            check_structure(700.0, -5.0);
            drag_z(structure_kind, 8.625);
            fixture_check(fixture_app.inspector_.pending_z_rebase == 8.625, "Structure Z prompt did not open");
            fixture_app.resolve_inspector_z_rebase(false);
            publish();
            check_structure(700.0, 8.625);

            drag_z(structure_kind, -7.625);
            fixture_check(fixture_app.inspector_.pending_z_rebase == -7.625, "Structure rebase prompt did not open");
            fixture_app.queued_document_save_ = PendingEditUiOperation::Save;
            fixture_app.poll_map_edit_queue();
            fixture_check(fixture_app.queued_document_save_ && !fixture_app.map_commit_running_ &&
                benchmark_bytes(fixture_path) == before_placement_edits, "pending Z choice did not hold Save");
            fixture_app.resolve_inspector_z_rebase(true);
            publish();
            check_structure(693.0, -0.625);
            auto reloaded = load_map_worker(fixture_name, options.unit_distance, false, 0, 0,
                options.unit_distance, LoadModelOptions{true});
            const auto& saved_span = reloaded.model.repeater_links.segments.at(1);
            fixture_check(reloaded.ok && fixture_app.pending_edit_changes_.empty() &&
                saved_span.begin_distance == 611.0 && saved_span.end_distance == 640.0 &&
                table_cell_number(reloaded.model.repeaters[saved_span.begin_source_index], "z") == 0.375 &&
                table_cell_number(reloaded.model.structures.front(), "distance") == 693.0 &&
                table_cell_number(reloaded.model.structures.front(), "z") == -0.625,
                "saved placement edits did not survive Reload");
            *out << "placement_z_rebase_contract=PASS end_only yes no threshold scene undo redo revert save_wait reload\n";
        }
        };
        if (options.ui_frames) {
            for (int iteration = 0; iteration < options.repeat; ++iteration) run(options.path, nullptr, iteration);
        } else {
            run_lifecycle_contracts();
        }
    } catch (const std::exception& error) {
        *out << "error=" << error.what() << "\n";
        result_code = 2;
    }
    try {
        for (const auto& source : protected_sources) {
            const auto bytes = benchmark_bytes(benchmark_path(source.first));
            *out << "protected_source=" << source.first << " before_hash=" << benchmark_hash(source.second)
                 << " after_hash=" << benchmark_hash(bytes) << "\n";
            if (bytes != source.second) result_code = 3;
        }
    } catch (const std::exception& error) { *out << "source_check_error=" << error.what() << "\n"; result_code = 3; }
    if (!copy_root_used.empty()) {
        const bool cleaned = !fs::exists(copy_root_used);
        *out << "fixture_files_cleaned=" << (cleaned ? 1 : 0) << "\n";
        if (!cleaned) result_code = 3;
    }
    for (auto& entry : measurements) {
        auto& values = entry.second;
        std::sort(values.begin(), values.end());
        const size_t p95 = static_cast<size_t>(std::ceil(static_cast<double>(values.size()) * 0.95)) - 1;
        *out << "summary case=" << entry.first << " samples=" << values.size()
             << " median_ms=" << values[values.size() / 2] << " p95_ms=" << values[p95]
             << " max_ms=" << values.back() << "\n";
    }
    release_com(context);
    release_com(device);
    if (SUCCEEDED(apartment)) CoUninitialize();
    *out << "result=" << (result_code == 0 ? "PASS" : "FAIL") << "\n";
    return result_code;
}
#endif
