/**
 * @file dc_shard_manager.c
 * @brief Multi-shard Discord Gateway v10 orchestrator implementation.
 */

#include "dc_shard_manager.h"
#include "core/dc_alloc.h"
#include "core/dc_platform.h"
#include "core/dc_string.h"
#include <string.h>

#define DC_SHARD_IDENTIFY_BUCKET_MS 5500ULL

typedef struct {
    dc_shard_manager_t* manager;
    uint32_t shard_id;
    dc_gateway_client_t* client;
    int connect_started;
} dc_shard_slot_t;

struct dc_shard_manager {
    dc_shard_slot_t* shards;
    uint32_t shard_count;
    uint32_t max_concurrency;
    dc_string_t gateway_url;
    dc_shard_event_callback_t event_callback;
    dc_shard_state_callback_t state_callback;
    void* user_data;
    dc_runtime_t* runtime;
    int running;
    uint64_t next_bucket_start_ms;
    uint32_t bucket_cursor;
};

typedef struct {
    dc_shard_event_callback_t callback;
    void* user_data;
    uint32_t shard_id;
    char* event_name;
    char* event_data;
} dc_shard_async_event_t;

static void dc_shard_async_event_worker(void* arg, dc_arena_t* worker_arena, uint32_t worker_id) {
    (void)worker_arena;
    (void)worker_id;
    dc_shard_async_event_t* ev = (dc_shard_async_event_t*)arg;
    if (!ev) return;
    if (ev->callback) {
        ev->callback(ev->shard_id, ev->event_name, ev->event_data, ev->user_data);
    }
    dc_free(ev->event_name);
    dc_free(ev->event_data);
    dc_free(ev);
}

static void dc_shard_event_trampoline(const char* event_name,
                                      const char* event_data,
                                      void* userdata) {
    dc_shard_slot_t* slot = (dc_shard_slot_t*)userdata;
    if (!slot || !slot->manager || !slot->manager->event_callback) return;

    if (slot->manager->runtime) {
        dc_shard_async_event_t* ev = (dc_shard_async_event_t*)dc_calloc(1u, sizeof(dc_shard_async_event_t));
        if (ev) {
            ev->callback = slot->manager->event_callback;
            ev->user_data = slot->manager->user_data;
            ev->shard_id = slot->shard_id;
            size_t nlen = event_name ? strlen(event_name) : 0u;
            size_t dlen = event_data ? strlen(event_data) : 0u;
            ev->event_name = (char*)dc_alloc(nlen + 1u);
            ev->event_data = (char*)dc_alloc(dlen + 1u);
            if (ev->event_name && ev->event_data) {
                if (nlen > 0u) memcpy(ev->event_name, event_name, nlen);
                ev->event_name[nlen] = '\0';
                if (dlen > 0u) memcpy(ev->event_data, event_data, dlen);
                ev->event_data[dlen] = '\0';
                if (dc_runtime_submit_sharded(slot->manager->runtime,
                                              (uint64_t)slot->shard_id,
                                              dc_shard_async_event_worker,
                                              ev) == DC_OK) {
                    return;
                }
            }
            dc_free(ev->event_name);
            dc_free(ev->event_data);
            dc_free(ev);
        }
    }

    slot->manager->event_callback(slot->shard_id, event_name, event_data,
                                  slot->manager->user_data);
}

static void dc_shard_state_trampoline(dc_gateway_state_t state, void* userdata) {
    dc_shard_slot_t* slot = (dc_shard_slot_t*)userdata;
    if (!slot || !slot->manager || !slot->manager->state_callback) return;
    slot->manager->state_callback(slot->shard_id, state, slot->manager->user_data);
}

dc_status_t dc_shard_manager_create(const dc_shard_manager_config_t* config,
                                    dc_shard_manager_t** out_manager) {
    if (!config || !out_manager) return DC_ERROR_NULL_POINTER;
    *out_manager = NULL;
    if (!config->token || config->token[0] == '\0' || config->shard_count == 0u) {
        return DC_ERROR_INVALID_PARAM;
    }

    dc_shard_manager_t* mgr = (dc_shard_manager_t*)dc_calloc(1u, sizeof(dc_shard_manager_t));
    if (!mgr) return DC_ERROR_OUT_OF_MEMORY;

    mgr->shard_count = config->shard_count;
    mgr->max_concurrency = config->max_concurrency > 0u ? config->max_concurrency : 1u;
    mgr->event_callback = config->event_callback;
    mgr->state_callback = config->state_callback;
    mgr->user_data = config->user_data;

    const char* gw_url = (config->gateway_url && config->gateway_url[0] != '\0')
                             ? config->gateway_url
                             : "wss://gateway.discord.gg/";
    dc_status_t st = dc_string_init_from_cstr(&mgr->gateway_url, gw_url);
    if (st != DC_OK) {
        dc_free(mgr);
        return st;
    }

    mgr->shards = (dc_shard_slot_t*)dc_calloc(config->shard_count, sizeof(dc_shard_slot_t));
    if (!mgr->shards) {
        dc_string_free(&mgr->gateway_url);
        dc_free(mgr);
        return DC_ERROR_OUT_OF_MEMORY;
    }

    for (uint32_t i = 0; i < config->shard_count; i++) {
        dc_shard_slot_t* slot = &mgr->shards[i];
        slot->manager = mgr;
        slot->shard_id = i;

        dc_gateway_config_t gcfg;
        memset(&gcfg, 0, sizeof(gcfg));
        gcfg.token = config->token;
        gcfg.intents = config->intents;
        gcfg.shard_id = i;
        gcfg.shard_count = config->shard_count;
        gcfg.large_threshold = config->large_threshold;
        gcfg.user_agent = config->user_agent;
        gcfg.compress_mode = config->compress_mode;
        gcfg.enable_compression = (config->compress_mode != DC_GATEWAY_COMPRESS_NONE) ? 1 : 0;
        gcfg.event_callback = dc_shard_event_trampoline;
        gcfg.state_callback = dc_shard_state_trampoline;
        gcfg.user_data = slot;

        st = dc_gateway_client_create(&gcfg, &slot->client);
        if (st != DC_OK) {
            dc_shard_manager_free(mgr);
            return st;
        }
    }

    *out_manager = mgr;
    return DC_OK;
}

void dc_shard_manager_free(dc_shard_manager_t* manager) {
    if (!manager) return;
    if (manager->shards) {
        for (uint32_t i = 0; i < manager->shard_count; i++) {
            dc_gateway_client_free(manager->shards[i].client);
        }
        dc_free(manager->shards);
    }
    dc_string_free(&manager->gateway_url);
    dc_free(manager);
}

dc_status_t dc_shard_manager_start(dc_shard_manager_t* manager) {
    if (!manager) return DC_ERROR_NULL_POINTER;
    manager->running = 1;
    manager->bucket_cursor = 0;
    manager->next_bucket_start_ms = 0;
    for (uint32_t i = 0; i < manager->shard_count; i++) {
        manager->shards[i].connect_started = 0;
    }
    return DC_OK;
}

dc_status_t dc_shard_manager_stop(dc_shard_manager_t* manager) {
    if (!manager) return DC_ERROR_NULL_POINTER;
    manager->running = 0;
    dc_status_t first_err = DC_OK;
    for (uint32_t i = 0; i < manager->shard_count; i++) {
        if (manager->shards[i].client && manager->shards[i].connect_started) {
            dc_status_t st = dc_gateway_client_disconnect(manager->shards[i].client);
            if (first_err == DC_OK && st != DC_OK) first_err = st;
            manager->shards[i].connect_started = 0;
        }
    }
    return first_err;
}

dc_status_t dc_shard_manager_process(dc_shard_manager_t* manager, uint32_t timeout_ms) {
    if (!manager) return DC_ERROR_NULL_POINTER;

    uint64_t now_ms = 0;
    (void)dc_platform_now_monotonic_ms(&now_ms);

    /* Pace shard startup strictly according to Discord's max_concurrency bucket rule */
    if (manager->running && manager->bucket_cursor < manager->shard_count &&
        now_ms >= manager->next_bucket_start_ms) {
        uint32_t batch_end = manager->bucket_cursor + manager->max_concurrency;
        if (batch_end > manager->shard_count) batch_end = manager->shard_count;

        for (uint32_t i = manager->bucket_cursor; i < batch_end; i++) {
            dc_status_t st = dc_gateway_client_connect(
                manager->shards[i].client, dc_string_cstr(&manager->gateway_url));
            if (st != DC_OK) {
                manager->next_bucket_start_ms = now_ms + DC_SHARD_IDENTIFY_BUCKET_MS;
                return st;
            }
            manager->shards[i].connect_started = 1;
        }
        manager->bucket_cursor = batch_end;
        manager->next_bucket_start_ms = now_ms + DC_SHARD_IDENTIFY_BUCKET_MS;
    }

    uint32_t started = 0u;
    for (uint32_t i = 0; i < manager->shard_count; i++) {
        if (manager->shards[i].connect_started) started++;
    }
    if (started == 0u) {
        if (timeout_ms > 0u) dc_platform_sleep_ms(timeout_ms);
        return DC_OK;
    }

    uint32_t per_shard_timeout = (timeout_ms > 0u) ? (timeout_ms / started) : 0u;
    for (uint32_t i = 0; i < manager->shard_count; i++) {
        if (manager->shards[i].connect_started) {
            dc_status_t st = dc_gateway_client_process(manager->shards[i].client, per_shard_timeout);
            if (st != DC_OK) return st;
        }
    }
    return DC_OK;
}

uint32_t dc_shard_manager_count(const dc_shard_manager_t* manager) {
    return manager ? manager->shard_count : 0u;
}

dc_gateway_client_t* dc_shard_manager_get(dc_shard_manager_t* manager, uint32_t shard_id) {
    if (!manager || shard_id >= manager->shard_count) return NULL;
    return manager->shards[shard_id].client;
}

dc_status_t dc_shard_manager_set_runtime(dc_shard_manager_t* manager, dc_runtime_t* runtime) {
    if (!manager) return DC_ERROR_NULL_POINTER;
    manager->runtime = runtime;
    return DC_OK;
}

uint32_t dc_shard_manager_latency_ms(const dc_shard_manager_t* manager, uint32_t shard_id) {
    if (!manager || shard_id >= manager->shard_count) return 0u;
    return dc_gateway_client_latency_ms(manager->shards[shard_id].client);
}
