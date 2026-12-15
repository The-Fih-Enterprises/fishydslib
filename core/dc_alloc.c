/**
 * @file dc_alloc.c
 * @brief Streamlined memory allocation hooks (libc + custom override).
 */

#include "dc_alloc.h"
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdalign.h>

typedef enum {
    DC_ALLOC_BACKEND_CUSTOM = 0,
    DC_ALLOC_BACKEND_LIBC
} dc_alloc_backend_t;

static dc_alloc_hooks_t g_hooks = {
    .alloc = malloc,
    .realloc = realloc,
    .free = free
};

static dc_alloc_backend_t g_backend = DC_ALLOC_BACKEND_LIBC;

static inline int dc_is_standard_libc(void) {
    return (g_hooks.alloc == malloc && g_hooks.realloc == realloc && g_hooks.free == free);
}

static void dc_alloc_update_backend(void) {
    g_backend = dc_is_standard_libc() ? DC_ALLOC_BACKEND_LIBC : DC_ALLOC_BACKEND_CUSTOM;
}

#if defined(__GNUC__) || defined(__clang__)
#  define DC_LIKELY(x)   __builtin_expect((long)!!(x), 1L)
#  define DC_UNLIKELY(x) __builtin_expect((long)!!(x), 0L)
#else
#  define DC_LIKELY(x)   (x)
#  define DC_UNLIKELY(x) (x)
#endif

static inline int dc_mul_overflow(size_t a, size_t b, size_t* res) {
#if defined(__GNUC__) && __GNUC__ >= 5
    return __builtin_mul_overflow(a, b, res);
#elif defined(__has_builtin)
#  if __has_builtin(__builtin_mul_overflow)
    return __builtin_mul_overflow(a, b, res);
#  endif
#endif
    if (b != 0 && a > SIZE_MAX / b) {
        return 1;
    }
    *res = a * b;
    return 0;
}

dc_status_t dc_alloc_set_hooks(const dc_alloc_hooks_t* hooks) {
    if (DC_UNLIKELY(!hooks || !hooks->alloc || !hooks->realloc || !hooks->free)) {
        return DC_ERROR_INVALID_PARAM;
    }
    g_hooks = *hooks;
    dc_alloc_update_backend();
    return DC_OK;
}

dc_status_t dc_alloc_get_hooks(dc_alloc_hooks_t* hooks) {
    if (DC_UNLIKELY(!hooks)) {
        return DC_ERROR_NULL_POINTER;
    }
    *hooks = g_hooks;
    return DC_OK;
}

void dc_alloc_reset_hooks(void) {
    g_hooks.alloc = malloc;
    g_hooks.realloc = realloc;
    g_hooks.free = free;
    g_backend = DC_ALLOC_BACKEND_LIBC;
}

void* dc_alloc(size_t size) {
    if (DC_UNLIKELY(size == 0)) {
        return NULL;
    }
    return g_hooks.alloc(size);
}

void* dc_calloc(size_t count, size_t size) {
    if (DC_UNLIKELY(count == 0 || size == 0)) {
        return NULL;
    }

    size_t total_size;
    if (DC_UNLIKELY(dc_mul_overflow(count, size, &total_size))) {
        return NULL;
    }
    if (DC_LIKELY(g_backend == DC_ALLOC_BACKEND_LIBC)) {
        return calloc(count, size);
    }
    void* ptr = g_hooks.alloc(total_size);
    if (DC_LIKELY(ptr)) {
        memset(ptr, 0, total_size);
    }
    return ptr;
}

void* dc_realloc(void* ptr, size_t size) {
    if (DC_UNLIKELY(size == 0)) {
        if (DC_LIKELY(ptr)) {
            g_hooks.free(ptr);
        }
        return NULL;
    }
    if (DC_UNLIKELY(!ptr)) {
        return g_hooks.alloc(size);
    }
    return g_hooks.realloc(ptr, size);
}

void dc_free(void* ptr) {
    if (DC_LIKELY(ptr)) {
        g_hooks.free(ptr);
    }
}

char* dc_strdup(const char* str) {
    if (DC_UNLIKELY(!str)) {
        return NULL;
    }
    size_t len = strlen(str);
    char* dup = dc_alloc(len + 1u);
    if (DC_LIKELY(dup)) {
        memcpy(dup, str, len + 1u);
    }
    return dup;
}

char* dc_strndup(const char* str, size_t max_len) {
    if (DC_UNLIKELY(!str)) {
        return NULL;
    }
    size_t len = 0;
    while (DC_LIKELY(len < max_len && str[len] != '\0')) {
        len++;
    }
    char* dup = dc_alloc(len + 1u);
    if (DC_LIKELY(dup)) {
        memcpy(dup, str, len);
        dup[len] = '\0';
    }
    return dup;
}

void* dc_alloc_aligned(size_t size, size_t alignment) {
    if (DC_UNLIKELY(size == 0 || alignment == 0)) {
        return NULL;
    }
    if (DC_UNLIKELY((alignment & (alignment - 1u)) != 0)) {
        return NULL;
    }
    if (DC_UNLIKELY(g_backend != DC_ALLOC_BACKEND_LIBC)) {
        return NULL;
    }
#if defined(_WIN32)
    /* Windows _aligned_malloc requires _aligned_free; use dc_arena_alloc_aligned for aligned blocks. */
    (void)size;
    return NULL;
#elif defined(_ISOC11_SOURCE) || (defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L)
    if (size % alignment != 0) {
        return NULL;
    }
    return aligned_alloc(alignment, size);
#elif defined(_POSIX_C_SOURCE) && _POSIX_C_SOURCE >= 200112L
    void* ptr = NULL;
    if (alignment < sizeof(void*) || (alignment % sizeof(void*)) != 0) {
        return NULL;
    }
    if (posix_memalign(&ptr, alignment, size) != 0) {
        return NULL;
    }
    return ptr;
#else
    (void)size;
    return NULL;
#endif
}
