/**
 * @file dc_ring.c
 * @brief Power-of-two byte ring buffer implementation.
 */

#include "dc_ring.h"
#include "dc_alloc.h"
#include <string.h>

static size_t dc_next_power_of_two(size_t v) {
    if (v <= 1u) return 1u;
    if (v > ((SIZE_MAX >> 1) + 1u)) return 0u; /* overflow */
    size_t p = 1u;
    while (p < v) {
        p <<= 1u;
    }
    return p;
}

dc_status_t dc_ring_init(dc_ring_t* ring, size_t min_capacity) {
    if (!ring) return DC_ERROR_NULL_POINTER;
    if (min_capacity == 0) return DC_ERROR_INVALID_PARAM;

    size_t cap = dc_next_power_of_two(min_capacity);
    if (cap == 0) return DC_ERROR_INVALID_PARAM;

    unsigned char* buf = (unsigned char*)dc_alloc(cap);
    if (!buf) {
        ring->data = NULL;
        ring->capacity = 0;
        ring->mask = 0;
        ring->read_pos = 0;
        ring->write_pos = 0;
        return DC_ERROR_OUT_OF_MEMORY;
    }

    ring->data = buf;
    ring->capacity = cap;
    ring->mask = cap - 1u;
    ring->read_pos = 0;
    ring->write_pos = 0;
    return DC_OK;
}

void dc_ring_free(dc_ring_t* ring) {
    if (!ring) return;
    dc_free(ring->data);
    ring->data = NULL;
    ring->capacity = 0;
    ring->mask = 0;
    ring->read_pos = 0;
    ring->write_pos = 0;
}

void dc_ring_clear(dc_ring_t* ring) {
    if (!ring) return;
    ring->read_pos = 0;
    ring->write_pos = 0;
}

size_t dc_ring_capacity(const dc_ring_t* ring) {
    return ring ? ring->capacity : 0;
}

size_t dc_ring_used(const dc_ring_t* ring) {
    if (!ring || !ring->data) return 0;
    return (size_t)(ring->write_pos - ring->read_pos);
}

size_t dc_ring_free_space(const dc_ring_t* ring) {
    if (!ring || !ring->data) return 0;
    return ring->capacity - dc_ring_used(ring);
}

dc_status_t dc_ring_push(dc_ring_t* ring, const void* src, size_t len) {
    if (!ring) return DC_ERROR_NULL_POINTER;
    if (len == 0) return DC_OK;
    if (!src) return DC_ERROR_NULL_POINTER;
    if (!ring->data) return DC_ERROR_INVALID_STATE;

    if (len > dc_ring_free_space(ring)) {
        return DC_ERROR_BUFFER_TOO_SMALL;
    }

    size_t head = (size_t)(ring->write_pos & (uint64_t)ring->mask);
    size_t first = ring->capacity - head;
    if (first > len) first = len;

    const unsigned char* bytes = (const unsigned char*)src;
    memcpy(ring->data + head, bytes, first);
    if (len > first) {
        memcpy(ring->data, bytes + first, len - first);
    }
    ring->write_pos += (uint64_t)len;
    return DC_OK;
}

dc_status_t dc_ring_peek(const dc_ring_t* ring, void* dst, size_t len) {
    if (!ring) return DC_ERROR_NULL_POINTER;
    if (len == 0) return DC_OK;
    if (!dst) return DC_ERROR_NULL_POINTER;
    if (!ring->data) return DC_ERROR_INVALID_STATE;

    if (len > dc_ring_used(ring)) {
        return DC_ERROR_BUFFER_TOO_SMALL;
    }

    size_t tail = (size_t)(ring->read_pos & (uint64_t)ring->mask);
    size_t first = ring->capacity - tail;
    if (first > len) first = len;

    unsigned char* out = (unsigned char*)dst;
    memcpy(out, ring->data + tail, first);
    if (len > first) {
        memcpy(out + first, ring->data, len - first);
    }
    return DC_OK;
}

dc_status_t dc_ring_consume(dc_ring_t* ring, size_t len) {
    if (!ring) return DC_ERROR_NULL_POINTER;
    if (len == 0) return DC_OK;
    if (!ring->data) return DC_ERROR_INVALID_STATE;
    if (len > dc_ring_used(ring)) {
        return DC_ERROR_BUFFER_TOO_SMALL;
    }
    ring->read_pos += (uint64_t)len;
    return DC_OK;
}

dc_status_t dc_ring_pop(dc_ring_t* ring, void* dst, size_t len) {
    dc_status_t st = dc_ring_peek(ring, dst, len);
    if (st != DC_OK) return st;
    return dc_ring_consume(ring, len);
}

dc_slice_t dc_ring_read_span(const dc_ring_t* ring) {
    if (!ring || !ring->data) return DC_SLICE_EMPTY;
    size_t used = dc_ring_used(ring);
    if (used == 0) return DC_SLICE_EMPTY;

    size_t tail = (size_t)(ring->read_pos & (uint64_t)ring->mask);
    size_t contig = ring->capacity - tail;
    if (contig > used) contig = used;
    return dc_slice_from_buf((const char*)(ring->data + tail), contig);
}

dc_status_t dc_ring_write_span(dc_ring_t* ring, unsigned char** out_ptr, size_t* out_len) {
    if (!ring || !out_ptr || !out_len) return DC_ERROR_NULL_POINTER;
    if (!ring->data) {
        *out_ptr = NULL;
        *out_len = 0;
        return DC_ERROR_INVALID_STATE;
    }

    size_t avail = dc_ring_free_space(ring);
    if (avail == 0) {
        *out_ptr = NULL;
        *out_len = 0;
        return DC_OK;
    }

    size_t head = (size_t)(ring->write_pos & (uint64_t)ring->mask);
    size_t contig = ring->capacity - head;
    if (contig > avail) contig = avail;
    *out_ptr = ring->data + head;
    *out_len = contig;
    return DC_OK;
}

dc_status_t dc_ring_commit(dc_ring_t* ring, size_t len) {
    if (!ring) return DC_ERROR_NULL_POINTER;
    if (len == 0) return DC_OK;
    if (!ring->data) return DC_ERROR_INVALID_STATE;
    if (len > dc_ring_free_space(ring)) {
        return DC_ERROR_BUFFER_TOO_SMALL;
    }
    ring->write_pos += (uint64_t)len;
    return DC_OK;
}
