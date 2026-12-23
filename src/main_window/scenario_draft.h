/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#pragma once

#include <string>

struct ScenarioPreview;

ScenarioPreview load_scenario_draft(const std::string& path);
ScenarioPreview save_scenario_draft(const std::string& path, const ScenarioPreview& draft);
bool scenario_drafts_equal(const ScenarioPreview& left, const ScenarioPreview& right);
