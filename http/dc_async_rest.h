#ifndef DC_ASYNC_REST_H
#define DC_ASYNC_REST_H

/**
 * @file dc_async_rest.h
 * @brief Non-blocking, multi-core Discord API v10 Async REST reactor.
 *
 * Combines a dedicated background HTTP/2+3 `dc_http_pool_t` I/O reactor thread,
 * the Lean 4 verified O(1) `dc_rl_engine_t` rate-limit engine, automatic 429 retry
 * scheduling without blocking other routes, and optional off-thread completion
 * dispatch onto a multi-core `dc_runtime_t`.
 */

#include <stddef.h>
#include <stdint.h>
#include "core/dc_status.h"
#include "core/dc_runtime.h"
#include "http/dc_rest.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct dc_async_rest dc_async_rest_t;

typedef void (*dc_async_rest_callback_t)(uint64_t request_id,
                                         dc_status_t status,
                                         const dc_rest_response_t* response,
                                         void* userdata);

typedef struct {
    const char* token;                  /**< Bot or OAuth token */
    dc_http_auth_type_t auth_type;      /**< DC_HTTP_AUTH_BOT or DC_HTTP_AUTH_BEARER */
    const char* user_agent;             /**< Optional explicit User-Agent */
    uint32_t timeout_ms;                /**< Default per-request timeout in ms (default 30000) */
    uint32_t max_retries;               /**< Max 429 retries per request (default 2) */
    size_t max_concurrent;              /**< Max concurrent HTTP/2+3 streams (default 64) */
    int enable_http2;                   /**< Enable HTTP/2 multiplexing (default 1) */
    int enable_http3;                   /**< Attempt HTTP/3 where supported (default 0) */
    uint32_t global_rate_limit_per_sec; /**< Global rate limit cap (default 50) */
    uint32_t global_window_ms;          /**< Global window in ms (default 1000) */
    uint32_t invalid_request_limit;     /**< Cloudflare invalid-request shield cap (default 10000) */
    uint32_t invalid_request_window_ms; /**< Invalid-request window in ms (default 600000) */
    dc_runtime_t* callback_runtime;     /**< Optional multi-core runtime for completion callbacks */
} dc_async_rest_config_t;

dc_status_t dc_async_rest_create(const dc_async_rest_config_t* config,
                                 dc_async_rest_t** out_client);
void dc_async_rest_free(dc_async_rest_t* client);

/**
 * @brief Enqueue a Discord REST request asynchronously (returns immediately).
 *
 * Copies the request payload/headers internally so the caller can free `request`
 * right after submission. `affinity_key` (e.g. channel_id or guild_id) routes the
 * completion callback to a deterministic worker core when `callback_runtime` is set.
 */
dc_status_t dc_async_rest_submit(dc_async_rest_t* client,
                                 const dc_rest_request_t* request,
                                 uint64_t affinity_key,
                                 dc_async_rest_callback_t callback,
                                 void* userdata,
                                 uint64_t* out_request_id);

/**
 * @brief Cancel a queued or in-flight async REST request (suppresses its callback).
 */
dc_status_t dc_async_rest_cancel(dc_async_rest_t* client, uint64_t request_id);

/**
 * @brief Query the number of queued + in-flight async REST requests.
 */
size_t dc_async_rest_pending(const dc_async_rest_t* client);

#ifdef __cplusplus
}
#endif

#endif /* DC_ASYNC_REST_H */
