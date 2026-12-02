/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#pragma once

#include "canvas_export.h"

bool write_canvas_image(ID3D11Device& device, const CanvasImageFrame& frame,
                        const std::filesystem::path& path, bool overwrite, std::string& error);
