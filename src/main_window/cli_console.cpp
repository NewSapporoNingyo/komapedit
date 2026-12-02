/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#include "cli.h"
#include "kme.h"
#include "runtime_paths.h"

#include <windows.h>
#include <shellapi.h>
#if defined(_MSC_VER) && !defined(NDEBUG)
#include <crtdbg.h>
#endif

#include <algorithm>
#include <array>
#include <iostream>
#include <memory>
#include <streambuf>
#include <system_error>

namespace kme::cli {
namespace {

[[noreturn]] void windows_error(const char* operation) {
    throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), operation);
}

std::vector<std::string> arguments(const wchar_t* command_line) {
    int count = 0;
    std::unique_ptr<wchar_t*, decltype(&LocalFree)> argv(
        CommandLineToArgvW(command_line, &count), LocalFree);
    if (!argv) windows_error("CommandLineToArgvW");
    std::vector<std::string> result;
    result.reserve(static_cast<size_t>(count - 1));
    for (int index = 1; index < count; ++index) {
        result.push_back(wide_to_utf8(argv.get()[index]));
    }
    return result;
}

bool is_console(HANDLE handle) {
    DWORD mode = 0;
    return GetConsoleMode(handle, &mode) != 0;
}

HANDLE standard_handle(DWORD name) {
    const HANDLE handle = GetStdHandle(name);
    SetLastError(ERROR_SUCCESS);
    return GetFileType(handle) != FILE_TYPE_UNKNOWN || GetLastError() == ERROR_SUCCESS
        ? handle : nullptr;
}

struct StandardHandles {
    HANDLE input = standard_handle(STD_INPUT_HANDLE);
    HANDLE output = standard_handle(STD_OUTPUT_HANDLE);
    HANDLE error = standard_handle(STD_ERROR_HANDLE);

    explicit StandardHandles(bool interactive) {
        if (input && output && error) return;
        if (!AttachConsole(ATTACH_PARENT_PROCESS) && GetLastError() == ERROR_INVALID_HANDLE &&
            interactive && !input) {
            if (!AllocConsole()) windows_error("AllocConsole");
        }
        if (!input) input = standard_handle(STD_INPUT_HANDLE);
        if (!output) output = standard_handle(STD_OUTPUT_HANDLE);
        if (!error) error = standard_handle(STD_ERROR_HANDLE);
    }
};

class OutputBuffer final : public std::streambuf {
public:
    explicit OutputBuffer(HANDLE handle) : handle_(handle), terminal_(is_console(handle)) {}

protected:
    int_type overflow(int_type value) override {
        if (traits_type::eq_int_type(value, traits_type::eof())) return sync() == 0 ? 0 : value;
        const char byte = traits_type::to_char_type(value);
        return xsputn(&byte, 1) == 1 ? value : traits_type::eof();
    }

    std::streamsize xsputn(const char* bytes, std::streamsize size) override {
        pending_.append(bytes, static_cast<size_t>(size));
        const auto newline = pending_.rfind('\n');
        if (newline != std::string::npos) {
            if (!write(std::string_view(pending_).substr(0, newline + 1))) return 0;
            pending_.erase(0, newline + 1);
        } else if (!terminal_ && pending_.size() >= 16384 && sync() != 0) {
            return 0;
        }
        return size;
    }

    int sync() override {
        if (pending_.empty()) return 0;
        if (!write(pending_)) return -1;
        pending_.clear();
        return 0;
    }

private:
    HANDLE handle_;
    bool terminal_;
    std::string pending_;

    bool write(std::string_view bytes) const {
        if (terminal_) {
            const std::wstring wide = utf8_to_wide(std::string(bytes));
            std::wstring_view remaining(wide);
            while (!remaining.empty()) {
                size_t count = std::min<size_t>(remaining.size(), 16384);
                if (count != remaining.size() && IS_HIGH_SURROGATE(remaining[count - 1])) --count;
                DWORD written = 0;
                if (!WriteConsoleW(handle_, remaining.data(), static_cast<DWORD>(count), &written, nullptr) ||
                    written == 0) return false;
                remaining.remove_prefix(written);
            }
            return true;
        }
        while (!bytes.empty()) {
            DWORD written = 0;
            const auto count = static_cast<DWORD>(std::min<size_t>(bytes.size(), 65536));
            if (!WriteFile(handle_, bytes.data(), count, &written, nullptr) || written == 0) return false;
            bytes.remove_prefix(written);
        }
        return true;
    }
};

class StandardOutputScope {
public:
    explicit StandardOutputScope(const StandardHandles& handles)
        : out_(handles.output), error_(handles.error),
          previous_out_(std::cout.rdbuf(&out_)), previous_error_(std::cerr.rdbuf(&error_)) {}

    ~StandardOutputScope() {
        std::cout.rdbuf(previous_out_);
        std::cerr.rdbuf(previous_error_);
    }

private:
    OutputBuffer out_;
    OutputBuffer error_;
    std::streambuf* previous_out_;
    std::streambuf* previous_error_;
};

template<class Char, class Reader>
bool read_line(std::basic_string<Char>& pending, std::basic_string<Char>& line, Reader read) {
    auto newline = pending.find(static_cast<Char>('\n'));
    while (newline == std::basic_string<Char>::npos) {
        std::array<Char, 4096> buffer;
        DWORD read_count = 0;
        if (!read(buffer.data(), static_cast<DWORD>(buffer.size()), &read_count) &&
            GetLastError() != ERROR_BROKEN_PIPE && GetLastError() != ERROR_HANDLE_EOF) {
            windows_error("Reading standard input");
        }
        if (!read_count) break;
        const auto previous_size = pending.size();
        pending.append(buffer.data(), read_count);
        newline = pending.find(static_cast<Char>('\n'), previous_size);
    }
    if (pending.empty()) return false;
    line = pending.substr(0, newline);
    pending.erase(0, newline == std::basic_string<Char>::npos ? pending.size() : newline + 1);
    if (!line.empty() && line.back() == static_cast<Char>('\r')) line.pop_back();
    return true;
}

} // namespace

std::vector<std::string> split_command_line(std::string_view line) {
    const auto command_line = L"komapedit " + utf8_to_wide(std::string(line));
    return arguments(command_line.c_str());
}

std::optional<int> run_at_startup() {
    const auto args = arguments(GetCommandLineW());
    if (args.empty()) return std::nullopt;
    const bool cli = args.front() == "--cli";
    const bool legacy = args.front().rfind("--headless-", 0) == 0 ||
                        args.front().rfind("--debug-headless-", 0) == 0;
    if (!cli && !legacy) return std::nullopt;

    const StandardHandles handles(cli && args.size() == 1);
    const StandardOutputScope output(handles);
    if (legacy) {
        std::cerr << "Use komapedit.exe --cli debug --help for Debug commands.\n";
        return 2;
    }

    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
#if defined(_MSC_VER) && !defined(NDEBUG)
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
#endif
    try {
        runtime_paths::executable_directory();
        const bool terminal = is_console(handles.input);
        std::wstring console_input;
        std::string redirected_input;
        bool first_line = true;
        const auto read = [&](std::string& line) {
            if (!handles.input) throw std::runtime_error("CLI session requires standard input");
            if (terminal) {
                std::wstring wide;
                if (!read_line(console_input, wide, [&](auto* data, DWORD size, DWORD* count) {
                        return ReadConsoleW(handles.input, data, size, count, nullptr);
                    }) || wide == L"\x1a") return false;
                line = wide_to_utf8(wide);
                return true;
            }
            if (!read_line(redirected_input, line, [&](auto* data, DWORD size, DWORD* count) {
                    return ReadFile(handles.input, data, size, count, nullptr);
                })) return false;
            if (first_line && line.compare(0, 3, "\xef\xbb\xbf") == 0) line.erase(0, 3);
            first_line = false;
            return true;
        };
        const int status = run({args.begin() + 1, args.end()}, terminal, read);
        std::cout.flush();
        std::cerr.flush();
        return status == 0 && !std::cout ? 1 : status;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

} // namespace kme::cli
