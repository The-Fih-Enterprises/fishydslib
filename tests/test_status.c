/**
 * @file test_status.c
 * @brief Status code tests
 */

#include "test_utils.h"
#include "core/dc_status.h"

void test_status_string(void) {
    static const struct {
        dc_status_t status;
        const char* text;
    } cases[] = {
        { DC_OK, "Success" },
        { DC_ERROR_INVALID_PARAM, "Invalid parameter" },
        { DC_ERROR_NULL_POINTER, "Null pointer" },
        { DC_ERROR_OUT_OF_MEMORY, "Out of memory" },
        { DC_ERROR_BUFFER_TOO_SMALL, "Buffer too small" },
        { DC_ERROR_INVALID_FORMAT, "Invalid format" },
        { DC_ERROR_PARSE_ERROR, "Parse error" },
        { DC_ERROR_NETWORK, "Network error" },
        { DC_ERROR_HTTP, "HTTP error" },
        { DC_ERROR_WEBSOCKET, "WebSocket error" },
        { DC_ERROR_JSON, "JSON error" },
        { DC_ERROR_RATE_LIMITED, "Rate limited" },
        { DC_ERROR_UNAUTHORIZED, "Unauthorized" },
        { DC_ERROR_FORBIDDEN, "Forbidden" },
        { DC_ERROR_NOT_FOUND, "Not found" },
        { DC_ERROR_TIMEOUT, "Timeout" },
        { DC_ERROR_NOT_IMPLEMENTED, "Not implemented" },
        { DC_ERROR_UNKNOWN, "Unknown error" },
        { DC_ERROR_BAD_REQUEST, "Bad request" },
        { DC_ERROR_NOT_MODIFIED, "Not modified" },
        { DC_ERROR_METHOD_NOT_ALLOWED, "Method not allowed" },
        { DC_ERROR_CONFLICT, "Conflict" },
        { DC_ERROR_UNAVAILABLE, "Unavailable" },
        { DC_ERROR_SERVER, "Server error" },
        { DC_ERROR_INVALID_STATE, "Invalid state" },
        { DC_ERROR_TRY_AGAIN, "Try again" }
    };

    const size_t count = sizeof(cases) / sizeof(cases[0]);
    for (size_t i = 0; i < count; i++) {
        TEST_ASSERT_STR_EQ(cases[i].text, dc_status_string(cases[i].status),
                           "every declared status has stable text");
    }
    TEST_ASSERT_STR_EQ("Invalid status code", dc_status_string((dc_status_t)-1),
                       "negative status is invalid");
    TEST_ASSERT_STR_EQ("Invalid status code", dc_status_string((dc_status_t)9999),
                       "large status is invalid");
}

void test_status_recoverable(void) {
    for (int value = (int)DC_OK; value <= (int)DC_ERROR_TRY_AGAIN; value++) {
        const dc_status_t status = (dc_status_t)value;
        const int expected =
            (status == DC_ERROR_NETWORK || status == DC_ERROR_TIMEOUT ||
             status == DC_ERROR_RATE_LIMITED || status == DC_ERROR_UNAVAILABLE ||
             status == DC_ERROR_SERVER || status == DC_ERROR_TRY_AGAIN) ? 1 : 0;
        TEST_ASSERT_EQ(expected, dc_status_is_recoverable(status),
                       "recoverability is classified for every status");
    }
    TEST_ASSERT_EQ(0, dc_status_is_recoverable((dc_status_t)-1),
                   "negative unknown status is not recoverable");
    TEST_ASSERT_EQ(0, dc_status_is_recoverable((dc_status_t)9999),
                   "large unknown status is not recoverable");
}

void test_status_from_http(void) {
    TEST_ASSERT_EQ(DC_ERROR_HTTP, dc_status_from_http(-1L), "negative HTTP status");
    TEST_ASSERT_EQ(DC_ERROR_HTTP, dc_status_from_http(0L), "zero HTTP status");
    TEST_ASSERT_EQ(DC_ERROR_HTTP, dc_status_from_http(199L), "informational status");
    TEST_ASSERT_EQ(DC_OK, dc_status_from_http(200L), "HTTP 200 OK");
    TEST_ASSERT_EQ(DC_OK, dc_status_from_http(201L), "HTTP 201 created");
    TEST_ASSERT_EQ(DC_OK, dc_status_from_http(202L), "HTTP 202 accepted");
    TEST_ASSERT_EQ(DC_ERROR_HTTP, dc_status_from_http(203L), "unlisted HTTP 203");
    TEST_ASSERT_EQ(DC_OK, dc_status_from_http(204L), "HTTP 204 no content");
    TEST_ASSERT_EQ(DC_ERROR_HTTP, dc_status_from_http(299L), "unlisted 2xx status");
    TEST_ASSERT_EQ(DC_ERROR_NOT_MODIFIED, dc_status_from_http(304L), "HTTP 304 not modified");
    TEST_ASSERT_EQ(DC_ERROR_BAD_REQUEST, dc_status_from_http(400L), "HTTP 400 bad request");
    TEST_ASSERT_EQ(DC_ERROR_UNAUTHORIZED, dc_status_from_http(401L), "HTTP 401 unauthorized");
    TEST_ASSERT_EQ(DC_ERROR_FORBIDDEN, dc_status_from_http(403L), "HTTP 403 forbidden");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND, dc_status_from_http(404L), "HTTP 404 not found");
    TEST_ASSERT_EQ(DC_ERROR_METHOD_NOT_ALLOWED, dc_status_from_http(405L), "HTTP 405 method not allowed");
    TEST_ASSERT_EQ(DC_ERROR_CONFLICT, dc_status_from_http(409L), "HTTP 409 conflict");
    TEST_ASSERT_EQ(DC_ERROR_RATE_LIMITED, dc_status_from_http(429L), "HTTP 429 rate limited");
    TEST_ASSERT_EQ(DC_ERROR_HTTP, dc_status_from_http(499L), "unlisted 4xx status");
    TEST_ASSERT_EQ(DC_ERROR_SERVER, dc_status_from_http(500L), "HTTP 500 server error");
    TEST_ASSERT_EQ(DC_ERROR_SERVER, dc_status_from_http(501L), "HTTP 501 server error");
    TEST_ASSERT_EQ(DC_ERROR_UNAVAILABLE, dc_status_from_http(502L), "HTTP 502 unavailable");
    TEST_ASSERT_EQ(DC_ERROR_UNAVAILABLE, dc_status_from_http(503L), "HTTP 503 unavailable");
    TEST_ASSERT_EQ(DC_ERROR_SERVER, dc_status_from_http(504L), "HTTP 504 server error");
    TEST_ASSERT_EQ(DC_ERROR_SERVER, dc_status_from_http(599L), "HTTP 599 server boundary");
    TEST_ASSERT_EQ(DC_ERROR_HTTP, dc_status_from_http(600L), "HTTP 600 outside server range");
}

void test_status_from_json(void) {
    static const struct {
        long code;
        const char* text;
        dc_status_t status;
    } exact_cases[] = {
        { 0L, "General error", DC_ERROR_JSON },
        { 10001L, "Unknown account", DC_ERROR_NOT_FOUND },
        { 10002L, "Unknown application", DC_ERROR_NOT_FOUND },
        { 10003L, "Unknown channel", DC_ERROR_NOT_FOUND },
        { 10062L, "Unknown interaction", DC_ERROR_NOT_FOUND },
        { 40001L, "Unauthorized", DC_ERROR_UNAUTHORIZED },
        { 40060L, "Interaction already acknowledged", DC_ERROR_CONFLICT },
        { 50001L, "Missing access", DC_ERROR_FORBIDDEN },
        { 50013L, "Missing permissions", DC_ERROR_FORBIDDEN },
        { 50035L, "Invalid form body", DC_ERROR_INVALID_FORMAT }
    };
    const size_t count = sizeof(exact_cases) / sizeof(exact_cases[0]);
    for (size_t i = 0; i < count; i++) {
        TEST_ASSERT_STR_EQ(exact_cases[i].text, dc_status_string_json(exact_cases[i].code),
                           "known Discord JSON error has stable text");
        TEST_ASSERT_EQ(exact_cases[i].status, dc_status_from_json(exact_cases[i].code),
                       "known Discord JSON error has stable status mapping");
    }

    TEST_ASSERT_STR_EQ("Unknown Discord JSON error", dc_status_string_json(123456L),
                       "Unknown Discord JSON error string");
    TEST_ASSERT_STR_EQ("Unknown Discord JSON error", dc_status_string_json(-1L),
                       "negative Discord JSON code has fallback text");

    TEST_ASSERT_EQ(DC_ERROR_JSON, dc_status_from_json(-1L), "negative JSON code");
    TEST_ASSERT_EQ(DC_ERROR_JSON, dc_status_from_json(9999L), "below range JSON code");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND, dc_status_from_json(10000L),
                   "not-found family lower boundary");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND, dc_status_from_json(19999L),
                   "not-found family upper boundary");
    TEST_ASSERT_EQ(DC_ERROR_FORBIDDEN, dc_status_from_json(20000L),
                   "forbidden family lower boundary");
    TEST_ASSERT_EQ(DC_ERROR_FORBIDDEN, dc_status_from_json(29999L),
                   "forbidden family upper boundary");
    TEST_ASSERT_EQ(DC_ERROR_CONFLICT, dc_status_from_json(30000L),
                   "conflict family lower boundary");
    TEST_ASSERT_EQ(DC_ERROR_CONFLICT, dc_status_from_json(39999L),
                   "conflict family upper boundary");
    TEST_ASSERT_EQ(DC_ERROR_BAD_REQUEST, dc_status_from_json(40000L),
                   "bad-request family lower boundary");
    TEST_ASSERT_EQ(DC_ERROR_BAD_REQUEST, dc_status_from_json(59999L),
                   "bad-request family upper boundary");
    TEST_ASSERT_EQ(DC_ERROR_JSON, dc_status_from_json(60000L),
                   "above range JSON code");
}

void test_result_macros(void) {
    DC_RESULT(int) result = DC_OK_RESULT(42);
    TEST_ASSERT(DC_IS_OK(result), "DC_IS_OK works");
    TEST_ASSERT_EQ(42, DC_VALUE(result), "DC_VALUE works");
    TEST_ASSERT_EQ(DC_OK, DC_STATUS(result), "DC_STATUS works");

    typedef struct {
        int dummy;
    } test_val_t;

    DC_RESULT(test_val_t) error_result = DC_ERROR_RESULT(DC_ERROR_INVALID_PARAM);
    TEST_ASSERT(DC_IS_ERROR(error_result), "DC_IS_ERROR works");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, DC_STATUS(error_result), "Error status works");
}

int test_status_main(void) {
    TEST_SUITE_BEGIN("Status Tests");
    
    test_status_string();
    test_status_recoverable();
    test_status_from_http();
    test_status_from_json();
    test_result_macros();
    
    TEST_SUITE_END("Status Tests");
}
