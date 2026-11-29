/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Portions of the map parsing and track-geometry design are derived from or
 * reimplemented with reference to kobushi-trackviewer, Copyright (c) 2021-2024
 * konawasabi, licensed under Apache License 2.0.
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#pragma once
#include "operation_timing.h"

#include "maploader.h"

#include "diagnostics.h"
#include "text_decoder.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <iomanip>
#include <iostream>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <windows.h>

namespace kme::maploader::detail {

using SteadyClock = std::chrono::steady_clock;

constexpr double k_inf = std::numeric_limits<double>::infinity();
constexpr double k_pi = 3.141592653589793238462643383279502884;
inline constexpr size_t k_max_parallel_maploader_tasks = 32;

bool try_acquire_maploader_task_slot() noexcept;
void release_maploader_task_slot() noexcept;

template <typename Function>
auto launch_bounded_maploader_task(Function&& function)
    -> std::future<std::invoke_result_t<std::decay_t<Function>&>> {
    using Task = std::decay_t<Function>;
    using Result = std::invoke_result_t<Task&>;
    auto task = std::make_shared<Task>(std::forward<Function>(function));
    auto deferred = [task]() mutable -> Result {
        return (*task)();
    };
    if (!try_acquire_maploader_task_slot()) {
        return std::async(std::launch::deferred, std::move(deferred));
    }

    try {
        return std::async(std::launch::async, [task]() mutable -> Result {
            struct SlotRelease {
                ~SlotRelease() { release_maploader_task_slot(); }
            } slot_release;
            return (*task)();
        });
    } catch (const std::system_error&) {
        release_maploader_task_slot();
        return std::async(std::launch::deferred, std::move(deferred));
    } catch (...) {
        release_maploader_task_slot();
        throw;
    }
}

struct LoadTiming {
    double read_decode_seconds = 0.0;
    double parse_seconds = 0.0;
    double relocate_seconds = 0.0;
    double owntrack_seconds = 0.0;
    double snapshot_seconds = 0.0;
    std::vector<std::pair<std::string, double>> othertrack_seconds;
};

double elapsed_seconds_since(SteadyClock::time_point started_at);
class ScopedTimer {
public:
    explicit ScopedTimer(double* target)
        : target_(target), started_at_(SteadyClock::now()) {}

    ~ScopedTimer() {
        if (target_) *target_ += elapsed_seconds_since(started_at_);
    }

private:
    double* target_ = nullptr;
    SteadyClock::time_point started_at_;
};

class ActiveTimingScope {
public:
    explicit ActiveTimingScope(LoadTiming& timing);
    ~ActiveTimingScope();

private:
    LoadTiming* previous_ = nullptr;
};

std::string ascii_lower(std::string s);
std::string trim_field_copy(const std::string& s);
bool parse_finite_number(const std::string& text, double& value);
std::string_view other_track_parameter_digits(std::string_view field);
std::string format_c_decimal(double value, int significant_digits);
std::string format_stream_decimal(double value, int significant_digits);
std::string canonical_number(double value);
std::uint64_t stable_hash64(const std::string& text);
std::string hex64(std::uint64_t value);
double parse_first_version(const std::string& header);
std::string declared_encoding_from_header(const std::string& header);
std::vector<size_t> build_line_starts(const std::string& text);
struct LoadedText {
    std::string body;
    std::filesystem::path path;
    std::filesystem::path root;
    std::string normalized_path;
    std::string normalized_key;
    std::string encoding;
    std::string newline;
    std::string source_hash;
    std::vector<size_t> line_starts;
    size_t byte_length = 0;
    size_t body_offset = 0;
    int body_start_line = 1;
};

struct MapParseOptions {
    bool collect_edit_metadata = true;
    bool has_random_seed = false;
    std::uint64_t random_seed = 0;
};

struct SourceTextOverride {
    std::string file_path;
    std::string source_key;
    std::string text;
    std::string encoding;
    std::string newline;
    std::string base_hash;
    std::string current_hash;
    size_t byte_length = 0;
    bool utf8_bom = false;
    bool dirty = false;
};
using SourceTextOverrides = std::map<std::string, SourceTextOverride>;

std::string detect_newline(const std::string& text);
LoadedText load_header_text(const std::filesystem::path& path,
                            const std::string& head_str,
                            double min_version,
                            const SourceTextOverrides* overrides = nullptr,
                            bool collect_source_metadata = true,
                            std::string* full_text = nullptr,
                            bool* utf8_bom = nullptr);

/* Shared source-backed transaction primitive used by map and Scenario
   writeback. It verifies expected_hash immediately before replacement and
   validates the staged bytes against new_hash. */
void transactional_write_file(const std::filesystem::path& path,
                              const std::string& bytes,
                              const std::string& expected_hash,
                              const std::string& new_hash);
enum class ValueKind {
    Null,
    Number,
    String,
    ContinueValue,
};

struct Value {
    ValueKind kind = ValueKind::Null;
    double number = 0.0;
    std::string text;

    static Value null() { return {}; }
    static Value cont() { Value v; v.kind = ValueKind::ContinueValue; return v; }
    static Value num(double d) { Value v; v.kind = ValueKind::Number; v.number = d; return v; }
    static Value str(std::string s) { Value v; v.kind = ValueKind::String; v.text = std::move(s); return v; }

    bool is_null() const { return kind == ValueKind::Null; }
    bool is_number() const { return kind == ValueKind::Number; }
    bool is_string() const { return kind == ValueKind::String; }
    bool is_continue() const { return kind == ValueKind::ContinueValue; }
};

using VariableEnvironment = std::unordered_map<std::string, Value>;
using VariableEnvironmentSnapshot = std::shared_ptr<const VariableEnvironment>;

double as_number(const Value& value, double fallback = 0.0);
std::string as_text(const Value& value);
std::string truncated_integer_or_number_text(double value);
std::string key_text(const Value& value);
std::string track_key_display_text(const Value& value);
Value track_key_from_display_text(const std::string& text);
Value pretrain_time_from_edit_text(const std::string& text);
const Value& arg_or_null(const std::vector<Value>& values, size_t index = 0);
inline bool csv_comment_starts_at(std::string_view text, size_t index) {
    return index < text.size() && (text[index] == '#' ||
        (text[index] == '/' && index + 1 < text.size() && text[index + 1] == '/'));
}
template<class ReadByte, class EndField>
size_t scan_csv_fields(std::string_view line, bool stop_on_comment,
                       ReadByte&& read_byte, EndField&& end_field) {
    bool quoted = false;
    size_t start = 0;
    size_t i = 0;
    for (; i < line.size(); ++i) {
        const char ch = line[i];
        if (ch == '"') {
            if (quoted && i + 1 < line.size() && line[i + 1] == '"') {
                read_byte(ch);
                ++i;
            } else {
                quoted = !quoted;
            }
        } else if (!quoted && ch == ',') {
            end_field(line.substr(start, i - start));
            start = i + 1;
        } else if (!quoted && stop_on_comment && csv_comment_starts_at(line, i)) {
            break;
        } else {
            read_byte(ch);
        }
    }
    end_field(line.substr(start, i - start));
    return i;
}

struct ResourceListLine {
    std::vector<std::string> fields;
    std::string comment;
};
ResourceListLine parse_resource_list_line(std::string_view line);
std::string replace_resource_list_comment(std::string_view line,
                                          size_t comment_start,
                                          std::string_view content);
std::string strip_ini_comment_copy(const std::string& line);
std::string trim_matching_quotes(std::string text);
enum class SoundBufferCountKind { Omitted, Valid, Invalid };
struct SoundBufferCount {
    SoundBufferCountKind kind;
    int value;
};
SoundBufferCount parse_sound_buffer_count(const std::string& text);

constexpr size_t k_no_source_ref = std::numeric_limits<size_t>::max();
inline constexpr const char* k_root_include_invocation_key = "root";
struct SourceFileRecord {
    std::string file_path;
    std::string source_key;
    std::string display_path;
    std::string encoding;
    std::string newline;
    std::string source_hash;
    size_t byte_length = 0;
};

struct FileStructureRecord {
    size_t parent_index = k_no_source_ref;
    std::string include_path;
    std::string absolute_path;
};

struct SourceSpan {
    size_t source_file_index = k_no_source_ref;
    size_t include_stack_index = k_no_source_ref;
    size_t include_invocation_index = k_no_source_ref;
    size_t byte_start = 0;
    size_t byte_end = 0;
    int line = 1;
    int column = 1;
    int line_end = 1;
    int column_end = 1;
};

struct ParsedStatement {
    std::string edit_id;
    std::string statement_kind;
    SourceSpan source;
    std::string raw_text;
    std::string raw_text_preview;
    std::string raw_arguments;
    std::vector<Value> evaluated_values;
    std::shared_ptr<const VariableEnvironment> variable_environment;
    std::string distance_expression;
    double distance_value = 0.0;
    int global_order = 0;
    int editable_element_count = 0;
};

struct EditSourceRef {
    size_t statement_index = k_no_source_ref;
    int element_index = 0;

    bool valid() const {
        return statement_index != k_no_source_ref;
    }
};

struct MapDiagnostic {
    std::string file_path;
    int line = 1;
    int column = 1;
    std::string statement_kind;
    std::string message;
};

enum class ResourceListLoadKind {
    Station,
    Structure,
    Signal,
    Sound,
    Sound3D,
};

struct ResourceListHeader {
    const char* prefix;
    double minimum_version;
};

inline const ResourceListHeader& resource_list_header(ResourceListLoadKind kind) {
    static constexpr ResourceListHeader headers[] = {
        {"BveTs Station List ", 0.04},
        {"BveTs Structure List ", 1.0},
        {"BveTs Signal Aspects List ", 2.0},
        {"BveTs Sound List ", 2.0},
        {"BveTs Sound List ", 2.0},
    };
    return headers[static_cast<size_t>(kind)];
}

struct VariableAssignment {
    std::string normalized_name;
    std::string source_name;
    Value value;
    std::string expression;
    std::string file_path;
    int order = 0;
    MapDiagnostic source;
};

struct ResourceListLoad {
    ResourceListLoadKind kind = ResourceListLoadKind::Station;
    std::string evaluated_path;
    std::string raw_argument;
    std::string resolved_path;
    std::string file_path;
    int order = 0;
    // Depth of the owning Map file in the Include stack (entry map = 0).
    // Internal-only provenance for post-parse ordering rules; never serialized.
    size_t include_depth = 0;
    MapDiagnostic source;
};

enum class DeferredKeyKind {
    Structure,
    Sound,
    Sound3D,
    Station,
    SignalAspect,
    Train,
};

struct DeferredKeyReference {
    DeferredKeyKind kind = DeferredKeyKind::Structure;
    std::string key;
    std::string display_key;
    MapDiagnostic source;
};

enum class TransitionEventKind {
    CurveBeginTransition,
    CurveBegin,
    CurveBeginCircular,
    CurveEnd,
    GradientBeginTransition,
    GradientBegin,
    GradientEnd,
};

struct TransitionEvent {
    TransitionEventKind kind = TransitionEventKind::CurveBeginTransition;
    int argument_count = 0;
    MapDiagnostic source;
};

struct OwnTrackEvent {
    double distance = 0.0;
    std::string key;
    Value value;
    std::string flag;
    EditSourceRef edit_ref;
};

struct CurveEditRow {
    double distance = 0.0;
    std::string method;
    Value radius;
    Value cant;
    int argument_count = 0;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
};

struct GradientEditRow {
    double distance = 0.0;
    std::string method;
    Value gradient;
    int argument_count = 0;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
};

struct OtherTrackChange {
    double distance = 0.0;
    Value track_key;
    std::string method;
    std::vector<Value> parameters;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
};

struct OtherTrackEvent {
    double distance = 0.0;
    std::string track_key;
    std::string key;
    Value value;
    std::string flag;
    EditSourceRef edit_ref;
};

struct StructureLoad {
    double distance = 0.0;
    std::string method;
    Value load_file_path;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
};

struct StructureModel {
    std::string structure_key;
    std::string file_path;
    size_t source_file_index = k_no_source_ref;
    EditSourceRef edit_ref;
    std::string comment;
};

struct SoundListEntry {
    std::string sound_key;
    std::string file_path;
    int buffer_count = 1;
    bool is_3d = false;
    size_t source_file_index = k_no_source_ref;
    EditSourceRef edit_ref;
    std::string comment;
};

struct OtherTrainDefinition {
    double distance = 0.0;
    std::string method;
    Value train_key;
    Value load_file_path;
    std::string resolved_file_path;
    Value track_key;
    Value direction;
    std::string source_file_path;
    int order = 0;
    EditSourceRef edit_ref;
};

struct OtherTrainEnable {
    double distance = 0.0;
    Value train_key;
    Value time;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
    MapDiagnostic source;
};

struct OtherTrainStop {
    double distance = 0.0;
    Value train_key;
    Value decelerate;
    Value stop_time;
    Value accelerate;
    Value speed;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
};

struct OtherTrainReferencedKey {
    std::string key;
    std::string file_path;
    EditSourceRef edit_ref;
};

struct MapSoundPlay {
    double distance = 0.0;
    Value sound_key;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
};

struct MapSound3DPut {
    double distance = 0.0;
    Value sound_key;
    double x = 0.0;
    double y = 0.0;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
};

struct SectionBegin {
    double distance = 0.0;
    std::string method;
    std::vector<Value> signal_indices;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
};

struct SectionSpeedLimit {
    double distance = 0.0;
    std::string method;
    std::vector<Value> speeds;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
};

struct SignalAspectSourceValues {
    std::string signal_aspect_key;
    std::vector<std::string> structure_keys;
    size_t main_structure_key_count = 0;
    std::string comment;
    std::vector<std::string> glare_comments;
};

struct SignalAspect : SignalAspectSourceValues {
    EditSourceRef edit_ref;
};

struct SignalPut {
    double distance = 0.0;
    Value signal_aspect_key;
    Value section;
    Value track_key;
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double rx = 0.0;
    double ry = 0.0;
    double rz = 0.0;
    double tilt = 0.0;
    double span = 0.0;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
};

struct BeaconPut {
    double distance = 0.0;
    Value type;
    Value section;
    Value send_data;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
};

struct PreTrainPass {
    double distance = 0.0;
    Value pass_time;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
};

struct RollingNoiseChange {
    double distance = 0.0;
    Value index;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
};

struct FlangeNoiseChange {
    double distance = 0.0;
    Value index;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
};

struct JointNoisePlay {
    double distance = 0.0;
    Value index;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
};

struct StructurePut {
    double distance = 0.0;
    std::string method;
    Value structure_key;
    Value track_key;
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double rx = 0.0;
    double ry = 0.0;
    double rz = 0.0;
    double tilt = 0.0;
    double span = 0.0;
    Value track_key1;
    Value track_key2;
    double flag = 0.0;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
};

struct RepeaterEvent {
    double distance = 0.0;
    std::string method;
    Value repeater_key;
    Value track_key;
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double rx = 0.0;
    double ry = 0.0;
    double rz = 0.0;
    double tilt = 0.0;
    double span = 0.0;
    double interval = 0.0;
    std::vector<Value> structure_keys;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
};

struct IrregularityChange {
    double distance = 0.0;
    double x = 0.0;
    double y = 0.0;
    double r = 0.0;
    double lx = 0.0;
    double ly = 0.0;
    double lr = 0.0;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
};

struct BackgroundChange {
    double distance = 0.0;
    Value structure_key;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
};

struct AdhesionChange {
    double distance = 0.0;
    Value a;
    Value b;
    Value c;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
};

struct CabIlluminanceChange {
    double distance = 0.0;
    Value value;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
};

struct FogChange {
    double distance = 0.0;
    Value density;
    Value red;
    Value green;
    Value blue;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
};

struct LegacyFogChange {
    double distance = 0.0;
    double start = 0.0;
    double end = 0.0;
    double red = 0.0;
    double green = 0.0;
    double blue = 0.0;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
};

struct LightColor {
    double red = 0.0;
    double green = 0.0;
    double blue = 0.0;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
    MapDiagnostic source;
};

struct CreatorMessage {
    std::string content;
    std::string file_path;
    int line = 1;
    int order = 0;
    EditSourceRef edit_ref;
    // Retain every invocation for Include-subtree lifetime validation, while
    // exposing just one physical message to snapshot consumers.
    std::vector<EditSourceRef> include_refs;
};

inline constexpr const char* k_creator_message_prefix =
    "//--kme--message-from-creator:\"";
bool parse_creator_message_comment(std::string_view comment, std::string& content);
bool valid_creator_message_content(const std::string& content);

struct LightDirection {
    double distance = 0.0;
    double pitch = 0.0;
    double yaw = 0.0;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
    MapDiagnostic source;
};

struct DrawDistanceChange {
    double distance = 0.0;
    double value = 0.0;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
};

struct SpeedLimitEvent {
    double distance = 0.0;
    Value speed;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
};

struct StationPut {
    double distance = 0.0;
    Value station_key;
    Value door;
    Value margin1;
    Value margin2;
    std::string file_path;
    int order = 0;
    EditSourceRef edit_ref;
    MapDiagnostic source;
};

struct StationListEntry {
    std::array<std::string, 13> fields{};
    int order = 0;
    EditSourceRef edit_ref;
    std::string comment;
};

inline constexpr std::array<const char*, 13> k_station_list_field_names = {
    "stationKey", "stationName", "arrivalTime", "depertureTime", "stoppageTime",
    "defaultTime", "signalFlag", "alightingTime", "passengers", "arrivalSoundKey",
    "depertureSoundKey", "doorReopen", "stuckInDoor"
};

inline constexpr bool station_list_empty_field_defaults_to_zero(
    size_t field_index) {
    switch (field_index) {
    case 4:  // stoppageTime
    case 6:  // signalFlag
    case 7:  // alightingTime
    case 8:  // passengers
    case 11: // doorReopen
    case 12: // stuckInDoor
        return true;
    default:
        return false;
    }
}

inline std::string normalized_station_list_edit_value(const std::string& input,
                                                      size_t field_index) {
    std::string value = trim_field_copy(input);
    if (value.find_first_of("\r\n") != std::string::npos) {
        throw std::runtime_error(
            std::string("Station.List field cannot contain a line break: ") +
            k_station_list_field_names[field_index]);
    }
    if (value.empty() && station_list_empty_field_defaults_to_zero(field_index)) {
        return "0";
    }
    return value;
}

inline std::string normalized_signal_aspect_edit_value(
    const std::string& input,
    const std::string& field_name,
    bool required) {
    std::string value = trim_field_copy(input);
    if (value.find_first_of("\r\n") != std::string::npos) {
        throw std::runtime_error(
            "Signal aspect field cannot contain a line break: " + field_name);
    }
    if (required && value.empty()) {
        throw std::runtime_error(
            "required edit field is empty: " + field_name);
    }
    return value;
}

inline constexpr std::array<const char*, 2> k_structure_list_field_names = {
    "structureKey", "filePath"
};

inline constexpr std::array<const char*, 3> k_sound_list_field_names = {
    "soundKey", "filePath", "bufferCount"
};

inline std::string normalized_resource_list_edit_value(const std::string& input,
                                                       const char* field_name) {
    std::string value = trim_field_copy(input);
    if (value.find_first_of("\r\n") != std::string::npos) {
        throw std::runtime_error(
            std::string("resource-list field cannot contain a line break: ") +
            field_name);
    }
    return value;
}

inline std::string normalized_sound_buffer_count_edit_value(const std::string& input) {
    const std::string value =
        normalized_resource_list_edit_value(input, "bufferCount");
    if (parse_sound_buffer_count(value).kind == SoundBufferCountKind::Invalid) {
        throw std::runtime_error(
            "bufferCount must be empty or a positive integer");
    }
    return value;
}

struct Matrix {
    std::vector<double> data;
    size_t rows = 0;
    size_t cols = 0;

    void clear(size_t c) {
        data.clear();
        rows = 0;
        cols = c;
    }

    void reserve_rows(size_t row_count) {
        if (cols != 0) data.reserve(row_count * cols);
    }

    void push(std::initializer_list<double> row) {
        if (cols == 0) cols = row.size();
        data.insert(data.end(), row.begin(), row.end());
        ++rows;
    }
};

struct MapSnapshotStorage {
    KvMapSnapshot view{};
    std::string string_arena;
    std::vector<KvValue> values;
    std::vector<KvStringRef> string_refs;
    std::vector<KvFileStructureRow> file_structure;
    std::vector<KvSourceFileRow> source_files;
    std::vector<KvOtherTrackRow> other_tracks;
    std::vector<KvTrackEventRow> own_track_events;
    std::vector<KvTrackEventRow> other_track_events;
    std::vector<KvCurveRow> curves;
    std::vector<KvGradientRow> gradients;
    std::vector<KvOtherTrackChangeRow> other_track_changes;
    std::vector<KvStationPositionRow> station_positions;
    std::vector<KvStationNameRow> station_names;
    std::vector<KvStationPutRow> station_puts;
    std::vector<KvStationListRow> station_list;
    std::vector<KvStructureLoadRow> structure_loads;
    std::vector<KvStructurePutRow> structure_puts;
    std::vector<KvStructureBetweenRow> structure_betweens;
    std::vector<KvStructureModelRow> structure_models;
    std::vector<KvOtherTrainDefinitionRow> other_train_definitions;
    std::vector<KvReferencedKeyRow> other_train_structure_keys;
    std::vector<KvReferencedKeyRow> other_train_sound_3d_keys;
    std::vector<KvOtherTrainEnableRow> other_train_enables;
    std::vector<KvOtherTrainStopRow> other_train_stops;
    std::vector<KvSectionRow> section_begins;
    std::vector<KvSectionRow> section_speed_limits;
    std::vector<KvSignalAspectRow> signal_aspects;
    std::vector<KvSignalPutRow> signal_puts;
    std::vector<KvBeaconRow> beacons;
    std::vector<KvPreTrainRow> pretrains;
    std::vector<KvSoundListRow> sound_list;
    std::vector<KvMapSoundRow> map_sounds;
    std::vector<KvMapSound3DRow> map_sounds_3d;
    std::vector<KvNoiseRow> rolling_noises;
    std::vector<KvNoiseRow> flange_noises;
    std::vector<KvNoiseRow> joint_noises;
    std::vector<KvRepeaterRow> repeaters;
    std::vector<KvIrregularityRow> irregularities;
    std::vector<KvBackgroundRow> backgrounds;
    std::vector<KvAdhesionRow> adhesions;
    std::vector<KvCabIlluminanceRow> cab_illuminance;
    std::vector<KvFogRow> fogs;
    std::vector<KvLegacyFogRow> legacy_fogs;
    std::vector<KvLightColorRow> light_ambient;
    std::vector<KvCreatorMessageRow> creator_messages;
    std::vector<KvLightColorRow> light_diffuse;
    std::vector<KvLightDirectionRow> light_direction;
    std::vector<KvDrawDistanceRow> draw_distances;
    std::vector<KvSpeedLimitRow> speed_limits;
    std::vector<KvVariableAssignmentRow> variable_assignments;
    std::vector<KvResourceListLoadRow> resource_list_loads;
    std::vector<KvStatementRow> statements;
    std::vector<KvElementRow> elements;
};

struct SceneGeometrySnapshotStorage {
    KvSceneGeometrySnapshot view{};
    std::string string_arena;
    std::vector<KvSceneTrackRow> other_tracks;
};

struct EditTargetSnapshotStorage {
    KvEditTargetSnapshot view{};
    std::string string_arena;
    std::vector<KvStringRef> string_refs;
};

struct EditReportSnapshotStorage {
    KvEditReportSnapshot view{};
    std::string string_arena;
    std::vector<KvStringRef> string_refs;
    std::vector<KvDistanceBoundaryRow> boundaries;
    std::vector<KvStringRef> changed_files;
    std::vector<KvEditCommittedFileRow> committed_files;
    std::vector<KvEditCommittedRow> committed_rows;
    std::vector<KvStringRef> warnings;
    std::vector<KvStringRef> blocking_errors;
    std::vector<KvDistanceResolutionRow> resolution_requests;
    std::vector<KvEditPreviewRow> previews;
};

struct SourceContextEnvironment {
    VariableEnvironmentSnapshot entry;
    VariableEnvironmentSnapshot exit;
    double exit_distance = 0.0;
};

struct MapContext;
struct EditableTarget;

struct EditableTargetLocation {
    const char* row_kind;
    size_t storage_index;
    size_t row_index;
    EditableTarget (*restore)(const MapContext&, const EditableTargetLocation&);
};

using EditableTargetIndex = std::unordered_map<std::string, EditableTargetLocation>;

struct MapContext {
    std::filesystem::path rootpath;
    std::string rootpath_utf8;
    std::string entry_file_path;
    std::string current_file_path;
    std::vector<std::string> include_stack;
    std::string current_include_invocation_key;
    size_t current_include_invocation_index = k_no_source_ref;
    SourceTextOverrides source_overrides;
    double unit_distance = 25.0;
    double distance = 0.0;
    std::string distance_expression;
    int parse_order = 0;
    int edit_order = 0;
    VariableEnvironment variables;
    std::vector<VariableAssignment> variable_assignments;
    std::vector<ResourceListLoad> resource_list_loads;
    VariableEnvironmentSnapshot variable_environment_snapshot;
    // Parser-owned execution boundaries, keyed by physical file and Include
    // invocation. EOF placement must observe assignments and Includes executed
    // after the last distance anchor, not a statement's pre-execution snapshot.
    std::map<std::pair<std::string, std::string>, SourceContextEnvironment>
        source_context_environments;
    std::set<std::string> external_variable_reads;
    std::set<std::string> variable_writes;
    std::vector<double> controlpoints;
    std::vector<OwnTrackEvent> own_track;
    std::vector<CurveEditRow> curves;
    std::vector<GradientEditRow> gradients;
    std::vector<OtherTrackChange> other_track_changes;
    std::map<double, std::string> station_position;
    std::map<std::string, std::string> station_key;
    std::vector<StationPut> station_puts;
    // Preserve every physical Station.List definition in source order. Empty
    // keys remain editable source rows but never enter the lookup index;
    // duplicate non-empty keys keep the last-definition-wins lookup contract.
    std::vector<StationListEntry> station_list;
    std::map<std::string, std::vector<OtherTrackEvent>> othertrack;
    std::vector<std::string> othertrack_order;
    std::map<std::string, std::pair<double, double>> othertrack_range;
    std::vector<StructureLoad> structure_loads;
    std::vector<StructureModel> structure_models;
    std::vector<SoundListEntry> sound_list;
    std::vector<OtherTrainDefinition> other_trains;
    std::vector<OtherTrainEnable> other_train_enables;
    std::vector<OtherTrainStop> other_train_stops;
    std::vector<OtherTrainReferencedKey> other_train_structure_keys;
    std::vector<OtherTrainReferencedKey> other_train_sound_3d_keys;
    std::set<std::string> parsed_other_train_files;
    std::vector<MapSoundPlay> map_sounds;
    std::vector<MapSound3DPut> map_sound_3d;
    std::vector<RollingNoiseChange> rolling_noises;
    std::vector<FlangeNoiseChange> flange_noises;
    std::vector<JointNoisePlay> joint_noises;
    std::vector<StructurePut> structure_puts;
    std::vector<StructurePut> structure_betweens;
    std::vector<RepeaterEvent> repeaters;
    std::vector<SectionBegin> section_begins;
    std::vector<SectionSpeedLimit> section_speed_limits;
    std::vector<SignalAspect> signal_aspects;
    std::vector<SignalPut> signal_puts;
    std::vector<BeaconPut> beacons;
    std::vector<PreTrainPass> pretrains;
    std::vector<IrregularityChange> irregularities;
    std::vector<BackgroundChange> backgrounds;
    std::vector<AdhesionChange> adhesions;
    std::vector<CabIlluminanceChange> cab_illuminance;
    std::vector<FogChange> fogs;
    std::vector<LegacyFogChange> legacy_fogs;
    std::vector<LightColor> light_ambient;
    std::vector<CreatorMessage> creator_messages;
    std::vector<LightColor> light_diffuse;
    std::vector<LightDirection> light_direction;
    std::vector<DrawDistanceChange> draw_distances;
    std::vector<SpeedLimitEvent> speedlimits;
    Matrix owntrack_buffer;
    Matrix curveradius_buffer;
    Matrix structure_put_buffer;
    std::map<std::string, Matrix> othertrack_buffers;
    Matrix scene_owntrack_buffer;
    std::map<std::string, Matrix> scene_othertrack_buffers;
    std::array<double, 5> scene_geometry_parameters{0.0, 0.0, 0.0, 0.0, 0.0};
    bool scene_geometry_valid = false;
    std::array<double, 3> cp_arbdistribution{0.0, 0.0, 0.0};
    std::array<double, 3> cp_arbdistribution_default{0.0, 0.0, 0.0};
    std::array<double, 2> cp_defaultrange{0.0, 0.0};
    bool cp_arbdistribution_explicit = false;
    std::unique_ptr<MapSnapshotStorage> map_snapshot;
    std::unique_ptr<SceneGeometrySnapshotStorage> scene_snapshot;
    std::unique_ptr<EditTargetSnapshotStorage> edit_target_snapshot;
    std::unique_ptr<EditReportSnapshotStorage> edit_report_snapshot;
    std::uint64_t content_revision = 1;
    std::uint64_t geometry_revision = 1;
    std::uint64_t scene_revision = 1;
    std::uint64_t edit_report_revision = 0;
    LoadTiming timing;
    bool load_timing_logged = false;
    MapParseOptions parse_options;
    std::vector<FileStructureRecord> file_structure;
    std::vector<SourceFileRecord> source_files;
    std::unordered_map<std::string, size_t> source_file_indices;
    std::vector<std::vector<std::string>> include_stacks;
    std::unordered_map<std::string, size_t> include_stack_indices;
    std::vector<std::string> include_invocation_keys;
    std::unordered_map<std::string, size_t> include_invocation_indices;
    // editIds are derived from global_order, which changes when statements move.
    // These maps keep element identities stable for the lifetime of one loaded
    // editing session while retaining the native IDs needed after a disk reset.
    std::unordered_map<std::string, std::string> native_element_edit_id_to_stable;
    std::unordered_map<std::string, std::string> disk_native_element_edit_id_to_stable;
    std::unordered_map<std::string, std::string> disk_source_hashes_for_stable_ids;
    mutable std::unordered_map<std::string, std::string> element_edit_id_cache;
    std::unique_ptr<EditableTargetIndex> editable_target_index;
    std::vector<ParsedStatement> parsed_statements;
    std::vector<MapDiagnostic> diagnostics;
    std::vector<DeferredKeyReference> deferred_key_references;
    std::vector<TransitionEvent> transition_events;
    size_t active_statement_index = k_no_source_ref;
    int active_statement_next_element_index = 0;
    std::string edit_validation_fingerprint;
    bool edit_validation_current = false;

    int next_parse_order() {
        return ++parse_order;
    }

    int next_edit_order() {
        return ++edit_order;
    }
};

VariableEnvironmentSnapshot current_variable_environment_snapshot(MapContext& ctx);
void rebuild_variable_environment_snapshot(MapContext& ctx);

LoadedText load_header_text(const MapContext& ctx,
                            const std::filesystem::path& path,
                            const std::string& head_str,
                            double min_version);
std::string normalized_source_path(const std::filesystem::path& path);
std::string normalized_source_key(std::string path);
size_t find_source_file_index(const MapContext& ctx, const std::string& file_path);
std::string current_source_text(const MapContext& ctx, const std::string& file_path);
size_t register_source_file_index(MapContext& ctx, const LoadedText& loaded);
void register_source_file(MapContext& ctx, const LoadedText& loaded);
std::string include_stack_key(const std::vector<std::string>& stack);
size_t intern_include_stack(MapContext& ctx, const std::vector<std::string>& stack);
std::string make_include_invocation_key(const std::string& parent_key,
                                        const std::string& source_key,
                                        size_t byte_start,
                                        size_t byte_end,
                                        size_t occurrence);
size_t intern_include_invocation_key(MapContext& ctx, const std::string& key);
const SourceFileRecord* source_file_record(const MapContext& ctx, const SourceSpan& span);
const std::string& source_file_path(const MapContext& ctx, const SourceSpan& span);
const std::string& source_file_key(const MapContext& ctx, const SourceSpan& span);
const std::vector<std::string>& source_include_stack(const MapContext& ctx, const SourceSpan& span);
const std::string& source_include_invocation_key(const MapContext& ctx, const SourceSpan& span);
int utf8_column_count(const std::string& text, size_t begin, size_t end);
std::pair<int, int> line_column_for_body_pos(const LoadedText& loaded, size_t body_pos);
SourceSpan make_source_span(MapContext& ctx,
                            const LoadedText& loaded,
                            size_t body_start,
                            size_t body_end,
                            const std::vector<std::string>& include_stack);
std::vector<std::string> include_stack_for_file(const MapContext& ctx, const std::filesystem::path& path);
std::string raw_text_preview(std::string text);
std::string make_edit_id(const std::string& source_key, int global_order,
                         const std::string& kind, int element_index);
size_t add_parsed_statement(MapContext& ctx,
                            std::string kind,
                            SourceSpan source,
                            std::string raw_text,
                            std::string raw_arguments,
                            std::vector<Value> evaluated_values,
                            std::string distance_expression,
                            double distance_value);
EditSourceRef next_active_edit_ref(MapContext& ctx, bool editable = true);
template <typename Row>
void attach_active_edit_ref(MapContext& ctx, Row& row) {
    row.edit_ref = next_active_edit_ref(ctx);
}
template <typename Row>
void attach_active_noneditable_ref(MapContext& ctx, Row& row) {
    row.edit_ref = next_active_edit_ref(ctx, false);
}

struct ActiveStatementScope {
    MapContext& ctx;
    size_t old_index = k_no_source_ref;
    int old_next_element = 0;

    ActiveStatementScope(MapContext& context, size_t statement_index)
        : ctx(context), old_index(context.active_statement_index),
          old_next_element(context.active_statement_next_element_index) {
        ctx.active_statement_index = statement_index;
        ctx.active_statement_next_element_index = 0;
    }

    ~ActiveStatementScope() {
        ctx.active_statement_index = old_index;
        ctx.active_statement_next_element_index = old_next_element;
    }
};


std::vector<size_t> merge_source_file_records(MapContext& dest, const MapContext& child);
std::vector<size_t> merge_include_stacks(MapContext& dest, const MapContext& child);
std::vector<size_t> merge_include_invocation_keys(MapContext& dest, const MapContext& child);
void offset_edit_ref(EditSourceRef& ref, size_t statement_index_base);

template <typename Fn>
void for_each_loaded_body_line(const LoadedText& loaded, Fn&& fn) {
    size_t pos = 0;
    int line_number = loaded.body_start_line;
    while (pos <= loaded.body.size()) {
        const TextLineSpan line = text_line_span(loaded.body, pos);
        const size_t content_end = line.content_end;
        fn(loaded.body.substr(pos, content_end - pos), pos, content_end, line_number);
        if (!line.has_terminator()) break;
        pos = line.next_begin;
        ++line_number;
    }
}

std::vector<Value> values_from_fields(const std::vector<std::string>& fields);
EditSourceRef add_loaded_line_statement(MapContext& ctx,
                                        const LoadedText& loaded,
                                        const std::vector<std::string>& include_stack,
                                        const std::string& kind,
                                        size_t line_start,
                                        size_t line_end,
                                        const std::string& line,
                                        const std::vector<std::string>& fields,
                                        bool editable);
void extend_loaded_line_statement(
    MapContext& ctx,
    const LoadedText& loaded,
    const std::vector<std::string>& include_stack,
    const EditSourceRef& ref,
    size_t line_end,
    const std::vector<std::string>& fields);
SignalAspectSourceValues parse_signal_aspect_source_values(
    const std::string& source_text);
std::string signal_aspect_structure_key_field_name(size_t zero_based_index);
bool parse_signal_aspect_structure_key_field_name(
    const std::string& field_name,
    size_t& zero_based_index);
std::string glare_comment_field_name(size_t zero_based_index);
bool parse_glare_comment_field_name(const std::string& field_name, size_t& zero_based_index);
struct MapEditChange;
std::string build_signal_aspect_statement(
    const MapEditChange& change,
    const ParsedStatement& statement,
    std::string_view inserted_newline = "\n");
bool value_equal(const Value& a, const Value& b);
bool variable_value_matches(const std::unordered_map<std::string, Value>& current,
                            const std::unordered_map<std::string, Value>& seed,
                            const std::string& key);
void note_variable_read(MapContext& ctx, const std::string& key);
void note_variable_write(MapContext& ctx, const std::string& key);
std::string format_seconds(double seconds);
void log_load_timing(const MapContext& ctx);
void add_controlpoint(MapContext& ctx, double value);
bool set_distance(MapContext& ctx, double value);
void put_own(MapContext& ctx, const std::string& key, const Value& value, const std::string& flag = "");
std::vector<OtherTrackEvent>& ensure_othertrack(MapContext& ctx, const std::string& key);
void put_other(MapContext& ctx, const Value& track_key, const std::string& element_key,
               const Value& value, const std::string& flag = "");

void relocate(MapContext& ctx);
size_t validate_control_point_distribution(double start, double end, double step);
void generate_geometry(MapContext& ctx, double unitdist,
                       bool has_arb, double arb_start, double arb_end, double arb_step);
void generate_scene_geometry(MapContext& ctx, double unitdist, double min_step, double max_step,
                             double max_angle_degrees, double max_chord_error);

const KvMapSnapshot& build_map_snapshot(MapContext& ctx);
const KvSceneGeometrySnapshot& build_scene_geometry_snapshot(MapContext& ctx);
void invalidate_map_snapshot(MapContext& ctx, bool content_changed,
                             bool geometry_changed);
void invalidate_scene_geometry_snapshot(MapContext& ctx, bool scene_changed);
std::string statement_edit_id(MapContext& ctx, ParsedStatement& statement);
std::string native_element_edit_id(const MapContext& ctx, const EditSourceRef& ref,
                                   const std::string& row_kind);
std::string element_edit_id(const MapContext& ctx, const EditSourceRef& ref,
                            const std::string& row_kind);

// Returns station-list entries in the canonical parse-order used by the
// snapshot builder. The same ordering must be used by edit-target lookup and
// committed-row population so that station.list row indices stay stable
// across map snapshots, edit reports, and the GUI table cache.
std::vector<const StationListEntry*> ordered_station_list_entries(const MapContext& ctx);

template<class Visit>
void visit_edit_row_families(const MapContext& ctx,
                             const std::vector<const StationListEntry*>& station_entries,
                             Visit&& visit) {
    visit("own_track", ctx.own_track);
    visit("curve", ctx.curves);
    visit("gradient", ctx.gradients);
    visit("otherTrack.change", ctx.other_track_changes);
    visit("station.put", ctx.station_puts);
    visit("station.list", station_entries);
    visit("structure.load", ctx.structure_loads);
    visit("structure.put", ctx.structure_puts);
    visit("structure.between", ctx.structure_betweens);
    visit("structure.model", ctx.structure_models);
    visit("otherTrain.definition", ctx.other_trains);
    visit("otherTrain.structureKey", ctx.other_train_structure_keys);
    visit("otherTrain.sound3DKey", ctx.other_train_sound_3d_keys);
    visit("otherTrain.enable", ctx.other_train_enables);
    visit("otherTrain.stop", ctx.other_train_stops);
    visit("section.begin", ctx.section_begins);
    visit("section.speedLimit", ctx.section_speed_limits);
    visit("signal.aspect", ctx.signal_aspects);
    visit("signal.put", ctx.signal_puts);
    visit("beacon.put", ctx.beacons);
    visit("preTrain.pass", ctx.pretrains);
    visit("sound.list", ctx.sound_list);
    visit("mapSound.play", ctx.map_sounds);
    visit("mapSound3D.put", ctx.map_sound_3d);
    visit("rollingNoise.change", ctx.rolling_noises);
    visit("flangeNoise.change", ctx.flange_noises);
    visit("jointNoise.play", ctx.joint_noises);
    visit("repeater", ctx.repeaters);
    visit("irregularity.change", ctx.irregularities);
    visit("background.change", ctx.backgrounds);
    visit("adhesion.change", ctx.adhesions);
    visit("cabIlluminance.change", ctx.cab_illuminance);
    visit("fog.change", ctx.fogs);
    visit("light.ambient", ctx.light_ambient);
    visit("creator.message", ctx.creator_messages);
    visit("light.diffuse", ctx.light_diffuse);
    visit("light.direction", ctx.light_direction);
    visit("legacyFog.change", ctx.legacy_fogs);
    visit("drawDistance.change", ctx.draw_distances);
    visit("speedlimit", ctx.speedlimits);
}

struct MapEditChange {
    std::string change_id;
    std::string edit_id;
    std::string operation;
    // Insert operations carry the target row kind here instead of deriving it
    // from an existing edit target. The GUI transports it as a "rowKind" field
    // that copy_edit_batch() pops before any typed edit processing runs.
    std::string row_kind;
    std::map<std::string, std::string> field_changes;
    std::string replacement_statement;
    std::string target_file_path;
    std::string insert_before_edit_id;
    std::string expected_source_hash;
    std::string distance_resolution_key;
    std::string distance_boundary_token;
    std::string distance_expression;
    // Non-source metadata correlating the two structured insert changes that
    // produce one Repeater Begin/End wizard operation.
    std::string repeater_pair_id;
    bool confirm_environment_mismatch = false;
    bool confirm_repeater_change_point = false;
};

// Repeater structure keys are represented as a list in the snapshot but as
// individual typed fields in the edit ABI. Keeping the validation and decoding
// here prevents the source writer and semantic validator from drifting apart.
struct RepeaterStructureKeyEdit {
    bool changed = false;
    std::vector<std::string> values;
};

inline bool is_repeater_structure_key_edit_field(const std::string& field) {
    return field == "structureKeys.count" ||
           (field.size() > 14 && field.compare(0, 14, "structureKeys.") == 0);
}

inline bool is_repeater_edit_field(const std::string& field) {
    return field == "distance" || field == "method" || field == "repeaterKey" ||
           field == "trackKey" ||
           field == "x" || field == "y" || field == "z" ||
           field == "rx" || field == "ry" || field == "rz" ||
           field == "tilt" || field == "span" || field == "interval" ||
           is_repeater_structure_key_edit_field(field);
}

inline size_t repeater_structure_key_index(const std::string& field) {
    constexpr size_t k_prefix_size = 14;
    if (field.size() <= k_prefix_size ||
        field.compare(0, k_prefix_size, "structureKeys.") != 0) {
        throw std::runtime_error("invalid Repeater structure key field: " + field);
    }
    size_t result = 0;
    for (size_t pos = k_prefix_size; pos < field.size(); ++pos) {
        const unsigned char ch = static_cast<unsigned char>(field[pos]);
        if (!std::isdigit(ch) ||
            result > (std::numeric_limits<size_t>::max() - 9) / 10) {
            throw std::runtime_error("invalid Repeater structure key field: " + field);
        }
        result = result * 10 + static_cast<size_t>(ch - '0');
    }
    return result;
}

inline RepeaterStructureKeyEdit parse_repeater_structure_key_edit(
    const MapEditChange& change) {
    RepeaterStructureKeyEdit result;
    const auto count_it = change.field_changes.find("structureKeys.count");
    bool has_indexed_field = false;
    for (const auto& entry : change.field_changes) {
        if (entry.first == "structureKeys.count") continue;
        if (!is_repeater_structure_key_edit_field(entry.first)) continue;
        has_indexed_field = true;
        (void)repeater_structure_key_index(entry.first);
    }
    if (count_it == change.field_changes.end() && !has_indexed_field) return result;
    if (count_it == change.field_changes.end()) {
        throw std::runtime_error(
            "Repeater structure key edits require structureKeys.count");
    }

    const std::string count_text = trim_field_copy(count_it->second);
    if (count_text.empty()) {
        throw std::runtime_error("Repeater structureKeys.count is empty");
    }
    size_t count = 0;
    for (char raw : count_text) {
        const unsigned char ch = static_cast<unsigned char>(raw);
        if (!std::isdigit(ch) ||
            count > (std::numeric_limits<size_t>::max() - 9) / 10) {
            throw std::runtime_error("invalid Repeater structureKeys.count: " + count_text);
        }
        count = count * 10 + static_cast<size_t>(ch - '0');
    }
    if (count == 0) {
        throw std::runtime_error("Repeater requires at least one structure key");
    }

    result.changed = true;
    result.values.reserve(count);
    for (size_t index = 0; index < count; ++index) {
        const std::string field = "structureKeys." + std::to_string(index);
        const auto value_it = change.field_changes.find(field);
        if (value_it == change.field_changes.end()) {
            throw std::runtime_error("missing Repeater structure key field: " + field);
        }
        const std::string value = trim_field_copy(value_it->second);
        if (value.empty()) {
            throw std::runtime_error("Repeater structure key is empty: " + field);
        }
        result.values.push_back(value);
    }
    for (const auto& entry : change.field_changes) {
        if (entry.first == "structureKeys.count") continue;
        if (!is_repeater_structure_key_edit_field(entry.first)) continue;
        if (repeater_structure_key_index(entry.first) >= count) {
            throw std::runtime_error("Repeater structure key index is out of range: " +
                                     entry.first);
        }
    }
    return result;
}

inline RepeaterStructureKeyEdit validate_repeater_edit_fields(const MapEditChange& change) {
    for (const auto& entry : change.field_changes) {
        if (!is_repeater_edit_field(entry.first)) {
            throw std::runtime_error("unsupported Repeater edit field: " + entry.first);
        }
    }
    return parse_repeater_structure_key_edit(change);
}

// Section.Begin / Section.BeginNew / Section.SetSpeedLimit / Signal.SpeedLimit
// parameters are a variable-length list in the snapshot but individual typed
// fields in the edit ABI. Keeping the validation and decoding here prevents the
// source writer and semantic validator from drifting apart, mirroring the
// Repeater structure-key pattern. At least one numeric parameter is required
// because the parser rejects zero-argument Section statements.
//
// A values.count edit replaces the whole list (add/remove/reorder); a change
// without values.count edits individual indices only and keeps the remaining
// source argument text untouched (expressions such as $Variable survive).
struct SectionValuesEdit {
    bool changed = false;
    bool has_count = false;
    std::vector<std::string> values;
    std::map<size_t, std::string> index_values;
};

inline void validate_section_sparse_indices(const SectionValuesEdit& values, size_t count) {
    if (!values.index_values.empty() && values.index_values.rbegin()->first >= count) {
        throw std::runtime_error("Section values index is out of range: values." +
                                 std::to_string(values.index_values.rbegin()->first));
    }
}

inline bool is_section_values_edit_field(const std::string& field) {
    return field == "values.count" ||
           (field.size() > 7 && field.compare(0, 7, "values.") == 0);
}

inline bool is_section_edit_field(const std::string& field) {
    return field == "distance" || is_section_values_edit_field(field);
}

inline size_t section_values_index(const std::string& field) {
    constexpr size_t k_prefix_size = 7;
    if (field.size() <= k_prefix_size ||
        field.compare(0, k_prefix_size, "values.") != 0) {
        throw std::runtime_error("invalid Section values field: " + field);
    }
    size_t result = 0;
    for (size_t pos = k_prefix_size; pos < field.size(); ++pos) {
        const unsigned char ch = static_cast<unsigned char>(field[pos]);
        if (!std::isdigit(ch) ||
            result > (std::numeric_limits<size_t>::max() - 9) / 10) {
            throw std::runtime_error("invalid Section values field: " + field);
        }
        result = result * 10 + static_cast<size_t>(ch - '0');
    }
    return result;
}

inline std::string validated_section_value(const std::string& field,
                                           const std::string& raw) {
    const std::string value = trim_field_copy(raw);
    if (value.empty()) {
        throw std::runtime_error("Section parameter is empty: " + field);
    }
    double number = 0.0;
    if (!parse_finite_number(value, number)) {
        throw std::runtime_error("invalid Section parameter: " + field);
    }
    return value;
}

inline SectionValuesEdit parse_section_values_edit(const MapEditChange& change) {
    SectionValuesEdit result;
    const auto count_it = change.field_changes.find("values.count");
    bool has_indexed_field = false;
    for (const auto& entry : change.field_changes) {
        if (entry.first == "values.count") continue;
        if (!is_section_values_edit_field(entry.first)) continue;
        has_indexed_field = true;
        (void)section_values_index(entry.first);
    }
    if (count_it == change.field_changes.end() && !has_indexed_field) return result;
    result.changed = true;
    if (count_it == change.field_changes.end()) {
        for (const auto& entry : change.field_changes) {
            if (entry.first == "values.count") continue;
            if (!is_section_values_edit_field(entry.first)) continue;
            result.index_values.emplace(
                section_values_index(entry.first),
                validated_section_value(entry.first, entry.second));
        }
        return result;
    }

    const std::string count_text = trim_field_copy(count_it->second);
    if (count_text.empty()) {
        throw std::runtime_error("Section values.count is empty");
    }
    size_t count = 0;
    for (char raw : count_text) {
        const unsigned char ch = static_cast<unsigned char>(raw);
        if (!std::isdigit(ch) ||
            count > (std::numeric_limits<size_t>::max() - 9) / 10) {
            throw std::runtime_error("invalid Section values.count: " + count_text);
        }
        count = count * 10 + static_cast<size_t>(ch - '0');
    }
    if (count == 0) {
        throw std::runtime_error("Section requires at least one parameter");
    }

    result.has_count = true;
    result.values.reserve(count);
    for (size_t index = 0; index < count; ++index) {
        const std::string field = "values." + std::to_string(index);
        const auto value_it = change.field_changes.find(field);
        if (value_it == change.field_changes.end()) {
            throw std::runtime_error("missing Section values field: " + field);
        }
        result.values.push_back(validated_section_value(field, value_it->second));
    }
    for (const auto& entry : change.field_changes) {
        if (entry.first == "values.count") continue;
        if (!is_section_values_edit_field(entry.first)) continue;
        if (section_values_index(entry.first) >= count) {
            throw std::runtime_error("Section values index is out of range: " +
                                     entry.first);
        }
    }
    return result;
}

inline SectionValuesEdit validate_section_edit_fields(const MapEditChange& change) {
    for (const auto& entry : change.field_changes) {
        if (!is_section_edit_field(entry.first)) {
            throw std::runtime_error("unsupported Section edit field: " + entry.first);
        }
    }
    return parse_section_values_edit(change);
}

struct SemanticElementSnapshot {
    std::string edit_id;
    std::string row_kind;
    std::string container_path;
    size_t row_index = 0;
    std::string source_file;
    std::string canonical;
};

struct SemanticMapSnapshot {
    std::vector<SemanticElementSnapshot> elements;
    std::string full_fingerprint;
};

SemanticMapSnapshot build_semantic_map_snapshot(MapContext& ctx);
void validate_insert_change(const MapEditChange& change,
                            RepeaterStructureKeyEdit* repeater_keys = nullptr);
std::string build_insert_statement(const MapEditChange& change,
                                   std::string_view inserted_newline = "\n");
std::string insert_method_or_default(const MapEditChange& change,
                                     const char* fallback);
std::string expected_target_semantic(MapContext& ctx,
                                     const SemanticElementSnapshot& target,
                                     const MapEditChange& change);
// Computes the expected canonical semantic of a newly inserted element purely
// from the insert change fields and its target file. Used by insert validation
// because there is no baseline row to transform.
std::string expected_insert_semantic(MapContext& ctx,
                                     const MapEditChange& change);

struct DistanceResolutionBoundary {
    std::string token;
    int line = 0;
    int column = 0;
    bool recommended = false;
};

struct DistanceResolutionSection {
    int first_line = 0;
    int last_line = 0;
    std::string direction;
};

struct DistanceResolutionRequest {
    std::string resolution_key;
    std::string reason;
    std::string source_file;
    std::vector<std::string> include_stack;
    double target_distance = 0.0;
    std::string variable_name;
    std::vector<std::string> affected_edit_ids;
    std::string suggested_expression;
    std::string insertion_preview;
    bool can_confirm_reuse = false;
    DistanceResolutionSection source_section;
    std::vector<DistanceResolutionBoundary> allowed_boundaries;
};

struct MapEditPreview {
    std::string file_path;
    std::string before;
    std::string after;
};

struct MapEditPatchedFile {
    std::string file_path;
    std::string source_key;
    std::string text;
    std::string bytes;
    std::string encoding;
    std::string newline;
    std::string base_hash;
    std::string current_hash;
    size_t byte_length = 0;
    bool utf8_bom = false;
};

struct MapEditCommittedFile {
    std::string file_path;
    std::string source_hash;
    size_t byte_length = 0;
};

struct MapEditCommittedRow {
    std::string row_kind;
    size_t row_index = 0;
    std::string edit_id;
    std::string file_path;
    int line = 0;
    int column = 0;
    std::string raw_text_preview;
};

// Internal-only provenance for reconnecting one validated reparse element to
// the stable editId that selected its source statement. Offsets refer to the
// final decoded UTF-8 text in MapEditPatchedFile and are never serialized.
struct MapEditIdentityOrigin {
    std::string edit_id;
    std::string row_kind;
    std::string source_key;
    size_t text_start = 0;
    size_t text_end = 0;
    int element_index = 0;
    int baseline_global_order = 0;
};

struct MapEditReport {
    std::vector<std::string> changed_files;
    std::vector<MapEditCommittedFile> committed_files;
    std::vector<MapEditCommittedRow> committed_rows;
    std::vector<std::string> warnings;
    std::vector<std::string> blocking_errors;
    std::vector<MapEditPreview> previews;
    std::vector<MapEditPatchedFile> patched_files;
    std::vector<MapEditIdentityOrigin> identity_origins;
    std::vector<DistanceResolutionRequest> resolution_requests;
    std::shared_ptr<MapContext> validated_context;
    std::string validation_fingerprint;
    bool full_reparse_ok = false;
    int target_distance_match_count = 0;
    int non_target_changed_count = 0;
    int created_distance_block_count = 0;
    int reused_distance_block_count = 0;
    int distance_group_count = 0;
    int update_count = 0;
    int insert_count = 0;
    int delete_count = 0;

    bool ok() const {
        return blocking_errors.empty() && resolution_requests.empty();
    }
};

std::vector<MapEditChange> copy_edit_batch(const KvEditBatch& batch);
const KvEditTargetSnapshot& build_edit_target_snapshot(MapContext& ctx,
                                                       const std::string& edit_id);
MapEditReport plan_staged_edit_batch(MapContext& ctx,
                                     const std::vector<MapEditChange>& changes);
void finalize_direct_disk_apply(MapContext& ctx, MapEditReport& report);
const KvEditReportSnapshot& build_edit_report_snapshot(MapContext& ctx,
                                                       const MapEditReport& report);
void apply_patched_files_to_overrides(SourceTextOverrides& overrides,
                                      const MapEditReport& report);
void reparse_context_with_overrides(MapContext& ctx,
                                    SourceTextOverrides overrides,
                                    bool has_arbitrary_distribution,
                                    const std::array<double, 3>& arbitrary_distribution);
void apply_edit_report_to_memory(MapContext& ctx, const MapEditReport& report);
void reset_memory_edits(MapContext& ctx);
MapEditReport commit_memory_edits(MapContext& ctx);

std::unique_ptr<MapContext> parse_map_context(std::filesystem::path map_path,
                                              double unit_distance,
                                              SourceTextOverrides overrides,
                                              bool has_arbitrary_distribution,
                                              const std::array<double, 3>& arbitrary_distribution,
                                              MapParseOptions options = {});

} // namespace kme::maploader::detail
