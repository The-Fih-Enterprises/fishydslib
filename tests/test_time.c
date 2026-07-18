/**
 * @file test_time.c
 * @brief Time tests (placeholder)
 */

#include "test_utils.h"
#include "core/dc_time.h"
#include <limits.h>
#include <stdint.h>
#include <string.h>

#define TEST_ISO8601_MAX_UNIX_SECONDS UINT64_C(253402300799)
#define TEST_ISO8601_MAX_UNIX_MS UINT64_C(253402300799999)

static time_t test_time_t_max_value(void) {
    _Static_assert(sizeof(time_t) <= sizeof(uintmax_t),
                   "the test requires an integer time_t no wider than uintmax_t");
    const unsigned int uintmax_bits = (unsigned int)(sizeof(uintmax_t) * CHAR_BIT);
    const unsigned int time_bits = (unsigned int)(sizeof(time_t) * CHAR_BIT);
    uintmax_t value = UINTMAX_MAX;
    if (time_bits < uintmax_bits) value >>= uintmax_bits - time_bits;
    if ((time_t)-1 < (time_t)0) value >>= 1;
    return (time_t)value;
}

int test_time_main(void) {
    TEST_SUITE_BEGIN("Time Tests");

    dc_iso8601_t ts;
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_parse("2023-01-01T12:34:56.789Z", &ts), "parse utc");
    TEST_ASSERT_EQ(2023, ts.year, "year");
    TEST_ASSERT_EQ(1, ts.month, "month");
    TEST_ASSERT_EQ(1, ts.day, "day");
    TEST_ASSERT_EQ(12, ts.hour, "hour");
    TEST_ASSERT_EQ(34, ts.minute, "minute");
    TEST_ASSERT_EQ(56, ts.second, "second");
    TEST_ASSERT_EQ(789, ts.millisecond, "millisecond");
    TEST_ASSERT_EQ(1, ts.is_utc, "is utc");
    TEST_ASSERT_EQ(0, ts.utc_offset_minutes, "offset");

    char buf[64];
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_format_cstr(&ts, buf, sizeof(buf)), "format utc");
    TEST_ASSERT_STR_EQ("2023-01-01T12:34:56.789Z", buf, "roundtrip utc");

    uint64_t ms = 0;
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_to_unix_ms(&ts, &ms), "to unix ms");
    TEST_ASSERT_EQ((uint64_t)1672576496789ULL, ms, "unix ms value");

    dc_iso8601_t ts_from;
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_from_unix_ms(1672576496789ULL, &ts_from), "from unix ms");
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_format_cstr(&ts_from, buf, sizeof(buf)), "format from unix");
    TEST_ASSERT_STR_EQ("2023-01-01T12:34:56.789Z", buf, "format from unix value");

    TEST_ASSERT_EQ(DC_OK, dc_iso8601_parse("2023-01-01T12:34:56+02:30", &ts), "parse offset");
    TEST_ASSERT_EQ(150, ts.utc_offset_minutes, "offset minutes");
    TEST_ASSERT_EQ(0, ts.is_utc, "is not utc");
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_format_cstr(&ts, buf, sizeof(buf)), "format offset");
    TEST_ASSERT_STR_EQ("2023-01-01T12:34:56+02:30", buf, "roundtrip offset");
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_to_unix_ms(&ts, &ms), "offset to unix ms");
    TEST_ASSERT_EQ((uint64_t)1672567496000ULL, ms, "offset unix ms value");

    dc_iso8601_t invalid = { .year = 2023, .month = 13, .day = 1, .hour = 0, .minute = 0, .second = 0, .millisecond = 0, .utc_offset_minutes = 0, .is_utc = 1 };
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_iso8601_validate(&invalid), "invalid month");

    dc_iso8601_t utc_invariant = {
        .year = 2024, .month = 1, .day = 1, .hour = 0, .minute = 0,
        .second = 0, .millisecond = 0, .utc_offset_minutes = 0, .is_utc = 1
    };
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_validate(&utc_invariant), "UTC invariant valid state");
    utc_invariant.is_utc = -1;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_iso8601_validate(&utc_invariant),
                   "UTC flag rejects minus one");
    utc_invariant.is_utc = 2;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_iso8601_validate(&utc_invariant),
                   "UTC flag rejects two");
    utc_invariant.is_utc = 0;
    utc_invariant.utc_offset_minutes = 60;
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_validate(&utc_invariant),
                   "numeric timezone permits nonzero offset");
    utc_invariant.utc_offset_minutes = 0;
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_validate(&utc_invariant),
                   "numeric timezone permits zero offset");
    utc_invariant.is_utc = 1;
    utc_invariant.utc_offset_minutes = 60;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_iso8601_validate(&utc_invariant),
                   "UTC timestamp rejects positive offset");
    utc_invariant.utc_offset_minutes = -60;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_iso8601_validate(&utc_invariant),
                   "UTC timestamp rejects negative offset");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_iso8601_format_cstr(&utc_invariant, buf, sizeof(buf)),
                   "formatting propagates UTC invariant failure");
    TEST_ASSERT_EQ(0, dc_iso8601_compare(&utc_invariant, &ts_from),
                   "comparison propagates invalid UTC state as documented error value");

    static const char* valid_offsets[] = {
        "2024-01-01T00:00:00+00:00", "2024-01-01T00:00:00+12:59",
        "2024-01-01T00:00:00-00:00", "2024-01-01T00:00:00-12:59",
        "2024-01-01T00:00:00+14:00", "2024-01-01T00:00:00-14:00"
    };
    for (size_t i = 0; i < sizeof(valid_offsets) / sizeof(valid_offsets[0]); i++) {
        TEST_ASSERT_EQ(DC_OK, dc_iso8601_parse(valid_offsets[i], &ts),
                       "parser accepts bounded numeric timezone");
    }
    static const char* invalid_offsets[] = {
        "2024-01-01T00:00:00+12:60", "2024-01-01T00:00:00+12:99",
        "2024-01-01T00:00:00-12:60", "2024-01-01T00:00:00-12:99",
        "2024-01-01T00:00:00+14:01", "2024-01-01T00:00:00-14:01",
        "2024-01-01T00:00:00+", "2024-01-01T00:00:00+1:00",
        "2024-01-01T00:00:00+12:", "2024-01-01T00:00:00+12:0",
        "2024-01-01T00:00:00+1200"
    };
    for (size_t i = 0; i < sizeof(invalid_offsets) / sizeof(invalid_offsets[0]); i++) {
        TEST_ASSERT(dc_iso8601_parse(invalid_offsets[i], &ts) != DC_OK,
                    "parser rejects malformed or out-of-range numeric timezone");
    }

    dc_iso8601_t sentinel = {
        .year = 2001, .month = 2, .day = 3, .hour = 4, .minute = 5,
        .second = 6, .millisecond = 7, .utc_offset_minutes = 0, .is_utc = 1
    };
    dc_iso8601_t result = sentinel;
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_from_unix_ms(UINT64_C(0), &result),
                   "Unix millisecond epoch boundary succeeds");
    TEST_ASSERT_EQ(1970, result.year, "Unix millisecond epoch boundary year");
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_from_unix_ms(TEST_ISO8601_MAX_UNIX_MS, &result),
                   "maximum year-9999 millisecond succeeds");
    TEST_ASSERT_EQ(9999, result.year, "maximum millisecond year");
    TEST_ASSERT_EQ(12, result.month, "maximum millisecond month");
    TEST_ASSERT_EQ(31, result.day, "maximum millisecond day");
    TEST_ASSERT_EQ(999, result.millisecond, "maximum millisecond remainder");

    static const uint64_t invalid_unix_ms[] = {
        TEST_ISO8601_MAX_UNIX_MS + UINT64_C(1),
        (uint64_t)INT64_MAX,
        (uint64_t)INT64_MAX + UINT64_C(1),
        UINT64_MAX
    };
    for (size_t i = 0; i < sizeof(invalid_unix_ms) / sizeof(invalid_unix_ms[0]); i++) {
        result = sentinel;
        TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                       dc_iso8601_from_unix_ms(invalid_unix_ms[i], &result),
                       "oversized Unix millisecond value is rejected");
        TEST_ASSERT_EQ(0, memcmp(&sentinel, &result, sizeof(result)),
                       "failed Unix millisecond conversion preserves output");
    }

    time_t max_time_t = test_time_t_max_value();
    result = sentinel;
    dc_status_t max_time_status = dc_iso8601_from_unix(max_time_t, &result);
    if ((uintmax_t)max_time_t <= (uintmax_t)TEST_ISO8601_MAX_UNIX_SECONDS) {
        TEST_ASSERT_EQ(DC_OK, max_time_status, "maximum narrow time_t is representable");
    } else {
        TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, max_time_status,
                       "maximum wide time_t exceeds year 9999");
        TEST_ASSERT_EQ(0, memcmp(&sentinel, &result, sizeof(result)),
                       "failed time_t conversion preserves output");
    }

    dc_iso8601_t epoch = {
        .year = 1970, .month = 1, .day = 1, .hour = 0, .minute = 0,
        .second = 0, .millisecond = 0, .utc_offset_minutes = 0, .is_utc = 1
    };
    dc_iso8601_t before = epoch;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_iso8601_add_seconds(&epoch, INT64_MAX),
                   "INT64_MAX seconds is rejected without overflow");
    TEST_ASSERT_EQ(0, memcmp(&before, &epoch, sizeof(epoch)),
                   "failed maximum-second addition preserves timestamp");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_iso8601_add_seconds(&epoch, INT64_MIN),
                   "INT64_MIN seconds is rejected without overflow");
    TEST_ASSERT_EQ(0, memcmp(&before, &epoch, sizeof(epoch)),
                   "failed minimum-second addition preserves timestamp");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_iso8601_add_milliseconds(&epoch, INT64_MAX),
                   "INT64_MAX milliseconds is rejected without overflow");
    TEST_ASSERT_EQ(0, memcmp(&before, &epoch, sizeof(epoch)),
                   "failed maximum-millisecond addition preserves timestamp");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_iso8601_add_milliseconds(&epoch, INT64_MIN),
                   "INT64_MIN milliseconds is rejected without overflow");
    TEST_ASSERT_EQ(0, memcmp(&before, &epoch, sizeof(epoch)),
                   "failed minimum-millisecond addition preserves timestamp");

    TEST_ASSERT_EQ(DC_OK,
                   dc_iso8601_add_milliseconds(&epoch,
                                               (int64_t)TEST_ISO8601_MAX_UNIX_MS),
                   "exact positive millisecond boundary succeeds");
    TEST_ASSERT_EQ(9999, epoch.year, "positive millisecond boundary reaches year 9999");
    before = epoch;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_iso8601_add_milliseconds(&epoch, (int64_t)1),
                   "one millisecond past year 9999 is rejected");
    TEST_ASSERT_EQ(0, memcmp(&before, &epoch, sizeof(epoch)),
                   "year-9999 millisecond overflow preserves timestamp");
    TEST_ASSERT_EQ(DC_OK,
                   dc_iso8601_add_milliseconds(&epoch,
                                               -(int64_t)TEST_ISO8601_MAX_UNIX_MS),
                   "exact negative millisecond boundary succeeds");
    TEST_ASSERT_EQ(1970, epoch.year, "negative millisecond boundary reaches epoch");

    TEST_ASSERT_EQ(DC_OK,
                   dc_iso8601_add_seconds(&epoch,
                                          (int64_t)TEST_ISO8601_MAX_UNIX_SECONDS),
                   "exact positive second boundary succeeds");
    TEST_ASSERT_EQ(9999, epoch.year, "positive second boundary reaches year 9999");
    before = epoch;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_iso8601_add_seconds(&epoch, (int64_t)1),
                   "one second past year 9999 is rejected");
    TEST_ASSERT_EQ(0, memcmp(&before, &epoch, sizeof(epoch)),
                   "year-9999 second overflow preserves timestamp");
    TEST_ASSERT_EQ(DC_OK,
                   dc_iso8601_add_seconds(&epoch,
                                          -(int64_t)TEST_ISO8601_MAX_UNIX_SECONDS),
                   "exact negative second boundary succeeds");
    TEST_ASSERT_EQ(1970, epoch.year, "negative second boundary reaches epoch");

    dc_iso8601_t now_utc;
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_now_utc(&now_utc), "now utc");
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_validate(&now_utc), "now utc valid");
    TEST_ASSERT_EQ(1, now_utc.is_utc, "now utc flag");
    TEST_ASSERT_EQ(0, now_utc.utc_offset_minutes, "now utc offset");

    dc_iso8601_t now_local;
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_now_local(&now_local), "now local");
    TEST_ASSERT_EQ(DC_OK, dc_iso8601_validate(&now_local), "now local valid");

    TEST_SUITE_END("Time Tests");
}
