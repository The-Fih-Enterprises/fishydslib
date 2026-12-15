/**
 * @file dc_runtime.c
 * @brief Multi-core affinity-sharded async worker runtime implementation.
 */

#include "core/dc_runtime.h"
#include "core/dc_alloc.h"
#include "core/dc_platform.h"
#include <stdalign.h>
#include <stdatomic.h>
#include <string.h>

#define DC_RUNTIME_DEFAULT_QUEUE_CAP 4096u
#define DC_RUNTIME_MAX_WORKERS 128u

typedef struct {
    dc_task_fn_t task_fn;
    dc_future_fn_t future_fn;
    void* arg;
    dc_future_t* future;
} dc_runtime_item_t;

struct dc_future {
    dc_platform_mutex_t lock;
    dc_platform_cond_t cond;
    _Atomic int ready;
    dc_status_t status;
    uintptr_t value;
};

typedef struct {
    alignas(64) dc_runtime_t* rt;
    uint32_t worker_id;
    dc_platform_thread_t thread;
    int thread_started;

    dc_platform_mutex_t q_lock;
    dc_platform_cond_t q_not_empty;
    dc_platform_cond_t q_not_full;
    dc_runtime_item_t* ring;
    size_t capacity;
    size_t mask;
    size_t head;
    size_t tail;
    int stop;

    dc_arena_t arena;
} dc_runtime_worker_t;

struct dc_runtime {
    dc_runtime_worker_t* workers;
    uint32_t worker_count;
    alignas(64) _Atomic uint64_t rr_cursor;
    alignas(64) _Atomic uint64_t submitted;
    alignas(64) _Atomic uint64_t completed;
    dc_platform_mutex_t drain_lock;
    dc_platform_cond_t drain_cond;
    _Atomic int shutting_down;
};

static size_t dc_rt_next_pow2(size_t v) {
    if (v <= 16u) return 16u;
    if (v > ((SIZE_MAX >> 1) + 1u)) return 0u;
    size_t p = 16u;
    while (p < v) p <<= 1u;
    return p;
}

uint32_t dc_runtime_hardware_cores(void) {
    size_t n = dc_platform_cpu_count();
    if (n == 0u) return 1u;
    if (n > DC_RUNTIME_MAX_WORKERS) return DC_RUNTIME_MAX_WORKERS;
    return (uint32_t)n;
}

uint32_t dc_runtime_worker_for_key(uint64_t shard_key, uint32_t worker_count) {
    if (worker_count <= 1u) return 0u;
    /* SplitMix64-style avalanche for uniform guild/channel distribution */
    uint64_t z = shard_key * 0x9E3779B97F4A7C15ULL;
    z ^= z >> 30;
    z *= 0xBF58476D1CE4E5B9ULL;
    z ^= z >> 27;
    return (uint32_t)(z % (uint64_t)worker_count);
}

static void dc_worker_main(void* arg) {
    dc_runtime_worker_t* w = (dc_runtime_worker_t*)arg;
    dc_runtime_t* rt = w->rt;

    for (;;) {
        dc_runtime_item_t item;
        dc_platform_mutex_lock(&w->q_lock);
        while (w->head == w->tail && !w->stop) {
            dc_platform_cond_wait(&w->q_not_empty, &w->q_lock);
        }
        if (w->head == w->tail && w->stop) {
            dc_platform_mutex_unlock(&w->q_lock);
            break;
        }
        item = w->ring[w->tail & w->mask];
        w->tail++;
        dc_platform_cond_signal(&w->q_not_full);
        dc_platform_mutex_unlock(&w->q_lock);

        /* Execute task with reusable zero-malloc worker-local bump arena */
        dc_arena_reset(&w->arena);
        if (item.future && item.future_fn) {
            uintptr_t val = 0;
            dc_status_t st = item.future_fn(item.arg, &w->arena, w->worker_id, &val);
            dc_platform_mutex_lock(&item.future->lock);
            item.future->status = st;
            item.future->value = val;
            atomic_store_explicit(&item.future->ready, 1, memory_order_release);
            dc_platform_cond_broadcast(&item.future->cond);
            dc_platform_mutex_unlock(&item.future->lock);
        } else if (item.task_fn) {
            item.task_fn(item.arg, &w->arena, w->worker_id);
        }

        uint64_t done = atomic_fetch_add_explicit(&rt->completed, 1ULL, memory_order_acq_rel) + 1ULL;
        uint64_t sub = atomic_load_explicit(&rt->submitted, memory_order_acquire);
        if (done == sub) {
            dc_platform_mutex_lock(&rt->drain_lock);
            dc_platform_cond_broadcast(&rt->drain_cond);
            dc_platform_mutex_unlock(&rt->drain_lock);
        }
    }
}

dc_status_t dc_runtime_create(const dc_runtime_config_t* config, dc_runtime_t** out_rt) {
    if (!out_rt) return DC_ERROR_NULL_POINTER;
    *out_rt = NULL;

    uint32_t workers = (config && config->worker_count > 0u)
                           ? config->worker_count
                           : dc_runtime_hardware_cores();
    if (workers > DC_RUNTIME_MAX_WORKERS) workers = DC_RUNTIME_MAX_WORKERS;

    size_t qcap = dc_rt_next_pow2(
        (config && config->queue_capacity > 0u) ? config->queue_capacity : DC_RUNTIME_DEFAULT_QUEUE_CAP);
    if (qcap == 0u) return DC_ERROR_INVALID_PARAM;

    size_t arena_bytes = (config && config->worker_arena_bytes > 0u)
                             ? config->worker_arena_bytes
                             : DC_ARENA_DEFAULT_BLOCK_SIZE;

    dc_runtime_t* rt = (dc_runtime_t*)dc_calloc(1u, sizeof(dc_runtime_t));
    if (!rt) return DC_ERROR_OUT_OF_MEMORY;

    rt->workers = (dc_runtime_worker_t*)dc_calloc(workers, sizeof(dc_runtime_worker_t));
    if (!rt->workers) {
        dc_free(rt);
        return DC_ERROR_OUT_OF_MEMORY;
    }

    rt->worker_count = workers;
    atomic_init(&rt->rr_cursor, 0ULL);
    atomic_init(&rt->submitted, 0ULL);
    atomic_init(&rt->completed, 0ULL);
    atomic_init(&rt->shutting_down, 0);

    if (!dc_platform_mutex_init(&rt->drain_lock) || !dc_platform_cond_init(&rt->drain_cond)) {
        dc_free(rt->workers);
        dc_free(rt);
        return DC_ERROR_INVALID_STATE;
    }

    for (uint32_t i = 0; i < workers; i++) {
        dc_runtime_worker_t* w = &rt->workers[i];
        w->rt = rt;
        w->worker_id = i;
        w->capacity = qcap;
        w->mask = qcap - 1u;
        w->ring = (dc_runtime_item_t*)dc_calloc(qcap, sizeof(dc_runtime_item_t));
        if (!w->ring ||
            !dc_platform_mutex_init(&w->q_lock) ||
            !dc_platform_cond_init(&w->q_not_empty) ||
            !dc_platform_cond_init(&w->q_not_full) ||
            dc_arena_init(&w->arena, arena_bytes) != DC_OK) {
            dc_runtime_free(rt);
            return DC_ERROR_OUT_OF_MEMORY;
        }
        if (!dc_platform_thread_create(&w->thread, dc_worker_main, w)) {
            dc_runtime_free(rt);
            return DC_ERROR_INVALID_STATE;
        }
        w->thread_started = 1;
    }

    *out_rt = rt;
    return DC_OK;
}

void dc_runtime_free(dc_runtime_t* rt) {
    if (!rt) return;
    atomic_store_explicit(&rt->shutting_down, 1, memory_order_release);

    if (rt->workers) {
        for (uint32_t i = 0; i < rt->worker_count; i++) {
            dc_runtime_worker_t* w = &rt->workers[i];
            if (w->thread_started) {
                dc_platform_mutex_lock(&w->q_lock);
                w->stop = 1;
                dc_platform_cond_broadcast(&w->q_not_empty);
                dc_platform_cond_broadcast(&w->q_not_full);
                dc_platform_mutex_unlock(&w->q_lock);
            }
        }
        for (uint32_t i = 0; i < rt->worker_count; i++) {
            dc_runtime_worker_t* w = &rt->workers[i];
            if (w->thread_started) {
                (void)dc_platform_thread_join(w->thread);
                w->thread_started = 0;
            }
            dc_arena_free(&w->arena);
            dc_free(w->ring);
            dc_platform_cond_destroy(&w->q_not_empty);
            dc_platform_cond_destroy(&w->q_not_full);
            dc_platform_mutex_destroy(&w->q_lock);
        }
        dc_free(rt->workers);
    }

    dc_platform_cond_destroy(&rt->drain_cond);
    dc_platform_mutex_destroy(&rt->drain_lock);
    dc_free(rt);
}

static dc_status_t dc_runtime_enqueue(dc_runtime_t* rt, uint32_t worker_idx, dc_runtime_item_t item) {
    if (!rt || worker_idx >= rt->worker_count) return DC_ERROR_INVALID_PARAM;
    if (atomic_load_explicit(&rt->shutting_down, memory_order_acquire)) {
        return DC_ERROR_INVALID_STATE;
    }

    dc_runtime_worker_t* w = &rt->workers[worker_idx];
    atomic_fetch_add_explicit(&rt->submitted, 1ULL, memory_order_acq_rel);

    dc_platform_mutex_lock(&w->q_lock);
    while ((w->head - w->tail) >= w->capacity && !w->stop) {
        dc_platform_cond_wait(&w->q_not_full, &w->q_lock);
    }
    if (w->stop) {
        dc_platform_mutex_unlock(&w->q_lock);
        atomic_fetch_add_explicit(&rt->completed, 1ULL, memory_order_acq_rel);
        return DC_ERROR_INVALID_STATE;
    }
    w->ring[w->head & w->mask] = item;
    w->head++;
    dc_platform_cond_signal(&w->q_not_empty);
    dc_platform_mutex_unlock(&w->q_lock);
    return DC_OK;
}

dc_status_t dc_runtime_submit(dc_runtime_t* rt, dc_task_fn_t fn, void* arg) {
    if (!rt || !fn) return DC_ERROR_NULL_POINTER;
    uint64_t idx = atomic_fetch_add_explicit(&rt->rr_cursor, 1ULL, memory_order_relaxed);
    uint32_t worker = (uint32_t)(idx % (uint64_t)rt->worker_count);
    dc_runtime_item_t item = { fn, NULL, arg, NULL };
    return dc_runtime_enqueue(rt, worker, item);
}

dc_status_t dc_runtime_submit_sharded(dc_runtime_t* rt, uint64_t shard_key,
                                      dc_task_fn_t fn, void* arg) {
    if (!rt || !fn) return DC_ERROR_NULL_POINTER;
    uint32_t worker = dc_runtime_worker_for_key(shard_key, rt->worker_count);
    dc_runtime_item_t item = { fn, NULL, arg, NULL };
    return dc_runtime_enqueue(rt, worker, item);
}

dc_status_t dc_runtime_submit_future(dc_runtime_t* rt, uint64_t shard_key,
                                     dc_future_fn_t fn, void* arg,
                                     dc_future_t** out_future) {
    if (!rt || !fn || !out_future) return DC_ERROR_NULL_POINTER;
    *out_future = NULL;

    dc_future_t* fut = (dc_future_t*)dc_calloc(1u, sizeof(dc_future_t));
    if (!fut) return DC_ERROR_OUT_OF_MEMORY;
    if (!dc_platform_mutex_init(&fut->lock) || !dc_platform_cond_init(&fut->cond)) {
        dc_free(fut);
        return DC_ERROR_INVALID_STATE;
    }
    atomic_init(&fut->ready, 0);
    fut->status = DC_ERROR_TRY_AGAIN;

    uint32_t worker = (shard_key == 0ULL)
                          ? (uint32_t)(atomic_fetch_add_explicit(&rt->rr_cursor, 1ULL, memory_order_relaxed) %
                                       (uint64_t)rt->worker_count)
                          : dc_runtime_worker_for_key(shard_key, rt->worker_count);

    dc_runtime_item_t item = { NULL, fn, arg, fut };
    dc_status_t st = dc_runtime_enqueue(rt, worker, item);
    if (st != DC_OK) {
        dc_future_free(fut);
        return st;
    }
    *out_future = fut;
    return DC_OK;
}

int dc_future_is_ready(const dc_future_t* future) {
    if (!future) return 0;
    return atomic_load_explicit(&future->ready, memory_order_acquire) != 0 ? 1 : 0;
}

dc_status_t dc_future_wait(dc_future_t* future, uint32_t timeout_ms) {
    if (!future) return DC_ERROR_NULL_POINTER;
    if (dc_future_is_ready(future)) return DC_OK;

    dc_platform_mutex_lock(&future->lock);
    while (!atomic_load_explicit(&future->ready, memory_order_acquire)) {
        if (timeout_ms == 0u) {
            dc_platform_cond_wait(&future->cond, &future->lock);
        } else {
            if (!dc_platform_cond_wait_ms(&future->cond, &future->lock, timeout_ms)) {
                dc_platform_mutex_unlock(&future->lock);
                return dc_future_is_ready(future) ? DC_OK : DC_ERROR_TIMEOUT;
            }
        }
    }
    dc_platform_mutex_unlock(&future->lock);
    return DC_OK;
}

dc_status_t dc_future_result(const dc_future_t* future, dc_status_t* out_status, uintptr_t* out_value) {
    if (!future) return DC_ERROR_NULL_POINTER;
    if (!dc_future_is_ready(future)) return DC_ERROR_TRY_AGAIN;
    if (out_status) *out_status = future->status;
    if (out_value) *out_value = future->value;
    return DC_OK;
}

void dc_future_free(dc_future_t* future) {
    if (!future) return;
    dc_platform_cond_destroy(&future->cond);
    dc_platform_mutex_destroy(&future->lock);
    dc_free(future);
}

dc_status_t dc_runtime_drain(dc_runtime_t* rt) {
    if (!rt) return DC_ERROR_NULL_POINTER;
    dc_platform_mutex_lock(&rt->drain_lock);
    while (atomic_load_explicit(&rt->completed, memory_order_acquire) <
           atomic_load_explicit(&rt->submitted, memory_order_acquire)) {
        dc_platform_cond_wait_ms(&rt->drain_cond, &rt->drain_lock, 5u);
    }
    dc_platform_mutex_unlock(&rt->drain_lock);
    return DC_OK;
}

uint32_t dc_runtime_worker_count(const dc_runtime_t* rt) {
    return rt ? rt->worker_count : 0u;
}

dc_status_t dc_runtime_stats(const dc_runtime_t* rt, dc_runtime_stats_t* out_stats) {
    if (!rt || !out_stats) return DC_ERROR_NULL_POINTER;
    uint64_t sub = atomic_load_explicit(&rt->submitted, memory_order_acquire);
    uint64_t done = atomic_load_explicit(&rt->completed, memory_order_acquire);
    out_stats->worker_count = rt->worker_count;
    out_stats->submitted_tasks = sub;
    out_stats->completed_tasks = done;
    out_stats->in_flight_tasks = (sub >= done) ? (sub - done) : 0ULL;
    return DC_OK;
}
