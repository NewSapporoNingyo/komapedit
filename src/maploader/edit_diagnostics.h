/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#pragma once

namespace kme::edit_diagnostics {

inline constexpr char source_changed[] = "source file changed externally: ";
inline constexpr char repeater_overlap[] = "Repeater key overlaps another Repeater interval";
inline constexpr char other_track_collision[] = "Other-track key already exists in map";
inline constexpr char resource_list_header_mismatch[] = "resource-list-header-mismatch:";

} // namespace kme::edit_diagnostics
