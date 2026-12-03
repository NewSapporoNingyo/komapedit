---
name: komapedit-cli-debug-workflow
description: Run komapedit Debug CLI diagnostics and benchmarks, and select CLI contract and CTest checks for loading, edits, tables, canvas export, and rendering.
---

# Komapedit CLI Debug Workflow

For day-to-day Map and Scenario queries, edits, and PNG exports, use the [CLI workflow](../komapedit-cli-workflow/SKILL.md).

## Choose validation for the change

- Build Debug with `.\build_dev.bat` when a fresh build is needed. For strict validation, configure with `-DKOMAPEDIT_STRICT_WARNINGS=ON -DBUILD_TESTING=ON`. Use `.\build_release.bat` for Release-specific or packaging checks.
- Run affected registered contracts with `ctest --test-dir build -C Debug --output-on-failure`. CTest includes `multilanguage_contract`, `typed_snapshot_contract`, `maploader_gradient_projection_contract`, `typed_edit_contract`, `maploader_diagnostics_contract`, `canvas3d_camera_contract`, and `route_value_sampling_contract`. The diagnostics contract needs local `tests/` fixtures. Specialized binary modes such as `build\bin\typed_snapshot_tests.exe signal-glare <map-path>` run separately.
- Run `powershell.exe -NoProfile -File .\tests\cli_contract.ps1 -Executable .\build\kme-cli.exe` for the launcher, redirected input, exit codes, typed working copies, encoding, Scenario drafts, and disk conflicts. Pass `.\build_release\kme-cli.exe` to validate the Release launcher. The script creates its own fixtures.
- Invoke `kme-cli.exe debug` subcommands explicitly on the Debug build. Use `debug --help` for the inventory and `debug COMMAND --help` for required inputs and options. [Command registration](../../../src/main_window/cli_debug.cpp) · [Developer validation guide](../../../docs/dev.md#validation)

## Run a Debug diagnostic

Run examples from the repository root and supply Map, Scenario, or fixture paths as positional arguments to the selected Debug command. `load-map` and `load-scenario` accept `--load-profile preview|edit` and default to `preview`. Set `--unit-distance` on commands that take a sampling interval. Debug Scenario commands with `--scenario-index` use a zero-based Route index. Diagnostics write their report to stdout by default. Add `--headless-output FILE` to write the report to a file.

When the local SSER fixture is available, use its Scenario for a read-only smoke test.

```powershell
.\build\kme-cli.exe debug load-scenario .\testmap\SSER\11A.txt --scenario-index 0 --headless-output .\build\cli-load-scenario.txt
$LASTEXITCODE
Get-Content -Encoding utf8 -LiteralPath .\build\cli-load-scenario.txt
```

For `load-scenario`, verify `scenario_preview=loaded`, the selected Route, `result=PASS`, and exit code `0`. Use `--expect-no-map` for a fixture with a Route that cannot load, and `--scenario-edit-roundtrip` for save and reopen on a temporary Scenario copy. Use `scenario-lifecycle` for the App's open, history, reload, and Save ordering.

| Verification goal | Commands after `kme-cli.exe debug` |
| --- | --- |
| Map and Scenario loading | `load-map`, `load-scenario`, `scenario-lifecycle`, `open-bench` |
| Tables, diagnostics, and input | `table-find`, `table-cache-bench`, `diagnostics-popup-bench`, `signal-aspect-columns`, `touch-input` |
| Canvas rendering and scene behavior | `canvas-export`, `plan-bench`, `scene3d-bench`, `scene-loader-contract`, `scene-camera-transfer` |
| Source identity and insertion | `source-anchors`, `auto-insert-diagnostics`, `sparse-new-element`, `insert-edit`, `new-element-edit` |
| Edit lifecycle and linked edits | `edit-roundtrip`, `edit-bench`, `distance-edit-batch`, `own-track-edit`, `other-track-edit`, `other-track-key-edit`, `repeater-edit-batch`, `repeater-key-edit`, `section-edit-batch` |
| Statement and list edits | `station-list-edit`, `station-put-margin-edit`, `curve-parameter-edit`, `legacy-fog-edit`, `pretrain-edit`, `light-edit` |
| Include and resource workflows | `include-delete`, `include-replace`, `include-import-create`, `resource-list-replace`, `resource-list-insert`, `fresh-resource-list-workflow` |
| Creation and persistence | `new-file-wizard`, `new-project`, `scenario-create`, `creator-message`, `settings-persistence` |

Use `light-edit` to cover the Preview-to-Edit metadata merge, changes to existing Light declarations, and wizard creation for missing kinds.

## Select fixtures and interpret results

- Use fixtures for deterministic edit checks. Use a real route for explicitly scoped load, resource, or scale checks. Prefer preview, memory Apply, and Reset. Use a disposable route copy with relative dependencies intact for `--commit`, which leaves validated edits on disk. Compare physical source bytes or hashes and verify reload when testing writeback.
- `new-file-wizard` and `scenario-create` need a new target below `tests/`. The wizard preflights its fixed resource targets. `scenario-create` also needs an existing Map via `--route`. `new-project` creates its fixture under an existing directory. Use a dedicated existing `--output-dir` for `canvas-export` and a Map with stations and a readable X-format Structure model.
- `resource-list-replace` opens the Win32 file picker to select another valid Structure List and applies in memory. `resource-list-insert` takes `--kind structure` or `--kind signal`. Run `include-import-create` on a writable fixture because it creates a temporary child next to the supplied Map.
- For App-based diagnostics, create the required ImGui and ImPlot contexts and disable ImGui INI writes. Use the existing diagnostic helpers.
- Check the exit code, stage markers, counts, and final report outcome. Record the manual GUI checks required for visual or interaction claims.
- Compare benchmarks on the same route, arguments, build, and load profile. Report median and p95 and keep the original budget. For `edit-bench` use three sequential processes per scene state with the same repeat count. Timing starts after the initial model load, reports inclusive stages, and Save uses independent temporary copies. Use `--profile-stages` in `plan-bench` or `scene3d-bench` for stage analysis. Benchmark CPU frame times, GPU stage intervals, and the GUI scene FPS report different measurements.
