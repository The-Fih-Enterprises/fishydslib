/**
 * @file dc_string.c
 * @brief Safe string implementation
 */

#include "dc_string.h"
#include "dc_alloc.h"
#include <string.h>
#include <stdio.h>
#include <limits.h>
#include <stdint.h>
#include <stdarg.h>

#if defined(_WIN32)
    #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
    #endif
    #include <windows.h>
#elif defined(__GLIBC__) && defined(_GNU_SOURCE)
    #define DC_USE_EXPLICIT_BZERO 1
    #include <strings.h>
#endif

static void dc_secure_zero(void* ptr, size_t len) {
    if (!ptr || len == 0) return;

#if defined(_WIN32)
    SecureZeroMemory(ptr, len);
#elif defined(DC_USE_EXPLICIT_BZERO)
    explicit_bzero(ptr, len);
#else
    volatile unsigned char* p = (volatile unsigned char*)ptr;
    for (size_t i = 0; i < len; i++) {
        p[i] = 0;
    }
#endif
}

#if defined(__JEMALLOC__)
__attribute__((weak))
const char *malloc_conf =
    "background_thread:true,"
    "dirty_decay_ms:500,"
    "muzzy_decay_ms:500";
#endif

static dc_status_t dc_string_ensure_capacity(dc_string_t* str, size_t min_capacity) {
    if (!str) return DC_ERROR_NULL_POINTER;
    if (min_capacity == 0) return DC_OK;

    if (str->capacity >= min_capacity) {
        return DC_OK;
    }
    size_t new_cap = str->capacity > 0 ? str->capacity : 16;

    while (new_cap < min_capacity) {
        if (new_cap > SIZE_MAX / 2) {
            new_cap = min_capacity;
            break;
        }
        new_cap *= 2;
    }
    if (new_cap < min_capacity) {
        return DC_ERROR_INVALID_PARAM;
    }

    char* new_data = dc_realloc(str->data, new_cap);
    if (!new_data && new_cap > 0) {
        return DC_ERROR_OUT_OF_MEMORY;
    }

    str->data = new_data;
    str->capacity = new_cap;

    if (str->length == 0 && str->data) {
        str->data[0] = '\0';
    }
    return DC_OK;
}

static int dc_string_buffer_offset(const dc_string_t* str, const char* data,
                                   size_t* offset) {
    if (!str || !str->data || !data || str->capacity == 0) return 0;

    uintptr_t base = (uintptr_t)(const void*)str->data;
    uintptr_t address = (uintptr_t)(const void*)data;
    if (address < base || address - base >= str->capacity) return 0;

    if (offset) *offset = (size_t)(address - base);
    return 1;
}

static dc_status_t dc_string_format_alloc(const char* format, va_list args,
                                          char** buffer, size_t* length)
    DC_PRINTF_LIKE(1, 0);

static dc_status_t dc_string_format_alloc(const char* format, va_list args,
                                          char** buffer, size_t* length) {
    if (!format || !buffer || !length) return DC_ERROR_NULL_POINTER;
    *buffer = NULL;
    *length = 0;

    va_list args_copy;
    va_copy(args_copy, args);
    int required = vsnprintf(NULL, (size_t)0, format, args_copy);
    va_end(args_copy);
    if (required < 0) return DC_ERROR_INVALID_FORMAT;

    size_t needed = (size_t)required;
    if (needed == SIZE_MAX) return DC_ERROR_INVALID_PARAM;

    char* formatted = dc_alloc(needed + 1);
    if (!formatted) return DC_ERROR_OUT_OF_MEMORY;

    va_copy(args_copy, args);
    int written = vsnprintf(formatted, needed + 1, format, args_copy);
    va_end(args_copy);
    if (written < 0 || (size_t)written != needed) {
        dc_free(formatted);
        return DC_ERROR_INVALID_FORMAT;
    }

    *buffer = formatted;
    *length = needed;
    return DC_OK;
}

dc_status_t dc_string_init(dc_string_t* str) {
    if (!str) return DC_ERROR_NULL_POINTER;

    str->data = NULL;
    str->length = 0;
    str->capacity = 0;
    return DC_OK;
}

dc_status_t dc_string_init_with_capacity(dc_string_t* str, size_t capacity) {
    if (!str) return DC_ERROR_NULL_POINTER;
    str->data = dc_alloc(capacity);
    if (!str->data && capacity > 0) return DC_ERROR_OUT_OF_MEMORY;

    str->length = 0;
    str->capacity = capacity;
    if (capacity > 0) str->data[0] = '\0';
    return DC_OK;
}

dc_status_t dc_string_init_from_cstr(dc_string_t* str, const char* cstr) {
    if (!str) return DC_ERROR_NULL_POINTER;
    if (!cstr) return dc_string_init(str);

    size_t len = strlen(cstr);
    /* Check for overflow: len + 1 */
    if (len > SIZE_MAX - 1) return DC_ERROR_INVALID_PARAM;

    dc_status_t status = dc_string_init_with_capacity(str, len + 1);
    if (status != DC_OK) return status;

    /* memcpy includes the null terminator */
    memcpy(str->data, cstr, len + 1);
    str->length = len;
    return DC_OK;
}

dc_status_t dc_string_init_from_buffer(dc_string_t* str, const char* data, size_t length) {
    if (!str) return DC_ERROR_NULL_POINTER;
    if (!data && length > 0) return DC_ERROR_NULL_POINTER;
    /* Check for overflow: length + 1 */
    if (length > SIZE_MAX - 1) return DC_ERROR_INVALID_PARAM;

    dc_status_t status = dc_string_init_with_capacity(str, length + 1);
    if (status != DC_OK) return status;

    if (length > 0) {
        memcpy(str->data, data, length);
    }
    str->data[length] = '\0';
    str->length = length;
    return DC_OK;
}

void dc_string_free(dc_string_t* str) {
    if (str) {
        /* zeroes the memory before freeing if it contains sensitive data */
        if (str->data && str->capacity > 0) {
            dc_secure_zero(str->data, str->capacity);
        }
        dc_free(str->data);
        str->data = NULL;
        str->length = 0;
        str->capacity = 0;
    }
}

dc_status_t dc_string_clear(dc_string_t* str) {
    if (!str) return DC_ERROR_NULL_POINTER;

    str->length = 0;
    if (str->data && str->capacity > 0) {
        str->data[0] = '\0';
    }
    return DC_OK;
}

dc_status_t dc_string_append_cstr(dc_string_t* str, const char* cstr) {
    if (!str || !cstr) return DC_ERROR_NULL_POINTER;
    return dc_string_append_buffer(str, cstr, strlen(cstr));
}

const char* dc_string_cstr(const dc_string_t* str) {
    return (str && str->data) ? str->data : "";
}

size_t dc_string_length(const dc_string_t* str) {
    return str ? str->length : 0;
}

dc_status_t dc_string_reserve(dc_string_t* str, size_t capacity) {
    if (!str) return DC_ERROR_NULL_POINTER;
    if (capacity == 0) return DC_OK;
    return dc_string_ensure_capacity(str, capacity);
}

dc_status_t dc_string_shrink_to_fit(dc_string_t* str) {
    if (!str) return DC_ERROR_NULL_POINTER;
    if (str->length == 0) {
        dc_free(str->data);
        str->data = NULL;
        str->capacity = 0;
        return DC_OK;
    }

    size_t new_cap = str->length + 1;
    if (new_cap == str->capacity) return DC_OK;

    char* new_data = dc_realloc(str->data, new_cap);
    if (!new_data) return DC_ERROR_OUT_OF_MEMORY;

    str->data = new_data;
    str->capacity = new_cap;
    return DC_OK;
}

dc_status_t dc_string_append_buffer(dc_string_t* str, const char* data, size_t length) {
    if (!str || (!data && length > 0)) return DC_ERROR_NULL_POINTER;
    if (length == 0) return DC_OK;

    /* Detect invariant violation */
    if ((str->capacity == 0 && str->length > 0) ||
        (str->capacity > 0 && str->length >= str->capacity)) {
        return DC_ERROR_INVALID_PARAM;
    }

    /* Check for overflow: str->length + length + 1 */
    if (length > SIZE_MAX - str->length - 1) {
        return DC_ERROR_INVALID_PARAM;
    }

    size_t new_len = str->length + length;
    const char* src = data;
    int overlap = 0;
    size_t offset = 0;

    /* Detect if source buffer overlaps with destination buffer */
    if (dc_string_buffer_offset(str, data, &offset)) {
        if (length > str->capacity - offset) return DC_ERROR_INVALID_PARAM;
        overlap = 1;
    }

    /* Ensure capacity before copying (may reallocate and move str->data) */
    dc_status_t status = dc_string_ensure_capacity(str, new_len + 1);
    if (status != DC_OK) return status;

    /* If overlap occurred, recalculate source pointer based on new buffer address */
    if (overlap) {
        src = str->data + offset;
        memmove(str->data + str->length, src, length);
    } else {
        memcpy(str->data + str->length, data, length);
    }

    str->data[new_len] = '\0';
    str->length = new_len;
    return DC_OK;
}

dc_status_t dc_string_append_char(dc_string_t* str, int c) {
    char ch = (char)c;
    return dc_string_append_buffer(str, &ch, (size_t)1);
}

dc_status_t dc_string_append_string(dc_string_t* str, const dc_string_t* other) {
    if (!other) return DC_ERROR_NULL_POINTER;
    return dc_string_append_buffer(str, other->data, other->length);
}

dc_status_t dc_string_append_printf(dc_string_t* str, const char* format, ...) {
    if (!str || !format) return DC_ERROR_NULL_POINTER;
    va_list args;
    va_start(args, format);
    dc_status_t status = dc_string_append_vprintf(str, format, args);
    va_end(args);
    return status;
}

dc_status_t dc_string_append_vprintf(dc_string_t* str, const char* format, va_list args) {
    if (!str || !format) return DC_ERROR_NULL_POINTER;
    if ((str->capacity == 0 && str->length > 0) ||
        (str->capacity > 0 && str->length >= str->capacity)) {
        return DC_ERROR_INVALID_PARAM;
    }

    char* formatted = NULL;
    size_t length = 0;
    dc_status_t status = dc_string_format_alloc(format, args, &formatted, &length);
    if (status != DC_OK) return status;

    status = dc_string_append_buffer(str, formatted, length);
    dc_free(formatted);
    return status;
}

dc_status_t dc_string_set_cstr(dc_string_t* str, const char* cstr) {
    if (!str) return DC_ERROR_NULL_POINTER;
    return dc_string_set_buffer(str, cstr, cstr ? strlen(cstr) : 0);
}

dc_status_t dc_string_set_buffer(dc_string_t* str, const char* data, size_t length) {
    if (!str || (!data && length > 0)) return DC_ERROR_NULL_POINTER;
    if ((str->capacity == 0 && str->length > 0) ||
        (str->capacity > 0 && str->length >= str->capacity)) {
        return DC_ERROR_INVALID_PARAM;
    }
    if (length == 0) {
        str->length = 0;
        if (str->data) str->data[0] = '\0';
        return DC_OK;
    }
    if (length == SIZE_MAX) return DC_ERROR_INVALID_PARAM;

    size_t offset = 0;
    int overlap = dc_string_buffer_offset(str, data, &offset);
    if (overlap && length > str->capacity - offset) {
        return DC_ERROR_INVALID_PARAM;
    }

    dc_status_t status = dc_string_ensure_capacity(str, length + 1);
    if (status != DC_OK) return status;

    if (length > 0) {
        const char* source = overlap ? str->data + offset : data;
        if (overlap) {
            memmove(str->data, source, length);
        } else {
            memcpy(str->data, source, length);
        }
    }
    if (str->data) str->data[length] = '\0';
    str->length = length;
    return DC_OK;
}

dc_status_t dc_string_printf(dc_string_t* str, const char* format, ...) {
    if (!str || !format) return DC_ERROR_NULL_POINTER;
    va_list args;
    va_start(args, format);
    dc_status_t status = dc_string_vprintf(str, format, args);
    va_end(args);
    return status;
}

dc_status_t dc_string_vprintf(dc_string_t* str, const char* format, va_list args) {
    if (!str || !format) return DC_ERROR_NULL_POINTER;
    char* formatted = NULL;
    size_t length = 0;
    dc_status_t status = dc_string_format_alloc(format, args, &formatted, &length);
    if (status != DC_OK) return status;

    status = dc_string_set_buffer(str, formatted, length);
    dc_free(formatted);
    return status;
}

size_t dc_string_capacity(const dc_string_t* str) {
    return str ? str->capacity : 0;
}

int dc_string_is_empty(const dc_string_t* str) {
    return !str || str->length == 0;
}

int dc_string_compare_cstr(const dc_string_t* str, const char* cstr) {
    const char* a = (str && str->data) ? str->data : "";
    const char* b = cstr ? cstr : "";
    return strcmp(a, b);
}

int dc_string_compare(const dc_string_t* str1, const dc_string_t* str2) {
    const char* a = (str1 && str1->data) ? str1->data : "";
    const char* b = (str2 && str2->data) ? str2->data : "";
    return strcmp(a, b);
}
