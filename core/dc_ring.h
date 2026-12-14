#ifndef DC_RING_H
#define DC_RING_H

/**
 * @file dc_ring.h
 * @brief Power-of-two byte ring buffer for zero-copy streaming I/O.
 *
 * Formally verified invariants (see lean/FishyDsLib/RingBuffer.lean):
 *   - capacity is a non-zero power of two, mask == capacity - 1
 *   - write_pos >= read_pos (monotonic modulo 2^64)
 *   - used == write_pos - read_pos <= capacity
 *   - free == capacity - used
 */

#include <stddef.h>
#include <stdint.h>
#include "dc_status.h"
#include "dc_slice.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    unsigned char* data; /**< Ring storage (capacity bytes) */
    size_t capacity;     /**< Power-of-two capacity */
    size_t mask;         /**< capacity - 1 */
    uint64_t read_pos;   /**< Monotonic read cursor */
    uint64_t write_pos;  /**< Monotonic write cursor */
} dc_ring_t;

dc_status_t dc_ring_init(dc_ring_t* ring, size_t min_capacity);
void dc_ring_free(dc_ring_t* ring);
void dc_ring_clear(dc_ring_t* ring);

size_t dc_ring_capacity(const dc_ring_t* ring);
size_t dc_ring_used(const dc_ring_t* ring);
size_t dc_ring_free_space(const dc_ring_t* ring);

dc_status_t dc_ring_push(dc_ring_t* ring, const void* src, size_t len);
dc_status_t dc_ring_pop(dc_ring_t* ring, void* dst, size_t len);
dc_status_t dc_ring_peek(const dc_ring_t* ring, void* dst, size_t len);
dc_status_t dc_ring_consume(dc_ring_t* ring, size_t len);

/**
 * @brief Obtain the contiguous readable span at the read cursor (zero-copy).
 */
dc_slice_t dc_ring_read_span(const dc_ring_t* ring);

/**
 * @brief Obtain the contiguous writable span at the write cursor (zero-copy).
 */
dc_status_t dc_ring_write_span(dc_ring_t* ring, unsigned char** out_ptr, size_t* out_len);

/**
 * @brief Advance the write cursor after writing directly into dc_ring_write_span().
 */
dc_status_t dc_ring_commit(dc_ring_t* ring, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* DC_RING_H */
