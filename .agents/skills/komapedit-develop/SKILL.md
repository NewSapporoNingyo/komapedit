---
name: komapedit-develop
description: Plan and implement komapedit feature or behavior changes. Use for parser behavior, public C ABI changes, typed snapshots, source-backed editing, tables, 2D/3D views, GUI behavior, dependencies, build scripts, packaging, performance, or related tests. Combine with the applicable subsystem skills.
---

# Komapedit Development

## Establish the contract

1. Read `AGENTS.md`, the relevant part of `docs/dev.md`, and `TODO.md` before editing.
2. Treat current source and tests as implementation truth. Treat memories as historical evidence, not current specification.
3. Inspect the working tree and preserve unrelated user changes.
4. Define observable acceptance criteria and resolve unclear requirements or conflicts with current behavior before editing.

## Route the work

- Use `komapedit-bve-format-compliance` whenever work changes or adds BVE map/list/scenario/train reading, parsing, validation, typed representation, editing, creation, serialization, or writeback. This compliance layer is mandatory in addition to every matching skill below.
- Use `komapedit-source-backed-editing` for parser-to-save map/list editing and Scenario direct-save or creation work.
- Use `komapedit-resource-list-source-editing` with both skills above for `Station.Load`, `Structure.Load`, `Signal.Load`, `Sound.Load`, or `Sound3D.Load` import/replacement, list creation, blank-list first rows, and source-backed row insertion.
- Use `komapedit-table-feature-workflow` for typed snapshot rows, Map Info tables, table search, and cross-view navigation.
- Use `komapedit-3d-preview-workflow` for scene/model preview, frame-statistics, or scene-profiling work.
- Use `komapedit-station-edit-workflow` for `Station.List` or `Station.Put` behavior.
- Use `komapedit-ui-persistence` for settings, visibility, docking, and persisted controls.
- Use `komapedit-trilingual-ui-menu-change` for small localized UI/menu changes.
- Use `komapedit-interface-icons` for adding or replacing interface control icons and packaging their DPI assets.
- Use `komapedit-cli-debug-workflow` to select the smallest runtime check that exercises the change.

Read every triggered skill before changing files.

## Maintain DLL and dependency contracts

- Check [maploader](../../../include/maploader.h), [typed snapshots](../../../include/maploader_snapshot.h), and [model loading](../../../include/model_loader.h) for the affected ABI. Keep Assimp types inside `model_loader.dll`.
- Use fixed-width C data with explicit ownership. Catch exceptions at the boundary. Treat typed inputs as call-scoped views, respect handle-owned view lifetimes, and release returned allocations with the matching DLL function.
- For a public ABI change, decide the version and structure sizes, update DLLs, the EXE and all callers together, document invalidation and ownership, and update contract tests. Require exact version matches.
- Text or JSON route transport, fallback models, alternate parsers, and on-disk snapshot caches require a demonstrated need and explicit approval.
- For an approved dependency, document the need, check Windows and toolchain compatibility, integrate with CMake, and verify the packaged runtime. Update the developer guides and applicable license notices. See [build and distribution](../../../docs/dev.md#build-scripts-dependencies-and-distribution).

## Implement the change

1. Trace the owning path from input to output before patching. Respect the existing module boundaries documented in `docs/dev.md`.
2. For canvas work, keep `canvas2D.cpp` as the plan orchestrator around the focused `canvas2d_*` modules, and keep `canvas3D.cpp` as the thin public delegate over `Canvas3D::Impl` and the functional `canvas3d_*` modules. Extend the named owner instead of regrowing either monolith or scattering one responsibility across unrelated modules.
3. Reuse maploader records and shared state machines across GUI views.
4. Extend the shared representation first, then its consumers. Typical flows are:
   - parser → `KvMapSnapshot` → `MapModel` → table/2D/3D consumers;
   - source metadata → edit target → semantic validation → source patch → full reparse → GUI refresh.
5. Preserve the [view and navigation contracts](../../../docs/dev.md#ui-tables-and-rendering). Attach stable edit and navigation IDs during hydration or cache construction. Defer Inspector and delete mutations until table and popup rendering finishes.
6. Update all six UI languages together for visible text. Keep console diagnostics in English by default.
7. Add focused regression coverage when the change has a deterministic contract. Extend an existing CTest or Debug CLI command when it exercises the path.

## Keep large routes responsive

- Reuse reads, decoding, hashes, conversions, geometry, tables, and marker layouts while inputs are unchanged. Give each cache a complete key and an invalidation owner. Fix stale entries at that owner.
- Keep large arrays contiguous, index repeated key and path lookups, and avoid quadratic scans and per-frame I/O.
- Run long parsing and model work off the UI thread or retain the existing progress and diagnostics. Preserve numeric limits, async resource bounds, and error handling for invalid or missing models and textures.

## Validate proportionately

1. Prefer `.\build_dev.bat` for Debug and `.\build_release.bat` for Release. Allow 300 seconds for long builds. See [prerequisites](../../../docs/dev.md#prerequisites) for setup.
2. Run affected CTests and the relevant Debug CLI check. Use a real route when it adds evidence beyond fixtures.
3. Build Release only for release-specific behavior, packaging, runtime DLL layout, optimization-sensitive bugs, or an explicit request.
4. Record compile, CLI, and manual GUI checks performed.
5. Use the existing inclusive edit-timing traces, edit benchmark, and plan/scene stage profiling when they match the claim. The visible scene FPS overlay, headless frame timing, and swap-chain Present rate are different measurements.
6. Compare before and after on the same route, parameters, build type, and load profile. Keep strict budgets fixed and report any misses.

## Finish the change

1. Follow [document ownership](../komapedit-write-docs/SKILL.md#choose-the-document-owner) for affected guides and translations. Record durable, shareable lessons in the relevant [project memory](../../memories/INDEX.md).
2. Run `git diff --check` and review the final diff for unrelated churn, encoding damage, generated files, and accidental ABI changes.
3. Follow the delivery requirements in `AGENTS.md`.
