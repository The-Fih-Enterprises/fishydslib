/**
 * @file dc_snowflake.c
 * @brief High-performance Discord snowflake implementation (SWAR 8-byte decimal parse + 2-digit table format).
 */

#include "dc_snowflake.h"
#include "core/dc_platform.h"
#include <string.h>
#include <time.h>

#define DC_SNOWFLAKE_MAX_TIMESTAMP_OFFSET ((1ULL << 42) - 1ULL)

static const char DC_DIGIT_PAIRS[201] =
    "00010203040506070809"
    "10111213141516171819"
    "20212223242526272829"
    "30313233343536373839"
    "40414243444546474849"
    "50515253545556575859"
    "60616263646566676869"
    "70717273747576777879"
    "80818283848586878889"
    "90919293949596979899";

#if (defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__) || defined(_WIN32)
#define DC_SNOWFLAKE_SWAR_LE 1
#else
#define DC_SNOWFLAKE_SWAR_LE 0
#endif

#if DC_SNOWFLAKE_SWAR_LE
/**
 * @brief Parse 8 ASCII decimal digits in parallel using SWAR (formally verified in Snowflake.lean).
 */
static inline int dc_parse_8_digits_swar(const char* p, uint64_t* out) {
    uint64_t chunk = 0;
    memcpy(&chunk, p, sizeof(chunk));

    /* Exact borrow/carry-free ASCII digit check: every byte in 0x30..0x39. */
    if (((chunk & 0xF0F0F0F0F0F0F0F0ULL) != 0x3030303030303030ULL) ||
        (((chunk + 0x0606060606060606ULL) & 0xF0F0F0F0F0F0F0F0ULL) != 0x3030303030303030ULL)) {
        return 0;
    }

    uint64_t digits = chunk & 0x0F0F0F0F0F0F0F0FULL;
    uint64_t v = ((digits & 0x00FF00FF00FF00FFULL) * 10ULL) +
                 ((digits >> 8) & 0x00FF00FF00FF00FFULL);
    v = ((v & 0x0000FFFF0000FFFFULL) * 100ULL) +
        ((v >> 16) & 0x0000FFFF0000FFFFULL);
    v = ((v & 0x00000000FFFFFFFFULL) * 10000ULL) + (v >> 32);
    *out = v;
    return 1;
}
#endif

dc_status_t dc_snowflake_from_buffer(const char* data, size_t len, dc_snowflake_t* snowflake) {
    if (!data || !snowflake) return DC_ERROR_NULL_POINTER;
    if (len == 0) return DC_ERROR_PARSE_ERROR;

    uint64_t value = 0;
    size_t i = 0;

#if DC_SNOWFLAKE_SWAR_LE
    /* Most Discord snowflakes are 17-19 digits: parse 16 digits in 2 SWAR steps (~10 cycles total). */
    if (len >= 16u) {
        uint64_t hi = 0;
        uint64_t lo = 0;
        if (!dc_parse_8_digits_swar(data, &hi) || !dc_parse_8_digits_swar(data + 8u, &lo)) {
            return DC_ERROR_PARSE_ERROR;
        }
        value = hi * 100000000ULL + lo;
        i = 16u;
    } else if (len >= 8u) {
        if (!dc_parse_8_digits_swar(data, &value)) {
            return DC_ERROR_PARSE_ERROR;
        }
        i = 8u;
    }
#endif

    /* Remaining digits up to 19 cannot overflow uint64_t. */
    size_t fast_end = len <= 19u ? len : 19u;
    for (; i < fast_end; i++) {
        unsigned char d = (unsigned char)data[i] - (unsigned char)'0';
        if (d > 9u) return DC_ERROR_PARSE_ERROR;
        value = value * 10ULL + (uint64_t)d;
    }

    if (len > 19u) {
        for (; i < len; i++) {
            unsigned char d = (unsigned char)data[i] - (unsigned char)'0';
            if (d > 9u) return DC_ERROR_PARSE_ERROR;
            if (value > (UINT64_MAX - (uint64_t)d) / 10ULL) {
                return DC_ERROR_PARSE_ERROR;
            }
            value = value * 10ULL + (uint64_t)d;
        }
    }

    *snowflake = (dc_snowflake_t)value;
    return DC_OK;
}

dc_status_t dc_snowflake_from_string(const char* str, dc_snowflake_t* snowflake) {
    if (!str || !snowflake) return DC_ERROR_NULL_POINTER;
    return dc_snowflake_from_buffer(str, strlen(str), snowflake);
}

dc_status_t dc_snowflake_to_cstr(dc_snowflake_t snowflake, char* buffer, size_t buffer_size) {
    if (!buffer || buffer_size < 21u) return DC_ERROR_INVALID_PARAM;

    char tmp[24];
    char* end = tmp + sizeof(tmp);
    char* p = end;
    uint64_t v = (uint64_t)snowflake;

    while (v >= 100ULL) {
        uint64_t q = v / 100ULL;
        size_t r = (size_t)(v - q * 100ULL) * 2u;
        v = q;
        *--p = DC_DIGIT_PAIRS[r + 1u];
        *--p = DC_DIGIT_PAIRS[r];
    }

    if (v >= 10ULL) {
        size_t r = (size_t)v * 2u;
        *--p = DC_DIGIT_PAIRS[r + 1u];
        *--p = DC_DIGIT_PAIRS[r];
    } else {
        *--p = (char)('0' + (char)v);
    }

    size_t len = (size_t)(end - p);
    if (len + 1u > buffer_size) {
        return DC_ERROR_BUFFER_TOO_SMALL;
    }
    memcpy(buffer, p, len);
    buffer[len] = '\0';
    return DC_OK;
}

dc_status_t dc_snowflake_compose(uint64_t timestamp_ms, uint8_t worker_id,
                                 uint8_t process_id, uint16_t increment,
                                 dc_snowflake_t* snowflake) {
    if (!snowflake) return DC_ERROR_NULL_POINTER;
    if (worker_id > 31u || process_id > 31u || increment > 4095u) {
        return DC_ERROR_INVALID_PARAM;
    }
    if (timestamp_ms < DC_DISCORD_EPOCH) {
        return DC_ERROR_INVALID_PARAM;
    }
    uint64_t offset = timestamp_ms - DC_DISCORD_EPOCH;
    if (offset > DC_SNOWFLAKE_MAX_TIMESTAMP_OFFSET) {
        return DC_ERROR_INVALID_PARAM;
    }

    uint64_t timestamp_part = offset << 22;
    uint64_t worker_part = ((uint64_t)(worker_id & 0x1Fu)) << 17;
    uint64_t process_part = ((uint64_t)(process_id & 0x1Fu)) << 12;
    uint64_t inc_part = (uint64_t)(increment & 0xFFFu);

    *snowflake = (dc_snowflake_t)(timestamp_part | worker_part | process_part | inc_part);
    return DC_OK;
}

dc_status_t dc_snowflake_timestamp(dc_snowflake_t snowflake, uint64_t* timestamp) {
    if (!timestamp) return DC_ERROR_NULL_POINTER;
    *timestamp = (snowflake >> 22) + DC_DISCORD_EPOCH;
    return DC_OK;
}

int dc_snowflake_is_valid(dc_snowflake_t snowflake) {
    return snowflake != DC_SNOWFLAKE_NULL;
}

dc_status_t dc_snowflake_to_string(dc_snowflake_t snowflake, dc_string_t* str) {
    if (!str) return DC_ERROR_NULL_POINTER;
    char buf[24];
    dc_status_t status = dc_snowflake_to_cstr(snowflake, buf, sizeof(buf));
    if (status != DC_OK) return status;
    return dc_string_set_cstr(str, buf);
}

dc_status_t dc_snowflake_unix_timestamp(dc_snowflake_t snowflake, time_t* unix_timestamp) {
    if (!unix_timestamp) return DC_ERROR_NULL_POINTER;
    uint64_t ts_ms = 0;
    dc_status_t status = dc_snowflake_timestamp(snowflake, &ts_ms);
    if (status != DC_OK) return status;
    *unix_timestamp = (time_t)(ts_ms / 1000ULL);
    return DC_OK;
}

dc_status_t dc_snowflake_unix_timestamp_ms(dc_snowflake_t snowflake, uint64_t* unix_timestamp_ms) {
    if (!unix_timestamp_ms) return DC_ERROR_NULL_POINTER;
    return dc_snowflake_timestamp(snowflake, unix_timestamp_ms);
}

dc_status_t dc_snowflake_worker_id(dc_snowflake_t snowflake, uint8_t* worker_id) {
    if (!worker_id) return DC_ERROR_NULL_POINTER;
    *worker_id = (uint8_t)((snowflake & 0x3E0000ULL) >> 17);
    return DC_OK;
}

dc_status_t dc_snowflake_process_id(dc_snowflake_t snowflake, uint8_t* process_id) {
    if (!process_id) return DC_ERROR_NULL_POINTER;
    *process_id = (uint8_t)((snowflake & 0x1F000ULL) >> 12);
    return DC_OK;
}

dc_status_t dc_snowflake_increment(dc_snowflake_t snowflake, uint16_t* increment) {
    if (!increment) return DC_ERROR_NULL_POINTER;
    *increment = (uint16_t)(snowflake & 0xFFFULL);
    return DC_OK;
}

int dc_snowflake_compare(dc_snowflake_t a, dc_snowflake_t b) {
    return (a < b) ? -1 : (a > b) ? 1 : 0;
}

dc_status_t dc_snowflake_generate(uint8_t worker_id, uint8_t process_id,
                                  uint16_t increment, dc_snowflake_t* snowflake) {
    if (!snowflake) return DC_ERROR_NULL_POINTER;
    if (worker_id > 31u || process_id > 31u || increment > 4095u) {
        return DC_ERROR_INVALID_PARAM;
    }

    uint64_t now_ms = 0;
    if (!dc_platform_now_epoch_ms(&now_ms)) {
        return DC_ERROR_UNKNOWN;
    }
    return dc_snowflake_compose(now_ms, worker_id, process_id, increment, snowflake);
}
