#ifndef DC_SLAB_H
#define DC_SLAB_H

/**
 * @file dc_slab.h
 * @brief O(1) fixed-size slab object pool with double-free protection bitmap (Lean 4 verified).
 */

#include <stddef.h>
#include <stdint.h>
#include "dc_status.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DC_SLAB_INVALID_INDEX UINT32_MAX

typedef struct {
    unsigned char* storage;  /**< Contiguous aligned slot storage */
    uint32_t* next_free;     /**< Intrusive-free O(1) free-list index chain */
    uint64_t* used_bitmap;   /**< 1 bit per slot: prevents double-free & invalid release */
    size_t item_size;        /**< Requested item size */
    size_t stride;           /**< Aligned slot stride (>= sizeof(void*)) */
    size_t capacity;         /**< Total slot count */
    size_t bitmap_words;     /**< (capacity + 63) / 64 */
    size_t used_count;       /**< Currently allocated slots */
    uint32_t free_head;      /**< Head slot index of free list or DC_SLAB_INVALID_INDEX */
} dc_slab_t;

dc_status_t dc_slab_init(dc_slab_t* slab, size_t item_size, size_t capacity);
void dc_slab_free(dc_slab_t* slab);
void dc_slab_reset(dc_slab_t* slab);

void* dc_slab_alloc(dc_slab_t* slab);
dc_status_t dc_slab_release(dc_slab_t* slab, void* ptr);

int dc_slab_contains(const dc_slab_t* slab, const void* ptr);
size_t dc_slab_used(const dc_slab_t* slab);
size_t dc_slab_capacity(const dc_slab_t* slab);
size_t dc_slab_available(const dc_slab_t* slab);

#ifdef __cplusplus
}
#endif

#endif /* DC_SLAB_H */
