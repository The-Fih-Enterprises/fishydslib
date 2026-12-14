/**
 * @file dc_ratelimit.c
 * @brief Pure O(1) hashed Discord API v10 rate-limit engine implementation.
 */

#include "dc_ratelimit.h"
#include "core/dc_alloc.h"
#include <string.h>

static size_t dc_rl_next_pow2(size_t v) {
    if (v <= 16u) return 16u;
    if (v > ((SIZE_MAX >> 1) + 1u)) return 0u;
    size_t p = 16u;
    while (p < v) p <<= 1u;
    return p;
}

static dc_rl_route_slot_t* dc_rl_find_route(dc_rl_engine_t* engine, uint64_t route_hash, int insert) {
    if (!engine || !engine->routes || route_hash == 0) return NULL;
    size_t mask = engine->table_mask;
    size_t idx = (size_t)(route_hash & (uint64_t)mask);
    for (size_t probe = 0; probe <= mask; probe++) {
        dc_rl_route_slot_t* slot = &engine->routes[(idx + probe) & mask];
        if (!slot->occupied) {
            if (insert) {
                slot->occupied = 1u;
                slot->route_hash = route_hash;
                slot->bucket_hash = 0;
                return slot;
            }
            return NULL;
        }
        if (slot->route_hash == route_hash) {
            return slot;
        }
    }
    /* Table full: evict primary hashed slot to guarantee O(1) bounded memory */
    if (insert) {
        dc_rl_route_slot_t* slot = &engine->routes[idx];
        slot->occupied = 1u;
        slot->route_hash = route_hash;
        slot->bucket_hash = 0;
        return slot;
    }
    return NULL;
}

static dc_rl_bucket_slot_t* dc_rl_find_bucket(dc_rl_engine_t* engine, uint64_t bucket_hash, int insert) {
    if (!engine || !engine->buckets || bucket_hash == 0) return NULL;
    size_t mask = engine->table_mask;
    size_t idx = (size_t)(bucket_hash & (uint64_t)mask);
    for (size_t probe = 0; probe <= mask; probe++) {
        dc_rl_bucket_slot_t* slot = &engine->buckets[(idx + probe) & mask];
        if (!slot->occupied) {
            if (insert) {
                slot->occupied = 1u;
                slot->bucket_hash = bucket_hash;
                slot->limit = 0;
                slot->remaining = 1u;
                slot->reset_at_ms = 0;
                return slot;
            }
            return NULL;
        }
        if (slot->bucket_hash == bucket_hash) {
            return slot;
        }
    }
    if (insert) {
        dc_rl_bucket_slot_t* slot = &engine->buckets[idx];
        slot->occupied = 1u;
        slot->bucket_hash = bucket_hash;
        slot->limit = 0;
        slot->remaining = 1u;
        slot->reset_at_ms = 0;
        return slot;
    }
    return NULL;
}

dc_status_t dc_rl_engine_init(dc_rl_engine_t* engine,
                              uint32_t global_limit,
                              uint32_t global_window_ms,
                              uint32_t invalid_limit,
                              uint32_t invalid_window_ms,
                              size_t table_capacity) {
    if (!engine) return DC_ERROR_NULL_POINTER;
    memset(engine, 0, sizeof(*engine));

    size_t cap = dc_rl_next_pow2(table_capacity > 0 ? table_capacity : DC_RL_DEFAULT_TABLE_CAPACITY);
    if (cap == 0) return DC_ERROR_INVALID_PARAM;

    engine->routes = (dc_rl_route_slot_t*)dc_calloc(cap, sizeof(dc_rl_route_slot_t));
    if (!engine->routes) return DC_ERROR_OUT_OF_MEMORY;

    engine->buckets = (dc_rl_bucket_slot_t*)dc_calloc(cap, sizeof(dc_rl_bucket_slot_t));
    if (!engine->buckets) {
        dc_free(engine->routes);
        engine->routes = NULL;
        return DC_ERROR_OUT_OF_MEMORY;
    }

    engine->global_limit = global_limit > 0 ? global_limit : DC_RL_DEFAULT_GLOBAL_LIMIT;
    engine->global_window_ms = global_window_ms > 0 ? global_window_ms : DC_RL_DEFAULT_GLOBAL_WINDOW_MS;
    engine->invalid_limit = invalid_limit > 0 ? invalid_limit : DC_RL_DEFAULT_INVALID_LIMIT;
    engine->invalid_window_ms = invalid_window_ms > 0 ? invalid_window_ms : DC_RL_DEFAULT_INVALID_WINDOW_MS;
    engine->table_capacity = cap;
    engine->table_mask = cap - 1u;
    return DC_OK;
}

void dc_rl_engine_free(dc_rl_engine_t* engine) {
    if (!engine) return;
    dc_free(engine->routes);
    dc_free(engine->buckets);
    memset(engine, 0, sizeof(*engine));
}

dc_rl_decision_t dc_rl_engine_acquire(dc_rl_engine_t* engine,
                                      uint64_t route_hash,
                                      int is_interaction,
                                      uint64_t now_ms) {
    dc_rl_decision_t dec;
    dec.verdict = DC_RL_ALLOW;
    dec.wait_ms = 0;
    if (!engine) return dec;

    /* 1. Invalid-request Cloudflare shield (protects IP from 10k/10m ban) */
    if (engine->invalid_block_until_ms > now_ms) {
        dec.verdict = DC_RL_WAIT_INVALID_SHIELD;
        dec.wait_ms = engine->invalid_block_until_ms - now_ms;
        return dec;
    }

    /* 2. Global rate limit (exempts interaction callbacks per Discord API v10) */
    if (!is_interaction) {
        if (engine->global_block_until_ms > now_ms) {
            dec.verdict = DC_RL_WAIT_GLOBAL;
            dec.wait_ms = engine->global_block_until_ms - now_ms;
            return dec;
        }
        if (engine->global_count == 0 ||
            now_ms < engine->global_window_start_ms ||
            now_ms - engine->global_window_start_ms >= (uint64_t)engine->global_window_ms) {
            engine->global_window_start_ms = now_ms;
            engine->global_count = 0;
        }
        if (engine->global_count >= engine->global_limit) {
            uint64_t window_end = engine->global_window_start_ms + (uint64_t)engine->global_window_ms;
            dec.verdict = DC_RL_WAIT_GLOBAL;
            dec.wait_ms = (window_end > now_ms) ? (window_end - now_ms) : 1u;
            return dec;
        }
    }

    /* 3. Per-route bucket check (O(1) hashed lookup) */
    dc_rl_bucket_slot_t* bucket = NULL;
    if (route_hash != 0) {
        dc_rl_route_slot_t* route = dc_rl_find_route(engine, route_hash, 0);
        uint64_t bhash = (route && route->bucket_hash != 0) ? route->bucket_hash : route_hash;
        bucket = dc_rl_find_bucket(engine, bhash, 0);
        if (bucket && bucket->remaining == 0) {
            if (bucket->reset_at_ms > now_ms) {
                dec.verdict = DC_RL_WAIT_BUCKET;
                dec.wait_ms = bucket->reset_at_ms - now_ms;
                return dec;
            }
            /* Window elapsed; restore optimistic budget */
            bucket->remaining = bucket->limit > 0 ? bucket->limit : 1u;
        }
    }

    /* Commit reservation */
    if (!is_interaction) {
        engine->global_count++;
    }
    if (bucket && bucket->remaining > 0) {
        bucket->remaining--;
    }

    return dec;
}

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
                                uint64_t now_ms) {
    if (!engine) return DC_ERROR_NULL_POINTER;

    /* 1. Track invalid requests: 401, 403, or non-shared 429 */
    int counts_as_invalid =
        (http_status == 401L || http_status == 403L || (http_status == 429L && !is_shared_429));
    if (counts_as_invalid) {
        if (engine->invalid_count == 0 ||
            now_ms < engine->invalid_window_start_ms ||
            now_ms - engine->invalid_window_start_ms >= (uint64_t)engine->invalid_window_ms) {
            engine->invalid_window_start_ms = now_ms;
            engine->invalid_count = 0;
        }
        if (engine->invalid_count < UINT32_MAX) {
            engine->invalid_count++;
        }
        if (engine->invalid_count >= engine->invalid_limit) {
            uint64_t block_until = engine->invalid_window_start_ms + (uint64_t)engine->invalid_window_ms;
            if (block_until > engine->invalid_block_until_ms) {
                engine->invalid_block_until_ms = block_until;
            }
        }
    }

    /* 2. Global 429 halt */
    if (http_status == 429L && is_global_429) {
        uint64_t until = now_ms + (reset_after_ms > 0 ? reset_after_ms : (uint64_t)engine->global_window_ms);
        if (until > engine->global_block_until_ms) {
            engine->global_block_until_ms = until;
        }
    }

    /* 3. Per-route bucket binding & header update (prefers reset_after_ms to avoid clock skew) */
    if (route_hash != 0 && (has_rl_headers || http_status == 429L)) {
        uint64_t effective_bucket = bucket_hash != 0 ? bucket_hash : route_hash;
        if (bucket_hash != 0) {
            dc_rl_route_slot_t* rslot = dc_rl_find_route(engine, route_hash, 1);
            if (rslot) {
                rslot->bucket_hash = bucket_hash;
            }
        }
        dc_rl_bucket_slot_t* bslot = dc_rl_find_bucket(engine, effective_bucket, 1);
        if (bslot) {
            if (has_rl_headers) {
                bslot->limit = limit;
                bslot->remaining = (http_status == 429L) ? 0u : remaining;
            } else if (http_status == 429L) {
                bslot->remaining = 0u;
            }
            if (reset_after_ms > 0) {
                uint64_t reset_at = now_ms + reset_after_ms;
                if (reset_at > bslot->reset_at_ms || bslot->remaining == 0u) {
                    bslot->reset_at_ms = reset_at;
                }
            }
        }
    }

    return DC_OK;
}
