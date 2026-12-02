/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#pragma once

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kme::cli {

std::optional<int> run_at_startup();
std::vector<std::string> split_command_line(std::string_view line);
using ReadLine = std::function<bool(std::string&)>;
int run(const std::vector<std::string>& args, bool terminal, const ReadLine& read_line);

} // namespace kme::cli
