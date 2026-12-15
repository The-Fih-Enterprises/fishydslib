/**
 * @file test_lowlevel_v2.c
 * @brief Verification suite for rewritten high-performance low-level C APIs.
 */

#include "test_utils.h"
#include "core/dc_slice.h"
#include "core/dc_arena.h"
#include "core/dc_ring.h"
#include "core/dc_slab.h"
#include "core/dc_spsc.h"
#include "core/dc_runtime.h"
#include "core/dc_platform.h"
#include "core/dc_snowflake.h"
#include "json/dc_json.h"
#include "http/dc_ratelimit.h"
#include "http/dc_http_pool.h"
#include "http/dc_async_rest.h"
#include "gw/dc_gateway.h"
#include "gw/dc_gateway_fsm.h"
#include "gw/dc_shard_manager.h"
#include "client/dc_ui.h"
#include "client/dc_components_v2.h"
#include "client/dc_message_payload.h"
#include <stdatomic.h>
#include <string.h>
#include <yyjson.h>

static int test_slice_and_arena(void) {
    TEST_SUITE_BEGIN("Low-Level Slice & Arena Tests");

    dc_slice_t a = DC_SLICE_LIT("X-RateLimit-Reset-After");
    dc_slice_t b = dc_slice_from_cstr("x-ratelimit-reset-after");
    TEST_ASSERT(dc_slice_eq_ascii_ci(a, b), "case-insensitive slice equality");
    TEST_ASSERT_EQ(dc_slice_hash_ascii_ci(a), dc_slice_hash_ascii_ci(b), "case-insensitive hash match");
    TEST_ASSERT(!dc_slice_eq(a, b), "exact slice inequality");
    TEST_ASSERT(dc_slice_eq(a, dc_slice_from_buf(a.data, a.len)), "exact slice equality");
    TEST_ASSERT_NEQ(0ULL, dc_slice_hash_fnv1a(a), "fnv1a hash non-zero");

    dc_arena_t arena;
    TEST_ASSERT_EQ(DC_OK, dc_arena_init(&arena, 256u), "arena init");
    TEST_ASSERT(dc_arena_bytes_capacity(&arena) >= 256u, "arena initial capacity");

    dc_arena_mark_t m0 = dc_arena_mark(&arena);
    void* p64 = dc_arena_alloc_aligned(&arena, 64u, 64u);
    TEST_ASSERT_NOT_NULL(p64, "arena 64-byte aligned alloc");
    TEST_ASSERT_EQ(0u, (size_t)((uintptr_t)p64 & 63u), "pointer is 64-byte aligned");

    int* zeroed = (int*)dc_arena_calloc(&arena, 16u, sizeof(int));
    TEST_ASSERT_NOT_NULL(zeroed, "arena calloc");
    for (int i = 0; i < 16; i++) {
        TEST_ASSERT_EQ(0, zeroed[i], "arena calloc zero-initialized");
    }

    char* dup = dc_arena_dup_cstr(&arena, "fishydslib-v2");
    TEST_ASSERT_NOT_NULL(dup, "arena dup cstr");
    TEST_ASSERT_STR_EQ("fishydslib-v2", dup, "arena dup cstr value");

    dc_slice_t dup_slice = DC_SLICE_EMPTY;
    TEST_ASSERT_EQ(DC_OK, dc_arena_dup_slice(&arena, a, &dup_slice), "arena dup slice");
    TEST_ASSERT(dc_slice_eq(a, dup_slice), "arena dup slice content");

    /* Trigger block chaining */
    void* big = dc_arena_alloc(&arena, 1024u);
    TEST_ASSERT_NOT_NULL(big, "arena chained block alloc");
    TEST_ASSERT(dc_arena_bytes_used(&arena) >= 1024u, "arena used grew");

    /* Rewind back to mark 0 */
    TEST_ASSERT_EQ(DC_OK, dc_arena_rewind(&arena, m0), "arena rewind");
    TEST_ASSERT_EQ(0u, dc_arena_bytes_used(&arena), "arena used after rewind");

    dc_arena_reset(&arena);
    TEST_ASSERT_EQ(0u, dc_arena_bytes_used(&arena), "arena used after reset");
    dc_arena_free(&arena);

    /* O(1) Slab Pool with double-free protection */
    dc_slab_t slab;
    TEST_ASSERT_EQ(DC_OK, dc_slab_init(&slab, 48u, 32u), "slab init");
    TEST_ASSERT_EQ(32u, dc_slab_capacity(&slab), "slab capacity");
    TEST_ASSERT_EQ(32u, dc_slab_available(&slab), "slab available");
    void* s1 = dc_slab_alloc(&slab);
    void* s2 = dc_slab_alloc(&slab);
    TEST_ASSERT_NOT_NULL(s1, "slab alloc 1");
    TEST_ASSERT_NOT_NULL(s2, "slab alloc 2");
    TEST_ASSERT(dc_slab_contains(&slab, s1), "slab contains s1");
    TEST_ASSERT_EQ(2u, dc_slab_used(&slab), "slab used == 2");
    TEST_ASSERT_EQ(DC_OK, dc_slab_release(&slab, s1), "slab release s1");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_STATE, dc_slab_release(&slab, s1), "slab double-free rejected");
    dc_slab_reset(&slab);
    TEST_ASSERT_EQ(0u, dc_slab_used(&slab), "slab reset empties");
    dc_slab_free(&slab);

    TEST_SUITE_END("Low-Level Slice & Arena Tests");
}

static int test_ring_buffer(void) {
    TEST_SUITE_BEGIN("Low-Level Ring Buffer Tests");

    dc_ring_t ring;
    TEST_ASSERT_EQ(DC_OK, dc_ring_init(&ring, 10u), "ring init rounds to pow2");
    TEST_ASSERT_EQ(16u, dc_ring_capacity(&ring), "ring capacity is 16");
    TEST_ASSERT_EQ(0u, dc_ring_used(&ring), "ring initially empty");
    TEST_ASSERT_EQ(16u, dc_ring_free_space(&ring), "ring initially full free");

    const char* msg1 = "0123456789AB";
    TEST_ASSERT_EQ(DC_OK, dc_ring_push(&ring, msg1, 12u), "push 12 bytes");
    TEST_ASSERT_EQ(12u, dc_ring_used(&ring), "used == 12");
    TEST_ASSERT_EQ(4u, dc_ring_free_space(&ring), "free == 4");

    char out[16];
    memset(out, 0, sizeof(out));
    TEST_ASSERT_EQ(DC_OK, dc_ring_peek(&ring, out, 8u), "peek 8 bytes");
    TEST_ASSERT(memcmp(out, "01234567", 8u) == 0, "peek matches");
    TEST_ASSERT_EQ(DC_OK, dc_ring_consume(&ring, 8u), "consume 8 bytes");
    TEST_ASSERT_EQ(4u, dc_ring_used(&ring), "used == 4");

    /* Wrap-around push of 10 bytes */
    TEST_ASSERT_EQ(DC_OK, dc_ring_push(&ring, "abcdefghij", 10u), "wrap push 10 bytes");
    TEST_ASSERT_EQ(14u, dc_ring_used(&ring), "used == 14");

    dc_slice_t rspan = dc_ring_read_span(&ring);
    TEST_ASSERT(rspan.len > 0 && rspan.len <= 14u, "valid contiguous read span");

    TEST_ASSERT_EQ(DC_OK, dc_ring_pop(&ring, out, 14u), "pop wrapped 14 bytes");
    TEST_ASSERT(memcmp(out, "89ABabcdefghij", 14u) == 0, "wrapped pop order exact");
    TEST_ASSERT_EQ(0u, dc_ring_used(&ring), "empty after pop");

    /* Zero-copy write_span + commit */
    unsigned char* wptr = NULL;
    size_t wlen = 0;
    TEST_ASSERT_EQ(DC_OK, dc_ring_write_span(&ring, &wptr, &wlen), "write span");
    TEST_ASSERT_NOT_NULL(wptr, "write span ptr non-null");
    TEST_ASSERT(wlen >= 2u, "write span len");
    wptr[0] = 'O';
    wptr[1] = 'K';
    TEST_ASSERT_EQ(DC_OK, dc_ring_commit(&ring, 2u), "commit 2 bytes");
    TEST_ASSERT_EQ(DC_OK, dc_ring_pop(&ring, out, 2u), "pop committed 2 bytes");
    TEST_ASSERT(out[0] == 'O' && out[1] == 'K', "zero-copy commit data matches");

    dc_ring_clear(&ring);
    TEST_ASSERT_EQ(0u, dc_ring_used(&ring), "clear empties ring");
    dc_ring_free(&ring);

    TEST_SUITE_END("Low-Level Ring Buffer Tests");
}

static int test_snowflake_and_arena_json(void) {
    TEST_SUITE_BEGIN("Low-Level Snowflake & Arena JSON Tests");

    dc_snowflake_t sf = DC_SNOWFLAKE_NULL;
    uint64_t ts = DC_DISCORD_EPOCH + 987654321ULL;
    TEST_ASSERT_EQ(DC_OK, dc_snowflake_compose(ts, 19u, 27u, 3333u, &sf), "compose snowflake");
    uint64_t out_ts = 0;
    uint8_t out_w = 0, out_p = 0;
    uint16_t out_i = 0;
    TEST_ASSERT_EQ(DC_OK, dc_snowflake_timestamp(sf, &out_ts), "extract ts");
    TEST_ASSERT_EQ(DC_OK, dc_snowflake_worker_id(sf, &out_w), "extract worker");
    TEST_ASSERT_EQ(DC_OK, dc_snowflake_process_id(sf, &out_p), "extract process");
    TEST_ASSERT_EQ(DC_OK, dc_snowflake_increment(sf, &out_i), "extract increment");
    TEST_ASSERT_EQ(ts, out_ts, "ts roundtrip");
    TEST_ASSERT_EQ(19u, out_w, "worker roundtrip");
    TEST_ASSERT_EQ(27u, out_p, "process roundtrip");
    TEST_ASSERT_EQ(3333u, out_i, "increment roundtrip");

    char buf[24];
    TEST_ASSERT_EQ(DC_OK, dc_snowflake_to_cstr(sf, buf, sizeof(buf)), "fast format");
    dc_snowflake_t parsed = DC_SNOWFLAKE_NULL;
    TEST_ASSERT_EQ(DC_OK, dc_snowflake_from_buffer(buf, strlen(buf), &parsed), "fast buffer parse");
    TEST_ASSERT_EQ(sf, parsed, "parse/format exact match");

    /* Arena-backed JSON parse, insitu parse, slice read, compact & arena serialize */
    dc_arena_t arena;
    TEST_ASSERT_EQ(DC_OK, dc_arena_init(&arena, 4096u), "json arena init");

    const char* sample = "{\"id\":\"175928847299117063\",\"name\":\"fishy\",\"perms\":\"2147483648\"}";
    dc_json_doc_t doc;
    TEST_ASSERT_EQ(DC_OK, dc_json_parse_arena(sample, strlen(sample), &arena, &doc), "parse arena");
    dc_slice_t name_slice = DC_SLICE_EMPTY;
    TEST_ASSERT_EQ(DC_OK, dc_json_get_slice(doc.root, "name", &name_slice), "get slice");
    TEST_ASSERT(dc_slice_eq(name_slice, DC_SLICE_LIT("fishy")), "slice matches");

    uint64_t id_val = 0, perms_val = 0;
    TEST_ASSERT_EQ(DC_OK, dc_json_get_snowflake(doc.root, "id", &id_val), "get snowflake");
    TEST_ASSERT_EQ(175928847299117063ULL, id_val, "snowflake value");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_permission(doc.root, "perms", &perms_val), "get perm");
    TEST_ASSERT_EQ(2147483648ULL, perms_val, "perm value");

    /* In-situ parse with 4-byte padding */
    char insitu_buf[128];
    memset(insitu_buf, 0, sizeof(insitu_buf));
    memcpy(insitu_buf, sample, strlen(sample));
    dc_json_doc_t doc2;
    TEST_ASSERT_EQ(DC_OK, dc_json_parse_insitu_arena(insitu_buf, strlen(sample), &arena, &doc2), "insitu arena parse");
    dc_slice_t name2 = DC_SLICE_EMPTY;
    TEST_ASSERT_EQ(DC_OK, dc_json_get_slice(doc2.root, "name", &name2), "insitu get slice");
    TEST_ASSERT(dc_slice_eq(name2, DC_SLICE_LIT("fishy")), "insitu slice matches");

    /* Arena mutable doc + compact & arena serialization */
    dc_json_mut_doc_t mdoc;
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_create_arena(&arena, &mdoc), "mut doc arena");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_set_string(&mdoc, mdoc.root, "k", "v"), "mut set string");
    dc_slice_t wire = DC_SLICE_EMPTY;
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_serialize_arena(&mdoc, &arena, &wire), "serialize arena");
    TEST_ASSERT(dc_slice_eq(wire, DC_SLICE_LIT("{\"k\":\"v\"}")), "compact wire json in arena");

    dc_string_t compact;
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&compact), "init compact string");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_serialize_compact(&mdoc, &compact), "serialize compact");
    TEST_ASSERT_STR_EQ("{\"k\":\"v\"}", dc_string_cstr(&compact), "compact string matches");
    dc_string_free(&compact);

    dc_arena_free(&arena);

    TEST_SUITE_END("Low-Level Snowflake & Arena JSON Tests");
}

static int test_ratelimit_pool_gw_fsm_and_shards(void) {
    TEST_SUITE_BEGIN("Low-Level RateLimit, HTTP Pool, Gateway FSM & Shard Manager Tests");

    /* Rate-limit engine */
    dc_rl_engine_t rl;
    TEST_ASSERT_EQ(DC_OK, dc_rl_engine_init(&rl, 2u, 1000u, 2u, 600000u, 32u), "rl init");
    uint64_t rhash = dc_slice_hash_fnv1a(DC_SLICE_LIT("POST /channels/1/messages"));
    TEST_ASSERT_EQ(DC_RL_ALLOW, dc_rl_engine_acquire(&rl, rhash, 0, 1000ULL).verdict, "req 1 allow");
    TEST_ASSERT_EQ(DC_RL_ALLOW, dc_rl_engine_acquire(&rl, rhash, 0, 1000ULL).verdict, "req 2 allow");
    dc_rl_decision_t gblk = dc_rl_engine_acquire(&rl, rhash, 0, 1000ULL);
    TEST_ASSERT_EQ(DC_RL_WAIT_GLOBAL, gblk.verdict, "req 3 global blocked");
    TEST_ASSERT_EQ(1000ULL, gblk.wait_ms, "global wait 1000ms");
    TEST_ASSERT_EQ(DC_RL_ALLOW, dc_rl_engine_acquire(&rl, rhash, 1, 1000ULL).verdict, "interaction exempt");
    TEST_ASSERT_EQ(DC_OK, dc_rl_engine_record(&rl, rhash, 99ULL, 429L, 0, 0, 0, 500ULL, 0, 1, 2000ULL), "record shared 429");
    TEST_ASSERT_EQ(0u, rl.invalid_count, "shared 429 not invalid");
    dc_rl_engine_free(&rl);

    /* HTTP async multiplexed pool lifecycle (network-free) */
    dc_http_pool_config_t pcfg = { 0 };
    pcfg.max_concurrent = 8u;
    pcfg.max_host_connections = 4u;
    pcfg.enable_http2 = 1;
    dc_http_pool_t* pool = NULL;
    TEST_ASSERT_EQ(DC_OK, dc_http_pool_create(&pcfg, &pool), "http pool create");
    TEST_ASSERT_EQ(0u, dc_http_pool_in_flight(pool), "pool starts with 0 in-flight");
    size_t completed = 99u;
    TEST_ASSERT_EQ(DC_OK, dc_http_pool_poll(pool, 0u, &completed), "empty pool poll");
    TEST_ASSERT_EQ(0u, completed, "0 completed on empty pool");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND, dc_http_pool_cancel(pool, 42u), "cancel unknown id");
    dc_http_pool_free(pool);

    /* Gateway FSM */
    dc_gw_fsm_t fsm;
    dc_gw_fsm_init(&fsm);
    TEST_ASSERT_EQ(DC_GW_ACTION_SEND_IDENTIFY, dc_gw_fsm_on_hello(&fsm, 41250u), "hello -> identify");
    TEST_ASSERT_EQ(1, dc_gw_fsm_on_dispatch(&fsm, 1, 1, 0), "ready accepted");
    TEST_ASSERT_EQ(0, dc_gw_fsm_on_dispatch(&fsm, 1, 0, 0), "dup seq rejected");
    TEST_ASSERT_EQ(DC_GW_ACTION_SEND_HEARTBEAT, dc_gw_fsm_on_heartbeat_tick(&fsm), "beat 1");
    dc_gw_fsm_on_heartbeat_ack(&fsm);
    TEST_ASSERT_EQ(DC_GW_ACTION_RECONNECT_RESUME, dc_gw_fsm_on_reconnect(&fsm), "op7 reconnect resume");
    TEST_ASSERT_EQ(DC_GW_ACTION_RECONNECT_IDENTIFY, dc_gw_fsm_on_invalid_session(&fsm, 0), "op9 non-resumable");
    TEST_ASSERT_EQ(DC_GW_ACTION_FATAL_STOP, dc_gw_fsm_on_close(&fsm, DC_GATEWAY_CLOSE_AUTHENTICATION_FAILED), "4004 fatal");

    /* Latest Discord API v10 intents & Shard Manager lifecycle (network-free) */
    TEST_ASSERT_EQ((uint32_t)(1u << 24), (uint32_t)DC_INTENT_GUILD_MESSAGE_POLLS, "guild polls intent bit");
    TEST_ASSERT_EQ((uint32_t)(1u << 25), (uint32_t)DC_INTENT_DIRECT_MESSAGE_POLLS, "dm polls intent bit");
    TEST_ASSERT_EQ((uint32_t)DC_INTENT_GUILD_EMOJIS_AND_STICKERS, (uint32_t)DC_INTENT_GUILD_EXPRESSIONS, "expressions alias");

    dc_shard_manager_config_t scfg;
    memset(&scfg, 0, sizeof(scfg));
    scfg.token = "test.token.value";
    scfg.intents = DC_INTENT_GUILDS | DC_INTENT_GUILD_MESSAGE_POLLS;
    scfg.shard_count = 3u;
    scfg.max_concurrency = 2u;
#if defined(DC_HAS_ZSTD)
    scfg.compress_mode = DC_GATEWAY_COMPRESS_ZSTD_STREAM;
#else
    scfg.compress_mode = DC_GATEWAY_COMPRESS_ZLIB_STREAM;
#endif
    dc_shard_manager_t* mgr = NULL;
    TEST_ASSERT_EQ(DC_OK, dc_shard_manager_create(&scfg, &mgr), "shard manager create");
    TEST_ASSERT_EQ(3u, dc_shard_manager_count(mgr), "shard count == 3");
    TEST_ASSERT_NOT_NULL(dc_shard_manager_get(mgr, 0u), "shard 0 present");
    TEST_ASSERT_NOT_NULL(dc_shard_manager_get(mgr, 2u), "shard 2 present");
    TEST_ASSERT_NULL(dc_shard_manager_get(mgr, 3u), "out of bounds shard NULL");
    TEST_ASSERT_EQ(DC_OK, dc_shard_manager_stop(mgr), "shard manager stop");
    dc_shard_manager_free(mgr);

    TEST_SUITE_END("Low-Level RateLimit, HTTP Pool, Gateway FSM & Shard Manager Tests");
}

typedef struct {
    dc_spsc_t* q;
    uint32_t count;
} spsc_prod_ctx_t;

static void spsc_producer_thread(void* arg) {
    spsc_prod_ctx_t* ctx = (spsc_prod_ctx_t*)arg;
    for (uint32_t i = 0; i < ctx->count; i++) {
        while (!dc_spsc_try_push(ctx->q, (uintptr_t)(i + 1u))) {
            /* spin until consumer drains */
        }
    }
}

typedef struct {
    uint64_t expected_seq;
    _Atomic uint64_t errors;
    _Atomic uint64_t count;
} guild_fifo_state_t;

typedef struct {
    guild_fifo_state_t* guild;
    uint64_t seq;
} guild_fifo_task_t;

static void guild_fifo_worker_fn(void* arg, dc_arena_t* worker_arena, uint32_t worker_id) {
    (void)worker_id;
    guild_fifo_task_t* t = (guild_fifo_task_t*)arg;
    /* Exercise worker-local reusable bump arena */
    void* scratch = dc_arena_alloc(worker_arena, 128u);
    if (!scratch) {
        atomic_fetch_add_explicit(&t->guild->errors, 1ULL, memory_order_relaxed);
    }
    if (t->guild->expected_seq != t->seq) {
        atomic_fetch_add_explicit(&t->guild->errors, 1ULL, memory_order_relaxed);
    }
    t->guild->expected_seq = t->seq + 1ULL;
    atomic_fetch_add_explicit(&t->guild->count, 1ULL, memory_order_release);
}

static dc_status_t future_compute_fn(void* arg, dc_arena_t* worker_arena,
                                     uint32_t worker_id, uintptr_t* out_value) {
    (void)worker_arena;
    (void)worker_id;
    uintptr_t input = (uintptr_t)arg;
    *out_value = input * 2u + 7u;
    return DC_OK;
}

static int test_spsc_runtime_and_async_rest(void) {
    TEST_SUITE_BEGIN("Multi-Core SPSC, Runtime & Async REST Tests");

    /* 1. Lock-free SPSC basic & multi-threaded 200k FIFO stress */
    dc_spsc_t q;
    TEST_ASSERT_EQ(DC_OK, dc_spsc_init(&q, 1024u), "spsc init");
    TEST_ASSERT_EQ(1024u, dc_spsc_capacity(&q), "spsc capacity == 1024");
    TEST_ASSERT_EQ(1, dc_spsc_is_empty(&q), "spsc starts empty");
    TEST_ASSERT_EQ(0, dc_spsc_is_full(&q), "spsc starts not full");

    const uint32_t total_items = 200000u;
    spsc_prod_ctx_t pctx = { &q, total_items };
    dc_platform_thread_t prod_thr;
    TEST_ASSERT_EQ(1, dc_platform_thread_create(&prod_thr, spsc_producer_thread, &pctx), "spawn spsc producer");

    int fifo_ok = 1;
    for (uint32_t i = 0; i < total_items; i++) {
        uintptr_t val = 0;
        while (!dc_spsc_try_pop(&q, &val)) {
            /* spin until producer pushes */
        }
        if (val != (uintptr_t)(i + 1u)) {
            fifo_ok = 0;
            break;
        }
    }
    TEST_ASSERT_EQ(1, dc_platform_thread_join(prod_thr), "join spsc producer");
    TEST_ASSERT(fifo_ok, "200k cross-thread SPSC FIFO exact");
    TEST_ASSERT_EQ(0u, dc_spsc_len(&q), "spsc empty after drain");
    dc_spsc_free(&q);

    /* 2. Multi-core runtime: per-guild FIFO across all hardware cores + futures */
    uint32_t hw = dc_runtime_hardware_cores();
    TEST_ASSERT(hw >= 1u, "hardware cores >= 1");

    dc_runtime_config_t rcfg;
    memset(&rcfg, 0, sizeof(rcfg));
    rcfg.worker_count = 0u; /* Auto hardware cores */
    dc_runtime_t* rt = NULL;
    TEST_ASSERT_EQ(DC_OK, dc_runtime_create(&rcfg, &rt), "runtime create");
    TEST_ASSERT_EQ(hw, dc_runtime_worker_count(rt), "worker count matches hardware cores");

    enum { NUM_GUILDS = 32, MSGS_PER_GUILD = 128 };
    static guild_fifo_state_t guilds[NUM_GUILDS];
    static guild_fifo_task_t tasks[NUM_GUILDS * MSGS_PER_GUILD];
    memset(guilds, 0, sizeof(guilds));
    for (uint32_t s = 0; s < MSGS_PER_GUILD; s++) {
        for (uint32_t g = 0; g < NUM_GUILDS; g++) {
            size_t idx = (size_t)s * NUM_GUILDS + g;
            tasks[idx].guild = &guilds[g];
            tasks[idx].seq = (uint64_t)s;
            uint64_t guild_snowflake = 100000000000000000ULL + (uint64_t)g * 4096ULL;
            TEST_ASSERT_EQ(DC_OK, dc_runtime_submit_sharded(rt, guild_snowflake,
                                                            guild_fifo_worker_fn, &tasks[idx]),
                           "submit sharded guild task");
        }
    }
    TEST_ASSERT_EQ(DC_OK, dc_runtime_drain(rt), "runtime drain");

    for (uint32_t g = 0; g < NUM_GUILDS; g++) {
        TEST_ASSERT_EQ(0ULL, atomic_load(&guilds[g].errors), "guild strict FIFO had 0 out-of-order errors");
        TEST_ASSERT_EQ((uint64_t)MSGS_PER_GUILD, atomic_load(&guilds[g].count), "guild processed all messages");
    }

    /* Future submit + wait + result */
    dc_future_t* fut = NULL;
    TEST_ASSERT_EQ(DC_OK, dc_runtime_submit_future(rt, 42ULL, future_compute_fn, (void*)(uintptr_t)21u, &fut),
                   "submit future");
    TEST_ASSERT_EQ(DC_OK, dc_future_wait(fut, 5000u), "future wait");
    TEST_ASSERT_EQ(1, dc_future_is_ready(fut), "future ready");
    dc_status_t f_st = DC_ERROR_UNKNOWN;
    uintptr_t f_val = 0;
    TEST_ASSERT_EQ(DC_OK, dc_future_result(fut, &f_st, &f_val), "future result");
    TEST_ASSERT_EQ(DC_OK, f_st, "future task status OK");
    TEST_ASSERT_EQ((uintptr_t)49u, f_val, "future task computed 21*2+7 == 49");
    dc_future_free(fut);

    dc_runtime_stats_t rstats;
    TEST_ASSERT_EQ(DC_OK, dc_runtime_stats(rt, &rstats), "runtime stats");
    TEST_ASSERT_EQ((uint64_t)(NUM_GUILDS * MSGS_PER_GUILD + 1u), rstats.completed_tasks, "stats completed count");
    TEST_ASSERT_EQ(0ULL, rstats.in_flight_tasks, "stats 0 in flight");

    /* 3. Shard manager multi-core runtime attachment */
    dc_shard_manager_config_t scfg;
    memset(&scfg, 0, sizeof(scfg));
    scfg.token = "test.token.value";
    scfg.intents = DC_INTENT_GUILDS;
    scfg.shard_count = 2u;
    dc_shard_manager_t* mgr = NULL;
    TEST_ASSERT_EQ(DC_OK, dc_shard_manager_create(&scfg, &mgr), "shard manager for runtime");
    TEST_ASSERT_EQ(DC_OK, dc_shard_manager_set_runtime(mgr, rt), "attach runtime to shard manager");
    TEST_ASSERT_EQ(DC_OK, dc_shard_manager_set_runtime(mgr, NULL), "detach runtime from shard manager");
    dc_shard_manager_free(mgr);

    /* 4. Async REST background reactor lifecycle (network-free) */
    dc_async_rest_config_t acfg;
    memset(&acfg, 0, sizeof(acfg));
    acfg.token = "test.token.value";
    acfg.auth_type = DC_HTTP_AUTH_BOT;
    acfg.enable_http2 = 1;
    acfg.callback_runtime = rt;
    dc_async_rest_t* async_rest = NULL;
    TEST_ASSERT_EQ(DC_OK, dc_async_rest_create(&acfg, &async_rest), "async rest create");
    TEST_ASSERT_EQ(0u, dc_async_rest_pending(async_rest), "async rest starts with 0 pending");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND, dc_async_rest_cancel(async_rest, 99999ULL), "cancel unknown async rest id");
    dc_async_rest_free(async_rest);

    dc_runtime_free(rt);
    TEST_SUITE_END("Multi-Core SPSC, Runtime & Async REST Tests");
}

static int test_arena_ui_builder_v2(void) {
    TEST_SUITE_BEGIN("Zero-Malloc Arena Components V2 & Modal V2 Builder Tests");

    dc_arena_t arena;
    TEST_ASSERT_EQ(DC_OK, dc_arena_init(&arena, 16384u), "ui arena init");

    /* 1. Rich Components V2 message card */
    dc_ui_t ui;
    TEST_ASSERT_EQ(DC_OK, dc_ui_begin_message_v2(&ui, &arena), "ui begin message v2");
    dc_ui_text(&ui, "# Server Status");
    dc_ui_container_begin(&ui, 1, 0x5865F2u, 0);
        dc_ui_section_begin(&ui);
            dc_ui_text(&ui, "All 20 CPU cores healthy.");
            dc_ui_section_thumbnail(&ui, "https://cdn.example.test/icon.png", "Status icon", 0);
        dc_ui_section_end(&ui);
        dc_ui_separator(&ui, 1, 1);
        dc_ui_gallery_begin(&ui);
            dc_ui_gallery_item(&ui, "attachment://chart.png", "Throughput", 0);
        dc_ui_gallery_end(&ui);
        dc_ui_file(&ui, "attachment://report.txt", 0);
        dc_ui_action_row_begin(&ui);
            dc_ui_button(&ui, DC_BUTTON_STYLE_PRIMARY, "Refresh", "dash:refresh", 0);
            dc_ui_link_button(&ui, "Docs", "https://discord.com/developers", 0);
            dc_ui_premium_button(&ui, 123456789012345678ULL, 0);
        dc_ui_action_row_end(&ui);
    dc_ui_container_end(&ui);
    dc_ui_add_upload(&ui, 0u, "chart.png", "Throughput chart");
    dc_ui_add_upload(&ui, 1u, "report.txt", NULL);

    dc_slice_t wire = DC_SLICE_EMPTY;
    TEST_ASSERT_EQ(DC_OK, dc_ui_finish(&ui, &wire), "ui finish message v2");
    TEST_ASSERT(wire.len > 0u, "wire json non-empty");

    dc_json_doc_t doc;
    TEST_ASSERT_EQ(DC_OK, dc_json_parse_arena(wire.data, wire.len, &arena, &doc), "parse ui wire json");
    TEST_ASSERT_EQ(32768, yyjson_get_int(yyjson_obj_get(doc.root, "flags")), "IS_COMPONENTS_V2 flag set");
    TEST_ASSERT_EQ(2u, yyjson_arr_size(yyjson_obj_get(doc.root, "components")), "2 top-level components");
    TEST_ASSERT_EQ(2u, yyjson_arr_size(yyjson_obj_get(doc.root, "attachments")), "2 uploads serialized");

    /* 2. Interaction V2 ephemeral response with String Select + Auto Select */
    dc_arena_reset(&arena);
    TEST_ASSERT_EQ(DC_OK, dc_ui_begin_interaction_v2(&ui, &arena, 4, 1), "ui begin interaction v2");
    dc_ui_action_row_begin(&ui);
        dc_ui_string_select_begin(&ui, "role:pick", "Select a role", 1, 2, 0);
            dc_ui_select_option(&ui, "Developer", "dev", "Core dev", 1);
            dc_ui_select_option(&ui, "Tester", "qa", NULL, 0);
        dc_ui_string_select_end(&ui);
    dc_ui_action_row_end(&ui);
    dc_ui_action_row_begin(&ui);
        dc_ui_auto_select(&ui, DC_COMPONENT_TYPE_USER_SELECT, "user:pick", "Pick user", 1, 1, 0);
    dc_ui_action_row_end(&ui);
    TEST_ASSERT_EQ(DC_OK, dc_ui_finish(&ui, &wire), "ui finish interaction v2");
    TEST_ASSERT_EQ(DC_OK, dc_json_parse_arena(wire.data, wire.len, &arena, &doc), "parse interaction json");
    TEST_ASSERT_EQ(4, yyjson_get_int(yyjson_obj_get(doc.root, "type")), "callback type 4");
    yyjson_val* idata = yyjson_obj_get(doc.root, "data");
    TEST_ASSERT_EQ(32768 + 64, yyjson_get_int(yyjson_obj_get(idata, "flags")), "V2 + EPHEMERAL flags");

    /* 3. Modal V2 with all new Discord modal types (18, 4, 19, 21, 22, 23) */
    dc_arena_reset(&arena);
    TEST_ASSERT_EQ(DC_OK, dc_ui_begin_modal(&ui, &arena, "modal:feedback", "Feedback Form"), "ui begin modal");
    dc_ui_label_begin(&ui, "Summary", "Tell us what you think");
        dc_ui_text_input(&ui, "f:summary", DC_TEXT_INPUT_STYLE_PARAGRAPH, "Details...", NULL, 1, 500, 1);
    dc_ui_label_end(&ui);
    dc_ui_label_begin(&ui, "Attachments", NULL);
        dc_ui_file_upload(&ui, "f:files", 0, 3, 0);
    dc_ui_label_end(&ui);
    dc_ui_label_begin(&ui, "Rating", NULL);
        dc_ui_radio_group_begin(&ui, "f:rating", 1);
            dc_ui_choice_option(&ui, "5 Stars", "5", NULL, 1);
            dc_ui_choice_option(&ui, "4 Stars", "4", NULL, 0);
        dc_ui_radio_group_end(&ui);
    dc_ui_label_end(&ui);
    dc_ui_label_begin(&ui, "Features", NULL);
        dc_ui_checkbox_group_begin(&ui, "f:feats", 0, 2, 0);
            dc_ui_choice_option(&ui, "Speed", "speed", NULL, 1);
            dc_ui_choice_option(&ui, "Proofs", "proofs", NULL, 0);
        dc_ui_checkbox_group_end(&ui);
    dc_ui_label_end(&ui);
    dc_ui_label_begin(&ui, "Public", NULL);
        dc_ui_checkbox(&ui, "f:pub", 1);
    dc_ui_label_end(&ui);
    TEST_ASSERT_EQ(DC_OK, dc_ui_finish(&ui, &wire), "ui finish modal v2");
    TEST_ASSERT_EQ(DC_OK, dc_json_parse_arena(wire.data, wire.len, &arena, &doc), "parse modal v2 json");
    TEST_ASSERT_EQ(9, yyjson_get_int(yyjson_obj_get(doc.root, "type")), "modal callback type 9");
    TEST_ASSERT_EQ(5u, yyjson_arr_size(yyjson_obj_get(yyjson_obj_get(doc.root, "data"), "components")), "5 modal labels");

    /* 4. Spec guardrails: nested container, duplicate custom_id, >4000 text chars */
    dc_arena_reset(&arena);
    dc_ui_begin_message_v2(&ui, &arena);
    dc_ui_container_begin(&ui, 0, 0, 0);
        dc_ui_container_begin(&ui, 0, 0, 0); /* forbidden nested container */
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_ui_status(&ui), "nested container rejected");

    dc_arena_reset(&arena);
    dc_ui_begin_message_v2(&ui, &arena);
    dc_ui_action_row_begin(&ui);
        dc_ui_button(&ui, DC_BUTTON_STYLE_PRIMARY, "A", "dup:id", 0);
        dc_ui_button(&ui, DC_BUTTON_STYLE_SECONDARY, "B", "dup:id", 0);
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_ui_status(&ui), "duplicate custom_id rejected");

    dc_arena_reset(&arena);
    char big_text[2100];
    memset(big_text, 'x', sizeof(big_text) - 1u);
    big_text[sizeof(big_text) - 1u] = '\0';
    dc_ui_begin_message_v2(&ui, &arena);
    TEST_ASSERT_EQ(DC_OK, dc_ui_text(&ui, big_text), "2099 chars accepted");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_ui_text(&ui, big_text), "4198 aggregate chars rejected (>4000)");

    /* 5. Verify dc_message_payload_validate also enforces 4000-char aggregate Text Display cap */
    dc_message_payload_t mp;
    dc_component_t td1, td2;
    TEST_ASSERT_EQ(DC_OK, dc_message_payload_init_components_v2(&mp), "mp init v2");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_text_display_init(&td1, big_text), "td1 init");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_text_display_init(&td2, big_text), "td2 init");
    TEST_ASSERT_EQ(DC_OK, dc_message_payload_add_component_move(&mp, &td1), "mp add td1");
    TEST_ASSERT_EQ(DC_OK, dc_message_payload_add_component_move(&mp, &td2), "mp add td2");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_message_payload_validate(&mp), "mp rejects >4000 aggregate V2 chars");
    dc_message_payload_free(&mp);

    dc_arena_free(&arena);
    TEST_SUITE_END("Zero-Malloc Arena Components V2 & Modal V2 Builder Tests");
}

int main(void) {
    int failures = 0;
    failures += test_slice_and_arena();
    failures += test_ring_buffer();
    failures += test_snowflake_and_arena_json();
    failures += test_ratelimit_pool_gw_fsm_and_shards();
    failures += test_spsc_runtime_and_async_rest();
    failures += test_arena_ui_builder_v2();
    return failures == 0 ? 0 : 1;
}
