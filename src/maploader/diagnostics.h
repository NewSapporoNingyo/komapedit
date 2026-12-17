/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#pragma once

#include "maploader.h"

#include <string>
#include <string_view>

namespace kme::maploader {

void set_log_callback(KvLogCallback callback) noexcept;
void set_last_error(std::string_view message) noexcept;
const char* last_error_c_str() noexcept;

void emit_log_at(std::string_view severity, std::string_view source_path,
                 std::string_view message) noexcept;

} // namespace kme::maploader

#define KME_MAPLOADER_LOG_INFO(message) \
    ::kme::maploader::emit_log_at("[INFO]", __FILE__, (message))
#define KME_MAPLOADER_LOG_WARN(message) \
    ::kme::maploader::emit_log_at("[WARN]", __FILE__, (message))
#define KME_MAPLOADER_LOG_ERROR(message) \
    ::kme::maploader::emit_log_at("[ERROR]", __FILE__, (message))
