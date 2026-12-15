/**
 * @file dc_slab.c
 * @brief O(1) fixed-size slab object pool implementation.
 */

#include "dc_slab.h"
#include "dc_alloc.h"
#include <stdalign.h>
#include <string.h>

static size_t dc_slab_align_stride(size_t item_size) {
    size_t align = alignof(max_align_t);
    if (align < sizeof(void*)) align = sizeof(void*);
    size_t mask = align - 1u;
    if (item_size > SIZE_MAX - mask) return 0u;
    size_t s = (item_size + mask) & ~mask;
    return s < align ? align : s;
}

dc_status_t dc_slab_init(dc_slab_t* slab, size_t item_size, size_t capacity) {
    if (!slab) return DC_ERROR_NULL_POINTER;
    memset(slab, 0, sizeof(*slab));
    if (item_size == 0 || capacity == 0 || capacity >= (size_t)DC_SLAB_INVALID_INDEX) {
        return DC_ERROR_INVALID_PARAM;
    }

    size_t stride = dc_slab_align_stride(item_size);
    if (stride == 0 || capacity > SIZE_MAX / stride) {
        return DC_ERROR_INVALID_PARAM;
    }

    size_t bitmap_words = (capacity + 63u) / 64u;
    unsigned char* storage = (unsigned char*)dc_alloc(capacity * stride);
    if (!storage) return DC_ERROR_OUT_OF_MEMORY;

    uint32_t* next_free = (uint32_t*)dc_alloc(capacity * sizeof(uint32_t));
    if (!next_free) {
        dc_free(storage);
        return DC_ERROR_OUT_OF_MEMORY;
    }

    uint64_t* bitmap = (uint64_t*)dc_calloc(bitmap_words, sizeof(uint64_t));
    if (!bitmap) {
        dc_free(next_free);
        dc_free(storage);
        return DC_ERROR_OUT_OF_MEMORY;
    }

    for (size_t i = 0; i + 1u < capacity; i++) {
        next_free[i] = (uint32_t)(i + 1u);
    }
    next_free[capacity - 1u] = DC_SLAB_INVALID_INDEX;

    slab->storage = storage;
    slab->next_free = next_free;
    slab->used_bitmap = bitmap;
    slab->item_size = item_size;
    slab->stride = stride;
    slab->capacity = capacity;
    slab->bitmap_words = bitmap_words;
    slab->used_count = 0;
    slab->free_head = 0u;
    return DC_OK;
}

void dc_slab_free(dc_slab_t* slab) {
    if (!slab) return;
    dc_free(slab->storage);
    dc_free(slab->next_free);
    dc_free(slab->used_bitmap);
    memset(slab, 0, sizeof(*slab));
    slab->free_head = DC_SLAB_INVALID_INDEX;
}

void dc_slab_reset(dc_slab_t* slab) {
    if (!slab || !slab->storage || slab->capacity == 0) return;
    memset(slab->used_bitmap, 0, slab->bitmap_words * sizeof(uint64_t));
    for (size_t i = 0; i + 1u < slab->capacity; i++) {
        slab->next_free[i] = (uint32_t)(i + 1u);
    }
    slab->next_free[slab->capacity - 1u] = DC_SLAB_INVALID_INDEX;
    slab->used_count = 0;
    slab->free_head = 0u;
}

void* dc_slab_alloc(dc_slab_t* slab) {
    if (!slab || !slab->storage || slab->free_head == DC_SLAB_INVALID_INDEX) {
        return NULL;
    }
    uint32_t idx = slab->free_head;
    slab->free_head = slab->next_free[idx];
    slab->next_free[idx] = DC_SLAB_INVALID_INDEX;

    slab->used_bitmap[idx >> 6] |= (1ULL << (idx & 63u));
    slab->used_count++;
    return slab->storage + ((size_t)idx * slab->stride);
}

int dc_slab_contains(const dc_slab_t* slab, const void* ptr) {
    if (!slab || !slab->storage || !ptr || slab->stride == 0) return 0;
    uintptr_t base = (uintptr_t)slab->storage;
    uintptr_t addr = (uintptr_t)ptr;
    uintptr_t total_bytes = (uintptr_t)(slab->capacity * slab->stride);
    if (addr < base || addr - base >= total_bytes) return 0;
    return ((size_t)(addr - base) % slab->stride) == 0 ? 1 : 0;
}

dc_status_t dc_slab_release(dc_slab_t* slab, void* ptr) {
    if (!slab || !ptr) return DC_ERROR_NULL_POINTER;
    if (!slab->storage || slab->stride == 0) return DC_ERROR_INVALID_STATE;

    uintptr_t base = (uintptr_t)slab->storage;
    uintptr_t addr = (uintptr_t)ptr;
    uintptr_t total_bytes = (uintptr_t)(slab->capacity * slab->stride);
    if (addr < base || addr - base >= total_bytes) {
        return DC_ERROR_INVALID_PARAM;
    }

    size_t offset = (size_t)(addr - base);
    if (offset % slab->stride != 0) {
        return DC_ERROR_INVALID_PARAM;
    }

    uint32_t idx = (uint32_t)(offset / slab->stride);
    uint64_t mask = 1ULL << (idx & 63u);
    if ((slab->used_bitmap[idx >> 6] & mask) == 0ULL) {
        /* Double-free prevented deterministically */
        return DC_ERROR_INVALID_STATE;
    }

    slab->used_bitmap[idx >> 6] &= ~mask;
    slab->next_free[idx] = slab->free_head;
    slab->free_head = idx;
    slab->used_count--;
    return DC_OK;
}

size_t dc_slab_used(const dc_slab_t* slab) {
    return slab ? slab->used_count : 0u;
}

size_t dc_slab_capacity(const dc_slab_t* slab) {
    return slab ? slab->capacity : 0u;
}

size_t dc_slab_available(const dc_slab_t* slab) {
    if (!slab || slab->used_count > slab->capacity) return 0u;
    return slab->capacity - slab->used_count;
}
