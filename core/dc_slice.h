#ifndef DC_SLICE_H
#define DC_SLICE_H

/**
 * @file dc_slice.h
 * @brief Zero-copy immutable byte/string slices and fast hashing helpers.
 */

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Immutable non-owning byte/string view.
 *
 * Designed for zero-copy HTTP header lookups, JSON field slices, ring buffer
 * spans, and Lean 4 FFI ByteArray/String interop.
 */
typedef struct {
    const char* data; /**< Pointer to bytes (may be NULL when len == 0) */
    size_t len;       /**< Byte length (need not be NUL-terminated) */
} dc_slice_t;

#define DC_SLICE_EMPTY ((dc_slice_t){ NULL, 0 })
#define DC_SLICE_LIT(s) ((dc_slice_t){ (s), sizeof(s) - 1u })

static inline dc_slice_t dc_slice_from_buf(const char* data, size_t len) {
    dc_slice_t s;
    s.data = data;
    s.len = len;
    return s;
}

static inline dc_slice_t dc_slice_from_cstr(const char* cstr) {
    dc_slice_t s;
    if (!cstr) {
        s.data = NULL;
        s.len = 0;
        return s;
    }
    s.data = cstr;
    s.len = strlen(cstr);
    return s;
}

static inline int dc_slice_eq(dc_slice_t a, dc_slice_t b) {
    if (a.len != b.len) return 0;
    if (a.len == 0) return 1;
    if (!a.data || !b.data) return 0;
    return memcmp(a.data, b.data, a.len) == 0;
}

static inline unsigned char dc_slice_ascii_lower(unsigned char c) {
    return (c >= (unsigned char)'A' && c <= (unsigned char)'Z')
               ? (unsigned char)(c | 0x20u)
               : c;
}

static inline int dc_slice_eq_ascii_ci(dc_slice_t a, dc_slice_t b) {
    if (a.len != b.len) return 0;
    if (a.len == 0) return 1;
    if (!a.data || !b.data) return 0;
    for (size_t i = 0; i < a.len; i++) {
        if (dc_slice_ascii_lower((unsigned char)a.data[i]) !=
            dc_slice_ascii_lower((unsigned char)b.data[i])) {
            return 0;
        }
    }
    return 1;
}

static inline uint64_t dc_slice_hash_fnv1a(dc_slice_t s) {
    uint64_t h = 14695981039346656037ULL;
    if (!s.data) return h;
    for (size_t i = 0; i < s.len; i++) {
        h ^= (uint64_t)(unsigned char)s.data[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static inline uint64_t dc_slice_hash_ascii_ci(dc_slice_t s) {
    uint64_t h = 14695981039346656037ULL;
    if (!s.data) return h;
    for (size_t i = 0; i < s.len; i++) {
        h ^= (uint64_t)dc_slice_ascii_lower((unsigned char)s.data[i]);
        h *= 1099511628211ULL;
    }
    return h;
}

#ifdef __cplusplus
}
#endif

#endif /* DC_SLICE_H */
