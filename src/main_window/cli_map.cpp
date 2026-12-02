/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#ifndef WINVER
#define WINVER 0x0600
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif

#include "cli_session.h"
#include "edit_batch.h"
#include "maploader.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <future>
#include <iomanip>
#include <iostream>
#include <limits>
#include <unordered_set>

namespace kme::cli {
namespace {

constexpr std::array<std::string_view, 5> list_row_kinds{
    "station.list", "structure.model", "signal.aspect", "sound.list", "sound3D.list"};

std::string_view row_kind(ResourceListKind kind) {
    return list_row_kinds[static_cast<size_t>(kind)];
}

template<class Snapshot>
std::string_view text(const Snapshot& snapshot, KvStringRef ref) {
    return ref.length ? std::string_view(snapshot.string_data + ref.offset, ref.length) : std::string_view{};
}

std::string_view file(const KvMapSnapshot& snapshot, std::uint64_t index) {
    return text(snapshot, snapshot.source_files[index].file_path);
}

template<class Row>
bool has_offsets(const Row& row) {
    return row.x != 0.0 || row.y != 0.0 || row.z != 0.0 ||
           row.rx != 0.0 || row.ry != 0.0 || row.rz != 0.0;
}

InspectorTargetMetadata target(void* handle, const std::string& id, const std::string& kind) {
    std::string error;
    auto metadata = resolve_inspector_target_metadata(handle, id, kind, &error);
    if (!metadata) throw std::runtime_error(error);
    return std::move(*metadata);
}

bool same_path(std::string_view left, std::string_view right) {
    const auto a = std::filesystem::u8path(left).lexically_normal().make_preferred().wstring();
    const auto b = std::filesystem::u8path(right).lexically_normal().make_preferred().wstring();
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

bool is_load_statement(std::string_view kind) {
    return kind == "Station.Load" || kind == "Structure.Load" || kind == "Signal.Load" ||
           kind == "Sound.Load" || kind == "Sound3D.Load";
}

void print_statement(std::ostream& out, const KvMapSnapshot& snapshot,
        const KvStatementRow& row, std::string_view id, std::string_view kind) {
    out << escape_cell(id) << '\t' << kind << '\t' << std::defaultfloat
        << std::setprecision(std::numeric_limits<double>::max_digits10) << row.distance_value << '\t'
        << escape_cell(file(snapshot, row.source.source_file_index)) << '\t'
        << row.source.line << '\t' << row.source.column << '\t' << escape_cell(text(snapshot, row.raw_text)) << '\n';
}

void print_value(std::ostream& out, const KvMapSnapshot& snapshot, const KvValue& value) {
    switch (value.kind) {
    case KV_VALUE_NUMBER:
        out << std::defaultfloat << std::setprecision(std::numeric_limits<double>::max_digits10) << value.number_value;
        break;
    case KV_VALUE_STRING: out << escape_cell(text(snapshot, value.string_value)); break;
    case KV_VALUE_CONTINUE: out << "continue"; break;
    case KV_VALUE_NULL: out << "null"; break;
    }
}

void print_report(const KvEditReportSnapshot& report, std::ostream& out) {
    for (std::uint64_t i = 0; i < report.warning_count; ++i) {
        std::cerr << "warning: " << text(report, report.warnings[i]) << '\n';
    }
    for (std::uint64_t i = 0; i < report.blocking_error_count; ++i) {
        std::cerr << text(report, report.blocking_errors[i]) << '\n';
    }
    for (std::uint64_t i = 0; i < report.resolution_request_count; ++i) {
        const auto& row = report.resolution_requests[i];
        std::cerr << "resolution\t" << text(report, row.resolution_key) << '\t'
                  << text(report, row.reason) << '\t' << escape_cell(text(report, row.source_file)) << '\t'
                  << row.target_distance << '\t' << escape_cell(text(report, row.suggested_expression)) << '\t'
                  << row.can_confirm_reuse << '\t' << escape_cell(text(report, row.insertion_preview)) << '\n';
        for (std::uint64_t b = 0; b < row.allowed_boundaries.count; ++b) {
            const auto& boundary = report.boundaries[row.allowed_boundaries.offset + b];
            std::cerr << "boundary\t" << text(report, boundary.token) << '\t' << boundary.line << '\t'
                      << boundary.column << '\t' << boundary.recommended << '\n';
        }
    }
    if (!report.ok) throw std::runtime_error("Map edit validation failed");
    for (std::uint64_t i = 0; i < report.changed_file_count; ++i) {
        out << "changed\t" << escape_cell(text(report, report.changed_files[i])) << '\n';
    }
    for (std::uint64_t i = 0; i < report.preview_snippet_count; ++i) {
        const auto& row = report.preview_snippets[i];
        out << "preview\t" << escape_cell(text(report, row.file_path)) << '\t'
            << escape_cell(text(report, row.before_text)) << '\t' << escape_cell(text(report, row.after_text)) << '\n';
    }
}

void prepare_form_change(const KvMapSnapshot& snapshot, const InspectorTargetMetadata& current,
                         const MapEditRequest& request, NamedFields& fields) {
    const auto method = fields.find("method");
    if (method != fields.end()) {
        const auto form = ascii_lower(trim_gui_ascii_copy(method->second));
        const bool compact_structure = current.row_kind == "structure.put" && form == "put0";
        const bool compact_repeater = current.row_kind == "repeater" && form == "begin0";
        if (compact_structure || compact_repeater) {
            const bool discard = compact_structure ? has_offsets(snapshot.structure_puts[current.row_index])
                                                   : has_offsets(snapshot.repeaters[current.row_index]);
            if (discard && !request.confirm_offset_loss) {
                throw std::runtime_error("Confirm discarding nonzero offsets with --confirm-offset-loss");
            }
            method->second = compact_structure ? "Put0" : "Begin0";
            for (const char* offset : {"x", "y", "z", "rx", "ry", "rz"}) fields.try_emplace(offset, "0");
        } else if (current.row_kind == "structure.put" && form == "put") {
            method->second = "Put";
        } else if (current.row_kind == "repeater" && form == "begin") {
            method->second = "Begin";
        }
    }
    if (current.row_kind == "signal.put" && (current.flags & KV_EDIT_TARGET_FLAG_SIGNAL_SHORT_FORM) &&
        fields.count("form") && !request.confirm_signal_full) {
        throw std::runtime_error("Confirm the full Signal.Put form with --confirm-signal-full");
    }
}

} // namespace

MapDocument::MapDocument(MapHandle handle, std::string path, double unit_distance)
    : handle_(std::move(handle)), path_(std::move(path)), unit_distance_(unit_distance) {
    capture_hashes();
}

KvMapSnapshot MapDocument::snapshot() const {
    KvMapSnapshot result{};
    if (!kv_get_map_snapshot(handle_.get(), KV_MAP_SNAPSHOT_VERSION, &result, sizeof(result))) {
        throw std::runtime_error(kv_get_last_error());
    }
    return result;
}

void MapDocument::capture_hashes() {
    const auto view = snapshot();
    baseline_hashes_.clear();
    baseline_hashes_.reserve(view.source_file_count);
    for (std::uint64_t i = 0; i < view.source_file_count; ++i) {
        baseline_hashes_.emplace(file(view, i), text(view, view.source_files[i].source_hash));
    }
}

std::string MapDocument::source_path(const std::string& file_name) const {
    const auto requested = std::filesystem::u8path(file_name);
    const auto absolute = (std::filesystem::u8path(path_).parent_path() / requested)
        .lexically_normal().make_preferred().u8string();
    const auto sources = snapshot();
    for (std::uint64_t i = 0; i < sources.source_file_count; ++i) {
        const auto path = file(sources, i);
        if (same_path(path, absolute)) return std::string(path);
    }
    return absolute;
}

void MapDocument::info(std::ostream& out) const {
    const auto view = snapshot();
    out << "path\t" << escape_cell(path_) << '\n'
        << "dirty\t" << dirty_ << '\n'
        << "statements\t" << view.statement_count << '\n'
        << "elements\t" << view.element_count << '\n'
        << "sourceFiles\t" << view.source_file_count << '\n'
        << "unitDistance\t" << unit_distance_ << '\n'
        << "mileage\t" << view.cp_default_range[0] << '\t' << view.cp_default_range[1] << '\n';
}

void MapDocument::source(const std::string& file_name, std::ostream& out) const {
    const auto path = source_path(file_name);
    const std::unique_ptr<const char, decltype(&kv_free_string)> source_text(
        kv_get_source_text(handle_.get(), path.c_str()), kv_free_string);
    if (!source_text) throw std::runtime_error(kv_get_last_error());
    out << source_text.get();
}

void MapDocument::elements(const ElementFilter& filter, std::ostream& out) const {
    const auto view = snapshot();
    const auto path = filter.source.empty() ? std::string{} : source_path(filter.source);
    std::unordered_multimap<std::int32_t, const KvElementRow*> element_by_order;
    element_by_order.reserve(view.element_count);
    for (std::uint64_t i = 0; i < view.element_count; ++i) {
        const auto& row = view.elements[i];
        const auto kind = text(view, row.row_kind);
        if (std::find(list_row_kinds.begin(), list_row_kinds.end(), kind) == list_row_kinds.end()) {
            element_by_order.emplace(row.global_order, &row);
        }
    }
    out << "editId\tkind\tdistance\tfile\tline\tcolumn\tsource\n";
    for (std::uint64_t i = 0; i < view.statement_count; ++i) {
        const auto& row = view.statements[i];
        if ((!path.empty() && file(view, row.source.source_file_index) != path) ||
            (filter.from && row.distance_value < *filter.from) || (filter.to && row.distance_value > *filter.to)) continue;
        const auto source_kind = text(view, row.statement_kind);
        const auto kind_matches = [&](std::string_view kind) {
            return filter.kind.empty() || filter.kind == kind || filter.kind == source_kind;
        };
        const auto range = element_by_order.equal_range(row.global_order);
        bool found_element = false;
        for (auto it = range.first; it != range.second; ++it) {
            const auto& element = *it->second;
            if (element.source_file_index != row.source.source_file_index) continue;
            found_element = true;
            const auto kind = text(view, element.row_kind);
            if (kind_matches(kind)) print_statement(out, view, row, text(view, element.edit_id), kind);
        }
        if (!found_element) {
            const auto kind = source_kind == "Include" ? "include" :
                is_load_statement(source_kind) ? "resourceList.load" : source_kind;
            if (kind_matches(kind)) print_statement(out, view, row, text(view, row.edit_id), kind);
        }
    }
}

void MapDocument::element(const std::string& id, std::ostream& out) const {
    const auto view = snapshot();
    const KvElementRow* element_row = nullptr;
    for (std::uint64_t i = 0; i < view.element_count; ++i) {
        if (text(view, view.elements[i].edit_id) == id) {
            element_row = &view.elements[i];
            break;
        }
    }
    for (std::uint64_t i = 0; i < view.statement_count; ++i) {
        const auto& row = view.statements[i];
        if (element_row ? element_row->global_order != row.global_order ||
            element_row->source_file_index != row.source.source_file_index : text(view, row.edit_id) != id) continue;
        out << "editId\tkind\tdistance\tfile\tline\tcolumn\tsource\n";
        print_statement(out, view, row, id, element_row ? text(view, element_row->row_kind) : text(view, row.statement_kind));
        const auto path = file(view, row.source.source_file_index);
        const auto hash = baseline_hashes_.find(std::string(path));
        if (hash != baseline_hashes_.end()) out << "expectedSourceHash\t" << hash->second << '\n';
        for (std::uint64_t i = 0; i < row.evaluated_values.count; ++i) {
            out << "value\t" << i << '\t';
            print_value(out, view, view.values[row.evaluated_values.offset + i]);
            out << '\n';
        }
        return;
    }
    throw std::runtime_error("Unknown editId: " + id);
}

void MapDocument::resources(ResourceListKind kind, const std::string& id, std::ostream& out) const {
    const auto view = snapshot();
    out << "editId\tkey\tfile\tline\tcomment\tsource\n";
    bool found = false;
    const auto print = [&](KvStringRef key, const KvRowMetadata& meta, KvStringRef comment) {
        const auto row_id = text(view, meta.edit_id);
        if (!id.empty() && row_id != id) return false;
        found = true;
        out << escape_cell(row_id) << '\t' << escape_cell(text(view, key)) << '\t'
            << escape_cell(file(view, meta.source_file_index)) << '\t' << meta.line << '\t'
            << escape_cell(text(view, comment)) << '\t' << escape_cell(text(view, meta.raw_text_preview)) << '\n';
        return true;
    };
    switch (kind) {
    case ResourceListKind::Station:
        for (std::uint64_t i = 0; i < view.station_list_count; ++i) {
            const auto& item = view.station_list[i];
            print(item.object_key, item.metadata, item.comment);
        }
        break;
    case ResourceListKind::Structure:
        for (std::uint64_t i = 0; i < view.structure_model_count; ++i) {
            const auto& item = view.structure_models[i];
            print(item.structure_key, item.metadata, item.comment);
        }
        break;
    case ResourceListKind::Signal:
        for (std::uint64_t i = 0; i < view.signal_aspect_count; ++i) {
            const auto& item = view.signal_aspects[i];
            if (print(item.signal_aspect_key, item.metadata, item.comment) && !id.empty()) {
                out << "mainStructureKeyCount\t" << item.metadata.reserved << '\n'
                    << "glareStructureKeyCount\t" << item.structure_keys.count - item.metadata.reserved << '\n';
                for (std::uint64_t j = 0; j < item.structure_keys.count; ++j) {
                    out << "structureKey" << j + 1 << '\t'
                        << escape_cell(text(view, view.string_refs[item.structure_keys.offset + j])) << '\n';
                }
                for (std::uint64_t j = 0; j < item.glare_comments.count; ++j) {
                    out << "glareComment" << j + 1 << '\t'
                        << escape_cell(text(view, view.string_refs[item.glare_comments.offset + j])) << '\n';
                }
            }
        }
        break;
    case ResourceListKind::Sound:
    case ResourceListKind::Sound3D:
        for (std::uint64_t i = 0; i < view.sound_list_count; ++i) {
            const auto& item = view.sound_list[i];
            if ((item.is_3d != 0) == (kind == ResourceListKind::Sound3D)) {
                print(item.sound_key, item.metadata, item.comment);
            }
        }
        break;
    case ResourceListKind::Count: break;
    }
    if (!id.empty() && !found) throw std::runtime_error("Unknown resource editId: " + id);
}

void MapDocument::kinds(const std::string& kind, std::ostream& out) {
    out << "kind\tmethod\tform\tcategory\n";
    for (const auto& item : new_element_templates()) {
        if (kind.empty() || kind == item.row_kind) {
            const std::string_view template_id = item.id;
            const bool legacy = template_id == "section.beginnew" || template_id == "section.signal_speedlimit" ||
                template_id == "cab_illuminance.set" || template_id == "fog.set";
            const char* category = legacy ? "official-legacy" : "map";
            if (item.row_kind == "legacyFog.change") category = "project-compatibility";
            if (item.row_kind == "creator.message") category = "project-comment";
            out << item.row_kind << '\t' << item.method << '\t' << item.syntax << '\t'
                << category << '\n';
        }
    }
    if (kind.empty() || kind == "include") out << "include\t\tInclude path\tmap\n";
    if (kind.empty() || kind == "resourceList.load") out << "resourceList.load\t\tResource list Load\tmap\n";
}

void MapDocument::edit(const std::vector<MapEditRequest>& edits, EditDisposition disposition, std::ostream& out) {
    if (edits.empty()) throw UsageError("The edit batch is empty");
    const auto view = snapshot();
    MapEditLedger ledger;
    std::unordered_set<std::string> edit_ids;
    for (const auto& request : edits) {
        MapElementPendingChange change;
        const auto serial = std::to_string(++next_change_id_);
        change.change_id = "cli-" + std::string(20 - serial.size(), '0') + serial;
        change.source_insert_order = next_change_id_;
        change.field_changes = named_fields(request.fields);
        change.distance_resolution_key = request.resolution_key;
        change.distance_boundary_token = request.boundary;
        change.distance_expression = request.distance_expression;
        change.confirm_environment_mismatch = request.confirm_environment;
        change.confirm_repeater_change_point = request.confirm_change_point;
        change.repeater_pair_id = request.pair;
        change.insert_before_edit_id = request.insert_before;
        if (request.operation == EditOperation::Add) {
            change.operation = "insert";
            change.edit_id = change.change_id;
            change.row_kind = request.resource ? std::string(row_kind(*request.resource)) : request.target;
            if (request.target_file.empty() && request.resource) {
                for (std::uint64_t i = view.resource_list_load_count; i > 0; --i) {
                    const auto& list = view.resource_list_loads[i - 1];
                    if (list.kind == static_cast<std::uint32_t>(*request.resource)) {
                        change.target_file_path = text(view, list.resolved_path);
                        break;
                    }
                }
                if (change.target_file_path.empty()) throw std::runtime_error("Load the resource list before adding rows");
            } else {
                change.target_file_path = source_path(request.target_file.empty() ? path_ : request.target_file);
            }
            const auto hash = baseline_hashes_.find(change.target_file_path);
            if (hash != baseline_hashes_.end()) change.expected_source_hash = hash->second;
        } else {
            const auto current = target(handle_.get(), request.target,
                request.resource ? std::string(row_kind(*request.resource)) : std::string{});
            prepare_form_change(view, current, request, change.field_changes);
            change.operation = request.operation == EditOperation::Set ? "update" : "delete";
            change.edit_id = request.target;
            change.row_kind = current.row_kind;
            change.target_file_path = current.source.file_path;
            change.expected_source_hash = current.expected_source_hash;
        }
        if (!request.expected_hash.empty()) change.expected_source_hash = request.expected_hash;
        if (!edit_ids.insert(change.edit_id).second) {
            throw UsageError("Combine edits for the same editId in one batch line");
        }
        ledger.emplace(change.change_id, std::move(change));
    }

    const auto storage = typed_edit_batch(ledger);
    const auto batch = storage.view();
    const auto report = std::async(std::launch::async, [&] {
        KvEditReportSnapshot result{};
        const auto apply = disposition == EditDisposition::Preview ? kv_edit_dry_run_typed : kv_edit_apply_to_memory_typed;
        if (!apply(handle_.get(), &batch, &result, sizeof(result))) throw std::runtime_error(kv_get_last_error());
        return result;
    }).get();
    if (report.ok && report.changed_file_count && disposition != EditDisposition::Preview) dirty_ = true;
    print_report(report, out);
    out << (disposition == EditDisposition::Preview ? "validated" : "applied") << '\t'
        << report.insert_count << '\t' << report.update_count << '\t' << report.delete_count << '\n';
    if (disposition == EditDisposition::Save) save(out);
}

void MapDocument::save(std::ostream& out) {
    if (!dirty_) {
        out << "no_changes\tmap\n";
        return;
    }
    const auto report = std::async(std::launch::async, [&] {
        KvEditReportSnapshot result{};
        if (!kv_edit_commit_typed(handle_.get(), &result, sizeof(result))) throw std::runtime_error(kv_get_last_error());
        return result;
    }).get();
    print_report(report, out);
    dirty_ = false;
    capture_hashes();
    out << "saved\t" << escape_cell(path_) << '\n';
}

void MapDocument::revert() {
    if (dirty_ && !kv_edit_reset_memory(handle_.get())) throw std::runtime_error(kv_get_last_error());
    dirty_ = false;
}

} // namespace kme::cli
