# Completed Development Items / 已完成开发事项

This file archives completed items moved from [`TODO.md`](../TODO.md). Keep new and rescheduled work in `TODO.md`, and move an item here only after it is completed.

本文档归档从 [`TODO.md`](../TODO.md) 移出的已完成事项。新增或重新安排的工作应保留在 `TODO.md` 中，事项完成后再移至此处。

## English

### Source Fidelity and Maintenance

- [x] Split Canvas3D into independently compiled functional modules while retaining the public API and single private Impl state owner; move the embedded Debug render contract into a `.cpp` and keep loader contracts in their own translation unit.
- [x] Include existing `Legacy.Fog` rows in non-target semantic validation, retain the Include-subtree exemption, and locate Track arguments after the actual quoted/expression key boundary.
- [x] Preserve Signal List indentation, trailing comments, and main/glare adjacency on append; replay pending inserts from the final typed row shape, including trailing empty fields and independently sized main/glare rows, across Apply, glare removal/re-addition, Revert, and Save/reload.
- [x] Count Station arrival/departure sounds in ordinary unused-Sound searches, including active and pending list drafts; reject conflicting CSV output filenames before writing and report output failures; retain failed layout-save requests and retry independently of settings saves.
- [x] Terminate Repeater index iteration safely at the signed maximum, reserve other-track snapshot events once, share filtered 2D curve events, rotate copied train paths in place, bound ordered 3D chunk candidates with binary search, and share Signal/Beacon cache-row construction.
- [x] Add deterministic regressions for these contracts, correct UTF-16 newline assertions, and share nonempty 0/1/2-argument Interpolate fixtures while validating empty real-route marker sets without requiring optional syntax. Steady-frame performance remains a separate gate.

### Map Loading and Parsing

- [x] Optimize map-statement movement and insertion with shared initial/gap/terminal/physical-EOF boundary planning; support zero/single-anchor continuous edits and increasing/decreasing final-section extension while preferring existing unique insertion positions. Preserve source text, Include contexts, stable identities and Apply/Save roles; recover compatible argument environments through safe boundaries, support boundary-then-expression input, and stop mixed hard failures or repeated failed choices. Debug build, all seven CTests, explicit boundary/sparse headless maps and Computer Use lifecycle/recovery checks passed on 2026-10-04; fix the Text Preview wake-up discovered during GUI validation.
- [x] Load `BveTs Map 2.0+` map files.
- [x] Handle UTF-8, UTF-8 with BOM, UTF-16LE, UTF-16BE, CP932/Shift_JIS, and related text encodings.
- [x] Support `Include` references to other map files.
- [x] Support `$variable = expression;`, the predefined `distance` variable, and basic math functions.
- [x] Keep `distance` local to each Map file across Includes, following Moboso's parser behavior while retaining shared ordinary variables. Synthetic variable-based Structure fixtures reproduce and fix the chained-Include mileage offset; the original reported map was unavailable for direct verification.
- [x] Support `#` and `//` comments.
- [x] Load maps asynchronously and show logs, warnings, and errors in the console window.
- [x] Expose source anchors and stable edit metadata for editable map/list statements through the versioned typed map snapshot.
- [x] Apply supported updates/deletions to an in-memory working copy and save them to source map/include/list files, preserving include structure, distance semantics, original encodings, and line endings where possible.
- [x] Block writeback when an edited value cannot be represented in the source encoding; there is currently no Save-as-UTF-8 fallback.
- [x] Reject ambiguous maps with multiple same-kind unkeyed resource-list `Load` statements or multiple case-insensitively matching `Train[].Enable` declarations.
- [x] Warn when `Sound.Load` is not logically earlier than `Station.Load` while any Station List row uses a non-empty `arrivalSoundKey` or `depertureSoundKey`: the `[WARN]` carries the source location and states the rule, same-file statements order by source line/column with parse order as tie-breaker, statements in different Map files order by Include depth (closest to the entry file first) with global parse order only as an equal-depth tie-breaker, and the warning never blocks loading; wrong-order maps still return a handle and a typed snapshot.
- [x] Insert supported map placement and event/effect statements through the New Map Element wizard; resource/list definition rows remain inline-table-only.
- [x] Insert `Repeater.Begin`/`Begin0`, `Repeater.End`, or an atomic Begin+End pair through the New Map Element wizard; preserve half-open same-name interval protection, confirmed Begin-only change points, and isolated End statements while blocking extra End statements inside explicitly closed intervals.
- [x] Add an Apply and Edit button to the New Map Element wizard that applies, closes the wizard, and opens `Properties/Edit` on the primary created statement; the button is disabled in wizards opened from a Repeater `Properties/Edit` window.
- [x] Open a map directly from a BVE Scenario file: the open dialog accepts `BveTs Scenario 2.00` files, resolves the official `Route` entry (single path or weighted candidates) relative to the scenario directory with declared-encoding decoding, loads the referenced map through the normal pipeline, and shows a fixed-width selection dialog when multiple candidates exist.
- [x] Add a read-only `Map Info List -> Other -> Scenario File` tab for every Scenario document, showing all eight official fields and source-relative Route/Vehicle paths with weights; direct map opens disable it, while a missing/invalid Route target or a cancelled candidate choice retains the standalone Scenario preview.
- [x] Load valid Route maps from Scenarios with a missing Vehicle entry or a Vehicle path whose target is absent; Vehicle data stays preview-only. A missing Route, an absent Route target, or a target with an invalid Map header retains the Scenario preview and emits an English diagnostic. Empty Route values, empty terms inside candidate lists, and non-positive weights fail deterministically.
- [x] Edit Scenario fields and Route/Vehicle candidate paths/weights in Edit mode. Scenario drafts use direct Save with source-hash concurrency checks, minimal last-effective-field patches when candidate counts match, official-syntax rewrites when counts change, missing scalar/Vehicle insertion, full reparsing, and original encoding/BOM/newline preservation. Route path changes remain warned until Scenario reload. Path context menus add, delete, and reorder candidates; Route retains at least one candidate, and Vehicle can be cleared. New candidates start with an empty path and implicit weight `1`.
- [x] Treat an entirely empty Scenario Vehicle value as a warning and continue loading a valid Route map. Snapshots preserve the Vehicle presence bit with zero candidates, including whitespace-only and comment-only values.
- [x] Enable first-path input and file selection for missing or empty Vehicle fields. Save creates a missing Vehicle from nonempty candidates and accepts clearing the final Vehicle candidate; empty placeholders keep drafts clean, and candidate-container changes run after table rendering.
- [x] When automatic map-statement placement actually requires manual input, write one English warning to the App Console with the stable reason code and available source, target-distance, section, direction, variable, Include-stack, and affected-edit context. Cached-choice reuse remains silent; typed contracts and the memory-only headless contract cover automatic placement, manual recovery, hard rejection, all 14 word-separated reason descriptions, the unknown-code fallback, no-warning controls, and byte-identical fixture sources.

### Own-Track and Other-Track Geometry

- [x] Parse and calculate own-track curves.
- [x] Parse and calculate own-track gradients, including their horizontal projection in plan geometry.
- [x] Support legacy syntax.
- [x] Parse the supported legacy own-track statements `Legacy.Turn`, `Legacy.Curve`, and `Legacy.Pitch`.
- [x] Parse and calculate parts of other-track position data, lateral/vertical interpolation, gauge, center offset, and cant.
- [x] Parse other-track `Track.Position`, `Track.X/Y.Interpolate`, `Track.Gauge`, and `Track.Cant.*` statements.
- [x] Support control-point range and interval settings, with geometry regeneration.
- [x] Load and display speed-limit sections.
- [x] Edit or delete existing own-track curve change points, including paired `Curve.BeginTransition` statements where applicable; the New Map Element wizard inserts current `Curve.Begin(radius)`, paired `Curve.BeginTransition()` + `Curve.Begin(radius, cant)`, `Curve.Change(radius)`, and `Curve.End()` forms, while legacy aliases remain creation-disabled; later Interpolate creation is archived separately below.
- [x] Edit or delete existing own-track gradient change points, including paired `Gradient.BeginTransition` statements where applicable; the New Map Element wizard inserts `Gradient.Begin(gradient)` and `Gradient.End()`, optionally atomically preceded by `Gradient.BeginTransition()`, while `Gradient.BeginConst` and `Interpolate` remain creation-disabled.
- [x] Allow the New Map Element wizard to set separate transition-start and consuming-statement distances for atomic own-track Curve/Gradient transition pairs while preserving BVE source order and full-reparse linkage validation.
- [x] Display, edit, delete, and create `Curve.SetGauge`, `Curve.SetCenter`, and `Curve.SetFunction` through the existing typed Curve path. Preserve legacy `Curve.Gauge` on edit, restrict own-track SetFunction to `0`/`1`, and expose independent `CG`/`CC`/`CF` plan/scene markers without adding Map Info tables.
- [x] Edit or delete every official 0/1/2-argument `Curve.Interpolate` statement through the existing typed Curve path while preserving its method, argument count, expressions, comments, encoding, and line endings. Its source-associated 2D endpoint and 3D board expose the shared Properties/Edit and Delete actions.

- [x] Create official 0/1/2-argument `Curve.Interpolate` statements through the independent Track Geometry wizard template, reusing optional-argument dependencies, typed insertion, source preservation, and the shared edit/delete/Apply/Revert/Save lifecycle.
- [x] Edit or delete supported existing other-track change statements from their edit-mode 2D/3D markers. The Inspector edits mileage and the existing arguments.
- [x] Rename an other-track `trackKey` from the Other Tracks table across every same-key `Track[...]` statement in the root map and Includes, with whole-map duplicate protection and no cascading changes to dependent map elements; the change-point Inspector field remains read-only.
- [x] [S14](devplan.md#s14) Add other-track change-point dragging to the 2D plan and profile and the 3D translation gizmo. The views share the edit ID and draft geometry, and each completed gesture submits one background edit. Verified dragging in all three views, undo and redo, and saving and reopening GSR 121M.

### 2D Plan View and Charts

- [x] [S3](devplan.md#s3) completed toolbar icon verification, 3D move/rotate input verification, and 2D own-track alignment editing. Drag curve, transition, and gradient endpoints, scroll to change explicit radii, and apply drafts through the shared edit ledger. The 2D performance benchmark and a real-route Save/reload passed.
- [x] Split the 2D canvas internals into dedicated `.h/.cpp` modules for view state, marker caches, hit testing/context menus, background images, and drawing primitives while preserving the existing cache ownership, interaction thresholds, and draw order.
- [x] Display the own-track plan view.
- [x] Display enabled other tracks, with configurable visible range and color.
- [x] Display station positions, names, and mileage.
- [x] Display speed-limit markers.
- [x] Display curve-radius sections and transition-curve sections.
- [x] Display every official `Curve.Interpolate` endpoint on the 2D plan using the speed-limit line-marker shape in curve-radius green, with the evaluated signed radius to its right; omitted radius arguments retain their inherited values.
- [x] Display the profile/elevation chart.
- [x] Display the curve-radius chart.
- [x] Support panning, mouse-wheel zooming, rotation, and double-click fit-to-view in the plan view.
- [x] Support fixed grid, movable grid, and no-grid modes.
- [x] Support measurement mode, showing mileage, elevation, gradient, curve radius, and speed limit.
- [x] Support jumping to stations and numeric map distances.
- [x] Import a background image and adjust its position, size, rotation, and brightness.
- [x] Align a background image using two station positions.
- [x] [S7](devplan.md#s7) Add a floating background adjustment panel with direct move, image-axis resize, and center rotation handles. Save each completed drag to map history and share its preview with the numeric fields. Debug contracts covered rotated coordinates, Shift scaling, Escape cancellation, and texture reuse. Full-screen acceptance covered numeric and brightness adjustments, two-point alignment, and reopening the selected map.
- [x] Structure and repeater placement markers on the plan view.
- [x] Display signal position markers on the plan view.
- [x] Display `Section.Begin`/`Section.BeginNew` markers with their signal-index parameter labels on the plan view.
- [x] Display beacon position markers on the plan view.
- [x] Display PreTrain pass-point markers on the plan view.
- [x] Display other-train paths and stop-point markers on the plan view.
- [x] Display track-irregularity and adhesion change-point markers on the plan view.
- [x] Display map sound, fixed sound source, rolling-noise, flange-noise, and joint-noise markers on the plan view.
- [x] Display background change-point markers on the plan view.
- [x] Display cab-illuminance change-point markers on the plan view.
- [x] Display fog-effect change-point markers on the plan view.
- [x] Display draw-distance change-point markers on the plan view.
- [x] Open Properties/Edit or delete paired curve/gradient change points from the plan, profile, curve-radius, and 3D scene markers.

### Map Data Tables

- [x] Split the former monolithic data-table implementation into independently compiled cache, find, editable resource-list, route, effect, Scenario, benchmark, shared-internal, and navigation modules while preserving the single `TableUiCache` publication path, editing lifecycle, column/ImGui identity, and cross-view behavior; add a read-only Debug real-map cache/render benchmark with stable cache and physical-source fingerprints.
- [x] Load the station list specified by `Station.Load`.
- [x] Display `Station.Put` position rows separately from `Station.Load` definition rows.
- [x] Display the other-track list, with controls for visibility, range, and color.
- [x] Display other-train definitions and stop-point lists, including each group's unique read-only `Train.Enable` time, with plan-path visibility and stop-point location.
- [x] Display map Structure placement tables for `Structure.Put`, `Structure.Put0`, and `Structure.PutBetween`.
- [x] Load and display Structure model lists referenced by `Structure.Load` (`.txt` or `.csv`).
- [x] Display linked `Repeater.Begin`, `Repeater.Begin0`, and `Repeater.End` segments, with Begin/End/change boundaries merged for readability.
- [x] Display dynamic-column `Section.Begin`/`BeginNew` and `Section.SetSpeedLimit`/`Signal.SpeedLimit` tables with explicit `null` arguments and source files; edit or delete existing rows through the source-backed inspector, including add/remove of the variable-length parameters.
- [x] Display a read-only variable-assignment list grouped by case-insensitive name, preserving parse order, original expressions, and source files.
- [x] Show evaluated `Station.Load`, `Structure.Load`, `Signal.Load`, `Sound.Load`, and `Sound3D.Load` arguments with their raw expressions and resolved paths above the corresponding list tables.
- [x] Provide shared find and unused-entry search panels for Structure models, signal aspects, and sound lists.
- [x] Edit, clear, reorder, or delete existing Structure model-list keys and file paths through the source-backed inline table editor; selecting a file writes a relative path where possible.
- [x] Edit or delete existing `Station.Put` rows, including distance, `stationKey`, door side, and stop margins.
- [x] Validate `Station.Put` stop tolerances: loading warns with a source location when `margin1` is not negative or `margin2` is not positive; source-backed edits and creation block zero and wrong-sign values.
- [x] Edit, clear, reorder, or delete station-definition rows loaded through `Station.Load`.
- [x] Display `Signal Aspect List`, `Map Signal List`, and `Beacon List`.
- [x] Display `Speed Limit Point List`, `Track Irregularity List`, `Adhesion Change Point List`, rolling-noise, flange-noise, and joint-noise tables.
- [x] Display `Background Change Point List`, `Cab Illuminance Change Point List`, `Fog Change Point List`, and `Draw Distance Change Point List`.
- [x] Edit, clear, reorder, or delete `Signal.Load` aspect definitions and their optional glare rows through the source-backed inline table editor.
- [x] Add three Signal Aspects List row actions (append an empty rightmost cell, remove the rightmost cell, and trim trailing empty cells) and four global actions (align widths, append one cell per row, remove one cell per row, and trim trailing empty cells). Ordinary main/glare rows retain independent actual CSV widths, including empty fields; only alignment makes widths uniform. Invalid cells have a diagonal line and cannot be edited. Display at most 509 structure-key columns with an overflow warning while retaining hidden fields, confirm removal of nonempty cells, and retain at least one structure-key cell per row, including all-empty rows. The documented width-editing restriction for historical multiple-glare blocks remains in effect.
- [x] Validate Signal column changes through typed full-reparse Apply/Save/Revert, repeated pending-insert Apply, moved blocks, deleted drafts, stale-confirmation rejection, unchanged-source guards, and UTF-8/Shift-JIS Save/reload fixtures. Debug build, all seven CTests, ordered real-route runs of `signal-aspect-columns`, and full-screen GUI automation passed, including trilingual controls, narrow-panel wrapping, overflow/confirmation, all-empty rows, unapplied-draft Save blocking, and read-only action disabling. Real route sources remained unchanged.
- [x] Edit or delete existing `Beacon.Put` rows through the source-backed property inspector.
- [x] Provide a source-backed `Properties/Edit` inspector for supported Structure/Signal/Station/Repeater placements and Section, speed-limit, irregularity, beacon, sound/noise, background, adhesion, cab-illuminance, fog, and draw-distance rows; expose it from applicable tables and 2D/3D markers, with live X/Y/Z gizmos for editable Structure, Signal, and Repeater Begin placements.
- [x] Open Properties/Edit for Structure and Signal placements from their 2D plan markers.

### 3D Canvas

- [x] Apply explicit Repeater End gizmo edits to the end mileage and keep the Begin mileage and Z offset.
- [x] Refresh Repeater instance placement when the Begin mileage changes. Rebuild segment links from validated rows for the scene, plan, and table.
- [x] Apply Z offset edits to single structures and Repeaters after either answer to the mileage prompt. **Yes** transfers the whole-meter portion to the mileage. **No** keeps the mileage and the full offset.
- [x] Open arbitrary model files directly in the 3D-Model Preview window without a Structure List entry: add an `Open File` button next to `Structure List`, reuse the localized Structure List model-file picker and existing single-model preview loading, derive the dialog's initial directory from the current preview file or the current map entry file, and keep existing reload/clear/background behavior for the opened model. Debug build and all seven CTests passed, including the five-language translation contract. GUI operation and visual confirmation remain manual checks.

- [x] Align Repeater placement with the BVE 5.8 analysis: retain each Begin's `begin + k * interval` grid and `k % N` model cycle, follow global parse order at shared distances, preserve typed structure-list slots including unresolved models, and keep zero-length segments editable without drawing instances. Prevent duplicate submissions at preview chunk boundaries and reject edits that unexpectedly change non-target segment boundaries. Debug build, all seven CTests, scene-loader contracts, Scenario loading, real-route 2D/3D benchmarks, Repeater memory edits, and five scene-enabled edit/Save/reload benchmark rounds passed. Real sources remained unchanged; no automatic clicks or manual visual checks were performed.

- [x] Apply `Legacy.Fog` linear fog through the existing scene fog toggle and shader, sharing mileage keyframes with exponential fog, including 25-meter Legacy transitions, same-mileage order, and hard mode switches.

- [x] Stabilize the visible 3D scene FPS after idle by publishing scene-render-call cadence over completed 0.2-second active windows, discarding partial windows after gaps longer than 0.1 seconds while preserving the last published value; retain refresh-rate-independent behavior and keep Present/headless metrics separate.
- [x] Restore the sustained scene CPU-frame budget to 16.67 ms through indexed placement-track lookup and bounded, double-precision Repeater transform reuse. On 2026-09-13, the same real-route Debug workload (unit distance 25, 300 frames, back/forward 100/1200 m, RTX 3060) improved from p95 22.782/28.616/26.453 ms to 1.721/1.619/1.641 ms with profiling disabled; all three runs passed with 531 loaded models and 2,613 drawn instances. Moving-camera runs passed at 2.778/3.211/2.714 ms. Draw distance, model count, precision, and Begin-relative placement semantics were preserved; no disk cache or renderer replacement was introduced.
- [x] Add optional CPU/GPU frame diagnostics, deterministic camera motion, workload fingerprints, and cached/reference rendering checks. All seven CTests, scene-loader/cache contracts, camera transfer, and Fog checks passed. Twelve rendering cases per real-route run matched instance fingerprints, pixels and picking, including three actual pick hits and enabled track overlays; peak observed transform-cache storage was 707,824 bytes. Automatic UI clicks and manual GUI validation were not performed. The historical Fog probe failure and Repeater interval-grid interpretation were tracked separately at that time; Repeater alignment is now recorded in this section.

- [x] 3D preview for Structure models.
- [x] Load model geometry, materials, and diffuse textures through `model_loader.dll`/Assimp.
- [x] Rotate and zoom the Structure model preview.
- [x] 3D scene preview canvas for track paths, Structure/Repeater instances, signals, map-element markers, background changes, and interpolated BVE fog effects.
- [x] Automatically load the 3D scene preview when opening or reloading a map when enabled in 3D Canvas Settings.
- [x] Display each FlangeNoise scene marker's `index` value in the 3D scene preview.
- [x] Highlight the nearest whole-metre position on the own-track plane in the 3D scene mileage-selection mode, show a mouse-following mileage label, and open the New Map Element wizard from its context menu with distance prefilled.
- [x] Jump the 3D scene camera from station selections and numeric distance jumps, and show the current 3D position on the plan view.
- [x] Locate Structure, Repeater, signal, and supported map-marker table rows in the 3D scene preview, and locate picked scene objects or markers back in their tables.
- [x] In non-edit mode, keep 3D curve/gradient change-marker context menus at the clicked marker and show only disabled Properties/Edit and Delete actions instead of incorrectly reporting an unpaired BeginTransition.
- [x] Display the current curve radius/cant, gradient, active speed limit, section-selected signal speeds, and distance to the next station in the 3D scene route overlay.
- [x] Display both endpoint radii and cants in the 3D route overlay while the camera is inside an official `Curve.Interpolate` interval, with curve-direction arrows for nonzero endpoints and a triangular separator; omitted Interpolate arguments retain their evaluated inherited values, while two evaluated zero-radius endpoints use the localized `Straight` label.
- [x] Show a board styled like the other curve-radius boards at every `Curve.Interpolate` point in the 3D scene, with the evaluated radius, cant, and curve direction, or `Intpl. 0` when the evaluated radius is zero; the boards support picking and the shared blue highlight. Their later source-backed edit/delete support is archived under track geometry above.
- [x] Edit `Structure.Put`, `Signal.Put`, and `Repeater.Begin` positions along X/Y/Z with live 3D gizmos and configurable gizmo size; Inspector buttons convert `Put`/`Put0` and `Begin`/`Begin0` in either direction, while Put0/Begin0 expose a Z-only whole-metre placement/begin-distance gizmo.
- [x] Add three-axis rotation gizmos for `Structure.Put`, `Repeater.Begin`, and full-form `Signal.Put` (S1). Drag continuously, hold Shift for 15° snapping, or press Esc to restore the starting draft. Apply and Save use the existing source edit flow.
- [x] Switch between Translate and Rotate using adjacent scene toolbar icons (S3.2). A rotation-capable target starts in Translate. The active button is outlined and disabled, and both buttons are disabled until the Inspector synchronizes an eligible target.
- [x] Place each `Sound3D.Put` label tip at its fixed X/Y source relative to the own track, and edit X/Y in 0.001 m steps or `distance` in whole metres through the live X/Y/Z gizmo without changing `Put(x, y)` syntax or adding audio playback.
- [x] Preview all `Structure.PutBetween` Inspector fields with exact live vertex deformation and edit `distance` through a Z-only, whole-metre 3D gizmo.
- [x] Edit an explicit Repeater EndDistance through a Z-only whole-metre gizmo on its track centerline, with live instance-count updates and own-track-distance scaling on other tracks.
- [x] Edit linked Repeater segments in the inspector, including Begin navigation, End/change boundaries, and linked deletion choices.
- [x] Rename `repeaterKey` across every Begin/Begin0/End in one linked chain, using half-open interval overlap validation to allow touching or disjoint same-name Repeaters and reject overlapping ones.

### Environmental Effects

- [x] Display `Sound File List`, `3D Sound File List`, `Map Sound List`, and `Map 3D Sound List`.
- [x] Edit, clear, reorder, or delete existing `Sound.Load` and `Sound3D.Load` file-list rows through source-backed inline tables; selecting a file writes a relative path where possible.
- [x] Edit or delete existing `Sound.Play`/`Sound3D.Put` placements and rolling/flange/joint-noise events; station definition announcement sound keys are editable, but audio playback remains unsupported.
- [x] Edit or delete existing cab-illuminance setting positions.
- [x] Edit or delete existing fog effects.
- [x] Parse the legacy linear-fog statement `Legacy.Fog(start, end, red, green, blue)` into typed snapshot rows and show them in a dedicated table list plus plan/scene markers with their source values.
- [x] Add source-backed `Legacy.Fog` editing, deferred deletion, and structured creation through the Effects wizard, including distance edits, stable identities, live table/marker/fog refresh, and Apply/Save/Revert. Require five finite parameters while preserving compatibility values and untouched expressions, encodings, comments, and line endings. Extend typed edit contracts and add memory-only `legacy-fog-edit` validation. Debug build, all seven CTests, real-route and empty-route `legacy-fog-edit` checks, and GUI edit/delete/create/Revert plus temporary-copy Save/reload passed.
- [x] Add source-backed edit and deferred deletion for `Light.Ambient`, `Light.Diffuse`, and `Light.Direction`, and add fixed-distance-0 Effects wizard templates in the trilingual Lighting Effects UI. Each kind remains unique across the root map and all Includes; RGB bounds, Direction distance, full reparse/semantic proof, expression preservation, and memory Apply/Save/Revert behavior remain enforced. Markers and 3D lighting simulation are not implemented.

### User Interface and Utilities

- [x] Complete [S13 other-train enable times and stop points](devplan.md#s13). The GUI and CLI edit and create both statement types with stable source identity, trigger and stop mileage, and both forms of enable time. Debug contracts and full-screen GUI acceptance covered queued edits, path and marker navigation, Include writeback, reload, and restoration.
- [x] Fix the [S13 other-train list regressions](devplan.md#s13). Edit enable time and trigger mileage directly in the list. Outside Edit Mode the inputs stay read-only and the add buttons stay visible and disabled, as specified in the UI skill. Path checkboxes keep their values on reload of the same map. GSR 121M GUI Save and CLI readback verified the changes before the test source was restored byte for byte.
- [x] Complete [S11 canvas image export](devplan.md#s11). File → Export Image saves the five canvas types with their current framing, backgrounds, and annotations. A typed offscreen interface uses the same PNG compositor and writer. Debug and Release builds, seven CTests, and real-route headless and GUI acceptance passed.
- [x] Complete [S12 unified CLI and daily map editing](devplan.md#s12). Interactive and single-run commands use the same parser, typed working copies, and five PNG export views. Debug includes 45 migrated diagnostic commands. Debug and Release passed the CLI contract, shell tests, and real-route save and reopen checks.
- [x] Complete the [S12 CLI fixes](devplan.md#s12). The console launcher `kme-cli.exe` runs interactive sessions and single commands. Terminal sessions show the shared version and `>>` prompt. Both builds passed the PowerShell CLI contract. PowerShell and cmd accepted keyboard input. The real-route check covered Save, reopen, and byte-for-byte restoration.
- [x] Complete [S10 unified version and build information](devplan.md#s10). The About dialog shares one application version across all six languages and shows the Git commit and branch recorded at build time. Debug and Release passed six-language UI acceptance. An isolated worktree verified incremental updates after a branch switch, a new commit, and detached HEAD.
- [x] Add [S9 map undo, redo, and background validation](devplan.md#s9). Finish fields and gestures to submit edits. The serial queue publishes validated changes together with the updated views, keeps per-transaction history, and saves on request. The active 3D gizmo mode follows the same target across publication. The real-route check covered a reversible save, reopen, rotation, Undo, Redo, and Revert All.
- [x] Add single-click map element shortcuts to the 2D plan and 3D scene (S6). Both canvases open the new element wizard with the picked mileage. In 3D Select mode with editing enabled, clicking the highlighted editable object or marker opens its properties. Debug checks and full-screen GUI acceptance on the selected route covered mileage prefill, misses, overlapping picks, click and drag gestures, and both tooltips in all six languages.
- [x] Extend mileage creation to the Profile and Curve Radius charts (S6 follow-up). The three 2D views share the measurement readout, the red X in the Plan, and the red vertical lines in the charts. The 3D mileage tool opens the wizard on a left click. Debug checks and full-screen GUI acceptance covered matching readouts and prefill, chart panning, out-of-range clicks, and the 3D mileage and object interactions.
- [x] Show unsaved additions, deletions, and modifications at the right end of the status bar (S4). The counts follow the applied map ledger, including resource-list rows. Debug edit roundtrip covers mixed changes, repeated edits, reverting edits, and save conflicts. GUI acceptance on a real route verified Save, Reload, and switching maps.
- [x] Add Korean for all 606 UI keys and Korean versions of the README, user manual, developer guide, and AI-assisted development guide. The language menu offers `한국어`, settings store `language=ko`, and Windows Malgun Gothic supplies Hangul glyphs. The Debug build, all seven CTests, and the headless settings round trip passed. Language switching, restart, glyph rendering, layout, and wording remain for manual acceptance.
- [x] Add Hong Kong Traditional Chinese for all 605 localized UI keys, using Hong Kong wording and 行/欄/單元格 for table rows/columns/cells. Add `香港繁體` after `台湾繁體` under `中文`, with canonical `zh-HK` settings persistence. Preserve the original four dictionaries, unlocalized diagnostics/parameter labels, fonts, and editing/backend behavior. Debug build and all seven CTests passed, including five-language key, placeholder, lookup, and Hong Kong terminology checks. Menu interaction, language persistence across restarts, glyphs, layout, and wording await manual review; no headless or GUI automation was run.
- [x] Add Message from Creator using ordinary `//--kme--message-from-creator:"content"` comments. Create literal single-line messages from the New Map Element Wizard's Other category below a selected Map header, display root/loaded-Include messages once per physical location with popup pagination, and retain root-Map suppression in `history.ini` independently of recent-file history. The Auxiliary Info -> Other -> Custom Messages tab shows source locations and supports editing/deletion with in-tab Apply and toolbar Save/Revert through the shared source-backed lifecycle. Add typed contracts and isolated Debug headless coverage.
- [x] Add source-backed `PreTrain.Pass` distance/time editing and deferred deletion through the existing 2D/3D marker menus, plus a Signal-category New Map Element template. A single time field accepts unquoted `hh:mm:ss` or finite seconds and preserves the value type and untouched expressions. Reuse Apply/Save/Revert, stable edit IDs, semantic validation, and encoding-aware writeback without changing the public ABI. Add typed snapshot/edit coverage and memory-only `pretrain-edit` validation.

- [x] Make the New Map Element and New File wizards independently resizable in both axes while retaining their `980x660` first-use default; replace the fixed template/form split with a stretch-weighted, mouse-resizable two-column layout whose window geometry and per-wizard column weights are restored through the existing `settings/imgui.ini` lifecycle.
- [x] Add inclusive stage timing and operation totals to Apply/Save/Delete console diagnostics and the existing trilingual status messages, including required deferred Inspector/3D refreshes. Coalesce transaction refreshes, let full hydration/scene rebuilds supersede partial work, construct distance indices on demand, and move encoded Save bytes without weakening source validation or transactional writeback. Add a real-route Debug edit benchmark with 3D off/on, independent temporary Save copies, source-integrity checks, and refresh/rollback assertions. Large-route parsing and safety validation can still exceed one second; Save has no demonstrated overall speedup.

- [x] Add the initial `File -> New...` and trilingual New File Wizard for header-only `BveTs Map 2.02` maps or Structure, Signal, Sound, Sound3D, and Station list files without overwriting existing files. A selected loaded map receives a preview-only typed `include`/`*.Load` reference that normal Save commits; Revert keeps the created file. The initial wizard reserved the Presets category for project templates.
- [x] Add existing resource-list import/reuse to the five New File Wizard list templates and empty-state `New or Import File` entry points to their tables. Import fills editable path/name/suffix fields, existing regular files are referenced without modification, duplicate list references are disabled, and replacement remains the top-path `Change File...` action.
- [x] Add a `Scenarios` category and a `BveTs Scenario 2.00` template to the New File Wizard. The scenario form drops `Import File` and `Reference in` and instead shows the same eight official fields as the Scenario File tab; Confirm writes the non-empty fields in official key order as a UTF-8/CRLF file with exclusive creation and reparse validation, `Confirm and Load` opens the created file through the normal document flow, and values containing weights, multi-candidates, or comment characters are rejected while weighted multi-candidate editing stays in the Scenario File tab.
- [x] Complete S2 with the **BVETs Project** preset. Create the Scenario, README, Map, and five blank resource lists from a project name and directory. Validate relative references before exclusive publication, and roll back this request's outputs on failure. Verified the wizard's directory selection and load, existing-target protection, and the first resource row and map element through Save and reopen.
- [x] Dear ImGui docking-based multi-window layout.
- [x] UI language switching between Simplified Chinese, English, and Japanese.
- [x] Add Taiwan Traditional Chinese for all 605 localized UI keys, with `简体` and `台湾繁體` under the `中文` submenu, canonical `zh-TW` settings persistence, and a Microsoft JhengHei font fallback. Preserve the original three dictionaries and unlocalized diagnostics/parameter labels. Debug build and all seven CTests passed, including four-language key, placeholder, lookup, and terminology checks; menu interaction, language persistence across restarts, glyphs, and layout await manual review. No headless or GUI automation was run for this change.
- [x] Prefill the current New Map Element wizard template's matching key from the Structure Model, Sound File, or 3D Sound File List context menu while preserving its other draft fields and target source file.
- [x] Settings for font size, UI component size, station marker size, 2D line widths, theme color, 3D scene draw distance/fog/map-draw-distance, camera speed, gizmo size, and scene-instance performance warnings.
- [x] Recent-map history.
- [x] Save background-image parameters with recent-map entries in `settings/history.ini`.
- [x] Save settings to `settings/settings.ini` under the executable directory.
- [x] Include-file structure diagram and read-only source text preview using the active in-memory working copy.
- [x] In edit mode, import an existing child map or exclusively create a new UTF-8/no-BOM/CRLF `BveTs Map 2.02:utf-8` child map from the File Structure Diagram. The canonical Include is staged in the selected physical source after the last zero-distance Include, before the first local distance when needed, or at end of file; normal Save commits the parent map.
- [x] In edit mode, use `Change File...` on the top path of the Station, Structure Model, Signal Aspect, Sound File, or 3D Sound File List to replace the matching `*.Load` source path. The candidate uses the map loader's existing list-title/version checks (Station List 0.04+ under its compatibility rule, Structure List 1.00+, Signal Aspects List 2.00+, and Sound List 2.00+ for both sound lists), refreshes the working copy/list cache immediately, and saves through normal Save; confirmation discards only the target list's unapplied drafts or applied-but-unsaved old-content edits.
- [x] In edit mode, right-click any Station, Structure, Signal, Sound, or Sound3D resource-list content cell to insert a shared inline-draft row above or below. Insertions preserve source encoding/line endings and Apply/Save behavior, use fixed BVE CSV widths for Structure (2), Station (13), and Sound/Sound3D (3), and initialize Signal rows with six fields whose width can subsequently change. Signal primary/glare pairs stay together; a new Signal primary has no glare until `Add Glare` is chosen.
- [x] In the File Structure Diagram, use `Unlink Include` on an Include node to delete the parent map's typed `include` statement through the normal Apply/Save path; keep the action disabled outside Edit mode and block it when surviving statements depend on variables or distance assigned by the removed subtree.
- [x] In the File Structure Diagram, use `Change Included File...` on an Include node to replace its parent map path argument with a selected `.txt`/`.csv` child map (relative path preferred, absolute fallback against the entry-map directory); refresh caches after memory Apply and block replacements that remove required variables or create duplicate declarations.
- [x] Edit mode with separate Apply-to-preview, Save-to-disk, global Revert of all pending changes, and Reload-from-disk behavior plus unsaved-change prompts.
- [x] Prompt to rebase whole metres into the begin distance when applying a coordinate-enabled `Repeater.Begin` whose absolute Z-axis offset exceeds 5 m, matching `Structure.Put` behavior.
- [x] Add an `Insert Change Point` action in Repeater `Properties/Edit` that opens a source-matched Begin/Begin0 wizard with Begin-only selected and current inspector drafts prefilled.
- [x] Show the six coordinate-offset fields for `Structure.Put`, while keeping them hidden for `Structure.Put0`, in the New Map Element wizard.
- [x] Group existing New Map Element wizard templates into expandable/collapsible Map Info-style categories, with Structures first.
- [x] Create all currently editable official other-track change forms from the New Map Element wizard, including normalized key-based automatic track creation/reuse; legacy `Track.Gauge` and `Track.Cant` aliases remain edit-only.
- [x] Export own-track and other-track geometry to CSV.

### Bug Fixes

- [x] Fix Station.List serialization for BVE: when an edited or inserted station-definition row is written, blank `stoppageTime`, `signalFlag`, `alightingTime`, `passengers`, `doorReopen`, and `stuckInDoor` fields are emitted as `0`; station keys/names, times, and sound keys remain empty when blank, while untouched source rows retain their original text.
- [x] Fix the blank-map/new-reference workflow: `Include` and the five `*.Load` references may target any loaded non-resource-list map source file, including completely distance-free blank maps; the New Map Element wizard accepts the same targets and appends a canonical tail distance block for a source with zero or one numeric distance statement without moving existing statements; a header-only resource list takes its first row directly from an `Add Row` button or context-menu insertion, and maploader appends that row after the header with the format's initial CSV field count (Signal widths may subsequently change); one ledger batch that mixes unsaved `*.Load` insertions with resource-list row edits is now planned in two stages so list-row editIds resolve against a working copy that already contains the new Loads, eliminating `unsupported or unknown editId` failures; and editable-list context-menu actions are deferred until after table rendering, fixing the crash when choosing `Insert Row Below`.
- [x] Treat a `Curve.Interpolate` interval whose evaluated endpoint radii are both zero as straight in the 3D scene route overlay, reusing the localized `Straight` label while preserving the two-endpoint display when either radius is nonzero.
- [x] Refresh other 2D plan markers when an alignment drag ends and the edited alignment is displayed.
- [x] Use the selected theme color on enabled toolbar icon buttons to make their backgrounds easier to distinguish from disabled buttons.
- [x] Support dragging gradient markers in profile edit mode.
- [x] Display a single radius label for each curve statement across its visible circular and transition segments.
- [x] Switch the profile and curve-radius plots to Edit mode when the 2D view switches from Measure to Edit.

## 简体中文

### 源码忠实性与维护

- [x] 将 Canvas3D 按职责拆为独立编译的功能模块，保留公共接口及单一私有 Impl 状态所有者；将嵌入式 Debug 渲染契约迁入 `.cpp`，加载契约使用独立编译单元。
- [x] 将现有 `Legacy.Fog` 纳入非目标语义校验并保留 Include 子树豁免；在引号/表达式 Track key 的真实边界之后定位参数。
- [x] Signal 列表尾部追加保留缩进、尾部注释及主行/glare 邻接；按最终 typed 行形状重放待保存插入，保留尾部空字段及主行/glare 的独立宽度，覆盖多次 Apply、删除/重加 glare、Revert 和 Save/reload。
- [x] 普通声音未使用搜索计入 Station 到达音、发车音及活动/待应用草稿；CSV 输出名冲突在写入前拒绝并报告输出失败；布局保存失败保留请求，与 settings 独立按期重试。
- [x] Repeater 索引达到有符号上限时安全终止；其他轨道快照事件一次预分配；2D 共用已筛选曲线事件、原位旋转已复制列车路径；3D 有序轨道 chunk 通过二分限定候选；Signal/Beacon 共用缓存行构建。
- [x] 为上述合同添加确定性回归，修正 UTF-16 换行断言，共用包含 0/1/2 参数 Interpolate 的非空 fixture；真实线路为空时验证空 marker 集合，不强制存在可选语法。持续帧性能仍独立验收。

### 地图读取与解析

- [x] 读取 `BveTs Map 2.0+` 地图文件
- [x] 支持 UTF-8、UTF-8 BOM、UTF-16LE、UTF-16BE、CP932/Shift_JIS 等文本编码处理
- [x] 支持 `Include` 引用其他地图文件
- [x] 支持 `$变量 = 表达式;`、`distance` 预定义变量和基础数学函数
- [x] 参照 Moboso 的解析行为，将 Include 中的 `distance` 限定在各 Map 文件内，并保留普通变量共享。通过变量布景合成地图复现并修复连续 Include 导致的里程偏移；原报告地图未提供，未直接验证。
- [x] 支持 `#`、`//` 注释
- [x] 支持异步加载地图，并在控制台窗口显示加载日志、警告和错误
- [x] 通过带版本的 typed map snapshot 为可编辑 map/list 语句提供源锚点和稳定编辑 metadata
- [x] 将已支持的修改/删除先应用到内存工作副本，再保存到源 map/include/list 文件，并尽量保留 include 结构、距离语义、原始编码和换行
- [x] 当修改后的值无法用源文件原编码表示时阻止回写；当前没有另存为 UTF-8 的替代路径
- [x] 拒绝含有多个同种无 key 资源列表 `Load` 语句，或多个名称仅大小写不同的 `Train[].Enable` 声明的歧义地图
- [x] 当车站列表任一行使用非空 `arrivalSoundKey` 或 `depertureSoundKey` 时，若 `Sound.Load` 在逻辑上不早于 `Station.Load` 则发出警告：`[WARN]` 携带源码位置并明确规则，同一文件按源码行/列排序（解析顺序为 tie-breaker），不同 Map 文件按 Include 深度排序（越靠近入口文件越早，仅同深度时以全局解析顺序为 tie-breaker），且警告绝不阻断加载；顺序错误的地图仍能返回 handle 和 typed snapshot
- [x] 通过“新建地图元素”向导新增受支持的地图放置和事件/效果语句；资源/定义列表仍只能通过行内表格编辑
- [x] 通过“新建地图元素”向导单独新增 `Repeater.Begin`/`Begin0`、`Repeater.End`，或原子新增 Begin+End；保留半开同名区间保护和经确认的 Begin-only 变化点，允许孤立 End，并阻止在已有显式 End 的有效区间内增加 End
- [x] 在“新建地图元素”向导中新增“应用并编辑”按钮：应用成功后关闭向导，并直接打开本次新建主语句的“属性/编辑”窗口；从 Repeater“属性/编辑”窗口打开的向导中该按钮不可用
- [x] 通过场景文件直接打开地图：打开对话框接受 `BveTs Scenario 2.00` 场景文件，按官方 `Route` 条目（单路径或多候选加权）以场景文件目录为基准、按声明编码解码解析出地图入口文件，经正常流程加载；存在多个候选时弹出固定宽度选择对话框
- [x] 在“地图信息列表 -> 其它 -> 场景文件”新增只读标签页：每个场景文档均显示全部八个官方字段、源码中的相对 Route/Vehicle 路径及权重；直接打开地图时选项禁用，缺少/无效 Route 目标或取消候选选择时仍保留独立场景预览
- [x] 场景的 Vehicle 条目缺失或目标文件不存在时，有效 Route 地图继续正常加载，Vehicle 数据仅用于预览。Route 缺失、目标不存在或目标地图头部无效时保留 Scenario 预览并记录英文诊断。空 Route 值、候选列表中的空项及非正权重按确定性诊断失败。
- [x] 在编辑模式下编辑场景字段及 Route/Vehicle 候选路径和权重。场景草稿由“保存”直接写入，校验源哈希；候选数量相同时对最后生效字段做最小补丁，数量变化时按官方语法重写候选值，按需追加缺失标量或 Vehicle，完整重解析并保留原编码/BOM/换行。Route 路径变化在重新加载场景前持续显示警告。路径右键菜单支持新增、删除和重排候选；Route 至少保留一个候选，Vehicle 可清空。新增项默认空路径和隐式权重 `1`。
- [x] 修正整个 Vehicle 值为空时场景加载中断的问题：改为输出警告并继续加载有效 Route 地图；快照保留 Vehicle 存在位和零候选，涵盖纯空白及仅含注释的值。
- [x] 修正缺失或空 Vehicle 的首个路径输入和文件选择。非空候选在保存时补建缺失 Vehicle，清空最后候选可保存为空；空白占位保持草稿干净，候选容器的结构变化在表格绘制结束后执行。
- [x] 优化地图语句移动和插入逻辑，共用初始块、锚点间隙、末块及物理 EOF 边界规划；支持零／单锚点连续编辑和递增／递减末段扩展，新建优先已有唯一位置。保持源码、Include 上下文、稳定身份和 Apply／Save 职责；实参环境可通过安全边界恢复，支持先选位置后填表达式，并终止混合硬错误及相同失败选择的重复尝试。2026-10-04 通过 Debug 构建、全部 7 个 CTest、明确夹具的边界／稀疏 headless，以及 Computer Use 生命周期和恢复验收；一并修复 GUI 验收发现的文本预览唤醒问题。
- [x] 仅在地图语句自动放置确实需要人工输入时，向应用控制台输出一条英文警告，包含稳定原因代码及可用的源文件、目标里程、区段、方向、变量、Include 链和受影响 edit 上下文；缓存选择自动复用时保持静默。typed 契约和仅内存 headless 契约覆盖自动放置、人工恢复、硬拒绝、全部 14 个分词原因说明、未知代码保底、无警告对照及夹具源文件逐字节不变。

### 自轨道与他轨道几何

- [x] 解析并计算自轨道曲线
- [x] 解析并计算自轨道坡度，并在平面几何中考虑纵坡产生的水平投影缩短
- [x] 支持旧式语法
- [x] 解析受支持的旧式自轨道语句 `Legacy.Turn`、`Legacy.Curve` 和 `Legacy.Pitch`
- [x] 解析并计算他轨道位置、横向/纵向插值、轨距、中心、超高等部分信息
- [x] 解析他轨道 `Track.Position`、`Track.X/Y.Interpolate`、`Track.Gauge` 和 `Track.Cant.*` 语句
- [x] 支持控制点范围和间隔设置，并可重新生成几何
- [x] 支持限速区间读取与显示
- [x] 编辑或删除已有自轨道曲线变化点，并在适用时联动成对的 `Curve.BeginTransition`；“新建地图元素”向导可新建现行 `Curve.Begin(radius)`、成对的 `Curve.BeginTransition()` + `Curve.Begin(radius, cant)`、`Curve.Change(radius)` 和 `Curve.End()`，旧式别名仍不提供新建，后续 Interpolate 新建功能单独归档于下方。
- [x] 编辑或删除已有自轨道坡度变化点，并在适用时联动成对的 `Gradient.BeginTransition`；“新建地图元素”向导可新建 `Gradient.Begin(gradient)` 与 `Gradient.End()`，可原子地前置 `Gradient.BeginTransition()`；`Gradient.BeginConst` 和 `Interpolate` 仍不提供新建。
- [x] “新建地图元素”向导可为原子新增的自轨道 Curve/Gradient 缓和曲线对分别设置起点和后续生效语句里程，同时保持 BVE 源语句顺序和全量重解析联动验证。
- [x] 通过现有类型化 Curve 路径显示、编辑、删除和新建 `Curve.SetGauge`、`Curve.SetCenter` 与 `Curve.SetFunction`。编辑时保留旧式 `Curve.Gauge`，自轨道 SetFunction 仅允许 `0`/`1`，并提供相互独立的 `CG`/`CC`/`CF` 平面/场景标记而不增加地图信息表格。

- [x] 通过现有类型化 Curve 路径编辑或删除官方 0/1/2 参数 `Curve.Interpolate` 语句，并保持原方法、参数个数、表达式、注释、编码和换行。带稳定源码关联的 2D 端点与 3D 标牌使用共享的“属性/编辑”和“删除”操作。

- [x] 通过“轨道几何”中的独立向导模板新建官方 0/1/2 参数 `Curve.Interpolate` 语句，复用可选参数联动、类型化插入、源码保留，以及共享编辑/删除/Apply/Revert/Save 生命周期。
- [x] 从编辑模式下的 2D/3D 标记编辑或删除受支持的既有他轨道变化语句。属性窗口可编辑里程和已有参数。
- [x] 从“其他轨道”表统一重命名根地图及 Include 中同键的全部 `Track[...]` 语句；执行全地图重名保护且不级联修改依赖地图元素，他轨道变化点检查器中的 track key 保持只读
- [x] [S14](devplan.md#s14) 在 2D 平面图、纵断面和 3D 平移操纵器中拖动他轨道变化点。各视图共用编辑 ID 和草稿几何，每次完成的拖动提交一次后台编辑。GSR 121M 已验证三个视图的拖动、撤销与重做及保存重开。

### 2D 平面图与图表显示

- [x] [S3](devplan.md#s3) 完成工具栏图标验收、3D 平移／旋转组合输入复核和 2D 自轨道线形编辑。可拖动曲线、缓和曲线和坡度端点，滚动调整显式半径，并通过共享编辑账本应用草稿。2D 性能验证及实线路保存重开通过。
- [x] 将 2D 画布内部的视图状态、marker cache、hit-test/context menu、背景图和绘制 primitive 分拆为职责独立的 `.h/.cpp` 模块，并保持既有缓存所有权、交互阈值与绘制顺序。
- [x] 显示自轨道平面图
- [x] 显示已启用的他轨道，并可设置显示范围和颜色
- [x] 显示站点位置、站名、站点里程
- [x] 显示限速标记
- [x] 显示曲线半径区间和缓和曲线区间
- [x] 在 2D 平面图中以曲线半径绿色的限速线形标记显示每个官方 `Curve.Interpolate` 端点，并在右侧显示求值后的有符号半径；省略半径参数时保持其继承值
- [x] 显示纵断面/标高图
- [x] 显示曲线半径图
- [x] 支持平面图拖动、滚轮缩放、旋转、双击自适应范围
- [x] 支持固定网格、可动网格和关闭网格
- [x] 支持测量模式，显示里程、标高、坡度、曲线半径和限速
- [x] 支持车站跳转和数字里程跳转
- [x] 支持导入背景图，并调整位置、尺寸、旋转角和亮度
- [x] 支持使用两个车站位置对齐背景图
- [x] [S7](devplan.md#s7) 使用浮动面板和画布手柄直接移动背景图、沿图像轴缩放和绕图心旋转。数值控件与手柄共用预览，拖动完成后写入地图历史。Debug 契约覆盖旋转坐标、Shift 等比缩放、Esc 取消和纹理复用，实图全屏验收覆盖数值和亮度调整、两点对齐及重开恢复。
- [x] 平面图上的布景与连续布景位置标记
- [x] 平面图上显示信号位置标记
- [x] 平面图上显示 `Section.Begin`/`Section.BeginNew` 标记及其信号索引参数标签
- [x] 平面图上显示应答器位置标记
- [x] 平面图上显示先行列车通过点标记
- [x] 平面图上显示他列车路径和停止位置标记
- [x] 平面图上显示轨道变位和粘着特性变化点标记
- [x] 平面图上显示音效播放、固定音源、走行音、轮缘摩擦音效和道岔音效标记
- [x] 平面图上显示背景变化点标记
- [x] 平面图上显示驾驶台亮度变化点标记
- [x] 平面图上显示雾效果变化点标记
- [x] 平面图上显示绘制距离变化点标记
- [x] 从平面图、纵断面图、曲线半径图和 3D 场景标记打开曲线/坡度变化点的“属性/编辑”，或删除成对语句

### 地图信息表示

- [x] 将原巨型数据表实现按缓存、查找、可编辑资源列表、线路、效果、Scenario、基准、共享内部设施和导航拆为独立编译模块，同时保留单一 `TableUiCache` 发布路径、编辑生命周期、列/ImGui 身份与跨视图行为；新增只读的 Debug 真实地图缓存/绘制基准，并校验稳定缓存及全部物理源码指纹。
- [x] 读取 `Station.Load` 指定的车站列表 CSV
- [x] 分别显示 `Station.Put` 位置行和 `Station.Load` 定义行
- [x] 显示他轨道列表，可切换显示、设置范围和颜色
- [x] 显示他列车定义和停止位置列表，包括各分组唯一的只读 `Train.Enable` 时间，并可切换路径显示、定位停止位置
- [x] 显示 `Structure.Put`、`Structure.Put0`、`Structure.PutBetween` 的地图布景放置表
- [x] 读取并显示 `Structure.Load` 指定的布景模型列表（`.txt` 或 `.csv`）
- [x] 显示 `Repeater.Begin`、`Repeater.Begin0`、`Repeater.End` 的关联连续布景段，并合并 Begin/End/变化边界
- [x] 以动态列分别显示 `Section.Begin`/`BeginNew` 和 `Section.SetSpeedLimit`/`Signal.SpeedLimit`，包括显式 `null` 参数和源文件；编辑模式下可通过基于源文件的属性检查器编辑或删除既有行，且参数个数可增加或删除
- [x] 以不区分大小写的名称分组显示只读变量赋值列表，并保留解析顺序、原表达式和源文件
- [x] 在对应列表顶部显示 `Station.Load`、`Structure.Load`、`Signal.Load`、`Sound.Load` 和 `Sound3D.Load` 求值后的参数、原表达式和解析路径
- [x] 为布景模型、信号现示和音效列表提供共享查找和未使用条目搜索面板
- [x] 通过源文件关联行内表格编辑器编辑、清空、调整顺序或删除已有的布景模型列表 key 和文件路径；选择文件时会尽可能写入相对路径
- [x] 编辑或删除已有 `Station.Put` 行，包括 distance、`stationKey`、车门侧和停车余量
- [x] 校验 `Station.Put` 停车位置容差：`margin1` 非负或 `margin2` 非正时，加载会给出含源码位置的警告；基于源码的编辑与新建会阻止零值和错误符号的值
- [x] 编辑、清空、调整顺序或删除由 `Station.Load` 载入的车站定义行
- [x] 显示 `信号现示列表`、`地图信号列表` 和 `应答器列表`
- [x] 显示 `限速点列表`、`轨道变位列表`、`粘着特性变化点列表`、走行音、轮缘摩擦音效和道岔音效相关表格
- [x] 显示 `背景变化点列表`、`驾驶台亮度变化点列表`、`雾效果变化点列表` 和 `绘制距离变化点列表`
- [x] 通过源码回写的行内表格编辑器编辑、清空、调整顺序或删除 `Signal.Load` 信号现示定义及可选 glare 行
- [x] 信号现示列表新增三个行操作（在最右侧新增空白格、删除最右侧一格、删除尾部空白格）和四个全局操作（对齐所有列、每行右侧新增一格、每行删除最右侧一格、删除全部尾部空白）。普通主行/glare 保留包含空白字段的独立实际 CSV 宽度，只有对齐操作会统一宽度；无效单元格显示斜线且不可编辑。最多显示 509 个结构键列，超出时警告并保留隐藏字段；删除有内容的单元格需确认，全空行也至少保留一个结构键单元格。历史多眩光行块仍遵守文档所述的变宽限制。
- [x] 信号列操作通过类型化完整重解析的 Apply/Save/Revert、待保存插入重复 Apply、整块移动、待删除草稿、过期确认拒绝、源文件不变保护及 UTF-8/Shift-JIS 保存重载夹具验证。Debug 构建、全部七项 CTest、按顺序执行的真实线路 `signal-aspect-columns` 验证和全屏 GUI 自动点击测试通过，覆盖三语控件、窄面板换行、超限与确认、全空行、未应用草稿阻止保存及只读时禁用操作。真实线路源文件保持不变。
- [x] 通过基于源锚点的属性检查器编辑或删除已有 `Beacon.Put` 行
- [x] 为已支持的布景/信号机/车站/Repeater 放置，以及限速点、轨道变位、应答器、音效/噪声、背景、粘着、驾驶台亮度、雾和绘制距离行提供“属性/编辑”检查器；可从适用的表格和 2D/3D 标记进入，并为可编辑的布景、信号机和 Repeater Begin 放置提供实时 X/Y/Z 操纵器
- [x] 从 2D 平面图的布景/信号机放置标记打开“属性/编辑”

### 3D画布

- [x] 拖动连续布景的显式 End 操纵器时，应用结束里程并保留起点里程和 Z 偏移。
- [x] 连续布景的起点里程变化后刷新实例位置，从已校验的行重建场景、平面图和表格共用的区段关联。
- [x] 单个布景和连续布景的 Z 偏移在选择“是”或“否”后自动应用。“是”将整米部分计入里程，“否”保留里程和完整偏移。
- [x] 在“3D-模型预览”窗口新增“打开文件”按钮，可直接预览未列入布景模型列表的任意模型文件，而不限于 Structure List 条目：按钮位于“模型列表”右侧，复用布景模型列表的本地化模型文件选择对话框与现有单模型预览加载逻辑，对话框初始目录优先取当前预览文件所在目录、回退当前地图入口文件目录，已打开模型的重新加载/清除/背景颜色行为保持不变。Debug 构建与全部七项 CTest 通过，含五语翻译契约；GUI 操作与视觉确认留待人工检查。

- [x] 按 BVE 5.8 分析对齐 Repeater 放置：保留每个 Begin 的 `begin + k * interval` 网格与 `k % N` 模型循环，同里程事件遵循全局解析顺序，typed 结构列表保留包括未解析模型在内的全部位置，零长度段仍可编辑但不绘制实例。阻止预览分块边界重复提交，并拒绝意外改变非目标段边界的编辑。Debug 构建、七项 CTest、scene-loader 契约、Scenario 加载、真实线路 2D/3D benchmark、Repeater 内存编辑和五轮启用场景的编辑/Save/reload benchmark 均通过；真实源文件保持不变，未执行自动点击或人工视觉检查。

- [x] 通过现有场景雾开关与着色器显示 `Legacy.Fog` 线性雾，与指数雾共用里程关键帧，支持 Legacy 的 25 米过渡、同里程顺序及模式硬切换。

- [x] 稳定 3D 场景在空闲后恢复移动时的可见 FPS：以完整的 `0.2` 秒活动窗口发布场景渲染调用速率，间隔超过 `0.1` 秒时丢弃未完成窗口但保留上次发布值；保持与刷新率无关，并继续区分 Present 与 headless 指标。
- [x] 通过放置轨道索引和有界双精度 Repeater 变换复用，将持续场景 CPU 帧预算恢复为 16.67 ms。2026-09-13 同一真实线路 Debug 负载（unit distance 25、300 帧、后方/前方 100/1200 m、RTX 3060）关闭 profiling 后，三次 p95 从 22.782/28.616/26.453 ms 降至 1.721/1.619/1.641 ms，全部通过；保持加载 531 个模型、绘制 2,613 个实例。移动相机三次 p95 为 2.778/3.211/2.714 ms，均通过。描画距离、模型数量、精度和相对 Begin 起点的放置语义不变，未引入磁盘缓存或替换渲染架构。
- [x] 增加可选 CPU/GPU 帧诊断、确定性相机移动、负载指纹及缓存/原路径渲染对比。七项 CTest、scene-loader/缓存合同、相机传递及 Fog 检查全部通过。每次真实线路测试的十二组渲染检查均保持实例指纹、像素和拾取一致，包含三组实际拾取命中和启用轨道辅助线；观测到的变换缓存存储峰值为 707,824 字节。未执行自动 UI 点击或人工 GUI 验证；历史 Fog 像素探针失败及 Repeater interval 网格解释在当时独立跟踪，Repeater 对齐现已记录于本节。

- [x] 布景模型 3D 预览
- [x] 通过 `model_loader.dll`/Assimp 读取模型和贴图
- [x] 支持旋转和缩放布景模型预览
- [x] 3D 画布场景预览，可显示轨道路径、布景/连续布景实例、信号、地图元素标记、背景变化和插值后的 BVE 雾效果
- [x] 在 3D 画布设置中启用后，打开或重新加载地图时自动加载 3D 场景预览
- [x] 在 3D 场景预览中显示每个 FlangeNoise 标记的 `index` 值
- [x] 在 3D 场景里程选择模式中高亮自轨道平面上最近的整米位置，显示跟随鼠标的里程标签，并可通过右键菜单打开自动填写 distance 的“新建地图元素向导”
- [x] 可通过车站跳转和数字里程跳转移动 3D 场景相机，并在平面图上显示当前 3D 位置
- [x] 可从布景、连续布景、信号和支持的地图元素标记表格行定位到 3D 场景，也可从场景对象或标记定位回对应表格
- [x] 在编辑模式未开启时，右键点击3D场景中的曲线变化点或坡度变化点标记，右键菜单仅显示禁用的“属性/编辑”和“删除”，不再错误显示“此BeginTransition没有对应的Begin/End，无法编辑或删除”或发生位置偏移
- [x] 在 3D 场景线路信息叠加层显示当前曲线半径/超高、坡度、生效限速、闭塞选择出的信号限速和距下一站距离
- [x] 当相机位于官方 `Curve.Interpolate` 区间内时，在 3D 线路信息叠加层同时显示两个端点的曲线半径与超高，以非零端点方向箭头和三角箭头分隔；省略参数的 Interpolate 保持其求值后的继承值，两端求值半径均为零时使用本地化“直线”标签
- [x] 在 3D 场景中为每个 `Curve.Interpolate` 插值点显示与其他曲线半径标牌同款的标牌，内容为求值后的半径、超高和曲线方向，求值半径为零时显示 `Intpl. 0`；标牌支持拾取和共享的蓝色高亮。其后续基于源码的编辑/删除功能归档于上方“轨道几何”条目。
- [x] 通过尺寸可调的实时 3D 操纵器编辑 `Structure.Put`、`Signal.Put` 和 `Repeater.Begin` 的 X/Y/Z 位置；检查器按钮可在 `Put`/`Put0`、`Begin`/`Begin0` 间双向转换，Put0/Begin0 提供仅 Z 轴、整米步进的放置/起始里程操纵器
- [x] 为 `Structure.Put`、`Repeater.Begin` 和完整式 `Signal.Put` 增加三轴旋转操纵器（S1）。支持连续拖动、Shift 15° 吸附和 Esc 恢复起始草稿，沿用现有源码应用与保存流程。
- [x] 用场景工具栏中相邻的图标切换平移和旋转（S3.2）。支持旋转的目标从平移开始。当前模式键带边框并禁用，检查器成功同步具备旋转资格的目标后才可切换。
- [x] 在 3D 场景中将 `Sound3D.Put` 的标签尖端定位到相对自轨道的固定 X/Y 音源；通过实时 X/Y/Z 操纵器编辑 X/Y（0.001 m）或 distance（Z 轴整米），不改变 `Put(x, y)` 语法或音频播放行为
- [x] 为 `Structure.PutBetween` 的全部检查器字段提供精确的实时顶点变形预览，并通过仅 Z 轴、整米步进的 3D 操纵器编辑 `distance`
- [x] 通过位于对应轨道中心线上的仅 Z 轴整米操纵器编辑显式 Repeater EndDistance，实时更新实例数量，并在他轨道上按自轨道 distance 比例换算拖动
- [x] 在属性检查器中编辑关联的连续布景段，支持 Begin 导航、End/变化边界和关联删除选项
- [x] 在一条关联链的全部 Begin/Begin0/End 中统一修改 `repeaterKey`；以半开区间重叠校验允许端点相接或完全分离的同名 Repeater，并拒绝重叠区间

### 环境效果

- [x] 显示 `音效文件列表`、`3D音效文件列表`、`地图音效列表` 和 `地图3D音效列表`
- [x] 通过源文件关联行内表格编辑器编辑、清空、调整顺序或删除已有的 `Sound.Load` 和 `Sound3D.Load` 文件列表行；选择文件时会尽可能写入相对路径
- [x] 编辑或删除已有 `Sound.Play`/`Sound3D.Put` 放置和走行音/轮缘摩擦音/道岔音事件；车站定义中的报站音 key 可编辑，程序不播放音频
- [x] 编辑或删除已有驾驶台亮度设定位置
- [x] 编辑或删除已有雾效果
- [x] 将旧式线性雾语句 `Legacy.Fog(start, end, red, green, blue)` 解析为类型化快照行，并在独立列表及平面图/3D 标牌中按源值显示
- [x] 为 `Legacy.Fog` 加入基于源码的编辑、延迟删除及“效果”向导结构化新建，支持里程编辑、稳定身份、表格/标记/雾效果即时刷新及 Apply/Save/Revert。五项参数必填且为有限数值，保留兼容数值以及未修改的表达式、编码、注释和换行。扩展类型化编辑合同测试，并新增仅操作内存的 `legacy-fog-edit` 验证。Debug 构建、全部七项 CTest、真实线路与空地图的 `legacy-fog-edit` 验证，以及 GUI 编辑/删除/新建/Revert 和临时副本 Save/reload 均通过。
- [x] 为 `Light.Ambient`、`Light.Diffuse` 和 `Light.Direction` 加入基于源码的编辑和延迟删除，并在三语“光照效果”界面加入固定里程 `0` 的“效果”向导模板。根地图及全部 Include 中每类仍只允许一条基础语法正确的语句；RGB 范围、Direction 里程、完整重解析/语义证明、原始表达式保持及内存 Apply/Save/Revert 行为均继续校验。不实现标记或 3D 光照模拟

### 用户界面与辅助功能

- [x] 完成 [S13 他列车启用时间与停止点](devplan.md#s13)。GUI 与 CLI 支持编辑和新建两类语句，覆盖两种启用时间形式、触发与停止里程以及稳定来源身份。Debug 契约和全屏 GUI 验证了队列、路径和标记定位、Include 写盘、重载与恢复。
- [x] 修正 [S13 他列车列表](devplan.md#s13)。启用时间和触发里程可在列表内编辑。关闭编辑模式时输入框只读，新增按钮保持可见并灰显，该规则已写入 UI 技能。重载同一地图时保留路径勾选。GSR 121M 的 GUI 保存和 CLI 读回验证通过，测试源文件已按字节恢复。
- [x] 完成 [S11 画布图像导出](devplan.md#s11)。「文件 → 导出图像」按当前构图保存五种画布及其背景和标注。类型化离屏接口共用 PNG 合成与写出流程。Debug、Release 构建、七项 CTest、实图无窗验证和 GUI 验收通过。
- [x] 完成 [S12 统一 CLI 与日常地图编辑](devplan.md#s12)。交互与单次命令共用解析、类型化工作副本和五种 PNG 导出，Debug 迁移了 45 个诊断命令。Debug 和 Release 均通过 CLI 契约、终端测试及实图保存重开验证。
- [x] 完成 [S12 CLI 问题修复](devplan.md#s12)。控制台启动器 `kme-cli.exe` 运行交互会话和单次命令，终端会话显示统一版本和 `>>` 提示符。两种构建均通过 PowerShell CLI 契约。PowerShell 和 cmd 的键盘输入通过验证。实图完成保存、重开和字节级恢复验证。
- [x] 完成 [S10 统一版本与构建信息](devplan.md#s10)。六语「关于」共用应用版本，并显示构建时的 Git 提交哈希和分支。Debug 和 Release 均通过六语界面验收。独立工作区验证了切换分支、新建提交和进入分离 HEAD 后的增量更新。
- [x] 完成 [S9 多步撤销、重做与后台热应用](devplan.md#s9)。字段和拖动结束后自动入队，校验通过后发布工作副本和视图。保存等待队列，撤销与重做按事务回放。同一对象在热应用后保持 3D 操纵器模式。指定线路实机通过写盘、重开、恢复原值、旋转、撤销、重做和全部还原验收。
- [x] 为车站、布景、信号现示、音效和 3D 音效列表添加键单元格注释（S8）。通过键单元格右键新建、编辑或删除注释，随表格应用进入工作副本，再由工具栏保存。信号主行与各物理辉光行独立存放注释。Debug 构建、七项 CTest、无界面编辑往返和信号列契约通过。指定线路的全屏验收覆盖五类列表的应用与悬停，以及信号主行和辉光行的实际保存、计数归零、重开与恢复原始文件。
- [x] 为 2D 平面图和 3D 场景添加地图元素单击快捷操作（S6）。两处画布均可点选里程并打开预填的新建向导。开启编辑后，在 3D 选择模式单击高亮的可编辑对象或标记可打开属性。Debug 检查和指定线路的全屏 GUI 验收覆盖里程预填、无效点击、重叠目标、单击与拖动以及两处工具栏的六语提示。
- [x] 将里程新建扩展至纵断面图和曲线半径图（S6 后续优化）。三个 2D 视图共用测量信息、平面图红叉和图表红色竖线。3D 里程新建工具通过左键单击打开向导。Debug 检查和指定线路的全屏 GUI 验收覆盖读数与预填一致性、图表平移、范围外点击及 3D 里程和对象交互。
- [x] 在状态栏最右侧显示待保存的新增、删除和更改数量（S4）。计数来自已应用的地图编辑账本，包含资源列表行。Debug 编辑往返验证覆盖混合变更、重复编辑、还原和保存冲突。真实线路 GUI 验收验证了保存、重载和切图。
- [x] 为全部 606 个本地化 UI 键新增韩语，并新增 README、用户手册、开发者指南和 AI 辅助开发指南的韩语版。语言菜单提供 `한국어`，配置保存为 `language=ko`，韩文字形由 Windows 自带的 Malgun Gothic 提供。Debug 构建、全部七项 CTest 和 headless 设置往返验证通过。界面切换、重启恢复、字形显示、排版和措辞留待人工确认。
- [x] 为全部 605 个本地化 UI 键新增香港繁体中文，采用香港用语，表格 row/column/cell 分别使用「行／欄／單元格」。在 `中文` 子菜单的 `台湾繁體` 后加入 `香港繁體`，支持规范保存值 `zh-HK`。保留原有四套文案、未本地化的诊断正文和参数标签、字体以及编辑与后台行为。Debug 构建与全部七项 CTest 通过，涵盖五语键集、占位符、语言查找和香港关键术语检查。菜单操作、重启后的语言保持、缺字、排版和实际措辞留待人工确认；本次未运行 headless 或 GUI 自动化测试。
- [x] 通过普通 `//--kme--message-from-creator:"content"` 注释实现 Message from Creator。在新建地图元素向导的“其它”分类中，将单行原文消息插入所选 Map 文件头下方；弹窗分页展示主地图和已加载 Include 中的消息，同一物理位置只显示一次，并在 `history.ini` 中按主 Map 持久保存抑制偏好，不受最近文件列表限制。“辅助信息 -> 其它 -> 自定义消息”标签页显示源码位置，支持编辑、删除及页内“应用”，保存／撤销使用顶部工具栏并沿用共享源码编辑流程。补充类型化契约与隔离夹具的 Debug headless 验证。
- [x] 为 `PreTrain.Pass` 接入基于源码的里程／时间编辑与延迟删除，复用现有 2D／3D 标记菜单，并在新建地图元素向导的“信号”分类加入模板。单个时间框识别不带引号的 `hh:mm:ss` 或有限秒数，保留参数类型及未修改的表达式。沿用 Apply/Save/Revert、稳定 edit ID、语义验证、编码感知写回和现有公共 ABI。补充类型化快照／编辑合同及仅操作内存的 `pretrain-edit` 验证。

- [x] 将“新建地图元素向导”和“新建文件向导”改为长宽均可调整，同时保留首次使用时的 `980x660` 默认尺寸；以按比例伸缩、可用鼠标左右拖动的双栏布局替换固定模板区/表单区，并通过现有 `settings/imgui.ini` 生命周期分别恢复窗口几何信息和各向导的分栏权重。
- [x] 优化编辑时的应用／保存速度：为 Apply／Save／Delete 增加控制台分段计时、执行次数和总体用时，并在既有中／英／日状态文本后显示耗时，覆盖必要的延迟 Inspector／3D 刷新。合并事务内刷新，以完整模型／场景刷新覆盖局部工作，按需构造距离索引，并移动保存编码字节以避免复制，保留全部源码验证与事务写回保护。新增支持 3D 关闭／开启的真实线路 Debug 编辑基准，Save 使用独立临时副本，核对源文件完整性及刷新／回滚断言。大型线路的解析与安全验证仍可能超过一秒；尚未测得 Save 总体提速。

- [x] 新增初版 `文件 -> 新建...` 及三语“新建文件向导”，可在不覆盖已有文件的前提下新建仅含文件头的 `BveTs Map 2.02` 地图或 Structure、Signal、Sound、Sound3D、Station 列表文件。选择已加载地图时，会暂存类型化 `include`/`*.Load` 引用，正常“保存”才提交；“撤销”会保留已创建文件。初版向导为项目模板预留了“预设”分类。
- [x] 为五种资源列表“新建文件向导”模板加入已有文件导入/复用，并在对应表格空态加入“新建或导入文件”入口。导入会填入仍可编辑的路径/文件名/后缀，已有普通文件只会被引用而不修改，重复资源列表引用会禁用，替换仍通过顶部路径的“更换文件...”。
- [x] 在“新建文件向导”中新增“场景文件”分类与 `BveTs Scenario 2.00` 模板。场景表单不再提供“导入文件”和“在以下文件中引用”，改为显示与“Scenario 文件”标签页相同的 8 个官方字段；“确定”以排他方式创建文件并按官方键序写入非空字段（UTF-8/CRLF），写入后重新解析验证；“确定并载入”按普通打开流程载入新建文件；含权重、多候选或注释字符的值会被拒绝，权重与多候选编辑仍在“Scenario 文件”标签页进行。
- [x] 完成 S2 的 **BVETs Project** 预设。按项目名和目录一次生成场景、README、地图和五种空白资源列表。排他发布前校验相对引用，失败时回滚本次请求生成的内容。已验收向导中的目录选择和载入、已有目标保护，以及首个资源行和地图元素的保存重开。
- [x] Dear ImGui Docking 多窗口布局
- [x] 简体中文、英文、日文界面语言切换
- [x] 为全部 605 个本地化 UI 键新增台湾繁体中文，在 `中文` 子菜单下提供 `简体` 和 `台湾繁體`，支持规范保存值 `zh-TW` 和微軟正黑體字体回退。保留原有三套字典及未本地化的诊断正文和参数标签。Debug 构建与全部七项 CTest 通过，涵盖四语键集、占位符、语言查找和术语检查；菜单操作、重启后的语言保持、字形与排版留待人工确认。本次未运行 headless 或 GUI 自动点击测试。
- [x] 通过布景模型、音效文件或 3D 音效文件列表的右键菜单，将当前资源 key 预填入“新建地图元素向导”的匹配字段，并保留其他草稿字段和目标源文件
- [x] 字体大小、组件大小、车站标记大小、2D 线宽、主题色、3D 场景绘制距离/雾效果/地图绘制距离、相机速度、操纵器尺寸和场景实例性能警告设置
- [x] 最近打开地图历史记录
- [x] 背景图参数随最近地图保存到 `settings/history.ini`
- [x] 设置保存到程序目录下的 `settings/settings.ini`
- [x] Include 文件结构图，以及读取当前内存工作副本的只读源码文本预览
- [x] 编辑模式下可从文件结构图导入已有子地图，或排他新建 UTF-8 无 BOM、CRLF 的 `BveTs Map 2.02:utf-8` 子地图；规范 Include 暂存到选定物理源中首个本地距离语句前最后一个零距离 Include 的下方、首个距离语句上方或文件末尾，正常“保存”才提交父地图
- [x] 编辑模式下可在车站、布景模型、信号现示、音效文件或 3D 音效文件列表顶部路径右键选择“更换文件...”，替换对应 `*.Load` 源路径。候选文件沿用地图加载器既有列表标题/版本校验（Station List 沿用 0.04+ 兼容规则、Structure List 1.00+、Signal Aspects List 2.00+，Sound 与 Sound3D 共用 Sound List 2.00+），立即刷新内存工作副本/列表缓存并经正常“保存”写盘；确认时只丢弃目标列表未应用草稿或已应用但未保存的旧内容修改。
- [x] 编辑模式下可在 Station、Structure、Signal、Sound、Sound3D 资源列表任意内容单元格右键，在上方或下方新增共享行内草稿；插入保留源码编码/换行并走既有应用/保存流程，Station、Structure、Sound/Sound3D 的固定 BVE CSV 字段数分别为 13、2、3，Signal 初始为 6 个字段且后续可调整宽度。Signal 主行/glare 成对保持绑定，新 Signal 主行默认无 glare，需手动“新增眩光”。
- [x] 在文件结构图中右键 Include 文件节点并选择“解除引用”，经现有类型化删除/应用/保存流程从上级地图删除对应 `include` 语句；编辑模式关闭时菜单项禁用，后续语句仍依赖该子树内的变量或距离时删除被阻止
- [x] 在文件结构图中右键 Include 文件节点并选择“更换文件...”，选择 .txt/.csv 子地图后经类型化更新流程将上级地图对应 `include` 语句的路径改写为新引用（复用布景模型列表的“优先相对路径、失败时绝对路径”逻辑，基准目录与解析器一致取入口地图目录）；应用后缓存自动刷新且不直接保存；编辑模式关闭时菜单项禁用，后续语句仍依赖旧子树内变量或替换会产生重复声明时编辑被阻止
- [x] 编辑模式中分离“应用到预览”“保存到磁盘”“撤销全部待保存改动”和“从磁盘重新加载”，并在存在未保存更改时确认
- [x] 对启用坐标偏移且 Z 轴偏移绝对值大于 5 m 的 `Repeater.Begin`，在应用时像 `Structure.Put` 一样提示将整米部分重设到起始里程
- [x] 在连续布景“属性/编辑”中新增“插入变化点”，按源语句打开对应 Begin/Begin0 向导，默认仅添加 Begin，并预填当前检查器草稿
- [x] 在“新建地图元素向导”中为 `Structure.Put` 显示六个坐标偏移输入框，同时保持 `Structure.Put0` 隐藏这些字段
- [x] 在“新建地图元素向导”中将现有模板按可展开/折叠的“地图信息列表”式分类显示，并将布景置于最前
- [x] 在“新建地图元素向导”中新增当前所有可编辑的官方他轨道变化形式；按规范 key 自动创建/复用他轨道，旧式 `Track.Gauge` 和 `Track.Cant` 别名仍仅支持编辑
- [x] 将自轨道和他轨道几何导出为 CSV

### 问题修复

- [x] 修复 Station.List 写回的 BVE 兼容性：编辑或新增车站定义行写回时，空的 `stoppageTime`、`signalFlag`、`alightingTime`、`passengers`、`doorReopen` 和 `stuckInDoor` 统一输出为 `0`；station key/名称、时间和音效 key 为空时仍保留为空，未触及的源码行保持原始文本。
- [x] 修复空白地图/新建引用工作流：`Include` 与五种 `*.Load` 引用可选择任意已加载的非资源列表地图源文件，包括完全无距离语句的空白地图；“新建地图元素”向导也可选择这些目标，对于只有零或一条数值距离语句的源文件，会在不移动既有语句的前提下追加规范尾部距离块；仅有文件头的资源列表可通过“新增行”按钮或右键插入直接创建首行，maploader 将该行按相应格式的初始 CSV 字段数追加到文件头之后（Signal 后续可调整宽度）；同一账本同时含有未保存 `*.Load` 插入与资源列表行编辑时改为两阶段规划，使列表行 editId 在已包含新 Load 的临时工作副本中解析，消除 `unsupported or unknown editId` 报错；资源列表右键菜单动作延迟到表格渲染结束后执行，修复点击“在下方新增行”时崩溃的问题。
- [x] 将全局保存快捷键从 `Ctrl+S` 改为 `Ctrl+Shift+S`，并在 3D 画布悬停时屏蔽该保存组合键对应的 `S` 后退输入；普通 `S` 与 `Ctrl+S` 相机移动保持不变。
- [x] 修复 3D 场景线路信息中的 `Curve.Interpolate` 显示：两端求值后的半径均为零时复用现有本地化“直线”标签；任一端半径非零时仍显示两个端点。
- [x] 2D 平面图拖动结束并更新线形后，同步刷新其他标记的位置。
- [x] 使用当前主题色增强启用的图标按钮背景，提高与禁用状态的对比度。
- [x] 纵断面图在编辑模式下支持拖动坡度标记。
- [x] 同一曲线语句的圆曲线段与缓和段共用一个半径标签。
- [x] 2D 视图从测量切换到编辑模式时，纵断面图和曲线半径图同步切换。
