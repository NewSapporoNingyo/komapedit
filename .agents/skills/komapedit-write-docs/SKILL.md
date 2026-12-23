---
name: komapedit-write-docs
description: Create or synchronize komapedit project documentation from current source behavior and repository policy. Use for documentation-only tasks, five-language developer guide updates, README or AI workflow documentation, TODO status changes, AGENTS.md maintenance, or documenting a completed code change.
---

# Komapedit Documentation

## Choose the document owner

- `README.md` and `docs/README_*.md` cover setup, features, syntax support, and limitations. `docs/user-manual*.md` covers GUI operations, CLI examples, and exports.
- `TODO.md`: unfinished work only; move completed items to `docs/TODO_done.md`.
- Developer guides cover setup, architecture, the source map, and validation. Use [docs/dev.md](../../../docs/dev.md) as the baseline. Update [Simplified Chinese](../../../docs/dev_zhcn.md), [Traditional Chinese](../../../docs/dev_zhtr.md), [Japanese](../../../docs/dev_jp.md), and [Korean](../../../docs/dev_ko.md) in the same change.
- `docs/ai-dev*.md` guides people operating AI coding tools. Keep the same five languages aligned for the README, user manual, and AI guide.
- `AGENTS.md` holds cross-session rules, skill discovery, and mandatory triggers. Put task-specific procedures in the relevant skill.
- `.agents/skills/*`: reusable AI execution workflows.
- `.agents/memories/*`: durable historical lessons and archived task evidence; never current specification.

Do not duplicate the same detailed workflow across several owners. Link to the authoritative document instead.

Komapedit-only skills and distilled memories belong in the repository's `.agents/skills` and `.agents/memories` trees. Keep user-level Codex skills and memories for genuinely cross-project guidance. When a global registry mixes projects, extract only shareable, durable conclusions that still match current source; never copy the mixed registry wholesale. Raw rollout summaries may be kept only in the Git-ignored `.agents/memories/rollout-summaries/` archive and must not enter a commit.

## Establish facts

1. Read the current implementation, tests, CMake/build scripts, and `TODO.md` relevant to each statement.
2. Use current code as the behavior source. Use Git history and memories to understand intent, not to override current code.
3. Identify the editions in scope and the corresponding sections, tables, and examples.
4. Confirm whether the task is documentation-only. Do not modify source or run unrelated builds in a doc-only task.
5. For source maps and command inventories, compare `rg --files` and the owning CMake target/source lists with current option parsing, dispatch, and usage text. Do not infer current modules or CLI modes from an older guide alone.

## Edit surgically

1. Change only statements affected by the task. Preserve established terminology and link style.
2. Match the meaning of each affected section and use the terminology of its language.
3. Update affected links and routing instructions when a document, skill, or memory moves. Describe each skill's scope and triggers in its `SKILL.md` frontmatter.
4. Preserve UTF-8 without BOM and each file's existing line-ending policy. Do not introduce mixed endings or mojibake.
5. Do not describe planned work as implemented or historical behavior as a current guarantee.
6. Keep exhaustive volatile lists out of `AGENTS.md`; point to source, `TODO.md`, or the appropriate detailed guide.
7. To avoid confusion with "railway route maps", avoid referring to `TODO.md` as a "roadmap" (also “路线图” in Chinese).

## Validate documentation

1. Run `git diff --check` on tracked documents.
2. Check relative links, referenced paths, headings, code fences, and command names.
3. Reconcile changed source-map entries against the current tracked inventory/CMake owners and changed CLI examples against the live parser/dispatch source.
4. Compare changed developer guide sections across all five editions. Check the corresponding tables, row counts, and status wording in each document family in scope.
5. For skill changes, follow [documentation sync validation](../komapedit-doc-sync-validation/SKILL.md) to check discovery, metadata, and affected references.
6. Inspect ignored documents directly if the user placed them in scope; Git status cannot prove their contents.
7. For AI-asset migration, verify project ownership from content, classify raw summaries by normalized header `cwd`, compare same-name files before copying, and confirm ignored archives remain ignored. If external mixed registries need cleanup, use their managed update mechanism rather than treating the project copy as physical deletion.
8. Skip compilation for pure prose changes unless the documentation changes a command that should be smoke-tested; honor an explicit no-build boundary.

## Report scope

State which facts and language editions were synchronized, which checks were performed, and whether a build or tests ran.
