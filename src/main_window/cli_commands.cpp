/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#include "cli.h"
#include "cli_arguments.h"
#include "cli_session.h"
#include "version.h"

#include <array>
#include <fstream>
#include <iostream>

namespace kme::cli {
namespace {

struct ParsedCommand {
    OpenOptions input;
    std::optional<MapEditRequest> edit;
    std::function<void(Session&, bool single)> execute;
    std::function<int()> debug;
    bool exit = false;
    bool exit_discard = false;
};

std::optional<int> parse(const std::vector<std::string>& args, ParsedCommand& parsed, bool batch = false);

template<class Options, class Configure, class Parsed>
void add(CLI::App& parent, const char* name, const char* description,
         Configure configure, Parsed finish) {
    auto options = std::make_shared<Options>();
    auto& command = *parent.add_subcommand(name, description);
    configure(command, *options);
    command.callback([options, finish] { finish(*options); });
}

template<class Options, class Configure, class Action>
void add_action(CLI::App& parent, const char* name, const char* description,
                ParsedCommand& parsed, Configure configure, Action action) {
    add<Options>(parent, name, description, configure, [&parsed, action](const auto& options) {
        parsed.execute = [action, options](Session& session, bool single) { action(options, session, single); };
    });
}

template<class T>
CLI::Option* optional_option(CLI::App& command, const char* name, std::optional<T>& slot,
                              const char* description) {
    return command.add_option_function<T>(name, [&slot](const T& value) { slot = value; }, description);
}

CLI::Option* fields_option(CLI::App& command, std::vector<std::string>& fields) {
    return command.add_option("--field", fields, "Structured edit field, repeatable")
        ->type_name("NAME=VALUE")->expected(1)->take_all();
}

void save_flag(CLI::App& command, bool& save) {
    command.add_flag("--save", save, "Commit the edit to disk in a single run");
}

EditDisposition edit_disposition(bool single, bool save) {
    if (single) return save ? EditDisposition::Save : EditDisposition::Preview;
    if (save) throw UsageError("Use save map or save scenario to commit during a session");
    return EditDisposition::Apply;
}

constexpr std::array<const char*, 5> resource_names{"station", "structure", "signal", "sound", "sound3d"};

ResourceListKind resource_kind(const std::string& name) {
    const auto found = std::find(resource_names.begin(), resource_names.end(), name);
    return static_cast<ResourceListKind>(found - resource_names.begin());
}

void resource_option(CLI::App& command, std::string& kind) {
    command.add_option("kind", kind, "Resource list family")
        ->check(CLI::IsMember(resource_names))->required();
}

void open_options(CLI::App& command, OpenOptions& options, CLI::Option* input) {
    optional_option(command, "--route-index", options.route_index, "Zero-based Scenario Route candidate")
        ->check(CLI::NonNegativeNumber)->needs(input);
    positive_option(command, "--unit-distance", options.unit_distance, "Map sampling interval in metres")
        ->capture_default_str()->needs(input);
}

std::vector<MapEditRequest> batch_edits(const std::string& path) {
    std::ifstream file(std::filesystem::u8path(path), std::ios::binary);
    if (!file) throw std::runtime_error("Cannot read edit batch: " + path);
    std::vector<MapEditRequest> edits;
    std::string line;
    size_t number = 0;
    while (std::getline(file, line)) {
        ++number;
        if (number == 1 && line.compare(0, 3, "\xef\xbb\xbf") == 0) line.erase(0, 3);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const auto argv = split_command_line(line);
        if (argv.empty()) continue;
        ParsedCommand parsed;
        try {
            parse(argv, parsed, true);
            if (!parsed.edit || parsed.edit->save || !parsed.input.path.empty()) {
                throw UsageError("Batch lines must be element or resource edits against the current Map");
            }
        } catch (const UsageError& error) {
            throw UsageError(path + ":" + std::to_string(number) + ": " + error.what());
        }
        edits.push_back(std::move(*parsed.edit));
    }
    if (file.bad()) throw std::runtime_error("Reading edit batch failed: " + path);
    return edits;
}

void document_commands(CLI::App& root, ParsedCommand& parsed) {
    struct Discard { bool discard = false; };
    const auto discard_flag = [](CLI::App& command, auto& options) {
        command.add_flag("--discard", options.discard, "Discard pending changes");
    };
    add_action<OpenOptions>(root, "open", "Open a Map or Scenario", parsed,
        [discard_flag](auto& command, auto& options) {
            auto* path = command.add_option("path", options.path, "BVE Map or Scenario file")->required();
            open_options(command, options, path);
            discard_flag(command, options);
        }, [](const auto& options, auto& session, bool) { session.open(options, true); });
    add_action<Discard>(root, "reload", "Reload the current document from disk", parsed, discard_flag,
        [](const auto& options, auto& session, bool) { session.reload(options.discard); });
    add<Discard>(root, "exit", "End the CLI session", discard_flag, [&parsed](const auto& options) {
        parsed.exit = true;
        parsed.exit_discard = options.discard;
    });

    struct DocumentKind { std::string kind; };
    const auto document_kind = [](CLI::App& command, auto& options) {
        command.add_option("document", options.kind, "Working copy to operate on")
            ->check(CLI::IsMember({"map", "scenario"}))->required();
    };
    add_action<DocumentKind>(root, "save", "Save the selected working copy", parsed, document_kind,
        [](const auto& options, auto& session, bool) {
            if (options.kind == "map") session.map().save(std::cout);
            else session.save_scenario();
        });
    add_action<DocumentKind>(root, "revert", "Restore the selected working copy to its saved state", parsed,
        document_kind, [](const auto& options, auto& session, bool) {
            if (options.kind == "map") {
                session.map().revert();
                std::cout << "reverted\tmap\n";
            } else session.revert_scenario();
        });

    auto& map = *root.add_subcommand("map", "Map summary");
    map.require_subcommand(1);
    map.add_subcommand("info", "Show working-copy status and map counts")->callback([&parsed] {
        parsed.execute = [](auto& session, bool) { session.map().info(std::cout); };
    });
    auto& source = *root.add_subcommand("source", "Map and list source previews");
    source.require_subcommand(1);
    add_action<std::string>(source, "show", "Print a loaded source file from the working copy", parsed,
        [](auto& command, auto& path) { command.add_option("path", path, "Physical source path")->required(); },
        [](const auto& path, auto& session, bool) { session.map().source(path, std::cout); });
}

void add_map_edit(CLI::App& parent, const char* name, const char* description,
                  ParsedCommand& parsed, EditOperation operation, bool resource) {
    struct Options {
        MapEditRequest edit;
        std::string kind;
    };
    add<Options>(parent, name, description, [operation, resource](auto& command, auto& options) {
        auto& edit = options.edit;
        edit.operation = operation;
        if (resource) resource_option(command, options.kind);
        if (operation == EditOperation::Add) {
            if (!resource) command.add_option("kind", edit.target, "Typed map row kind")->required();
            command.add_option("--target-file", edit.target_file, "Physical file to insert into");
            command.add_option("--before", edit.insert_before, "Insert before this editId");
            if (!resource) {
                command.add_option("--pair", edit.pair, "Pair token shared by a Repeater Begin and End in one batch");
                command.add_flag("--confirm-change-point", edit.confirm_change_point, "Confirm inserting a Repeater change point");
            }
        } else {
            command.add_option("editId", edit.target, "Stable working-copy edit ID")->required();
        }
        if (operation == EditOperation::Set) fields_option(command, edit.fields)->required();
        if (operation == EditOperation::Add) fields_option(command, edit.fields);
        if (!resource && operation != EditOperation::Delete) {
            command.add_option("--resolution-key", edit.resolution_key, "Mileage resolution key from the edit report");
            command.add_option("--boundary", edit.boundary, "Source boundary token from the edit report");
            command.add_option("--distance-expression", edit.distance_expression, "BVE expression for the mileage anchor");
            command.add_flag("--confirm-environment", edit.confirm_environment, "Confirm reusing the reported source environment");
            if (operation == EditOperation::Set) {
                command.add_flag("--confirm-offset-loss", edit.confirm_offset_loss, "Confirm discarding nonzero coordinate offsets");
                command.add_flag("--confirm-signal-full", edit.confirm_signal_full, "Confirm conversion to full Signal.Put form");
            }
        }
        command.add_option("--expect-source-hash", edit.expected_hash, "Require this saved source hash");
        save_flag(command, edit.save);
    }, [&parsed, resource](const auto& options) {
        parsed.edit = options.edit;
        if (resource) parsed.edit->resource = resource_kind(options.kind);
    });
}

void map_commands(CLI::App& root, ParsedCommand& parsed) {
    auto& element = *root.add_subcommand("element", "Map statements and element edits");
    element.require_subcommand(1);
    add_action<ElementFilter>(element, "list", "List map statements and typed edit IDs", parsed,
        [](auto& command, auto& filter) {
            command.add_option("--kind", filter.kind, "Typed row or BVE statement kind");
            command.add_option("--source", filter.source, "Physical source file");
            optional_option(command, "--from", filter.from, "First mileage in metres")->check(finite_number());
            optional_option(command, "--to", filter.to, "Last mileage in metres")->check(finite_number());
        }, [](const auto& filter, auto& session, bool) {
            if (filter.from && filter.to && *filter.from > *filter.to) throw UsageError("--from must be at or before --to");
            session.map().elements(filter, std::cout);
        });
    add_action<std::string>(element, "show", "Show the source and evaluated arguments for an edit ID", parsed,
        [](auto& command, auto& id) { command.add_option("editId", id, "Stable working-copy edit ID")->required(); },
        [](const auto& id, auto& session, bool) { session.map().element(id, std::cout); });
    add_action<std::string>(element, "kinds", "List typed insertion kinds and BVE forms", parsed,
        [](auto& command, auto& kind) { command.add_option("kind", kind, "Filter by typed row kind"); },
        [](const auto& kind, auto&, bool) { MapDocument::kinds(kind, std::cout); });
    add_map_edit(element, "add", "Insert a typed map element", parsed, EditOperation::Add, false);
    add_map_edit(element, "set", "Update a map statement or element", parsed, EditOperation::Set, false);
    add_map_edit(element, "delete", "Delete a map statement or element", parsed, EditOperation::Delete, false);

    auto& resource = *root.add_subcommand("resource", "Station, Structure, Signal, Sound and Sound3D list rows");
    resource.require_subcommand(1);
    struct Resource { std::string kind; std::string id; };
    const auto query = [](const auto& options, auto& session, bool) {
        session.map().resources(resource_kind(options.kind), options.id, std::cout);
    };
    add_action<Resource>(resource, "list", "List rows of a resource family", parsed,
        [](auto& command, auto& options) { resource_option(command, options.kind); }, query);
    add_action<Resource>(resource, "show", "Show a resource row by edit ID", parsed,
        [](auto& command, auto& options) {
            resource_option(command, options.kind);
            command.add_option("editId", options.id, "Stable working-copy edit ID")->required();
        }, query);
    add_map_edit(resource, "add", "Insert a resource row", parsed, EditOperation::Add, true);
    add_map_edit(resource, "set", "Update a resource row", parsed, EditOperation::Set, true);
    add_map_edit(resource, "delete", "Delete a resource row", parsed, EditOperation::Delete, true);

    auto& edit = *root.add_subcommand("edit", "Grouped Map and resource edits");
    edit.require_subcommand(1);
    struct Batch { std::string path; bool save = false; };
    add_action<Batch>(edit, "batch", "Validate and apply lines of edits as one transaction", parsed,
        [](auto& command, auto& options) {
            command.add_option("file", options.path, "UTF-8 file containing one edit command per line")->required();
            save_flag(command, options.save);
        }, [](const auto& options, auto& session, bool single) {
            const auto disposition = edit_disposition(single, options.save);
            const auto edits = batch_edits(options.path);
            session.map().edit(edits, disposition, std::cout);
        });
}

void scenario_commands(CLI::App& root, ParsedCommand& parsed) {
    auto& scenario = *root.add_subcommand("scenario", "Scenario draft and Route selection");
    scenario.require_subcommand(1);
    scenario.add_subcommand("show", "Show fields and weighted candidates from the current draft")->callback([&parsed] {
        parsed.execute = [](auto& session, bool) { session.scenario_info(); };
    });
    struct ScalarEdit { std::vector<std::string> fields; bool save = false; };
    add_action<ScalarEdit>(scenario, "set", "Edit Title, RouteTitle, VehicleTitle, Author, Image or Comment", parsed,
        [](auto& command, auto& options) {
            fields_option(command, options.fields)->required();
            save_flag(command, options.save);
        }, [](const auto& options, auto& session, bool single) {
            session.edit_scenario(named_fields(options.fields), edit_disposition(single, options.save));
        });
    struct Route { size_t index = 0; bool discard = false; };
    add_action<Route>(scenario, "select", "Open a saved Route candidate by zero-based index", parsed,
        [](auto& command, auto& options) {
            command.add_option("index", options.index, "Zero-based Route index")
                ->check(CLI::NonNegativeNumber)->required();
            command.add_flag("--discard", options.discard, "Discard pending changes");
        }, [](const auto& options, auto& session, bool) { session.select_route(options.index, options.discard); });

    auto& candidate = *scenario.add_subcommand("candidate", "Manage ordered Route and Vehicle choices");
    candidate.require_subcommand(1);
    const auto family = [](CLI::App& command, std::string& kind) {
        command.add_option("kind", kind, "Scenario candidate family")
            ->check(CLI::IsMember({"route", "vehicle"}))->required();
    };
    add_action<std::string>(candidate, "list", "Show the selected family from the current draft", parsed,
        family, [](const auto& kind, auto& session, bool) { session.candidates(kind == "route"); });
    struct CandidateOptions { std::string kind; CandidateEdit edit; bool save = false; };
    const auto candidate_edit = [&](const char* name, const char* description, EditOperation operation) {
        add_action<CandidateOptions>(candidate, name, description, parsed,
            [operation, family](auto& command, auto& options) {
                auto& edit = options.edit;
                edit.operation = operation;
                family(command, options.kind);
                if (operation != EditOperation::Add) {
                    command.add_option("index", edit.index, "Zero-based candidate index")
                        ->check(CLI::NonNegativeNumber)->required();
                }
                if (operation != EditOperation::Delete) {
                    auto* path = optional_option(command, "--path", edit.path, "Relative candidate path");
                    auto* weight = optional_option(command, "--weight", edit.weight, "Positive explicit weight")
                        ->check(finite_number())->check(CLI::PositiveNumber);
                    if (operation == EditOperation::Add) {
                        path->required();
                        optional_option(command, "--before", edit.before, "Insert before this zero-based index")
                            ->check(CLI::NonNegativeNumber);
                    } else {
                        command.add_flag("--implicit-weight", edit.implicit_weight, "Use the default weight of 1")
                            ->excludes(weight);
                    }
                }
                save_flag(command, options.save);
            }, [](const auto& options, auto& session, bool single) {
                auto edit = options.edit;
                edit.route = options.kind == "route";
                if (edit.operation == EditOperation::Set && !edit.path && !edit.weight && !edit.implicit_weight) {
                    throw UsageError("Supply --path, --weight or --implicit-weight for a candidate update");
                }
                session.edit_candidate(edit, edit_disposition(single, options.save));
            });
    };
    candidate_edit("add", "Add a Route or Vehicle candidate", EditOperation::Add);
    candidate_edit("set", "Update a Route or Vehicle candidate", EditOperation::Set);
    candidate_edit("delete", "Delete a Route or Vehicle candidate", EditOperation::Delete);
}

void export_commands(CLI::App& root, ParsedCommand& parsed) {
    auto& output = *root.add_subcommand("export", "Render a PNG from the current working copy");
    output.require_subcommand(1);
    struct Image {
        CanvasImageSize size{};
        std::string file;
        std::string model_path;
        std::string structure_key;
        double mileage = 0.0;
        double zoom = 0.0;
        double yaw = 0.0;
        double pitch = 0.0;
        double distance = 2.8;
        bool overwrite = false;
    };
    const auto view = [&](const char* name, const char* description, CanvasImageView kind) {
        add_action<Image>(output, name, description, parsed, [kind](auto& command, auto& image) {
            command.add_option("--output", image.file, "PNG file path")->required();
            command.add_option("--width", image.size.width, "Image width in pixels")->check(CLI::Range(1, 16384))->required();
            command.add_option("--height", image.size.height, "Image height in pixels")->check(CLI::Range(1, 16384))->required();
            command.add_flag("--overwrite", image.overwrite, "Replace the output file if it exists");
            if (kind == CanvasImageView::Model) {
                auto* model = command.add_option("--model-path", image.model_path, "Model file path");
                command.add_option("--structure-key", image.structure_key, "Structure key in the loaded Map")->excludes(model);
                command.add_option("--yaw", image.yaw, "Model yaw in degrees")->check(finite_number())->capture_default_str();
                command.add_option("--pitch", image.pitch, "Model pitch in degrees")->check(finite_number())
                    ->check(CLI::Range(-89.0, 89.0))->capture_default_str();
                command.add_option("--distance-factor", image.distance, "Model camera distance relative to its radius")
                    ->check(finite_number())->check(CLI::Range(0.25, 40.0))->capture_default_str();
            } else {
                command.add_option("--mileage", image.mileage, "View center in metres")->check(finite_number())->required();
                if (kind == CanvasImageView::Plan) {
                    command.add_option("--pixels-per-metre", image.zoom, "Plan scale")
                        ->check(finite_number())->check(CLI::Range(0.001, 10000.0))->required();
                } else if (kind == CanvasImageView::Scene) {
                    positive_option(command, "--fov", image.zoom, "Vertical field of view in degrees")->required();
                } else {
                    positive_option(command, "--span", image.zoom, "Visible mileage span in metres")->required();
                }
            }
        }, [kind](const auto& image, auto& session, bool) {
            CanvasImageRequest request{std::filesystem::u8path(image.file), image.size, PlanImageView{}, image.overwrite};
            switch (kind) {
            case CanvasImageView::Plan: request.view = PlanImageView{image.mileage, image.zoom}; break;
            case CanvasImageView::Profile:
            case CanvasImageView::Radius:
                request.view = ChartImageView{kind == CanvasImageView::Profile ? CanvasImageChart::Profile : CanvasImageChart::Radius,
                                              image.mileage, image.zoom};
                break;
            case CanvasImageView::Scene:
                if (image.zoom >= 180.0) throw UsageError("--fov must be less than 180 degrees");
                request.view = SceneImageView{image.mileage, image.zoom};
                break;
            case CanvasImageView::Model: {
                if (image.model_path.empty() && image.structure_key.empty()) {
                    throw UsageError("Supply --model-path or --structure-key");
                }
                ModelImageView model{{image.structure_key}, image.yaw, image.pitch, image.distance};
                if (!image.model_path.empty()) model.model = std::filesystem::u8path(image.model_path);
                request.view = std::move(model);
                break;
            }
            }
            session.export_image(request);
        });
    };
    view("plan", "Export the 2D plan", CanvasImageView::Plan);
    view("profile", "Export the longitudinal profile", CanvasImageView::Profile);
    view("radius", "Export the curve-radius chart", CanvasImageView::Radius);
    view("scene", "Export the 3D scene", CanvasImageView::Scene);
    view("model", "Export a 3D structure model", CanvasImageView::Model);
}

std::optional<int> parse(const std::vector<std::string>& args, ParsedCommand& parsed, bool batch) {
    CLI::App root("Open, inspect, edit and export BVE maps. Omit COMMAND for a session.", "kme-cli.exe");
    root.require_subcommand(0, 1);
    auto* input = root.add_option("--input", parsed.input.path, "Open a Map or Scenario before the command");
    open_options(root, parsed.input, input);
    map_commands(root, parsed);
    if (!batch) {
        document_commands(root, parsed);
        scenario_commands(root, parsed);
        export_commands(root, parsed);
#ifndef NDEBUG
        add_debug_commands(root, parsed.debug);
#endif
    }
    try {
        std::vector<std::string> reversed(args.rbegin(), args.rend());
        root.parse(reversed);
    } catch (const CLI::ParseError& error) {
        if (batch) throw UsageError(error.what());
        if (error.get_exit_code() == 0 && root.remaining_size(true) != 0) {
            root.exit(CLI::ExtrasError(root.get_name(), root.remaining(true)), std::cout, std::cerr);
            return 2;
        }
        return root.exit(error, std::cout, std::cerr) == 0 ? 0 : 2;
    }
    return std::nullopt;
}

int execute(ParsedCommand& command, Session& session, bool single) {
    if (command.debug) {
        if (!command.input.path.empty()) throw UsageError("Debug commands take their input path as a command argument");
        session.release_renderer();
        return command.debug();
    }
    if (!command.input.path.empty()) session.open(command.input, false);
    if (command.exit) session.require_clean(command.exit_discard);
    if (command.edit) {
        session.map().edit({*command.edit}, edit_disposition(single, command.edit->save), std::cout);
    } else if (command.execute) {
        command.execute(session, single);
    }
    return 0;
}

int report_command_error(const std::exception& error, int status) {
    std::cerr << error.what() << '\n';
    return status;
}

} // namespace

int run(const std::vector<std::string>& args, bool terminal, const ReadLine& read_line) {
    Session session;
    try {
        ParsedCommand initial;
        if (const auto status = parse(args, initial)) return *status;
        if (initial.edit || initial.execute || initial.debug || initial.exit) return execute(initial, session, true);
        if (terminal) std::cerr << "KoMapEdit v" << kme::version_with_build_info() << '\n' << std::flush;
        if (!initial.input.path.empty()) session.open(initial.input, terminal);

        std::string line;
        for (;;) {
            if (terminal) std::cerr << ">> " << std::flush;
            if (!read_line(line)) break;
            try {
                const auto command_line = split_command_line(line);
                if (command_line.empty()) continue;
                ParsedCommand command;
                const auto parsed_status = parse(command_line, command);
                const int status = parsed_status ? *parsed_status : execute(command, session, false);
                if (command.exit || (status != 0 && !terminal)) return status;
            } catch (const UsageError& error) {
                const int status = report_command_error(error, 2);
                if (!terminal) return status;
            } catch (const std::exception& error) {
                const int status = report_command_error(error, 1);
                if (!terminal) return status;
            }
        }
        session.require_clean(false);
        return 0;
    } catch (const UsageError& error) {
        return report_command_error(error, 2);
    } catch (const std::exception& error) {
        return report_command_error(error, 1);
    }
}

} // namespace kme::cli
