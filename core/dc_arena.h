#ifndef DC_ARENA_H
#define DC_ARENA_H

/**
 * @file dc_arena.h
 * @brief High-throughput bump/slab arena allocator with O(1) reset and scoped rewind.
 */

#include <stddef.h>
#include <stdint.h>
#include "dc_status.h"
#include "dc_slice.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Default block size for newly initialized arenas (64 KiB).
 */
#define DC_ARENA_DEFAULT_BLOCK_SIZE ((size_t)65536u)

typedef struct dc_arena_block dc_arena_block_t;

/**
 * @brief Chained slab/bump arena allocator.
 */
typedef struct {
    dc_arena_block_t* head;     /**< First allocated slab (kept warm across resets) */
    dc_arena_block_t* current;  /**< Active slab for bump allocations */
    size_t default_block_size;  /**< Minimum payload size for subsequent slabs */
    size_t total_used;          /**< Cumulative bytes allocated across active slabs */
    size_t total_capacity;      /**< Cumulative payload capacity across slabs */
} dc_arena_t;

/**
 * @brief Opaque checkpoint for scoped O(1) arena rewind.
 */
typedef struct {
    dc_arena_block_t* block;
    size_t used_in_block;
    size_t total_used;
} dc_arena_mark_t;

dc_status_t dc_arena_init(dc_arena_t* arena, size_t initial_block_size);
void dc_arena_free(dc_arena_t* arena);
void dc_arena_reset(dc_arena_t* arena);

dc_arena_mark_t dc_arena_mark(const dc_arena_t* arena);
dc_status_t dc_arena_rewind(dc_arena_t* arena, dc_arena_mark_t mark);

void* dc_arena_alloc_aligned(dc_arena_t* arena, size_t size, size_t alignment);
void* dc_arena_alloc(dc_arena_t* arena, size_t size);
void* dc_arena_calloc(dc_arena_t* arena, size_t count, size_t size);

char* dc_arena_dup_cstr(dc_arena_t* arena, const char* cstr);
dc_status_t dc_arena_dup_slice(dc_arena_t* arena, dc_slice_t src, dc_slice_t* out);

size_t dc_arena_bytes_used(const dc_arena_t* arena);
size_t dc_arena_bytes_capacity(const dc_arena_t* arena);

#ifdef __cplusplus
}
#endif

#endif /* DC_ARENA_H */
