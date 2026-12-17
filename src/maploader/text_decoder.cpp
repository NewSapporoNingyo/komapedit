/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#define WINVER 0x0A00
#include "text_decoder.h"

#include <limits>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>

#include <windows.h>

namespace kme::maploader {

TextLineSpan text_line_span(std::string_view text, size_t begin) noexcept {
    begin = std::min(begin, text.size());
    size_t content_end = begin;
    while (content_end < text.size() &&
           text[content_end] != '\r' && text[content_end] != '\n') {
        ++content_end;
    }

    size_t next_begin = content_end;
    if (next_begin < text.size()) {
        if (text[next_begin] == '\r' && next_begin + 1 < text.size() &&
            text[next_begin + 1] == '\n') {
            next_begin += 2;
        } else {
            ++next_begin;
        }
    }
    return {content_end, next_begin};
}

FileOpenFailureKind classify_file_open_failure(const std::filesystem::path& path) {
    std::error_code error;
    const bool exists = std::filesystem::exists(path, error);
    if (error) return FileOpenFailureKind::StatusUnknown;
    return exists ? FileOpenFailureKind::ExistsButCannotOpen : FileOpenFailureKind::Missing;
}

std::string file_open_failure_message(const std::filesystem::path& path) {
    const std::string path_text = path_to_utf8(path);
    switch (classify_file_open_failure(path)) {
    case FileOpenFailureKind::Missing:
        return "File not found at specified path: " + path_text;
    case FileOpenFailureKind::ExistsButCannotOpen:
        return "File open error; file exists but cannot be opened: " + path_text;
    case FileOpenFailureKind::StatusUnknown:
        return "File open error; file status could not be determined: " + path_text;
    }
    return "File open error: " + path_text;
}

std::string path_to_utf8(const std::filesystem::path& path) {
    return wide_to_utf8(path.native());
}

static int conversion_length(size_t size) {
    if (size > static_cast<size_t>(std::numeric_limits<int>::max())) {
        throw std::length_error("Text exceeds the Win32 conversion limit");
    }
    return static_cast<int>(size);
}

static int wide_length(const std::string& bytes, UINT page, const char* message) {
    const int length = MultiByteToWideChar(page, MB_ERR_INVALID_CHARS, bytes.data(),
                                           conversion_length(bytes.size()), nullptr, 0);
    if (length) return length;
    const DWORD error = GetLastError();
    if (error == ERROR_NO_UNICODE_TRANSLATION) {
        if (page == CP_UTF8) throw InvalidUtf8(message);
        throw SourceInputError(message);
    }
    throw std::system_error(error, std::system_category(), message);
}

static std::wstring decode_wide(const std::string& bytes, UINT page, const char* message) {
    if (bytes.empty()) return {};
    const int length = wide_length(bytes, page, message);
    std::wstring wide(length, L'\0');
    if (!MultiByteToWideChar(page, MB_ERR_INVALID_CHARS, bytes.data(),
                             static_cast<int>(bytes.size()), wide.data(), length)) {
        throw std::system_error(GetLastError(), std::system_category(), message);
    }
    return wide;
}

std::wstring utf8_path_to_wide(const std::string& utf8) {
    return decode_wide(utf8, CP_UTF8, "UTF-8 path decode failed");
}

std::filesystem::path path_from_utf8(const std::string& utf8) {
    return std::filesystem::path(utf8_path_to_wide(utf8));
}

std::filesystem::path join_utf8_path(const std::filesystem::path& root,
                                     const std::string& path_text) {
    std::string normalized = path_text;
    std::replace(normalized.begin(), normalized.end(), '\\', '/');
    std::filesystem::path path = path_from_utf8(normalized);
    return path.is_absolute() ? path : root / path;
}

std::string read_binary_file(const std::filesystem::path& path) {
    std::unique_ptr<FILE, decltype(&std::fclose)> input(
        _wfopen(path.c_str(), L"rb"), &std::fclose);
    if (!input) {
        throw SourceInputError(file_open_failure_message(path));
    }
    std::string result;
    char buffer[8192];
    while (true) {
        size_t n = std::fread(buffer, 1, sizeof(buffer), input.get());
        if (n > 0) result.append(buffer, n);
        if (n < sizeof(buffer)) {
            if (std::ferror(input.get())) {
                throw SourceInputError("File read error: " + path_to_utf8(path));
            }
            break;
        }
    }
    return result;
}

std::string wide_to_utf8(const std::wstring& wide) {
    if (wide.empty()) return {};
    const int size = conversion_length(wide.size());
    const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), size,
                                          nullptr, 0, nullptr, nullptr);
    if (!bytes) throw std::system_error(GetLastError(), std::system_category(), "UTF-16 conversion");
    std::string out(bytes, '\0');
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), size,
                             out.data(), bytes, nullptr, nullptr)) {
        throw std::system_error(GetLastError(), std::system_category(), "UTF-16 conversion");
    }
    return out;
}

void append_utf8_codepoint(std::string& out, char32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

std::string decode_utf16(const std::string& bytes, bool little_endian) {
    size_t start = 0;
    if (bytes.size() >= 2) {
        unsigned char b0 = static_cast<unsigned char>(bytes[0]);
        unsigned char b1 = static_cast<unsigned char>(bytes[1]);
        if ((b0 == 0xff && b1 == 0xfe) || (b0 == 0xfe && b1 == 0xff)) {
            start = 2;
        }
    }
    if ((bytes.size() - start) % 2 != 0) {
        throw SourceInputError("UTF-16 input has an incomplete trailing code unit");
    }
    std::string out;
    out.reserve(bytes.size() - start);
    for (size_t i = start; i < bytes.size(); i += 2) {
        unsigned char a = static_cast<unsigned char>(bytes[i]);
        unsigned char b = static_cast<unsigned char>(bytes[i + 1]);
        uint16_t unit = little_endian
            ? static_cast<uint16_t>(a | (b << 8))
            : static_cast<uint16_t>((a << 8) | b);
        if (unit >= 0xD800 && unit <= 0xDBFF) {
            if (i + 3 >= bytes.size()) {
                throw SourceInputError("UTF-16 input ends with an unpaired high surrogate");
            }
            unsigned char c = static_cast<unsigned char>(bytes[i + 2]);
            unsigned char d = static_cast<unsigned char>(bytes[i + 3]);
            uint16_t low = little_endian
                ? static_cast<uint16_t>(c | (d << 8))
                : static_cast<uint16_t>((c << 8) | d);
            if (low >= 0xDC00 && low <= 0xDFFF) {
                char32_t cp = 0x10000 + (((unit - 0xD800) << 10) | (low - 0xDC00));
                append_utf8_codepoint(out, cp);
                i += 2;
                continue;
            }
            throw SourceInputError("UTF-16 input contains an unpaired high surrogate");
        }
        if (unit >= 0xDC00 && unit <= 0xDFFF) {
            throw SourceInputError("UTF-16 input contains an unpaired low surrogate");
        }
        append_utf8_codepoint(out, unit);
    }
    return out;
}

std::string decode_text_bytes(const std::string& bytes, const std::string& encoding) {
    if (encoding == "utf-16le") return decode_utf16(bytes, true);
    if (encoding == "utf-16be") return decode_utf16(bytes, false);
    if (encoding == "cp932") return wide_to_utf8(decode_wide(bytes, 932, "Invalid CP932 text"));
    if (encoding != "utf-8") throw SourceInputError("Unsupported source encoding: " + encoding);
    std::string text = has_utf8_bom(bytes) ? bytes.substr(3) : bytes;
    if (!text.empty()) wide_length(text, CP_UTF8, "Invalid UTF-8 text");
    return text;
}

std::string first_line_ascii(const std::string& bytes) {
    const TextLineSpan first_line = text_line_span(bytes, 0);
    size_t end = first_line.content_end;
    if (!first_line.has_terminator()) end = std::min<size_t>(end, 512);
    std::string line = bytes.substr(0, end);
    for (char& ch : line) {
        unsigned char c = static_cast<unsigned char>(ch);
        if (c >= 0x80) ch = ' ';
    }
    return line;
}

bool has_utf8_bom(const std::string& bytes) {
    return bytes.size() >= 3 &&
           static_cast<unsigned char>(bytes[0]) == 0xef &&
           static_cast<unsigned char>(bytes[1]) == 0xbb &&
           static_cast<unsigned char>(bytes[2]) == 0xbf;
}

std::string append_utf16_bytes(const std::wstring& wide, bool little_endian) {
    std::string out;
    out.reserve(2 + wide.size() * 2);
    if (little_endian) {
        out.push_back(static_cast<char>(0xff));
        out.push_back(static_cast<char>(0xfe));
    } else {
        out.push_back(static_cast<char>(0xfe));
        out.push_back(static_cast<char>(0xff));
    }
    for (uint16_t unit : wide) {
        if (little_endian) {
            out.push_back(static_cast<char>(unit & 0xff));
            out.push_back(static_cast<char>((unit >> 8) & 0xff));
        } else {
            out.push_back(static_cast<char>((unit >> 8) & 0xff));
            out.push_back(static_cast<char>(unit & 0xff));
        }
    }
    return out;
}

std::string encode_text_for_writeback(const std::string& utf8_text,
                                      const std::string& encoding,
                                      bool utf8_bom) {
    if (encoding == "utf-8") {
        return utf8_bom ? std::string("\xef\xbb\xbf") + utf8_text : utf8_text;
    }

    std::wstring wide = decode_wide(utf8_text, CP_UTF8, "Invalid UTF-8 text");
    if (encoding == "utf-16le") return append_utf16_bytes(wide, true);
    if (encoding == "utf-16be") return append_utf16_bytes(wide, false);
    if (encoding == "cp932") {
        if (wide.empty()) return {};
        BOOL used_default = FALSE;
        int bytes = WideCharToMultiByte(932, WC_NO_BEST_FIT_CHARS,
                                        wide.data(), static_cast<int>(wide.size()),
                                        nullptr, 0, nullptr, &used_default);
        if (bytes <= 0 || used_default) {
            throw std::runtime_error("text cannot be represented as CP932");
        }
        std::string out(bytes, '\0');
        used_default = FALSE;
        if (!WideCharToMultiByte(932, WC_NO_BEST_FIT_CHARS, wide.data(),
                                 static_cast<int>(wide.size()), out.data(), bytes, nullptr,
                                 &used_default) || used_default) {
            throw std::runtime_error("text cannot be represented as CP932");
        }
        return out;
    }
    throw std::runtime_error("unsupported source encoding for writeback: " + encoding);
}

} // namespace kme::maploader
