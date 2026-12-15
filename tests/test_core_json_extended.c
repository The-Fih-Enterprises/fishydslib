/**
 * @file test_core_json_extended.c
 * @brief Extended contract, boundary, lifecycle, and round-trip tests for core/ and json/.
 *
 * This is intentionally a standalone test binary so it can be compiled while the
 * repository's test manifest is being expanded. It complements (rather than
 * duplicates) the smaller happy-path tests in test_core and test_json.
 */

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "test_utils.h"

#include "core/dc_alloc.h"
#include "core/dc_allowed_mentions.h"
#include "core/dc_attachments.h"
#include "core/dc_cdn.h"
#include "core/dc_data_uri.h"
#include "core/dc_env.h"
#include "core/dc_format.h"
#include "core/dc_log.h"
#include "core/dc_optional.h"
#include "core/dc_platform.h"
#include "core/dc_snowflake.h"
#include "core/dc_status.h"
#include "core/dc_string.h"
#include "core/dc_time.h"
#include "core/dc_vec.h"
#include "json/dc_json.h"
#include "json/dc_json_model.h"
#include "model/dc_attachment.h"
#include "model/dc_channel.h"
#include "model/dc_component.h"
#include "model/dc_embed.h"
#include "model/dc_guild.h"
#include "model/dc_guild_member.h"
#include "model/dc_message.h"
#include "model/dc_presence.h"
#include "model/dc_role.h"
#include "model/dc_user.h"
#include "model/dc_voice_state.h"

#include <inttypes.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <yyjson.h>

static size_t ext_alloc_calls;
static size_t ext_realloc_calls;
static size_t ext_free_calls;
static int ext_fail_allocations;

static void* ext_alloc(size_t size) {
    ext_alloc_calls++;
    return ext_fail_allocations ? NULL : malloc(size);
}

static void* ext_realloc(void* ptr, size_t size) {
    ext_realloc_calls++;
    (void)ext_realloc_calls;
    return ext_fail_allocations ? NULL : realloc(ptr, size);
}

static void ext_free(void* ptr) {
    ext_free_calls++;
    free(ptr);
}

static int ext_int_compare(const void* lhs, const void* rhs) {
    const int a = *(const int*)lhs;
    const int b = *(const int*)rhs;
    return (a > b) - (a < b);
}

static dc_status_t ext_string_vprintf(dc_string_t* str, const char* format, ...)
    DC_PRINTF_LIKE(2, 3);
static dc_status_t ext_string_vprintf(dc_string_t* str, const char* format, ...) {
    va_list args;
    va_start(args, format);
    dc_status_t status = dc_string_vprintf(str, format, args);
    va_end(args);
    return status;
}

static dc_status_t ext_string_append_vprintf(dc_string_t* str, const char* format, ...)
    DC_PRINTF_LIKE(2, 3);
static dc_status_t ext_string_append_vprintf(dc_string_t* str, const char* format, ...) {
    va_list args;
    va_start(args, format);
    dc_status_t status = dc_string_append_vprintf(str, format, args);
    va_end(args);
    return status;
}

/* GCC's -Wtraditional-conversion diagnoses the mandatory default promotions of
 * uint8_t/uint16_t parameters at every direct call. Keep that compiler-specific
 * noise isolated to one typed adapter so the actual tests remain warning-clean. */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wtraditional-conversion"
#endif
static dc_status_t ext_snowflake_generate(unsigned worker_id, unsigned process_id,
                                          unsigned increment, dc_snowflake_t* out) {
    return dc_snowflake_generate((uint8_t)worker_id, (uint8_t)process_id,
                                 (uint16_t)increment, out);
}
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif

static void test_status_log_optional_extended(void) {
    for (int value = (int)DC_OK; value <= (int)DC_ERROR_TRY_AGAIN; value++) {
        const char* text = dc_status_string((dc_status_t)value);
        TEST_ASSERT_NOT_NULL(text, "every declared status has text");
        TEST_ASSERT(strcmp(text, "Invalid status code") != 0,
                    "declared status is not reported invalid");
    }
    TEST_ASSERT_STR_EQ("Invalid status code", dc_status_string((dc_status_t)-1),
                       "negative status is invalid");
    TEST_ASSERT_STR_EQ("Invalid status code", dc_status_string((dc_status_t)INT_MAX),
                       "large status is invalid");

    TEST_ASSERT_EQ(DC_ERROR_HTTP, dc_status_from_http(0L), "zero HTTP status is generic HTTP error");
    TEST_ASSERT_EQ(DC_ERROR_HTTP, dc_status_from_http(199L), "1xx status is generic HTTP error");
    TEST_ASSERT_EQ(DC_OK, dc_status_from_http(200L), "HTTP 200 succeeds");
    TEST_ASSERT_EQ(DC_OK, dc_status_from_http(204L), "HTTP 204 succeeds");
    TEST_ASSERT_EQ(DC_ERROR_HTTP, dc_status_from_http(299L), "unlisted 2xx is generic HTTP error");
    TEST_ASSERT_EQ(DC_ERROR_SERVER, dc_status_from_http(500L), "HTTP 500 is server error");
    TEST_ASSERT_EQ(DC_ERROR_SERVER, dc_status_from_http(599L), "HTTP 599 is server error");
    TEST_ASSERT_EQ(DC_ERROR_HTTP, dc_status_from_http(600L), "HTTP 600 is generic HTTP error");

    TEST_ASSERT_EQ(1, dc_status_is_recoverable(DC_ERROR_NETWORK), "network is recoverable");
    TEST_ASSERT_EQ(1, dc_status_is_recoverable(DC_ERROR_TRY_AGAIN), "try-again is recoverable");
    TEST_ASSERT_EQ(0, dc_status_is_recoverable(DC_OK), "success is not a recoverable error");
    TEST_ASSERT_EQ(0, dc_status_is_recoverable(DC_ERROR_BAD_REQUEST), "bad request is not recoverable");

    TEST_ASSERT_STR_EQ("Unknown channel", dc_status_string_json(10003L), "known JSON code text");
    TEST_ASSERT_STR_EQ("Unknown Discord JSON error", dc_status_string_json(LONG_MAX),
                       "unknown JSON code text");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND, dc_status_from_json(19999L), "unknown-object JSON range");
    TEST_ASSERT_EQ(DC_ERROR_FORBIDDEN, dc_status_from_json(29999L), "restriction JSON range");
    TEST_ASSERT_EQ(DC_ERROR_CONFLICT, dc_status_from_json(39999L), "conflict JSON range");
    TEST_ASSERT_EQ(DC_ERROR_BAD_REQUEST, dc_status_from_json(59999L), "bad-request JSON range");
    TEST_ASSERT_EQ(DC_ERROR_JSON, dc_status_from_json(60000L), "out-of-range JSON code");

    TEST_ASSERT_STR_EQ("ERROR", dc_log_level_string(DC_LOG_ERROR), "error log level text");
    TEST_ASSERT_STR_EQ("WARN", dc_log_level_string(DC_LOG_WARN), "warn log level text");
    TEST_ASSERT_STR_EQ("INFO", dc_log_level_string(DC_LOG_INFO), "info log level text");
    TEST_ASSERT_STR_EQ("DEBUG", dc_log_level_string(DC_LOG_DEBUG), "debug log level text");
    TEST_ASSERT_STR_EQ("TRACE", dc_log_level_string(DC_LOG_TRACE), "trace log level text");
    TEST_ASSERT_STR_EQ("UNKNOWN", dc_log_level_string((dc_log_level_t)-1), "invalid log level text");
    dc_log_default_callback(DC_LOG_INFO, "extended logger smoke", NULL);
    TEST_ASSERT(1, "default logger accepts ordinary message and null context");
    dc_log_default_callback((dc_log_level_t)-1, NULL, (void*)&ext_alloc_calls);
    TEST_ASSERT(1, "default logger accepts invalid level, null message, and opaque context");

    DC_OPTIONAL(int) optional = {0};
    DC_OPTIONAL_SET(optional, 42);
    TEST_ASSERT_EQ(1, optional.is_set, "optional set marks present");
    TEST_ASSERT_EQ(42, optional.value, "optional set stores value");
    DC_OPTIONAL_CLEAR(optional);
    TEST_ASSERT_EQ(0, optional.is_set, "optional clear marks absent");

    DC_NULLABLE(int) nullable = {0};
    DC_NULLABLE_SET(nullable, 17);
    TEST_ASSERT_EQ(0, nullable.is_null, "nullable set marks non-null");
    TEST_ASSERT_EQ(17, nullable.value, "nullable set stores value");
    DC_NULLABLE_SET_NULL(nullable);
    TEST_ASSERT_EQ(1, nullable.is_null, "nullable set-null marks null");
}

static void test_alloc_extended(void) {
    dc_alloc_hooks_t original;
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_alloc_get_hooks(NULL), "get hooks rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_alloc_get_hooks(&original), "get active allocation hooks");

    dc_alloc_hooks_t bad = {0};
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_alloc_set_hooks(NULL), "set hooks rejects null");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_alloc_set_hooks(&bad), "set hooks rejects empty triple");
    bad.alloc = ext_alloc;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_alloc_set_hooks(&bad), "set hooks requires realloc and free");
    bad.realloc = ext_realloc;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_alloc_set_hooks(&bad), "set hooks requires free");

    TEST_ASSERT_NULL(dc_alloc((size_t)0), "zero-byte allocation is deterministic null");
    TEST_ASSERT_NULL(dc_calloc((size_t)0, (size_t)1), "zero-count calloc is null");
    TEST_ASSERT_NULL(dc_calloc((size_t)1, (size_t)0), "zero-size calloc is null");
    TEST_ASSERT_NULL(dc_calloc(SIZE_MAX, (size_t)2), "calloc multiplication overflow is rejected");
    TEST_ASSERT_NULL(dc_strdup(NULL), "strdup rejects null source");
    TEST_ASSERT_NULL(dc_strndup(NULL, (size_t)4), "strndup rejects null source");

    unsigned char* zeros = (unsigned char*)dc_calloc((size_t)31, sizeof(unsigned char));
    TEST_ASSERT_NOT_NULL(zeros, "calloc allocates ordinary array");
    if (zeros) {
        int all_zero = 1;
        for (size_t i = 0; i < (size_t)31; i++) all_zero &= zeros[i] == 0u;
        TEST_ASSERT(all_zero, "calloc zero-initializes every byte");
    }
    dc_free(zeros);

    char* empty = dc_strndup("abcdef", (size_t)0);
    TEST_ASSERT_NOT_NULL(empty, "strndup with zero limit returns owned empty string");
    if (empty) TEST_ASSERT_STR_EQ("", empty, "strndup zero-limit content");
    dc_free(empty);

    char* short_copy = dc_strndup("abc", (size_t)99);
    TEST_ASSERT_NOT_NULL(short_copy, "strndup limit larger than source succeeds");
    if (short_copy) TEST_ASSERT_STR_EQ("abc", short_copy, "strndup does not pad content");
    dc_free(short_copy);

    char* realloc_data = (char*)dc_realloc(NULL, (size_t)8);
    TEST_ASSERT_NOT_NULL(realloc_data, "realloc null behaves as allocation");
    if (realloc_data) memcpy(realloc_data, "1234567", (size_t)8);
    realloc_data = (char*)dc_realloc(realloc_data, (size_t)32);
    TEST_ASSERT_NOT_NULL(realloc_data, "realloc grows allocation");
    if (realloc_data) TEST_ASSERT_STR_EQ("1234567", realloc_data, "realloc preserves prefix");
    TEST_ASSERT_NULL(dc_realloc(realloc_data, (size_t)0), "realloc zero frees and returns null");
    dc_free(NULL);
    TEST_ASSERT(1, "free null is safe");

    TEST_ASSERT_NULL(dc_alloc_aligned((size_t)0, (size_t)16), "aligned alloc rejects zero size");
    TEST_ASSERT_NULL(dc_alloc_aligned((size_t)64, (size_t)0), "aligned alloc rejects zero alignment");
    TEST_ASSERT_NULL(dc_alloc_aligned((size_t)64, (size_t)3), "aligned alloc rejects non-power-of-two");
    void* aligned = dc_alloc_aligned((size_t)64, (size_t)16);
    if (aligned) {
        TEST_ASSERT_EQ((uintptr_t)0, (uintptr_t)aligned % (uintptr_t)16,
                       "aligned allocation satisfies requested boundary");
        dc_free(aligned);
    } else {
        TEST_ASSERT(1, "aligned allocation may be unavailable on this platform");
    }

    dc_alloc_hooks_t hooks = { ext_alloc, ext_realloc, ext_free };
    ext_alloc_calls = 0;
    ext_realloc_calls = 0;
    ext_free_calls = 0;
    ext_fail_allocations = 0;
    TEST_ASSERT_EQ(DC_OK, dc_alloc_set_hooks(&hooks), "install complete custom allocator");
    void* custom = dc_calloc((size_t)4, sizeof(uint32_t));
    TEST_ASSERT_NOT_NULL(custom, "custom calloc allocates through alloc hook");
    TEST_ASSERT_EQ((size_t)1, ext_alloc_calls, "custom calloc invokes alloc once");
    TEST_ASSERT_NULL(dc_alloc_aligned((size_t)64, (size_t)16),
                     "aligned allocation is disabled for custom hooks");
    dc_free(custom);
    TEST_ASSERT_EQ((size_t)1, ext_free_calls, "custom free invokes hook once");

    ext_fail_allocations = 1;
    TEST_ASSERT_NULL(dc_alloc((size_t)1), "allocation failure propagates null");
    TEST_ASSERT_NULL(dc_calloc((size_t)1, (size_t)1), "custom calloc failure propagates null");
    TEST_ASSERT_NULL(dc_strdup("x"), "strdup allocation failure propagates null");
    ext_fail_allocations = 0;
    TEST_ASSERT_EQ(DC_OK, dc_alloc_set_hooks(&original), "restore original allocation hooks");
    dc_alloc_reset_hooks();
}

static void test_string_extended(void) {
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_string_init(NULL), "string init rejects null");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_string_init_with_capacity(NULL, (size_t)1),
                   "string capacity init rejects null");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_string_init_from_cstr(NULL, "x"),
                   "string cstr init rejects null destination");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_string_init_from_buffer(NULL, "x", (size_t)1),
                   "string buffer init rejects null destination");

    dc_string_t str;
    TEST_ASSERT_EQ(DC_OK, dc_string_init_from_cstr(&str, NULL), "null cstr initializes empty string");
    TEST_ASSERT_EQ((size_t)0, dc_string_length(&str), "null-cstr initialized length");
    TEST_ASSERT_STR_EQ("", dc_string_cstr(&str), "null-cstr initialized content");
    dc_string_free(&str);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_string_init_from_buffer(&str, NULL, (size_t)1),
                   "buffer init rejects null nonempty source");
    const char binary[] = { 'a', '\0', 'b' };
    TEST_ASSERT_EQ(DC_OK, dc_string_init_from_buffer(&str, binary, sizeof(binary)),
                   "buffer init accepts embedded null bytes");
    TEST_ASSERT_EQ(sizeof(binary), dc_string_length(&str), "binary string tracks explicit length");
    TEST_ASSERT(memcmp(str.data, binary, sizeof(binary)) == 0, "binary string preserves bytes");
    TEST_ASSERT_EQ('\0', str.data[sizeof(binary)], "binary string appends terminator");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_string_clear(NULL), "string clear rejects null");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_string_reserve(NULL, (size_t)4),
                   "string reserve rejects null");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_string_shrink_to_fit(NULL),
                   "string shrink rejects null");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_string_append_cstr(NULL, "x"),
                   "append cstr rejects null destination");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_string_append_cstr(&str, NULL),
                   "append cstr rejects null source");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_string_append_buffer(NULL, "x", (size_t)1),
                   "append buffer rejects null destination");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_string_append_buffer(&str, NULL, (size_t)1),
                   "append buffer rejects null nonempty source");
    TEST_ASSERT_EQ(DC_OK, dc_string_append_buffer(&str, NULL, (size_t)0),
                   "append buffer accepts null empty source");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_string_append_string(&str, NULL),
                   "append string rejects null source");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_string_append_printf(NULL, "%s", "x"),
                   "append printf rejects null destination");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_string_append_printf(&str, NULL),
                   "append printf rejects null format");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_string_set_cstr(NULL, "x"),
                   "set cstr rejects null destination");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_string_set_buffer(NULL, "x", (size_t)1),
                   "set buffer rejects null destination");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_string_set_buffer(&str, NULL, (size_t)1),
                   "set buffer rejects null nonempty source");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_string_printf(NULL, "%s", "x"),
                   "printf rejects null destination");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_string_printf(&str, NULL),
                   "printf rejects null format");

    TEST_ASSERT_EQ(DC_OK, dc_string_set_cstr(&str, "alpha"), "set cstr replaces binary content");
    TEST_ASSERT_EQ(DC_OK, dc_string_append_char(&str, '-'), "append char success");
    dc_string_t other;
    TEST_ASSERT_EQ(DC_OK, dc_string_init_from_cstr(&other, "beta"), "initialize append source");
    TEST_ASSERT_EQ(DC_OK, dc_string_append_string(&str, &other), "append string success");
    TEST_ASSERT_STR_EQ("alpha-beta", dc_string_cstr(&str), "append string result");
    TEST_ASSERT_EQ(DC_OK, ext_string_append_vprintf(&str, "-%d-%s", 7, "x"),
                   "append vprintf success");
    TEST_ASSERT_STR_EQ("alpha-beta-7-x", dc_string_cstr(&str), "append vprintf result");
    TEST_ASSERT_EQ(DC_OK, ext_string_append_vprintf(&str, "%s", ""),
                   "append vprintf accepts empty formatted result");
    TEST_ASSERT_EQ(DC_OK, ext_string_vprintf(&str, "%s:%u", "value", 9u),
                   "vprintf replaces content");
    TEST_ASSERT_STR_EQ("value:9", dc_string_cstr(&str), "vprintf replacement result");
    TEST_ASSERT_EQ(DC_OK, ext_string_vprintf(&str, "%s", ""),
                   "vprintf accepts empty formatted result");
    TEST_ASSERT_EQ(1, dc_string_is_empty(&str), "formatted empty result is empty");
    TEST_ASSERT_EQ(DC_OK, dc_string_set_cstr(&str, "nonempty"),
                   "restore nonempty string after empty vprintf");
    TEST_ASSERT_EQ(0, dc_string_is_empty(&str), "nonempty string reports not empty");

    TEST_ASSERT_EQ(DC_OK, dc_string_reserve(&str, (size_t)257), "reserve grows string");
    TEST_ASSERT(dc_string_capacity(&str) >= (size_t)257, "reserve meets minimum capacity");
    const size_t reserved_capacity = dc_string_capacity(&str);
    TEST_ASSERT_EQ(DC_OK, dc_string_reserve(&str, (size_t)3), "reserve below capacity is no-op");
    TEST_ASSERT_EQ(reserved_capacity, dc_string_capacity(&str), "reserve does not shrink");
    TEST_ASSERT_EQ(DC_OK, dc_string_shrink_to_fit(&str), "shrink nonempty string");
    TEST_ASSERT_EQ(dc_string_length(&str) + (size_t)1, dc_string_capacity(&str),
                   "shrink nonempty fits terminator exactly");
    TEST_ASSERT_EQ(DC_OK, dc_string_clear(&str), "clear string");
    TEST_ASSERT_EQ(DC_OK, dc_string_shrink_to_fit(&str), "shrink empty string");
    TEST_ASSERT_NULL(str.data, "shrink empty releases storage");
    TEST_ASSERT_EQ((size_t)0, str.capacity, "shrink empty clears capacity");

    TEST_ASSERT_STR_EQ("", dc_string_cstr(NULL), "null string cstr is empty sentinel");
    TEST_ASSERT_EQ((size_t)0, dc_string_length(NULL), "null string length is zero");
    TEST_ASSERT_EQ((size_t)0, dc_string_capacity(NULL), "null string capacity is zero");
    TEST_ASSERT_EQ(1, dc_string_is_empty(NULL), "null string is empty");
    TEST_ASSERT_EQ(0, dc_string_compare_cstr(NULL, NULL), "null string and null cstr compare equal");
    TEST_ASSERT(dc_string_compare_cstr(&other, "alpha") > 0, "cstr comparison orders values");
    TEST_ASSERT(dc_string_compare(NULL, &other) < 0, "string comparison treats null as empty");
    TEST_ASSERT_EQ(0, dc_string_compare(NULL, NULL), "two null strings compare equal");

    dc_string_t invalid = { NULL, (size_t)1, (size_t)0 };
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_string_append_buffer(&invalid, "x", (size_t)1),
                   "append detects broken string invariant");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_string_set_buffer(&invalid, "x", (size_t)1),
                   "set detects broken string invariant");

    dc_string_free(&other);
    dc_string_free(&str);
    dc_string_free(NULL);
    TEST_ASSERT(1, "string free is null-safe");
}

static void test_vec_extended(void) {
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_vec_init(NULL, sizeof(int)), "vec init rejects null");
    dc_vec_t vec;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_vec_init(&vec, (size_t)0),
                   "vec init rejects zero element size");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_vec_init_with_capacity(NULL, sizeof(int), (size_t)1),
                   "vec capacity init rejects null");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_vec_init_with_capacity(&vec, (size_t)0, (size_t)1),
                   "vec capacity init rejects zero element size");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_vec_init_with_capacity(&vec, sizeof(uint64_t), SIZE_MAX),
                   "vec capacity init rejects byte overflow");

    TEST_ASSERT_EQ(DC_OK, dc_vec_init_with_capacity(&vec, sizeof(int), (size_t)2),
                   "vec capacity init success");
    TEST_ASSERT_EQ((size_t)0, dc_vec_length(&vec), "new vector length zero");
    TEST_ASSERT_EQ((size_t)2, dc_vec_capacity(&vec), "new vector capacity exact");
    TEST_ASSERT_EQ(1, dc_vec_is_empty(&vec), "new vector empty");
    TEST_ASSERT_NULL(dc_vec_front(&vec), "empty vector has no front");
    TEST_ASSERT_NULL(dc_vec_back(&vec), "empty vector has no back");
    TEST_ASSERT_NULL(dc_vec_at(&vec, (size_t)0), "empty vector index rejected");

    int values[] = { 10, 20, 30, 40 };
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_vec_push(NULL, &values[0]), "vec push rejects null vec");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_vec_push(&vec, NULL), "vec push rejects null value");
    TEST_ASSERT_EQ(DC_OK, dc_vec_append(&vec, values, (size_t)4), "vec batch append success");
    TEST_ASSERT_EQ((size_t)4, dc_vec_length(&vec), "batch append length");
    TEST_ASSERT_EQ(10, *(int*)dc_vec_front(&vec), "vec front value");
    TEST_ASSERT_EQ(40, *(int*)dc_vec_back(&vec), "vec back value");

    int out = 0;
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_vec_get(NULL, (size_t)0, &out), "vec get rejects null vec");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_vec_get(&vec, (size_t)0, NULL), "vec get rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_vec_get(&vec, (size_t)4, &out), "vec get bounds check");
    TEST_ASSERT_EQ(DC_OK, dc_vec_get(&vec, (size_t)2, &out), "vec get success");
    TEST_ASSERT_EQ(30, out, "vec get value");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_vec_set(NULL, (size_t)0, &out), "vec set rejects null vec");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_vec_set(&vec, (size_t)0, NULL), "vec set rejects null value");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_vec_set(&vec, (size_t)4, &out), "vec set bounds check");

    int replacement = 99;
    TEST_ASSERT_EQ(DC_OK, dc_vec_set(&vec, (size_t)1, &replacement), "vec set success");
    TEST_ASSERT_EQ(99, *(int*)dc_vec_at(&vec, (size_t)1), "vec set writes value");
    TEST_ASSERT_NULL(dc_vec_at(NULL, (size_t)0), "vec at rejects null");
    TEST_ASSERT_NULL(dc_vec_at(&vec, SIZE_MAX), "vec at rejects huge index");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_vec_insert(NULL, (size_t)0, &replacement),
                   "ordered insert rejects null vec");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_vec_insert(&vec, (size_t)0, NULL),
                   "ordered insert rejects null value");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_vec_insert(&vec, (size_t)99, &replacement),
                   "ordered insert rejects index past end");
    int first = 5;
    TEST_ASSERT_EQ(DC_OK, dc_vec_insert(&vec, (size_t)0, &first), "ordered insert at front");
    TEST_ASSERT_EQ(5, *(int*)dc_vec_at(&vec, (size_t)0), "ordered insert front value");
    int last = 50;
    TEST_ASSERT_EQ(DC_OK, dc_vec_insert(&vec, dc_vec_length(&vec), &last),
                   "ordered insert at end");
    TEST_ASSERT_EQ(50, *(int*)dc_vec_back(&vec), "ordered insert end value");

    int unordered = 77;
    const int displaced = *(int*)dc_vec_at(&vec, (size_t)2);
    TEST_ASSERT_EQ(DC_OK, dc_vec_insert_unordered(&vec, (size_t)2, &unordered),
                   "unordered insert in middle");
    TEST_ASSERT_EQ(77, *(int*)dc_vec_at(&vec, (size_t)2), "unordered insert value");
    TEST_ASSERT_EQ(displaced, *(int*)dc_vec_back(&vec), "unordered insert moves displaced value to end");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_vec_insert_unordered(&vec, dc_vec_length(&vec) + (size_t)1, &unordered),
                   "unordered insert bounds check");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_vec_remove(NULL, (size_t)0, &out),
                   "ordered remove rejects null vec");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_vec_remove(&vec, dc_vec_length(&vec), &out),
                   "ordered remove bounds check");
    TEST_ASSERT_EQ(DC_OK, dc_vec_remove(&vec, (size_t)0, &out), "ordered remove front");
    TEST_ASSERT_EQ(5, out, "ordered remove returns removed value");
    TEST_ASSERT_EQ(DC_OK, dc_vec_swap_remove(&vec, (size_t)0, NULL),
                   "swap remove permits null removed-value output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_vec_remove_unordered(&vec, dc_vec_length(&vec), NULL),
                   "remove unordered bounds check");

    size_t found = SIZE_MAX;
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_vec_find(NULL, &unordered, NULL, &found),
                   "find rejects null vec");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_vec_find(&vec, NULL, NULL, &found),
                   "find rejects null needle");
    TEST_ASSERT_EQ(DC_OK, dc_vec_find(&vec, &unordered, ext_int_compare, &found),
                   "find with comparator succeeds");
    TEST_ASSERT(found < dc_vec_length(&vec), "find reports in-range index");
    int absent = -123;
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND, dc_vec_find(&vec, &absent, NULL, NULL),
                   "find missing value returns not found");

    const size_t capacity_before = dc_vec_capacity(&vec);
    TEST_ASSERT_EQ(DC_OK, dc_vec_reserve(&vec, capacity_before), "reserve current capacity is no-op");
    TEST_ASSERT_EQ(capacity_before, dc_vec_capacity(&vec), "reserve no-op preserves capacity");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_vec_reserve(NULL, (size_t)1), "reserve rejects null vec");
    TEST_ASSERT_EQ(DC_OK, dc_vec_resize(&vec, (size_t)12), "resize grows vector");
    TEST_ASSERT_EQ((size_t)12, dc_vec_length(&vec), "resize grow length");
    int zero = 1;
    TEST_ASSERT_EQ(DC_OK, dc_vec_get(&vec, (size_t)11, &zero), "get grown vector tail");
    TEST_ASSERT_EQ(0, zero, "resize zero-initializes new elements");
    TEST_ASSERT_EQ(DC_OK, dc_vec_resize(&vec, (size_t)2), "resize shrinks vector");
    TEST_ASSERT_EQ((size_t)2, dc_vec_length(&vec), "resize shrink length");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_vec_resize(NULL, (size_t)1), "resize rejects null vec");
    TEST_ASSERT_EQ(DC_OK, dc_vec_shrink_to_fit(&vec), "shrink vector to fit");
    TEST_ASSERT_EQ(dc_vec_length(&vec), dc_vec_capacity(&vec), "vector shrink exact capacity");

    dc_vec_t copy;
    TEST_ASSERT_EQ(DC_OK, dc_vec_init(&copy, sizeof(int)), "initialize copy destination");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_vec_copy(NULL, &vec), "copy rejects null destination");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_vec_copy(&copy, NULL), "copy rejects null source");
    TEST_ASSERT_EQ(DC_OK, dc_vec_copy(&copy, &vec), "deep-copy vector");
    TEST_ASSERT_EQ(dc_vec_length(&vec), dc_vec_length(&copy), "copy preserves length");
    TEST_ASSERT(dc_vec_data(&vec) != dc_vec_data(&copy), "copy owns independent allocation");
    TEST_ASSERT_EQ(DC_OK, dc_vec_copy(&copy, &copy), "self-copy is safe no-op");
    dc_vec_swap(&vec, &copy);
    TEST_ASSERT_EQ((size_t)2, dc_vec_length(&vec), "swap preserves first payload");
    dc_vec_swap(NULL, &copy);
    dc_vec_swap(&vec, &vec);
    TEST_ASSERT(1, "vector swap handles null and self safely");

    TEST_ASSERT_EQ(DC_OK, dc_vec_clear(&vec), "clear vector");
    TEST_ASSERT_EQ((size_t)0, dc_vec_length(&vec), "clear resets length");
    TEST_ASSERT_EQ(DC_OK, dc_vec_shrink_to_fit(&vec), "shrink empty vector");
    TEST_ASSERT_NULL(dc_vec_data(&vec), "shrink empty releases vector storage");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND, dc_vec_pop(&vec, &out), "pop empty vector returns not found");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_vec_pop(NULL, &out), "pop rejects null vec");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_vec_append(NULL, values, (size_t)1),
                   "append rejects null vec");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_vec_append(&vec, NULL, (size_t)1),
                   "append rejects null nonempty source");
    TEST_ASSERT_EQ(DC_OK, dc_vec_append(&vec, NULL, (size_t)0),
                   "append permits null empty source");

    TEST_ASSERT_EQ((size_t)0, dc_vec_length(NULL), "null vec length is zero");
    TEST_ASSERT_EQ((size_t)0, dc_vec_capacity(NULL), "null vec capacity is zero");
    TEST_ASSERT_EQ(1, dc_vec_is_empty(NULL), "null vec is empty");
    TEST_ASSERT_NULL(dc_vec_data(NULL), "null vec data is null");
    TEST_ASSERT_NULL(dc_vec_front(NULL), "null vec front is null");
    TEST_ASSERT_NULL(dc_vec_back(NULL), "null vec back is null");

    dc_vec_free(&vec);
    dc_vec_free(&copy);
    dc_vec_free(NULL);
    TEST_ASSERT(1, "vector free is null-safe");
}

static void test_snowflake_platform_extended(void) {
    dc_snowflake_t snowflake = 123u;
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_snowflake_from_string(NULL, &snowflake),
                   "snowflake parse rejects null text");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_snowflake_from_string("1", NULL),
                   "snowflake parse rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_PARSE_ERROR, dc_snowflake_from_string("", &snowflake),
                   "snowflake parse rejects empty text");
    TEST_ASSERT_EQ(DC_ERROR_PARSE_ERROR, dc_snowflake_from_string("+1", &snowflake),
                   "snowflake parse rejects plus sign");
    TEST_ASSERT_EQ(DC_ERROR_PARSE_ERROR, dc_snowflake_from_string("-1", &snowflake),
                   "snowflake parse rejects negative sign");
    TEST_ASSERT_EQ(DC_ERROR_PARSE_ERROR, dc_snowflake_from_string(" 1", &snowflake),
                   "snowflake parse rejects whitespace");
    TEST_ASSERT_EQ(DC_ERROR_PARSE_ERROR,
                   dc_snowflake_from_string("18446744073709551616", &snowflake),
                   "snowflake parse rejects uint64 overflow");
    TEST_ASSERT_EQ(DC_OK,
                   dc_snowflake_from_string("18446744073709551615", &snowflake),
                   "snowflake parse accepts uint64 maximum");
    TEST_ASSERT_EQ(UINT64_MAX, snowflake, "snowflake uint64 maximum value");
    TEST_ASSERT_EQ(DC_OK, dc_snowflake_from_string("000001", &snowflake),
                   "snowflake parse accepts leading zeroes");
    TEST_ASSERT_EQ((dc_snowflake_t)1, snowflake, "leading zeroes do not alter value");

    char buffer[32];
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_snowflake_to_cstr((dc_snowflake_t)1, NULL, sizeof(buffer)),
                   "snowflake cstr rejects null buffer");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_snowflake_to_cstr((dc_snowflake_t)1, buffer, (size_t)20),
                   "snowflake cstr enforces documented minimum buffer");
    TEST_ASSERT_EQ(DC_OK, dc_snowflake_to_cstr(UINT64_MAX, buffer, sizeof(buffer)),
                   "snowflake cstr formats uint64 maximum");
    TEST_ASSERT_STR_EQ("18446744073709551615", buffer, "snowflake maximum decimal text");

    dc_string_t text;
    TEST_ASSERT_EQ(DC_OK, dc_string_init_from_cstr(&text, "old"), "init snowflake string output");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_snowflake_to_string((dc_snowflake_t)1, NULL),
                   "snowflake string rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_snowflake_to_string(UINT64_MAX, &text), "snowflake dynamic string success");
    TEST_ASSERT_STR_EQ("18446744073709551615", dc_string_cstr(&text),
                       "snowflake dynamic string maximum text");
    dc_string_free(&text);

    const uint64_t timestamp_ms = DC_DISCORD_EPOCH + 987654321ULL;
    const dc_snowflake_t composed =
        ((timestamp_ms - DC_DISCORD_EPOCH) << 22) |
        ((dc_snowflake_t)31 << 17) |
        ((dc_snowflake_t)30 << 12) |
        (dc_snowflake_t)4095;
    uint64_t extracted_ms = 0;
    time_t extracted_seconds = (time_t)0;
    uint8_t worker = 0;
    uint8_t process = 0;
    uint16_t increment = 0;
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_snowflake_timestamp(composed, NULL),
                   "snowflake timestamp rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_snowflake_timestamp(composed, &extracted_ms),
                   "snowflake timestamp extraction success");
    TEST_ASSERT_EQ(timestamp_ms, extracted_ms, "snowflake timestamp exact milliseconds");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_snowflake_unix_timestamp(composed, NULL),
                   "snowflake Unix seconds rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_snowflake_unix_timestamp(composed, &extracted_seconds),
                   "snowflake Unix seconds extraction success");
    TEST_ASSERT_EQ((time_t)(timestamp_ms / 1000ULL), extracted_seconds,
                   "snowflake Unix seconds truncates milliseconds");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_snowflake_unix_timestamp_ms(composed, NULL),
                   "snowflake Unix milliseconds rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_snowflake_unix_timestamp_ms(composed, &extracted_ms),
                   "snowflake Unix milliseconds success");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_snowflake_worker_id(composed, NULL),
                   "snowflake worker rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_snowflake_worker_id(composed, &worker), "snowflake worker extraction");
    TEST_ASSERT_EQ((uint8_t)31, worker, "snowflake maximum worker ID");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_snowflake_process_id(composed, NULL),
                   "snowflake process rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_snowflake_process_id(composed, &process), "snowflake process extraction");
    TEST_ASSERT_EQ((uint8_t)30, process, "snowflake process ID value");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_snowflake_increment(composed, NULL),
                   "snowflake increment rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_snowflake_increment(composed, &increment),
                   "snowflake increment extraction");
    TEST_ASSERT_EQ((uint16_t)4095, increment, "snowflake maximum increment");

    TEST_ASSERT_EQ(0, dc_snowflake_is_valid(DC_SNOWFLAKE_NULL), "zero snowflake invalid");
    TEST_ASSERT_EQ(1, dc_snowflake_is_valid((dc_snowflake_t)1), "nonzero snowflake valid");
    TEST_ASSERT_EQ(-1, dc_snowflake_compare((dc_snowflake_t)1, (dc_snowflake_t)2),
                   "snowflake compare less-than");
    TEST_ASSERT_EQ(0, dc_snowflake_compare((dc_snowflake_t)2, (dc_snowflake_t)2),
                   "snowflake compare equality");
    TEST_ASSERT_EQ(1, dc_snowflake_compare((dc_snowflake_t)3, (dc_snowflake_t)2),
                   "snowflake compare greater-than");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   ext_snowflake_generate(0u, 0u, 0u, NULL),
                   "snowflake generate rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   ext_snowflake_generate(32u, 0u, 0u, &snowflake),
                   "snowflake generate rejects worker overflow");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   ext_snowflake_generate(0u, 32u, 0u, &snowflake),
                   "snowflake generate rejects process overflow");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   ext_snowflake_generate(0u, 0u, 4096u, &snowflake),
                   "snowflake generate rejects increment overflow");
    TEST_ASSERT_EQ(DC_OK,
                   ext_snowflake_generate(31u, 31u, 4095u, &snowflake),
                   "snowflake generate accepts field maxima");
    TEST_ASSERT_EQ(DC_OK, dc_snowflake_worker_id(snowflake, &worker),
                   "generated snowflake worker extraction");
    TEST_ASSERT_EQ((uint8_t)31, worker, "generated snowflake preserves worker");
    TEST_ASSERT_EQ(DC_OK, dc_snowflake_process_id(snowflake, &process),
                   "generated snowflake process extraction");
    TEST_ASSERT_EQ((uint8_t)31, process, "generated snowflake preserves process");
    TEST_ASSERT_EQ(DC_OK, dc_snowflake_increment(snowflake, &increment),
                   "generated snowflake increment extraction");
    TEST_ASSERT_EQ((uint16_t)4095, increment, "generated snowflake preserves increment");

    uint64_t monotonic_before = 0;
    uint64_t monotonic_after = 0;
    uint64_t epoch_now = 0;
    TEST_ASSERT_EQ(0, dc_platform_now_monotonic_ms(NULL), "monotonic clock rejects null output");
    TEST_ASSERT_EQ(0, dc_platform_now_epoch_ms(NULL), "epoch clock rejects null output");
    TEST_ASSERT_EQ(1, dc_platform_now_monotonic_ms(&monotonic_before), "monotonic clock succeeds");
    dc_platform_sleep_ms((uint64_t)2);
    TEST_ASSERT_EQ(1, dc_platform_now_monotonic_ms(&monotonic_after), "second monotonic clock succeeds");
    TEST_ASSERT(monotonic_after >= monotonic_before, "monotonic clock does not move backwards");
    TEST_ASSERT_EQ(1, dc_platform_now_epoch_ms(&epoch_now), "epoch clock succeeds");
    TEST_ASSERT(epoch_now >= DC_DISCORD_EPOCH, "epoch clock is after Discord epoch");
    dc_platform_sleep_ms((uint64_t)0);
    TEST_ASSERT(1, "zero-duration platform sleep returns safely");

    time_t epoch = (time_t)0;
    struct tm local_tm;
    struct tm utc_tm;
    TEST_ASSERT_EQ(0, dc_platform_localtime_safe(NULL, &local_tm), "localtime rejects null input");
    TEST_ASSERT_EQ(0, dc_platform_localtime_safe(&epoch, NULL), "localtime rejects null output");
    TEST_ASSERT_EQ(1, dc_platform_localtime_safe(&epoch, &local_tm), "localtime epoch succeeds");
    TEST_ASSERT_EQ(0, dc_platform_gmtime_safe(NULL, &utc_tm), "gmtime rejects null input");
    TEST_ASSERT_EQ(0, dc_platform_gmtime_safe(&epoch, NULL), "gmtime rejects null output");
    TEST_ASSERT_EQ(1, dc_platform_gmtime_safe(&epoch, &utc_tm), "gmtime epoch succeeds");
    TEST_ASSERT_EQ(70, utc_tm.tm_year, "gmtime epoch year");
    TEST_ASSERT_EQ(0, utc_tm.tm_mon, "gmtime epoch month");
    TEST_ASSERT_EQ(1, utc_tm.tm_mday, "gmtime epoch day");

    dc_platform_mutex_t mutex;
    TEST_ASSERT_EQ(0, dc_platform_mutex_init(NULL), "mutex init rejects null");
    TEST_ASSERT_EQ(1, dc_platform_mutex_init(&mutex), "mutex init succeeds");
    TEST_ASSERT_EQ(0, dc_platform_mutex_lock(NULL), "mutex lock rejects null");
    TEST_ASSERT_EQ(1, dc_platform_mutex_lock(&mutex), "mutex lock succeeds");
    TEST_ASSERT_EQ(0, dc_platform_mutex_unlock(NULL), "mutex unlock rejects null");
    TEST_ASSERT_EQ(1, dc_platform_mutex_unlock(&mutex), "mutex unlock succeeds");
    dc_platform_mutex_destroy(&mutex);
    dc_platform_mutex_destroy(NULL);
    TEST_ASSERT(1, "mutex destroy is null-safe");
}

static void test_time_extended(void) {
    dc_iso8601_t ts;
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_iso8601_parse(NULL, &ts),
                   "ISO parser rejects null text");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_iso8601_parse("2024-01-01T00:00:00Z", NULL),
                   "ISO parser rejects null output");

    static const char* invalid_formats[] = {
        "", "2024-01-01", "2024/01/01T00:00:00Z", "2024-01-01 00:00:00Z",
        "2024-01-01T00-00-00Z", "2024-01-01T00:00:00", "2024-01-01T00:00:00.Z",
        "2024-01-01T00:00:00z", "2024-01-01T00:00:00Zjunk",
        "2024-01-01T00:00:00+01", "2024-01-01T00:00:00+01-00"
    };
    for (size_t i = 0; i < sizeof(invalid_formats) / sizeof(invalid_formats[0]); i++) {
        TEST_ASSERT(dc_iso8601_parse(invalid_formats[i], &ts) != DC_OK,
                    "ISO parser rejects malformed representation");
    }

    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_iso8601_parse("2023-02-29T00:00:00Z", &ts),
                   "ISO parser rejects non-leap February 29");
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_parse("2000-02-29T23:59:59.9Z", &ts),
                   "ISO parser accepts Gregorian leap day");
    TEST_ASSERT_EQ(900, ts.millisecond, "one fractional digit scales to hundreds");
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_parse("2024-01-02T03:04:05.12Z", &ts),
                   "ISO parser accepts two fractional digits");
    TEST_ASSERT_EQ(120, ts.millisecond, "two fractional digits scale to tens");
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_parse("2024-01-02T03:04:05.123987Z", &ts),
                   "ISO parser accepts extended fractional precision");
    TEST_ASSERT_EQ(123, ts.millisecond, "extended fraction truncates to milliseconds");
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_parse("2024-01-02T03:04:05+14:00", &ts),
                   "ISO parser accepts maximum positive offset");
    TEST_ASSERT_EQ(840, ts.utc_offset_minutes, "maximum positive offset value");
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_parse("2024-01-02T03:04:05-14:00", &ts),
                   "ISO parser accepts maximum negative offset");
    TEST_ASSERT_EQ(-840, ts.utc_offset_minutes, "maximum negative offset value");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_iso8601_parse("2024-01-02T03:04:05+14:01", &ts),
                   "ISO parser rejects offset above fourteen hours");

    dc_iso8601_t valid = {
        .year = 2024, .month = 2, .day = 29, .hour = 23, .minute = 59,
        .second = 59, .millisecond = 999, .utc_offset_minutes = -840, .is_utc = 0
    };
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_iso8601_validate(NULL), "ISO validation rejects null");
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_validate(&valid), "ISO validation accepts boundary fields");
    dc_iso8601_t invalid = valid;
    invalid.year = -1;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_iso8601_validate(&invalid), "ISO validation rejects negative year");
    invalid = valid; invalid.year = 10000;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_iso8601_validate(&invalid), "ISO validation rejects year 10000");
    invalid = valid; invalid.month = 0;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_iso8601_validate(&invalid), "ISO validation rejects month zero");
    invalid = valid; invalid.day = 30;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_iso8601_validate(&invalid), "ISO validation checks month length");
    invalid = valid; invalid.hour = 24;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_iso8601_validate(&invalid), "ISO validation rejects hour 24");
    invalid = valid; invalid.minute = 60;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_iso8601_validate(&invalid), "ISO validation rejects minute 60");
    invalid = valid; invalid.second = 60;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_iso8601_validate(&invalid), "ISO validation rejects leap second");
    invalid = valid; invalid.millisecond = 1000;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_iso8601_validate(&invalid), "ISO validation rejects millisecond 1000");
    invalid = valid; invalid.utc_offset_minutes = 841;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_iso8601_validate(&invalid), "ISO validation rejects excessive offset");

    char formatted[64];
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_iso8601_format_cstr(NULL, formatted, sizeof(formatted)),
                   "ISO cstr formatting rejects null timestamp");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_iso8601_format_cstr(&valid, NULL, sizeof(formatted)),
                   "ISO cstr formatting rejects null buffer");
    TEST_ASSERT_EQ(DC_ERROR_BUFFER_TOO_SMALL, dc_iso8601_format_cstr(&valid, formatted, (size_t)31),
                   "ISO cstr formatting enforces minimum capacity");
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_format_cstr(&valid, formatted, sizeof(formatted)),
                   "ISO cstr formatting boundary timestamp");
    TEST_ASSERT_STR_EQ("2024-02-29T23:59:59.999-14:00", formatted,
                       "ISO cstr boundary representation");

    dc_string_t dynamic;
    TEST_ASSERT_EQ(DC_OK, dc_string_init_from_cstr(&dynamic, "old"), "init ISO dynamic output");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_iso8601_format(&valid, NULL),
                   "ISO dynamic formatting rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_iso8601_format(NULL, &dynamic),
                   "ISO dynamic formatting rejects null timestamp");
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_format(&valid, &dynamic), "ISO dynamic formatting success");
    TEST_ASSERT_STR_EQ(formatted, dc_string_cstr(&dynamic), "ISO dynamic and cstr formats agree");
    dc_string_free(&dynamic);

    dc_iso8601_t epoch;
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_iso8601_from_unix((time_t)0, NULL),
                   "from Unix seconds rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_iso8601_from_unix((time_t)-1, &epoch),
                   "from Unix seconds rejects pre-epoch");
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_from_unix((time_t)0, &epoch), "from Unix epoch succeeds");
    TEST_ASSERT_EQ(1970, epoch.year, "Unix epoch year");
    TEST_ASSERT_EQ(1, epoch.month, "Unix epoch month");
    TEST_ASSERT_EQ(1, epoch.day, "Unix epoch day");
    TEST_ASSERT_EQ(1, epoch.is_utc, "from Unix marks UTC");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_iso8601_from_unix_ms((uint64_t)0, NULL),
                   "from Unix milliseconds rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_from_unix_ms(951782400123ULL, &ts),
                   "from Unix milliseconds handles leap day");
    TEST_ASSERT_EQ(2000, ts.year, "leap conversion year");
    TEST_ASSERT_EQ(2, ts.month, "leap conversion month");
    TEST_ASSERT_EQ(29, ts.day, "leap conversion day");
    TEST_ASSERT_EQ(123, ts.millisecond, "from Unix preserves millisecond remainder");

    uint64_t unix_ms = 0;
    time_t unix_seconds = (time_t)0;
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_iso8601_to_unix_ms(NULL, &unix_ms),
                   "to Unix milliseconds rejects null timestamp");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_iso8601_to_unix_ms(&epoch, NULL),
                   "to Unix milliseconds rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_to_unix_ms(&epoch, &unix_ms), "Unix epoch to milliseconds");
    TEST_ASSERT_EQ((uint64_t)0, unix_ms, "Unix epoch millisecond value");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_iso8601_to_unix(NULL, &unix_seconds),
                   "to Unix seconds rejects null timestamp");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_iso8601_to_unix(&epoch, NULL),
                   "to Unix seconds rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_to_unix(&epoch, &unix_seconds), "Unix epoch to seconds");
    TEST_ASSERT_EQ((time_t)0, unix_seconds, "Unix epoch seconds value");

    dc_iso8601_t offset_a;
    dc_iso8601_t offset_b;
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_parse("2024-05-06T10:00:00+05:30", &offset_a),
                   "parse comparison offset A");
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_parse("2024-05-06T04:30:00Z", &offset_b),
                   "parse comparison UTC B");
    TEST_ASSERT_EQ(0, dc_iso8601_compare(&offset_a, &offset_b),
                   "ISO compare normalizes offsets");
    TEST_ASSERT_EQ(0, dc_iso8601_compare(NULL, &offset_b),
                   "ISO compare documents conversion error as equality");
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_add_seconds(&offset_a, (int64_t)1), "add one ISO second");
    TEST_ASSERT_EQ(1, dc_iso8601_compare(&offset_a, &offset_b), "added timestamp is later");
    TEST_ASSERT_EQ(1, offset_a.is_utc, "ISO addition normalizes to UTC");
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_add_milliseconds(&offset_a, (int64_t)-1),
                   "subtract one ISO millisecond");
    TEST_ASSERT_EQ(999, offset_a.millisecond, "millisecond subtraction borrows correctly");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_iso8601_add_seconds(NULL, (int64_t)1),
                   "add seconds rejects null timestamp");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_iso8601_add_milliseconds(NULL, (int64_t)1),
                   "add milliseconds rejects null timestamp");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_iso8601_add_milliseconds(&epoch, (int64_t)-1),
                   "subtract milliseconds rejects pre-epoch result");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_iso8601_add_seconds(&epoch, (int64_t)-1),
                   "subtract seconds rejects pre-epoch result");

    int64_t difference = 0;
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_iso8601_diff_seconds(&offset_a, &offset_b, NULL),
                   "diff seconds rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_iso8601_diff_milliseconds(&offset_a, &offset_b, NULL),
                   "diff milliseconds rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_iso8601_diff_seconds(NULL, &offset_b, &difference),
                   "diff seconds rejects null operand through conversion");
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_diff_milliseconds(&offset_a, &offset_b, &difference),
                   "diff milliseconds succeeds");
    TEST_ASSERT_EQ((int64_t)999, difference, "diff milliseconds signed value");
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_diff_seconds(&offset_a, &offset_b, &difference),
                   "diff seconds succeeds");
    TEST_ASSERT_EQ((int64_t)0, difference, "diff seconds truncates sub-second difference");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_iso8601_now_utc(NULL), "now UTC rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_iso8601_now_local(NULL), "now local rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_now_utc(&ts), "now UTC succeeds");
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_validate(&ts), "now UTC result validates");
    TEST_ASSERT_EQ(1, ts.is_utc, "now UTC marks UTC");
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_now_local(&ts), "now local succeeds");
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_validate(&ts), "now local result validates");
}

static void test_format_mentions_assets_extended(void) {
    static const int valid_styles[] = { '\0', 't', 'T', 'd', 'D', 'f', 'F', 'R' };
    for (size_t i = 0; i < sizeof(valid_styles) / sizeof(valid_styles[0]); i++) {
        TEST_ASSERT_EQ(1, dc_format_timestamp_style_is_valid(valid_styles[i]),
                       "documented timestamp style is valid");
    }
    TEST_ASSERT_EQ(0, dc_format_timestamp_style_is_valid('r'), "lowercase relative style invalid");
    TEST_ASSERT_EQ(0, dc_format_timestamp_style_is_valid(-1), "negative timestamp style invalid");
    TEST_ASSERT_EQ(0, dc_format_timestamp_style_is_valid(256), "wide timestamp style invalid");

    dc_string_t out;
    TEST_ASSERT_EQ(DC_OK, dc_string_init_from_cstr(&out, "sentinel"), "initialize format output");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_format_mention_user((dc_snowflake_t)1, NULL),
                   "user mention rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_format_mention_user(DC_SNOWFLAKE_NULL, &out),
                   "user mention rejects zero ID");
    TEST_ASSERT_STR_EQ("sentinel", dc_string_cstr(&out), "failed user mention preserves output");
    TEST_ASSERT_EQ(DC_OK, dc_format_mention_user(UINT64_MAX, &out), "user mention handles uint64 max");
    TEST_ASSERT_STR_EQ("<@18446744073709551615>", dc_string_cstr(&out), "user mention maximum text");
    TEST_ASSERT_EQ(DC_OK, dc_format_mention_user_nick((dc_snowflake_t)2, &out),
                   "nickname mention success");
    TEST_ASSERT_STR_EQ("<@!2>", dc_string_cstr(&out), "nickname mention text");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_format_mention_user_nick((dc_snowflake_t)2, NULL),
                   "nickname mention rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_format_mention_channel((dc_snowflake_t)3, &out),
                   "channel mention success");
    TEST_ASSERT_STR_EQ("<#3>", dc_string_cstr(&out), "channel mention text");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_format_mention_channel((dc_snowflake_t)3, NULL),
                   "channel mention rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_format_mention_role((dc_snowflake_t)4, &out), "role mention success");
    TEST_ASSERT_STR_EQ("<@&4>", dc_string_cstr(&out), "role mention text");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_format_mention_role((dc_snowflake_t)4, NULL),
                   "role mention rejects null output");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_format_slash_command_mention(NULL, (dc_snowflake_t)1, &out),
                   "slash mention rejects null name");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_format_slash_command_mention("ping", (dc_snowflake_t)1, NULL),
                   "slash mention rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_format_slash_command_mention("", (dc_snowflake_t)1, &out),
                   "slash mention rejects empty name");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_format_slash_command_mention("bad<name", (dc_snowflake_t)1, &out),
                   "slash mention rejects opening angle bracket");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_format_slash_command_mention("bad>name", (dc_snowflake_t)1, &out),
                   "slash mention rejects closing angle bracket");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_format_slash_command_mention("bad:name", (dc_snowflake_t)1, &out),
                   "slash mention rejects colon");
    TEST_ASSERT_EQ(DC_OK, dc_format_slash_command_mention("root sub", UINT64_MAX, &out),
                   "slash mention accepts subcommand spaces and max ID");
    TEST_ASSERT_STR_EQ("</root sub:18446744073709551615>", dc_string_cstr(&out),
                       "slash mention exact text");

    static const char* invalid_emoji_names[] = { "", "two words", "bad:name", "bad<", "bad>", "\t" };
    for (size_t i = 0; i < sizeof(invalid_emoji_names) / sizeof(invalid_emoji_names[0]); i++) {
        TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                       dc_format_mention_emoji(invalid_emoji_names[i], (dc_snowflake_t)1, 0, &out),
                       "emoji mention rejects unsafe name");
    }
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_format_mention_emoji(NULL, (dc_snowflake_t)1, 0, &out),
                   "emoji mention rejects null name");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_format_mention_emoji("ok", (dc_snowflake_t)1, 0, NULL),
                   "emoji mention rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_format_mention_emoji("ok", DC_SNOWFLAKE_NULL, 0, &out),
                   "emoji mention rejects zero ID");
    TEST_ASSERT_EQ(DC_OK, dc_format_mention_emoji("wave", (dc_snowflake_t)9, -7, &out),
                   "emoji mention treats any nonzero animated flag as true");
    TEST_ASSERT_STR_EQ("<a:wave:9>", dc_string_cstr(&out), "animated emoji mention text");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_format_timestamp((int64_t)0, '\0', NULL),
                   "timestamp formatter rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_format_timestamp((int64_t)-1, '\0', &out),
                   "timestamp formatter rejects negative seconds");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_format_timestamp((int64_t)0, 'x', &out),
                   "timestamp formatter rejects invalid style");
    TEST_ASSERT_EQ(DC_OK, dc_format_timestamp((int64_t)0, '\0', &out),
                   "timestamp formatter accepts Unix epoch");
    TEST_ASSERT_STR_EQ("<t:0>", dc_string_cstr(&out), "timestamp epoch text");
    TEST_ASSERT_EQ(DC_OK, dc_format_timestamp(INT64_MAX, 'F', &out),
                   "timestamp formatter accepts int64 maximum");
    TEST_ASSERT_STR_EQ("<t:9223372036854775807:F>", dc_string_cstr(&out),
                       "timestamp int64 maximum text");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_format_timestamp_ms((int64_t)0, '\0', NULL),
                   "millisecond timestamp rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_format_timestamp_ms((int64_t)-1, '\0', &out),
                   "millisecond timestamp rejects negative value");
    TEST_ASSERT_EQ(DC_OK, dc_format_timestamp_ms((int64_t)1999, 'R', &out),
                   "millisecond timestamp truncates toward seconds");
    TEST_ASSERT_STR_EQ("<t:1:R>", dc_string_cstr(&out), "millisecond timestamp truncation text");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_format_escape_content(NULL, &out),
                   "content escaping rejects null input");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_format_escape_content("x", NULL),
                   "content escaping rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_format_escape_content("", &out), "content escaping handles empty input");
    TEST_ASSERT_STR_EQ("", dc_string_cstr(&out), "empty escaped content");
    TEST_ASSERT_EQ(DC_OK, dc_format_escape_content("\\*_~`|<>@#[]()", &out),
                   "content escaping handles every documented control");
    TEST_ASSERT_STR_EQ("\\\\\\*\\_\\~\\`\\|\\<\\>\\@\\#[]()", dc_string_cstr(&out),
                       "content escaping exact control output");
    dc_string_free(&out);

    dc_allowed_mentions_t mentions;
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_allowed_mentions_init(NULL),
                   "allowed mentions init rejects null");
    TEST_ASSERT_EQ(DC_OK, dc_allowed_mentions_init(&mentions), "allowed mentions initialize");
    TEST_ASSERT_EQ((size_t)0, dc_vec_length(&mentions.users), "allowed users start empty");
    TEST_ASSERT_EQ((size_t)0, dc_vec_length(&mentions.roles), "allowed roles start empty");
    dc_allowed_mentions_set_parse(NULL, 1, 1, 1);
    dc_allowed_mentions_set_replied_user(NULL, 1);
    TEST_ASSERT(1, "allowed mention setters are null-safe");
    dc_allowed_mentions_set_parse(&mentions, -1, 0, 42);
    TEST_ASSERT_EQ(1, mentions.parse_set, "parse setter marks explicit state");
    TEST_ASSERT_EQ(1, mentions.parse_users, "parse setter normalizes true users");
    TEST_ASSERT_EQ(0, mentions.parse_roles, "parse setter preserves false roles");
    TEST_ASSERT_EQ(1, mentions.parse_everyone, "parse setter normalizes true everyone");
    dc_allowed_mentions_set_replied_user(&mentions, -10);
    TEST_ASSERT_EQ(1, mentions.replied_user_set, "reply setter marks explicit state");
    TEST_ASSERT_EQ(1, mentions.replied_user, "reply setter normalizes truthy input");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_allowed_mentions_add_user(NULL, (dc_snowflake_t)1),
                   "allowed user add rejects null object");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_allowed_mentions_add_user(&mentions, DC_SNOWFLAKE_NULL),
                   "allowed user add rejects zero ID");
    TEST_ASSERT_EQ(DC_OK, dc_allowed_mentions_add_user(&mentions, UINT64_MAX),
                   "allowed user add accepts maximum ID");
    TEST_ASSERT_EQ(DC_OK, dc_allowed_mentions_add_user(&mentions, UINT64_MAX),
                   "allowed user add currently permits duplicate IDs");
    TEST_ASSERT_EQ((size_t)2, dc_vec_length(&mentions.users), "allowed users retain duplicates");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_allowed_mentions_add_role(NULL, (dc_snowflake_t)1),
                   "allowed role add rejects null object");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_allowed_mentions_add_role(&mentions, DC_SNOWFLAKE_NULL),
                   "allowed role add rejects zero ID");
    TEST_ASSERT_EQ(DC_OK, dc_allowed_mentions_add_role(&mentions, (dc_snowflake_t)7),
                   "allowed role add succeeds");
    dc_allowed_mentions_free(&mentions);
    TEST_ASSERT_EQ((size_t)0, mentions.users.element_size, "allowed mentions free clears user vector");
    TEST_ASSERT_EQ((size_t)0, mentions.roles.element_size, "allowed mentions free clears role vector");
    dc_allowed_mentions_free(&mentions);
    dc_allowed_mentions_free(NULL);
    TEST_ASSERT(1, "allowed mentions free is repeatable and null-safe");

    static const char* valid_filenames[] = {
        "a", "A0", "file.txt", "under_score", "dash-name", "many.parts.tar.gz"
    };
    for (size_t i = 0; i < sizeof(valid_filenames) / sizeof(valid_filenames[0]); i++) {
        TEST_ASSERT_EQ(1, dc_attachment_filename_is_valid(valid_filenames[i]),
                       "safe ASCII attachment filename accepted");
    }
    static const char* invalid_filenames[] = {
        "", ".", "..", "a/b", "a\\b", "space name", "colon:name", "\xC3\xA9.png"
    };
    TEST_ASSERT_EQ(0, dc_attachment_filename_is_valid(NULL), "null attachment filename invalid");
    for (size_t i = 0; i < sizeof(invalid_filenames) / sizeof(invalid_filenames[0]); i++) {
        TEST_ASSERT_EQ(0, dc_attachment_filename_is_valid(invalid_filenames[i]),
                       "unsafe attachment filename rejected");
    }
    TEST_ASSERT_EQ(1, dc_attachment_size_is_valid((size_t)0, (size_t)0),
                   "unlimited attachment accepts empty size");
    TEST_ASSERT_EQ(1, dc_attachment_size_is_valid(SIZE_MAX, (size_t)0),
                   "unlimited attachment accepts maximum size");
    TEST_ASSERT_EQ(1, dc_attachment_size_is_valid((size_t)10, (size_t)10),
                   "attachment size boundary accepted");
    TEST_ASSERT_EQ(0, dc_attachment_size_is_valid((size_t)11, (size_t)10),
                   "attachment size above boundary rejected");
    TEST_ASSERT_EQ(1, dc_attachment_total_size_is_valid((size_t)10, (size_t)10),
                   "total attachment boundary accepted");
    TEST_ASSERT_EQ(0, dc_attachment_total_size_is_valid((size_t)11, (size_t)10),
                   "total attachment above boundary rejected");
}

static void test_cdn_data_uri_env_extended(void) {
    static const dc_cdn_image_format_t formats[] = {
        DC_CDN_IMAGE_PNG, DC_CDN_IMAGE_JPG, DC_CDN_IMAGE_GIF,
        DC_CDN_IMAGE_WEBP, DC_CDN_IMAGE_AVIF
    };
    static const char* extensions[] = { "png", "jpg", "gif", "webp", "avif" };
    for (size_t i = 0; i < sizeof(formats) / sizeof(formats[0]); i++) {
        TEST_ASSERT_EQ(1, dc_cdn_image_format_is_valid(formats[i]), "CDN enum format accepted");
        TEST_ASSERT_STR_EQ(extensions[i], dc_cdn_image_format_extension(formats[i]),
                           "CDN enum extension text");
    }
    TEST_ASSERT_EQ(0, dc_cdn_image_format_is_valid((dc_cdn_image_format_t)-1),
                   "negative CDN enum rejected");
    TEST_ASSERT_STR_EQ("", dc_cdn_image_format_extension((dc_cdn_image_format_t)99),
                       "invalid CDN enum has empty extension");
    TEST_ASSERT_EQ(0, dc_cdn_image_extension_is_valid(NULL), "null CDN extension invalid");
    TEST_ASSERT_EQ(0, dc_cdn_image_extension_is_valid(""), "empty CDN extension invalid");
    TEST_ASSERT_EQ(0, dc_cdn_image_extension_is_valid("."), "dot-only CDN extension invalid");
    TEST_ASSERT_EQ(1, dc_cdn_image_extension_is_valid(".PNG"), "CDN extension is ASCII case-insensitive");
    TEST_ASSERT_EQ(1, dc_cdn_image_extension_is_valid("JPEG"), "JPEG synonym accepted");
    TEST_ASSERT_EQ(0, dc_cdn_image_extension_is_valid("png.extra"), "compound CDN extension rejected");

    TEST_ASSERT_EQ(0, dc_cdn_image_size_is_valid(0u), "zero CDN size invalid");
    TEST_ASSERT_EQ(1, dc_cdn_image_size_is_valid(16u), "minimum CDN size valid");
    TEST_ASSERT_EQ(0, dc_cdn_image_size_is_valid(17u), "non-power-of-two CDN size invalid");
    TEST_ASSERT_EQ(1, dc_cdn_image_size_is_valid(4096u), "maximum CDN size valid");
    TEST_ASSERT_EQ(0, dc_cdn_image_size_is_valid(4097u), "above-maximum CDN size invalid");
    TEST_ASSERT_EQ(0, dc_cdn_hash_is_animated(NULL), "null CDN hash not animated");
    TEST_ASSERT_EQ(0, dc_cdn_hash_is_animated(""), "empty CDN hash not animated");
    TEST_ASSERT_EQ(0, dc_cdn_hash_is_animated("a_"), "bare animated prefix not animated");
    TEST_ASSERT_EQ(1, dc_cdn_hash_is_animated("a_x"), "complete animated hash detected");
    TEST_ASSERT_EQ(0, dc_cdn_hash_is_animated("A_x"), "animated hash prefix is case-sensitive");

    dc_string_t url;
    TEST_ASSERT_EQ(DC_OK, dc_string_init_from_cstr(&url, "unchanged"), "initialize CDN output");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_cdn_build_url(NULL, NULL, 0u, DC_CDN_IMAGE_PNG, 0u, 0, 0, &url),
                   "CDN builder rejects null path");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_cdn_build_url(NULL, "/x", 0u, DC_CDN_IMAGE_PNG, 0u, 0, 0, NULL),
                   "CDN builder rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_cdn_build_url(NULL, "", 0u, DC_CDN_IMAGE_PNG, 0u, 0, 0, &url),
                   "CDN builder rejects empty path");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_cdn_build_url(NULL, "/x", 0u, (dc_cdn_image_format_t)99, 0u, 0, 0, &url),
                   "CDN builder rejects invalid format");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_cdn_build_url(NULL, "/x", DC_CDN_FMT_PNG, DC_CDN_IMAGE_JPG, 0u, 0, 0, &url),
                   "CDN builder enforces format mask");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_cdn_build_url(NULL, "/x", 0u, DC_CDN_IMAGE_PNG, 24u, 0, 0, &url),
                   "CDN builder validates size");
    TEST_ASSERT_STR_EQ("unchanged", dc_string_cstr(&url), "failed CDN build preserves output");
    TEST_ASSERT_EQ(DC_OK,
                   dc_cdn_build_url("https://example.invalid/base/", "path",
                                    DC_CDN_FMT_PNG, DC_CDN_IMAGE_PNG, 16u, 0, 0, &url),
                   "CDN builder joins base slash and bare path");
    TEST_ASSERT_STR_EQ("https://example.invalid/base/path.png?size=16", dc_string_cstr(&url),
                       "CDN builder custom-base result");
    TEST_ASSERT_EQ(DC_OK,
                   dc_cdn_build_url("", "/asset", DC_CDN_FMT_ALL, DC_CDN_IMAGE_WEBP,
                                    0u, 1, 1, &url),
                   "empty CDN base selects default and animated preference");
    TEST_ASSERT_STR_EQ("https://cdn.discordapp.com/asset.gif", dc_string_cstr(&url),
                       "CDN animated preference selects GIF");
    TEST_ASSERT_EQ(DC_OK,
                   dc_cdn_build_url(NULL, "/asset", DC_CDN_FMT_PNG, DC_CDN_IMAGE_PNG,
                                    0u, 1, 1, &url),
                   "animated preference falls back when GIF disallowed");
    TEST_ASSERT_STR_EQ("https://cdn.discordapp.com/asset.png", dc_string_cstr(&url),
                       "CDN disallowed GIF fallback text");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_cdn_user_avatar((dc_snowflake_t)1, NULL, DC_CDN_IMAGE_PNG, 0u, 0, &url),
                   "avatar URL rejects null hash");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_cdn_user_avatar((dc_snowflake_t)1, "x", DC_CDN_IMAGE_PNG, 0u, 0, NULL),
                   "avatar URL rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_cdn_user_avatar(DC_SNOWFLAKE_NULL, "x", DC_CDN_IMAGE_PNG, 0u, 0, &url),
                   "avatar URL rejects zero ID");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_cdn_user_avatar((dc_snowflake_t)1, "", DC_CDN_IMAGE_PNG, 0u, 0, &url),
                   "avatar URL rejects empty hash");
    TEST_ASSERT_EQ(DC_OK,
                   dc_cdn_user_avatar((dc_snowflake_t)1, "hash", DC_CDN_IMAGE_JPG, 0u, 0, &url),
                   "avatar URL success");
    TEST_ASSERT_STR_EQ("https://cdn.discordapp.com/avatars/1/hash.jpg", dc_string_cstr(&url),
                       "avatar URL text");
    TEST_ASSERT_EQ(DC_OK,
                   dc_cdn_guild_icon((dc_snowflake_t)2, "a_hash", DC_CDN_IMAGE_WEBP, 128u, 1, &url),
                   "guild icon URL success");
    TEST_ASSERT_STR_EQ("https://cdn.discordapp.com/icons/2/a_hash.gif?size=128", dc_string_cstr(&url),
                       "guild animated icon URL text");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_cdn_guild_icon(DC_SNOWFLAKE_NULL, "hash", DC_CDN_IMAGE_PNG, 0u, 0, &url),
                   "guild icon URL rejects zero ID");
    TEST_ASSERT_EQ(DC_OK,
                   dc_cdn_channel_icon((dc_snowflake_t)3, "hash", DC_CDN_IMAGE_AVIF, 0u, 0, &url),
                   "channel icon URL success");
    TEST_ASSERT_STR_EQ("https://cdn.discordapp.com/channel-icons/3/hash.avif", dc_string_cstr(&url),
                       "channel icon URL text");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_cdn_channel_icon((dc_snowflake_t)3, NULL, DC_CDN_IMAGE_PNG, 0u, 0, &url),
                   "channel icon URL rejects null hash");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_cdn_emoji((dc_snowflake_t)1, 0, DC_CDN_IMAGE_PNG, 0u, NULL),
                   "emoji URL rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_cdn_emoji(DC_SNOWFLAKE_NULL, 0, DC_CDN_IMAGE_PNG, 0u, &url),
                   "emoji URL rejects zero ID");
    TEST_ASSERT_EQ(DC_OK,
                   dc_cdn_emoji((dc_snowflake_t)4, 0, DC_CDN_IMAGE_GIF, 4096u, &url),
                   "static emoji may explicitly request GIF");
    TEST_ASSERT_STR_EQ("https://cdn.discordapp.com/emojis/4.gif?size=4096", dc_string_cstr(&url),
                       "emoji URL exact text");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_cdn_attachment_url_passthrough(NULL, &url),
                   "attachment URL passthrough rejects null URL");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_cdn_attachment_url_passthrough("https://x", NULL),
                   "attachment URL passthrough rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_cdn_attachment_url_passthrough("", &url),
                   "attachment URL passthrough rejects empty URL");
    TEST_ASSERT_EQ(DC_OK,
                   dc_cdn_attachment_url_passthrough("not-normalized?sig=%2F", &url),
                   "attachment URL passthrough accepts opaque text");
    TEST_ASSERT_STR_EQ("not-normalized?sig=%2F", dc_string_cstr(&url),
                       "attachment URL passthrough preserves text");

    TEST_ASSERT_EQ(0, dc_data_uri_is_valid_image_base64(NULL), "null image data URI invalid");
    TEST_ASSERT_EQ(0, dc_data_uri_is_valid_image_base64(""), "empty image data URI invalid");
    TEST_ASSERT_EQ(0, dc_data_uri_is_valid_image_base64("data:text/plain;base64,YQ=="),
                   "non-image data URI invalid");
    TEST_ASSERT_EQ(0, dc_data_uri_is_valid_image_base64("data:image/bmp;base64,YQ=="),
                   "unsupported image MIME invalid");
    TEST_ASSERT_EQ(0, dc_data_uri_is_valid_image_base64("data:image/png,YQ=="),
                   "data URI without base64 marker invalid");
    TEST_ASSERT_EQ(0, dc_data_uri_is_valid_image_base64("data:image/png;base64,"),
                   "data URI empty payload invalid");
    TEST_ASSERT_EQ(0, dc_data_uri_is_valid_image_base64("data:image/png;base64,YQ="),
                   "data URI non-multiple-of-four payload invalid");
    TEST_ASSERT_EQ(0, dc_data_uri_is_valid_image_base64("data:image/png;base64,Y=Q="),
                   "data URI rejects internal padding");
    TEST_ASSERT_EQ(0, dc_data_uri_is_valid_image_base64("data:image/png;base64,YQ==\n"),
                   "data URI rejects whitespace in payload");
    TEST_ASSERT_EQ(1, dc_data_uri_is_valid_image_base64("data:image/png;base64,YQ=="),
                   "PNG data URI valid");
    TEST_ASSERT_EQ(1, dc_data_uri_is_valid_image_base64("data:image/jpeg;base64,YWI="),
                   "JPEG data URI valid");
    TEST_ASSERT_EQ(1, dc_data_uri_is_valid_image_base64("data:image/avif;base64,YWJj"),
                   "AVIF unpadded data URI valid");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_data_uri_build_image_base64(DC_CDN_IMAGE_PNG, NULL, &url),
                   "data URI builder rejects null base64");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_data_uri_build_image_base64(DC_CDN_IMAGE_PNG, "YQ==", NULL),
                   "data URI builder rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_data_uri_build_image_base64((dc_cdn_image_format_t)99, "YQ==", &url),
                   "data URI builder rejects invalid format");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_data_uri_build_image_base64(DC_CDN_IMAGE_PNG, "bad!", &url),
                   "data URI builder rejects invalid base64");
    TEST_ASSERT_EQ(DC_OK,
                   dc_data_uri_build_image_base64(DC_CDN_IMAGE_JPG, "YQ==", &url),
                   "JPEG data URI builder success");
    TEST_ASSERT_STR_EQ("data:image/jpeg;base64,YQ==", dc_string_cstr(&url),
                       "JPEG data URI MIME spelling");
    dc_string_free(&url);

    dc_string_t env_value;
    TEST_ASSERT_EQ(DC_OK, dc_string_init_from_cstr(&env_value, "secret"), "initialize env output");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_env_get_process(NULL, &env_value),
                   "process env lookup rejects null key");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_env_get_process("X", NULL),
                   "process env lookup rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_env_get_process("", &env_value),
                   "process env lookup rejects empty key");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_env_get_from_file(NULL, "X", 0u, &env_value),
                   "file env lookup rejects null path");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_env_get_from_file("x", NULL, 0u, &env_value),
                   "file env lookup rejects null key");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_env_get_from_file("x", "X", 0u, NULL),
                   "file env lookup rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_env_get_from_file("", "X", 0u, &env_value),
                   "file env lookup rejects empty path");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_env_get_from_file("x", "", 0u, &env_value),
                   "file env lookup rejects empty key");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_env_get_with_fallback(NULL, NULL, (size_t)0, 0u, &env_value),
                   "fallback env lookup rejects null key");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND,
                   dc_env_get_with_fallback("X", NULL, (size_t)1, 0u, &env_value),
                   "fallback env lookup treats null path list as exhausted");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_env_get_with_fallback("X", NULL, (size_t)0, 0u, NULL),
                   "fallback env lookup rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_env_get_discord_token(NULL, (size_t)0, 0u, NULL),
                   "Discord token lookup rejects null output");
    {
        const char* const nonexistent_paths[] = { "/definitely/not/a/dotenv" };
        TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                       dc_env_get_discord_token(nonexistent_paths, (size_t)1, 0u, NULL),
                       "Discord token lookup validates output before path access");
    }
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_env_get_with_dotenv_search(NULL, ".env", (size_t)0, 0u, &env_value),
                   "dotenv search rejects null key");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_env_get_with_dotenv_search("X", ".env", (size_t)0, 0u, NULL),
                   "dotenv search rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_env_get_with_dotenv_search("", ".env", (size_t)0, 0u, &env_value),
                   "dotenv search rejects empty key");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_env_get_discord_token_auto(0u, NULL),
                   "automatic Discord token lookup rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_env_get_discord_token_auto(DC_ENV_FLAG_REQUIRE_PRIVATE_FILE, NULL),
                   "automatic Discord token lookup rejects null output with flags");
    dc_env_secure_clear_string(&env_value);
    TEST_ASSERT_EQ((size_t)0, dc_string_length(&env_value), "secure clear resets env string length");
    TEST_ASSERT_STR_EQ("", dc_string_cstr(&env_value), "secure clear resets env string text");
    dc_env_secure_clear_string(NULL);
    dc_string_free(&env_value);
    TEST_ASSERT(1, "secure env clear is null-safe");
}

static void test_json_document_and_getters_extended(void) {
    dc_json_doc_t doc = {0};
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_parse(NULL, &doc),
                   "JSON parse rejects null text");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_parse("{}", NULL),
                   "JSON parse rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_json_parse("", &doc),
                   "JSON parse rejects empty text");
    TEST_ASSERT_EQ(DC_ERROR_JSON, dc_json_parse("{", &doc),
                   "JSON parse rejects truncated object");
    TEST_ASSERT_NULL(doc.doc, "failed JSON parse clears document pointer");
    TEST_ASSERT_NULL(doc.root, "failed JSON parse clears root pointer");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_parse_relaxed(NULL, &doc),
                   "relaxed JSON parse rejects null text");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_parse_relaxed("{}", NULL),
                   "relaxed JSON parse rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_json_parse_relaxed("{/*comment*/\"a\":1,}", &doc),
                   "relaxed JSON accepts comments and trailing commas");
    dc_json_doc_free(&doc);
    TEST_ASSERT_EQ(DC_ERROR_JSON, dc_json_parse("{/*comment*/\"a\":1,}", &doc),
                   "strict JSON rejects comments and trailing commas");

    const char buffer_json[] = { '{', '"', 'x', '"', ':', '1', '}', 'X' };
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_parse_buffer(NULL, (size_t)1, &doc),
                   "JSON buffer parse rejects null data");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_parse_buffer(buffer_json, (size_t)7, NULL),
                   "JSON buffer parse rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_json_parse_buffer(buffer_json, (size_t)0, &doc),
                   "JSON buffer parse rejects zero length");
    TEST_ASSERT_EQ(DC_OK, dc_json_parse_buffer(buffer_json, (size_t)7, &doc),
                   "JSON buffer parse honors explicit non-NUL length");
    dc_json_doc_free(&doc);
    TEST_ASSERT_EQ(DC_ERROR_JSON, dc_json_parse_buffer(buffer_json, sizeof(buffer_json), &doc),
                   "JSON buffer parse rejects trailing non-whitespace byte");
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_parse_buffer_relaxed("[1,2,]", (size_t)6, &doc),
                   "relaxed JSON buffer accepts trailing comma");
    dc_json_doc_free(&doc);
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_parse_buffer_relaxed(NULL, (size_t)1, &doc),
                   "relaxed JSON buffer rejects null data");
    dc_json_doc_free(&doc);
    dc_json_doc_free(NULL);
    TEST_ASSERT(1, "JSON document free is repeatable and null-safe");

    const char* object_json =
        "{\"s\":\"text\",\"i\":-5,\"u\":18446744073709551615,\"b\":true,"
        "\"d\":1.25,\"o\":{},\"a\":[1],\"n\":null,\"sf\":\"18446744073709551615\","
        "\"sf0\":\"0\",\"bad_sf\":\"12x\",\"overflow_sf\":\"18446744073709551616\","
        "\"perm\":\"18446744073709551615\",\"bad_perm\":\"-1\"}";
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(object_json, &doc), "parse getter fixture object");

    const char* string_value = NULL;
    int64_t int_value = 0;
    uint64_t uint_value = 0;
    int bool_value = 0;
    double double_value = 0.0;
    yyjson_val* object_value = NULL;
    yyjson_val* array_value = NULL;
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_string(NULL, "s", &string_value),
                   "string getter rejects null object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_string(doc.root, NULL, &string_value),
                   "string getter rejects null key");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_string(doc.root, "s", NULL),
                   "string getter rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_string(doc.root, "s", &string_value), "string getter success");
    TEST_ASSERT_STR_EQ("text", string_value, "string getter value");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND, dc_json_get_string(doc.root, "missing", &string_value),
                   "string getter missing field");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT, dc_json_get_string(doc.root, "i", &string_value),
                   "string getter type mismatch");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_int64(NULL, "i", &int_value),
                   "int64 getter rejects null object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_int64(doc.root, NULL, &int_value),
                   "int64 getter rejects null key");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_int64(doc.root, "i", NULL),
                   "int64 getter rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_int64(doc.root, "i", &int_value), "int64 getter success");
    TEST_ASSERT_EQ((int64_t)-5, int_value, "int64 getter signed value");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT, dc_json_get_int64(doc.root, "d", &int_value),
                   "int64 getter rejects floating number");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_uint64(NULL, "u", &uint_value),
                   "uint64 getter rejects null object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_uint64(doc.root, NULL, &uint_value),
                   "uint64 getter rejects null key");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_uint64(doc.root, "u", NULL),
                   "uint64 getter rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_uint64(doc.root, "u", &uint_value), "uint64 getter success");
    TEST_ASSERT_EQ(UINT64_MAX, uint_value, "uint64 getter maximum value");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT, dc_json_get_uint64(doc.root, "i", &uint_value),
                   "uint64 getter rejects negative integer");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_bool(NULL, "b", &bool_value),
                   "bool getter rejects null object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_bool(doc.root, NULL, &bool_value),
                   "bool getter rejects null key");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_bool(doc.root, "b", NULL),
                   "bool getter rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_bool(doc.root, "b", &bool_value), "bool getter success");
    TEST_ASSERT_EQ(1, bool_value, "bool getter normalizes true");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT, dc_json_get_bool(doc.root, "u", &bool_value),
                   "bool getter rejects integer");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_double(NULL, "d", &double_value),
                   "double getter rejects null object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_double(doc.root, NULL, &double_value),
                   "double getter rejects null key");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_double(doc.root, "d", NULL),
                   "double getter rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_double(doc.root, "d", &double_value), "double getter success");
    TEST_ASSERT(double_value > 1.24 && double_value < 1.26, "double getter value");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_double(doc.root, "i", &double_value),
                   "double getter accepts integral JSON number");
    TEST_ASSERT(double_value == -5.0, "double getter converts integral number");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_object(NULL, "o", &object_value),
                   "object getter rejects null object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_object(doc.root, NULL, &object_value),
                   "object getter rejects null key");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_object(doc.root, "o", NULL),
                   "object getter rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_object(doc.root, "o", &object_value), "object getter success");
    TEST_ASSERT(yyjson_is_obj(object_value), "object getter returns object");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT, dc_json_get_object(doc.root, "a", &object_value),
                   "object getter rejects array");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_array(NULL, "a", &array_value),
                   "array getter rejects null object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_array(doc.root, NULL, &array_value),
                   "array getter rejects null key");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_array(doc.root, "a", NULL),
                   "array getter rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_array(doc.root, "a", &array_value), "array getter success");
    TEST_ASSERT_EQ((size_t)1, yyjson_arr_size(array_value), "array getter value size");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT, dc_json_get_array(doc.root, "o", &array_value),
                   "array getter rejects object");

    yyjson_val* array_root = yyjson_obj_get(doc.root, "a");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT, dc_json_get_string(array_root, "s", &string_value),
                   "required getter rejects non-object root");

    string_value = NULL;
    TEST_ASSERT_EQ(DC_OK, dc_json_get_string_opt(doc.root, "s", &string_value, "default"),
                   "optional string present");
    TEST_ASSERT_STR_EQ("text", string_value, "optional string present value");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_string_opt(doc.root, "n", &string_value, "default"),
                   "optional string null uses default");
    TEST_ASSERT_STR_EQ("default", string_value, "optional string null default value");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_string_opt(doc.root, "missing", &string_value, NULL),
                   "optional string permits null default");
    TEST_ASSERT_NULL(string_value, "optional string null default remains null");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_string_opt(doc.root, "s", NULL, "x"),
                   "optional string rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   dc_json_get_string_opt(doc.root, "i", &string_value, "x"),
                   "optional string type mismatch");

    TEST_ASSERT_EQ(DC_OK, dc_json_get_int64_opt(doc.root, "i", &int_value, (int64_t)11),
                   "optional int64 present");
    TEST_ASSERT_EQ((int64_t)-5, int_value, "optional int64 present value");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_int64_opt(doc.root, "n", &int_value, (int64_t)11),
                   "optional int64 null default");
    TEST_ASSERT_EQ((int64_t)11, int_value, "optional int64 default value");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_int64_opt(doc.root, "i", NULL, (int64_t)0),
                   "optional int64 rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_uint64_opt(doc.root, "u", &uint_value, (uint64_t)11),
                   "optional uint64 present");
    TEST_ASSERT_EQ(UINT64_MAX, uint_value, "optional uint64 present value");
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_get_uint64_opt(doc.root, "missing", &uint_value, (uint64_t)11),
                   "optional uint64 missing default");
    TEST_ASSERT_EQ((uint64_t)11, uint_value, "optional uint64 default value");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_get_uint64_opt(doc.root, "u", NULL, (uint64_t)0),
                   "optional uint64 rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_bool_opt(doc.root, "b", &bool_value, 0),
                   "optional bool present");
    TEST_ASSERT_EQ(1, bool_value, "optional bool present value");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_bool_opt(doc.root, "n", &bool_value, -7),
                   "optional bool null preserves caller default exactly");
    TEST_ASSERT_EQ(-7, bool_value, "optional bool default not normalized");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_bool_opt(doc.root, "b", NULL, 0),
                   "optional bool rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_double_opt(doc.root, "d", &double_value, 9.0),
                   "optional double present");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_double_opt(doc.root, "missing", &double_value, 9.0),
                   "optional double missing default");
    TEST_ASSERT(double_value == 9.0, "optional double default value");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_double_opt(doc.root, "d", NULL, 0.0),
                   "optional double rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_object_opt(doc.root, "o", &object_value),
                   "optional object present");
    TEST_ASSERT_NOT_NULL(object_value, "optional object present value");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_object_opt(doc.root, "n", &object_value),
                   "optional object null");
    TEST_ASSERT_NULL(object_value, "optional object null value");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_object_opt(doc.root, "o", NULL),
                   "optional object rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_array_opt(doc.root, "a", &array_value),
                   "optional array present");
    TEST_ASSERT_NOT_NULL(array_value, "optional array present value");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_array_opt(doc.root, "missing", &array_value),
                   "optional array missing");
    TEST_ASSERT_NULL(array_value, "optional array missing value");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_array_opt(doc.root, "a", NULL),
                   "optional array rejects null output");

    dc_optional_cstr_t optional_string = { 7, "old" };
    dc_nullable_cstr_t nullable_string = { 7, "old" };
    dc_optional_i64_t optional_i64 = { 7, 99 };
    dc_nullable_i64_t nullable_i64 = { 7, 99 };
    dc_optional_u64_t optional_u64 = { 7, 99u };
    dc_nullable_u64_t nullable_u64 = { 7, 99u };
    dc_optional_int_t optional_bool = { 7, 99 };
    dc_nullable_int_t nullable_bool = { 7, 99 };
    dc_optional_double_t optional_double = { 7, 99.0 };
    dc_nullable_double_t nullable_double = { 7, 99.0 };

    TEST_ASSERT_EQ(DC_OK, dc_json_get_string_optional(doc.root, "s", &optional_string),
                   "tri-state optional string present");
    TEST_ASSERT_EQ(1, optional_string.is_set, "tri-state optional string set flag");
    TEST_ASSERT_STR_EQ("text", optional_string.value, "tri-state optional string value");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_string_optional(doc.root, "missing", &optional_string),
                   "tri-state optional string missing");
    TEST_ASSERT_EQ(0, optional_string.is_set, "tri-state optional string missing flag");
    TEST_ASSERT_NULL(optional_string.value, "tri-state optional string missing clears value");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   dc_json_get_string_optional(doc.root, "n", &optional_string),
                   "tri-state optional string rejects explicit null");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_string_optional(doc.root, "s", NULL),
                   "tri-state optional string rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_string_nullable(doc.root, "n", &nullable_string),
                   "tri-state nullable string null");
    TEST_ASSERT_EQ(1, nullable_string.is_null, "tri-state nullable string null flag");
    TEST_ASSERT_NULL(nullable_string.value, "tri-state nullable string null clears value");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_string_nullable(doc.root, "s", &nullable_string),
                   "tri-state nullable string present");
    TEST_ASSERT_EQ(0, nullable_string.is_null, "tri-state nullable string present flag");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND,
                   dc_json_get_string_nullable(doc.root, "missing", &nullable_string),
                   "tri-state nullable string distinguishes missing");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_string_nullable(doc.root, "s", NULL),
                   "tri-state nullable string rejects null output");

    TEST_ASSERT_EQ(DC_OK, dc_json_get_int64_optional(doc.root, "i", &optional_i64),
                   "tri-state optional int64 present");
    TEST_ASSERT_EQ(1, optional_i64.is_set, "tri-state optional int64 set flag");
    TEST_ASSERT_EQ((int64_t)-5, optional_i64.value, "tri-state optional int64 value");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_int64_optional(doc.root, "missing", &optional_i64),
                   "tri-state optional int64 missing");
    TEST_ASSERT_EQ(0, optional_i64.is_set, "tri-state optional int64 missing flag");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   dc_json_get_int64_optional(doc.root, "n", &optional_i64),
                   "tri-state optional int64 rejects null");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_int64_optional(doc.root, "i", NULL),
                   "tri-state optional int64 rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_int64_nullable(doc.root, "n", &nullable_i64),
                   "tri-state nullable int64 null");
    TEST_ASSERT_EQ(1, nullable_i64.is_null, "tri-state nullable int64 null flag");
    TEST_ASSERT_EQ((int64_t)0, nullable_i64.value, "tri-state nullable int64 null clears value");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_int64_nullable(doc.root, "i", &nullable_i64),
                   "tri-state nullable int64 present");
    TEST_ASSERT_EQ(0, nullable_i64.is_null, "tri-state nullable int64 present flag");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND,
                   dc_json_get_int64_nullable(doc.root, "missing", &nullable_i64),
                   "tri-state nullable int64 distinguishes missing");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_int64_nullable(doc.root, "i", NULL),
                   "tri-state nullable int64 rejects null output");

    TEST_ASSERT_EQ(DC_OK, dc_json_get_uint64_optional(doc.root, "u", &optional_u64),
                   "tri-state optional uint64 present");
    TEST_ASSERT_EQ(1, optional_u64.is_set, "tri-state optional uint64 set flag");
    TEST_ASSERT_EQ(UINT64_MAX, optional_u64.value, "tri-state optional uint64 value");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_uint64_optional(doc.root, "missing", &optional_u64),
                   "tri-state optional uint64 missing");
    TEST_ASSERT_EQ(0, optional_u64.is_set, "tri-state optional uint64 missing flag");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   dc_json_get_uint64_optional(doc.root, "n", &optional_u64),
                   "tri-state optional uint64 rejects null");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_uint64_optional(doc.root, "u", NULL),
                   "tri-state optional uint64 rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_uint64_nullable(doc.root, "n", &nullable_u64),
                   "tri-state nullable uint64 null");
    TEST_ASSERT_EQ(1, nullable_u64.is_null, "tri-state nullable uint64 null flag");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_uint64_nullable(doc.root, "u", &nullable_u64),
                   "tri-state nullable uint64 present");
    TEST_ASSERT_EQ(0, nullable_u64.is_null, "tri-state nullable uint64 present flag");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND,
                   dc_json_get_uint64_nullable(doc.root, "missing", &nullable_u64),
                   "tri-state nullable uint64 distinguishes missing");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_uint64_nullable(doc.root, "u", NULL),
                   "tri-state nullable uint64 rejects null output");

    TEST_ASSERT_EQ(DC_OK, dc_json_get_bool_optional(doc.root, "b", &optional_bool),
                   "tri-state optional bool present");
    TEST_ASSERT_EQ(1, optional_bool.is_set, "tri-state optional bool set flag");
    TEST_ASSERT_EQ(1, optional_bool.value, "tri-state optional bool value");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_bool_optional(doc.root, "missing", &optional_bool),
                   "tri-state optional bool missing");
    TEST_ASSERT_EQ(0, optional_bool.is_set, "tri-state optional bool missing flag");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   dc_json_get_bool_optional(doc.root, "n", &optional_bool),
                   "tri-state optional bool rejects null");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_bool_optional(doc.root, "b", NULL),
                   "tri-state optional bool rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_bool_nullable(doc.root, "n", &nullable_bool),
                   "tri-state nullable bool null");
    TEST_ASSERT_EQ(1, nullable_bool.is_null, "tri-state nullable bool null flag");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_bool_nullable(doc.root, "b", &nullable_bool),
                   "tri-state nullable bool present");
    TEST_ASSERT_EQ(0, nullable_bool.is_null, "tri-state nullable bool present flag");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND,
                   dc_json_get_bool_nullable(doc.root, "missing", &nullable_bool),
                   "tri-state nullable bool distinguishes missing");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_bool_nullable(doc.root, "b", NULL),
                   "tri-state nullable bool rejects null output");

    TEST_ASSERT_EQ(DC_OK, dc_json_get_double_optional(doc.root, "d", &optional_double),
                   "tri-state optional double present");
    TEST_ASSERT_EQ(1, optional_double.is_set, "tri-state optional double set flag");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_double_optional(doc.root, "missing", &optional_double),
                   "tri-state optional double missing");
    TEST_ASSERT_EQ(0, optional_double.is_set, "tri-state optional double missing flag");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   dc_json_get_double_optional(doc.root, "n", &optional_double),
                   "tri-state optional double rejects null");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_double_optional(doc.root, "d", NULL),
                   "tri-state optional double rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_double_nullable(doc.root, "n", &nullable_double),
                   "tri-state nullable double null");
    TEST_ASSERT_EQ(1, nullable_double.is_null, "tri-state nullable double null flag");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_double_nullable(doc.root, "d", &nullable_double),
                   "tri-state nullable double present");
    TEST_ASSERT_EQ(0, nullable_double.is_null, "tri-state nullable double present flag");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND,
                   dc_json_get_double_nullable(doc.root, "missing", &nullable_double),
                   "tri-state nullable double distinguishes missing");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_double_nullable(doc.root, "d", NULL),
                   "tri-state nullable double rejects null output");

    TEST_ASSERT_EQ(DC_OK, dc_json_get_snowflake(doc.root, "sf", &uint_value),
                   "snowflake JSON getter maximum success");
    TEST_ASSERT_EQ(UINT64_MAX, uint_value, "snowflake JSON getter maximum value");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_snowflake(doc.root, "sf0", &uint_value),
                   "snowflake JSON getter currently accepts zero representation");
    TEST_ASSERT_EQ((uint64_t)0, uint_value, "snowflake JSON zero value");
    TEST_ASSERT_EQ(DC_ERROR_PARSE_ERROR,
                   dc_json_get_snowflake(doc.root, "bad_sf", &uint_value),
                   "snowflake JSON getter rejects nondigit");
    TEST_ASSERT_EQ(DC_ERROR_PARSE_ERROR,
                   dc_json_get_snowflake(doc.root, "overflow_sf", &uint_value),
                   "snowflake JSON getter rejects overflow");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_snowflake(doc.root, "sf", NULL),
                   "snowflake JSON getter rejects null output");
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_get_snowflake_opt(doc.root, "n", &uint_value, (uint64_t)77),
                   "optional snowflake null default");
    TEST_ASSERT_EQ((uint64_t)77, uint_value, "optional snowflake default value");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_get_snowflake_opt(doc.root, "sf", NULL, (uint64_t)0),
                   "optional snowflake rejects null output");
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_get_snowflake_optional(doc.root, "sf", &optional_u64),
                   "tri-state optional snowflake present");
    TEST_ASSERT_EQ(1, optional_u64.is_set, "tri-state optional snowflake set flag");
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_get_snowflake_optional(doc.root, "missing", &optional_u64),
                   "tri-state optional snowflake missing");
    TEST_ASSERT_EQ(0, optional_u64.is_set, "tri-state optional snowflake missing flag");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   dc_json_get_snowflake_optional(doc.root, "n", &optional_u64),
                   "tri-state optional snowflake rejects null");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_get_snowflake_optional(doc.root, "sf", NULL),
                   "tri-state optional snowflake rejects null output");
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_get_snowflake_nullable(doc.root, "n", &nullable_u64),
                   "tri-state nullable snowflake null");
    TEST_ASSERT_EQ(1, nullable_u64.is_null, "tri-state nullable snowflake null flag");
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_get_snowflake_nullable(doc.root, "sf", &nullable_u64),
                   "tri-state nullable snowflake present");
    TEST_ASSERT_EQ(0, nullable_u64.is_null, "tri-state nullable snowflake present flag");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND,
                   dc_json_get_snowflake_nullable(doc.root, "missing", &nullable_u64),
                   "tri-state nullable snowflake distinguishes missing");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_get_snowflake_nullable(doc.root, "sf", NULL),
                   "tri-state nullable snowflake rejects null output");

    TEST_ASSERT_EQ(DC_OK, dc_json_get_permission(doc.root, "perm", &uint_value),
                   "permission JSON getter maximum success");
    TEST_ASSERT_EQ(UINT64_MAX, uint_value, "permission JSON getter maximum value");
    TEST_ASSERT_EQ(DC_ERROR_PARSE_ERROR,
                   dc_json_get_permission(doc.root, "bad_perm", &uint_value),
                   "permission JSON getter rejects sign");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_get_permission(doc.root, "perm", NULL),
                   "permission JSON getter rejects null output");
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_get_permission_opt(doc.root, "missing", &uint_value, (uint64_t)123),
                   "optional permission missing default");
    TEST_ASSERT_EQ((uint64_t)123, uint_value, "optional permission default value");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_get_permission_opt(doc.root, "perm", NULL, (uint64_t)0),
                   "optional permission rejects null output");

    dc_string_t written;
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&written), "initialize immutable JSON write output");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_write_value_to_string(NULL, 0u, &written),
                   "immutable JSON writer rejects null value");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_write_value_to_string(doc.root, 0u, NULL),
                   "immutable JSON writer rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_json_write_value_to_string(doc.root, 0u, &written),
                   "immutable JSON writer success");
    dc_json_doc_t roundtrip = {0};
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(dc_string_cstr(&written), &roundtrip),
                   "immutable JSON writer output reparses");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_string(roundtrip.root, "s", &string_value),
                   "immutable JSON roundtrip field available");
    TEST_ASSERT_STR_EQ("text", string_value, "immutable JSON roundtrip field value");
    dc_json_doc_free(&roundtrip);
    dc_string_free(&written);
    dc_json_doc_free(&doc);
}

static void test_json_mutable_extended(void) {
    dc_json_mut_doc_t mut = {0};
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_mut_doc_create(NULL),
                   "mutable JSON create rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_create(&mut), "mutable JSON create succeeds");
    TEST_ASSERT_NOT_NULL(mut.doc, "mutable JSON create stores document");
    TEST_ASSERT_NOT_NULL(mut.root, "mutable JSON create stores object root");
    TEST_ASSERT(yyjson_mut_is_obj(mut.root), "mutable JSON root is object");

    TEST_ASSERT_NULL(dc_json_mut_create_object(NULL), "mutable object builder rejects null wrapper");
    TEST_ASSERT_NULL(dc_json_mut_create_array(NULL), "mutable array builder rejects null wrapper");
    dc_json_mut_doc_t missing_doc = {0};
    TEST_ASSERT_NULL(dc_json_mut_create_object(&missing_doc),
                     "mutable object builder rejects wrapper without yyjson doc");
    TEST_ASSERT_NULL(dc_json_mut_create_array(&missing_doc),
                     "mutable array builder rejects wrapper without yyjson doc");
    yyjson_mut_val* object = dc_json_mut_create_object(&mut);
    yyjson_mut_val* array = dc_json_mut_create_array(&mut);
    TEST_ASSERT_NOT_NULL(object, "mutable object builder succeeds");
    TEST_ASSERT_NOT_NULL(array, "mutable array builder succeeds");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_set_string(NULL, mut.root, "s", "x"),
                   "mutable string setter rejects null wrapper");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_set_string(&missing_doc, mut.root, "s", "x"),
                   "mutable string setter rejects missing yyjson doc");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_set_string(&mut, NULL, "s", "x"),
                   "mutable string setter rejects null object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_set_string(&mut, mut.root, NULL, "x"),
                   "mutable string setter rejects null key");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_set_string(&mut, mut.root, "s", NULL),
                   "mutable string setter rejects null value");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_json_mut_set_string(&mut, array, "s", "x"),
                   "mutable string setter requires object target");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_set_string(&mut, mut.root, "s", "text"),
                   "mutable string setter success");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_set_string(&mut, mut.root, "empty", ""),
                   "mutable string setter accepts empty string");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_set_int64(NULL, mut.root, "i", (int64_t)0),
                   "mutable int64 setter rejects null wrapper");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_set_int64(&mut, NULL, "i", (int64_t)0),
                   "mutable int64 setter rejects null object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_set_int64(&mut, mut.root, NULL, (int64_t)0),
                   "mutable int64 setter rejects null key");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_json_mut_set_int64(&mut, array, "i", (int64_t)0),
                   "mutable int64 setter requires object target");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_set_int64(&mut, mut.root, "i_min", INT64_MIN),
                   "mutable int64 setter accepts minimum");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_set_int64(&mut, mut.root, "i_max", INT64_MAX),
                   "mutable int64 setter accepts maximum");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_set_uint64(NULL, mut.root, "u", (uint64_t)0),
                   "mutable uint64 setter rejects null wrapper");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_set_uint64(&mut, NULL, "u", (uint64_t)0),
                   "mutable uint64 setter rejects null object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_set_uint64(&mut, mut.root, NULL, (uint64_t)0),
                   "mutable uint64 setter rejects null key");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_json_mut_set_uint64(&mut, array, "u", (uint64_t)0),
                   "mutable uint64 setter requires object target");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_set_uint64(&mut, mut.root, "u", UINT64_MAX),
                   "mutable uint64 setter accepts maximum");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_set_bool(NULL, mut.root, "b", 1),
                   "mutable bool setter rejects null wrapper");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_set_bool(&mut, NULL, "b", 1),
                   "mutable bool setter rejects null object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_set_bool(&mut, mut.root, NULL, 1),
                   "mutable bool setter rejects null key");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_json_mut_set_bool(&mut, array, "b", 1),
                   "mutable bool setter requires object target");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_set_bool(&mut, mut.root, "true", -1),
                   "mutable bool setter normalizes nonzero true");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_set_bool(&mut, mut.root, "false", 0),
                   "mutable bool setter writes false");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_set_null(NULL, mut.root, "n"),
                   "mutable null setter rejects null wrapper");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_set_null(&mut, NULL, "n"),
                   "mutable null setter rejects null object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_set_null(&mut, mut.root, NULL),
                   "mutable null setter rejects null key");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_json_mut_set_null(&mut, array, "n"),
                   "mutable null setter requires object target");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_set_null(&mut, mut.root, "n"),
                   "mutable null setter success");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_set_snowflake(NULL, mut.root, "sf", (uint64_t)1),
                   "mutable snowflake setter rejects null wrapper");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_set_snowflake(&mut, NULL, "sf", (uint64_t)1),
                   "mutable snowflake setter rejects null object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_set_snowflake(&mut, mut.root, NULL, (uint64_t)1),
                   "mutable snowflake setter rejects null key");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_json_mut_set_snowflake(&mut, array, "sf", (uint64_t)1),
                   "mutable snowflake setter requires object target");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_set_snowflake(&mut, mut.root, "sf", UINT64_MAX),
                   "mutable snowflake setter accepts maximum");
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_mut_set_snowflake(&mut, mut.root, "sf_zero", (uint64_t)0),
                   "mutable snowflake setter currently accepts zero");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_set_permission(NULL, mut.root, "perm", (uint64_t)1),
                   "mutable permission setter rejects null wrapper");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_set_permission(&mut, NULL, "perm", (uint64_t)1),
                   "mutable permission setter rejects null object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_set_permission(&mut, mut.root, NULL, (uint64_t)1),
                   "mutable permission setter rejects null key");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_json_mut_set_permission(&mut, array, "perm", (uint64_t)1),
                   "mutable permission setter requires object target");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_set_permission(&mut, mut.root, "perm", UINT64_MAX),
                   "mutable permission setter accepts maximum");

    dc_allowed_mentions_t mentions;
    TEST_ASSERT_EQ(DC_OK, dc_allowed_mentions_init(&mentions),
                   "initialize mutable allowed-mentions fixture");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_add_allowed_mentions(NULL, mut.root, "am", &mentions),
                   "allowed-mentions builder rejects null wrapper");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_add_allowed_mentions(&mut, NULL, "am", &mentions),
                   "allowed-mentions builder rejects null object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_add_allowed_mentions(&mut, mut.root, NULL, &mentions),
                   "allowed-mentions builder rejects null key");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_add_allowed_mentions(&mut, mut.root, "am", NULL),
                   "allowed-mentions builder rejects null mentions");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_json_mut_add_allowed_mentions(&mut, array, "am", &mentions),
                   "allowed-mentions builder requires object target");
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_mut_add_allowed_mentions(&mut, mut.root, "omitted", &mentions),
                   "empty allowed-mentions builder is no-op");
    dc_allowed_mentions_set_parse(&mentions, 0, 0, 0);
    dc_allowed_mentions_set_replied_user(&mentions, 0);
    TEST_ASSERT_EQ(DC_OK, dc_allowed_mentions_add_user(&mentions, (dc_snowflake_t)1),
                   "add mutable allowed user fixture");
    TEST_ASSERT_EQ(DC_OK, dc_allowed_mentions_add_role(&mentions, (dc_snowflake_t)2),
                   "add mutable allowed role fixture");
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_mut_add_allowed_mentions(&mut, mut.root, "allowed_mentions", &mentions),
                   "allowed-mentions builder success");
    dc_allowed_mentions_free(&mentions);

    dc_attachment_descriptor_t attachment = {
        .id = UINT64_MAX,
        .filename = "file_name.png",
        .description = "description"
    };
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_add_attachments(NULL, mut.root, "attachments", &attachment, (size_t)1),
                   "attachments builder rejects null wrapper");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_add_attachments(&mut, NULL, "attachments", &attachment, (size_t)1),
                   "attachments builder rejects null object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_add_attachments(&mut, mut.root, NULL, &attachment, (size_t)1),
                   "attachments builder rejects null key");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_mut_add_attachments(&mut, mut.root, "attachments", NULL, (size_t)1),
                   "attachments builder rejects null nonempty array");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_json_mut_add_attachments(&mut, array, "attachments", &attachment, (size_t)1),
                   "attachments builder requires object target");
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_mut_add_attachments(&mut, mut.root, "none", NULL, (size_t)0),
                   "attachments builder omits null empty input");
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_mut_add_attachments(&mut, mut.root, "attachments", &attachment, (size_t)1),
                   "attachments builder success");

    dc_string_t json;
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&json), "initialize mutable JSON output");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_mut_doc_serialize(NULL, &json),
                   "mutable wrapper serializer rejects null wrapper");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_mut_doc_serialize(&mut, NULL),
                   "mutable wrapper serializer rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_json_mut_doc_serialize(&missing_doc, &json),
                   "mutable wrapper serializer rejects missing document");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_write_mut_doc_to_string(NULL, 0u, &json),
                   "mutable raw serializer rejects null document");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_write_mut_doc_to_string(mut.doc, 0u, NULL),
                   "mutable raw serializer rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_json_write_mut_doc_to_string(mut.doc, 0u, &json),
                   "mutable raw serializer success");

    dc_json_doc_t parsed = {0};
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(dc_string_cstr(&json), &parsed),
                   "mutable raw serializer output reparses");
    const char* string_value = NULL;
    int64_t int_value = 0;
    uint64_t uint_value = 0;
    int bool_value = 0;
    TEST_ASSERT_EQ(DC_OK, dc_json_get_string(parsed.root, "s", &string_value),
                   "mutable roundtrip string field");
    TEST_ASSERT_STR_EQ("text", string_value, "mutable roundtrip string value");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_int64(parsed.root, "i_min", &int_value),
                   "mutable roundtrip int64 field");
    TEST_ASSERT_EQ(INT64_MIN, int_value, "mutable roundtrip int64 minimum");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_uint64(parsed.root, "u", &uint_value),
                   "mutable roundtrip uint64 field");
    TEST_ASSERT_EQ(UINT64_MAX, uint_value, "mutable roundtrip uint64 maximum");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_bool(parsed.root, "true", &bool_value),
                   "mutable roundtrip bool field");
    TEST_ASSERT_EQ(1, bool_value, "mutable roundtrip bool true");
    TEST_ASSERT(yyjson_is_null(yyjson_obj_get(parsed.root, "n")), "mutable roundtrip null field");
    TEST_ASSERT_NULL(yyjson_obj_get(parsed.root, "omitted"),
                     "empty allowed mentions emitted no property");
    TEST_ASSERT_NULL(yyjson_obj_get(parsed.root, "none"),
                     "null empty attachments emitted no property");
    yyjson_val* attachments = yyjson_obj_get(parsed.root, "attachments");
    TEST_ASSERT(yyjson_is_arr(attachments), "mutable roundtrip attachments array");
    TEST_ASSERT_EQ((size_t)1, yyjson_arr_size(attachments), "mutable roundtrip attachment count");
    dc_json_doc_free(&parsed);

    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_serialize(&mut, &json),
                   "mutable pretty serializer success");
    TEST_ASSERT(strchr(dc_string_cstr(&json), '\n') != NULL,
                "mutable wrapper serializer uses pretty output");
    dc_string_free(&json);
    dc_json_mut_doc_free(&mut);
    TEST_ASSERT_NULL(mut.doc, "mutable JSON free clears document");
    TEST_ASSERT_NULL(mut.root, "mutable JSON free clears root");
    dc_json_mut_doc_free(&mut);
    dc_json_mut_doc_free(NULL);
    TEST_ASSERT(1, "mutable JSON free is repeatable and null-safe");
}

static void test_json_models_extended(void) {
    dc_json_doc_t array_doc = {0};
    TEST_ASSERT_EQ(DC_OK, dc_json_parse("[]", &array_doc), "parse non-object model fixture");

    dc_user_t user;
    dc_guild_t guild;
    dc_guild_member_t member;
    dc_role_t role;
    dc_channel_t channel;
    dc_message_t message;
    dc_component_t component;
    dc_channel_thread_member_t thread_member;
    dc_voice_state_t voice;
    dc_presence_t presence;
    dc_attachment_t attachment;
    dc_embed_t embed;
    memset(&user, 0, sizeof(user));
    memset(&guild, 0, sizeof(guild));
    memset(&member, 0, sizeof(member));
    memset(&role, 0, sizeof(role));
    memset(&channel, 0, sizeof(channel));
    memset(&message, 0, sizeof(message));
    memset(&component, 0, sizeof(component));
    memset(&thread_member, 0, sizeof(thread_member));
    memset(&voice, 0, sizeof(voice));
    memset(&presence, 0, sizeof(presence));
    memset(&attachment, 0, sizeof(attachment));
    memset(&embed, 0, sizeof(embed));

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_user_from_val(NULL, &user),
                   "user model parser rejects null value");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_user_from_val(array_doc.root, NULL),
                   "user model parser rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT, dc_json_model_user_from_val(array_doc.root, &user),
                   "user model parser requires object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_guild_from_val(NULL, &guild),
                   "guild model parser rejects null value");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_guild_from_val(array_doc.root, NULL),
                   "guild model parser rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT, dc_json_model_guild_from_val(array_doc.root, &guild),
                   "guild model parser requires object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_guild_member_from_val(NULL, &member),
                   "guild-member model parser rejects null value");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_guild_member_from_val(array_doc.root, NULL),
                   "guild-member model parser rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   dc_json_model_guild_member_from_val(array_doc.root, &member),
                   "guild-member model parser requires object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_role_from_val(NULL, &role),
                   "role model parser rejects null value");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_role_from_val(array_doc.root, NULL),
                   "role model parser rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT, dc_json_model_role_from_val(array_doc.root, &role),
                   "role model parser requires object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_channel_from_val(NULL, &channel),
                   "channel model parser rejects null value");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_channel_from_val(array_doc.root, NULL),
                   "channel model parser rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT, dc_json_model_channel_from_val(array_doc.root, &channel),
                   "channel model parser requires object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_message_from_val(NULL, &message),
                   "message model parser rejects null value");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_message_from_val(array_doc.root, NULL),
                   "message model parser rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT, dc_json_model_message_from_val(array_doc.root, &message),
                   "message model parser requires object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_component_from_val(NULL, &component),
                   "component model parser rejects null value");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_component_from_val(array_doc.root, NULL),
                   "component model parser rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   dc_json_model_component_from_val(array_doc.root, &component),
                   "component model parser requires object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_thread_member_from_val(NULL, &thread_member),
                   "thread-member model parser rejects null value");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_model_thread_member_from_val(array_doc.root, NULL),
                   "thread-member model parser rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   dc_json_model_thread_member_from_val(array_doc.root, &thread_member),
                   "thread-member model parser requires object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_voice_state_from_val(NULL, &voice),
                   "voice-state model parser rejects null value");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_voice_state_from_val(array_doc.root, NULL),
                   "voice-state model parser rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   dc_json_model_voice_state_from_val(array_doc.root, &voice),
                   "voice-state model parser requires object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_presence_from_val(NULL, &presence),
                   "presence model parser rejects null value");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_presence_from_val(array_doc.root, NULL),
                   "presence model parser rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   dc_json_model_presence_from_val(array_doc.root, &presence),
                   "presence model parser requires object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_attachment_from_val(NULL, &attachment),
                   "attachment model parser rejects null value");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_attachment_from_val(array_doc.root, NULL),
                   "attachment model parser rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   dc_json_model_attachment_from_val(array_doc.root, &attachment),
                   "attachment model parser requires object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_embed_from_val(NULL, &embed),
                   "embed model parser rejects null value");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_embed_from_val(array_doc.root, NULL),
                   "embed model parser rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT, dc_json_model_embed_from_val(array_doc.root, &embed),
                   "embed model parser requires object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_mention_from_val(NULL, &member),
                   "mention model parser rejects null value");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_mention_from_val(array_doc.root, NULL),
                   "mention model parser rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT, dc_json_model_mention_from_val(array_doc.root, &member),
                   "mention model parser requires object");
    dc_json_doc_free(&array_doc);

    dc_json_doc_t doc = {0};
    TEST_ASSERT_EQ(DC_OK, dc_user_init(&user), "initialize direct user model");
    TEST_ASSERT_EQ(DC_OK, dc_json_parse("{\"id\":\"1\",\"username\":\"alice\",\"bot\":true}", &doc),
                   "parse direct user fixture");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_user_from_val(doc.root, &user),
                   "direct user model parser success");
    TEST_ASSERT_EQ((dc_snowflake_t)1, user.id, "direct user model ID");
    TEST_ASSERT_STR_EQ("alice", dc_string_cstr(&user.username), "direct user model username");
    TEST_ASSERT_EQ(1, user.bot, "direct user model bot flag");
    dc_json_doc_free(&doc);

    TEST_ASSERT_EQ(DC_OK, dc_guild_init(&guild), "initialize direct guild model");
    TEST_ASSERT_EQ(DC_OK, dc_json_parse("{\"id\":\"2\",\"name\":\"guild\"}", &doc),
                   "parse direct guild fixture");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_guild_from_val(doc.root, &guild),
                   "direct guild model parser success");
    TEST_ASSERT_EQ((dc_snowflake_t)2, guild.id, "direct guild model ID");
    TEST_ASSERT_STR_EQ("guild", dc_string_cstr(&guild.name), "direct guild model name");
    dc_json_doc_free(&doc);

    TEST_ASSERT_EQ(DC_OK, dc_guild_member_init(&member), "initialize direct guild-member model");
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_parse("{\"user\":{\"id\":\"3\",\"username\":\"bob\"},"
                                 "\"roles\":[\"9\"],\"joined_at\":\"2024-01-01T00:00:00Z\","
                                 "\"deaf\":false,\"mute\":true}", &doc),
                   "parse direct guild-member fixture");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_guild_member_from_val(doc.root, &member),
                   "direct guild-member model parser success");
    TEST_ASSERT_EQ(1, member.has_user, "direct guild-member has user");
    TEST_ASSERT_EQ((size_t)1, dc_vec_length(&member.roles), "direct guild-member role count");
    TEST_ASSERT_EQ(1, member.mute, "direct guild-member mute flag");
    dc_json_doc_free(&doc);

    TEST_ASSERT_EQ(DC_OK, dc_role_init(&role), "initialize direct role model");
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_parse("{\"id\":\"4\",\"name\":\"admin\",\"permissions\":\"8\"}", &doc),
                   "parse direct role fixture");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_role_from_val(doc.root, &role),
                   "direct role model parser success");
    TEST_ASSERT_EQ((dc_snowflake_t)4, role.id, "direct role model ID");
    TEST_ASSERT_EQ((uint64_t)8, role.permissions, "direct role model permissions");
    dc_json_doc_free(&doc);

    TEST_ASSERT_EQ(DC_OK, dc_channel_init(&channel), "initialize direct channel model");
    TEST_ASSERT_EQ(DC_OK, dc_json_parse("{\"id\":\"5\",\"type\":0,\"name\":\"general\"}", &doc),
                   "parse direct channel fixture");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_channel_from_val(doc.root, &channel),
                   "direct channel model parser success");
    TEST_ASSERT_EQ((dc_snowflake_t)5, channel.id, "direct channel model ID");
    TEST_ASSERT_STR_EQ("general", dc_string_cstr(&channel.name), "direct channel model name");
    dc_json_doc_free(&doc);

    TEST_ASSERT_EQ(DC_OK, dc_message_init(&message), "initialize direct message model");
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_parse("{\"id\":\"6\",\"channel_id\":\"5\","
                                 "\"author\":{\"id\":\"3\",\"username\":\"bob\"},"
                                 "\"content\":\"hello\",\"timestamp\":\"2024-01-01T00:00:00Z\","
                                 "\"edited_timestamp\":null,\"tts\":false,"
                                 "\"mention_everyone\":false,\"pinned\":false,\"type\":0}", &doc),
                   "parse direct message fixture");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_message_from_val(doc.root, &message),
                   "direct message model parser success");
    TEST_ASSERT_EQ((dc_snowflake_t)6, message.id, "direct message model ID");
    TEST_ASSERT_STR_EQ("hello", dc_string_cstr(&message.content), "direct message model content");
    dc_json_doc_free(&doc);

    TEST_ASSERT_EQ(DC_OK, dc_component_init(&component), "initialize direct component model");
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_parse("{\"type\":2,\"custom_id\":\"button\",\"style\":1,\"label\":\"Go\"}", &doc),
                   "parse direct component fixture");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_component_from_val(doc.root, &component),
                   "direct component model parser success");
    TEST_ASSERT_EQ((int)DC_COMPONENT_TYPE_BUTTON, (int)component.type, "direct component type");
    TEST_ASSERT_EQ(1, component.custom_id.is_set, "direct component custom ID set");
    TEST_ASSERT_STR_EQ("button", dc_string_cstr(&component.custom_id.value),
                       "direct component custom ID value");
    dc_json_doc_free(&doc);

    TEST_ASSERT_EQ(DC_OK, dc_channel_thread_member_init(&thread_member),
                   "initialize direct thread-member model");
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_parse("{\"id\":\"7\",\"user_id\":\"3\","
                                 "\"join_timestamp\":\"2024-01-01T00:00:00Z\",\"flags\":1}", &doc),
                   "parse direct thread-member fixture");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_thread_member_from_val(doc.root, &thread_member),
                   "direct thread-member model parser success");
    TEST_ASSERT_EQ(1, thread_member.id.is_set, "direct thread-member ID set");
    TEST_ASSERT_EQ((dc_snowflake_t)7, thread_member.id.value, "direct thread-member ID value");
    dc_json_doc_free(&doc);

    TEST_ASSERT_EQ(DC_OK, dc_voice_state_init(&voice), "initialize direct voice-state model");
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_parse("{\"channel_id\":\"5\",\"user_id\":\"3\",\"session_id\":\"s\","
                                 "\"deaf\":false,\"mute\":false,\"self_deaf\":false,"
                                 "\"self_mute\":true,\"self_stream\":false,\"self_video\":true,"
                                 "\"suppress\":false,\"request_to_speak_timestamp\":null}", &doc),
                   "parse direct voice-state fixture");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_voice_state_from_val(doc.root, &voice),
                   "direct voice-state model parser success");
    TEST_ASSERT_EQ((dc_snowflake_t)5, voice.channel_id, "direct voice-state channel ID");
    TEST_ASSERT_EQ(1, voice.self_mute, "direct voice-state self-mute flag");
    dc_json_doc_free(&doc);

    TEST_ASSERT_EQ(DC_OK, dc_presence_init(&presence), "initialize direct presence model");
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_parse("{\"user\":{\"id\":\"3\"},\"status\":\"idle\","
                                 "\"activities\":[],\"client_status\":{\"desktop\":\"idle\"}}", &doc),
                   "parse direct presence fixture");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_presence_from_val(doc.root, &presence),
                   "direct presence model parser success");
    TEST_ASSERT_EQ((dc_snowflake_t)3, presence.user_id, "direct presence user ID");
    TEST_ASSERT_EQ((int)DC_PRESENCE_STATUS_IDLE, (int)presence.status, "direct presence status");
    TEST_ASSERT_EQ(1, presence.has_activities, "direct presence activities captured");
    dc_json_doc_free(&doc);

    TEST_ASSERT_EQ(DC_OK, dc_attachment_init(&attachment), "initialize direct attachment model");
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_parse("{\"id\":\"8\",\"filename\":\"file.png\",\"description\":null,"
                                 "\"content_type\":\"image/png\",\"size\":12,"
                                 "\"url\":\"https://x\",\"proxy_url\":\"https://p\","
                                 "\"height\":10,\"width\":20,\"ephemeral\":true}", &doc),
                   "parse direct attachment fixture");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_attachment_from_val(doc.root, &attachment),
                   "direct attachment model parser success");
    TEST_ASSERT_EQ((dc_snowflake_t)8, attachment.id, "direct attachment model ID");
    TEST_ASSERT_EQ((size_t)12, attachment.size, "direct attachment size");
    TEST_ASSERT_EQ(1, attachment.ephemeral, "direct attachment ephemeral flag");
    dc_json_doc_free(&doc);

    TEST_ASSERT_EQ(DC_OK, dc_embed_init(&embed), "initialize direct embed model");
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_parse("{\"title\":\"Title\",\"description\":\"Body\","
                                 "\"color\":16711935,\"fields\":[{\"name\":\"n\","
                                 "\"value\":\"v\",\"inline\":true}]}", &doc),
                   "parse direct embed fixture");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_embed_from_val(doc.root, &embed),
                   "direct embed model parser success");
    TEST_ASSERT_EQ(0, embed.title.is_null, "direct embed title present");
    TEST_ASSERT_STR_EQ("Title", dc_string_cstr(&embed.title.value), "direct embed title value");
    TEST_ASSERT_EQ((size_t)1, dc_vec_length(&embed.fields), "direct embed field count");
    dc_json_doc_free(&doc);

    dc_guild_member_t mention;
    TEST_ASSERT_EQ(DC_OK, dc_guild_member_init(&mention), "initialize direct mention model");
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_parse("{\"id\":\"9\",\"username\":\"mentioned\","
                                 "\"member\":{\"nick\":\"nick\",\"roles\":[\"4\"]}}", &doc),
                   "parse direct mention fixture");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_mention_from_val(doc.root, &mention),
                   "direct mention model parser success");
    TEST_ASSERT_EQ(1, mention.has_user, "direct mention retains user");
    TEST_ASSERT_EQ((dc_snowflake_t)9, mention.user.id, "direct mention user ID");
    TEST_ASSERT_EQ((size_t)1, dc_vec_length(&mention.roles), "direct mention role count");
    dc_json_doc_free(&doc);

    dc_json_mut_doc_t mut = {0};
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_create(&mut), "create model serializer document");
    yyjson_mut_val* array = dc_json_mut_create_array(&mut);
    yyjson_mut_val* object = dc_json_mut_create_object(&mut);
    TEST_ASSERT_NOT_NULL(array, "create model serializer array target");
    TEST_ASSERT_NOT_NULL(object, "create model serializer object target");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_user_to_mut(NULL, object, &user),
                   "user serializer rejects null document");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_user_to_mut(&mut, NULL, &user),
                   "user serializer rejects null object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_user_to_mut(&mut, object, NULL),
                   "user serializer rejects null model");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_json_model_user_to_mut(&mut, array, &user),
                   "user serializer requires object target");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_user_to_mut(&mut, object, &user),
                   "user serializer success");

    object = dc_json_mut_create_object(&mut);
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_model_guild_member_to_mut(NULL, object, &member),
                   "guild-member serializer rejects null document");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_model_guild_member_to_mut(&mut, NULL, &member),
                   "guild-member serializer rejects null object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_model_guild_member_to_mut(&mut, object, NULL),
                   "guild-member serializer rejects null model");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_json_model_guild_member_to_mut(&mut, array, &member),
                   "guild-member serializer requires object target");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_guild_member_to_mut(&mut, object, &member),
                   "guild-member serializer success");

    object = dc_json_mut_create_object(&mut);
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_role_to_mut(NULL, object, &role),
                   "role serializer rejects null document");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_role_to_mut(&mut, NULL, &role),
                   "role serializer rejects null object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_role_to_mut(&mut, object, NULL),
                   "role serializer rejects null model");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_json_model_role_to_mut(&mut, array, &role),
                   "role serializer requires object target");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_role_to_mut(&mut, object, &role),
                   "role serializer success");

    object = dc_json_mut_create_object(&mut);
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_channel_to_mut(NULL, object, &channel),
                   "channel serializer rejects null document");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_channel_to_mut(&mut, NULL, &channel),
                   "channel serializer rejects null object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_channel_to_mut(&mut, object, NULL),
                   "channel serializer rejects null model");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_json_model_channel_to_mut(&mut, array, &channel),
                   "channel serializer requires object target");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_channel_to_mut(&mut, object, &channel),
                   "channel serializer success");

    object = dc_json_mut_create_object(&mut);
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_message_to_mut(NULL, object, &message),
                   "message serializer rejects null document");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_message_to_mut(&mut, NULL, &message),
                   "message serializer rejects null object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_json_model_message_to_mut(&mut, object, NULL),
                   "message serializer rejects null model");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_json_model_message_to_mut(&mut, array, &message),
                   "message serializer requires object target");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_message_to_mut(&mut, object, &message),
                   "message serializer success");

    object = dc_json_mut_create_object(&mut);
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_model_component_to_mut(NULL, object, &component),
                   "component serializer rejects null document");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_model_component_to_mut(&mut, NULL, &component),
                   "component serializer rejects null object");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_json_model_component_to_mut(&mut, object, NULL),
                   "component serializer rejects null model");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_json_model_component_to_mut(&mut, array, &component),
                   "component serializer requires object target");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_component_to_mut(&mut, object, &component),
                   "component serializer success");

    dc_json_mut_doc_free(&mut);
    dc_guild_member_free(&mention);
    dc_embed_free(&embed);
    dc_attachment_free(&attachment);
    dc_presence_free(&presence);
    dc_voice_state_free(&voice);
    dc_channel_thread_member_free(&thread_member);
    dc_component_free(&component);
    dc_message_free(&message);
    dc_channel_free(&channel);
    dc_role_free(&role);
    dc_guild_member_free(&member);
    dc_guild_free(&guild);
    dc_user_free(&user);
}

int main(void) {
    TEST_SUITE_BEGIN("Extended Core and JSON Contract Tests");

    test_status_log_optional_extended();
    test_alloc_extended();
    test_string_extended();
    test_vec_extended();
    test_snowflake_platform_extended();
    test_time_extended();
    test_format_mentions_assets_extended();
    test_cdn_data_uri_env_extended();
    test_json_document_and_getters_extended();
    test_json_mutable_extended();
    test_json_models_extended();

    TEST_SUITE_END("Extended Core and JSON Contract Tests");
}
