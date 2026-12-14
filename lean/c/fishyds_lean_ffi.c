/**
 * @file fishyds_lean_ffi.c
 * @brief Lean 4 FFI bridge exposing FishyDsLib rewritten C low-level primitives.
 */

#include <lean/lean.h>
#include <stdint.h>
#include <string.h>

#include "core/dc_status.h"
#include "core/dc_snowflake.h"
#include "core/dc_arena.h"
#include "core/dc_ring.h"
#include "core/dc_slice.h"
#include "http/dc_ratelimit.h"
#include "gw/dc_gateway_fsm.h"

/* ---- Status FFI ---- */

LEAN_EXPORT uint32_t fishyds_ffi_status_from_http(uint32_t code) {
    return (uint32_t)dc_status_from_http((long)code);
}

LEAN_EXPORT uint8_t fishyds_ffi_status_is_recoverable(uint32_t st) {
    return (uint8_t)(dc_status_is_recoverable((dc_status_t)st) ? 1 : 0);
}

/* ---- Snowflake FFI ---- */

LEAN_EXPORT lean_obj_res fishyds_ffi_snowflake_compose(
    uint64_t timestamp_ms, uint8_t worker_id, uint8_t process_id, uint16_t increment) {
    dc_snowflake_t out = DC_SNOWFLAKE_NULL;
    dc_status_t st = dc_snowflake_compose(timestamp_ms, worker_id, process_id, increment, &out);
    lean_object* pair = lean_alloc_ctor(0, 2, 0);
    lean_ctor_set(pair, 0, lean_box_uint32((uint32_t)st));
    lean_ctor_set(pair, 1, lean_box_uint64((uint64_t)out));
    return pair;
}

LEAN_EXPORT uint64_t fishyds_ffi_snowflake_timestamp(uint64_t snow) {
    uint64_t ts = 0;
    (void)dc_snowflake_timestamp((dc_snowflake_t)snow, &ts);
    return ts;
}

LEAN_EXPORT uint8_t fishyds_ffi_snowflake_worker_id(uint64_t snow) {
    uint8_t w = 0;
    (void)dc_snowflake_worker_id((dc_snowflake_t)snow, &w);
    return w;
}

LEAN_EXPORT uint8_t fishyds_ffi_snowflake_process_id(uint64_t snow) {
    uint8_t p = 0;
    (void)dc_snowflake_process_id((dc_snowflake_t)snow, &p);
    return p;
}

LEAN_EXPORT uint16_t fishyds_ffi_snowflake_increment(uint64_t snow) {
    uint16_t inc = 0;
    (void)dc_snowflake_increment((dc_snowflake_t)snow, &inc);
    return inc;
}

LEAN_EXPORT lean_obj_res fishyds_ffi_snowflake_from_string(b_lean_obj_arg str) {
    const char* s = lean_string_cstr(str);
    size_t len = lean_string_size(str) - 1u;
    dc_snowflake_t out = DC_SNOWFLAKE_NULL;
    dc_status_t st = dc_snowflake_from_buffer(s, len, &out);
    lean_object* pair = lean_alloc_ctor(0, 2, 0);
    lean_ctor_set(pair, 0, lean_box_uint32((uint32_t)st));
    lean_ctor_set(pair, 1, lean_box_uint64((uint64_t)out));
    return pair;
}

LEAN_EXPORT lean_obj_res fishyds_ffi_snowflake_to_string(uint64_t snow) {
    char buf[24];
    dc_status_t st = dc_snowflake_to_cstr((dc_snowflake_t)snow, buf, sizeof(buf));
    if (st != DC_OK) {
        return lean_mk_string("");
    }
    return lean_mk_string(buf);
}

/* ---- RingBuffer FFI (stateful smoke/differential verifier) ---- */

LEAN_EXPORT uint32_t fishyds_ffi_ring_verify_ops(uint32_t min_cap, uint32_t rounds) {
    dc_ring_t ring;
    if (dc_ring_init(&ring, (size_t)min_cap) != DC_OK) return 1u;

    size_t cap = dc_ring_capacity(&ring);
    if (cap == 0 || (cap & (cap - 1u)) != 0 || cap < (size_t)min_cap) {
        dc_ring_free(&ring);
        return 2u;
    }

    unsigned char in_buf[64];
    unsigned char out_buf[64];
    for (uint32_t r = 0; r < rounds; r++) {
        size_t chunk = (size_t)((r % 37u) + 1u);
        if (chunk > cap) chunk = cap;
        if (chunk > sizeof(in_buf)) chunk = sizeof(in_buf);

        for (size_t i = 0; i < chunk; i++) {
            in_buf[i] = (unsigned char)((r * 31u + i) & 0xFFu);
        }

        if (dc_ring_free_space(&ring) >= chunk) {
            if (dc_ring_push(&ring, in_buf, chunk) != DC_OK) {
                dc_ring_free(&ring);
                return 3u;
            }
            if (dc_ring_used(&ring) + dc_ring_free_space(&ring) != cap) {
                dc_ring_free(&ring);
                return 4u;
            }
            dc_slice_t rspan = dc_ring_read_span(&ring);
            if (rspan.len == 0 || rspan.len > dc_ring_used(&ring)) {
                dc_ring_free(&ring);
                return 5u;
            }
            if (dc_ring_pop(&ring, out_buf, chunk) != DC_OK) {
                dc_ring_free(&ring);
                return 6u;
            }
            if (memcmp(in_buf, out_buf, chunk) != 0) {
                dc_ring_free(&ring);
                return 7u;
            }
        }
    }

    if (dc_ring_used(&ring) != 0) {
        dc_ring_free(&ring);
        return 8u;
    }
    dc_ring_free(&ring);
    return 0u;
}

/* ---- Arena FFI (alignment + rewind verifier) ---- */

LEAN_EXPORT uint32_t fishyds_ffi_arena_verify_ops(uint32_t block_size, uint32_t alloc_count) {
    dc_arena_t arena;
    if (dc_arena_init(&arena, (size_t)block_size) != DC_OK) return 1u;

    dc_arena_mark_t mark = dc_arena_mark(&arena);
    static const size_t aligns[5] = { 1u, 8u, 16u, 32u, 64u };
    for (uint32_t i = 0; i < alloc_count; i++) {
        size_t align = aligns[i % 5u];
        size_t sz = (size_t)((i % 128u) + 1u);
        void* p = dc_arena_alloc_aligned(&arena, sz, align);
        if (!p) {
            dc_arena_free(&arena);
            return 2u;
        }
        if (((uintptr_t)p & (align - 1u)) != 0) {
            dc_arena_free(&arena);
            return 3u;
        }
        memset(p, (int)(i & 0xFFu), sz);
    }

    if (dc_arena_rewind(&arena, mark) != DC_OK) {
        dc_arena_free(&arena);
        return 4u;
    }
    if (dc_arena_bytes_used(&arena) != 0) {
        dc_arena_free(&arena);
        return 5u;
    }

    dc_arena_reset(&arena);
    if (dc_arena_bytes_used(&arena) != 0) {
        dc_arena_free(&arena);
        return 6u;
    }

    dc_arena_free(&arena);
    return 0u;
}

/* ---- RateLimit Engine FFI (Discord API v10 differential verifier) ---- */

LEAN_EXPORT uint32_t fishyds_ffi_ratelimit_verify_suite(void) {
    dc_rl_engine_t rl;
    if (dc_rl_engine_init(&rl, 5u, 1000u, 3u, 600000u, 64u) != DC_OK) return 1u;

    /* 1. Global cap: 5 allowed, 6th blocked with wait_ms == 1000 */
    uint64_t route1 = dc_slice_hash_fnv1a(DC_SLICE_LIT("POST /channels/123/messages"));
    for (int i = 0; i < 5; i++) {
        dc_rl_decision_t d = dc_rl_engine_acquire(&rl, route1, 0, 10000ULL);
        if (d.verdict != DC_RL_ALLOW || d.wait_ms != 0) { dc_rl_engine_free(&rl); return 2u; }
    }
    dc_rl_decision_t blocked = dc_rl_engine_acquire(&rl, route1, 0, 10000ULL);
    if (blocked.verdict != DC_RL_WAIT_GLOBAL || blocked.wait_ms != 1000ULL) {
        dc_rl_engine_free(&rl);
        return 3u;
    }

    /* 2. Interaction callback is EXEMPT from global cap */
    dc_rl_decision_t inter = dc_rl_engine_acquire(&rl, route1, 1, 10000ULL);
    if (inter.verdict != DC_RL_ALLOW) {
        dc_rl_engine_free(&rl);
        return 4u;
    }

    /* 3. Per-route bucket exhaustion via X-RateLimit-Reset-After */
    uint64_t bhash = dc_slice_hash_fnv1a(DC_SLICE_LIT("bucket-alpha"));
    (void)dc_rl_engine_record(&rl, route1, bhash, 200L, 1, 5u, 0u, 2500ULL, 0, 0, 12000ULL);
    dc_rl_decision_t bwait = dc_rl_engine_acquire(&rl, route1, 1, 12500ULL);
    if (bwait.verdict != DC_RL_WAIT_BUCKET || bwait.wait_ms != 2000ULL) {
        dc_rl_engine_free(&rl);
        return 5u;
    }

    /* 4. Shared 429 must NOT count toward invalid-request Cloudflare shield */
    for (int i = 0; i < 10; i++) {
        (void)dc_rl_engine_record(&rl, route1, bhash, 429L, 0, 0u, 0u, 500ULL, 0, 1, 20000ULL);
    }
    if (rl.invalid_count != 0u) {
        dc_rl_engine_free(&rl);
        return 6u;
    }

    /* 5. Three 401/403/non-shared-429 responses trigger Cloudflare shield */
    (void)dc_rl_engine_record(&rl, route1, 0, 401L, 0, 0u, 0u, 0ULL, 0, 0, 20000ULL);
    (void)dc_rl_engine_record(&rl, route1, 0, 403L, 0, 0u, 0u, 0ULL, 0, 0, 20010ULL);
    (void)dc_rl_engine_record(&rl, route1, 0, 429L, 0, 0u, 0u, 100ULL, 0, 0, 20020ULL);
    dc_rl_decision_t shield = dc_rl_engine_acquire(&rl, route1, 1, 20100ULL);
    if (shield.verdict != DC_RL_WAIT_INVALID_SHIELD || shield.wait_ms != 599900ULL) {
        dc_rl_engine_free(&rl);
        return 7u;
    }

    dc_rl_engine_free(&rl);
    return 0u;
}

/* ---- Gateway FSM FFI (Discord API v10 differential verifier) ---- */

LEAN_EXPORT uint32_t fishyds_ffi_gw_close_action(uint32_t close_code, uint8_t has_session, uint8_t has_seq) {
    dc_gw_fsm_t fsm;
    dc_gw_fsm_init(&fsm);
    fsm.has_session = has_session ? 1 : 0;
    fsm.has_seq = has_seq ? 1 : 0;
    fsm.last_seq = has_seq ? 42 : 0;
    return (uint32_t)dc_gw_fsm_on_close(&fsm, (int)close_code);
}

LEAN_EXPORT uint32_t fishyds_ffi_gw_fsm_verify_lifecycle(void) {
    dc_gw_fsm_t fsm;
    dc_gw_fsm_init(&fsm);

    /* Fresh HELLO -> IDENTIFY */
    if (dc_gw_fsm_on_hello(&fsm, 41250u) != DC_GW_ACTION_SEND_IDENTIFY) return 1u;
    /* READY dispatch establishes session */
    if (!dc_gw_fsm_on_dispatch(&fsm, 1, 1, 0)) return 2u;
    if (fsm.state != DC_GATEWAY_READY || !fsm.has_session) return 3u;
    /* Duplicate seq dropped */
    if (dc_gw_fsm_on_dispatch(&fsm, 1, 0, 0) != 0) return 4u;
    if (dc_gw_fsm_on_dispatch(&fsm, 0, 0, 0) != 0) return 5u;
    /* Fresh seq accepted */
    if (!dc_gw_fsm_on_dispatch(&fsm, 2, 0, 0) || fsm.last_seq != 2) return 6u;

    /* Heartbeat ACK cycle + Zombie detection */
    if (dc_gw_fsm_on_heartbeat_tick(&fsm) != DC_GW_ACTION_SEND_HEARTBEAT) return 7u;
    dc_gw_fsm_on_heartbeat_ack(&fsm);
    if (dc_gw_fsm_on_heartbeat_tick(&fsm) != DC_GW_ACTION_SEND_HEARTBEAT) return 8u;
    /* Missed ACK -> zombie reconnect with RESUME */
    if (dc_gw_fsm_on_heartbeat_tick(&fsm) != DC_GW_ACTION_RECONNECT_RESUME) return 9u;
    /* Next HELLO chooses RESUME */
    if (dc_gw_fsm_on_hello(&fsm, 41250u) != DC_GW_ACTION_SEND_RESUME) return 10u;

    /* Close 4007 invalidates session -> RECONNECT_IDENTIFY */
    if (dc_gw_fsm_on_close(&fsm, DC_GATEWAY_CLOSE_INVALID_SEQ) != DC_GW_ACTION_RECONNECT_IDENTIFY) return 11u;
    if (fsm.has_session || fsm.has_seq) return 12u;

    /* Close 4014 (disallowed intents) -> FATAL_STOP */
    if (dc_gw_fsm_on_close(&fsm, DC_GATEWAY_CLOSE_DISALLOWED_INTENTS) != DC_GW_ACTION_FATAL_STOP) return 13u;
    if (!fsm.fatal_stopped) return 14u;
    if (dc_gw_fsm_on_hello(&fsm, 41250u) != DC_GW_ACTION_FATAL_STOP) return 15u;

    return 0u;
}
