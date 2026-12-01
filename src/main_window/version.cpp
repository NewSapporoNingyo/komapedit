/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#include "version.h"
#include "komapedit_git_build_info.h"

namespace kme {

std::string_view version_with_build_info() noexcept {
    return "0.8.1" KOMAPEDIT_GIT_VERSION_SUFFIX;
}

} // namespace kme
