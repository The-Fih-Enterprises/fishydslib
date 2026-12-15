#ifndef DC_SHARD_MANAGER_H
#define DC_SHARD_MANAGER_H

/**
 * @file dc_shard_manager.h
 * @brief Multi-shard Discord Gateway v10 orchestrator with max_concurrency pacing.
 */

#include <stddef.h>
#include <stdint.h>
#include "core/dc_status.h"
#include "core/dc_runtime.h"
#include "gw/dc_gateway.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct dc_shard_manager dc_shard_manager_t;

typedef void (*dc_shard_event_callback_t)(uint32_t shard_id,
                                          const char* event_name,
                                          const char* event_data,
                                          void* user_data);

typedef void (*dc_shard_state_callback_t)(uint32_t shard_id,
                                          dc_gateway_state_t state,
                                          void* user_data);

typedef struct {
    const char* token;
    const char* gateway_url;
    uint32_t intents;
    uint32_t shard_count;       /**< Total shards (>= 1) */
    uint32_t max_concurrency;   /**< Discord session_start_limit.max_concurrency (default 1) */
    uint32_t large_threshold;
    const char* user_agent;
    dc_gateway_compress_mode_t compress_mode;
    dc_shard_event_callback_t event_callback;
    dc_shard_state_callback_t state_callback;
    void* user_data;
} dc_shard_manager_config_t;

dc_status_t dc_shard_manager_create(const dc_shard_manager_config_t* config,
                                    dc_shard_manager_t** out_manager);
void dc_shard_manager_free(dc_shard_manager_t* manager);

dc_status_t dc_shard_manager_start(dc_shard_manager_t* manager);
dc_status_t dc_shard_manager_stop(dc_shard_manager_t* manager);
dc_status_t dc_shard_manager_process(dc_shard_manager_t* manager, uint32_t timeout_ms);

uint32_t dc_shard_manager_count(const dc_shard_manager_t* manager);
dc_gateway_client_t* dc_shard_manager_get(dc_shard_manager_t* manager, uint32_t shard_id);

/**
 * @brief Attach a multi-core `dc_runtime_t` to dispatch incoming gateway events
 *        off the WebSocket I/O thread with per-shard affinity ordering.
 *        Pass NULL to revert to synchronous inline callback dispatch.
 */
dc_status_t dc_shard_manager_set_runtime(dc_shard_manager_t* manager, dc_runtime_t* runtime);

/**
 * @brief Query the last measured Gateway WebSocket Heartbeat RTT (ms) for a shard.
 */
uint32_t dc_shard_manager_latency_ms(const dc_shard_manager_t* manager, uint32_t shard_id);

#ifdef __cplusplus
}
#endif

#endif /* DC_SHARD_MANAGER_H */
