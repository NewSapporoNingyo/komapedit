---
name: komapedit-cli-workflow
description: Use kme-cli.exe to inspect BVE Maps and Scenarios, edit map elements and resource rows, manage Scenario drafts, and export canvas PNGs in a session or single run.
---

# Komapedit CLI Workflow

## Start a session or run one command

From the repository root, use `.\build\kme-cli.exe` or `.\build_release\kme-cli.exe`. For an installed copy, run `.\kme-cli.exe` from the installation directory. The launcher uses the adjacent `komapedit.exe` and the runtime DLLs under `bin\`. Relative Map and Scenario input paths start at the shell's working directory.

- Omit the subcommand to start a session. Add a subcommand to run it once. Use `--input PATH` to open a Map or Scenario at startup in either mode. In a session, use `open PATH` or `reload` to load from disk. Set the Map sampling interval in metres with `--unit-distance M` on startup with `--input` or on `open`. The default is 25 m.
- The CLI automatically tries to load the Map for a Scenario with one Route candidate. For multiple candidates, use `scenario candidate list route` to find the zero-based index. Select it with `--route-index N` on startup or on `open`, or use `scenario select N` in the session to open a saved candidate.
- Use `--help` at any command level. Quote paths and field assignments containing spaces with double quotes.

Run these examples from the repository root. Replace `<MAP>` with a BVE Map path and `<SCENARIO>` with a Scenario path. The session example selects the first Route.

```powershell
.\build\kme-cli.exe --input "<MAP>" map info
.\build\kme-cli.exe --input "<SCENARIO>" --route-index 0
```

## Inspect the active document

- `map info` shows the Map path, dirty state, counts, sampling interval, and mileage range. `source show PATH` prints a loaded physical source from the working copy. Relative source paths start at the Map's directory.
- `element list` accepts `--kind`, `--source`, `--from`, and `--to`. Use `element show ID` to read the source and evaluated values. `element kinds [KIND]` lists typed insertion kinds and forms and can run without a Map.
- `resource list KIND` and `resource show KIND ID` accept `station`, `structure`, `signal`, `sound`, or `sound3d`.
- `scenario show` displays the current draft. Use `scenario candidate list route` or `scenario candidate list vehicle` to see candidate indexes, paths, and weights.

## Edit and save the Map and resource lists

- Use `element add KIND` or `resource add KIND`, and specify the typed fields with repeated `--field NAME=VALUE` arguments. Set `--target-file PATH` to select a physical source for insertion. For a resource row, `--before ID` chooses the row it precedes.
- Take the `editId` from the current element or resource listing. Use `element set ID` or `resource set KIND ID` with the fields to change. To remove a row, use `element delete ID` or `resource delete KIND ID`. To require a saved baseline, pass the `expectedSourceHash` reported by `element show` for the source file to `--expect-source-hash`.
- Put related changes in a UTF-8 file with one `element` or `resource` edit per line. Run `edit batch FILE` to validate them as a single transaction. Combine changes for one edit ID on one line. In a single run, put `--save` on the outer batch command to commit it. For typed fields, file references, linked Repeater insertions, and mileage resolution, use the [command-line reference](../../../docs/user-manual.md#command-line).

A single edit validates and reports a preview by default. Add `--save` to commit to disk. For example, this command previews inserting a draw-distance change at 100 m.

```powershell
.\build\kme-cli.exe --input "<MAP>" element add drawDistance.change --field distance=100 --field value=800
```

In a session, edits apply to the working copy. Use `save map` to write the Map and resource lists together, or `revert map` to restore their saved state. Save checks the disk source hashes. In the session, replace `ELEMENT_ID` with the draw-distance row's `editId` and `STATION_ID` with the ID of a station row.

```text
element list --kind drawDistance.change --from 0 --to 0
element show ELEMENT_ID
element set ELEMENT_ID --field value=800
element show ELEMENT_ID
resource list station
resource set station STATION_ID --field "comment=CLI preview"
resource show station STATION_ID
revert map
map info
exit
```

## Edit and save the Scenario

- Update scalar fields with commands such as `scenario set --field "Title=Evening service"`.
- Manage ordered candidates with `scenario candidate add KIND --path PATH`, `scenario candidate set KIND N`, and `scenario candidate delete KIND N`. Use `route` or `vehicle` for `KIND` and a zero-based index for `N`. Candidate paths are relative to the Scenario. Use `--before N` on `add` to insert ahead of an index. On `set`, supply a new `--path`, a positive `--weight`, or `--implicit-weight` to restore the default weight of 1.
- A session keeps Scenario changes in their own draft. Use `save scenario` or `revert scenario`. A single edit shows the updated draft by default and writes with `--save`. Save or revert pending Map edits before saving a change to the active Route path. The CLI saves the Scenario and then reopens the Map. If that reload fails, the Scenario file contains the saved change and the command returns `1`.
- With pending Map or Scenario changes, save or revert before `open`, `reload`, `scenario select`, or `exit`. Use `--discard` on those commands to discard the pending changes.

## Script a session or export a PNG

The version banner and `>>` prompt go to stderr in a terminal session. Results go to stdout and diagnostics to stderr. Redirected input and output use UTF-8. Query tables are tab-delimited and escape backslashes and control characters as `\\`, `\t`, `\r`, and `\n`. Feed a redirected session one command per line. It stops on the first command error and returns that status. Read `$LASTEXITCODE` immediately in PowerShell. The exit codes are `0` for success, `1` for execution failure, and `2` for usage errors. For file redirection in PowerShell, see the [user manual](../../../docs/user-manual.md#command-line).

```powershell
@('scenario candidate list route', 'map info', 'exit') | .\build\kme-cli.exe --input "<SCENARIO>" --route-index 0
$LASTEXITCODE
```

Use `export VIEW --output FILE --width W --height H` for PNG output. The `plan`, `profile`, `radius`, and `scene` views use the Map working copy. For `model`, supply a `--structure-key KEY` from the Map or a standalone `--model-path PATH`. Use `export VIEW --help` for framing options and `--overwrite` to replace an existing PNG.
