/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#pragma once

#include "kme.h"
#include "maploader_snapshot.h"

#include <iosfwd>
#include <stdexcept>

namespace kme::cli {

class UsageError final : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

using NamedFields = std::map<std::string, std::string>;
NamedFields named_fields(const std::vector<std::string>& arguments);
std::string escape_cell(std::string_view text);

struct OpenOptions {
    std::string path;
    std::optional<size_t> route_index;
    double unit_distance = 25.0;
    bool discard = false;
};

enum class EditOperation { Add, Set, Delete };
enum class EditDisposition { Preview, Apply, Save };

struct MapEditRequest {
    EditOperation operation = EditOperation::Set;
    std::optional<ResourceListKind> resource;
    std::string target;
    std::vector<std::string> fields;
    std::string target_file;
    std::string insert_before;
    std::string expected_hash;
    std::string resolution_key;
    std::string boundary;
    std::string distance_expression;
    std::string pair;
    bool confirm_environment = false;
    bool confirm_change_point = false;
    bool confirm_offset_loss = false;
    bool confirm_signal_full = false;
    bool save = false;
};

struct ElementFilter {
    std::string kind;
    std::string source;
    std::optional<double> from;
    std::optional<double> to;
};

class MapDocument {
public:
    MapDocument(MapHandle handle, std::string path, double unit_distance);

    const std::string& path() const { return path_; }
    double unit_distance() const { return unit_distance_; }
    void* handle() const { return handle_.get(); }
    bool dirty() const { return dirty_; }
    KvMapSnapshot snapshot() const;

    void info(std::ostream& out) const;
    void source(const std::string& file, std::ostream& out) const;
    void elements(const ElementFilter& filter, std::ostream& out) const;
    void element(const std::string& id, std::ostream& out) const;
    void resources(ResourceListKind kind, const std::string& id, std::ostream& out) const;
    void edit(const std::vector<MapEditRequest>& edits, EditDisposition disposition, std::ostream& out);
    void save(std::ostream& out);
    void revert();

    static void kinds(const std::string& kind, std::ostream& out);

private:
    MapHandle handle_;
    std::string path_;
    double unit_distance_;
    std::unordered_map<std::string, std::string> baseline_hashes_;
    std::uint64_t next_change_id_ = 0;
    bool dirty_ = false;

    void capture_hashes();
    std::string source_path(const std::string& file) const;
};

struct CandidateEdit {
    EditOperation operation = EditOperation::Set;
    bool route = true;
    size_t index = 0;
    std::optional<size_t> before;
    std::optional<std::string> path;
    std::optional<double> weight;
    bool implicit_weight = false;
};

class Session {
public:
    Session();
    ~Session();

    MapDocument& map();
    void open(const OpenOptions& options, bool report);
    void reload(bool discard);
    void select_route(size_t index, bool discard);
    void require_clean(bool discard) const;
    void scenario_info() const;
    void candidates(bool route) const;
    void edit_scenario(const NamedFields& fields, EditDisposition disposition);
    void edit_candidate(const CandidateEdit& edit, EditDisposition disposition);
    void save_scenario();
    void revert_scenario();
    void export_image(const CanvasImageRequest& request);
    void release_renderer();

private:
    struct Scenario {
        ScenarioPreview saved;
        ScenarioPreview draft;
        std::optional<size_t> selected;
        std::optional<size_t> selected_in_draft;
    };

    std::string entry_;
    double unit_distance_ = 25.0;
    std::optional<MapDocument> map_;
    std::optional<Scenario> scenario_;
    std::uint64_t document_generation_ = 0;
    std::unique_ptr<CanvasImageRenderer> renderer_;

    const Scenario& scenario() const;
    bool scenario_dirty() const;
    void report_scenario_edit(EditDisposition disposition);
};

} // namespace kme::cli
