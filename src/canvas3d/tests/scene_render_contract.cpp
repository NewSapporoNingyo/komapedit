/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#ifdef _MSC_VER
#pragma execution_character_set("utf-8")
#endif

#ifndef NDEBUG
#include "../canvas3d_impl.h"
#include "../canvas3d_scene_data.h"
#include "../canvas3d_scene_geometry.h"
#include "kme.h"
#include <d3d11.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <limits>
#include <string>
#include <stdexcept>
#include <utility>
#include <vector>

using namespace canvas3d_detail;

Canvas3DSceneFogDebugState Canvas3D::Impl::debug_scene_fog_state() const {
    Canvas3DSceneFogDebugState state;
    state.keyframe_count = scene_data.fog_keyframes.size();
    state.fog_draw_part_count = debug_scene_fog_draw_part_count;
    state.setting_enabled = scene_fog_enabled;
    state.shader_ready = scene_fog_pixel_shader != nullptr;
    state.camera_distance = scene_camera_distance;
    const SceneFogSample sample = sample_canvas3d_scene_fog(
        scene_data.fog_keyframes, scene_camera_distance, scene_fog_enabled);
    state.sampled_enabled = sample.enabled;
    state.density = sample.density;
    state.color = sample.color;
    for (const Canvas3DSceneFogKeyframe& keyframe : scene_data.fog_keyframes) {
        if (keyframe.mode == Canvas3DSceneFogMode::Exponential && keyframe.density > state.max_density) {
            state.max_density = static_cast<float>(keyframe.density);
            state.max_density_distance = keyframe.distance;
        }
    }
    return state;
}

bool Canvas3D::Impl::debug_read_scene_render_pixels(std::vector<std::uint8_t>& rgba,
                                    int& width, int& height,
                                    std::string& error) {
    rgba.clear();
    width = 0;
    height = 0;
    if (!device || !context || !render_texture) {
        error = "3D scene render target is not available";
        return false;
    }

    D3D11_TEXTURE2D_DESC desc = {};
    render_texture->GetDesc(&desc);
    D3D11_TEXTURE2D_DESC staging_desc = desc;
    staging_desc.Usage = D3D11_USAGE_STAGING;
    staging_desc.BindFlags = 0;
    staging_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    staging_desc.MiscFlags = 0;
    ID3D11Texture2D* staging = nullptr;
    HRESULT hr = device->CreateTexture2D(&staging_desc, nullptr, &staging);
    if (FAILED(hr)) {
        error = hresult_text("CreateTexture2D(scene debug readback)", hr);
        return false;
    }

    context->CopyResource(staging, render_texture);
    D3D11_MAPPED_SUBRESOURCE mapped = {};
    hr = context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr)) {
        error = hresult_text("Map(scene debug readback)", hr);
        release_com(staging);
        return false;
    }

    width = static_cast<int>(desc.Width);
    height = static_cast<int>(desc.Height);
    const size_t row_bytes = static_cast<size_t>(desc.Width) * 4;
    rgba.resize(row_bytes * static_cast<size_t>(desc.Height));
    for (UINT y = 0; y < desc.Height; ++y) {
        std::memcpy(rgba.data() + static_cast<size_t>(y) * row_bytes,
                    static_cast<const std::uint8_t*>(mapped.pData) +
                        static_cast<size_t>(y) * mapped.RowPitch,
                    row_bytes);
    }
    context->Unmap(staging, 0);
    release_com(staging);
    return true;
}

bool Canvas3D::Impl::debug_check_model_preview_reference_grid(std::string& error) {
    std::array<MlVertex, 4> vertices = {{
        {-1.0f, -1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f},
        {1.0f, -1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f},
        {1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f},
        {-1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f},
    }};
    unsigned int indices[] = {0, 1, 2, 0, 2, 3, 0, 2, 1, 0, 3, 2};
    MlMeshPart part = {0, IM_ARRAYSIZE(indices), 0};
    MlMaterial material = {nullptr, {1.0f, 1.0f, 1.0f, 1.0f}};
    MlMeshData model = {};
    model.vertices = vertices.data();
    model.vertex_count = vertices.size();
    model.indices = indices;
    model.index_count = IM_ARRAYSIZE(indices);
    model.parts = &part;
    model.part_count = 1;
    model.materials = &material;
    model.material_count = 1;
    model.bounds_min[0] = model.bounds_min[1] = -1.0f;
    model.bounds_max[0] = model.bounds_max[1] = 1.0f;
    model.radius = std::sqrt(2.0f);
    if (!upload_model(model, "reference-grid-fixture", error)) return false;

    constexpr int target_width = 256;
    constexpr int target_height = 192;
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> off, on, pixels;
    const auto read_pixels = [&](std::vector<std::uint8_t>& image) {
        return debug_read_scene_render_pixels(image, width, height, error);
    };
    const auto pixel_near = [&](const std::vector<std::uint8_t>& image,
                                const Mat4& projection, Vec3 point,
                                const std::array<std::uint8_t, 3>& rgb) {
        const Vec4 clip = transform_point_row(point, projection);
        if (!(clip.w > 0.0f && std::abs(clip.x) < clip.w && std::abs(clip.y) < clip.w)) return false;
        const int x = static_cast<int>((0.5f + 0.5f * clip.x / clip.w) * width);
        const int y = static_cast<int>((0.5f - 0.5f * clip.y / clip.w) * height);
        for (int row = std::max(0, y - 2); row <= std::min(height - 1, y + 2); ++row) {
            for (int col = std::max(0, x - 2); col <= std::min(width - 1, x + 2); ++col) {
                const size_t offset = (static_cast<size_t>(row) * width + col) * 4;
                if (std::equal(rgb.begin(), rgb.end(), image.data() + offset)) return true;
            }
        }
        return false;
    };

    yaw = 0.62f;
    pitch = 0.36f;
    const auto initial = render_model_preview_target(target_width, target_height, false);
    const bool initial_off = initial.state == ModelPreviewRenderResult::State::Drawn &&
                             !initial.reference_projection;
    if (!read_pixels(off)) return false;
    const auto front = render_model_preview_target(target_width, target_height, true).reference_projection;
    if (!read_pixels(on)) return false;
    bool grid_visible = false;
    for (size_t i = 0; i < on.size(); i += 4) {
        if (off[i] == 0 && off[i + 1] == 0 && off[i + 2] == 0 &&
            on[i] > 0 && on[i] < on[i + 1] && on[i + 1] < on[i + 2] && on[i + 2] < 120) {
            grid_visible = true;
            break;
        }
    }
    const auto toggled = render_model_preview_target(target_width, target_height, false);
    const bool toggled_off = toggled.state == ModelPreviewRenderResult::State::Drawn &&
                             !toggled.reference_projection;
    if (!read_pixels(pixels)) return false;
    const bool restored = initial_off && toggled_off && off == pixels;

    const Vec3 bve_z_sample = {0.0f, 0.0f, -0.4f * model.radius};
    const std::array<std::uint8_t, 3> blue = {65, 126, 245};
    const bool occluded = front && pixel_near(on, *front, bve_z_sample, {255, 255, 255}) &&
        !pixel_near(on, *front, bve_z_sample, blue);
    yaw += 3.14159265f;
    distance_factor = 2.5f;
    const auto back = render_model_preview_target(target_width, target_height, true).reference_projection;
    if (!read_pixels(pixels)) return false;
    const bool bve_z_visible = back && pixel_near(pixels, *back, bve_z_sample, blue);

    clear_model();
    const auto empty_frame = render_model_preview_target(target_width, target_height, true);
    const bool empty = empty_frame.state == ModelPreviewRenderResult::State::Empty &&
                       !empty_frame.reference_projection;
    if (!read_pixels(pixels)) return false;
    bool blank = empty && !model_preview_reference_grid_buffer;
    for (size_t i = 0; blank && i < pixels.size(); i += 4) {
        blank = pixels[i] == 0 && pixels[i + 1] == 0 && pixels[i + 2] == 0;
    }
    const auto invalid = render_model_preview_target(0, target_height, false);
    const bool invalid_size = invalid.state == ModelPreviewRenderResult::State::Failed &&
                              !invalid.error.empty();
    if (restored && grid_visible && occluded && bve_z_visible && blank && invalid_size) return true;
    error = "model preview grid render contract failed: restored=" + std::to_string(restored) +
        " grid_visible=" + std::to_string(grid_visible) + " occluded=" + std::to_string(occluded) +
        " bve_z_visible=" + std::to_string(bve_z_visible) + " blank=" + std::to_string(blank) +
        " invalid_size=" + std::to_string(invalid_size);
    return false;
}

bool Canvas3D::Impl::debug_check_scene_edit_target(const Canvas3DPlacementEditTarget& target) const {
    const auto equal_value = [](double a, double b) { return std::abs(a - b) <= 1e-9; };
    const auto parameters_match = [&](const auto& source) {
        const std::array<double, 8> actual = {source.x, source.y, source.z, source.rx,
            source.ry, source.rz, source.tilt, source.span};
        const std::array<double, 8> expected = {target.x, target.y, target.z, target.rx,
            target.ry, target.rz, target.tilt, target.span};
        return source.track_key == target.track_key &&
            std::equal(actual.begin(), actual.end(), expected.begin(), equal_value);
    };
    const auto world_matches = [&](const double* actual, const double* expected) {
        return std::equal(actual, actual + 16, expected, equal_value);
    };
    if (target.kind == Canvas3DSceneEditKind::Repeater) {
        const auto found = scene_repeater_locations.find(target.edit_id);
        if (found == scene_repeater_locations.end() || found->second >= scene_data.repeaters.size()) return false;
        const auto& source = scene_data.repeaters[found->second];
        if (!parameters_match(source) || !equal_value(source.begin_distance, target.distance) ||
            (target.has_repeater_end_distance && !equal_value(source.end_distance, target.repeater_end_distance))) return false;
        for (const auto& chunk : scene_chunks) {
            if (!chunk.repeater_cache_prepared) continue;
            for (size_t slot = 0; slot < chunk.repeater_indices.size(); ++slot) {
                if (chunk.repeater_indices[slot] != found->second) continue;
                if (slot >= chunk.repeater_cache.size()) return false;
                const auto& cache = chunk.repeater_cache[slot];
                for (size_t offset = 0; offset < cache.worlds.size(); ++offset) {
                    const double distance = source.begin_distance + (scene_repeater_has_interval(source)
                        ? static_cast<double>(cache.first_index + static_cast<long long>(offset)) * source.interval : 0.0);
                    double expected[16]{};
                    const bool valid = make_repeater_instance_world(source, distance, expected);
                    if (valid != cache.worlds[offset].valid ||
                        (valid && !world_matches(cache.worlds[offset].world.data(), expected))) return false;
                }
            }
        }
        return true;
    }
    if (target.kind != Canvas3DSceneEditKind::Structure && target.kind != Canvas3DSceneEditKind::Signal) return false;
    const auto found = scene_placement_locations.find(target.edit_id);
    if (found == scene_placement_locations.end()) return false;
    const auto& location = found->second;
    if (location.source_index >= scene_data.instances.size() || location.chunk_index >= scene_chunks.size()) return false;
    const auto& source = scene_data.instances[location.source_index];
    const auto& instances = scene_chunks[location.chunk_index].instances;
    if (!parameters_match(source) || !equal_value(source.distance, target.distance) ||
        location.chunk_instance_index >= instances.size()) return false;
    double expected[16]{};
    return make_track_world(target.track_key, target.distance, target.x, target.y, target.z,
        target.rx, target.ry, target.rz, target.tilt, target.span, expected) &&
        world_matches(instances[location.chunk_instance_index].world, expected);
}

bool Canvas3D::Impl::debug_check_repeater_cache() {
    // A single-point route uses the camera window for its chunk layout. A
    // changed window must reject dynamic reuse without losing cache ownership.
    {
        Impl rollback(device, nullptr);
        rollback.scene_active = true;
        Canvas3DTrackPath track;
        track.key = "0";
        track.points.push_back(Canvas3DTrackPoint{});
        rollback.scene_data.tracks.push_back(std::move(track));
        Canvas3DRepeaterSegment repeater;
        repeater.edit_id = "rollback";
        repeater.begin_distance = 0;
        repeater.end_distance = 100;
        repeater.interval = 10;
        repeater.model_paths = {"rollback.x"};
        rollback.scene_data.repeaters.push_back(std::move(repeater));
        rollback.scene_placement_tracks.rebuild(rollback.scene_data);
        std::string error;
        if (!rollback.build_scene_chunks(error) ||
            !rollback.build_scene_track_chunks(error)) return false;
        for (auto& chunk : rollback.scene_chunks) rollback.prepare_scene_repeater_cache(chunk);
        const size_t cached = rollback.scene_cached_repeater_world_count;
        if (cached == 0) return false;
        rollback.scene_window_forward_m += rollback.scene_chunk_m;
        if (rollback.refresh_scene_dynamic_content(MapModel{}, -1, error) ||
            error != "3D scene preview chunk layout changed" ||
            rollback.scene_cached_repeater_world_count != cached ||
            rollback.scene_data.repeaters.size() != 1) return false;
        size_t restored = 0;
        for (auto& chunk : rollback.scene_chunks) {
            restored += chunk.cached_world_count;
            rollback.invalidate_scene_repeater_cache(chunk);
        }
        if (restored != cached || rollback.scene_cached_repeater_world_count != 0) return false;
        for (auto& chunk : rollback.scene_chunks) rollback.prepare_scene_repeater_cache(chunk);
        if (rollback.scene_cached_repeater_world_count != cached ||
            cached > k_scene_repeater_cache_instance_limit) return false;
    }
    // Independently specified placement sequences, not merely equivalence of
    // two implementations that could share the same enumeration error.
    const auto check_sequence = [&](double begin, double end, double interval,
                                    std::vector<std::string> paths,
                                    const std::vector<std::pair<double, std::string>>& expected) {
        Impl placed(device, nullptr);
        placed.scene_chunk_m = 25;
        placed.scene_data.min_distance = 0;
        placed.scene_data.max_distance = 500;
        Canvas3DTrackPath track;
        track.key = "0";
        for (double distance : {0.0, 500.0}) {
            Canvas3DTrackPoint point;
            point.distance = distance;
            point.z = -distance;
            track.points.push_back(point);
        }
        placed.scene_data.tracks.push_back(track);
        Canvas3DRepeaterSegment repeater;
        repeater.edit_id = "sequence";
        repeater.track_key = "0";
        repeater.begin_distance = begin;
        repeater.end_distance = end;
        repeater.has_end_or_change_position = true;
        repeater.interval = interval;
        repeater.model_paths = std::move(paths);
        repeater.object_index = 0;
        placed.scene_data.repeaters.push_back(repeater);
        Canvas3DSceneObject object;
        object.kind = Canvas3DSceneObjectKind::Repeater;
        object.source_row = 0;
        object.edit_id = repeater.edit_id;
        placed.scene_data.objects.push_back(object);
        placed.scene_placement_tracks.rebuild(placed.scene_data);
        std::string error;
        if (!placed.build_scene_chunks(error)) return false;
        placed.debug_scene_signature.enabled = true;
        placed.debug_scene_signature.value = 14695981039346656037ULL;
        for (const auto& item : expected) {
            double world[16]{};
            if (!placed.make_repeater_instance_world(repeater, item.first, world)) return false;
            placed.debug_scene_signature.record(item.second, 0, item.first, world);
        }
        const auto expected_signature = placed.debug_scene_signature.value;
        for (bool reference : {false, true}) {
            placed.debug_scene_reference = reference;
            placed.debug_scene_signature.value = 14695981039346656037ULL;
            std::map<std::string, std::vector<SceneInstanceData>> instances;
            for (auto& chunk : placed.scene_chunks) {
                placed.append_visible_repeater_instances(chunk, 0, 500, {}, identity(),
                                                         640, 480, false, instances, nullptr);
            }
            if (placed.debug_scene_signature.value != expected_signature) {
                throw std::runtime_error("Repeater placement sequence mismatch at Begin=" +
                    std::to_string(begin) + ", interval=" + std::to_string(interval));
            }
        }
        SceneObjectJumpTarget start, finish;
        if (!placed.find_repeater_jump_target(0, start) || start.distance != begin ||
            !placed.find_repeater_end_or_change_jump_target(0, finish) || finish.distance != end) return false;
        if ((begin == end || repeater.model_paths.front().empty()) &&
            (!start.model_path.empty() || start.center.z != -begin)) return false;
        if (expected.empty() && (!finish.model_path.empty() || finish.center.z != -end)) return false;
        auto changed = repeater;
        changed.x = 1;
        if (!placed.write_scene_repeater_segment(repeater.edit_id, changed) ||
            !placed.write_scene_repeater_segment(repeater.edit_id, repeater)) return false;
        if (begin == end && scene_repeater_instance_count(repeater) != 0) return false;
        return true;
    };
    if (!check_sequence(7, 100, 30, {"A", "B"}, {{7,"A"},{37,"B"},{67,"A"},{97,"B"}}) ||
        !check_sequence(100, 140, 10, {"A", "B", "C"}, {{100,"A"},{110,"B"},{120,"C"},{130,"A"}}) ||
        !check_sequence(0, 100, 25, {"A", "B"}, {{0,"A"},{25,"B"},{50,"A"},{75,"B"}}) ||
        !check_sequence(3.25, 25.75, 7.5, {"A", "B"}, {{3.25,"A"},{10.75,"B"},{18.25,"A"}}) ||
        !check_sequence(7, 100, 30, {"A", "", "C"}, {{7,"A"},{67,"C"},{97,"A"}}) ||
        !check_sequence(7, 100, 30, {"", "B", "B"}, {{37,"B"},{67,"B"}}) ||
        !check_sequence(7, 100, 30, {"", ""}, {}) ||
        !check_sequence(25, 25, 10, {"A"}, {}) ||
        !check_sequence(25, 25, 0, {"A"}, {})) return false;
    Impl fixture(device, nullptr);
    auto& scene = fixture.scene_data;
    scene.min_distance = 0.0;
    scene.max_distance = 500.0;
    for (const char* key : {"own", "1", " Right "}) {
        Canvas3DTrackPath track;
        track.key = key;
        for (int index = 0; index <= 20; ++index) {
            Canvas3DTrackPoint point;
            point.distance = index * 25.0;
            point.x = static_cast<double>(scene.tracks.size()) * 3.0 + index * 0.1;
            point.y = index * 0.25;
            point.z = -point.distance;
            point.theta = index * 0.002;
            point.gradient = index * 0.5;
            point.cant_angle = index * 0.001;
            track.points.push_back(point);
        }
        scene.tracks.push_back(std::move(track));
    }
    for (int tilt = 0; tilt < 4; ++tilt) {
        Canvas3DRepeaterSegment repeater;
        repeater.edit_id = "cache-" + std::to_string(tilt);
        repeater.track_key = tilt == 0 ? "0" : tilt == 1 ? "1" : "right";
        repeater.begin_distance = 3.25;
        repeater.end_distance = 403.25;
        repeater.interval = 7.5;
        repeater.model_paths = {"first", "second", "third"};
        repeater.object_index = tilt;
        repeater.tilt = tilt;
        repeater.span = 9.0;
        repeater.x = 0.75;
        repeater.y = 0.5;
        repeater.z = 1.25;
        repeater.rx = 3.0;
        repeater.ry = 17.0;
        repeater.rz = -2.0;
        scene.repeaters.push_back(repeater);
    }
    auto isolated = scene.repeaters.front();
    isolated.edit_id = "isolated";
    isolated.begin_distance = 100.0;
    isolated.interval = 0.0;
    scene.repeaters.push_back(isolated);
    isolated.edit_id = "invalid-interval";
    isolated.interval = std::numeric_limits<double>::quiet_NaN();
    scene.repeaters.push_back(isolated);
    isolated.edit_id = "empty";
    isolated.model_paths.clear();
    scene.repeaters.push_back(isolated);
    fixture.scene_placement_tracks.rebuild(scene);
    std::string error;
    if (!fixture.build_scene_chunks(error)) return false;
    const auto collect = [&](bool reference, double minimum, double maximum) {
        fixture.debug_scene_reference = reference;
        fixture.debug_scene_signature.enabled = true;
        fixture.debug_scene_signature.value = 14695981039346656037ULL;
        std::map<std::string, std::vector<SceneInstanceData>> instances;
        for (auto& chunk : fixture.scene_chunks) {
            if (!fixture.scene_chunk_visible(chunk, minimum, maximum)) {
                if (chunk.repeater_cache_prepared) fixture.invalidate_scene_repeater_cache(chunk);
                continue;
            }
            fixture.append_visible_repeater_instances(chunk, minimum, maximum, {1.0, 2.0, 3.0},
                identity(), 640, 480, false, instances, nullptr);
        }
        return fixture.debug_scene_signature.value;
    };
    const auto compare = [&](double minimum, double maximum) {
        const auto cached = collect(false, minimum, maximum);
        const auto original = collect(true, minimum, maximum);
        fixture.debug_scene_reference = false;
        return cached == original && fixture.scene_cached_repeater_world_count <= k_scene_repeater_cache_instance_limit;
    };
    for (const auto& range : std::vector<std::pair<double, double>>{
             {-100.0, 100.0}, {3.25, 3.25}, {99.999999, 100.000001}, {100.0, 200.0},
             {300.0, 500.0}, {0.0, 130.0}, {403.249999, 403.25}}) {
        if (!compare(range.first, range.second)) return false;
    }
    const auto baseline = scene.repeaters.front();
    for (bool move_range : {false, true}) {
        auto changed = baseline;
        changed.x += 4.0;
        changed.rx += 8.0;
        changed.interval = 6.75;
        std::reverse(changed.model_paths.begin(), changed.model_paths.end());
        changed.track_key = "1";
        if (move_range) { changed.begin_distance += 100.0; changed.end_distance -= 100.0; }
        if (!fixture.write_scene_repeater_segment(baseline.edit_id, changed) || !compare(0.0, 500.0) ||
            !fixture.write_scene_repeater_segment(baseline.edit_id, baseline) || !compare(0.0, 500.0)) return false;
    }
    // The full chunk exceeds the cache budget, but the tiny visible slice is
    // still enumerated in full by the original path. No dense-instance culling.
    auto dense = baseline;
    dense.begin_distance = 0.0;
    dense.end_distance = 100.0;
    dense.interval = 0.0005;
    if (!fixture.write_scene_repeater_segment(baseline.edit_id, dense) || !compare(50.0, 50.002)) return false;
    // Track geometry replacement invalidates both indices and world caches.
    scene.tracks[1].points[2].y += 2.0;
    fixture.scene_placement_tracks.rebuild(scene);
    if (!fixture.build_scene_chunks(error) || !compare(50.0, 50.002)) return false;
    collect(false, 900.0, 1000.0);
    return fixture.scene_cached_repeater_world_count == 0;
}

bool Canvas3D::Impl::debug_check_scene_fps_counter(std::string& error) {
    using Clock = SceneFpsCounter::Clock;
    SceneFpsCounter counter;
    Clock::time_point now{};
    const auto advance = [](SceneFpsCounter& target, Clock::time_point& time, double seconds) {
        time += std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds));
        target.update(time);
    };
    const auto check_steady_rate = [&](double fps) {
        counter.reset();
        now = {};
        counter.update(now);
        const size_t interval_count = static_cast<size_t>(std::ceil(fps * 0.3));
        for (size_t i = 0; i < interval_count; ++i) advance(counter, now, 1.0 / fps);
        return counter.value > 0.0f &&
            std::abs(static_cast<double>(counter.value) - fps) <= fps * 0.01;
    };
    const auto fail = [&](const char* label) {
        error = label;
        return false;
    };

    counter.reset();
    if (counter.last_frame_valid || counter.active_seconds != 0.0 ||
        counter.interval_count != 0 || counter.value != 0.0f) {
        return fail("fps-counter-reset");
    }
    counter.update(now);
    if (!counter.last_frame_valid || counter.interval_count != 0 || counter.value != 0.0f) {
        return fail("fps-counter-first-frame");
    }
    advance(counter, now, 0.05);
    advance(counter, now, 0.05);
    if (counter.interval_count != 2 || counter.value != 0.0f) {
        return fail("fps-counter-partial-window");
    }
    const double active_before_nonpositive = counter.active_seconds;
    counter.update(now);
    if (counter.interval_count != 2 || counter.active_seconds != active_before_nonpositive) {
        return fail("fps-counter-zero-interval");
    }
    counter.update(now - std::chrono::milliseconds(1));
    if (counter.interval_count != 2 || counter.active_seconds != active_before_nonpositive) {
        return fail("fps-counter-negative-interval");
    }

    for (double fps : {30.0, 60.0, 144.0}) {
        if (!check_steady_rate(fps)) return fail("fps-counter-steady-rate");
    }

    counter.reset();
    now = {};
    counter.update(now);
    for (size_t i = 0; i < 40; ++i) advance(counter, now, 1.0 / 60.0);
    const float stable_value = counter.value;
    if (std::abs(static_cast<double>(stable_value) - 60.0) > 0.6) {
        return fail("fps-counter-stable-baseline");
    }
    advance(counter, now, 1.0);
    if (counter.active_seconds != 0.0 || counter.interval_count != 0 || counter.value != stable_value) {
        return fail("fps-counter-idle-gap");
    }
    for (size_t i = 0; i < 3; ++i) advance(counter, now, 0.001);
    if (counter.value != stable_value || counter.interval_count != 3) {
        return fail("fps-counter-queue-burst-hold");
    }
    for (size_t i = 0; i < 12; ++i) advance(counter, now, 1.0 / 60.0);
    if (counter.value < 59.0f || counter.value > 80.0f || counter.value >= 100.0f) {
        return fail("fps-counter-queue-burst-publish");
    }
    counter.reset();
    if (counter.last_frame_valid || counter.active_seconds != 0.0 ||
        counter.interval_count != 0 || counter.value != 0.0f) {
        return fail("fps-counter-final-reset");
    }
    return true;
}

bool Canvas3D::Impl::debug_check_scene_rotation_rings() {
    using Axis = Canvas3DSceneDragAxis;
    constexpr int width = 800;
    constexpr int height = 600;
    constexpr double depth = 10.0;
    const ImVec2 center{width * 0.5f, height * 0.5f};
    const std::array<DVec3, 3> axes = {{{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}}};
    Impl fixture(device, nullptr);
    auto& gizmo = fixture.scene_structure_edit.rotation_gizmo;
    gizmo.origin = {0.0, 0.0, -depth};
    const auto view = fixture.scene_view_projection(width, height);

    const auto hit_axis = [&](ImVec2 point, Axis previous = Axis::None) {
        const auto hit = fixture.pick_scene_rotation_ring(point, previous);
        return hit ? hit->axis : Axis::None;
    };

    for (float scale : {1.0f, 1.5f}) {
        fixture.set_scene_edit_component_scale(scale);
        gizmo.axes = axes;
        for (size_t i = 0; i < axes.size(); ++i) {
            std::swap(gizmo.axes[i], gizmo.axes[2]);
            if (!fixture.update_scene_rotation_projection(view)) return false;
            const auto& ring = gizmo.rings[i];
            if (!ring.closed || ring.point_count != ring.points.size()) return false;
            for (size_t j = 0; j + 1 < ring.point_count; ++j) {
                const ImVec2 p = ring.points[j].screen;
                if (std::abs(std::hypot(p.x - center.x, p.y - center.y) - 90.0f * scale) > 0.001f) {
                    return false;
                }
            }
            std::swap(gizmo.axes[i], gizmo.axes[2]);
        }
    }

    fixture.set_scene_edit_component_scale(1.0f);
    constexpr double diagonal = 0.7071067811865475;
    gizmo.axes = {{{diagonal, 0.0, diagonal}, axes[1], {-diagonal, 0.0, diagonal}}};
    if (!fixture.update_scene_rotation_projection(view) || gizmo.rings[0].closed) return false;
    const auto& oblique = gizmo.rings[0];
    const double radius = 2.0 * depth * std::tan(k_scene_camera_fov_y * 0.5) / height * 90.0;
    const double cut_depth = depth + 0.05 * radius;
    for (size_t i : {size_t{0}, oblique.point_count - 1}) {
        if (std::abs(1.0 / oblique.points[i].inverse_depth - cut_depth) > 1e-9) return false;
    }
    gizmo.rings[1].point_count = gizmo.rings[2].point_count = 0;
    ImVec2 rear;
    const DVec3 rear_point = gizmo.origin + DVec3{diagonal, 0.0, -diagonal} * radius;
    if (!fixture.project_scene_point(rear_point, view.view_projection,
                                     width, height, rear) || hit_axis(rear) != Axis::None ||
        hit_axis(oblique.points[oblique.point_count / 2].screen) != Axis::X) return false;

    auto& x = gizmo.rings[0];
    auto& y = gizmo.rings[1];
    x.point_count = y.point_count = 2;
    x.points[0] = {{100.0f, 100.0f}, 0.125};
    x.points[1] = {{180.0f, 100.0f}, 0.25};
    y.points[0] = {{120.0f, 80.0f}, 0.171875};
    y.points[1] = {{120.0f, 140.0f}, 0.171875};
    const ImVec2 intersection{120.0f, 100.0f};
    if (hit_axis(intersection) != Axis::Y || hit_axis(intersection, Axis::X) != Axis::X ||
        hit_axis({120.75f, 100.0f}, Axis::Y) != Axis::Y ||
        hit_axis({122.0f, 100.0f}, Axis::Y) != Axis::X) return false;
    y.points[0].inverse_depth = y.points[1].inverse_depth = 0.15625;
    if (hit_axis(intersection) != Axis::X) return false;

    y.point_count = 0;
    if (hit_axis({140.0f, 109.5f}) != Axis::X || hit_axis({140.0f, 109.6f}) != Axis::None) return false;
    fixture.set_scene_edit_component_scale(1.5f);
    if (hit_axis({140.0f, 114.25f}) != Axis::X || hit_axis({140.0f, 114.4f}) != Axis::None) return false;

    fixture.set_scene_edit_component_scale(1.0f);
    for (double rz : {90.0, -90.0}) {
        auto [right, up, forward] = axes;
        apply_euler(right, up, forward, 0.0, 0.0, rz, &gizmo.axes);
        if (!fixture.update_scene_rotation_projection(view) ||
            x.closed || y.closed || !x.edge_on || !y.edge_on ||
            x.point_count != (x.points.size() + 1) / 2 || x.point_count != y.point_count) return false;
        const bool same_direction = dot(gizmo.axes[0], gizmo.axes[1]) > 0.0;
        const ImVec2 x_join = x.points[x.point_count - 1].screen;
        const ImVec2 y_join = y.points[same_direction ? 0 : y.point_count - 1].screen;
        if (std::hypot(x_join.x - y_join.x, x_join.y - y_join.y) > 0.001f) return false;
        const auto x_hit = fixture.pick_scene_rotation_ring(x.points[x.point_count / 2].screen, Axis::None);
        const auto y_hit = fixture.pick_scene_rotation_ring(y.points[y.point_count / 2].screen, Axis::None);
        if (!x_hit || x_hit->axis != Axis::X || !y_hit || y_hit->axis != Axis::Y ||
            ((x_hit->tangent.y * y_hit->tangent.y > 0.0f) != same_direction)) return false;
    }
    // The projected arc doubles back at its edge-on tip.
    gizmo.rings = {};
    x.edge_on = true;
    x.points[0] = {{100.0f, 130.0f}, 0.1};
    x.points[1] = {{100.0f, 100.0f}, 0.1};
    x.points[2] = {{100.125f, 102.0f}, 0.1};
    x.point_count = 3;
    ImDrawList draw(ImGui::GetDrawListSharedData());
    draw._ResetForNewFrame();
    fixture.draw_scene_rotation_gizmo(&draw, {0.0f, 0.0f});
    return !draw.VtxBuffer.empty() &&
        std::all_of(draw.VtxBuffer.begin(), draw.VtxBuffer.end(), [](const ImDrawVert& vertex) {
            return vertex.pos.y >= 96.0f;
        });
}

bool Canvas3D::Impl::debug_check_scene_rotation_gizmo() {
    if (!debug_check_scene_rotation_rings()) return false;
    constexpr double radians_per_degree = 0.01745329251994329577;
    const auto vector_near = [](DVec3 a, DVec3 b) {
        return dot(a - b, a - b) < 1e-18;
    };

    Impl fixture(device, nullptr);
    fixture.scene_active = true;
    fixture.scene_data.max_distance = 100.0;
    Canvas3DTrackPath track;
    track.key = "0";
    Canvas3DTrackPoint point;
    point.cant_angle = 0.08;
    point.gradient = 30.0;
    track.points.push_back(point);
    point.distance = 100.0;
    point.y = 3.0;
    point.z = -100.0;
    track.points.push_back(point);
    fixture.scene_data.tracks.push_back(std::move(track));
    fixture.scene_placement_tracks.rebuild(fixture.scene_data);

    Canvas3DSceneObject object;
    object.kind = Canvas3DSceneObjectKind::Structure;
    object.edit_id = "rotation-contract";
    fixture.scene_data.objects.push_back(object);
    Canvas3DModelInstance instance;
    instance.model_path = "rotation-contract.x";
    instance.object_index = 0;
    instance.follow_track = true;
    instance.track_key = "0";
    instance.distance = 40.0;
    fixture.scene_data.instances.push_back(instance);
    std::string error;
    if (!fixture.build_scene_chunks(error)) return false;

    Canvas3DPlacementEditTarget target;
    target.edit_id = object.edit_id;
    target.track_key = "0";
    target.distance = instance.distance;
    target.x = 0.5;
    target.y = 0.8;
    target.z = 1.2;
    target.rx = 12.0;
    target.ry = 179.25;
    target.rz = 23.0;
    target.tilt = 3.0;
    target.span = 8.0;
    target.placement_rotation_gizmo = true;
    using GizmoMode = Canvas3DPlacementGizmoMode;
    if (fixture.scene_placement_gizmo_mode() ||
        !fixture.set_scene_placement_edit_target(target, true) ||
        fixture.scene_placement_gizmo_mode() != GizmoMode::Translate ||
        !fixture.set_scene_placement_gizmo_mode(GizmoMode::Rotate) ||
        fixture.scene_placement_gizmo_mode() != GizmoMode::Rotate) return false;

    constexpr std::array<double Canvas3DPlacementEditTarget::*, 3> angle_fields = {
        &Canvas3DPlacementEditTarget::rx, &Canvas3DPlacementEditTarget::ry, &Canvas3DPlacementEditTarget::rz
    };
    constexpr double delta = 17.0;
    const auto baseline = fixture.scene_data.instances.front();
    const auto axes = fixture.scene_structure_edit.rotation_gizmo.axes;
    const DVec3 pivot = fixture.scene_structure_edit.rotation_gizmo.origin;
    for (size_t i = 0; i < axes.size(); ++i) {
        fixture.scene_structure_edit.dragging_gizmo = SceneGizmoTarget::Rotation;
        fixture.scene_structure_edit.dragging_axis = structure_drag_axis_from_index(i);
        fixture.scene_structure_edit.drag_value_field = angle_fields[i];
        fixture.scene_structure_edit.drag_start_value = target.*angle_fields[i];
        Canvas3DPlacementEditTarget expected = target;
        expected.*angle_fields[i] += delta;
        if (fixture.set_scene_placement_gizmo_mode(GizmoMode::Translate) ||
            !fixture.write_scene_rotation_angle(expected.*angle_fields[i]) ||
            !fixture.debug_check_scene_edit_target(expected)) return false;
        const auto& preview = fixture.scene_data.instances.front();
        for (size_t component : {0u, 4u, 8u}) {
            const DVec3 before = {baseline.world[component], baseline.world[component + 1], baseline.world[component + 2]};
            const DVec3 after = {preview.world[component], preview.world[component + 1], preview.world[component + 2]};
            if (!vector_near(rotate_axis(before, axes[i], delta * radians_per_degree), after)) return false;
        }
        if (!vector_near(pivot, fixture.scene_structure_edit.rotation_gizmo.origin)) return false;
        const auto canceled = fixture.cancel_scene_rotation_drag();
        if (canceled.phase != Canvas3DSceneDragPhase::Cancel || canceled.edit_id != target.edit_id ||
            canceled.angle_degrees != target.*angle_fields[i] ||
            !fixture.debug_check_scene_edit_target(target)) return false;
    }

    if (!fixture.set_scene_placement_gizmo_mode(GizmoMode::Translate) ||
        fixture.scene_placement_gizmo_mode() != GizmoMode::Translate ||
        !fixture.set_scene_placement_gizmo_mode(GizmoMode::Rotate)) return false;

    target.placement_rotation_gizmo = false;
    if (!fixture.set_scene_placement_edit_target(target, true) ||
        fixture.scene_placement_gizmo_mode() ||
        fixture.set_scene_placement_gizmo_mode(GizmoMode::Rotate)) return false;

    fixture.clear_scene_placement_edit_target();
    target.placement_rotation_gizmo = true;
    if (fixture.scene_placement_gizmo_mode() ||
        !fixture.set_scene_placement_edit_target(target, true) ||
        fixture.scene_placement_gizmo_mode() != GizmoMode::Translate) return false;

    const DVec3 normal{0.0, 0.0, 1.0};
    const auto radial = [](double degrees) {
        const double radians = degrees * radians_per_degree;
        return DVec3{std::cos(radians), std::sin(radians), 0.0};
    };
    SceneRotationDrag drag;
    for (double degrees : {175.0, -174.0, -85.0, 5.0, 95.0, 180.0, -174.0}) {
        drag.sample_radial(normal, radial(degrees));
    }
    return drag.angle_degrees(target.ry, false) == 550.25 &&
           drag.angle_degrees(target.ry, true) == 554.25 &&
           drag.angle_degrees(target.ry, false) == 550.25;
}

bool Canvas3D::Impl::debug_check_background_order(const std::string& model_path) {
    MapModel model;
    model.structure_models.emplace_back().cells = {
        {"structureKey", "backdrop"}, {"resolvedFilePath", model_path}};
    model.backgrounds.emplace_back().cells = {{"distance", "15"}, {"structureKey", ""}};
    for (int i = 0; i < 32; ++i) {
        model.backgrounds.emplace_back().cells = {{"distance", "10"}, {"structureKey", ""}};
    }
    model.backgrounds.emplace_back().cells = {{"distance", "10"}, {"structureKey", "backdrop"}};
    Canvas3DScene scene;
    scene.tracks = {{"0", {{0.0, 0.0, 0.0, 0.0}, {25.0, 0.0, 25.0, 0.0}}}};
    Impl fixture(device, {});
    std::string error;
    if (!populate_canvas3d_scene_dynamic_content(scene, model, -1) ||
        !fixture.load_scene(std::move(scene), error, false, false)) return false;
    const auto matches = [&](double distance, const std::string& expected) {
        fixture.scene_camera_distance = distance;
        return fixture.current_background_path() == expected;
    };
    const auto same_selection = [&] {
        return matches(9.0, {}) && matches(10.0, model_path) && matches(14.0, model_path) &&
            matches(15.0, {}) && matches(10.0, model_path) && matches(9.0, {});
    };
    return same_selection() && fixture.refresh_scene_dynamic_content(model, -1, error) && same_selection();
}

Canvas3DSceneRenderContractResult Canvas3D::Impl::debug_check_scene_render() {
    Canvas3DSceneRenderContractResult result;
    const auto empty_path = make_canvas3d_other_track_path("empty", {}, {}, true);
    const auto narrow_path = make_canvas3d_other_track_path("narrow", {{1.0, 2.0}, 1, 2}, {}, true);
    const auto short_path = make_canvas3d_other_track_path("short", {{1.0, 2.0, 3.0}, 2, 3}, {}, true);
    const auto valid_path = make_canvas3d_other_track_path(
        "valid", {{10.0, 20.0, 30.0, 40.0, 0.0, 10.0, 0.0, 1000.0}, 1, 8}, {}, true);
    result.instances = empty_path.key == "empty" && empty_path.points.empty() &&
        narrow_path.key == "narrow" && narrow_path.points.empty() &&
        short_path.key == "short" && short_path.points.empty() &&
        valid_path.points.size() == 1 && valid_path.points.front().distance == 10.0 &&
        valid_path.points.front().x == 30.0 && valid_path.points.front().z == -20.0 &&
        valid_path.points.front().y == 40.0 && std::abs(valid_path.points.front().cant_angle - std::asin(0.01)) < 1e-12;
    if (!result.instances) result.error = "Other-track path buffer shape or coordinate contract failed";
    std::string fps_error;
    result.fps_counter = debug_check_scene_fps_counter(fps_error);
    result.rotation_gizmo = debug_check_scene_rotation_gizmo();
    auto source = std::find_if(scene_models.begin(), scene_models.end(), [](const auto& entry) {
        const auto& model = entry.second;
        return model.state == SceneModelGpu::State::Ready && model.shared_model_key.empty() &&
            !model.preview_only && model.index_count > 0;
    });
    if (source != scene_models.end()) {
        result.put_between_worker = debug_check_put_between_preview_worker(source->first);
        result.put_between_refresh = debug_check_put_between_preview_refresh(source->first);
        result.background_order = debug_check_background_order(source->first);
    }
    const DVec3 saved_position = scene_camera_pos;
    const double saved_distance = scene_camera_distance;
    const float saved_yaw = scene_camera_yaw, saved_pitch = scene_camera_pitch;
    const double saved_lateral = scene_camera_lateral_offset, saved_vertical = scene_camera_vertical_offset;
    const float saved_yaw_offset = scene_camera_yaw_offset;
    const double saved_back = scene_window_back_m, saved_forward = scene_window_forward_m;
    const bool saved_fog = scene_fog_enabled;
    const auto saved_interaction = scene_interaction_mode;
    const auto saved_marker_visibility = scene_marker_visibility;
    std::vector<Canvas3DTrackVisibility> saved_visibility;
    for (const auto& track : scene_data.tracks) saved_visibility.push_back({track.key, track.visible});
    SceneObjectJumpTarget focus_target;
    for (const auto& repeater : scene_data.repeaters) {
        SceneRepeaterIndexRange range;
        if (repeater.model_paths.empty() || !scene_object_index_valid(repeater.object_index) ||
            !scene_repeater_index_range(repeater, saved_distance + 10.0, saved_distance + saved_forward, range)) continue;
        const double distance = repeater.begin_distance + static_cast<double>(range.first) * repeater.interval;
        if (!make_repeater_instance_world(repeater, distance, focus_target.world)) continue;
        focus_target.object_index = repeater.object_index;
        focus_target.model_path = repeater.model_paths[static_cast<size_t>(range.first) % repeater.model_paths.size()];
        break;
    }
    const auto check = [&](const char* label, bool picking, bool focus) {
        std::array<std::uint64_t, 2> signatures{};
        std::array<int, 2> objects{}, markers{};
        std::array<size_t, 2> instances{}, tracks{};
        std::array<std::vector<std::uint8_t>, 2> pixels;
        for (size_t pass = 0; pass < 2; ++pass) {
            debug_scene_reference = pass == 1;
            debug_scene_signature.enabled = true;
            scene_interaction_mode = picking ? Canvas3DSceneInteractionMode::Select : saved_interaction;
            clear_scene_focus_highlight();
            if (focus && focus_target.object_index >= 0) {
                start_scene_focus_highlight(focus_target.object_index, focus_target.model_path, focus_target.world);
            } else if (focus && !scene_data.markers.empty()) {
                start_scene_marker_focus_highlight(0);
            }
            render_scene_preview_target(scene_view_projection(1260, 680), {630.0f, 500.0f}, picking, false);
            signatures[pass] = debug_scene_signature.value;
            objects[pass] = scene_hovered_object_index;
            markers[pass] = scene_hovered_marker_index;
            instances[pass] = scene_stats_value.drawn_instance_count;
            tracks[pass] = scene_stats_value.drawn_track_chunk_count;
            int width = 0, height = 0;
            if (!debug_read_scene_render_pixels(pixels[pass], width, height, result.error)) return;
            size_t bytes = 0;
            for (const auto& chunk : scene_chunks) {
                bytes += chunk.repeater_cache.capacity() * sizeof(SceneChunk::RepeaterCache);
                for (const auto& cache : chunk.repeater_cache) bytes += cache.worlds.capacity() * sizeof(SceneChunk::RepeaterWorld);
            }
            result.peak_cache_bytes = std::max(result.peak_cache_bytes, bytes);
            result.peak_cached_worlds = std::max(result.peak_cached_worlds, scene_cached_repeater_world_count);
        }
        if (result.cases == 0) result.signature = signatures[0];
        ++result.cases;
        if (objects[0] >= 0 || markers[0] >= 0) ++result.picked_cases;
        if (tracks[0] > 0) ++result.track_draw_cases;
        result.instances = result.instances && signatures[0] == signatures[1] && instances[0] == instances[1] && tracks[0] == tracks[1];
        result.pixels = result.pixels && !pixels[0].empty() && pixels[0] == pixels[1];
        result.picking = result.picking && objects[0] == objects[1] && markers[0] == markers[1];
        result.cache_budget = result.peak_cached_worlds <= k_scene_repeater_cache_instance_limit;
        if ((!result.instances || !result.pixels || !result.picking || !result.cache_budget) && result.error.empty()) result.error = label;
    };
    try {
        check("stationary", false, false);
        check("hover", true, false);
        check("focus", false, true);
        auto material_model = scene_models.find(focus_target.model_path);
        if (material_model != scene_models.end() && !material_model->second.parts.empty()) {
            const size_t material_index = material_model->second.parts.front().material_index;
            if (material_index < material_model->second.materials.size()) {
                float& alpha = material_model->second.materials[material_index].diffuse[3];
                struct RestoreAlpha {
                    float& alpha;
                    float value;
                    ~RestoreAlpha() { alpha = value; }
                } restore{alpha, alpha};
                alpha = 0.5f;
                check("translucent-material", false, false);
            }
        }
        scene_camera_pos.x += 3.0;
        scene_camera_yaw += 0.12f;
        scene_camera_pitch += 0.03f;
        check("translate-rotate", true, false);
        for (double delta : {101.0, 501.0, -50.0, 0.0}) {
            reset_scene_camera_pose_at_distance(saved_distance + delta);
            check("chunk-jump-return", false, false);
        }
        scene_window_back_m = 35.0;
        scene_window_forward_m = 350.0;
        check("window", false, false);
        scene_fog_enabled = !saved_fog;
        check("fog", false, false);
        auto visible = saved_visibility;
        for (auto& track : visible) track.visible = true;
        if (!set_scene_track_visibility(visible, result.error)) result.instances = false;
        check("tracks-visible", true, false);
        if (std::any_of(scene_marker_chunks.begin(), scene_marker_chunks.end(),
                        [](const auto& chunk) { return !chunk.source_indices.empty(); })) {
            const Canvas3DSceneMarkerVisibility all_markers{UINT64_MAX, UINT64_MAX};
            const auto counts = [&] {
                std::vector<std::pair<unsigned int, unsigned int>> result_counts;
                for (const auto& chunk : scene_marker_chunks) {
                    result_counts.emplace_back(chunk.visible_index_count,
                                               chunk.visible_pick_index_count);
                }
                return result_counts;
            };
            std::string marker_error;
            const bool initial = set_scene_marker_visibility(all_markers, marker_error);
            const auto expected = counts();
            for (int fail_at : {1, 2}) {
                const auto cleared = set_scene_marker_visibility({}, marker_error);
                debug_faults.marker_map_failure_countdown = fail_at;
                const bool failed = !set_scene_marker_visibility(all_markers, marker_error) &&
                    !marker_error.empty() && scene_marker_indices_dirty &&
                    std::all_of(scene_marker_chunks.begin(), scene_marker_chunks.end(), [](const auto& chunk) {
                        return chunk.visible_index_count == 0 && chunk.visible_pick_index_count == 0 &&
                            std::none_of(chunk.ranges.begin(), chunk.ranges.end(),
                                         [](const auto& range) { return range.visible; });
                    });
                debug_faults.marker_map_failure_countdown = 0;
                const bool retried = set_scene_marker_visibility(all_markers, marker_error) &&
                    !scene_marker_indices_dirty && counts() == expected;
                debug_faults.marker_map_failure_countdown = 1;
                const bool cached = set_scene_marker_visibility(all_markers, marker_error) &&
                    debug_faults.marker_map_failure_countdown == 1;
                debug_faults.marker_map_failure_countdown = 0;
                result.marker_index_retry = result.marker_index_retry && initial && cleared &&
                    failed && retried && cached;
                ++result.marker_index_retry_cases;
            }
        }
    } catch (const std::exception& error) {
        result.error = error.what();
    }
    debug_scene_reference = false;
    debug_scene_signature.enabled = false;
    clear_scene_focus_highlight();
    reset_scene_camera_pose_at_distance(saved_distance);
    scene_camera_pos = saved_position;
    scene_camera_yaw = saved_yaw;
    scene_camera_pitch = saved_pitch;
    scene_camera_lateral_offset = saved_lateral;
    scene_camera_vertical_offset = saved_vertical;
    scene_camera_yaw_offset = saved_yaw_offset;
    scene_window_back_m = saved_back;
    scene_window_forward_m = saved_forward;
    scene_fog_enabled = saved_fog;
    scene_interaction_mode = saved_interaction;
    std::string restore_error;
    if (!set_scene_track_visibility(saved_visibility, restore_error)) result.error = restore_error;
    if (!set_scene_marker_visibility(saved_marker_visibility, restore_error)) result.error = restore_error;
    if (!result.fps_counter && result.error.empty()) result.error = fps_error;
    Impl model_preview(device, {});
    std::string grid_error;
    result.model_preview_reference_grid = model_preview.debug_check_model_preview_reference_grid(grid_error);
    if (!result.model_preview_reference_grid && result.error.empty()) result.error = grid_error;
    return result;
}

#endif
