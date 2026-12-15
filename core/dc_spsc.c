/**
 * @file dc_spsc.c
 * @brief Lock-free cache-line-aligned SPSC atomic ring queue implementation.
 */

#include "core/dc_spsc.h"
#include "core/dc_alloc.h"
#include <string.h>

static size_t dc_spsc_next_pow2(size_t v) {
    if (v <= 2u) return 2u;
    if (v > ((SIZE_MAX >> 1) + 1u)) return 0u;
    size_t p = 2u;
    while (p < v) p <<= 1u;
    return p;
}

dc_status_t dc_spsc_init(dc_spsc_t* q, size_t min_capacity) {
    if (!q) return DC_ERROR_NULL_POINTER;
    memset(q, 0, sizeof(*q));
    if (min_capacity == 0) return DC_ERROR_INVALID_PARAM;

    size_t cap = dc_spsc_next_pow2(min_capacity);
    if (cap == 0) return DC_ERROR_INVALID_PARAM;

    uintptr_t* slots = (uintptr_t*)dc_calloc(cap, sizeof(uintptr_t));
    if (!slots) return DC_ERROR_OUT_OF_MEMORY;

    q->slots = slots;
    q->capacity = cap;
    q->mask = cap - 1u;
    atomic_init(&q->head, 0ULL);
    atomic_init(&q->tail, 0ULL);
    q->cached_tail = 0ULL;
    q->cached_head = 0ULL;
    return DC_OK;
}

void dc_spsc_free(dc_spsc_t* q) {
    if (!q) return;
    dc_free(q->slots);
    q->slots = NULL;
    q->capacity = 0;
    q->mask = 0;
}

int dc_spsc_try_push(dc_spsc_t* q, uintptr_t item) {
    if (!q || !q->slots) return 0;
    uint64_t h = atomic_load_explicit(&q->head, memory_order_relaxed);
    if (h - q->cached_tail >= (uint64_t)q->capacity) {
        q->cached_tail = atomic_load_explicit(&q->tail, memory_order_acquire);
        if (h - q->cached_tail >= (uint64_t)q->capacity) {
            return 0; /* Full */
        }
    }
    q->slots[(size_t)(h & (uint64_t)q->mask)] = item;
    atomic_store_explicit(&q->head, h + 1ULL, memory_order_release);
    return 1;
}

int dc_spsc_try_pop(dc_spsc_t* q, uintptr_t* out_item) {
    if (!q || !q->slots || !out_item) return 0;
    uint64_t t = atomic_load_explicit(&q->tail, memory_order_relaxed);
    if (t == q->cached_head) {
        q->cached_head = atomic_load_explicit(&q->head, memory_order_acquire);
        if (t == q->cached_head) {
            return 0; /* Empty */
        }
    }
    *out_item = q->slots[(size_t)(t & (uint64_t)q->mask)];
    atomic_store_explicit(&q->tail, t + 1ULL, memory_order_release);
    return 1;
}

size_t dc_spsc_capacity(const dc_spsc_t* q) {
    return q ? q->capacity : 0u;
}

size_t dc_spsc_len(const dc_spsc_t* q) {
    if (!q || !q->slots) return 0u;
    uint64_t h = atomic_load_explicit(&q->head, memory_order_acquire);
    uint64_t t = atomic_load_explicit(&q->tail, memory_order_acquire);
    return (h >= t) ? (size_t)(h - t) : 0u;
}

int dc_spsc_is_empty(const dc_spsc_t* q) {
    return dc_spsc_len(q) == 0u ? 1 : 0;
}

int dc_spsc_is_full(const dc_spsc_t* q) {
    if (!q || !q->slots) return 0;
    return dc_spsc_len(q) >= q->capacity ? 1 : 0;
}
