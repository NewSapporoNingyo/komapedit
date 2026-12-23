/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#include "runtime_paths.h"

#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;

[[noreturn]] void windows_error(const char* operation) {
    const DWORD error = GetLastError();
    throw std::runtime_error(std::string(operation) + " (Win32 error " + std::to_string(error) + ")");
}

std::wstring_view command_line_tail() {
    const std::wstring_view line(GetCommandLineW());
    bool quoted = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const wchar_t c = line[i];
        if (c == L'"') quoted = !quoted;
        if (!quoted && (c == L' ' || c == L'\t')) return line.substr(i);
    }
    return {};
}

Handle inherit_standard_handle(DWORD stream) {
    const HANDLE handle = GetStdHandle(stream);
    HANDLE inherited = nullptr;
    if (handle && handle != INVALID_HANDLE_VALUE) {
        const HANDLE process = GetCurrentProcess();
        if (!DuplicateHandle(process, handle, process, &inherited, 0, TRUE, DUPLICATE_SAME_ACCESS)) {
            windows_error("Cannot inherit a standard stream");
        }
    }
    return Handle(inherited, CloseHandle);
}

BOOL WINAPI wait_through_console_interrupt(DWORD event) {
    return event == CTRL_C_EVENT || event == CTRL_BREAK_EVENT;
}

int launch_cli() {
    const auto executable = runtime_paths::executable_directory() / L"komapedit.exe";
    std::wstring command = L"\"" + executable.native() + L"\" --cli";
    command.append(command_line_tail());

    PROCESS_INFORMATION child{};
    {
        const auto input = inherit_standard_handle(STD_INPUT_HANDLE);
        const auto output = inherit_standard_handle(STD_OUTPUT_HANDLE);
        const auto error = inherit_standard_handle(STD_ERROR_HANDLE);
        DWORD input_mode = 0;
        if (GetConsoleMode(input.get(), &input_mode) &&
            !SetConsoleCtrlHandler(wait_through_console_interrupt, TRUE)) {
            windows_error("Cannot register the console control handler");
        }

        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdInput = input.get();
        startup.hStdOutput = output.get();
        startup.hStdError = error.get();
        if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, TRUE, 0,
                            nullptr, nullptr, &startup, &child)) {
            windows_error("Cannot start komapedit.exe beside kme-cli.exe");
        }
    }
    CloseHandle(child.hThread);
    const Handle process(child.hProcess, CloseHandle);
    if (WaitForSingleObject(process.get(), INFINITE) != WAIT_OBJECT_0) {
        windows_error("Cannot wait for komapedit.exe");
    }
    DWORD status = 0;
    if (!GetExitCodeProcess(process.get(), &status)) {
        windows_error("Cannot read the komapedit.exe exit code");
    }
    return static_cast<int>(status);
}

} // namespace

int main() {
    try {
        return launch_cli();
    } catch (const std::exception& error) {
        std::cerr << "kme-cli: " << error.what() << '\n';
        return 1;
    }
}
