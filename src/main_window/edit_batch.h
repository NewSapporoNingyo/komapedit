/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#pragma once

#include "kme.h"
#include "maploader_snapshot.h"

struct TypedEditBatchStorage {
    std::vector<KvEditChange> changes;
    std::vector<KvEditField> fields;

    KvEditBatch view() const {
        return {changes.data(), static_cast<std::uint64_t>(changes.size()),
                fields.data(), static_cast<std::uint64_t>(fields.size())};
    }
};

TypedEditBatchStorage typed_edit_batch(const MapEditLedger& inputs);
