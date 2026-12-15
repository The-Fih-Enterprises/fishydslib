/**
 * @file bench_lowlevel_v2.c
 * @brief High-resolution C17 microbenchmark suite for FishyDsLib low-level v2 API.
 *
 * Compares legacy/stdlib baselines head-to-head against the rewritten LLVM-compiled
 * low-level core (SWAR snowflake, bump arena, O(1) slab pool, power-of-two ring buffer,
 * arena/in-situ yyjson, LUT formatters, O(1) rate-limit engine, and Gateway v10 FSM).
 */

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <time.h>
#endif

#include "core/dc_alloc.h"
#include "core/dc_arena.h"
#include "core/dc_ring.h"
#include "core/dc_slab.h"
#include "core/dc_spsc.h"
#include "core/dc_runtime.h"
#include "core/dc_platform.h"
#include "core/dc_slice.h"
#include "core/dc_snowflake.h"
#include "core/dc_string.h"
#include "core/dc_format.h"
#include "json/dc_json.h"
#include "http/dc_ratelimit.h"
#include "gw/dc_gateway_fsm.h"
#include "client/dc_components_v2.h"
#include "client/dc_message_payload.h"
#include "client/dc_ui.h"
#include <stdatomic.h>

static volatile uint64_t g_bench_sink = 0;

static inline void bench_escape(void* p) {
#if defined(__clang__) || defined(__GNUC__)
    __asm__ volatile("" : "+r"(p) : : "memory");
#else
    static void* volatile s_ptr_sink = NULL;
    s_ptr_sink = p;
#endif
}

static uint64_t bench_now_ns(void) {
#if defined(_WIN32)
    static LARGE_INTEGER freq = { 0 };
    if (freq.QuadPart == 0) {
        QueryPerformanceFrequency(&freq);
    }
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return (uint64_t)((double)now.QuadPart * 1e9 / (double)freq.QuadPart);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
#endif
}

typedef struct {
    const char* name;
    double ns_per_op;
    double mops;
    double gbps;
} bench_result_t;

static void sort_doubles(double* arr, size_t n) {
    for (size_t i = 1; i < n; i++) {
        double key = arr[i];
        size_t j = i;
        while (j > 0 && arr[j - 1] > key) {
            arr[j] = arr[j - 1];
            j--;
        }
        arr[j] = key;
    }
}

typedef void (*bench_fn_t)(size_t iters);

static bench_result_t run_bench(const char* name, bench_fn_t fn, size_t iters, size_t bytes_per_op) {
    /* Warmup */
    fn(iters / 10u > 0 ? iters / 10u : 1u);

    double samples[5];
    for (size_t s = 0; s < 5u; s++) {
        uint64_t t0 = bench_now_ns();
        fn(iters);
        uint64_t t1 = bench_now_ns();
        double elapsed_ns = (double)(t1 - t0);
        samples[s] = elapsed_ns / (double)iters;
    }
    sort_doubles(samples, 5u);
    double med_ns = samples[2];
    double mops = med_ns > 0.0 ? (1000.0 / med_ns) : 0.0;
    double gbps = (bytes_per_op > 0 && med_ns > 0.0)
                      ? ((double)bytes_per_op / med_ns)
                      : 0.0;

    bench_result_t res = { name, med_ns, mops, gbps };
    if (bytes_per_op > 0) {
        printf("  %-44s %8.2f ns/op | %8.2f Mops/s | %6.2f GB/s\n",
               res.name, res.ns_per_op, res.mops, res.gbps);
    } else {
        printf("  %-44s %8.2f ns/op | %8.2f Mops/s |\n",
               res.name, res.ns_per_op, res.mops);
    }
    return res;
}

static void print_speedup(const char* label, bench_result_t baseline, bench_result_t optimized) {
    double ratio = optimized.ns_per_op > 0.0 ? (baseline.ns_per_op / optimized.ns_per_op) : 0.0;
    printf("    -> Speedup (%s): %.2fx faster (%.2f ns -> %.2f ns)\n",
           label, ratio, baseline.ns_per_op, optimized.ns_per_op);
}

/* ---- 1. Snowflake Parse & Format ---- */

static char kSnowInputs[64][24];
static size_t kSnowLens[64];

static void bm_snowflake_parse_strtoull(size_t iters) {
    uint64_t acc = 0;
    for (size_t i = 0; i < iters; i++) {
        char* s = kSnowInputs[i & 63u];
        bench_escape(s);
        char* end = NULL;
        acc += (uint64_t)strtoull(s, &end, 10);
    }
    g_bench_sink ^= acc;
}

static void bm_snowflake_parse_swar(size_t iters) {
    uint64_t acc = 0;
    for (size_t i = 0; i < iters; i++) {
        char* s = kSnowInputs[i & 63u];
        size_t len = kSnowLens[i & 63u];
        bench_escape(s);
        dc_snowflake_t sf = 0;
        (void)dc_snowflake_from_buffer(s, len, &sf);
        acc += sf;
    }
    g_bench_sink ^= acc;
}

static void bm_snowflake_format_snprintf(size_t iters) {
    char buf[32];
    uint64_t acc = 0;
    for (size_t i = 0; i < iters; i++) {
        int n = snprintf(buf, sizeof(buf), "%llu", (unsigned long long)(175928847299117063ULL + i));
        acc += (uint64_t)(unsigned char)buf[0] + (uint64_t)n;
    }
    g_bench_sink ^= acc;
}

static void bm_snowflake_format_v2(size_t iters) {
    char buf[32];
    uint64_t acc = 0;
    for (size_t i = 0; i < iters; i++) {
        (void)dc_snowflake_to_cstr(175928847299117063ULL + i, buf, sizeof(buf));
        acc += (uint64_t)(unsigned char)buf[0];
    }
    g_bench_sink ^= acc;
}

/* ---- 2. Allocator: libc malloc/free vs Arena vs Slab (batch of 64 live objects) ---- */

static void bm_alloc_libc_64b(size_t iters) {
    void* ptrs[64];
    uint64_t acc = 0;
    size_t batches = iters / 64u;
    for (size_t b = 0; b < batches; b++) {
        for (size_t j = 0; j < 64u; j++) {
            void* p = dc_alloc(64u);
            bench_escape(p);
            ((unsigned char*)p)[0] = (unsigned char)(b + j);
            ptrs[j] = p;
        }
        for (size_t j = 0; j < 64u; j++) {
            acc += ((unsigned char*)ptrs[j])[0];
            dc_free(ptrs[j]);
        }
    }
    g_bench_sink ^= acc;
}

static void bm_alloc_arena_64b(size_t iters) {
    dc_arena_t arena;
    (void)dc_arena_init(&arena, 65536u);
    void* ptrs[64];
    uint64_t acc = 0;
    size_t batches = iters / 64u;
    for (size_t b = 0; b < batches; b++) {
        dc_arena_reset(&arena);
        for (size_t j = 0; j < 64u; j++) {
            void* p = dc_arena_alloc(&arena, 64u);
            bench_escape(p);
            ((unsigned char*)p)[0] = (unsigned char)(b + j);
            ptrs[j] = p;
        }
        for (size_t j = 0; j < 64u; j++) {
            acc += ((unsigned char*)ptrs[j])[0];
        }
    }
    dc_arena_free(&arena);
    g_bench_sink ^= acc;
}

static void bm_alloc_slab_64b(size_t iters) {
    dc_slab_t slab;
    (void)dc_slab_init(&slab, 64u, 256u);
    void* ptrs[64];
    uint64_t acc = 0;
    size_t batches = iters / 64u;
    for (size_t b = 0; b < batches; b++) {
        for (size_t j = 0; j < 64u; j++) {
            void* p = dc_slab_alloc(&slab);
            bench_escape(p);
            ((unsigned char*)p)[0] = (unsigned char)(b + j);
            ptrs[j] = p;
        }
        for (size_t j = 0; j < 64u; j++) {
            acc += ((unsigned char*)ptrs[j])[0];
            (void)dc_slab_release(&slab, ptrs[j]);
        }
    }
    dc_slab_free(&slab);
    g_bench_sink ^= acc;
}

/* ---- 3. Ring Buffer Throughput ---- */

static unsigned char kRingChunk[1024];

static void bm_ring_push_pop_1k(size_t iters) {
    dc_ring_t ring;
    (void)dc_ring_init(&ring, 8192u);
    unsigned char out[1024];
    uint64_t acc = 0;
    for (size_t i = 0; i < iters; i++) {
        (void)dc_ring_push(&ring, kRingChunk, sizeof(kRingChunk));
        (void)dc_ring_pop(&ring, out, sizeof(out));
        acc += out[i & 1023u];
    }
    dc_ring_free(&ring);
    g_bench_sink ^= acc;
}

static void bm_ring_zerocopy_span(size_t iters) {
    dc_ring_t ring;
    (void)dc_ring_init(&ring, 8192u);
    uint64_t acc = 0;
    for (size_t i = 0; i < iters; i++) {
        unsigned char* wp = NULL;
        size_t wl = 0;
        (void)dc_ring_write_span(&ring, &wp, &wl);
        size_t step = wl >= 256u ? 256u : wl;
        wp[0] = (unsigned char)i;
        (void)dc_ring_commit(&ring, step);
        dc_slice_t rs = dc_ring_read_span(&ring);
        acc += (unsigned char)rs.data[0];
        (void)dc_ring_consume(&ring, rs.len);
    }
    dc_ring_free(&ring);
    g_bench_sink ^= acc;
}

/* ---- 4. JSON Parse & Serialize (Realistic Discord MESSAGE_CREATE payload) ---- */

static const char kDiscordMsgJson[] =
    "{\"t\":\"MESSAGE_CREATE\",\"s\":42091,\"op\":0,\"d\":{"
    "\"id\":\"1234567890123456789\",\"channel_id\":\"987654321098765432\","
    "\"guild_id\":\"555444333222111000\",\"content\":\"Hello from verified FishyDsLib v2!\","
    "\"timestamp\":\"2026-12-15T01:30:00.000000+00:00\",\"tts\":false,"
    "\"mention_everyone\":false,\"pinned\":false,\"type\":0,\"flags\":32768,"
    "\"author\":{\"id\":\"175928847299117063\",\"username\":\"fishy\",\"global_name\":\"Fishy\","
    "\"discriminator\":\"0\",\"bot\":false,\"public_flags\":64},"
    "\"member\":{\"nick\":\"Fish\",\"roles\":[\"111222333444555666\",\"222333444555666777\"],"
    "\"permissions\":\"2147483648\",\"deaf\":false,\"mute\":false}"
    "}}";
static const size_t kDiscordMsgLen = sizeof(kDiscordMsgJson) - 1u;

static void bm_json_parse_heap(size_t iters) {
    uint64_t acc = 0;
    for (size_t i = 0; i < iters; i++) {
        dc_json_doc_t doc;
        if (dc_json_parse_buffer(kDiscordMsgJson, kDiscordMsgLen, &doc) == DC_OK) {
            yyjson_val* d = NULL;
            if (dc_json_get_object(doc.root, "d", &d) == DC_OK) {
                uint64_t id = 0;
                (void)dc_json_get_snowflake(d, "id", &id);
                acc += id;
            }
            dc_json_doc_free(&doc);
        }
    }
    g_bench_sink ^= acc;
}

static void bm_json_parse_arena(size_t iters) {
    dc_arena_t arena;
    (void)dc_arena_init(&arena, 16384u);
    uint64_t acc = 0;
    for (size_t i = 0; i < iters; i++) {
        dc_arena_reset(&arena);
        dc_json_doc_t doc;
        if (dc_json_parse_arena(kDiscordMsgJson, kDiscordMsgLen, &arena, &doc) == DC_OK) {
            yyjson_val* d = NULL;
            if (dc_json_get_object(doc.root, "d", &d) == DC_OK) {
                uint64_t id = 0;
                (void)dc_json_get_snowflake(d, "id", &id);
                acc += id;
            }
        }
    }
    dc_arena_free(&arena);
    g_bench_sink ^= acc;
}

static void bm_json_parse_insitu_arena(size_t iters) {
    dc_arena_t arena;
    (void)dc_arena_init(&arena, 16384u);
    char scratch[1024];
    uint64_t acc = 0;
    for (size_t i = 0; i < iters; i++) {
        dc_arena_reset(&arena);
        memcpy(scratch, kDiscordMsgJson, kDiscordMsgLen);
        memset(scratch + kDiscordMsgLen, 0, 8u);
        dc_json_doc_t doc;
        if (dc_json_parse_insitu_arena(scratch, kDiscordMsgLen, &arena, &doc) == DC_OK) {
            yyjson_val* d = NULL;
            if (dc_json_get_object(doc.root, "d", &d) == DC_OK) {
                uint64_t id = 0;
                (void)dc_json_get_snowflake(d, "id", &id);
                acc += id;
            }
        }
    }
    dc_arena_free(&arena);
    g_bench_sink ^= acc;
}

static void bm_json_serialize_legacy_pretty(size_t iters) {
    dc_string_t out;
    (void)dc_string_init(&out);
    uint64_t acc = 0;
    for (size_t i = 0; i < iters; i++) {
        dc_json_mut_doc_t doc;
        (void)dc_json_mut_doc_create(&doc);
        (void)dc_json_mut_set_string(&doc, doc.root, "content", "Hello Discord v10!");
        (void)dc_json_mut_set_snowflake(&doc, doc.root, "channel_id", 987654321098765432ULL);
        (void)dc_json_mut_set_bool(&doc, doc.root, "tts", 0);
        (void)dc_json_mut_set_uint64(&doc, doc.root, "flags", 32768ULL);
        (void)dc_json_mut_doc_serialize(&doc, &out);
        acc += dc_string_length(&out);
        dc_json_mut_doc_free(&doc);
    }
    dc_string_free(&out);
    g_bench_sink ^= acc;
}

static void bm_json_serialize_v2_arena(size_t iters) {
    dc_arena_t arena;
    (void)dc_arena_init(&arena, 16384u);
    uint64_t acc = 0;
    for (size_t i = 0; i < iters; i++) {
        dc_arena_reset(&arena);
        dc_json_mut_doc_t doc;
        (void)dc_json_mut_doc_create_arena(&arena, &doc);
        (void)dc_json_mut_set_string(&doc, doc.root, "content", "Hello Discord v10!");
        (void)dc_json_mut_set_snowflake(&doc, doc.root, "channel_id", 987654321098765432ULL);
        (void)dc_json_mut_set_bool(&doc, doc.root, "tts", 0);
        (void)dc_json_mut_set_uint64(&doc, doc.root, "flags", 32768ULL);
        dc_slice_t wire = DC_SLICE_EMPTY;
        (void)dc_json_mut_doc_serialize_arena(&doc, &arena, &wire);
        acc += wire.len;
    }
    dc_arena_free(&arena);
    g_bench_sink ^= acc;
}

/* ---- 5. Formatting, Escaping & Slice Hashing ---- */

static const char kEscapeInput[] =
    "Check *this* out: <@175928847299117063> posted `code_block` in #general ||spoiler|| & ~strike~!";

static void bm_format_timestamp_v2(size_t iters) {
    dc_string_t out;
    (void)dc_string_init_with_capacity(&out, 64u);
    uint64_t acc = 0;
    for (size_t i = 0; i < iters; i++) {
        (void)dc_format_timestamp(1765760000LL + (int64_t)i, 'R', &out);
        acc += dc_string_length(&out);
    }
    dc_string_free(&out);
    g_bench_sink ^= acc;
}

static void bm_format_escape_lut(size_t iters) {
    dc_string_t out;
    (void)dc_string_init(&out);
    uint64_t acc = 0;
    for (size_t i = 0; i < iters; i++) {
        (void)dc_format_escape_content(kEscapeInput, &out);
        acc += dc_string_length(&out);
    }
    dc_string_free(&out);
    g_bench_sink ^= acc;
}

static char kHeaderNames[16][32];
static size_t kHeaderLens[16];

static void bm_slice_hash_ci(size_t iters) {
    uint64_t acc = 0;
    for (size_t i = 0; i < iters; i++) {
        char* h = kHeaderNames[i & 15u];
        size_t l = kHeaderLens[i & 15u];
        bench_escape(h);
        acc ^= dc_slice_hash_ascii_ci(dc_slice_from_buf(h, l));
    }
    g_bench_sink ^= acc;
}

/* ---- 6. O(1) Rate-Limit Engine & Gateway v10 FSM ---- */

static uint64_t kRouteHashes[128];

static void bm_ratelimit_o1_engine(size_t iters) {
    dc_rl_engine_t rl;
    (void)dc_rl_engine_init(&rl, 50u, 1000u, 10000u, 600000u, 256u);
    for (size_t r = 0; r < 128u; r++) {
        (void)dc_rl_engine_record(&rl, kRouteHashes[r], kRouteHashes[r] ^ 0xA5A5ULL,
                                  200L, 1, 50u, 49u, 1000ULL, 0, 0, 1000ULL);
    }
    uint64_t acc = 0;
    for (size_t i = 0; i < iters; i++) {
        uint64_t now = 2000ULL + (uint64_t)i * 25ULL;
        dc_rl_decision_t d = dc_rl_engine_acquire(&rl, kRouteHashes[i & 127u], 0, now);
        acc += (uint64_t)d.verdict + d.wait_ms;
    }
    dc_rl_engine_free(&rl);
    g_bench_sink ^= acc;
}

static void bm_gateway_fsm_dispatch(size_t iters) {
    dc_gw_fsm_t fsm;
    dc_gw_fsm_init(&fsm);
    (void)dc_gw_fsm_on_hello(&fsm, 41250u);
    (void)dc_gw_fsm_on_dispatch(&fsm, 1, 1, 0);
    uint64_t acc = 0;
    for (size_t i = 0; i < iters; i++) {
        acc += (uint64_t)dc_gw_fsm_on_dispatch(&fsm, (int64_t)(i + 2u), 0, 0);
        if ((i & 255u) == 0u) {
            acc += (uint64_t)dc_gw_fsm_on_heartbeat_tick(&fsm);
            dc_gw_fsm_on_heartbeat_ack(&fsm);
        }
    }
    g_bench_sink ^= acc;
}

/* ---- 7. Multi-Core & Lock-Free Concurrency Scaling ---- */

typedef struct {
    dc_spsc_t* q;
    size_t count;
} bm_spsc_ctx_t;

static void bm_spsc_prod_fn(void* arg) {
    bm_spsc_ctx_t* ctx = (bm_spsc_ctx_t*)arg;
    for (size_t i = 0; i < ctx->count; i++) {
        while (!dc_spsc_try_push(ctx->q, (uintptr_t)(i + 1u))) {
        }
    }
}

static void bm_spsc_cross_thread(size_t iters) {
    dc_spsc_t q;
    (void)dc_spsc_init(&q, 4096u);
    bm_spsc_ctx_t ctx = { &q, iters };
    dc_platform_thread_t thr;
    (void)dc_platform_thread_create(&thr, bm_spsc_prod_fn, &ctx);
    uint64_t acc = 0;
    for (size_t i = 0; i < iters; i++) {
        uintptr_t v = 0;
        while (!dc_spsc_try_pop(&q, &v)) {
        }
        acc += (uint64_t)v;
    }
    (void)dc_platform_thread_join(thr);
    dc_spsc_free(&q);
    g_bench_sink ^= acc;
}

typedef struct {
    uint32_t events_per_batch;
    _Atomic uint64_t checksum;
} bm_multicore_batch_t;

static void bm_discord_event_batch_worker(void* arg, dc_arena_t* worker_arena, uint32_t worker_id) {
    (void)worker_id;
    bm_multicore_batch_t* job = (bm_multicore_batch_t*)arg;
    uint64_t local_acc = 0;
    for (uint32_t e = 0; e < job->events_per_batch; e++) {
        dc_arena_reset(worker_arena);
        dc_json_doc_t doc;
        if (dc_json_parse_arena(kDiscordMsgJson, kDiscordMsgLen, worker_arena, &doc) == DC_OK) {
            yyjson_val* d = NULL;
            if (dc_json_get_object(doc.root, "d", &d) == DC_OK) {
                uint64_t id = 0, chan = 0, guild = 0;
                (void)dc_json_get_snowflake(d, "id", &id);
                (void)dc_json_get_snowflake(d, "channel_id", &chan);
                (void)dc_json_get_snowflake(d, "guild_id", &guild);
                dc_slice_t content = DC_SLICE_EMPTY;
                (void)dc_json_get_slice(d, "content", &content);
                local_acc ^= id ^ chan ^ guild ^ dc_slice_hash_fnv1a(content);
            }
        }
    }
    atomic_fetch_xor_explicit(&job->checksum, local_acc, memory_order_relaxed);
}

static bench_result_t run_multicore_discord_bench(const char* name, uint32_t worker_count,
                                                  size_t total_events) {
    dc_runtime_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.worker_count = worker_count;
    cfg.queue_capacity = 4096u;
    cfg.worker_arena_bytes = 32768u;
    dc_runtime_t* rt = NULL;
    (void)dc_runtime_create(&cfg, &rt);

    const uint32_t batch_size = 64u;
    const size_t num_batches = total_events / batch_size;
    bm_multicore_batch_t job;
    job.events_per_batch = batch_size;
    atomic_init(&job.checksum, 0ULL);

    /* Warmup */
    for (size_t b = 0; b < 64u; b++) {
        (void)dc_runtime_submit_sharded(rt, (uint64_t)(b + 1u) * 1315423911ULL,
                                        bm_discord_event_batch_worker, &job);
    }
    (void)dc_runtime_drain(rt);

    double samples[5];
    for (size_t s = 0; s < 5u; s++) {
        uint64_t t0 = bench_now_ns();
        for (size_t b = 0; b < num_batches; b++) {
            (void)dc_runtime_submit_sharded(rt, (uint64_t)(b + 1u) * 1315423911ULL,
                                            bm_discord_event_batch_worker, &job);
        }
        (void)dc_runtime_drain(rt);
        uint64_t t1 = bench_now_ns();
        samples[s] = (double)(t1 - t0) / (double)(num_batches * batch_size);
    }
    sort_doubles(samples, 5u);
    double med_ns = samples[2];
    double mops = med_ns > 0.0 ? (1000.0 / med_ns) : 0.0;
    double gbps = med_ns > 0.0 ? ((double)kDiscordMsgLen / med_ns) : 0.0;

    g_bench_sink ^= atomic_load(&job.checksum);
    dc_runtime_free(rt);

    bench_result_t res = { name, med_ns, mops, gbps };
    printf("  %-44s %8.2f ns/op | %8.2f Mops/s | %6.2f GB/s\n",
           res.name, res.ns_per_op, res.mops, res.gbps);
    return res;
}

/* ---- 8. Components V2 Builder: Legacy dc_message_payload_t vs Arena dc_ui_t ---- */

static void bm_components_v2_legacy_payload(size_t iters) {
    dc_string_t out;
    (void)dc_string_init(&out);
    uint64_t acc = 0;
    for (size_t i = 0; i < iters; i++) {
        dc_message_payload_t payload;
        dc_component_t heading, container, section, stext, thumb, sep, row, b1, b2;
        (void)dc_message_payload_init_components_v2(&payload);
        (void)dc_component_v2_text_display_init(&heading, "# FishyDsLib Status");
        (void)dc_message_payload_add_component_move(&payload, &heading);

        (void)dc_component_v2_container_init(&container);
        (void)dc_component_v2_set_accent_color(&container, 0x5865F2u);
        (void)dc_component_v2_section_init(&section);
        (void)dc_component_v2_text_display_init(&stext, "20 cores online at 20M events/sec");
        (void)dc_component_v2_add_child_move(&section, &stext);
        (void)dc_component_v2_thumbnail_init(&thumb, "https://cdn.example.test/icon.png");
        (void)dc_component_v2_set_accessory_move(&section, &thumb);
        (void)dc_component_v2_add_child_move(&container, &section);

        (void)dc_component_v2_separator_init(&sep, 1, 1);
        (void)dc_component_v2_add_child_move(&container, &sep);

        (void)dc_component_v2_action_row_init(&row);
        (void)dc_component_v2_button_init(&b1, DC_BUTTON_STYLE_PRIMARY, "Refresh", "dash:refresh");
        (void)dc_component_v2_add_child_move(&row, &b1);
        (void)dc_component_v2_link_button_init(&b2, "Docs", "https://discord.com/developers");
        (void)dc_component_v2_add_child_move(&row, &b2);
        (void)dc_component_v2_add_child_move(&container, &row);

        (void)dc_message_payload_add_component_move(&payload, &container);
        (void)dc_message_payload_to_json(&payload, &out);
        acc += dc_string_length(&out);
        dc_message_payload_free(&payload);
    }
    dc_string_free(&out);
    g_bench_sink ^= acc;
}

static void bm_components_v2_arena_ui(size_t iters) {
    dc_arena_t arena;
    (void)dc_arena_init(&arena, 16384u);
    uint64_t acc = 0;
    for (size_t i = 0; i < iters; i++) {
        dc_arena_reset(&arena);
        dc_ui_t ui;
        dc_ui_begin_message_v2(&ui, &arena);
        dc_ui_text(&ui, "# FishyDsLib Status");
        dc_ui_container_begin(&ui, 1, 0x5865F2u, 0);
            dc_ui_section_begin(&ui);
                dc_ui_text(&ui, "20 cores online at 20M events/sec");
                dc_ui_section_thumbnail(&ui, "https://cdn.example.test/icon.png", NULL, 0);
            dc_ui_section_end(&ui);
            dc_ui_separator(&ui, 1, 1);
            dc_ui_action_row_begin(&ui);
                dc_ui_button(&ui, DC_BUTTON_STYLE_PRIMARY, "Refresh", "dash:refresh", 0);
                dc_ui_link_button(&ui, "Docs", "https://discord.com/developers", 0);
            dc_ui_action_row_end(&ui);
        dc_ui_container_end(&ui);
        dc_slice_t wire = DC_SLICE_EMPTY;
        (void)dc_ui_finish(&ui, &wire);
        acc += wire.len;
    }
    dc_arena_free(&arena);
    g_bench_sink ^= acc;
}

int main(void) {
    for (size_t i = 0; i < 64u; i++) {
        (void)dc_snowflake_to_cstr(175928847299117063ULL + (uint64_t)i * 4194305ULL,
                                   kSnowInputs[i], sizeof(kSnowInputs[i]));
        kSnowLens[i] = strlen(kSnowInputs[i]);
    }
    static const char* kHdrSeeds[4] = {
        "X-RateLimit-Reset-After",
        "X-RateLimit-Remaining",
        "X-RateLimit-Bucket",
        "Content-Type"
    };
    for (size_t i = 0; i < 16u; i++) {
        const char* src = kHdrSeeds[i & 3u];
        size_t l = strlen(src);
        memcpy(kHeaderNames[i], src, l + 1u);
        kHeaderLens[i] = l;
    }
    for (size_t i = 0; i < sizeof(kRingChunk); i++) kRingChunk[i] = (unsigned char)i;
    for (size_t r = 0; r < 128u; r++) {
        char buf[64];
        int n = snprintf(buf, sizeof(buf), "POST /channels/%zu/messages", 1000000000ULL + r);
        kRouteHashes[r] = dc_slice_hash_fnv1a(dc_slice_from_buf(buf, (size_t)n));
    }

    printf("==================================================================================\n");
    printf(" FishyDsLib v0.2.0 Low-Level Performance Benchmark Suite (LLVM Clang -O3 ThinLTO)\n");
    printf("==================================================================================\n\n");

    printf("[1] Snowflake Parsing & Formatting\n");
    bench_result_t sf_parse_old = run_bench("snowflake_parse (libc strtoull)", bm_snowflake_parse_strtoull, 5000000u, 18u);
    bench_result_t sf_parse_v2  = run_bench("snowflake_parse (SWAR 8-byte v2)", bm_snowflake_parse_swar, 5000000u, 18u);
    print_speedup("SWAR vs strtoull", sf_parse_old, sf_parse_v2);

    bench_result_t sf_fmt_old = run_bench("snowflake_format (legacy snprintf)", bm_snowflake_format_snprintf, 2000000u, 18u);
    bench_result_t sf_fmt_v2  = run_bench("snowflake_format (2-digit LUT v2)", bm_snowflake_format_v2, 5000000u, 18u);
    print_speedup("2-digit LUT vs snprintf", sf_fmt_old, sf_fmt_v2);

    printf("\n[2] Memory Primitives (64-byte hot Discord objects, 64-object live batch)\n");
    bench_result_t alloc_libc  = run_bench("alloc+free 64B (libc malloc/free)", bm_alloc_libc_64b, 3200000u, 64u);
    bench_result_t alloc_arena = run_bench("alloc+reset 64B (dc_arena_t v2)", bm_alloc_arena_64b, 6400000u, 64u);
    bench_result_t alloc_slab  = run_bench("alloc+release 64B (dc_slab_t v2)", bm_alloc_slab_64b, 6400000u, 64u);
    print_speedup("dc_arena_t vs malloc/free", alloc_libc, alloc_arena);
    print_speedup("dc_slab_t vs malloc/free", alloc_libc, alloc_slab);

    printf("\n[3] Streaming Ring Buffer (dc_ring_t)\n");
    run_bench("dc_ring push+pop (1 KiB wrap)", bm_ring_push_pop_1k, 2000000u, 1024u);
    run_bench("dc_ring zero-copy span+commit+consume", bm_ring_zerocopy_span, 10000000u, 0u);

    printf("\n[4] JSON Parse & Serialize (660B Discord MESSAGE_CREATE payload)\n");
    bench_result_t json_heap   = run_bench("json_parse (legacy heap yyjson)", bm_json_parse_heap, 500000u, kDiscordMsgLen);
    bench_result_t json_arena  = run_bench("json_parse (dc_arena_t v2)", bm_json_parse_arena, 500000u, kDiscordMsgLen);
    bench_result_t json_insitu = run_bench("json_parse (in-situ + arena v2)", bm_json_parse_insitu_arena, 500000u, kDiscordMsgLen);
    print_speedup("arena yyjson vs heap yyjson", json_heap, json_arena);
    print_speedup("in-situ arena yyjson vs heap", json_heap, json_insitu);

    bench_result_t jser_old = run_bench("json_serialize (legacy pretty + heap)", bm_json_serialize_legacy_pretty, 500000u, 0u);
    bench_result_t jser_v2  = run_bench("json_serialize (compact + arena v2)", bm_json_serialize_v2_arena, 1000000u, 0u);
    print_speedup("compact arena vs legacy pretty", jser_old, jser_v2);

    printf("\n[5] Formatting, Escaping & Header Hashing\n");
    run_bench("dc_format_timestamp (stack + LUT v2)", bm_format_timestamp_v2, 3000000u, 0u);
    run_bench("dc_format_escape_content (256B LUT v2)", bm_format_escape_lut, 1000000u, sizeof(kEscapeInput) - 1u);
    run_bench("dc_slice_hash_ascii_ci (23B header)", bm_slice_hash_ci, 10000000u, 23u);

    printf("\n[6] Discord API v10 Protocol State Machines (Lean 4 Verified)\n");
    run_bench("dc_rl_engine_acquire (O(1) 128 routes)", bm_ratelimit_o1_engine, 5000000u, 0u);
    run_bench("dc_gw_fsm_on_dispatch + heartbeat", bm_gateway_fsm_dispatch, 10000000u, 0u);

    uint32_t hw_cores = dc_runtime_hardware_cores();
    printf("\n[7] Multi-Core & Lock-Free Concurrency Scaling (%u hardware CPU cores)\n", hw_cores);
    run_bench("dc_spsc_t cross-thread push+pop (2 threads)", bm_spsc_cross_thread, 2000000u, 8u);
    bench_result_t mc_1core = run_multicore_discord_bench(
        "Discord MESSAGE_CREATE pipeline (1 core)", 1u, 131072u);
    char mc_label[64];
    (void)snprintf(mc_label, sizeof(mc_label), "Discord MESSAGE_CREATE pipeline (%u cores)", hw_cores);
    bench_result_t mc_all = run_multicore_discord_bench(mc_label, hw_cores, 262144u);
    print_speedup("multi-core vs 1-core scaling", mc_1core, mc_all);

    printf("\n[8] Discord Components V2 Card Build + Validate + Wire JSON Serialize\n");
    bench_result_t ui_old = run_bench("Components V2 card (legacy dc_component_t)", bm_components_v2_legacy_payload, 50000u, 0u);
    bench_result_t ui_v2  = run_bench("Components V2 card (zero-malloc dc_ui_t)", bm_components_v2_arena_ui, 500000u, 0u);
    print_speedup("zero-malloc dc_ui_t vs legacy payload", ui_old, ui_v2);

    printf("\n==================================================================================\n");
    printf(" Sink checksum: 0x%016llx\n", (unsigned long long)g_bench_sink);
    return 0;
}
