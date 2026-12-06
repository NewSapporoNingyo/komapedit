/*
 * Copyright (c) 2026 Sapporo_ningyo
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#include "kme.h"
#include "canvas3D.h"
#include "implot.h"

#include <fstream>
#include <iterator>

bool App::debug_other_track_drag_contract(double unit_distance, std::ostream& out) {
    struct Fixture {
        std::filesystem::path path;
        bool created = false;
        ~Fixture() {
            if (!created) return;
            std::error_code error;
            std::filesystem::remove(path / "map.txt", error);
            std::filesystem::remove(path / "track.txt", error);
            std::filesystem::remove(path / "repeated.txt", error);
            std::filesystem::remove(path, error);
        }
    } fixture{std::filesystem::temp_directory_path() / ("komapedit-other-track-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))};
    fixture.created = std::filesystem::create_directory(fixture.path);
    if (!fixture.created) throw std::runtime_error("cannot create other-track fixture");
    const auto map = fixture.path / "map.txt";
    const auto source = fixture.path / "track.txt";
    const auto repeated = fixture.path / "repeated.txt";
    const std::string root_bytes =
        "\xEF\xBB\xBF" "BveTs Map 2.02:utf-8\r\n"
        "$base=100; $radius=500;\r\n"
        "0; Curve.Begin(600); Gradient.Begin(8);\r\n"
        "include 'track.txt';\r\n"
        "$branch='first'; $at=40; include 'repeated.txt';\r\n"
        "$branch='second'; $at=60; include 'repeated.txt';\r\n"
        "300; Curve.End();\r\n";
    const std::string source_bytes =
        "BveTs Map 2.02:shift_jis\r\n# \x93\xfa\x96\x7b\r\n"
        "0; Track['branch'].Position(3,0);\r\n"
        "$base+0.25; Track['branch'].Position(4,-0.25,$radius,0); // position\r\n"
        "$base+1.25; Track['branch'].Gauge(1.067);\r\n"
        "140; Track['branch'].X.Interpolate(6);\r\n"
        "140; Track['branch'].Y.Interpolate(0.75,0);\r\n"
        "160; Track['branch'].X.Interpolate();\r\n"
        "160; Track['branch'].Y.Interpolate();\r\n"
        "180; Track['branch'].Cant.Interpolate(0.05);\r\n"
        "220; Track['branch'].Position(5.000000123456789,0,300);\r\n"
        "200; Track['axes'].X.Interpolate(2,0); Track['axes'].Y.Interpolate(0);\r\n"
        "201; Track['axes'].Cant.SetGauge(1.067); Track['axes'].Cant.SetCenter(0);\r\n"
        "202; Track['axes'].Cant.SetFunction(0); Track['axes'].Cant.BeginTransition();\r\n"
        "210; Track['axes'].Cant.Begin(0.05);\r\n"
        "230; Track['axes'].Cant.End(); Track['axes'].Cant.Interpolate();\r\n"
        "240; Track['axes'].Cant(0.05);\r\n";
    const std::string repeated_bytes =
        "BveTs Map 2.02:utf-8\n$at; Track[$branch].Position(8,0);\n";
    std::ofstream(map, std::ios::binary) << root_bytes;
    std::ofstream(source, std::ios::binary) << source_bytes;
    std::ofstream(repeated, std::ios::binary) << repeated_bytes;
    const auto read_bytes = [](const std::filesystem::path& path) {
        std::ifstream stream(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(stream), {});
    };

    const std::unique_ptr<ImGuiContext, decltype(&ImGui::DestroyContext)> gui(
        ImGui::CreateContext(), ImGui::DestroyContext);
    const std::unique_ptr<ImPlotContext, decltype(&ImPlot::DestroyContext)> plot(
        ImPlot::CreateContext(), ImPlot::DestroyContext);
    ImGui::GetIO().IniFilename = nullptr;
    LoadModelOptions options;
    options.full_edit_registry = true;
    options.load_profile = "edit";
    const auto open = [&] {
        return load_map_worker(map.u8string(), unit_distance, false, 0, 0, unit_distance, options);
    };
    auto load = open();
    if (!load.ok) throw std::runtime_error(load.error);
    App app(nullptr, UserSettings{}, 1.0f, false, false);
    app.handle_ = load.handle.release();
    app.model_ = std::move(load.model);
    app.file_path_ = map.u8string();
    app.has_model_ = true;
    app.edit_mode_enabled_ = true;
    app.edit_registry_loaded_ = true;
    app.enable_live_map_edits();
    app.dmin_ = app.model_.default_min;
    app.dmax_ = app.model_.default_max;
    app.view_2d_.show_profile_other = true;
    for (auto& track : app.model_.other_tracks) track.visible = true;
    app.rebuild_marker_overlay_cache();
    app.set_2d_mode(Mode::Edit);

    bool passed = true;
    const auto check = [&](const char* name, bool value) {
        out << "other_track_drag_" << name << '=' << (value ? "PASS" : "FAIL") << '\n';
        passed = passed && value;
    };
    const auto lookup = [&](std::string_view method, double distance) {
        const auto& rows = app.model_.other_track_changes;
        const auto found = std::find_if(rows.begin(), rows.end(), [&](const auto& row) {
            return table_cell(row, "method") == method && table_cell_number(row, "distance") == distance;
        });
        if (found == rows.end()) throw std::runtime_error("missing other-track test row");
        return static_cast<size_t>(found - rows.begin());
    };
    const auto get_index = [&](const std::string& id) {
        size_t row;
        if (!find_row_index_by_edit_id(app.model_.other_track_changes, id, row)) {
            throw std::runtime_error("missing other-track edit ID");
        }
        return row;
    };
    using Surface = OtherTrackDragSurface;
    const auto axes = [&](size_t row, bool x, bool y) {
        for (const auto surface : {Surface::Plan, Surface::Profile, Surface::Scene}) {
            if (!app.begin_other_track_drag(row, surface)) return false;
            const auto values = app.other_track_drag_->start;
            app.cancel_other_track_drag();
            if (!values[0] || values[1].has_value() != (x && surface != Surface::Profile) ||
                values[2].has_value() != (y && surface != Surface::Plan)) return false;
        }
        return true;
    };
    const size_t position = lookup("Track.Position", 100.25);
    const std::string id = app.model_.other_track_changes[position].edit_id;
    const auto track = app.model_.other_track_controls[position].track_index;
    const auto& baseline = app.model_.other_tracks[track];
    check("field_masks", axes(position, true, true) && axes(lookup("Track.Position", 0), true, true) &&
        axes(lookup("Track.Position", 220), true, true) && axes(lookup("Track.X.Interpolate", 140), true, false) &&
        axes(lookup("Track.Y.Interpolate", 140), false, true) &&
        axes(lookup("Track.X.Interpolate", 200), true, false) && axes(lookup("Track.Y.Interpolate", 200), false, true) &&
        axes(lookup("Track.X.Interpolate", 160), false, false) &&
        axes(lookup("Track.Y.Interpolate", 160), false, false) &&
        axes(lookup("Track.Gauge", 101.25), false, false) &&
        axes(lookup("Track.Cant.Interpolate", 180), false, false) &&
        axes(lookup("Track.Cant.SetGauge", 201), false, false) &&
        axes(lookup("Track.Cant.SetCenter", 201), false, false) &&
        axes(lookup("Track.Cant.SetFunction", 202), false, false) &&
        axes(lookup("Track.Cant.BeginTransition", 202), false, false) &&
        axes(lookup("Track.Cant.Begin", 210), false, false) &&
        axes(lookup("Track.Cant.End", 230), false, false) &&
        axes(lookup("Track.Cant.Interpolate", 230), false, false) &&
        axes(lookup("Track.Cant", 240), false, false));
    check("distinct_ids_at_same_mileage",
        app.model_.other_track_changes[lookup("Track.X.Interpolate", 140)].edit_id !=
        app.model_.other_track_changes[lookup("Track.Y.Interpolate", 140)].edit_id);
    const auto near = [](double a, double b) { return std::abs(a - b) < 1e-9; };
    const auto until = [&](const auto& predicate, const auto& poll) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!predicate() && std::chrono::steady_clock::now() < deadline) {
            poll();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return predicate();
    };
    const auto drain = [&] {
        return until([&] {
            return app.blocked_map_edit_ || (!app.map_edit_queue_busy() && !app.queued_document_save_);
        }, [&] { app.poll_map_edit_queue(); }) && !app.blocked_map_edit_;
    };
    const auto finish = [&] {
        app.finish_other_track_drag();
        const auto completed = std::exchange(app.other_track_edit_completion_, {});
        return completed && app.apply_other_track_draft(*completed);
    };

    if (!app.begin_other_track_drag(position, Surface::Plan)) return false;
    app.finish_other_track_drag();
    check("no_motion", app.other_track_drafts_.empty() && !app.other_track_edit_completion_);
    if (!app.begin_other_track_drag(position, Surface::Plan)) return false;
    app.update_other_track_drag(1.1, 0.91, 8.0);
    const auto plan = app.other_track_values(position);
    check("plan_steps", near(*plan[0], 101.25) && near(*plan[1], 5) && near(*plan[2], -0.25));
    check("worker_geometry", until([&] { return app.other_track_preview(track) != nullptr; },
        [&] { app.poll_other_track_preview(); }));
    const auto& profile = app.current_profile_data();
    const auto profile_marker = std::find_if(profile.other_track_changes.begin(), profile.other_track_changes.end(),
        [&](const auto& marker) { return marker.edit_id == id; });
    const auto plan_marker = std::find_if(app.other_track_change_marker_cache_.begin(),
        app.other_track_change_marker_cache_.end(), [&](const auto& marker) { return marker.edit_id == id; });
    if (profile_marker != profile.other_track_changes.end() &&
        plan_marker != app.other_track_change_marker_cache_.end() && app.other_track_preview(track)) {
        const auto a = app.position_other_track_marker(*plan_marker);
        const auto b = app.position_other_track_marker(*profile_marker);
        const auto draft_path = make_canvas3d_other_track_path(baseline.key, app.other_track_preview(track)->points,
                                                               baseline.color, true);
        const auto c = std::find_if(draft_path.points.begin(), draft_path.points.end(),
            [](const auto& point) { return point.distance == 101.25; });
        check("shared_geometry", near(a.d, 101.25) && near(a.d, b.d) && near(a.z, b.z) &&
            c != draft_path.points.end() && near(a.x, -c->z) && near(a.y, c->x) && near(a.z, c->y));
        const auto& labels = app.other_track_preview(track)->marker_labels;
        check("shared_labels",
            app.other_track_marker_label(*plan_marker) == "Track['branch'].Position(5, -0.25, 500, 0)" &&
            app.other_track_marker_label(*profile_marker) == app.other_track_marker_label(*plan_marker) &&
            labels.size() == 1 && labels.front().first == id && labels.front().second == "'branch'\nPosition\n5 -0.25 500 0");
    } else {
        check("shared_geometry", false);
    }
    check("plan_queued", finish());

    if (!app.begin_other_track_drag(position, Surface::Profile)) return false;
    app.update_other_track_drag(4.0, 3.0, -1.1);
    const auto profile_candidate = app.other_track_values(position);
    check("negative_profile_step", near(*profile_candidate[0], 105.25) &&
        near(*profile_candidate[1], 5.0) && near(*profile_candidate[2], -1.25));
    app.cancel_other_track_drag();
    check("cancel_restores_pending_draft", app.other_track_values(position) == plan &&
        app.map_edit_queue_.size() == 1);
    if (!app.begin_other_track_drag(position, Surface::Profile)) return false;
    app.update_other_track_drag(0.0, 7.0, 1.1);
    check("profile_steps", near(*app.other_track_values(position)[2], 0.75) && finish());

    Canvas3DPlacementDragUpdate scene;
    scene.kind = Canvas3DSceneEditKind::OtherTrackChange;
    scene.edit_id = id;
    scene.phase = Canvas3DSceneDragPhase::Begin;
    scene.axis = Canvas3DSceneDragAxis::X;
    scene.distance = 101.25;
    scene.x = 5.0;
    app.apply_scene_placement_drag_update(scene);
    scene.phase = Canvas3DSceneDragPhase::Finish;
    scene.x -= 0.0012;
    app.apply_scene_placement_drag_update(scene);
    const auto scene_completion = std::exchange(app.other_track_edit_completion_, {});
    check("scene_steps", scene_completion && near(*app.other_track_values(position)[1], 4.999) &&
        app.apply_other_track_draft(*scene_completion));
    if (!drain()) {
        for (const auto& log : app.logs_) out << "other_track_drag_log=" << log.text << '\n';
        return false;
    }
    check("one_history_step_per_gesture", app.map_edit_history_cursor_ == 3 &&
        app.other_track_drafts_.empty() && read_bytes(source) == source_bytes);
    app.request_map_history_action(MapEditAction::Undo);
    check("undo", drain() && near(*app.other_track_values(get_index(id))[1], 5.0));
    app.request_map_history_action(MapEditAction::Redo);
    check("redo", drain() && near(*app.other_track_values(get_index(id))[1], 4.999));

    app.request_edit_ui_operation(PendingEditUiOperation::Save);
    app.pending_edit_ui_operation_.progress_presented = true;
    app.process_pending_edit_ui_operation();
    const bool saved = drain();
    const auto saved_bytes = read_bytes(source);
    const auto reopened = open();
    check("save_and_reload", saved && saved_bytes != source_bytes && reopened.ok &&
        reopened.model.other_tracks[track].points.data == app.model_.other_tracks[track].points.data);
    check("source_fidelity", read_bytes(map) == root_bytes && read_bytes(repeated) == repeated_bytes &&
        saved_bytes.find("BveTs Map 2.02:shift_jis\r\n# \x93\xfa\x96\x7b\r\n") == 0 &&
        saved_bytes.find(",0.75,$radius,0);") != std::string::npos &&
        saved_bytes.find("// position\r\n") != std::string::npos &&
        saved_bytes.find("Track['branch'].X.Interpolate();\r\n") != std::string::npos);
    if (!app.begin_other_track_drag(get_index(id), Surface::Profile)) return false;
    app.update_other_track_drag(0.0, 0.0, -1.0);
    check("post_save_apply", finish() && drain() && near(*app.other_track_values(get_index(id))[2], -0.25));
    app.request_map_history_action(MapEditAction::Revert);
    check("revert_all", drain() && near(*app.other_track_values(get_index(id))[2], 0.75) &&
        read_bytes(source) == saved_bytes);

    if (!app.begin_other_track_drag(get_index(id), Surface::Scene)) return false;
    app.update_other_track_drag(0.0, 0.0, -2.467);
    check("compact_exact_decimal", finish() && drain() &&
        app.pending_edit_changes_.at(id).field_changes.at("parameter1") == "-1.717");
    const size_t precise_row = lookup("Track.Position", 220);
    const std::string precise_id = app.model_.other_track_changes[precise_row].edit_id;
    const double precise_x = *app.other_track_values(precise_row)[1] + 1.0;
    if (!app.begin_other_track_drag(precise_row, Surface::Plan)) return false;
    app.update_other_track_drag(0.0, 1.0, 0.0);
    check("preserves_fractional_precision", finish() && drain() &&
        app.other_track_values(get_index(precise_id))[1] == precise_x);
    app.request_map_history_action(MapEditAction::Revert);
    if (!drain()) return false;

    const size_t repeat = lookup("Track.Position", 40);
    check("repeat_include_identity", app.model_.other_track_changes[repeat].edit_id !=
        app.model_.other_track_changes[lookup("Track.Position", 60)].edit_id);
    if (!app.begin_other_track_drag(repeat, Surface::Plan)) return false;
    app.update_other_track_drag(0.0, 1.0, 0.0);
    check("repeated_include_non_target_guard", finish() && drain() &&
        !app.failed_map_edit_origins_.empty() && read_bytes(repeated) == repeated_bytes &&
        !app.has_pending_edits());
    return passed;
}
