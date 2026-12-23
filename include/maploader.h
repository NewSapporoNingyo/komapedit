/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "maploader_snapshot.h"

#if defined(_WIN32)
#  if defined(MAPLOADER_EXPORTS)
#    define KV_API __declspec(dllexport)
#  elif defined(MAPLOADER_RUNTIME_DISPATCH)
#    define KV_API
#  else
#    define KV_API __declspec(dllimport)
#  endif
#else
#  define KV_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*KvLogCallback)(const char* message);

KV_API void kv_set_log_callback(KvLogCallback callback);

/* Returns KV_MAPLOADER_API_VERSION. The bundled executable requires an exact
   match and never falls back to a legacy transport. */
KV_API uint32_t kv_api_version(void);

#define KV_LOAD_PREVIEW (1u << 0)
#define KV_LOAD_EDIT_METADATA (1u << 1)

/* Lightweight BVE file-kind probe reading only the first bytes of the file.
   Returns one of KV_FILE_KIND_*. Missing or unreadable files report
   KV_FILE_KIND_UNKNOWN so the regular loader can report its own error. */
#define KV_FILE_KIND_UNKNOWN 0
#define KV_FILE_KIND_MAP 1
#define KV_FILE_KIND_SCENARIO 2
KV_API int kv_probe_file_kind(const char* path);

/* One Route candidate of a BVE Scenario file. route_text is the original
   relative-path text as written (without any weight suffix); resolved_path is
   the absolute normalized path of an existing regular target file. Map syntax
   is checked by the map loader. Both strings are UTF-8 and owned by the
   returned block. */
typedef struct KvScenarioRouteCandidate {
    const char* route_text;
    const char* resolved_path;
} KvScenarioRouteCandidate;

/* Resolves every Route candidate of a BVE Scenario file per the official
   Scenario schema, validating the header, comments, weighted-candidate
   syntax, relative resolution against the Scenario directory, and target
   existence. Stores the candidate count (always >= 1) in *out_count and
   returns one allocated block holding the array and all strings. Release it
   exactly once with kv_free_scenario_candidates(). Returns NULL on failure;
   inspect kv_get_last_error() for the reason. */
KV_API const KvScenarioRouteCandidate* kv_resolve_scenario_routes(
    const char* scenario_path, uint64_t* out_count);

/* Releases a block returned by kv_resolve_scenario_routes(). Passing NULL is
   allowed. */
KV_API void kv_free_scenario_candidates(const KvScenarioRouteCandidate* candidates);

/* Parses a BVE Scenario file into an immutable, independently owned typed
   snapshot. Route and Vehicle paths retain their original relative UTF-8
   source text. An empty Vehicle value emits a warning and retains its presence
   bit with zero candidates. This call validates Scenario syntax without requiring
   Route targets to exist. Pass KV_SCENARIO_SNAPSHOT_VERSION and release a non-NULL
   result exactly once with kv_free_scenario_snapshot(). */
KV_API const KvScenarioSnapshot* kv_load_scenario_snapshot(
    const char* scenario_path, uint32_t version);

/* Releases a snapshot returned by kv_load_scenario_snapshot(). Passing NULL
   is allowed. */
KV_API void kv_free_scenario_snapshot(const KvScenarioSnapshot* snapshot);

/* Writes a Scenario draft directly to scenario_path. The expected source hash
   is compared with the current on-disk bytes before any replacement. Existing
   Route fields require at least one candidate. Vehicle accepts zero or more
   candidates in supplied order; zero clears an existing value, and a nonempty
   array creates a missing Vehicle field. Missing Route fields remain absent.
   Scalar fields may be inserted when a non-empty value
   is supplied. On success a newly parsed v2 snapshot is returned and must be
   released with kv_free_scenario_snapshot(). On failure NULL is returned and
   kv_get_last_error() contains an English diagnostic. */
KV_API const KvScenarioSnapshot* kv_save_scenario_document(
    const char* scenario_path, const KvScenarioEditDocument* document);

/* Returns an opaque map handle owned by the caller. Release it exactly once
   with kv_free(). KV_LOAD_PREVIEW skips source/edit metadata when
   KV_LOAD_EDIT_METADATA is not also set. */
KV_API void* kv_load_map_ex(const char* path, double unit_distance, unsigned flags);

/* Regenerates regular geometry in-place. Invalidates previously borrowed
   Map snapshot views, edit-target views, and the separate 3D scene cache. */
KV_API int kv_generate_geometry(
    void* handle,
    double unit_distance,
    int has_arbitrary_distribution,
    double arbitrary_start,
    double arbitrary_end,
    double arbitrary_step);
/* Generates or reuses denser geometry in a separate 3D scene cache without
   changing the regular geometry buffers or parser state. Borrowed scene
   snapshot views expire on scene-cache or regular-geometry regeneration,
   replacement of the parsed context by Apply/Reset, a commit that changes
   source metadata, or handle release. Reusing an unchanged scene cache
   preserves its views. */
KV_API int kv_generate_scene_geometry(
    void* handle,
    double unit_distance,
    double min_step,
    double max_step,
    double max_angle_degrees,
    double max_chord_error);
/* Copies versioned, handle-owned typed views into caller-provided top-level
   structs. Nested memory is read-only and must never be freed by the caller. */
KV_API int kv_get_map_snapshot(void* handle, uint32_t version,
                               KvMapSnapshot* out_snapshot, uint64_t out_size);
KV_API int kv_get_scene_geometry_snapshot(void* handle, uint32_t version,
                                          KvSceneGeometrySnapshot* out_snapshot,
                                          uint64_t out_size);

/* Typed edit transport. Input views only need to remain valid for the call.
   Returned target/report views are handle-owned. Target views may be
   invalidated by another target query, an edit operation/reset, or regular
   geometry regeneration. Report views may be invalidated by an edit
   operation/reset. Both expire when the handle is freed.
   kv_edit_dry_run_typed validates; kv_edit_apply_to_memory_typed updates the
   working copy; kv_edit_apply_typed writes directly to disk; and
   kv_edit_commit_typed saves the validated working copy. Writeback preserves
   the original encoding and line endings.
   Creator-message edits use rowKind "creator.message" and the literal,
   single-line "content" field. Their inserts target a loaded Map physical
   file and follow its header's separating blank line and consecutive
   creator-message block. */
KV_API int kv_get_edit_target_typed(void* handle, KvUtf8View edit_id,
                                    KvEditTargetSnapshot* out_target,
                                    uint64_t out_size);
KV_API int kv_edit_dry_run_typed(void* handle, const KvEditBatch* batch,
                                 KvEditReportSnapshot* out_report,
                                 uint64_t out_size);
KV_API int kv_edit_apply_to_memory_typed(void* handle, const KvEditBatch* batch,
                                         KvEditReportSnapshot* out_report,
                                         uint64_t out_size);
KV_API int kv_edit_apply_typed(void* handle, const KvEditBatch* batch,
                               KvEditReportSnapshot* out_report,
                               uint64_t out_size);
KV_API int kv_edit_commit_typed(void* handle, KvEditReportSnapshot* out_report,
                                uint64_t out_size);

typedef struct KvEditReplay KvEditReplay;

/* Captures the disk baseline, stable identities, and geometry settings of an
   edit-enabled map. Creation reads the handle exclusively. The returned replay
   can then be moved to a worker, independent of the source handle. */
KV_API KvEditReplay* kv_edit_replay_create(const void* handle);

/* Replays the complete baseline-relative batch in private memory. An empty
   batch prepares the disk baseline. A validated candidate is independently
   owned by the caller and released with kv_free(). Report views belong to the
   replay until its next prepare or release. A processed validation failure
   returns a report and a null candidate. The batch views are call-scoped. */
KV_API int kv_edit_replay_prepare_typed(KvEditReplay* replay, const KvEditBatch* batch,
                                        void** out_candidate, KvEditReportSnapshot* out_report,
                                        uint64_t out_size);
KV_API void kv_edit_replay_free(KvEditReplay* replay);

/* Returns the complete decoded UTF-8 text for one parsed source file, including
   the active in-memory edit override when present. The source file must belong
   to the loaded map. Release the returned string with kv_free_string(). */
KV_API const char* kv_get_source_text(void* handle, const char* file_path);

/* Discards in-memory edited source overrides. Reparses from disk only when
   overrides exist; otherwise keeps the current context without rereading disk.
   Does not write source files. Returns nonzero on success. */
KV_API int kv_edit_reset_memory(void* handle);

/* Returns a thread-local error string owned by maploader.dll. Do not free it. */
KV_API const char* kv_get_last_error(void);

/* Releases a handle returned by kv_load_map_ex(). Passing NULL is allowed. */
KV_API void kv_free(void* handle);

/* Releases strings returned by kv_get_source_text(). Passing NULL is allowed. */
KV_API void kv_free_string(const char* text);

#ifdef __cplusplus
}
#endif
