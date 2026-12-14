/**
 * @file dc_arena.c
 * @brief High-throughput bump/slab arena allocator implementation.
 */

#include "dc_arena.h"
#include "dc_alloc.h"
#include <stdalign.h>
#include <string.h>

#define DC_ARENA_DEFAULT_ALIGN ((size_t)alignof(max_align_t))

struct dc_arena_block {
    struct dc_arena_block* next;
    size_t capacity;
    size_t used;
    alignas(max_align_t) unsigned char data[];
};

static int dc_is_power_of_two(size_t x) {
    return x != 0 && (x & (x - 1u)) == 0;
}

static int dc_align_up_checked(size_t value, size_t alignment, size_t* out) {
    size_t mask = alignment - 1u;
    if (value > SIZE_MAX - mask) {
        return 0;
    }
    *out = (value + mask) & ~mask;
    return 1;
}

static dc_arena_block_t* dc_arena_block_create(size_t payload_capacity) {
    if (payload_capacity == 0 || payload_capacity > SIZE_MAX - sizeof(dc_arena_block_t)) {
        return NULL;
    }
    dc_arena_block_t* block = (dc_arena_block_t*)dc_alloc(sizeof(dc_arena_block_t) + payload_capacity);
    if (!block) {
        return NULL;
    }
    block->next = NULL;
    block->capacity = payload_capacity;
    block->used = 0;
    return block;
}

dc_status_t dc_arena_init(dc_arena_t* arena, size_t initial_block_size) {
    if (!arena) return DC_ERROR_NULL_POINTER;

    size_t block_size = initial_block_size > 0 ? initial_block_size : DC_ARENA_DEFAULT_BLOCK_SIZE;
    dc_arena_block_t* head = dc_arena_block_create(block_size);
    if (!head) {
        arena->head = NULL;
        arena->current = NULL;
        arena->default_block_size = 0;
        arena->total_used = 0;
        arena->total_capacity = 0;
        return DC_ERROR_OUT_OF_MEMORY;
    }

    arena->head = head;
    arena->current = head;
    arena->default_block_size = block_size;
    arena->total_used = 0;
    arena->total_capacity = block_size;
    return DC_OK;
}

void dc_arena_free(dc_arena_t* arena) {
    if (!arena) return;
    dc_arena_block_t* block = arena->head;
    while (block) {
        dc_arena_block_t* next = block->next;
        dc_free(block);
        block = next;
    }
    arena->head = NULL;
    arena->current = NULL;
    arena->default_block_size = 0;
    arena->total_used = 0;
    arena->total_capacity = 0;
}

void dc_arena_reset(dc_arena_t* arena) {
    if (!arena || !arena->head) return;

    dc_arena_block_t* extra = arena->head->next;
    while (extra) {
        dc_arena_block_t* next = extra->next;
        dc_free(extra);
        extra = next;
    }
    arena->head->next = NULL;
    arena->head->used = 0;
    arena->current = arena->head;
    arena->total_used = 0;
    arena->total_capacity = arena->head->capacity;
}

dc_arena_mark_t dc_arena_mark(const dc_arena_t* arena) {
    dc_arena_mark_t mark;
    if (!arena || !arena->current) {
        mark.block = NULL;
        mark.used_in_block = 0;
        mark.total_used = 0;
        return mark;
    }
    mark.block = arena->current;
    mark.used_in_block = arena->current->used;
    mark.total_used = arena->total_used;
    return mark;
}

dc_status_t dc_arena_rewind(dc_arena_t* arena, dc_arena_mark_t mark) {
    if (!arena) return DC_ERROR_NULL_POINTER;
    if (!mark.block) {
        if (!arena->head) return DC_OK;
        return DC_ERROR_INVALID_PARAM;
    }

    /* Verify mark.block belongs to this arena chain */
    dc_arena_block_t* cursor = arena->head;
    int found = 0;
    while (cursor) {
        if (cursor == mark.block) {
            found = 1;
            break;
        }
        cursor = cursor->next;
    }
    if (!found || mark.used_in_block > mark.block->capacity) {
        return DC_ERROR_INVALID_PARAM;
    }

    /* Reset all blocks strictly after mark.block so they stay reusable without extra mallocs */
    dc_arena_block_t* after = mark.block->next;
    while (after) {
        after->used = 0;
        after = after->next;
    }
    mark.block->used = mark.used_in_block;
    arena->current = mark.block;
    arena->total_used = mark.total_used;
    return DC_OK;
}

void* dc_arena_alloc_aligned(dc_arena_t* arena, size_t size, size_t alignment) {
    if (!arena || size == 0 || !dc_is_power_of_two(alignment)) {
        return NULL;
    }

    if (!arena->head) {
        if (dc_arena_init(arena, DC_ARENA_DEFAULT_BLOCK_SIZE) != DC_OK) {
            return NULL;
        }
    }

    dc_arena_block_t* block = arena->current;
    while (block) {
        uintptr_t base_addr = (uintptr_t)block->data;
        uintptr_t curr_addr = base_addr + block->used;
        size_t misalign = (size_t)(curr_addr & (alignment - 1u));
        size_t padding = (misalign == 0) ? 0 : (alignment - misalign);

        if (padding <= block->capacity - block->used &&
            size <= (block->capacity - block->used) - padding) {
            size_t offset = block->used + padding;
            block->used = offset + size;
            arena->current = block;
            arena->total_used += padding + size;
            return block->data + offset;
        }

        if (block->next) {
            block = block->next;
            continue;
        }
        break;
    }

    /* Need a new block large enough to satisfy size + worst-case alignment padding */
    size_t extra_pad = alignment > DC_ARENA_DEFAULT_ALIGN ? (alignment - 1u) : 0;
    if (size > SIZE_MAX - extra_pad) {
        return NULL;
    }
    size_t required = size + extra_pad;
    size_t next_cap = arena->default_block_size > 0 ? arena->default_block_size : DC_ARENA_DEFAULT_BLOCK_SIZE;
    if (next_cap < required) {
        size_t aligned_req = 0;
        if (!dc_align_up_checked(required, DC_ARENA_DEFAULT_ALIGN, &aligned_req)) {
            aligned_req = required;
        }
        next_cap = aligned_req;
    }

    dc_arena_block_t* new_block = dc_arena_block_create(next_cap);
    if (!new_block) {
        return NULL;
    }

    block->next = new_block;
    arena->current = new_block;
    arena->total_capacity += new_block->capacity;

    uintptr_t base_addr = (uintptr_t)new_block->data;
    size_t misalign = (size_t)(base_addr & (alignment - 1u));
    size_t padding = (misalign == 0) ? 0 : (alignment - misalign);
    if (padding > new_block->capacity || size > new_block->capacity - padding) {
        return NULL;
    }
    new_block->used = padding + size;
    arena->total_used += padding + size;
    return new_block->data + padding;
}

void* dc_arena_alloc(dc_arena_t* arena, size_t size) {
    return dc_arena_alloc_aligned(arena, size, DC_ARENA_DEFAULT_ALIGN);
}

void* dc_arena_calloc(dc_arena_t* arena, size_t count, size_t size) {
    if (!arena || count == 0 || size == 0) return NULL;
    if (count > SIZE_MAX / size) return NULL;
    size_t total = count * size;
    void* ptr = dc_arena_alloc(arena, total);
    if (!ptr) return NULL;
    memset(ptr, 0, total);
    return ptr;
}

char* dc_arena_dup_cstr(dc_arena_t* arena, const char* cstr) {
    if (!arena || !cstr) return NULL;
    size_t len = strlen(cstr);
    if (len == SIZE_MAX) return NULL;
    char* copy = (char*)dc_arena_alloc_aligned(arena, len + 1u, 1u);
    if (!copy) return NULL;
    memcpy(copy, cstr, len + 1u);
    return copy;
}

dc_status_t dc_arena_dup_slice(dc_arena_t* arena, dc_slice_t src, dc_slice_t* out) {
    if (!arena || !out) return DC_ERROR_NULL_POINTER;
    if (src.len > 0 && !src.data) return DC_ERROR_NULL_POINTER;
    if (src.len == SIZE_MAX) return DC_ERROR_INVALID_PARAM;

    char* copy = (char*)dc_arena_alloc_aligned(arena, src.len + 1u, 1u);
    if (!copy) return DC_ERROR_OUT_OF_MEMORY;
    if (src.len > 0) {
        memcpy(copy, src.data, src.len);
    }
    copy[src.len] = '\0';
    out->data = copy;
    out->len = src.len;
    return DC_OK;
}

size_t dc_arena_bytes_used(const dc_arena_t* arena) {
    return arena ? arena->total_used : 0;
}

size_t dc_arena_bytes_capacity(const dc_arena_t* arena) {
    return arena ? arena->total_capacity : 0;
}
