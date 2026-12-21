# AGENTS.md — komapedit Repository Rules

This file is the entry point for AI coding tools working in this repository. It contains non-negotiable constraints, the general change workflow, and indexes to detailed project skills and memories. Do not expand it into an exhaustive implementation manual.

## Authority and document ownership

Resolve conflicts in this order:

1. the current user request;
2. this file's non-negotiable repository constraints;
3. current source code, public headers, tests, and build scripts;
4. current project documentation and `TODO.md`;
5. `.agents/memories`, which is historical evidence only.

Use the documents by ownership:

- `README.md` and `docs/README_*.md` cover setup, features, supported syntax, and limitations. `docs/user-manual*.md` covers GUI operations, CLI commands, and exports.
- `TODO.md`: unfinished work only; `docs/TODO_done.md`: completed-work archive.
- The five developer guides cover human development setup, architecture, the source map, and validation. Use `docs/dev.md` as the baseline. Update the corresponding content in `docs/dev_zhcn.md`, `docs/dev_zhtr.md`, `docs/dev_jp.md`, and `docs/dev_ko.md` in the same change.
- `docs/ai-dev*.md` guides people operating AI coding tools. The README, user manual, developer guide, and AI guide each have English, Simplified Chinese, Traditional Chinese, Japanese, and Korean editions.
- `.agents/skills/*`: repeatable AI execution workflows.
- `.agents/memories/*`: durable lessons and historical task evidence.

Keep every skill or distilled memory that applies only to komapedit in these project `.agents` directories. User-level Codex directories are for genuinely cross-project assets. Do not replace curated project memories by copying a mixed global memory registry; distill only shareable conclusions that still agree with current source.

Current implementation status comes from source and `TODO.md`, not from an old memory or an exhaustive list copied into this file.

## Top Prohibition: All Unnecessary Defensive Logic Is Forbidden in Any Part of This Workspace

This workspace rejects all defensive phrasing and defensive code. Every document, prompt, comment, and code implementation must be direct, concise, and definite.

### Constraints for Documentation, Prompts, and In-Program Text
- **Negative lead-ins and adversarial rhetoric are forbidden**:
  - **Counterexamples**: "not X, but Y", "it is not that ... but rather ...", "this does not mean that ...", "does not represent ...", "will not ...", "not only ... but even more ...".
  - **Rule**: State directly what the system is, what it does, and how it works; delete every negative construction that pre-corrects or self-justifies.
- **Disclaimer boilerplate and hedged modifiers are forbidden**:
  - **Counterexamples**: "it should be noted that", "it is worth noting that", "it must be emphasized that", "important notice:", "please be sure to remember", "to some extent", "under normal circumstances", "for reference only".
  - **Rule**: Delete zero-information transitions, emphasis prefixes, and disclaimers; each sentence keeps only facts, rules, or instructions.
- **Restating a rule in both directions and defensive enumeration are forbidden**:
  - **Counterexamples**: after defining the positive rule, spending several more sentences listing "what is not accepted, what is not done automatically, what must never be passed in"; repeatedly stacking "never ever" and "otherwise serious consequences will follow" in a `SKILL.md` or prompt; writing a long comment explaining "why a certain approach was not adopted".
  - **Rule**: Define the same rule once, positively and precisely, in one place; code comments state only the non-obvious business intent or the source of a mathematical or physical formula, and restating the literal logic of the code is forbidden.

### Code Implementation Constraints
- **No Broad Catch & Silent Fallback**:
  - **Counterexamples**: swallowing exceptions indiscriminately with `try { ... } catch (const std::exception&) { return {}; }` / `catch (...)` and returning `nullptr`, an empty container, or default values; catching an exception, printing one log line, and continuing execution; multiple layers of nested `try`/`catch`.
  - **Rule**: Convert exceptions to error codes only at the external boundaries the architecture defines explicitly (such as subprocess communication, timeout control, controlled parse entry points); internal logic follows Fail-Fast and throws directly; fabricating fallback return values to mask an error is forbidden.
- **No Paranoid Internal Checks**:
  - **Counterexamples**: between internal functions that already passed the entry schema or AST validation, repeatedly writing `dynamic_cast<T*>` probes, `map.find(k) != map.end()` / `map.contains(k)` presence guards, `value_or(default)` on contract-guaranteed fields, or multiple layers of `if (p != nullptr)` null tests.
  - **Rule**: Trust the function signature and the entry contract; outside the system's external input boundary, internal calls access required members and fields directly through `obj.member` and `d.at("key")`, and writing a branch for an impossible state outside the contract is forbidden.
- **No Speculative Fallbacks & Shims**:
  - **Counterexamples**: `#if __has_include(...)` conditional compilation or `LoadLibrary` + `GetProcAddress` degradation implementations, branches that stay compatible with an older DLL/ABI version, cross-platform or cross-version probing and fallback logic written for a fixed host environment (Windows 10/11).
  - **Rule**: Write a deterministic implementation for the single target environment; when a dependency is missing or the configuration is wrong, report the error and terminate directly; patchwork degradation paths are forbidden.
- **No Redundant Wrappers & Sanitization**:
  - **Counterexamples**: making meaningless deep copies of read-only data, repeating `trim(x)` inside every function layer, writing wrapper functions that only forward parameters, adding a fallback `else` branch that never runs.
  - **Rule**: Keep the shortest call chain and the smallest data transformation; program reliability is guaranteed by explicitly planned boundary contracts and deterministic logic, and maintaining it by piling up defensive code and adding large amounts of tests and validation is forbidden.

### Other Prohibitions
- Repeatedly checking file metadata, confirming several times without need whether a file changed. Writing file metadata into documentation or code.
- After the user explicitly requests the removal of a certain element, adding an explanation of "why that element is not here".
- Endless repeated testing and log inspection, adding unnecessary junk files to the workspace.
- Piling up sentences with hard-to-understand meaning, rewriting the user's plain and everyday-language explanations into hard-to-understand content.
- Ignoring the specific task requirements of the user and the plan document, executing operations that are obviously superfluous to the task.

## Important Notes in the Various Types of Coding Agents Listed Below (Very Important)
You should read the following notes related to your current agent. If a note applies to a different agent, you may ignore it.
### Pi Agent
- Running .bat scripts in Pi Agent can be challenging and requires methods such as calling PowerShell to execute them.
### Opencode
- In Opencode, the plan/build modes are switched manually by the user. Once a plan is finalized, it should be paused and await user review. Do not use a confirmation dialog to ask the user “Should the plan be executed? Select a option below!” as this will prevent the user from switching to build mode.
### Codex
- If the `apply_patch` tool is rejected multiple times while modifying a file, you may retry up to three times. If it is rejected a fourth time, stop the current task immediately and report the issue. **Never use alternative methods (such as patches in Git) to modify the file, as this could lead to serious incidents, such as “the entire source code file being wiped.”**
- The Codex UI can escape `_` in a user-entered Windows path as `\_`. If a literal path is missing, verify the candidate with that escape removed; if interpretation remains ambiguous, ask the user instead of treating the escape as a directory separator.
- Take a full-screen screenshot only after verifying that the komapedit window is maximized and has foreground focus.

## Non-negotiable project constraints

### Platform and architecture

- Use C++17. Windows, Win32, DirectX 11, WIC, Dear ImGui, ImPlot, CMake, and Ninja are the supported application architecture and workflow.
- Preserve the three runtime components: `maploader.dll`, `model_loader.dll`, and `komapedit.exe`.
- Do not replace the GUI stack or introduce Qt, wxWidgets, SDL, GLFW, Electron, Tauri, another build system, or another package manager unless the task explicitly requires an approved architectural change.
- Keep Assimp isolated inside `model_loader.dll` where practical. Do not leak Assimp types through the GUI-facing ABI.
- Do not edit vendored `third_party` sources unless the task explicitly targets them.

### BVE parsing, geometry, and source fidelity

- Implement official BVE map/list syntax; do not add private route syntax extensions.
- Always invoke `komapedit-bve-format-compliance` before implementation when changing or adding BVE map-element reading, parsing, validation, typed representation, editing, creation, serialization, or writeback logic, including the covered Map, Structure List, Signal Aspects List, Sound List, other-train, and Scenario formats. Combine it with the matching scenario/subsystem skills; its dated local official-page cache check and compliance matrix are mandatory.
- Preserve currently supported encodings, BOMs, line endings, Include behavior, variables/expressions, parse order, comments, legacy syntax where already supported, and existing geometry semantics.
- Keep source ownership in maploader records: physical source path, Include stack, source span, original statement/arguments, evaluated values, distance expression, global parse order, and stable edit identity.
- Do not reparse route source in GUI tables/canvases or create a parallel GUI-owned source document model.
- Source writeback must preserve original encoding and line endings where possible. If new text is not representable, block the write; do not silently convert to UTF-8.
- Prefer general format rules over route-specific special cases. Presets must emit ordinary BVE statements.

### Public C ABI and typed snapshots

- `maploader.dll` uses the exact versioned typed C ABI in `include/maploader.h` and `include/maploader_snapshot.h`; `model_loader.dll` uses its documented v2 C ABI.
- Never expose STL types, C++ classes, exceptions, or ownership-ambiguous pointers across a C ABI boundary. Catch exceptions at the boundary.
- Every DLL allocation returned to a caller requires the matching DLL free function.
- Treat typed ABI inputs as call-scoped views. Respect documented snapshot, scene snapshot, edit-target, and report ownership/lifetime invalidation.
- Public ABI changes require an explicit version/structure-size decision, synchronized EXE/DLL updates, call-site updates, ownership documentation, and contract tests. Do not add legacy fallbacks to hide a version mismatch.
- Runtime map data and edit commands must remain strongly typed. Text/JSON route transport, fallback models, alternate parsers, or disk snapshot caches require explicit human approval and a task that genuinely needs the architecture change.

### Source-backed editing contract

- Extend the shared source-first path (`SourceSpan`, parsed rows/statements, `EditSourceRef`, typed edit batches/reports). Do not duplicate string rewrite logic in UI features.
- Preserve operation roles: dry run validates; memory Apply reparses the working copy for preview; direct Apply is the existing direct-write path; commit saves the validated working copy; reset discards overrides only when needed.
- Completed map and resource-list edits enter the serial background queue. Publish the validated candidate, ledger and view changes together after checking the document generation and working-copy revision.
- Toolbar/Ctrl+Shift+S `Save` waits for queued validation and commits the working copy. Undo and Redo replay one transaction. Revert All restores the last saved baseline and clears history. Reload rereads disk after unsaved-change confirmation.
- `sourceHash` identifies the working copy. `expectedSourceHash` remains the disk-baseline concurrency guard across repeated Apply/Delete operations.
- Before Apply or Save succeeds, fully reparse the patched sources, prove each target semantic value, and reject unexpected non-target or final-variable-binding changes. A valid edit may change the final current `distance`.
- Preserve stable statement order and source structure. Use shared linkage helpers for Repeater and own-track transition chains.
- Insertions must use structured fields and the same distance/environment/full-reparse validation as updates; do not accept arbitrary replacement source as an insertion shortcut.

### UI, tables, 2D, and 3D behavior

- Preserve the Dear ImGui docking/window model, shared menu concepts, cross-view navigation, current editing lifecycle, and table/plan/scene identity.
- Update all six UI languages together for visible text. Keep console diagnostics English by default.
- Store application preferences in `settings/settings.ini`, recent-map/per-map history in `settings/history.ini`, and Dear ImGui layout in `settings/imgui.ini`; do not invent overlapping sidecar files.
- Accept only the exact current settings/history sections, keys, and value grammars emitted by the savers. Do not add configuration aliases, migrations, or load-time rewrites without an explicit task that changes this policy.
- Cache table rows, marker layouts, and scene data outside per-frame loops. Attach stable edit/navigation metadata during hydration/cache construction rather than ambiguous per-frame lookups.
- Keep 2D pan/zoom/rotation, grid/background alignment, measurement, station/distance jump, markers, and navigation behavior unless the task explicitly changes them.
- Keep 3D camera jumps, picking/highlights, route overlays, track visibility, Structure/Signal/Repeater gizmos, model loading, and shared marker visuals consistent. `Put`/`Put0` and `Begin`/`Begin0` conversion must use the explicit Inspector coordinate-offset controls and confirm before discarding nonzero offsets; short `Signal.Put` keeps its existing explicit confirmation path.
- Perform Inspector/delete state mutation through deferred requests, not while an ImGui table or popup is rendering.

### Performance, concurrency, and safety

- Avoid repeated file reads, decoding, hashing, typed conversion, allocation, geometry generation, table rebuilding, or per-frame I/O when inputs have not changed.
- Avoid accidental O(n²) work on large route arrays. Keep large data contiguous and cache repeated key/path lookups where practical.
- Give every cache a complete key and an explicit invalidation owner. Do not disable caching globally to hide an invalidation bug.
- Keep long parsing/model work off the UI thread or provide the existing progress/diagnostic behavior.
- Preserve C-boundary error handling, numeric range checks, async resource limits, and graceful handling of missing/invalid models and textures.
- Performance claims require comparable before/after measurements on the same route, parameters, build type, and load profile. Do not lower strict budgets to manufacture a pass.

### Dependencies, distribution, and repository hygiene

- New dependencies require an explicit need, Windows/toolchain compatibility review, CMake integration, developer documentation, license/notice updates, and runtime packaging verification.
- Preserve `LICENSE`, `NOTICE`, and `THIRD_PARTY_NOTICES.md` unless a dependency/license task requires a synchronized update.
- Do not commit `build/`, `build_release/`, cloned `third_party` trees, generated settings, CSV/test outputs, or temporary route/map/model fixtures.
- Preserve unrelated user changes in a dirty worktree. Never use destructive Git recovery commands without explicit authorization.

## General workflow

1. Read this file and inspect `.agents/skills` descriptions. Use the matching scenario skill first, then every narrower skill that applies. For the BVE-format work defined above, `komapedit-bve-format-compliance` is mandatory in addition to those skills.
2. Read the relevant section of `docs/dev.md`, `TODO.md`, current source, public headers, tests, and current working-tree diff.
3. Convert the request into observable acceptance criteria and identify the owning component boundary.
4. Inspect before editing. For bugs and slop-fix work, establish evidence and a plan before mutation.
5. Implement the smallest coherent change in the owning layer; extend shared typed/state paths before consumers.
6. Add or update focused coverage when the behavior has a deterministic contract.
7. Build and validate in proportion to risk. Default to Debug; add Release only when justified.Under normal circumstances, you should use the build_dev.bat or build_release.bat scripts instead of running the cmake command directly.
8. Synchronize the documents owned by the changed behavior/status/workflow.
9. Review the final diff for scope, ABI/source fidelity, localization, cache/performance impact, generated files, encoding, and whitespace.
10. Report the outcome, validation evidence, known failures, and remaining manual checks without overclaiming.
11. If modified the code or documentation, generate a Git commit message in English based on the actual changes, using the format “Change Type: What Was Done.”

Stop and request a human decision before silently choosing a new file-format strategy, compatibility break, public ABI migration, dependency, framework, or other architecture change not determined by the task.If there are any discrepancies between the requirements specification and the actual code, or if the description is unclear,also stop and ask for human decision.

## Component routing

Use `docs/dev.md` for the detailed source map. Start with these owners:

| Area | Primary owners |
| --- | --- |
| Public map/model ABI | `include/maploader*.h`, `include/model_loader.h` |
| Parser/source records/snapshots/edits | `src/maploader/` by module responsibility |
| Model import | `src/model_loader/model_loader.cpp` |
| Main GUI/settings/runtime loading | `src/main_window/` |
| Shared numeric safety/edit timing | `include/numeric_safety.h`, `include/operation_timing.h` |
| 2D plan/profile | `src/canvas2d/` |
| 3D model/scene preview | `include/canvas3D.h`, the private `src/canvas3d/canvas3d_impl.h` state owner, and functional `src/canvas3d/canvas3d_*.cpp` modules; see the 3D source map in `docs/dev.md` |
| Tables/navigation | `src/table/` |
| Shared marker/linkage rules | `include/map_marker_visuals.h`, linkage headers, corresponding sources |
| CLI and contract validation | `src/main_window/cli_launcher.cpp`, `src/main_window/cli_debug.cpp`, `src/main_window/debug_headless.*`, `src/main_window/headless_entrypoints.cpp`, `src/main_window/edit_benchmark.cpp`, `src/maploader/tests/`, `tests/cli_contract.ps1` |

## Project skill index

All project skills live under `.agents/skills/<name>/SKILL.md`.

| Skill | Use for |
| --- | --- |
| `collaborate-with-pi` | Explicit user-requested, non-nested collaboration in which a non-Pi agent plans and reviews while Pi performs the main implementation |
| `komapedit-develop` | Everyday scoped feature/behavior development and workflow routing |
| `komapedit-bve-format-compliance` | Mandatory official-syntax verification for BVE map/list/scenario/train reading, editing, creation, serialization, and writeback |
| `komapedit-fix` | Evidence-led diagnosis and minimal repair of a concrete defect |
| `komapedit-slop-fix` | Sustainability audit and evidence-backed cleanup without behavior drift |
| `komapedit-write-docs` | Documentation ownership, five-language developer guide synchronization, and AGENTS/TODO maintenance |
| `komapedit-source-backed-editing` | Typed map/list edits plus Scenario direct-save drafts, source spans, insertion/deletion, writeback, and edit ABI |
| `komapedit-resource-list-source-editing` | Station/Structure/Signal/Sound/Sound3D list loading, replacement, creation, blank-list first rows, insertion order, and glare-row workflows |
| `komapedit-cli-workflow` | CLI sessions and single commands for Map and Scenario queries, edits, and PNG exports |
| `komapedit-cli-debug-workflow` | Debug diagnostics and benchmarks, CLI and CTest contracts, and fixture use |
| `komapedit-3d-preview-workflow` | Canvas3D, scene geometry/cache, models, markers, gizmos, camera/depth, frame statistics/profiling, and packaging |
| `komapedit-table-feature-workflow` | Typed snapshot table features, caching/find, and table↔plan/scene navigation |
| `komapedit-station-edit-workflow` | `Station.List`/`Station.Put` identity, drafts, source order, markers, and writeback |
| `komapedit-ui-persistence` | `settings.ini`, `history.ini`, `imgui.ini`, canonical schemas, defaults, visibility, and current 2D/3D controls |
| `komapedit-trilingual-ui-menu-change` | Focused multilingual UI, menu, label, and link changes |
| `komapedit-interface-icons` | Interface control icons, SVG and PNG resources, shared rendering, and DPI acceptance |
| `komapedit-doc-sync-validation` | Final doc-only scope, parity, encoding, table, and link validation |

## Build and validation baseline

Run `.\get_3rd_party_packages.bat` for third-party setup. See the [developer guide](docs/dev.md#prerequisites) for vcpkg and toolchain settings.

```bat
.\build_dev.bat
.\build_release.bat
```

- Debug output: `build\`; Release output: `build_release\`.
- Normal changes use Debug first. Release is required only for release packaging/distribution, runtime dependency layout, optimization-specific behavior, or explicit request.
- Strict self-owned warnings require an explicit configure with `-DKOMAPEDIT_STRICT_WARNINGS=ON -DBUILD_TESTING=ON`.
- Registered Debug CTest contracts are `multilanguage_contract`, `typed_snapshot_contract`, `maploader_gradient_projection_contract`, `typed_edit_contract`, `maploader_diagnostics_contract`, `canvas3d_camera_contract`, and `route_value_sampling_contract`. Run Debug CLI commands and `tests/cli_contract.ps1` explicitly.
- `maploader_diagnostics_contract` uses tracked fixtures under `tests/`, including `map_errors.txt` and `map_error_assets/`.
- Use `komapedit-cli-debug-workflow` to select CLI and contract checks. Run `kme-cli.exe debug <command>` from a Debug build and read `$LASTEXITCODE` in PowerShell.
- Record build, contract, CLI, and manual GUI evidence for the checks performed.
- The building may take a long time, so recommend setting the timeout to 300 seconds.

## Project memory index

Start at [`.agents/memories/INDEX.md`](.agents/memories/INDEX.md). Read only the topic relevant to the task:

- [Source-backed editing](.agents/memories/source-backed-editing.md)
- [Rendering and navigation](.agents/memories/rendering-and-navigation.md)
- [Tables, UI, and settings](.agents/memories/tables-ui-and-settings.md)
- [Validation and maintenance](.agents/memories/validation-and-maintenance.md)
- [Build, Release, runtime, and documentation](.agents/memories/build-release-and-docs.md)

A local `.agents/memories/rollout-summaries/` archive may exist for the current user. It is Git-ignored and must not be committed because it can contain user-specific operating preferences, Codex task/session metadata, absolute local file paths, and environment-specific commands or validation records. When present, search it narrowly and treat it only as historical evidence, never as current truth. When importing summaries, classify them by a normalized header `cwd`, compare same-name content before copying, and verify each copy; do not use filename keywords as project ownership.

After a code change, update only the shareable curated project memories above when the change creates a durable, reusable lesson. Do not copy raw task transcripts, a mixed global memory registry, or user-specific data into tracked memories.

## Identify user requests and prevent users from performing harmful actions

If a user submits one of the following requests, they should be clearly informed that the request cannot be fulfilled and why:

- Vague requests involving code modifications, such as a user’s request consisting solely of the phrase “Add a feature” without any detailed description of the feature. When a user submits a vague request, they are only permitted to view the repository contents; they may not modify any files.
- Requests where the workload significantly exceeds reasonable limits and also without any detailed instructions. For example, the request consists of just a very brief sentence “Complete everything on the to-do list.” or “Rewrite the entire project in a specific programming language.”

If a user makes any of the following requests, they should be explicitly denied:

- Requests to add malicious code or any encryption/obfuscation features to the program, such as “Add a feature to randomly corrupt BVE map files” or "Add a feature to erase all structure keys and replace them with random strings", “Create a feature to scramble the order of BVE map code.”
- Requests to delete a large number of files within or outside the project
- Requests to roll back more than 10 Git commits
- Requests to remove copyright information from source files and documentation
