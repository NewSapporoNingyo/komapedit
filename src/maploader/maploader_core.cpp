/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Portions of the map parsing and track-geometry design are derived from or
 * reimplemented with reference to kobushi-trackviewer, Copyright (c) 2021-2024
 * konawasabi, licensed under Apache License 2.0.
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#include "maploader_internal.h"

#include <charconv>

namespace kme::maploader::detail {

using kme::maploader::decode_text_bytes;
using kme::maploader::decode_utf16;
using kme::maploader::encode_text_for_writeback;
using kme::maploader::first_line_ascii;
using kme::maploader::has_utf8_bom;
using kme::maploader::path_from_utf8;
using kme::maploader::path_to_utf8;
using kme::maploader::read_binary_file;

namespace {

thread_local LoadTiming* g_active_timing = nullptr;

} // namespace

double elapsed_seconds_since(SteadyClock::time_point started_at) {
    return std::chrono::duration<double>(SteadyClock::now() - started_at).count();
}

ActiveTimingScope::ActiveTimingScope(LoadTiming& timing)
    : previous_(g_active_timing) {
    g_active_timing = &timing;
}

ActiveTimingScope::~ActiveTimingScope() {
    g_active_timing = previous_;
}

std::string ascii_lower(std::string s) {
    for (char& ch : s) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return s;
}

std::string_view trim_field_view(std::string_view s) {
    size_t begin = 0;
    size_t end = s.size();
    while (begin < end) {
        if (std::isspace(static_cast<unsigned char>(s[begin]))) {
            ++begin;
        } else if (begin + 2 <= end && s.compare(begin, 2, "\xC2\xA0") == 0) {
            begin += 2;
        } else if (begin + 3 <= end && s.compare(begin, 3, "\xE3\x80\x80") == 0) {
            begin += 3;
        } else {
            break;
        }
    }
    while (end > begin) {
        if (std::isspace(static_cast<unsigned char>(s[end - 1]))) {
            --end;
        } else if (end >= begin + 2 && s.compare(end - 2, 2, "\xC2\xA0") == 0) {
            end -= 2;
        } else if (end >= begin + 3 && s.compare(end - 3, 3, "\xE3\x80\x80") == 0) {
            end -= 3;
        } else {
            break;
        }
    }
    return s.substr(begin, end - begin);
}

std::string trim_field_copy(const std::string& s) {
    return std::string(trim_field_view(s));
}

static bool parse_trimmed_finite_number(const std::string& trimmed, double& value) {
    if (trimmed.empty()) return false;
    const char* begin = trimmed.c_str();
    char* end;
    errno = 0;
    value = std::strtod(begin, &end);
    return end != begin && *end == '\0' && errno != ERANGE &&
        std::isfinite(value);
}

bool parse_finite_number(const std::string& text, double& value) {
    return parse_trimmed_finite_number(trim_field_copy(text), value);
}

std::string_view other_track_parameter_digits(std::string_view field) {
    constexpr std::string_view prefix = "parameter";
    if (field.substr(0, prefix.size()) != prefix) return {};
    const auto digits = field.substr(prefix.size());
    return digits.find_first_not_of("0123456789") == std::string_view::npos ? digits : std::string_view{};
}

std::string format_c_decimal(double value, int significant_digits) {
    std::array<char, 64> buffer{};
    const int written = std::snprintf(buffer.data(), buffer.size(), "%.*g", significant_digits, value);
    if (written <= 0 || static_cast<size_t>(written) >= buffer.size()) {
        throw std::runtime_error("decimal formatting failed");
    }
    return std::string(buffer.data(), static_cast<size_t>(written));
}

std::string format_stream_decimal(double value, int significant_digits) {
    std::ostringstream out;
    out << std::setprecision(significant_digits) << value;
    return out.str();
}

std::string canonical_number(double value) {
    if (std::isnan(value)) {
        return "null";
    }
    if (std::isinf(value)) {
        return value > 0 ? "1e999" : "-1e999";
    }
    return format_c_decimal(value, 17);
}

double parse_first_version(const std::string& header) {
    for (size_t i = 0; i < header.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(header[i]))) continue;
        size_t j = i;
        bool dot = false;
        while (j < header.size()) {
            char c = header[j];
            if (std::isdigit(static_cast<unsigned char>(c))) {
                ++j;
            } else if (c == '.' && !dot) {
                dot = true;
                ++j;
            } else {
                break;
            }
        }
        double version = 0.0;
        if (!parse_finite_number(header.substr(i, j - i), version)) {
            throw SourceInputError("Header version is invalid");
        }
        return version;
    }
    throw SourceInputError("Header version not found");
}

static std::string declared_encoding_from_header(const std::string& header, const std::string& path) {
    const size_t colon = header.find(':');
    if (colon == std::string::npos) return {};
    if (!colon || std::isspace(static_cast<unsigned char>(header[colon - 1]))) {
        throw SourceInputError("Invalid whitespace before encoding declaration in " + path);
    }
    if (colon + 1 == header.size()) {
        KME_MAPLOADER_LOG_WARN(path + " has an empty encoding declaration. Using automatic detection.");
        return {};
    }
    const auto name = ascii_lower(header.substr(colon + 1));
    if (name == "utf-8" || name == "utf8") return "utf-8";
    if (name == "cp932" || name == "shift_jis" || name == "sjis") return "cp932";
    if (name == "utf-16le" || name == "utf-16be" || name == "utf-16") return name;
    throw SourceInputError("Invalid or unsupported encoding declaration in " + path + ": " + name);
}

void SourceEncoding::require_writable(const std::string& actual, const std::string& path) const {
    if (!declared.empty() && declared != actual) {
        throw std::runtime_error("Encoding conflict in " + path + ": declared " +
                                 declared + ", decoded as " + actual);
    }
}

std::vector<size_t> build_line_starts(const std::string& text) {
    std::vector<size_t> starts;
    starts.push_back(0);
    size_t line_start = 0;
    while (line_start < text.size()) {
        const TextLineSpan line = text_line_span(text, line_start);
        if (!line.has_terminator()) break;
        starts.push_back(line.next_begin);
        line_start = line.next_begin;
    }
    return starts;
}


std::string detect_newline(const std::string& text) {
    if (text.find("\r\n") != std::string::npos) return "crlf";
    if (text.find('\n') != std::string::npos) return "lf";
    if (text.find('\r') != std::string::npos) return "cr";
    return "none";
}

bool valid_creator_message_content(const std::string& content) {
    return content.find_first_of("\r\n") == std::string::npos &&
        content.find('\0') == std::string::npos;
}

bool parse_creator_message_comment(std::string_view comment, std::string& content) {
    constexpr std::string_view prefix(k_creator_message_prefix);
    while (!comment.empty() && (comment.back() == ' ' || comment.back() == '\t')) {
        comment.remove_suffix(1);
    }
    if (comment.size() < prefix.size() + 1 ||
        comment.substr(0, prefix.size()) != prefix || comment.back() != '"') {
        return false;
    }
    std::string value(comment.substr(prefix.size(), comment.size() - prefix.size() - 1));
    if (!valid_creator_message_content(value)) return false;
    content = std::move(value);
    return true;
}

static LoadedText make_loaded_header_text(const std::filesystem::path& path,
                                   std::string normalized_path,
                                   std::string normalized_key,
                                   const std::string& text,
                                   std::string encoding,
                                   SourceEncoding source_encoding,
                                   std::string newline,
                                   std::string source_hash,
                                   size_t byte_length,
                                   const std::string& head_str,
                                   double min_version,
                                   bool collect_source_metadata) {
    const TextLineSpan first_line = text_line_span(text, 0);
    const bool has_header_terminator = first_line.has_terminator();
    const size_t line_end = first_line.content_end;
    std::string header = text.substr(0, line_end);
    const std::string lower_header = ascii_lower(header);
    const std::string lower_prefix = ascii_lower(head_str);
    if (lower_header.rfind(lower_prefix, 0) != 0) {
        throw SourceInputError(
            "Invalid file header: " + path_to_utf8(path) +
            "; expected a header beginning with '" + head_str + "'.");
    }
    if (parse_first_version(header) < min_version) {
        throw SourceInputError(path_to_utf8(path) + " is under Ver." + canonical_number(min_version));
    }
    const size_t body_offset = has_header_terminator ? first_line.next_begin : text.size();
    std::string body = has_header_terminator ? text.substr(body_offset) : std::string();
    std::vector<size_t> line_starts;
    if (collect_source_metadata) line_starts = build_line_starts(body);
    return {std::move(body), path, std::filesystem::absolute(path).parent_path(),
            std::move(normalized_path), std::move(normalized_key),
            std::move(encoding), std::move(newline), std::move(source_hash),
            std::move(line_starts),
            byte_length, body_offset, has_header_terminator ? 2 : 1, std::move(source_encoding)};
}

LoadedText load_header_text(const std::filesystem::path& path,
                            const std::string& head_str,
                            double min_version,
                            const SourceTextOverrides* overrides,
                            bool collect_source_metadata,
                            std::string* full_text) {
    std::string normalized_path = normalized_source_path(path);
    std::string normalized_key = normalized_source_key(normalized_path);
    if (overrides) {
        auto override_it = overrides->find(normalized_key);
        if (override_it != overrides->end()) {
            const SourceTextOverride& source = override_it->second;
            if (full_text) *full_text = source.text;
            const bool bom = source.utf8_bom || source.encoding == "utf-16le" || source.encoding == "utf-16be";
            const auto declared = declared_encoding_from_header(first_line_ascii(source.text), normalized_path);
            return make_loaded_header_text(path, std::move(normalized_path), std::move(normalized_key),
                                           source.text, source.encoding,
                                           {declared == "utf-16" ? source.encoding : declared, bom}, source.newline,
                                           source.current_hash,
                                           source.byte_length,
                                           head_str, min_version,
                                           collect_source_metadata);
        }
    }

    ScopedTimer timer(g_active_timing ? &g_active_timing->read_decode_seconds : nullptr);
    kme::timing::MapTiming::Stage edit_timing(kme::timing::MapStage::SourceReadDecodeHash);
    const std::string bytes = read_binary_file(path);
    const bool le = bytes.compare(0, 2, "\xff\xfe") == 0;
    const bool be = bytes.compare(0, 2, "\xfe\xff") == 0;
    const bool bom = le || be || has_utf8_bom(bytes);
    std::string encoding = le ? "utf-16le" : be ? "utf-16be" : "utf-8";
    std::string text;
    if (bom) text = decode_text_bytes(bytes, encoding);
    auto declared = declared_encoding_from_header(first_line_ascii(bom ? text : bytes), normalized_path);
    if (bom) {
        if (declared == "utf-16" && (le || be)) declared = encoding;
        if (!declared.empty() && declared != encoding) {
            throw SourceInputError("BOM conflicts with " + declared + " in " + normalized_path);
        }
    } else {
        if (declared == "utf-16" || declared == "utf-16le" || declared == "utf-16be") {
            throw SourceInputError("UTF-16 requires a BOM in " + normalized_path);
        }
        if (!declared.empty()) encoding = declared;
        try {
            text = decode_text_bytes(bytes, encoding);
        } catch (const InvalidUtf8&) {
            encoding = "cp932";
            text = decode_text_bytes(bytes, encoding);
            KME_MAPLOADER_LOG_WARN(normalized_path + " cannot be decoded with utf-8. Using CP932.");
        }
    }
    auto loaded = make_loaded_header_text(path, std::move(normalized_path), std::move(normalized_key),
                                          text, std::move(encoding), {std::move(declared), bom},
                                          detect_newline(text), hex64(stable_hash64(bytes)), bytes.size(),
                                          head_str, min_version, collect_source_metadata);
    if (full_text) *full_text = std::move(text);
    return loaded;
}

double as_number(const Value& value) {
    if (value.kind == ValueKind::Number) return value.number;
    if (value.kind == ValueKind::Null || value.kind == ValueKind::ContinueValue) return 0.0;
    char* end = nullptr;
    errno = 0;
    double result = std::strtod(value.text.c_str(), &end);
    if (end != value.text.c_str() && errno == 0) return result;
    throw StatementError("Expected numeric value: " + value.text);
}

std::string as_text(const Value& value) {
    if (value.kind == ValueKind::String) return value.text;
    if (value.kind == ValueKind::Number) {
        return format_stream_decimal(value.number, 17);
    }
    if (value.kind == ValueKind::ContinueValue) return "c";
    return "";
}

std::string truncated_integer_or_number_text(double value) {
    if (std::isfinite(value) && value >= -0x1p63 && value < 0x1p63) {
        return std::to_string(static_cast<long long>(value));
    }
    return as_text(Value::num(value));
}

std::string key_text(const Value& value) {
    if (value.kind == ValueKind::Number) {
        return ascii_lower(truncated_integer_or_number_text(value.number));
    }
    return ascii_lower(as_text(value));
}

std::string track_key_display_text(const Value& value) {
    switch (value.kind) {
        case ValueKind::Null:
            return {};
        case ValueKind::Number:
            return value.number == 0.0 ? "0" : canonical_number(value.number);
        case ValueKind::String:
            return "'" + value.text + "'";
        case ValueKind::ContinueValue:
            return "c";
    }
    return {};
}

Value track_key_from_display_text(const std::string& text) {
    const std::string trimmed = trim_field_copy(text);
    if (trimmed.empty()) return Value::null();
    if (trimmed.front() == '\'' || trimmed.back() == '\'') {
        if (trimmed.size() < 2 || trimmed.front() != '\'' || trimmed.back() != '\'' ||
            trimmed.substr(1, trimmed.size() - 2).find('\'') != std::string::npos) {
            throw std::runtime_error("invalid quoted track key: " + text);
        }
        return Value::str(trimmed.substr(1, trimmed.size() - 2));
    }
    if (trimmed == "c") return Value::cont();

    double number = 0.0;
    if (parse_trimmed_finite_number(trimmed, number)) {
        return Value::num(number);
    }
    return Value::str(trimmed);
}

Value time_from_edit_text(const std::string& text, const char* field_name,
                         bool pad_single_digit_hour) {
    std::string input = trim_field_copy(text);
    double seconds = 0.0;
    if (parse_trimmed_finite_number(input, seconds)) {
        return Value::num(seconds);
    }
    if (pad_single_digit_hour && input.find(':') == 1) input.insert(input.begin(), '0');
    const size_t colon = input.find(':');
    // Hours may exceed one day. Keep the clock form as a string instead of
    // normalizing it to seconds or imposing an undocumented 24-hour limit.
    bool clock = colon != std::string::npos && colon >= 2 &&
        input.size() - colon == 6 && input[colon + 3] == ':';
    for (size_t i = 0; clock && i < input.size(); ++i) {
        if (i == colon || i == colon + 3) continue;
        clock = input[i] >= '0' && input[i] <= '9';
    }
    if (clock && input[colon + 1] <= '5' && input[colon + 4] <= '5') {
        return Value::str(input);
    }
    throw std::runtime_error(std::string(field_name) +
        " requires hh:mm:ss (without quotes) or finite seconds");
}

const Value& arg_or_null(const std::vector<Value>& values, size_t index) {
    static const Value null_value = Value::null();
    return index < values.size() ? values[index] : null_value;
}

namespace {

constexpr std::string_view k_resource_comment_prefix = "#--kme--comment:\"";
constexpr std::string_view k_line_break_or_nul("\r\n\0", 3);

struct ResourceCommentSuffix {
    size_t begin = std::string_view::npos;
    size_t end = 0;
    std::string content;
};

std::optional<std::string> decode_resource_comment(std::string_view encoded) {
    std::string decoded;
    decoded.reserve(encoded.size());
    for (size_t i = 0; i < encoded.size(); ++i) {
        char ch = encoded[i];
        if (ch == '\\') {
            ++i;
            if (i == encoded.size() || (encoded[i] != '\\' && encoded[i] != '"')) {
                return std::nullopt;
            }
            ch = encoded[i];
        } else if (ch == '"' || k_line_break_or_nul.find(ch) != std::string_view::npos) {
            return std::nullopt;
        }
        decoded.push_back(ch);
    }
    return decoded;
}

ResourceCommentSuffix parse_resource_comment_suffix(std::string_view tail) {
    ResourceCommentSuffix result;
    while (!tail.empty()) {
        while (!tail.empty() && (tail.back() == ' ' || tail.back() == '\t')) {
            tail.remove_suffix(1);
        }
        const size_t begin = tail.rfind(k_resource_comment_prefix);
        if (begin == std::string_view::npos ||
            tail.size() <= begin + k_resource_comment_prefix.size() || tail.back() != '"') {
            break;
        }
        const size_t content_start = begin + k_resource_comment_prefix.size();
        auto decoded = decode_resource_comment(
            tail.substr(content_start, tail.size() - content_start - 1));
        if (!decoded) break;
        if (result.begin == std::string_view::npos) {
            result.end = tail.size();
            result.content = std::move(*decoded);
        }
        result.begin = begin;
        tail = tail.substr(0, begin);
    }
    return result;
}

} // namespace

ResourceListLine parse_resource_list_line(std::string_view line) {
    ResourceListLine result;
    std::string field;
    const size_t stop = scan_csv_fields(line, true,
        [&](char ch) { field.push_back(ch); },
        [&](std::string_view) {
            result.fields.push_back(trim_field_copy(field));
            field.clear();
        });
    if (stop != line.size()) {
        if (result.fields.size() == 1 && result.fields.front().empty()) {
            result.fields.clear();
        } else {
            result.comment = parse_resource_comment_suffix(line.substr(stop)).content;
        }
    }
    return result;
}

std::string replace_resource_list_comment(std::string_view line,
                                          size_t comment_start,
                                          std::string_view content) {
    if (content.find_first_of(k_line_break_or_nul) != std::string_view::npos) {
        throw std::runtime_error("Resource list comment must be a single line without NUL");
    }
    const ResourceCommentSuffix suffix = parse_resource_comment_suffix(line.substr(comment_start));
    const bool has_marker = suffix.begin != std::string_view::npos;
    if (content.empty()) {
        std::string result(line);
        if (has_marker) {
            size_t start = comment_start + suffix.begin;
            if (start != 0 && line[start - 1] == ' ') --start;
            result.erase(start, comment_start + suffix.end - start);
        }
        return result;
    }
    if (content == suffix.content) return std::string(line);

    std::string marker(k_resource_comment_prefix);
    for (char ch : content) {
        if (ch == '\\' || ch == '"') marker.push_back('\\');
        marker.push_back(ch);
    }
    marker.push_back('"');
    std::string result(line);
    if (has_marker) {
        result.replace(comment_start + suffix.begin, suffix.end - suffix.begin, marker);
    } else {
        result.push_back(' ');
        result += marker;
    }
    return result;
}

size_t ini_comment_begin(std::string_view line) {
    bool single_quoted = false;
    bool double_quoted = false;
    for (size_t i = 0; i < line.size(); ++i) {
        char ch = line[i];
        if (ch == '\'' && !double_quoted) {
            single_quoted = !single_quoted;
        } else if (ch == '"' && !single_quoted) {
            double_quoted = !double_quoted;
        } else if ((ch == '#' || ch == ';') && !single_quoted && !double_quoted) {
            return i;
        }
    }
    return line.size();
}

std::string strip_ini_comment_copy(const std::string& line) {
    return line.substr(0, ini_comment_begin(line));
}

std::string trim_matching_quotes(std::string text) {
    text = trim_field_copy(text);
    if (text.size() >= 2) {
        char first = text.front();
        char last = text.back();
        if ((first == '\'' && last == '\'') || (first == '"' && last == '"')) {
            return text.substr(1, text.size() - 2);
        }
    }
    return text;
}

SoundBufferCount parse_sound_buffer_count(const std::string& text) {
    const std::string trimmed = trim_field_copy(text);
    if (trimmed.empty()) return {SoundBufferCountKind::Omitted, 1};

    char* end = nullptr;
    errno = 0;
    const long value = std::strtol(trimmed.c_str(), &end, 10);
    if (end != trimmed.c_str() + trimmed.size() || errno == ERANGE ||
        value < 1 || value > std::numeric_limits<int>::max()) {
        return {SoundBufferCountKind::Invalid, 1};
    }
    return {SoundBufferCountKind::Valid, static_cast<int>(value)};
}

LoadedText load_header_text(const MapContext& ctx,
                            const std::filesystem::path& path,
                            const std::string& head_str,
                            double min_version) {
    return load_header_text(path, head_str, min_version, &ctx.source_overrides,
                            ctx.parse_options.collect_edit_metadata);
}

std::string normalized_source_path(const std::filesystem::path& path) {
    std::error_code ec;
    std::filesystem::path abs = std::filesystem::absolute(path, ec);
    if (ec) abs = path;
    return path_to_utf8(abs.lexically_normal());
}

std::string normalized_source_key(std::string path) {
    std::replace(path.begin(), path.end(), '\\', '/');
    return ascii_lower(std::move(path));
}

size_t find_source_file_index(const MapContext& ctx, const std::string& file_path) {
    const auto source = ctx.source_file_indices.find(normalized_source_key(file_path));
    if (source == ctx.source_file_indices.end() || source->second >= ctx.source_files.size()) {
        return k_no_source_ref;
    }
    return source->second;
}

std::string current_source_text(const MapContext& ctx, const std::string& file_path) {
    if (file_path.empty()) throw std::runtime_error("source file path is empty");

    const std::string source_key = normalized_source_key(
        normalized_source_path(path_from_utf8(file_path)));
    const auto source_index = ctx.source_file_indices.find(source_key);
    if (source_index == ctx.source_file_indices.end() ||
        source_index->second >= ctx.source_files.size()) {
        throw std::runtime_error("source file is not part of the loaded map: " + file_path);
    }

    const auto override_it = ctx.source_overrides.find(source_key);
    if (override_it != ctx.source_overrides.end()) return override_it->second.text;

    const SourceFileRecord& source = ctx.source_files[source_index->second];
    const std::string bytes = read_binary_file(path_from_utf8(source.file_path));
    return decode_text_bytes(bytes, source.encoding);
}

size_t register_source_file_index(MapContext& ctx, const LoadedText& loaded) {
    auto existing = ctx.source_file_indices.find(loaded.normalized_key);
    if (existing != ctx.source_file_indices.end()) return existing->second;

    SourceFileRecord record;
    record.file_path = loaded.normalized_path;
    record.source_key = loaded.normalized_key;
    record.display_path = record.file_path;
    record.encoding = loaded.encoding;
    record.source_encoding = loaded.source_encoding;
    record.newline = loaded.newline;
    record.source_hash = loaded.source_hash;
    record.byte_length = loaded.byte_length;
    size_t index = ctx.source_files.size();
    ctx.source_file_indices[record.source_key] = index;
    ctx.source_files.push_back(std::move(record));
    return index;
}

std::string include_stack_key(const std::vector<std::string>& stack) {
    std::string key;
    for (const std::string& item : stack) {
        key += item;
        key.push_back('\n');
    }
    return key;
}

size_t intern_include_stack(MapContext& ctx, const std::vector<std::string>& stack) {
    std::string key = include_stack_key(stack);
    auto existing = ctx.include_stack_indices.find(key);
    if (existing != ctx.include_stack_indices.end()) return existing->second;
    size_t index = ctx.include_stacks.size();
    ctx.include_stack_indices[std::move(key)] = index;
    ctx.include_stacks.push_back(stack);
    return index;
}

std::string make_include_invocation_key(const std::string& parent_key,
                                        const std::string& source_key,
                                        size_t byte_start,
                                        size_t byte_end,
                                        size_t occurrence) {
    // Length-prefix the strings so paths and parent keys cannot make two
    // different invocation chains serialize to the same key.
    std::string key;
    key.reserve(parent_key.size() + source_key.size() + 80);
    key += std::to_string(parent_key.size());
    key.push_back(':');
    key += parent_key;
    key.push_back('|');
    key += std::to_string(source_key.size());
    key.push_back(':');
    key += source_key;
    key.push_back('|');
    key += std::to_string(byte_start);
    key.push_back(':');
    key += std::to_string(byte_end);
    key.push_back(':');
    key += std::to_string(occurrence);
    return key;
}

size_t intern_include_invocation_key(MapContext& ctx, const std::string& key) {
    auto existing = ctx.include_invocation_indices.find(key);
    if (existing != ctx.include_invocation_indices.end()) return existing->second;
    size_t index = ctx.include_invocation_keys.size();
    ctx.include_invocation_indices[key] = index;
    ctx.include_invocation_keys.push_back(key);
    return index;
}

const SourceFileRecord* source_file_record(const MapContext& ctx, const SourceSpan& span) {
    if (span.source_file_index >= ctx.source_files.size()) return nullptr;
    return &ctx.source_files[span.source_file_index];
}

const std::string& source_file_path(const MapContext& ctx, const SourceSpan& span) {
    static const std::string empty;
    const SourceFileRecord* record = source_file_record(ctx, span);
    return record ? record->file_path : empty;
}

const std::string& source_file_key(const MapContext& ctx, const SourceSpan& span) {
    static const std::string empty;
    const SourceFileRecord* record = source_file_record(ctx, span);
    return record ? record->source_key : empty;
}

const std::vector<std::string>& source_include_stack(const MapContext& ctx, const SourceSpan& span) {
    static const std::vector<std::string> empty;
    if (span.include_stack_index >= ctx.include_stacks.size()) return empty;
    return ctx.include_stacks[span.include_stack_index];
}

const std::string& source_include_invocation_key(const MapContext& ctx, const SourceSpan& span) {
    static const std::string empty;
    if (span.include_invocation_index >= ctx.include_invocation_keys.size()) return empty;
    return ctx.include_invocation_keys[span.include_invocation_index];
}

int utf8_column_count(const std::string& text, size_t begin, size_t end) {
    int count = 0;
    for (size_t i = begin; i < end && i < text.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        if (c == '\r') continue;
        if ((c & 0xc0) != 0x80) ++count;
    }
    return count;
}

std::pair<int, int> line_column_for_body_pos(const LoadedText& loaded, size_t body_pos) {
    size_t limit = std::min(body_pos, loaded.body.size());
    auto it = std::upper_bound(loaded.line_starts.begin(), loaded.line_starts.end(), limit);
    size_t line_index = it == loaded.line_starts.begin()
        ? 0
        : static_cast<size_t>(std::distance(loaded.line_starts.begin(), it) - 1);
    size_t line_start = loaded.line_starts.empty() ? 0 : loaded.line_starts[line_index];
    int line = loaded.body_start_line + static_cast<int>(line_index);
    int column = utf8_column_count(loaded.body, line_start, limit) + 1;
    return {line, column};
}

SourceSpan make_source_span(MapContext& ctx,
                            const LoadedText& loaded,
                            size_t body_start,
                            size_t body_end,
                            const std::vector<std::string>& include_stack) {
    SourceSpan span;
    if (!ctx.parse_options.collect_edit_metadata) return span;
    span.source_file_index = register_source_file_index(ctx, loaded);
    span.include_stack_index = intern_include_stack(ctx, include_stack);
    if (ctx.current_include_invocation_key.empty()) {
        ctx.current_include_invocation_key = k_root_include_invocation_key;
        ctx.current_include_invocation_index = k_no_source_ref;
    }
    if (ctx.current_include_invocation_index >= ctx.include_invocation_keys.size() ||
        ctx.include_invocation_keys[ctx.current_include_invocation_index] !=
            ctx.current_include_invocation_key) {
        ctx.current_include_invocation_index =
            intern_include_invocation_key(ctx, ctx.current_include_invocation_key);
    }
    span.include_invocation_index = ctx.current_include_invocation_index;
    span.byte_start = loaded.body_offset + body_start;
    span.byte_end = loaded.body_offset + body_end;
    auto start = line_column_for_body_pos(loaded, body_start);
    auto end = line_column_for_body_pos(loaded, body_end);
    span.line = start.first;
    span.column = start.second;
    span.line_end = end.first;
    span.column_end = end.second;
    return span;
}

std::vector<std::string> include_stack_for_file(const MapContext& ctx, const std::filesystem::path& path) {
    std::vector<std::string> stack = ctx.include_stack;
    std::string file_path = normalized_source_path(path);
    if (stack.empty() || normalized_source_key(stack.back()) != normalized_source_key(file_path)) {
        stack.push_back(std::move(file_path));
    }
    return stack;
}

std::string raw_text_preview(std::string text) {
    for (char& ch : text) {
        if (ch == '\r' || ch == '\n' || ch == '\t') ch = ' ';
    }
    if (text.size() > 120) text = text.substr(0, 117) + "...";
    return text;
}

VariableEnvironmentSnapshot current_variable_environment_snapshot(MapContext& ctx) {
    if (!ctx.variable_environment_snapshot) {
        rebuild_variable_environment_snapshot(ctx);
    }
    return ctx.variable_environment_snapshot;
}

static bool parse_include_invocation_number(std::string_view& text, size_t& value) {
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    if (parsed.ec != std::errc{}) return false;
    text.remove_prefix(static_cast<size_t>(parsed.ptr - text.data()));
    return true;
}

static bool consume_include_separator(std::string_view& text, char separator) {
    if (text.empty() || text.front() != separator) return false;
    text.remove_prefix(1);
    return true;
}

static bool parse_include_invocation_segment(std::string_view& text, std::string_view& segment) {
    size_t length = 0;
    if (!parse_include_invocation_number(text, length) ||
        !consume_include_separator(text, ':') || length > text.size()) {
        return false;
    }
    segment = text.substr(0, length);
    text.remove_prefix(length);
    return true;
}

using IncludeCallSite = std::tuple<std::string_view, size_t, size_t>;

std::vector<bool> include_subtree_mask(const MapContext& ctx,
                                       const std::vector<size_t>& statement_indices) {
    std::set<IncludeCallSite> sites;
    for (size_t index : statement_indices) {
        const auto& span = ctx.parsed_statements.at(index).source;
        sites.emplace(source_file_key(ctx, span), span.byte_start, span.byte_end);
    }

    std::vector<bool> excluded(ctx.include_invocation_keys.size(), false);
    for (size_t id = 0; id < ctx.include_invocation_keys.size(); ++id) {
        std::string_view key = ctx.include_invocation_keys[id];
        while (key != k_root_include_invocation_key) {
            std::string_view parent;
            std::string_view source;
            size_t begin = 0;
            size_t end = 0;
            if (!parse_include_invocation_segment(key, parent) ||
                !consume_include_separator(key, '|') ||
                !parse_include_invocation_segment(key, source) ||
                !consume_include_separator(key, '|') ||
                !parse_include_invocation_number(key, begin) ||
                !consume_include_separator(key, ':') ||
                !parse_include_invocation_number(key, end)) {
                throw std::runtime_error("invalid internal Include invocation key");
            }
            if (sites.count({source, begin, end})) {
                excluded[id] = true;
                break;
            }
            key = parent;
        }
    }
    std::vector<bool> result;
    result.reserve(ctx.parsed_statements.size());
    for (const auto& statement : ctx.parsed_statements) {
        const auto id = statement.source.include_invocation_index;
        result.push_back(id != k_no_source_ref && excluded[id]);
    }
    return result;
}

void rebuild_variable_environment_snapshot(MapContext& ctx) {
    ctx.variable_environment_snapshot =
        std::make_shared<const VariableEnvironment>(ctx.variables);
}

size_t add_parsed_statement(MapContext& ctx,
                            std::string kind,
                            SourceSpan source,
                            std::string raw_text,
                            std::string raw_arguments,
                            std::vector<Value> evaluated_values,
                            std::string distance_expression,
                            double distance_value) {
    if (!ctx.parse_options.collect_edit_metadata) return k_no_source_ref;
    ParsedStatement statement;
    statement.statement_kind = std::move(kind);
    statement.source = std::move(source);
    statement.raw_text = std::move(raw_text);
    statement.raw_text_preview = raw_text_preview(statement.raw_text);
    statement.raw_arguments = std::move(raw_arguments);
    statement.evaluated_values = std::move(evaluated_values);
    statement.variable_environment = current_variable_environment_snapshot(ctx);
    statement.distance_expression = std::move(distance_expression);
    statement.distance_value = distance_value;
    statement.global_order = ctx.next_edit_order();
    statement.edit_id = make_edit_id(source_file_key(ctx, statement.source),
                                     statement.global_order,
                                     "statement." + statement.statement_kind,
                                     0);
    ctx.parsed_statements.push_back(std::move(statement));
    return ctx.parsed_statements.size() - 1;
}

EditSourceRef next_active_edit_ref(MapContext& ctx, bool editable) {
    if (!ctx.parse_options.collect_edit_metadata) return {};
    if (ctx.active_statement_index == k_no_source_ref) return {};
    EditSourceRef ref;
    ref.statement_index = ctx.active_statement_index;
    ref.element_index = ctx.active_statement_next_element_index++;
    if (editable && ref.statement_index < ctx.parsed_statements.size()) {
        ++ctx.parsed_statements[ref.statement_index].editable_element_count;
    }
    return ref;
}

std::vector<size_t> merge_source_file_records(MapContext& dest, const MapContext& child) {
    std::vector<size_t> index_map(child.source_files.size(), k_no_source_ref);
    for (size_t i = 0; i < child.source_files.size(); ++i) {
        const SourceFileRecord& record = child.source_files[i];
        auto existing = dest.source_file_indices.find(record.source_key);
        if (existing != dest.source_file_indices.end()) {
            index_map[i] = existing->second;
            continue;
        }
        size_t dest_index = dest.source_files.size();
        dest.source_file_indices[record.source_key] = dest_index;
        dest.source_files.push_back(record);
        index_map[i] = dest_index;
    }
    return index_map;
}

std::vector<size_t> merge_include_stacks(MapContext& dest, const MapContext& child) {
    std::vector<size_t> index_map(child.include_stacks.size(), k_no_source_ref);
    for (size_t i = 0; i < child.include_stacks.size(); ++i) {
        index_map[i] = intern_include_stack(dest, child.include_stacks[i]);
    }
    return index_map;
}

std::vector<size_t> merge_include_invocation_keys(MapContext& dest, const MapContext& child) {
    std::vector<size_t> index_map(child.include_invocation_keys.size(), k_no_source_ref);
    for (size_t i = 0; i < child.include_invocation_keys.size(); ++i) {
        index_map[i] = intern_include_invocation_key(dest, child.include_invocation_keys[i]);
    }
    return index_map;
}

void offset_edit_ref(EditSourceRef& ref, size_t statement_index_base) {
    if (ref.valid()) ref.statement_index += statement_index_base;
}


std::vector<Value> values_from_fields(const std::vector<std::string>& fields) {
    std::vector<Value> values;
    values.reserve(fields.size());
    for (const std::string& field : fields) values.push_back(Value::str(field));
    return values;
}

EditSourceRef add_loaded_line_statement(MapContext& ctx,
                                        const LoadedText& loaded,
                                        const std::vector<std::string>& include_stack,
                                        const std::string& kind,
                                        size_t line_start,
                                        size_t line_end,
                                        const std::string& line,
                                        const std::vector<std::string>& fields,
                                        bool editable) {
    if (!ctx.parse_options.collect_edit_metadata) return {};
    size_t statement_index = add_parsed_statement(
        ctx, kind,
        make_source_span(ctx, loaded, line_start, line_end, include_stack),
        line,
        line,
        values_from_fields(fields),
        ctx.distance_expression,
        ctx.distance);
    if (editable && statement_index < ctx.parsed_statements.size()) {
        ctx.parsed_statements[statement_index].editable_element_count = 1;
    }
    return EditSourceRef{statement_index, 0};
}

void extend_loaded_line_statement(
    MapContext& ctx,
    const LoadedText& loaded,
    const std::vector<std::string>& include_stack,
    const EditSourceRef& ref,
    size_t line_end,
    const std::vector<std::string>& fields) {
    if (!ctx.parse_options.collect_edit_metadata || !ref.valid() ||
        ref.statement_index >= ctx.parsed_statements.size()) {
        return;
    }
    ParsedStatement& statement = ctx.parsed_statements[ref.statement_index];
    if (statement.source.byte_start < loaded.body_offset) return;
    const size_t body_start = statement.source.byte_start - loaded.body_offset;
    if (body_start > line_end || line_end > loaded.body.size()) return;

    statement.source =
        make_source_span(ctx, loaded, body_start, line_end, include_stack);
    statement.raw_text = loaded.body.substr(body_start, line_end - body_start);
    statement.raw_text_preview = raw_text_preview(statement.raw_text);
    statement.raw_arguments = statement.raw_text;
    statement.evaluated_values = values_from_fields(fields);
}

SignalAspectSourceValues parse_signal_aspect_source_values(
    const std::string& source_text) {
    SignalAspectSourceValues result;
    size_t pos = 0;
    bool has_main_row = false;
    while (pos <= source_text.size()) {
        const TextLineSpan source_line = text_line_span(source_text, pos);
        const size_t content_end = source_line.content_end;
        const std::string line =
            source_text.substr(pos, content_end - pos);
        const std::string trimmed = trim_field_copy(line);
        if (!trimmed.empty() && trimmed[0] != '#') {
            auto [fields, comment] = parse_resource_list_line(line);
            if (!fields.empty()) {
                if (!has_main_row) {
                    if (fields[0].empty()) {
                        throw std::runtime_error(
                            "Signal aspect source block has no main row");
                    }
                    result.signal_aspect_key = fields[0];
                    result.main_structure_key_count = fields.size() - 1;
                    result.comment = std::move(comment);
                    has_main_row = true;
                } else if (!fields[0].empty()) {
                    throw std::runtime_error(
                        "Signal aspect source block contains multiple main rows");
                } else {
                    result.glare_comments.push_back(std::move(comment));
                }
                for (size_t field = 1; field < fields.size(); ++field) {
                    result.structure_keys.push_back(fields[field]);
                }
            }
        }
        if (!source_line.has_terminator()) break;
        pos = source_line.next_begin;
    }
    if (!has_main_row) {
        throw std::runtime_error("Signal aspect source block is empty");
    }
    return result;
}

std::string signal_aspect_structure_key_field_name(size_t zero_based_index) {
    return "structureKey" + std::to_string(zero_based_index + 1);
}

bool parse_edit_decimal_index(std::string_view text, size_t& value) {
    const char* const end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end;
}

static bool parse_numbered_resource_field(
    std::string_view field_name, std::string_view prefix,
    size_t& zero_based_index) {
    if (field_name.size() <= prefix.size() ||
        field_name.compare(0, prefix.size(), prefix) != 0) {
        return false;
    }
    size_t value;
    if (!parse_edit_decimal_index(field_name.substr(prefix.size()), value) || value == 0) return false;
    zero_based_index = value - 1;
    return true;
}

bool parse_signal_aspect_structure_key_field_name(
    const std::string& field_name, size_t& zero_based_index) {
    return parse_numbered_resource_field(field_name, "structureKey", zero_based_index);
}

std::string glare_comment_field_name(size_t zero_based_index) {
    return "glareComment" + std::to_string(zero_based_index + 1);
}

bool parse_glare_comment_field_name(const std::string& field_name, size_t& zero_based_index) {
    return parse_numbered_resource_field(field_name, "glareComment", zero_based_index) &&
        field_name[sizeof("glareComment") - 1] != '0';
}

bool value_equal(const Value& a, const Value& b) {
    if (a.kind != b.kind) return false;
    if (a.kind == ValueKind::Number) {
        if (std::isnan(a.number) && std::isnan(b.number)) return true;
        return a.number == b.number;
    }
    return a.text == b.text;
}

bool variable_value_matches(const std::unordered_map<std::string, Value>& current,
                            const std::unordered_map<std::string, Value>& seed,
                            const std::string& key) {
    auto current_it = current.find(key);
    auto seed_it = seed.find(key);
    if (current_it == current.end() || seed_it == seed.end()) {
        return current_it == current.end() && seed_it == seed.end();
    }
    return value_equal(current_it->second, seed_it->second);
}

void note_variable_read(MapContext& ctx, const std::string& key) {
    if (ctx.variable_writes.find(key) == ctx.variable_writes.end()) {
        ctx.external_variable_reads.insert(key);
    }
}

void note_variable_write(MapContext& ctx, const std::string& key) {
    ctx.variable_writes.insert(key);
}

std::string format_seconds(double seconds) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(3) << seconds << "s";
    return out.str();
}

void log_load_timing(const MapContext& ctx) {
    KME_MAPLOADER_LOG_INFO("load timing: read/decode=" + format_seconds(ctx.timing.read_decode_seconds) +
                            ", parse=" + format_seconds(ctx.timing.parse_seconds) +
                            ", relocate=" + format_seconds(ctx.timing.relocate_seconds) +
                            ", owntrack=" + format_seconds(ctx.timing.owntrack_seconds) +
                            ", snapshot=" + format_seconds(ctx.timing.snapshot_seconds));
    for (const auto& item : ctx.timing.othertrack_seconds) {
        KME_MAPLOADER_LOG_INFO("load timing: othertrack[" + item.first + "]=" + format_seconds(item.second));
    }
}

void add_controlpoint(MapContext& ctx, double value) {
    ctx.controlpoints.push_back(value);
}

bool set_distance(MapContext& ctx, double value) {
    if (!std::isfinite(value)) return false;
    ctx.distance = value;
    add_controlpoint(ctx, value);
    return true;
}

void put_own(MapContext& ctx, const std::string& key, const Value& value, const std::string& flag) {
    Value stored = value.is_null() ? Value::cont() : value;
    OwnTrackEvent row;
    row.distance = ctx.distance;
    row.key = key;
    row.value = stored;
    row.flag = flag;
    attach_active_noneditable_ref(ctx, row);
    ctx.own_track.push_back(std::move(row));
}

std::vector<OtherTrackEvent>& ensure_othertrack(MapContext& ctx, const std::string& key) {
    auto [track, inserted] = ctx.othertrack.try_emplace(key);
    if (inserted) ctx.othertrack_order.push_back(key);
    return track->second;
}

void put_other(MapContext& ctx, const Value& track_key, const std::string& element_key,
               const Value& value, const std::string& flag) {
    // The legacy containers use text keys, so retain the BVE value kind in that text:
    // numeric 1 is "1", while string '1' remains "'1'".
    std::string key = ascii_lower(track_key_display_text(track_key));
    auto& events = ensure_othertrack(ctx, key);
    Value stored = value.is_null() ? Value::cont() : value;
    OtherTrackEvent row;
    row.distance = ctx.distance;
    row.track_key = key;
    row.key = element_key;
    row.value = stored;
    row.flag = flag;
    attach_active_noneditable_ref(ctx, row);
    events.push_back(std::move(row));
}


} // namespace kme::maploader::detail
