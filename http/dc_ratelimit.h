#ifndef DC_RATELIMIT_H
#define DC_RATELIMIT_H

/**
 * @file dc_ratelimit.h
 * @brief Pure, O(1) hashed Discord API v10 rate-limit state machine (Lean 4 verified).
 *
 * Implements:
 *   - Global rate limit (50 req / 1000ms default, exempting interaction callbacks)
 *   - Per-route O(1) hashed bucket table (route_hash -> bucket_hash -> remaining/reset_at_ms)
 *   - Cloudflare invalid-request shield (10,000 invalid 401/403/non-shared-429 in 600,000ms)
 *
 * This module performs no I/O or sleeping; callers (async HTTP pools, REST clients,
 * or Lean 4 FFI bindings) pass monotonic timestamps in milliseconds.
 */

#include <stddef.h>
#include <stdint.h>
#include "core/dc_status.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DC_RL_DEFAULT_GLOBAL_LIMIT         50u
#define DC_RL_DEFAULT_GLOBAL_WINDOW_MS     1000u
#define DC_RL_DEFAULT_INVALID_LIMIT        10000u
#define DC_RL_DEFAULT_INVALID_WINDOW_MS    600000u
#define DC_RL_DEFAULT_TABLE_CAPACITY       256u

typedef enum {
    DC_RL_ALLOW = 0,
    DC_RL_WAIT_GLOBAL = 1,
    DC_RL_WAIT_BUCKET = 2,
    DC_RL_WAIT_INVALID_SHIELD = 3
} dc_rl_verdict_t;

typedef struct {
    dc_rl_verdict_t verdict; /**< Allow or reason to delay */
    uint64_t wait_ms;        /**< Milliseconds to wait (0 when DC_RL_ALLOW) */
} dc_rl_decision_t;

typedef struct {
    uint64_t route_hash;
    uint64_t bucket_hash;
    uint8_t occupied;
} dc_rl_route_slot_t;

typedef struct {
    uint64_t bucket_hash;
    uint32_t limit;
    uint32_t remaining;
    uint64_t reset_at_ms;
    uint8_t occupied;
} dc_rl_bucket_slot_t;

typedef struct {
    uint32_t global_limit;
    uint32_t global_window_ms;
    uint64_t global_window_start_ms;
    uint32_t global_count;
    uint64_t global_block_until_ms;

    uint32_t invalid_limit;
    uint32_t invalid_window_ms;
    uint64_t invalid_window_start_ms;
    uint32_t invalid_count;
    uint64_t invalid_block_until_ms;

    dc_rl_route_slot_t* routes;
    dc_rl_bucket_slot_t* buckets;
    size_t table_capacity; /**< Always a power of two */
    size_t table_mask;
} dc_rl_engine_t;

dc_status_t dc_rl_engine_init(dc_rl_engine_t* engine,
                              uint32_t global_limit,
                              uint32_t global_window_ms,
                              uint32_t invalid_limit,
                              uint32_t invalid_window_ms,
                              size_t table_capacity);

void dc_rl_engine_free(dc_rl_engine_t* engine);

/**
 * @brief Evaluate whether a request may be dispatched at `now_ms`, and if allowed,
 *        reserve its global + bucket budget atomically.
 */
dc_rl_decision_t dc_rl_engine_acquire(dc_rl_engine_t* engine,
                                      uint64_t route_hash,
                                      int is_interaction,
                                      uint64_t now_ms);

/**
 * @brief Update bucket, global, and invalid-request state from a Discord HTTP response.
 *
 * @param route_hash      FNV-1a hash of normalized route + major parameter
 * @param bucket_hash     FNV-1a hash of X-RateLimit-Bucket header (0 if absent)
 * @param http_status     HTTP response status code
 * @param has_rl_headers  Non-zero if X-RateLimit-Limit/Remaining/Reset-After were present
 * @param limit           Parsed X-RateLimit-Limit
 * @param remaining       Parsed X-RateLimit-Remaining
 * @param reset_after_ms  Parsed X-RateLimit-Reset-After (or retry_after) in ms
 * @param is_global_429   Non-zero if 429 response indicated global scope
 * @param is_shared_429   Non-zero if 429 response indicated shared scope (exempt from invalid limit)
 * @param now_ms          Current monotonic timestamp in ms
 */
dc_status_t dc_rl_engine_record(dc_rl_engine_t* engine,
                                uint64_t route_hash,
                                uint64_t bucket_hash,
                                long http_status,
                                int has_rl_headers,
                                uint32_t limit,
                                uint32_t remaining,
                                uint64_t reset_after_ms,
                                int is_global_429,
                                int is_shared_429,
                                uint64_t now_ms);

#ifdef __cplusplus
}
#endif

#endif /* DC_RATELIMIT_H */
