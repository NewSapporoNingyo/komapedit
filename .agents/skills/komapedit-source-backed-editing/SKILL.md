---
name: komapedit-source-backed-editing
description: Extend or repair komapedit's typed source-backed map/list editing pipeline or Scenario direct-save workflow. Use for editable statement support, Properties/Edit, inline resource-list drafts, New Map Element insertion, Scenario candidate editing/creation, deletion, Apply/Revert/Save/Reload behavior, stable edit IDs, source spans, distance moves, semantic validation, encoding-aware writeback, or edit-related C ABI changes.
---

# Komapedit Source-Backed Editing

Use `komapedit-bve-format-compliance` first for every touched BVE statement, list-row, or Scenario field shape. Its dated local official-page cache check and compliance matrix are mandatory for reading, editing, creation, serialization, and writeback; this skill supplies the separate source-lifecycle contract.

Also use `komapedit-resource-list-source-editing` for `Station.Load`, `Structure.Load`, `Signal.Load`, `Sound.Load`, or `Sound3D.Load` import/replacement, list creation, blank-list first rows, and source-backed row insertion. That narrower skill traces the resource-list owners while this skill remains authoritative for the shared edit lifecycle.

## Trace the complete lifecycle

Read the relevant portions of:

- `maploader_parser.cpp` and maploader-owned row/source records;
- `maploader_identity.cpp` and `maploader_snapshot.cpp`;
- `include/maploader_snapshot.h` and `include/maploader.h`;
- `maploader_semantic.cpp` and `maploader_edits.cpp`;
- GUI owners in `edit_ledger.cpp`, `editable_list_drafts.cpp`, `element_inspector_data.cpp`, `element_inspector_render.cpp`, `new_element_wizard.cpp`, `app_dialogs.cpp`, `kme.h`, relevant tables/canvases, `debug_headless.cpp`, `headless_entrypoints.cpp`, and the Debug-only edit driver in `edit_benchmark.cpp`;
- shared edit instrumentation in `include/operation_timing.h`, keeping its GUI and maploader timing domains separate.

For map/list operations, trace parse → source identity → typed snapshot → completed GUI draft → queued typed batch → source patch → full reparse → semantic proof → working-copy publication → explicit Save. Use the separate direct-save path below for Scenario documents.

## Preserve the map/list editing contract

1. Queue completed GUI edits serially in [map_edit_queue.cpp](../../../src/main_window/map_edit_queue.cpp). Prepare the candidate in the worker-owned replay session. Match both document generation and working-copy revision before publishing the candidate, ledger, and view updates together.
2. Keep `sourceHash` as working-copy identity and `expectedSourceHash` as the disk-baseline concurrency guard across repeated Apply/Delete cycles.
3. Keep physical paths, Include stacks, `SourceSpan`, original statements and arguments, evaluated values, distance expressions, global parse order, and stable edit IDs in maploader records. Preserve comments, encoding, BOM, and line endings.
4. Reject writes that cannot be represented in the original encoding.
5. Fully reparse the patched source set and prove target semantics without changing non-target elements or final variable bindings unexpectedly. A valid edit may change the final current `distance`.
6. Keep typed input views call-scoped and snapshot/report ownership within the documented DLL lifetime.

Use the [typed edit API](../../../include/maploader.h) according to its write scope. Dry run validates. Memory Apply reparses the working copy for preview. Direct Apply writes to disk. Commit saves the validated working copy. Reset discards memory overrides when needed.

Undo and Redo replay one transaction at a time. Toolbar Save and Ctrl+Shift+S wait for queued validation, commit, and establish a new baseline. Revert All restores the saved baseline and clears drafts and history. Reload confirms unsaved changes before rereading disk.

## Keep Scenario documents on their separate direct-save path

1. Parse, validate, and write existing Scenario documents through `scenario_route.cpp/.h`, `KvScenarioSnapshot` v2, and call-scoped `KvScenarioEditDocument` v2. Do not put Scenario drafts in the map Apply/Revert ledger.
2. Save Scenario drafts directly through `kv_save_scenario_document()` with the source-byte hash as the external-change guard, full reparse, and transactional preservation of the original encoding, BOM, newline, comments, unknown rows, and duplicate-field behavior.
3. Existing Route fields retain at least one candidate. Vehicle accepts zero or more candidates: an empty value emits a warning while a valid Route continues loading, and its snapshot retains the field-presence bit with zero candidates. The Scenario editor supports first-candidate input/file selection, creation of a missing Vehicle field on Save, and clearing the final Vehicle candidate. Empty UI placeholders remain clean drafts; structural candidate changes run after table rendering. Save preserves a missing Vehicle field when the draft has zero candidates. Missing Route fields remain outside the insertion workflow.
4. New Scenario creation is a whole-file operation: `build_new_scenario_file_content()` emits non-empty official fields in key order, the shared creator uses exclusive UTF-8/CRLF creation, and `kv_load_scenario_snapshot()` reparses the result. The wizard accepts one unweighted Route/Vehicle path; weighted multi-candidate editing remains in the Scenario File tab.

## Merge preview and edit metadata as one contract

When edit mode first displays a preview snapshot and later applies a full edit registry:

1. Describe every source-editable `TableRow` collection once, preferably with a private member-pointer descriptor table.
2. Drive both preview/full row-count compatibility checks and `edit_id`/`EditSourceInfo` copying from that same descriptor. Do not maintain separate hand-written lists that can drift.
3. Preserve any existing post-merge linkage rebuild and edit-ID binding order.
4. Extend the two-stage Debug CLI check to prove each relevant existing row is writable through memory Apply and deferred deletion, and Revert restores the baseline without writing disk. For optional singleton rows, also cover a valid map that omits one or more row kinds.

## Extend a row end to end

1. Add or verify parser-owned row data and `EditSourceRef` metadata.
2. Generate stable identity from physical source ownership and statement semantics.
3. Extend `KvMapSnapshot` only with an explicit ABI version/structure-size decision and update every caller.
4. Hydrate the GUI from typed snapshot data; never reparse raw source in tables or canvases.
5. Add edit-target field construction and method/shape constraints.
6. Add semantic before/after writers and validation fingerprints.
7. Add update/delete/insert patch construction, edited-row reconnection, committed metadata refresh, and reset behavior.
8. Bind the same edit ID into tables and 2D/3D markers during cache/model construction, not through ambiguous per-frame matching.
9. Add contract tests and the relevant Debug CLI check.

## Handle special source shapes

- Plan distance moves as batches grouped by source file, Include context/section, and target distance. Reuse a compatible block or require the existing explicit boundary/expression workflow.
- Preserve untouched raw argument expressions. Rewrite a whole variable-length list only when its count changes.
- Use `repeater_linkage` and `own_track_transition_linkage` for linked rows; do not reconstruct chains independently in one UI path.
- Keep orphan `BeginTransition` rows read-only. Use the explicit Inspector coordinate-offset controls for `Put`/`Put0` and `Begin`/`Begin0`, confirming before nonzero offsets are discarded; keep the documented confirmation paths for short-form `Signal.Put` and permitted Repeater trim conversion.
- Treat inline Station/Structure/Signal/Sound/Sound3D list editing as a shared draft workflow. Use `komapedit-resource-list-source-editing` for loading, replacement, creation, and insertion details. Preserve physical source file, source order, unknown trailing fields, and optional Signal glare-row shape.
- For `KV_EDIT_INSERT`, use structured fields and the same distance/environment/full-reparse validation as updates. Do not accept arbitrary replacement statements.

## Preserve refresh and timing behavior

1. Coalesce preview refreshes by affected row family after a batch. A forced full refresh for a family supersedes its single-edit refreshes, and a full snapshot hydration must not be followed by a redundant partial hydration.
2. Preserve the stable-ID fast paths for a single Structure/Signal placement update and a position-only Repeater update. Escalate to the existing dynamic-content refresh or scheduled full rebuild only when the changed field or operation invalidates that local path.
3. Keep `GuiTiming` and `MapTiming` in separate thread-local domains. Stage durations are inclusive and aggregated by name; they are diagnostics only and must never decide edit success or alter rollback behavior.
4. Use `kme-cli.exe debug edit-bench <map-path>` to verify edit performance, refresh coalescing, rollback restoration, or temporary-copy Save. Inspect its original-source hashes, Revert, and no-change results.

## Validate source safety

Run the affected registered contracts and the corresponding Debug CLI source-anchor or edit command. For Scenario work, use `kme-cli.exe debug load-scenario <scenario-path>` with `--scenario-edit-roundtrip` for temporary-copy Save and reload. For creation, use `kme-cli.exe debug scenario-create <new-scenario-path> --route <existing-map-path>` with a new target below `tests/`. Prefer temporary fixtures for commit tests. If a real route is explicitly used, hash every touched source before and after and restore through a verified, user-authorized path. Confirm map/list Apply leaves disk unchanged, Save survives reload, IDs and non-target snapshot content stay stable, and Scenario Save uses its direct-write boundary.
