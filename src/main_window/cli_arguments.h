/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#pragma once

#include <CLI/CLI.hpp>

#include <cmath>
#include <cstdlib>
#include <functional>
#include <string>

namespace kme::cli {

inline CLI::Validator finite_number() {
    return CLI::Validator([](std::string& text) -> std::string {
        char* end = nullptr;
        const double value = std::strtod(text.c_str(), &end);
        return end != text.c_str() && *end == '\0' && std::isfinite(value)
            ? std::string{} : "expected a finite number";
    }, "FINITE");
}

inline CLI::Option* positive_option(CLI::App& app, const char* name, double& value,
                                    const char* description) {
    return app.add_option(name, value, description)->check(finite_number())->check(CLI::PositiveNumber);
}

#ifndef NDEBUG
void add_debug_commands(CLI::App& root, std::function<int()>& run);
#endif

} // namespace kme::cli
