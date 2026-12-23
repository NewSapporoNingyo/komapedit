/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#pragma once

#include <atomic>
#include <cstddef>
#include <future>
#include <type_traits>
#include <utility>

namespace kme::maploader::detail {

inline constexpr std::size_t k_max_parallel_maploader_tasks = 32;
inline std::atomic<std::size_t> g_active_maploader_tasks{0};

inline bool try_acquire_maploader_task_slot() noexcept {
    auto active = g_active_maploader_tasks.load(std::memory_order_relaxed);
    while (active < k_max_parallel_maploader_tasks) {
        if (g_active_maploader_tasks.compare_exchange_weak(
                active, active + 1, std::memory_order_acq_rel,
                std::memory_order_relaxed)) {
            return true;
        }
    }
    return false;
}

inline void release_maploader_task_slot() noexcept {
    g_active_maploader_tasks.fetch_sub(1, std::memory_order_acq_rel);
}

template <typename Function>
auto launch_bounded_maploader_task(Function&& function)
    -> std::future<std::invoke_result_t<std::decay_t<Function>&>> {
    using Task = std::decay_t<Function>;
    using Result = std::invoke_result_t<Task&>;
    auto task = [function = Task(std::forward<Function>(function))]() mutable -> Result {
        return function();
    };
    if (!try_acquire_maploader_task_slot()) {
        return std::async(std::launch::deferred, std::move(task));
    }
    struct Slot {
        bool owned = true;
        Slot() = default;
        Slot(Slot&& other) noexcept : owned(std::exchange(other.owned, false)) {}
        ~Slot() { if (owned) release_maploader_task_slot(); }
    };
    return std::async(std::launch::async,
        [slot = Slot{}, task = std::move(task)]() mutable -> Result {
            const Slot running(std::move(slot));
            return task();
        });
}

} // namespace kme::maploader::detail
