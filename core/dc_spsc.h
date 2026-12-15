#ifndef DC_SPSC_H
#define DC_SPSC_H

/**
 * @file dc_spsc.h
 * @brief Lock-free, cache-line-aligned SPSC atomic ring queue (Lean 4 verified).
 *
 * Uses C17 acquire/release atomics and separate 64-byte cache lines for producer
 * and consumer cursors (with cached remote cursor shadows) to avoid false sharing
 * across CPU cores.
 */

#include <stddef.h>
#include <stdint.h>
#include <stdalign.h>
#include <stdatomic.h>
#include "core/dc_status.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DC_CACHELINE_SIZE 64u

typedef struct {
    uintptr_t* slots;
    size_t capacity;
    size_t mask;

    alignas(64) _Atomic uint64_t head; /**< Written by producer, read by consumer */
    uint64_t cached_tail;              /**< Producer-local shadow of consumer tail */

    alignas(64) _Atomic uint64_t tail; /**< Written by consumer, read by producer */
    uint64_t cached_head;              /**< Consumer-local shadow of producer head */
} dc_spsc_t;

dc_status_t dc_spsc_init(dc_spsc_t* q, size_t min_capacity);
void dc_spsc_free(dc_spsc_t* q);

int dc_spsc_try_push(dc_spsc_t* q, uintptr_t item);
int dc_spsc_try_pop(dc_spsc_t* q, uintptr_t* out_item);

size_t dc_spsc_capacity(const dc_spsc_t* q);
size_t dc_spsc_len(const dc_spsc_t* q);
int dc_spsc_is_empty(const dc_spsc_t* q);
int dc_spsc_is_full(const dc_spsc_t* q);

#ifdef __cplusplus
}
#endif

#endif /* DC_SPSC_H */
