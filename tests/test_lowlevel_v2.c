/**
 * @file test_lowlevel_v2.c
 * @brief Verification suite for rewritten high-performance low-level C APIs.
 */

#include "test_utils.h"
#include "core/dc_slice.h"
#include "core/dc_arena.h"
#include "core/dc_ring.h"
#include "core/dc_snowflake.h"
#include "json/dc_json.h"
#include "http/dc_ratelimit.h"
#include "http/dc_http_pool.h"
#include "gw/dc_gateway.h"
#include "gw/dc_gateway_fsm.h"
#include "gw/dc_shard_manager.h"
#include <string.h>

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

int main(void) {
    int failures = 0;
    failures += test_slice_and_arena();
    failures += test_ring_buffer();
    failures += test_snowflake_and_arena_json();
    failures += test_ratelimit_pool_gw_fsm_and_shards();
    return failures == 0 ? 0 : 1;
}
