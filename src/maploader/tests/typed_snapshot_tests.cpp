/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#include "maploader.h"
#include "repeater_linkage.h"
#include "../maploader_tasks.h"
#include "../../shared/track_event_cursor.h"

#if defined(_WIN32)
#include <windows.h>
#define PSAPI_VERSION 2
#include <psapi.h>
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace {

int failures = 0;
std::mutex diagnostic_log_mutex;
std::vector<std::string> diagnostic_logs;

KvUtf8View utf8_view(const std::string& value);

void diagnostic_log_callback(const char* message) {
    if (!message) return;
    std::lock_guard<std::mutex> lock(diagnostic_log_mutex);
    diagnostic_logs.emplace_back(message);
}

void check(bool condition, const char* message) {
    if (condition) return;
    ++failures;
    std::cerr << "FAIL: " << message << '\n';
}

void bounded_tasks_contract() {
    using namespace kme::maploader::detail;
    struct StartFailure {
        int& moves;

        explicit StartFailure(int& count) : moves(count) {}
        StartFailure(StartFailure&& other) : moves(other.moves) {
            if (++moves == 3) {
                throw std::system_error(std::make_error_code(
                    std::errc::resource_unavailable_try_again));
            }
        }
        void operator()() const {}
    };

    int moves = 0;
    bool startup_error = false;
    try {
        launch_bounded_maploader_task(StartFailure(moves)).wait();
    } catch (const std::system_error& error) {
        startup_error = error.code() == std::errc::resource_unavailable_try_again;
    }
    check(startup_error && g_active_maploader_tasks == 0,
          "bounded task startup propagates the error and releases its slot");
    check(launch_bounded_maploader_task([] { return 1; }).get() == 1 &&
              g_active_maploader_tasks == 0,
          "bounded task startup can be retried");

    for (size_t index = 0; index < k_max_parallel_maploader_tasks; ++index) {
        check(try_acquire_maploader_task_slot(), "bounded task reserve available slot");
    }
    auto overflow = launch_bounded_maploader_task([] { return 2; });
    check(overflow.wait_for(std::chrono::seconds{0}) == std::future_status::deferred &&
              overflow.get() == 2 && g_active_maploader_tasks == k_max_parallel_maploader_tasks,
          "a saturated task pool defers work without claiming another slot");
    for (size_t index = 0; index < k_max_parallel_maploader_tasks; ++index) {
        release_maploader_task_slot();
    }
}

template <typename T>
bool pointer_count_valid(const T* pointer, std::uint64_t count) {
    return count == 0 || pointer != nullptr;
}

bool ref_valid(const char* data, std::uint64_t size, KvStringRef ref) {
    return ref.offset <= size && ref.length <= size - ref.offset &&
        (ref.length == 0 || data != nullptr);
}

bool span_valid(KvSpan span, std::uint64_t size) {
    return span.offset <= size && span.count <= size - span.offset;
}

bool buffer_valid(KvDoubleBuffer buffer) {
    if (buffer.rows == 0 || buffer.cols == 0) return buffer.rows == 0;
    return buffer.data != nullptr &&
        buffer.rows <= std::numeric_limits<std::uint64_t>::max() / buffer.cols;
}

const double* buffer_row_at_distance(KvDoubleBuffer buffer, double distance) {
    if (!buffer.data || buffer.cols == 0) return nullptr;
    for (std::uint64_t row = 0; row < buffer.rows; ++row) {
        const double* values = buffer.data + row * buffer.cols;
        if (values[0] == distance) return values;
    }
    return nullptr;
}

bool nearly_equal(double left, double right, double tolerance = 1e-9) {
    return std::fabs(left - right) <=
        tolerance * std::max({1.0, std::fabs(left), std::fabs(right)});
}

std::string_view arena_view(const char* data, std::uint64_t size, KvStringRef ref) {
    if (!ref_valid(data, size, ref)) return {};
    return std::string_view(data ? data + ref.offset : "", static_cast<size_t>(ref.length));
}

std::string map_string(const KvMapSnapshot& snapshot, KvStringRef ref) {
    const std::string_view value = arena_view(snapshot.string_data, snapshot.string_size, ref);
    return std::string(value.data(), value.size());
}

std::string scenario_string(const KvScenarioSnapshot& snapshot, KvStringRef ref) {
    const std::string_view value = arena_view(snapshot.string_data, snapshot.string_size, ref);
    return std::string(value.data(), value.size());
}

struct TempFixture {
    std::filesystem::path directory;
    std::filesystem::path map_path;

    explicit TempFixture(bool snapshot_arrays = false, bool sound3d = false) {
        directory = std::filesystem::temp_directory_path() /
            ("komapedit-typed-contract-" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(directory);
        map_path = directory / "map.txt";
        std::ofstream map(map_path, std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\n"
            << "0;\n"
            << "Structure.Load('structures.csv');\n"
            << "Station.Load('stations.csv');\n"
            << "Signal.Load('signals.csv');\n";
        if (sound3d) map << "Sound3D.Load('sounds3d.csv');\n";
        if (snapshot_arrays) {
            map << "$snapshotContract=1;\n"
                << "PreTrain.Pass('13:00:00');\n"
                << "pretrain.pass(46800.25);\n"
                << "Curve.Change(800);\n"
                << "Gradient.Begin(10);\n"
                << "DrawDistance.Change(600);\n"
                << "include 'legacy.txt';\n";
        }
        map << "Track['1'].Position(3.8, 0); # preserve other-track layout\n"
            << "100;\n"
            << "Station['STA'].Put();\n"
            << "Structure['pole'].Put('0',1,2,3,0,0,0,0,25);\n"
            << "SpeedLimit.Begin(80);\n"
            << "125;\n"
            << "Structure['pole'].Put('1',9,2,3,0,0,0,0,25);\n"
            << "150;\n"
            << "Repeater['rail'].Begin0('1',1,25,5,'rail-a');\n"
            << "175;\n"
            << "Repeater['rail'].Begin0('1',1,25,5,'rail-b');\n"
            << "190;\n"
            << "Repeater['rail'].End();\n"
            << "200;\n"
            << "Track['1'].Position(4.0,0);\n"
            << "SpeedLimit.End();\n";
        if (sound3d) {
            map << "225;\n"
                << "Sound3D['ambient'].Put(1.25,2.5);\n"
                << "250;\n"
                << "Track['1'].Position(4.2,0);\n";
        }
        map.close();
        std::ofstream structures(directory / "structures.csv",
                                 std::ios::binary | std::ios::trunc);
        structures << "BveTs Structure List 1.00:utf-8\n"
                   << "pole,pole.csv\n"
                   << "main1,main1.csv\n"
                   << "main2,main2.csv\n"
                   << "glare1,glare1.csv\n"
                   << "glare2,glare2.csv\n"
                   << "mainB,mainB.csv\n"
                   << "glareB,glareB.csv\n";
        structures.close();
        std::ofstream stations(directory / "stations.csv",
                               std::ios::binary | std::ios::trunc);
        stations << "BveTs Station List 1.00:utf-8\n"
                 << "STA,Original,09:00,09:01,30,15,1,20,100,arr.wav,dep.wav,1,0,"
                    "legacy-a,legacy-b // keep station comment\n";
        stations.close();
        std::ofstream signals(directory / "signals.csv",
                              std::ios::binary | std::ios::trunc);
        signals << "BveTs Signal Aspects List 2.00:utf-8\r\n"
                << "aspectA,main1,main2\r\n"
                << ",glare1,glare2\r\n"
                << "aspectB,mainB\r\n"
                << ",glareB\r\n";
        if (sound3d) {
            std::ofstream sounds3d(directory / "sounds3d.csv",
                                   std::ios::binary | std::ios::trunc);
            sounds3d << "BveTs Sound List 2.00:utf-8\n"
                     << "ambient,ambient.wav\n";
        }
        if (snapshot_arrays) {
            std::ofstream legacy_fog_map(directory / "legacy.txt",
                                         std::ios::binary | std::ios::trunc);
            legacy_fog_map << "BveTs Map 2.02:utf-8\n"
                           << "0;\n"
                           << "Legacy.Fog(50, 600, 128, 128, 128);\n";
        }
    }

    ~TempFixture() {
        std::error_code error;
        std::filesystem::remove_all(directory, error);
    }

    std::string path_utf8() const { return map_path.u8string(); }
};

struct RepeaterRenameFixture {
    std::filesystem::path directory;
    std::filesystem::path map_path;

    explicit RepeaterRenameFixture(bool begin_before_end = false) {
        directory = std::filesystem::temp_directory_path() /
            ("komapedit-repeater-rename-contract-" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(directory);
        map_path = directory / "map.txt";
        std::ofstream map(map_path, std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\n"
            << "0;\n"
            << "Repeater['shared'].Begin0('0',0,0,25,'shared-a');\n"
            << "100;\n";
        if (begin_before_end) {
            map << "Repeater['target'].Begin0('0',0,0,25, 'target-a');\n"
                   "Repeater['shared'].End();\n";
        } else {
            map << "Repeater['shared'].End();\n"
                   "Repeater['target'].Begin0('0',0,0,25, 'target-a');\n";
        }
        map << "110;\n"
            << "Repeater['blocker'].Begin0('0',0,0,25,'blocker-a');\n"
            << "150;\n"
            << "Repeater['target'].Begin0('0',0,0,25, 'target-b');\n"
            << "180;\n"
            << "Repeater['blocker'].End();\n"
            << "200;\n"
            << "Repeater['target'].End();\n"
            << "300;\n"
            << "Repeater['distant'].Begin0('0',0,0,25,'distant-a');\n"
            << "350;\n"
            << "Repeater['distant'].End();\n";
    }

    ~RepeaterRenameFixture() {
        std::error_code error;
        std::filesystem::remove_all(directory, error);
    }

    std::string path_utf8() const { return map_path.u8string(); }
};

struct OtherTrackRenameFixture {
    std::filesystem::path directory;
    std::filesystem::path map_path;
    std::filesystem::path include_path;

    OtherTrackRenameFixture() {
        directory = std::filesystem::temp_directory_path() /
            ("komapedit-other-track-rename-contract-" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(directory);
        map_path = directory / "map.txt";
        include_path = directory / "other-track.txt";
        std::ofstream map(map_path, std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\n"
            << "0;\n"
            << "Structure.Load('structures.csv');\n"
            << "Signal.Load('signals.csv');\n"
            << "Track['target'].Position(3.8, 0); # preserve root layout\n"
            << "25;\n"
            << "Track['target'].X.Interpolate(4.0, 20);\n"
            << "Structure['pole'].Put('target',1,2,3,0,0,0,0,25);\n"
            << "Signal['aspect'].Put(0,'target',0,1);\n"
            << "Repeater['reference'].Begin0('target',0,25,5,'pole');\n"
            << "50;\n"
            << "Include('other-track.txt');\n"
            << "1000;\n"
            << "Track['blocker'].Position(8,0);\n"
            << "Track[7].Position(9,0);\n";
        std::ofstream included(include_path, std::ios::binary | std::ios::trunc);
        included << "BveTs Map 2.02:utf-8\n"
                 << "50;\n"
                 << "Track['target'].Y.Interpolate(0.1); # preserve include layout\n"
                 << "75;\n"
                 << "Track['target'].Gauge(1.067);\n"
                 << "100;\n"
                 << "Track['target'].Cant.SetGauge(1.067);\n";
        std::ofstream structures(directory / "structures.csv",
                                 std::ios::binary | std::ios::trunc);
        structures << "BveTs Structure List 1.00:utf-8\n"
                   << "pole,pole.csv\n";
        std::ofstream signals(directory / "signals.csv",
                              std::ios::binary | std::ios::trunc);
        signals << "BveTs Signal Aspects List 2.00:utf-8\n"
                << "aspect,pole\n";
    }

    ~OtherTrackRenameFixture() {
        std::error_code error;
        std::filesystem::remove_all(directory, error);
    }

    std::string path_utf8() const { return map_path.u8string(); }
};

void write_utf16_file(const std::filesystem::path& path,
                      const std::u16string& text,
                      bool little_endian,
                      bool append_incomplete_byte = false) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    const char bom[2] = {
        static_cast<char>(little_endian ? 0xff : 0xfe),
        static_cast<char>(little_endian ? 0xfe : 0xff),
    };
    output.write(bom, 2);
    for (char16_t unit : text) {
        const char bytes[2] = {
            static_cast<char>(little_endian ? unit & 0xff : unit >> 8),
            static_cast<char>(little_endian ? unit >> 8 : unit & 0xff),
        };
        output.write(bytes, 2);
    }
    if (append_incomplete_byte) output.put('\0');
}

struct MapHandle {
    void* value = nullptr;
    explicit MapHandle(void* input) : value(input) {}
    ~MapHandle() { kv_free(value); }
    MapHandle(const MapHandle&) = delete;
    MapHandle& operator=(const MapHandle&) = delete;
};

void validate_arrays(const KvMapSnapshot& snapshot) {
#define CHECK_ARRAY(field, count_field) \
    check(pointer_count_valid(snapshot.field, snapshot.count_field), #field " pointer/count")
    CHECK_ARRAY(values, value_count);
    CHECK_ARRAY(string_refs, string_ref_count);
    CHECK_ARRAY(file_structure, file_structure_count);
    CHECK_ARRAY(creator_messages, creator_message_count);
    CHECK_ARRAY(source_files, source_file_count);
    CHECK_ARRAY(controlpoints, controlpoint_count);
    CHECK_ARRAY(curves, curve_count);
    CHECK_ARRAY(gradients, gradient_count);
    CHECK_ARRAY(other_tracks, other_track_count);
    CHECK_ARRAY(own_track_events, own_track_event_count);
    CHECK_ARRAY(other_track_events, other_track_event_count);
    CHECK_ARRAY(other_track_changes, other_track_change_count);
    CHECK_ARRAY(station_positions, station_position_count);
    CHECK_ARRAY(station_names, station_name_count);
    CHECK_ARRAY(station_puts, station_put_count);
    CHECK_ARRAY(station_list, station_list_count);
    CHECK_ARRAY(structure_loads, structure_load_count);
    CHECK_ARRAY(structure_puts, structure_put_count);
    CHECK_ARRAY(structure_betweens, structure_between_count);
    CHECK_ARRAY(structure_models, structure_model_count);
    CHECK_ARRAY(other_train_definitions, other_train_definition_count);
    CHECK_ARRAY(other_train_structure_keys, other_train_structure_key_count);
    CHECK_ARRAY(other_train_sound_3d_keys, other_train_sound_3d_key_count);
    CHECK_ARRAY(other_train_enables, other_train_enable_count);
    CHECK_ARRAY(other_train_stops, other_train_stop_count);
    CHECK_ARRAY(section_begins, section_begin_count);
    CHECK_ARRAY(section_speed_limits, section_speed_limit_count);
    CHECK_ARRAY(signal_aspects, signal_aspect_count);
    CHECK_ARRAY(signal_puts, signal_put_count);
    CHECK_ARRAY(beacons, beacon_count);
    CHECK_ARRAY(pretrains, pretrain_count);
    CHECK_ARRAY(sound_list, sound_list_count);
    CHECK_ARRAY(map_sounds, map_sound_count);
    CHECK_ARRAY(map_sounds_3d, map_sound_3d_count);
    CHECK_ARRAY(rolling_noises, rolling_noise_count);
    CHECK_ARRAY(flange_noises, flange_noise_count);
    CHECK_ARRAY(joint_noises, joint_noise_count);
    CHECK_ARRAY(repeaters, repeater_count);
    CHECK_ARRAY(irregularities, irregularity_count);
    CHECK_ARRAY(backgrounds, background_count);
    CHECK_ARRAY(adhesions, adhesion_count);
    CHECK_ARRAY(cab_illuminance, cab_illuminance_count);
    CHECK_ARRAY(fogs, fog_count);
    CHECK_ARRAY(legacy_fogs, legacy_fog_count);
    CHECK_ARRAY(light_ambient, light_ambient_count);
    CHECK_ARRAY(light_diffuse, light_diffuse_count);
    CHECK_ARRAY(light_direction, light_direction_count);
    CHECK_ARRAY(draw_distances, draw_distance_count);
    CHECK_ARRAY(speed_limits, speed_limit_count);
    CHECK_ARRAY(variable_assignments, variable_assignment_count);
    CHECK_ARRAY(resource_list_loads, resource_list_load_count);
    CHECK_ARRAY(statements, statement_count);
    CHECK_ARRAY(elements, element_count);
#undef CHECK_ARRAY
}

void validate_map(const KvMapSnapshot& snapshot, bool edit_metadata) {
    check(snapshot.version == KV_MAP_SNAPSHOT_VERSION, "map snapshot version");
    check(snapshot.structure_size == sizeof(KvMapSnapshot), "map structure size");
    check((snapshot.capabilities & KV_MAP_CAP_PREVIEW_DATA) != 0, "preview capability");
    check((snapshot.capabilities & KV_MAP_CAP_REGULAR_GEOMETRY) != 0,
          "geometry capability");
    check(((snapshot.capabilities & KV_MAP_CAP_EDIT_METADATA) != 0) == edit_metadata,
          "edit capability");
    check(ref_valid(snapshot.string_data, snapshot.string_size, snapshot.root_path),
          "root path bounds");
    validate_arrays(snapshot);
    check(buffer_valid(snapshot.own_track_geometry), "own geometry buffer");
    check(buffer_valid(snapshot.curve_radius_geometry), "curve geometry buffer");
    check(buffer_valid(snapshot.structure_put_geometry), "structure geometry buffer");
    for (std::uint64_t i = 0; i < snapshot.string_ref_count; ++i) {
        check(ref_valid(snapshot.string_data, snapshot.string_size, snapshot.string_refs[i]),
              "string-ref bounds");
    }
    for (std::uint64_t i = 0; i < snapshot.value_count; ++i) {
        check(snapshot.values[i].kind <= KV_VALUE_CONTINUE, "value tag");
        if (snapshot.values[i].kind == KV_VALUE_STRING) {
            check(ref_valid(snapshot.string_data, snapshot.string_size,
                            snapshot.values[i].string_value),
                  "value string bounds");
        }
    }
    for (std::uint64_t i = 0; i < snapshot.other_track_count; ++i) {
        check(ref_valid(snapshot.string_data, snapshot.string_size,
                        snapshot.other_tracks[i].key),
              "other-track key bounds");
        check(buffer_valid(snapshot.other_tracks[i].points), "other-track geometry buffer");
        check(span_valid(snapshot.other_tracks[i].events,
                         snapshot.other_track_event_count),
              "other-track event span");
    }
    for (std::uint64_t i = 0; i < snapshot.other_track_change_count; ++i) {
        const KvOtherTrackChangeRow& row = snapshot.other_track_changes[i];
        check(ref_valid(snapshot.string_data, snapshot.string_size, row.method),
              "other-track change method bounds");
        check(ref_valid(snapshot.string_data, snapshot.string_size, row.file_path),
              "other-track change file path bounds");
        check(span_valid(row.parameters, snapshot.value_count),
              "other-track change parameter span");
        check(row.track_key.kind == KV_VALUE_NUMBER ||
                  row.track_key.kind == KV_VALUE_STRING,
              "other-track change key value kind");
    }
    if (!edit_metadata) return;
    check(snapshot.source_file_count != 0 && snapshot.statement_count != 0 &&
              snapshot.element_count != 0,
          "edit metadata arrays present");
    check((snapshot.capabilities & KV_MAP_CAP_FULL_STATEMENT_SOURCE) != 0,
          "full statement source capability");
    for (std::uint64_t i = 0; i < snapshot.statement_count; ++i) {
        const KvStatementRow& row = snapshot.statements[i];
        check(row.source.source_file_index < snapshot.source_file_count,
              "statement source index");
        check(span_valid(row.evaluated_values, snapshot.value_count),
              "evaluated-value span");
        check(span_valid(row.source.include_stack, snapshot.string_ref_count),
              "include-stack span");
        check(ref_valid(snapshot.string_data, snapshot.string_size, row.edit_id),
              "statement edit id bounds");
    }
    for (std::uint64_t i = 0; i < snapshot.element_count; ++i) {
        const KvElementRow& row = snapshot.elements[i];
        check(row.source_file_index < snapshot.source_file_count, "element source index");
        check(ref_valid(snapshot.string_data, snapshot.string_size, row.edit_id),
              "element edit id bounds");
        check(ref_valid(snapshot.string_data, snapshot.string_size, row.row_kind),
              "element row kind bounds");
    }
}

int scenario_route_contract();
void light_contract();

int snapshot_contract() {
    static_assert(KV_MAPLOADER_API_VERSION == 15u, "maploader API contract version");
    static_assert(KV_MAP_SNAPSHOT_VERSION == 10u, "map snapshot contract version");
    static_assert(KV_SCENARIO_EDIT_DOCUMENT_VERSION == 2u,
                  "Scenario edit document contract version");
    TempFixture fixture(true);
    check(kv_api_version() == KV_MAPLOADER_API_VERSION, "API version");
#if defined(_WIN32)
    HMODULE module = GetModuleHandleW(L"maploader.dll");
    check(module != nullptr, "maploader module handle");
    if (module) {
        check(GetProcAddress(module, "kv_load_map") == nullptr,
              "obsolete kv_load_map export removed");
        check(GetProcAddress(module, "kv_load_map_ex") != nullptr,
              "kv_load_map_ex export present");
    }
#endif
    MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
    check(handle.value != nullptr, "preview load");
    if (!handle.value) return failures;

    KvMapSnapshot first{};
    KvMapSnapshot cached{};
    check(!kv_get_map_snapshot(nullptr, KV_MAP_SNAPSHOT_VERSION, &first, sizeof(first)),
          "null handle rejected");
    check(!kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION, nullptr, sizeof(first)),
          "null output rejected");
    check(!kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION + 1,
                               &first, sizeof(first)),
          "wrong version rejected");
    check(!kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION - 1,
                               &first, sizeof(first)),
          "previous map snapshot ABI rejected");
    check(!kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                               &first, sizeof(first) - 1),
          "short output rejected");
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &first, sizeof(first)) != 0,
          "first map snapshot");
    validate_map(first, false);
    check(first.other_track_change_count == 2,
          "one logical other-track row per source statement");
    if (first.other_track_change_count == 2) {
        check(map_string(first, first.other_track_changes[0].method) ==
                  "Track.Position" &&
              first.other_track_changes[0].parameters.count == 2,
              "other-track Position typed row");
    }
    check(first.draw_distance_count == 1, "draw-distance fixture row present");
    check(first.pretrain_count == 2, "PreTrain snapshot has both official forms");
    if (first.pretrain_count == 2) {
        check(first.pretrains[0].pass_time.kind == KV_VALUE_STRING &&
                  map_string(first, first.pretrains[0].pass_time.string_value) == "13:00:00" &&
                  first.pretrains[1].pass_time.kind == KV_VALUE_NUMBER &&
                  first.pretrains[1].pass_time.number_value == 46800.25,
              "PreTrain snapshot preserves clock and numeric value types");
    }
    check(first.legacy_fog_count == 1, "legacy fog fixture row present");
    if (first.legacy_fog_count == 1) {
        const KvLegacyFogRow& legacy_fog = first.legacy_fogs[0];
        check(legacy_fog.distance == 0.0, "legacy fog distance");
        check(legacy_fog.start == 50.0 && legacy_fog.end == 600.0, "legacy fog start/end");
        check(legacy_fog.red == 128.0 && legacy_fog.green == 128.0 &&
                  legacy_fog.blue == 128.0,
              "legacy fog rgb");
    }
    check(first.variable_assignment_count == 1, "variable-assignment fixture row present");
    check(first.resource_list_load_count == 3, "resource-list Load fixture rows present");
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &cached, sizeof(cached)) != 0,
          "cached map snapshot");
    check(first.content_revision == cached.content_revision &&
              first.geometry_revision == cached.geometry_revision &&
              first.string_data == cached.string_data && first.values == cached.values &&
              first.other_tracks == cached.other_tracks &&
              first.own_track_geometry.data == cached.own_track_geometry.data,
          "map snapshot reused");

    KvSceneGeometrySnapshot scene{};
    check(!kv_get_scene_geometry_snapshot(handle.value, KV_SCENE_GEOMETRY_SNAPSHOT_VERSION,
                                           &scene, sizeof(scene)),
          "scene requires generation");
    check(kv_generate_scene_geometry(handle.value, 25.0, 1.0, 25.0, 1.0, 0.01) != 0,
          "scene generation");
    check(kv_get_scene_geometry_snapshot(handle.value, KV_SCENE_GEOMETRY_SNAPSHOT_VERSION,
                                         &scene, sizeof(scene)) != 0,
          "scene snapshot");
    check(scene.version == KV_SCENE_GEOMETRY_SNAPSHOT_VERSION &&
              scene.structure_size == sizeof(KvSceneGeometrySnapshot),
          "scene ABI contract");
    check(scene.content_revision == first.content_revision &&
              scene.other_track_count == first.other_track_count,
          "scene content and order count");
    check(buffer_valid(scene.own_track) &&
              pointer_count_valid(scene.other_tracks, scene.other_track_count),
          "scene buffers");
    for (std::uint64_t i = 0; i < scene.other_track_count; ++i) {
        check(buffer_valid(scene.other_tracks[i].points), "scene other-track buffer");
        check(arena_view(scene.string_data, scene.string_size, scene.other_tracks[i].key) ==
                  arena_view(first.string_data, first.string_size, first.other_tracks[i].key),
              "scene track order");
    }
    KvSceneGeometrySnapshot scene_cached{};
    check(kv_get_scene_geometry_snapshot(handle.value, KV_SCENE_GEOMETRY_SNAPSHOT_VERSION,
                                         &scene_cached, sizeof(scene_cached)) != 0,
          "cached scene snapshot");
    check(scene.scene_revision == scene_cached.scene_revision &&
              scene.string_data == scene_cached.string_data &&
              scene.other_tracks == scene_cached.other_tracks &&
              scene.own_track.data == scene_cached.own_track.data,
          "scene snapshot reused");
    check(kv_generate_scene_geometry(handle.value, 25.0, 1.0, 25.0, 1.0, 0.01) != 0,
          "same-parameter scene cache hit");
    KvSceneGeometrySnapshot scene_parameter_cached{};
    check(kv_get_scene_geometry_snapshot(handle.value, KV_SCENE_GEOMETRY_SNAPSHOT_VERSION,
                                         &scene_parameter_cached, sizeof(scene_parameter_cached)) != 0 &&
              scene.scene_revision == scene_parameter_cached.scene_revision &&
              scene.string_data == scene_parameter_cached.string_data &&
              scene.other_tracks == scene_parameter_cached.other_tracks &&
              scene.own_track.data == scene_parameter_cached.own_track.data,
          "same-parameter scene geometry reused");
    KvMapSnapshot after_scene{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &after_scene, sizeof(after_scene)) != 0 &&
              after_scene.content_revision == first.content_revision &&
              after_scene.geometry_revision == first.geometry_revision &&
              after_scene.string_data == first.string_data,
          "scene generation preserves map snapshot");

    const std::uint64_t scene_revision = scene.scene_revision;
    check(kv_generate_scene_geometry(handle.value, 25.0, 1.0, 20.0, 1.0, 0.005) != 0,
          "scene regeneration");
    KvSceneGeometrySnapshot rebuilt_scene{};
    check(kv_get_scene_geometry_snapshot(handle.value, KV_SCENE_GEOMETRY_SNAPSHOT_VERSION,
                                         &rebuilt_scene, sizeof(rebuilt_scene)) != 0 &&
              rebuilt_scene.content_revision == first.content_revision &&
              rebuilt_scene.scene_revision > scene_revision,
          "scene-only invalidation");
    KvMapSnapshot after_scene_rebuild{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &after_scene_rebuild, sizeof(after_scene_rebuild)) != 0 &&
              after_scene_rebuild.geometry_revision == first.geometry_revision,
          "scene rebuild preserves map revision");

    check(kv_generate_geometry(handle.value, 25.0, 0, 0.0, 0.0, 0.0) != 0,
          "regular geometry regeneration");
    KvMapSnapshot regenerated{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &regenerated, sizeof(regenerated)) != 0 &&
              regenerated.content_revision == first.content_revision &&
              regenerated.geometry_revision > first.geometry_revision,
          "regular geometry invalidation");
    check(!kv_get_scene_geometry_snapshot(handle.value, KV_SCENE_GEOMETRY_SNAPSHOT_VERSION,
                                           &rebuilt_scene, sizeof(rebuilt_scene)),
          "regular geometry invalidates scene");

    KvMapSnapshot geometry_before_invalid_distribution{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &geometry_before_invalid_distribution,
                              sizeof(geometry_before_invalid_distribution)) != 0,
          "geometry baseline before invalid distribution");
    check(kv_generate_geometry(handle.value, 25.0, 1, 0.0, 10000001.0, 1.0) == 0,
          "over-limit control-point distribution rejected before allocation");
    const char* distribution_error = kv_get_last_error();
    check(distribution_error && std::string_view(distribution_error).find(
                                    "control-point distribution count exceeds supported limit") !=
                                    std::string_view::npos,
          "over-limit control-point distribution error");
    check(kv_generate_geometry(handle.value, 25.0, 1, 0.0, 100.0, 0.0) == 0,
          "zero control-point step rejected");
    check(kv_generate_geometry(handle.value, 25.0, 1, 0.0, 100.0, -1.0) == 0,
          "negative control-point step rejected");
    check(kv_generate_geometry(handle.value, 25.0, 1,
                               std::numeric_limits<double>::quiet_NaN(),
                               100.0, 1.0) == 0,
          "non-finite control-point bound rejected");
    check(kv_generate_geometry(handle.value, 25.0, 1, 1.0e16, 1.0e16 + 4.0, 1.0) == 0,
          "non-advancing floating-point step rejected");
    KvMapSnapshot geometry_after_invalid_distribution{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &geometry_after_invalid_distribution,
                              sizeof(geometry_after_invalid_distribution)) != 0 &&
              geometry_after_invalid_distribution.geometry_revision ==
                  geometry_before_invalid_distribution.geometry_revision &&
              geometry_after_invalid_distribution.own_track_geometry.data ==
                  geometry_before_invalid_distribution.own_track_geometry.data,
          "invalid control-point distribution preserves the cached geometry");

    {
        TempFixture repeater_limit_fixture;
        std::ofstream repeater_map(repeater_limit_fixture.map_path,
                                   std::ios::binary | std::ios::trunc);
        repeater_map << "BveTs Map 2.02:utf-8\n"
                     << "0;\n"
                     << "Repeater['dense'].Begin0('0',0,0,1,'missing');\n"
                     << "1000001;\n"
                     << "Repeater['dense'].End();\n";
        repeater_map.close();
        MapHandle repeater_limit_handle(kv_load_map_ex(
            repeater_limit_fixture.path_utf8().c_str(), 1000001.0, KV_LOAD_PREVIEW));
        check(repeater_limit_handle.value != nullptr, "repeater sample limit fixture loads");
        if (repeater_limit_handle.value) {
            check(kv_generate_scene_geometry(repeater_limit_handle.value, 1000001.0,
                                             1.0, 1000001.0, 1.0, 0.01) == 0,
                  "over-limit repeater scene sampling rejected before allocation");
            const char* error = kv_get_last_error();
            check(error && std::string_view(error).find(
                               "repeater scene sample count exceeds supported limit") !=
                               std::string_view::npos,
                  "over-limit repeater scene sampling error");
        }
    }

    {
        TempFixture huge_distance_fixture;
        std::ofstream huge_map(huge_distance_fixture.map_path,
                               std::ios::binary | std::ios::trunc);
        huge_map << "BveTs Map 2.02:utf-8\n"
                 << "0;\n"
                 << "1000000000000;\n";
        huge_map.close();

        MapHandle huge_distance_handle(kv_load_map_ex(
            huge_distance_fixture.path_utf8().c_str(), 1.0e12, KV_LOAD_PREVIEW));
        check(huge_distance_handle.value != nullptr, "huge-distance preview load");
        if (huge_distance_handle.value) {
            check(kv_generate_scene_geometry(huge_distance_handle.value, 1.0e12,
                                             0.25, 25.0, 1.0, 0.01) == 0,
                  "huge adaptive subdivision rejected");
            const char* error = kv_get_last_error();
            check(error && std::string_view(error).find(
                               "adaptive scene subdivision count exceeds supported range") !=
                               std::string_view::npos,
                  "huge adaptive subdivision error");
        }
    }

    {
        TempFixture huge_version_fixture;
        std::ofstream huge_version_map(
            huge_version_fixture.map_path, std::ios::binary | std::ios::trunc);
        huge_version_map << "BveTs Map " << std::string(400, '9')
                         << ":utf-8\n0;\n";
        huge_version_map.close();
        MapHandle huge_version_handle(kv_load_map_ex(
            huge_version_fixture.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
        check(huge_version_handle.value == nullptr,
              "over-range header version is rejected");
        const char* error = kv_get_last_error();
        check(error && std::string_view(error).find(
                           "Header version is invalid") != std::string_view::npos,
              "over-range header version has a deterministic error");
    }

    {
        TempFixture numeric_fixture;
        std::ofstream map(numeric_fixture.map_path, std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\n"
            << "0;\n"
            << "$finiteLeft='x'+12.75;\n"
            << "$finiteRight=12.75+'x';\n"
            << "$positiveInfinity='x'+(1/0);\n"
            << "$negativeInfinity='x'+((-1)/0);\n"
            << "$notANumber='x'+((1/0)-(1/0));\n"
            << "$largeFinite='x'+1e300;\n"
            << "$smallFinite='x'+(-1e300);\n"
            << "Track[1/0].Position(3.8,0);\n";
        map.close();

        MapHandle numeric_handle(kv_load_map_ex(
            numeric_fixture.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
        check(numeric_handle.value != nullptr, "non-finite numeric text preview load");
        if (numeric_handle.value) {
            KvMapSnapshot numeric{};
            check(kv_get_map_snapshot(numeric_handle.value, KV_MAP_SNAPSHOT_VERSION,
                                      &numeric, sizeof(numeric)) != 0,
                  "non-finite numeric text snapshot");
            auto assignment_text = [&](std::string_view name) {
                for (std::uint64_t i = 0; i < numeric.variable_assignment_count; ++i) {
                    const KvVariableAssignmentRow& row = numeric.variable_assignments[i];
                    if (map_string(numeric, row.normalized_name) == name &&
                        row.value.kind == KV_VALUE_STRING) {
                        return map_string(numeric, row.value.string_value);
                    }
                }
                return std::string{};
            };
            check(assignment_text("finiteleft") == "x12", "finite right operand truncation bytes");
            check(assignment_text("finiteright") == "12x", "finite left operand truncation bytes");
            check(assignment_text("positiveinfinity").find("inf") != std::string::npos,
                  "positive infinity uses numeric text");
            check(assignment_text("negativeinfinity").find("-inf") != std::string::npos,
                  "negative infinity uses numeric text");
            check(assignment_text("notanumber").find("nan") != std::string::npos,
                  "NaN uses numeric text");
            check(assignment_text("largefinite").find("e+300") != std::string::npos,
                  "large finite value uses numeric text");
            check(assignment_text("smallfinite").find("e+300") != std::string::npos,
                  "small finite value uses numeric text");
            check(numeric.other_track_count == 1 &&
                      map_string(numeric, numeric.other_tracks[0].key) == "1e999",
                  "non-finite numeric key uses numeric text");
        }
    }

    {
        TempFixture nan_curve_fixture;
        std::ofstream map(nan_curve_fixture.map_path, std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\n"
            << "0;\n"
            << "Curve.BeginTransition();\n"
            << "25;\n"
            << "Curve.Begin((1/0)-(1/0),0);\n"
            << "50;\n";
        map.close();
        MapHandle nan_curve_handle(kv_load_map_ex(
            nan_curve_fixture.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
        check(nan_curve_handle.value != nullptr, "NaN transition preview load");
        if (nan_curve_handle.value) {
            KvMapSnapshot nan_curve{};
            check(kv_get_map_snapshot(nan_curve_handle.value, KV_MAP_SNAPSHOT_VERSION,
                                      &nan_curve, sizeof(nan_curve)) != 0,
                  "NaN transition snapshot");
            bool propagated_nan = false;
            const std::uint64_t value_count = nan_curve.own_track_geometry.rows *
                nan_curve.own_track_geometry.cols;
            for (std::uint64_t i = 0; i < value_count; ++i) {
                propagated_nan = propagated_nan || std::isnan(nan_curve.own_track_geometry.data[i]);
            }
            check(propagated_nan, "NaN Fresnel input propagates into transition geometry");
        }
    }

    {
        TempFixture half_sine_limit_fixture;
        std::ofstream map(half_sine_limit_fixture.map_path,
                          std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\n"
            << "0;\n"
            << "Curve.SetFunction(0);\n"
            << "Curve.BeginTransition();\n"
            << "25;\n"
            << "Curve.Begin(0.0001,0);\n"
            << "50;\n";
        map.close();
        MapHandle half_sine_handle(kv_load_map_ex(
            half_sine_limit_fixture.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
        check(half_sine_handle.value == nullptr,
              "pathological half-sine transition is rejected");
        const char* error = kv_get_last_error();
        check(error && std::string_view(error).find(
                           "Half-sine transition exceeds the supported integration limit") !=
                           std::string_view::npos,
              "pathological half-sine transition reports its integration limit");
    }

    {
        TempFixture utf16_fixture;
        write_utf16_file(
            utf16_fixture.map_path,
            u"BveTs Map 2.02:utf-16le\n# \U0001F642\n0;\n", true);
        MapHandle valid_le(kv_load_map_ex(
            utf16_fixture.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
        check(valid_le.value != nullptr, "valid UTF-16LE surrogate pair loads");

        write_utf16_file(
            utf16_fixture.map_path,
            u"BveTs Map 2.02:utf-16be\n# \U0001F642\n0;\n", false);
        MapHandle valid_be(kv_load_map_ex(
            utf16_fixture.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
        check(valid_be.value != nullptr, "valid UTF-16BE surrogate pair loads");

        write_utf16_file(
            utf16_fixture.map_path,
            u"BveTs Map 2.02:utf-16le\n0;\n", true, true);
        MapHandle odd_length(kv_load_map_ex(
            utf16_fixture.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
        check(odd_length.value == nullptr, "odd-length UTF-16 input is rejected");
        const char* odd_error = kv_get_last_error();
        check(odd_error && std::string_view(odd_error).find(
                               "incomplete trailing code unit") != std::string_view::npos,
              "odd-length UTF-16 input reports its cause");

        std::u16string high = u"BveTs Map 2.02:utf-16le\n#";
        high.push_back(static_cast<char16_t>(0xd800));
        high += u"\n0;\n";
        write_utf16_file(utf16_fixture.map_path, high, true);
        MapHandle unpaired_high(kv_load_map_ex(
            utf16_fixture.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
        check(unpaired_high.value == nullptr, "unpaired UTF-16 high surrogate is rejected");

        std::u16string low = u"BveTs Map 2.02:utf-16le\n#";
        low.push_back(static_cast<char16_t>(0xdc00));
        low += u"\n0;\n";
        write_utf16_file(utf16_fixture.map_path, low, true);
        MapHandle unpaired_low(kv_load_map_ex(
            utf16_fixture.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
        check(unpaired_low.value == nullptr, "unpaired UTF-16 low surrogate is rejected");
    }

    {
        TempFixture other_track_fixture;
        std::ofstream map(other_track_fixture.map_path,
                          std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\n"
            << "0;\n"
            << "Track['alpha'].Position(null, 0, 100, 200);\n"
            << "Track[2].X.Interpolate(1, 50);\n"
            << "Track['alpha'].Y.Interpolate();\n"
            << "Track['alpha'].Gauge(1.067);\n"
            << "Track['alpha'].Cant(0.1);\n"
            << "Track['alpha'].Cant.SetGauge(1.067);\n"
            << "Track['alpha'].Cant.SetCenter(0.2);\n"
            << "Track['alpha'].Cant.SetFunction(1);\n"
            << "Track['alpha'].Cant.BeginTransition();\n"
            << "Track['alpha'].Cant.Begin(0.12);\n"
            << "Track['alpha'].Cant.End();\n"
            << "Track['alpha'].Cant.Interpolate(null);\n"
            << "Include('other-track.txt');\n";
        map.close();
        std::ofstream included(other_track_fixture.directory / "other-track.txt",
                               std::ios::binary | std::ios::trunc);
        included << "BveTs Map 2.02:utf-8\n"
                 << "10;\n"
                 << "Track['included'].Gauge(1.435);\n";
        included.close();
        MapHandle other_track_handle(kv_load_map_ex(
            other_track_fixture.path_utf8().c_str(), 25.0,
            KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
        check(other_track_handle.value != nullptr,
              "all supported other-track methods load");
        if (other_track_handle.value) {
            KvMapSnapshot typed{};
            check(kv_get_map_snapshot(other_track_handle.value,
                                      KV_MAP_SNAPSHOT_VERSION, &typed,
                                      sizeof(typed)) != 0,
                  "all supported other-track methods snapshot");
            static constexpr std::array<std::string_view, 13> k_methods = {
                "Track.Position", "Track.X.Interpolate", "Track.Y.Interpolate",
                "Track.Gauge", "Track.Cant", "Track.Cant.SetGauge",
                "Track.Cant.SetCenter", "Track.Cant.SetFunction",
                "Track.Cant.BeginTransition", "Track.Cant.Begin",
                "Track.Cant.End", "Track.Cant.Interpolate", "Track.Gauge",
            };
            static constexpr std::array<std::uint64_t, 13> k_counts = {
                4, 2, 0, 1, 1, 1, 1, 1, 0, 1, 0, 1, 1,
            };
            check(typed.other_track_change_count == k_methods.size(),
                  "all supported methods produce one logical row");
            if (typed.other_track_change_count == k_methods.size()) {
                bool rows_match = true;
                for (size_t index = 0; index < k_methods.size(); ++index) {
                    const KvOtherTrackChangeRow& row =
                        typed.other_track_changes[index];
                    rows_match = rows_match &&
                        map_string(typed, row.method) == k_methods[index] &&
                        row.parameters.count == k_counts[index] &&
                        !map_string(typed, row.metadata.edit_id).empty();
                }
                check(rows_match, "other-track methods, shapes, and edit ids");
                check(typed.other_track_changes[0].track_key.kind == KV_VALUE_STRING &&
                          typed.other_track_changes[1].track_key.kind == KV_VALUE_NUMBER,
                      "string and numeric other-track keys retain value type");
                const KvOtherTrackChangeRow& position = typed.other_track_changes[0];
                const KvOtherTrackChangeRow& interpolate =
                    typed.other_track_changes[11];
                check(typed.values[position.parameters.offset].kind == KV_VALUE_NULL &&
                          typed.values[interpolate.parameters.offset].kind == KV_VALUE_NULL,
                      "explicit null other-track parameters are retained");
                check(map_string(typed, typed.other_track_changes[12].file_path).find(
                          "other-track.txt") != std::string::npos,
                      "Include-owned other-track statement retains its source file");
            }
        }
    }

    {
        MapHandle editable_handle(kv_load_map_ex(
            fixture.path_utf8().c_str(), 25.0,
            KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
        check(editable_handle.value != nullptr, "editable array fixture load");
        if (editable_handle.value) {
            KvMapSnapshot editable{};
            check(kv_get_map_snapshot(editable_handle.value,
                                      KV_MAP_SNAPSHOT_VERSION, &editable,
                                      sizeof(editable)) != 0,
                  "editable array fixture snapshot");
            validate_map(editable, true);
            check(editable.curve_count != 0, "nonempty curve array contract");
            check(editable.gradient_count != 0, "nonempty gradient array contract");
        }
    }

    {
        TempFixture curve_parameter_fixture;
        {
            std::ofstream map(curve_parameter_fixture.map_path,
                              std::ios::binary | std::ios::trunc);
            map << "BveTs Map 2.02:utf-8\n"
                << "$gauge=1+0.067;\n"
                << "0;\n"
                << "cUrVe.SeTgAuGe($gauge);\n"
                << "10;\n"
                << "Curve.SetCenter(0.125*2);\n"
                << "20;\n"
                << "CURVE.SETFUNCTION(1-1);\n"
                << "30;\n"
                << "Curve.Gauge(1.435);\n";
        }
        MapHandle curve_parameter_handle(kv_load_map_ex(
            curve_parameter_fixture.path_utf8().c_str(), 25.0,
            KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
        KvMapSnapshot snapshot{};
        check(curve_parameter_handle.value && kv_get_map_snapshot(
                  curve_parameter_handle.value, KV_MAP_SNAPSHOT_VERSION, &snapshot,
                  sizeof(snapshot)) != 0,
              "Curve parameter syntax loads into the typed snapshot");
        const std::array<const char*, 4> methods = {
            "Curve.SetGauge", "Curve.SetCenter", "Curve.SetFunction", "Curve.Gauge"};
        const std::array<double, 4> distances = {0.0, 10.0, 20.0, 30.0};
        const std::array<double, 4> values = {1.067, 0.25, 0.0, 1.435};
        bool rows_ok = snapshot.curve_count == methods.size();
        std::vector<std::string> edit_ids;
        for (size_t index = 0; rows_ok && index < methods.size(); ++index) {
            const KvCurveRow& row = snapshot.curves[index];
            const std::string edit_id = map_string(snapshot, row.metadata.edit_id);
            rows_ok = map_string(snapshot, row.method) == methods[index] &&
                nearly_equal(row.distance, distances[index]) &&
                row.argument_count == 1 && row.radius.kind == KV_VALUE_NUMBER &&
                nearly_equal(row.radius.number_value, values[index]) &&
                map_string(snapshot, row.file_path) ==
                    curve_parameter_fixture.path_utf8() &&
                !edit_id.empty() && (index == 0 ||
                    snapshot.curves[index - 1].order < row.order);
            edit_ids.push_back(edit_id);
        }
        check(rows_ok, "Curve parameter rows retain method, value, source, order, and edit id");
        MapHandle reload(kv_load_map_ex(
            curve_parameter_fixture.path_utf8().c_str(), 25.0,
            KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
        KvMapSnapshot reloaded{};
        bool stable_ids = reload.value && kv_get_map_snapshot(
            reload.value, KV_MAP_SNAPSHOT_VERSION, &reloaded,
            sizeof(reloaded)) != 0 && reloaded.curve_count == edit_ids.size();
        for (size_t index = 0; stable_ids && index < edit_ids.size(); ++index) {
            stable_ids = map_string(reloaded,
                reloaded.curves[index].metadata.edit_id) == edit_ids[index];
        }
        check(stable_ids, "Curve parameter edit ids are stable across reload");
    }

    for (const std::string& statement : {
             std::string("Curve.SetFunction(2);"),
             std::string("Curve.SetFunction();"),
             std::string("Curve.SetFunction('linear');")}) {
        TempFixture invalid_curve_parameter;
        {
            std::ofstream map(invalid_curve_parameter.map_path,
                              std::ios::binary | std::ios::trunc);
            map << "BveTs Map 2.02:utf-8\n0;\n" << statement << "\n";
        }
        MapHandle invalid(kv_load_map_ex(
            invalid_curve_parameter.path_utf8().c_str(), 25.0,
            KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
        check(invalid.value == nullptr,
              "invalid Curve.SetFunction syntax is rejected deterministically");
    }

    {
        TempFixture recovery;
        std::ofstream(recovery.map_path, std::ios::binary)
            << "BveTs Map 2.02\n'bad distance'; Structure.Load(''); Structure.Load('structures.csv');\n"
               "'bad distance'; Track['t'].Position(2, 0);\n"
               "Track['t'].Cant.SetFunction(0.5); Track['t'].Cant.SetFunction(0);\n"
               "Track['t'].Cant.SetFunction(2); Track['t'].Cant.SetFunction(1);\n";
        MapHandle recovered(kv_load_map_ex(recovery.path_utf8().c_str(), 25.0,
                                           KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
        KvMapSnapshot snapshot{};
        check(recovered.value && kv_get_map_snapshot(recovered.value, KV_MAP_SNAPSHOT_VERSION,
                                                     &snapshot, sizeof(snapshot)) &&
                  snapshot.resource_list_load_count == 1 && snapshot.other_track_change_count == 3,
              "invalid Load and cant IDs leave following statements intact");
        for (const char* header : {"BveTs Map 2.02:invalid", "BveTs Map 2.02: utf8",
                                   "BveTs Map 2.02 :utf8",
                                   "\xef\xbb\xbf" "BveTs Map 2.02:sjis"}) {
            std::ofstream(recovery.map_path, std::ios::binary) << header << "\n0;\n";
            MapHandle invalid(kv_load_map_ex(recovery.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
            check(!invalid.value, "invalid or BOM-incompatible encoding rejected");
        }
    }

    scenario_route_contract();
    std::cout << "typed snapshot contract " << (failures ? "FAIL" : "PASS") << '\n';
    return failures;
}

int scenario_route_contract() {
#if defined(_WIN32)
    HMODULE module = GetModuleHandleW(L"maploader.dll");
    check(module != nullptr, "scenario module handle");
    if (module) {
        check(GetProcAddress(module, "kv_probe_file_kind") != nullptr,
              "kv_probe_file_kind export present");
        check(GetProcAddress(module, "kv_resolve_scenario_routes") != nullptr,
              "kv_resolve_scenario_routes export present");
        check(GetProcAddress(module, "kv_free_scenario_candidates") != nullptr,
              "kv_free_scenario_candidates export present");
        check(GetProcAddress(module, "kv_load_scenario_snapshot") != nullptr,
              "kv_load_scenario_snapshot export present");
        check(GetProcAddress(module, "kv_free_scenario_snapshot") != nullptr,
              "kv_free_scenario_snapshot export present");
        check(GetProcAddress(module, "kv_save_scenario_document") != nullptr,
              "kv_save_scenario_document export present");
    }
#endif

    const std::filesystem::path directory = std::filesystem::temp_directory_path() /
        ("komapedit-scenario-contract-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    struct Cleanup {
        const std::filesystem::path& dir;
        ~Cleanup() {
            std::error_code ec;
            std::filesystem::remove_all(dir, ec);
        }
    } cleanup{directory};

    auto write_bytes = [&](const std::filesystem::path& path,
                           const std::string& bytes) {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        check(static_cast<bool>(file), "scenario fixture open");
        file << bytes;
    };
    auto scenario_path_string = [&](const char* name) {
        return (directory / name).u8string();
    };
    auto resolve = [&](const std::filesystem::path& path) {
        uint64_t count = 0;
        const KvScenarioRouteCandidate* candidates =
            kv_resolve_scenario_routes(path.u8string().c_str(), &count);
        return std::pair<const KvScenarioRouteCandidate*, uint64_t>(candidates,
                                                                    count);
    };
    auto load_snapshot = [&](const std::filesystem::path& path) {
        return kv_load_scenario_snapshot(path.u8string().c_str(),
                                         KV_SCENARIO_SNAPSHOT_VERSION);
    };
    auto save_vehicle_draft = [&](const std::filesystem::path& path,
                                  const KvScenarioSnapshot& baseline,
                                  const std::vector<KvScenarioEditPathRow>& vehicles,
                                  const std::string& title) {
        const auto view = [&](KvStringRef ref) {
            return KvUtf8View{baseline.string_data + ref.offset, ref.length};
        };
        std::vector<KvScenarioEditPathRow> routes;
        for (uint64_t i = 0; i < baseline.route_count; ++i) {
            const auto& row = baseline.routes[i];
            routes.push_back({view(row.path), row.weight, row.has_explicit_weight, 0u});
        }
        KvScenarioEditDocument edit{};
        edit.version = KV_SCENARIO_EDIT_DOCUMENT_VERSION;
        edit.structure_size = sizeof(edit);
        edit.expected_source_hash = view(baseline.source_hash);
        edit.title = utf8_view(title);
        edit.routes = routes.data();
        edit.route_count = routes.size();
        edit.route_title = view(baseline.route_title);
        edit.vehicles = vehicles.data();
        edit.vehicle_count = vehicles.size();
        edit.vehicle_title = view(baseline.vehicle_title);
        edit.author = view(baseline.author);
        edit.image = view(baseline.image);
        edit.comment = view(baseline.comment);
        return kv_save_scenario_document(path.u8string().c_str(), &edit);
    };

    std::filesystem::create_directories(directory / "maps");
    write_bytes(directory / "maps" / "map-a.txt", "BveTs Map 2.02:utf-8\n0;\n");
    write_bytes(directory / "maps" / "map-b.txt", "BveTs Map 2.02:utf-8\n0;\n");

    check(kv_probe_file_kind(
              (directory / "maps" / "map-a.txt").u8string().c_str()) ==
              KV_FILE_KIND_MAP,
          "probe identifies map header");
    write_bytes(directory / "plain.txt", "hello world\n");
    check(kv_probe_file_kind(scenario_path_string("plain.txt").c_str()) ==
              KV_FILE_KIND_UNKNOWN,
          "probe rejects plain text");

    for (const bool little_endian : {true, false}) {
        for (const bool scenario : {false, true}) {
            const std::string name = std::string("probe-boundary-") +
                (little_endian ? "le-" : "be-") +
                (scenario ? "scenario.txt" : "map.txt");
            const std::filesystem::path path = directory / name;
            std::u16string text = scenario
                ? u"BveTs Scenario 2.00" : u"BveTs Map 2.02";
            text += little_endian ? u":utf-16le\r\n" : u":utf-16be\r\n";
            text += scenario
                ? u"Route = maps\\map-a.txt\r\nVehicle = train.txt\r\nTitle = "
                : u"0;\r\n# ";
            // With the BOM, the high surrogate occupies bytes 1022-1023.
            text.resize(510, u'x');
            text += u"\U0001F682\r\n";
            write_utf16_file(path, text, little_endian);
            check(kv_probe_file_kind(path.u8string().c_str()) ==
                      (scenario ? KV_FILE_KIND_SCENARIO : KV_FILE_KIND_MAP),
                  (name + " probe ignores the truncated body surrogate").c_str());
            if (scenario) {
                const KvScenarioSnapshot* snapshot = load_snapshot(path);
                check(snapshot && scenario_string(*snapshot, snapshot->title).find(
                          "\xF0\x9F\x9A\x82") != std::string::npos,
                      (name + " full decode retains the surrogate pair").c_str());
                kv_free_scenario_snapshot(snapshot);
            } else {
                MapHandle handle(kv_load_map_ex(path.u8string().c_str(), 25.0, 0));
                check(handle.value != nullptr,
                      (name + " full map decode succeeds").c_str());
            }
        }
    }

    // Official single-candidate form with comments, an unrelated key, CRLF
    // endings, and a trailing comment after the value.
    write_bytes(directory / "utf8.txt",
                "BveTs Scenario 2.00:utf-8\r\n"
                "; leading comment\r\n"
                "Title = Scenario Contract\r\n"
                "# hash comment\r\n"
                "Route = maps\\map-a.txt ; trailing comment\r\n"
                "Vehicle = train.txt\r\n");
    check(kv_probe_file_kind(scenario_path_string("utf8.txt").c_str()) ==
              KV_FILE_KIND_SCENARIO,
          "probe identifies scenario header");
    {
        auto [candidates, count] = resolve(directory / "utf8.txt");
        check(candidates != nullptr && count == 1,
              "utf-8 single candidate resolves");
        if (candidates && count == 1) {
            check(std::string(candidates[0].route_text) == "maps\\map-a.txt",
                  "route text preserved verbatim");
            check(std::string_view(candidates[0].resolved_path).find(
                      "maps\\map-a.txt") != std::string_view::npos,
                  "resolved path targets the route file");
        }
        kv_free_scenario_candidates(candidates);
    }
    kv_free_scenario_candidates(nullptr);

    // The full snapshot preserves every official field, source-relative
    // paths, source order, explicit weights, and implicit default weights.
    write_bytes(directory / "preview.txt",
                "BveTs Scenario 2.00:utf-8\n"
                "Title = Scenario Preview\n"
                "Route = maps\\missing.txt * 2.5 | maps\\map-a.txt\n"
                "RouteTitle = Preview Route\n"
                "Vehicle = trains\\train-a.txt * 3 | trains\\train-b.txt\n"
                "VehicleTitle = Preview Vehicle\n"
                "Author = Scenario Author\n"
                "Image = images\\cover.png\n"
                "Comment = Scenario Comment\n");
    {
        const KvScenarioSnapshot* snapshot = load_snapshot(directory / "preview.txt");
        check(snapshot != nullptr, "scenario snapshot loads without existing Route target");
        if (snapshot) {
            check(snapshot->version == KV_SCENARIO_SNAPSHOT_VERSION &&
                      snapshot->structure_size == sizeof(KvScenarioSnapshot),
                  "scenario snapshot version and size");
            check(scenario_string(*snapshot, snapshot->title) == "Scenario Preview" &&
                      scenario_string(*snapshot, snapshot->route_title) == "Preview Route" &&
                      scenario_string(*snapshot, snapshot->vehicle_title) == "Preview Vehicle" &&
                      scenario_string(*snapshot, snapshot->author) == "Scenario Author" &&
                      scenario_string(*snapshot, snapshot->image) == "images\\cover.png" &&
                      scenario_string(*snapshot, snapshot->comment) == "Scenario Comment",
                  "scenario snapshot stores scalar official fields");
            check(snapshot->route_count == 2 && snapshot->routes &&
                      scenario_string(*snapshot, snapshot->routes[0].path) == "maps\\missing.txt" &&
                      nearly_equal(snapshot->routes[0].weight, 2.5) &&
                      snapshot->routes[0].has_explicit_weight != 0 &&
                      scenario_string(*snapshot, snapshot->routes[1].path) == "maps\\map-a.txt" &&
                      nearly_equal(snapshot->routes[1].weight, 1.0) &&
                      snapshot->routes[1].has_explicit_weight == 0,
                  "scenario snapshot keeps Route relative paths and weights");
            check(snapshot->vehicle_count == 2 && snapshot->vehicles &&
                      scenario_string(*snapshot, snapshot->vehicles[0].path) == "trains\\train-a.txt" &&
                      nearly_equal(snapshot->vehicles[0].weight, 3.0) &&
                      snapshot->vehicles[0].has_explicit_weight != 0 &&
                      scenario_string(*snapshot, snapshot->vehicles[1].path) == "trains\\train-b.txt" &&
                      nearly_equal(snapshot->vehicles[1].weight, 1.0) &&
                      snapshot->vehicles[1].has_explicit_weight == 0,
                  "scenario snapshot keeps Vehicle relative paths and weights");
        }
        kv_free_scenario_snapshot(snapshot);
    }
    kv_free_scenario_snapshot(nullptr);
    {
        auto [candidates, count] = resolve(directory / "preview.txt");
        check(candidates == nullptr && count == 0,
              "route resolver still rejects nonexistent Route target");
        kv_free_scenario_candidates(candidates);
    }

    // Omitted encoding defaults to UTF-8; weighted multi-candidate syntax.
    write_bytes(directory / "multi.txt",
                "BveTs Scenario 2.00\n"
                "Route = maps\\map-b.txt * 2.5 | maps\\map-a.txt\n");
    {
        auto [candidates, count] = resolve(directory / "multi.txt");
        check(candidates != nullptr && count == 2,
              "weighted candidates resolve in source order");
        if (candidates && count == 2) {
            check(std::string(candidates[0].route_text) == "maps\\map-b.txt" &&
                      std::string(candidates[1].route_text) == "maps\\map-a.txt",
                  "candidate texts preserved in order");
        }
        kv_free_scenario_candidates(candidates);
    }

    // Duplicate Route entries: the last one wins.
    write_bytes(directory / "duplicate.txt",
                "BveTs Scenario 2.00\n"
                "Route = maps\\map-a.txt\n"
                "Route = maps\\map-b.txt\n");
    {
        auto [candidates, count] = resolve(directory / "duplicate.txt");
        check(candidates != nullptr && count == 1 &&
                  std::string(candidates[0].route_text) == "maps\\map-b.txt",
              "duplicate Route keeps the last entry");
        kv_free_scenario_candidates(candidates);
    }

    // A missing Vehicle entry keeps the rest of the document parseable and
    // does not block the normal map load pipeline for the valid Route.
    write_bytes(directory / "vehicle-missing.txt",
                "BveTs Scenario 2.00\n"
                "Route = maps\\map-a.txt\n");
    {
        const KvScenarioSnapshot* snapshot =
            load_snapshot(directory / "vehicle-missing.txt");
        check(snapshot != nullptr && snapshot->route_count == 1 &&
                  snapshot->vehicle_count == 0 &&
                  (snapshot->present_fields & KV_SCENARIO_FIELD_VEHICLE) == 0,
              "scenario snapshot loads without a Vehicle entry");
        kv_free_scenario_snapshot(snapshot);
        auto [candidates, count] = resolve(directory / "vehicle-missing.txt");
        check(candidates != nullptr && count == 1,
              "missing Vehicle still resolves the valid Route");
        if (candidates && count == 1) {
            MapHandle handle(kv_load_map_ex(
                candidates[0].resolved_path, 25.0, KV_LOAD_PREVIEW));
            check(handle.value != nullptr,
                  "missing Vehicle does not block the map load");
        }
        kv_free_scenario_candidates(candidates);
    }

    for (const std::string value : {"", "   \t", " ; keep comment", " # keep comment"}) {
        const auto path = directory / "vehicle-empty.txt";
        write_bytes(path, "BveTs Scenario 2.00\nRoute = maps\\map-a.txt\nVehicle =" + value + "\n");
        {
            std::lock_guard<std::mutex> lock(diagnostic_log_mutex);
            diagnostic_logs.clear();
        }
        kv_set_log_callback(diagnostic_log_callback);
        const KvScenarioSnapshot* snapshot = load_snapshot(path);
        check(snapshot && snapshot->vehicle_count == 0 &&
                  (snapshot->present_fields & KV_SCENARIO_FIELD_VEHICLE) != 0,
              "empty Vehicle retains its presence bit with zero candidates");
        kv_free_scenario_snapshot(snapshot);
        auto [candidates, count] = resolve(path);
        check(candidates && count == 1, "empty Vehicle resolves the valid Route");
        if (candidates && count == 1) {
            MapHandle handle(kv_load_map_ex(candidates[0].resolved_path, 25.0, KV_LOAD_PREVIEW));
            check(handle.value != nullptr, "empty Vehicle permits map loading");
        }
        kv_free_scenario_candidates(candidates);
        kv_set_log_callback(nullptr);
        {
            std::lock_guard<std::mutex> lock(diagnostic_log_mutex);
            check(std::any_of(diagnostic_logs.begin(), diagnostic_logs.end(), [](const auto& log) {
                return log.find("[WARN]") != std::string::npos &&
                       log.find("empty Vehicle") != std::string::npos;
            }), "empty Vehicle emits a warning");
            check(std::none_of(diagnostic_logs.begin(), diagnostic_logs.end(), [](const auto& log) {
                return log.find("[ERROR]") != std::string::npos;
            }), "empty Vehicle loading diagnostics stay at warning severity");
            diagnostic_logs.clear();
        }
    }

    // A Vehicle entry whose target does not exist is preview-only data; it
    // must not block the map load either, and the snapshot keeps the path.
    write_bytes(directory / "vehicle-missing-target.txt",
                "BveTs Scenario 2.00\n"
                "Route = maps\\map-a.txt\n"
                "Vehicle = trains\\missing-train.txt\n");
    {
        const KvScenarioSnapshot* snapshot =
            load_snapshot(directory / "vehicle-missing-target.txt");
        check(snapshot != nullptr && snapshot->vehicle_count == 1 &&
                  scenario_string(*snapshot, snapshot->vehicles[0].path) ==
                      "trains\\missing-train.txt",
              "scenario snapshot keeps a Vehicle path with a missing target");
        kv_free_scenario_snapshot(snapshot);
        auto [candidates, count] =
            resolve(directory / "vehicle-missing-target.txt");
        check(candidates != nullptr && count == 1,
              "unusable Vehicle target still resolves the valid Route");
        if (candidates && count == 1) {
            MapHandle handle(kv_load_map_ex(
                candidates[0].resolved_path, 25.0, KV_LOAD_PREVIEW));
            check(handle.value != nullptr,
                  "unusable Vehicle target does not block the map load");
        }
        kv_free_scenario_candidates(candidates);
    }

    // A Route target that exists but is not a valid BVE Map fails at the
    // map-load stage with a deterministic diagnostic while the scenario
    // document itself stays parseable for the read-only preview.
    write_bytes(directory / "route-not-map.txt",
                "BveTs Scenario 2.00\n"
                "Route = plain.txt\n");
    {
        const KvScenarioSnapshot* snapshot =
            load_snapshot(directory / "route-not-map.txt");
        check(snapshot != nullptr && snapshot->route_count == 1,
              "scenario snapshot loads with a non-Map Route target");
        kv_free_scenario_snapshot(snapshot);
        auto [candidates, count] = resolve(directory / "route-not-map.txt");
        check(candidates != nullptr && count == 1,
              "resolver accepts an existing non-Map Route target");
        if (candidates && count == 1) {
            MapHandle handle(kv_load_map_ex(
                candidates[0].resolved_path, 25.0, KV_LOAD_PREVIEW));
            check(handle.value == nullptr,
                  "map load rejects a non-Map Route target");
            const char* error = kv_get_last_error();
            check(error && std::string_view(error).find("Invalid file header") !=
                               std::string_view::npos,
                  "non-Map Route target diagnostic");
        }
        kv_free_scenario_candidates(candidates);
    }

    // The shift_jis declaration must decode CP932 bytes for the Japanese directory
    // name and resolve the relative Route path from the Scenario directory.
    const std::wstring japanese_dir_name = L"\x5730\x56f3";
    std::filesystem::create_directories(directory / japanese_dir_name);
    write_bytes(directory / japanese_dir_name / "map.txt",
                "BveTs Map 2.02:utf-8\n0;\n");
    std::filesystem::create_directories(directory / "timetables");
    write_bytes(directory / "timetables" / "cp932.txt",
                std::string("BveTs Scenario 2.00:shift_jis\nRoute = ..\\") +
                    "\x92\x6e\x90\x7d" + "\\map.txt\n");
    {
        auto [candidates, count] = resolve(directory / "timetables" / "cp932.txt");
        check(candidates != nullptr && count == 1,
              "shift_jis route decodes and resolves");
        if (candidates && count == 1) {
            check(std::string(candidates[0].route_text) ==
                      (std::string("..\\") + "\xe5\x9c\xb0\xe5\x9b\xb3" +
                       "\\map.txt"),
                  "shift_jis route text decodes to UTF-8");
        }
        kv_free_scenario_candidates(candidates);
    }

    // Negative cases expose deterministic diagnostics.
    auto expect_failure = [&](const char* name, const std::string& body,
                              const char* message_part, const char* label) {
        write_bytes(directory / name, body);
        auto [candidates, count] = resolve(directory / name);
        check(candidates == nullptr, label);
        if (!candidates) {
            const char* error = kv_get_last_error();
            check(error && std::string_view(error).find(message_part) !=
                               std::string_view::npos,
                  (std::string(label) + " diagnostic").c_str());
        }
    };
    write_bytes(directory / "noroute.txt",
                "BveTs Scenario 2.00\nTitle = No Route Here\n");
    {
        const KvScenarioSnapshot* snapshot = load_snapshot(directory / "noroute.txt");
        check(snapshot != nullptr && snapshot->route_count == 0 &&
                  scenario_string(*snapshot, snapshot->title) == "No Route Here",
              "scenario snapshot permits a missing Route");
        kv_free_scenario_snapshot(snapshot);
    }
    expect_failure("noroute.txt",
                   "BveTs Scenario 2.00\nTitle = No Route Here\n",
                   "no Route entry", "missing Route rejected");
    expect_failure("emptyroute.txt",
                   "BveTs Scenario 2.00\nRoute =    \n",
                   "Route entry is empty", "empty Route rejected");
    expect_failure("badweight.txt",
                   "BveTs Scenario 2.00\nRoute = maps\\map-a.txt * abc\n",
                   "weight", "invalid weight rejected");
    expect_failure("zeroweight.txt",
                   "BveTs Scenario 2.00\nRoute = maps\\map-a.txt * 0\n",
                   "weight", "non-positive weight rejected");
    expect_failure("missingtarget.txt",
                   "BveTs Scenario 2.00\nRoute = maps\\missing.txt\n",
                   "does not exist", "missing target rejected");
    expect_failure("wrongheader.txt",
                   "BveTs Map 2.02:utf-8\n0;\n",
                   "Invalid file header", "map header rejected by resolver");
    expect_failure("vehicle-empty-term.txt",
                   "BveTs Scenario 2.00\nRoute = maps\\map-a.txt\nVehicle = train.txt |\n",
                   "empty candidate", "empty Vehicle term rejected");
    expect_failure("vehicle-weight-without-path.txt",
                   "BveTs Scenario 2.00\nRoute = maps\\map-a.txt\nVehicle = * 1\n",
                   "empty candidate", "Vehicle weight requires a path");
    expect_failure("vehicle-zero-weight.txt",
                   "BveTs Scenario 2.00\nRoute = maps\\map-a.txt\nVehicle = train.txt * 0\n",
                   "weight", "non-positive Vehicle weight rejected");

    // Scenario source-backed editing writes only the requested draft, keeps
    // duplicate/unknown/comment rows intact, and returns a fresh v2 snapshot.
    write_bytes(directory / "editable.txt",
                "BveTs Scenario 2.00:utf-8\r\n"
                "; keep this comment\r\n"
                "Unknown = untouched\r\n"
                "Title = old title\r\n"
                "Route = maps\\map-a.txt * 2 | maps\\map-b.txt\r\n"
                "Route = maps\\map-a.txt * 2 | maps\\map-b.txt\r\n"
                "Vehicle = train-a.txt | train-b.txt * 3\r\n"
                "Comment = old comment\r\n");
    {
        const std::filesystem::path path = directory / "editable.txt";
        const KvScenarioSnapshot* baseline = load_snapshot(path);
        check(baseline != nullptr && baseline->source_hash.length != 0 &&
                  (baseline->present_fields & (1u << 0)) != 0 &&
                  (baseline->present_fields & (1u << 1)) != 0,
              "scenario snapshot exposes source hash and field presence");
        if (baseline) {
            std::string title = "new title";
            std::string route0 = "maps\\map-a.txt";
            std::string route1 = "maps\\map-b.txt";
            std::string vehicle0 = "train-a.txt";
            std::string vehicle1 = "train-c.txt";
            std::string route_title;
            std::string vehicle_title;
            std::string author;
            std::string image;
            std::string comment = "new comment";
            std::string hash = scenario_string(*baseline, baseline->source_hash);
            std::vector<KvScenarioEditPathRow> routes{
                {utf8_view(route0), 4.0, 1u, 0u},
                {utf8_view(route1), 1.0, 0u, 0u}};
            std::vector<KvScenarioEditPathRow> vehicles{
                {utf8_view(vehicle0), 1.0, 0u, 0u},
                {utf8_view(vehicle1), 2.0, 1u, 0u}};
            KvScenarioEditDocument edit{};
            edit.version = KV_SCENARIO_EDIT_DOCUMENT_VERSION;
            edit.structure_size = sizeof(edit);
            edit.expected_source_hash = utf8_view(hash);
            edit.title = utf8_view(title);
            edit.routes = routes.data();
            edit.route_count = routes.size();
            edit.route_title = utf8_view(route_title);
            edit.vehicles = vehicles.data();
            edit.vehicle_count = vehicles.size();
            edit.vehicle_title = utf8_view(vehicle_title);
            edit.author = utf8_view(author);
            edit.image = utf8_view(image);
            edit.comment = utf8_view(comment);
            const KvScenarioSnapshot* saved = kv_save_scenario_document(
                path.u8string().c_str(), &edit);
            check(saved != nullptr, "scenario draft save succeeds");
            if (saved) {
                check(scenario_string(*saved, saved->title) == title &&
                          saved->route_count == 2 &&
                          scenario_string(*saved, saved->routes[0].path) == route0 &&
                          nearly_equal(saved->routes[0].weight, 4.0) &&
                          saved->routes[0].has_explicit_weight != 0 &&
                          scenario_string(*saved, saved->vehicles[1].path) == vehicle1 &&
                          nearly_equal(saved->vehicles[1].weight, 2.0) &&
                          saved->vehicles[1].has_explicit_weight != 0,
                      "saved scenario snapshot matches draft");
                kv_free_scenario_snapshot(saved);
            }
            std::ifstream verify(path, std::ios::binary);
            std::string verify_text((std::istreambuf_iterator<char>(verify)), {});
            check(verify_text.find("Unknown = untouched") != std::string::npos &&
                      verify_text.find("; keep this comment") != std::string::npos &&
                      verify_text.find("Route = maps\\map-a.txt * 4") != std::string::npos,
                  "scenario save preserves unknown rows/comments and updates candidates");
            kv_free_scenario_snapshot(baseline);
        }
    }
    // Candidate insertion, reordering, and deletion use the same typed save
    // document. Count changes rewrite only the effective variable-length field
    // while retaining the surrounding Scenario source structure.
    {
        const std::filesystem::path path = directory / "editable.txt";
        const KvScenarioSnapshot* baseline = load_snapshot(path);
        if (baseline) {
            struct CandidateSpec {
                const std::string* path = nullptr;
                double weight = 1.0;
                bool explicit_weight = false;
            };
            std::string hash = scenario_string(*baseline, baseline->source_hash);
            std::string title = scenario_string(*baseline, baseline->title);
            std::string route_title = scenario_string(*baseline, baseline->route_title);
            std::string vehicle_title = scenario_string(*baseline, baseline->vehicle_title);
            std::string author = scenario_string(*baseline, baseline->author);
            std::string image = scenario_string(*baseline, baseline->image);
            std::string comment = scenario_string(*baseline, baseline->comment);
            std::string route0 = "maps\\map-a.txt";
            std::string route1 = "maps\\map-b.txt";
            std::string route_added = "maps\\map-c.txt";
            std::string vehicle0 = "train-a.txt";
            std::string vehicle1 = "train-c.txt";
            std::string vehicle_added = "train-d.txt";

            const auto save_draft = [&](const std::string& expected_hash,
                                        const std::vector<CandidateSpec>& route_specs,
                                        const std::vector<CandidateSpec>& vehicle_specs) {
                std::vector<KvScenarioEditPathRow> routes;
                routes.reserve(route_specs.size());
                for (const CandidateSpec& spec : route_specs) {
                    routes.push_back({utf8_view(*spec.path), spec.weight,
                                      spec.explicit_weight ? 1u : 0u, 0u});
                }
                std::vector<KvScenarioEditPathRow> vehicles;
                vehicles.reserve(vehicle_specs.size());
                for (const CandidateSpec& spec : vehicle_specs) {
                    vehicles.push_back({utf8_view(*spec.path), spec.weight,
                                        spec.explicit_weight ? 1u : 0u, 0u});
                }
                KvScenarioEditDocument edit{};
                edit.version = KV_SCENARIO_EDIT_DOCUMENT_VERSION;
                edit.structure_size = sizeof(edit);
                edit.expected_source_hash = utf8_view(expected_hash);
                edit.title = utf8_view(title);
                edit.routes = routes.empty() ? nullptr : routes.data();
                edit.route_count = routes.size();
                edit.route_title = utf8_view(route_title);
                edit.vehicles = vehicles.empty() ? nullptr : vehicles.data();
                edit.vehicle_count = vehicles.size();
                edit.vehicle_title = utf8_view(vehicle_title);
                edit.author = utf8_view(author);
                edit.image = utf8_view(image);
                edit.comment = utf8_view(comment);
                return kv_save_scenario_document(path.u8string().c_str(), &edit);
            };

            const std::vector<CandidateSpec> added_routes{
                {&route0, 4.0, true}, {&route1, 1.0, false},
                {&route_added, 2.5, true}};
            const std::vector<CandidateSpec> added_vehicles{
                {&vehicle0, 1.0, false}, {&vehicle1, 2.0, true},
                {&vehicle_added, 3.5, true}};
            const auto read_scenario_bytes = [](const std::filesystem::path& source) {
                std::ifstream file(source, std::ios::binary);
                return std::string((std::istreambuf_iterator<char>(file)), {});
            };
            const KvScenarioSnapshot* added =
                save_draft(hash, added_routes, added_vehicles);
            check(added != nullptr, "scenario candidate add save succeeds");
            std::string added_hash;
            if (added) {
                check(added->route_count == baseline->route_count + 1 &&
                          added->vehicle_count == baseline->vehicle_count + 1 &&
                          scenario_string(*added, added->routes[2].path) == route_added &&
                          nearly_equal(added->routes[2].weight, 2.5) &&
                          added->routes[2].has_explicit_weight != 0 &&
                          scenario_string(*added, added->vehicles[2].path) == vehicle_added &&
                          nearly_equal(added->vehicles[2].weight, 3.5) &&
                          added->vehicles[2].has_explicit_weight != 0,
                      "scenario candidate add preserves order and weights");
                added_hash = scenario_string(*added, added->source_hash);
                kv_free_scenario_snapshot(added);
            }
            const std::string added_text = read_scenario_bytes(path);
            check(added_text.find("Unknown = untouched") != std::string::npos &&
                      added_text.find("; keep this comment") != std::string::npos &&
                      added_text.find("maps\\map-c.txt * 2.5") != std::string::npos,
                  "scenario candidate add preserves surrounding source");

            const std::vector<CandidateSpec> reordered_routes{
                {&route1, 1.0, false}, {&route0, 4.0, true}};
            const std::vector<CandidateSpec> reordered_vehicles{
                {&vehicle1, 2.0, true}, {&vehicle0, 1.0, false}};
            const KvScenarioSnapshot* reordered =
                save_draft(added_hash, reordered_routes, reordered_vehicles);
            check(reordered != nullptr, "scenario candidate delete/reorder save succeeds");
            std::string reordered_hash;
            if (reordered) {
                check(reordered->route_count == baseline->route_count &&
                          reordered->vehicle_count == baseline->vehicle_count &&
                          scenario_string(*reordered, reordered->routes[0].path) == route1 &&
                          nearly_equal(reordered->routes[0].weight, 1.0) &&
                          reordered->routes[0].has_explicit_weight == 0 &&
                          scenario_string(*reordered, reordered->routes[1].path) == route0 &&
                          nearly_equal(reordered->routes[1].weight, 4.0) &&
                          reordered->routes[1].has_explicit_weight != 0 &&
                          scenario_string(*reordered, reordered->vehicles[0].path) == vehicle1 &&
                          nearly_equal(reordered->vehicles[0].weight, 2.0) &&
                          reordered->vehicles[0].has_explicit_weight != 0 &&
                          scenario_string(*reordered, reordered->vehicles[1].path) == vehicle0 &&
                          nearly_equal(reordered->vehicles[1].weight, 1.0) &&
                          reordered->vehicles[1].has_explicit_weight == 0,
                      "scenario candidate deletion and reorder preserve requested order");
                reordered_hash = scenario_string(*reordered, reordered->source_hash);
                kv_free_scenario_snapshot(reordered);
            }

            const std::vector<CandidateSpec> restored_routes{
                {&route0, 4.0, true}, {&route1, 1.0, false}};
            const std::vector<CandidateSpec> restored_vehicles{
                {&vehicle0, 1.0, false}, {&vehicle1, 2.0, true}};
            const KvScenarioSnapshot* restored =
                save_draft(reordered_hash, restored_routes, restored_vehicles);
            check(restored != nullptr, "scenario candidate order restore succeeds");
            std::string restored_hash;
            if (restored) {
                check(restored->route_count == baseline->route_count &&
                          restored->vehicle_count == baseline->vehicle_count &&
                          scenario_string(*restored, restored->routes[0].path) == route0 &&
                          nearly_equal(restored->routes[0].weight, 4.0) &&
                          restored->routes[0].has_explicit_weight != 0 &&
                          scenario_string(*restored, restored->routes[1].path) == route1 &&
                          nearly_equal(restored->routes[1].weight, 1.0) &&
                          restored->routes[1].has_explicit_weight == 0 &&
                          scenario_string(*restored, restored->vehicles[0].path) == vehicle0 &&
                          nearly_equal(restored->vehicles[0].weight, 1.0) &&
                          restored->vehicles[0].has_explicit_weight == 0 &&
                          scenario_string(*restored, restored->vehicles[1].path) == vehicle1 &&
                          nearly_equal(restored->vehicles[1].weight, 2.0) &&
                          restored->vehicles[1].has_explicit_weight != 0,
                      "scenario candidate order restore matches baseline");
                restored_hash = scenario_string(*restored, restored->source_hash);
                kv_free_scenario_snapshot(restored);
            }

            const std::string restored_text = read_scenario_bytes(path);
            const std::vector<CandidateSpec> empty_routes;
            const KvScenarioSnapshot* rejected =
                save_draft(restored_hash, empty_routes, restored_vehicles);
            check(rejected == nullptr, "scenario deletion to zero candidates rejected");
            kv_free_scenario_snapshot(rejected);
            check(read_scenario_bytes(path) == restored_text,
                  "scenario deletion to zero candidates keeps source bytes");
            kv_free_scenario_snapshot(baseline);
        }
    }

    // Missing scalar fields are inserted when the draft supplies a value.
    {
        const std::filesystem::path path = directory / "missing-scalars.txt";
        write_bytes(path,
                    "BveTs Scenario 2.00:utf-8\n"
                    "Route = maps\\map-a.txt\n"
                    "Vehicle = train.txt\n");
        const KvScenarioSnapshot* baseline = load_snapshot(path);
        check(baseline != nullptr && baseline->route_count == 1 &&
                  baseline->vehicle_count == 1 &&
                  (baseline->present_fields & KV_SCENARIO_FIELD_TITLE) == 0 &&
                  (baseline->present_fields & KV_SCENARIO_FIELD_IMAGE) == 0,
              "scenario baseline records missing scalar fields");
        if (baseline) {
            std::string hash = scenario_string(*baseline, baseline->source_hash);
            std::string title = "Inserted title";
            std::string route_title = "Inserted route";
            std::string vehicle_title = "Inserted vehicle";
            std::string author = "Inserted author";
            std::string image = "images\\inserted.png";
            std::string comment = "Inserted comment";
            std::string route = "maps\\map-a.txt";
            std::string vehicle = "train.txt";
            std::vector<KvScenarioEditPathRow> routes{
                {utf8_view(route), 1.0, 0u, 0u}};
            std::vector<KvScenarioEditPathRow> vehicles{
                {utf8_view(vehicle), 1.0, 0u, 0u}};
            KvScenarioEditDocument edit{};
            edit.version = KV_SCENARIO_EDIT_DOCUMENT_VERSION;
            edit.structure_size = sizeof(edit);
            edit.expected_source_hash = utf8_view(hash);
            edit.title = utf8_view(title);
            edit.routes = routes.data();
            edit.route_count = routes.size();
            edit.route_title = utf8_view(route_title);
            edit.vehicles = vehicles.data();
            edit.vehicle_count = vehicles.size();
            edit.vehicle_title = utf8_view(vehicle_title);
            edit.author = utf8_view(author);
            edit.image = utf8_view(image);
            edit.comment = utf8_view(comment);
            const KvScenarioSnapshot* saved = kv_save_scenario_document(
                path.u8string().c_str(), &edit);
            check(saved != nullptr, "missing scalar values save and insert");
            if (saved) {
                check(scenario_string(*saved, saved->title) == title &&
                          scenario_string(*saved, saved->route_title) == route_title &&
                          scenario_string(*saved, saved->vehicle_title) == vehicle_title &&
                          scenario_string(*saved, saved->author) == author &&
                          scenario_string(*saved, saved->image) == image &&
                          scenario_string(*saved, saved->comment) == comment &&
                          (saved->present_fields & KV_SCENARIO_FIELD_TITLE) != 0 &&
                          (saved->present_fields & KV_SCENARIO_FIELD_COMMENT) != 0,
                      "inserted scalar values round-trip in the v2 snapshot");
                kv_free_scenario_snapshot(saved);
            }
            std::ifstream verify(path, std::ios::binary);
            const std::string verify_text((std::istreambuf_iterator<char>(verify)), {});
            check(verify_text.find("Title = Inserted title") != std::string::npos &&
                      verify_text.find("Image = images\\inserted.png") != std::string::npos,
                  "missing scalar insertion uses official key spelling");
            kv_free_scenario_snapshot(baseline);
        }
    }

    // The default weight is preserved as an omitted suffix. Explicit edits
    // use the same concise 12-significant-digit representation as the GUI.
    {
        const std::filesystem::path path = directory / "weight-representation.txt";
        write_bytes(path,
                    "BveTs Scenario 2.00:utf-8\n"
                    "Route = maps\\map-a.txt | maps\\map-b.txt\n"
                    "Vehicle = train-a.txt * 1.1\n");
        const KvScenarioSnapshot* current = load_snapshot(path);
        check(current != nullptr && current->route_count == 2 &&
                  current->routes[0].has_explicit_weight == 0 &&
                  current->routes[1].has_explicit_weight == 0 &&
                  current->vehicle_count == 1 &&
                  current->vehicles[0].has_explicit_weight != 0 &&
                  nearly_equal(current->vehicles[0].weight, 1.1),
              "implicit scenario weights are identified");
        if (current) {
            const std::string route0 = "maps\\map-a.txt";
            const std::string route1 = "maps\\map-b.txt";
            const std::string vehicle = "train-a.txt";
            const auto save_weights = [&](const KvScenarioSnapshot& source,
                                          double route_weight,
                                          bool route_explicit,
                                          double vehicle_weight,
                                          bool vehicle_explicit) {
                std::string hash = scenario_string(source, source.source_hash);
                std::string title = scenario_string(source, source.title);
                std::vector<KvScenarioEditPathRow> routes{
                    {utf8_view(route0), route_weight, route_explicit ? 1u : 0u, 0u},
                    {utf8_view(route1), 1.0, 0u, 0u}};
                std::vector<KvScenarioEditPathRow> vehicles{
                    {utf8_view(vehicle), vehicle_weight,
                     vehicle_explicit ? 1u : 0u, 0u}};
                KvScenarioEditDocument edit{};
                edit.version = KV_SCENARIO_EDIT_DOCUMENT_VERSION;
                edit.structure_size = sizeof(edit);
                edit.expected_source_hash = utf8_view(hash);
                edit.title = utf8_view(title);
                edit.routes = routes.data();
                edit.route_count = routes.size();
                edit.vehicles = vehicles.data();
                edit.vehicle_count = vehicles.size();
                return kv_save_scenario_document(path.u8string().c_str(), &edit);
            };
            const auto read_source = [&]() {
                std::ifstream file(path, std::ios::binary);
                return std::string((std::istreambuf_iterator<char>(file)), {});
            };

            const KvScenarioSnapshot* unchanged =
                save_weights(*current, 1.0, false, 1.1, true);
            check(unchanged != nullptr, "unchanged implicit weights save");
            const std::string implicit_text = read_source();
            check(implicit_text.find("Route = maps\\map-a.txt | maps\\map-b.txt") !=
                      std::string::npos,
                  "unchanged implicit weights remain omitted");
            kv_free_scenario_snapshot(current);
            current = unchanged;

            if (current) {
                const KvScenarioSnapshot* decimal =
                    save_weights(*current, 0.8, true, 0.8, true);
                check(decimal != nullptr &&
                          nearly_equal(decimal->routes[0].weight, 0.8) &&
                          nearly_equal(decimal->vehicles[0].weight, 0.8),
                      "scenario decimal weights save and reparse");
                const std::string decimal_text = read_source();
                check(decimal_text.find(
                          "Route = maps\\map-a.txt * 0.8 | maps\\map-b.txt") !=
                          std::string::npos &&
                          decimal_text.find("Vehicle = train-a.txt * 0.8") !=
                          std::string::npos &&
                          decimal_text.find("0.80000000000000004") ==
                          std::string::npos,
                      "scenario decimal weights omit binary floating-point tails");
                kv_free_scenario_snapshot(current);
                current = decimal;
            }

            if (current) {
                const KvScenarioSnapshot* explicit_one =
                    save_weights(*current, 1.0, true, 0.8, true);
                check(explicit_one != nullptr, "explicit default weight save");
                const std::string explicit_text = read_source();
                check(explicit_text.find(
                          "Route = maps\\map-a.txt * 1 | maps\\map-b.txt") !=
                          std::string::npos,
                      "explicitly edited default weight is serialized");
                kv_free_scenario_snapshot(current);
                current = explicit_one;
            }

            if (current) {
                constexpr double requested_weight = 1.234567890125;
                constexpr double serialized_weight = 1.23456789012;
                const KvScenarioSnapshot* precise = save_weights(
                    *current, requested_weight, true, 0.8, true);
                check(precise != nullptr &&
                          nearly_equal(precise->routes[0].weight,
                                       serialized_weight, 1e-14) &&
                          precise->routes[0].weight != requested_weight,
                      "scenario weights normalize to 12 significant digits");
                const std::string precise_text = read_source();
                check(precise_text.find("maps\\map-a.txt * 1.23456789012") !=
                          std::string::npos,
                      "scenario 12-significant-digit source text is stable");
                kv_free_scenario_snapshot(current);
                current = precise;
            }
            kv_free_scenario_snapshot(current);
        }
    }

    auto read_bytes = [](const std::filesystem::path& path) {
        std::ifstream file(path, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(file)), {});
    };
    {
        const auto path = directory / "encoding.txt";
        for (bool declared : {false, true}) {
            const std::string bytes = std::string("BveTs Scenario 2.00") +
                (declared ? ":UTF-8" : "") + "\r\nTitle = \x93\xfa\r\nRoute = maps\\map-a.txt\r\n";
            write_bytes(path, bytes);
            const auto* baseline = load_snapshot(path);
            check(baseline && scenario_string(*baseline, baseline->title) == u8"日",
                  "CP932 compatibility read retains the text");
            if (!baseline) continue;
            const auto* saved = save_vehicle_draft(path, *baseline, {}, u8"日本");
            check(declared ? !saved && read_bytes(path) == bytes
                           : saved && read_bytes(path).find("\x93\xfa\x96\x7b\r\n") != std::string::npos,
                  "only undeclared CP932 compatibility input can be written");
            kv_free_scenario_snapshot(saved);
            kv_free_scenario_snapshot(baseline);
        }
        const std::string original = "BveTs Scenario 2.00\nTitle = A\nTitle = A\nRoute = maps\\map-a.txt\n";
        write_bytes(path, original);
        diagnostic_logs.clear();
        kv_set_log_callback(diagnostic_log_callback);
        const auto* baseline = load_snapshot(path);
        kv_set_log_callback(nullptr);
        check(baseline && std::any_of(diagnostic_logs.begin(), diagnostic_logs.end(), [](const auto& log) {
                  return log.find("multiple Title") != std::string::npos;
              }), "identical duplicate Scenario fields warn");
        if (baseline) {
            for (const auto& value : std::vector<std::string>{" A", "A\t", "a#b", "a;b", std::string("a\0b", 3)}) {
                const auto* saved = save_vehicle_draft(path, *baseline, {}, value);
                check(!saved && read_bytes(path) == original, "reserved Scenario scalar rejected before write");
                kv_free_scenario_snapshot(saved);
                const auto* vehicle = save_vehicle_draft(path, *baseline, {{utf8_view(value), 1, 0, 0}}, "A");
                check(!vehicle && read_bytes(path) == original, "reserved Scenario path rejected before write");
                kv_free_scenario_snapshot(vehicle);
            }
            kv_free_scenario_snapshot(baseline);
        }
    }
    struct VehicleEditCase {
        const char* name;
        const char* source;
        bool weighted;
    };
    const VehicleEditCase vehicle_edit_cases[]{
        {"missing-single", "", false},
        {"missing-weighted", "", true},
        {"empty", "Vehicle = \t ; keep\n", false},
        {"duplicate-empty", "Vehicle = old.txt\nVehicle = \t ; keep\n", true},
    };
    const std::string vehicle_a = "trains\\train-a.txt";
    const std::string vehicle_b = "trains\\train-b.txt";
    const std::string empty_path;
    for (const auto& test : vehicle_edit_cases) {
        const auto path = directory / (std::string("vehicle-edit-") + test.name + ".txt");
        const std::string original =
            std::string("BveTs Scenario 2.00\nTitle = Before\nRoute = maps\\map-a.txt\n"
                        "Unknown = untouched\n") + test.source;
        write_bytes(path, original);
        const KvScenarioSnapshot* baseline = load_snapshot(path);
        check(baseline != nullptr, "empty or missing Vehicle edit baseline loads");
        if (!baseline) continue;
        const KvScenarioSnapshot* preserved = save_vehicle_draft(path, *baseline, {}, "After");
        kv_free_scenario_snapshot(baseline);
        check(preserved != nullptr, "other fields save with empty or missing Vehicle");
        if (!preserved) continue;
        std::string expected = original;
        expected.replace(expected.find("Before"), 6, "After");
        check(read_bytes(path) == expected,
              "saving other fields preserves the empty or missing Vehicle source");
        const std::vector<KvScenarioEditPathRow> invalid_rows{
            {utf8_view(empty_path), 1.0, 0u, 0u},
            {utf8_view(vehicle_a), 0.0, 1u, 0u},
        };
        for (const auto& row : invalid_rows) {
            const KvScenarioSnapshot* rejected = save_vehicle_draft(path, *preserved, {row}, "After");
            check(rejected == nullptr, "invalid new Vehicle candidate rejected");
            kv_free_scenario_snapshot(rejected);
            check(read_bytes(path) == expected, "invalid Vehicle draft preserves source bytes");
        }
        const KvScenarioSnapshot* mixed = save_vehicle_draft(path, *preserved,
            {{utf8_view(vehicle_a), 1.0, 0u, 0u}, {utf8_view(empty_path), 1.0, 0u, 0u}}, "After");
        check(mixed == nullptr, "Vehicle candidate lists require every path");
        kv_free_scenario_snapshot(mixed);
        check(read_bytes(path) == expected, "empty Vehicle term preserves source bytes");
        const std::vector<KvScenarioEditPathRow> vehicles = test.weighted
            ? std::vector<KvScenarioEditPathRow>{{utf8_view(vehicle_b), 2.5, 1u, 0u},
                                               {utf8_view(vehicle_a), 1.0, 0u, 0u}}
            : std::vector<KvScenarioEditPathRow>{{utf8_view(vehicle_a), 1.0, 0u, 0u}};
        const std::string value = test.weighted ? vehicle_b + " * 2.5 | " + vehicle_a : vehicle_a;
        const KvScenarioSnapshot* filled = save_vehicle_draft(path, *preserved, vehicles, "After");
        kv_free_scenario_snapshot(preserved);
        check(filled && filled->vehicle_count == vehicles.size() &&
                  (filled->present_fields & KV_SCENARIO_FIELD_VEHICLE) != 0,
              "Vehicle insertion or fill saves candidate count and presence");
        if (!filled) continue;
        for (size_t i = 0; i < vehicles.size(); ++i) {
            check(scenario_string(*filled, filled->vehicles[i].path) ==
                      std::string(vehicles[i].path.data, static_cast<size_t>(vehicles[i].path.length)) &&
                      nearly_equal(filled->vehicles[i].weight, vehicles[i].weight) &&
                      filled->vehicles[i].has_explicit_weight == vehicles[i].has_explicit_weight,
                  "inserted Vehicle paths, order and weights round-trip");
        }
        const bool missing = std::string_view(test.source).empty();
        if (missing) {
            expected += "Vehicle = " + value + "\n";
        } else {
            expected.insert(expected.rfind("; keep"), value + " ");
        }
        check(read_bytes(path) == expected,
              "Vehicle insertion preserves comments, unknown rows and earlier duplicate fields");
        const KvScenarioSnapshot* cleared = save_vehicle_draft(path, *filled, {}, "After");
        kv_free_scenario_snapshot(filled);
        check(cleared && cleared->vehicle_count == 0 &&
                  (cleared->present_fields & KV_SCENARIO_FIELD_VEHICLE) != 0,
              "clearing Vehicle retains an empty field");
        kv_free_scenario_snapshot(cleared);
        expected.erase(expected.rfind(value), value.size());
        check(read_bytes(path) == expected, "Vehicle clearing preserves surrounding source bytes");
        const KvScenarioSnapshot* reloaded = load_snapshot(path);
        check(reloaded && reloaded->vehicle_count == 0 &&
                  (reloaded->present_fields & KV_SCENARIO_FIELD_VEHICLE) != 0,
              "cleared Vehicle survives reload");
        kv_free_scenario_snapshot(reloaded);
    }
    {
        const auto path = directory / "vehicle-empty-eof.txt";
        write_bytes(path, "BveTs Scenario 2.00\nRoute = maps\\map-a.txt\nVehicle =");
        const KvScenarioSnapshot* baseline = load_snapshot(path);
        check(baseline != nullptr, "empty Vehicle at EOF loads");
        if (baseline) {
            const KvScenarioSnapshot* saved = save_vehicle_draft(
                path, *baseline, {{utf8_view(vehicle_a), 1.0, 0u, 0u}}, "Inserted");
            check(saved != nullptr, "empty final Vehicle and missing scalar save together");
            kv_free_scenario_snapshot(saved);
            check(read_bytes(path) == "BveTs Scenario 2.00\nRoute = maps\\map-a.txt\nVehicle =" +
                      vehicle_a + "\nTitle = Inserted\n",
                  "EOF insertion keeps the Vehicle value before appended scalar fields");
            kv_free_scenario_snapshot(baseline);
        }
    }
    auto make_scenario_edit = [&](const KvScenarioSnapshot& baseline,
                                  std::string& hash,
                                  std::string& title,
                                  std::string& route,
                                  std::string& vehicle,
                                  KvScenarioEditPathRow& route_row,
                                  KvScenarioEditPathRow& vehicle_row) {
        hash = scenario_string(baseline, baseline.source_hash);
        title = scenario_string(baseline, baseline.title);
        route = baseline.route_count == 0
            ? std::string("maps\\map-a.txt")
            : scenario_string(baseline, baseline.routes[0].path);
        vehicle = baseline.vehicle_count == 0
            ? std::string("train.txt")
            : scenario_string(baseline, baseline.vehicles[0].path);
        route_row = KvScenarioEditPathRow{utf8_view(route), 1.0, 0u, 0u};
        vehicle_row = KvScenarioEditPathRow{utf8_view(vehicle), 1.0, 0u, 0u};
    };

    // Invalid path/weight values and semantic mismatches must leave the
    // source bytes unchanged. These are checked independently so a later
    // rejected draft still uses the same source hash baseline.
    {
        const std::filesystem::path path = directory / "invalid-edit.txt";
        write_bytes(path,
                    "BveTs Scenario 2.00:utf-8\n"
                    "Title = Stable\n"
                    "Route = maps\\map-a.txt\n"
                    "Vehicle = train.txt\n");
        const KvScenarioSnapshot* baseline = load_snapshot(path);
        check(baseline != nullptr, "invalid-edit baseline loads");
        if (baseline) {
            const std::string original = read_bytes(path);
            auto expect_rejected = [&](const char* label,
                                       std::string candidate_path,
                                       double weight,
                                       uint32_t explicit_weight,
                                       std::string candidate_title = "Stable") {
                const std::string requested_path = candidate_path;
                std::string hash;
                std::string title;
                std::string vehicle;
                KvScenarioEditPathRow route_row{};
                KvScenarioEditPathRow vehicle_row{};
                make_scenario_edit(*baseline, hash, title, candidate_path,
                                   vehicle, route_row, vehicle_row);
                candidate_path = requested_path;
                route_row.path = utf8_view(candidate_path);
                route_row.weight = weight;
                route_row.has_explicit_weight = explicit_weight;
                title = std::move(candidate_title);
                KvScenarioEditDocument edit{};
                edit.version = KV_SCENARIO_EDIT_DOCUMENT_VERSION;
                edit.structure_size = sizeof(edit);
                edit.expected_source_hash = utf8_view(hash);
                edit.title = utf8_view(title);
                edit.routes = &route_row;
                edit.route_count = 1;
                edit.vehicles = &vehicle_row;
                edit.vehicle_count = 1;
                const KvScenarioSnapshot* rejected = kv_save_scenario_document(
                    path.u8string().c_str(), &edit);
                check(rejected == nullptr, label);
                kv_free_scenario_snapshot(rejected);
                check(read_bytes(path) == original,
                      (std::string(label) + " keeps source bytes").c_str());
            };
            expect_rejected("empty Route path rejected", "", 1.0, 0u);
            expect_rejected("zero Route weight rejected", "maps\\map-a.txt", 0.0, 1u);
            expect_rejected("negative Route weight rejected", "maps\\map-a.txt", -1.0, 1u);
            expect_rejected("NaN Route weight rejected", "maps\\map-a.txt",
                            std::numeric_limits<double>::quiet_NaN(), 1u);
            expect_rejected("Infinity Route weight rejected", "maps\\map-a.txt",
                            std::numeric_limits<double>::infinity(), 1u);
            expect_rejected("changed omitted weight rejected", "maps\\map-a.txt", 2.0, 0u);
            expect_rejected("reserved Route syntax rejected", "maps\\other|map.txt", 1.0, 0u);
            expect_rejected("semantic scalar mismatch rejected", "maps\\map-a.txt", 1.0,
                            0u, "bad # title");
            kv_free_scenario_snapshot(baseline);
        }
    }

    {
        const auto path = directory / "wide-space-fields.txt";
        const std::string original =
            u8"BveTs Scenario 2.00:utf-8\r\n"
            u8"Title = Earlier\r\n"
            u8"　Title　= Before　 ; keep title comment\r\n"
            u8" Route　=　maps\\map-a.txt　* 2　 # keep Route comment\r\n"
            u8"　Vehicle　= train.txt　";
        write_bytes(path, original);
        const auto* baseline = load_snapshot(path);
        check(baseline && baseline->route_count == 1 &&
                  baseline->routes[0].weight == 2.0 &&
                  scenario_string(*baseline, baseline->title) == "Before",
              "Scenario reader handles wide whitespace and the last effective field");
        if (baseline) {
            const std::string vehicle = "train.txt";
            const auto* saved = save_vehicle_draft(
                path, *baseline, {{utf8_view(vehicle), 1.0, 0u, 0u}}, "After");
            std::string expected = original;
            expected.replace(expected.find("Before"), 6, "After");
            check(saved && scenario_string(*saved, saved->title) == "After" &&
                      read_bytes(path) == expected,
                  "Scenario Save changes the effective value and preserves surrounding bytes");
            kv_free_scenario_snapshot(saved);
        }
        kv_free_scenario_snapshot(baseline);
    }

    {
        const auto map = directory / "wide-space-map.txt";
        write_bytes(map, u8"BveTs Map 2.02:utf-8\n$ offset　= 10;\n$offset;\nCurve　. Begin(450);\n");
        MapHandle spaced(kv_load_map_ex(map.u8string().c_str(), 25.0, KV_LOAD_EDIT_METADATA));
        KvMapSnapshot parsed{};
        check(spaced.value &&
                  kv_get_map_snapshot(spaced.value, KV_MAP_SNAPSHOT_VERSION,
                                      &parsed, sizeof(parsed)) &&
                  parsed.curve_count == 1 && nearly_equal(parsed.curves[0].distance, 10.0),
              "Map statement lookahead shares the wide-space tokenizer");
        MapHandle invalid_utf8(kv_load_map_ex("\xff-invalid-map.txt", 25.0, KV_LOAD_EDIT_METADATA));
        const auto* error = kv_get_last_error();
        check(!invalid_utf8.value && error &&
                  std::string_view(error).find("UTF-8 path decode failed") != std::string_view::npos,
              "Map rejects invalid UTF-8 on the file path boundary");
    }

    // The expected source hash is a disk concurrency guard. An external
    // append between load and save rejects the draft without overwriting it.
    {
        const std::filesystem::path path = directory / "hash-conflict.txt";
        write_bytes(path,
                    "BveTs Scenario 2.00:utf-8\n"
                    "Title = Before\n"
                    "Route = maps\\map-a.txt\n"
                    "Vehicle = train.txt\n");
        const KvScenarioSnapshot* baseline = load_snapshot(path);
        if (baseline) {
            const std::string hash = scenario_string(*baseline, baseline->source_hash);
            std::string external = read_bytes(path);
            external += "; external edit\n";
            write_bytes(path, external);
            std::string title = "After";
            std::string route = "maps\\map-a.txt";
            std::string vehicle = "train.txt";
            KvScenarioEditPathRow route_row{utf8_view(route), 1.0, 0u, 0u};
            KvScenarioEditPathRow vehicle_row{utf8_view(vehicle), 1.0, 0u, 0u};
            KvScenarioEditDocument edit{};
            edit.version = KV_SCENARIO_EDIT_DOCUMENT_VERSION;
            edit.structure_size = sizeof(edit);
            edit.expected_source_hash = utf8_view(hash);
            edit.title = utf8_view(title);
            edit.routes = &route_row;
            edit.route_count = 1;
            edit.vehicles = &vehicle_row;
            edit.vehicle_count = 1;
            const std::string conflicted = read_bytes(path);
            const KvScenarioSnapshot* rejected = kv_save_scenario_document(
                path.u8string().c_str(), &edit);
            check(rejected == nullptr, "external Scenario hash conflict rejected");
            kv_free_scenario_snapshot(rejected);
            check(read_bytes(path) == conflicted,
                  "external Scenario conflict leaves disk untouched");
            kv_free_scenario_snapshot(baseline);
        }
    }

    auto utf16_bytes = [](std::string_view text, bool little_endian) {
        std::string bytes;
        bytes.reserve(2 + text.size() * 2);
        bytes.push_back(static_cast<char>(little_endian ? 0xff : 0xfe));
        bytes.push_back(static_cast<char>(little_endian ? 0xfe : 0xff));
        for (unsigned char ch : text) {
            const uint16_t unit = static_cast<uint16_t>(ch);
            if (little_endian) {
                bytes.push_back(static_cast<char>(unit & 0xff));
                bytes.push_back(static_cast<char>((unit >> 8) & 0xff));
            } else {
                bytes.push_back(static_cast<char>((unit >> 8) & 0xff));
                bytes.push_back(static_cast<char>(unit & 0xff));
            }
        }
        return bytes;
    };

    // Save preserves the source encoding/BOM and newline style for UTF-8
    // BOM, UTF-16LE, UTF-16BE and CP932 documents.
    struct EncodingCase {
        const char* name;
        std::string bytes;
        std::string prefix;
        std::string newline_bytes;
    };
    const std::string ascii_scenario_lf =
        "BveTs Scenario 2.00:utf-8\n"
        "Title = Before\n"
        "Route = maps\\map-a.txt\n"
        "Vehicle = train.txt\n";
    const std::string ascii_scenario_crlf =
        "BveTs Scenario 2.00:shift_jis\r\n"
        "Title = Before\r\n"
        "Route = maps\\map-a.txt\r\n"
        "Vehicle = train.txt\r\n";
    const std::array<EncodingCase, 4> encoding_cases{{
        {"utf8-bom", std::string("\xef\xbb\xbf") + ascii_scenario_lf,
         "\xef\xbb\xbf", "\n"},
        {"utf16-le", utf16_bytes(
             "BveTs Scenario 2.00:utf-16le\r\nTitle = Before\r\n"
             "Route = maps\\map-a.txt\r\nVehicle = train.txt\r\n", true),
         "\xff\xfe", std::string("\x0d\x00\x0a\x00", 4)},
        {"utf16-be", utf16_bytes(
             "BveTs Scenario 2.00:utf-16be\nTitle = Before\n"
             "Route = maps\\map-a.txt\nVehicle = train.txt\n", false),
         "\xfe\xff", std::string("\x00\x0a", 2)},
        {"cp932", ascii_scenario_crlf, "BveTs Scenario", "\r\n"},
    }};
    for (const EncodingCase& encoding_case : encoding_cases) {
        const std::filesystem::path path = directory /
            (std::string("encoding-") + encoding_case.name + ".txt");
        write_bytes(path, encoding_case.bytes);
        const KvScenarioSnapshot* baseline = load_snapshot(path);
        check(baseline != nullptr, (std::string(encoding_case.name) +
                                    " baseline loads").c_str());
        if (!baseline) continue;
        std::string hash = scenario_string(*baseline, baseline->source_hash);
        std::string title = std::string("After ") + encoding_case.name;
        const std::string_view encoding_name = encoding_case.name;
        const auto encode_ascii = [&](const std::string& text) {
            return encoding_name == "utf16-le" || encoding_name == "utf16-be"
                ? utf16_bytes(text, encoding_name == "utf16-le").substr(2) : text;
        };
        const std::string original_title_bytes = encode_ascii("Title = Before");
        const std::string replacement_title_bytes = encode_ascii("Title = " + title);
        std::string expected_bytes = encoding_case.bytes;
        const size_t title_offset = expected_bytes.find(original_title_bytes);
        check(title_offset != std::string::npos,
              "encoding fixture contains the original encoded Title");
        if (title_offset != std::string::npos) {
            expected_bytes.replace(title_offset, original_title_bytes.size(), replacement_title_bytes);
        }
        std::string route = "maps\\map-a.txt";
        std::string vehicle = "train.txt";
        KvScenarioEditPathRow route_row{utf8_view(route), 1.0, 0u, 0u};
        KvScenarioEditPathRow vehicle_row{utf8_view(vehicle), 1.0, 0u, 0u};
        KvScenarioEditDocument edit{};
        edit.version = KV_SCENARIO_EDIT_DOCUMENT_VERSION;
        edit.structure_size = sizeof(edit);
        edit.expected_source_hash = utf8_view(hash);
        edit.title = utf8_view(title);
        edit.routes = &route_row;
        edit.route_count = 1;
        edit.vehicles = &vehicle_row;
        edit.vehicle_count = 1;
        const KvScenarioSnapshot* saved = kv_save_scenario_document(
            path.u8string().c_str(), &edit);
        check(saved != nullptr, (std::string(encoding_case.name) +
                                " save preserves encoding").c_str());
        if (saved) {
            check(scenario_string(*saved, saved->title) == title,
                  (std::string(encoding_case.name) + " title round-trips").c_str());
            kv_free_scenario_snapshot(saved);
        }
        const std::string encoded = read_bytes(path);
        check(encoded.rfind(encoding_case.prefix, 0) == 0,
              (std::string(encoding_case.name) + " BOM/encoding prefix preserved").c_str());
        check(encoded.find(encoding_case.newline_bytes) != std::string::npos,
              (std::string(encoding_case.name) + " newline style preserved").c_str());
        check(encoded == expected_bytes,
              (std::string(encoding_case.name) +
               " complete encoded document changes only Title, preserving every newline and code unit").c_str());
        kv_free_scenario_snapshot(baseline);

        for (const bool missing : {false, true}) {
            const auto vehicle_path = directory / (std::string("encoding-vehicle-") +
                encoding_case.name + (missing ? "-missing.txt" : "-empty.txt"));
            const std::string vehicle_line = encode_ascii("Vehicle = train.txt") + encoding_case.newline_bytes;
            const std::string empty_line = encode_ascii("Vehicle = ; keep") + encoding_case.newline_bytes;
            std::string vehicle_bytes = encoding_case.bytes;
            vehicle_bytes.replace(vehicle_bytes.find(vehicle_line), vehicle_line.size(),
                                  missing ? std::string{} : empty_line);
            write_bytes(vehicle_path, vehicle_bytes);
            const KvScenarioSnapshot* vehicle_baseline = load_snapshot(vehicle_path);
            check(vehicle_baseline != nullptr, "encoded empty or missing Vehicle loads");
            if (!vehicle_baseline) continue;
            const KvScenarioSnapshot* filled = save_vehicle_draft(
                vehicle_path, *vehicle_baseline, {vehicle_row}, "Before");
            kv_free_scenario_snapshot(vehicle_baseline);
            check(filled && filled->vehicle_count == 1 &&
                      scenario_string(*filled, filled->vehicles[0].path) == vehicle,
                  "encoded Vehicle insertion round-trips");
            if (!filled) continue;
            if (missing) {
                vehicle_bytes += vehicle_line;
            } else {
                const std::string filled_line = encode_ascii("Vehicle = train.txt ; keep") +
                    encoding_case.newline_bytes;
                vehicle_bytes.replace(vehicle_bytes.find(empty_line), empty_line.size(), filled_line);
            }
            check(read_bytes(vehicle_path) == vehicle_bytes,
                  "Vehicle insertion preserves exact encoded bytes, BOM and newlines");
            const KvScenarioSnapshot* cleared = save_vehicle_draft(vehicle_path, *filled, {}, "Before");
            kv_free_scenario_snapshot(filled);
            check(cleared && cleared->vehicle_count == 0 &&
                      (cleared->present_fields & KV_SCENARIO_FIELD_VEHICLE) != 0,
                  "encoded Vehicle clearing retains an empty field");
            kv_free_scenario_snapshot(cleared);
            const std::string encoded_vehicle = encode_ascii(vehicle);
            vehicle_bytes.erase(vehicle_bytes.rfind(encoded_vehicle), encoded_vehicle.size());
            check(read_bytes(vehicle_path) == vehicle_bytes,
                  "Vehicle clearing preserves exact encoded bytes, BOM and newlines");
        }
    }

    // CP932 cannot represent arbitrary Unicode drafts; writeback rejects the
    // change and keeps the original bytes. This is a Windows code-page
    // contract and therefore only runs on the supported Windows build.
    {
        const std::filesystem::path path = directory / "encoding-cp932-reject.txt";
        write_bytes(path, ascii_scenario_crlf);
        const KvScenarioSnapshot* baseline = load_snapshot(path);
        if (baseline) {
            const std::string original = read_bytes(path);
            std::string hash = scenario_string(*baseline, baseline->source_hash);
            std::string title = "Unsupported \xF0\x9F\x9A\x82";
            std::string route = "maps\\map-a.txt";
            std::string vehicle = "train.txt";
            KvScenarioEditPathRow route_row{utf8_view(route), 1.0, 0u, 0u};
            KvScenarioEditPathRow vehicle_row{utf8_view(vehicle), 1.0, 0u, 0u};
            KvScenarioEditDocument edit{};
            edit.version = KV_SCENARIO_EDIT_DOCUMENT_VERSION;
            edit.structure_size = sizeof(edit);
            edit.expected_source_hash = utf8_view(hash);
            edit.title = utf8_view(title);
            edit.routes = &route_row;
            edit.route_count = 1;
            edit.vehicles = &vehicle_row;
            edit.vehicle_count = 1;
            const KvScenarioSnapshot* rejected = kv_save_scenario_document(
                path.u8string().c_str(), &edit);
            check(rejected == nullptr, "unrepresentable CP932 text rejected");
            kv_free_scenario_snapshot(rejected);
            check(read_bytes(path) == original,
                  "unrepresentable CP932 text leaves disk unchanged");
            kv_free_scenario_snapshot(baseline);
        }
    }

    std::cout << "scenario route contract " << (failures ? "FAIL" : "PASS")
              << '\n';
    return failures;
}

KvUtf8View utf8_view(const std::string& value) {
    return KvUtf8View{value.data(), static_cast<std::uint64_t>(value.size())};
}

struct UpdateBatch {
    std::string change_id = "typed-contract-update";
    std::string edit_id;
    std::string source_hash;
    std::string field_name = "x";
    std::string field_value;
    KvEditField field{};
    KvEditChange change{};
    KvEditBatch batch{};

    UpdateBatch(std::string id, std::string hash, std::string value,
                std::string name = "x")
        : edit_id(std::move(id)), source_hash(std::move(hash)),
          field_name(std::move(name)), field_value(std::move(value)) {
        field = KvEditField{utf8_view(field_name), utf8_view(field_value)};
        change.change_id = utf8_view(change_id);
        change.edit_id = utf8_view(edit_id);
        change.operation = KV_EDIT_UPDATE;
        change.fields = KvSpan{0, 1};
        change.expected_source_hash = utf8_view(source_hash);
        batch = KvEditBatch{&change, 1, &field, 1};
    }
};

void review_format_contract() {
    for (bool conflict : {false, true}) {
        TempFixture input;
        const std::string source = std::string("BveTs Map 2.02:utf-8\n") +
            (conflict ? "# \x93\xfa\n" : "") + "Track['T'].Cant.SetFunction(1);\n";
        std::ofstream(input.map_path, std::ios::binary) << source;
        MapHandle map(kv_load_map_ex(input.path_utf8().c_str(), 25.0,
                                     KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
        KvMapSnapshot snapshot{};
        const bool loaded = map.value && kv_get_map_snapshot(map.value, KV_MAP_SNAPSHOT_VERSION,
            &snapshot, sizeof(snapshot)) && snapshot.other_track_change_count == 1;
        check(loaded, "cant function edit fixture loads");
        if (!loaded) continue;
        const auto& metadata = snapshot.other_track_changes[0].metadata;
        const auto id = map_string(snapshot, metadata.edit_id);
        const auto hash = map_string(snapshot, snapshot.source_files[metadata.source_file_index].source_hash);
        for (const std::string value : {"0.5", "0"}) {
            UpdateBatch edit(id, hash, value, "parameter0");
            KvEditReportSnapshot report{};
            check(kv_edit_dry_run_typed(map.value, &edit.batch, &report, sizeof(report)) &&
                      (report.ok != 0) == (!conflict && value == "0"),
                  "cant function update checks both encoding and ID");
        }
    }
    TempFixture fixture;
    const auto sound = fixture.directory / "review-sound.csv";
    const auto sound3d = fixture.directory / "review-sound3d.csv";
    const std::string original =
        "BveTs Sound List 2.00:\r\n"
        "omit,omit.wav\r\n"
        "blank,blank.wav,\r\n"
        "valid,valid.wav,3\r\n"
        "bad,bad.wav,abc # keep this comment\r\n"
        "zero,zero.wav,0\r\n"
        "negative,negative.wav,-1\r\n"
        "overflow,overflow.wav,999999999999999999999\r\n";
    std::ofstream(sound, std::ios::binary) << original;
    std::ofstream(sound3d, std::ios::binary) << original;
    std::ofstream map(fixture.map_path, std::ios::binary);
    map
        << "BveTs Map 2.02\n"
           "0; Sound.Load('review-sound.csv'); Sound3D.Load('review-sound3d.csv');\n"
           "5; Curve.Begin(300,0);\n"
           "15; Curve.Interpolate(# note\n);\n"
           "25; Curve.End(// note\n);\n"
           "$unit = rand(); $scaled = rand(5);\n"
           "$valid = $unit + $scaled + pow(2,3);\n"
           "$extra = abs(1,2);\n"
           "$few = pow(1);\n"
           "$negative = rand(-1);\n"
           "$zero = rand(0);\n"
           "$nan = rand(sqrt(-1));\n"
           "$extra_rand = rand(1,2);\n"
           "$tiny_limit = 1e-200 * 5e-124;\n";
    for (int i = 0; i < 8; ++i) map << "$tiny = rand($tiny_limit);\n";
    map << "100;\n";
    map.close();
    {
        std::lock_guard<std::mutex> lock(diagnostic_log_mutex);
        diagnostic_logs.clear();
    }
    kv_set_log_callback(diagnostic_log_callback);
    MapHandle handle(kv_load_map_ex(fixture.map_path.u8string().c_str(), 25, 0));
    kv_set_log_callback(nullptr);
    check(handle.value != nullptr, "review format fixture loads");
    KvMapSnapshot snapshot{};
    if (!handle.value || !kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                               &snapshot, sizeof(snapshot))) {
        check(false, "review format snapshot is available");
        return;
    }
    check(snapshot.curve_count == 3 && snapshot.curves[1].argument_count == 0 &&
          snapshot.curves[2].argument_count == 0, "comments preserve zero-argument curve forms");
    bool unit_in_range = false;
    bool scaled_in_range = false;
    size_t tiny_in_range = 0;
    for (size_t i = 0; i < snapshot.variable_assignment_count; ++i) {
        const auto& row = snapshot.variable_assignments[i];
        if (row.value.kind != KV_VALUE_NUMBER) continue;
        const auto name = map_string(snapshot, row.normalized_name);
        const double value = row.value.number_value;
        if (name == "unit") unit_in_range = value >= 0.0 && value < 1.0;
        if (name == "scaled") scaled_in_range = value >= 0.0 && value < 5.0;
        if (name == "tiny" && value == 0.0) ++tiny_in_range;
    }
    check(unit_in_range && scaled_in_range, "rand preserves the half-open intervals");
    check(tiny_in_range == 8, "rand excludes the upper bound of the smallest positive interval");
    const auto saw = [](std::string_view needle, std::string_view file) {
        return std::any_of(diagnostic_logs.begin(), diagnostic_logs.end(), [&](const auto& log) {
            return log.find(needle) != std::string::npos && log.find(file) != std::string::npos;
        });
    };
    check(saw("abs expects one argument", "map.txt") &&
          saw("pow expects two arguments", "map.txt") &&
          saw("rand expects zero or one argument", "map.txt") &&
          saw("rand upper bound must be positive and finite", "map.txt"),
          "invalid math calls produce diagnostics");
    check(saw("empty encoding declaration", "review-sound.csv") &&
          saw("empty encoding declaration", "review-sound3d.csv"),
          "empty Sound and Sound3D declarations warn and remain writable");
    check(saw("bufferCount must be a positive integer", "review-sound.csv") &&
          saw("bufferCount must be a positive integer", "review-sound3d.csv"),
          "both sound lists report explicit invalid counts");
    const std::array<int, 7> expected{1, 1, 3, 1, 1, 1, 1};
    check(snapshot.sound_list_count == 2 * expected.size(), "all sound source rows remain editable");
    if (snapshot.sound_list_count != 2 * expected.size()) return;
    for (size_t i = 0; i < snapshot.sound_list_count; ++i) {
        check(snapshot.sound_list[i].buffer_count == expected[i % expected.size()],
              "sound buffers use typed defaults and values");
    }
    const auto& target = snapshot.sound_list[3];
    const auto& source = snapshot.source_files[target.metadata.source_file_index];
    UpdateBatch update(map_string(snapshot, target.metadata.edit_id),
                       map_string(snapshot, source.source_hash), "1", "bufferCount");
    const auto bytes = [](const auto& path) {
        std::ifstream input(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input), {});
    };
    KvEditReportSnapshot report{};
    check(kv_edit_apply_to_memory_typed(handle.value, &update.batch, &report, sizeof(report)) &&
          report.ok && bytes(sound) == original, "sound repair Apply leaves disk untouched");
    check(kv_edit_commit_typed(handle.value, &report, sizeof(report)) && report.ok,
          "sound repair Save succeeds");
    auto corrected = original;
    corrected.replace(corrected.find("abc"), 3, "1");
    check(bytes(sound) == corrected && bytes(sound3d) == original,
          "sound repair writes the explicit field and preserves comments and untouched lists");
}

struct MultiFieldUpdateBatch {
    std::string change_id;
    std::string edit_id;
    std::string source_hash;
    std::vector<std::string> field_names;
    std::vector<std::string> field_values;
    std::vector<KvEditField> fields;
    KvEditChange change{};
    KvEditBatch batch{};

    MultiFieldUpdateBatch(
        std::string id, std::string target_edit_id, std::string hash,
        std::vector<std::pair<std::string, std::string>> updates)
        : change_id(std::move(id)), edit_id(std::move(target_edit_id)),
          source_hash(std::move(hash)) {
        field_names.reserve(updates.size());
        field_values.reserve(updates.size());
        for (auto& update : updates) {
            field_names.push_back(std::move(update.first));
            field_values.push_back(std::move(update.second));
        }
        fields.reserve(updates.size());
        for (size_t index = 0; index < updates.size(); ++index) {
            fields.push_back(KvEditField{
                utf8_view(field_names[index]), utf8_view(field_values[index])});
        }
        change.change_id = utf8_view(change_id);
        change.edit_id = utf8_view(edit_id);
        change.operation = KV_EDIT_UPDATE;
        change.fields = KvSpan{0, static_cast<std::uint64_t>(fields.size())};
        change.expected_source_hash = utf8_view(source_hash);
        batch = KvEditBatch{&change, 1, fields.data(),
                            static_cast<std::uint64_t>(fields.size())};
    }
};

struct SimpleInsertBatch {
    std::string target_file;
    std::string change_id;
    std::vector<std::string> field_names;
    std::vector<std::string> field_values;
    std::vector<KvEditField> fields;
    KvEditChange change{};
    KvEditBatch batch{};

    SimpleInsertBatch(std::string target, std::string id,
                      std::vector<std::pair<std::string, std::string>> values)
        : target_file(std::move(target)), change_id(std::move(id)) {
        field_names.reserve(values.size());
        field_values.reserve(values.size());
        for (auto& value : values) {
            field_names.push_back(std::move(value.first));
            field_values.push_back(std::move(value.second));
        }
        fields.reserve(values.size());
        for (size_t index = 0; index < values.size(); ++index) {
            fields.push_back({utf8_view(field_names[index]), utf8_view(field_values[index])});
        }
        change.change_id = utf8_view(change_id);
        change.edit_id = utf8_view(change_id);
        change.operation = KV_EDIT_INSERT;
        change.fields = KvSpan{0, static_cast<std::uint64_t>(fields.size())};
        change.target_file_path = utf8_view(target_file);
        batch = {&change, 1, fields.data(), static_cast<std::uint64_t>(fields.size())};
    }
};

struct RepeaterKeyBatch {
    std::string field_name = "repeaterKey";
    std::string field_value;
    std::vector<std::string> change_ids;
    std::vector<std::string> edit_ids;
    std::vector<std::string> source_hashes;
    std::vector<KvEditField> fields;
    std::vector<KvEditChange> changes;
    KvEditBatch batch{};

    RepeaterKeyBatch(
        const std::vector<std::pair<std::string, std::string>>& targets,
        std::string value)
        : field_value(std::move(value)) {
        change_ids.reserve(targets.size());
        edit_ids.reserve(targets.size());
        source_hashes.reserve(targets.size());
        fields.reserve(targets.size());
        changes.resize(targets.size());
        for (size_t index = 0; index < targets.size(); ++index) {
            change_ids.push_back(
                "typed-contract-repeater-key-" + std::to_string(index));
            edit_ids.push_back(targets[index].first);
            source_hashes.push_back(targets[index].second);
        }
        for (size_t index = 0; index < targets.size(); ++index) {
            fields.push_back(KvEditField{
                utf8_view(field_name), utf8_view(field_value)});
            KvEditChange& change = changes[index];
            change.change_id = utf8_view(change_ids[index]);
            change.edit_id = utf8_view(edit_ids[index]);
            change.operation = KV_EDIT_UPDATE;
            change.fields = KvSpan{static_cast<std::uint64_t>(index), 1};
            change.expected_source_hash = utf8_view(source_hashes[index]);
        }
        batch = KvEditBatch{
            changes.data(), static_cast<std::uint64_t>(changes.size()),
            fields.data(), static_cast<std::uint64_t>(fields.size())};
    }
};

struct OtherTrackKeyBatch {
    std::string field_name = "trackKey";
    std::string field_value;
    std::vector<std::string> change_ids;
    std::vector<std::string> edit_ids;
    std::vector<std::string> source_hashes;
    std::vector<KvEditField> fields;
    std::vector<KvEditChange> changes;
    KvEditBatch batch{};

    OtherTrackKeyBatch(
        const std::vector<std::pair<std::string, std::string>>& targets,
        std::string value)
        : field_value(std::move(value)) {
        change_ids.reserve(targets.size());
        edit_ids.reserve(targets.size());
        source_hashes.reserve(targets.size());
        fields.reserve(targets.size());
        changes.resize(targets.size());
        for (size_t index = 0; index < targets.size(); ++index) {
            change_ids.push_back(
                "typed-contract-other-track-key-" + std::to_string(index));
            edit_ids.push_back(targets[index].first);
            source_hashes.push_back(targets[index].second);
        }
        for (size_t index = 0; index < targets.size(); ++index) {
            fields.push_back(KvEditField{
                utf8_view(field_name), utf8_view(field_value)});
            KvEditChange& change = changes[index];
            change.change_id = utf8_view(change_ids[index]);
            change.edit_id = utf8_view(edit_ids[index]);
            change.operation = KV_EDIT_UPDATE;
            change.fields = KvSpan{static_cast<std::uint64_t>(index), 1};
            change.expected_source_hash = utf8_view(source_hashes[index]);
        }
        batch = KvEditBatch{
            changes.data(), static_cast<std::uint64_t>(changes.size()),
            fields.data(), static_cast<std::uint64_t>(fields.size())};
    }
};

struct RepeaterInsertSpec {
    std::string change_id;
    std::string method;
    std::string repeater_key;
    std::string distance;
    std::string track_key;
    bool full_coordinates = false;
    std::vector<std::string> structure_keys;
    std::string pair_id;
    bool confirm_change_point = false;
};

struct RepeaterInsertBatch {
    std::string target_file;
    std::vector<std::string> change_ids;
    std::vector<std::string> field_names;
    std::vector<std::string> field_values;
    std::vector<KvEditField> fields;
    std::vector<KvEditChange> changes;
    KvEditBatch batch{};

    RepeaterInsertBatch(std::string target, const std::vector<RepeaterInsertSpec>& specs)
        : target_file(std::move(target)) {
        size_t field_count = 0;
        for (const RepeaterInsertSpec& spec : specs) {
            const bool is_end = spec.method == "End";
            field_count += 4 + (spec.pair_id.empty() ? 0 : 1);
            if (!is_end) {
                field_count += 5 + spec.structure_keys.size() +
                    (spec.full_coordinates ? 6 : 0);
            }
        }
        change_ids.reserve(specs.size());
        field_names.reserve(field_count);
        field_values.reserve(field_count);
        std::vector<KvSpan> field_ranges;
        field_ranges.reserve(specs.size());
        for (const RepeaterInsertSpec& spec : specs) {
            const std::uint64_t offset = static_cast<std::uint64_t>(field_names.size());
            auto append = [&](const char* name, const std::string& value) {
                field_names.emplace_back(name);
                field_values.push_back(value);
            };
            append("rowKind", "repeater");
            append("distance", spec.distance);
            if (!spec.method.empty()) append("method", spec.method);
            append("repeaterKey", spec.repeater_key);
            if (!spec.pair_id.empty()) append("repeaterPairId", spec.pair_id);
            if (spec.method != "End") {
                append("trackKey", spec.track_key);
                if (spec.full_coordinates) {
                    append("x", "1"); append("y", "2"); append("z", "3");
                    append("rx", "4"); append("ry", "5"); append("rz", "6");
                }
                append("tilt", "0");
                append("span", "25");
                append("interval", "5");
                append("structureKeys.count", std::to_string(spec.structure_keys.size()));
                for (size_t index = 0; index < spec.structure_keys.size(); ++index) {
                    append(("structureKeys." + std::to_string(index)).c_str(),
                           spec.structure_keys[index]);
                }
            }
            field_ranges.push_back({
                offset,
                static_cast<std::uint64_t>(field_names.size()) - offset,
            });
            change_ids.push_back(spec.change_id);
        }
        fields.reserve(field_names.size());
        for (size_t index = 0; index < field_names.size(); ++index) {
            fields.push_back({utf8_view(field_names[index]), utf8_view(field_values[index])});
        }
        changes.resize(specs.size());
        for (size_t index = 0; index < specs.size(); ++index) {
            KvEditChange& change = changes[index];
            change.change_id = utf8_view(change_ids[index]);
            change.edit_id = utf8_view(change_ids[index]);
            change.operation = KV_EDIT_INSERT;
            if (specs[index].confirm_change_point) {
                change.flags |= KV_EDIT_CHANGE_CONFIRM_REPEATER_CHANGE_POINT;
            }
            change.fields = field_ranges[index];
            change.target_file_path = utf8_view(target_file);
        }
        batch = {
            changes.empty() ? nullptr : changes.data(),
            static_cast<std::uint64_t>(changes.size()),
            fields.empty() ? nullptr : fields.data(),
            static_cast<std::uint64_t>(fields.size()),
        };
    }
};

struct OtherTrackInsertSpec {
    std::string change_id;
    std::string method;
    std::string distance;
    std::string track_key;
    std::vector<std::string> parameters;
};

struct OtherTrackInsertBatch {
    std::string target_file;
    std::vector<std::string> change_ids;
    std::vector<std::string> field_names;
    std::vector<std::string> field_values;
    std::vector<KvEditField> fields;
    std::vector<KvEditChange> changes;
    KvEditBatch batch{};

    OtherTrackInsertBatch(std::string target,
                          const std::vector<OtherTrackInsertSpec>& specs)
        : target_file(std::move(target)) {
        size_t field_count = 0;
        for (const OtherTrackInsertSpec& spec : specs) {
            field_count += 4 + spec.parameters.size();
        }
        change_ids.reserve(specs.size());
        field_names.reserve(field_count);
        field_values.reserve(field_count);
        std::vector<KvSpan> field_ranges;
        field_ranges.reserve(specs.size());
        for (const OtherTrackInsertSpec& spec : specs) {
            const std::uint64_t offset = static_cast<std::uint64_t>(field_names.size());
            auto append = [&](const std::string& name, const std::string& value) {
                field_names.push_back(name);
                field_values.push_back(value);
            };
            append("rowKind", "otherTrack.change");
            append("distance", spec.distance);
            append("method", spec.method);
            append("trackKey", spec.track_key);
            for (size_t index = 0; index < spec.parameters.size(); ++index) {
                append("parameter" + std::to_string(index), spec.parameters[index]);
            }
            field_ranges.push_back({
                offset,
                static_cast<std::uint64_t>(field_names.size()) - offset,
            });
            change_ids.push_back(spec.change_id);
        }
        fields.reserve(field_names.size());
        for (size_t index = 0; index < field_names.size(); ++index) {
            fields.push_back({utf8_view(field_names[index]), utf8_view(field_values[index])});
        }
        changes.resize(specs.size());
        for (size_t index = 0; index < specs.size(); ++index) {
            KvEditChange& change = changes[index];
            change.change_id = utf8_view(change_ids[index]);
            change.edit_id = utf8_view(change_ids[index]);
            change.operation = KV_EDIT_INSERT;
            change.fields = field_ranges[index];
            change.target_file_path = utf8_view(target_file);
        }
        batch = {
            changes.empty() ? nullptr : changes.data(),
            static_cast<std::uint64_t>(changes.size()),
            fields.empty() ? nullptr : fields.data(),
            static_cast<std::uint64_t>(fields.size()),
        };
    }
};

struct OwnTrackInsertSpec {
    std::string change_id;
    std::string row_kind;
    std::string method;
    std::string distance;
    std::string radius;
    std::string cant;
    std::string gradient;
};

struct OwnTrackInsertBatch {
    std::string target_file;
    std::vector<std::string> change_ids;
    std::vector<std::string> field_names;
    std::vector<std::string> field_values;
    std::vector<KvEditField> fields;
    std::vector<KvEditChange> changes;
    KvEditBatch batch{};

    OwnTrackInsertBatch(std::string target,
                        const std::vector<OwnTrackInsertSpec>& specs)
        : target_file(std::move(target)) {
        size_t field_count = 0;
        for (const OwnTrackInsertSpec& spec : specs) {
            field_count += 3 + (!spec.radius.empty()) + (!spec.cant.empty()) +
                (!spec.gradient.empty());
        }
        change_ids.reserve(specs.size());
        field_names.reserve(field_count);
        field_values.reserve(field_count);
        std::vector<KvSpan> field_ranges;
        field_ranges.reserve(specs.size());
        for (const OwnTrackInsertSpec& spec : specs) {
            const std::uint64_t offset = static_cast<std::uint64_t>(field_names.size());
            auto append = [&](const char* name, const std::string& value) {
                field_names.emplace_back(name);
                field_values.push_back(value);
            };
            append("rowKind", spec.row_kind);
            append("distance", spec.distance);
            append("method", spec.method);
            if (!spec.radius.empty()) append("radius", spec.radius);
            if (!spec.cant.empty()) append("cant", spec.cant);
            if (!spec.gradient.empty()) append("gradient", spec.gradient);
            field_ranges.push_back({
                offset,
                static_cast<std::uint64_t>(field_names.size()) - offset,
            });
            change_ids.push_back(spec.change_id);
        }
        fields.reserve(field_names.size());
        for (size_t index = 0; index < field_names.size(); ++index) {
            fields.push_back({utf8_view(field_names[index]), utf8_view(field_values[index])});
        }
        changes.resize(specs.size());
        for (size_t index = 0; index < specs.size(); ++index) {
            KvEditChange& change = changes[index];
            change.change_id = utf8_view(change_ids[index]);
            change.edit_id = utf8_view(change_ids[index]);
            change.operation = KV_EDIT_INSERT;
            change.fields = field_ranges[index];
            change.target_file_path = utf8_view(target_file);
        }
        batch = {
            changes.empty() ? nullptr : changes.data(),
            static_cast<std::uint64_t>(changes.size()),
            fields.empty() ? nullptr : fields.data(),
            static_cast<std::uint64_t>(fields.size()),
        };
    }
};

struct RepeaterTrimBatch {
    std::string change_update_id = "typed-contract-repeater-trim";
    std::string change_delete_id = "typed-contract-repeater-delete-end";
    std::string update_edit_id;
    std::string delete_edit_id;
    std::string source_hash;
    std::string field_name = "method";
    std::string field_value = "End";
    KvEditField field{};
    std::array<KvEditChange, 2> changes{};
    KvEditBatch batch{};

    RepeaterTrimBatch(std::string update_id, std::string delete_id, std::string hash)
        : update_edit_id(std::move(update_id)), delete_edit_id(std::move(delete_id)),
          source_hash(std::move(hash)) {
        field = KvEditField{utf8_view(field_name), utf8_view(field_value)};
        changes[0].change_id = utf8_view(change_update_id);
        changes[0].edit_id = utf8_view(update_edit_id);
        changes[0].operation = KV_EDIT_UPDATE;
        changes[0].fields = KvSpan{0, 1};
        changes[0].expected_source_hash = utf8_view(source_hash);
        changes[1].change_id = utf8_view(change_delete_id);
        changes[1].edit_id = utf8_view(delete_edit_id);
        changes[1].operation = KV_EDIT_DELETE;
        changes[1].expected_source_hash = utf8_view(source_hash);
        batch = KvEditBatch{changes.data(), changes.size(), &field, 1};
    }
};

void validate_report(const KvEditReportSnapshot& report) {
    check(report.version == KV_EDIT_REPORT_SNAPSHOT_VERSION, "report version");
    check(report.structure_size == sizeof(KvEditReportSnapshot), "report structure size");
    check(ref_valid(report.string_data, report.string_size,
                    report.validation_fingerprint),
          "report fingerprint bounds");
    check(pointer_count_valid(report.string_refs, report.string_ref_count), "report refs");
    check(pointer_count_valid(report.boundaries, report.boundary_count), "report boundaries");
    check(pointer_count_valid(report.changed_files, report.changed_file_count), "changed files");
    check(pointer_count_valid(report.committed_files, report.committed_file_count),
          "committed files");
    check(pointer_count_valid(report.committed_rows, report.committed_row_count),
          "committed rows");
    check(pointer_count_valid(report.warnings, report.warning_count), "warnings");
    check(pointer_count_valid(report.blocking_errors, report.blocking_error_count),
          "blocking errors");
    check(pointer_count_valid(report.resolution_requests, report.resolution_request_count),
          "resolution requests");
    check(pointer_count_valid(report.preview_snippets, report.preview_snippet_count),
          "preview snippets");
    for (std::uint64_t i = 0; i < report.resolution_request_count; ++i) {
        check(span_valid(report.resolution_requests[i].include_stack,
                         report.string_ref_count),
              "resolution include stack");
        check(span_valid(report.resolution_requests[i].affected_edit_ids,
                         report.string_ref_count),
              "resolution affected ids");
        check(span_valid(report.resolution_requests[i].allowed_boundaries,
                         report.boundary_count),
              "resolution boundaries");
    }
}

const KvStructurePutRow* find_structure(const KvMapSnapshot& snapshot,
                                        std::string_view edit_id) {
    for (std::uint64_t i = 0; i < snapshot.structure_put_count; ++i) {
        const KvStructurePutRow& row = snapshot.structure_puts[i];
        if (arena_view(snapshot.string_data, snapshot.string_size,
                       row.metadata.edit_id) == edit_id) return &row;
    }
    return nullptr;
}

const KvMapSound3DRow* find_map_sound3d(const KvMapSnapshot& snapshot,
                                        std::string_view edit_id) {
    for (std::uint64_t i = 0; i < snapshot.map_sound_3d_count; ++i) {
        const KvMapSound3DRow& row = snapshot.map_sounds_3d[i];
        if (arena_view(snapshot.string_data, snapshot.string_size,
                       row.metadata.edit_id) == edit_id) {
            return &row;
        }
    }
    return nullptr;
}

const KvRepeaterRow* find_repeater(const KvMapSnapshot& snapshot,
                                   std::string_view edit_id) {
    for (std::uint64_t i = 0; i < snapshot.repeater_count; ++i) {
        const KvRepeaterRow& row = snapshot.repeaters[i];
        if (arena_view(snapshot.string_data, snapshot.string_size,
                       row.metadata.edit_id) == edit_id) {
            return &row;
        }
    }
    return nullptr;
}

const KvOtherTrackChangeRow* find_other_track_change(
    const KvMapSnapshot& snapshot, std::string_view edit_id) {
    for (std::uint64_t i = 0; i < snapshot.other_track_change_count; ++i) {
        const KvOtherTrackChangeRow& row = snapshot.other_track_changes[i];
        if (arena_view(snapshot.string_data, snapshot.string_size,
                       row.metadata.edit_id) == edit_id) {
            return &row;
        }
    }
    return nullptr;
}

bool string_track_key_equals(const KvMapSnapshot& snapshot,
                             const KvValue& key, std::string_view expected) {
    return key.kind == KV_VALUE_STRING &&
        arena_view(snapshot.string_data, snapshot.string_size,
                   key.string_value) == expected;
}

void check_coordinate_offset_method_conversions(const std::string& map_path) {
    const std::vector<std::pair<std::string, std::string>> zero_coordinates = {
        {"x", "0"}, {"y", "0"}, {"z", "0"},
        {"rx", "0"}, {"ry", "0"}, {"rz", "0"}
    };

    {
        MapHandle handle(kv_load_map_ex(
            map_path.c_str(), 25.0, KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
        check(handle.value != nullptr, "Structure offset conversion load");
        if (!handle.value) return;

        KvMapSnapshot baseline{};
        check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                  &baseline, sizeof(baseline)) != 0 &&
                  baseline.structure_put_count > 0,
              "Structure offset conversion baseline");
        if (baseline.structure_put_count == 0) return;
        const KvStructurePutRow& source_row = baseline.structure_puts[0];
        const std::string edit_id = map_string(baseline, source_row.metadata.edit_id);
        const KvSourceFileRow& source =
            baseline.source_files[source_row.metadata.source_file_index];
        const std::string source_hash = map_string(baseline, source.source_hash);
        const std::string source_path = map_string(baseline, source.file_path);

        auto remove_fields = zero_coordinates;
        remove_fields.insert(remove_fields.begin(), {"method", "Put0"});
        MultiFieldUpdateBatch remove_offsets(
            "typed-contract-structure-remove-offsets", edit_id, source_hash,
            std::move(remove_fields));
        KvEditReportSnapshot remove_report{};
        check(kv_edit_apply_to_memory_typed(
                  handle.value, &remove_offsets.batch, &remove_report,
                  sizeof(remove_report)) != 0 && remove_report.ok &&
                  remove_report.full_reparse_ok,
              "Structure Put to Put0 conversion");
        KvMapSnapshot compact{};
        check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                  &compact, sizeof(compact)) != 0,
              "Structure Put0 conversion snapshot");
        const KvStructurePutRow* compact_row = find_structure(compact, edit_id);
        check(compact_row && map_string(compact, compact_row->method) == "Put0" &&
                  nearly_equal(compact_row->x, 0.0) &&
                  nearly_equal(compact_row->y, 0.0) &&
                  nearly_equal(compact_row->z, 0.0) &&
                  nearly_equal(compact_row->tilt, 0.0) &&
                  nearly_equal(compact_row->span, 25.0),
              "Structure Put0 conversion semantics");

        MultiFieldUpdateBatch add_offsets(
            "typed-contract-structure-add-offsets", edit_id, source_hash,
            {{"method", "Put"}});
        KvEditReportSnapshot add_report{};
        check(kv_edit_apply_to_memory_typed(
                  handle.value, &add_offsets.batch, &add_report,
                  sizeof(add_report)) != 0 && add_report.ok &&
                  add_report.full_reparse_ok,
              "Structure Put0 to Put conversion");
        KvMapSnapshot expanded{};
        check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                  &expanded, sizeof(expanded)) != 0,
              "Structure Put conversion snapshot");
        const KvStructurePutRow* expanded_row = find_structure(expanded, edit_id);
        check(expanded_row && map_string(expanded, expanded_row->method) == "Put" &&
                  nearly_equal(expanded_row->x, 0.0) &&
                  nearly_equal(expanded_row->y, 0.0) &&
                  nearly_equal(expanded_row->z, 0.0) &&
                  nearly_equal(expanded_row->tilt, 0.0) &&
                  nearly_equal(expanded_row->span, 25.0),
              "Structure Put conversion semantics");
        const char* source_text = kv_get_source_text(handle.value, source_path.c_str());
        check(source_text && std::string_view(source_text).find(
                  "Structure['pole'].Put('0',0,0,0,0,0,0,0,25);") !=
                  std::string_view::npos,
              "Structure conversion preserves compact-source arguments");
        kv_free_string(source_text);
    }

    {
        MapHandle handle(kv_load_map_ex(
            map_path.c_str(), 25.0, KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
        check(handle.value != nullptr, "Repeater offset conversion load");
        if (!handle.value) return;

        KvMapSnapshot baseline{};
        check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                  &baseline, sizeof(baseline)) != 0 &&
                  baseline.repeater_count > 0,
              "Repeater offset conversion baseline");
        if (baseline.repeater_count == 0) return;
        const KvRepeaterRow& source_row = baseline.repeaters[0];
        const std::string edit_id = map_string(baseline, source_row.metadata.edit_id);
        const KvSourceFileRow& source =
            baseline.source_files[source_row.metadata.source_file_index];
        const std::string source_hash = map_string(baseline, source.source_hash);
        const std::string source_path = map_string(baseline, source.file_path);

        MultiFieldUpdateBatch add_offsets(
            "typed-contract-repeater-add-offsets", edit_id, source_hash,
            {{"method", "Begin"}, {"x", "4"}, {"y", "5"}, {"z", "6"},
             {"rx", "1"}, {"ry", "2"}, {"rz", "3"}});
        KvEditReportSnapshot add_report{};
        check(kv_edit_apply_to_memory_typed(
                  handle.value, &add_offsets.batch, &add_report,
                  sizeof(add_report)) != 0 && add_report.ok &&
                  add_report.full_reparse_ok,
              "Repeater Begin0 to Begin conversion");
        KvMapSnapshot expanded{};
        check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                  &expanded, sizeof(expanded)) != 0,
              "Repeater Begin conversion snapshot");
        const KvRepeaterRow* expanded_row = find_repeater(expanded, edit_id);
        check(expanded_row && map_string(expanded, expanded_row->method) == "Begin" &&
                  nearly_equal(expanded_row->x, 4.0) &&
                  nearly_equal(expanded_row->y, 5.0) &&
                  nearly_equal(expanded_row->z, 6.0) &&
                  nearly_equal(expanded_row->rx, 1.0) &&
                  nearly_equal(expanded_row->ry, 2.0) &&
                  nearly_equal(expanded_row->rz, 3.0) &&
                  nearly_equal(expanded_row->tilt, 1.0) &&
                  nearly_equal(expanded_row->span, 25.0) &&
                  nearly_equal(expanded_row->interval, 5.0) &&
                  expanded_row->structure_keys.count == 1,
              "Repeater Begin conversion semantics");

        auto remove_fields = zero_coordinates;
        remove_fields.insert(remove_fields.begin(), {"method", "Begin0"});
        MultiFieldUpdateBatch remove_offsets(
            "typed-contract-repeater-remove-offsets", edit_id, source_hash,
            std::move(remove_fields));
        KvEditReportSnapshot remove_report{};
        check(kv_edit_apply_to_memory_typed(
                  handle.value, &remove_offsets.batch, &remove_report,
                  sizeof(remove_report)) != 0 && remove_report.ok &&
                  remove_report.full_reparse_ok,
              "Repeater Begin to Begin0 conversion");
        KvMapSnapshot compact{};
        check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                  &compact, sizeof(compact)) != 0,
              "Repeater Begin0 conversion snapshot");
        const KvRepeaterRow* compact_row = find_repeater(compact, edit_id);
        check(compact_row && map_string(compact, compact_row->method) == "Begin0" &&
                  nearly_equal(compact_row->x, 0.0) &&
                  nearly_equal(compact_row->y, 0.0) &&
                  nearly_equal(compact_row->z, 0.0) &&
                  nearly_equal(compact_row->tilt, 1.0) &&
                  nearly_equal(compact_row->span, 25.0) &&
                  nearly_equal(compact_row->interval, 5.0) &&
                  compact_row->structure_keys.count == 1,
              "Repeater Begin0 conversion semantics");
        const char* source_text = kv_get_source_text(handle.value, source_path.c_str());
        check(source_text && std::string_view(source_text).find(
                  "Repeater['rail'].Begin0('1',1,25,5,'rail-a');") !=
                  std::string_view::npos,
              "Repeater conversion preserves compact-source arguments");
        kv_free_string(source_text);
    }
}

bool edit_report_has_error_prefix(const KvEditReportSnapshot& report,
                                  std::string_view prefix) {
    if (!report.blocking_errors) return false;
    for (std::uint64_t index = 0; index < report.blocking_error_count; ++index) {
        const std::string_view error = arena_view(
            report.string_data, report.string_size,
            report.blocking_errors[index]);
        if (error.size() >= prefix.size() &&
            error.substr(0, prefix.size()) == prefix) {
            return true;
        }
    }
    return false;
}

bool edit_report_has_error_containing(const KvEditReportSnapshot& report,
                                      std::string_view text) {
    if (!report.blocking_errors) return false;
    for (std::uint64_t index = 0; index < report.blocking_error_count; ++index) {
        const std::string_view error = arena_view(
            report.string_data, report.string_size,
            report.blocking_errors[index]);
        if (error.find(text) != std::string_view::npos) return true;
    }
    return false;
}

bool edit_report_has_resolution_reason(const KvEditReportSnapshot& report,
                                       std::string_view reason) {
    if (!report.resolution_requests) return false;
    for (std::uint64_t index = 0; index < report.resolution_request_count; ++index) {
        if (arena_view(report.string_data, report.string_size,
                       report.resolution_requests[index].reason) == reason) {
            return true;
        }
    }
    return false;
}

const KvStationListRow* find_station_list_row(const KvMapSnapshot& snapshot,
                                              std::string_view edit_id) {
    for (std::uint64_t i = 0; i < snapshot.station_list_count; ++i) {
        const KvStationListRow& row = snapshot.station_list[i];
        if (arena_view(snapshot.string_data, snapshot.string_size,
                       row.metadata.edit_id) == edit_id) {
            return &row;
        }
    }
    return nullptr;
}

const KvSignalAspectRow* find_signal_aspect(const KvMapSnapshot& snapshot,
                                            std::string_view edit_id) {
    for (std::uint64_t i = 0; i < snapshot.signal_aspect_count; ++i) {
        const KvSignalAspectRow& row = snapshot.signal_aspects[i];
        if (arena_view(snapshot.string_data, snapshot.string_size,
                       row.metadata.edit_id) == edit_id) {
            return &row;
        }
    }
    return nullptr;
}

const KvSignalAspectRow* find_signal_aspect_key(const KvMapSnapshot& snapshot,
                                                std::string_view key) {
    for (std::uint64_t i = 0; i < snapshot.signal_aspect_count; ++i) {
        const KvSignalAspectRow& row = snapshot.signal_aspects[i];
        if (arena_view(snapshot.string_data, snapshot.string_size,
                       row.signal_aspect_key) == key) {
            return &row;
        }
    }
    return nullptr;
}

void linear_continue_cursor_contract() {
    struct Value {
        bool continuation;
        size_t* visits;
        bool is_continue() const {
            ++*visits;
            return continuation;
        }
    };
    struct Event {
        double distance;
        std::string_view key;
        Value value;
    };
    constexpr size_t run = 4096;
    size_t visits = 0;
    std::vector<Event> events;
    events.reserve(run);
    for (size_t index = 0; index < run; ++index) {
        events.push_back({static_cast<double>(index), "radius", {index != 1, &visits}});
    }
    own_track_geometry::TrackPointer cursor(events, "radius");
    cursor.seeknext();
    check(cursor.last_value() == -1, "leading Continue preserves the initial value");
    while (cursor.last() < static_cast<int>(run / 2)) cursor.seeknext();
    own_track_geometry::TrackPointer restored(events, "radius", cursor.last(), cursor.last_value());
    while (restored.next() >= 0) restored.seeknext();
    check(restored.last_value() == 1 && visits == run, "Continue checkpoint restores the explicit origin in linear work");
}

int geometry_projection_contract() {
    linear_continue_cursor_contract();
    auto write_map = [](TempFixture& fixture, std::string_view body) {
        std::ofstream map(fixture.map_path, std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\n" << body;
    };
    auto load_snapshot = [](MapHandle& handle, KvMapSnapshot& snapshot) {
        return handle.value && kv_get_map_snapshot(
            handle.value, KV_MAP_SNAPSHOT_VERSION, &snapshot, sizeof(snapshot));
    };

    TempFixture level_fixture;
    write_map(level_fixture, "0;\n100;\n");
    MapHandle level_handle(kv_load_map_ex(
        level_fixture.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
    KvMapSnapshot level{};
    check(load_snapshot(level_handle, level), "level projection map loads");
    const double* level_end = buffer_row_at_distance(level.own_track_geometry, 100.0);
    check(level_end != nullptr, "level projection endpoint exists");
    if (level_end) {
        check(level.own_track_geometry.cols == 11, "level geometry column contract");
        check(level_end[1] == 100.0 && level_end[2] == 0.0 &&
                  level_end[3] == 0.0 && level_end[4] == 0.0,
              "zero gradient preserves exact plan geometry");
    }

    TempFixture signed_fixture;
    write_map(signed_fixture,
              "0;\n"
              "Gradient.Begin(1000);\n"
              "100;\n"
              "Gradient.Begin(-1000);\n"
              "200;\n");
    MapHandle signed_handle(kv_load_map_ex(
        signed_fixture.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
    KvMapSnapshot signed_snapshot{};
    check(load_snapshot(signed_handle, signed_snapshot),
          "signed gradient projection map loads");
    const double* positive_end = buffer_row_at_distance(
        signed_snapshot.own_track_geometry, 100.0);
    const double* negative_end = buffer_row_at_distance(
        signed_snapshot.own_track_geometry, 200.0);
    check(positive_end && negative_end, "signed gradient endpoints exist");
    const double diagonal = 100.0 / std::sqrt(2.0);
    if (positive_end && negative_end) {
        check(nearly_equal(positive_end[1], diagonal),
              "positive gradient shortens plan projection");
        check(nearly_equal(positive_end[3], diagonal),
              "positive gradient raises elevation");
        check(nearly_equal(negative_end[1] - positive_end[1], diagonal),
              "negative gradient has the same plan shortening");
        check(nearly_equal(negative_end[3], 0.0),
              "negative gradient reverses the elevation component");
    }

    TempFixture curve_fixture;
    write_map(curve_fixture,
              "0;\n"
              "Gradient.Begin(1000);\n"
              "Curve.Begin(100);\n"
              "Track['offset'].Position(4,0);\n"
              "100;\n");
    MapHandle curve_handle(kv_load_map_ex(
        curve_fixture.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
    KvMapSnapshot curve{};
    check(load_snapshot(curve_handle, curve), "sloped curve projection map loads");
    const double* curve_end = buffer_row_at_distance(curve.own_track_geometry, 100.0);
    check(curve_end != nullptr, "sloped curve endpoint exists");
    const double curve_angle = diagonal / 100.0;
    if (curve_end) {
        check(nearly_equal(curve_end[1], 100.0 * std::sin(curve_angle)),
              "sloped circular curve uses projected arc length for x");
        check(nearly_equal(curve_end[2], 100.0 * (1.0 - std::cos(curve_angle))),
              "sloped circular curve uses projected arc length for y");
        check(nearly_equal(curve_end[3], diagonal),
              "sloped circular curve preserves elevation");
        check(nearly_equal(curve_end[4], curve_angle),
              "sloped circular curve direction follows projected arc length");
        check(nearly_equal(curve_end[5], 100.0),
              "sloped circular curve preserves radius");
    }
    check(curve.other_track_count == 1, "sloped curve other track exists");
    const double* other_end = curve.other_track_count == 1
        ? buffer_row_at_distance(curve.other_tracks[0].points, 100.0)
        : nullptr;
    check(other_end != nullptr, "sloped curve other-track endpoint exists");
    if (curve_end && other_end) {
        check(nearly_equal(other_end[1], curve_end[1] - 4.0 * std::sin(curve_angle)) &&
                  nearly_equal(other_end[2], curve_end[2] + 4.0 * std::cos(curve_angle)),
              "other track derives its plan position from projected own track");
        check(nearly_equal(other_end[3], curve_end[3]),
              "other track derives its elevation from projected own track");
    }

    check(curve_handle.value && kv_generate_scene_geometry(
              curve_handle.value, 25.0, 1.0, 7.0, 1.0, 0.01),
          "sloped curve scene geometry generates");
    KvSceneGeometrySnapshot curve_scene{};
    check(curve_handle.value && kv_get_scene_geometry_snapshot(
              curve_handle.value, KV_SCENE_GEOMETRY_SNAPSHOT_VERSION,
              &curve_scene, sizeof(curve_scene)),
          "sloped curve scene snapshot is available");
    const double* scene_curve_end = buffer_row_at_distance(curve_scene.own_track, 100.0);
    check(scene_curve_end != nullptr, "scene sloped-curve endpoint exists");
    if (curve_end && scene_curve_end) {
        check(nearly_equal(scene_curve_end[1], curve_end[1]) &&
                  nearly_equal(scene_curve_end[2], curve_end[2]) &&
                  nearly_equal(scene_curve_end[3], curve_end[3]) &&
                  nearly_equal(scene_curve_end[4], curve_end[4]),
              "regular and scene own-track projections agree");
    }
    check(curve_scene.other_track_count == 1,
          "scene sloped-curve other track exists");
    const double* scene_other_end = curve_scene.other_track_count == 1
        ? buffer_row_at_distance(curve_scene.other_tracks[0].points, 100.0)
        : nullptr;
    if (other_end && scene_other_end) {
        check(nearly_equal(scene_other_end[1], other_end[1]) &&
                  nearly_equal(scene_other_end[2], other_end[2]) &&
                  nearly_equal(scene_other_end[3], other_end[3]),
              "regular and scene other-track projections agree");
    } else {
        check(false, "scene sloped-curve other-track endpoint exists");
    }

    TempFixture transition_fixture;
    write_map(transition_fixture,
              "0;\n"
              "Gradient.BeginTransition();\n"
              "Curve.BeginTransition();\n"
              "100;\n"
              "Gradient.Begin(1000);\n"
              "Curve.Begin(100);\n");
    MapHandle transition_25_handle(kv_load_map_ex(
        transition_fixture.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
    MapHandle transition_7_handle(kv_load_map_ex(
        transition_fixture.path_utf8().c_str(), 7.0, KV_LOAD_PREVIEW));
    KvMapSnapshot transition_25{};
    KvMapSnapshot transition_7{};
    check(load_snapshot(transition_25_handle, transition_25) &&
              load_snapshot(transition_7_handle, transition_7),
          "combined transition maps load at both control-point intervals");
    const double* transition_25_end = buffer_row_at_distance(
        transition_25.own_track_geometry, 100.0);
    const double* transition_7_end = buffer_row_at_distance(
        transition_7.own_track_geometry, 100.0);
    check(transition_25_end && transition_7_end,
          "combined transition endpoints exist");
    const double half_angle = std::atan(1.0) * 0.5;
    const double transition_scale = std::sin(half_angle) / half_angle;
    const double transition_horizontal =
        100.0 * std::cos(half_angle) * transition_scale;
    const double transition_vertical =
        100.0 * std::sin(half_angle) * transition_scale;
    if (transition_25_end && transition_7_end) {
        check(nearly_equal(transition_25_end[3], transition_vertical),
              "vertical transition elevation matches analytic integral");
        check(nearly_equal(transition_25_end[4], transition_horizontal / 200.0),
              "lateral transition direction uses projected transition length");
        check(nearly_equal(transition_25_end[5], 100.0) &&
                  nearly_equal(transition_25_end[6], 1000.0),
              "combined transition reaches requested radius and gradient");
        bool interval_independent = true;
        for (size_t column = 1; column <= 6; ++column) {
            interval_independent = interval_independent && nearly_equal(
                transition_25_end[column], transition_7_end[column], 1e-8);
        }
        check(interval_independent,
              "combined projection endpoint is independent of control-point interval");
    }

    std::cout << "gradient projection contract "
              << (failures ? "FAIL" : "PASS") << '\n';
    return failures;
}

repeater_linkage::Linkage snapshot_repeater_linkage(const KvMapSnapshot& snapshot) {
    std::vector<repeater_linkage::Event> events;
    for (std::uint64_t index = 0; index < snapshot.repeater_count; ++index) {
        const auto& row = snapshot.repeaters[index];
        events.push_back({static_cast<size_t>(index), row.distance,
            static_cast<double>(row.order), map_string(snapshot, row.repeater_key.string_value),
            map_string(snapshot, row.method) == "End" ? repeater_linkage::EventKind::End
                                                      : repeater_linkage::EventKind::Begin});
    }
    return repeater_linkage::pair_linkage(std::move(events));
}

void repeater_linkage_boundary_contract() {
    using repeater_linkage::Event;
    using repeater_linkage::EventKind;
    const repeater_linkage::Linkage linkage = repeater_linkage::pair_linkage({
        Event{0, 0.0, 0.0, "rail", EventKind::Begin},
        Event{1, 100.0, 1.0, "rail", EventKind::Begin},
        Event{2, 100.0, 2.0, "rail", EventKind::End},
    });
    check(linkage.chains.size() == 1 && linkage.segments.size() == 2,
          "Repeater same-distance Begin then End closes the active chain");
    if (linkage.chains.size() == 1 && linkage.segments.size() == 2) {
        check(linkage.chains[0].end_source_index &&
                  *linkage.chains[0].end_source_index == 2 &&
                  linkage.chains[0].begin_source_indices.size() == 2 &&
                  linkage.segments[1].begin_distance == 100.0 &&
                  linkage.segments[1].end_distance == 100.0,
              "Repeater zero-length segment retains its source and explicit End");
    }
    const auto restarted = repeater_linkage::pair_linkage({
        Event{0, 0, 0, "rail", EventKind::Begin},
        Event{1, 100, 1, "rail", EventKind::End},
        Event{2, 100, 2, "rail", EventKind::Begin},
        Event{3, 100, 3, "rail", EventKind::Begin},
    });
    check(restarted.chains.size() == 2 && restarted.segments.size() == 3 &&
              restarted.segments[1].end_distance == 100 &&
              restarted.segments[2].boundary_kind == repeater_linkage::BoundaryKind::Open,
          "Repeater End then Begins restarts with the last Begin active");
    if (restarted.chains.size() == 2) {
        check(!repeater_linkage::half_open_intervals_overlap(
                  restarted.chains[0], restarted.chains[1]),
              "Repeater touching half-open intervals do not overlap");
        auto empty = restarted.chains[1];
        empty.end_distance = empty.begin_distance;
        auto enclosing = restarted.chains[0];
        enclosing.end_distance = 200;
        check(!repeater_linkage::half_open_intervals_overlap(empty, enclosing) &&
                  !repeater_linkage::half_open_intervals_overlap(enclosing, empty),
              "Repeater empty intervals never overlap");
    }

    TempFixture fixture;
    {
        std::ofstream root(fixture.map_path, std::ios::binary | std::ios::trunc);
        root << "BveTs Map 2.02:utf-8\r\n"
                "$d=7; $d; Repeater['rail'].Begin0(0,0,0,30,'A','B');\r\n"
                "100; Repeater['rail'].Begin0(0,0,0,10,'C');\r\n"
                "include 'repeater-order.txt';\r\n"
                "Repeater['rail'].Begin0(0,0,0,20,'D'); # last wins\r\n"
                "200; Repeater['rail'].End();\r\n";
        std::ofstream child(fixture.directory / "repeater-order.txt", std::ios::binary);
        child << "BveTs Map 2.02:utf-8\r\n100; Repeater['rail'].End();\r\n";
    }
    MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25,
                                   KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    KvMapSnapshot snapshot{};
    const bool loaded = handle.value && kv_get_map_snapshot(handle.value,
        KV_MAP_SNAPSHOT_VERSION, &snapshot, sizeof(snapshot));
    check(loaded, "Repeater Include-order fixture load");
    if (loaded) {
        const auto linked = snapshot_repeater_linkage(snapshot);
        check(linked.chains.size() == 2 && linked.segments.size() == 3 &&
                  linked.segments[0].begin_distance == 7 &&
                  linked.segments[0].end_distance == 100 &&
                  linked.segments[1].end_distance == 100 &&
                  linked.segments[2].end_distance == 200,
              "Repeater Include expansion preserves same-distance global parse order");
        if (linked.segments.size() != 3) return;
        const auto& zero = snapshot.repeaters[linked.segments[1].begin_source_index];
        const std::string edit_id = map_string(snapshot, zero.metadata.edit_id);
        const std::string source_hash = map_string(snapshot,
            snapshot.source_files[zero.metadata.source_file_index].source_hash);
        UpdateBatch move(edit_id, source_hash, "150", "distance");
        KvEditReportSnapshot rejected{};
        check(kv_edit_dry_run_typed(handle.value, &move.batch, &rejected, sizeof(rejected)) &&
                  !rejected.ok && rejected.non_target_changed_count != 0 &&
                  edit_report_has_error_prefix(rejected,
                      "full reparse changed a non-target Repeater boundary"),
              "Moving a zero-length Begin cannot truncate a non-target segment");

        const auto read_root = [&]() {
            std::ifstream input(fixture.map_path, std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(input), {});
        };
        const std::string original = read_root();
        UpdateBatch edit(edit_id, source_hash, "5", "span");
        KvEditReportSnapshot applied{};
        check(kv_edit_apply_to_memory_typed(handle.value, &edit.batch, &applied, sizeof(applied)) &&
                  applied.ok && read_root() == original,
              "Zero-length Begin remains editable without disk writes");
        check(kv_edit_reset_memory(handle.value), "Zero-length Begin Reset");
        check(kv_edit_apply_to_memory_typed(handle.value, &edit.batch, &applied, sizeof(applied)) &&
                  applied.ok, "Zero-length Begin reapply after Reset");
        KvEditReportSnapshot saved{};
        check(kv_edit_commit_typed(handle.value, &saved, sizeof(saved)) && saved.ok,
              "Zero-length Begin Save in temporary fixture");
        MapHandle reloaded(kv_load_map_ex(fixture.path_utf8().c_str(), 25,
                                         KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
        KvMapSnapshot committed{};
        if (reloaded.value && kv_get_map_snapshot(reloaded.value, KV_MAP_SNAPSHOT_VERSION,
                                                  &committed, sizeof(committed))) {
            const auto restored = snapshot_repeater_linkage(committed);
            const auto* row = find_repeater(committed, edit_id);
            check(row && row->span == 5 && restored.segments.size() == 3 &&
                      restored.segments[1].begin_distance == 100 &&
                      restored.segments[1].end_distance == 100,
                  "Zero-length identity and Include ordering survive Save/reload");
        } else check(false, "Zero-length Begin reload");
        std::string expected = original;
        const std::string original_begin = "Begin0(0,0,0,10,'C')";
        const auto offset = expected.find(original_begin);
        if (offset != std::string::npos) {
            expected.replace(offset, original_begin.size(), "Begin0(0,0,5,10,'C')");
        }
        check(read_root() == expected,
              "Zero-length edit preserves expressions, comments, UTF-8 and CRLF");
    }
}

void other_track_key_edit_contract() {
    OtherTrackRenameFixture fixture;
    MapHandle handle(kv_load_map_ex(
        fixture.path_utf8().c_str(), 25.0,
        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    check(handle.value != nullptr, "other-track key rename fixture load");
    if (!handle.value) return;

    KvMapSnapshot baseline{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &baseline, sizeof(baseline)) != 0,
          "other-track key rename baseline snapshot");
    std::vector<std::pair<std::string, std::string>> targets;
    for (std::uint64_t index = 0;
         index < baseline.other_track_change_count; ++index) {
        const KvOtherTrackChangeRow& row = baseline.other_track_changes[index];
        if (!string_track_key_equals(baseline, row.track_key, "target")) continue;
        check(row.metadata.source_file_index < baseline.source_file_count,
              "other-track key rename source index");
        if (row.metadata.source_file_index >= baseline.source_file_count) continue;
        targets.emplace_back(
            map_string(baseline, row.metadata.edit_id),
            map_string(
                baseline,
                baseline.source_files[row.metadata.source_file_index].source_hash));
    }
    check(targets.size() == 5,
          "other-track key rename fixture has all root and Include targets");
    if (targets.size() != 5) return;

    OtherTrackKeyBatch incomplete({targets.front()}, "renamed");
    KvEditReportSnapshot incomplete_report{};
    check(kv_edit_dry_run_typed(
              handle.value, &incomplete.batch, &incomplete_report,
              sizeof(incomplete_report)) != 0,
          "other-track incomplete key rename dry-run call");
    validate_report(incomplete_report);
    check(!incomplete_report.ok && edit_report_has_error_prefix(
              incomplete_report,
              "Other-track key rename must update every statement in the track"),
          "other-track incomplete key rename rejected");

    OtherTrackKeyBatch conflict(targets, "BLOCKER");
    KvEditReportSnapshot conflict_report{};
    check(kv_edit_dry_run_typed(
              handle.value, &conflict.batch, &conflict_report,
              sizeof(conflict_report)) != 0,
          "other-track conflicting key rename dry-run call");
    validate_report(conflict_report);
    check(!conflict_report.ok && edit_report_has_error_prefix(
              conflict_report, "Other-track key already exists in map"),
          "other-track distant case-insensitive duplicate rename rejected");

    OtherTrackKeyBatch string_numeric_distinct(targets, "'7'");
    KvEditReportSnapshot distinct_report{};
    check(kv_edit_dry_run_typed(
              handle.value, &string_numeric_distinct.batch, &distinct_report,
              sizeof(distinct_report)) != 0 && distinct_report.ok &&
              distinct_report.full_reparse_ok &&
              distinct_report.non_target_changed_count == 0,
          "other-track string and numeric keys remain distinct");

    OtherTrackKeyBatch rename(targets, "renamed");
    KvEditReportSnapshot dry_report{};
    check(kv_edit_dry_run_typed(
              handle.value, &rename.batch, &dry_report,
              sizeof(dry_report)) != 0 && dry_report.ok &&
              dry_report.full_reparse_ok && dry_report.update_count == 5 &&
              dry_report.changed_file_count == 2 &&
              dry_report.non_target_changed_count == 0,
          "other-track whole-key rename dry run");

    KvEditReportSnapshot applied_report{};
    check(kv_edit_apply_to_memory_typed(
              handle.value, &rename.batch, &applied_report,
              sizeof(applied_report)) != 0 && applied_report.ok &&
              applied_report.full_reparse_ok &&
              applied_report.non_target_changed_count == 0,
          "other-track whole-key apply-to-memory");
    KvMapSnapshot applied{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &applied, sizeof(applied)) != 0,
          "other-track renamed snapshot");
    for (const auto& target : targets) {
        const KvOtherTrackChangeRow* row =
            find_other_track_change(applied, target.first);
        check(row && string_track_key_equals(applied, row->track_key, "renamed"),
              "other-track target has renamed key and stable edit id");
    }
    check(applied.structure_put_count == 1 &&
              string_track_key_equals(
                  applied, applied.structure_puts[0].track_key, "target") &&
              applied.signal_put_count == 1 &&
              string_track_key_equals(
                  applied, applied.signal_puts[0].track_key, "target") &&
              applied.repeater_count == 1 &&
              string_track_key_equals(
                  applied, applied.repeaters[0].track_key, "target"),
          "other-track dependent map elements retain the old track key");

    check(kv_edit_reset_memory(handle.value) != 0,
          "other-track whole-key reset");
    KvMapSnapshot reset{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &reset, sizeof(reset)) != 0,
          "other-track whole-key reset snapshot");
    for (const auto& target : targets) {
        const KvOtherTrackChangeRow* row =
            find_other_track_change(reset, target.first);
        check(row && string_track_key_equals(reset, row->track_key, "target"),
              "other-track reset restores original key and edit id");
    }

    KvEditReportSnapshot reapplied_report{};
    check(kv_edit_apply_to_memory_typed(
              handle.value, &rename.batch, &reapplied_report,
              sizeof(reapplied_report)) != 0 && reapplied_report.ok,
          "other-track whole-key second apply before commit");
    KvEditReportSnapshot commit_report{};
    check(kv_edit_commit_typed(
              handle.value, &commit_report, sizeof(commit_report)) != 0 &&
              commit_report.ok && commit_report.full_reparse_ok &&
              commit_report.changed_file_count == 2,
          "other-track whole-key commit across root and Include");

    MapHandle reloaded(kv_load_map_ex(
        fixture.path_utf8().c_str(), 25.0,
        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    check(reloaded.value != nullptr, "other-track whole-key reload");
    if (!reloaded.value) return;
    KvMapSnapshot reloaded_snapshot{};
    check(kv_get_map_snapshot(
              reloaded.value, KV_MAP_SNAPSHOT_VERSION,
              &reloaded_snapshot, sizeof(reloaded_snapshot)) != 0,
          "other-track whole-key reload snapshot");
    for (const auto& target : targets) {
        const KvOtherTrackChangeRow* row =
            find_other_track_change(reloaded_snapshot, target.first);
        check(row && string_track_key_equals(
                  reloaded_snapshot, row->track_key, "renamed"),
              "other-track committed key and stable edit id reload");
    }
    check(reloaded_snapshot.structure_put_count == 1 &&
              string_track_key_equals(
                  reloaded_snapshot,
                  reloaded_snapshot.structure_puts[0].track_key, "target") &&
              reloaded_snapshot.signal_put_count == 1 &&
              string_track_key_equals(
                  reloaded_snapshot,
                  reloaded_snapshot.signal_puts[0].track_key, "target") &&
              reloaded_snapshot.repeater_count == 1 &&
              string_track_key_equals(
                  reloaded_snapshot,
                  reloaded_snapshot.repeaters[0].track_key, "target"),
          "other-track dependency keys remain unchanged after commit/reload");

    std::ifstream root_source(fixture.map_path, std::ios::binary);
    const std::string root_text{
        std::istreambuf_iterator<char>(root_source),
        std::istreambuf_iterator<char>()};
    std::ifstream include_source(fixture.include_path, std::ios::binary);
    const std::string include_text{
        std::istreambuf_iterator<char>(include_source),
        std::istreambuf_iterator<char>()};
    check(root_text.find(
              "Track['renamed'].Position(3.8, 0); # preserve root layout") !=
              std::string::npos &&
          root_text.find(
              "Structure['pole'].Put('target',1,2,3,0,0,0,0,25);") !=
              std::string::npos &&
          include_text.find(
              "Track['renamed'].Y.Interpolate(0.1); # preserve include layout") !=
              std::string::npos &&
          include_text.find("Track['renamed'].Cant.SetGauge(1.067);") !=
              std::string::npos,
          "other-track key-only writeback preserves source text and dependencies");
}

void repeater_key_edit_contract() {
    RepeaterRenameFixture fixture;
    MapHandle handle(kv_load_map_ex(
        fixture.path_utf8().c_str(), 25.0,
        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    check(handle.value != nullptr, "Repeater key rename fixture load");
    if (!handle.value) return;

    KvMapSnapshot baseline{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &baseline, sizeof(baseline)) != 0,
          "Repeater key rename baseline snapshot");
    std::vector<std::pair<std::string, std::string>> targets;
    for (std::uint64_t index = 0; index < baseline.repeater_count; ++index) {
        const KvRepeaterRow& row = baseline.repeaters[index];
        if (map_string(baseline, row.repeater_key.string_value) != "target") continue;
        check(row.metadata.source_file_index < baseline.source_file_count,
              "Repeater key rename source index");
        if (row.metadata.source_file_index >= baseline.source_file_count) continue;
        targets.emplace_back(
            map_string(baseline, row.metadata.edit_id),
            map_string(
                baseline,
                baseline.source_files[row.metadata.source_file_index].source_hash));
    }
    check(targets.size() == 3,
          "Repeater key rename fixture has first/middle/End targets");
    if (targets.size() != 3) return;

    RepeaterKeyBatch incomplete({targets.front()}, "renamed");
    KvEditReportSnapshot incomplete_report{};
    check(kv_edit_dry_run_typed(
              handle.value, &incomplete.batch, &incomplete_report,
              sizeof(incomplete_report)) != 0,
          "Repeater incomplete key rename dry-run call");
    validate_report(incomplete_report);
    check(!incomplete_report.ok && edit_report_has_error_prefix(
              incomplete_report,
              "Repeater key rename must update every statement in the chain"),
          "Repeater incomplete key rename rejected");

    RepeaterKeyBatch conflict(targets, "BLOCKER");
    KvEditReportSnapshot conflict_report{};
    check(kv_edit_dry_run_typed(
              handle.value, &conflict.batch, &conflict_report,
              sizeof(conflict_report)) != 0,
          "Repeater overlapping key rename dry-run call");
    validate_report(conflict_report);
    check(!conflict_report.ok && edit_report_has_error_prefix(
              conflict_report,
              "Repeater key overlaps another Repeater interval"),
          "Repeater case-insensitive overlapping rename rejected");

    RepeaterKeyBatch disjoint(targets, "distant");
    KvEditReportSnapshot disjoint_report{};
    check(kv_edit_dry_run_typed(
              handle.value, &disjoint.batch, &disjoint_report,
              sizeof(disjoint_report)) != 0 && disjoint_report.ok &&
              disjoint_report.full_reparse_ok &&
              disjoint_report.non_target_changed_count == 0,
          "Repeater disjoint same-name key rename allowed");

    RepeaterKeyBatch touching(targets, "shared");
    KvEditReportSnapshot dry_report{};
    check(kv_edit_dry_run_typed(
              handle.value, &touching.batch, &dry_report,
              sizeof(dry_report)) != 0 && dry_report.ok &&
              dry_report.full_reparse_ok && dry_report.update_count == 3 &&
              dry_report.non_target_changed_count == 0,
          "Repeater touching-interval key rename dry run");

    KvEditReportSnapshot applied_report{};
    check(kv_edit_apply_to_memory_typed(
              handle.value, &touching.batch, &applied_report,
              sizeof(applied_report)) != 0 && applied_report.ok &&
              applied_report.full_reparse_ok &&
              applied_report.non_target_changed_count == 0,
          "Repeater chain key apply-to-memory");
    KvMapSnapshot applied{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &applied, sizeof(applied)) != 0,
          "Repeater chain key applied snapshot");
    for (const auto& target : targets) {
        const KvRepeaterRow* row = find_repeater(applied, target.first);
        check(row && map_string(applied, row->repeater_key.string_value) == "shared",
              "Repeater chain member has renamed key");
    }

    check(kv_edit_reset_memory(handle.value) != 0,
          "Repeater chain key reset");
    KvMapSnapshot reset{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &reset, sizeof(reset)) != 0,
          "Repeater chain key reset snapshot");
    for (const auto& target : targets) {
        const KvRepeaterRow* row = find_repeater(reset, target.first);
        check(row && map_string(reset, row->repeater_key.string_value) == "target",
              "Repeater chain key reset restored original");
    }

    KvEditReportSnapshot commit_apply_report{};
    check(kv_edit_apply_to_memory_typed(
              handle.value, &touching.batch, &commit_apply_report,
              sizeof(commit_apply_report)) != 0 && commit_apply_report.ok,
          "Repeater chain key apply before commit");
    KvEditReportSnapshot commit_report{};
    check(kv_edit_commit_typed(
              handle.value, &commit_report, sizeof(commit_report)) != 0 &&
              commit_report.ok && commit_report.full_reparse_ok &&
              commit_report.committed_file_count == 1,
          "Repeater chain key commit");

    MapHandle reloaded(kv_load_map_ex(
        fixture.path_utf8().c_str(), 25.0,
        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    check(reloaded.value != nullptr, "Repeater chain key reload");
    if (!reloaded.value) return;
    KvMapSnapshot reloaded_snapshot{};
    check(kv_get_map_snapshot(
              reloaded.value, KV_MAP_SNAPSHOT_VERSION,
              &reloaded_snapshot, sizeof(reloaded_snapshot)) != 0,
          "Repeater chain key reloaded snapshot");
    int renamed_rows = 0;
    bool blocker_preserved = false;
    bool distant_preserved = false;
    for (std::uint64_t index = 0;
         index < reloaded_snapshot.repeater_count; ++index) {
        const KvRepeaterRow& row = reloaded_snapshot.repeaters[index];
        const std::string key = map_string(
            reloaded_snapshot, row.repeater_key.string_value);
        const std::string method = map_string(reloaded_snapshot, row.method);
        if (key == "shared" &&
            ((method == "Begin0" &&
              (nearly_equal(row.distance, 100.0) ||
               nearly_equal(row.distance, 150.0))) ||
             (method == "End" && nearly_equal(row.distance, 200.0)))) {
            ++renamed_rows;
        }
        blocker_preserved = blocker_preserved || key == "blocker";
        distant_preserved = distant_preserved || key == "distant";
    }
    check(renamed_rows == 3 && blocker_preserved && distant_preserved,
          "Repeater chain key save/reload and non-target preservation");
    std::ifstream committed_source(fixture.map_path, std::ios::binary);
    const std::string committed_text{
        std::istreambuf_iterator<char>(committed_source),
        std::istreambuf_iterator<char>()};
    check(committed_text.find(
              "Repeater['shared'].Begin0('0',0,0,25, 'target-a');") !=
              std::string::npos &&
          committed_text.find(
              "Repeater['shared'].Begin0('0',0,0,25, 'target-b');") !=
              std::string::npos &&
          committed_text.find("Repeater['shared'].End();") != std::string::npos,
          "Repeater key-only rename preserves non-key source text");
}

void repeater_insert_contract() {
    {
        RepeaterRenameFixture conflicting(true);
        MapHandle rename_handle(kv_load_map_ex(conflicting.path_utf8().c_str(), 25,
                                               KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
        KvMapSnapshot snapshot{};
        const bool loaded = rename_handle.value && kv_get_map_snapshot(rename_handle.value,
            KV_MAP_SNAPSHOT_VERSION, &snapshot, sizeof(snapshot));
        check(loaded, "Repeater conflicting source-order rename fixture");
        if (loaded) {
            std::vector<std::pair<std::string, std::string>> targets;
            for (std::uint64_t index = 0; index < snapshot.repeater_count; ++index) {
                const auto& row = snapshot.repeaters[index];
                if (map_string(snapshot, row.repeater_key.string_value) != "target") continue;
                targets.emplace_back(map_string(snapshot, row.metadata.edit_id),
                    map_string(snapshot, snapshot.source_files[row.metadata.source_file_index].source_hash));
            }
            RepeaterKeyBatch rename(targets, "shared");
            KvEditReportSnapshot report{};
            check(kv_edit_dry_run_typed(rename_handle.value, &rename.batch, &report, sizeof(report)) &&
                      !report.ok && edit_report_has_error_prefix(report,
                          "Repeater key rename changes chain ownership"),
                  "Touching rename cannot let a later End consume another Begin");
        }
    }
    TempFixture fixture;
    MapHandle handle(kv_load_map_ex(
        fixture.path_utf8().c_str(), 25.0,
        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    check(handle.value != nullptr, "Repeater insert fixture load");
    if (!handle.value) return;

    KvMapSnapshot baseline{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &baseline, sizeof(baseline)) != 0 &&
              baseline.repeater_count >= 3,
          "Repeater insert baseline snapshot");
    if (baseline.repeater_count == 0 || !baseline.repeaters) return;
    const KvRepeaterRow& source_row = baseline.repeaters[0];
    check(source_row.metadata.source_file_index < baseline.source_file_count,
          "Repeater insert source index");
    if (source_row.metadata.source_file_index >= baseline.source_file_count) return;
    const std::string source_path = map_string(
        baseline, baseline.source_files[source_row.metadata.source_file_index].file_path);
    const std::uint64_t baseline_repeater_count = baseline.repeater_count;

    auto dry_run = [&](RepeaterInsertBatch& input, KvEditReportSnapshot& report,
                       const char* label) {
        check(kv_edit_dry_run_typed(handle.value, &input.batch, &report,
                                    sizeof(report)) != 0, label);
        validate_report(report);
    };
    RepeaterInsertBatch overlapping(source_path, {{
        "typed-contract-repeater-overlap", "Begin0", "  RAIL  ", "175", "'1'", false,
        {"pole"}, "",
    }});
    KvEditReportSnapshot overlap_report{};
    dry_run(overlapping, overlap_report, "Repeater overlapping insert dry-run call");
    check(!overlap_report.ok && edit_report_has_error_prefix(
              overlap_report, "Repeater key overlaps another Repeater interval"),
          "Repeater case-insensitive overlapping insert rejected");

    RepeaterInsertBatch confirmed_change_point(source_path, {{
        "typed-contract-repeater-change-point", "Begin0", "  RAIL  ", "175", "'1'", false,
        {"pole"}, "", true,
    }});
    KvEditReportSnapshot confirmed_report{};
    dry_run(confirmed_change_point, confirmed_report,
            "Confirmed Repeater change-point dry-run call");
    check(confirmed_report.ok && confirmed_report.full_reparse_ok &&
              confirmed_report.insert_count == 1,
          "Confirmed same-name Begin insert is accepted as a change point");
    KvEditReportSnapshot confirmed_apply_report{};
    check(kv_edit_apply_to_memory_typed(
              handle.value, &confirmed_change_point.batch, &confirmed_apply_report,
              sizeof(confirmed_apply_report)) != 0 && confirmed_apply_report.ok,
          "Confirmed Repeater change-point apply-to-memory");
    KvMapSnapshot change_point_snapshot{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &change_point_snapshot,
                              sizeof(change_point_snapshot)) != 0 &&
              change_point_snapshot.repeater_count == baseline_repeater_count + 1 &&
              find_repeater(change_point_snapshot,
                            "typed-contract-repeater-change-point"),
          "Confirmed Repeater change point appears in the working copy");
    check(kv_edit_reset_memory(handle.value) != 0,
          "Confirmed Repeater change-point reset");

    RepeaterInsertBatch overlapping_pair(source_path, {
        {"typed-contract-repeater-overlap-pair-begin", "Begin0", "rail", "175",
         "'1'", false, {"pole"}, "overlap-pair"},
        {"typed-contract-repeater-overlap-pair-end", "End", "rail", "180",
         "", false, {}, "overlap-pair"},
    });
    KvEditReportSnapshot overlap_pair_report{};
    dry_run(overlapping_pair, overlap_pair_report,
            "Overlapping paired Repeater insert dry-run call");
    check(!overlap_pair_report.ok && edit_report_has_error_prefix(
              overlap_pair_report, "Repeater key overlaps another Repeater interval"),
          "Paired Repeater insert retains ordinary overlap protection");

    RepeaterInsertBatch reversed_pair(source_path, {
        {"typed-contract-repeater-reversed-begin", "Begin0", "reverse-pair", "180",
         "'1'", false, {"pole"}, "reverse-pair"},
        {"typed-contract-repeater-reversed-end", "End", "reverse-pair", "170",
         "", false, {}, "reverse-pair"},
    });
    KvEditReportSnapshot reversed_pair_report{};
    dry_run(reversed_pair, reversed_pair_report,
            "Reversed paired Repeater insert dry-run call");
    check(!reversed_pair_report.ok && edit_report_has_error_prefix(
              reversed_pair_report,
              "Repeater End distance cannot be less than Begin distance"),
          "Repeater End before paired Begin is rejected");

    RepeaterInsertBatch equal_pair(source_path, {
        {"typed-contract-repeater-equal-end", "End", "equal-pair", "175",
         "", false, {}, "equal-pair"},
        {"typed-contract-repeater-equal-begin", "Begin0", "equal-pair", "175",
         "'1'", false, {"pole"}, "equal-pair"},
    });
    KvEditReportSnapshot equal_pair_report{};
    dry_run(equal_pair, equal_pair_report,
            "Equal-distance paired Repeater insert dry-run call");
    check(equal_pair_report.ok && equal_pair_report.full_reparse_ok &&
              equal_pair_report.insert_count == 2,
          "Equal-distance Repeater Begin and End pair is allowed");
    KvEditReportSnapshot equal_apply{};
    check(kv_edit_apply_to_memory_typed(handle.value, &equal_pair.batch,
              &equal_apply, sizeof(equal_apply)) && equal_apply.ok,
          "Zero-length Repeater pair memory Apply");
    KvMapSnapshot equal_snapshot{};
    if (kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                           &equal_snapshot, sizeof(equal_snapshot))) {
        const auto* begin = find_repeater(equal_snapshot, "typed-contract-repeater-equal-begin");
        const auto* end = find_repeater(equal_snapshot, "typed-contract-repeater-equal-end");
        check(begin && end && begin->order < end->order,
              "Zero-length paired insertion emits Begin before End");
        const auto links = snapshot_repeater_linkage(equal_snapshot);
        const auto found = std::find_if(links.chains.begin(), links.chains.end(),
            [](const repeater_linkage::Chain& chain) { return chain.key == "equal-pair"; });
        check(found != links.chains.end() && found->end_distance &&
                  found->begin_distance == *found->end_distance,
              "Zero-length inserted pair remains explicitly closed");
    } else check(false, "Zero-length pair snapshot");
    check(kv_edit_reset_memory(handle.value) != 0, "Zero-length pair Reset");

    RepeaterInsertBatch incomplete_pair(source_path, {{
        "typed-contract-repeater-incomplete-begin", "Begin0", "incomplete-pair", "175",
        "'1'", false, {"pole"}, "incomplete-pair",
    }});
    KvEditReportSnapshot incomplete_pair_report{};
    dry_run(incomplete_pair, incomplete_pair_report,
            "Incomplete paired Repeater insert dry-run call");
    check(!incomplete_pair_report.ok && edit_report_has_error_prefix(
              incomplete_pair_report,
              "Repeater paired insert must contain exactly one Begin and one End"),
          "Incomplete paired Repeater insert remains rejected");

    RepeaterInsertBatch extra_end(source_path, {{
        "typed-contract-repeater-extra-end", "End", "rail", "175", "", false, {}, "",
    }});
    KvEditReportSnapshot extra_end_report{};
    dry_run(extra_end, extra_end_report, "Extra Repeater End dry-run call");
    check(!extra_end_report.ok && edit_report_has_error_prefix(
              extra_end_report,
              "Repeater End falls inside a same-name interval that already has an explicit End"),
          "Repeater End inside an already closed interval is rejected");

    RepeaterInsertBatch end_at_old_end(source_path, {{
        "typed-contract-repeater-at-old-end", "End", "rail", "190", "", false, {}, "",
    }});
    KvEditReportSnapshot end_at_old_end_report{};
    dry_run(end_at_old_end, end_at_old_end_report,
            "Repeater End at existing End dry-run call");
    check(end_at_old_end_report.ok && end_at_old_end_report.full_reparse_ok &&
              end_at_old_end_report.insert_count == 1,
          "Orphan Repeater End at an existing End boundary is allowed");

    RepeaterInsertBatch isolated_end(source_path, {{
        "typed-contract-repeater-isolated-end", "End", "isolated-end", "200", "", false, {}, "",
    }});
    KvEditReportSnapshot isolated_end_report{};
    dry_run(isolated_end, isolated_end_report,
            "Isolated Repeater End dry-run call");
    check(isolated_end_report.ok && isolated_end_report.full_reparse_ok &&
              isolated_end_report.insert_count == 1,
          "Truly isolated Repeater End is allowed");

    RepeaterInsertBatch touching(source_path, {{
        "typed-contract-repeater-touching", "Begin0", "rail", "190", "'1'", false,
        {"pole"}, "",
    }});
    KvEditReportSnapshot touching_report{};
    dry_run(touching, touching_report, "Repeater touching insert dry-run call");
    check(touching_report.ok && touching_report.full_reparse_ok &&
              touching_report.insert_count == 1 &&
              touching_report.non_target_changed_count == 0,
          "Repeater touching insert allowed");

    RepeaterInsertBatch disjoint(source_path, {{
        "typed-contract-repeater-disjoint", "Begin0", "rail", "200", "'1'", false,
        {"pole"}, "",
    }});
    KvEditReportSnapshot disjoint_report{};
    dry_run(disjoint, disjoint_report, "Repeater disjoint insert dry-run call");
    check(disjoint_report.ok && disjoint_report.full_reparse_ok &&
              disjoint_report.insert_count == 1 &&
              disjoint_report.non_target_changed_count == 0,
          "Repeater disjoint insert allowed");

    RepeaterInsertBatch valid(source_path, {
        {"typed-contract-repeater-begin", "", "insert-full", "160", "'1'", true,
         {"pole", "main1"}, "full-pair"},
        {"typed-contract-repeater-full-end", "End", "insert-full", "165", "", false,
         {}, "full-pair"},
        {"typed-contract-repeater-begin0", "Begin0", "insert-zero", "180", "'1'", false,
         {"pole"}, "zero-pair"},
        {"typed-contract-repeater-zero-end", "End", "insert-zero", "185", "", false,
         {}, "zero-pair"},
        {"typed-contract-repeater-orphan-end", "End", "insert-orphan", "200", "", false,
         {}, ""},
    });
    KvEditReportSnapshot dry_report{};
    dry_run(valid, dry_report, "Repeater insert dry-run call");
    check(dry_report.ok && dry_report.full_reparse_ok && dry_report.insert_count == 5 &&
              dry_report.non_target_changed_count == 0,
          "Repeater Begin/Begin0 pairs and orphan End inserts validate");

    KvEditReportSnapshot applied_report{};
    check(kv_edit_apply_to_memory_typed(
              handle.value, &valid.batch, &applied_report,
              sizeof(applied_report)) != 0 && applied_report.ok &&
              applied_report.full_reparse_ok && applied_report.insert_count == 5,
          "Repeater insert apply-to-memory");
    KvMapSnapshot applied{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &applied, sizeof(applied)) != 0,
          "Repeater insert applied snapshot");
    const KvRepeaterRow* inserted_full = find_repeater(
        applied, "typed-contract-repeater-begin");
    const KvRepeaterRow* inserted_zero = find_repeater(
        applied, "typed-contract-repeater-begin0");
    const KvRepeaterRow* inserted_full_end = find_repeater(
        applied, "typed-contract-repeater-full-end");
    const KvRepeaterRow* inserted_zero_end = find_repeater(
        applied, "typed-contract-repeater-zero-end");
    const KvRepeaterRow* inserted_orphan_end = find_repeater(
        applied, "typed-contract-repeater-orphan-end");
    const auto structure_key_at = [](const KvMapSnapshot& snapshot,
                                     const KvRepeaterRow& row, std::uint64_t index) {
        if (!span_valid(row.structure_keys, snapshot.value_count) ||
            index >= row.structure_keys.count || !snapshot.values) {
            return std::string{};
        }
        const KvValue& value = snapshot.values[row.structure_keys.offset + index];
        return value.kind == KV_VALUE_STRING
            ? map_string(snapshot, value.string_value)
            : std::string{};
    };
    check(applied.repeater_count == baseline_repeater_count + 5 && inserted_full && inserted_zero &&
              inserted_full_end && inserted_zero_end && inserted_orphan_end &&
              map_string(applied, inserted_full->method) == "Begin" &&
              map_string(applied, inserted_full->repeater_key.string_value) == "insert-full" &&
              nearly_equal(inserted_full->x, 1.0) && nearly_equal(inserted_full->rz, 6.0) &&
              inserted_full->structure_keys.count == 2 &&
              structure_key_at(applied, *inserted_full, 0) == "pole" &&
              structure_key_at(applied, *inserted_full, 1) == "main1" &&
              map_string(applied, inserted_zero->method) == "Begin0" &&
              map_string(applied, inserted_zero->repeater_key.string_value) == "insert-zero" &&
              nearly_equal(inserted_zero->x, 0.0) && inserted_zero->structure_keys.count == 1 &&
              structure_key_at(applied, *inserted_zero, 0) == "pole" &&
              map_string(applied, inserted_full_end->method) == "End" &&
              nearly_equal(inserted_full_end->distance, 165.0) &&
              map_string(applied, inserted_zero_end->method) == "End" &&
              nearly_equal(inserted_zero_end->distance, 185.0) &&
              map_string(applied, inserted_orphan_end->method) == "End" &&
              nearly_equal(inserted_orphan_end->distance, 200.0),
          "Repeater inserts have stable ids, methods, fields, pairs, and orphan End data");

    check(kv_edit_reset_memory(handle.value) != 0, "Repeater insert reset call");
    KvMapSnapshot reset{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &reset, sizeof(reset)) != 0 &&
              reset.repeater_count == baseline_repeater_count &&
              !find_repeater(reset, "typed-contract-repeater-begin") &&
              !find_repeater(reset, "typed-contract-repeater-begin0") &&
              !find_repeater(reset, "typed-contract-repeater-full-end") &&
              !find_repeater(reset, "typed-contract-repeater-zero-end") &&
              !find_repeater(reset, "typed-contract-repeater-orphan-end"),
          "Repeater insert reset restores disk snapshot");

    RepeaterInsertBatch modified_pair(source_path, {
        {"typed-contract-repeater-begin", "Begin", "insert-full-edited", "160", "'1'",
         true, {"pole"}, "full-pair"},
        {"typed-contract-repeater-full-end", "End", "insert-full-edited", "166", "",
         false, {}, "full-pair"},
    });
    KvEditReportSnapshot modified_pair_report{};
    check(kv_edit_apply_to_memory_typed(
              handle.value, &modified_pair.batch, &modified_pair_report,
              sizeof(modified_pair_report)) != 0 && modified_pair_report.ok &&
              modified_pair_report.full_reparse_ok &&
              modified_pair_report.insert_count == 2,
          "Modified paired Repeater insert ledger replays from disk baseline");
    KvMapSnapshot modified_pair_snapshot{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &modified_pair_snapshot,
                              sizeof(modified_pair_snapshot)) != 0,
          "Modified paired Repeater snapshot");
    const KvRepeaterRow* modified_begin = find_repeater(
        modified_pair_snapshot, "typed-contract-repeater-begin");
    const KvRepeaterRow* modified_end = find_repeater(
        modified_pair_snapshot, "typed-contract-repeater-full-end");
    check(modified_pair_snapshot.repeater_count == baseline_repeater_count + 2 &&
              modified_begin && modified_end &&
              map_string(modified_pair_snapshot,
                         modified_begin->repeater_key.string_value) ==
                  "insert-full-edited" &&
              map_string(modified_pair_snapshot,
                         modified_end->repeater_key.string_value) ==
                  "insert-full-edited" &&
              nearly_equal(modified_end->distance, 166.0),
          "Modified paired Repeater replay preserves stable ids and both members");
    check(kv_edit_reset_memory(handle.value) != 0,
          "Modified paired Repeater replay reset");

    KvEditReportSnapshot reapply_report{};
    check(kv_edit_apply_to_memory_typed(
              handle.value, &valid.batch, &reapply_report,
              sizeof(reapply_report)) != 0 && reapply_report.ok,
          "Repeater insert reapply before commit");
    KvEditReportSnapshot commit_report{};
    check(kv_edit_commit_typed(handle.value, &commit_report, sizeof(commit_report)) != 0,
          "Repeater insert commit call");
    validate_report(commit_report);
    check(commit_report.ok && commit_report.full_reparse_ok,
          "Repeater insert commit validation");
    check(commit_report.changed_file_count == 1 && commit_report.changed_files &&
              arena_view(commit_report.string_data, commit_report.string_size,
                         commit_report.changed_files[0]) == source_path &&
              commit_report.committed_file_count >= 1,
          "Repeater insert commit writes only the target map source");

    MapHandle reloaded(kv_load_map_ex(
        fixture.path_utf8().c_str(), 25.0,
        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    check(reloaded.value != nullptr, "Repeater insert reload");
    if (!reloaded.value) return;
    KvMapSnapshot reloaded_snapshot{};
    check(kv_get_map_snapshot(reloaded.value, KV_MAP_SNAPSHOT_VERSION,
                              &reloaded_snapshot, sizeof(reloaded_snapshot)) != 0,
          "Repeater insert reloaded snapshot");
    bool reloaded_full = false;
    bool reloaded_zero = false;
    bool reloaded_full_end = false;
    bool reloaded_zero_end = false;
    bool reloaded_orphan_end = false;
    for (std::uint64_t index = 0; index < reloaded_snapshot.repeater_count; ++index) {
        const KvRepeaterRow& row = reloaded_snapshot.repeaters[index];
        const std::string key = map_string(reloaded_snapshot, row.repeater_key.string_value);
        const std::string method = map_string(reloaded_snapshot, row.method);
        reloaded_full = reloaded_full ||
            (key == "insert-full" && method == "Begin" && nearly_equal(row.distance, 160.0) &&
             row.structure_keys.count == 2);
        reloaded_zero = reloaded_zero ||
            (key == "insert-zero" && method == "Begin0" && nearly_equal(row.distance, 180.0) &&
             row.structure_keys.count == 1);
        reloaded_full_end = reloaded_full_end ||
            (key == "insert-full" && method == "End" && nearly_equal(row.distance, 165.0));
        reloaded_zero_end = reloaded_zero_end ||
            (key == "insert-zero" && method == "End" && nearly_equal(row.distance, 185.0));
        reloaded_orphan_end = reloaded_orphan_end ||
            (key == "insert-orphan" && method == "End" && nearly_equal(row.distance, 200.0));
    }
    check(reloaded_snapshot.repeater_count == baseline_repeater_count + 5 &&
              reloaded_full && reloaded_zero && reloaded_full_end &&
              reloaded_zero_end && reloaded_orphan_end,
          "Repeater insert commit/reload retains paired forms and orphan End");
    std::ifstream committed_source(fixture.map_path, std::ios::binary);
    const std::string committed_text{
        std::istreambuf_iterator<char>(committed_source),
        std::istreambuf_iterator<char>()};
    check(committed_text.find(
              "Repeater['insert-full'].Begin('1',1,2,3,4,5,6,0,25,5,'pole','main1');") !=
              std::string::npos &&
          committed_text.find(
              "Repeater['insert-zero'].Begin0('1',0,25,5,'pole');") !=
              std::string::npos &&
          committed_text.find("Repeater['insert-full'].End();") != std::string::npos &&
          committed_text.find("Repeater['insert-zero'].End();") != std::string::npos &&
          committed_text.find("Repeater['insert-orphan'].End();") != std::string::npos,
          "Repeater insert source text uses official Begin, Begin0, and End syntax");
}

const KvCurveRow* find_curve(const KvMapSnapshot& snapshot,
                             const std::string& edit_id) {
    for (std::uint64_t index = 0; index < snapshot.curve_count; ++index) {
        if (map_string(snapshot, snapshot.curves[index].metadata.edit_id) == edit_id) {
            return &snapshot.curves[index];
        }
    }
    return nullptr;
}

const KvGradientRow* find_gradient(const KvMapSnapshot& snapshot,
                                   const std::string& edit_id) {
    for (std::uint64_t index = 0; index < snapshot.gradient_count; ++index) {
        if (map_string(snapshot, snapshot.gradients[index].metadata.edit_id) == edit_id) {
            return &snapshot.gradients[index];
        }
    }
    return nullptr;
}

void own_track_insert_contract() {
    TempFixture fixture;
    MapHandle handle(kv_load_map_ex(
        fixture.path_utf8().c_str(), 25.0,
        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    check(handle.value != nullptr, "own-track insert fixture load");
    if (!handle.value) return;

    KvMapSnapshot baseline{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &baseline, sizeof(baseline)) != 0 &&
              baseline.other_track_change_count != 0 &&
              baseline.other_track_changes != nullptr,
          "own-track insert baseline snapshot");
    if (baseline.other_track_change_count == 0 || !baseline.other_track_changes) return;
    const KvOtherTrackChangeRow& source_row = baseline.other_track_changes[0];
    check(source_row.metadata.source_file_index < baseline.source_file_count,
          "own-track insert source index");
    if (source_row.metadata.source_file_index >= baseline.source_file_count) return;
    const std::string source_path = map_string(
        baseline, baseline.source_files[source_row.metadata.source_file_index].file_path);
    const std::uint64_t baseline_curve_count = baseline.curve_count;
    const std::uint64_t baseline_gradient_count = baseline.gradient_count;

    const std::vector<OwnTrackInsertSpec> valid_specs = {
        {"typed-contract-own-curve-transition-a", "curve", "Curve.BeginTransition", "1", "", "", ""},
        {"typed-contract-own-curve-begin-cant-b", "curve", "Curve.Begin", "2", "300", "0.15", ""},
        {"typed-contract-own-curve-begin", "curve", "Curve.Begin", "3", "350", "", ""},
        {"typed-contract-own-curve-change", "curve", "Curve.Change", "4", "-400", "", ""},
        {"typed-contract-own-curve-end-transition-a", "curve", "Curve.BeginTransition", "5", "", "", ""},
        {"typed-contract-own-curve-end-b", "curve", "Curve.End", "6", "", "", ""},
        {"typed-contract-own-curve-end", "curve", "Curve.End", "7", "", "", ""},
        {"typed-contract-own-gradient-begin-transition-a", "gradient", "Gradient.BeginTransition", "8", "", "", ""},
        {"typed-contract-own-gradient-begin-b", "gradient", "Gradient.Begin", "9", "", "", "12.5"},
        {"typed-contract-own-gradient-end-transition-a", "gradient", "Gradient.BeginTransition", "10", "", "", ""},
        {"typed-contract-own-gradient-end-b", "gradient", "Gradient.End", "11", "", "", ""},
        {"typed-contract-own-gradient-begin", "gradient", "Gradient.Begin", "12", "", "", "-8"},
        {"typed-contract-own-gradient-end", "gradient", "Gradient.End", "13", "", "", ""},
        {"typed-contract-own-curve-setgauge", "curve", "Curve.SetGauge", "14", "1.067", "", ""},
        {"typed-contract-own-curve-setcenter", "curve", "Curve.SetCenter", "15", "0.25", "", ""},
        {"typed-contract-own-curve-setfunction", "curve", "Curve.SetFunction", "16", "1", "", ""},
    };
    const size_t curve_insert_count = static_cast<size_t>(std::count_if(
        valid_specs.begin(), valid_specs.end(), [](const OwnTrackInsertSpec& spec) {
            return spec.row_kind == "curve";
        }));
    const size_t gradient_insert_count = valid_specs.size() - curve_insert_count;
    OwnTrackInsertBatch valid(source_path, valid_specs);
    KvEditReportSnapshot dry_report{};
    check(kv_edit_dry_run_typed(handle.value, &valid.batch, &dry_report,
                                sizeof(dry_report)) != 0,
          "own-track insert dry-run call");
    validate_report(dry_report);
    check(dry_report.ok && dry_report.full_reparse_ok &&
              dry_report.insert_count == static_cast<int>(valid_specs.size()) &&
              dry_report.non_target_changed_count == 0,
          "all official own-track insert forms validate without non-target changes");

    auto rejected_insert = [&](const char* label, const char* expected_error,
                               const OwnTrackInsertSpec& spec) {
        OwnTrackInsertBatch invalid(source_path, {spec});
        KvEditReportSnapshot report{};
        check(kv_edit_dry_run_typed(handle.value, &invalid.batch, &report,
                                    sizeof(report)) != 0, label);
        validate_report(report);
        check(!report.ok && edit_report_has_error_containing(report, expected_error), label);
    };
    rejected_insert("two-argument Curve.Begin requires paired transition",
                    "requires a preceding Curve.BeginTransition", {
                        "typed-contract-own-unpaired-curve-begin", "curve", "Curve.Begin",
                        "10", "300", "0.15", "",
                    });
    rejected_insert("Curve.Change rejects a cant argument",
                    "Curve.Change insert accepts exactly one radius argument", {
                        "typed-contract-own-bad-curve-change", "curve", "Curve.Change",
                        "10", "300", "0.15", "",
                    });
    rejected_insert("Gradient.End rejects a gradient argument",
                    "Gradient.End insert does not accept a gradient argument", {
                        "typed-contract-own-bad-gradient-end", "gradient", "Gradient.End",
                        "10", "", "", "5",
                    });
    rejected_insert("Curve.SetFunction rejects ids other than 0 or 1",
                    "Curve.SetFunction insert requires id 0 or 1", {
                        "typed-contract-own-bad-curve-function", "curve",
                        "Curve.SetFunction", "17", "2", "", "",
                    });
    rejected_insert("Curve.SetGauge rejects a cant argument",
                    "Curve.SetGauge insert accepts exactly one parameter", {
                        "typed-contract-own-bad-curve-gauge", "curve",
                        "Curve.SetGauge", "18", "1.435", "0.1", "",
                    });
    {
        OwnTrackInsertBatch reverse_order(source_path, {
            {"typed-contract-own-reverse-transition", "curve", "Curve.BeginTransition",
             "15", "", "", ""},
            {"typed-contract-own-reverse-primary", "curve", "Curve.Begin",
             "14", "300", "0.15", ""},
        });
        KvEditReportSnapshot report{};
        check(kv_edit_dry_run_typed(handle.value, &reverse_order.batch, &report,
                                    sizeof(report)) != 0,
              "reverse-order transition dry-run call");
        validate_report(report);
        check(!report.ok && edit_report_has_error_containing(report, "BeginTransition"),
              "reverse-order transition insert is rejected");
    }

    KvEditReportSnapshot applied_report{};
    check(kv_edit_apply_to_memory_typed(
              handle.value, &valid.batch, &applied_report,
              sizeof(applied_report)) != 0 && applied_report.ok &&
              applied_report.full_reparse_ok &&
              applied_report.insert_count == static_cast<int>(valid_specs.size()),
          "own-track insert apply-to-memory");
    KvMapSnapshot applied{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &applied, sizeof(applied)) != 0,
          "own-track insert applied snapshot");
    bool rows_match = applied.curve_count == baseline_curve_count + curve_insert_count &&
        applied.gradient_count == baseline_gradient_count + gradient_insert_count;
    for (const OwnTrackInsertSpec& spec : valid_specs) {
        if (spec.row_kind == "curve") {
            const KvCurveRow* row = find_curve(applied, spec.change_id);
            const std::uint32_t argument_count = spec.method == "Curve.Begin"
                ? (spec.cant.empty() ? 1U : 2U)
                : (spec.method == "Curve.Change" ||
                   spec.method == "Curve.SetGauge" ||
                   spec.method == "Curve.SetCenter" ||
                   spec.method == "Curve.SetFunction") ? 1U : 0U;
            rows_match = rows_match && row &&
                map_string(applied, row->method) == spec.method &&
                nearly_equal(row->distance, std::stod(spec.distance)) &&
                row->argument_count == argument_count &&
                map_string(applied, row->file_path) == source_path;
        } else {
            const KvGradientRow* row = find_gradient(applied, spec.change_id);
            const std::uint32_t argument_count = spec.method == "Gradient.Begin" ? 1U : 0U;
            rows_match = rows_match && row &&
                map_string(applied, row->method) == spec.method &&
                nearly_equal(row->distance, std::stod(spec.distance)) &&
                row->argument_count == argument_count &&
                map_string(applied, row->file_path) == source_path;
        }
    }
    const KvCurveRow* curve_transition = find_curve(
        applied, "typed-contract-own-curve-transition-a");
    const KvCurveRow* curve_begin_cant = find_curve(
        applied, "typed-contract-own-curve-begin-cant-b");
    const KvCurveRow* curve_end_transition = find_curve(
        applied, "typed-contract-own-curve-end-transition-a");
    const KvCurveRow* curve_end = find_curve(
        applied, "typed-contract-own-curve-end-b");
    const KvGradientRow* gradient_transition = find_gradient(
        applied, "typed-contract-own-gradient-begin-transition-a");
    const KvGradientRow* gradient_begin = find_gradient(
        applied, "typed-contract-own-gradient-begin-b");
    const KvGradientRow* gradient_end_transition = find_gradient(
        applied, "typed-contract-own-gradient-end-transition-a");
    const KvGradientRow* gradient_end = find_gradient(
        applied, "typed-contract-own-gradient-end-b");
    check(rows_match && curve_transition && curve_begin_cant && curve_end_transition &&
              curve_end && gradient_transition && gradient_begin && gradient_end_transition &&
              gradient_end && curve_transition->order < curve_begin_cant->order &&
              !nearly_equal(curve_transition->distance, curve_begin_cant->distance) &&
              curve_end_transition->order < curve_end->order &&
              !nearly_equal(curve_end_transition->distance, curve_end->distance) &&
              gradient_transition->order < gradient_begin->order &&
              !nearly_equal(gradient_transition->distance, gradient_begin->distance) &&
              gradient_end_transition->order < gradient_end->order &&
              !nearly_equal(gradient_end_transition->distance, gradient_end->distance),
          "own-track inserts retain stable ids, distinct paired distances, and source order");

    check(kv_edit_reset_memory(handle.value) != 0,
          "own-track insert reset call");
    KvMapSnapshot reset{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &reset, sizeof(reset)) != 0 &&
              reset.curve_count == baseline_curve_count &&
              reset.gradient_count == baseline_gradient_count &&
              !find_curve(reset, "typed-contract-own-curve-begin-cant-b") &&
              !find_gradient(reset, "typed-contract-own-gradient-begin-b"),
          "own-track insert reset restores the disk baseline");

    KvEditReportSnapshot reapply_report{};
    check(kv_edit_apply_to_memory_typed(
              handle.value, &valid.batch, &reapply_report,
              sizeof(reapply_report)) != 0 && reapply_report.ok &&
              reapply_report.full_reparse_ok,
          "own-track insert reapply before commit");
    KvEditReportSnapshot commit_report{};
    check(kv_edit_commit_typed(handle.value, &commit_report, sizeof(commit_report)) != 0,
          "own-track insert commit call");
    validate_report(commit_report);
    check(commit_report.ok && commit_report.full_reparse_ok &&
              commit_report.changed_file_count == 1 && commit_report.changed_files &&
              arena_view(commit_report.string_data, commit_report.string_size,
                         commit_report.changed_files[0]) == source_path,
          "own-track insert commit writes only the requested target source");
    bool committed_ids_match = commit_report.committed_rows != nullptr;
    for (const OwnTrackInsertSpec& spec : valid_specs) {
        const bool found = commit_report.committed_rows && std::any_of(
            commit_report.committed_rows,
            commit_report.committed_rows + commit_report.committed_row_count,
            [&](const KvEditCommittedRow& row) {
                return arena_view(commit_report.string_data, commit_report.string_size,
                                  row.row_kind) == spec.row_kind &&
                    arena_view(commit_report.string_data, commit_report.string_size,
                               row.edit_id) == spec.change_id;
            });
        committed_ids_match = committed_ids_match && found;
    }
    check(committed_ids_match,
          "own-track insert commit retains stable identities for every inserted row");

    MapHandle reloaded(kv_load_map_ex(
        fixture.path_utf8().c_str(), 25.0,
        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    check(reloaded.value != nullptr, "own-track insert reload");
    if (!reloaded.value) return;
    KvMapSnapshot reloaded_snapshot{};
    check(kv_get_map_snapshot(reloaded.value, KV_MAP_SNAPSHOT_VERSION,
                              &reloaded_snapshot, sizeof(reloaded_snapshot)) != 0,
          "own-track insert reloaded snapshot");
    auto has_curve = [&](const OwnTrackInsertSpec& spec) {
        const std::uint32_t argument_count = spec.method == "Curve.Begin"
            ? (spec.cant.empty() ? 1U : 2U)
            : (spec.method == "Curve.Change" ||
               spec.method == "Curve.SetGauge" ||
               spec.method == "Curve.SetCenter" ||
               spec.method == "Curve.SetFunction") ? 1U : 0U;
        return std::any_of(
            reloaded_snapshot.curves,
            reloaded_snapshot.curves + reloaded_snapshot.curve_count,
            [&](const KvCurveRow& row) {
                return map_string(reloaded_snapshot, row.method) == spec.method &&
                    nearly_equal(row.distance, std::stod(spec.distance)) &&
                    row.argument_count == argument_count &&
                    map_string(reloaded_snapshot, row.file_path) == source_path &&
                    !map_string(reloaded_snapshot, row.metadata.edit_id).empty();
            });
    };
    auto has_gradient = [&](const OwnTrackInsertSpec& spec) {
        const std::uint32_t argument_count = spec.method == "Gradient.Begin" ? 1U : 0U;
        return std::any_of(
            reloaded_snapshot.gradients,
            reloaded_snapshot.gradients + reloaded_snapshot.gradient_count,
            [&](const KvGradientRow& row) {
                return map_string(reloaded_snapshot, row.method) == spec.method &&
                    nearly_equal(row.distance, std::stod(spec.distance)) &&
                    row.argument_count == argument_count &&
                    map_string(reloaded_snapshot, row.file_path) == source_path &&
                    !map_string(reloaded_snapshot, row.metadata.edit_id).empty();
            });
    };
    bool reloaded_rows_match = reloaded_snapshot.curve_count ==
        baseline_curve_count + curve_insert_count &&
        reloaded_snapshot.gradient_count == baseline_gradient_count + gradient_insert_count;
    for (const OwnTrackInsertSpec& spec : valid_specs) {
        reloaded_rows_match = reloaded_rows_match &&
            (spec.row_kind == "curve" ? has_curve(spec) : has_gradient(spec));
    }
    check(reloaded_rows_match,
          "own-track insert save/reload retains source and typed snapshots");
    std::ifstream committed_source(fixture.map_path, std::ios::binary);
    const std::string committed_text{
        std::istreambuf_iterator<char>(committed_source),
        std::istreambuf_iterator<char>()};
    const std::vector<std::string> official_source_forms = {
        "Curve.BeginTransition();",
        "Curve.Begin(300,0.15);",
        "Curve.Begin(350);",
        "Curve.Change(-400);",
        "Curve.BeginTransition();",
        "Curve.End();",
        "Curve.End();",
        "Gradient.BeginTransition();",
        "Gradient.Begin(12.5);",
        "Gradient.BeginTransition();",
        "Gradient.End();",
        "Gradient.Begin(-8);",
        "Gradient.End();",
        "Curve.SetGauge(1.067);",
        "Curve.SetCenter(0.25);",
        "Curve.SetFunction(1);",
    };
    bool source_forms_ordered = true;
    size_t source_position = 0;
    for (const std::string& statement : official_source_forms) {
        const size_t found = committed_text.find(statement, source_position);
        if (found == std::string::npos) {
            source_forms_ordered = false;
            break;
        }
        source_position = found + statement.size();
    }
    check(source_forms_ordered &&
              committed_text.find("Curve.BeginCircular(") == std::string::npos,
          "own-track insert source uses only current official forms in paired order");
}

void curve_parameter_edit_contract() {
    TempFixture fixture;
    const std::string source_before =
        "BveTs Map 2.02:utf-8\r\n"
        "$gauge=1+0.067;\r\n"
        "0;\r\n"
        "Curve.SetGauge($gauge);\r\n"
        "10;\r\n"
        "Curve.SetCenter(0.125*2);\r\n"
        "20;\r\n"
        "Curve.SetFunction(0);\r\n"
        "30;\r\n"
        "Curve.Gauge(1.435); # keep alias\r\n";
    {
        std::ofstream map(fixture.map_path, std::ios::binary | std::ios::trunc);
        map << source_before;
    }
    const auto read_source = [&]() {
        std::ifstream input(fixture.map_path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input),
                           std::istreambuf_iterator<char>());
    };

    MapHandle handle(kv_load_map_ex(
        fixture.path_utf8().c_str(), 25.0,
        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    check(handle.value != nullptr, "Curve parameter edit fixture load");
    if (!handle.value) return;
    KvMapSnapshot baseline{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &baseline, sizeof(baseline)) != 0 &&
              baseline.curve_count == 4,
          "Curve parameter edit baseline rows");
    if (baseline.curve_count != 4 || !baseline.curves) return;
    const std::string source_hash = map_string(
        baseline,
        baseline.source_files[baseline.curves[0].metadata.source_file_index].source_hash);
    std::array<std::string, 4> edit_ids{};
    for (size_t index = 0; index < edit_ids.size(); ++index) {
        edit_ids[index] = map_string(baseline,
            baseline.curves[index].metadata.edit_id);
    }

    MultiFieldUpdateBatch gauge_update(
        "curve-parameter-update-gauge", edit_ids[0], source_hash,
        {{"distance", "5"}, {"radius", "1.435"}});
    KvEditReportSnapshot gauge_report{};
    check(kv_edit_apply_to_memory_typed(
              handle.value, &gauge_update.batch, &gauge_report,
              sizeof(gauge_report)) != 0 && gauge_report.ok &&
              gauge_report.full_reparse_ok,
          "Curve.SetGauge distance and value update applies to memory");
    check(read_source() == source_before,
          "Curve parameter memory Apply does not write the source file");
    KvMapSnapshot updated{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &updated, sizeof(updated)) != 0,
          "Curve parameter updated snapshot");
    const KvCurveRow* updated_gauge = find_curve(updated, edit_ids[0]);
    check(updated_gauge && nearly_equal(updated_gauge->distance, 5.0) &&
              updated_gauge->radius.kind == KV_VALUE_NUMBER &&
              nearly_equal(updated_gauge->radius.number_value, 1.435),
          "Curve.SetGauge update preserves identity and semantic value");

    UpdateBatch invalid_function(edit_ids[2], source_hash, "2", "radius");
    KvEditReportSnapshot invalid_report{};
    check(kv_edit_dry_run_typed(handle.value, &invalid_function.batch,
                                &invalid_report, sizeof(invalid_report)) != 0,
          "invalid Curve.SetFunction update dry-run call");
    validate_report(invalid_report);
    check(!invalid_report.ok && edit_report_has_error_containing(
              invalid_report, "Curve.SetFunction requires id 0 or 1"),
          "invalid Curve.SetFunction update is rejected with a stable diagnostic");

    UpdateBatch function_update(edit_ids[2], source_hash, "1", "radius");
    KvEditReportSnapshot function_report{};
    check(kv_edit_apply_to_memory_typed(
              handle.value, &function_update.batch, &function_report,
              sizeof(function_report)) != 0 && function_report.ok,
          "Curve.SetFunction id 1 update applies");

    const std::array<std::string, 3> delete_change_ids = {
        "curve-parameter-delete-gauge", "curve-parameter-delete-center",
        "curve-parameter-delete-function"};
    std::array<KvEditChange, 3> delete_changes{};
    for (size_t index = 0; index < delete_changes.size(); ++index) {
        delete_changes[index].change_id = utf8_view(delete_change_ids[index]);
        delete_changes[index].edit_id = utf8_view(edit_ids[index]);
        delete_changes[index].operation = KV_EDIT_DELETE;
        delete_changes[index].expected_source_hash = utf8_view(source_hash);
    }
    KvEditBatch delete_batch{delete_changes.data(), delete_changes.size(), nullptr, 0};
    KvEditReportSnapshot delete_report{};
    check(kv_edit_apply_to_memory_typed(
              handle.value, &delete_batch, &delete_report,
              sizeof(delete_report)) != 0 && delete_report.ok &&
              delete_report.delete_count == 3,
          "Curve parameter shared delete batch applies to memory");
    KvMapSnapshot deleted{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &deleted, sizeof(deleted)) != 0 &&
              deleted.curve_count == 1 &&
              map_string(deleted, deleted.curves[0].method) == "Curve.Gauge",
          "Curve parameter deletes remove only the selected statements");

    check(kv_edit_reset_memory(handle.value) != 0,
          "Curve parameter Revert resets the memory working copy");
    KvMapSnapshot reset{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &reset, sizeof(reset)) != 0 &&
              reset.curve_count == 4 && read_source() == source_before,
          "Curve parameter Revert restores the disk baseline");

    UpdateBatch alias_update(edit_ids[3], source_hash, "1.067", "radius");
    KvEditReportSnapshot alias_apply{};
    check(kv_edit_apply_to_memory_typed(
              handle.value, &alias_update.batch, &alias_apply,
              sizeof(alias_apply)) != 0 && alias_apply.ok,
          "legacy Curve.Gauge update applies before Save");
    KvEditReportSnapshot commit_report{};
    check(kv_edit_commit_typed(handle.value, &commit_report,
                               sizeof(commit_report)) != 0 &&
              commit_report.ok && commit_report.full_reparse_ok,
          "Curve parameter Save commits the validated working copy");
    const std::string committed = read_source();
    check(committed.find("$gauge=1+0.067;\r\n") != std::string::npos &&
              committed.find("Curve.SetGauge($gauge);\r\n") != std::string::npos &&
              committed.find("Curve.SetCenter(0.125*2);\r\n") != std::string::npos &&
              committed.find("Curve.Gauge(1.067); # keep alias\r\n") !=
                  std::string::npos &&
              committed.find('\n') != std::string::npos,
          "Curve parameter Save preserves expressions, legacy method, comments, and CRLF");
    MapHandle reloaded(kv_load_map_ex(
        fixture.path_utf8().c_str(), 25.0,
        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    KvMapSnapshot reloaded_snapshot{};
    check(reloaded.value && kv_get_map_snapshot(
              reloaded.value, KV_MAP_SNAPSHOT_VERSION, &reloaded_snapshot,
              sizeof(reloaded_snapshot)) != 0 &&
              reloaded_snapshot.curve_count == 4 &&
              map_string(reloaded_snapshot,
                         reloaded_snapshot.curves[3].method) == "Curve.Gauge" &&
              nearly_equal(reloaded_snapshot.curves[3].radius.number_value, 1.067),
          "Curve parameter Save and Reload retain legacy method fidelity");
}

void curve_interpolate_edit_contract() {
    TempFixture fixture;
    const std::filesystem::path include_path = fixture.directory / "curves.txt";
    const std::filesystem::path random_path = fixture.directory / "random.txt";
    const std::string root_before =
        "BveTs Map 2.02:utf-8\n"
        "include 'curves.txt';\n";
    const std::string random_before =
        "BveTs Map 2.02:utf-8\n"
        "Train['random'].Load('missing'+ceil(rand(1000000000))+'.txt','0',-1);\n";
    const std::string include_before =
        "BveTs Map 2.02:shift_jis\r\n"
        "$radius=400+50;\r\n"
        "10;\r\n"
        "Curve.Interpolate(); # keep zero-argument form\r\n"
        "20;\r\n"
        "Curve.Interpolate($radius); # keep radius expression\r\n"
        "30;\r\n"
        "Curve.Interpolate(700,0.08); # keep cant comment\r\n"
        "include 'random.txt'; # replay after changed byte offsets\r\n";
    {
        std::ofstream root(fixture.map_path, std::ios::binary | std::ios::trunc);
        root << root_before;
        std::ofstream included(include_path, std::ios::binary | std::ios::trunc);
        included << include_before;
        std::ofstream random(random_path, std::ios::binary | std::ios::trunc);
        random << random_before;
    }
    const auto read_source = [](const std::filesystem::path& path) {
        std::ifstream input(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input),
                           std::istreambuf_iterator<char>());
    };
    auto count_interpolate_radius_events = [](const KvMapSnapshot& snapshot) {
        std::uint64_t count = 0;
        for (std::uint64_t index = 0; index < snapshot.own_track_event_count;
             ++index) {
            const KvTrackEventRow& event = snapshot.own_track_events[index];
            if (map_string(snapshot, event.key) == "radius" &&
                map_string(snapshot, event.flag) == "i") {
                ++count;
            }
        }
        return count;
    };

    const auto random_train_path_for_profile = [&](unsigned flags) {
        MapHandle profile_handle(kv_load_map_ex(
            fixture.path_utf8().c_str(), 5.0, flags));
        KvMapSnapshot profile_snapshot{};
        if (!profile_handle.value ||
            kv_get_map_snapshot(profile_handle.value, KV_MAP_SNAPSHOT_VERSION,
                                &profile_snapshot,
                                sizeof(profile_snapshot)) == 0 ||
            profile_snapshot.other_train_definition_count != 1 ||
            !profile_snapshot.other_train_definitions) {
            return std::string{};
        }
        const KvValue& path =
            profile_snapshot.other_train_definitions[0].load_file_path;
        return path.kind == KV_VALUE_STRING
            ? map_string(profile_snapshot, path.string_value)
            : std::string{};
    };
    const std::string preview_random_path =
        random_train_path_for_profile(KV_LOAD_PREVIEW);
    const std::string edit_random_path =
        random_train_path_for_profile(KV_LOAD_EDIT_METADATA);
    check(!preview_random_path.empty() &&
              preview_random_path == edit_random_path,
          "Preview and edit profiles share one random evaluation session");

    MapHandle handle(kv_load_map_ex(
        fixture.path_utf8().c_str(), 5.0,
        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    check(handle.value != nullptr, "Curve.Interpolate edit fixture load");
    if (!handle.value) return;
    KvMapSnapshot baseline{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &baseline, sizeof(baseline)) != 0 &&
              baseline.curve_count == 3 &&
              count_interpolate_radius_events(baseline) == 3,
          "Curve.Interpolate 0/1/2-argument rows and events are typed");
    if (baseline.curve_count != 3 || !baseline.curves) return;

    const std::array<std::uint32_t, 3> expected_argument_counts{{0, 1, 2}};
    const std::array<double, 3> expected_distances{{10.0, 20.0, 30.0}};
    std::array<std::string, 3> edit_ids{};
    bool baseline_rows_match = true;
    for (size_t index = 0; index < edit_ids.size(); ++index) {
        const KvCurveRow& row = baseline.curves[index];
        edit_ids[index] = map_string(baseline, row.metadata.edit_id);
        baseline_rows_match = baseline_rows_match &&
            map_string(baseline, row.method) == "Curve.Interpolate" &&
            row.argument_count == expected_argument_counts[index] &&
            nearly_equal(row.distance, expected_distances[index]) &&
            !edit_ids[index].empty() &&
            row.metadata.source_file_index < baseline.source_file_count &&
            map_string(baseline, row.file_path) == include_path.u8string();
        if (index == 0) {
            baseline_rows_match = baseline_rows_match &&
                row.radius.kind == KV_VALUE_NULL && row.cant.kind == KV_VALUE_NULL;
        } else if (index == 1) {
            baseline_rows_match = baseline_rows_match &&
                row.radius.kind == KV_VALUE_NUMBER &&
                nearly_equal(row.radius.number_value, 450.0) &&
                row.cant.kind == KV_VALUE_NULL;
        } else {
            baseline_rows_match = baseline_rows_match &&
                row.radius.kind == KV_VALUE_NUMBER &&
                nearly_equal(row.radius.number_value, 700.0) &&
                row.cant.kind == KV_VALUE_NUMBER &&
                nearly_equal(row.cant.number_value, 0.08);
        }
        if (index != 0) {
            baseline_rows_match = baseline_rows_match &&
                baseline.curves[index - 1].order < row.order;
        }
    }
    check(baseline_rows_match,
          "Curve.Interpolate rows retain method, arity, values, source, order, and ids");

    bool event_sources_match = true;
    size_t radius_event_index = 0;
    for (std::uint64_t index = 0; index < baseline.own_track_event_count; ++index) {
        const KvTrackEventRow& event = baseline.own_track_events[index];
        if (map_string(baseline, event.key) != "radius" ||
            map_string(baseline, event.flag) != "i") {
            continue;
        }
        event_sources_match = event_sources_match && radius_event_index < 3;
        if (radius_event_index < 3) {
            const KvCurveRow& row = baseline.curves[radius_event_index];
            event_sources_match = event_sources_match &&
                event.metadata.source_file_index == row.metadata.source_file_index &&
                event.metadata.line == row.metadata.line &&
                event.metadata.column == row.metadata.column;
        }
        ++radius_event_index;
    }
    check(event_sources_match && radius_event_index == 3,
          "Curve.Interpolate evaluated radius events retain statement source anchors");

    const KvSourceFileRow& include_source =
        baseline.source_files[baseline.curves[0].metadata.source_file_index];
    const std::string source_hash = map_string(baseline, include_source.source_hash);
    check(map_string(baseline, include_source.encoding) == "cp932" &&
              map_string(baseline, include_source.newline) == "crlf",
          "Curve.Interpolate fixture detects Shift-JIS and CRLF source fidelity");

    {
        const std::unique_ptr<KvEditReplay, decltype(&kv_edit_replay_free)> replay(
            kv_edit_replay_create(handle.value), kv_edit_replay_free);
        check(replay != nullptr, "v15 edit replay captures a loaded disk baseline");
        KvEditReportSnapshot initial_report{};
        const KvEditBatch initial_empty{};
        void* initial_candidate = nullptr;
        check(kv_edit_replay_prepare_typed(replay.get(), &initial_empty, &initial_candidate,
                  &initial_report, sizeof(initial_report)) != 0 && initial_candidate &&
                  initial_report.ok && initial_report.full_reparse_ok,
              "first replay prepares an empty disk baseline");
        kv_free(initial_candidate);
        check(initial_report.report_revision == 1 && initial_report.ok,
              "replay owns the empty-batch report after candidate release");
        UpdateBatch update(edit_ids[2], source_hash, "0.125", "cant");
        KvEditReportSnapshot report{};
        MapHandle candidate(nullptr);
        check(kv_edit_replay_prepare_typed(replay.get(), &update.batch,
                  &candidate.value, &report, sizeof(report)) != 0 &&
                  candidate.value && report.ok && report.full_reparse_ok,
              "v15 replay prepares and validates an independent candidate");
        KvMapSnapshot changed{};
        if (candidate.value && kv_get_map_snapshot(candidate.value, KV_MAP_SNAPSHOT_VERSION,
                                                   &changed, sizeof(changed))) {
            check(changed.curve_count == 3 && map_string(changed, changed.curves[2].metadata.edit_id) ==
                      edit_ids[2] && nearly_equal(changed.curves[2].cant.number_value, 0.125) &&
                      changed.other_train_definition_count == 1 &&
                      map_string(changed, changed.other_train_definitions[0].load_file_path.string_value) ==
                      map_string(baseline, baseline.other_train_definitions[0].load_file_path.string_value),
                  "replay keeps stable edit IDs and the loaded random evaluation seed");
        } else {
            check(false, "replay candidate exposes a typed map snapshot");
        }
        UpdateBatch invalid(edit_ids[2], source_hash, "invalid", "cant");
        MapHandle blocked(nullptr);
        check(kv_edit_replay_prepare_typed(replay.get(), &invalid.batch, &blocked.value,
                  &report, sizeof(report)) != 0 && !report.ok && !blocked.value,
              "blocked replay keeps the published map and existing candidate independent");
        const KvEditBatch empty{};
        MapHandle reset(nullptr);
        check(kv_edit_replay_prepare_typed(replay.get(), &empty, &reset.value,
                  &report, sizeof(report)) != 0 && reset.value && report.ok &&
                  nearly_equal(baseline.curves[2].cant.number_value, 0.08) &&
                  read_source(include_path) == include_before,
              "empty replay restores the same baseline and leaves source bytes unchanged");
    }

    {
        MapHandle fresh(kv_load_map_ex(
            fixture.path_utf8().c_str(), 5.0,
            KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
        KvMapSnapshot snapshot{};
        bool stable = fresh.value && kv_get_map_snapshot(
            fresh.value, KV_MAP_SNAPSHOT_VERSION, &snapshot, sizeof(snapshot)) != 0 &&
            snapshot.curve_count == 3;
        for (size_t index = 0; stable && index < edit_ids.size(); ++index) {
            stable = map_string(snapshot, snapshot.curves[index].metadata.edit_id) ==
                edit_ids[index];
        }
        check(stable, "Curve.Interpolate edit ids are stable across fresh reload");
    }

    UpdateBatch invalid_zero(edit_ids[0], source_hash, "500", "radius");
    KvEditReportSnapshot invalid_zero_report{};
    check(kv_edit_dry_run_typed(
              handle.value, &invalid_zero.batch, &invalid_zero_report,
              sizeof(invalid_zero_report)) != 0,
          "zero-argument Curve.Interpolate invalid field dry-run call");
    validate_report(invalid_zero_report);
    check(!invalid_zero_report.ok && edit_report_has_error_containing(
              invalid_zero_report,
              "Curve.Interpolate has no editable value fields"),
          "zero-argument Curve.Interpolate rejects radius changes");

    MultiFieldUpdateBatch zero_update(
        "curve-interpolate-zero-distance", edit_ids[0], source_hash,
        {{"distance", "12"}});
    KvEditReportSnapshot zero_report{};
    check(kv_edit_apply_to_memory_typed(
              handle.value, &zero_update.batch, &zero_report,
              sizeof(zero_report)) != 0 && zero_report.ok &&
              zero_report.full_reparse_ok && zero_report.non_target_changed_count == 0,
          "zero-argument Curve.Interpolate distance update applies to memory");

    UpdateBatch one_update(edit_ids[1], source_hash, "500", "radius");
    KvEditReportSnapshot one_report{};
    check(kv_edit_apply_to_memory_typed(
              handle.value, &one_update.batch, &one_report,
              sizeof(one_report)) != 0 && one_report.ok &&
              one_report.full_reparse_ok && one_report.non_target_changed_count == 0,
          "one-argument Curve.Interpolate radius update applies to memory");

    MultiFieldUpdateBatch two_update(
        "curve-interpolate-two-values", edit_ids[2], source_hash,
        {{"radius", "800"}, {"cant", "0.1"}});
    KvEditReportSnapshot two_report{};
    check(kv_edit_apply_to_memory_typed(
              handle.value, &two_update.batch, &two_report,
              sizeof(two_report)) != 0 && two_report.ok &&
              two_report.full_reparse_ok && two_report.non_target_changed_count == 0,
          "two-argument Curve.Interpolate radius/cant update applies to memory");
    check(read_source(fixture.map_path) == root_before &&
              read_source(include_path) == include_before &&
              read_source(random_path) == random_before,
          "Curve.Interpolate Apply leaves root and Include files unchanged on disk");

    KvMapSnapshot updated{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &updated, sizeof(updated)) != 0,
          "Curve.Interpolate updated snapshot");
    check(updated.other_train_definition_count == 1 &&
              map_string(updated,
                         updated.other_train_definitions[0].load_file_path.string_value) ==
                  preview_random_path,
          "Curve edits preserve nested Include random values after source offsets move");
    const KvCurveRow* zero_row = find_curve(updated, edit_ids[0]);
    const KvCurveRow* one_row = find_curve(updated, edit_ids[1]);
    const KvCurveRow* two_row = find_curve(updated, edit_ids[2]);
    check(zero_row && one_row && two_row &&
              nearly_equal(zero_row->distance, 12.0) &&
              zero_row->argument_count == 0 &&
              zero_row->radius.kind == KV_VALUE_NULL &&
              one_row->argument_count == 1 &&
              nearly_equal(one_row->radius.number_value, 500.0) &&
              one_row->cant.kind == KV_VALUE_NULL &&
              two_row->argument_count == 2 &&
              nearly_equal(two_row->radius.number_value, 800.0) &&
              nearly_equal(two_row->cant.number_value, 0.1),
          "Curve.Interpolate updates preserve each original argument shape");

    const std::string delete_change_id = "curve-interpolate-delete-zero";
    KvEditChange delete_change{};
    delete_change.change_id = utf8_view(delete_change_id);
    delete_change.edit_id = utf8_view(edit_ids[0]);
    delete_change.operation = KV_EDIT_DELETE;
    delete_change.expected_source_hash = utf8_view(source_hash);
    KvEditBatch delete_batch{&delete_change, 1, nullptr, 0};
    KvEditReportSnapshot delete_report{};
    check(kv_edit_apply_to_memory_typed(
              handle.value, &delete_batch, &delete_report,
              sizeof(delete_report)) != 0 && delete_report.ok &&
              delete_report.full_reparse_ok && delete_report.delete_count == 1,
          "Curve.Interpolate delete applies to memory");
    KvMapSnapshot deleted{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &deleted, sizeof(deleted)) != 0 &&
              deleted.curve_count == 2 &&
              count_interpolate_radius_events(deleted) == 2 &&
              !find_curve(deleted, edit_ids[0]),
          "Curve.Interpolate delete removes only its row and evaluated event");

    check(kv_edit_reset_memory(handle.value) != 0,
          "Curve.Interpolate Revert resets the memory working copy");
    KvMapSnapshot reset{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &reset, sizeof(reset)) != 0 &&
              reset.curve_count == 3 &&
              count_interpolate_radius_events(reset) == 3 &&
              find_curve(reset, edit_ids[0]) &&
              read_source(include_path) == include_before,
          "Curve.Interpolate Revert restores all rows and source bytes");

    UpdateBatch save_update(edit_ids[2], source_hash, "0.125", "cant");
    KvEditReportSnapshot save_apply{};
    check(kv_edit_apply_to_memory_typed(
              handle.value, &save_update.batch, &save_apply,
              sizeof(save_apply)) != 0 && save_apply.ok &&
              save_apply.full_reparse_ok,
          "Curve.Interpolate update reapplies before Save");
    KvEditReportSnapshot commit_report{};
    check(kv_edit_commit_typed(handle.value, &commit_report,
                               sizeof(commit_report)) != 0 &&
              commit_report.ok && commit_report.full_reparse_ok &&
              commit_report.changed_file_count == 1,
          "Curve.Interpolate Save commits only the validated Include working copy");
    const std::string include_after = read_source(include_path);
    check(read_source(fixture.map_path) == root_before &&
              include_after.find("BveTs Map 2.02:shift_jis\r\n") == 0 &&
              include_after.find("Curve.Interpolate(); # keep zero-argument form\r\n") !=
                  std::string::npos &&
              include_after.find("Curve.Interpolate($radius); # keep radius expression\r\n") !=
                  std::string::npos &&
              include_after.find("Curve.Interpolate(700,0.125); # keep cant comment\r\n") !=
                  std::string::npos,
          "Curve.Interpolate Save preserves method shapes, expression, comments, Shift-JIS, and CRLF");

    MapHandle reloaded(kv_load_map_ex(
        fixture.path_utf8().c_str(), 5.0,
        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    KvMapSnapshot reloaded_snapshot{};
    check(reloaded.value && kv_get_map_snapshot(
              reloaded.value, KV_MAP_SNAPSHOT_VERSION, &reloaded_snapshot,
              sizeof(reloaded_snapshot)) != 0 &&
              reloaded_snapshot.curve_count == 3,
          "Curve.Interpolate committed source fresh reload");
    const KvCurveRow* reloaded_two = reloaded.value
        ? find_curve(reloaded_snapshot, edit_ids[2]) : nullptr;
    check(reloaded_two && reloaded_two->argument_count == 2 &&
              nearly_equal(reloaded_two->cant.number_value, 0.125) &&
              map_string(reloaded_snapshot, reloaded_two->method) ==
                  "Curve.Interpolate",
          "Curve.Interpolate fresh reload retains identity, arity, and edited value");

    // Reuse the Include/encoding fixture and typed insertion batch for every overload.
    if (!reloaded.value) return;
    const std::string target = include_path.u8string();
    const std::vector<OwnTrackInsertSpec> invalid_specs = {
        {"interpolate-cant-only", "curve", "Curve.Interpolate", "25", "", "0.1", ""},
        {"interpolate-infinite-radius", "curve", "Curve.Interpolate", "25", "inf", "", ""},
        {"interpolate-nan-cant", "curve", "Curve.Interpolate", "25", "300", "nan", ""},
        {"interpolate-unknown-field", "curve", "Curve.Interpolate", "25", "", "", "1"},
        {"interpolate-unknown-method", "curve", "Curve.Unsupported", "25", "", "", ""},
    };
    for (const auto& spec : invalid_specs) {
        OwnTrackInsertBatch invalid(target, {spec});
        KvEditReportSnapshot report{};
        check(kv_edit_dry_run_typed(reloaded.value, &invalid.batch, &report,
                                    sizeof(report)) != 0 && !report.ok &&
                  report.blocking_error_count > 0,
              "Curve.Interpolate insert rejects gaps, non-finite values, unknown fields and methods");
    }
    const std::array<std::string, 3> forms{{
        "Curve.Interpolate();", "Curve.Interpolate(-500);",
        "Curve.Interpolate(800,0.05);"}};
    for (unsigned arity = 0; arity < forms.size(); ++arity) {
        const std::string before_insert = read_source(include_path);
        const std::string id = "interpolate-insert-" + std::to_string(arity);
        const double distance = 23.0 + arity;
        OwnTrackInsertBatch insert(target, {{
            id, "curve", "Curve.Interpolate", std::to_string(distance),
            arity == 0 ? "" : (arity == 1 ? "-500" : "800"),
            arity == 2 ? "0.05" : "", ""}});
        KvEditReportSnapshot dry{};
        check(kv_edit_dry_run_typed(reloaded.value, &insert.batch, &dry,
                                    sizeof(dry)) != 0 && dry.ok &&
                  dry.full_reparse_ok && dry.non_target_changed_count == 0 &&
                  dry.insert_count == 1,
              "Curve.Interpolate overload insert dry run fully validates");
        const auto inserted_matches = [&](const KvMapSnapshot& snapshot,
                                           const KvCurveRow* row) {
            return row && row->argument_count == arity &&
                map_string(snapshot, row->method) == "Curve.Interpolate" &&
                nearly_equal(row->distance, distance) &&
                map_string(snapshot, row->file_path) == target &&
                row->radius.kind == (arity ? KV_VALUE_NUMBER : KV_VALUE_NULL) &&
                row->cant.kind == (arity == 2 ? KV_VALUE_NUMBER : KV_VALUE_NULL) &&
                (arity == 0 || nearly_equal(row->radius.number_value, arity == 1 ? -500 : 800)) &&
                (arity != 2 || nearly_equal(row->cant.number_value, 0.05));
        };
        for (int replay = 0; replay < 2; ++replay) {
            KvEditReportSnapshot applied{};
            check(kv_edit_apply_to_memory_typed(reloaded.value, &insert.batch,
                      &applied, sizeof(applied)) != 0 && applied.ok &&
                      applied.full_reparse_ok && applied.non_target_changed_count == 0,
                  "Curve.Interpolate overload insert applies and reapplies to memory");
            KvMapSnapshot snapshot{};
            check(kv_get_map_snapshot(reloaded.value, KV_MAP_SNAPSHOT_VERSION,
                      &snapshot, sizeof(snapshot)) != 0 &&
                      snapshot.curve_count == 4 + arity &&
                      inserted_matches(snapshot, find_curve(snapshot, id)) &&
                      read_source(include_path) == before_insert &&
                      read_source(fixture.map_path) == root_before &&
                      read_source(random_path) == random_before,
                  "Curve.Interpolate insert retains typed shape, stable insert id and physical sources");
            if (replay == 0) {
                check(kv_edit_reset_memory(reloaded.value) != 0,
                      "Curve.Interpolate insert Reset succeeds");
                KvMapSnapshot reset_insert{};
                check(kv_get_map_snapshot(reloaded.value, KV_MAP_SNAPSHOT_VERSION,
                          &reset_insert, sizeof(reset_insert)) != 0 &&
                          reset_insert.curve_count == 3 + arity &&
                          !find_curve(reset_insert, id),
                      "Curve.Interpolate insert Reset removes only the unsaved row");
            }
        }
        KvEditReportSnapshot saved{};
        check(kv_edit_commit_typed(reloaded.value, &saved, sizeof(saved)) != 0 &&
                  saved.ok && saved.full_reparse_ok && saved.changed_file_count == 1,
              "Curve.Interpolate overload insert commits only its temporary Include");
        bool saved_id = false;
        for (std::uint64_t i = 0; i < saved.committed_row_count; ++i) {
            saved_id = saved_id || arena_view(saved.string_data, saved.string_size,
                                              saved.committed_rows[i].edit_id) == id;
        }
        check(saved_id, "Curve.Interpolate insert id survives Commit reconciliation");
        const std::string saved_text = read_source(include_path);
        check(saved_text.find(forms[arity]) != std::string::npos &&
                  saved_text.find("BveTs Map 2.02:shift_jis\r\n") == 0 &&
                  saved_text.find("Curve.Interpolate($radius); # keep radius expression\r\n") !=
                      std::string::npos &&
                  saved_text.find("Curve.Interpolate(700,0.125); # keep cant comment\r\n") !=
                      std::string::npos &&
                  read_source(fixture.map_path) == root_before &&
                  read_source(random_path) == random_before,
              "Curve.Interpolate insert Save preserves official forms, expressions, comments and encoding");
        MapHandle fresh(kv_load_map_ex(fixture.path_utf8().c_str(), 5.0,
                                     KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
        KvMapSnapshot fresh_snapshot{};
        check(fresh.value && kv_get_map_snapshot(fresh.value, KV_MAP_SNAPSHOT_VERSION,
                  &fresh_snapshot, sizeof(fresh_snapshot)) != 0 &&
                  fresh_snapshot.curve_count == 4 + arity,
              "Curve.Interpolate overload insert fresh Reload succeeds");
        const KvCurveRow* fresh_row = nullptr;
        for (std::uint64_t i = 0; i < fresh_snapshot.curve_count; ++i) {
            if (nearly_equal(fresh_snapshot.curves[i].distance, distance)) {
                fresh_row = &fresh_snapshot.curves[i];
            }
        }
        check(inserted_matches(fresh_snapshot, fresh_row) &&
                  fresh_row->order > fresh_snapshot.curves[1].order &&
                  fresh_row->order < fresh_snapshot.curves[fresh_snapshot.curve_count - 1].order &&
                  !map_string(fresh_snapshot, fresh_row->metadata.edit_id).empty(),
              "Curve.Interpolate insert fresh Reload retains typed values and source order");
    }
}

void other_track_insert_contract() {
    TempFixture fixture;
    MapHandle handle(kv_load_map_ex(
        fixture.path_utf8().c_str(), 25.0,
        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    check(handle.value != nullptr, "other-track insert fixture load");
    if (!handle.value) return;

    KvMapSnapshot baseline{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &baseline, sizeof(baseline)) != 0 &&
              baseline.other_track_change_count == 2 &&
              baseline.other_track_count == 1,
          "other-track insert baseline snapshot");
    if (baseline.other_track_change_count == 0 || !baseline.other_track_changes) return;
    const KvOtherTrackChangeRow& source_row = baseline.other_track_changes[0];
    check(source_row.metadata.source_file_index < baseline.source_file_count,
          "other-track insert source index");
    if (source_row.metadata.source_file_index >= baseline.source_file_count) return;
    const std::string source_path = map_string(
        baseline, baseline.source_files[source_row.metadata.source_file_index].file_path);
    const std::uint64_t baseline_change_count = baseline.other_track_change_count;
    const std::uint64_t baseline_track_count = baseline.other_track_count;

    const std::vector<OtherTrackInsertSpec> valid_specs = {
        {"typed-contract-other-position-xy", "Track.Position", "1", "'Insert-Other'", {"1", "2"}},
        {"typed-contract-other-position-xyh", "Track.Position", "2", "'insert-other'", {"3", "4", "5"}},
        {"typed-contract-other-position-xyhv", "Track.Position", "3", "'INSERT-OTHER'", {"6", "7", "8", "9"}},
        {"typed-contract-other-x-none", "Track.X.Interpolate", "4", "'insert-other'", {}},
        {"typed-contract-other-x-x", "Track.X.Interpolate", "5", "'insert-other'", {"10"}},
        {"typed-contract-other-x-radius", "Track.X.Interpolate", "6", "'insert-other'", {"11", "12"}},
        {"typed-contract-other-y-none", "Track.Y.Interpolate", "7", "'insert-other'", {}},
        {"typed-contract-other-y-y", "Track.Y.Interpolate", "8", "'insert-other'", {"13"}},
        {"typed-contract-other-y-radius", "Track.Y.Interpolate", "9", "'insert-other'", {"14", "15"}},
        {"typed-contract-other-cant-gauge", "Track.Cant.SetGauge", "10", "'insert-other'", {"1.435"}},
        {"typed-contract-other-cant-center", "Track.Cant.SetCenter", "11", "'insert-other'", {"0.1"}},
        {"typed-contract-other-cant-function", "Track.Cant.SetFunction", "12", "'insert-other'", {"1"}},
        {"typed-contract-other-cant-transition", "Track.Cant.BeginTransition", "13", "'insert-other'", {}},
        {"typed-contract-other-cant-begin", "Track.Cant.Begin", "14", "'insert-other'", {"0.2"}},
        {"typed-contract-other-cant-end", "Track.Cant.End", "15", "'insert-other'", {}},
        {"typed-contract-other-cant-interpolate-none", "Track.Cant.Interpolate", "16", "'insert-other'", {}},
        {"typed-contract-other-numeric", "Track.Cant.Interpolate", "17", "1", {"0.3"}},
    };
    OtherTrackInsertBatch valid(source_path, valid_specs);
    KvEditReportSnapshot dry_report{};
    check(kv_edit_dry_run_typed(handle.value, &valid.batch, &dry_report,
                                sizeof(dry_report)) != 0,
          "other-track insert dry-run call");
    validate_report(dry_report);
    check(dry_report.ok && dry_report.full_reparse_ok &&
              dry_report.insert_count == static_cast<int>(valid_specs.size()) &&
              dry_report.non_target_changed_count == 0,
          "all official other-track insert forms validate without non-target changes");

    KvEditReportSnapshot applied_report{};
    check(kv_edit_apply_to_memory_typed(
              handle.value, &valid.batch, &applied_report,
              sizeof(applied_report)) != 0 && applied_report.ok &&
              applied_report.full_reparse_ok &&
              applied_report.insert_count == static_cast<int>(valid_specs.size()),
          "other-track insert apply-to-memory");
    KvMapSnapshot applied{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &applied, sizeof(applied)) != 0,
          "other-track insert applied snapshot");
    bool rows_match = applied.other_track_change_count ==
        baseline_change_count + valid_specs.size();
    for (const OtherTrackInsertSpec& spec : valid_specs) {
        const KvOtherTrackChangeRow* row = find_other_track_change(applied, spec.change_id);
        rows_match = rows_match && row &&
            map_string(applied, row->method) == spec.method &&
            nearly_equal(row->distance, std::stod(spec.distance)) &&
            row->parameters.count == spec.parameters.size() &&
            map_string(applied, row->file_path) == source_path;
        if (!row || row->parameters.count != spec.parameters.size() ||
            !span_valid(row->parameters, applied.value_count)) {
            rows_match = false;
            continue;
        }
        for (size_t index = 0; index < spec.parameters.size(); ++index) {
            const KvValue& parameter = applied.values[row->parameters.offset + index];
            rows_match = rows_match && parameter.kind == KV_VALUE_NUMBER &&
                nearly_equal(parameter.number_value, std::stod(spec.parameters[index]));
        }
    }
    check(rows_match,
          "other-track inserts preserve all official methods, parameters, target file, and stable ids");
    const KvOtherTrackChangeRow* string_key_row = find_other_track_change(
        applied, "typed-contract-other-position-xy");
    const KvOtherTrackChangeRow* numeric_key_row = find_other_track_change(
        applied, "typed-contract-other-numeric");
    size_t normalized_string_track_count = 0;
    size_t numeric_track_count = 0;
    size_t quoted_numeric_track_count = 0;
    for (std::uint64_t index = 0; index < applied.other_track_count; ++index) {
        const std::string key = map_string(applied, applied.other_tracks[index].key);
        normalized_string_track_count += key == "'insert-other'" ? 1u : 0u;
        numeric_track_count += key == "1" ? 1u : 0u;
        quoted_numeric_track_count += key == "'1'" ? 1u : 0u;
    }
    check(applied.other_track_count == baseline_track_count + 2 &&
              normalized_string_track_count == 1 && numeric_track_count == 1 &&
              quoted_numeric_track_count == 1 && string_key_row &&
              string_track_key_equals(applied, string_key_row->track_key, "Insert-Other") &&
              numeric_key_row && numeric_key_row->track_key.kind == KV_VALUE_NUMBER &&
              nearly_equal(numeric_key_row->track_key.number_value, 1.0),
          "new normalized key creates one track, case variants reuse it, and numeric/string keys remain distinct");

    check(kv_edit_reset_memory(handle.value) != 0,
          "other-track insert reset call");
    KvMapSnapshot reset{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &reset, sizeof(reset)) != 0 &&
              reset.other_track_change_count == baseline_change_count &&
              reset.other_track_count == baseline_track_count &&
              !find_other_track_change(reset, "typed-contract-other-position-xy") &&
              !find_other_track_change(reset, "typed-contract-other-numeric"),
          "other-track insert reset restores the disk baseline");

    auto rejected_insert = [&](const char* label, const char* expected_error,
                               const OtherTrackInsertSpec& spec) {
        OtherTrackInsertBatch invalid(source_path, {spec});
        KvEditReportSnapshot report{};
        check(kv_edit_dry_run_typed(handle.value, &invalid.batch, &report,
                                    sizeof(report)) != 0, label);
        validate_report(report);
        check(!report.ok && edit_report_has_error_containing(report, expected_error), label);
    };
    rejected_insert("other-track legacy Gauge insert rejected",
                    "unsupported insert method Track.Gauge", {
                        "typed-contract-other-legacy-gauge", "Track.Gauge", "20", "'legacy'", {"1.435"},
                    });
    rejected_insert("other-track legacy Cant insert rejected",
                    "unsupported insert method Track.Cant", {
                        "typed-contract-other-legacy-cant", "Track.Cant", "20", "'legacy'", {"0.1"},
                    });
    rejected_insert("other-track wrong Position arity rejected",
                    "invalid parameter count for other-track insert method Track.Position", {
                        "typed-contract-other-bad-position", "Track.Position", "20", "'bad'", {"1"},
                    });
    rejected_insert("other-track SetFunction id rejected",
                    "Track.Cant.SetFunction insert requires id 0 or 1", {
                        "typed-contract-other-bad-function", "Track.Cant.SetFunction", "20", "'bad'", {"2"},
                    });

    KvEditReportSnapshot reapply_report{};
    check(kv_edit_apply_to_memory_typed(
              handle.value, &valid.batch, &reapply_report,
              sizeof(reapply_report)) != 0 && reapply_report.ok &&
              reapply_report.full_reparse_ok,
          "other-track insert reapply before commit");
    KvEditReportSnapshot commit_report{};
    check(kv_edit_commit_typed(handle.value, &commit_report, sizeof(commit_report)) != 0,
          "other-track insert commit call");
    validate_report(commit_report);
    check(commit_report.ok && commit_report.full_reparse_ok &&
              commit_report.changed_file_count == 1 && commit_report.changed_files &&
              arena_view(commit_report.string_data, commit_report.string_size,
                         commit_report.changed_files[0]) == source_path,
          "other-track insert commit writes only the requested target source");
    bool committed_ids_match = commit_report.committed_rows != nullptr;
    if (committed_ids_match) {
        for (const OtherTrackInsertSpec& spec : valid_specs) {
            const bool found = std::any_of(
                commit_report.committed_rows,
                commit_report.committed_rows + commit_report.committed_row_count,
                [&](const KvEditCommittedRow& row) {
                    return arena_view(commit_report.string_data, commit_report.string_size,
                                      row.row_kind) == "otherTrack.change" &&
                        arena_view(commit_report.string_data, commit_report.string_size,
                                   row.edit_id) == spec.change_id;
                });
            committed_ids_match = committed_ids_match && found;
        }
    }
    check(committed_ids_match,
          "other-track insert commit retains stable identities for every inserted row");

    MapHandle reloaded(kv_load_map_ex(
        fixture.path_utf8().c_str(), 25.0,
        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    check(reloaded.value != nullptr, "other-track insert reload");
    if (!reloaded.value) return;
    KvMapSnapshot reloaded_snapshot{};
    check(kv_get_map_snapshot(reloaded.value, KV_MAP_SNAPSHOT_VERSION,
                              &reloaded_snapshot, sizeof(reloaded_snapshot)) != 0,
          "other-track insert reloaded snapshot");
    bool reloaded_rows_match = reloaded_snapshot.other_track_change_count ==
        baseline_change_count + valid_specs.size() &&
        reloaded_snapshot.other_track_count == baseline_track_count + 2;
    for (const OtherTrackInsertSpec& spec : valid_specs) {
        bool found = false;
        for (std::uint64_t index = 0;
             index < reloaded_snapshot.other_track_change_count; ++index) {
            const KvOtherTrackChangeRow& row = reloaded_snapshot.other_track_changes[index];
            if (map_string(reloaded_snapshot, row.method) != spec.method ||
                !nearly_equal(row.distance, std::stod(spec.distance)) ||
                row.parameters.count != spec.parameters.size() ||
                map_string(reloaded_snapshot, row.file_path) != source_path) {
                continue;
            }
            found = !map_string(reloaded_snapshot, row.metadata.edit_id).empty();
            for (size_t parameter = 0; found && parameter < spec.parameters.size(); ++parameter) {
                const KvValue& value = reloaded_snapshot.values[
                    row.parameters.offset + parameter];
                found = value.kind == KV_VALUE_NUMBER &&
                    nearly_equal(value.number_value, std::stod(spec.parameters[parameter]));
            }
            if (found) break;
        }
        reloaded_rows_match = reloaded_rows_match && found;
    }
    check(reloaded_rows_match,
          "other-track insert save/reload retains source, typed snapshots, and edit identities");
    std::ifstream committed_source(fixture.map_path, std::ios::binary);
    const std::string committed_text{
        std::istreambuf_iterator<char>(committed_source),
        std::istreambuf_iterator<char>()};
    const std::vector<std::string> official_source_forms = {
        "Track['Insert-Other'].Position(1,2);",
        "Track['insert-other'].Position(3,4,5);",
        "Track['INSERT-OTHER'].Position(6,7,8,9);",
        "Track['insert-other'].X.Interpolate();",
        "Track['insert-other'].X.Interpolate(10);",
        "Track['insert-other'].X.Interpolate(11,12);",
        "Track['insert-other'].Y.Interpolate();",
        "Track['insert-other'].Y.Interpolate(13);",
        "Track['insert-other'].Y.Interpolate(14,15);",
        "Track['insert-other'].Cant.SetGauge(1.435);",
        "Track['insert-other'].Cant.SetCenter(0.1);",
        "Track['insert-other'].Cant.SetFunction(1);",
        "Track['insert-other'].Cant.BeginTransition();",
        "Track['insert-other'].Cant.Begin(0.2);",
        "Track['insert-other'].Cant.End();",
        "Track['insert-other'].Cant.Interpolate();",
        "Track[1].Cant.Interpolate(0.3);",
    };
    bool official_source_forms_present = true;
    for (const std::string& statement : official_source_forms) {
        official_source_forms_present = official_source_forms_present &&
            committed_text.find(statement) != std::string::npos;
    }
    check(official_source_forms_present &&
              committed_text.find("Track['legacy'].Gauge(") == std::string::npos &&
              committed_text.find("Track['legacy'].Cant(") == std::string::npos,
          "other-track insert source uses only the official current forms");
}

void include_distance_scope_contract() {
    // Moboso keeps distance per file while sharing ordinary variables.
    const std::array<double, 13> offsets{{
        0, 0, 4.8, 9.6, 14.4, 20, 24.8, 29.6, 34.4, 40, 44.8, 49.6, 54.4,
    }};
    for (const bool legacy_encoding : {false, true}) {
        TempFixture fixture;
        const auto directory = fixture.directory / std::filesystem::u8path(u8"里程");
        std::filesystem::create_directory(directory);
        fixture.map_path = directory / "map.txt";
        const std::string header = legacy_encoding
            ? "BveTs Map 2.02:shift_jis\n" : "BveTs Map 2.02:utf-8\n";
        std::vector<std::pair<std::filesystem::path, std::string>> originals;
        auto write = [&](const char* name, std::string text) {
            if (legacy_encoding) {
                size_t at = 0;
                while ((at = text.find('\n', at)) != std::string::npos) {
                    text.insert(at, 1, '\r');
                    at += 2;
                }
            }
            const auto path = directory / name;
            std::ofstream output(path, std::ios::binary | std::ios::trunc);
            output << text;
            output.close();
            check(!output.fail(), "distance scope fixture write");
            originals.emplace_back(path, std::move(text));
        };
        write("structures.csv", "BveTs Structure List 2.00:utf-8\npole,pole.x\n");
        write("first.txt", header + "$dis+20;\n");
        write("second.txt", header + "$dis+40;\n");
        std::string psd = header;
        for (double offset : offsets) {
            psd += "$dis+" + std::to_string(offset) + ";\n"
                "Structure['pole'].Put($rail,$x+0,$y+0,$z+0,$rx+0,$ry+0,$rz+0,1,24.99);\n";
        }
        write("psd.txt", psd);
        write("grandchild.txt", header +
            "distance+5;Structure['pole'].Put(0,91,0,0,0,0,0,1,25);\n"
            "$shared=$shared+1;\n");
        write("nested.txt", header +
            "Structure['pole'].Put(0,90,0,0,0,0,0,1,25);\n"
            "distance+11;include 'grandchild.txt';\n"
            "Structure['pole'].Put(0,92,0,0,0,0,0,1,25);\n");
        write("repeat.txt", header +
            "distance+2;Structure['pole'].Put(0,93,0,0,0,0,0,1,25);\n"
            "$shared=$shared+1;\n");
        write("map.txt", header +
            "Structure.Load('structures.csv');\n0;Curve.SetGauge(1.067);\n"
            "2500;$dis=distance;include 'first.txt';\n"
            "$dis=distance;include 'second.txt';\n"
            "$dis=distance;$rail='';$x=-1.6;$y=2;$z=3;$rx=4;$ry=5;$rz=6;\n"
            "include 'psd.txt';\nStructure['pole'].Put(0,99,0,0,0,0,0,1,25);\n"
            "distance+7;Structure['pole'].Put(0,98,0,0,0,0,0,1,25);\n"
            "$shared=10;include 'nested.txt';include 'repeat.txt';include 'repeat.txt';\n"
            "Structure['pole'].Put(0,$shared,0,0,0,0,0,1,25);\n");
        for (unsigned flags = 0; flags < 4; ++flags) {
            for (int reload = 0; reload < 2; ++reload) {
                MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 1.0, flags));
                KvMapSnapshot snapshot{};
                check(handle.value && kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                    &snapshot, sizeof(snapshot)), "distance scope snapshot");
                if (!handle.value || !snapshot.structure_puts) continue;
                check(snapshot.structure_put_count == 21, "distance scope row count");
                size_t psd_index = 0;
                size_t repeats = 0;
                std::set<std::string> repeated_ids;
                std::string parent_id;
                std::string parent_hash;
                for (uint64_t i = 0; i < snapshot.structure_put_count; ++i) {
                    const auto& row = snapshot.structure_puts[i];
                    double expected = 2507;
                    if (nearly_equal(row.x, -1.6)) {
                        if (psd_index >= offsets.size()) { check(false, "extra PSD row"); continue; }
                        expected = 2500 + offsets[psd_index++];
                        check(nearly_equal(row.y, 2) && nearly_equal(row.z, 3) &&
                            nearly_equal(row.rx, 4) && nearly_equal(row.ry, 5) &&
                            nearly_equal(row.rz, 6) && nearly_equal(row.span, 24.99) &&
                            nearly_equal(row.tilt, 1), "all variable placement parameters");
                        check(map_string(snapshot, row.file_path) ==
                            (directory / "psd.txt").u8string(), "PSD physical source");
                    } else if (row.x == 99) {
                        expected = 2500;
                        parent_id = map_string(snapshot, row.metadata.edit_id);
                        if (row.metadata.source_file_index < snapshot.source_file_count) {
                            parent_hash = map_string(snapshot,
                                snapshot.source_files[row.metadata.source_file_index].source_hash);
                        }
                    } else if (row.x == 90) expected = 0;
                    else if (row.x == 91) expected = 5;
                    else if (row.x == 92) expected = 11;
                    else if (row.x == 93) {
                        expected = 2;
                        ++repeats;
                        repeated_ids.insert(map_string(snapshot, row.metadata.edit_id));
                    } else {
                        check(row.x == 98 || row.x == 13,
                            "shared variables propagate through nested and speculative Includes");
                    }
                    check(nearly_equal(row.distance, expected), "file-local placement distance");
                }
                check(psd_index == offsets.size() && repeats == 2, "PSD and repeated Include counts");
                if ((snapshot.capabilities & KV_MAP_CAP_EDIT_METADATA) != 0) {
                    check(repeated_ids.size() == 2, "repeated Include edit identities distinct");
                    bool parent_expression = false;
                    bool psd_expression = false;
                    for (uint64_t i = 0; i < snapshot.statement_count; ++i) {
                        const auto& statement = snapshot.statements[i];
                        if (map_string(snapshot, statement.statement_kind) == "Structure.Put" &&
                            map_string(snapshot, statement.raw_arguments) == "0,99,0,0,0,0,0,1,25") {
                            parent_expression = map_string(snapshot, statement.distance_expression) == "2500";
                        }
                        if (map_string(snapshot, statement.raw_arguments).find("$rail,$x+0") == 0) {
                            psd_expression = map_string(snapshot, statement.distance_expression).find("$dis+") == 0 &&
                                statement.source.include_stack.count == 2;
                        }
                    }
                    check(parent_expression && psd_expression, "file-local distance source expressions");
                    UpdateBatch update(parent_id, parent_hash, "100");
                    KvEditReportSnapshot report{};
                    check(kv_edit_dry_run_typed(handle.value, &update.batch, &report, sizeof(report)) &&
                        report.ok && report.full_reparse_ok, "distance scope edit dry run");
                    check(kv_edit_apply_to_memory_typed(handle.value, &update.batch, &report, sizeof(report)) &&
                        report.ok && report.full_reparse_ok && report.non_target_changed_count == 0,
                        "distance scope memory Apply preserves non-target semantics");
                    KvMapSnapshot applied{};
                    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION, &applied, sizeof(applied)),
                        "distance scope applied snapshot");
                    const auto* changed = find_structure(applied, parent_id);
                    check(changed && nearly_equal(changed->x, 100) && nearly_equal(changed->distance, 2500),
                        "parent edit retains local distance");
                    check(kv_edit_reset_memory(handle.value), "distance scope Reset");
                    KvMapSnapshot restored{};
                    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION, &restored, sizeof(restored)),
                        "distance scope restored snapshot");
                    const auto* original = find_structure(restored, parent_id);
                    check(original && nearly_equal(original->x, 99) && nearly_equal(original->distance, 2500),
                        "distance scope Reset restores parent");
                }
                for (const auto& [path, original] : originals) {
                    std::ifstream input(path, std::ios::binary);
                    const std::string bytes{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
                    check(bytes == original, "distance scope fixture source bytes unchanged");
                }
            }
        }
    }
}

void line_ending_edit_contract() {
    TempFixture fixture;
    const std::filesystem::path include_path = fixture.directory / "include.txt";
    auto convert_newlines = [](std::string_view text, std::string_view newline) {
        std::string output;
        for (char ch : text) {
            if (ch == '\n') output.append(newline);
            else output.push_back(ch);
        }
        return output;
    };
    auto write_fixture_file = [&](const std::filesystem::path& path,
                                  std::string_view text,
                                  std::string_view newline,
                                  bool utf8_bom) {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        if (utf8_bom) output.write("\xEF\xBB\xBF", 3);
        const std::string bytes = convert_newlines(text, newline);
        output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    };
    auto read_bytes = [](const std::filesystem::path& path) {
        std::ifstream input(path, std::ios::binary);
        return std::vector<char>(std::istreambuf_iterator<char>(input),
                                 std::istreambuf_iterator<char>());
    };
    auto newline_is_preserved = [](const std::vector<char>& bytes,
                                   std::string_view newline) {
        size_t terminators = 0;
        for (size_t index = 0; index < bytes.size(); ++index) {
            if (bytes[index] == '\r') {
                if (newline == "\r\n") {
                    if (index + 1 >= bytes.size() || bytes[index + 1] != '\n') return false;
                    ++index;
                } else if (newline != "\r") {
                    return false;
                }
                ++terminators;
            } else if (bytes[index] == '\n') {
                if (newline != "\n") return false;
                ++terminators;
            }
        }
        return terminators != 0;
    };
    auto has_utf8_bom = [](const std::vector<char>& bytes) {
        return bytes.size() >= 3 &&
            static_cast<unsigned char>(bytes[0]) == 0xef &&
            static_cast<unsigned char>(bytes[1]) == 0xbb &&
            static_cast<unsigned char>(bytes[2]) == 0xbf;
    };

    struct LogicalBaseline {
        bool initialized = false;
        std::uint64_t statement_count = 0;
        std::string structure_edit_id;
        std::string signal_edit_id;
        int structure_line = 0;
        int structure_line_end = 0;
        int signal_line = 0;
        int signal_line_end = 0;
    };
    const std::array<std::pair<std::string_view, std::string_view>, 3> newline_cases{{
        {"lf", "\n"}, {"crlf", "\r\n"}, {"cr", "\r"},
    }};
    const std::array<std::pair<std::string_view, bool>, 2> encoding_cases{{
        {"utf-8", true}, {"cp932", false},
    }};

    for (const auto& [encoding, utf8_bom] : encoding_cases) {
        LogicalBaseline logical_baseline;
        for (const auto& [newline_name, newline] : newline_cases) {
            const std::string encoding_name(encoding);
            write_fixture_file(
                fixture.map_path,
                "BveTs Map 2.02:" + encoding_name + "\n"
                "# root comment\n0;\nStructure.Load('structures.csv');\n"
                "Signal.Load('signals.csv');\nInclude 'include.txt';\n",
                newline, utf8_bom);
            write_fixture_file(
                include_path,
                "BveTs Map 2.02:" + encoding_name + "\n"
                "// include comment\n100;\n"
                "Structure['pole'].Put('0',1,2,3,0,0,0,0,25);\n",
                newline, utf8_bom);
            write_fixture_file(
                fixture.directory / "structures.csv",
                "BveTs Structure List 1.00:" + encoding_name + "\n"
                "pole,pole.x\nglare,glare.x\n",
                newline, utf8_bom);
            write_fixture_file(
                fixture.directory / "signals.csv",
                "BveTs Signal Aspects List 2.00:" + encoding_name + "\n"
                "aspect,pole\n,glare\n",
                newline, utf8_bom);
            const std::vector<char> root_before = read_bytes(fixture.map_path);
            std::string structure_edit_id;
            std::string signal_edit_id;

            {
                MapHandle handle(kv_load_map_ex(
                    fixture.path_utf8().c_str(), 25.0,
                    KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
                check(handle.value != nullptr, "line-ending fixture loads");
                if (!handle.value) continue;
                KvMapSnapshot snapshot{};
                check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                          &snapshot, sizeof(snapshot)) != 0,
                      "line-ending fixture snapshot");
                check(snapshot.structure_put_count == 1 && snapshot.signal_aspect_count == 1,
                      "line-ending fixture typed rows");
                if (snapshot.structure_put_count != 1 || snapshot.signal_aspect_count != 1) continue;
                const KvStructurePutRow& structure = snapshot.structure_puts[0];
                const KvSignalAspectRow& signal = snapshot.signal_aspects[0];
                structure_edit_id = map_string(snapshot, structure.metadata.edit_id);
                signal_edit_id = map_string(snapshot, signal.metadata.edit_id);
                const KvSourceFileRow& structure_source =
                    snapshot.source_files[structure.metadata.source_file_index];
                const KvSourceFileRow& signal_source =
                    snapshot.source_files[signal.metadata.source_file_index];
                check(map_string(snapshot, structure_source.newline) == newline_name &&
                          map_string(snapshot, signal_source.newline) == newline_name,
                      "line-ending source kind");
                check(map_string(snapshot, structure_source.encoding) == encoding &&
                          map_string(snapshot, signal_source.encoding) == encoding,
                      "line-ending source encoding");
                check(structure.metadata.line == 4 && structure.metadata.line_end == 4 &&
                          signal.metadata.line == 2 && signal.metadata.line_end == 3,
                      "line-ending logical line spans");
                if (!logical_baseline.initialized) {
                    logical_baseline = {true, snapshot.statement_count,
                                        structure_edit_id, signal_edit_id,
                                        structure.metadata.line, structure.metadata.line_end,
                                        signal.metadata.line, signal.metadata.line_end};
                } else {
                    check(snapshot.statement_count == logical_baseline.statement_count &&
                              structure_edit_id == logical_baseline.structure_edit_id &&
                              signal_edit_id == logical_baseline.signal_edit_id,
                          "line-ending semantics and edit identity parity");
                    check(structure.metadata.line == logical_baseline.structure_line &&
                              structure.metadata.line_end == logical_baseline.structure_line_end &&
                              signal.metadata.line == logical_baseline.signal_line &&
                              signal.metadata.line_end == logical_baseline.signal_line_end,
                          "line-ending source span parity");
                }

                UpdateBatch update(
                    structure_edit_id, map_string(snapshot, structure_source.source_hash),
                    "7", "x");
                KvEditReportSnapshot apply_report{};
                check(kv_edit_apply_to_memory_typed(
                          handle.value, &update.batch, &apply_report,
                          sizeof(apply_report)) != 0 && apply_report.ok,
                      "line-ending map apply-to-memory");
                KvEditReportSnapshot commit_report{};
                check(kv_edit_commit_typed(handle.value, &commit_report,
                                           sizeof(commit_report)) != 0 && commit_report.ok,
                      "line-ending map commit");
            }

            check(read_bytes(fixture.map_path) == root_before,
                  "line-ending root Include file remains unchanged");
            const std::vector<char> include_after = read_bytes(include_path);
            check(newline_is_preserved(include_after, newline) &&
                      has_utf8_bom(include_after) == utf8_bom,
                  "line-ending map encoding and terminators preserved");

            {
                MapHandle reloaded(kv_load_map_ex(
                    fixture.path_utf8().c_str(), 25.0,
                    KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
                KvMapSnapshot snapshot{};
                check(reloaded.value && kv_get_map_snapshot(
                          reloaded.value, KV_MAP_SNAPSHOT_VERSION,
                          &snapshot, sizeof(snapshot)) != 0,
                      "line-ending map reload");
                if (!reloaded.value || snapshot.structure_put_count != 1 ||
                    snapshot.signal_aspect_count != 1) continue;
                check(map_string(snapshot, snapshot.structure_puts[0].metadata.edit_id) ==
                          structure_edit_id &&
                          std::abs(snapshot.structure_puts[0].x - 7.0) < 1e-9,
                      "line-ending map reload identity and value");
                const KvSignalAspectRow& signal = snapshot.signal_aspects[0];
                const KvSourceFileRow& signal_source =
                    snapshot.source_files[signal.metadata.source_file_index];
                UpdateBatch delete_glare(
                    signal_edit_id, map_string(snapshot, signal_source.source_hash),
                    "1", "deleteGlare");
                KvEditReportSnapshot apply_report{};
                check(kv_edit_apply_to_memory_typed(
                          reloaded.value, &delete_glare.batch, &apply_report,
                          sizeof(apply_report)) != 0 && apply_report.ok,
                      "line-ending Signal Aspects apply-to-memory");
                KvEditReportSnapshot commit_report{};
                check(kv_edit_commit_typed(reloaded.value, &commit_report,
                                           sizeof(commit_report)) != 0 && commit_report.ok,
                      "line-ending Signal Aspects commit");
            }

            const std::vector<char> signal_after =
                read_bytes(fixture.directory / "signals.csv");
            check(newline_is_preserved(signal_after, newline) &&
                      has_utf8_bom(signal_after) == utf8_bom,
                  "line-ending Signal Aspects encoding and terminators preserved");
            MapHandle final_reload(kv_load_map_ex(
                fixture.path_utf8().c_str(), 25.0,
                KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
            KvMapSnapshot final_snapshot{};
            check(final_reload.value && kv_get_map_snapshot(
                      final_reload.value, KV_MAP_SNAPSHOT_VERSION,
                      &final_snapshot, sizeof(final_snapshot)) != 0 &&
                      final_snapshot.signal_aspect_count == 1,
                  "line-ending Signal Aspects reload");
            if (final_reload.value && final_snapshot.signal_aspect_count == 1) {
                const KvSignalAspectRow& signal = final_snapshot.signal_aspects[0];
                check(map_string(final_snapshot, signal.metadata.edit_id) == signal_edit_id &&
                          signal.structure_keys.count == signal.metadata.reserved,
                      "line-ending Signal Aspects row reconnection");
            }
        }
    }

    auto check_decoded_source_position = [&](TempFixture& position_fixture,
                                             const char* expected_statement,
                                             const char* label) {
        MapHandle handle(kv_load_map_ex(
            position_fixture.path_utf8().c_str(), 25.0,
            KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
        check(handle.value != nullptr, label);
        if (!handle.value) return;
        KvMapSnapshot snapshot{};
        check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                  &snapshot, sizeof(snapshot)) != 0 &&
                  snapshot.structure_put_count == 1,
              "decoded source-position snapshot");
        if (snapshot.structure_put_count != 1) return;
        const KvStructurePutRow& row = snapshot.structure_puts[0];
        const KvSourceFileRow& source =
            snapshot.source_files[row.metadata.source_file_index];
        UpdateBatch update(
            map_string(snapshot, row.metadata.edit_id),
            map_string(snapshot, source.source_hash), "7", "x");
        KvEditReportSnapshot report{};
        check(kv_edit_apply_to_memory_typed(
                  handle.value, &update.batch, &report, sizeof(report)) != 0 &&
                  report.ok,
              "decoded source-position apply");
        const char* source_text = kv_get_source_text(
            handle.value, position_fixture.path_utf8().c_str());
        const bool statement_preserved = source_text &&
            std::string_view(source_text).find(expected_statement) !=
                std::string_view::npos;
        kv_free_string(source_text);
        check(statement_preserved,
              "decoded source-position preserves multibyte text and indentation");
        check(kv_edit_reset_memory(handle.value) != 0,
              "decoded source-position reset");
    };

    {
        TempFixture utf8_position_fixture;
        std::ofstream map(
            utf8_position_fixture.map_path, std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\n"
            << "Structure.Load('structures.csv');\n"
            << "0;\n"
            << "    Structure['電柱'].Put('0',1,2,3,0,0,0,0,25);\n";
        map.close();
        std::ofstream structures(
            utf8_position_fixture.directory / "structures.csv",
            std::ios::binary | std::ios::trunc);
        structures << "BveTs Structure List 1.00:utf-8\n電柱,pole.x\n";
        structures.close();
        check_decoded_source_position(
            utf8_position_fixture,
            "    Structure['電柱'].Put('0',7,2,3,0,0,0,0,25);",
            "UTF-8 multibyte source-position fixture loads");
    }

    {
        TempFixture utf16_position_fixture;
        write_utf16_file(
            utf16_position_fixture.map_path,
            u"BveTs Map 2.02:utf-16le\n"
            u"Structure.Load('structures.csv');\n"
            u"0;\n"
            u"    Structure['pole'].Put('0',1,2,3,0,0,0,0,25);\n",
            true);
        std::ofstream structures(
            utf16_position_fixture.directory / "structures.csv",
            std::ios::binary | std::ios::trunc);
        structures << "BveTs Structure List 1.00:utf-8\npole,pole.x\n";
        structures.close();
        check_decoded_source_position(
            utf16_position_fixture,
            "    Structure['pole'].Put('0',7,2,3,0,0,0,0,25);",
            "UTF-16 decoded source-position fixture loads");
    }
}

void sound3d_edit_contract() {
    TempFixture fixture(false, true);
    MapHandle handle(kv_load_map_ex(
        fixture.path_utf8().c_str(), 25.0,
        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    check(handle.value != nullptr, "Sound3D edit fixture load");
    if (!handle.value) return;

    KvMapSnapshot baseline{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &baseline, sizeof(baseline)) != 0,
          "Sound3D baseline snapshot");
    check(baseline.map_sound_3d_count == 1,
          "Sound3D fixture row present");
    if (baseline.map_sound_3d_count != 1) return;
    const KvMapSound3DRow& row = baseline.map_sounds_3d[0];
    const std::string edit_id = map_string(baseline, row.metadata.edit_id);
    check(!edit_id.empty() && nearly_equal(row.distance, 225.0) &&
              nearly_equal(row.x, 1.25) && nearly_equal(row.y, 2.5),
          "Sound3D baseline values and stable edit id");
    check(row.metadata.source_file_index < baseline.source_file_count,
          "Sound3D source index");
    if (edit_id.empty() || row.metadata.source_file_index >= baseline.source_file_count) {
        return;
    }
    const KvSourceFileRow& source =
        baseline.source_files[row.metadata.source_file_index];
    const std::string source_hash = map_string(baseline, source.source_hash);
    const std::string source_path = map_string(baseline, source.file_path);
    const auto read_source = [](const std::filesystem::path& path) {
        std::ifstream input(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input),
                           std::istreambuf_iterator<char>());
    };
    const std::string disk_before_apply = read_source(fixture.map_path);

    MultiFieldUpdateBatch xy_update(
        "typed-contract-sound3d-xy", edit_id, source_hash,
        {{"x", "3.125"}, {"y", "-0.75"}});
    KvEditReportSnapshot xy_dry_run{};
    check(kv_edit_dry_run_typed(handle.value, &xy_update.batch,
                                &xy_dry_run, sizeof(xy_dry_run)) != 0,
          "Sound3D x/y dry-run call");
    validate_report(xy_dry_run);
    check(xy_dry_run.ok && xy_dry_run.full_reparse_ok &&
              xy_dry_run.update_count == 1 &&
              xy_dry_run.non_target_changed_count == 0,
          "Sound3D x/y dry-run validation");

    KvEditReportSnapshot xy_applied_report{};
    check(kv_edit_apply_to_memory_typed(
              handle.value, &xy_update.batch,
              &xy_applied_report, sizeof(xy_applied_report)) != 0,
          "Sound3D x/y apply-to-memory call");
    validate_report(xy_applied_report);
    check(xy_applied_report.ok && xy_applied_report.full_reparse_ok &&
              xy_applied_report.non_target_changed_count == 0,
          "Sound3D x/y apply-to-memory validation");
    KvMapSnapshot xy_applied{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &xy_applied, sizeof(xy_applied)) != 0,
          "Sound3D x/y applied snapshot");
    const KvMapSound3DRow* xy_row = find_map_sound3d(xy_applied, edit_id);
    check(xy_row && nearly_equal(xy_row->distance, 225.0) &&
              nearly_equal(xy_row->x, 3.125) && nearly_equal(xy_row->y, -0.75) &&
              map_string(xy_applied, xy_row->metadata.edit_id) == edit_id,
          "Sound3D x/y in-memory values and stable edit id");
    const char* in_memory_source = kv_get_source_text(handle.value, source_path.c_str());
    check(in_memory_source && std::string_view(in_memory_source).find(
              "Sound3D['ambient'].Put(3.125,-0.75);") !=
              std::string_view::npos,
          "Sound3D x/y in-memory source keeps two arguments");
    if (in_memory_source) kv_free_string(in_memory_source);
    check(read_source(fixture.map_path) == disk_before_apply,
          "Sound3D Apply does not write the map file");
    MultiFieldUpdateBatch distance_update(
        "typed-contract-sound3d-distance", edit_id, source_hash,
        {{"distance", "240"}});
    KvEditReportSnapshot distance_dry_run{};
    check(kv_edit_dry_run_typed(handle.value, &distance_update.batch,
                                &distance_dry_run, sizeof(distance_dry_run)) != 0,
          "Sound3D distance dry-run call");
    validate_report(distance_dry_run);
    check(distance_dry_run.ok && distance_dry_run.full_reparse_ok &&
              distance_dry_run.update_count == 1 &&
              distance_dry_run.non_target_changed_count == 0,
          "Sound3D distance dry-run validation");

    KvEditReportSnapshot distance_applied_report{};
    check(kv_edit_apply_to_memory_typed(
              handle.value, &distance_update.batch,
              &distance_applied_report, sizeof(distance_applied_report)) != 0,
          "Sound3D distance apply-to-memory call");
    validate_report(distance_applied_report);
    check(distance_applied_report.ok && distance_applied_report.full_reparse_ok &&
              distance_applied_report.non_target_changed_count == 0,
          "Sound3D distance apply-to-memory validation");
    KvMapSnapshot distance_applied{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &distance_applied, sizeof(distance_applied)) != 0,
          "Sound3D distance applied snapshot");
    const KvMapSound3DRow* distance_row =
        find_map_sound3d(distance_applied, edit_id);
    check(distance_row && nearly_equal(distance_row->distance, 240.0) &&
              nearly_equal(distance_row->x, 3.125) &&
              nearly_equal(distance_row->y, -0.75) &&
              map_string(distance_applied, distance_row->metadata.edit_id) == edit_id,
          "Sound3D distance in-memory value and stable edit id");

    KvEditReportSnapshot commit_report{};
    check(kv_edit_commit_typed(handle.value, &commit_report,
                               sizeof(commit_report)) != 0,
          "Sound3D Save call");
    validate_report(commit_report);
    check(commit_report.ok && commit_report.full_reparse_ok &&
              commit_report.non_target_changed_count == 0,
          "Sound3D Save validation");
    KvMapSnapshot committed{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &committed, sizeof(committed)) != 0,
          "Sound3D Save snapshot");
    const KvMapSound3DRow* committed_row = find_map_sound3d(committed, edit_id);
    check(committed_row && nearly_equal(committed_row->distance, 240.0) &&
              nearly_equal(committed_row->x, 3.125) &&
              nearly_equal(committed_row->y, -0.75) &&
              map_string(committed, committed_row->metadata.edit_id) == edit_id,
          "Sound3D Save preserves the current-session edit id");
    const std::string committed_source = read_source(fixture.map_path);
    check(committed_source.find("240;\nSound3D['ambient'].Put(3.125,-0.75);") !=
              std::string::npos &&
              committed_source.find("Sound3D['ambient'].Put(3.125,-0.75,") ==
              std::string::npos,
          "Sound3D Save keeps Put(x, y) syntax");

    MapHandle reload(kv_load_map_ex(
        fixture.path_utf8().c_str(), 25.0,
        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    check(reload.value != nullptr, "Sound3D reload after Save");
    if (!reload.value) return;
    KvMapSnapshot reloaded{};
    check(kv_get_map_snapshot(reload.value, KV_MAP_SNAPSHOT_VERSION,
                              &reloaded, sizeof(reloaded)) != 0,
          "Sound3D reload snapshot");
    const KvMapSound3DRow* reloaded_row = reloaded.map_sound_3d_count == 1
        ? &reloaded.map_sounds_3d[0] : nullptr;
    check(reloaded_row && nearly_equal(reloaded_row->distance, 240.0) &&
              nearly_equal(reloaded_row->x, 3.125) &&
              nearly_equal(reloaded_row->y, -0.75) &&
              !map_string(reloaded, reloaded_row->metadata.edit_id).empty(),
          "Sound3D Save/reload values");
}

void environment_argument_shape_edit_contract() {
    TempFixture fixture;
    {
        std::ofstream map(fixture.map_path, std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\n"
            << "0;\nAdhesion.Change(0.35);\n"
            << "10;\nAdhesion.Change(0.35,0.1,0.2);\n"
            << "20;\nFog.Interpolate();\n"
            << "30;\nFog.Interpolate(0.01);\n"
            << "40;\nFog.Interpolate(0.02,0.1,0.2,0.3);\n"
            << "50;\nFog.Set(0.03,0.4,0.5,0.6);\n"
            << "60;\nCabIlluminance.Interpolate();\n"
            << "70;\nCabIlluminance.Interpolate(0.25);\n"
            << "80;\nCabIlluminance.Interpolate();\n"
            << "90;\nCabIlluminance.Set(0.5);\n"
            << "100;\nCabIlluminance.Interpolate();\n"
            << "110;\n120;\n130;\n140;\n150;\n160;\n170;\n180;\n190;\n200;\n210;\n";
    }

    MapHandle handle(kv_load_map_ex(
        fixture.path_utf8().c_str(), 25.0,
        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    check(handle.value != nullptr, "environment argument-shape fixture load");
    if (!handle.value) return;
    KvMapSnapshot baseline{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &baseline, sizeof(baseline)) != 0,
          "environment argument-shape fixture snapshot");
    check(baseline.adhesion_count == 2 && baseline.fog_count == 4 &&
              baseline.cab_illuminance_count == 5,
          "environment argument-shape fixture rows");
    if (baseline.adhesion_count != 2 || baseline.fog_count != 4 ||
        baseline.cab_illuminance_count != 5) return;

    struct TargetIdentity {
        std::string edit_id;
        std::string source_hash;
    };
    auto target_identity = [&](const auto& row) {
        TargetIdentity target;
        target.edit_id = map_string(baseline, row.metadata.edit_id);
        if (row.metadata.source_file_index < baseline.source_file_count) {
            target.source_hash = map_string(
                baseline,
                baseline.source_files[row.metadata.source_file_index].source_hash);
        }
        return target;
    };
    const TargetIdentity adhesion_one = target_identity(baseline.adhesions[0]);
    const TargetIdentity adhesion_three = target_identity(baseline.adhesions[1]);
    const TargetIdentity fog_empty = target_identity(baseline.fogs[0]);
    const TargetIdentity fog_density = target_identity(baseline.fogs[1]);
    const TargetIdentity fog_color = target_identity(baseline.fogs[2]);
    const TargetIdentity fog_set = target_identity(baseline.fogs[3]);
    const TargetIdentity cab_empty_first = target_identity(baseline.cab_illuminance[0]);
    const TargetIdentity cab_interpolate = target_identity(baseline.cab_illuminance[1]);
    const TargetIdentity cab_empty_after_interpolate = target_identity(baseline.cab_illuminance[2]);
    const TargetIdentity cab_set = target_identity(baseline.cab_illuminance[3]);
    const TargetIdentity cab_empty_after_set = target_identity(baseline.cab_illuminance[4]);
    check(baseline.cab_illuminance[0].value.kind == KV_VALUE_CONTINUE &&
              baseline.cab_illuminance[1].value.kind == KV_VALUE_NUMBER &&
              nearly_equal(baseline.cab_illuminance[1].value.number_value, 0.25) &&
              baseline.cab_illuminance[2].value.kind == KV_VALUE_CONTINUE &&
              baseline.cab_illuminance[3].value.kind == KV_VALUE_NUMBER &&
              nearly_equal(baseline.cab_illuminance[3].value.number_value, 0.5) &&
              baseline.cab_illuminance[4].value.kind == KV_VALUE_CONTINUE,
          "CabIlluminance no-argument rows retain CONTINUE values");
    check(!cab_empty_first.edit_id.empty() && !cab_interpolate.edit_id.empty() &&
              !cab_empty_after_interpolate.edit_id.empty() && !cab_set.edit_id.empty() &&
              !cab_empty_after_set.edit_id.empty(),
          "CabIlluminance rows retain edit identities");
    const std::string source_path = fixture.path_utf8();

    const auto source_occurrences = [](std::string_view source, std::string_view text) {
        size_t count = 0;
        for (size_t offset = 0; !text.empty();) {
            offset = source.find(text, offset);
            if (offset == std::string_view::npos) break;
            ++count;
            offset += text.size();
        }
        return count;
    };

    auto apply_and_check_source = [&](auto& update, std::string_view expected,
                                      const char* label, size_t expected_count = 0,
                                      std::string_view unexpected = {}) {
        KvEditReportSnapshot report{};
        const bool applied = kv_edit_apply_to_memory_typed(
            handle.value, &update.batch, &report, sizeof(report)) != 0 &&
            report.ok && report.full_reparse_ok &&
            report.non_target_changed_count == 0;
        const char* source = applied
            ? kv_get_source_text(handle.value, source_path.c_str()) : nullptr;
        const bool source_matches = source &&
            std::string_view(source).find(expected) != std::string_view::npos &&
            (expected_count == 0 ||
             source_occurrences(source, expected) == expected_count) &&
            (unexpected.empty() ||
             std::string_view(source).find(unexpected) == std::string_view::npos);
        check(applied && source_matches, label);
        kv_free_string(source);
        check(kv_edit_reset_memory(handle.value) != 0,
              "environment argument-shape update reset");
    };
    MultiFieldUpdateBatch adhesion_update(
        "environment-adhesion-three-update", adhesion_three.edit_id,
        adhesion_three.source_hash,
        {{"a", "0.4"}, {"b", "0.11"}, {"c", "0.22"}});
    apply_and_check_source(
        adhesion_update, "Adhesion.Change(0.4,0.11,0.22);",
        "Adhesion three-parameter update preserves shape");
    UpdateBatch fog_empty_update(
        fog_empty.edit_id, fog_empty.source_hash, "0.007", "density");
    apply_and_check_source(
        fog_empty_update, "Fog.Interpolate(0.007);",
        "Fog zero-to-one-parameter update uses official shape");
    UpdateBatch fog_color_update(
        fog_color.edit_id, fog_color.source_hash, "0.25", "green");
    apply_and_check_source(
        fog_color_update, "Fog.Interpolate(0.02,0.1,0.25,0.3);",
        "Fog four-parameter Interpolate update preserves shape");
    UpdateBatch fog_set_update(
        fog_set.edit_id, fog_set.source_hash, "0.45", "red");
    apply_and_check_source(
        fog_set_update, "Fog.Set(0.03,0.45,0.5,0.6);",
        "Fog legacy Set update preserves official legacy shape");
    UpdateBatch cab_empty_to_value(
        cab_empty_first.edit_id, cab_empty_first.source_hash, "0.33", "value");
    apply_and_check_source(
        cab_empty_to_value, "CabIlluminance.Interpolate(0.33);",
        "CabIlluminance no-argument update writes a value");
    UpdateBatch cab_interpolate_to_empty(
        cab_interpolate.edit_id, cab_interpolate.source_hash, "", "value");
    apply_and_check_source(
        cab_interpolate_to_empty, "CabIlluminance.Interpolate();",
        "CabIlluminance clearing writes the no-argument form", 4);
    UpdateBatch cab_set_to_empty(
        cab_set.edit_id, cab_set.source_hash, "", "value");
    apply_and_check_source(
        cab_set_to_empty, "CabIlluminance.Interpolate();",
        "CabIlluminance legacy Set clearing writes Interpolate", 4,
        "CabIlluminance.Set();");

    auto check_update_error = [&](auto& update, std::string_view expected_error,
                                  const char* label) {
        KvEditReportSnapshot report{};
        const bool called = kv_edit_dry_run_typed(
            handle.value, &update.batch, &report, sizeof(report)) != 0;
        check(called && !report.ok &&
                  edit_report_has_error_containing(report, expected_error),
              label);
    };
    UpdateBatch incomplete_adhesion(
        adhesion_one.edit_id, adhesion_one.source_hash, "0.1", "b");
    check_update_error(
        incomplete_adhesion,
        "Adhesion.Change requires either 1 or 3 parameters",
        "Adhesion partial optional update is rejected");
    UpdateBatch incomplete_fog_color(
        fog_density.edit_id, fog_density.source_hash, "0.2", "red");
    check_update_error(
        incomplete_fog_color,
        "Fog.Interpolate requires 0, 1, or 4 parameters",
        "Fog partial Interpolate color update is rejected");
    UpdateBatch incomplete_fog_set(
        fog_set.edit_id, fog_set.source_hash, "", "blue");
    check_update_error(
        incomplete_fog_set, "Fog.Set requires 4 parameters",
        "Fog incomplete Set update is rejected");

    auto check_insert = [&](std::string change_id,
                            std::vector<std::pair<std::string, std::string>> fields,
                            std::string_view expected,
                            const char* label, size_t expected_count = 0,
                            std::string_view unexpected = {}) {
        SimpleInsertBatch insert(source_path, std::move(change_id), std::move(fields));
        KvEditReportSnapshot report{};
        const bool applied = kv_edit_apply_to_memory_typed(
            handle.value, &insert.batch, &report, sizeof(report)) != 0 &&
            report.ok && report.full_reparse_ok &&
            report.non_target_changed_count == 0;
        const char* source = applied
            ? kv_get_source_text(handle.value, source_path.c_str()) : nullptr;
        const bool source_matches = source &&
            std::string_view(source).find(expected) != std::string_view::npos &&
            (expected_count == 0 ||
             source_occurrences(source, expected) == expected_count) &&
            (unexpected.empty() ||
             std::string_view(source).find(unexpected) == std::string_view::npos);
        check(applied && source_matches, label);
        kv_free_string(source);
        check(kv_edit_reset_memory(handle.value) != 0,
              "environment argument-shape insert reset");
    };
    check_insert(
        "insert-adhesion-one",
        {{"rowKind", "adhesion.change"}, {"distance", "100"}, {"a", "0.5"}},
        "Adhesion.Change(0.5);",
        "Adhesion one-parameter insert uses official shape");
    check_insert(
        "insert-adhesion-three",
        {{"rowKind", "adhesion.change"}, {"distance", "110"},
         {"a", "0.5"}, {"b", "0.1"}, {"c", "0.2"}},
        "Adhesion.Change(0.5,0.1,0.2);",
        "Adhesion three-parameter insert uses official shape");
    check_insert(
        "insert-fog-empty",
        {{"rowKind", "fog.change"}, {"distance", "120"},
         {"method", "Interpolate"}},
        "Fog.Interpolate();",
        "Fog zero-parameter insert uses official shape", 2);
    check_insert(
        "insert-fog-density",
        {{"rowKind", "fog.change"}, {"distance", "130"},
         {"method", "Interpolate"}, {"density", "0.04"}},
        "Fog.Interpolate(0.04);",
        "Fog one-parameter insert uses official shape");
    check_insert(
        "insert-fog-color",
        {{"rowKind", "fog.change"}, {"distance", "140"},
         {"method", "Interpolate"}, {"density", "0.05"},
         {"red", "0.1"}, {"green", "0.2"}, {"blue", "0.3"}},
        "Fog.Interpolate(0.05,0.1,0.2,0.3);",
        "Fog four-parameter insert uses official shape");
    check_insert(
        "insert-fog-set",
        {{"rowKind", "fog.change"}, {"distance", "150"},
         {"method", "Set"}, {"density", "0.06"},
         {"red", "0.4"}, {"green", "0.5"}, {"blue", "0.6"}},
        "Fog.Set(0.06,0.4,0.5,0.6);",
        "Fog legacy Set insert preserves supported official legacy shape");
    check_insert(
        "insert-cab-empty-interpolate",
        {{"rowKind", "cabIlluminance.change"}, {"distance", "200"},
         {"method", "Interpolate"}},
        "CabIlluminance.Interpolate();",
        "CabIlluminance blank Interpolate insert uses official shape", 4);
    check_insert(
        "insert-cab-empty-set",
        {{"rowKind", "cabIlluminance.change"}, {"distance", "210"},
         {"method", "Set"}, {"value", ""}},
        "CabIlluminance.Interpolate();",
        "CabIlluminance blank legacy Set insert uses Interpolate", 4,
        "CabIlluminance.Set();");

    auto check_insert_error = [&](
        std::string change_id,
        std::vector<std::pair<std::string, std::string>> fields,
        std::string_view expected_error,
        const char* label) {
        SimpleInsertBatch insert(source_path, std::move(change_id), std::move(fields));
        KvEditReportSnapshot report{};
        const bool called = kv_edit_dry_run_typed(
            handle.value, &insert.batch, &report, sizeof(report)) != 0;
        check(called && !report.ok &&
                  edit_report_has_error_containing(report, expected_error),
              label);
    };
    check_insert_error(
        "insert-incomplete-adhesion",
        {{"rowKind", "adhesion.change"}, {"distance", "170"},
         {"a", "0.5"}, {"b", "0.1"}},
        "Adhesion.Change requires either 1 or 3 parameters",
        "Adhesion partial optional insert is rejected");
    check_insert_error(
        "insert-incomplete-fog-interpolate",
        {{"rowKind", "fog.change"}, {"distance", "180"},
         {"method", "Interpolate"}, {"density", "0.05"}, {"red", "0.1"}},
        "Fog.Interpolate requires 0, 1, or 4 parameters",
        "Fog partial Interpolate insert is rejected");
    check_insert_error(
        "insert-incomplete-fog-set",
        {{"rowKind", "fog.change"}, {"distance", "190"},
         {"method", "Set"}, {"density", "0.05"},
         {"red", "0.1"}, {"green", "0.2"}},
        "Fog.Set requires 4 parameters",
        "Fog incomplete Set insert is rejected");
}

void include_insert_contract() {
    auto read_text = [](const std::filesystem::path& path) {
        std::ifstream input(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input),
                           std::istreambuf_iterator<char>());
    };
    auto run_case = [&](const char* label, const std::string& parent_text,
                        const std::string& expected_source, bool verify_commit = false) {
        const std::filesystem::path directory =
            std::filesystem::temp_directory_path() /
            ("komapedit-include-insert-contract-" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(directory);
        const auto check_case = [&](bool condition, const char* suffix) {
            const std::string message = std::string(label) + " " + suffix;
            check(condition, message.c_str());
        };
        const std::filesystem::path map_path = directory / "map.txt";
        {
            std::ofstream map(map_path, std::ios::binary | std::ios::trunc);
            map << parent_text;
        }
        for (const char* name : {"child.txt", "first.txt", "second.txt", "late.txt"}) {
            std::ofstream child(directory / name, std::ios::binary | std::ios::trunc);
            child << "BveTs Map 2.02:utf-8\r\n";
        }
        const std::string disk_before = read_text(map_path);
        {
            MapHandle handle(kv_load_map_ex(map_path.u8string().c_str(), 25.0,
                                            KV_LOAD_EDIT_METADATA));
            check_case(handle.value != nullptr, "load");
            if (handle.value) {
                SimpleInsertBatch insert(map_path.u8string(),
                                         std::string("include-insert-") + label,
                                         {{"rowKind", "include"},
                                          {"includePath", "child.txt"}});
                KvEditReportSnapshot report{};
                const bool applied = kv_edit_apply_to_memory_typed(
                    handle.value, &insert.batch, &report, sizeof(report)) != 0;
                check_case(applied && report.ok && report.insert_count == 1 &&
                               report.full_reparse_ok && report.non_target_changed_count == 0,
                           "applies and reparses");
                const char* source = applied
                    ? kv_get_source_text(handle.value, map_path.u8string().c_str()) : nullptr;
                check_case(source && std::string_view(source) == expected_source,
                           "preserves the expected CRLF source placement");
                kv_free_string(source);

                KvMapSnapshot snapshot{};
                check_case(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                               &snapshot, sizeof(snapshot)) != 0,
                           "snapshot after include insert");
                bool inserted_statement_found = false;
                bool child_node_found = false;
                for (std::uint64_t i = 0; i < snapshot.statement_count; ++i) {
                    const KvStatementRow& statement = snapshot.statements[i];
                    if (map_string(snapshot, statement.statement_kind) != "Include" ||
                        statement.source.source_file_index >= snapshot.source_file_count ||
                        map_string(snapshot, snapshot.source_files[
                            statement.source.source_file_index].file_path) != map_path.u8string()) {
                        continue;
                    }
                    inserted_statement_found = inserted_statement_found ||
                        arena_view(snapshot.string_data, snapshot.string_size,
                                   statement.raw_arguments) == "'child.txt'";
                }
                for (std::uint64_t i = 0; i < snapshot.file_structure_count; ++i) {
                    const KvFileStructureRow& node = snapshot.file_structure[i];
                    child_node_found = child_node_found ||
                        map_string(snapshot, node.include_path) == "child.txt";
                }
                check_case(inserted_statement_found && child_node_found,
                           "reconnects the inserted physical Include subtree");
                check_case(kv_edit_reset_memory(handle.value) != 0, "reset");
            }
        }
        check_case(read_text(map_path) == disk_before,
                   "reset leaves the parent file uncommitted");
        if (verify_commit) {
            MapHandle committed(kv_load_map_ex(map_path.u8string().c_str(), 25.0,
                                               KV_LOAD_EDIT_METADATA));
            check_case(committed.value != nullptr, "commit load");
            if (committed.value) {
                SimpleInsertBatch insert(map_path.u8string(),
                                         std::string("include-insert-commit-") + label,
                                         {{"rowKind", "include"},
                                          {"includePath", "child.txt"}});
                KvEditReportSnapshot apply_report{};
                KvEditReportSnapshot commit_report{};
                const bool committed_ok =
                    kv_edit_apply_to_memory_typed(
                        committed.value, &insert.batch, &apply_report,
                        sizeof(apply_report)) != 0 && apply_report.ok &&
                    kv_edit_commit_typed(committed.value, &commit_report,
                                         sizeof(commit_report)) != 0 && commit_report.ok;
                check_case(committed_ok && read_text(map_path) == expected_source,
                           "commit preserves UTF-8 without BOM and CRLF");
            }
        }
        std::error_code cleanup;
        std::filesystem::remove_all(directory, cleanup);
    };

    const std::string header = "BveTs Map 2.02:utf-8\r\n";
    run_case("after-last-zero-include",
             header + "include 'first.txt';\r\n"
                      "include 'second.txt'; // last zero\r\n"
                      "0;\r\n",
             header + "include 'first.txt';\r\n"
                      "include 'second.txt'; // last zero\r\n"
                      "include 'child.txt';\r\n"
                      "0;\r\n",
             true);
    run_case("before-first-distance-without-include",
             header + "# preamble\r\n0;\r\n",
             header + "# preamble\r\ninclude 'child.txt';\r\n0;\r\n");
    run_case("before-first-distance-when-only-late-include",
             header + "0;\r\ninclude 'late.txt';\r\n",
             header + "include 'child.txt';\r\n0;\r\ninclude 'late.txt';\r\n");
    run_case("append-without-include-or-distance", header,
             header + "include 'child.txt';\r\n");
}

void empty_submap_insert_contract() {
    auto read_text = [](const std::filesystem::path& path) {
        std::ifstream input(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input),
                           std::istreambuf_iterator<char>());
    };
    const std::filesystem::path directory =
        std::filesystem::temp_directory_path() /
        ("komapedit-empty-submap-insert-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    const std::filesystem::path map_path = directory / "map.txt";
    const std::filesystem::path submap_path = directory / "submap.txt";
    const std::string submap_before =
        "BveTs Map 2.02:utf-8\r\n"
        "// awaiting first element\r\n";
    {
        std::ofstream map(map_path, std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\r\n"
            << "include 'submap.txt';\r\n"
            << "0;\r\n";
    }
    {
        std::ofstream submap(submap_path, std::ios::binary | std::ios::trunc);
        submap << submap_before;
    }
    const std::string disk_before = read_text(submap_path);
    const std::string target_file = submap_path.u8string();
    {
        MapHandle handle(kv_load_map_ex(map_path.u8string().c_str(), 25.0,
                                        KV_LOAD_EDIT_METADATA));
        check(handle.value != nullptr, "empty submap insert load");
        if (handle.value) {
            KvMapSnapshot baseline{};
            check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                      &baseline, sizeof(baseline)) != 0,
                  "empty submap insert baseline snapshot");
            std::uint64_t submap_source_index = baseline.source_file_count;
            for (std::uint64_t index = 0; index < baseline.source_file_count; ++index) {
                if (map_string(baseline, baseline.source_files[index].file_path) == target_file) {
                    submap_source_index = index;
                    break;
                }
            }
            bool submap_has_statement = false;
            for (std::uint64_t index = 0; index < baseline.statement_count; ++index) {
                submap_has_statement = submap_has_statement ||
                    baseline.statements[index].source.source_file_index == submap_source_index;
            }
            check(submap_source_index < baseline.source_file_count && !submap_has_statement,
                  "header-only submap remains in source metadata without map statements");

            const std::array<std::string, 3> ids = {
                "empty-submap-200", "empty-submap-100-a", "empty-submap-100-b"};
            const std::array<std::array<std::string, 4>, 3> values = {{
                {{"cabIlluminance.change", "200", "Set", "0.2"}},
                {{"cabIlluminance.change", "100", "Set", "0.1"}},
                {{"cabIlluminance.change", "100", "Set", "0.3"}},
            }};
            const std::array<std::string, 4> field_names = {
                "rowKind", "distance", "method", "value"};
            std::vector<KvEditField> fields;
            fields.reserve(ids.size() * field_names.size());
            std::array<KvEditChange, 3> changes{};
            for (size_t index = 0; index < changes.size(); ++index) {
                const size_t field_offset = fields.size();
                for (size_t field = 0; field < field_names.size(); ++field) {
                    fields.push_back({utf8_view(field_names[field]),
                                      utf8_view(values[index][field])});
                }
                changes[index].change_id = utf8_view(ids[index]);
                changes[index].edit_id = utf8_view(ids[index]);
                changes[index].operation = KV_EDIT_INSERT;
                changes[index].target_file_path = utf8_view(target_file);
                changes[index].fields = {
                    field_offset, static_cast<std::uint64_t>(field_names.size())};
            }
            const KvEditBatch batch = {
                changes.data(), static_cast<std::uint64_t>(changes.size()), fields.data(),
                static_cast<std::uint64_t>(fields.size())};
            KvEditReportSnapshot report{};
            const bool applied = kv_edit_apply_to_memory_typed(
                handle.value, &batch, &report, sizeof(report)) != 0;
            check(applied && report.ok && report.insert_count == 3 &&
                      report.created_distance_block_count == 2 && report.full_reparse_ok &&
                      report.non_target_changed_count == 0,
                  "empty submap first inserts group distances and fully reparse");
            const char* source = applied
                ? kv_get_source_text(handle.value, target_file.c_str()) : nullptr;
            const std::string expected_source = submap_before +
                "100;\r\n"
                "CabIlluminance.Set(0.1);\r\n"
                "CabIlluminance.Set(0.3);\r\n"
                "200;\r\n"
                "CabIlluminance.Set(0.2);\r\n";
            check(source && std::string_view(source) == expected_source,
                  "empty submap first inserts preserve comments and canonical distance ordering");
            kv_free_string(source);

            KvMapSnapshot applied_snapshot{};
            check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                      &applied_snapshot, sizeof(applied_snapshot)) != 0,
                  "empty submap insert applied snapshot");
            auto has_insert = [&](std::string_view id, double distance, double value) {
                return std::any_of(
                    applied_snapshot.cab_illuminance,
                    applied_snapshot.cab_illuminance + applied_snapshot.cab_illuminance_count,
                    [&](const KvCabIlluminanceRow& row) {
                        return map_string(applied_snapshot, row.metadata.edit_id) == id &&
                            map_string(applied_snapshot, row.file_path) == target_file &&
                            nearly_equal(row.distance, distance) &&
                            row.value.kind == KV_VALUE_NUMBER &&
                            nearly_equal(row.value.number_value, value);
                    });
            };
            check(applied_snapshot.cab_illuminance_count == 3 &&
                      has_insert(ids[0], 200.0, 0.2) &&
                      has_insert(ids[1], 100.0, 0.1) &&
                      has_insert(ids[2], 100.0, 0.3),
                  "empty submap inserts retain stable target identities");
            check(kv_edit_reset_memory(handle.value) != 0,
                  "empty submap insert reset");
        }
    }
    check(read_text(submap_path) == disk_before,
          "empty submap insert reset leaves disk unchanged");

    const std::filesystem::path nonempty_map_path = directory / "nonempty-map.txt";
    const std::filesystem::path nonempty_submap_path = directory / "nonempty-submap.txt";
    const std::string nonempty_submap_before =
        "BveTs Map 2.02:utf-8\r\n"
        "$already=1;\r\n";
    {
        std::ofstream map(nonempty_map_path, std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\r\n"
            << "include 'nonempty-submap.txt';\r\n"
            << "0;\r\n";
    }
    {
        std::ofstream submap(nonempty_submap_path, std::ios::binary | std::ios::trunc);
        submap << nonempty_submap_before;
    }
    const std::string nonempty_disk_before = read_text(nonempty_submap_path);
    {
        MapHandle handle(kv_load_map_ex(nonempty_map_path.u8string().c_str(), 25.0,
                                        KV_LOAD_EDIT_METADATA));
        check(handle.value != nullptr, "nonempty submap insert load");
        if (handle.value) {
            SimpleInsertBatch insert(
                nonempty_submap_path.u8string(), "nonempty-submap-no-anchor",
                 {{"rowKind", "cabIlluminance.change"}, {"distance", "100"},
                 {"method", "Set"}, {"value", "0.1"}});
            KvEditReportSnapshot dry_report{};
            const bool dry_run = kv_edit_dry_run_typed(
                handle.value, &insert.batch, &dry_report, sizeof(dry_report)) != 0;
            check(dry_run && dry_report.ok && dry_report.insert_count == 1 &&
                      dry_report.created_distance_block_count == 1 &&
                      dry_report.full_reparse_ok &&
                      dry_report.non_target_changed_count == 0,
                  "nonempty submap without a numeric distance dry-runs through a tail block");

            KvEditReportSnapshot apply_report{};
            const bool applied = kv_edit_apply_to_memory_typed(
                handle.value, &insert.batch, &apply_report, sizeof(apply_report)) != 0;
            check(applied && apply_report.ok && apply_report.insert_count == 1 &&
                      apply_report.created_distance_block_count == 1 &&
                      apply_report.full_reparse_ok &&
                      apply_report.non_target_changed_count == 0,
                  "nonempty submap without a numeric distance applies through a tail block");
            const char* source = applied
                ? kv_get_source_text(handle.value, nonempty_submap_path.u8string().c_str())
                : nullptr;
            const std::string expected_source = nonempty_submap_before +
                "100;\r\n"
                "CabIlluminance.Set(0.1);\r\n";
            check(source && std::string_view(source) == expected_source,
                  "nonempty submap tail insert preserves prior statements and CRLF");
            kv_free_string(source);

            KvMapSnapshot applied_snapshot{};
            check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                      &applied_snapshot, sizeof(applied_snapshot)) != 0,
                  "nonempty submap tail insert applied snapshot");
            const bool stable_insert = applied_snapshot.cab_illuminance && std::any_of(
                applied_snapshot.cab_illuminance,
                applied_snapshot.cab_illuminance + applied_snapshot.cab_illuminance_count,
                [&](const KvCabIlluminanceRow& row) {
                    return map_string(applied_snapshot, row.metadata.edit_id) ==
                               "nonempty-submap-no-anchor" &&
                        map_string(applied_snapshot, row.file_path) ==
                            nonempty_submap_path.u8string() &&
                        nearly_equal(row.distance, 100.0) &&
                        row.value.kind == KV_VALUE_NUMBER &&
                        nearly_equal(row.value.number_value, 0.1);
                });
            check(stable_insert,
                  "nonempty submap tail insert retains a stable target identity");
            check(kv_edit_reset_memory(handle.value) != 0,
                  "nonempty submap tail insert reset");
        }
    }
    check(read_text(nonempty_submap_path) == nonempty_disk_before,
          "nonempty submap tail insert reset leaves disk unchanged");

    const std::filesystem::path single_anchor_map_path = directory / "single-anchor-map.txt";
    const std::string single_anchor_before =
        "BveTs Map 2.02:utf-8\r\n"
        "$already=1;\r\n"
        "0;\r\n";
    {
        std::ofstream map(single_anchor_map_path, std::ios::binary | std::ios::trunc);
        map << single_anchor_before;
    }
    {
        MapHandle handle(kv_load_map_ex(single_anchor_map_path.u8string().c_str(), 25.0,
                                        KV_LOAD_EDIT_METADATA));
        check(handle.value != nullptr, "single-anchor map insert load");
        if (handle.value) {
            SimpleInsertBatch insert(
                single_anchor_map_path.u8string(), "single-anchor-map-tail-insert",
                {{"rowKind", "cabIlluminance.change"}, {"distance", "100"},
                 {"method", "Set"}, {"value", "0.1"}});
            KvEditReportSnapshot dry_report{};
            const bool dry_run = kv_edit_dry_run_typed(
                handle.value, &insert.batch, &dry_report, sizeof(dry_report)) != 0;
            check(dry_run && dry_report.ok && dry_report.insert_count == 1 &&
                      dry_report.created_distance_block_count == 1 &&
                      dry_report.full_reparse_ok &&
                      dry_report.non_target_changed_count == 0,
                  "single-anchor map dry-runs through a tail block");

            KvEditReportSnapshot apply_report{};
            const bool applied = kv_edit_apply_to_memory_typed(
                handle.value, &insert.batch, &apply_report, sizeof(apply_report)) != 0;
            check(applied && apply_report.ok && apply_report.insert_count == 1 &&
                      apply_report.created_distance_block_count == 1 &&
                      apply_report.full_reparse_ok &&
                      apply_report.non_target_changed_count == 0,
                  "single-anchor map applies through a tail block");
            const char* source = applied
                ? kv_get_source_text(handle.value, single_anchor_map_path.u8string().c_str())
                : nullptr;
            const std::string expected_source = single_anchor_before +
                "100;\r\n"
                "CabIlluminance.Set(0.1);\r\n";
            check(source && std::string_view(source) == expected_source,
                  "single-anchor root tail insert preserves monotonic source order");
            kv_free_string(source);

            KvMapSnapshot applied_snapshot{};
            check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                      &applied_snapshot, sizeof(applied_snapshot)) != 0,
                  "single-anchor map tail insert applied snapshot");
            const bool stable_insert = applied_snapshot.cab_illuminance && std::any_of(
                applied_snapshot.cab_illuminance,
                applied_snapshot.cab_illuminance + applied_snapshot.cab_illuminance_count,
                [&](const KvCabIlluminanceRow& row) {
                    return map_string(applied_snapshot, row.metadata.edit_id) ==
                               "single-anchor-map-tail-insert" &&
                        map_string(applied_snapshot, row.file_path) ==
                            single_anchor_map_path.u8string() &&
                        nearly_equal(row.distance, 100.0) &&
                        row.value.kind == KV_VALUE_NUMBER &&
                        nearly_equal(row.value.number_value, 0.1);
                });
            check(stable_insert,
                  "single-anchor map tail insert retains a stable target identity");
            check(kv_edit_reset_memory(handle.value) != 0,
                  "single-anchor map tail insert reset");
        }
    }
    check(read_text(single_anchor_map_path) == single_anchor_before,
          "single-anchor map tail insert reset leaves disk unchanged");

    const std::filesystem::path monotonic_tail_map_path =
        directory / "monotonic-tail-map.txt";
    const std::string monotonic_tail_before =
        "BveTs Map 2.02:utf-8\r\n"
        "0;\r\n"
        "45;\r\n"
        "541;\r\n"
        "718;\r\n";
    {
        std::ofstream map(monotonic_tail_map_path,
                          std::ios::binary | std::ios::trunc);
        map << monotonic_tail_before;
    }
    {
        MapHandle handle(kv_load_map_ex(monotonic_tail_map_path.u8string().c_str(),
                                        25.0, KV_LOAD_EDIT_METADATA));
        check(handle.value != nullptr, "monotonic-tail map insert load");
        if (handle.value) {
            SimpleInsertBatch insert(
                monotonic_tail_map_path.u8string(), "monotonic-tail-map-insert",
                {{"rowKind", "drawDistance.change"}, {"distance", "866"},
                 {"value", "500"}});
            KvEditReportSnapshot dry_report{};
            const bool dry_run = kv_edit_dry_run_typed(
                handle.value, &insert.batch, &dry_report, sizeof(dry_report)) != 0;
            check(dry_run && dry_report.ok && dry_report.insert_count == 1 &&
                      dry_report.created_distance_block_count == 1 &&
                      dry_report.resolution_request_count == 0 &&
                      dry_report.full_reparse_ok &&
                      dry_report.non_target_changed_count == 0,
                  "monotonic-tail map dry-runs through an EOF distance block");

            KvEditReportSnapshot apply_report{};
            const bool applied = kv_edit_apply_to_memory_typed(
                handle.value, &insert.batch, &apply_report, sizeof(apply_report)) != 0;
            check(applied && apply_report.ok && apply_report.insert_count == 1 &&
                      apply_report.created_distance_block_count == 1 &&
                      apply_report.resolution_request_count == 0 &&
                      apply_report.full_reparse_ok &&
                      apply_report.non_target_changed_count == 0,
                  "monotonic-tail map applies through an EOF distance block");
            const char* source = applied
                ? kv_get_source_text(handle.value, monotonic_tail_map_path.u8string().c_str())
                : nullptr;
            const std::string expected_source = monotonic_tail_before +
                "866;\r\n"
                "DrawDistance.Change(500);\r\n";
            check(source && std::string_view(source) == expected_source,
                  "monotonic-tail map appends a canonical block without restoring 718");
            kv_free_string(source);

            KvMapSnapshot applied_snapshot{};
            check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                      &applied_snapshot, sizeof(applied_snapshot)) != 0,
                  "monotonic-tail map applied snapshot");
            const bool stable_insert = applied_snapshot.draw_distances &&
                applied_snapshot.draw_distance_count == 1 &&
                std::any_of(applied_snapshot.draw_distances,
                            applied_snapshot.draw_distances +
                                applied_snapshot.draw_distance_count,
                            [&](const KvDrawDistanceRow& row) {
                                return map_string(applied_snapshot, row.metadata.edit_id) ==
                                           "monotonic-tail-map-insert" &&
                                    map_string(applied_snapshot, row.file_path) ==
                                        monotonic_tail_map_path.u8string() &&
                                    nearly_equal(row.distance, 866.0) &&
                                    nearly_equal(row.value, 500.0);
                            });
            check(stable_insert,
                  "monotonic-tail map retains the inserted draw-distance identity");
            check(kv_edit_reset_memory(handle.value) != 0,
                  "monotonic-tail map insert reset");
        }
    }
    check(read_text(monotonic_tail_map_path) == monotonic_tail_before,
          "monotonic-tail map insert reset leaves disk unchanged");
    std::error_code cleanup;
    std::filesystem::remove_all(directory, cleanup);
}

void include_insert_repeated_source_contract() {
    const std::filesystem::path directory =
        std::filesystem::temp_directory_path() /
        ("komapedit-include-insert-repeated-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    const std::filesystem::path map_path = directory / "map.txt";
    const std::filesystem::path shared_path = directory / "shared.txt";
    {
        std::ofstream map(map_path, std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\r\n"
            << "Structure.Load('structures.csv');\r\n"
            << "include 'shared.txt';\r\n"
            << "include 'shared.txt';\r\n";
    }
    {
        std::ofstream shared(shared_path, std::ios::binary | std::ios::trunc);
        shared << "BveTs Map 2.02:utf-8\r\n"
               << "0;\r\n"
               << "Structure['pole'].Put('',1,0,0,,,,,);\r\n";
    }
    {
        std::ofstream child(directory / "child.txt", std::ios::binary | std::ios::trunc);
        child << "BveTs Map 2.02:utf-8\r\n"
              << "Structure['pole'].Put('',2,0,0,,,,,);\r\n";
    }
    {
        std::ofstream structures(directory / "structures.csv",
                                 std::ios::binary | std::ios::trunc);
        structures << "BveTs Structure List 1.00:utf-8\r\n"
                   << "pole,pole.csv\r\n";
    }
    {
        MapHandle handle(kv_load_map_ex(map_path.u8string().c_str(), 25.0,
                                        KV_LOAD_EDIT_METADATA));
        check(handle.value != nullptr, "repeated-source include insert load");
        if (handle.value) {
            KvMapSnapshot baseline{};
            check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                      &baseline, sizeof(baseline)) != 0,
                  "repeated-source include insert baseline snapshot");
            const std::uint64_t baseline_puts = baseline.structure_put_count;
            SimpleInsertBatch insert(shared_path.u8string(), "include-insert-repeated",
                                     {{"rowKind", "include"},
                                      {"includePath", "child.txt"}});
            KvEditReportSnapshot report{};
            const bool applied = kv_edit_apply_to_memory_typed(
                handle.value, &insert.batch, &report, sizeof(report)) != 0;
            check(applied && report.ok && report.insert_count == 1 &&
                      report.full_reparse_ok && report.non_target_changed_count == 0,
                  "repeated-source include insert validates every Include invocation");
            KvMapSnapshot after{};
            check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                      &after, sizeof(after)) != 0,
                  "repeated-source include insert applied snapshot");
            check(after.structure_put_count == baseline_puts + 2,
                  "repeated-source include insert adds one child subtree per invocation");
            const char* source = applied
                ? kv_get_source_text(handle.value, shared_path.u8string().c_str()) : nullptr;
            check(source && std::string_view(source).find(
                              "include 'child.txt';\r\n0;") != std::string_view::npos,
                  "repeated-source include insert stays before the local first distance");
            kv_free_string(source);
            check(kv_edit_reset_memory(handle.value) != 0,
                  "repeated-source include insert reset");
        }
    }
    std::error_code cleanup;
    std::filesystem::remove_all(directory, cleanup);
}

struct IncludeDeleteFixture {
    std::filesystem::path directory;
    std::filesystem::path map_path;

    IncludeDeleteFixture() {
        directory = std::filesystem::temp_directory_path() /
            ("komapedit-include-delete-contract-" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(directory);
        map_path = directory / "map.txt";
        std::ofstream map(map_path, std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\r\n"
            << "0;\r\n"
            << "Structure.Load('structures.csv');\r\n"
            << "$root=1;\r\n"
            << "25;\r\n"
            << "include 'child.txt';\r\n"
            << "$shared=3;\r\n"
            << "100;\r\n"
            << "Structure['pole'].Put('0',1,2,3,0,0,0,0,25);\r\n"
            << "200;\r\n";
        map.close();
        std::ofstream child(directory / "child.txt",
                            std::ios::binary | std::ios::trunc);
        child << "BveTs Map 2.02:utf-8\r\n"
              << "50;\r\n"
              << "$childOnly=7;\r\n"
              << "$shared=2;\r\n"
              << "Structure['pole'].Put('1',9,2,3,0,0,0,0,25);\r\n"
              << "75;\r\n"
              << "include 'grandchild.txt';\r\n"
              << "125;\r\n"
              << "Repeater['rail'].Begin0('0',1,25,5,'pole');\r\n"
              << "150;\r\n"
              << "Repeater['rail'].End();\r\n";
        child.close();
        std::ofstream grandchild(directory / "grandchild.txt",
                                 std::ios::binary | std::ios::trunc);
        grandchild << "BveTs Map 2.02:utf-8\r\n"
                   << "80;\r\n"
                   << "Curve.Begin(300, 0);\r\n"
                   << "105;\r\n"
                   << "Curve.End();\r\n";
        grandchild.close();
        std::ofstream structures(directory / "structures.csv",
                                 std::ios::binary | std::ios::trunc);
        structures << "BveTs Structure List 1.00:utf-8\r\n"
                   << "pole,pole.csv\r\n";
    }

    ~IncludeDeleteFixture() {
        std::error_code error;
        std::filesystem::remove_all(directory, error);
    }

    std::string path_utf8() const { return map_path.u8string(); }
};

struct SimpleEditBatch {
    std::vector<KvEditChange> changes;
    std::vector<KvEditField> fields;
    KvEditBatch batch{};

    SimpleEditBatch(const std::string& edit_id, std::uint32_t operation,
                    const std::string& source_hash, bool with_field = false) {
        static const std::string field_name = "distance";
        static const std::string field_value = "300";
        static const std::string change_id = "typed-contract-simple-edit";
        if (with_field) {
            fields.push_back({utf8_view(field_name), utf8_view(field_value)});
        }
        changes.resize(1);
        changes[0].change_id = utf8_view(change_id);
        changes[0].edit_id = utf8_view(edit_id);
        changes[0].operation = operation;
        if (with_field) {
            changes[0].fields = KvSpan{0, 1};
        }
        changes[0].expected_source_hash = utf8_view(source_hash);
        batch = {changes.data(), changes.size(),
                 fields.empty() ? nullptr : fields.data(),
                 static_cast<std::uint64_t>(fields.size())};
    }
};

void multiline_statement_removal_contract() {
    for (const std::string& newline :
         {std::string("\n"), std::string("\r\n"), std::string("\r")}) {
        TempFixture fixture;
        const std::string statement =
            "Beacon.Put(" + newline + "    1, 0, 7" + newline + ");";
        const std::string before =
            "BveTs Map 2.02:utf-8" + newline + "0;" + newline +
            "// before beacon" + newline + "  " + statement +
            " // after beacon" + newline + "50;" + newline +
            "SpeedLimit.Begin(80);" + newline + "100;" + newline;
        {
            std::ofstream map(fixture.map_path, std::ios::binary | std::ios::trunc);
            map << before;
        }
        const auto disk_text = [&]() {
            std::ifstream input(fixture.map_path, std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(input),
                               std::istreambuf_iterator<char>());
        };
        MapHandle handle(kv_load_map_ex(
            fixture.path_utf8().c_str(), 25.0, KV_LOAD_EDIT_METADATA));
        KvMapSnapshot baseline{};
        check(handle.value && kv_get_map_snapshot(
                  handle.value, KV_MAP_SNAPSHOT_VERSION, &baseline,
                  sizeof(baseline)) != 0 && baseline.beacon_count == 1,
              "multiline removal baseline loads");
        if (!baseline.beacons || baseline.beacon_count != 1) continue;
        const KvRowMetadata& metadata = baseline.beacons[0].metadata;
        if (metadata.source_file_index >= baseline.source_file_count) {
            check(false, "multiline removal source index");
            continue;
        }
        const std::string edit_id = map_string(baseline, metadata.edit_id);
        const std::string hash = map_string(
            baseline, baseline.source_files[metadata.source_file_index].source_hash);
        for (const bool remove : {true, false}) {
            SimpleEditBatch delete_batch(edit_id, KV_EDIT_DELETE, hash);
            UpdateBatch move_batch(edit_id, hash, "25", "distance");
            const KvEditBatch* batch = remove ? &delete_batch.batch : &move_batch.batch;
            KvEditReportSnapshot report{};
            const bool applied = kv_edit_apply_to_memory_typed(
                handle.value, batch, &report, sizeof(report)) != 0;
            check(applied && report.ok && report.full_reparse_ok &&
                      report.non_target_changed_count == 0,
                  remove ? "multiline Delete reparses" : "multiline Move reparses");
            KvMapSnapshot snapshot{};
            check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                      &snapshot, sizeof(snapshot)) != 0 &&
                      snapshot.beacon_count == (remove ? 0U : 1U) &&
                      snapshot.speed_limit_count == 1 && snapshot.speed_limits &&
                      nearly_equal(snapshot.speed_limits[0].distance, 50.0),
                  "multiline edit preserves the neighboring statement");
            if (!remove && snapshot.beacon_count == 1 && snapshot.beacons) {
                const KvBeaconRow& row = snapshot.beacons[0];
                check(nearly_equal(row.distance, 25.0) &&
                          row.send_data.kind == KV_VALUE_NUMBER &&
                          nearly_equal(row.send_data.number_value, 7.0) &&
                          map_string(snapshot, row.metadata.edit_id) == edit_id,
                      "multiline Move preserves values and stable identity");
            }
            const char* raw = kv_get_source_text(handle.value, fixture.path_utf8().c_str());
            const std::string memory = raw ? raw : "";
            kv_free_string(raw);
            if (remove) {
                std::string expected = before;
                expected.erase(expected.find(statement), statement.size());
                check(memory == expected,
                      "multiline Delete preserves surrounding whitespace and comments");
            } else {
                const std::string arguments = "    1, 0, 7";
                const size_t first_arguments = memory.find(arguments);
                check(memory.find("25;" + newline) != std::string::npos &&
                          memory.find(statement) != std::string::npos &&
                          memory.find("// before beacon" + newline) != std::string::npos &&
                          memory.find("// after beacon" + newline) != std::string::npos &&
                          first_arguments != std::string::npos &&
                          memory.find(arguments, first_arguments + arguments.size()) == std::string::npos,
                      "multiline Move preserves comments and leaves no old argument fragment");
            }
            check(disk_text() == before, "multiline Apply leaves disk unchanged");
            check(kv_edit_reset_memory(handle.value) != 0, "multiline edit resets to baseline");
        }
    }
}

void include_transition_pair_contract() {
    const std::array<std::pair<bool, bool>, 3> cases{{
        {false, false}, {true, false}, {true, true},
    }};
    for (const bool curve : {true, false}) {
        for (const auto& [replace, crossing] : cases) {
            TempFixture fixture;
            const std::string header = "BveTs Map 2.02:utf-8\n";
            const std::string transition = curve
                ? "Curve.BeginTransition();\n" : "Gradient.BeginTransition();\n";
            const std::string primary = curve
                ? "Curve.Begin(500,0.05);\n" : "Gradient.Begin(10);\n";
            const std::string root = header +
                (crossing ? "0;\n" + transition : std::string{}) +
                "Include 'old.txt';\n" +
                (crossing ? "10;\n" + primary : std::string{}) +
                "100;\nBeacon.Put(1,0,7);\n";
            const std::string child = header + "0;\n" + transition +
                (crossing ? std::string{} : "10;\n" + primary);
            const std::filesystem::path child_path = fixture.directory / "new.txt";
            {
                std::ofstream map(fixture.map_path, std::ios::binary | std::ios::trunc);
                map << root;
                std::ofstream old(fixture.directory / "old.txt", std::ios::binary);
                old << header;
                std::ofstream added(child_path, std::ios::binary);
                added << child;
            }
            MapHandle handle(kv_load_map_ex(
                fixture.path_utf8().c_str(), 25.0, KV_LOAD_EDIT_METADATA));
            KvMapSnapshot baseline{};
            check(handle.value && kv_get_map_snapshot(
                      handle.value, KV_MAP_SNAPSHOT_VERSION, &baseline,
                      sizeof(baseline)) != 0,
                  "Include transition fixture loads");
            std::string include_id;
            std::string hash;
            for (std::uint64_t index = 0; index < baseline.statement_count; ++index) {
                const KvStatementRow& row = baseline.statements[index];
                if (map_string(baseline, row.statement_kind) != "Include" ||
                    row.source.source_file_index >= baseline.source_file_count) continue;
                include_id = map_string(baseline, row.edit_id);
                hash = map_string(
                    baseline, baseline.source_files[row.source.source_file_index].source_hash);
            }
            check(!include_id.empty() && !hash.empty(), "Include transition target resolves");
            if (include_id.empty() || hash.empty()) continue;
            SimpleInsertBatch insert(
                fixture.path_utf8(), "include-transition-insert",
                {{"rowKind", "include"}, {"includePath", "new.txt"}});
            UpdateBatch update(include_id, hash, "new.txt", "includePath");
            const KvEditBatch* batch = replace ? &update.batch : &insert.batch;
            KvEditReportSnapshot report{};
            const bool called = kv_edit_dry_run_typed(
                handle.value, batch, &report, sizeof(report)) != 0;
            if (crossing) {
                check(called && !report.ok && edit_report_has_error_containing(
                          report, "BeginTransition pairing"),
                      "Include swap cannot steal an existing external transition pair");
                continue;
            }
            check(called && report.ok && report.full_reparse_ok,
                  "Include internal transition pair dry-runs");
            check(kv_edit_apply_to_memory_typed(
                      handle.value, batch, &report, sizeof(report)) != 0 &&
                      report.ok && report.full_reparse_ok &&
                      report.non_target_changed_count == 0,
                  "Include internal transition pair applies");
            KvMapSnapshot snapshot{};
            check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                      &snapshot, sizeof(snapshot)) != 0 &&
                      snapshot.beacon_count == 1 && snapshot.beacons &&
                      nearly_equal(snapshot.beacons[0].distance, 100.0),
                  "Include transition edit preserves the parent element");
            const bool paired_rows = curve
                ? snapshot.curve_count == 2 && snapshot.curves &&
                    nearly_equal(snapshot.curves[0].distance, 0.0) &&
                    nearly_equal(snapshot.curves[1].distance, 10.0) &&
                    map_string(snapshot, snapshot.curves[0].file_path) == child_path.u8string()
                : snapshot.gradient_count == 2 && snapshot.gradients &&
                    nearly_equal(snapshot.gradients[0].distance, 0.0) &&
                    nearly_equal(snapshot.gradients[1].distance, 10.0) &&
                    map_string(snapshot, snapshot.gradients[0].file_path) == child_path.u8string();
            check(paired_rows, "Include transition pair retains child provenance and distances");
            std::ifstream disk(fixture.map_path, std::ios::binary);
            const std::string disk_text{
                std::istreambuf_iterator<char>(disk), std::istreambuf_iterator<char>()};
            check(disk_text == root, "Include transition Apply leaves disk unchanged");
            check(kv_edit_reset_memory(handle.value) != 0, "Include transition reset");
        }
    }
}

void light_insertion_anchor_contract() {
    const std::array<std::pair<bool, bool>, 3> cases{{
        {true, false}, {false, true}, {false, false},
    }};
    const std::string header = "BveTs Map 2.02:utf-8\n";
    const std::string light = "Light.Direction(1.25,-0.5);";
    const auto read_bytes = [](const std::filesystem::path& path) {
        std::ifstream file(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(file),
                           std::istreambuf_iterator<char>());
    };
    for (const auto& [target_root, child_zero] : cases) {
        TempFixture fixture;
        const std::filesystem::path child_path = fixture.directory / "child.txt";
        const std::string root = header +
            (target_root ? "// entry comment\n" : "100;\n") +
            "Include 'child.txt';\n";
        const std::string child = header +
            (target_root ? "100;\n" : "$guard=1; ") +
            (child_zero ? "0; " : "") + "Beacon.Put(1,0,7);\n";
        {
            std::ofstream map(fixture.map_path, std::ios::binary | std::ios::trunc);
            map << root;
            std::ofstream included(child_path, std::ios::binary | std::ios::trunc);
            included << child;
        }
        const std::string label = target_root ? "light entry before Include" :
            child_zero ? "light child after inline zero" : "light child without zero";
        const std::string target_file = target_root ? fixture.path_utf8() : child_path.u8string();
        const std::string before = target_root ? root : child;
        MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0,
                                       KV_LOAD_EDIT_METADATA));
        check(handle.value != nullptr, (label + " loads").c_str());
        if (!handle.value) continue;
        SimpleInsertBatch insert(target_file, "light-anchor-insert",
            {{"rowKind", "light.direction"}, {"distance", "0"},
             {"pitch", "1.25"}, {"yaw", "-0.5"}});
        KvEditReportSnapshot report{};
        const bool called = kv_edit_apply_to_memory_typed(
            handle.value, &insert.batch, &report, sizeof(report)) != 0;
        check(called && report.ok && report.full_reparse_ok &&
                  report.insert_count == 1 && report.non_target_changed_count == 0,
              (label + " applies at zero").c_str());
        KvMapSnapshot snapshot{};
        const bool loaded = kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                                &snapshot, sizeof(snapshot)) != 0;
        check(loaded && snapshot.light_direction_count == 1 &&
                  snapshot.beacon_count == 1 && snapshot.beacons &&
                  nearly_equal(snapshot.beacons[0].distance, target_root ? 100.0 : 0.0),
              (label + " preserves typed rows").c_str());
        if (loaded && snapshot.light_direction_count == 1 &&
            snapshot.light_direction) {
            const KvLightDirectionRow& row = snapshot.light_direction[0];
            check(nearly_equal(row.pitch, 1.25) && nearly_equal(row.yaw, -0.5) &&
                      map_string(snapshot, row.file_path) == target_file &&
                      map_string(snapshot, row.metadata.edit_id) == "light-anchor-insert",
                  (label + " retains values and identity").c_str());
        }
        const char* raw = kv_get_source_text(handle.value, target_file.c_str());
        const std::string memory = raw ? raw : "";
        kv_free_string(raw);
        std::string expected = before;
        if (target_root) {
            expected.insert(expected.find("Include 'child.txt';"), light + "\n");
        } else if (child_zero) {
            expected.insert(expected.find("0;") + 2, "\n" + light + "\n");
        } else {
            expected += light + "\n";
        }
        check(memory == expected, (label + " preserves source placement").c_str());
        check(read_bytes(fixture.map_path) == root && read_bytes(child_path) == child,
              (label + " leaves disk unchanged").c_str());
        check(kv_edit_reset_memory(handle.value) != 0, (label + " resets").c_str());
        raw = kv_get_source_text(handle.value, target_file.c_str());
        const std::string reset = raw ? raw : "";
        kv_free_string(raw);
        check(reset == before, (label + " restores the source").c_str());
    }
}

void light_edit_contract() {
    TempFixture fixture;
    const std::string source_before =
        "BveTs Map 2.02:utf-8\n"
        "$ambientRed=0.1;\n"
        "$diffuseBlue=0.6;\n"
        "0;\n"
        "Light.Ambient($ambientRed, 0.2, 0.3);\n"
        "Light.Diffuse(0.4, 0.5, $diffuseBlue);\n"
        "Light.Direction(1.25, -0.5);\n";
    {
        std::ofstream map(fixture.map_path, std::ios::binary | std::ios::trunc);
        map << source_before;
    }

    const auto read_disk = [&]() {
        std::ifstream input(fixture.map_path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input),
                           std::istreambuf_iterator<char>());
    };
    const auto source_hash = [](const KvMapSnapshot& snapshot,
                                const KvRowMetadata& metadata) {
        return metadata.source_file_index < snapshot.source_file_count
            ? map_string(snapshot,
                         snapshot.source_files[metadata.source_file_index].source_hash)
            : std::string{};
    };

    MapHandle handle(kv_load_map_ex(
        fixture.path_utf8().c_str(), 25.0,
        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    check(handle.value != nullptr, "light edit fixture load");
    if (!handle.value) return;

    KvMapSnapshot baseline{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &baseline, sizeof(baseline)) != 0,
          "light edit baseline snapshot");
    if (baseline.light_ambient_count != 1 ||
        baseline.light_diffuse_count != 1 ||
        baseline.light_direction_count != 1) {
        check(false, "light edit baseline rows");
        return;
    }
    const std::string ambient_id =
        map_string(baseline, baseline.light_ambient[0].metadata.edit_id);
    const std::string diffuse_id =
        map_string(baseline, baseline.light_diffuse[0].metadata.edit_id);
    const std::string direction_id =
        map_string(baseline, baseline.light_direction[0].metadata.edit_id);
    const std::string baseline_hash =
        source_hash(baseline, baseline.light_ambient[0].metadata);
    check(!ambient_id.empty() && !diffuse_id.empty() && !direction_id.empty() &&
              !baseline_hash.empty(),
          "light edit targets expose source identity");
    if (ambient_id.empty() || diffuse_id.empty() || direction_id.empty() ||
        baseline_hash.empty()) {
        return;
    }

    const auto apply_update = [&](const char* label,
                                  const std::string& edit_id,
                                  std::vector<std::pair<std::string, std::string>> fields) {
        MultiFieldUpdateBatch update(
            std::string("typed-light-update-") + label,
            edit_id, baseline_hash, std::move(fields));
        KvEditReportSnapshot report{};
        const bool applied = kv_edit_apply_to_memory_typed(
            handle.value, &update.batch, &report, sizeof(report)) != 0 &&
            report.ok && report.full_reparse_ok &&
            report.non_target_changed_count == 0;
        check(applied, (std::string("light ") + label + " update applies").c_str());
        return applied;
    };
    apply_update("ambient", ambient_id, {{"green", "0.25"}});
    apply_update("diffuse", diffuse_id, {{"red", "0.45"}});
    apply_update("direction", direction_id, {{"yaw", "-0.75"}});

    const auto memory_source = [&]() {
        const char* raw = kv_get_source_text(handle.value, fixture.path_utf8().c_str());
        std::string text = raw ? raw : "";
        if (raw) kv_free_string(raw);
        return text;
    };
    const std::string updated_memory = memory_source();
    const std::string expected =
        "BveTs Map 2.02:utf-8\n"
        "$ambientRed=0.1;\n"
        "$diffuseBlue=0.6;\n"
        "0;\n"
        "Light.Ambient($ambientRed, 0.25, 0.3);\n"
        "Light.Diffuse(0.45, 0.5, $diffuseBlue);\n"
        "Light.Direction(1.25, -0.75);\n";
    check(updated_memory == expected, "light updates preserve expressions and whitespace");
    check(read_disk() == source_before,
          "light Apply keeps the map file unchanged before Save");

    KvEditReportSnapshot save_report{};
    check(kv_edit_commit_typed(handle.value, &save_report, sizeof(save_report)) != 0 &&
              save_report.ok && save_report.full_reparse_ok,
          "light Save commits typed updates");
    const std::string committed_source = read_disk();
    check(committed_source == updated_memory,
          "light Save preserves the validated source writeback");

    KvMapSnapshot committed{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &committed, sizeof(committed)) != 0 &&
              committed.light_ambient_count == 1 &&
              committed.light_diffuse_count == 1 &&
              committed.light_direction_count == 1 &&
              nearly_equal(committed.light_ambient[0].green, 0.25) &&
              nearly_equal(committed.light_diffuse[0].red, 0.45) &&
              nearly_equal(committed.light_direction[0].yaw, -0.75),
          "light Save reloads semantic values");
    if (committed.light_ambient_count != 1 ||
        committed.light_diffuse_count != 1 ||
        committed.light_direction_count != 1) {
        return;
    }
    const std::string committed_hash =
        source_hash(committed, committed.light_ambient[0].metadata);
    check(!committed_hash.empty(), "light committed source hash");
    if (committed_hash.empty()) return;

    const auto delete_light = [&](const char* label, const std::string& edit_id) {
        SimpleEditBatch remove(edit_id, KV_EDIT_DELETE, committed_hash);
        KvEditReportSnapshot report{};
        const bool deleted = kv_edit_apply_to_memory_typed(
            handle.value, &remove.batch, &report, sizeof(report)) != 0 &&
            report.ok && report.full_reparse_ok && report.delete_count == 1 &&
            report.non_target_changed_count == 0;
        check(deleted, (std::string("light ") + label + " delete applies").c_str());
        return deleted;
    };
    delete_light("ambient", ambient_id);
    delete_light("diffuse", diffuse_id);
    delete_light("direction", direction_id);

    KvMapSnapshot deleted{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &deleted, sizeof(deleted)) != 0 &&
              deleted.light_ambient_count == 0 &&
              deleted.light_diffuse_count == 0 &&
              deleted.light_direction_count == 0,
          "light deletes refresh the preview snapshot");
    check(read_disk() == committed_source,
          "light Delete keeps the map file unchanged before Save");

    const auto reject_insert = [&](const char* label,
                                   std::string id,
                                   std::vector<std::pair<std::string, std::string>> fields) {
        SimpleInsertBatch insert(fixture.path_utf8(), std::move(id), std::move(fields));
        KvEditReportSnapshot report{};
        const bool rejected = kv_edit_dry_run_typed(
            handle.value, &insert.batch, &report, sizeof(report)) != 0 && !report.ok;
        check(rejected, (std::string("light ") + label + " insert is rejected").c_str());
        return rejected;
    };
    reject_insert("out-of-range RGB", "typed-light-invalid-rgb",
                  {{"rowKind", "light.ambient"}, {"distance", "0"},
                   {"red", "1.1"}, {"green", "0"}, {"blue", "0"}});
    reject_insert("nonzero direction distance", "typed-light-invalid-direction-distance",
                  {{"rowKind", "light.direction"}, {"distance", "1"},
                   {"pitch", "1"}, {"yaw", "2"}});

    const auto insert_light = [&](const char* label,
                                  std::string id,
                                  std::vector<std::pair<std::string, std::string>> fields) {
        SimpleInsertBatch insert(fixture.path_utf8(), std::move(id), std::move(fields));
        KvEditReportSnapshot report{};
        const bool inserted = kv_edit_apply_to_memory_typed(
            handle.value, &insert.batch, &report, sizeof(report)) != 0 &&
            report.ok && report.full_reparse_ok && report.insert_count == 1 &&
            report.non_target_changed_count == 0;
        check(inserted, (std::string("light ") + label + " insert applies").c_str());
        return inserted;
    };
    insert_light("ambient", "typed-light-insert-ambient",
                 {{"rowKind", "light.ambient"}, {"distance", "0"},
                  {"red", "0.11"}, {"green", "0.22"}, {"blue", "0.33"}});
    insert_light("diffuse", "typed-light-insert-diffuse",
                 {{"rowKind", "light.diffuse"}, {"distance", "0"},
                  {"red", "0.44"}, {"green", "0.55"}, {"blue", "0.66"}});
    insert_light("direction", "typed-light-insert-direction",
                 {{"rowKind", "light.direction"}, {"distance", "0"},
                  {"pitch", "1.5"}, {"yaw", "-0.25"}});
    reject_insert("duplicate", "typed-light-insert-duplicate",
                  {{"rowKind", "light.ambient"}, {"distance", "0"},
                   {"red", "0"}, {"green", "0"}, {"blue", "0"}});

    KvMapSnapshot inserted{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &inserted, sizeof(inserted)) != 0 &&
              inserted.light_ambient_count == 1 &&
              inserted.light_diffuse_count == 1 &&
              inserted.light_direction_count == 1 &&
              nearly_equal(inserted.light_ambient[0].red, 0.11) &&
              nearly_equal(inserted.light_diffuse[0].blue, 0.66) &&
              nearly_equal(inserted.light_direction[0].pitch, 1.5),
          "light inserts use the typed semantic rows");
    const std::string inserted_source = memory_source();
    check(inserted_source.find("Light.Ambient(0.11,0.22,0.33);") !=
              std::string::npos &&
              inserted_source.find("Light.Diffuse(0.44,0.55,0.66);") !=
                  std::string::npos &&
              inserted_source.find("Light.Direction(1.5,-0.25);") !=
                  std::string::npos,
          "light inserts emit only the official statement forms");
    check(kv_edit_reset_memory(handle.value) != 0,
          "light reset discards delete and insert preview changes");
    check(read_disk() == committed_source,
          "light reset leaves the saved baseline unchanged");
}

void include_delete_contract() {
    IncludeDeleteFixture fixture;
    MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0,
                                    KV_LOAD_EDIT_METADATA));
    check(handle.value != nullptr, "include-delete load");
    if (!handle.value) return;
    KvMapSnapshot baseline{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &baseline, sizeof(baseline)) != 0,
          "include-delete baseline snapshot");
    validate_map(baseline, true);
    check(baseline.file_structure_count == 3, "include tree fixture depth");
    const KvStatementRow* child_include = nullptr;
    std::uint64_t include_count = 0;
    for (std::uint64_t i = 0; i < baseline.statement_count; ++i) {
        const KvStatementRow& statement = baseline.statements[i];
        if (map_string(baseline, statement.statement_kind) != "Include") continue;
        ++include_count;
        if (arena_view(baseline.string_data, baseline.string_size,
                       statement.raw_arguments).find("'child.txt'") !=
            std::string_view::npos) {
            child_include = &statement;
        }
    }
    check(include_count == 2 && child_include != nullptr,
          "nested include statements located");
    check(baseline.curve_count == 2 && baseline.repeater_count == 2 &&
              baseline.structure_put_count == 2,
          "baseline subtree element rows");
    if (!child_include) return;
    const std::string include_edit_id =
        map_string(baseline, child_include->edit_id);
    const std::string source_hash = map_string(
        baseline,
        baseline.source_files[child_include->source.source_file_index]
            .source_hash);

    {
        KvEditTargetSnapshot target{};
        check(kv_get_edit_target_typed(handle.value, utf8_view(include_edit_id),
                                       &target, sizeof(target)) != 0,
              "include typed target resolves");
        check(target.version == KV_EDIT_TARGET_SNAPSHOT_VERSION &&
                  arena_view(target.string_data, target.string_size,
                             target.row_kind) == "include",
              "include target row kind");
    }

    auto count_includes = [](const KvMapSnapshot& snapshot) {
        std::uint64_t total = 0;
        for (std::uint64_t i = 0; i < snapshot.statement_count; ++i) {
            if (map_string(snapshot, snapshot.statements[i].statement_kind) ==
                "Include") {
                ++total;
            }
        }
        return total;
    };

    {
        KvEditReportSnapshot report{};
        SimpleEditBatch batch(include_edit_id, KV_EDIT_DELETE, source_hash);
        check(kv_edit_dry_run_typed(
                  handle.value, &batch.batch, &report, sizeof(report)) != 0 &&
                  report.ok && report.delete_count == 1 &&
                  report.full_reparse_ok && report.update_count == 0 &&
                  report.insert_count == 0,
              "include delete dry run");
    }

    {
        KvEditReportSnapshot report{};
        const std::string stale_source_hash = "deadbeef";
        SimpleEditBatch stale_batch(include_edit_id, KV_EDIT_DELETE, stale_source_hash);
        check(!(kv_edit_dry_run_typed(
                    handle.value, &stale_batch.batch, &report,
                    sizeof(report)) != 0 && report.ok),
              "include delete rejects a stale source hash");
    }
    {
        KvEditReportSnapshot report{};
        SimpleEditBatch update_batch(include_edit_id, KV_EDIT_UPDATE,
                                     source_hash, true);
        const bool ran = kv_edit_apply_to_memory_typed(
                             handle.value, &update_batch.batch, &report,
                             sizeof(report)) != 0;
        check(!ran || !report.ok,
              "include updates without an includePath field are rejected");
        bool mentions_include_path = false;
        for (std::uint64_t i = 0; i < report.blocking_error_count; ++i) {
            if (arena_view(report.string_data, report.string_size,
                           report.blocking_errors[i]).find(
                               "includePath") != std::string_view::npos) {
                mentions_include_path = true;
            }
        }
        check(mentions_include_path,
              "include update rejection names the required includePath field");
    }

    {
        KvEditReportSnapshot report{};
        SimpleEditBatch batch(include_edit_id, KV_EDIT_DELETE, source_hash);
        const bool apply_ok = kv_edit_apply_to_memory_typed(
            handle.value, &batch.batch, &report, sizeof(report)) != 0;
        check(apply_ok && report.ok && report.full_reparse_ok &&
                  report.non_target_changed_count == 0 &&
                  report.delete_count == 1,
              "include delete apply to memory");
        KvMapSnapshot applied{};
        check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                  &applied, sizeof(applied)) != 0,
              "include delete applied snapshot");
        validate_map(applied, true);
        std::uint64_t remaining_includes = count_includes(applied);
        check(remaining_includes == 0,
              "deleted include removes the whole nested subtree");
        check(applied.file_structure_count == 1 &&
                  applied.curve_count == 0 && applied.repeater_count == 0 &&
                  applied.structure_put_count == 1,
              "applied snapshot drops only the removed subtree rows");
        check(applied.variable_assignment_count == 2,
              "removed-subtree variable assignments disappear");
        bool root_assignment_kept = false;
        for (std::uint64_t i = 0; i < applied.variable_assignment_count; ++i) {
            if (map_string(applied,
                           applied.variable_assignments[i].normalized_name) ==
                "root") {
                root_assignment_kept = true;
            }
        }
        check(root_assignment_kept, "surviving assignments remain");
    }
    check(kv_edit_reset_memory(handle.value) != 0, "include delete reset");
    baseline = {};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &baseline, sizeof(baseline)) != 0,
          "include delete reset refreshes snapshot view");
    check(count_includes(baseline) == 2, "reset restores the include statements");

    {
        KvEditReportSnapshot report{};
        SimpleEditBatch reapply(include_edit_id, KV_EDIT_DELETE, source_hash);
        check(kv_edit_apply_to_memory_typed(
                  handle.value, &reapply.batch, &report, sizeof(report)) != 0 &&
                  report.ok && report.full_reparse_ok,
              "include delete reapplies after reset");
        check(kv_edit_commit_typed(
                  handle.value, &report, sizeof(report)) != 0 && report.ok,
              "include delete commit");
        std::ifstream committed(fixture.map_path, std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(committed)),
                         std::istreambuf_iterator<char>());
        committed.close();
        check(text.find("include 'child.txt';") == std::string::npos,
              "commit removes the include statement from disk");
        check(text.find("$shared=3;") != std::string::npos,
              "commit preserves unrelated statements and CRLF text");
        check(std::filesystem::exists(fixture.directory / "child.txt") &&
                  std::filesystem::exists(fixture.directory / "grandchild.txt"),
              "removing a reference keeps the included source files");
    }
}

void include_diamond_delete_contract() {
    std::filesystem::path directory = std::filesystem::temp_directory_path() /
        ("komapedit-include-diamond-contract-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    const std::filesystem::path map_path = directory / "map.txt";
    {
        std::ofstream map(map_path, std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\n"
            << "0;\n"
            << "Structure.Load('structures.csv');\n"
            << "include 'twin.txt';\n"
            << "50;\n"
            << "include 'twin.txt';\n"
            << "100;\n"
            << "Structure['pole'].Put('0',1,2,3,0,0,0,0,25);\n";
    }
    {
        std::ofstream twin(directory / "twin.txt",
                           std::ios::binary | std::ios::trunc);
        twin << "BveTs Map 2.02:utf-8\n"
             << "10;\n"
             << "Structure['pole'].Put('1',9,2,3,0,0,0,0,25);\n"
             << "20;\n";
    }
    {
        std::ofstream structures(directory / "structures.csv",
                                 std::ios::binary | std::ios::trunc);
        structures << "BveTs Structure List 1.00:utf-8\n"
                   << "pole,pole.csv\n";
    }
    MapHandle handle(kv_load_map_ex(map_path.u8string().c_str(), 25.0,
                                    KV_LOAD_EDIT_METADATA));
    check(handle.value != nullptr, "diamond include load");
    if (handle.value) {
        KvMapSnapshot baseline{};
        check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                  &baseline, sizeof(baseline)) != 0,
              "diamond include baseline snapshot");
        check(baseline.file_structure_count == 3 &&
                  baseline.structure_put_count == 3,
              "duplicated include rows exist twice");
        std::vector<std::pair<std::string, std::string>> includes;
        for (std::uint64_t i = 0; i < baseline.statement_count; ++i) {
            const KvStatementRow& statement = baseline.statements[i];
            if (map_string(baseline, statement.statement_kind) != "Include") {
                continue;
            }
            includes.push_back({
                map_string(baseline, statement.edit_id),
                map_string(baseline,
                    baseline.source_files[statement.source.source_file_index]
                        .source_hash),
            });
        }
        check(includes.size() == 2, "two twin include statements");
        if (includes.size() == 2) {
            KvEditReportSnapshot report{};
            SimpleEditBatch first(includes.front().first, KV_EDIT_DELETE,
                                  includes.front().second);
            check(kv_edit_apply_to_memory_typed(
                      handle.value, &first.batch, &report,
                      sizeof(report)) != 0 && report.ok &&
                      report.non_target_changed_count == 0,
                  "one of two identical includes can be deleted");
            KvMapSnapshot applied{};
            check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                      &applied, sizeof(applied)) != 0,
                  "diamond applied snapshot");
            check(applied.file_structure_count == 2 &&
                      applied.structure_put_count == 2,
                  "deleting one instance keeps the other alive");
            check(kv_edit_reset_memory(handle.value) != 0,
                  "diamond reset");
        }
    }
    std::error_code cleanup;
    std::filesystem::remove_all(directory, cleanup);
}

void include_variable_dependency_blocks_deletion_contract() {
    std::filesystem::path directory = std::filesystem::temp_directory_path() /
        ("komapedit-include-dependency-contract-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    const std::filesystem::path map_path = directory / "map.txt";
    {
        std::ofstream map(map_path, std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\n"
            << "include 'dep.txt';\n"
            << "$derived=$base+1;\n"
            << "0;\n"
            << "Structure['pole'].Put('0',1,2,3,0,0,0,0,25);\n";
    }
    {
        std::ofstream dep(directory / "dep.txt",
                          std::ios::binary | std::ios::trunc);
        dep << "BveTs Map 2.02:utf-8\n"
            << "$base=4;\n";
    }
    {
        std::ofstream structures(directory / "structures.csv",
                                 std::ios::binary | std::ios::trunc);
        structures << "BveTs Structure List 1.00:utf-8\n"
                   << "pole,pole.csv\n";
    }
    MapHandle handle(kv_load_map_ex(map_path.u8string().c_str(), 25.0,
                                    KV_LOAD_EDIT_METADATA));
    check(handle.value != nullptr, "variable dependency load");
    if (handle.value) {
        KvMapSnapshot baseline{};
        check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                  &baseline, sizeof(baseline)) != 0,
              "variable dependency baseline snapshot");
        const KvStatementRow* dep_include = nullptr;
        for (std::uint64_t i = 0; i < baseline.statement_count; ++i) {
            const KvStatementRow& statement = baseline.statements[i];
            if (map_string(baseline, statement.statement_kind) == "Include") {
                dep_include = &statement;
            }
        }
        check(dep_include != nullptr, "dependency include located");
        if (dep_include) {
            KvEditReportSnapshot report{};
            const std::string edit_id = map_string(baseline, dep_include->edit_id);
            const std::string source_hash = map_string(
                baseline,
                baseline.source_files[dep_include->source.source_file_index].source_hash);
            SimpleEditBatch batch(edit_id, KV_EDIT_DELETE, source_hash);
            const bool ran = kv_edit_apply_to_memory_typed(
                handle.value, &batch.batch, &report, sizeof(report));
            check(ran && !report.ok && report.non_target_changed_count != 0 &&
                      edit_report_has_error_containing(report, "Include subtree: derived"),
                  "deleting an include that feeds surviving variables is blocked");
        }
    }
    std::error_code cleanup;
    std::filesystem::remove_all(directory, cleanup);
}

struct IncludeReplaceFixture {
    std::filesystem::path directory;
    std::filesystem::path map_path;

    IncludeReplaceFixture() {
        directory = std::filesystem::temp_directory_path() /
            ("komapedit-include-replace-contract-" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(directory);
        map_path = directory / "map.txt";
        std::ofstream map(map_path, std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\r\n"
            << "0;\r\n"
            << "Structure.Load('structures.csv');\r\n"
            << "$root=1;\r\n"
            << "25;\r\n"
            << "include 'child.txt';\r\n"
            << "$after=2;\r\n"
            << "100;\r\n"
            << "Structure['pole'].Put('0',1,2,3,0,0,0,0,25);\r\n"
            << "200;\r\n";
        map.close();
        std::ofstream child(directory / "child.txt",
                            std::ios::binary | std::ios::trunc);
        child << "BveTs Map 2.02:utf-8\r\n"
              << "50;\r\n"
              << "$childOnly=7;\r\n"
              << "Curve.Begin(300, 0);\r\n"
              << "75;\r\n"
              << "Curve.End();\r\n";
        child.close();
        std::ofstream other(directory / "other.txt",
                            std::ios::binary | std::ios::trunc);
        other << "BveTs Map 2.02:utf-8\r\n"
              << "60;\r\n"
              << "$replacementOnly=9;\r\n"
              << "Repeater['rail'].Begin0('0',1,25,5,'pole');\r\n"
              << "120;\r\n"
              << "Repeater['rail'].End();\r\n";
        other.close();
        std::ofstream structures(directory / "structures.csv",
                                 std::ios::binary | std::ios::trunc);
        structures << "BveTs Structure List 1.00:utf-8\r\n"
                   << "pole,pole.csv\r\n";
    }

    ~IncludeReplaceFixture() {
        std::error_code error;
        std::filesystem::remove_all(directory, error);
    }
};

void include_replace_contract() {
    IncludeReplaceFixture fixture;
    MapHandle handle(kv_load_map_ex(fixture.map_path.u8string().c_str(), 25.0,
                                    KV_LOAD_EDIT_METADATA));
    check(handle.value != nullptr, "include-replace load");
    if (!handle.value) return;
    KvMapSnapshot baseline{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &baseline, sizeof(baseline)) != 0,
          "include-replace baseline snapshot");
    validate_map(baseline, true);
    const KvStatementRow* child_include = nullptr;
    for (std::uint64_t i = 0; i < baseline.statement_count; ++i) {
        const KvStatementRow& statement = baseline.statements[i];
        if (map_string(baseline, statement.statement_kind) != "Include") continue;
        if (arena_view(baseline.string_data, baseline.string_size,
                       statement.raw_arguments).find("'child.txt'") !=
            std::string_view::npos) {
            child_include = &statement;
        }
    }
    check(child_include != nullptr, "include-replace target located");
    if (!child_include) return;
    const std::string include_edit_id =
        map_string(baseline, child_include->edit_id);
    const std::string source_hash = map_string(
        baseline,
        baseline.source_files[child_include->source.source_file_index]
            .source_hash);
    const std::uint64_t target_byte_start = child_include->source.byte_start;

    static const std::string replacement_text = "other.txt";
    static const std::string unrepresentable_text = "with'quote.txt";
    static const std::string field_name = "includePath";
    auto build_batch = [&](const std::string& new_text,
                           const std::string& hash) {
        SimpleEditBatch batch(include_edit_id, KV_EDIT_UPDATE, hash);
        batch.fields.assign(1, KvEditField{utf8_view(field_name),
                                           utf8_view(new_text)});
        batch.changes[0].fields = KvSpan{0, 1};
        batch.batch.field_count = 1;
        batch.batch.fields = batch.fields.data();
        return batch;
    };

    {
        KvEditReportSnapshot report{};
        const std::string stale_source_hash = "deadbeef";
        SimpleEditBatch stale_batch =
            build_batch(replacement_text, stale_source_hash);
        check(!(kv_edit_dry_run_typed(
                    handle.value, &stale_batch.batch, &report,
                    sizeof(report)) != 0 && report.ok),
              "include replace rejects a stale source hash");
    }
    {
        KvEditReportSnapshot report{};
        SimpleEditBatch quoted = build_batch(unrepresentable_text, source_hash);
        const bool ran = kv_edit_dry_run_typed(handle.value, &quoted.batch,
                                               &report, sizeof(report)) != 0;
        check(!ran || !report.ok,
              "include replace rejects unrepresentable path text");
    }

    {
        KvEditReportSnapshot report{};
        SimpleEditBatch batch = build_batch(replacement_text, source_hash);
        const bool dry_ok = kv_edit_dry_run_typed(
                                handle.value, &batch.batch, &report,
                                sizeof(report)) != 0 &&
                            report.ok && report.update_count == 1 &&
                            report.full_reparse_ok;
        check(dry_ok, "include replace dry run");
    }

    {
        KvEditReportSnapshot report{};
        SimpleEditBatch batch = build_batch(replacement_text, source_hash);
        const bool apply_ok = kv_edit_apply_to_memory_typed(
            handle.value, &batch.batch, &report, sizeof(report)) != 0;
        check(apply_ok && report.ok && report.full_reparse_ok &&
                  report.non_target_changed_count == 0 &&
                  report.update_count == 1,
              "include replace apply to memory");
        KvMapSnapshot applied{};
        check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                  &applied, sizeof(applied)) != 0,
              "include replace applied snapshot");
        validate_map(applied, true);
        bool statement_updated = false;
        for (std::uint64_t i = 0; i < applied.statement_count; ++i) {
            const KvStatementRow& statement = applied.statements[i];
            if (map_string(applied, statement.statement_kind) != "Include") continue;
            if (statement.source.byte_start == target_byte_start &&
                arena_view(applied.string_data, applied.string_size,
                           statement.raw_arguments) == "'other.txt'") {
                statement_updated = true;
            }
        }
        check(statement_updated, "applied include statement uses the new path");
        bool structure_updated = false;
        for (std::uint64_t i = 0; i < applied.file_structure_count; ++i) {
            const KvFileStructureRow& node = applied.file_structure[i];
            if (map_string(applied, node.include_path) != "other.txt") continue;
            const std::filesystem::path node_absolute =
                std::filesystem::u8path(map_string(applied, node.absolute_path));
            std::error_code equivalent_error;
            if (node.parent_index >= 0 &&
                std::filesystem::equivalent(
                    node_absolute, fixture.directory / "other.txt",
                    equivalent_error)) {
                structure_updated = true;
            }
        }
        check(structure_updated,
              "applied file structure points at the replacement file");
        check(applied.curve_count == 0,
              "old subtree elements disappear after the swap");
        check(applied.repeater_count == 2,
              "replacement subtree elements appear after the swap");
        check(applied.variable_assignment_count == 3,
              "variable assignments follow the swapped subtree");
        std::set<std::string> assignment_names;
        for (std::uint64_t i = 0; i < applied.variable_assignment_count; ++i) {
            assignment_names.insert(map_string(
                applied, applied.variable_assignments[i].normalized_name));
        }
        check(assignment_names.count("childonly") == 0 &&
                  assignment_names.count("replacementonly") == 1 &&
                  assignment_names.count("root") == 1 &&
                  assignment_names.count("after") == 1,
              "swapped variables are replaced while parent ones survive");
    }
    check(kv_edit_reset_memory(handle.value) != 0, "include replace reset");
    KvMapSnapshot restored{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &restored, sizeof(restored)) != 0,
          "include replace reset snapshot");
    bool restore_found = false;
    for (std::uint64_t i = 0; i < restored.statement_count; ++i) {
        const KvStatementRow& statement = restored.statements[i];
        if (statement.source.byte_start == target_byte_start &&
            arena_view(restored.string_data, restored.string_size,
                       statement.raw_arguments).find("'child.txt'") !=
                std::string_view::npos) {
            restore_found = true;
        }
    }
    check(restore_found, "reset restores the original include argument");

    {
        KvEditReportSnapshot report{};
        SimpleEditBatch reapply = build_batch(replacement_text, source_hash);
        check(kv_edit_apply_to_memory_typed(
                  handle.value, &reapply.batch, &report,
                  sizeof(report)) != 0 &&
                  report.ok && report.full_reparse_ok,
              "include replace reapplies after reset");
        check(kv_edit_commit_typed(handle.value, &report, sizeof(report)) != 0 &&
                  report.ok,
              "include replace commit");
        std::ifstream committed(fixture.map_path, std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(committed)),
                         std::istreambuf_iterator<char>());
        committed.close();
        check(text.find("include 'other.txt';") != std::string::npos,
              "commit writes the new include path to disk");
        check(text.find("include 'child.txt';") == std::string::npos,
              "commit removes the old include path from disk");
        check(text.find("$after=2;\r\n") != std::string::npos,
              "commit preserves unrelated statements and CRLF endings");
    }
}

void resource_list_replace_contract() {
    struct Fixture {
        std::filesystem::path directory;
        std::filesystem::path map_path;

        Fixture() {
            directory = std::filesystem::temp_directory_path() /
                ("komapedit-resource-list-replace-contract-" + std::to_string(
                    std::chrono::steady_clock::now().time_since_epoch().count()));
            std::filesystem::create_directories(directory);
            map_path = directory / "map.txt";
            std::ofstream map(map_path, std::ios::binary | std::ios::trunc);
            map << "BveTs Map 2.02:utf-8\r\n"
                << "0;\r\n"
                << "Station.Load('stations-old.csv');\r\n"
                << "Structure.Load('structures-old.csv');\r\n"
                << "Signal.Load('signals-old.csv');\r\n"
                << "Sound.Load('sounds-old.csv');\r\n"
                << "Sound3D.Load('sounds3d-old.csv');\r\n"
                << "$unrelated=1;\r\n";
            const auto write = [&](const char* name, const char* text) {
                std::ofstream file(directory / name, std::ios::binary | std::ios::trunc);
                file << text;
            };
            write("stations-old.csv", "BveTs Station List 2.00:utf-8\r\nold,Old\r\n");
            write("stations-new.csv", "BveTs Station List 0.04:utf-8\r\nnew,New\r\n");
            write("stations-v003.csv", "BveTs Station List 0.03:utf-8\r\nold,Old\r\n");
            write("structures-old.csv", "BveTs Structure List 1.00:utf-8\r\nold,old.csv\r\n");
            write("structures-new.csv", "BveTs Structure List 1.00:utf-8\r\nnew,new.csv\r\n");
            write("signals-old.csv", "BveTs Signal Aspects List 2.00:utf-8\r\nold,old\r\n");
            write("signals-new.csv", "BveTs Signal Aspects List 2.00:utf-8\r\nnew,new\r\n");
            write("signals-v1.csv", "BveTs Signal Aspects List 1.00:utf-8\r\nold,old\r\n");
            write("sounds-old.csv", "BveTs Sound List 2.00:utf-8\r\nold,old.wav\r\n");
            write("sounds-new.csv", "BveTs Sound List 2.00:utf-8\r\nnew,new.wav\r\n");
            write("sounds3d-old.csv", "BveTs Sound List 2.00:utf-8\r\nold3d,old3d.wav\r\n");
            write("sounds3d-new.csv", "BveTs Sound List 2.00:utf-8\r\nnew3d,new3d.wav\r\n");
            write("sounds-v1.csv", "BveTs Sound List 1.00:utf-8\r\nold,old.wav\r\n");
        }

        ~Fixture() {
            std::error_code error;
            std::filesystem::remove_all(directory, error);
        }
    } fixture;

    struct PathBatch {
        std::vector<std::string> change_ids;
        std::vector<std::string> edit_ids;
        std::vector<std::string> values;
        std::vector<KvEditField> fields;
        std::vector<KvEditChange> changes;
        KvEditBatch batch{};

        PathBatch(const std::vector<std::pair<std::string, std::string>>& updates,
                  const std::string& source_hash) {
            static const std::string field_name = "resourceListPath";
            change_ids.reserve(updates.size());
            edit_ids.reserve(updates.size());
            values.reserve(updates.size());
            for (size_t i = 0; i < updates.size(); ++i) {
                change_ids.push_back("resource-list-path-" + std::to_string(i));
                edit_ids.push_back(updates[i].first);
                values.push_back(updates[i].second);
            }
            fields.reserve(updates.size());
            changes.resize(updates.size());
            for (size_t i = 0; i < updates.size(); ++i) {
                fields.push_back({utf8_view(field_name), utf8_view(values[i])});
                KvEditChange& change = changes[i];
                change.change_id = utf8_view(change_ids[i]);
                change.edit_id = utf8_view(edit_ids[i]);
                change.operation = KV_EDIT_UPDATE;
                change.fields = {static_cast<std::uint64_t>(i), 1};
                change.expected_source_hash = utf8_view(source_hash);
            }
            batch = {changes.data(), static_cast<std::uint64_t>(changes.size()),
                     fields.data(), static_cast<std::uint64_t>(fields.size())};
        }
    };

    MapHandle handle(kv_load_map_ex(fixture.map_path.u8string().c_str(), 25.0,
                                    KV_LOAD_EDIT_METADATA));
    check(handle.value != nullptr, "resource-list replace load");
    if (!handle.value) return;
    KvMapSnapshot baseline{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &baseline, sizeof(baseline)) != 0,
          "resource-list replace baseline snapshot");
    validate_map(baseline, true);

    std::map<std::string, std::string> edit_ids;
    std::string source_hash;
    for (std::uint64_t i = 0; i < baseline.statement_count; ++i) {
        const KvStatementRow& statement = baseline.statements[i];
        const std::string kind = map_string(baseline, statement.statement_kind);
        const char* edit_kind = nullptr;
        if (kind == "Station.Load") edit_kind = "station.load";
        else if (kind == "Structure.Load") edit_kind = "structure.load";
        else if (kind == "Signal.Load") edit_kind = "signal.load";
        else if (kind == "Sound.Load") edit_kind = "sound.load";
        else if (kind == "Sound3D.Load") edit_kind = "sound3d.load";
        if (edit_kind) {
            edit_ids[edit_kind] = map_string(baseline, statement.edit_id);
            if (statement.source.source_file_index < baseline.source_file_count) {
                source_hash = map_string(
                    baseline,
                    baseline.source_files[statement.source.source_file_index].source_hash);
            }
        }
    }
    check(edit_ids.size() == 5 && !source_hash.empty(),
          "resource-list replace source targets located");
    if (edit_ids.size() != 5 || source_hash.empty()) return;

    const auto update_one = [&](const std::string& kind, const std::string& path,
                                const char* marker, const char* label) {
        PathBatch batch({{edit_ids[kind], path}}, source_hash);
        KvEditReportSnapshot report{};
        const bool ran = kv_edit_dry_run_typed(
            handle.value, &batch.batch, &report, sizeof(report)) != 0;
        check(ran && !report.ok &&
                  edit_report_has_error_containing(report, marker),
              label);
    };
    update_one("structure.load", "signals-new.csv",
               "resource-list-header-mismatch:structure",
               "resource-list replacement rejects a mismatched list type");
    update_one("station.load", "signals-new.csv",
               "resource-list-header-mismatch:station",
               "resource-list replacement rejects a mismatched Station List type");
    update_one("station.load", "stations-v003.csv",
               "resource-list-header-mismatch:station",
               "resource-list replacement rejects unsupported Station List version");
    update_one("signal.load", "signals-v1.csv",
               "resource-list-header-mismatch:signal",
               "resource-list replacement rejects unsupported Signal List version");
    update_one("sound.load", "sounds-v1.csv",
               "resource-list-header-mismatch:sound",
               "resource-list replacement rejects unsupported Sound List version");

    const std::vector<std::pair<std::string, std::string>> replacements = {
        {edit_ids["station.load"], "stations-new.csv"},
        {edit_ids["structure.load"], "structures-new.csv"},
        {edit_ids["signal.load"], "signals-new.csv"},
        {edit_ids["sound.load"], "sounds-new.csv"},
        {edit_ids["sound3d.load"], "sounds3d-new.csv"},
    };
    {
        PathBatch batch(replacements, source_hash);
        KvEditReportSnapshot report{};
        const bool dry_ok = kv_edit_dry_run_typed(
                                handle.value, &batch.batch, &report,
                                sizeof(report)) != 0 &&
            report.ok && report.full_reparse_ok && report.update_count == 5;
        check(dry_ok,
              "resource-list replacement accepts Station List 0.04 compatibility and other supported headers");
    }
    KvEditReportSnapshot applied_report{};
    PathBatch apply_batch(replacements, source_hash);
    check(kv_edit_apply_to_memory_typed(
              handle.value, &apply_batch.batch, &applied_report,
              sizeof(applied_report)) != 0 &&
              applied_report.ok && applied_report.full_reparse_ok &&
              applied_report.non_target_changed_count == 0 &&
              applied_report.update_count == 5,
          "resource-list replacement applies all lists to memory");
    KvMapSnapshot applied{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &applied, sizeof(applied)) != 0,
          "resource-list replacement applied snapshot");
    const auto list_path = [](const KvMapSnapshot& snapshot, std::uint32_t kind) {
        for (std::uint64_t i = 0; i < snapshot.resource_list_load_count; ++i) {
            const KvResourceListLoadRow& row = snapshot.resource_list_loads[i];
            if (row.kind == kind) return map_string(snapshot, row.evaluated_path);
        }
        return std::string{};
    };
    check(list_path(applied, KV_RESOURCE_LIST_STATION) == "stations-new.csv" &&
              list_path(applied, KV_RESOURCE_LIST_STRUCTURE) == "structures-new.csv" &&
              list_path(applied, KV_RESOURCE_LIST_SIGNAL) == "signals-new.csv" &&
              list_path(applied, KV_RESOURCE_LIST_SOUND) == "sounds-new.csv" &&
              list_path(applied, KV_RESOURCE_LIST_SOUND_3D) == "sounds3d-new.csv" &&
              applied.station_list_count == 1 &&
              applied.structure_model_count == 1 &&
              applied.signal_aspect_count == 1 && applied.sound_list_count == 2,
          "resource-list replacement refreshes the typed list rows");

    check(kv_edit_reset_memory(handle.value) != 0,
          "resource-list replacement reset");
    KvMapSnapshot restored{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &restored, sizeof(restored)) != 0,
          "resource-list replacement restored snapshot");
    bool restored_old_station = false;
    bool restored_old_structure = false;
    for (std::uint64_t i = 0; i < restored.resource_list_load_count; ++i) {
        const KvResourceListLoadRow& row = restored.resource_list_loads[i];
        restored_old_station = restored_old_station ||
            (row.kind == KV_RESOURCE_LIST_STATION &&
             map_string(restored, row.evaluated_path) == "stations-old.csv");
        restored_old_structure = restored_old_structure ||
            (row.kind == KV_RESOURCE_LIST_STRUCTURE &&
             map_string(restored, row.evaluated_path) == "structures-old.csv");
    }
    check(restored_old_station && restored_old_structure,
          "resource-list replacement reset restores old paths");

    PathBatch commit_batch(replacements, source_hash);
    KvEditReportSnapshot commit_report{};
    check(kv_edit_apply_to_memory_typed(
              handle.value, &commit_batch.batch, &commit_report,
              sizeof(commit_report)) != 0 && commit_report.ok &&
              kv_edit_commit_typed(handle.value, &commit_report,
                                   sizeof(commit_report)) != 0 &&
              commit_report.ok,
          "resource-list replacement commits the rewritten map paths");
    std::ifstream committed(fixture.map_path, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(committed)),
                     std::istreambuf_iterator<char>());
    check(text.find("Station.Load('stations-new.csv');\r\n") != std::string::npos &&
              text.find("Structure.Load('structures-new.csv');\r\n") != std::string::npos &&
              text.find("Signal.Load('signals-new.csv');\r\n") != std::string::npos &&
              text.find("Sound.Load('sounds-new.csv');\r\n") != std::string::npos &&
              text.find("Sound3D.Load('sounds3d-new.csv');\r\n") != std::string::npos &&
              text.find("$unrelated=1;\r\n") != std::string::npos,
          "resource-list replacement preserves CRLF and unrelated map source");
    MapHandle reloaded(kv_load_map_ex(fixture.map_path.u8string().c_str(), 25.0,
                                      KV_LOAD_EDIT_METADATA));
    KvMapSnapshot reloaded_snapshot{};
    check(reloaded.value != nullptr &&
              kv_get_map_snapshot(reloaded.value, KV_MAP_SNAPSHOT_VERSION,
                                  &reloaded_snapshot, sizeof(reloaded_snapshot)) != 0 &&
              list_path(reloaded_snapshot, KV_RESOURCE_LIST_STATION) ==
                  "stations-new.csv" &&
              reloaded_snapshot.station_list_count == 1 &&
              map_string(reloaded_snapshot,
                         reloaded_snapshot.station_list[0].fields[0]) == "new",
          "resource-list replacement reloads Station List path and rows");
}

void resource_list_insert_contract() {
    const std::filesystem::path directory = std::filesystem::temp_directory_path() /
        ("komapedit-resource-list-insert-contract-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    const std::filesystem::path map_path = directory / "map.txt";
    {
        std::ofstream map(map_path, std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\r\n"
            << "# keep this comment\r\n"
            << "0;\r\n"
            << "$unrelated=1;\r\n";
    }
    struct ResourceFile {
        const char* kind;
        const char* path;
        const char* header;
        std::uint32_t snapshot_kind;
        const char* statement;
    };
    const std::array<ResourceFile, 5> resources = {{
        {"structure", "structures.csv", "BveTs Structure List 2.00:utf-8\r\n",
         KV_RESOURCE_LIST_STRUCTURE, "Structure.Load('structures.csv');\r\n"},
        {"signal", "signals.csv", "BveTs Signal Aspects List 2.00:utf-8\r\n",
         KV_RESOURCE_LIST_SIGNAL, "Signal.Load('signals.csv');\r\n"},
        {"sound", "sounds.csv", "BveTs Sound List 2.00:utf-8\r\n",
         KV_RESOURCE_LIST_SOUND, "Sound.Load('sounds.csv');\r\n"},
        {"sound3d", "sounds3d.csv", "BveTs Sound List 2.00:utf-8\r\n",
         KV_RESOURCE_LIST_SOUND_3D, "Sound3D.Load('sounds3d.csv');\r\n"},
        {"station", "stations.csv", "BveTs Station List 2.00:utf-8\r\n",
         KV_RESOURCE_LIST_STATION, "Station.Load('stations.csv');\r\n"},
    }};
    for (const ResourceFile& resource : resources) {
        std::ofstream file(directory / resource.path, std::ios::binary | std::ios::trunc);
        file << resource.header;
    }

    const auto list_path = [](const KvMapSnapshot& snapshot, std::uint32_t kind) {
        for (std::uint64_t i = 0; i < snapshot.resource_list_load_count; ++i) {
            const KvResourceListLoadRow& row = snapshot.resource_list_loads[i];
            if (row.kind == kind) return map_string(snapshot, row.evaluated_path);
        }
        return std::string{};
    };
    struct ResourceListInsertBatch {
        std::string target_file;
        std::vector<std::string> change_ids;
        std::vector<std::string> field_names;
        std::vector<std::string> field_values;
        std::vector<KvEditField> fields;
        std::vector<KvEditChange> changes;
        KvEditBatch batch{};

        ResourceListInsertBatch(std::string target,
                                const std::array<ResourceFile, 5>& resources)
            : target_file(std::move(target)) {
            change_ids.reserve(resources.size());
            field_names.reserve(resources.size() * 3);
            field_values.reserve(resources.size() * 3);
            changes.resize(resources.size());
            for (const ResourceFile& resource : resources) {
                change_ids.push_back(std::string("resource-list-batch-") + resource.kind);
                field_names.insert(field_names.end(),
                                   {"rowKind", "resourceListKind", "resourceListPath"});
                field_values.insert(field_values.end(),
                                    {"resourceList.load", resource.kind, resource.path});
            }
            fields.reserve(field_names.size());
            for (size_t i = 0; i < field_names.size(); ++i) {
                fields.push_back({utf8_view(field_names[i]), utf8_view(field_values[i])});
            }
            for (size_t i = 0; i < changes.size(); ++i) {
                KvEditChange& change = changes[i];
                change.change_id = utf8_view(change_ids[i]);
                change.edit_id = utf8_view(change_ids[i]);
                change.operation = KV_EDIT_INSERT;
                change.fields = {static_cast<std::uint64_t>(i * 3), 3};
                change.target_file_path = utf8_view(target_file);
            }
            batch = {changes.data(), static_cast<std::uint64_t>(changes.size()),
                     fields.data(), static_cast<std::uint64_t>(fields.size())};
        }
    };

    const std::filesystem::path blank_map_path = directory / "blank-map.txt";
    {
        std::ofstream blank_map(blank_map_path, std::ios::binary | std::ios::trunc);
        blank_map << "BveTs Map 2.02:utf-8\r\n";
    }
    MapHandle blank_handle(kv_load_map_ex(blank_map_path.u8string().c_str(), 25.0,
                                          KV_LOAD_EDIT_METADATA));
    check(blank_handle.value != nullptr, "resource-list insert blank map load");
    if (blank_handle.value) {
        ResourceListInsertBatch batch(blank_map_path.u8string(), resources);
        KvEditReportSnapshot dry_report{};
        check(kv_edit_dry_run_typed(blank_handle.value, &batch.batch, &dry_report,
                                    sizeof(dry_report)) != 0 &&
                  dry_report.ok && dry_report.full_reparse_ok &&
                  dry_report.insert_count == resources.size() &&
                  dry_report.non_target_changed_count == 0,
              "resource-list insert batch dry run on a blank standard map");
        KvEditReportSnapshot apply_report{};
        check(kv_edit_apply_to_memory_typed(blank_handle.value, &batch.batch, &apply_report,
                                            sizeof(apply_report)) != 0 &&
                  apply_report.ok && apply_report.full_reparse_ok &&
                  apply_report.insert_count == resources.size() &&
                  apply_report.non_target_changed_count == 0,
              "resource-list insert batch applies to a blank standard map");
        std::string expected_source = "BveTs Map 2.02:utf-8\r\n";
        for (const ResourceFile& resource : resources) expected_source += resource.statement;
        const char* blank_source = kv_get_source_text(
            blank_handle.value, blank_map_path.u8string().c_str());
        check(blank_source && std::string_view(blank_source) == expected_source,
              "resource-list insert batch preserves blank-map CRLF reference order");
        kv_free_string(blank_source);
        KvEditReportSnapshot commit_report{};
        check(kv_edit_commit_typed(blank_handle.value, &commit_report, sizeof(commit_report)) != 0 &&
                  commit_report.ok,
              "resource-list insert batch commits blank map references");
        MapHandle blank_reloaded(kv_load_map_ex(blank_map_path.u8string().c_str(), 25.0,
                                                KV_LOAD_EDIT_METADATA));
        KvMapSnapshot blank_snapshot{};
        bool blank_paths_match = blank_reloaded.value != nullptr &&
            kv_get_map_snapshot(blank_reloaded.value, KV_MAP_SNAPSHOT_VERSION,
                                &blank_snapshot, sizeof(blank_snapshot)) != 0 &&
            blank_snapshot.resource_list_load_count == resources.size();
        for (const ResourceFile& resource : resources) {
            blank_paths_match = blank_paths_match &&
                list_path(blank_snapshot, resource.snapshot_kind) == resource.path;
        }
        check(blank_paths_match,
              "resource-list insert batch reloads all empty blank-map lists");
    }

    MapHandle handle(kv_load_map_ex(map_path.u8string().c_str(), 25.0,
                                    KV_LOAD_EDIT_METADATA));
    check(handle.value != nullptr, "resource-list insert load");
    if (!handle.value) return;
    for (const ResourceFile& resource : resources) {
        SimpleInsertBatch insert(
            map_path.u8string(), std::string("resource-list-insert-") + resource.kind,
            {{"rowKind", "resourceList.load"},
             {"resourceListKind", resource.kind},
             {"resourceListPath", resource.path}});
        KvEditReportSnapshot dry_report{};
        check(kv_edit_dry_run_typed(handle.value, &insert.batch, &dry_report,
                                    sizeof(dry_report)) != 0 &&
                  dry_report.ok && dry_report.full_reparse_ok &&
                  dry_report.insert_count == 1 &&
                  dry_report.non_target_changed_count == 0,
              (std::string("resource-list insert dry run ") + resource.kind).c_str());
        KvEditReportSnapshot apply_report{};
        check(kv_edit_apply_to_memory_typed(handle.value, &insert.batch, &apply_report,
                                            sizeof(apply_report)) != 0 &&
                  apply_report.ok && apply_report.full_reparse_ok &&
                  apply_report.insert_count == 1 &&
                  apply_report.non_target_changed_count == 0,
              (std::string("resource-list insert applies ") + resource.kind).c_str());
    }

    KvMapSnapshot applied{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &applied, sizeof(applied)) != 0,
          "resource-list insert applied snapshot");
    bool paths_match = applied.resource_list_load_count == resources.size();
    for (const ResourceFile& resource : resources) {
        paths_match = paths_match &&
            list_path(applied, resource.snapshot_kind) == resource.path;
    }
    check(paths_match, "resource-list insert refreshes all typed load paths");

    const char* source = kv_get_source_text(handle.value, map_path.u8string().c_str());
    const std::string source_text = source ? source : "";
    kv_free_string(source);
    size_t prior = 0;
    bool source_order_matches = true;
    for (const ResourceFile& resource : resources) {
        const size_t position = source_text.find(resource.statement);
        source_order_matches = source_order_matches && position != std::string::npos &&
            position >= prior;
        prior = position == std::string::npos
            ? prior
            : position + std::string_view(resource.statement).size();
    }
    const size_t distance = source_text.find("0;\r\n");
    check(source_order_matches && distance != std::string::npos && prior <= distance &&
              source_text.find("# keep this comment\r\n") != std::string::npos &&
              source_text.find("$unrelated=1;\r\n") != std::string::npos,
          "resource-list insert stays ordered before the first distance and preserves source");

    const std::filesystem::path duplicate_path = directory / "structures-duplicate.csv";
    {
        std::ofstream duplicate(duplicate_path, std::ios::binary | std::ios::trunc);
        duplicate << "BveTs Structure List 2.00:utf-8\r\n";
    }
    SimpleInsertBatch duplicate(
        map_path.u8string(), "resource-list-insert-duplicate",
        {{"rowKind", "resourceList.load"},
         {"resourceListKind", "structure"},
         {"resourceListPath", "structures-duplicate.csv"}});
    KvEditReportSnapshot duplicate_report{};
    const bool duplicate_ran = kv_edit_dry_run_typed(
        handle.value, &duplicate.batch, &duplicate_report, sizeof(duplicate_report)) != 0;
    check(!duplicate_ran || !duplicate_report.ok || duplicate_report.blocking_error_count > 0,
          "resource-list insert rejects a duplicate list type");

    KvEditReportSnapshot commit_report{};
    check(kv_edit_commit_typed(handle.value, &commit_report, sizeof(commit_report)) != 0 &&
              commit_report.ok,
          "resource-list insert commits all paths");
    std::ifstream committed(map_path, std::ios::binary);
    const std::string committed_text((std::istreambuf_iterator<char>(committed)),
                                     std::istreambuf_iterator<char>());
    bool committed_paths_match = true;
    for (const ResourceFile& resource : resources) {
        committed_paths_match = committed_paths_match &&
            committed_text.find(resource.statement) != std::string::npos;
    }
    check(committed_paths_match && committed_text.find("$unrelated=1;\r\n") != std::string::npos,
          "resource-list insert commit preserves exact source references");

    MapHandle reloaded(kv_load_map_ex(map_path.u8string().c_str(), 25.0,
                                      KV_LOAD_EDIT_METADATA));
    KvMapSnapshot reloaded_snapshot{};
    bool reload_paths_match = reloaded.value != nullptr &&
        kv_get_map_snapshot(reloaded.value, KV_MAP_SNAPSHOT_VERSION,
                            &reloaded_snapshot, sizeof(reloaded_snapshot)) != 0;
    for (const ResourceFile& resource : resources) {
        reload_paths_match = reload_paths_match &&
            list_path(reloaded_snapshot, resource.snapshot_kind) == resource.path;
    }
    check(reload_paths_match, "resource-list insert reloads all empty lists");

    std::error_code cleanup;
    std::filesystem::remove_all(directory, cleanup);
}

void resource_list_content_insert_contract() {
    struct Fixture {
        std::filesystem::path directory;
        std::filesystem::path map_path;

        Fixture() {
            directory = std::filesystem::temp_directory_path() /
                ("komapedit-resource-list-content-insert-" + std::to_string(
                    std::chrono::steady_clock::now().time_since_epoch().count()));
            std::filesystem::create_directories(directory);
            map_path = directory / "map.txt";
            std::ofstream map(map_path, std::ios::binary | std::ios::trunc);
            map << "BveTs Map 2.02:utf-8\r\n"
                << "Structure.Load('structures.csv');\r\n"
                << "Sound.Load('sounds.csv');\r\n"
                << "Sound3D.Load('sounds3d.csv');\r\n"
                << "Station.Load('stations.csv');\r\n"
                << "Signal.Load('signals.csv');\r\n"
                << "0;\r\n";
            std::ofstream structures(directory / "structures.csv",
                                     std::ios::binary | std::ios::trunc);
            structures << "BveTs Structure List 1.00:utf-8\r\n"
                       << "\t// keep structure comment, ignored\r\n"
                       << "s1,s1.csv // structure inline comment\r\n"
                       << "s2,s2.csv\r\n"
                       << "g1,g1.csv\r\n"
                       << "g2,g2.csv\r\n";
            std::ofstream sounds(directory / "sounds.csv",
                                 std::ios::binary | std::ios::trunc);
            sounds << "BveTs Sound List 2.00:utf-8\r\n"
                   << "\t// keep sound comment, ignored\r\n"
                   << "snd1,snd1.wav,1 // sound inline comment\r\n"
                   << "snd2,snd2.wav,1\r\n";
            std::ofstream sounds3d(directory / "sounds3d.csv",
                                   std::ios::binary | std::ios::trunc);
            sounds3d << "BveTs Sound List 2.00:utf-8\r\n"
                     << "\t// keep sound3d comment, ignored\r\n"
                     << "snd3a,snd3a.wav,1 // sound3d inline comment\r\n"
                     << "snd3b,snd3b.wav,1\r\n";
            std::ofstream stations(directory / "stations.csv",
                                   std::ios::binary | std::ios::trunc);
            stations << "BveTs Station List 1.00:utf-8\r\n"
                     << "\t// keep station comment, ignored\r\n"
                     << "sta1,Station 1,09:00,09:01,30,15,1,20,100,arr.wav,dep.wav,1,0 // station inline comment\r\n"
                     << "sta2,Station 2,10:00,10:01,30,15,1,20,100,arr.wav,dep.wav,1,0\r\n";
            std::ofstream signals(directory / "signals.csv",
                                  std::ios::binary | std::ios::trunc);
            signals << "BveTs Signal Aspects List 2.00:utf-8\r\n"
                    << "\t// keep signal comment, ignored\r\n"
                    << "sigA,s1,s2 // signal inline comment\r\n"
                    << ",g1,g2\r\n"
                    << "sigB,s1\r\n";
        }

        ~Fixture() {
            std::error_code error;
            std::filesystem::remove_all(directory, error);
        }
    } fixture;

    const auto read_bytes = [](const std::filesystem::path& path) {
        std::ifstream input(path, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(input)),
                           std::istreambuf_iterator<char>());
    };
    const auto source_text = [](void* handle, const std::string& path) {
        const char* text = kv_get_source_text(handle, path.c_str());
        std::string value = text ? text : "";
        kv_free_string(text);
        return value;
    };
    const auto crlf_only = [](const std::string& text) {
        for (size_t index = 0; index < text.size(); ++index) {
            if (text[index] == '\n' && (index == 0 || text[index - 1] != '\r')) {
                return false;
            }
        }
        return true;
    };
    const auto csv_count_at = [](const std::string& text, size_t begin) {
        const size_t end = text.find_first_of("\r\n", begin);
        return static_cast<size_t>(std::count(
            text.begin() + static_cast<std::ptrdiff_t>(begin),
            text.begin() + static_cast<std::ptrdiff_t>(
                end == std::string::npos ? text.size() : end), ',')) + 1;
    };

    MapHandle handle(kv_load_map_ex(
        fixture.map_path.u8string().c_str(), 25.0, KV_LOAD_EDIT_METADATA));
    check(handle.value != nullptr, "resource-list content insert load");
    if (!handle.value) return;
    KvMapSnapshot baseline{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &baseline, sizeof(baseline)) != 0,
          "resource-list content insert baseline snapshot");
    if (baseline.structure_model_count != 4 || baseline.station_list_count != 2 ||
        baseline.signal_aspect_count != 2 || baseline.sound_list_count != 4) {
        check(false, "resource-list // comments do not create typed rows");
        return;
    }

    struct ListTarget {
        std::string file;
        std::string hash;
        std::string first_edit_id;
        std::string second_edit_id;
    };
    const auto target_for = [&](const KvRowMetadata& first,
                                const KvRowMetadata& second) {
        ListTarget target;
        if (first.source_file_index >= baseline.source_file_count ||
            second.source_file_index != first.source_file_index) {
            return target;
        }
        const KvSourceFileRow& source =
            baseline.source_files[first.source_file_index];
        target.file = map_string(baseline, source.file_path);
        target.hash = map_string(baseline, source.source_hash);
        target.first_edit_id = map_string(baseline, first.edit_id);
        target.second_edit_id = map_string(baseline, second.edit_id);
        return target;
    };
    std::vector<const KvSoundListRow*> sounds;
    std::vector<const KvSoundListRow*> sounds3d;
    for (std::uint64_t index = 0; index < baseline.sound_list_count; ++index) {
        const KvSoundListRow& row = baseline.sound_list[index];
        (row.is_3d ? sounds3d : sounds).push_back(&row);
    }
    check(sounds.size() >= 2 && sounds3d.size() >= 2,
          "resource-list content insert sound rows present");
    if (sounds.size() < 2 || sounds3d.size() < 2) return;
    const KvSignalAspectRow& signal_a = baseline.signal_aspects[0];
    const bool signal_fields_are_clean =
        baseline.string_refs && signal_a.structure_keys.count == 4 &&
        span_valid(signal_a.structure_keys, baseline.string_ref_count) &&
        map_string(baseline, baseline.string_refs[signal_a.structure_keys.offset]) == "s1" &&
        map_string(baseline, baseline.string_refs[signal_a.structure_keys.offset + 1]) == "s2" &&
        map_string(baseline, baseline.string_refs[signal_a.structure_keys.offset + 2]) == "g1" &&
        map_string(baseline, baseline.string_refs[signal_a.structure_keys.offset + 3]) == "g2";
    check(map_string(baseline, baseline.structure_models[0].file_path) == "s1.csv" &&
              map_string(baseline, sounds[0]->file_path) == "snd1.wav" &&
              sounds[0]->buffer_count == 1 &&
              map_string(baseline, sounds3d[0]->file_path) == "snd3a.wav" &&
              sounds3d[0]->buffer_count == 1 &&
              map_string(baseline, baseline.station_list[0].fields[12]) == "0" &&
              signal_fields_are_clean,
          "resource-list inline // comments are excluded from fields");

    const ListTarget structure_target = target_for(
        baseline.structure_models[0].metadata, baseline.structure_models[1].metadata);
    const ListTarget station_target = target_for(
        baseline.station_list[0].metadata, baseline.station_list[1].metadata);
    const ListTarget signal_target = target_for(
        baseline.signal_aspects[0].metadata, baseline.signal_aspects[1].metadata);
    const ListTarget sound_target = target_for(
        sounds[0]->metadata, sounds[1]->metadata);
    const ListTarget sound3d_target = target_for(
        sounds3d[0]->metadata, sounds3d[1]->metadata);
    check(!structure_target.file.empty() && !station_target.file.empty() &&
              !signal_target.file.empty() && !sound_target.file.empty() &&
              !sound3d_target.file.empty(),
          "resource-list content insert source targets present");
    if (structure_target.file.empty() || station_target.file.empty() ||
        signal_target.file.empty() || sound_target.file.empty() ||
        sound3d_target.file.empty()) {
        return;
    }

    struct InsertSpec {
        std::string id;
        std::string row_kind;
        std::string target_file;
        std::string source_hash;
        std::string insert_before_edit_id;
        std::vector<std::pair<std::string, std::string>> fields;
    };
    struct InsertBatch {
        std::vector<InsertSpec> specs;
        std::vector<std::string> change_ids;
        std::vector<std::string> field_names;
        std::vector<std::string> field_values;
        std::vector<KvEditField> fields;
        std::vector<KvEditChange> changes;
        KvEditBatch batch{};

        explicit InsertBatch(std::vector<InsertSpec> input)
            : specs(std::move(input)) {
            size_t field_count = 0;
            for (const InsertSpec& spec : specs) field_count += 1 + spec.fields.size();
            change_ids.reserve(specs.size());
            field_names.reserve(field_count);
            field_values.reserve(field_count);
            changes.resize(specs.size());
            std::vector<std::pair<size_t, size_t>> ranges;
            ranges.reserve(specs.size());
            for (const InsertSpec& spec : specs) {
                const size_t begin = field_names.size();
                field_names.push_back("rowKind");
                field_values.push_back(spec.row_kind);
                for (const auto& field : spec.fields) {
                    field_names.push_back(field.first);
                    field_values.push_back(field.second);
                }
                ranges.push_back({begin, field_names.size() - begin});
                change_ids.push_back(spec.id);
            }
            fields.reserve(field_names.size());
            for (size_t index = 0; index < field_names.size(); ++index) {
                fields.push_back({utf8_view(field_names[index]),
                                  utf8_view(field_values[index])});
            }
            for (size_t index = 0; index < specs.size(); ++index) {
                const InsertSpec& spec = specs[index];
                KvEditChange& change = changes[index];
                change.change_id = utf8_view(change_ids[index]);
                change.edit_id = utf8_view(change_ids[index]);
                change.operation = KV_EDIT_INSERT;
                change.fields = {static_cast<std::uint64_t>(ranges[index].first),
                                 static_cast<std::uint64_t>(ranges[index].second)};
                change.target_file_path = utf8_view(spec.target_file);
                change.expected_source_hash = utf8_view(spec.source_hash);
                change.insert_before_edit_id = utf8_view(spec.insert_before_edit_id);
            }
            batch = {changes.data(), static_cast<std::uint64_t>(changes.size()),
                     fields.data(), static_cast<std::uint64_t>(fields.size())};
        }
    };
    const auto structure_fields = [](const std::string& key) {
        return std::vector<std::pair<std::string, std::string>>{
            {"structureKey", key}, {"filePath", key + ".csv"}};
    };
    const auto sound_fields = [](const std::string& key) {
        return std::vector<std::pair<std::string, std::string>>{
            {"soundKey", key}, {"filePath", key + ".wav"}, {"bufferCount", "1"}};
    };
    const auto station_fields = [](const std::string& key) {
        static constexpr std::array<const char*, 13> names = {{
            "stationKey", "stationName", "arrivalTime", "depertureTime",
            "stoppageTime", "defaultTime", "signalFlag", "alightingTime",
            "passengers", "arrivalSoundKey", "depertureSoundKey", "doorReopen",
            "stuckInDoor",
        }};
        std::vector<std::pair<std::string, std::string>> result;
        result.reserve(names.size());
        for (size_t index = 0; index < names.size(); ++index) {
            result.emplace_back(names[index], index == 0 ? key : std::string{});
        }
        return result;
    };
    const auto signal_fields = [](const std::string& key, bool add_glare) {
        std::vector<std::pair<std::string, std::string>> result;
        result.emplace_back("signalAspectKey", key);
        for (size_t index = 1; index <= 5; ++index) {
            result.emplace_back("structureKey" + std::to_string(index),
                                index == 1 ? "s1" : std::string{});
        }
        if (add_glare) {
            result.emplace_back("addGlare", "5");
            for (size_t index = 6; index <= 10; ++index) {
                result.emplace_back("structureKey" + std::to_string(index),
                                    index == 6 ? "g1" : std::string{});
            }
        }
        return result;
    };
    const auto append_three = [](std::vector<InsertSpec>& specs,
                                 const ListTarget& target,
                                 const char* row_kind,
                                 const char* prefix,
                                 const auto& fields) {
        specs.push_back({std::string(prefix) + "-above-a", row_kind,
                         target.file, target.hash, target.first_edit_id,
                         fields(std::string(prefix) + "AboveA")});
        specs.push_back({std::string(prefix) + "-above-b", row_kind,
                         target.file, target.hash, target.first_edit_id,
                         fields(std::string(prefix) + "AboveB")});
        specs.push_back({std::string(prefix) + "-below", row_kind,
                         target.file, target.hash, target.second_edit_id,
                         fields(std::string(prefix) + "Below")});
    };

    std::vector<InsertSpec> inserts;
    append_three(inserts, structure_target, "structure.model", "ctStructure",
                 structure_fields);
    append_three(inserts, sound_target, "sound.list", "ctSound", sound_fields);
    append_three(inserts, sound3d_target, "sound3D.list", "ctSound3D", sound_fields);
    append_three(inserts, station_target, "station.list", "ctStation", station_fields);
    inserts.push_back({"ct-signal-above-a", "signal.aspect", signal_target.file,
                       signal_target.hash, signal_target.first_edit_id,
                       signal_fields("ctSignalAboveA", false)});
    inserts.push_back({"ct-signal-above-b", "signal.aspect", signal_target.file,
                       signal_target.hash, signal_target.first_edit_id,
                       signal_fields("ctSignalAboveB", true)});
    inserts.push_back({"ct-signal-below", "signal.aspect", signal_target.file,
                       signal_target.hash, signal_target.second_edit_id,
                       signal_fields("ctSignalBelow", false)});
    InsertBatch batch(std::move(inserts));
    KvEditReportSnapshot dry_report{};
    check(kv_edit_dry_run_typed(handle.value, &batch.batch, &dry_report,
                                sizeof(dry_report)) != 0 && dry_report.ok &&
              dry_report.full_reparse_ok && dry_report.insert_count == 15 &&
              dry_report.non_target_changed_count == 0,
          "resource-list content insert dry-run");
    KvEditReportSnapshot apply_report{};
    check(kv_edit_apply_to_memory_typed(handle.value, &batch.batch, &apply_report,
                                        sizeof(apply_report)) != 0 && apply_report.ok &&
              apply_report.full_reparse_ok && apply_report.insert_count == 15,
          "resource-list content insert apply-to-memory");

    const auto ordered = [&](const ListTarget& target,
                             std::initializer_list<std::string_view> keys) {
        const std::string text = source_text(handle.value, target.file);
        size_t previous = 0;
        bool result = crlf_only(text);
        for (std::string_view key : keys) {
            const size_t position = text.find(key, previous);
            result = result && position != std::string::npos;
            if (position == std::string::npos) break;
            previous = position + key.size();
        }
        return result;
    };
    const std::string structure_source = source_text(handle.value, structure_target.file);
    const std::string sound_source = source_text(handle.value, sound_target.file);
    const std::string sound3d_source = source_text(handle.value, sound3d_target.file);
    const std::string station_source = source_text(handle.value, station_target.file);
    const std::string signal_source = source_text(handle.value, signal_target.file);
    check(ordered(structure_target, {"ctStructureAboveA,", "ctStructureAboveB,", "s1,",
                                     "ctStructureBelow,", "s2,"}) &&
              ordered(sound_target, {"ctSoundAboveA,", "ctSoundAboveB,", "snd1,",
                                     "ctSoundBelow,", "snd2,"}) &&
              ordered(sound3d_target, {"ctSound3DAboveA,", "ctSound3DAboveB,", "snd3a,",
                                       "ctSound3DBelow,", "snd3b,"}) &&
              ordered(station_target, {"ctStationAboveA,", "ctStationAboveB,", "sta1,",
                                       "ctStationBelow,", "sta2,"}) &&
              ordered(signal_target, {"ctSignalAboveA,", "ctSignalAboveB,", "sigA,",
                                      ",g1,g2", "ctSignalBelow,", "sigB,"}),
          "resource-list content insert keeps same-anchor order and Signal glare blocks");
    const size_t structure_above = structure_source.find("ctStructureAboveA,");
    const size_t sound_above = sound_source.find("ctSoundAboveA,");
    const size_t sound3d_above = sound3d_source.find("ctSound3DAboveA,");
    const size_t station_above = station_source.find("ctStationAboveA,");
    const size_t signal_above = signal_source.find("ctSignalAboveA,");
    const size_t signal_glare = signal_source.find("\n,g1,,,,", signal_source.find("ctSignalAboveB,"));
    check(structure_source.find("\t// keep structure comment, ignored\r\n") != std::string::npos &&
              sound_source.find("\t// keep sound comment, ignored\r\n") != std::string::npos &&
              sound3d_source.find("\t// keep sound3d comment, ignored\r\n") != std::string::npos &&
              station_source.find("\t// keep station comment, ignored\r\n") != std::string::npos &&
              signal_source.find("\t// keep signal comment, ignored\r\n") != std::string::npos &&
              structure_above != std::string::npos && csv_count_at(structure_source, structure_above) == 2 &&
              sound_above != std::string::npos && csv_count_at(sound_source, sound_above) == 3 &&
              sound3d_above != std::string::npos && csv_count_at(sound3d_source, sound3d_above) == 3 &&
              station_above != std::string::npos && csv_count_at(station_source, station_above) == 13 &&
              station_source.find(
                  "ctStationAboveA,,,,0,,0,0,0,,,0,0\r\n") !=
                  std::string::npos &&
              signal_above != std::string::npos && csv_count_at(signal_source, signal_above) == 6 &&
              signal_glare != std::string::npos && csv_count_at(signal_source, signal_glare + 1) == 6,
          "resource-list content insert normalizes Station.List numeric defaults and preserves CSV shape/comments");

    KvMapSnapshot applied{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &applied, sizeof(applied)) != 0 &&
              applied.structure_model_count == baseline.structure_model_count + 3 &&
              applied.station_list_count == baseline.station_list_count + 3 &&
              applied.signal_aspect_count == baseline.signal_aspect_count + 3 &&
              applied.sound_list_count == baseline.sound_list_count + 6,
          "resource-list content insert hydrates all five typed row families");
    check(kv_edit_reset_memory(handle.value) != 0,
          "resource-list content insert reset");
    KvMapSnapshot reset{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &reset, sizeof(reset)) != 0 &&
              reset.structure_model_count == baseline.structure_model_count &&
              reset.station_list_count == baseline.station_list_count &&
              reset.signal_aspect_count == baseline.signal_aspect_count &&
              reset.sound_list_count == baseline.sound_list_count,
          "resource-list content insert reset restores baseline rows");
    check(source_text(handle.value, structure_target.file) ==
              read_bytes(fixture.directory / "structures.csv") &&
              source_text(handle.value, signal_target.file) ==
              read_bytes(fixture.directory / "signals.csv"),
          "resource-list content insert reset leaves disk source unchanged");

    const std::string signal_b_id = signal_target.second_edit_id;
    MultiFieldUpdateBatch add_glare(
        "ct-signal-add-glare", signal_b_id, signal_target.hash,
        {{"addGlare", "1"}, {"structureKey2", "g1"}});
    KvEditReportSnapshot glare_dry{};
    check(kv_edit_dry_run_typed(handle.value, &add_glare.batch, &glare_dry,
                                sizeof(glare_dry)) != 0 && glare_dry.ok,
          "resource-list content insert validates existing Signal glare addition");
    KvEditReportSnapshot glare_apply{};
    check(kv_edit_apply_to_memory_typed(handle.value, &add_glare.batch, &glare_apply,
                                        sizeof(glare_apply)) != 0 && glare_apply.ok &&
              source_text(handle.value, signal_target.file).find("sigB,s1\r\n,g1") !=
                  std::string::npos,
          "resource-list content insert adds Signal glare with source newline");
    check(kv_edit_reset_memory(handle.value) != 0,
          "resource-list content insert glare reset");

    InsertBatch invalid_main({{
        "ct-signal-invalid-main", "signal.aspect", signal_target.file,
        signal_target.hash, signal_target.first_edit_id,
        {{"signalAspectKey", "ctSignalInvalidMain"},
         {"structureKey1", ""}, {"structureKey2", ""},
         {"structureKey3", ""}, {"structureKey4", ""},
         {"structureKey5", ""}},
    }});
    InsertBatch invalid_glare({{
        "ct-signal-invalid-glare", "signal.aspect", signal_target.file,
        signal_target.hash, signal_target.first_edit_id,
        {{"signalAspectKey", "ctSignalInvalidGlare"},
         {"structureKey1", "s1"}, {"structureKey2", ""},
         {"structureKey3", ""}, {"structureKey4", ""},
         {"structureKey5", ""}, {"addGlare", "5"},
         {"structureKey6", ""}, {"structureKey7", ""},
         {"structureKey8", ""}, {"structureKey9", ""},
         {"structureKey10", ""}},
    }});
    KvEditReportSnapshot invalid_main_report{};
    KvEditReportSnapshot invalid_glare_report{};
    const bool invalid_main_ran = kv_edit_dry_run_typed(
        handle.value, &invalid_main.batch, &invalid_main_report,
        sizeof(invalid_main_report)) != 0;
    const bool invalid_glare_ran = kv_edit_dry_run_typed(
        handle.value, &invalid_glare.batch, &invalid_glare_report,
        sizeof(invalid_glare_report)) != 0;
    check(invalid_main_ran && invalid_main_report.ok &&
              invalid_main_report.full_reparse_ok &&
              invalid_glare_ran && invalid_glare_report.ok &&
              invalid_glare_report.full_reparse_ok,
          "resource-list content insert retains empty Signal main and glare rows");
}

void include_replace_variable_dependency_blocks_contract() {
    std::filesystem::path directory = std::filesystem::temp_directory_path() /
        ("komapedit-include-replace-dependency-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    const std::filesystem::path map_path = directory / "map.txt";
    {
        std::ofstream map(map_path, std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\r\n"
            << "include 'dep.txt';\r\n"
            << "$derived=$base+1;\r\n"
            << "0;\r\n"
            << "Structure['pole'].Put('0',1,2,3,0,0,0,0,25);\r\n";
    }
    {
        std::ofstream dep(directory / "dep.txt",
                          std::ios::binary | std::ios::trunc);
        dep << "BveTs Map 2.02:utf-8\r\n"
            << "$base=4;\r\n";
    }
    {
        std::ofstream other(directory / "other.txt",
                            std::ios::binary | std::ios::trunc);
        other << "BveTs Map 2.02:utf-8\r\n"
              << "$unrelated=5;\r\n";
    }
    {
        std::ofstream structures(directory / "structures.csv",
                                 std::ios::binary | std::ios::trunc);
        structures << "BveTs Structure List 1.00:utf-8\r\n"
                   << "pole,pole.csv\r\n";
    }
    MapHandle handle(kv_load_map_ex(map_path.u8string().c_str(), 25.0,
                                    KV_LOAD_EDIT_METADATA));
    check(handle.value != nullptr, "replace dependency load");
    if (handle.value) {
        KvMapSnapshot baseline{};
        check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                  &baseline, sizeof(baseline)) != 0,
              "replace dependency baseline snapshot");
        const KvStatementRow* dep_include = nullptr;
        for (std::uint64_t i = 0; i < baseline.statement_count; ++i) {
            const KvStatementRow& statement = baseline.statements[i];
            if (map_string(baseline, statement.statement_kind) == "Include") {
                dep_include = &statement;
            }
        }
        check(dep_include != nullptr, "dependency include located");
        if (dep_include) {
            const std::string source_hash = map_string(
                baseline,
                baseline.source_files[dep_include->source.source_file_index]
                    .source_hash);
            static const std::string field_name = "includePath";
            static const std::string replacement_text = "other.txt";
            const std::string edit_id = map_string(baseline, dep_include->edit_id);
            SimpleEditBatch batch(edit_id, KV_EDIT_UPDATE, source_hash);
            batch.fields.clear();
            batch.fields.push_back(
                {utf8_view(field_name), utf8_view(replacement_text)});
            batch.changes[0].fields = KvSpan{0, 1};
            batch.batch.fields = batch.fields.data();
            batch.batch.field_count = 1;
            KvEditReportSnapshot report{};
            const bool ran = kv_edit_apply_to_memory_typed(
                handle.value, &batch.batch, &report,
                sizeof(report)) != 0;
            check(ran && !report.ok && report.non_target_changed_count != 0 &&
                      edit_report_has_error_containing(report, "Include subtree: derived"),
                  "replacing an include that feeds surviving variables is blocked");
        }
    }
    std::error_code cleanup;
    std::filesystem::remove_all(directory, cleanup);
}

// One batch that both inserts new *.Load references and edits resource-list
// rows must plan in two stages: the row editIds of a newly connected list only
// exist once the Load statements have been reparsed into the working copy.
// Also proves that a header-only Structure List can take its first logical
// row, that Apply leaves disk untouched, and that commit writes every patched
// file with its original encoding and newline style.
namespace {
void staged_dump_blocking_errors(const char* label,
                                 const KvEditReportSnapshot& report) {
    if (report.ok) return;
    for (std::uint64_t index = 0; index < report.blocking_error_count; ++index) {
        std::string_view error = arena_view(
            report.string_data, report.string_size,
            report.blocking_errors[index]);
        std::cerr << "  [" << label << "] blocking: " << error << "\n";
    }
}
} // namespace

void staged_resource_list_workflow_contract() {
    struct Fixture {
        std::filesystem::path directory;
        std::filesystem::path map_path;
        std::filesystem::path structures_path;
        std::filesystem::path stations_path;
        std::string map_bytes;
        std::string structures_bytes;
        std::string stations_bytes;

        Fixture() {
            directory = std::filesystem::temp_directory_path() /
                ("komapedit-staged-resource-list-" + std::to_string(
                    std::chrono::steady_clock::now().time_since_epoch().count()));
            std::filesystem::create_directories(directory);
            map_path = directory / "map.txt";
            structures_path = directory / "structures.csv";
            stations_path = directory / "stations.csv";
            // A distance-free header-only map: official *.Load statements do
            // not require any preceding distance statement.
            map_bytes = "BveTs Map 2.02:utf-8\r\n";
            // A header-only Structure List is a valid official starting point.
            structures_bytes = "BveTs Structure List 2.00:utf-8\r\n";
            stations_bytes =
                "BveTs Station List 2.00:utf-8\r\n"
                "sta1,Station 1,,,,,,,,,,,,\r\n";
            write_file(map_path, map_bytes);
            write_file(structures_path, structures_bytes);
            write_file(stations_path, stations_bytes);
        }

        static void write_file(const std::filesystem::path& path,
                               const std::string& bytes) {
            std::ofstream output(path, std::ios::binary | std::ios::trunc);
            output << bytes;
        }

        ~Fixture() {
            std::error_code error;
            std::filesystem::remove_all(directory, error);
        }
    } fixture;

    const auto read_bytes = [](const std::filesystem::path& path) {
        std::ifstream input(path, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(input)),
                           std::istreambuf_iterator<char>());
    };
    const auto has_normalized_station_defaults = [](
        const KvMapSnapshot& snapshot, const KvStationListRow& row,
        const std::string& station_name) {
        return map_string(snapshot, row.fields[0]) == "sta1" &&
            map_string(snapshot, row.fields[1]) == station_name &&
            map_string(snapshot, row.fields[2]).empty() &&
            map_string(snapshot, row.fields[3]).empty() &&
            map_string(snapshot, row.fields[4]) == "0" &&
            map_string(snapshot, row.fields[5]).empty() &&
            map_string(snapshot, row.fields[6]) == "0" &&
            map_string(snapshot, row.fields[7]) == "0" &&
            map_string(snapshot, row.fields[8]) == "0" &&
            map_string(snapshot, row.fields[9]).empty() &&
            map_string(snapshot, row.fields[10]).empty() &&
            map_string(snapshot, row.fields[11]) == "0" &&
            map_string(snapshot, row.fields[12]) == "0";
    };

    MapHandle handle(kv_load_map_ex(
        fixture.map_path.u8string().c_str(), 25.0, KV_LOAD_EDIT_METADATA));
    check(handle.value != nullptr, "staged workflow loads a distance-free map");
    if (!handle.value) return;

    struct BatchStorage {
        // utf8_view keeps raw pointers into these vectors, so every backing
        // string must be stable for the lifetime of the batch: reserve once,
        // never grow, and only store owned copies.
        std::vector<std::string> strings;
        std::vector<KvEditField> fields;
        std::vector<KvEditChange> changes;
        KvEditBatch batch{};

        void init() {
            strings.reserve(128);
            fields.reserve(128);
            changes.reserve(4);
        }
    };
    const auto keep_stable = [&](BatchStorage& storage,
                                 const std::string& value) {
        storage.strings.push_back(value);
        return utf8_view(storage.strings.back());
    };
    const auto add_load_insert = [&](BatchStorage& storage,
                                     const std::string& id,
                                     const char* kind,
                                     const char* relative) {
        if (storage.changes.empty()) storage.init();
        KvEditChange change{};
        change.change_id = keep_stable(storage, id);
        change.edit_id = keep_stable(storage, id);
        change.operation = KV_EDIT_INSERT;
        change.target_file_path =
            keep_stable(storage, fixture.map_path.u8string());
        const size_t field_begin = storage.fields.size();
        for (const auto& [name, value] :
             {std::pair<const char*, const char*>{"rowKind", "resourceList.load"},
              {"resourceListKind", kind},
              {"resourceListPath", relative}}) {
            storage.fields.push_back({keep_stable(storage, name),
                                      keep_stable(storage, value)});
        }
        change.fields = KvSpan{static_cast<std::uint64_t>(field_begin), 3};
        storage.changes.push_back(change);
    };

    // Stage A: two references on a distance-free blank map. Applying them to
    // memory must expose the station rows and the (still empty) structure list
    // exactly like the GUI preview does.
    {
        BatchStorage refs;
        add_load_insert(refs, "stage-a-structure-ref", "structure", "structures.csv");
        add_load_insert(refs, "stage-a-station-ref", "station", "stations.csv");
        refs.batch = {refs.changes.data(),
                      static_cast<std::uint64_t>(refs.changes.size()),
                      refs.fields.data(),
                      static_cast<std::uint64_t>(refs.fields.size())};
        KvEditReportSnapshot dry_report{};
        const bool dry_ok = kv_edit_dry_run_typed(
            handle.value, &refs.batch, &dry_report, sizeof(dry_report)) != 0;
        staged_dump_blocking_errors("stage-a-dry", dry_report);
        check(dry_ok && dry_report.ok && dry_report.full_reparse_ok &&
                  dry_report.insert_count == 2,
              "staged workflow dry run adds two references without distances");
        KvEditReportSnapshot apply_report{};
        const bool apply_ok = kv_edit_apply_to_memory_typed(
            handle.value, &refs.batch, &apply_report, sizeof(apply_report)) != 0;
        staged_dump_blocking_errors("stage-a-apply", apply_report);
        check(apply_ok && apply_report.ok && apply_report.full_reparse_ok &&
                  apply_report.insert_count == 2,
              "staged workflow applies reference batch to memory");
    }

    KvMapSnapshot connected{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION, &connected,
                              sizeof(connected)) != 0,
          "staged workflow connected snapshot");
    check(connected.station_list_count == 1 && connected.structure_model_count == 0,
          "staged workflow exposes existing rows after the memory apply");
    if (connected.station_list_count != 1) return;
    const std::string station_edit_id =
        map_string(connected, connected.station_list[0].metadata.edit_id);
    check(!station_edit_id.empty(), "staged workflow station editId present");
    std::string structures_hash;
    std::string stations_hash;
    for (std::uint64_t index = 0; index < connected.source_file_count; ++index) {
        const KvSourceFileRow& file = connected.source_files[index];
        const std::string path = map_string(connected, file.file_path);
        if (path == fixture.structures_path.u8string()) {
            structures_hash = map_string(connected, file.source_hash);
        } else if (path == fixture.stations_path.u8string()) {
            stations_hash = map_string(connected, file.source_hash);
        }
    }
    check(!structures_hash.empty() && !stations_hash.empty(),
          "staged workflow collected disk baseline hashes");
    if (structures_hash.empty() || stations_hash.empty()) return;

    check(kv_edit_reset_memory(handle.value) != 0,
          "staged workflow reset restores disk baseline");
    KvMapSnapshot reset_snapshot{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &reset_snapshot, sizeof(reset_snapshot)) != 0 &&
              reset_snapshot.resource_list_load_count == 0 &&
              reset_snapshot.station_list_count == 0,
          "staged workflow reset drops unsaved references");

    // Stage B: one ledger batch that mixes new Load references with list-row
    // work. The station update intentionally precedes the inserts in the batch
    // so planning cannot rely on array order: only the staged replay finds the
    // row editIds. All strings live in one stable backing vector because
    // utf8_view keeps raw pointers.
    BatchStorage staged;
    staged.init();
    const auto keep = [&](const std::string& value) {
        return keep_stable(staged, value);
    };
    const auto add_field = [&](const char* name, const char* value) {
        staged.fields.push_back({keep(name), keep(value)});
    };
    staged.changes.resize(5);
    // 0: update an existing station row loaded by a reference in this batch.
    {
        KvEditChange& change = staged.changes[0];
        change.change_id = keep("stage-b-station-update");
        change.edit_id = keep(station_edit_id);
        change.operation = KV_EDIT_UPDATE;
        change.expected_source_hash = keep(stations_hash);
        const size_t field_begin = staged.fields.size();
        add_field("stationName", "Updated Name");
        change.fields = KvSpan{static_cast<std::uint64_t>(field_begin), 1};
    }
    // 1: first logical row of a header-only Structure List.
    {
        KvEditChange& change = staged.changes[1];
        change.change_id = keep("stage-b-structure-first-row");
        change.edit_id = keep("stage-b-structure-first-row");
        change.operation = KV_EDIT_INSERT;
        change.target_file_path = keep(fixture.structures_path.u8string());
        change.expected_source_hash = keep(structures_hash);
        const size_t field_begin = staged.fields.size();
        add_field("rowKind", "structure.model");
        add_field("structureKey", "stNew");
        add_field("filePath", "stNew.x");
        change.fields = KvSpan{static_cast<std::uint64_t>(field_begin), 3};
    }
    // 2 + 3: the two new Load references themselves.
    {
        KvEditChange& first = staged.changes[2];
        first.change_id = keep("stage-b-structure-ref");
        first.edit_id = keep("stage-b-structure-ref");
        first.operation = KV_EDIT_INSERT;
        first.target_file_path = keep(fixture.map_path.u8string());
        size_t field_begin = staged.fields.size();
        add_field("rowKind", "resourceList.load");
        add_field("resourceListKind", "structure");
        add_field("resourceListPath", "structures.csv");
        first.fields = KvSpan{static_cast<std::uint64_t>(field_begin), 3};
        KvEditChange& second = staged.changes[3];
        second.change_id = keep("stage-b-station-ref");
        second.edit_id = keep("stage-b-station-ref");
        second.operation = KV_EDIT_INSERT;
        second.target_file_path = keep(fixture.map_path.u8string());
        field_begin = staged.fields.size();
        add_field("rowKind", "resourceList.load");
        add_field("resourceListKind", "station");
        add_field("resourceListPath", "stations.csv");
        second.fields = KvSpan{static_cast<std::uint64_t>(field_begin), 3};
    }
    {
        auto& marker = staged.changes[4];
        marker.change_id = marker.edit_id = keep("stage-b-map-insert");
        marker.operation = KV_EDIT_INSERT;
        marker.target_file_path = keep(fixture.map_path.u8string());
        marker.fields = KvSpan{static_cast<std::uint64_t>(staged.fields.size()), 3};
        add_field("rowKind", "drawDistance.change");
        add_field("distance", "100");
        add_field("value", "500");
    }
    KvEditBatch staged_batch{staged.changes.data(),
                             static_cast<std::uint64_t>(staged.changes.size()),
                             staged.fields.data(),
                             static_cast<std::uint64_t>(staged.fields.size())};

    KvEditReportSnapshot staged_dry{};
    const bool staged_dry_ok = kv_edit_dry_run_typed(
        handle.value, &staged_batch, &staged_dry, sizeof(staged_dry)) != 0;
    staged_dump_blocking_errors("stage-b-dry", staged_dry);
    check(staged_dry_ok && staged_dry.ok && staged_dry.full_reparse_ok &&
              staged_dry.insert_count == 4 && staged_dry.update_count == 1 &&
              staged_dry.changed_file_count == 3 &&
              staged_dry.non_target_changed_count == 0,
          "staged workflow plans mixed Load-and-row batch in one dry run");

    KvEditReportSnapshot staged_apply{};
    check(kv_edit_apply_to_memory_typed(handle.value, &staged_batch,
                                        &staged_apply,
                                        sizeof(staged_apply)) != 0 &&
              staged_apply.ok && staged_apply.full_reparse_ok &&
              staged_apply.insert_count == 4 && staged_apply.update_count == 1,
          "staged workflow applies mixed Load-and-row batch to memory");

    KvMapSnapshot applied{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION, &applied,
                              sizeof(applied)) != 0,
          "staged workflow applied snapshot");
    bool applied_state_matches =
        applied.structure_model_count == 1 &&
        applied.station_list_count == 1 &&
        applied.resource_list_load_count == 2;
    if (applied.structure_model_count == 1) {
        applied_state_matches = applied_state_matches &&
            map_string(applied, applied.structure_models[0].file_path) == "stNew.x";
    }
    if (applied.station_list_count == 1) {
        const KvStationListRow& row = applied.station_list[0];
        applied_state_matches = applied_state_matches &&
            has_normalized_station_defaults(applied, row, "Updated Name") &&
            map_string(applied, row.metadata.edit_id) == station_edit_id;
    }
    check(applied_state_matches,
          "staged workflow proves target rows and stable editIds after apply");

    // Apply must stay in memory: every touched file keeps its exact bytes.
    check(read_bytes(fixture.map_path) == fixture.map_bytes &&
              read_bytes(fixture.structures_path) == fixture.structures_bytes &&
              read_bytes(fixture.stations_path) == fixture.stations_bytes,
          "staged workflow apply leaves all disk files untouched");

    KvEditReportSnapshot commit_report{};
    check(kv_edit_commit_typed(handle.value, &commit_report,
                               sizeof(commit_report)) != 0 &&
              commit_report.ok,
          "staged workflow commits the merged multi-file patch");
    const std::string committed_map = read_bytes(fixture.map_path);
    const std::string committed_structures = read_bytes(fixture.structures_path);
    const std::string committed_stations = read_bytes(fixture.stations_path);
    check(committed_map.find(
              std::string("BveTs Map 2.02:utf-8\r\n") +
              "Structure.Load('structures.csv');\r\n" +
              "Station.Load('stations.csv');\r\n") == 0 &&
              committed_map.find("DrawDistance.Change(500);") != std::string::npos,
          "staged workflow commits both references in source order");
    check(committed_structures ==
              std::string("BveTs Structure List 2.00:utf-8\r\nstNew,stNew.x\r\n"),
          "staged workflow appends the first structure row with fixed columns");
    check(committed_stations ==
              std::string("BveTs Station List 2.00:utf-8\r\n"
                          "sta1,Updated Name,,,0,,0,0,0,,,0,0,\r\n"),
          "staged workflow normalizes blank Station.List numeric fields and preserves trailing columns on save");

    MapHandle reloaded(kv_load_map_ex(fixture.map_path.u8string().c_str(), 25.0,
                                      KV_LOAD_EDIT_METADATA));
    KvMapSnapshot reloaded_snapshot{};
    bool reload_matches = reloaded.value != nullptr &&
        kv_get_map_snapshot(reloaded.value, KV_MAP_SNAPSHOT_VERSION,
                            &reloaded_snapshot, sizeof(reloaded_snapshot)) != 0 &&
        reloaded_snapshot.structure_model_count == 1 &&
        reloaded_snapshot.draw_distance_count == 1 &&
        reloaded_snapshot.draw_distances[0].distance == 100 &&
        reloaded_snapshot.draw_distances[0].value == 500 &&
        reloaded_snapshot.station_list_count == 1 &&
        reloaded_snapshot.resource_list_load_count == 2;
    if (reload_matches) {
        reload_matches =
            map_string(reloaded_snapshot,
                       reloaded_snapshot.structure_models[0].file_path) == "stNew.x" &&
            has_normalized_station_defaults(
                reloaded_snapshot, reloaded_snapshot.station_list[0],
                "Updated Name");
    }
    check(reload_matches, "staged workflow reloads the committed state");
}

void legacy_fog_edit_contract() {
    TempFixture fixture;
    const auto include_path = fixture.directory / "fog.inc";
    const std::string root_path = fixture.path_utf8();
    const std::string child_path = include_path.u8string();
    const std::string root_before = std::string("\xEF\xBB\xBF") +
        "BveTs Map 2.02:utf-8\r\n$begin=-50.5;$color=180;\r\n0;\r\n"
        "Legacy.Fog($begin,600,$color,128,255); # keep expression\r\n"
        "Legacy.Fog(10,700,100,100,100); # same distance\r\n"
        "25;\r\n50;\r\ninclude 'fog.inc';\r\n75;\r\n"
        "Fog.Set(0.01,0.1,0.2,0.3);\r\n100;\r\n";
    const std::string child_before =
        "BveTs Map 2.02:shift_jis\r\n# \x93\xfa\x96\x7b\x8c\xea\r\n"
        "0;\r\nLegacy.Fog(0,0,128,128,128);\r\n100;\r\n"
        "Legacy.Fog(600,-20,300,-1,64.5);\r\n";
    const auto write = [](const std::filesystem::path& path, const std::string& bytes) {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output << bytes;
    };
    const auto read = [](const std::filesystem::path& path) {
        std::ifstream input(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input), {});
    };
    write(fixture.map_path, root_before);
    write(include_path, child_before);
    MapHandle handle(kv_load_map_ex(root_path.c_str(), 25.0,
                                   KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    check(handle.value != nullptr, "Legacy Fog edit fixture loads");
    if (!handle.value) return;
    const auto snapshot = [&]() {
        KvMapSnapshot result{};
        check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                  &result, sizeof(result)) != 0, "Legacy Fog snapshot");
        return result;
    };
    const auto source = [&](const std::string& path) {
        const char* text = kv_get_source_text(handle.value, path.c_str());
        std::string result = text ? text : "";
        kv_free_string(text);
        return result;
    };
    KvMapSnapshot baseline = snapshot();
    check(baseline.legacy_fog_count == 4 && baseline.fog_count == 1,
          "Legacy Fog compatibility and ordinary fog coexist");
    if (baseline.legacy_fog_count != 4 || baseline.fog_count != 1) return;
    std::array<std::string, 4> ids;
    std::array<std::string, 4> hashes;
    for (size_t i = 0; i < ids.size(); ++i) {
        const auto& row = baseline.legacy_fogs[i];
        ids[i] = map_string(baseline, row.metadata.edit_id);
        hashes[i] = map_string(baseline,
            baseline.source_files[row.metadata.source_file_index].source_hash);
        KvEditTargetSnapshot target{};
        check(kv_get_edit_target_typed(handle.value, utf8_view(ids[i]), &target, sizeof(target)) != 0,
              "every existing Legacy Fog exposes an edit target");
    }
    check(ids[0] != ids[1], "same-distance Legacy Fog rows have distinct ids");
    const std::string original_preview = source(root_path);
    const auto find = [&](const KvMapSnapshot& view, const std::string& id) -> const KvLegacyFogRow* {
        for (uint64_t i = 0; i < view.legacy_fog_count; ++i) {
            if (map_string(view, view.legacy_fogs[i].metadata.edit_id) == id) return &view.legacy_fogs[i];
        }
        return nullptr;
    };
    const auto apply = [&](const KvEditBatch& batch) {
        KvEditReportSnapshot report{};
        const bool ok = kv_edit_apply_to_memory_typed(handle.value, &batch, &report, sizeof(report)) != 0 &&
            report.ok && report.full_reparse_ok && report.non_target_changed_count == 0;
        check(ok, "Legacy Fog memory Apply and full semantic proof");
        return ok;
    };
    const auto reject = [&](const KvEditBatch& batch) {
        const std::string before = source(root_path);
        KvEditReportSnapshot report{};
        const bool ok = kv_edit_apply_to_memory_typed(handle.value, &batch, &report, sizeof(report)) != 0;
        check(!ok || !report.ok, "invalid Legacy Fog edit is rejected");
        check(source(root_path) == before && read(fixture.map_path) == root_before &&
                  read(include_path) == child_before,
              "rejected Legacy Fog edit preserves memory and disk");
    };
    for (const char* value : {"", "abc", "nan", "inf", "1e999"}) {
        UpdateBatch invalid(ids[0], hashes[0], value, "start");
        reject(invalid.batch);
    }
    UpdateBatch unknown(ids[0], hashes[0], "1", "density");
    reject(unknown.batch);
    UpdateBatch stale(ids[0], "stale-disk-hash", "1", "red");
    reject(stale.batch);
    const std::vector<std::pair<std::string, std::string>> insert_fields{
        {"rowKind", "legacyFog.change"}, {"distance", "50"}, {"start", "0"},
        {"end", "600"}, {"red", "128"}, {"green", "128"}, {"blue", "128"}};
    for (int variant = 0; variant < 4; ++variant) {
        auto fields = insert_fields;
        if (variant == 0) fields.pop_back();
        if (variant == 1) fields.back().second = "Infinity";
        if (variant == 2) fields.emplace_back("density", "1");
        SimpleInsertBatch invalid(root_path, "invalid-legacy-fog", std::move(fields));
        const std::string stale_hash = "stale-disk-hash";
        if (variant == 3) invalid.change.expected_source_hash = utf8_view(stale_hash);
        reject(invalid.batch);
    }
    UpdateBatch first(ids[0], hashes[0], "-60.25", "start");
    KvEditReportSnapshot dry_run{};
    check(kv_edit_dry_run_typed(handle.value, &first.batch, &dry_run, sizeof(dry_run)) != 0 &&
              dry_run.ok && dry_run.full_reparse_ok && source(root_path) == original_preview,
          "Legacy Fog dry run validates without changing the working copy");
    if (!apply(first.batch)) return;
    check(source(root_path).find("Legacy.Fog(-60.25,600,$color,128,255);") != std::string::npos,
          "Legacy Fog update preserves untouched argument expressions");
    UpdateBatch second(ids[0], hashes[0], "300.5", "green");
    if (!apply(second.batch)) return;
    KvEditTargetSnapshot repeated{};
    check(kv_get_edit_target_typed(handle.value, utf8_view(ids[0]), &repeated, sizeof(repeated)) != 0 &&
              arena_view(repeated.string_data, repeated.string_size, repeated.expected_source_hash) == hashes[0] &&
              arena_view(repeated.string_data, repeated.string_size, repeated.source_hash) != hashes[0],
          "repeated Legacy Fog Apply keeps disk baseline separate from working hash");
    MultiFieldUpdateBatch move("move-legacy-fog", ids[0], hashes[0],
        {{"distance", "25"}, {"end", "-80"}, {"red", "-4"}, {"blue", "500"}});
    if (!apply(move.batch)) return;
    KvMapSnapshot moved = snapshot();
    const auto* moved_row = find(moved, ids[0]);
    const auto* neighbor = find(moved, ids[1]);
    check(moved_row && moved_row->distance == 25 && moved_row->start == -60.25 &&
              moved_row->end == -80 && moved_row->red == -4 && moved_row->green == 300.5 &&
              moved_row->blue == 500 && neighbor && neighbor->distance == 0 && neighbor->start == 10,
          "Legacy Fog distance move and compatibility values preserve the same-distance neighbor");
    UpdateBatch child(ids[2], hashes[2], "-20", "start");
    if (!apply(child.batch)) return;
    check(source(child_path).find("Legacy.Fog(-20,0,128,128,128);") != std::string::npos &&
              read(fixture.map_path) == root_before && read(include_path) == child_before,
          "Legacy Fog Include update stays in its physical source and does not save");
    check(kv_edit_reset_memory(handle.value) != 0 && source(root_path) == original_preview,
          "Legacy Fog Reset restores baseline source");

    const auto remove = [&](const std::string& id, const std::string& hash) {
        KvEditChange change{};
        const std::string change_id = "delete-legacy-fog";
        change.change_id = utf8_view(change_id);
        change.edit_id = utf8_view(id);
        change.expected_source_hash = utf8_view(hash);
        change.operation = KV_EDIT_DELETE;
        KvEditBatch batch{&change, 1, nullptr, 0};
        return apply(batch);
    };
    SimpleInsertBatch insert(root_path, "insert-legacy-fog", insert_fields);
    if (!apply(insert.batch)) return;
    KvMapSnapshot inserted = snapshot();
    check(inserted.legacy_fog_count == 5 && find(inserted, insert.change_id),
          "Legacy Fog insertion exposes its stable edit identity");
    UpdateBatch inserted_update(insert.change_id, hashes[0], "900", "end");
    if (!apply(inserted_update.batch)) return;
    if (!remove(insert.change_id, hashes[0])) return;
    check(snapshot().legacy_fog_count == 4, "new Legacy Fog can be edited and deleted before Save");
    check(kv_edit_reset_memory(handle.value) != 0, "Legacy Fog insertion Reset");

    UpdateBatch save_root(ids[0], hashes[0], "500", "end");
    if (!apply(save_root.batch) || !apply(child.batch) || !apply(insert.batch) ||
        !remove(ids[1], hashes[1])) return;
    KvEditReportSnapshot committed{};
    check(kv_edit_commit_typed(handle.value, &committed, sizeof(committed)) != 0 &&
              committed.ok && committed.full_reparse_ok && committed.non_target_changed_count == 0,
          "Legacy Fog Save validates and writes the working copy");
    KvMapSnapshot saved = snapshot();
    check(saved.legacy_fog_count == 4 && find(saved, ids[0]) && find(saved, ids[2]) &&
              find(saved, insert.change_id) && !find(saved, ids[1]),
          "Legacy Fog Save preserves surviving session ids and removes only the deleted row");
    const std::string root_after = read(fixture.map_path);
    check(root_after.substr(0, 3) == root_before.substr(0, 3) &&
              root_after.find("Legacy.Fog($begin,500,$color,128,255); # keep expression\r\n") != std::string::npos &&
              root_after.find("# same distance") != std::string::npos &&
              root_after.find("Legacy.Fog(0,600,128,128,128);") != std::string::npos &&
              root_after.find("Fog.Set(0.01,0.1,0.2,0.3);") != std::string::npos,
          "Legacy Fog Save preserves BOM, comments, expressions and ordinary Fog syntax");
    check(std::count(root_after.begin(), root_after.end(), '\r') ==
              std::count(root_after.begin(), root_after.end(), '\n'),
          "Legacy Fog Save preserves CRLF");
    std::string expected_child = child_before;
    expected_child.replace(expected_child.find("Legacy.Fog(0,0,"), 15, "Legacy.Fog(-20,0,");
    check(read(include_path) == expected_child, "Legacy Fog Save preserves Shift-JIS bytes exactly");
    MapHandle reloaded(kv_load_map_ex(root_path.c_str(), 25.0,
                                     KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    KvMapSnapshot view{};
    check(reloaded.value && kv_get_map_snapshot(reloaded.value, KV_MAP_SNAPSHOT_VERSION,
          &view, sizeof(view)) != 0 && view.legacy_fog_count == 4 && view.fog_count == 1,
          "Legacy Fog saved map reloads");
    bool root_value = false, child_value = false, new_value = false;
    for (uint64_t i = 0; i < view.legacy_fog_count; ++i) {
        const auto& row = view.legacy_fogs[i];
        root_value |= row.start == -50.5 && row.end == 500 && row.red == 180;
        child_value |= row.start == -20 && row.end == 0;
        new_value |= row.distance == 50 && row.end == 600 && row.red == 128;
    }
    check(root_value && child_value && new_value, "Legacy Fog Save/reload retains edited and inserted values");
}

void legacy_fog_non_target_contract() {
    TempFixture fixture;
    auto write = [](const std::filesystem::path& path, const std::string& text) {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << text;
    };
    // Restoring the final binding must not hide an already evaluated fog change.
    for (size_t parameter = 0; parameter < 5; ++parameter) {
        std::array<std::string, 5> arguments{{"50", "600", "128", "128", "128"}};
        arguments[parameter] = "$fog";
        std::string fog = "Legacy.Fog(";
        for (size_t i = 0; i < arguments.size(); ++i) {
            if (i != 0) fog += ',';
            fog += arguments[i];
        }
        fog += ");\n";
        write(fixture.map_path, "BveTs Map 2.02:utf-8\n0;Include('old.txt');\n" +
              fog + "$fog=0;\n");
        write(fixture.directory / "old.txt", "BveTs Map 2.02:utf-8\n$fog=50;\n");
        write(fixture.directory / "new.txt", "BveTs Map 2.02:utf-8\n$fog=100;\n");
        MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0,
                                        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
        KvMapSnapshot baseline{};
        check(handle.value && kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
              &baseline, sizeof(baseline)), "legacy fog baseline loads");
        check(baseline.legacy_fog_count == 1, "legacy fog baseline row exists");
        if (!handle.value || baseline.legacy_fog_count != 1) continue;
        std::string include_id;
        std::string source_hash;
        for (uint64_t i = 0; i < baseline.statement_count; ++i) {
            const auto& statement = baseline.statements[i];
            if (map_string(baseline, statement.statement_kind) != "Include") continue;
            include_id = map_string(baseline, statement.edit_id);
            source_hash = map_string(baseline,
                baseline.source_files[statement.source.source_file_index].source_hash);
        }
        UpdateBatch update(include_id, source_hash, "new.txt", "includePath");
        KvEditReportSnapshot report{};
        const bool applied = kv_edit_apply_to_memory_typed(handle.value, &update.batch,
                                                          &report, sizeof(report)) != 0;
        check(!applied || !report.ok, "include replacement rejects non-target legacy fog change");
        check(report.non_target_changed_count != 0,
              "legacy fog rejection identifies changed non-target semantics");
    }

    // Fog rows inside the explicitly replaced/deleted Include remain legal targets.
    write(fixture.map_path, "BveTs Map 2.02:utf-8\n0;Include('old.txt');\n");
    write(fixture.directory / "old.txt", "BveTs Map 2.02:utf-8\nLegacy.Fog(50,600,128,128,128);\n");
    write(fixture.directory / "new.txt", "BveTs Map 2.02:utf-8\nLegacy.Fog(100,600,128,128,128);\n");
    MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0,
                                    KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    KvMapSnapshot baseline{};
    check(handle.value && kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
          &baseline, sizeof(baseline)), "legacy fog subtree loads");
    if (!handle.value) return;
    std::string include_id;
    std::string source_hash;
    for (uint64_t i = 0; i < baseline.statement_count; ++i) {
        const auto& statement = baseline.statements[i];
        if (map_string(baseline, statement.statement_kind) != "Include") continue;
        include_id = map_string(baseline, statement.edit_id);
        source_hash = map_string(baseline,
            baseline.source_files[statement.source.source_file_index].source_hash);
    }
    UpdateBatch update(include_id, source_hash, "new.txt", "includePath");
    KvEditReportSnapshot report{};
    check(kv_edit_apply_to_memory_typed(handle.value, &update.batch, &report, sizeof(report)) &&
          report.ok && report.full_reparse_ok, "include replacement allows its own legacy fog changes");
    KvMapSnapshot replaced{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION, &replaced, sizeof(replaced)) &&
          replaced.legacy_fog_count == 1 && nearly_equal(replaced.legacy_fogs[0].start, 100),
          "included legacy fog replacement takes effect");
    check(kv_edit_reset_memory(handle.value) != 0, "legacy fog replacement resets");
    SimpleEditBatch deletion(include_id, KV_EDIT_DELETE, source_hash);
    report = {};
    check(kv_edit_apply_to_memory_typed(handle.value, &deletion.batch, &report, sizeof(report)) &&
          report.ok && report.full_reparse_ok, "include deletion allows removing its legacy fog");
    KvMapSnapshot deleted{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION, &deleted, sizeof(deleted)) &&
          deleted.legacy_fog_count == 0, "include deletion removes its legacy fog row");
    SimpleInsertBatch insertion(fixture.path_utf8(), "fog-include-insertion",
                               {{"rowKind", "include"}, {"includePath", "new.txt"}});
    report = {};
    check(kv_edit_apply_to_memory_typed(handle.value, &insertion.batch, &report, sizeof(report)) &&
          report.ok && report.full_reparse_ok, "include insertion allows its own legacy fog");
    KvMapSnapshot inserted{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION, &inserted, sizeof(inserted)) &&
          inserted.legacy_fog_count == 1 && nearly_equal(inserted.legacy_fogs[0].start, 100),
          "include insertion adds its legacy fog row");
}

void other_track_key_argument_layout_contract() {
    for (const std::string key : {"'a(b'", "'a)b]'", "abs(-1)", "'a]('"}) {
        for (bool rename : {false, true}) {
            TempFixture fixture;
            {
                std::ofstream map(fixture.map_path, std::ios::binary | std::ios::trunc);
                map << "BveTs Map 2.02:utf-8\n$keep=4;\n0;Track[ " << key
                    << " ].X.Interpolate( 2, $keep ); # keep (comment)\n";
            }
            MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0,
                                            KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
            KvMapSnapshot baseline{};
            check(handle.value && kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                  &baseline, sizeof(baseline)), "parenthesized track key loads");
            check(baseline.other_track_change_count == 1, "parenthesized track key row exists");
            if (!handle.value || baseline.other_track_change_count != 1) continue;
            const auto& row = baseline.other_track_changes[0];
            std::vector<std::pair<std::string, std::string>> fields{{"parameter0", "3"}};
            if (rename) fields.emplace_back("trackKey", "renamed(x]");
            MultiFieldUpdateBatch update("layout", map_string(baseline, row.metadata.edit_id),
                map_string(baseline, baseline.source_files[row.metadata.source_file_index].source_hash),
                std::move(fields));
            KvEditReportSnapshot report{};
            check(kv_edit_apply_to_memory_typed(handle.value, &update.batch, &report, sizeof(report)) &&
                  report.ok && report.full_reparse_ok, "track parameter update respects key delimiters");
            const char* source = kv_get_source_text(handle.value, fixture.path_utf8().c_str());
            const std::string expected = "Track[ " + (rename ? "'renamed(x]'" : key) +
                " ].X.Interpolate( 3, $keep ); # keep (comment)";
            check(source && std::string(source).find(expected) != std::string::npos,
                  "track key and untouched argument/comment layout are preserved");
            if (source) kv_free_string(source);
        }
    }
}

void signal_list_column_snapshot_contract() {
    TempFixture fixture;
    const auto signal_path = fixture.directory / "signals.csv";
    {
        std::ofstream out(signal_path, std::ios::binary | std::ios::trunc);
        out << "BveTs Signal Aspects List 2.00:utf-8\n"
            << "aspectA,main1,,\n"
            << "\t// comment-only compatibility row\n"
            << "# official comment row\n\n"
            << ",\n"
            << "aspectB,,";
    }
    MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
    KvMapSnapshot snapshot{};
    check(handle.value && kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION, &snapshot, sizeof(snapshot)) != 0,
          "Signal column preview snapshot loads without edit metadata");
    const auto* main = find_signal_aspect_key(snapshot, "aspectA");
    const auto* blank = find_signal_aspect_key(snapshot, "aspectB");
    check(snapshot.signal_aspect_count == 2 && main && main->metadata.reserved == 3 &&
              main->structure_keys.count == 4 && blank && blank->metadata.reserved == 2 &&
              blank->structure_keys.count == 2,
          "Signal preview retains main/glare empty CSV widths and final row without newline");
    if (main && main->structure_keys.count == 4 && snapshot.string_refs) {
        check(map_string(snapshot, snapshot.string_refs[main->structure_keys.offset]) == "main1" &&
                  map_string(snapshot, snapshot.string_refs[main->structure_keys.offset + 1]).empty() &&
                  map_string(snapshot, snapshot.string_refs[main->structure_keys.offset + 2]).empty() &&
                  map_string(snapshot, snapshot.string_refs[main->structure_keys.offset + 3]).empty(),
              "Signal preview separates actual empty CSV cells from absent cells");
    }
}

void resource_list_comment_contract() {
    TempFixture fixture;
    const std::array<const char*, 5> files = {
        "stations.csv", "structures.csv", "signals.csv", "sounds.csv", "sounds3d.csv"};
    const std::array<std::string, 5> headers = {
        "BveTs Station List 2.00\r\n",
        "\xEF\xBB\xBF" "BveTs Structure List 2.00:utf-8\r\n",
        "BveTs Signal Aspects List 2.00\r\n",
        "BveTs Sound List 2.00:shift_jis\n",
        "BveTs Sound List 2.00\r\n"};
    const std::string station = u8"STA , \"車站, A\"  \t // retain  ";
    const std::string structure = "pole , pole.x ,unknown  # ordinary";
    const std::string other_structures =
        "quoted,\"file#--kme--comment:\"\"inside\"\"\"\r\n"
        "invalid,invalid.x #--kme--comment:\"invalid\\q\"\r\n";
    const std::string first_glare = "  ,pole,, #--kme--comment:\"first\"\r\n"
                                    "#--kme--comment:\"standalone\"\r\n";
    const std::array<std::string, 5> original = {
        headers[0] + station + "\r\n",
        headers[1] + structure + " #--kme--comment:\"old\" #--kme--comment:\"effective\"\t\r\n" +
            other_structures,
        headers[2] + "aspect,pole,, #--kme--comment:\"main\"\r\n" + first_glare +
            "  ,pole,, # note #--kme--comment:\"second\"",
        headers[3] + "tone,tone.wav # plain #--kme--comment:\"\x93\xFA\x96\x7B\"\n",
        headers[4] + "ambient,ambient.wav #--kme--comment:\"\"\t\r\n"};
    for (size_t i = 0; i < files.size(); ++i) {
        std::ofstream(fixture.directory / files[i], std::ios::binary) << original[i];
    }
    std::ofstream(fixture.map_path, std::ios::binary)
        << "BveTs Map 2.02\nStation.Load('stations.csv');\n"
           "Structure.Load('structures.csv');\nSignal.Load('signals.csv');\n"
           "Sound.Load('sounds.csv');\nSound3D.Load('sounds3d.csv');\n0;\n100;\n";
    const auto read_disk = [&](size_t i) {
        std::ifstream input(fixture.directory / files[i], std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    };
    const std::string annotation = u8"中文 #, \"quote\" \\path";
    using Comments = std::array<std::string, 7>;
    const auto valid_rows = [](const KvMapSnapshot& snapshot) {
        return snapshot.station_list_count == 1 && snapshot.structure_model_count == 3 &&
            snapshot.signal_aspect_count == 1 && snapshot.signal_aspects[0].glare_comments.count == 2 &&
            snapshot.sound_list_count == 2 && !snapshot.sound_list[0].is_3d && snapshot.sound_list[1].is_3d;
    };
    const auto comments_match = [&](const KvMapSnapshot& snapshot, const Comments& expected) {
        if (!valid_rows(snapshot)) return false;
        const auto& signal = snapshot.signal_aspects[0];
        return map_string(snapshot, snapshot.station_list[0].comment) == expected[0] &&
            map_string(snapshot, snapshot.structure_models[0].comment) == expected[1] &&
            map_string(snapshot, snapshot.structure_models[1].comment).empty() &&
            map_string(snapshot, snapshot.structure_models[2].comment).empty() &&
            map_string(snapshot, signal.comment) == expected[2] &&
            map_string(snapshot, snapshot.string_refs[signal.glare_comments.offset]) == expected[3] &&
            map_string(snapshot, snapshot.string_refs[signal.glare_comments.offset + 1]) == expected[4] &&
            map_string(snapshot, snapshot.sound_list[0].comment) == expected[5] &&
            map_string(snapshot, snapshot.sound_list[1].comment) == expected[6];
    };
    const auto get_snapshot = [](void* handle, KvMapSnapshot& snapshot) {
        return handle && kv_get_map_snapshot(handle, KV_MAP_SNAPSHOT_VERSION, &snapshot, sizeof(snapshot));
    };
    const Comments baseline_comments{"", "effective", "main", "first", "second", u8"日本", ""};
    {
        MapHandle preview(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
        KvMapSnapshot snapshot{};
        check(get_snapshot(preview.value, snapshot) && comments_match(snapshot, baseline_comments),
              "resource comments publish in preview with physical Signal ownership");
    }

    MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0, KV_LOAD_EDIT_METADATA));
    KvMapSnapshot snapshot{};
    const bool ready = get_snapshot(handle.value, snapshot) && comments_match(snapshot, baseline_comments);
    check(ready, "resource comments publish with edit metadata");
    if (!ready) return;
    const std::array<KvRowMetadata, 5> rows = {
        snapshot.station_list[0].metadata, snapshot.structure_models[0].metadata,
        snapshot.signal_aspects[0].metadata, snapshot.sound_list[0].metadata, snapshot.sound_list[1].metadata};
    std::array<std::string, 5> ids;
    std::array<std::string, 5> hashes;
    for (size_t i = 0; i < rows.size(); ++i) {
        ids[i] = map_string(snapshot, rows[i].edit_id);
        hashes[i] = map_string(snapshot, snapshot.source_files[rows[i].source_file_index].source_hash);
    }
    using Fields = std::vector<std::pair<std::string, std::string>>;
    const auto apply = [&](size_t i, Fields fields) {
        MultiFieldUpdateBatch update("comment-edit", ids[i], hashes[i], std::move(fields));
        KvEditReportSnapshot report{};
        return kv_edit_apply_to_memory_typed(handle.value, &update.batch, &report, sizeof(report)) &&
            report.ok && report.full_reparse_ok && report.non_target_changed_count == 0;
    };
    check(!apply(0, {{"comment", "line\nbreak"}}) &&
          !apply(2, {{"glareComment3", "missing"}}) &&
          !apply(3, {{"comment", u8"\U0001F600"}}),
          "invalid comment text, source row, and encoding are rejected");
    check(apply(0, {{"comment", annotation}}) && apply(1, {{"comment", ""}}) &&
          apply(2, {{"comment", annotation}, {"glareComment2", ""}}) &&
          apply(3, {{"comment", "sound updated"}}) && apply(4, {{"comment", annotation}}),
          "all five resource list comment updates pass semantic reparse");
    const Comments updated{annotation, "", annotation, "first", "", "sound updated", annotation};
    check(get_snapshot(handle.value, snapshot) && comments_match(snapshot, updated),
          "resource comment working copy reflects only the targets");
    for (size_t i = 0; i < files.size(); ++i) {
        check(read_disk(i) == original[i], "comment Apply preserves resource list disk bytes");
    }
    KvEditReportSnapshot report{};
    check(kv_edit_commit_typed(handle.value, &report, sizeof(report)) && report.ok,
          "resource comment Save");
    const std::string escaped = u8R"(#--kme--comment:"中文 #, \"quote\" \\path")";
    const std::array<std::string, 5> expected = {
        headers[0] + station + " " + escaped + "\r\n",
        headers[1] + structure + "\t\r\n" + other_structures,
        headers[2] + "aspect,pole,, " + escaped + "\r\n" + first_glare + "  ,pole,, # note",
        headers[3] + "tone,tone.wav # plain #--kme--comment:\"sound updated\"\n",
        headers[4] + "ambient,ambient.wav " + escaped + "\t\r\n"};
    for (size_t i = 0; i < files.size(); ++i) {
        check(read_disk(i) == expected[i], "comment Save changes only the expected suffix bytes");
    }
    MapHandle reloaded(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0, KV_LOAD_EDIT_METADATA));
    check(get_snapshot(reloaded.value, snapshot) && comments_match(snapshot, updated),
          "resource comments survive reload");
    if (!reloaded.value) return;
    SimpleInsertBatch insert((fixture.directory / files[2]).u8string(), "signal-comment-insert",
        {{"rowKind", "signal.aspect"}, {"signalAspectKey", "added"},
         {"mainStructureKeyCount", "1"}, {"glareStructureKeyCount", "1"},
         {"structureKey1", "pole"}, {"structureKey2", "pole"},
         {"comment", "new main"}, {"glareComment1", "new glare"}});
    const bool inserted = kv_edit_apply_to_memory_typed(
        reloaded.value, &insert.batch, &report, sizeof(report)) && report.ok &&
        get_snapshot(reloaded.value, snapshot);
    const auto* added = inserted ? find_signal_aspect_key(snapshot, "added") : nullptr;
    check(added && map_string(snapshot, added->comment) == "new main" &&
          added->glare_comments.count == 1 &&
          map_string(snapshot, snapshot.string_refs[added->glare_comments.offset]) == "new glare",
          "new Signal main and glare rows can include comments in their first Apply");
    check(kv_edit_reset_memory(reloaded.value) && read_disk(2) == expected[2],
          "resource comment Revert retains the saved list");
}

void signal_list_column_shape_contract() {
    using Fields = std::vector<std::pair<std::string, std::string>>;
    const auto shape_fields = [](size_t main, const std::vector<std::string>& values) {
        Fields fields{{"mainStructureKeyCount", std::to_string(main)},
                      {"glareStructureKeyCount", std::to_string(values.size() - main)}};
        for (size_t i = 0; i < values.size(); ++i) {
            fields.emplace_back("structureKey" + std::to_string(i + 1), values[i]);
        }
        return fields;
    };
    const auto read_bytes = [](const std::filesystem::path& path) {
        std::ifstream input(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    };
    for (const bool shift_jis : {false, true}) {
        TempFixture fixture;
        const std::string newline = shift_jis ? "\n" : "\r\n";
        const std::string header = shift_jis
            ? "BveTs Signal Aspects List 2.00:shift_jis"
            : "\xEF\xBB\xBF" "BveTs Signal Aspects List 2.00:utf-8";
        const std::string comment = shift_jis ? "# \x93\xFA\x96\x7B" : "# preserved";
        const std::string original = header + newline + comment + newline +
            "  aspectA , main1 ,, # main" + newline +
            "\t// standalone compatibility comment" + newline + newline +
            "  , glare1 , # glare" + newline + "aspectB," + newline +
            "keyOnly" + newline + "wide" + std::string(510, ',') + newline;
        const auto signal_path = fixture.directory / "signals.csv";
        { std::ofstream out(signal_path, std::ios::binary | std::ios::trunc); out << original; }
        MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0, KV_LOAD_EDIT_METADATA));
        check(handle.value != nullptr, "Signal column fixture loads");
        if (!handle.value) continue;
        KvMapSnapshot baseline{};
        check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION, &baseline, sizeof(baseline)) != 0,
              "Signal column baseline snapshot");
        const auto* aspect = find_signal_aspect_key(baseline, "aspectA");
        const auto* empty = find_signal_aspect_key(baseline, "aspectB");
        const auto* key_only = find_signal_aspect_key(baseline, "keyOnly");
        const auto* wide = find_signal_aspect_key(baseline, "wide");
        check(baseline.signal_aspect_count == 4 && aspect &&
                  aspect->metadata.reserved == 3 && aspect->structure_keys.count == 5 &&
                  empty && empty->metadata.reserved == 1 && empty->structure_keys.count == 1 &&
                  key_only && key_only->metadata.reserved == 0 && key_only->structure_keys.count == 0 &&
                  wide && wide->metadata.reserved == 510 && wide->structure_keys.count == 510,
              "Signal parse preserves empty and excess columns while ignoring comment-only lines");
        if (!aspect || aspect->metadata.source_file_index >= baseline.source_file_count) continue;
        const std::string edit_id = map_string(baseline, aspect->metadata.edit_id);
        const auto& source = baseline.source_files[aspect->metadata.source_file_index];
        const std::string path = map_string(baseline, source.file_path);
        const std::string hash = map_string(baseline, source.source_hash);
        const auto source_text = [&]() {
            const char* text = kv_get_source_text(handle.value, path.c_str());
            const std::string result = text ? text : "";
            kv_free_string(text);
            return result;
        };
        const auto matches = [&](size_t main, const std::vector<std::string>& values) {
            KvMapSnapshot snapshot{};
            if (!kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION, &snapshot, sizeof(snapshot))) return false;
            const auto* row = find_signal_aspect(snapshot, edit_id);
            if (!row || row->metadata.reserved != main || row->structure_keys.count != values.size()) return false;
            for (size_t i = 0; i < values.size(); ++i) {
                if (map_string(snapshot, snapshot.string_refs[row->structure_keys.offset + i]) != values[i]) return false;
            }
            return true;
        };
        const auto apply = [&](Fields fields) {
            MultiFieldUpdateBatch update("signal-column-update", edit_id, hash, std::move(fields));
            KvEditReportSnapshot report{};
            return kv_edit_apply_to_memory_typed(handle.value, &update.batch, &report, sizeof(report)) != 0 &&
                report.ok && report.full_reparse_ok && report.non_target_changed_count == 0;
        };
        check(apply(shape_fields(2, {"main1", "", "glare1", "", ""})) &&
                  matches(2, {"main1", "", "glare1", "", ""}),
              "Signal column resize retains independent main/glare boundaries and stable identity");
        check(source_text().find("  aspectA , main1 , # main" + newline +
                  "\t// standalone compatibility comment" + newline + newline +
                  "  , glare1 ,, # glare") != std::string::npos && read_bytes(signal_path) == original,
              "Signal resize preserves raw fields, comments, line endings, and memory-only disk boundary");
        check(apply(shape_fields(1, {"main1", "", "glare1", "", ""})) &&
                  matches(1, {"main1", "", "glare1", "", ""}),
              "Signal semantic proof distinguishes row boundaries with identical flattened values");
        check(apply({{"structureKey5", "main2"}}) &&
                  matches(1, {"main1", "", "glare1", "", "main2"}),
              "Signal ordinary value edits address preserved trailing empty cells without counts");
        check(apply(shape_fields(1, {""})) && matches(1, {""}),
              "Signal shape removes glare while preserving an all-empty main row");
        auto add_glare = shape_fields(2, {"", "", ""});
        add_glare.emplace_back("addGlare", "1");
        check(apply(std::move(add_glare)) && matches(2, {"", "", ""}),
              "Signal shape adds a differently sized all-empty glare row");
        check(kv_edit_reset_memory(handle.value) != 0 &&
                  matches(3, {"main1", "", "", "glare1", ""}) && read_bytes(signal_path) == original,
              "Signal column Revert restores original physical widths and bytes");

        const std::vector<Fields> invalid{
            {{"mainStructureKeyCount", "1"}, {"structureKey1", ""}},
            {{"mainStructureKeyCount", "0"}, {"glareStructureKeyCount", "0"}},
            {{"mainStructureKeyCount", "-1"}, {"glareStructureKeyCount", "0"}},
            {{"mainStructureKeyCount", "4294967296"}, {"glareStructureKeyCount", "0"}},
            {{"mainStructureKeyCount", "4294967295"}, {"glareStructureKeyCount", "4294967295"}},
            {{"mainStructureKeyCount", "1"}, {"glareStructureKeyCount", "0"}},
            {{"mainStructureKeyCount", "1"}, {"glareStructureKeyCount", "0"}, {"structureKey1", ""}, {"structureKey2", ""}},
            {{"mainStructureKeyCount", "1"}, {"glareStructureKeyCount", "1"}, {"structureKey1", ""}, {"structureKey2", ""}, {"deleteGlare", "1"}},
            {{"mainStructureKeyCount", "1"}, {"glareStructureKeyCount", "1"}, {"structureKey1", ""}, {"structureKey2", ""}, {"addGlare", "1"}},
            {{"mainStructureKeyCount", "1"}, {"glareStructureKeyCount", "0"}, {"structureKey1", "line\nbreak"}}
        };
        for (const auto& fields : invalid) {
            MultiFieldUpdateBatch update("invalid-signal-column", edit_id, hash, fields);
            KvEditReportSnapshot report{};
            const bool ran = kv_edit_dry_run_typed(handle.value, &update.batch, &report, sizeof(report)) != 0;
            check((!ran || !report.ok) && matches(3, {"main1", "", "", "glare1", ""}) &&
                      read_bytes(signal_path) == original,
                  "Signal invalid counts, missing/excess fields, glare conflicts, and line breaks are rejected atomically");
        }
        check(apply(shape_fields(510, std::vector<std::string>(510))) &&
                  matches(510, std::vector<std::string>(510)),
              "Signal typed shape edits retain columns beyond the GUI display limit");
        check(kv_edit_reset_memory(handle.value) != 0, "Signal excess-column Reset");
        check(apply(shape_fields(2, {"main1", "", "glare1", "", ""})), "Signal resize before Save");
        KvEditReportSnapshot saved{};
        check(kv_edit_commit_typed(handle.value, &saved, sizeof(saved)) != 0 && saved.ok,
              "Signal resized fields Save succeeds");
        std::string expected = original;
        const std::string before_main = "  aspectA , main1 ,, # main";
        expected.replace(expected.find(before_main), before_main.size(), "  aspectA , main1 , # main");
        const std::string before_glare = "  , glare1 , # glare";
        expected.replace(expected.find(before_glare), before_glare.size(), "  , glare1 ,, # glare");
        check(read_bytes(signal_path) == expected,
              "Signal column Save preserves encoding, BOM, exact raw layout, comments and untouched rows");
        MapHandle reload(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0, KV_LOAD_EDIT_METADATA));
        KvMapSnapshot reloaded{};
        check(reload.value && kv_get_map_snapshot(reload.value, KV_MAP_SNAPSHOT_VERSION, &reloaded, sizeof(reloaded)) != 0,
              "Signal column Save reloads");
        const auto* persisted = find_signal_aspect_key(reloaded, "aspectA");
        check(persisted && persisted->metadata.reserved == 2 && persisted->structure_keys.count == 5,
              "Signal column widths survive fresh reload");
    }

    TempFixture fixture;
    MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0, KV_LOAD_EDIT_METADATA));
    const std::string path = (fixture.directory / "signals.csv").u8string();
    KvMapSnapshot insert_baseline{};
    std::string insert_disk_hash;
    if (handle.value && kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
            &insert_baseline, sizeof(insert_baseline)) && insert_baseline.signal_aspect_count != 0) {
        const auto file_index = insert_baseline.signal_aspects[0].metadata.source_file_index;
        if (file_index < insert_baseline.source_file_count) {
            insert_disk_hash = map_string(insert_baseline, insert_baseline.source_files[file_index].source_hash);
        }
    }
    auto fields = shape_fields(1, {"", "", ""});
    fields.emplace_back("rowKind", "signal.aspect");
    fields.emplace_back("signalAspectKey", "emptyInserted");
    fields.emplace_back("addGlare", "2");
    SimpleInsertBatch insert(path, "signal-empty-shape-insert", std::move(fields));
    KvEditReportSnapshot report{};
    check(handle.value && kv_edit_apply_to_memory_typed(handle.value, &insert.batch, &report, sizeof(report)) != 0 &&
              report.ok && report.full_reparse_ok && report.non_target_changed_count == 0,
          "Signal insert accepts independent all-empty main and glare widths");
    KvMapSnapshot snapshot{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION, &snapshot, sizeof(snapshot)) != 0,
          "Signal empty insert snapshot");
    const auto* inserted = find_signal_aspect_key(snapshot, "emptyInserted");
    check(inserted && inserted->metadata.reserved == 1 && inserted->structure_keys.count == 3,
          "Signal empty insert keeps both physical rows");
    if (inserted && inserted->metadata.source_file_index < snapshot.source_file_count) {
        const std::string inserted_id = map_string(snapshot, inserted->metadata.edit_id);
        MultiFieldUpdateBatch resize("resize-empty-insert", inserted_id, insert_disk_hash,
            shape_fields(3, {"", "", "", ""}));
        KvEditReportSnapshot resized{};
        check(kv_edit_apply_to_memory_typed(handle.value, &resize.batch, &resized, sizeof(resized)) != 0 &&
                  resized.ok && resized.full_reparse_ok,
              "Signal inserted empty rows support subsequent width changes");
        KvEditReportSnapshot saved{};
        check(kv_edit_commit_typed(handle.value, &saved, sizeof(saved)) != 0 && saved.ok,
              "Signal inserted empty rows Save");
        MapHandle reload(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0, KV_LOAD_EDIT_METADATA));
        KvMapSnapshot reloaded{};
        check(reload.value && kv_get_map_snapshot(reload.value, KV_MAP_SNAPSHOT_VERSION, &reloaded, sizeof(reloaded)) != 0,
              "Signal inserted empty rows reload");
        const auto* persisted = find_signal_aspect_key(reloaded, "emptyInserted");
        check(persisted && persisted->metadata.reserved == 3 && persisted->structure_keys.count == 4,
              "Signal inserted empty row widths survive Save and reload");
    }
}

void signal_list_multiple_glare_contract() {
    TempFixture fixture;
    const std::string block_a = "aspectA,main1,, # main\r\n"
        ",glare1, # first\r\n\t// between glare rows\r\n"
        ",glare2,,, # second";
    const std::string block_b = "aspectB,mainB";
    const std::string header = "BveTs Signal Aspects List 2.00:utf-8\r\n";
    const std::string original = header + block_a + "\r\n" + block_b + "\r\n";
    const auto signal_path = fixture.directory / "signals.csv";
    { std::ofstream out(signal_path, std::ios::binary | std::ios::trunc); out << original; }
    MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0, KV_LOAD_EDIT_METADATA));
    KvMapSnapshot baseline{};
    check(handle.value && kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION, &baseline, sizeof(baseline)),
          "multiple Signal glare fixture loads");
    if (!handle.value || baseline.signal_aspect_count != 2) return;
    const auto& row_a = baseline.signal_aspects[0];
    const auto& row_b = baseline.signal_aspects[1];
    check(row_a.metadata.reserved == 3 && row_a.structure_keys.count == 9,
          "multiple Signal glare rows retain every physical empty field");
    if (row_a.metadata.source_file_index >= baseline.source_file_count) return;
    const auto& source = baseline.source_files[row_a.metadata.source_file_index];
    const std::string path = map_string(baseline, source.file_path);
    const std::string hash = map_string(baseline, source.source_hash);
    const std::string id_a = map_string(baseline, row_a.metadata.edit_id);
    const std::string id_b = map_string(baseline, row_b.metadata.edit_id);
    const auto source_text = [&]() {
        const char* text = kv_get_source_text(handle.value, path.c_str());
        const std::string value = text ? text : "";
        kv_free_string(text);
        return value;
    };
    const auto complete_fields = []() {
        return std::vector<std::pair<std::string, std::string>>{
            {"signalAspectKey", "aspectA"}, {"mainStructureKeyCount", "3"}, {"glareStructureKeyCount", "6"},
            {"structureKey1", "main1"}, {"structureKey2", ""}, {"structureKey3", ""},
            {"structureKey4", "glare1"}, {"structureKey5", ""}, {"structureKey6", "glare2"},
            {"structureKey7", ""}, {"structureKey8", ""}, {"structureKey9", ""}};
    };
    auto apply = [&](const KvEditBatch& batch) {
        KvEditReportSnapshot report{};
        return kv_edit_apply_to_memory_typed(handle.value, &batch, &report, sizeof(report)) != 0 &&
            report.ok && report.full_reparse_ok && report.non_target_changed_count == 0;
    };
    auto fields = complete_fields();
    fields[8].second = "main2"; // structureKey6, first key of the second glare row.
    MultiFieldUpdateBatch update("multiple-glare-values", id_a, hash, std::move(fields));
    check(apply(update.batch) && source_text() == header +
              "aspectA,main1,, # main\r\n,glare1, # first\r\n\t// between glare rows\r\n"
              ",main2,,, # second\r\naspectB,mainB\r\n",
          "unchanged aggregate glare shape preserves separate physical widths and indexed values");
    check(kv_edit_reset_memory(handle.value) != 0, "multiple Signal glare value Reset");

    MultiFieldUpdateBatch remove("multiple-glare-remove", id_a, hash,
        {{"mainStructureKeyCount", "3"}, {"glareStructureKeyCount", "0"},
         {"structureKey1", "main1"}, {"structureKey2", ""}, {"structureKey3", ""}});
    check(apply(remove.batch) && source_text() == header +
              "aspectA,main1,, # main\r\n\t// between glare rows\r\n\r\naspectB,mainB\r\n",
          "shape glare deletion removes all historical glare rows while retaining intervening comments");
    check(kv_edit_reset_memory(handle.value) != 0, "multiple Signal glare delete Reset");

    auto invalid = complete_fields();
    invalid[2].second = "5";
    invalid.pop_back();
    MultiFieldUpdateBatch resize("multiple-glare-resize", id_a, hash, std::move(invalid));
    KvEditReportSnapshot rejected{};
    const bool ran = kv_edit_apply_to_memory_typed(handle.value, &resize.batch, &rejected, sizeof(rejected)) != 0;
    check((!ran || !rejected.ok) && source_text() == original,
          "ambiguous aggregate glare resizing is rejected without merging or changing source rows");

    MultiFieldUpdateBatch move_b("move-b-to-a", id_a, hash,
        {{"signalAspectKey", "aspectB"}, {"mainStructureKeyCount", "1"},
         {"glareStructureKeyCount", "0"}, {"structureKey1", "mainB"}});
    MultiFieldUpdateBatch move_a("move-a-to-b", id_b, hash, complete_fields());
    move_b.change.replacement_statement = utf8_view(block_b);
    move_a.change.replacement_statement = utf8_view(block_a);
    std::vector<KvEditField> moved_fields = move_b.fields;
    moved_fields.insert(moved_fields.end(), move_a.fields.begin(), move_a.fields.end());
    std::array<KvEditChange, 2> changes{move_b.change, move_a.change};
    changes[1].fields.offset = static_cast<std::uint64_t>(move_b.fields.size());
    const KvEditBatch moved{changes.data(), changes.size(), moved_fields.data(), moved_fields.size()};
    check(apply(moved) && source_text() == header + block_b + "\r\n" + block_a + "\r\n",
          "Signal block move retains multiple glare lines and their comments byte for byte");
    KvEditReportSnapshot saved{};
    check(kv_edit_commit_typed(handle.value, &saved, sizeof(saved)) != 0 && saved.ok,
          "multiple Signal glare block move Save");
    std::ifstream input(signal_path, std::ios::binary);
    const std::string saved_bytes(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>{});
    check(saved_bytes == header + block_b + "\r\n" + block_a + "\r\n",
          "multiple Signal glare Save preserves distinct physical rows without merging");
}

void signal_list_append_layout_contract() {
    TempFixture fixture;
    {
        std::ofstream map(fixture.map_path, std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\r\nSignal.Load('signals.csv');\r\n";
        std::ofstream signals(fixture.directory / "signals.csv", std::ios::binary | std::ios::trunc);
        signals << "BveTs Signal Aspects List 2.00:utf-8\r\n  a,main\r\n  ,glare\r\n# trailing\r\n";
    }
    MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0,
                                    KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    check(handle.value != nullptr, "signal append fixture loads");
    if (!handle.value) return;
    const std::string target = (fixture.directory / "signals.csv").u8string();
    SimpleInsertBatch insert(target, "append", {{"rowKind", "signal.aspect"},
        {"signalAspectKey", "b"}, {"structureKey1", "main2"}, {"structureKey2", ""},
        {"structureKey3", ""}, {"structureKey4", ""}, {"structureKey5", ""}});
    KvEditReportSnapshot report{};
    check(kv_edit_apply_to_memory_typed(handle.value, &insert.batch, &report, sizeof(report)) &&
          report.ok && report.full_reparse_ok, "signal append applies");
    const char* source = kv_get_source_text(handle.value, target.c_str());
    check(source && std::string(source) ==
          "BveTs Signal Aspects List 2.00:utf-8\r\n  a,main\r\n  ,glare\r\n"
          "  b,main2,,,,\r\n# trailing\r\n",
          "signal append follows final glare row preserving indentation and trailing comments");
    if (source) kv_free_string(source);
}

void distance_resolution_reason_contract() {
    struct ContractCase {
        const char* name;
        const char* map_source;
        const char* child_source;
        bool target_child;
        int target_line;
        double source_distance;
        const char* target_distance;
        const char* expected_reason;
    };
    const std::array<ContractCase, 7> cases{{
        {
            "ambiguous-source-section",
            "BveTs Map 2.02:utf-8\n"
            "0;\n"
            "0;\n"
            "DrawDistance.Change(500);\n"
            "0;\n",
            nullptr, false, 4, 0.0, "50", "ambiguous_Source_Section",
        },
        {
            "multiple-equivalent-distance-blocks",
            "BveTs Map 2.02:utf-8\n"
            "0;\n"
            "100;\n"
            "100;\n"
            "200;\n"
            "DrawDistance.Change(500);\n"
            "300;\n",
            nullptr, false, 6, 200.0, "100", "multiple_Equivalent_Distance_Blocks",
        },
        {
            "no-unique-distance-bracket",
            "BveTs Map 2.02:utf-8\n"
            "0;\n"
            "100;\n"
            "DrawDistance.Change(500);\n"
            "200;\n"
            "100;\n"
            "50;\n",
            nullptr, false, 4, 100.0, "400", "no_Unique_Distance_Bracket",
        },
        {
            "distance-expression-requires-manual-edit",
            "BveTs Map 2.02:utf-8\n"
            "0;\n"
            "distance + 100;\n"
            "DrawDistance.Change(500);\n"
            "200;\n",
            nullptr, false, 4, 100.0, "150", "distance_Expression_Requires_Manual_Edit",
        },
        {
            "variable-has-multiple-context-values",
            "BveTs Map 2.02:utf-8\n"
            "0;\n"
            "$value = 500;\n"
            "DrawDistance.Change($value);\n"
            "100;\n"
            "$value = 600;\n"
            "200;\n",
            nullptr, false, 4, 0.0, "150", "evaluation_Environment_Requires_Boundary",
        },
        {
            "incompatible-evaluation-environment",
            "BveTs Map 2.02:utf-8\n"
            "0;\n"
            "DrawDistance.Change(distance + 500);\n"
            "100;\n",
            nullptr, false, 3, 0.0, "50", nullptr,
        },
        {
            "physical-source-has-incompatible-include-contexts",
            "BveTs Map 2.02:utf-8\n"
            "0;\n"
            "$base = 0;\n"
            "include 'child.txt';\n"
            "100;\n"
            "$base = 100;\n"
            "include 'child.txt';\n"
            "200;\n",
            "BveTs Map 2.02:utf-8\n"
            "# Parent Include contexts intentionally provide different $base values.\n"
            "$base+10;\n"
            "DrawDistance.Change(500);\n"
            "$base+30;\n",
            true, 4, 10.0, "15", nullptr,
        },
    }};

    const auto read_bytes = [](const std::filesystem::path& path) {
        std::ifstream input(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input),
                           std::istreambuf_iterator<char>());
    };

    for (const ContractCase& contract : cases) {
        TempFixture fixture;
        {
            std::ofstream map(fixture.map_path,
                              std::ios::binary | std::ios::trunc);
            map << contract.map_source;
        }
        const std::filesystem::path child_path = fixture.directory / "child.txt";
        if (contract.child_source) {
            std::ofstream child(child_path,
                                std::ios::binary | std::ios::trunc);
            child << contract.child_source;
        }
        const std::string map_before = read_bytes(fixture.map_path);
        const std::string child_before = contract.child_source
            ? read_bytes(child_path)
            : std::string{};

        MapHandle handle(kv_load_map_ex(
            fixture.path_utf8().c_str(), 25.0,
            KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
        const std::string label = std::string("distance resolution ") + contract.name;
        check(handle.value != nullptr, (label + " fixture loads").c_str());
        if (!handle.value) continue;

        KvMapSnapshot snapshot{};
        const bool snapshot_ok = kv_get_map_snapshot(
            handle.value, KV_MAP_SNAPSHOT_VERSION, &snapshot,
            sizeof(snapshot)) != 0;
        check(snapshot_ok, (label + " snapshot loads").c_str());
        if (!snapshot_ok) continue;

        const std::filesystem::path expected_source_path =
            contract.target_child ? child_path : fixture.map_path;
        KvRowMetadata target_metadata{};
        bool target_found = false;
        const auto consider_target = [&](double distance,
                                         const KvRowMetadata& metadata) {
            if (target_found ||
                metadata.source_file_index >= snapshot.source_file_count) return;
            const std::string source_path = map_string(
                snapshot,
                snapshot.source_files[metadata.source_file_index].file_path);
            if (source_path == expected_source_path.u8string() &&
                metadata.line == contract.target_line &&
                nearly_equal(distance, contract.source_distance)) {
                target_metadata = metadata;
                target_found = true;
            }
        };
        for (std::uint64_t index = 0; index < snapshot.draw_distance_count; ++index) {
            consider_target(snapshot.draw_distances[index].distance,
                            snapshot.draw_distances[index].metadata);
        }
        check(target_found, (label + " target resolves by source identity").c_str());
        if (!target_found) continue;

        const KvSourceFileRow& source_file =
            snapshot.source_files[target_metadata.source_file_index];
        const std::string edit_id = map_string(snapshot, target_metadata.edit_id);
        const std::string source_hash = map_string(snapshot, source_file.source_hash);
        check(!edit_id.empty() && !source_hash.empty(),
              (label + " target has edit identity and source hash").c_str());
        if (edit_id.empty() || source_hash.empty()) continue;

        UpdateBatch update(edit_id, source_hash, contract.target_distance, "distance");
        KvEditReportSnapshot report{};
        const bool called = kv_edit_dry_run_typed(
            handle.value, &update.batch, &report, sizeof(report)) != 0;
        check(called, (label + " dry run returns a report").c_str());
        if (called) validate_report(report);
        if (contract.expected_reason) {
            check(called && !report.ok && report.blocking_error_count == 0 &&
                      report.resolution_request_count != 0 &&
                      edit_report_has_resolution_reason(report, contract.expected_reason),
                  (label + " returns the stable reason code").c_str());
        } else {
            check(called && !report.ok && report.blocking_error_count != 0 &&
                      report.resolution_request_count == 0,
                  (label + " rejects an unresolvable operation without retry requests").c_str());
        }
        check(called && report.changed_file_count == 0 &&
                  report.preview_snippet_count == 0,
              (label + " produces no changed files or preview patches").c_str());
        check(read_bytes(fixture.map_path) == map_before &&
                  (!contract.child_source || read_bytes(child_path) == child_before),
              (label + " leaves source bytes unchanged").c_str());
    }
}

void distance_placement_lifecycle_contract() {
    struct Case {
        const char* name;
        const char* source;
        const char* target;
        bool insert;
    };
    const std::vector<Case> cases{
        {"no anchors", "BveTs Map 2.02:utf-8\nDrawDistance.Change(500);\nDrawDistance.Change(600);\n", "25", false},
        {"one anchor forward", "BveTs Map 2.02:utf-8\n0;\nDrawDistance.Change(500);\nDrawDistance.Change(600);\n", "25", false},
        {"one anchor backward", "BveTs Map 2.02:utf-8\n100;\nDrawDistance.Change(500);\nDrawDistance.Change(600);\n", "25", false},
        {"indented first anchor", "BveTs Map 2.02:utf-8\n    100;\nDrawDistance.Change(500);\nDrawDistance.Change(600);\n", "25", false},
        {"before first anchor", "BveTs Map 2.02:utf-8\nDrawDistance.Change(500);\nDrawDistance.Change(600);\n100;\n200;\n", "50", false},
        {"increasing EOF", "BveTs Map 2.02:utf-8\n0;\n100;\n200;\nDrawDistance.Change(500);\n300;\n", "400", false},
        {"decreasing EOF", "BveTs Map 2.02:utf-8\n200;\n100;\nDrawDistance.Change(500);\n", "50", false},
        {"increasing terminal section", "BveTs Map 2.02:utf-8\n200;\n0;\n100;\nDrawDistance.Change(500);\n200;\n", "300", false},
        {"decreasing terminal section", "BveTs Map 2.02:utf-8\n0;\n300;\n200;\nDrawDistance.Change(500);\n100;\n", "50", false},
        {"reuse terminal block", "BveTs Map 2.02:utf-8\n0;\nDrawDistance.Change(500);\n100;\nDrawDistance.Change(600);\n", "100", false},
        {"same line and EOF comment", "BveTs Map 2.02:utf-8\n0; DrawDistance.Change(500); 100; // retained EOF", "150", false},
        {"BOM and CRLF", "\xEF\xBB\xBF" "BveTs Map 2.02:utf-8\r\n0;\r\nDrawDistance.Change(500);\r\n100;\r\n# retained\r\n", "150", false},
        {"CP932 source", "BveTs Map 2.02:shift_jis\r\n0;\r\nDrawDistance.Change(500);\r\n100;\r\n# \x93\xFA\x96\x7B\r\n", "150", false},
        {"empty encoding", "BveTs Map 2.02:\r\n0;\r\nDrawDistance.Change(500);\r\n100;\r\n", "150", false},
        {"empty insert", "BveTs Map 2.02:utf-8\n# retained\n", "25", true},
        {"single anchor insert before", "BveTs Map 2.02:utf-8\n100;\nDrawDistance.Change(600);\n", "25", true},
        {"decreasing insert EOF", "BveTs Map 2.02:utf-8\n200;\n100;\n", "50", true},
        {"insert earlier bracket before EOF", "BveTs Map 2.02:utf-8\n0;\n200;\n100;\n", "50", true},
        {"insert terminal increasing EOF", "BveTs Map 2.02:utf-8\n100;\n0;\n100;\n200;\n", "300", true},
        {"increasing plateau insert", "BveTs Map 2.02:utf-8\n0;\n100;\n100;\n200;\n", "50", true},
        {"decreasing plateau insert", "BveTs Map 2.02:utf-8\n200;\n100;\n100;\n0;\n", "50", true},
        {"turning plateau insert", "BveTs Map 2.02:utf-8\n0;\n100;\n100;\n50;\n0;\n", "25", true},
        {"adjacent distinct distances", "BveTs Map 2.02:utf-8\n0;\n1;\n1.0000000000000002;\n2;\n", "1", true},
        {"signed zero plateau", "BveTs Map 2.02:utf-8\n0;\n-0;\n100;\n", "50", true},
    };
    const auto read = [](const std::filesystem::path& path) {
        std::ifstream input(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>{});
    };
    for (const Case& item : cases) {
        TempFixture fixture;
        {
            std::ofstream output(fixture.map_path, std::ios::binary | std::ios::trunc);
            output << item.source;
        }
        const std::string original = read(fixture.map_path);
        const std::string label = std::string("distance placement ") + item.name;
        MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0,
                                       KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
        check(handle.value != nullptr, (label + " loads").c_str());
        if (!handle.value) continue;
        KvMapSnapshot baseline{};
        if (!kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION, &baseline, sizeof(baseline))) {
            check(false, (label + " snapshot").c_str());
            continue;
        }
        std::string id = "placement-insert";
        std::string hash;
        std::vector<std::pair<double, double>> untouched;
        for (std::uint64_t i = 0; i < baseline.draw_distance_count; ++i) {
            const auto& row = baseline.draw_distances[i];
            if (!item.insert && nearly_equal(row.value, 500.0)) {
                id = map_string(baseline, row.metadata.edit_id);
                hash = map_string(baseline, baseline.source_files[row.metadata.source_file_index].source_hash);
            } else {
                untouched.emplace_back(row.distance, row.value);
            }
        }
        const char* baseline_source = kv_get_source_text(handle.value, fixture.path_utf8().c_str());
        const std::string baseline_text = baseline_source ? baseline_source : "";
        kv_free_string(baseline_source);
        UpdateBatch move(id, hash, item.target, "distance");
        SimpleInsertBatch insert(fixture.path_utf8(), id,
            {{"rowKind", "drawDistance.change"}, {"distance", item.target}, {"value", "500"}});
        const KvEditBatch& batch = item.insert ? insert.batch : move.batch;
        const double expected = std::stod(item.target);
        auto verify = [&](void* map, double target, bool stable_identity) {
            KvMapSnapshot snapshot{};
            if (!kv_get_map_snapshot(map, KV_MAP_SNAPSHOT_VERSION, &snapshot, sizeof(snapshot))) return false;
            std::vector<std::pair<double, double>> remaining;
            size_t targets = 0;
            for (std::uint64_t i = 0; i < snapshot.draw_distance_count; ++i) {
                const auto& row = snapshot.draw_distances[i];
                if (nearly_equal(row.value, 500.0)) {
                    if (!nearly_equal(row.distance, target) ||
                        (stable_identity && map_string(snapshot, row.metadata.edit_id) != id)) return false;
                    ++targets;
                } else {
                    remaining.emplace_back(row.distance, row.value);
                }
            }
            return targets == 1 && remaining == untouched;
        };
        KvEditReportSnapshot report{};
        const bool dry = kv_edit_dry_run_typed(handle.value, &batch, &report, sizeof(report)) != 0;
        check(dry && report.ok && report.full_reparse_ok && report.resolution_request_count == 0 &&
                  report.non_target_changed_count == 0,
              (label + " dry run automatically proves target and non-target semantics").c_str());
        check(read(fixture.map_path) == original, (label + " dry run preserves bytes").c_str());
        const bool applied = kv_edit_apply_to_memory_typed(handle.value, &batch, &report, sizeof(report)) != 0 && report.ok;
        check(applied && report.full_reparse_ok && verify(handle.value, expected, true),
              (label + " Apply preserves unique target identity and other rows").c_str());
        check(read(fixture.map_path) == original, (label + " Apply does not write disk").c_str());
        if (!applied) continue;

        // A second edit uses the original disk concurrency baseline, not the working hash.
        KvEditTargetSnapshot target{};
        const bool got_target = kv_get_edit_target_typed(handle.value, utf8_view(id),
            &target, sizeof(target)) != 0;
        check(got_target, (label + " moved or inserted row remains editable").c_str());
        if (got_target) {
            const std::string expected_hash(arena_view(target.string_data, target.string_size, target.expected_source_hash));
            UpdateBatch again(id, expected_hash, std::to_string(expected + 1.0), "distance");
            check(kv_edit_apply_to_memory_typed(handle.value, &again.batch, &report, sizeof(report)) &&
                      report.ok && verify(handle.value, expected + 1.0, true),
                  (label + " second Apply retains target identity and baseline").c_str());
        }
        check(kv_edit_reset_memory(handle.value) != 0, (label + " Revert").c_str());
        const char* reset_source = kv_get_source_text(handle.value, fixture.path_utf8().c_str());
        check(reset_source && std::string_view(reset_source) == baseline_text && read(fixture.map_path) == original,
              (label + " Revert restores working text and preserves original disk").c_str());
        kv_free_string(reset_source);
        if (!(kv_edit_apply_to_memory_typed(handle.value, &batch, &report, sizeof(report)) && report.ok)) {
            check(false, (label + " re-Apply after Revert").c_str());
            continue;
        }
        check(verify(handle.value, expected, true), (label + " re-Apply restores requested target").c_str());
        check(kv_edit_commit_typed(handle.value, &report, sizeof(report)) && report.ok,
              (label + " Save").c_str());
        const std::string saved = read(fixture.map_path);
        check(saved.substr(0, original.find('\n') + 1) == original.substr(0, original.find('\n') + 1),
              (label + " preserves header and BOM").c_str());
        const size_t comment = original.find('#');
        if (comment != std::string::npos) {
            check(saved.find(original.substr(comment)) != std::string::npos,
                  (label + " preserves comment bytes and encoding").c_str());
        }
        if (original.find("// retained EOF") != std::string::npos) {
            check(saved.find("// retained EOF") != std::string::npos,
                  "same-line movement preserves the trailing EOF comment");
        }
        if (std::string_view(item.name) == "indented first anchor") {
            check(saved.find("\n    100;\n") != std::string::npos,
                  "insertion before the first anchor preserves its indentation");
        }
        if (original.find('\r') != std::string::npos) {
            bool crlf = true;
            for (size_t i = 0; i < saved.size(); ++i) if (saved[i] == '\n' && (i == 0 || saved[i - 1] != '\r')) crlf = false;
            check(crlf, (label + " preserves CRLF throughout").c_str());
        }
        if (std::string_view(item.name) == "insert earlier bracket before EOF") {
            check(saved.find("DrawDistance.Change(500);") < saved.find("200;"),
                  "new placement prefers existing earlier bracket over a decreasing EOF");
        }
        MapHandle reloaded(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0,
                                         KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
        check(reloaded.value && verify(reloaded.value, expected, false),
              (label + " Save then fresh Reload preserves all requested semantics").c_str());
    }
}

void distance_boundary_recovery_contract() {
    struct Case {
        const char* name;
        const char* body;
        const char* target;
        const char* reason;
        bool select_boundary;
    };
    const std::array<Case, 5> cases{{
        {"turning candidates", "0;\n100;\nDrawDistance.Change(500);\n50;\n200;\n", "75",
         "ambiguous_Source_Section", true},
        {"statement variable recovery", "0;\n$value=500;\nDrawDistance.Change($value);\n100;\n$value=600;\n200;\n", "150",
         "evaluation_Environment_Requires_Boundary", true},
        {"EOF exit environment", "0;\n$value=500;\nDrawDistance.Change($value);\n100;\n$value=600;\n", "150",
         "evaluation_Environment_Requires_Boundary", true},
        {"relative expression recovery", "0;\ndistance+100;\nDrawDistance.Change(500);\n200;\n", "150",
         "distance_Expression_Requires_Manual_Edit", false},
        {"distance variable recovery", "$mark=0;\n$mark;\n$mark=100;\n$mark;\nDrawDistance.Change(500);\n$mark=200;\n$mark;\n", "150",
         "variable_Has_Multiple_Context_Values", false},
    }};
    for (const Case& item : cases) {
        TempFixture fixture;
        const std::string original = std::string("BveTs Map 2.02:utf-8\n") + item.body;
        {
            std::ofstream output(fixture.map_path, std::ios::binary | std::ios::trunc);
            output << original;
        }
        const std::string label = std::string("distance recovery ") + item.name;
        MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0,
                                       KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
        if (!handle.value) { check(false, (label + " loads").c_str()); continue; }
        KvMapSnapshot snapshot{};
        if (!kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION, &snapshot, sizeof(snapshot)) ||
            snapshot.draw_distance_count != 1) {
            check(false, (label + " snapshot target").c_str()); continue;
        }
        const auto& row = snapshot.draw_distances[0];
        const std::string id = map_string(snapshot, row.metadata.edit_id);
        const std::string hash = map_string(snapshot, snapshot.source_files[row.metadata.source_file_index].source_hash);
        UpdateBatch update(id, hash, item.target, "distance");
        KvEditReportSnapshot report{};
        const bool dry = kv_edit_dry_run_typed(handle.value, &update.batch, &report, sizeof(report)) != 0;
        check(dry && !report.ok && report.blocking_error_count == 0 &&
                  edit_report_has_resolution_reason(report, item.reason),
              (label + " requests an actionable recovery").c_str());
        if (!dry || report.resolution_request_count == 0) continue;
        const auto& request = report.resolution_requests[0];
        const std::string key(arena_view(report.string_data, report.string_size, request.resolution_key));
        std::vector<std::string> tokens;
        for (std::uint64_t i = 0; i < request.allowed_boundaries.count; ++i) {
            const auto& boundary = report.boundaries[request.allowed_boundaries.offset + i];
            tokens.emplace_back(arena_view(report.string_data, report.string_size, boundary.token));
        }
        if (item.select_boundary) {
            check(!tokens.empty(), (label + " has environment-compatible positions").c_str());
            if (std::string_view(item.name) == "turning candidates") {
                check(tokens.size() == 3, "turning boundary report retains the last adjacent gap");
            }
        } else {
            tokens.assign(1, std::string{});
        }
        const std::string expression(item.target);
        for (const std::string& token : tokens) {
            update.change.distance_resolution_key = utf8_view(key);
            update.change.distance_boundary_token = utf8_view(token);
            update.change.distance_expression = utf8_view(expression);
            const bool applied = kv_edit_apply_to_memory_typed(handle.value, &update.batch, &report, sizeof(report)) != 0;
            check(applied && report.ok && report.full_reparse_ok && report.resolution_request_count == 0,
                  (label + " published candidate completes Apply").c_str());
            if (applied && report.ok) {
                KvMapSnapshot after{};
                const bool got = kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION, &after, sizeof(after)) != 0;
                check(got && after.draw_distance_count == 1 &&
                          nearly_equal(after.draw_distances[0].distance, std::stod(item.target)) &&
                          nearly_equal(after.draw_distances[0].value, 500.0) &&
                          map_string(after, after.draw_distances[0].metadata.edit_id) == id,
                      (label + " preserves the statement value and edit identity").c_str());
            }
            check(kv_edit_reset_memory(handle.value) != 0, (label + " resets before next candidate").c_str());
        }
        if (item.select_boundary && !tokens.empty()) {
            const std::string stale_token = "distance-gap-invalid";
            update.change.distance_boundary_token = utf8_view(stale_token);
            check(kv_edit_dry_run_typed(handle.value, &update.batch, &report, sizeof(report)) && !report.ok &&
                      edit_report_has_resolution_reason(report, "stale_Distance_Boundary"),
                  (label + " still rejects a foreign boundary token").c_str());
            update.change.distance_boundary_token = utf8_view(tokens.front());
            const std::string stale_key = "distance-resolution-invalid";
            update.change.distance_resolution_key = utf8_view(stale_key);
            check(kv_edit_dry_run_typed(handle.value, &update.batch, &report, sizeof(report)) && !report.ok &&
                      edit_report_has_resolution_reason(report, "stale_Distance_Resolution"),
                  (label + " still rejects an obsolete group key").c_str());
        }
        std::ifstream input(fixture.map_path, std::ios::binary);
        const std::string disk(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>{});
        check(disk == original, (label + " all manual attempts preserve disk bytes").c_str());
    }
}

void distance_tail_batch_contract() {
    struct Case {
        const char* body;
        const char* move_distance;
        const char* insert_distance;
        bool moved_first;
    };
    const std::array<Case, 3> cases{{
        {"300;\n200;\nDrawDistance.Change(500);\n100;\nDrawDistance.Change(700);\n", "50", "25", true},
        {"200;\n0;\n100;\nDrawDistance.Change(500);\n200;\nDrawDistance.Change(700);\n", "300", "350", true},
        {"DrawDistance.Change(500);\nDrawDistance.Change(700);\n", "50", "25", false},
    }};
    for (const Case& item : cases) {
        TempFixture fixture;
        const std::string original = std::string("BveTs Map 2.02:utf-8\n") + item.body;
        {
            std::ofstream output(fixture.map_path, std::ios::binary | std::ios::trunc);
            output << original;
        }
        MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0,
                                       KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
        KvMapSnapshot baseline{};
        if (!handle.value || !kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION, &baseline, sizeof(baseline)) ||
            baseline.draw_distance_count != 2) {
            check(false, "mixed EOF batch fixture loads"); continue;
        }
        const KvDrawDistanceRow* target = nullptr;
        double untouched_distance = -1;
        for (std::uint64_t i = 0; i < baseline.draw_distance_count; ++i) {
            if (baseline.draw_distances[i].value == 500.0) target = &baseline.draw_distances[i];
            if (baseline.draw_distances[i].value == 700.0) untouched_distance = baseline.draw_distances[i].distance;
        }
        if (!target) { check(false, "mixed EOF batch finds target"); continue; }
        const std::string id = map_string(baseline, target->metadata.edit_id);
        const std::string hash = map_string(baseline, baseline.source_files[target->metadata.source_file_index].source_hash);
        UpdateBatch move(id, hash, item.move_distance, "distance");
        SimpleInsertBatch insert(fixture.path_utf8(), "mixed-tail-insert",
            {{"rowKind", "drawDistance.change"}, {"distance", item.insert_distance}, {"value", "600"}});
        std::array<KvEditChange, 2> changes{move.change, insert.change};
        changes[1].fields.offset = 1;
        std::vector<KvEditField> fields{move.field};
        fields.insert(fields.end(), insert.fields.begin(), insert.fields.end());
        const KvEditBatch batch{changes.data(), changes.size(), fields.data(), fields.size()};
        KvEditReportSnapshot report{};
        const bool applied = kv_edit_apply_to_memory_typed(handle.value, &batch, &report, sizeof(report)) != 0 && report.ok;
        check(applied && report.full_reparse_ok && report.update_count == 1 && report.insert_count == 1,
              "mixed EOF batch atomically moves and inserts");
        if (!applied) continue;
        const char* raw = kv_get_source_text(handle.value, fixture.path_utf8().c_str());
        const std::string working = raw ? raw : "";
        kv_free_string(raw);
        const size_t moved = working.find("DrawDistance.Change(500);");
        const size_t inserted = working.find("DrawDistance.Change(600);");
        const size_t untouched = working.find("DrawDistance.Change(700);");
        check(moved != std::string::npos && inserted != std::string::npos && untouched < std::min(moved, inserted) &&
                  ((moved < inserted) == item.moved_first) && working.find("DrawDistance.Change(500);", moved + 1) == std::string::npos,
              "mixed EOF batch follows section direction and removes the original statement once");
        KvMapSnapshot after{};
        const bool got = kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION, &after, sizeof(after)) != 0;
        bool verified = got && after.draw_distance_count == 3;
        if (got) for (std::uint64_t i = 0; i < after.draw_distance_count; ++i) {
            const auto& row = after.draw_distances[i];
            const double expected = row.value == 500.0 ? std::stod(item.move_distance) :
                row.value == 600.0 ? std::stod(item.insert_distance) : untouched_distance;
            verified = verified && nearly_equal(row.distance, expected);
        }
        check(verified, "mixed EOF batch preserves target and non-target evaluated distances");
        check(kv_edit_reset_memory(handle.value) != 0, "mixed EOF batch Revert");
        std::ifstream input(fixture.map_path, std::ios::binary);
        check(std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>{}) == original,
              "mixed EOF batch leaves disk byte-identical");
    }
}

void distance_repeated_include_compatible_contract() {
    TempFixture fixture;
    const auto child_path = fixture.directory / "distance-child.txt";
    const std::string child_utf8 = child_path.u8string();
    const std::string root_text = "BveTs Map 2.02:utf-8\r\n"
        "include 'distance-child.txt';\r\ninclude 'distance-child.txt';\r\n";
    const std::string child_text = "BveTs Map 2.02:utf-8\r\n"
        "0;\r\nDrawDistance.Change(500);\r\n100;\r\n";
    {
        std::ofstream root(fixture.map_path, std::ios::binary | std::ios::trunc);
        root << root_text;
        std::ofstream child(child_path, std::ios::binary | std::ios::trunc);
        child << child_text;
    }
    MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0,
                                   KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    KvMapSnapshot baseline{};
    if (!handle.value || !kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION, &baseline, sizeof(baseline)) ||
        baseline.draw_distance_count != 2) {
        check(false, "compatible repeated Include distance fixture loads"); return;
    }
    const std::array<std::string, 2> ids{
        map_string(baseline, baseline.draw_distances[0].metadata.edit_id),
        map_string(baseline, baseline.draw_distances[1].metadata.edit_id)};
    const std::string hash = map_string(baseline,
        baseline.source_files[baseline.draw_distances[0].metadata.source_file_index].source_hash);
    SimpleInsertBatch insert(child_utf8, "compatible-repeated-distance-insert",
        {{"rowKind", "drawDistance.change"}, {"distance", "150"}, {"value", "600"}});
    KvEditReportSnapshot report{};
    const bool inserted = kv_edit_apply_to_memory_typed(handle.value, &insert.batch, &report, sizeof(report)) != 0 && report.ok;
    check(inserted && report.full_reparse_ok && report.insert_count == 1 && report.non_target_changed_count == 0,
          "compatible repeated Include inserts one physical distance statement");
    if (inserted) {
        KvMapSnapshot after{};
        const bool got = kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION, &after, sizeof(after)) != 0;
        size_t original_count = 0;
        size_t inserted_count = 0;
        std::set<std::string> inserted_ids;
        if (got) for (std::uint64_t i = 0; i < after.draw_distance_count; ++i) {
            const auto& row = after.draw_distances[i];
            const std::string id = map_string(after, row.metadata.edit_id);
            if (row.value == 500.0 && row.distance == 0.0 &&
                (id == ids[0] || id == ids[1])) ++original_count;
            if (row.value == 600.0 && row.distance == 150.0) {
                ++inserted_count;
                inserted_ids.insert(id);
            }
        }
        check(got && after.draw_distance_count == 4 && original_count == 2 && inserted_count == 2 && inserted_ids.size() == 2,
              "compatible repeated Include expands the inserted statement twice and preserves original identities");
        const char* raw = kv_get_source_text(handle.value, child_utf8.c_str());
        const std::string working = raw ? raw : "";
        kv_free_string(raw);
        check(working == child_text + "150;\r\nDrawDistance.Change(600);\r\n",
              "compatible repeated Include insertion writes a single CRLF distance block");
    }
    check(kv_edit_reset_memory(handle.value) != 0, "compatible repeated Include insertion Revert");

    MultiFieldUpdateBatch first("compatible-repeated-move-first", ids[0], hash, {{"distance", "150"}});
    MultiFieldUpdateBatch second("compatible-repeated-move-second", ids[1], hash, {{"distance", "150"}});
    std::array<KvEditChange, 2> changes{first.change, second.change};
    changes[1].fields.offset = 1;
    std::array<KvEditField, 2> fields{first.fields[0], second.fields[0]};
    const KvEditBatch batch{changes.data(), changes.size(), fields.data(), fields.size()};
    const bool moved = kv_edit_apply_to_memory_typed(handle.value, &batch, &report, sizeof(report)) != 0 && report.ok;
    check(moved && report.full_reparse_ok && report.update_count == 2 && report.non_target_changed_count == 0,
          "compatible repeated Include moves both logical instances atomically");
    if (moved) {
        KvMapSnapshot after{};
        const bool got = kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION, &after, sizeof(after)) != 0;
        std::set<std::string> moved_ids;
        bool rows_match = got && after.draw_distance_count == 2;
        if (got) for (std::uint64_t i = 0; i < after.draw_distance_count; ++i) {
            const auto& row = after.draw_distances[i];
            rows_match = rows_match && row.value == 500.0 && row.distance == 150.0;
            moved_ids.insert(map_string(after, row.metadata.edit_id));
        }
        check(rows_match && moved_ids == std::set<std::string>{ids[0], ids[1]},
              "compatible repeated Include move preserves both logical identities");
        const char* raw = kv_get_source_text(handle.value, child_utf8.c_str());
        const std::string working = raw ? raw : "";
        kv_free_string(raw);
        check(working == "BveTs Map 2.02:utf-8\r\n0;\r\n100;\r\n150;\r\nDrawDistance.Change(500);\r\n",
              "compatible repeated Include move removes and inserts the physical statement once");
    }
    check(kv_edit_reset_memory(handle.value) != 0, "compatible repeated Include move Revert");
    std::ifstream root(fixture.map_path, std::ios::binary);
    std::ifstream child(child_path, std::ios::binary);
    check(std::string(std::istreambuf_iterator<char>(root), std::istreambuf_iterator<char>{}) == root_text &&
              std::string(std::istreambuf_iterator<char>(child), std::istreambuf_iterator<char>{}) == child_text,
          "compatible repeated Include Apply leaves both disk sources byte-identical");
}

void distance_tail_include_environment_contract() {
    TempFixture fixture;
    const auto child_path = fixture.directory / "distance-vars.txt";
    const std::string root_text = "BveTs Map 2.02:utf-8\r\n"
        "0;\r\n$v=500;\r\nDrawDistance.Change($v);\r\n100;\r\ninclude 'distance-vars.txt';\r\n";
    const std::string child_text = "BveTs Map 2.02:utf-8\r\n$v=600;\r\n";
    {
        std::ofstream root(fixture.map_path, std::ios::binary | std::ios::trunc);
        root << root_text;
        std::ofstream child(child_path, std::ios::binary | std::ios::trunc);
        child << child_text;
    }
    MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0,
                                   KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    KvMapSnapshot baseline{};
    if (!handle.value || !kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION, &baseline, sizeof(baseline)) ||
        baseline.draw_distance_count != 1) {
        check(false, "tail Include environment fixture loads"); return;
    }
    const auto& row = baseline.draw_distances[0];
    const std::string id = map_string(baseline, row.metadata.edit_id);
    const std::string hash = map_string(baseline, baseline.source_files[row.metadata.source_file_index].source_hash);
    UpdateBatch update(id, hash, "150", "distance");
    KvEditReportSnapshot report{};
    const bool dry = kv_edit_dry_run_typed(handle.value, &update.batch, &report, sizeof(report)) != 0;
    check(dry && !report.ok && report.blocking_error_count == 0 &&
              edit_report_has_resolution_reason(report, "evaluation_Environment_Requires_Boundary"),
          "tail Include assignment excludes the automatic EOF environment");
    if (!dry || report.resolution_request_count != 1) return;
    const auto& request = report.resolution_requests[0];
    check(request.allowed_boundaries.count == 1,
          "tail Include assignment reports only the safe boundary before the last anchor");
    if (request.allowed_boundaries.count != 1) return;
    const std::string key(arena_view(report.string_data, report.string_size, request.resolution_key));
    const std::string token(arena_view(report.string_data, report.string_size,
        report.boundaries[request.allowed_boundaries.offset].token));
    update.change.distance_resolution_key = utf8_view(key);
    update.change.distance_boundary_token = utf8_view(token);
    const bool applied = kv_edit_apply_to_memory_typed(handle.value, &update.batch, &report, sizeof(report)) != 0 && report.ok;
    check(applied && report.full_reparse_ok && report.non_target_changed_count == 0 && report.resolution_request_count == 0,
          "tail Include environment recovers after selecting its published boundary");
    if (applied) {
        KvMapSnapshot after{};
        const bool got = kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION, &after, sizeof(after)) != 0;
        bool final_variable = false;
        if (got) for (std::uint64_t i = 0; i < after.variable_assignment_count; ++i) {
            const auto& assignment = after.variable_assignments[i];
            if (map_string(after, assignment.normalized_name) == "v") {
                final_variable = assignment.value.kind == KV_VALUE_NUMBER && assignment.value.number_value == 600.0;
            }
        }
        check(got && after.draw_distance_count == 1 && after.draw_distances[0].distance == 150.0 &&
                  after.draw_distances[0].value == 500.0 && map_string(after, after.draw_distances[0].metadata.edit_id) == id &&
                  final_variable,
              "tail Include recovery preserves the argument, edit identity and final variable binding");
        const char* raw = kv_get_source_text(handle.value, fixture.path_utf8().c_str());
        const std::string working = raw ? raw : "";
        kv_free_string(raw);
        check(working == "BveTs Map 2.02:utf-8\r\n0;\r\n$v=500;\r\n150;\r\n"
                  "DrawDistance.Change($v);\r\n100;\r\ninclude 'distance-vars.txt';\r\n",
              "tail Include recovery preserves expression text, Include placement and CRLF");
    }
    check(kv_edit_reset_memory(handle.value) != 0, "tail Include recovery Revert");
    std::ifstream root(fixture.map_path, std::ios::binary);
    std::ifstream child(child_path, std::ios::binary);
    check(std::string(std::istreambuf_iterator<char>(root), std::istreambuf_iterator<char>{}) == root_text &&
              std::string(std::istreambuf_iterator<char>(child), std::istreambuf_iterator<char>{}) == child_text,
          "tail Include recovery leaves root and included disk sources byte-identical");
}

void untouched_object_key_contract() {
    struct Case {
        const char* statement;
        const char* field;
        const char* value;
        const char* expected;
        int family; // Structure, Station, Signal, Repeater, Structure.PutBetween.
        size_t row = 0;
    };
    const std::vector<Case> cases{
        {"Station.Put($station, 1, -5, 5);", "margin2", "8",
         "Station.Put($station, 1, -5, 8);", 1},
        {"Structure.Put0('pole' # key\n, 0,0,25);", "structureKey", "main1",
         "Structure.Put0('main1' # key\n, 0,0,25);", 0},
        {"Structure.Put0($s+'le',0,0,25);", "method", "Put",
         "Structure.Put($s+'le',0,0,0,0,0,0,0,0,25);", 0},
        {"Structure.PutBetween('pole', 0,'1');", "trackKey1", "'1'",
         "Structure.PutBetween('pole', '1','1');", 4},
        {"Structure[$s+'le'].Put(0,1,2,3,0,0,0,0,25);", "x", "7",
         "Structure[$s+'le'].Put(0,7,2,3,0,0,0,0,25);", 0},
        {"Structure[$s+'le'].Put0(0,0,25);", "span", "30",
         "Structure[$s+'le'].Put0(0,0,30);", 0},
        {"Structure[$s+'le'].Put0(0,0,25);", "method", "Put",
         "Structure[$s+'le'].Put(0,0,0,0,0,0,0,0,25);", 0},
        {"Structure[$s+'le'].PutBetween(0,'1',0);", "flag", "1",
         "Structure[$s+'le'].PutBetween(0,'1',1);", 4},
        {"Structure['pole'].PutBetween(0, '1');", "trackKey1", "'1'",
         "Structure['pole'].PutBetween('1', '1');", 4},
        {"Structure['pole'].PutBetween(0, '1');", "flag", "1",
         "Structure['pole'].PutBetween(0, '1',1);", 4},
        {"sTructure[$s+'le'].pUt0( 0, 0, // span\n 25 );", "span", "30",
         "sTructure[$s+'le'].pUt0( 0, 0, // span\n 30 );", 0},
        {"Signal[$signal].Put(0, 0, 1 # x\n , 2);", "x", "7",
         "Signal[$signal].Put(0, 0, 7 # x\n , 2);", 2},
        {"Station[$station].Put(1, -5, # margin\n 5);", "margin2", "8",
         "Station[$station].Put(1, -5, # margin\n 8);", 1},
        {"Repeater[$repeat].Begin0(0,0, 25, // interval\n 25,'pole');", "interval", "30",
         "Repeater[$repeat].Begin0(0,0, 25, // interval\n 30,'pole');", 3},
        {"Station[$station].Put(1,-5,5);", "margin2", "8",
         "Station[$station].Put(1,-5,8);", 1},
        {"Signal[$signal].Put(0,0,1,2);", "x", "7",
         "Signal[$signal].Put(0,0,7,2);", 2},
        {"Signal[$signal].Put(0,0,1,2,3,0,0,0,0,25);", "y", "7",
         "Signal[$signal].Put(0,0,1,7,3,0,0,0,0,25);", 2},
        {"Repeater[$repeat].Begin0(0,0,25,25,'pole');", "span", "30",
         "Repeater[$repeat].Begin0(0,0,30,25,'pole');", 3},
        {"Repeater[$repeat].Begin(0,1,2,3,0,0,0,0,25,25,'pole');", "x", "7",
         "Repeater[$repeat].Begin(0,7,2,3,0,0,0,0,25,25,'pole');", 3},
        {"Repeater[$repeat].Begin0(0,0,25,25,'pole');", "method", "Begin",
         "Repeater[$repeat].Begin(0,0,0,0,0,0,0,0,25,25,'pole');", 3},
        {"Structure[$s+'le'].Put0(0,0,25);", "distance", "75",
         "Structure[$s+'le'].Put0(0,0,25);", 0},
        {"Repeater[$repeat].Begin0(0,0,25,25,'pole');\n50;Repeater[$repeat].End();",
         "distance", "75", "Repeater[$repeat].End();", 3, 1},
        {"Structure[$s+'le' # [ignored] bracket\n].Put0(0,0,25);", "span", "30",
         "Structure[$s+'le' # [ignored] bracket\n].Put0(0,0,30);", 0},
        {"Structure[$s+'le' // [ignored] bracket\n].Put0(0,0,25);", "span", "30",
         "Structure[$s+'le' // [ignored] bracket\n].Put0(0,0,30);", 0},
        {"Structure['pole]'].Put0(0,0,25);", "span", "30",
         "Structure['pole]'].Put0(0,0,30);", 0},
    };
    for (const bool cp932 : {false, true}) {
        for (const Case& test : cases) {
            TempFixture fixture;
            const auto encode_newlines = [cp932](std::string text) {
                if (cp932) {
                    for (size_t pos = 0; (pos = text.find('\n', pos)) != std::string::npos; pos += 2) {
                        text.insert(pos, 1, '\r');
                    }
                }
                return text;
            };
            const std::string non_ascii = cp932 ? "\x93\xfa\x96\x7b" : u8"日本";
            const std::string before = encode_newlines(
                std::string("BveTs Map 2.02:") + (cp932 ? "cp932\n" : "utf-8\n") +
                "# " + non_ascii + " source preservation\n" +
                "0;\nStructure.Load('structures.csv');\nStation.Load('stations.csv');\n"
                "Signal.Load('signals.csv');\nTrack['1'].Position(4,0);\n"
                "$s='po';$station='STA';$signal='aspectA';$repeat='rail';\n" +
                test.statement + "\n75;\n100;\n");
            const std::filesystem::path source_path = cp932
                ? fixture.directory / "keys.txt" : fixture.map_path;
            const std::string root_before = "BveTs Map 2.02:utf-8\nInclude 'keys.txt';\n";
            if (cp932) {
                std::ofstream root(fixture.map_path, std::ios::binary | std::ios::trunc);
                root << root_before;
            }
            {
                std::ofstream map(source_path, std::ios::binary | std::ios::trunc);
                map << before;
            }
            const auto read_disk = [&] {
                std::ifstream input(source_path, std::ios::binary);
                return std::string(std::istreambuf_iterator<char>(input),
                                   std::istreambuf_iterator<char>());
            };
            MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0,
                                            KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
            check(handle.value != nullptr, "raw object-key fixture loads");
            if (!handle.value) continue;
            KvMapSnapshot snapshot{};
            if (!kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                      &snapshot, sizeof(snapshot))) {
                check(false, "raw object-key baseline snapshot");
                continue;
            }
            const KvRowMetadata* metadata = nullptr;
            switch (test.family) {
            case 0:
                if (snapshot.structure_puts && test.row < snapshot.structure_put_count)
                    metadata = &snapshot.structure_puts[test.row].metadata;
                break;
            case 1:
                if (snapshot.station_puts && test.row < snapshot.station_put_count)
                    metadata = &snapshot.station_puts[test.row].metadata;
                break;
            case 2:
                if (snapshot.signal_puts && test.row < snapshot.signal_put_count)
                    metadata = &snapshot.signal_puts[test.row].metadata;
                break;
            case 3:
                if (snapshot.repeaters && test.row < snapshot.repeater_count)
                    metadata = &snapshot.repeaters[test.row].metadata;
                break;
            case 4:
                if (snapshot.structure_betweens && test.row < snapshot.structure_between_count)
                    metadata = &snapshot.structure_betweens[test.row].metadata;
                break;
            }
            if (!metadata || !snapshot.source_files ||
                metadata->source_file_index >= snapshot.source_file_count) {
                check(false, "raw object-key target and source metadata are present");
                continue;
            }
            const std::string edit_id = map_string(snapshot, metadata->edit_id);
            const std::string hash = map_string(snapshot,
                snapshot.source_files[metadata->source_file_index].source_hash);
            UpdateBatch update(edit_id, hash, test.value, test.field);
            const std::string expected = encode_newlines(test.expected);
            std::string expected_bytes = before;
            if (std::string_view(test.field) != "distance") {
                const std::string original = encode_newlines(test.statement);
                const size_t position = expected_bytes.find(original);
                if (position == std::string::npos) {
                    check(false, "raw object-key fixture contains its original statement");
                    continue;
                }
                expected_bytes.replace(position, original.size(), expected);
            }
            const auto source_matches = [&] {
                const char* source = kv_get_source_text(handle.value, source_path.u8string().c_str());
                const bool matched = source && std::string_view(source).find(expected) !=
                    std::string_view::npos;
                kv_free_string(source);
                return matched;
            };
            KvEditReportSnapshot report{};
            check(kv_edit_dry_run_typed(handle.value, &update.batch, &report, sizeof(report)) &&
                      report.ok && report.full_reparse_ok,
                  "raw object-key dry run");
            const bool applied = kv_edit_apply_to_memory_typed(
                handle.value, &update.batch, &report, sizeof(report)) && report.ok &&
                report.full_reparse_ok && report.non_target_changed_count == 0;
            check(applied, "raw object-key Apply succeeds");
            check(source_matches(), test.expected);
            check(read_disk() == before, "raw object-key Apply leaves disk unchanged");
            KvEditTargetSnapshot target{};
            check(kv_get_edit_target_typed(handle.value, utf8_view(edit_id),
                                          &target, sizeof(target)) != 0,
                  "raw object-key Apply retains stable identity");
            check(kv_edit_reset_memory(handle.value) != 0,
                  "raw object-key reset succeeds");
            check(kv_edit_apply_to_memory_typed(handle.value, &update.batch,
                                               &report, sizeof(report)) && report.ok,
                  "raw object-key reapply succeeds");
            const bool committed = kv_edit_commit_typed(handle.value, &report, sizeof(report)) && report.ok;
            const auto saved = read_disk();
            check(committed && saved.find(expected) != std::string::npos &&
                      saved.find(non_ascii) != std::string::npos &&
                      (std::string_view(test.field) == "distance" || saved == expected_bytes),
                  "raw object-key commit preserves expressions and encoding");
            if (cp932) {
                std::ifstream input(fixture.map_path, std::ios::binary);
                const std::string root_after{std::istreambuf_iterator<char>(input),
                                             std::istreambuf_iterator<char>()};
                check(root_after == root_before,
                      "included object-key commit changes only the physical child source");
            }
            MapHandle reloaded(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0,
                                              KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
            check(reloaded.value != nullptr, "raw object-key committed source reloads");
        }
    }
}

void section_sparse_bounds_contract() {
    for (const char* method : {"Section.Begin", "Section.BeginNew",
                               "Section.SetSpeedLimit", "Signal.SpeedLimit"}) {
        TempFixture fixture;
        const std::string before = std::string("BveTs Map 2.02:utf-8\n0;\n") +
            method + "(0,1);\n100;\n";
        {
            std::ofstream map(fixture.map_path, std::ios::binary | std::ios::trunc);
            map << before;
        }
        MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0,
                                        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
        check(handle.value != nullptr, "Section sparse fixture load");
        if (!handle.value) continue;
        KvMapSnapshot snapshot{};
        if (!kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                 &snapshot, sizeof(snapshot))) {
            check(false, "Section sparse fixture snapshot");
            continue;
        }
        const KvSectionRow* row = snapshot.section_begin_count && snapshot.section_begins
            ? snapshot.section_begins : snapshot.section_speed_limit_count && snapshot.section_speed_limits
            ? snapshot.section_speed_limits : nullptr;
        if (!row || !snapshot.source_files ||
            row->metadata.source_file_index >= snapshot.source_file_count) {
            check(false, "Section sparse target and source metadata are present");
            continue;
        }
        const std::string id = map_string(snapshot, row->metadata.edit_id);
        const std::string hash = map_string(snapshot,
            snapshot.source_files[row->metadata.source_file_index].source_hash);
        for (const char* invalid : {"values.2", "values.999999"}) {
            MultiFieldUpdateBatch update("section-bounds", id, hash,
                                         {{"values.0", "2"}, {invalid, "3"}});
            KvEditReportSnapshot report{};
            check(kv_edit_dry_run_typed(handle.value, &update.batch, &report, sizeof(report)) &&
                      !report.ok && edit_report_has_error_containing(report, "out of range"),
                  "Section sparse out-of-range dry run is rejected");
            check(kv_edit_apply_to_memory_typed(handle.value, &update.batch, &report, sizeof(report)) &&
                      !report.ok && edit_report_has_error_containing(report, "out of range"),
                  "Section sparse out-of-range Apply is rejected");
            const char* source = kv_get_source_text(handle.value, fixture.path_utf8().c_str());
            check(source && before == source,
                  "Section mixed valid/invalid sparse update is atomic");
            kv_free_string(source);
            check(kv_edit_reset_memory(handle.value) != 0, "Section sparse reset");
        }
        for (const bool resize : {false, true}) {
            MultiFieldUpdateBatch update("section-valid", id, hash,
                resize ? std::vector<std::pair<std::string, std::string>>{
                    {"values.count", "3"}, {"values.0", "0"}, {"values.1", "1"}, {"values.2", "3"}}
                       : std::vector<std::pair<std::string, std::string>>{{"values.1", "3"}});
            KvEditReportSnapshot report{};
            check(kv_edit_apply_to_memory_typed(handle.value, &update.batch, &report, sizeof(report)) &&
                      report.ok && report.full_reparse_ok,
                  "Section valid last index and explicit resize succeed");
            const char* source = kv_get_source_text(handle.value, fixture.path_utf8().c_str());
            const std::string expected = std::string(method) + (resize ? "(0,1,3);" : "(0,3);");
            check(source && std::string_view(source).find(expected) != std::string_view::npos,
                  "Section sparse edit preserves method spelling and requested values");
            kv_free_string(source);
            check(kv_edit_reset_memory(handle.value) != 0, "Section valid update reset");
        }
    }
}

void repeater_section_field_rejection_contract() {
    TempFixture fixture;
    const std::string before = "BveTs Map 2.02:utf-8\n0;\n"
        "Structure.Load('structures.csv');\n"
        "Repeater['rail'].Begin0(0,0,0,25,'pole');\n"
        "Section.Begin(0,1);\n100;\nRepeater['rail'].End();\n";
    {
        std::ofstream map(fixture.map_path, std::ios::binary | std::ios::trunc);
        map << before;
    }
    MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0,
                                    KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    KvMapSnapshot snapshot{};
    if (!handle.value || !kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
            &snapshot, sizeof(snapshot)) || !snapshot.repeater_count || !snapshot.section_begin_count) {
        check(false, "Repeater/Section field rejection fixture loads");
        return;
    }
    const std::string hash = map_string(snapshot,
        snapshot.source_files[snapshot.repeaters[0].metadata.source_file_index].source_hash);
    const std::string repeater = map_string(snapshot, snapshot.repeaters[0].metadata.edit_id);
    const std::string section = map_string(snapshot, snapshot.section_begins[0].metadata.edit_id);
    const auto reject = [&](const std::string& id,
                            std::vector<std::pair<std::string, std::string>> fields,
                            const char* expected) {
        MultiFieldUpdateBatch update("invalid-fields", id, hash, std::move(fields));
        KvEditReportSnapshot report{};
        check(kv_edit_dry_run_typed(handle.value, &update.batch, &report, sizeof(report)) &&
                  !report.ok && edit_report_has_error_containing(report, expected),
              "Repeater/Section invalid fields are rejected by dry run");
        check(kv_edit_apply_to_memory_typed(handle.value, &update.batch, &report, sizeof(report)) &&
                  !report.ok && edit_report_has_error_containing(report, expected),
              "Repeater/Section invalid fields are rejected by Apply");
        const char* source = kv_get_source_text(handle.value, fixture.path_utf8().c_str());
        check(source && before == source, "Repeater/Section invalid fields preserve working text");
        kv_free_string(source);
        std::ifstream disk(fixture.map_path, std::ios::binary);
        check(std::string(std::istreambuf_iterator<char>(disk), {}) == before,
              "Repeater/Section invalid fields preserve disk bytes");
    };
    reject(repeater, {{"span", "1"}, {"unknown", "2"}}, "unsupported Repeater edit field");
    reject(repeater, {{"structureKeys.0", "'pole'"}}, "require structureKeys.count");
    reject(repeater, {{"structureKeys.count", "2"}, {"structureKeys.0", "'pole'"}},
           "missing Repeater structure key field");
    reject(repeater, {{"structureKeys.count", "1"}, {"structureKeys.0", "'pole'"},
                      {"structureKeys.2", "'pole'"}}, "out of range");
    reject(section, {{"values.0", "2"}, {"unknown", "2"}}, "unsupported Section edit field");
    reject(section, {{"values.count", "3"}, {"values.0", "0"}, {"values.1", "1"}},
           "missing Section values field");
    for (const char* method : {"Begin", "BeginNew", "SetSpeedLimit", "Signal.SpeedLimit"}) {
        const bool begin = std::string_view(method) == "Begin" || std::string_view(method) == "BeginNew";
        SimpleInsertBatch insert(fixture.path_utf8(), "section-method-insert",
            {{"rowKind", begin ? "section.begin" : "section.speedLimit"},
             {"method", method}, {"distance", "50"}, {"values.count", "2"},
             {"values.0", "0"}, {"values.1", "1"}});
        KvEditReportSnapshot report{};
        check(kv_edit_dry_run_typed(handle.value, &insert.batch, &report, sizeof(report)) &&
                  report.ok && report.full_reparse_ok && report.non_target_changed_count == 0,
              "Section insertion accepts its explicit method and validates typed values");
        check(kv_edit_apply_to_memory_typed(handle.value, &insert.batch, &report, sizeof(report)) &&
                  report.ok && report.full_reparse_ok,
              "Section insertion with explicit method applies atomically");
        check(kv_edit_reset_memory(handle.value), "Section method insertion resets");
    }
}

void finite_distance_contract() {
    kv_set_log_callback(diagnostic_log_callback);
    for (const bool included : {false, true}) {
      for (const char* expression : {"sqrt(-1)", "1/0", "-1/0"}) {
        TempFixture fixture;
        const auto source_path = included ? fixture.directory / "distance.txt" : fixture.map_path;
        if (included) {
            std::ofstream root(fixture.map_path, std::ios::binary | std::ios::trunc);
            root << "BveTs Map 2.02:utf-8\nInclude 'distance.txt';\n";
        }
        {
            std::ofstream map(source_path, std::ios::binary | std::ios::trunc);
            map << "BveTs Map 2.02:utf-8\n0;\n" << expression << ";\n100;\n";
        }
        {
            std::lock_guard<std::mutex> lock(diagnostic_log_mutex);
            diagnostic_logs.clear();
        }
        MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0,
                                        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
        const char* error = kv_get_last_error();
        check(!handle.value && error && std::string_view(error).find("distance must be finite") !=
                  std::string_view::npos,
              "nonfinite distance is rejected at the distance setter");
        std::lock_guard<std::mutex> lock(diagnostic_log_mutex);
        check(std::none_of(diagnostic_logs.begin(), diagnostic_logs.end(), [](const auto& log) {
                  return log.find("sorting parsed IR") != std::string::npos;
              }), "nonfinite distance never reaches controlpoint sorting");
      }
    }
    kv_set_log_callback(nullptr);
    TempFixture negative;
    {
        std::ofstream map(negative.map_path, std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\n-10;\nCurve.Begin(0);\n100;\n";
    }
    MapHandle handle(kv_load_map_ex(negative.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
    check(handle.value != nullptr, "finite negative-distance compatibility is retained");
}

void patch_sources_preview_contract() {
    TempFixture fixture;
    const std::array<std::string, 4> old_values{{"1", "23456", "7", "89123"}};
    const std::array<std::string, 4> new_values{{"12345", "2", "76543", "8"}};
    const auto statement = [](const std::string& x) {
        return "Structure['pole'].Put(0," + x + ",2,3,0,0,0,0,25);";
    };
    std::string before = "BveTs Map 2.02:utf-8\n0;\nStructure.Load('structures.csv');\n# " +
        std::string(90, 'L') + "\n";
    std::array<size_t, 4> positions{};
    for (size_t index = 0; index < old_values.size(); ++index) {
        positions[index] = before.size();
        before += statement(old_values[index]) + "\n";
    }
    before += "# " + std::string(90, 'R') + "\n100;\n";
    {
        std::ofstream map(fixture.map_path, std::ios::binary | std::ios::trunc);
        map << before;
    }
    MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0,
                                    KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    KvMapSnapshot snapshot{};
    check(handle.value && kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
              &snapshot, sizeof(snapshot)) && snapshot.structure_put_count == 4,
          "patch preview fixture loads");
    if (snapshot.structure_put_count != 4 || !snapshot.structure_puts ||
        !snapshot.source_files || snapshot.structure_puts[0].metadata.source_file_index >=
            snapshot.source_file_count) return;
    std::array<std::string, 4> ids;
    const std::string name = "x";
    const std::string hash = map_string(snapshot,
        snapshot.source_files[snapshot.structure_puts[0].metadata.source_file_index].source_hash);
    std::array<KvEditField, 4> fields{};
    std::array<KvEditChange, 4> changes{};
    for (size_t index = 0; index < ids.size(); ++index) {
        ids[index] = map_string(snapshot, snapshot.structure_puts[index].metadata.edit_id);
        fields[index] = {utf8_view(name), utf8_view(new_values[index])};
        changes[index].change_id = utf8_view(ids[index]);
        changes[index].edit_id = utf8_view(ids[index]);
        changes[index].operation = KV_EDIT_UPDATE;
        changes[index].fields = {static_cast<std::uint64_t>(index), 1};
        changes[index].expected_source_hash = utf8_view(hash);
    }
    const KvEditBatch batch{changes.data(), changes.size(), fields.data(), fields.size()};
    KvEditReportSnapshot report{};
    check(kv_edit_apply_to_memory_typed(handle.value, &batch, &report, sizeof(report)) &&
              report.ok && report.full_reparse_ok && report.preview_snippet_count == 4,
          "patch preview multi-target Apply succeeds");
    std::string expected = before;
    for (size_t preview = 0; preview < 4 && preview < report.preview_snippet_count; ++preview) {
        const size_t index = 3 - preview;
        const size_t begin = positions[index];
        const size_t end = begin + statement(old_values[index]).size();
        const size_t first = begin > 80 ? begin - 80 : 0;
        const size_t last = std::min(expected.size(), end + 80);
        const std::string context = (first ? "..." : "") + expected.substr(first, last - first) +
            (last < expected.size() ? "..." : "");
        check(arena_view(report.string_data, report.string_size,
                         report.preview_snippets[preview].before_text) == context &&
                  arena_view(report.string_data, report.string_size,
                         report.preview_snippets[preview].after_text) == statement(new_values[index]),
              "patch previews retain descending order and the already-edited right context");
        expected.replace(begin, end - begin, statement(new_values[index]));
    }
    const char* source = kv_get_source_text(handle.value, fixture.path_utf8().c_str());
    check(source && expected == source, "patch assembly preserves the complete expected source");
    kv_free_string(source);
    for (const std::string& id : ids) {
        KvEditTargetSnapshot target{};
        check(kv_get_edit_target_typed(handle.value, utf8_view(id), &target, sizeof(target)) != 0,
              "growing and shrinking replacements retain every stable identity");
    }
}

int distance_planning_benchmark(size_t count, bool eof) {
    TempFixture fixture;
    std::ostringstream source;
    source << "BveTs Map 2.02:utf-8\n# preserved source\n";
    for (size_t index = 0; index < count; ++index) source << index * 10 << ";\n";
    source << "DrawDistance.Change(600);\n# preserved tail\n";
    {
        std::ofstream output(fixture.map_path, std::ios::binary | std::ios::trunc);
        output << source.str();
    }
    MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0, KV_LOAD_EDIT_METADATA));
    check(handle.value != nullptr, "distance planning benchmark loads");
    if (!handle.value) return 1;
    const std::string target = std::to_string(eof ? count * 10 + 5 : count * 5 + 5);
    SimpleInsertBatch insert(fixture.path_utf8(), "distance-plan-insert",
        {{"rowKind", "drawDistance.change"}, {"distance", target}, {"value", "500"}});
    std::vector<double> planning_samples, total_samples;
    kv_set_log_callback(diagnostic_log_callback);
    for (size_t iteration = 0; iteration < 6; ++iteration) {
        {
            std::lock_guard<std::mutex> lock(diagnostic_log_mutex);
            diagnostic_logs.clear();
        }
        KvEditReportSnapshot report{};
        const auto start = std::chrono::steady_clock::now();
        const bool ok = kv_edit_dry_run_typed(handle.value, &insert.batch, &report, sizeof(report)) &&
            report.ok && report.full_reparse_ok && report.insert_count == 1 &&
            report.non_target_changed_count == 0 && report.resolution_request_count == 0;
        const double elapsed = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start).count();
        check(ok, "large distance insertion validates without changing other semantics");
        double planning_ms = -1.0;
        {
            std::lock_guard<std::mutex> lock(diagnostic_log_mutex);
            const std::string key = " plan.prepare_ms=";
            for (const std::string& log : diagnostic_logs) {
                if (log.find("dll.dry_run outcome=success") == std::string::npos) continue;
                const auto begin = log.find(key);
                if (begin != std::string::npos) planning_ms = std::stod(log.substr(begin + key.size()));
            }
        }
        check(planning_ms >= 0, "distance planning stage timing exists");
        if (iteration) {
            planning_samples.push_back(planning_ms);
            total_samples.push_back(elapsed);
        }
    }
    kv_set_log_callback(nullptr);
    KvEditReportSnapshot applied{};
    check(kv_edit_apply_to_memory_typed(handle.value, &insert.batch, &applied, sizeof(applied)) &&
              applied.ok && applied.full_reparse_ok,
          "large distance insertion applies to working copy");
    KvMapSnapshot snapshot{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION, &snapshot, sizeof(snapshot)) &&
              snapshot.draw_distance_count == 2,
          "large distance insertion creates exactly one row");
    check(kv_edit_reset_memory(handle.value) != 0, "large distance insertion resets");
    std::ifstream original(fixture.map_path, std::ios::binary);
    check(std::string(std::istreambuf_iterator<char>(original), {}) == source.str(),
          "large distance insertion preserves disk bytes");
    std::sort(planning_samples.begin(), planning_samples.end());
    std::sort(total_samples.begin(), total_samples.end());
    PROCESS_MEMORY_COUNTERS memory{};
    memory.cb = sizeof(memory);
    const bool memory_available = GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory)) != 0;
    std::cout << "DISTANCE_PLAN_RESULT anchors=" << count << " target=" << (eof ? "eof" : "middle")
              << " samples=5 planning_median_ms=" << planning_samples[2]
              << " planning_p95_ms=" << planning_samples.back()
              << " total_median_ms=" << total_samples[2] << " total_p95_ms=" << total_samples.back()
              << " memory_available=" << memory_available << " peak_working_set=" << memory.PeakWorkingSetSize
              << " result=" << (failures ? "FAIL" : "PASS") << '\n';
    return failures == 0 ? 0 : 1;
}

int patch_sources_benchmark(size_t repetitions) {
    kv_set_log_callback(diagnostic_log_callback);
    for (size_t count : {100u, 1000u, 10000u}) {
        TempFixture fixture;
        {
            std::ofstream map(fixture.map_path, std::ios::binary | std::ios::trunc);
            map << "BveTs Map 2.02:utf-8\n0;\nStructure.Load('structures.csv');\n";
            for (size_t index = 0; index < count; ++index) {
                map << "Structure['pole'].Put(0,1,2,3,0,0,0,0,25);\n";
            }
            map << "100;\n";
        }
        MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0,
                                        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
        KvMapSnapshot snapshot{};
        if (!handle.value || !kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                &snapshot, sizeof(snapshot)) || snapshot.structure_put_count != count ||
            !snapshot.structure_puts || !snapshot.source_files ||
            snapshot.structure_puts[0].metadata.source_file_index >= snapshot.source_file_count) {
            check(false, "patch benchmark fixture load");
            break;
        }
        std::vector<std::string> ids;
        ids.reserve(count);
        for (size_t index = 0; index < count; ++index) {
            ids.push_back(map_string(snapshot, snapshot.structure_puts[index].metadata.edit_id));
        }
        const std::string hash = map_string(snapshot, snapshot.source_files[
            snapshot.structure_puts[0].metadata.source_file_index].source_hash);
        const std::string name = "x";
        const std::string value = "123.456";
        std::vector<KvEditField> fields(count, {utf8_view(name), utf8_view(value)});
        std::vector<KvEditChange> changes(count);
        for (size_t index = 0; index < count; ++index) {
            changes[index].change_id = utf8_view(ids[index]);
            changes[index].edit_id = utf8_view(ids[index]);
            changes[index].operation = KV_EDIT_UPDATE;
            changes[index].fields = {static_cast<std::uint64_t>(index), 1};
            changes[index].expected_source_hash = utf8_view(hash);
        }
        const KvEditBatch batch{changes.data(), static_cast<std::uint64_t>(count),
                                fields.data(), static_cast<std::uint64_t>(count)};
        std::vector<double> samples;
        for (size_t iteration = 0; iteration <= repetitions; ++iteration) {
            {
                std::lock_guard<std::mutex> lock(diagnostic_log_mutex);
                diagnostic_logs.clear();
            }
            KvEditReportSnapshot report{};
            if (!kv_edit_dry_run_typed(handle.value, &batch, &report, sizeof(report)) ||
                !report.ok || !report.full_reparse_ok ||
                report.update_count != static_cast<int>(count)) {
                check(false, "patch benchmark full batch validates");
                break;
            }
            double patch_ms = -1.0;
            {
                std::lock_guard<std::mutex> lock(diagnostic_log_mutex);
                const std::string key = " plan.patch_sources_ms=";
                for (const std::string& log : diagnostic_logs) {
                    if (log.find("dll.dry_run outcome=success") == std::string::npos) continue;
                    const size_t begin = log.find(key);
                    if (begin != std::string::npos) patch_ms = std::stod(log.substr(begin + key.size()));
                }
            }
            check(patch_ms >= 0.0, "patch benchmark stage sample exists");
            if (patch_ms < 0.0) break;
            if (iteration != 0) samples.push_back(patch_ms);
            std::cout << "PATCH_BENCH_SAMPLE count=" << count << " iteration=" << iteration
                      << " warmup=" << (iteration == 0) << " patch_ms=" << patch_ms << '\n';
        }
        if (samples.size() == repetitions) {
            std::sort(samples.begin(), samples.end());
            const size_t middle = samples.size() / 2;
            const double median = samples.size() % 2 ? samples[middle]
                : (samples[middle - 1] + samples[middle]) / 2.0;
            const size_t p95 = (samples.size() * 95 + 99) / 100 - 1;
            std::cout << "PATCH_BENCH_RESULT count=" << count << " samples=" << samples.size()
                      << " median_ms=" << median << " p95_ms=" << samples[p95]
                      << " build=Debug profile=edit operation=dry_run stage=plan.patch_sources\n";
        }
    }
    kv_set_log_callback(nullptr);
    return failures == 0 ? 0 : 1;
}

void pretrain_edit_contract() {
    struct EncodingCase {
        const char* header;
        const char* newline;
        int utf16; // 0 = byte encoding, 1 = LE, 2 = BE
        const char* bom;
        const char* comment;
    };
    const EncodingCase encodings[] = {
        {"utf-8", "\n", 0, "", u8"日本"},
        {"utf-8", "\r\n", 0, "\xef\xbb\xbf", u8"日本"},
        {"cp932", "\r\n", 0, "", "\x93\xfa\x96\x7b"},
        {"utf-16le", "\r\n", 1, "\xff\xfe", "preserve"},
        {"utf-16be", "\r\n", 2, "\xfe\xff", "preserve"},
        {"utf-8", "\r", 0, "", u8"日本"},
    };
    for (const EncodingCase& encoding : encodings) {
        TempFixture fixture;
        const auto child = fixture.directory / "pretrain.txt";
        const std::string child_path = child.u8string();
        const std::string root = "BveTs Map 2.02:utf-8\n$pass='13:00:00';\n"
            "include 'pretrain.txt';\n0;\nCurve.SetGauge(1.067);\n";
        std::string decoded = std::string("BveTs Map 2.02:") + encoding.header + "\n" +
            "# " + encoding.comment + "\n100;\n"
            "pReTrAiN.PaSs($pass); // keep expression\n"
            "PreTrain.Pass(46800 + 0.25);\nBeacon.Put(1,2,3);\n"
            "200;\nPreTrain.Pass('25:01:02');\n300;\n";
        std::string source;
        for (const char ch : decoded) {
            if (ch == '\n') source += encoding.newline;
            else source += ch;
        }
        const auto encode = [&](const std::string& text) {
            std::string bytes = encoding.bom;
            for (const char ch : text) {
                if (encoding.utf16 == 2) bytes += '\0';
                bytes += ch;
                if (encoding.utf16 == 1) bytes += '\0';
            }
            return bytes;
        };
        const auto read = [](const std::filesystem::path& path) {
            std::ifstream input(path, std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(input), {});
        };
        const auto write = [](const std::filesystem::path& path, const std::string& bytes) {
            std::ofstream output(path, std::ios::binary | std::ios::trunc);
            output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        };
        const std::string before = encode(source);
        write(fixture.map_path, root);
        write(child, before);
        MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0,
                                      KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
        check(handle.value != nullptr, "PreTrain encoded Include loads");
        if (!handle.value) continue;
        const auto snapshot = [&]() {
            KvMapSnapshot result{};
            check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                      &result, sizeof(result)) != 0, "PreTrain snapshot");
            return result;
        };
        const auto memory = [&]() {
            const char* raw = kv_get_source_text(handle.value, child_path.c_str());
            const std::string result = raw ? raw : "";
            kv_free_string(raw);
            return result;
        };
        KvMapSnapshot baseline = snapshot();
        check(baseline.pretrain_count == 3, "PreTrain same-distance Include rows");
        if (baseline.pretrain_count != 3) continue;
        std::vector<std::string> ids;
        for (std::uint64_t i = 0; i < baseline.pretrain_count; ++i) {
            ids.push_back(map_string(baseline, baseline.pretrains[i].metadata.edit_id));
        }
        const std::string hash = map_string(baseline, baseline.source_files[
            baseline.pretrains[0].metadata.source_file_index].source_hash);
        check(!ids[0].empty() && ids[0] != ids[1] && ids[1] != ids[2],
              "PreTrain has distinct stable identities");
        KvEditTargetSnapshot target{};
        check(kv_get_edit_target_typed(handle.value, utf8_view(ids[0]), &target,
                                      sizeof(target)) && target.elements_for_statement == 1 &&
                  arena_view(target.string_data, target.string_size, target.row_kind) ==
                      "preTrain.pass" && target.source.include_stack.count > 0,
              "PreTrain exposes editable Include provenance");
        const auto apply = [&](const KvEditBatch& batch) {
            KvEditReportSnapshot report{};
            const bool ok = kv_edit_apply_to_memory_typed(handle.value, &batch,
                &report, sizeof(report)) && report.ok && report.full_reparse_ok &&
                report.non_target_changed_count == 0;
            if (!ok) {
                for (std::uint64_t i = 0; i < report.blocking_error_count; ++i) {
                    std::cerr << arena_view(report.string_data, report.string_size,
                                          report.blocking_errors[i]) << '\n';
                }
            }
            return ok;
        };
        UpdateBatch move(ids[0], hash, "200", "distance");
        check(apply(move.batch), "PreTrain distance move applies");
        check(memory().find("pReTrAiN.PaSs($pass);") != std::string::npos,
              "PreTrain distance-only edit preserves expression and spelling");
        check(kv_edit_reset_memory(handle.value) != 0, "PreTrain distance reset");

        UpdateBatch numeric(ids[0], hash, "46800.5", "passTime");
        KvEditReportSnapshot dry{};
        check(kv_edit_dry_run_typed(handle.value, &numeric.batch, &dry, sizeof(dry)) &&
                  dry.ok && dry.full_reparse_ok, "PreTrain numeric dry run");
        check(apply(numeric.batch), "PreTrain clock to seconds Apply");
        KvMapSnapshot numeric_snapshot = snapshot();
        check(numeric_snapshot.pretrains[0].pass_time.kind == KV_VALUE_NUMBER &&
                  numeric_snapshot.pretrains[0].pass_time.number_value == 46800.5,
              "PreTrain clock to seconds retains numeric type");
        UpdateBatch clock(ids[0], hash, "25:01:03", "passTime");
        check(apply(clock.batch), "PreTrain repeated Apply accepts baseline hash");
        KvMapSnapshot clock_snapshot = snapshot();
        check(clock_snapshot.pretrains[0].pass_time.kind == KV_VALUE_STRING &&
                  map_string(clock_snapshot, clock_snapshot.pretrains[0].pass_time.string_value) ==
                      "25:01:03", "PreTrain seconds to clock retains string type");
        const std::string valid_memory = memory();
        for (const char* bad : {"", "null", "NaN", "inf", "1e999", "12:60:00",
                               "12:00:60", "1:02:03", "12:00", "'12:00:00'",
                               "12:00:00;Beacon.Put(1,2,3)", "$pass", "46800+1"}) {
            UpdateBatch invalid(ids[0], hash, bad, "passTime");
            KvEditReportSnapshot report{};
            check(!kv_edit_apply_to_memory_typed(handle.value, &invalid.batch,
                        &report, sizeof(report)) || !report.ok,
                  "PreTrain invalid update rejected");
            SimpleInsertBatch invalid_insert(child_path, "pretrain-invalid",
                {{"rowKind", "preTrain.pass"}, {"distance", "100"}, {"passTime", bad}});
            check(!kv_edit_dry_run_typed(handle.value, &invalid_insert.batch,
                        &report, sizeof(report)) || !report.ok,
                  "PreTrain invalid insert rejected");
            check(memory() == valid_memory, "PreTrain rejection leaves working copy intact");
        }
        UpdateBatch wrong_field(ids[0], hash, "1", "bogus");
        check(!apply(wrong_field.batch), "PreTrain unknown field rejected");
        SimpleEditBatch remove(ids[1], KV_EDIT_DELETE, hash);
        check(apply(remove.batch), "PreTrain delete after repeated Apply");
        check(snapshot().pretrain_count == 2, "PreTrain deletes only selected same-distance row");
        for (const auto& item : {std::make_pair("pretrain-clock", "01:02:03"),
                                 std::make_pair("pretrain-seconds", "3723.5")}) {
            SimpleInsertBatch insert(child_path, item.first,
                {{"rowKind", "preTrain.pass"}, {"distance", "100"},
                 {"passTime", item.second}});
            check(apply(insert.batch), "PreTrain official form insert");
        }
        const std::string inserted_id = "pretrain-seconds";
        UpdateBatch inserted_edit(inserted_id, hash, "3724.5", "passTime");
        check(apply(inserted_edit.batch), "PreTrain inserted row can be edited");
        check(snapshot().pretrain_count == 4, "PreTrain update/delete/insert row count");
        check(read(child) == before && read(fixture.map_path) == root,
              "PreTrain Apply never writes source files");
        KvEditReportSnapshot saved{};
        check(kv_edit_commit_typed(handle.value, &saved, sizeof(saved)) &&
                  saved.ok && saved.full_reparse_ok, "PreTrain Save succeeds");
        const std::string committed = read(child);
        check(committed.compare(0, std::string(encoding.bom).size(), encoding.bom) == 0 &&
                  committed.find(encode(std::string("# ") + encoding.comment +
                      encoding.newline).substr(std::string(encoding.bom).size())) !=
                      std::string::npos && read(fixture.map_path) == root,
              "PreTrain Save preserves encoding BOM comment newline and parent");
        MapHandle reloaded(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0,
                                        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
        KvMapSnapshot reload{};
        check(reloaded.value && kv_get_map_snapshot(reloaded.value, KV_MAP_SNAPSHOT_VERSION,
                  &reload, sizeof(reload)) && reload.pretrain_count == 4 &&
                  reload.beacon_count == 1, "PreTrain saved rows survive fresh reload");
        KvMapSnapshot current = snapshot();
        const std::string current_hash = map_string(current, current.source_files[
            current.pretrains[0].metadata.source_file_index].source_hash);
        const std::string current_id = map_string(current, current.pretrains[0].metadata.edit_id);
        UpdateBatch conflict(current_id, current_hash, "999", "passTime");
        check(apply(conflict.batch), "PreTrain prepares guarded Save");
        const std::string external = committed + encode(
            std::string("# external") + encoding.newline).substr(std::string(encoding.bom).size());
        write(child, external);
        KvEditReportSnapshot rejected{};
        check((!kv_edit_commit_typed(handle.value, &rejected, sizeof(rejected)) ||
                   !rejected.ok) && read(child) == external,
              "PreTrain Save rejects disk conflict without overwriting it");
    }
}

void other_train_edit_contract() {
    const auto write = [](const std::filesystem::path& path, const std::string& bytes) {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    };
    const auto read = [](const std::filesystem::path& path) {
        std::ifstream input(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input), {});
    };
    for (const bool cp932 : {false, true}) {
        TempFixture fixture;
        const auto child = fixture.directory / "events.txt";
        const std::string child_path = child.u8string();
        const std::string root = "BveTs Map 2.02:utf-8\n"
            "0; Curve.SetGauge(1.067);\n"
            "$train='Reverse'; $clock='8:13:30'; $brake=2;\n"
            "Train[$train].Load('train.txt','0',-1);\n"
            "Train.Add('Clock','train.txt','0',1);\n"
            "Train['Seconds'].Load('train.txt','0',1);\n"
            "include 'events.txt';\n500; Beacon.Put(1,0,0);\n";
        const std::string header = cp932 ? "BveTs Map 2.02:shift_jis" :
            "\xef\xbb\xbf" "BveTs Map 2.02:utf-8";
        const std::string comment = cp932 ? "# \x93\xfa\x96\x7b" : u8"# 日本";
        const std::string before = header + "\r\n" + comment + "\r\n"
            "100;\r\ntRaIn[$train].EnAbLe($clock); // enable comment\r\n"
            "150;\r\nTrain[$train].Stop($brake, // dwell comment\r\n"
            "60, (1 + 1), 70); // stop comment\r\n"
            "Train[$train].Stop(2,0,2,45);\r\n"
            "250;\r\nTrain[$train].Stop(2,30,2,55);\r\n300;\r\n";
        write(fixture.map_path, root);
        write(child, before);
        write(fixture.directory / "train.txt", "BveTs Train 1.01:utf-8\n");

        const std::string path = fixture.path_utf8();
        constexpr auto edit_profile = KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA;
        MapHandle handle(kv_load_map_ex(path.c_str(), 25.0, edit_profile));
        KvMapSnapshot baseline{};
        const bool loaded = handle.value && kv_get_map_snapshot(
            handle.value, KV_MAP_SNAPSHOT_VERSION, &baseline, sizeof(baseline)) &&
            baseline.other_train_definition_count == 3 &&
            baseline.other_train_enable_count == 1 && baseline.other_train_stop_count == 3;
        check(loaded, "other-train encoded Include loads with missing enables and zero-stop trains");
        if (!loaded) continue;
        check(baseline.other_train_definitions[0].direction.number_value == -1,
              "other-train reverse definition survives parsing");
        const std::string enable = map_string(baseline, baseline.other_train_enables[0].metadata.edit_id);
        const std::string stop = map_string(baseline, baseline.other_train_stops[0].metadata.edit_id);
        const std::string same_distance = map_string(
            baseline, baseline.other_train_stops[1].metadata.edit_id);
        const std::string hash = map_string(baseline,
            baseline.source_files[baseline.other_train_stops[0].metadata.source_file_index].source_hash);
        check(!enable.empty() && !stop.empty() && !same_distance.empty() && stop != same_distance,
              "other-train stable IDs distinguish stops at the same mileage");
        for (const auto& target_case : {std::make_pair(enable, "otherTrain.enable"),
                                       std::make_pair(stop, "otherTrain.stop")}) {
            KvEditTargetSnapshot target{};
            check(kv_get_edit_target_typed(handle.value, utf8_view(target_case.first),
                                           &target, sizeof(target)) &&
                      target.source.include_stack.count >= 2 &&
                      arena_view(target.string_data, target.string_size, target.row_kind) ==
                          target_case.second,
                  "other-train edit target exposes kind and Include provenance");
        }
        const auto memory = [&]() {
            const char* raw = kv_get_source_text(handle.value, child_path.c_str());
            const std::string result = raw ? raw : "";
            kv_free_string(raw);
            return result;
        };
        const auto apply = [&](const KvEditBatch& batch) {
            KvEditReportSnapshot report{};
            const bool ok = kv_edit_apply_to_memory_typed(handle.value, &batch, &report,
                sizeof(report)) && report.ok && report.full_reparse_ok &&
                report.non_target_changed_count == 0;
            if (!ok) {
                for (std::uint64_t i = 0; i < report.blocking_error_count; ++i) {
                    std::cerr << arena_view(report.string_data, report.string_size,
                                            report.blocking_errors[i]) << '\n';
                }
            }
            return ok;
        };
        UpdateBatch move(enable, hash, "250", "distance");
        check(apply(move.batch) && memory().find("tRaIn[$train].EnAbLe($clock);") != std::string::npos,
              "other-train mileage move preserves the source statement and expressions");
        check(kv_edit_reset_memory(handle.value), "other-train reset restores the encoded Include baseline");

        UpdateBatch seconds(enable, hash, "29611.5", "time");
        UpdateBatch dwell(stop, hash, "61", "stopTime");
        check(apply(seconds.batch), "other-train enable clock changes to numeric seconds");
        check(apply(dwell.batch), "other-train stop update uses the saved baseline hash");
        const std::string edited = memory();
        check(edited.find("tRaIn[$train].EnAbLe(29611.5); // enable comment") != std::string::npos &&
                  edited.find("Stop($brake, // dwell comment") != std::string::npos &&
                  edited.find("61, (1 + 1), 70); // stop comment") != std::string::npos,
              "other-train parameter edits preserve the key and untouched argument text");
        SimpleEditBatch remove(same_distance, KV_EDIT_DELETE, hash);
        check(apply(remove.batch) && memory().find("Stop(2,0,2,45)") == std::string::npos,
              "other-train delete affects the selected same-mileage stop");
        SimpleInsertBatch clock(child_path, "add-clock",
            {{"rowKind", "otherTrain.enable"}, {"trainKey", "Clock"},
             {"distance", "250"}, {"time", "9:00:00"}});
        SimpleInsertBatch numeric(child_path, "add-seconds",
            {{"rowKind", "otherTrain.enable"}, {"trainKey", "Seconds"},
             {"distance", "250"}, {"time", "950.25"}});
        SimpleInsertBatch new_stop(child_path, "add-stop",
            {{"rowKind", "otherTrain.stop"}, {"trainKey", "Clock"}, {"distance", "250"},
             {"decelerate", "1.5"}, {"stopTime", "0"}, {"accelerate", "2"}, {"speed", "45"}});
        check(apply(clock.batch) && apply(numeric.batch) && apply(new_stop.batch),
              "other-train creates both enable forms and a first stop");
        check(read(child) == before && read(fixture.map_path) == root,
              "other-train memory Apply leaves physical sources intact");
        KvEditReportSnapshot saved{};
        check(kv_edit_commit_typed(handle.value, &saved, sizeof(saved)) &&
                  saved.ok && saved.full_reparse_ok && saved.changed_file_count == 1,
              "other-train Save writes one physical source");
        const std::string committed = read(child);
        check(committed.find(header + "\r\n" + comment + "\r\n") == 0 &&
                  committed.find("Train['Clock'].Enable('09:00:00');\r\n") != std::string::npos &&
                  committed.find("Train['Seconds'].Enable(950.25);\r\n") != std::string::npos &&
                  read(fixture.map_path) == root,
              "other-train writeback preserves encoding, BOM, line endings and parent");

        MapHandle reloaded(kv_load_map_ex(path.c_str(), 25.0, edit_profile));
        KvMapSnapshot snapshot{};
        check(reloaded.value && kv_get_map_snapshot(
                  reloaded.value, KV_MAP_SNAPSHOT_VERSION, &snapshot, sizeof(snapshot)) &&
                  snapshot.other_train_enable_count == 3 && snapshot.other_train_stop_count == 3 &&
                  snapshot.other_train_enables[0].time.kind == KV_VALUE_NUMBER &&
                  snapshot.other_train_enables[0].time.number_value == 29611.5 &&
                  snapshot.other_train_stops[0].stop_time.number_value == 61 &&
                  snapshot.beacon_count == 1,
              "other-train source values and the non-target beacon survive reload");
    }
}

void creator_message_contract() {
    const auto write = [](const std::filesystem::path& path, const std::string& bytes) {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    };
    const auto read = [](const std::filesystem::path& path) {
        std::ifstream input(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input), {});
    };
    const auto snapshot = [](void* handle) {
        KvMapSnapshot value{};
        check(kv_get_map_snapshot(handle, KV_MAP_SNAPSHOT_VERSION, &value, sizeof(value)) != 0,
              "creator message typed snapshot");
        validate_arrays(value);
        return value;
    };
    const auto memory = [](void* handle, const std::string& path) {
        const char* raw = kv_get_source_text(handle, path.c_str());
        const std::string value = raw ? raw : "";
        kv_free_string(raw);
        return value;
    };
    const auto apply = [](void* handle, const KvEditBatch& batch) {
        KvEditReportSnapshot report{};
        const bool ok = kv_edit_apply_to_memory_typed(handle, &batch, &report, sizeof(report)) &&
            report.ok && report.full_reparse_ok && report.non_target_changed_count == 0;
        if (!ok) {
            for (std::uint64_t i = 0; i < report.blocking_error_count; ++i) {
                std::cerr << arena_view(report.string_data, report.string_size,
                                       report.blocking_errors[i]) << '\n';
            }
        }
        return ok;
    };
    TempFixture fixture;
    const auto child = fixture.directory / "creator-child.txt";
    const std::string child_path = child.u8string();
    const std::string literal = "  creator \"quoted\" \\path # //  ";
    const std::string child_before = "BveTs Map 2.02:utf-8\r\n\r\n"
        " \t//--kme--message-from-creator:\"" + literal + "\"  \t\r\n"
        "//--kme--message-from-creator:\"\"\r\n"
        "//--kme--message-from-creator:\"duplicate\"\r\n"
        "//--kme--message-from-creator:\"duplicate\"\r\n";
    const std::string root_before = "BveTs Map 2.02:utf-8\n"
        "//--kme--message-from-creator:\"root\"\n"
        "$fake='first\n//--kme--message-from-creator:\"in string\"\nlast';\n"
        "# //--kme--message-from-creator:\"hash comment\"\n"
        "0; //--kme--message-from-creator:\"inline\"\n"
        "//--kme--message-from-creator:\"missing quote\n"
        "//--KME--message-from-creator:\"wrong case\"\n"
        "Include 'Creator-child.txt';\nInclude 'creator-child.txt';\n"
        "0; Beacon.Put(1,2,3);\n100;\n";
    write(fixture.map_path, root_before);
    write(child, child_before);
    for (const std::uint32_t profile : {KV_LOAD_PREVIEW,
                                        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA}) {
        MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0, profile));
        check(handle.value != nullptr, "creator message profile loads");
        if (!handle.value) continue;
        const auto value = snapshot(handle.value);
        check(value.creator_message_count == 5,
              "creator message lexer ignores strings, inline comments and malformed markers; Includes deduplicate");
        if (value.creator_message_count != 5) continue;
        check(map_string(value, value.creator_messages[1].content) == literal &&
                  value.creator_messages[1].line == 3 &&
                  map_string(value, value.creator_messages[1].file_path).find("Creator-child.txt") != std::string::npos &&
                  map_string(value, value.creator_messages[2].content).empty(),
              "creator message preserves literal content and original display path casing");
        check(value.beacon_count == 1 && value.beacons[0].type.number_value == 1,
              "creator messages do not alter map element semantics");
        if (!(profile & KV_LOAD_EDIT_METADATA)) {
            check(value.creator_messages[0].metadata.edit_id.length == 0,
                  "creator messages are available without edit metadata");
            continue;
        }
        const std::string id = map_string(value, value.creator_messages[1].metadata.edit_id);
        const std::string hash = map_string(value, value.source_files[
            value.creator_messages[1].metadata.source_file_index].source_hash);
        check(!id.empty(), "creator message has stable editable identity");
        KvEditTargetSnapshot target{};
        check(kv_get_edit_target_typed(handle.value, utf8_view(id), &target, sizeof(target)) &&
                  target.elements_for_statement == 1 && target.source.line == 3,
              "creator message source target metadata");
        UpdateBatch update(id, hash, "  changed \"inside\" \\literal  ", "content");
        KvEditReportSnapshot dry{};
        check(kv_edit_dry_run_typed(handle.value, &update.batch, &dry, sizeof(dry)) && dry.ok,
              "creator message update dry run");
        check(apply(handle.value, update.batch), "creator message duplicate Include update applies once");
        auto changed = snapshot(handle.value);
        check(changed.creator_message_count == 5 &&
                  map_string(changed, changed.creator_messages[1].content) == "  changed \"inside\" \\literal  " &&
                  map_string(changed, changed.creator_messages[1].metadata.edit_id) == id &&
                  memory(handle.value, child_path).find("\"  \t\r\n") != std::string::npos &&
                  read(child) == child_before,
              "creator message update keeps identity, outside whitespace and disk bytes");
        UpdateBatch repeated(id, hash, "second", "content");
        check(apply(handle.value, repeated.batch), "creator message repeated Apply uses disk baseline hash");
        UpdateBatch stale(id, "invalid-disk-hash", "blocked", "content");
        KvEditReportSnapshot stale_report{};
        check(!kv_edit_dry_run_typed(handle.value, &stale.batch, &stale_report, sizeof(stale_report)) ||
                  !stale_report.ok, "creator message stale source hash is rejected");
        SimpleEditBatch erase(id, KV_EDIT_DELETE, hash);
        check(apply(handle.value, erase.batch), "creator message deletion from repeated Include");
        check(snapshot(handle.value).creator_message_count == 4 && read(child) == child_before,
              "creator message delete is physical and memory-only");
        check(kv_edit_reset_memory(handle.value), "creator message Reset");
        auto restored = snapshot(handle.value);
        check(restored.creator_message_count == 5 &&
                  map_string(restored, restored.creator_messages[1].metadata.edit_id) == id,
              "creator message Reset restores content and identity");
        std::vector<std::string> include_ids;
        for (std::uint64_t i = 0; i < restored.statement_count; ++i) {
            if (map_string(restored, restored.statements[i].statement_kind) == "Include") {
                include_ids.push_back(map_string(restored, restored.statements[i].edit_id));
            }
        }
        check(include_ids.size() == 2, "creator message repeated Include fixture");
        if (include_ids.size() == 2) {
            const std::string no_hash;
            SimpleEditBatch remove_first(include_ids[0], KV_EDIT_DELETE, no_hash);
            check(apply(handle.value, remove_first.batch), "removing first case-varied Include preserves physical messages");
            const auto one_include = snapshot(handle.value);
            check(one_include.creator_message_count == 5 &&
                      map_string(one_include, one_include.creator_messages[1].file_path).find("creator-child.txt") != std::string::npos,
                  "physical messages retain the surviving Include display path casing");
            std::string remaining;
            for (std::uint64_t i = 0; i < one_include.statement_count; ++i) {
                if (map_string(one_include, one_include.statements[i].statement_kind) == "Include")
                    remaining = map_string(one_include, one_include.statements[i].edit_id);
            }
            SimpleEditBatch remove_last(remaining, KV_EDIT_DELETE, no_hash);
            check(apply(handle.value, remove_last.batch), "removing final Include removes physical messages");
            check(snapshot(handle.value).creator_message_count == 1,
                  "only root message survives removal of final Include");
            check(kv_edit_reset_memory(handle.value), "creator message Include Reset");
        }
        for (const std::string invalid : {std::string("x\ny"), std::string("x\ry"),
                                          std::string("x\0y", 3)}) {
            UpdateBatch bad(id, hash, invalid, "content");
            KvEditReportSnapshot report{};
            check(!kv_edit_dry_run_typed(handle.value, &bad.batch, &report, sizeof(report)) || !report.ok,
                  "creator message rejects line and NUL injection");
        }
    }

    {
        const auto ordered_child = fixture.directory / "creator-order-child.txt";
        write(ordered_child, "BveTs Map 2.02:utf-8\n"
            "//--kme--message-from-creator:\"child first\"\n$n=$n+1;\n");
        const std::string ordered_root = "BveTs Map 2.02:utf-8\n"
            "$n=0; $file='creator-order-child.txt';\nInclude $file;\n"
            "//--kme--message-from-creator:\"parent after expression Include\"\n"
            "Include 'creator-order-child.txt';\n"
            "//--kme--message-from-creator:\"parent after literal Include\"\n"
            "$last=$n; $n; Beacon.Put(1,2,$n);\n";
        write(fixture.map_path, ordered_root);
        for (const std::uint32_t profile : {KV_LOAD_PREVIEW,
                                            KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA}) {
            MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0, profile));
            check(handle.value != nullptr, "creator message expanded Include order fixture loads");
            if (!handle.value) continue;
            const auto value = snapshot(handle.value);
            const auto semantics_preserved = [](const KvMapSnapshot& current) {
                bool final_variable = false;
                for (std::uint64_t i = 0; i < current.variable_assignment_count; ++i) {
                    const auto& assignment = current.variable_assignments[i];
                    if (map_string(current, assignment.normalized_name) == "last") {
                        final_variable = assignment.value.kind == KV_VALUE_NUMBER &&
                            assignment.value.number_value == 2;
                    }
                }
                return final_variable && current.beacon_count == 1 &&
                    current.beacons[0].distance == 2 &&
                    current.beacons[0].send_data.number_value == 2;
            };
            const bool ordered = value.creator_message_count == 3 &&
                map_string(value, value.creator_messages[0].content) == "child first" &&
                map_string(value, value.creator_messages[1].content) == "parent after expression Include" &&
                map_string(value, value.creator_messages[2].content) == "parent after literal Include" &&
                value.creator_messages[0].order < value.creator_messages[1].order &&
                value.creator_messages[1].order < value.creator_messages[2].order;
            check(ordered && semantics_preserved(value),
                  "creator messages follow expanded Include order and preserve expression and variable semantics");
            if (!ordered || !(profile & KV_LOAD_EDIT_METADATA)) continue;
            const std::string id = map_string(value, value.creator_messages[1].metadata.edit_id);
            const std::string no_hash;
            UpdateBatch update(id, no_hash, "changed parent message", "content");
            check(apply(handle.value, update.batch),
                  "creator message after Include Apply proves unchanged non-target semantics");
            const auto updated = snapshot(handle.value);
            check(updated.creator_message_count == 3 && semantics_preserved(updated) &&
                      map_string(updated, updated.creator_messages[1].metadata.edit_id) == id &&
                      map_string(updated, updated.creator_messages[1].content) == "changed parent message" &&
                      read(fixture.map_path) == ordered_root,
                  "creator message after Include retains order, identity and memory-only Apply");
        }
    }

    for (const std::string suffix : {std::string(""), std::string("\r\n0;\r\n100;\r\n"),
                                    std::string("\r\n\r\n0;\r\n100;\r\n"),
                                    std::string("\r\n\r\n//--kme--message-from-creator:\"existing\"\r\n0;\r\n100;\r\n")}) {
        const std::string original = "BveTs Map 2.02:utf-8" + suffix;
        write(fixture.map_path, original);
        MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0, KV_LOAD_EDIT_METADATA));
        check(handle.value != nullptr, "creator message header variant loads");
        if (!handle.value) continue;
        SimpleInsertBatch first(fixture.path_utf8(), "creator-first", {{"rowKind", "creator.message"}, {"content", "first"}});
        SimpleInsertBatch second(fixture.path_utf8(), "creator-second", {{"rowKind", "creator.message"}, {"content", "second"}});
        std::array<KvEditChange, 2> changes{first.change, second.change};
        std::vector<KvEditField> fields = first.fields;
        changes[1].fields.offset = fields.size();
        fields.insert(fields.end(), second.fields.begin(), second.fields.end());
        const KvEditBatch batch{changes.data(), changes.size(), fields.data(), fields.size()};
        check(apply(handle.value, batch), "creator message same-batch header insert");
        const std::string working = memory(handle.value, fixture.path_utf8());
        const std::string nl = suffix.empty() ? "\n" : "\r\n";
        const bool existing = suffix.find("existing") != std::string::npos;
        const std::string expected_prefix = "BveTs Map 2.02:utf-8" + nl + nl +
            (existing ? "//--kme--message-from-creator:\"existing\"" + nl : "") +
            "//--kme--message-from-creator:\"first\"" + nl +
            "//--kme--message-from-creator:\"second\"" + nl;
        check(working.rfind(expected_prefix, 0) == 0 && read(fixture.map_path) == original,
              "creator message header blank reuse and batch order preserve disk");
        const std::string first_id = "creator-first";
        const std::string no_hash;
        UpdateBatch update_insert(first_id, no_hash, "edited", "content");
        check(apply(handle.value, update_insert.batch), "creator message unsaved insert remains editable");
        SimpleEditBatch delete_insert(second.change_id, KV_EDIT_DELETE, no_hash);
        check(apply(handle.value, delete_insert.batch), "creator message unsaved insert can be deleted");
        SimpleInsertBatch third(fixture.path_utf8(), "creator-third", {{"rowKind", "creator.message"}, {"content", "third"}});
        check(apply(handle.value, third.batch), "creator message later creation appends to top block");
        const std::string final_text = memory(handle.value, fixture.path_utf8());
        check(final_text.find("edited\"") < final_text.find("third\""),
              "creator message subsequent insert retains creation order");
        KvEditReportSnapshot committed{};
        check(kv_edit_commit_typed(handle.value, &committed, sizeof(committed)) && committed.ok,
              "creator message Save commits validated source");
        check(read(fixture.map_path) == final_text, "creator message Save bytes equal working copy");
        MapHandle reload(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0, KV_LOAD_EDIT_METADATA));
        check(reload.value && snapshot(reload.value).creator_message_count == (existing ? 3u : 2u),
              "creator message Save survives reload");
    }

    const std::string header = "BveTs Map 2.02:utf-8\r\n";
    const std::string old_message = "//--kme--message-from-creator:\"existing\"";
    const std::string new_message = "//--kme--message-from-creator:\"new\"\r\n";
    const std::vector<std::pair<std::string, std::string>> header_edges = {
        {header, header + "\r\n" + new_message},
        {header + " \t", header + " \t\r\n" + new_message},
        {header + " \t\r\n0;", header + " \t\r\n" + new_message + "0;"},
        {header + old_message, header + "\r\n" + old_message + "\r\n" + new_message},
        {header + old_message + "\r\n0;", header + "\r\n" + old_message + "\r\n" + new_message + "0;"},
        {header + "\r\n" + old_message, header + "\r\n" + old_message + "\r\n" + new_message},
    };
    for (const auto& edge : header_edges) {
        write(fixture.map_path, edge.first);
        MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0, KV_LOAD_EDIT_METADATA));
        check(handle.value != nullptr, "creator message header edge loads");
        if (!handle.value) continue;
        SimpleInsertBatch insert(fixture.path_utf8(), "creator-edge",
            {{"rowKind", "creator.message"}, {"content", "new"}});
        check(apply(handle.value, insert.batch), "creator message header edge Apply");
        check(memory(handle.value, fixture.path_utf8()) == edge.second && read(fixture.map_path) == edge.first,
              "creator message preserves blank whitespace, unterminated lines and old top-block order");
    }
    {
        write(fixture.map_path, "BveTs Map 2.02:utf-8");
        MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0, KV_LOAD_EDIT_METADATA));
        check(handle.value != nullptr, "creator message mixed insert fixture load");
        if (handle.value) {
            SimpleInsertBatch light(fixture.path_utf8(), "creator-light",
                {{"rowKind", "light.ambient"}, {"distance", "0"}, {"red", "0.1"}, {"green", "0.2"}, {"blue", "0.3"}});
            SimpleInsertBatch message(fixture.path_utf8(), "creator-mixed",
                {{"rowKind", "creator.message"}, {"content", "first"}});
            std::array<KvEditChange, 2> changes{light.change, message.change};
            std::vector<KvEditField> fields = light.fields;
            changes[1].fields.offset = fields.size();
            fields.insert(fields.end(), message.fields.begin(), message.fields.end());
            const KvEditBatch batch{changes.data(), changes.size(), fields.data(), fields.size()};
            check(apply(handle.value, batch), "creator message and Light shared-offset insertion");
            const std::string working = memory(handle.value, fixture.path_utf8());
            check(working.rfind("BveTs Map 2.02:utf-8\n\n//--kme--message-from-creator:\"first\"\nLight.Ambient", 0) == 0 &&
                      snapshot(handle.value).light_ambient_count == 1,
                  "creator message stays at header while mixed Light semantics validate");
        }
    }

    struct Encoding { const char* name; const char* nl; int utf16; const char* bom; };
    for (const Encoding encoding : {Encoding{"utf-8", "\n", 0, ""},
             Encoding{"utf-8", "\r\n", 0, "\xef\xbb\xbf"},
             Encoding{"cp932", "\r\n", 0, ""}, Encoding{"utf-16le", "\r\n", 1, "\xff\xfe"},
             Encoding{"utf-16be", "\r\n", 2, "\xfe\xff"}, Encoding{"utf-8", "\r", 0, ""}}) {
        const std::string decoded = std::string("BveTs Map 2.02:") + encoding.name + encoding.nl +
            "0;" + encoding.nl + "100;" + encoding.nl;
        const auto encode = [&](const std::string& ascii) {
            std::string bytes = encoding.bom;
            for (const char ch : ascii) {
                if (encoding.utf16 == 2) bytes += '\0';
                bytes += ch;
                if (encoding.utf16 == 1) bytes += '\0';
            }
            return bytes;
        };
        const std::string before = encode(decoded);
        write(fixture.map_path, before);
        MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0, KV_LOAD_EDIT_METADATA));
        check(handle.value != nullptr, "creator message encoded fixture load");
        if (!handle.value) continue;
        if (std::string(encoding.name) == "cp932") {
            SimpleInsertBatch unrepresentable(fixture.path_utf8(), "creator-unrepresentable",
                {{"rowKind", "creator.message"}, {"content", u8"\U0001f680"}});
            KvEditReportSnapshot report{};
            check(!kv_edit_dry_run_typed(handle.value, &unrepresentable.batch, &report, sizeof(report)) || !report.ok,
                  "creator message blocks content outside original encoding");
            check(read(fixture.map_path) == before, "creator message rejected encoding preserves disk");
        }
        SimpleInsertBatch insert(fixture.path_utf8(), "creator-encoded",
            {{"rowKind", "creator.message"}, {"content", "encoding"}});
        check(apply(handle.value, insert.batch), "creator message encoded insert Apply");
        const std::string working = memory(handle.value, fixture.path_utf8());
        KvEditReportSnapshot report{};
        check(kv_edit_commit_typed(handle.value, &report, sizeof(report)) && report.ok,
              "creator message encoded Save");
        check(read(fixture.map_path) == encode(working),
              "creator message preserves encoding, BOM and line endings byte for byte");
    }
}

void edit_batch_input_contract() {
    TempFixture fixture;
    const auto path = fixture.path_utf8();
    MapHandle map(kv_load_map_ex(path.c_str(), 25.0, KV_LOAD_EDIT_METADATA));
    check(map.value != nullptr, "edit batch input fixture loads");
    if (!map.value) return;

    const auto insert = [&](const char* kind) {
        return SimpleInsertBatch(path, "deduplicated-message",
            {{"rowKind", kind}, {"content", "typed edit batch"}});
    };
    auto first = insert("creator.message");
    const auto duplicate = [&](const SimpleInsertBatch& other) {
        std::vector<KvEditField> fields = first.fields;
        fields.insert(fields.end(), other.fields.begin(), other.fields.end());
        KvEditChange changes[] = {first.change, other.change};
        changes[1].fields.offset = first.fields.size();
        const KvEditBatch batch{changes, 2, fields.data(), fields.size()};
        KvEditReportSnapshot report{};
        check(kv_edit_dry_run_typed(map.value, &batch, &report, sizeof(report)) != 0,
              "duplicate edit batch returns a report");
        return report;
    };
    const auto identical = duplicate(first);
    check(identical.ok && identical.full_reparse_ok && identical.insert_count == 1,
          "identical edit entries collapse before full reparse");
    const auto check_conflict = [&](const SimpleInsertBatch& other, const char* message) {
        const auto report = duplicate(other);
        check(!report.ok && edit_report_has_error_prefix(
            report, "conflicting duplicate editId in one edit batch"), message);
    };
    check_conflict(insert("include"), "different insert row kinds conflict");
    SimpleInsertBatch paired(path, "deduplicated-message",
        {{"rowKind", "creator.message"}, {"content", "typed edit batch"}, {"repeaterPairId", "pair"}});
    check_conflict(paired, "different Repeater pair identities conflict");
    auto confirmed = insert("creator.message");
    confirmed.change.flags = KV_EDIT_CHANGE_CONFIRM_REPEATER_CHANGE_POINT;
    check_conflict(confirmed, "different Repeater confirmation flags conflict");
    const std::string left_key = "a\nb", left_boundary = "c";
    const std::string right_key = "a", right_boundary = "b\nc";
    auto unambiguous = insert("creator.message");
    first.change.distance_resolution_key = utf8_view(left_key);
    first.change.distance_boundary_token = utf8_view(left_boundary);
    unambiguous.change.distance_resolution_key = utf8_view(right_key);
    unambiguous.change.distance_boundary_token = utf8_view(right_boundary);
    check_conflict(unambiguous, "line breaks cannot alias adjacent duplicate-comparison fields");

    SimpleInsertBatch duplicate_field(path, "duplicate-field",
        {{"rowKind", "creator.message"}, {"content", "a"}, {"content", "b"}});
    KvEditReportSnapshot report{};
    check(!kv_edit_dry_run_typed(map.value, &duplicate_field.batch, &report, sizeof(report)) &&
          std::string_view(kv_get_last_error()).find("duplicate field: content") != std::string_view::npos,
          "duplicate typed field names are rejected at the ABI boundary");
    auto raw = insert("structure.put");
    const std::string replacement = "Structure['pole'].Put0(0,0,0);";
    raw.change.replacement_statement = utf8_view(replacement);
    check(kv_edit_dry_run_typed(map.value, &raw.batch, &report, sizeof(report)) &&
          !report.ok && edit_report_has_error_prefix(report, "edit change failed for") &&
          report.preview_snippet_count == 0 && !report.full_reparse_ok,
          "raw map insert cannot bypass structured validation");
}

void working_copy_disk_baseline_contract() {
    TempFixture fixture;
    const auto child = fixture.directory / "guard-child.txt";
    const std::string bytes = "BveTs Map 2.02:utf-8\r\n50;\r\nStructure['pole'].Put(0,1,0,0,0,0,0,0,0);\r\n";
    const auto write = [](const std::filesystem::path& path, const std::string& text) {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << text;
        file.close();
        if (!file) throw std::runtime_error("could not write disk-baseline fixture");
    };
    write(fixture.map_path, "BveTs Map 2.02:utf-8\r\nStructure.Load('structures.csv');\r\ninclude 'guard-child.txt';\r\n");
    write(child, bytes);

    const auto path = fixture.path_utf8();
    MapHandle map(kv_load_map_ex(path.c_str(), 25.0, KV_LOAD_EDIT_METADATA));
    KvMapSnapshot baseline{};
    if (!kv_get_map_snapshot(map.value, KV_MAP_SNAPSHOT_VERSION, &baseline, sizeof(baseline)) ||
        baseline.structure_put_count != 1) {
        check(false, "disk-baseline fixture has one included Structure.Put");
        return;
    }
    const auto& metadata = baseline.structure_puts[0].metadata;
    const std::string id = map_string(baseline, metadata.edit_id);
    const std::string hash = map_string(baseline, baseline.source_files[metadata.source_file_index].source_hash);
    const auto read = [&] {
        std::ifstream file(child, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(file), {});
    };
    KvEditReportSnapshot report{};
    const auto apply = [&](const std::string& value, const std::string& expected) {
        UpdateBatch edit(id, expected, value);
        return kv_edit_apply_to_memory_typed(map.value, &edit.batch, &report, sizeof(report)) != 0 && report.ok;
    };
    check(apply("2", hash) && apply("3", hash) && read() == bytes,
          "repeated Include Apply accepts its disk baseline and leaves disk bytes intact");
    KvEditTargetSnapshot target{};
    if (!kv_get_edit_target_typed(map.value, utf8_view(id), &target, sizeof(target))) {
        check(false, "Include target remains available after repeated Apply");
        return;
    }
    const std::string working_hash(arena_view(target.string_data, target.string_size, target.source_hash));
    check(working_hash != hash &&
          arena_view(target.string_data, target.string_size, target.expected_source_hash) == hash,
          "working-copy sourceHash differs from the disk expectedSourceHash");
    check(!apply("4", working_hash) &&
          edit_report_has_error_prefix(report, "source file changed externally"),
          "working-copy hash cannot substitute for the disk baseline");
    const std::string external = bytes + "# external edit\r\n";
    write(child, external);
    check(!apply("5", hash) && edit_report_has_error_prefix(report, "source file changed externally") &&
          !apply("5", "") && edit_report_has_error_prefix(report, "source file changed externally"),
          "external Include changes block Apply with explicit and default baselines");
    check(kv_edit_commit_typed(map.value, &report, sizeof(report)) && !report.ok && read() == external,
          "external Include changes block Save and preserve outside edits");
    check(!kv_edit_reset_memory(map.value) &&
          std::string_view(kv_get_last_error()).find("full Reload is required") != std::string_view::npos,
          "Revert requires a full Reload after an external Include change");

    MapHandle reloaded(kv_load_map_ex(path.c_str(), 25.0, KV_LOAD_EDIT_METADATA));
    const bool reloaded_baseline =
        kv_get_map_snapshot(reloaded.value, KV_MAP_SNAPSHOT_VERSION, &baseline, sizeof(baseline)) &&
          baseline.structure_put_count == 1 && baseline.structure_puts[0].x == 1.0 &&
          read() == external;
    check(reloaded_baseline, "Reload sees the external Include baseline");
    if (!reloaded_baseline) return;
    UpdateBatch fresh(map_string(baseline, baseline.structure_puts[0].metadata.edit_id), "", "6");
    check(kv_edit_apply_to_memory_typed(reloaded.value, &fresh.batch, &report, sizeof(report)) && report.ok &&
          kv_edit_commit_typed(reloaded.value, &report, sizeof(report)) && report.ok &&
          read().find("Put(0,6,0,0,0,0,0,0,0);\r\n# external edit\r\n") != std::string::npos,
          "Save after Reload uses the fresh Include baseline and preserves the external comment");
}

int edit_contract() {
    edit_batch_input_contract();
    working_copy_disk_baseline_contract();
    creator_message_contract();
    pretrain_edit_contract();
    other_train_edit_contract();
    untouched_object_key_contract();
    section_sparse_bounds_contract();
    repeater_section_field_rejection_contract();
    patch_sources_preview_contract();
    distance_resolution_reason_contract();
    distance_placement_lifecycle_contract();
    distance_boundary_recovery_contract();
    distance_tail_batch_contract();
    distance_repeated_include_compatible_contract();
    distance_tail_include_environment_contract();
    legacy_fog_non_target_contract();
    legacy_fog_edit_contract();
    other_track_key_argument_layout_contract();
    signal_list_append_layout_contract();
    resource_list_comment_contract();
    signal_list_column_shape_contract();
    signal_list_multiple_glare_contract();
    multiline_statement_removal_contract();
    include_transition_pair_contract();
    include_insert_contract();
    empty_submap_insert_contract();
    include_insert_repeated_source_contract();
    include_delete_contract();
    include_diamond_delete_contract();
    include_variable_dependency_blocks_deletion_contract();
    include_replace_contract();
    resource_list_replace_contract();
    resource_list_insert_contract();
    resource_list_content_insert_contract();
    staged_resource_list_workflow_contract();
    include_replace_variable_dependency_blocks_contract();
    line_ending_edit_contract();
    repeater_linkage_boundary_contract();
    other_track_key_edit_contract();
    repeater_key_edit_contract();
    repeater_insert_contract();
    curve_parameter_edit_contract();
    curve_interpolate_edit_contract();
    own_track_insert_contract();
    other_track_insert_contract();
    environment_argument_shape_edit_contract();
    sound3d_edit_contract();
    light_insertion_anchor_contract();
    light_edit_contract();
    TempFixture fixture;
    check_coordinate_offset_method_conversions(fixture.path_utf8());
    MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0,
                                    KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    check(handle.value != nullptr, "edit load");
    if (!handle.value) return failures;
    KvMapSnapshot baseline{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &baseline, sizeof(baseline)) != 0,
          "edit baseline snapshot");
    validate_map(baseline, true);
    check(baseline.structure_put_count >= 2, "editable rows present");
    if (baseline.structure_put_count == 0) return failures;
    const KvStructurePutRow& row = baseline.structure_puts[0];
    const std::string edit_id = map_string(baseline, row.metadata.edit_id);
    check(!edit_id.empty(), "edit id present");
    check(row.metadata.source_file_index < baseline.source_file_count, "source index");
    if (row.metadata.source_file_index >= baseline.source_file_count) return failures;
    const KvSourceFileRow& source = baseline.source_files[row.metadata.source_file_index];
    const std::string source_hash = map_string(baseline, source.source_hash);
    const std::string source_path = map_string(baseline, source.file_path);
    check(baseline.repeater_count == 3, "Repeater trim fixture rows present");
    if (baseline.repeater_count != 3) return failures;
    const std::string trim_edit_id =
        map_string(baseline, baseline.repeaters[1].metadata.edit_id);
    const std::string trim_end_edit_id =
        map_string(baseline, baseline.repeaters[2].metadata.edit_id);

    check(baseline.other_track_change_count == 2,
          "other-track editable rows present");
    if (baseline.other_track_change_count >= 1) {
        const KvOtherTrackChangeRow& other = baseline.other_track_changes[0];
        const std::string other_edit_id =
            map_string(baseline, other.metadata.edit_id);
        const KvSourceFileRow& other_source =
            baseline.source_files[other.metadata.source_file_index];
        const std::string other_source_hash = map_string(baseline, other_source.source_hash);
        const auto check_parameter = [&](const char* field, const char* value,
                                         bool expected, const char* description) {
            UpdateBatch candidate(other_edit_id, other_source_hash, value, field);
            KvEditReportSnapshot report{};
            check(kv_edit_dry_run_typed(handle.value, &candidate.batch, &report, sizeof(report)) &&
                  (report.ok != 0) == expected, description);
        };
        check_parameter("parameter01", "0", false, "leading-zero same-value update is rejected");
        check_parameter("parameter01", "4.25", false, "leading-zero changed value is rejected");
        check_parameter("parameter999999999999999999999999", "4.25", false,
                        "unrepresentable other-track parameter index is rejected");
        UpdateBatch other_update(
            other_edit_id, other_source_hash, "4.25", "parameter0");
        KvEditReportSnapshot other_report{};
        {
            std::lock_guard<std::mutex> lock(diagnostic_log_mutex);
            diagnostic_logs.clear();
        }
        kv_set_log_callback(diagnostic_log_callback);
        check(kv_edit_apply_to_memory_typed(
                  handle.value, &other_update.batch, &other_report,
                  sizeof(other_report)) != 0 && other_report.ok &&
                  other_report.non_target_changed_count == 0,
              "other-track parameter apply-to-memory");
        kv_set_log_callback(nullptr);
        {
            std::lock_guard<std::mutex> lock(diagnostic_log_mutex);
            check(std::any_of(diagnostic_logs.begin(), diagnostic_logs.end(), [](const auto& log) {
                return log.find("edit timing: dll.apply outcome=success") != std::string::npos &&
                    log.find("validation.non_targets_count=1") != std::string::npos &&
                    log.find("plan.distance_index_") == std::string::npos &&
                    log.find("plan.physical_distance_index_") == std::string::npos;
            }), "coordinate edit validates semantics without constructing distance indices");
            diagnostic_logs.clear();
        }
        bool layout_preserved = false;
        for (std::uint64_t i = 0; i < other_report.preview_snippet_count; ++i) {
            const std::string_view after = arena_view(
                other_report.string_data, other_report.string_size,
                other_report.preview_snippets[i].after_text);
            layout_preserved = layout_preserved ||
                after.find("Position(4.25, 0);") !=
                    std::string_view::npos;
        }
        check(layout_preserved,
              "other-track writeback preserves untouched argument layout");
        KvMapSnapshot other_applied{};
        check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                  &other_applied, sizeof(other_applied)) != 0,
              "other-track applied snapshot");
        const KvOtherTrackChangeRow* applied_other = nullptr;
        for (std::uint64_t i = 0; i < other_applied.other_track_change_count; ++i) {
            if (map_string(other_applied,
                           other_applied.other_track_changes[i].metadata.edit_id) ==
                other_edit_id) {
                applied_other = &other_applied.other_track_changes[i];
                break;
            }
        }
        check(applied_other && applied_other->parameters.count == 2 &&
                  other_applied.values[
                      applied_other->parameters.offset].kind == KV_VALUE_NUMBER &&
                  nearly_equal(other_applied.values[
                      applied_other->parameters.offset].number_value, 4.25),
              "other-track value and stable identity");
        check(kv_edit_reset_memory(handle.value) != 0,
              "other-track parameter reset");
        baseline = {};
        check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                  &baseline, sizeof(baseline)) != 0,
              "other-track reset refreshes borrowed snapshot view");
        UpdateBatch other_distance_update(
            other_edit_id, map_string(baseline,
                baseline.source_files[
                    baseline.other_track_changes[0].metadata.source_file_index]
                    .source_hash),
            "25", "distance");
        KvEditReportSnapshot distance_report{};
        kv_set_log_callback(diagnostic_log_callback);
        check(kv_edit_apply_to_memory_typed(
                  handle.value, &other_distance_update.batch, &distance_report,
                  sizeof(distance_report)) != 0 && distance_report.ok &&
                  distance_report.full_reparse_ok,
              "other-track distance apply-to-memory");
        kv_set_log_callback(nullptr);
        {
            std::lock_guard<std::mutex> lock(diagnostic_log_mutex);
            check(std::any_of(diagnostic_logs.begin(), diagnostic_logs.end(), [](const auto& log) {
                return log.find("edit timing: dll.apply outcome=success") != std::string::npos &&
                    log.find("plan.distance_index_count=1") != std::string::npos;
            }), "distance move constructs one shared distance index");
            diagnostic_logs.clear();
        }
        KvMapSnapshot moved{};
        check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                  &moved, sizeof(moved)) != 0 &&
                  moved.other_track_change_count == 2 &&
                  nearly_equal(moved.other_track_changes[0].distance, 25.0),
              "other-track distance movement and committed-row mapping");
        check(kv_edit_reset_memory(handle.value) != 0,
              "other-track distance reset");
        baseline = {};
        check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                  &baseline, sizeof(baseline)) != 0,
              "other-track distance reset refreshes borrowed snapshot view");
    }

    KvEditTargetSnapshot target{};
    check(kv_get_edit_target_typed(handle.value, utf8_view(edit_id),
                                   &target, sizeof(target)) != 0,
          "typed target");
    check(target.version == KV_EDIT_TARGET_SNAPSHOT_VERSION &&
              target.structure_size == sizeof(KvEditTargetSnapshot),
          "target ABI contract");
    check(arena_view(target.string_data, target.string_size, target.edit_id) == edit_id &&
              arena_view(target.string_data, target.string_size, target.row_kind) ==
                  "structure.put",
          "target identity");
    check(span_valid(target.source.include_stack, target.string_ref_count),
          "target include stack");

    KvEditReportSnapshot report{};
    KvEditBatch missing{};
    missing.change_count = 1;
    check(!kv_edit_dry_run_typed(handle.value, &missing, &report, sizeof(report)),
          "missing change array rejected");
    UpdateBatch update(edit_id, source_hash, "7");
    update.change.fields = KvSpan{1, 1};
    check(!kv_edit_dry_run_typed(handle.value, &update.batch, &report, sizeof(report)),
          "out-of-bounds field span rejected");
    update.change.fields = KvSpan{0, 1};

    check(baseline.station_list_count == 1, "Station.List fixture row present");
    if (baseline.station_list_count == 1) {
        const KvStationListRow& station_row = baseline.station_list[0];
        const std::string station_edit_id =
            map_string(baseline, station_row.metadata.edit_id);
        check(station_row.metadata.source_file_index < baseline.source_file_count,
              "Station.List source index");
        if (station_row.metadata.source_file_index < baseline.source_file_count) {
            const KvSourceFileRow& station_source =
                baseline.source_files[station_row.metadata.source_file_index];
            const std::string station_source_hash =
                map_string(baseline, station_source.source_hash);
            const std::string station_source_path =
                map_string(baseline, station_source.file_path);
            KvEditTargetSnapshot station_target{};
            check(kv_get_edit_target_typed(handle.value, utf8_view(station_edit_id),
                                           &station_target, sizeof(station_target)) != 0 &&
                      station_target.elements_for_statement == 1,
                  "Station.List target maps to one editable element");

            UpdateBatch station_name_update(
                station_edit_id, station_source_hash, "Edited//Literal", "stationName");
            KvEditReportSnapshot station_name_report{};
            check(kv_edit_apply_to_memory_typed(
                      handle.value, &station_name_update.batch,
                      &station_name_report, sizeof(station_name_report)) != 0 &&
                      station_name_report.ok,
                  "Station.List name apply-to-memory");
            KvMapSnapshot station_name_snapshot{};
            check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                      &station_name_snapshot,
                                      sizeof(station_name_snapshot)) != 0,
                  "Station.List name snapshot");
            const KvStationListRow* edited_station =
                find_station_list_row(station_name_snapshot, station_edit_id);
            check(edited_station &&
                      map_string(station_name_snapshot, edited_station->fields[1]) == "Edited//Literal",
                  "Station.List name value");
            const char* station_source_text =
                kv_get_source_text(handle.value, station_source_path.c_str());
            check(station_source_text &&
                      std::string_view(station_source_text).find(
                          "STA,\"Edited//Literal\",09:00,09:01,30,15,1,20,100,arr.wav,dep.wav,1,0,"
                          "legacy-a,legacy-b // keep station comment") !=
                          std::string_view::npos,
                  "Station.List preserves trailing fields and inline comment");
            kv_free_string(station_source_text);
            check(kv_edit_reset_memory(handle.value) != 0,
                  "Station.List name reset");

            MultiFieldUpdateBatch station_numeric_clear(
                "typed-contract-station-numeric-defaults", station_edit_id,
                station_source_hash,
                {{"stoppageTime", ""}, {"signalFlag", ""},
                 {"alightingTime", ""}, {"passengers", ""},
                 {"doorReopen", ""}, {"stuckInDoor", ""}});
            KvEditReportSnapshot station_numeric_report{};
            check(kv_edit_apply_to_memory_typed(
                      handle.value, &station_numeric_clear.batch,
                      &station_numeric_report,
                      sizeof(station_numeric_report)) != 0 &&
                      station_numeric_report.ok &&
                      station_numeric_report.full_reparse_ok &&
                      station_numeric_report.non_target_changed_count == 0,
                  "Station.List numeric clear apply-to-memory");
            KvMapSnapshot station_numeric_snapshot{};
            check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                      &station_numeric_snapshot,
                                      sizeof(station_numeric_snapshot)) != 0,
                  "Station.List numeric clear snapshot");
            const KvStationListRow* numeric_default_station =
                find_station_list_row(station_numeric_snapshot, station_edit_id);
            check(numeric_default_station &&
                      map_string(station_numeric_snapshot,
                                 numeric_default_station->fields[0]) == "STA" &&
                      map_string(station_numeric_snapshot,
                                 numeric_default_station->fields[1]) == "Original" &&
                      map_string(station_numeric_snapshot,
                                 numeric_default_station->fields[2]) == "09:00" &&
                      map_string(station_numeric_snapshot,
                                 numeric_default_station->fields[3]) == "09:01" &&
                      map_string(station_numeric_snapshot,
                                 numeric_default_station->fields[4]) == "0" &&
                      map_string(station_numeric_snapshot,
                                 numeric_default_station->fields[5]) == "15" &&
                      map_string(station_numeric_snapshot,
                                 numeric_default_station->fields[6]) == "0" &&
                      map_string(station_numeric_snapshot,
                                 numeric_default_station->fields[7]) == "0" &&
                      map_string(station_numeric_snapshot,
                                 numeric_default_station->fields[8]) == "0" &&
                      map_string(station_numeric_snapshot,
                                 numeric_default_station->fields[9]) == "arr.wav" &&
                      map_string(station_numeric_snapshot,
                                 numeric_default_station->fields[10]) == "dep.wav" &&
                      map_string(station_numeric_snapshot,
                                 numeric_default_station->fields[11]) == "0" &&
                      map_string(station_numeric_snapshot,
                                 numeric_default_station->fields[12]) == "0",
                  "Station.List numeric clear keeps non-target fields and normalizes all defaults");
            const char* numeric_source_text =
                kv_get_source_text(handle.value, station_source_path.c_str());
            check(numeric_source_text &&
                      std::string_view(numeric_source_text).find(
                          "STA,Original,09:00,09:01,0,15,0,0,0,arr.wav,dep.wav,0,0,"
                          "legacy-a,legacy-b // keep station comment") !=
                          std::string_view::npos,
                  "Station.List numeric clear preserves trailing fields and inline comment");
            kv_free_string(numeric_source_text);
            check(kv_edit_reset_memory(handle.value) != 0,
                  "Station.List numeric clear reset");

            const std::string station_move_template =
                "STA,Move,09:00,09:01,,15,,,,arr.wav,dep.wav,,";
            MultiFieldUpdateBatch station_move_template_update(
                "typed-contract-station-move-defaults", station_edit_id,
                station_source_hash,
                {{"stationKey", "STA"}, {"stationName", "Move"},
                 {"arrivalTime", "09:00"}, {"depertureTime", "09:01"},
                 {"stoppageTime", ""}, {"defaultTime", "15"},
                 {"signalFlag", ""}, {"alightingTime", ""},
                 {"passengers", ""}, {"arrivalSoundKey", "arr.wav"},
                 {"depertureSoundKey", "dep.wav"}, {"doorReopen", ""},
                 {"stuckInDoor", ""}});
            station_move_template_update.change.replacement_statement =
                utf8_view(station_move_template);
            KvEditReportSnapshot station_move_report{};
            check(kv_edit_apply_to_memory_typed(
                      handle.value, &station_move_template_update.batch,
                      &station_move_report, sizeof(station_move_report)) != 0 &&
                      station_move_report.ok &&
                      station_move_report.full_reparse_ok &&
                      station_move_report.non_target_changed_count == 0,
                  "Station.List move template apply-to-memory");
            const char* move_template_source =
                kv_get_source_text(handle.value, station_source_path.c_str());
            check(move_template_source &&
                      std::string_view(move_template_source).find(
                          "STA,Move,09:00,09:01,0,15,0,0,0,arr.wav,dep.wav,0,0") !=
                          std::string_view::npos,
                  "Station.List move template normalizes blank numeric fields");
            kv_free_string(move_template_source);
            check(kv_edit_reset_memory(handle.value) != 0,
                  "Station.List move template reset");

            UpdateBatch station_key_update(
                station_edit_id, station_source_hash, "STB", "stationKey");
            KvEditReportSnapshot station_key_report{};
            check(kv_edit_apply_to_memory_typed(
                      handle.value, &station_key_update.batch,
                      &station_key_report, sizeof(station_key_report)) != 0 &&
                      station_key_report.ok,
                  "Station.List key apply-to-memory");
            KvMapSnapshot station_key_snapshot{};
            check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                      &station_key_snapshot,
                                      sizeof(station_key_snapshot)) != 0,
                  "Station.List key snapshot");
            const KvStationListRow* renamed_station =
                find_station_list_row(station_key_snapshot, station_edit_id);
            check(renamed_station &&
                      map_string(station_key_snapshot, renamed_station->fields[0]) == "STB",
                  "Station.List key value and stable identity");
            check(kv_edit_reset_memory(handle.value) != 0,
                  "Station.List key reset");

            KvEditReportSnapshot station_save_apply_report{};
            check(kv_edit_apply_to_memory_typed(
                      handle.value, &station_name_update.batch,
                      &station_save_apply_report, sizeof(station_save_apply_report)) != 0 &&
                      station_save_apply_report.ok,
                  "Station.List apply before save");
            KvEditReportSnapshot station_save_report{};
            check(kv_edit_commit_typed(handle.value, &station_save_report,
                                       sizeof(station_save_report)) != 0 &&
                      station_save_report.ok,
                  "Station.List save");
            MapHandle station_reload(kv_load_map_ex(
                fixture.path_utf8().c_str(), 25.0,
                KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
            check(station_reload.value != nullptr, "Station.List reload after save");
            if (station_reload.value) {
                KvMapSnapshot station_reload_snapshot{};
                check(kv_get_map_snapshot(station_reload.value, KV_MAP_SNAPSHOT_VERSION,
                                          &station_reload_snapshot,
                                          sizeof(station_reload_snapshot)) != 0,
                      "Station.List reload snapshot");
                const KvStationListRow* reloaded_station =
                    find_station_list_row(station_reload_snapshot, station_edit_id);
                check(reloaded_station &&
                          map_string(station_reload_snapshot,
                                     reloaded_station->fields[1]) == "Edited//Literal",
                      "Station.List saved value and stable identity");
            }
        }
    }

    KvMapSnapshot signal_baseline{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &signal_baseline, sizeof(signal_baseline)) != 0,
          "Signal aspect baseline snapshot");
    check(signal_baseline.signal_aspect_count == 2,
          "Signal aspect fixture rows present");
    if (signal_baseline.signal_aspect_count >= 1) {
        const KvSignalAspectRow& signal_row = signal_baseline.signal_aspects[0];
        const std::string signal_edit_id =
            map_string(signal_baseline, signal_row.metadata.edit_id);
        check(signal_row.metadata.source_file_index < signal_baseline.source_file_count,
              "Signal aspect source index");
        if (signal_row.metadata.source_file_index < signal_baseline.source_file_count) {
            const KvSourceFileRow& signal_source =
                signal_baseline.source_files[signal_row.metadata.source_file_index];
            const std::string signal_source_hash =
                map_string(signal_baseline, signal_source.source_hash);
            const std::string signal_source_path =
                map_string(signal_baseline, signal_source.file_path);
            UpdateBatch delete_glare(
                signal_edit_id, signal_source_hash, "1", "deleteGlare");
            KvEditReportSnapshot delete_glare_dry_run{};
            check(kv_edit_dry_run_typed(
                      handle.value, &delete_glare.batch,
                      &delete_glare_dry_run, sizeof(delete_glare_dry_run)) != 0 &&
                      delete_glare_dry_run.ok &&
                      delete_glare_dry_run.full_reparse_ok &&
                      delete_glare_dry_run.non_target_changed_count == 0,
                  "Signal aspect glare delete dry-run");
            KvEditReportSnapshot delete_glare_applied{};
            check(kv_edit_apply_to_memory_typed(
                      handle.value, &delete_glare.batch,
                      &delete_glare_applied, sizeof(delete_glare_applied)) != 0 &&
                      delete_glare_applied.ok,
                  "Signal aspect glare delete apply-to-memory");
            KvMapSnapshot glare_applied{};
            check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                      &glare_applied, sizeof(glare_applied)) != 0,
                  "Signal aspect glare delete snapshot");
            const KvSignalAspectRow* glare_deleted =
                find_signal_aspect(glare_applied, signal_edit_id);
            check(glare_deleted &&
                      glare_deleted->metadata.reserved == 2 &&
                      glare_deleted->structure_keys.count ==
                          glare_deleted->metadata.reserved,
                  "Signal aspect glare rows removed with stable identity");
            const char* signal_source_text =
                kv_get_source_text(handle.value, signal_source_path.c_str());
            check(signal_source_text &&
                      std::string_view(signal_source_text).find(
                          "aspectA,main1,main2") != std::string_view::npos &&
                      std::string_view(signal_source_text).find(
                          "aspectB,mainB") != std::string_view::npos &&
                      std::string_view(signal_source_text).find(
                          ",glare1,glare2") == std::string_view::npos,
                  "Signal aspect glare delete preserves the next logical row");
            kv_free_string(signal_source_text);
            check(kv_edit_reset_memory(handle.value) != 0,
                  "Signal aspect glare delete reset");

            KvEditReportSnapshot delete_glare_save_apply{};
            check(kv_edit_apply_to_memory_typed(
                      handle.value, &delete_glare.batch,
                      &delete_glare_save_apply, sizeof(delete_glare_save_apply)) != 0 &&
                      delete_glare_save_apply.ok,
                  "Signal aspect glare delete apply before save");
            KvEditReportSnapshot delete_glare_save{};
            check(kv_edit_commit_typed(handle.value, &delete_glare_save,
                                       sizeof(delete_glare_save)) != 0 &&
                      delete_glare_save.ok,
                  "Signal aspect glare delete save");
            MapHandle signal_reload(kv_load_map_ex(
                fixture.path_utf8().c_str(), 25.0,
                KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
            check(signal_reload.value != nullptr,
                  "Signal aspect glare delete reload after save");
            if (signal_reload.value) {
                KvMapSnapshot signal_reload_snapshot{};
                check(kv_get_map_snapshot(
                          signal_reload.value, KV_MAP_SNAPSHOT_VERSION,
                          &signal_reload_snapshot,
                          sizeof(signal_reload_snapshot)) != 0,
                      "Signal aspect glare delete reload snapshot");
                const KvSignalAspectRow* reloaded_signal =
                    find_signal_aspect_key(signal_reload_snapshot, "aspectA");
                check(reloaded_signal &&
                          reloaded_signal->structure_keys.count ==
                              reloaded_signal->metadata.reserved,
                      "Signal aspect glare delete saved value");
            }
        }
    }

    RepeaterTrimBatch trim(trim_edit_id, trim_end_edit_id, source_hash);
    check(kv_edit_dry_run_typed(handle.value, &trim.batch,
                                &report, sizeof(report)) != 0,
          "Repeater trim dry-run call");
    validate_report(report);
    check(report.ok && report.update_count == 1 && report.delete_count == 1 &&
              report.blocking_error_count == 0,
          "Repeater trim dry-run report");
    KvEditReportSnapshot trim_applied_report{};
    check(kv_edit_apply_to_memory_typed(handle.value, &trim.batch,
                                        &trim_applied_report,
                                        sizeof(trim_applied_report)) != 0,
          "Repeater trim apply-to-memory call");
    validate_report(trim_applied_report);
    KvMapSnapshot trim_applied{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &trim_applied, sizeof(trim_applied)) != 0,
          "Repeater trim applied snapshot");
    const KvRepeaterRow* trimmed = find_repeater(trim_applied, trim_edit_id);
    check(trim_applied.repeater_count == 2 && trimmed &&
              map_string(trim_applied, trimmed->method) == "End" &&
              find_repeater(trim_applied, trim_end_edit_id) == nullptr,
          "Repeater trim converted Begin0 and removed original End");
    check(kv_edit_reset_memory(handle.value) != 0, "Repeater trim reset call");
    KvMapSnapshot trim_reset{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &trim_reset, sizeof(trim_reset)) != 0,
          "Repeater trim reset snapshot");
    const KvRepeaterRow* reset_trimmed = find_repeater(trim_reset, trim_edit_id);
    check(trim_reset.repeater_count == 3 && reset_trimmed &&
              map_string(trim_reset, reset_trimmed->method) == "Begin0" &&
              find_repeater(trim_reset, trim_end_edit_id) != nullptr,
          "Repeater trim reset restored source rows");

    check(kv_edit_dry_run_typed(handle.value, &update.batch, &report, sizeof(report)) != 0,
          "dry-run call");
    validate_report(report);
    check(report.ok && report.update_count == 1 && report.blocking_error_count == 0 &&
              report.changed_file_count == 1 && report.preview_snippet_count == 1,
          "dry-run report");
    check(report.report_revision != 0, "dry-run report revision");

    KvEditReportSnapshot applied_report{};
    check(kv_edit_apply_to_memory_typed(handle.value, &update.batch,
                                        &applied_report, sizeof(applied_report)) != 0,
          "apply-to-memory call");
    validate_report(applied_report);
    check(applied_report.ok && applied_report.report_revision != 0,
          "apply-to-memory report");
    KvMapSnapshot applied{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &applied, sizeof(applied)) != 0 &&
              applied.content_revision > baseline.content_revision &&
              applied.geometry_revision > baseline.geometry_revision,
          "apply-to-memory revisions");
    const KvStructurePutRow* applied_row = find_structure(applied, edit_id);
    check(applied_row && std::abs(applied_row->x - 7.0) < 1e-9,
          "apply-to-memory value");
    const char* source_text = kv_get_source_text(handle.value, source_path.c_str());
    check(source_text && std::string_view(source_text).find("'0',7,2,3") !=
              std::string_view::npos,
          "in-memory source text");
    kv_free_string(source_text);

    check(kv_edit_reset_memory(handle.value) != 0, "reset call");
    KvMapSnapshot reset{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &reset, sizeof(reset)) != 0 &&
              reset.content_revision > applied.content_revision &&
              reset.geometry_revision > applied.geometry_revision,
          "reset revisions");
    const KvStructurePutRow* reset_row = find_structure(reset, edit_id);
    check(reset_row && std::abs(reset_row->x - 1.0) < 1e-9, "reset value");

    KvEditReportSnapshot reapply{};
    check(kv_edit_apply_to_memory_typed(handle.value, &update.batch,
                                        &reapply, sizeof(reapply)) != 0 && reapply.ok,
          "reapply before commit");
    KvEditReportSnapshot committed_report{};
    check(kv_edit_commit_typed(handle.value, &committed_report,
                               sizeof(committed_report)) != 0,
          "commit call");
    validate_report(committed_report);
    check(committed_report.ok && committed_report.committed_file_count >= 1 &&
              committed_report.committed_row_count >= 1,
          "commit report");
    KvMapSnapshot committed{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &committed, sizeof(committed)) != 0,
          "committed snapshot");
    const KvStructurePutRow* committed_row = find_structure(committed, edit_id);
    check(committed_row && std::abs(committed_row->x - 7.0) < 1e-9,
          "commit value and stable id");
    if (!committed_row) return failures;
    const KvSourceFileRow& committed_source =
        committed.source_files[committed_row->metadata.source_file_index];
    UpdateBatch direct(edit_id, map_string(committed, committed_source.source_hash), "8");
    KvEditReportSnapshot direct_report{};
    check(kv_edit_apply_typed(handle.value, &direct.batch,
                              &direct_report, sizeof(direct_report)) != 0,
          "direct apply call");
    validate_report(direct_report);
    check(direct_report.ok && direct_report.changed_file_count >= 1 &&
              direct_report.blocking_error_count == 0,
          "direct apply report");
    KvMapSnapshot direct_snapshot{};
    check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &direct_snapshot, sizeof(direct_snapshot)) != 0,
          "direct snapshot");
    const KvStructurePutRow* direct_row = find_structure(direct_snapshot, edit_id);
    check(direct_row && std::abs(direct_row->x - 8.0) < 1e-9,
          "direct apply value and stable id");

    MapHandle reload(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0,
                                    KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    check(reload.value != nullptr, "reload after commit");
    if (reload.value) {
        KvMapSnapshot snapshot{};
        check(kv_get_map_snapshot(reload.value, KV_MAP_SNAPSHOT_VERSION,
                                  &snapshot, sizeof(snapshot)) != 0,
              "reload snapshot");
        const KvStructurePutRow* reload_row = find_structure(snapshot, edit_id);
        check(reload_row && std::abs(reload_row->x - 8.0) < 1e-9,
              "save/reload identity and value");
    }

    // Station.Put margin tolerance edit blocking and apply contract
    {
        TempFixture station_edit_fixture;
        {
            std::ofstream map(station_edit_fixture.map_path, std::ios::binary | std::ios::trunc);
            map << "BveTs Map 2.02:utf-8\n"
                << "0;\n"
                << "Station.Load('stations.csv');\n"
                << "100;\n"
                << "Station['STA'].Put(1, -2.5, 2.5);\n";
        }
        std::ofstream stations(station_edit_fixture.directory / "stations.csv",
                               std::ios::binary | std::ios::trunc);
        stations << "BveTs Station List 1.00:utf-8\n"
                 << "STA,Alpha,09:00,09:01,30,15,1,20,100,arr.wav,dep.wav,1,0\n";
        stations.close();

        MapHandle st_handle(kv_load_map_ex(
            station_edit_fixture.path_utf8().c_str(), 25.0,
            KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
        check(st_handle.value != nullptr, "station edit map load");
        if (st_handle.value) {
            KvMapSnapshot st_snapshot{};
            check(kv_get_map_snapshot(st_handle.value, KV_MAP_SNAPSHOT_VERSION,
                                      &st_snapshot, sizeof(st_snapshot)) != 0,
                  "station edit map snapshot");
            check(st_snapshot.station_put_count == 1, "station put count 1");
            if (st_snapshot.station_put_count >= 1) {
                const KvStationPutRow& st_row = st_snapshot.station_puts[0];
                const std::string st_edit_id = map_string(st_snapshot, st_row.metadata.edit_id);
                const std::string st_hash = map_string(
                    st_snapshot,
                    st_snapshot.source_files[st_row.metadata.source_file_index].source_hash);

                // Update with invalid margin1 (>= 0)
                {
                    const std::string m_id = st_edit_id;
                    const std::string m_hash = st_hash;
                    const std::string m_name = "margin1";
                    const std::string m_val = "0";
                    const KvEditField fields[] = {
                        {utf8_view(m_name), utf8_view(m_val)},
                    };
                    const KvEditChange changes[] = {
                        {utf8_view(m_id), utf8_view(m_id), KV_EDIT_UPDATE, 0,
                         {0, 1},
                         utf8_view(""), utf8_view(""), utf8_view(""),
                         utf8_view(m_hash), utf8_view(""), utf8_view(""), utf8_view("")},
                    };
                    const KvEditBatch batch = {changes, 1, fields, 1};
                    KvEditReportSnapshot dry_run_report{};
                    check(kv_edit_dry_run_typed(st_handle.value, &batch, &dry_run_report, sizeof(dry_run_report)) != 0,
                          "station margin1=0 update dry-run call");
                    check(!dry_run_report.ok && dry_run_report.blocking_error_count >= 1,
                          "station margin1=0 update dry-run blocked");
                    check(edit_report_has_error_containing(dry_run_report, "margin1 must be a negative value"),
                          "station margin1=0 update reports margin1 error");
                }

                // Update with invalid margin2 (<= 0)
                {
                    const std::string m_id = st_edit_id;
                    const std::string m_hash = st_hash;
                    const std::string m_name = "margin2";
                    const std::string m_val = "-1";
                    const KvEditField fields[] = {
                        {utf8_view(m_name), utf8_view(m_val)},
                    };
                    const KvEditChange changes[] = {
                        {utf8_view(m_id), utf8_view(m_id), KV_EDIT_UPDATE, 0,
                         {0, 1},
                         utf8_view(""), utf8_view(""), utf8_view(""),
                         utf8_view(m_hash), utf8_view(""), utf8_view(""), utf8_view("")},
                    };
                    const KvEditBatch batch = {changes, 1, fields, 1};
                    KvEditReportSnapshot dry_run_report{};
                    check(kv_edit_dry_run_typed(st_handle.value, &batch, &dry_run_report, sizeof(dry_run_report)) != 0,
                          "station margin2=-1 update dry-run call");
                    check(!dry_run_report.ok && dry_run_report.blocking_error_count >= 1,
                          "station margin2=-1 update dry-run blocked");
                    check(edit_report_has_error_containing(dry_run_report, "margin2 must be a positive value"),
                          "station margin2=-1 update reports margin2 error");
                }

                // Valid update to margin1 = -3.5, margin2 = 4.0
                {
                    const std::string m_id = st_edit_id;
                    const std::string m_hash = st_hash;
                    const std::string m1_name = "margin1";
                    const std::string m1_val = "-3.5";
                    const std::string m2_name = "margin2";
                    const std::string m2_val = "4.0";
                    const KvEditField fields[] = {
                        {utf8_view(m1_name), utf8_view(m1_val)},
                        {utf8_view(m2_name), utf8_view(m2_val)},
                    };
                    const KvEditChange changes[] = {
                        {utf8_view(m_id), utf8_view(m_id), KV_EDIT_UPDATE, 0,
                         {0, 2},
                         utf8_view(""), utf8_view(""), utf8_view(""),
                         utf8_view(m_hash), utf8_view(""), utf8_view(""), utf8_view("")},
                    };
                    const KvEditBatch batch = {changes, 1, fields, 2};
                    KvEditReportSnapshot dry_run_report{};
                    check(kv_edit_dry_run_typed(st_handle.value, &batch, &dry_run_report, sizeof(dry_run_report)) != 0,
                          "station valid margin update dry-run call");
                    check(dry_run_report.ok && dry_run_report.blocking_error_count == 0,
                          "station valid margin update dry-run succeeds");
                    KvEditReportSnapshot margin_update_applied{};
                    check(kv_edit_apply_to_memory_typed(st_handle.value, &batch, &margin_update_applied, sizeof(margin_update_applied)) != 0,
                          "station valid margin apply-to-memory call");
                    check(margin_update_applied.ok, "station valid margin apply succeeds");
                    check(kv_edit_reset_memory(st_handle.value) != 0,
                          "station valid margin update reset");
                }

                // Inserts must receive the same backend validation as updates.
                {
                    SimpleInsertBatch invalid_insert(
                        station_edit_fixture.path_utf8(), "station-margin-invalid-insert",
                        {{"rowKind", "station.put"}, {"distance", "50"},
                         {"stationKey", "STA"}, {"door", "1"},
                         {"margin1", "0"}, {"margin2", "4"}});
                    KvEditReportSnapshot dry_run_report{};
                    check(kv_edit_dry_run_typed(
                              st_handle.value, &invalid_insert.batch, &dry_run_report,
                              sizeof(dry_run_report)) != 0,
                          "station invalid margin insert dry-run call");
                    check(!dry_run_report.ok && dry_run_report.blocking_error_count >= 1,
                          "station margin1=0 insert dry-run blocked");
                    check(edit_report_has_error_containing(
                              dry_run_report, "margin1 must be a negative value"),
                          "station margin1=0 insert reports margin1 error");
                }
                {
                    constexpr const char* insert_id = "station-margin-valid-insert";
                    SimpleInsertBatch valid_insert(
                        station_edit_fixture.path_utf8(), insert_id,
                        {{"rowKind", "station.put"}, {"distance", "50"},
                         {"stationKey", "STA"}, {"door", "1"},
                         {"margin1", "-4"}, {"margin2", "4"}});
                    KvEditReportSnapshot dry_report{};
                    check(kv_edit_dry_run_typed(
                              st_handle.value, &valid_insert.batch, &dry_report,
                              sizeof(dry_report)) != 0,
                          "station valid margin insert dry-run call");
                    check(dry_report.ok && dry_report.insert_count == 1 &&
                              dry_report.full_reparse_ok &&
                              dry_report.non_target_changed_count == 0,
                          "station valid margin insert dry-run succeeds");
                    KvEditReportSnapshot margin_insert_applied{};
                    check(kv_edit_apply_to_memory_typed(
                              st_handle.value, &valid_insert.batch, &margin_insert_applied,
                              sizeof(margin_insert_applied)) != 0,
                          "station valid margin insert apply-to-memory call");
                    check(margin_insert_applied.ok && margin_insert_applied.insert_count == 1,
                          "station valid margin insert apply succeeds");
                    KvMapSnapshot inserted_snapshot{};
                    check(kv_get_map_snapshot(
                              st_handle.value, KV_MAP_SNAPSHOT_VERSION,
                              &inserted_snapshot, sizeof(inserted_snapshot)) != 0,
                          "station valid margin insert snapshot");
                    const bool inserted_row = inserted_snapshot.station_puts &&
                        std::any_of(
                            inserted_snapshot.station_puts,
                            inserted_snapshot.station_puts +
                                inserted_snapshot.station_put_count,
                            [&](const KvStationPutRow& station_row) {
                                return map_string(inserted_snapshot, station_row.metadata.edit_id) ==
                                           insert_id &&
                                    station_row.margin1.kind == KV_VALUE_NUMBER &&
                                    nearly_equal(station_row.margin1.number_value, -4.0) &&
                                    station_row.margin2.kind == KV_VALUE_NUMBER &&
                                    nearly_equal(station_row.margin2.number_value, 4.0);
                            });
                    check(inserted_row,
                          "station valid margin insert retains semantic values");
                    check(kv_edit_reset_memory(st_handle.value) != 0,
                          "station valid margin insert reset");
                }
            }
        }
    }

    std::cout << "typed edit contract " << (failures ? "FAIL" : "PASS") << '\n';
    return failures;
}

int signal_glare_headless(const std::filesystem::path& map_path, bool commit) {
    constexpr size_t k_target_count = 3;
    struct Target {
        std::string edit_id;
        std::string aspect_key;
        std::string source_hash;
        std::string source_file;
        std::uint64_t main_structure_key_count = 0;
        int line = 0;
    };

    std::cout << "signal glare headless path=\"" << map_path.u8string()
              << "\" commit=" << (commit ? "true" : "false") << '\n';
    try {
        const std::string map_path_utf8 = map_path.u8string();
        MapHandle handle(kv_load_map_ex(map_path_utf8.c_str(), 25.0,
                                        KV_LOAD_EDIT_METADATA));
        if (!handle.value) {
            const char* error = kv_get_last_error();
            throw std::runtime_error(error ? error : "map load failed");
        }

        KvMapSnapshot baseline{};
        if (!kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                 &baseline, sizeof(baseline))) {
            throw std::runtime_error("failed to retrieve the baseline map snapshot");
        }
        if (baseline.signal_aspect_count != 0 && !baseline.signal_aspects) {
            throw std::runtime_error("baseline signal aspect array is null");
        }

        std::vector<Target> targets;
        targets.reserve(k_target_count);
        for (std::uint64_t i = 0;
             i < baseline.signal_aspect_count && targets.size() < k_target_count;
             ++i) {
            const KvSignalAspectRow& row = baseline.signal_aspects[i];
            if (row.metadata.reserved >= row.structure_keys.count ||
                row.metadata.source_file_index >= baseline.source_file_count) {
                continue;
            }
            const std::string aspect_key =
                map_string(baseline, row.signal_aspect_key);
            if (aspect_key.empty()) continue;
            bool key_is_unique = true;
            for (std::uint64_t j = 0; j < baseline.signal_aspect_count; ++j) {
                if (i == j) continue;
                if (map_string(baseline,
                               baseline.signal_aspects[j].signal_aspect_key) == aspect_key) {
                    key_is_unique = false;
                    break;
                }
            }
            if (!key_is_unique) continue;

            const KvSourceFileRow& source =
                baseline.source_files[row.metadata.source_file_index];
            Target target;
            target.edit_id = map_string(baseline, row.metadata.edit_id);
            target.aspect_key = aspect_key;
            target.source_hash = map_string(baseline, source.source_hash);
            target.source_file = map_string(baseline, source.file_path);
            target.main_structure_key_count = row.metadata.reserved;
            target.line = row.metadata.line;
            if (target.edit_id.empty() || target.source_hash.empty() ||
                target.source_file.empty()) {
                continue;
            }
            targets.push_back(std::move(target));
        }
        if (targets.size() != k_target_count) {
            throw std::runtime_error(
                "fewer than three uniquely addressable signal aspect glare rows were found");
        }

        const std::string field_name = "deleteGlare";
        const std::string field_value = "1";
        std::vector<std::string> change_ids;
        std::vector<KvEditField> fields;
        std::vector<KvEditChange> changes;
        change_ids.reserve(targets.size());
        fields.reserve(targets.size());
        changes.reserve(targets.size());
        for (size_t index = 0; index < targets.size(); ++index) {
            change_ids.push_back("headless-delete-glare-" +
                                 std::to_string(index + 1));
            KvEditField field{};
            field.name = utf8_view(field_name);
            field.value = utf8_view(field_value);
            fields.push_back(field);

            KvEditChange change{};
            change.change_id = utf8_view(change_ids.back());
            change.edit_id = utf8_view(targets[index].edit_id);
            change.operation = KV_EDIT_UPDATE;
            change.fields = KvSpan{static_cast<std::uint64_t>(index), 1};
            change.expected_source_hash = utf8_view(targets[index].source_hash);
            changes.push_back(change);
        }
        const KvEditBatch batch{
            changes.data(), static_cast<std::uint64_t>(changes.size()),
            fields.data(), static_cast<std::uint64_t>(fields.size()),
        };
        auto first_blocking_error = [](const KvEditReportSnapshot& report) {
            if (report.blocking_error_count == 0 || !report.blocking_errors) {
                return std::string{};
            }
            const std::string_view error = arena_view(
                report.string_data, report.string_size, report.blocking_errors[0]);
            return std::string(error.data(), error.size());
        };
        auto require_edit_report = [&](const KvEditReportSnapshot& report,
                                       const char* phase) {
            if (report.ok && report.full_reparse_ok &&
                report.update_count == static_cast<int>(targets.size()) &&
                report.non_target_changed_count == 0) {
                return;
            }
            std::string message = phase;
            const std::string error = first_blocking_error(report);
            if (!error.empty()) message += ": " + error;
            throw std::runtime_error(message);
        };
        auto all_glare_rows_removed = [&](void* current_handle,
                                          bool require_stable_edit_ids) {
            KvMapSnapshot snapshot{};
            if (!kv_get_map_snapshot(current_handle, KV_MAP_SNAPSHOT_VERSION,
                                     &snapshot, sizeof(snapshot))) {
                return false;
            }
            if (snapshot.signal_aspect_count != 0 && !snapshot.signal_aspects) {
                return false;
            }
            for (const Target& target : targets) {
                const KvSignalAspectRow* row = require_stable_edit_ids
                    ? find_signal_aspect(snapshot, target.edit_id)
                    : find_signal_aspect_key(snapshot, target.aspect_key);
                if (!row ||
                    row->metadata.reserved != target.main_structure_key_count ||
                    row->structure_keys.count != target.main_structure_key_count) {
                    return false;
                }
            }
            return true;
        };

        KvEditReportSnapshot dry_run{};
        if (!kv_edit_dry_run_typed(handle.value, &batch, &dry_run,
                                   sizeof(dry_run))) {
            const char* error = kv_get_last_error();
            throw std::runtime_error(error ? error : "glare-delete dry-run failed");
        }
        require_edit_report(dry_run, "glare-delete dry-run validation failed");

        KvEditReportSnapshot applied{};
        if (!kv_edit_apply_to_memory_typed(handle.value, &batch, &applied,
                                           sizeof(applied))) {
            const char* error = kv_get_last_error();
            throw std::runtime_error(error ? error : "glare-delete Apply failed");
        }
        require_edit_report(applied, "glare-delete Apply validation failed");
        if (!all_glare_rows_removed(handle.value, true)) {
            throw std::runtime_error(
                "glare-delete Apply did not retain target identities and main rows");
        }

        if (!kv_edit_reset_memory(handle.value)) {
            const char* error = kv_get_last_error();
            throw std::runtime_error(error ? error : "glare-delete Reset failed");
        }
        KvMapSnapshot reset{};
        if (!kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                 &reset, sizeof(reset))) {
            throw std::runtime_error("failed to retrieve the reset map snapshot");
        }
        for (const Target& target : targets) {
            const KvSignalAspectRow* row =
                find_signal_aspect(reset, target.edit_id);
            if (!row || row->metadata.reserved != target.main_structure_key_count ||
                row->structure_keys.count <= target.main_structure_key_count) {
                throw std::runtime_error(
                    "glare-delete Reset did not restore the original glare row");
            }
        }

        if (commit) {
            KvEditReportSnapshot reapplied{};
            if (!kv_edit_apply_to_memory_typed(handle.value, &batch, &reapplied,
                                               sizeof(reapplied))) {
                const char* error = kv_get_last_error();
                throw std::runtime_error(error ? error : "glare-delete re-Apply failed");
            }
            require_edit_report(reapplied,
                                "glare-delete pre-Save validation failed");

            KvEditReportSnapshot committed{};
            if (!kv_edit_commit_typed(handle.value, &committed, sizeof(committed))) {
                const char* error = kv_get_last_error();
                throw std::runtime_error(error ? error : "glare-delete Save failed");
            }
            if (!committed.ok || committed.committed_file_count == 0 ||
                committed.non_target_changed_count != 0) {
                std::string message = "glare-delete Save validation failed";
                const std::string error = first_blocking_error(committed);
                if (!error.empty()) message += ": " + error;
                throw std::runtime_error(message);
            }

            MapHandle reloaded(kv_load_map_ex(map_path_utf8.c_str(), 25.0,
                                               KV_LOAD_EDIT_METADATA));
            if (!reloaded.value || !all_glare_rows_removed(reloaded.value, false)) {
                const char* error = kv_get_last_error();
                throw std::runtime_error(error
                    ? error
                    : "glare-delete Save did not persist after a fresh reload");
            }
        }

        for (const Target& target : targets) {
            std::cout << "target aspect=" << target.aspect_key
                      << " file=\"" << target.source_file
                      << "\" line=" << target.line << '\n';
        }
        std::cout << "dry_run=PASS\napply_to_memory=PASS\nreset=PASS\n";
        if (commit) std::cout << "save_reload=PASS\n";
        std::cout << "result=PASS\n";
        return 0;
    } catch (const std::exception& error) {
        std::cout << "error=" << error.what() << "\nresult=FAIL\n";
        return 1;
    }
}

bool diagnostics_contain(std::string_view needle) {
    std::lock_guard<std::mutex> lock(diagnostic_log_mutex);
    for (const std::string& line : diagnostic_logs) {
        if (line.find(needle) != std::string::npos) return true;
    }
    return false;
}

void clear_diagnostics() {
    std::lock_guard<std::mutex> lock(diagnostic_log_mutex);
    diagnostic_logs.clear();
}

void map_argument_dispatch_contract() {
    TempFixture fixture;
    {
        std::ofstream map(fixture.map_path, std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\n"
               "0;\n"
               "Beacon[0].Put(1, 0); Beacon.Put(1, 0);\n"
               "Irregularity[0].Change(1, 2, 3, 4, 5);\n"
               "Legacy[0].Fog(100, 200, 0.1, 0.2);\n"
               "Light[0].Ambient(0.1, 0.2); Light[0].Diffuse(0.1, 0.2);\n"
               "Light[0].Direction(1);\n"
               "Train['unused'].Add('train.txt', '0', 1);\n"
               "Light.Ambient(0.1, 0.2, 0.3); Light.Diffuse(0.4, 0.5, 0.6); Light.Direction(1, 2);\n"
               "Curve[0].SetGauge(); Curve.SetCenter(null); Curve.Gauge(1.067);\n"
               "Section[0].SetSpeedLimit(); Section[0].Begin(0, 1); Section.BeginNew(0, 1);\n"
               "Track['1'].Position(2, 0); Track['1'].X.Interpolate();\n"
               "20; Beacon.Put(1, 0, 42); Irregularity.Change(1, 2, 3, 4, 5, 6);\n"
               "Legacy.Fog(100, 200, 0.1, 0.2, 0.3);\n"
               "100;\n";
        check(static_cast<bool>(map), "map dispatch fixture write");
    }
    kv_set_log_callback(diagnostic_log_callback);
    for (const auto profile : {KV_LOAD_PREVIEW, KV_LOAD_EDIT_METADATA}) {
        clear_diagnostics();
        MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0, profile));
        KvMapSnapshot view{};
        const bool loaded = handle.value &&
            kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION, &view, sizeof(view));
        check(loaded, "map dispatch fixture loads through trailing valid statements");
        if (!loaded) continue;
        check(view.beacon_count == 1 && view.beacons[0].send_data.number_value == 42 &&
                  view.irregularity_count == 1 && view.legacy_fog_count == 1 &&
                  view.light_ambient_count == 1 && view.light_diffuse_count == 1 &&
                  view.light_direction_count == 1 && view.other_train_definition_count == 0,
              "fixed handlers consume only complete real argument lists");
        check(view.curve_count == 3 && view.curves[0].argument_count == 0 &&
                  view.curves[0].radius.kind == KV_VALUE_NULL &&
                  view.curves[1].argument_count == 1 && view.curves[1].radius.kind == KV_VALUE_NULL &&
                  view.section_speed_limit_count == 1 && view.section_begin_count == 2 &&
                  view.other_track_change_count == 2,
              "compatibility slots keep their original shape and official keyed rows load");
        check(diagnostics_contain("map.txt:3:") &&
                  diagnostics_contain("Parameter count error") &&
                  diagnostics_contain("An element key is not allowed") &&
                  diagnostics_contain("Ignoring an element key retained for compatibility") &&
                  diagnostics_contain("A null curve parameter is accepted for compatibility"),
              "dispatch diagnostics distinguish malformed and compatible source with locations");
    }
    kv_set_log_callback(nullptr);
}

void light_contract() {
    kv_set_log_callback(diagnostic_log_callback);
    TempFixture fixture;
    const std::filesystem::path child_path = fixture.directory / "light-child.txt";
    const auto write_map = [](const std::filesystem::path& path,
                              const std::string& text) {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output << text;
        return static_cast<bool>(output);
    };

    check(write_map(
              fixture.map_path,
              "BveTs Map 2.02:utf-8\n"
              "0;\n"
              "Light.Ambient(0.1, 0.2, 0.3);\n"
              "Include 'light-child.txt';\n"
              "Light.Direction(1.25, -0.5);\n"),
          "light valid root fixture write");
    check(write_map(
              child_path,
              "BveTs Map 2.02:utf-8\n"
              "Light.Diffuse(0.4, 0.5, 0.6);\n"),
          "light valid include fixture write");
    clear_diagnostics();
    {
        MapHandle handle(kv_load_map_ex(
            fixture.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
        check(handle.value != nullptr, "light valid preview load");
        if (handle.value) {
            KvMapSnapshot snapshot{};
            check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                      &snapshot, sizeof(snapshot)) != 0,
                  "light valid preview snapshot");
            validate_map(snapshot, false);
            check(snapshot.light_ambient_count == 1 &&
                      snapshot.light_diffuse_count == 1 &&
                      snapshot.light_direction_count == 1,
                  "light valid preview rows");
            if (snapshot.light_ambient_count == 1 &&
                snapshot.light_diffuse_count == 1 &&
                snapshot.light_direction_count == 1) {
                check(nearly_equal(snapshot.light_ambient[0].red, 0.1) &&
                          nearly_equal(snapshot.light_ambient[0].green, 0.2) &&
                          nearly_equal(snapshot.light_ambient[0].blue, 0.3),
                      "light ambient values");
                check(nearly_equal(snapshot.light_diffuse[0].red, 0.4) &&
                          nearly_equal(snapshot.light_diffuse[0].green, 0.5) &&
                          nearly_equal(snapshot.light_diffuse[0].blue, 0.6),
                      "light diffuse values");
                check(nearly_equal(snapshot.light_direction[0].pitch, 1.25) &&
                          nearly_equal(snapshot.light_direction[0].yaw, -0.5),
                      "light direction values");
            }
        }
    }
    check(!diagnostics_contain("Light.Ambient declarations are invalid"),
          "light valid emits no duplicate warning");
    {
        MapHandle handle(kv_load_map_ex(
            fixture.path_utf8().c_str(), 25.0,
            KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
        check(handle.value != nullptr, "light valid edit-profile load");
        if (handle.value) {
            KvMapSnapshot snapshot{};
            check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                      &snapshot, sizeof(snapshot)) != 0,
                  "light valid edit-profile snapshot");
            validate_arrays(snapshot);
            check(snapshot.version == KV_MAP_SNAPSHOT_VERSION &&
                      (snapshot.capabilities & KV_MAP_CAP_EDIT_METADATA) != 0 &&
                      snapshot.light_ambient_count == 1 &&
                      snapshot.light_ambient[0].metadata.line == 3 &&
                      snapshot.light_ambient[0].metadata.source_file_index <
                          snapshot.source_file_count,
                  "light row source metadata");
            std::set<std::string> light_edit_kinds;
            for (std::uint64_t index = 0; index < snapshot.element_count; ++index) {
                const KvElementRow& element = snapshot.elements[index];
                const std::string kind = map_string(snapshot, element.row_kind);
                if (kind != "light.ambient" && kind != "light.diffuse" &&
                    kind != "light.direction") {
                    continue;
                }
                const std::string edit_id = map_string(snapshot, element.edit_id);
                KvEditTargetSnapshot target{};
                check(!edit_id.empty() &&
                          kv_get_edit_target_typed(handle.value, utf8_view(edit_id),
                                                   &target, sizeof(target)) != 0 &&
                          arena_view(target.string_data, target.string_size,
                                     target.row_kind) == kind &&
                          target.elements_for_statement == 1,
                      "light rows have editable targets");
                light_edit_kinds.insert(kind);
            }
            check(light_edit_kinds ==
                      std::set<std::string>{"light.ambient", "light.diffuse",
                                            "light.direction"},
                  "light rows have stable typed edit identities");
        }
    }

    check(write_map(
              fixture.map_path,
              "BveTs Map 2.02:utf-8\n"
              "0;\n"
              "Light.Ambient(0.1, 0.2, 0.3);\n"
              "Light.Ambient(0.4, 0.5, 0.6);\n"
              "Light.Diffuse(0.4, 0.5, 0.6);\n"
              "Light.Direction(1, 2);\n"),
          "light root duplicate fixture write");
    clear_diagnostics();
    {
        MapHandle handle(kv_load_map_ex(
            fixture.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
        check(handle.value != nullptr, "light root duplicate load");
        if (handle.value) {
            KvMapSnapshot snapshot{};
            check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                      &snapshot, sizeof(snapshot)) != 0,
                  "light root duplicate snapshot");
            check(snapshot.light_ambient_count == 0 &&
                      snapshot.light_diffuse_count == 1 &&
                      snapshot.light_direction_count == 1,
                  "light root duplicate invalidates only its statement family");
        }
    }
    check(diagnostics_contain(
              "Multiple Light.Ambient declarations are invalid in one logical map:"),
          "light root duplicate warning");
    check(diagnostics_contain("map.txt:3:1") && diagnostics_contain("map.txt:4:1"),
          "light root duplicate locations");

    check(write_map(
              fixture.map_path,
              "BveTs Map 2.02:utf-8\n"
              "0;\n"
              "Light.Diffuse(0.1, 0.2, 0.3);\n"
              "Include 'light-child.txt';\n"),
          "light include duplicate root fixture write");
    check(write_map(
              child_path,
              "BveTs Map 2.02:utf-8\n"
              "Light.Diffuse(0.4, 0.5, 0.6);\n"),
          "light include duplicate child fixture write");
    clear_diagnostics();
    {
        MapHandle handle(kv_load_map_ex(
            fixture.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
        check(handle.value != nullptr, "light include duplicate load");
        if (handle.value) {
            KvMapSnapshot snapshot{};
            check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                      &snapshot, sizeof(snapshot)) != 0,
                  "light include duplicate snapshot");
            check(snapshot.light_diffuse_count == 0,
                  "light include duplicate invalidates diffuse");
        }
    }
    check(diagnostics_contain(
              "Multiple Light.Diffuse declarations are invalid in one logical map:"),
          "light include duplicate warning");
    check(diagnostics_contain("map.txt:3:1") &&
              diagnostics_contain("light-child.txt:2:1"),
          "light include duplicate locations");

    check(write_map(
              fixture.map_path,
              "BveTs Map 2.02:utf-8\n"
              "0;\n"
              "Light.Ambient(-0.1, 0.2, 0.3);\n"),
          "light RGB range fixture write");
    clear_diagnostics();
    {
        MapHandle handle(kv_load_map_ex(
            fixture.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
        check(handle.value != nullptr, "light RGB range load");
        if (handle.value) {
            KvMapSnapshot snapshot{};
            check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                      &snapshot, sizeof(snapshot)) != 0,
                  "light RGB range snapshot");
            check(snapshot.light_ambient_count == 0,
                  "light RGB range invalidates ambient");
        }
    }
    check(diagnostics_contain("Light.Ambient RGB values must be between 0 and 1."),
          "light RGB range warning");

    check(write_map(
              fixture.map_path,
              "BveTs Map 2.02:utf-8\n"
              "0;\n"
              "10;\n"
              "Light.Direction(1, 2);\n"),
          "light direction distance fixture write");
    clear_diagnostics();
    {
        MapHandle handle(kv_load_map_ex(
            fixture.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
        check(handle.value != nullptr, "light direction distance load");
        if (handle.value) {
            KvMapSnapshot snapshot{};
            check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                      &snapshot, sizeof(snapshot)) != 0,
                  "light direction distance snapshot");
            check(snapshot.light_direction_count == 0,
                  "light direction distance invalidates direction");
        }
    }
    check(diagnostics_contain("Light.Direction must be declared at route distance 0."),
          "light direction distance warning");

    const std::array<std::pair<const char*, bool>, 3> inherited_distance_cases{{
        {"0", false}, {"100", false}, {"100", true},
    }};
    const std::array<std::uint32_t, 4> inherited_distance_profiles{{
        0U, KV_LOAD_PREVIEW, KV_LOAD_EDIT_METADATA,
        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA,
    }};
    for (const auto& [initial_distance, child_resets_distance] : inherited_distance_cases) {
        check(write_map(
                  fixture.directory / "light-distance.txt",
                  std::string("BveTs Map 2.02:utf-8\n") + initial_distance + ";\n"),
              "light inherited-distance child write");
        check(write_map(
                  child_path,
                  std::string("BveTs Map 2.02:utf-8\n") +
                      (child_resets_distance ? "0;\n" : "") +
                      "Light.Direction(1.25,-0.5);\n"),
              "light inherited-direction child write");
        for (const bool siblings : {false, true}) {
            check(write_map(
                      fixture.map_path,
                      std::string("BveTs Map 2.02:utf-8\n") +
                          (siblings ? "Include 'light-distance.txt';\n"
                                    : std::string(initial_distance) + ";\n") +
                          "Include 'light-child.txt';\n"),
                  "light inherited-distance root write");
            for (const std::uint32_t flags : inherited_distance_profiles) {
                const std::string label =
                    std::string("light inherited distance=") + initial_distance +
                    (child_resets_distance ? " reset" : " retained") +
                    (siblings ? " siblings" : " serial") +
                    " flags=" + std::to_string(flags);
                clear_diagnostics();
                MapHandle handle(kv_load_map_ex(fixture.path_utf8().c_str(), 25.0, flags));
                KvMapSnapshot snapshot{};
                const bool loaded = handle.value && kv_get_map_snapshot(
                    handle.value, KV_MAP_SNAPSHOT_VERSION, &snapshot, sizeof(snapshot)) != 0;
                check(loaded && snapshot.light_direction_count == 1,
                      (label + " typed row count").c_str());
                check(!diagnostics_contain(
                          "Light.Direction must be declared at route distance 0."),
                      (label + " distance diagnostic").c_str());
                if (loaded && snapshot.light_direction_count == 1 &&
                    snapshot.light_direction) {
                    check(nearly_equal(snapshot.light_direction[0].pitch, 1.25) &&
                              nearly_equal(snapshot.light_direction[0].yaw, -0.5),
                          (label + " direction values").c_str());
                }
            }
        }
    }

    check(write_map(
              fixture.map_path,
              "BveTs Map 2.02:utf-8\n"
              "0;\n"
              "Light.Ambient(0.1, 0.2);\n"
              "Light.Ambient(0.1, 0.2, 0.3);\n"),
          "light basic syntax fixture write");
    clear_diagnostics();
    {
        MapHandle handle(kv_load_map_ex(
            fixture.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
        check(handle.value != nullptr, "light basic syntax load");
        if (handle.value) {
            KvMapSnapshot snapshot{};
            check(kv_get_map_snapshot(handle.value, KV_MAP_SNAPSHOT_VERSION,
                                      &snapshot, sizeof(snapshot)) != 0,
                  "light basic syntax snapshot");
            check(snapshot.light_ambient_count == 1,
                  "light invalid syntax does not join duplicate grouping");
        }
    }
    check(diagnostics_contain("Parameter count error"), "light basic syntax warning");
    check(!diagnostics_contain("Multiple Light.Ambient declarations"),
          "light invalid syntax avoids duplicate warning");

    // Station.Put margin tolerance diagnostics contract
    {
        TempFixture station_margin_fixture;
        const auto write_station_map = [](const std::filesystem::path& path,
                                          const std::string& text) {
            std::ofstream output(path, std::ios::binary | std::ios::trunc);
            output << text;
            return static_cast<bool>(output);
        };
        check(write_station_map(
                  station_margin_fixture.map_path,
                  "BveTs Map 2.02:utf-8\n"
                  "0;\n"
                  "Station.Load('stations.csv');\n"
                  "Station['STA'].Put(1, -2.5, 2.5);\n"
                  "50;\n"
                  "Station['STA'].Put(1);\n"),
              "station margin valid fixture write");
        std::ofstream stations(station_margin_fixture.directory / "stations.csv",
                               std::ios::binary | std::ios::trunc);
        stations << "BveTs Station List 1.00:utf-8\n"
                 << "STA,Alpha,09:00,09:01,30,15,1,20,100,arr.wav,dep.wav,1,0\n";
        stations.close();

        clear_diagnostics();
        {
            MapHandle handle(kv_load_map_ex(
                station_margin_fixture.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
            check(handle.value != nullptr, "station margin valid load");
        }
        check(!diagnostics_contain("Station.Put margin1 (rearward tolerance) must be a negative value"),
              "station margin valid emits no margin1 warning");
        check(!diagnostics_contain("Station.Put margin2 (forward tolerance) must be a positive value"),
              "station margin valid emits no margin2 warning");

        // Invalid margin1 >= 0 and invalid margin2 <= 0
        check(write_station_map(
                  station_margin_fixture.map_path,
                  "BveTs Map 2.02:utf-8\n"
                  "0;\n"
                  "Station.Load('stations.csv');\n"
                  "Station['STA'].Put(1, 0, 0);\n"
                  "100;\n"
                  "Station['STA'].Put(1, 2.5, -1.5);\n"),
              "station margin invalid fixture write");
        clear_diagnostics();
        {
            MapHandle handle(kv_load_map_ex(
                station_margin_fixture.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
            check(handle.value != nullptr, "station margin invalid load succeeds (nonfatal)");
        }
        check(diagnostics_contain("Station.Put margin1 (rearward tolerance) must be a negative value (got 0)."),
              "station margin1=0 emits warning");
        check(diagnostics_contain("Station.Put margin2 (forward tolerance) must be a positive value (got 0)."),
              "station margin2=0 emits warning");
        check(diagnostics_contain("Station.Put margin1 (rearward tolerance) must be a negative value (got 2.5)."),
              "station margin1=2.5 emits warning");
        check(diagnostics_contain("Station.Put margin2 (forward tolerance) must be a positive value (got -1.5)."),
              "station margin2=-1.5 emits warning");
        check(diagnostics_contain("map.txt:4:") && diagnostics_contain("map.txt:6:"),
              "station margin warnings report file and line locations");
        check(write_station_map(station_margin_fixture.map_path,
                  "BveTs Map 2.02:utf-8\n0;\n"
                  "Station.Load('stations.csv');\n"
                  "Station['STA'].Put(1, '-2.5', 2.5);\n"
                  "Station['STA'].Put(1, -2.5, 'invalid');\n"
                  "Station['STA'].Put(1, null, null);\n"),
              "station string margin fixture write");
        clear_diagnostics();
        MapHandle typed_margins(kv_load_map_ex(
            station_margin_fixture.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
        KvMapSnapshot typed_margin_snapshot{};
        check(typed_margins.value && kv_get_map_snapshot(typed_margins.value,
                  KV_MAP_SNAPSHOT_VERSION, &typed_margin_snapshot, sizeof(typed_margin_snapshot)) &&
                  typed_margin_snapshot.station_put_count == 1 &&
                  diagnostics_contain("Parameter content error"),
              "central Station parameter rules reject strings and preserve null margins");
    }

    kv_set_log_callback(nullptr);
}

int diagnostics_contract(const std::filesystem::path& fixture_root) {
    kv_set_log_callback(diagnostic_log_callback);
    auto fixture_path = [&](const char* name) {
        return (fixture_root / name).u8string();
    };

    TempFixture diagnostic_fixture;
    std::filesystem::copy(
        fixture_root / "map_error_assets",
        diagnostic_fixture.directory / "map_error_assets",
        std::filesystem::copy_options::recursive);
    std::ifstream diagnostic_input(fixture_root / "map_errors.txt", std::ios::binary);
    std::ofstream diagnostic_output(
        diagnostic_fixture.map_path, std::ios::binary | std::ios::trunc);
    const std::array<std::string_view, 4> resource_error_statements{{
        "Station.Load('map_error_assets/missing_stations.csv');",
        "Structure.Load('map_error_assets/not_a_list.csv');",
        "Signal.Load('map_error_assets/unopenable');",
        "Sound.Load('map_error_assets/missing_sounds.csv');",
    }};
    std::string diagnostic_line;
    while (std::getline(diagnostic_input, diagnostic_line)) {
        std::string_view comparable_line = diagnostic_line;
        if (!comparable_line.empty() && comparable_line.back() == '\r') {
            comparable_line.remove_suffix(1);
        }
        if (std::find(resource_error_statements.begin(), resource_error_statements.end(),
                      comparable_line) != resource_error_statements.end()) {
            continue;
        }
        diagnostic_output << diagnostic_line << '\n';
    }
    diagnostic_output.close();

    clear_diagnostics();
    MapHandle nonfatal(kv_load_map_ex(diagnostic_fixture.path_utf8().c_str(), 25.0,
                                      KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    check(nonfatal.value != nullptr, "nonfatal diagnostics map returns a handle");
    check(diagnostics_contain("[WARN]"), "nonfatal diagnostics use warning severity");
    check(diagnostics_contain("Parameter count error"), "parameter count warning");
    check(diagnostics_contain("Parameter content error"), "parameter content warning");
    check(diagnostics_contain("Unknown submethod"), "unknown submethod warning");
    check(diagnostics_contain("Unknown element name"), "unknown element warning");
    check(diagnostics_contain("Unknown StructureKey"), "unknown structure key warning");
    check(diagnostics_contain("Unknown SoundKey"), "unknown sound key warning");
    check(diagnostics_contain("Unknown Sound3DKey"), "unknown sound3d key warning");
    check(diagnostics_contain("Unknown StationKey"), "unknown station key warning");
    check(diagnostics_contain("Unknown TrainKey"), "unknown train key warning");
    check(diagnostics_contain("Undefined variable"), "undefined variable warning");
    check(diagnostics_contain("Missing statement terminator ';'"), "missing semicolon warning");
    check(diagnostics_contain("'BeginTransition' is required before 'Begin'."),
          "BeginTransition Begin warning");
    check(diagnostics_contain("'BeginTransition' is required before 'End'."),
          "BeginTransition End warning");
    if (nonfatal.value) {
        KvMapSnapshot snapshot{};
        check(kv_get_map_snapshot(nonfatal.value, KV_MAP_SNAPSHOT_VERSION,
                                  &snapshot, sizeof(snapshot)) != 0,
              "nonfatal diagnostics snapshot");
        check(snapshot.speed_limit_count == 1,
              "valid statement after syntax errors reaches IR");
    }
    check(diagnostics_contain("[WARN]maploader_parser.cpp:"),
          "map diagnostics identify maploader_parser.cpp");
    check(diagnostics_contain("[INFO]maploader_parser.cpp: loading map "),
          "map parser progress identifies maploader_parser.cpp");
    check(diagnostics_contain("[INFO]maploader_geometry.cpp: calculating track geometry"),
          "geometry progress identifies maploader_geometry.cpp");
    check(diagnostics_contain("[INFO]maploader_core.cpp: load timing:"),
          "load timing identifies maploader_core.cpp");
    check(diagnostics_contain("[INFO]maploader.cpp: "),
          "C ABI load completion identifies maploader.cpp");

    TempFixture invalid_cant_cant;
    {
        std::ofstream map(invalid_cant_cant.map_path,
                          std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\n"
            << "0;\n"
            << "Track['1'].Cant.Cant(10);\n";
    }
    clear_diagnostics();
    MapHandle invalid_cant_handle(kv_load_map_ex(
        invalid_cant_cant.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
    check(invalid_cant_handle.value != nullptr,
          "invalid Cant.Cant remains a nonfatal unsupported statement");
    check(diagnostics_contain("Unknown submethod") &&
              diagnostics_contain("track.cant.cant"),
          "invalid Track[].Cant.Cant is diagnosed instead of ignored");

    const std::filesystem::path resource_error_path =
        diagnostic_fixture.directory / "resource_errors.txt";
    {
        std::ofstream resource_error_map(
            resource_error_path, std::ios::binary | std::ios::trunc);
        resource_error_map << "BveTs Map 2.02:utf-8\n0;\n";
        for (std::string_view statement : resource_error_statements) {
            resource_error_map << statement << '\n';
        }
    }
    clear_diagnostics();
    MapHandle resource_errors(kv_load_map_ex(
        resource_error_path.u8string().c_str(), 25.0,
        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    check(resource_errors.value != nullptr, "resource diagnostics map returns a handle");
    check(diagnostics_contain("Resource list load failed: File not found"),
          "missing resource list warning");
    check(diagnostics_contain("file exists but cannot be opened"),
          "existing but unopenable resource list warning");
    check(diagnostics_contain("Invalid file header"),
          "invalid resource list header warning");

    // Station.List arrival/deperture sound keys require Sound.Load to precede
    // Station.Load in BVE's logical load order. Same-file cases order strictly
    // by source line/column; cross-file cases order by Include depth before
    // any global parse order, so these cases also prove the depth rule is not
    // a global-order comparison.
    const char* station_sound_keys_warning =
        "Sound.Load must appear before Station.Load when the Station List uses "
        "arrivalSoundKey or depertureSoundKey";
    const auto write_sound_list = [](const std::filesystem::path& path) {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output << "BveTs Sound List 2.00:utf-8\n"
               << "arr,arr.wav\n"
               << "dep,dep.wav\n";
    };

    TempFixture station_sound_order_ok;
    {
        std::ofstream map(station_sound_order_ok.map_path,
                          std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\n"
            << "0;\n"
            << "Sound.Load('sounds.csv');\n"
            << "Station.Load('stations.csv');\n";
    }
    write_sound_list(station_sound_order_ok.directory / "sounds.csv");
    {
        std::ofstream stations(station_sound_order_ok.directory / "stations.csv",
                               std::ios::binary | std::ios::trunc);
        stations << "BveTs Station List 2.00:utf-8\n"
                 << "STA,Station,09:00:00,09:01:00,30,09:00:00,1,20,100,arr,dep,1,0\n";
    }
    clear_diagnostics();
    MapHandle station_sound_ok_handle(kv_load_map_ex(
        station_sound_order_ok.path_utf8().c_str(), 25.0,
        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    check(station_sound_ok_handle.value != nullptr,
          "correct same-file Sound.Load order returns a handle");
    check(!diagnostics_contain(station_sound_keys_warning),
          "correct same-file Sound.Load order has no order warning");
    if (station_sound_ok_handle.value) {
        KvMapSnapshot snapshot{};
        check(kv_get_map_snapshot(station_sound_ok_handle.value,
                                  KV_MAP_SNAPSHOT_VERSION, &snapshot,
                                  sizeof(snapshot)) != 0,
              "correct same-file order snapshot");
        check(snapshot.station_list_count == 1,
              "correct same-file order keeps station rows");
    }

    TempFixture station_sound_order_bad;
    {
        std::ofstream map(station_sound_order_bad.map_path,
                          std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\n"
            << "0;\n"
            << "Station.Load('stations.csv');\n"
            << "Sound.Load('sounds.csv');\n";
    }
    write_sound_list(station_sound_order_bad.directory / "sounds.csv");
    {
        std::ofstream stations(station_sound_order_bad.directory / "stations.csv",
                               std::ios::binary | std::ios::trunc);
        stations << "BveTs Station List 2.00:utf-8\n"
                 << "STA,Station,09:00:00,09:01:00,30,09:00:00,1,20,100,arr,dep,1,0\n";
    }
    clear_diagnostics();
    MapHandle station_sound_bad_handle(kv_load_map_ex(
        station_sound_order_bad.path_utf8().c_str(), 25.0,
        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    check(station_sound_bad_handle.value != nullptr,
          "wrong same-file Sound.Load order still returns a handle");
    check(diagnostics_contain("[WARN]"),
          "wrong same-file Sound.Load order uses warning severity");
    check(!diagnostics_contain("[ERROR]"),
          "wrong same-file Sound.Load order is not an error");
    check(diagnostics_contain(station_sound_keys_warning),
          "wrong same-file Sound.Load order emits the order warning");
    check(diagnostics_contain("map.txt:3:1") &&
              diagnostics_contain("map.txt:4:1"),
          "order warning reports the Station.Load diagnostic location");
    if (station_sound_bad_handle.value) {
        KvMapSnapshot snapshot{};
        check(kv_get_map_snapshot(station_sound_bad_handle.value,
                                  KV_MAP_SNAPSHOT_VERSION, &snapshot,
                                  sizeof(snapshot)) != 0,
              "wrong same-file order snapshot");
        check(snapshot.station_list_count == 1,
              "wrong same-file order keeps station rows");
    }

    TempFixture station_sound_empty_keys;
    {
        std::ofstream map(station_sound_empty_keys.map_path,
                          std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\n"
            << "0;\n"
            << "Station.Load('stations.csv');\n"
            << "Sound.Load('sounds.csv');\n";
    }
    write_sound_list(station_sound_empty_keys.directory / "sounds.csv");
    {
        std::ofstream stations(station_sound_empty_keys.directory / "stations.csv",
                               std::ios::binary | std::ios::trunc);
        stations << "BveTs Station List 2.00:utf-8\n"
                 << "STA,Station,09:00:00,09:01:00,30,09:00:00,1,20,100,,,1,0\n";
    }
    clear_diagnostics();
    MapHandle station_sound_empty_handle(kv_load_map_ex(
        station_sound_empty_keys.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
    check(station_sound_empty_handle.value != nullptr,
          "empty station sound keys map returns a handle");
    check(!diagnostics_contain(station_sound_keys_warning),
          "empty arrival/deperture sound keys do not warn");

    // Cross-file depth cases: the entry map is depth 0 and the Include child
    // is depth 1, so the depth rule must override the global parse order even
    // when the entry statement's load is parsed after the child's.
    TempFixture station_sound_depth_ok;
    {
        std::ofstream child(station_sound_depth_ok.directory / "child.txt",
                            std::ios::binary | std::ios::trunc);
        child << "BveTs Map 2.02:utf-8\n"
              << "Station.Load('stations.csv');\n";
        std::ofstream map(station_sound_depth_ok.map_path,
                          std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\n"
            << "0;\n"
            << "Include 'child.txt';\n"
            << "Sound.Load('sounds.csv');\n";
    }
    write_sound_list(station_sound_depth_ok.directory / "sounds.csv");
    {
        std::ofstream stations(station_sound_depth_ok.directory / "stations.csv",
                               std::ios::binary | std::ios::trunc);
        stations << "BveTs Station List 2.00:utf-8\n"
                 << "STA,Station,09:00:00,09:01:00,30,09:00:00,1,20,100,arr,dep,1,0\n";
    }
    clear_diagnostics();
    MapHandle station_sound_depth_ok_handle(kv_load_map_ex(
        station_sound_depth_ok.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
    check(station_sound_depth_ok_handle.value != nullptr,
          "entry Sound.Load after child Station.Load returns a handle");
    check(!diagnostics_contain(station_sound_keys_warning),
          "entry file depth wins over global parse order (no warning)");

    TempFixture station_sound_depth_bad;
    {
        std::ofstream child(station_sound_depth_bad.directory / "child.txt",
                            std::ios::binary | std::ios::trunc);
        child << "BveTs Map 2.02:utf-8\n"
              << "Sound.Load('sounds.csv');\n";
        std::ofstream map(station_sound_depth_bad.map_path,
                          std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\n"
            << "0;\n"
            << "Include 'child.txt';\n"
            << "Station.Load('stations.csv');\n";
    }
    write_sound_list(station_sound_depth_bad.directory / "sounds.csv");
    {
        std::ofstream stations(station_sound_depth_bad.directory / "stations.csv",
                               std::ios::binary | std::ios::trunc);
        stations << "BveTs Station List 2.00:utf-8\n"
                 << "STA,Station,09:00:00,09:01:00,30,09:00:00,1,20,100,arr,dep,1,0\n";
    }
    clear_diagnostics();
    MapHandle station_sound_depth_bad_handle(kv_load_map_ex(
        station_sound_depth_bad.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
    check(station_sound_depth_bad_handle.value != nullptr,
          "entry Station.Load after child Sound.Load returns a handle");
    check(diagnostics_contain(station_sound_keys_warning),
          "entry Station.Load after deeper Sound.Load warns despite parse order");

    clear_diagnostics();
    MapHandle clean(kv_load_map_ex(
        fixture_path("map_errors_no_false_positive.txt").c_str(), 25.0,
        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    check(clean.value != nullptr, "diagnostics false-positive fixture loads");
    check(!diagnostics_contain("'BeginTransition' is required"),
          "one-argument Curve.Begin does not require BeginTransition");
    check(!diagnostics_contain("Unknown RepeaterKey"),
          "Repeater.End permits an undefined RepeaterKey");
    check(!diagnostics_contain("Parameter count error"),
          "legal Repeater variable arguments have no count warning");

    TempFixture unknown_signal_aspect;
    {
        std::ofstream map(unknown_signal_aspect.map_path,
                          std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\n"
            << "0;\n"
            << "Signal['missing'].Put(0,'0',0,0);\n";
    }
    clear_diagnostics();
    MapHandle unknown_signal_handle(kv_load_map_ex(
        unknown_signal_aspect.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
    check(unknown_signal_handle.value != nullptr, "unknown signal aspect map loads");
    check(diagnostics_contain("Unknown SignalAspectKey"),
          "unknown signal aspect key warning");

    TempFixture skipped_includes;
    {
        std::ofstream invalid_child(skipped_includes.directory / "invalid-include.txt",
                                    std::ios::binary | std::ios::trunc);
        invalid_child << "This is not a BVE map.\n0;\n";
        std::ofstream map(skipped_includes.map_path, std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\n"
            << "Include 'missing-include.txt';\n"
            << "Include 'invalid-include.txt';\n"
            << "0;\n"
            << "SpeedLimit.Begin(80);\n";
    }
    clear_diagnostics();
    MapHandle skipped_include_handle(kv_load_map_ex(
        skipped_includes.path_utf8().c_str(), 25.0,
        KV_LOAD_PREVIEW | KV_LOAD_EDIT_METADATA));
    check(skipped_include_handle.value != nullptr,
          "missing and invalid Includes do not reject the entry map");
    check(diagnostics_contain("[WARN]"), "skipped Includes use warning severity");
    check(!diagnostics_contain("[ERROR]"), "skipped Includes do not use error severity");
    check(diagnostics_contain("Include load skipped: missing-include.txt"),
          "missing Include warning identifies the skipped reference");
    check(diagnostics_contain("Include load skipped: invalid-include.txt"),
          "invalid Include warning identifies the skipped reference");
    if (skipped_include_handle.value) {
        KvMapSnapshot snapshot{};
        check(kv_get_map_snapshot(skipped_include_handle.value, KV_MAP_SNAPSHOT_VERSION,
                                  &snapshot, sizeof(snapshot)) != 0,
              "skipped Include snapshot");
        check(snapshot.speed_limit_count == 1,
              "valid statement after skipped Includes reaches IR");
        check(snapshot.file_structure_count == 3,
              "file structure retains skipped Include nodes");
        check(snapshot.source_file_count == 1,
              "skipped Include files are not loaded source files");
        std::uint64_t skipped_node_count = 0;
        for (std::uint64_t i = 0; i < snapshot.file_structure_count; ++i) {
            const KvFileStructureRow& node = snapshot.file_structure[i];
            const std::string include_path = map_string(snapshot, node.include_path);
            if (include_path != "missing-include.txt" &&
                include_path != "invalid-include.txt") {
                continue;
            }
            ++skipped_node_count;
            const std::string node_path = map_string(snapshot, node.absolute_path);
            bool source_file_found = false;
            for (std::uint64_t source_index = 0;
                 source_index < snapshot.source_file_count; ++source_index) {
                source_file_found = source_file_found ||
                    map_string(snapshot, snapshot.source_files[source_index].file_path) ==
                        node_path;
            }
            check(!source_file_found,
                  "skipped Include node is absent from loaded source files");
        }
        check(skipped_node_count == 2,
              "file structure retains both skipped Include nodes");
    }

    struct FatalCase {
        const char* file;
        const char* error_text;
    };
    const std::array<FatalCase, 1> fatal_cases{{
        {"map_error_invalid_header.txt", "Invalid file header"},
    }};
    for (const FatalCase& fatal : fatal_cases) {
        clear_diagnostics();
        MapHandle handle(kv_load_map_ex(fixture_path(fatal.file).c_str(), 25.0,
                                        KV_LOAD_PREVIEW));
        check(handle.value == nullptr, "fatal diagnostics fixture returns null");
        const char* error = kv_get_last_error();
        check(error && std::string_view(error).find(fatal.error_text) != std::string_view::npos,
              "fatal diagnostics last error");
        check(diagnostics_contain("[ERROR]"), "fatal diagnostics use error severity");
    }

    TempFixture include_cycle;
    {
        std::ofstream map(include_cycle.map_path, std::ios::binary | std::ios::trunc);
        map << "BveTs Map 2.02:utf-8\n"
            << "Include 'map.txt';\n";
    }
    clear_diagnostics();
    MapHandle cycle_handle(kv_load_map_ex(
        include_cycle.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
    check(cycle_handle.value == nullptr, "cyclic Include returns null");
    const char* cycle_error = kv_get_last_error();
    check(cycle_error &&
              std::string_view(cycle_error).find("Include cycle detected") !=
                  std::string_view::npos,
          "cyclic Include reports its cause");
    check(diagnostics_contain("[ERROR]"), "cyclic Include uses error severity");

    auto write_include_chain = [](TempFixture& fixture, size_t depth) {
        for (size_t level = 0; level < depth; ++level) {
            const std::filesystem::path path = level == 0
                ? fixture.map_path
                : fixture.directory / ("include-" + std::to_string(level) + ".txt");
            std::ofstream map(path, std::ios::binary | std::ios::trunc);
            map << "BveTs Map 2.02:utf-8\n";
            if (level + 1 < depth) {
                map << "Include 'include-" << level + 1 << ".txt';\n";
            } else {
                map << "0;\n";
            }
        }
    };

    TempFixture include_depth_64;
    write_include_chain(include_depth_64, 64);
    clear_diagnostics();
    MapHandle depth_64_handle(kv_load_map_ex(
        include_depth_64.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
    check(depth_64_handle.value != nullptr, "64-level Include chain loads");

    TempFixture include_depth_65;
    write_include_chain(include_depth_65, 65);
    clear_diagnostics();
    MapHandle depth_65_handle(kv_load_map_ex(
        include_depth_65.path_utf8().c_str(), 25.0, KV_LOAD_PREVIEW));
    check(depth_65_handle.value == nullptr, "65-level Include chain is rejected");
    const char* depth_error = kv_get_last_error();
    check(depth_error && std::string_view(depth_error).find(
                             "Include depth exceeds the supported limit of 64") !=
                             std::string_view::npos,
          "65-level Include chain reports its depth limit");
    check(diagnostics_contain("[ERROR]"), "Include depth error uses error severity");

    kv_set_log_callback(nullptr);
    std::cout << "maploader diagnostics contract "
              << (failures ? "FAIL" : "PASS") << '\n';
    return failures;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: typed_snapshot_tests "
                     "<snapshot|geometry|edit|diagnostics|signal-glare|slop|patch-bench|distance-plan-bench> "
                     "[fixture-root|map-path|1000|2000|4000] [--commit|middle|eof]\n";
        return 2;
    }
    const std::string mode = argv[1];
    if (mode == "snapshot") {
        bounded_tasks_contract();
        finite_distance_contract();
        snapshot_contract();
        signal_list_column_snapshot_contract();
        include_distance_scope_contract();
        map_argument_dispatch_contract();
        light_contract();
        return failures == 0 ? 0 : 1;
    }
    if (mode == "geometry") return geometry_projection_contract() == 0 ? 0 : 1;
    if (mode == "edit") {
        review_format_contract();
        return edit_contract() == 0 && failures == 0 ? 0 : 1;
    }
    if (mode == "slop") {
        untouched_object_key_contract();
        section_sparse_bounds_contract();
        repeater_section_field_rejection_contract();
        patch_sources_preview_contract();
        finite_distance_contract();
        return failures == 0 ? 0 : 1;
    }
    if (mode == "patch-bench" && (argc == 2 || argc == 3)) {
        size_t repetitions = 7;
        if (argc == 3) {
            const std::string argument = argv[2];
            if (argument.empty() || argument.size() > 2 ||
                argument.find_first_not_of("0123456789") != std::string::npos) return 2;
            repetitions = static_cast<size_t>(std::stoul(argument));
            if (repetitions < 5 || repetitions > 50) return 2;
        }
        return patch_sources_benchmark(repetitions);
    }
    if (mode == "distance-plan-bench" && argc == 4) {
        const std::string count = argv[2];
        const std::string target = argv[3];
        if ((count != "1000" && count != "2000" && count != "4000") ||
            (target != "middle" && target != "eof")) return 2;
        return distance_planning_benchmark(static_cast<size_t>(std::stoul(count)), target == "eof");
    }
    if (mode == "diagnostics" && argc == 3) {
        return diagnostics_contract(std::filesystem::path(argv[2])) == 0 ? 0 : 1;
    }
    if (mode == "signal-glare" && (argc == 3 || argc == 4)) {
        const bool commit = argc == 4 && std::string_view(argv[3]) == "--commit";
        if (argc == 4 && !commit) {
            std::cerr << "signal-glare accepts only --commit as its optional argument\n";
            return 2;
        }
        return signal_glare_headless(std::filesystem::path(argv[2]), commit);
    }
    std::cerr << "unknown mode: " << mode << '\n';
    return 2;
}
