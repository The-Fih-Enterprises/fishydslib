#ifndef DC_RUNTIME_H
#define DC_RUNTIME_H

/**
 * @file dc_runtime.h
 * @brief Multi-core affinity-sharded async worker runtime with per-worker bump arenas.
 *
 * Distributes Discord event parsing, command handlers, and async callbacks across
 * all hardware CPU cores while preserving strict per-guild/per-channel FIFO ordering
 * via deterministic affinity sharding (`dc_runtime_submit_sharded`).
 */

#include <stddef.h>
#include <stdint.h>
#include "core/dc_status.h"
#include "core/dc_arena.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct dc_runtime dc_runtime_t;
typedef struct dc_future dc_future_t;

/**
 * @brief Worker task callback receiving a thread-local reusable bump arena.
 */
typedef void (*dc_task_fn_t)(void* arg, dc_arena_t* worker_arena, uint32_t worker_id);

/**
 * @brief Async value-producing task callback for `dc_runtime_submit_future`.
 */
typedef dc_status_t (*dc_future_fn_t)(void* arg, dc_arena_t* worker_arena,
                                      uint32_t worker_id, uintptr_t* out_value);

typedef struct {
    uint32_t worker_count;      /**< Number of OS worker threads (0 = auto hardware core count) */
    size_t queue_capacity;      /**< Per-worker task ring capacity (default 4096) */
    size_t worker_arena_bytes;  /**< Thread-local arena block size per worker (default 64 KiB) */
} dc_runtime_config_t;

typedef struct {
    uint32_t worker_count;
    uint64_t submitted_tasks;
    uint64_t completed_tasks;
    uint64_t in_flight_tasks;
} dc_runtime_stats_t;

uint32_t dc_runtime_hardware_cores(void);

/**
 * @brief Deterministic affinity mapping: maps a Discord snowflake/guild key to [0, worker_count).
 */
uint32_t dc_runtime_worker_for_key(uint64_t shard_key, uint32_t worker_count);

dc_status_t dc_runtime_create(const dc_runtime_config_t* config, dc_runtime_t** out_rt);
void dc_runtime_free(dc_runtime_t* rt);

/**
 * @brief Submit a stateless task across worker cores (round-robin).
 */
dc_status_t dc_runtime_submit(dc_runtime_t* rt, dc_task_fn_t fn, void* arg);

/**
 * @brief Submit an affinity-pinned task (strict FIFO per shard_key, parallel across keys).
 */
dc_status_t dc_runtime_submit_sharded(dc_runtime_t* rt, uint64_t shard_key,
                                      dc_task_fn_t fn, void* arg);

/**
 * @brief Submit an async task returning a waitable/pollable future handle.
 */
dc_status_t dc_runtime_submit_future(dc_runtime_t* rt, uint64_t shard_key,
                                     dc_future_fn_t fn, void* arg,
                                     dc_future_t** out_future);

int dc_future_is_ready(const dc_future_t* future);
dc_status_t dc_future_wait(dc_future_t* future, uint32_t timeout_ms);
dc_status_t dc_future_result(const dc_future_t* future, dc_status_t* out_status, uintptr_t* out_value);
void dc_future_free(dc_future_t* future);

/**
 * @brief Block until all currently submitted tasks have completed across all workers.
 */
dc_status_t dc_runtime_drain(dc_runtime_t* rt);

uint32_t dc_runtime_worker_count(const dc_runtime_t* rt);
dc_status_t dc_runtime_stats(const dc_runtime_t* rt, dc_runtime_stats_t* out_stats);

#ifdef __cplusplus
}
#endif

#endif /* DC_RUNTIME_H */
