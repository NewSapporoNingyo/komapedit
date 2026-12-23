/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#include "cli_session.h"
#include "canvas_export.h"
#include "maploader.h"
#include "scenario_draft.h"
#include "text_decoder.h"

#include <array>
#include <iomanip>
#include <iostream>
#include <limits>

namespace kme::cli {
namespace {

constexpr std::pair<const char*, std::string ScenarioPreview::*> scenario_fields[] = {
    {"Title", &ScenarioPreview::title},
    {"RouteTitle", &ScenarioPreview::route_title},
    {"VehicleTitle", &ScenarioPreview::vehicle_title},
    {"Author", &ScenarioPreview::author},
    {"Image", &ScenarioPreview::image},
    {"Comment", &ScenarioPreview::comment},
};

void cli_map_log(const char* message) {
    const auto severity = classify_log_severity(message);
    if (severity == LogSeverity::Error || severity == LogSeverity::Warning) {
        std::cerr << message << '\n';
    }
}

std::optional<MapDocument> load_map(std::string path, double unit_distance, std::string& error) {
    MapHandle handle(kv_load_map_ex(path.c_str(), unit_distance, KV_LOAD_EDIT_METADATA));
    if (!handle) {
        error = kv_get_last_error();
        return std::nullopt;
    }
    return MapDocument(std::move(handle), std::move(path), unit_distance);
}

std::optional<MapDocument> load_route(const std::string& entry, const ScenarioPreview& saved,
        size_t index, double unit_distance, std::string& error) {
    if (index >= saved.routes.size()) {
        error = "Route candidate index is out of range";
        return std::nullopt;
    }
    using namespace kme::maploader;
    const auto root = path_from_utf8(entry).parent_path();
    const auto path = join_utf8_path(root, saved.routes[index].path).lexically_normal();
    return load_map(path_to_utf8(path), unit_distance, error);
}

void print_candidates(const std::vector<ScenarioPreviewPath>& paths, std::optional<size_t> selected) {
    std::cout << "index\tpath\tweight\texplicitWeight\tselected\n";
    for (size_t index = 0; index < paths.size(); ++index) {
        const auto& candidate = paths[index];
        std::cout << index << '\t' << escape_cell(candidate.path) << '\t'
                  << std::setprecision(std::numeric_limits<double>::max_digits10) << candidate.weight << '\t'
                  << candidate.has_explicit_weight << '\t' << (selected == index) << '\n';
    }
}

void require_relative_path(const std::string& path) {
    if (path.empty() || std::filesystem::u8path(path).has_root_path() ||
        path.find_first_of("*|#;\r\n") != std::string::npos || path.find('\0') != std::string::npos) {
        throw UsageError("Expected a relative Scenario path without candidate or comment delimiters");
    }
}

} // namespace

NamedFields named_fields(const std::vector<std::string>& arguments) {
    NamedFields fields;
    for (const auto& argument : arguments) {
        const auto separator = argument.find('=');
        if (separator == std::string::npos || separator == 0) {
            throw UsageError("--field requires NAME=VALUE: " + argument);
        }
        const auto name = argument.substr(0, separator);
        if (!fields.emplace(name, argument.substr(separator + 1)).second) {
            throw UsageError("Duplicate field: " + name);
        }
    }
    return fields;
}

std::string escape_cell(std::string_view text) {
    std::string escaped;
    escaped.reserve(text.size());
    for (char c : text) {
        switch (c) {
        case '\\': escaped += "\\\\"; break;
        case '\t': escaped += "\\t"; break;
        case '\r': escaped += "\\r"; break;
        case '\n': escaped += "\\n"; break;
        default: escaped.push_back(c); break;
        }
    }
    return escaped;
}

Session::Session() = default;
Session::~Session() = default;

MapDocument& Session::map() {
    if (!map_) throw std::runtime_error("Open a Map or select a Scenario Route first");
    kv_set_log_callback(cli_map_log);
    return *map_;
}

const Session::Scenario& Session::scenario() const {
    if (!scenario_) throw std::runtime_error("Open a Scenario first");
    return *scenario_;
}

bool Session::scenario_dirty() const {
    return scenario_ && !scenario_drafts_equal(scenario_->saved, scenario_->draft);
}

void Session::require_clean(bool discard) const {
    if (!discard && ((map_ && map_->dirty()) || scenario_dirty())) {
        throw std::runtime_error("Save or revert pending edits, or supply --discard");
    }
}

void Session::open(const OpenOptions& options, bool report) {
    require_clean(options.discard);
    if (options.path.empty()) throw UsageError("An input path is required");
    kv_set_log_callback(cli_map_log);
    const auto path = std::filesystem::absolute(std::filesystem::u8path(options.path)).lexically_normal().u8string();
    std::optional<Scenario> next_scenario;
    std::optional<MapDocument> next_map;
    std::string error;
    if (kv_probe_file_kind(path.c_str()) == KV_FILE_KIND_SCENARIO) {
        auto saved = load_scenario_draft(path);
        auto index = options.route_index;
        if (!index && saved.routes.size() == 1) index = 0;
        if (index) {
            next_map = load_route(path, saved, *index, options.unit_distance, error);
            if (!next_map && options.route_index) throw std::runtime_error(error);
            if (!next_map) std::cerr << "Scenario Route unavailable: " << error << '\n';
        }
        const auto selected = next_map ? index : std::nullopt;
        next_scenario = Scenario{saved, std::move(saved), selected, selected};
    } else {
        if (options.route_index) throw UsageError("--route-index requires a Scenario input");
        next_map = load_map(path, options.unit_distance, error);
        if (!next_map) throw std::runtime_error(error);
    }

    entry_ = path;
    unit_distance_ = options.unit_distance;
    scenario_ = std::move(next_scenario);
    map_ = std::move(next_map);
    ++document_generation_;
    if (report) {
        std::cout << "opened\t" << escape_cell(entry_) << '\n';
        if (scenario_ && !map_) candidates(true);
    }
}

void Session::reload(bool discard) {
    if (entry_.empty()) throw std::runtime_error("Open a Map or Scenario first");
    open({entry_, scenario_ ? scenario_->selected : std::nullopt, unit_distance_, discard}, true);
}

void Session::select_route(size_t index, bool discard) {
    const auto& current = scenario();
    require_clean(discard);
    kv_set_log_callback(cli_map_log);
    std::string error;
    auto selected = load_route(entry_, current.saved, index, unit_distance_, error);
    if (!selected) throw std::runtime_error(error);
    if (scenario_dirty()) scenario_->draft = current.saved;
    map_ = std::move(selected);
    scenario_->selected = index;
    scenario_->selected_in_draft = index;
    ++document_generation_;
    std::cout << "route\t" << index << '\t' << escape_cell(map_->path()) << '\n';
}

void Session::scenario_info() const {
    const auto& draft = scenario().draft;
    std::cout << "path\t" << escape_cell(entry_) << '\n'
              << "sourceHash\t" << draft.source_hash << '\n'
              << "dirty\t" << scenario_dirty() << '\n';
    for (const auto& field : scenario_fields) {
        std::cout << field.first << '\t' << escape_cell(draft.*field.second) << '\n';
    }
    std::cout << "Route\n";
    candidates(true);
    std::cout << "Vehicle\n";
    candidates(false);
}

void Session::candidates(bool route) const {
    const auto& state = scenario();
    print_candidates(route ? state.draft.routes : state.draft.vehicles,
                     route ? state.selected_in_draft : std::nullopt);
}

void Session::edit_scenario(const NamedFields& fields, EditDisposition disposition) {
    ScenarioPreview draft = scenario().draft;
    for (const auto& [name, value] : fields) {
        const auto field = std::find_if(std::begin(scenario_fields), std::end(scenario_fields),
            [&](const auto& item) { return item.first == name; });
        if (field == std::end(scenario_fields)) throw UsageError("Unknown Scenario field: " + name);
        if (!value.empty() && name == "Image") require_relative_path(value);
        if (value.find_first_of("\r\n#;") != std::string::npos || value.find('\0') != std::string::npos) {
            throw UsageError("Scenario field contains a line break or comment delimiter: " + name);
        }
        draft.*field->second = value;
    }
    scenario_->draft = std::move(draft);
    report_scenario_edit(disposition);
}

void Session::edit_candidate(const CandidateEdit& edit, EditDisposition disposition) {
    auto state = scenario();
    auto& paths = edit.route ? state.draft.routes : state.draft.vehicles;
    if (edit.path) require_relative_path(*edit.path);
    if (edit.route && (state.saved.present_fields & KV_SCENARIO_FIELD_ROUTE) == 0) {
        throw std::runtime_error("The Scenario has no Route field");
    }
    auto& selected = state.selected_in_draft;
    if (edit.operation == EditOperation::Add) {
        const auto position = edit.before.value_or(paths.size());
        if (position > paths.size()) throw std::runtime_error("Candidate insertion index is out of range");
        paths.insert(paths.begin() + static_cast<std::ptrdiff_t>(position),
                     {*edit.path, edit.weight.value_or(1.0), edit.weight.has_value()});
        if (edit.route && selected && position <= *selected) ++*selected;
    } else {
        if (edit.index >= paths.size()) throw std::runtime_error("Candidate index is out of range");
        if (edit.operation == EditOperation::Delete) {
            if (edit.route && paths.size() == 1) throw std::runtime_error("Keep at least one Route candidate");
            paths.erase(paths.begin() + static_cast<std::ptrdiff_t>(edit.index));
            if (edit.route && selected) {
                if (*selected == edit.index) selected.reset();
                else if (edit.index < *selected) --*selected;
            }
        } else {
            auto& candidate = paths[edit.index];
            if (edit.path) candidate.path = *edit.path;
            if (edit.weight || edit.implicit_weight) {
                candidate.weight = edit.weight.value_or(1.0);
                candidate.has_explicit_weight = edit.weight.has_value();
            }
        }
    }
    scenario_->draft = std::move(state.draft);
    scenario_->selected_in_draft = selected;
    report_scenario_edit(disposition);
}

void Session::report_scenario_edit(EditDisposition disposition) {
    if (!scenario_dirty()) scenario_->selected_in_draft = scenario_->selected;
    if (disposition == EditDisposition::Save) save_scenario();
    else scenario_info();
}

void Session::save_scenario() {
    scenario();
    if (!scenario_dirty()) {
        std::cout << "no_changes\tscenario\n";
        return;
    }
    auto& state = *scenario_;
    const auto next_index = state.selected_in_draft;
    const bool route_changed = state.selected && (!next_index ||
        state.saved.routes[*state.selected].path != state.draft.routes[*next_index].path);
    if (route_changed && map_ && map_->dirty()) {
        throw std::runtime_error("Save or revert the active Map before saving its changed Route");
    }
    kv_set_log_callback(cli_map_log);
    state.saved = save_scenario_draft(entry_, state.draft);
    state.draft = state.saved;
    state.selected = next_index;
    std::cout << "saved\t" << escape_cell(entry_) << '\n';
    if (route_changed) {
        map_.reset();
        ++document_generation_;
        if (next_index) {
            state.selected.reset();
            state.selected_in_draft.reset();
            std::string error;
            map_ = load_route(entry_, state.saved, *next_index, unit_distance_, error);
            if (!map_) throw std::runtime_error("Scenario saved. Route reload failed: " + error);
            state.selected = next_index;
            state.selected_in_draft = next_index;
            std::cout << "route_reloaded\t" << escape_cell(map_->path()) << '\n';
        }
    }
}

void Session::revert_scenario() {
    scenario();
    scenario_->draft = scenario_->saved;
    scenario_->selected_in_draft = scenario_->selected;
    std::cout << "reverted\tscenario\n";
}

void Session::export_image(const CanvasImageRequest& request) {
    if (const auto* model = std::get_if<ModelImageView>(&request.view)) {
        if (std::holds_alternative<std::string>(model->model)) map();
    } else {
        map();
    }
    if (!renderer_) renderer_ = std::make_unique<CanvasImageRenderer>();
    kv_set_log_callback(cli_map_log);
    renderer_->export_image(request, map_ ? map_->handle() : nullptr,
        map_ ? map_->path() : std::string{}, entry_, unit_distance_, document_generation_);
    std::cout << "exported\t" << escape_cell(request.output_path.u8string()) << '\n';
}

void Session::release_renderer() {
    renderer_.reset();
}

} // namespace kme::cli
