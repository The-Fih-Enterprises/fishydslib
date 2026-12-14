#ifndef DC_HTTP_POOL_H
#define DC_HTTP_POOL_H

/**
 * @file dc_http_pool.h
 * @brief High-throughput async multiplexed HTTP/2+3 pool built on curl_multi.
 *
 * Unlike synchronous `dc_http_client_execute` (1 blocking request at a time),
 * `dc_http_pool_t` multiplexes dozens/hundreds of concurrent Discord REST
 * requests over pooled HTTP/2+TLS connections with shared DNS/SSL caches and
 * reusable CURL easy handles.
 */

#include <stddef.h>
#include <stdint.h>
#include "core/dc_status.h"
#include "http/dc_http.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct dc_http_pool dc_http_pool_t;

typedef void (*dc_http_pool_complete_fn)(uint64_t request_id,
                                         dc_status_t status,
                                         const dc_http_response_t* response,
                                         void* userdata);

typedef struct {
    size_t max_concurrent;       /**< Max in-flight requests (default 64) */
    size_t max_host_connections; /**< Max TCP/QUIC connections per host (default 8) */
    int enable_http2;            /**< Enable HTTP/2 multiplexing over TLS (default 1) */
    int enable_http3;            /**< Attempt HTTP/3 where supported by libcurl (default 0) */
    uint32_t connect_timeout_ms; /**< Default connect timeout (default 10000ms) */
} dc_http_pool_config_t;

dc_status_t dc_http_pool_create(const dc_http_pool_config_t* config, dc_http_pool_t** out_pool);
void dc_http_pool_free(dc_http_pool_t* pool);

/**
 * @brief Submit an HTTP request asynchronously into the multiplexed pool.
 *
 * The request buffers are copied into the slot's arena/storage so the caller
 * may free `request` immediately after `dc_http_pool_submit` returns.
 */
dc_status_t dc_http_pool_submit(dc_http_pool_t* pool,
                                const dc_http_request_t* request,
                                dc_http_pool_complete_fn on_complete,
                                void* userdata,
                                uint64_t* out_request_id);

/**
 * @brief Cancel an in-flight request by ID (invokes no completion callback).
 */
dc_status_t dc_http_pool_cancel(dc_http_pool_t* pool, uint64_t request_id);

/**
 * @brief Drive non-blocking socket I/O and dispatch completed callbacks.
 * @param timeout_ms Maximum time to wait in curl_multi_poll (0 for non-blocking).
 * @param out_completed Optional count of requests completed in this call.
 */
dc_status_t dc_http_pool_poll(dc_http_pool_t* pool, uint32_t timeout_ms, size_t* out_completed);

/**
 * @brief Query current number of in-flight requests in the pool.
 */
size_t dc_http_pool_in_flight(const dc_http_pool_t* pool);

#ifdef __cplusplus
}
#endif

#endif /* DC_HTTP_POOL_H */
