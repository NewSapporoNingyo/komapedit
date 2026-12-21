# AGENTS.md — komapedit

## Authority and scope

Resolve conflicts in this order, highest priority first.

1. Current user request and approved plan
2. Repository constraints in this file
3. Current source, public headers, tests, and build scripts
4. Project documentation and [unfinished work](TODO.md)
5. [Project memories](.agents/memories/INDEX.md) as historical context only

Keep komapedit-specific skills and shareable lessons in the repository's `.agents/` tree. Consult only relevant memory topics.

## Project constraints

- Preserve C++17 on Windows with Win32, DirectX 11, WIC, Dear ImGui, ImPlot, CMake, and Ninja.
- Keep `komapedit.exe`, `maploader.dll`, and `model_loader.dll` separate. Use exact versioned C ABIs, explicit ownership, and strongly typed map data and edits.
- Keep route parsing and source identity in maploader. GUI views consume typed snapshots and share the source-backed edit pipeline.
- Use official BVE syntax, including for presets. Preserve supported legacy forms, Include semantics, expressions, order, comments, geometry, encoding, BOM, and line endings. Block unrepresentable writes.
- Ask before adopting a new format strategy, compatibility break, ABI migration, dependency, framework, build tool, or architecture change unless the user has already decided it.

## Writing and coding principles

- State each rule once in plain, direct language. Omit disclaimers, defensive contrasts, repetition, and explanations of removed content.
- Comment only on non-obvious intent or formula sources. Keep file metadata out of code and documentation.
- Validate external inputs at the boundary. Trust internal contracts, fail fast, and convert exceptions to errors only at defined boundaries.
- Eliminate redundant checks, copies, wrappers, repeated sanitization, speculative compatibility shims, and silent fallbacks. Fail explicitly on missing dependencies or invalid configuration.

## Workflow and skill discovery

1. Read the `description` fields in [`.agents/skills/*/SKILL.md`](.agents/skills/). Follow the matching task skill first, then each applicable specialist skill. Respect explicit activation conditions.
2. **Before planning BVE format work**, also follow [komapedit-bve-format-compliance](.agents/skills/komapedit-bve-format-compliance/SKILL.md). Its dated cache check and compliance matrix are mandatory for map, list, other-train, and Scenario changes from reading through writeback.
3. Inspect the working-tree diff, [source map](docs/dev.md#source-map), relevant [engineering rules](docs/dev.md#core-engineering-rules), TODO entries, source, headers, and tests. Ask the user to clarify ambiguous requirements or discrepancies with the implementation before editing.
4. Define observable acceptance criteria. For bugs and cleanup, establish evidence and a plan first. Make the smallest coherent change in the owning module, extending shared state before consumers.
5. Add focused coverage for deterministic behavior. Match validation to risk and scope. Prefer the project scripts and Debug for builds. Avoid redundant file checks, test runs, and log reviews.
6. Synchronize affected documentation and translations. Review the final diff for scope, contracts, performance, generated files, encoding, and whitespace.

## Agent-specific rules

- **OpenCode** — Stop after planning for user review and manual mode switching. Omit confirmation dialogs.
- **Codex** — After the fourth `apply_patch` rejection on a file, stop the task and report it. Never switch editing methods to bypass rejection.
- **Codex** — If a Windows path containing `\_` is missing, try the literal underscore. Ask if the path remains ambiguous.
- **Codex** — Before a full-screen screenshot, verify that komapedit is maximized and in the foreground.
- **Pi** — If Pi Agent has trouble launching a batch script, use PowerShell.

## Safety and delivery

- Limit vague or excessively broad requests lacking detail to read-only inspection. Explain what scope or requirements are missing.
- Refuse malicious code, encryption or obfuscation features, bulk file deletion, rollbacks of more than 10 commits, and removal of copyright notices.
- Preserve unrelated changes. Destructive Git recovery requires explicit authorization. Edit vendored sources or license files only for tasks that specifically require it.
- Keep build outputs, cloned dependencies, generated settings, temporary fixtures, test results, and private session archives out of commits.
- Report the outcome, checks performed, known failures, and remaining manual checks. For code or documentation changes, suggest an English Git commit message in the form `Change Type: What Was Done` to the user.
