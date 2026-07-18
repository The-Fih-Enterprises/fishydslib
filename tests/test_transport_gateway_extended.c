/**
 * @file test_transport_gateway_extended.c
 * @brief Extended boundary and ownership tests for transport, gateway, and Components V2.
 *
 * This file intentionally has a standalone main so it can be compiled on its
 * own while the broader test manifest is being expanded.
 */

#include "test_utils.h"

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <yyjson.h>

#include "client/dc_components_v2.h"
#include "client/dc_message_payload.h"
#include "core/dc_string.h"
#include "gw/dc_events.h"
#include "gw/dc_gateway.h"
#include "http/dc_http.h"
#include "http/dc_http_compliance.h"
#include "http/dc_multipart.h"
#include "http/dc_rest.h"
#include "json/dc_json.h"
#include "model/dc_channel.h"

static void fill_ascii(char* buffer, size_t length, int value) {
    if (!buffer) return;
    for (size_t i = 0; i < length; i++) buffer[i] = (char)value;
    buffer[length] = '\0';
}

static const unsigned char* find_bytes(const unsigned char* haystack,
                                       size_t haystack_length,
                                       const unsigned char* needle,
                                       size_t needle_length) {
    if (!haystack || !needle || needle_length == 0u ||
        needle_length > haystack_length) {
        return NULL;
    }
    for (size_t i = 0; i <= haystack_length - needle_length; i++) {
        if (memcmp(haystack + i, needle, needle_length) == 0) {
            return haystack + i;
        }
    }
    return NULL;
}

static dc_status_t add_response_header(dc_http_response_t* response,
                                       const char* name,
                                       const char* value) {
    dc_http_header_t header;
    dc_status_t st = DC_OK;
    if (!response || !name || !value) return DC_ERROR_NULL_POINTER;
    memset(&header, 0, sizeof(header));
    st = dc_string_init_from_cstr(&header.name, name);
    if (st != DC_OK) return st;
    st = dc_string_init_from_cstr(&header.value, value);
    if (st != DC_OK) {
        dc_string_free(&header.name);
        return st;
    }
    st = dc_vec_push(&response->headers, &header);
    if (st != DC_OK) {
        dc_string_free(&header.value);
        dc_string_free(&header.name);
    }
    return st;
}

static const char* request_header_value(const dc_http_request_t* request,
                                        const char* name) {
    if (!request || !name) return NULL;
    for (size_t i = 0; i < dc_vec_length(&request->headers); i++) {
        const dc_http_header_t* header = dc_vec_at(&request->headers, i);
        if (header && strcmp(dc_string_cstr(&header->name), name) == 0) {
            return dc_string_cstr(&header->value);
        }
    }
    return NULL;
}

static void test_http_request_lifecycle_and_binary_body(void) {
    static const unsigned char binary[] = {
        0x00u, 0x41u, 0x00u, 0x42u, 0xffu, 0x7fu
    };
    dc_http_request_t request;

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_http_request_init(NULL),
                   "HTTP request init rejects null");
    TEST_ASSERT_EQ(DC_OK, dc_http_request_init(&request),
                   "HTTP request initializes");
    TEST_ASSERT_EQ(DC_HTTP_GET, request.method,
                   "HTTP request defaults to GET");
    TEST_ASSERT_EQ(0u, request.timeout_ms,
                   "HTTP request defaults to no timeout");
    TEST_ASSERT_EQ(0u, dc_vec_length(&request.headers),
                   "HTTP request starts without headers");
    TEST_ASSERT_EQ(0u, dc_string_length(&request.body),
                   "HTTP request starts without a body");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_request_set_method(NULL, DC_HTTP_POST),
                   "HTTP method setter rejects null request");
    TEST_ASSERT_EQ(DC_OK, dc_http_request_set_method(&request, DC_HTTP_PATCH),
                   "HTTP method setter accepts PATCH");
    TEST_ASSERT_EQ(DC_HTTP_PATCH, request.method,
                   "HTTP method setter stores method");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_request_set_body_buffer(NULL, binary, sizeof(binary)),
                   "HTTP binary setter rejects null request");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_request_set_body_buffer(&request, NULL, sizeof(binary)),
                   "HTTP binary setter rejects null non-empty body");
    TEST_ASSERT_EQ(DC_OK,
                   dc_http_request_set_body_buffer(&request, binary, sizeof(binary)),
                   "HTTP binary setter accepts embedded nulls");
    TEST_ASSERT_EQ(sizeof(binary), dc_string_length(&request.body),
                   "HTTP binary setter preserves explicit length");
    TEST_ASSERT(memcmp(request.body.data, binary, sizeof(binary)) == 0,
                "HTTP binary setter preserves every byte");
    TEST_ASSERT_EQ('\0', request.body.data[sizeof(binary)],
                   "HTTP binary body remains sentinel terminated");

    TEST_ASSERT_EQ(DC_OK,
                   dc_http_request_set_body_buffer(&request, binary, (size_t)0),
                   "HTTP zero-length buffer clears body");
    TEST_ASSERT_EQ(0u, dc_string_length(&request.body),
                   "HTTP zero-length buffer leaves empty body");
    TEST_ASSERT_EQ(DC_OK,
                   dc_http_request_set_body_buffer(&request, NULL, (size_t)0),
                   "HTTP null zero-length buffer clears body");
    TEST_ASSERT_EQ(DC_OK, dc_http_request_set_body(&request, "plain body"),
                   "HTTP text body setter accepts text");
    TEST_ASSERT_STR_EQ("plain body", dc_string_cstr(&request.body),
                       "HTTP text body setter stores text");
    TEST_ASSERT_EQ(DC_OK, dc_http_request_set_body(&request, NULL),
                   "HTTP null text body clears body");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_request_set_timeout(NULL, 42u),
                   "HTTP timeout setter rejects null");
    TEST_ASSERT_EQ(DC_OK, dc_http_request_set_timeout(&request, UINT32_MAX),
                   "HTTP timeout setter accepts uint32 maximum");
    TEST_ASSERT_EQ(UINT32_MAX, request.timeout_ms,
                   "HTTP timeout setter preserves uint32 maximum");

    dc_http_request_free(&request);
    TEST_ASSERT_EQ(0u, dc_string_length(&request.body),
                   "HTTP request free clears body state");
    TEST_ASSERT_EQ(0u, dc_vec_length(&request.headers),
                   "HTTP request free clears header state");
    dc_http_request_free(NULL);
}

static void test_http_url_and_header_validation(void) {
    dc_http_request_t request;
    const dc_http_header_t* header = NULL;

    TEST_ASSERT_EQ(DC_OK, dc_http_request_init(&request),
                   "HTTP header test request initializes");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_request_set_url(NULL, "/users/@me"),
                   "HTTP URL setter rejects null request");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_request_set_url(&request, NULL),
                   "HTTP URL setter rejects null URL");
    TEST_ASSERT_EQ(DC_OK, dc_http_request_set_url(&request, "/users/@me"),
                   "HTTP URL setter expands absolute API path");
    TEST_ASSERT_STR_EQ("https://discord.com/api/v10/users/@me",
                       dc_string_cstr(&request.url),
                       "HTTP URL setter uses Discord v10 base");
    TEST_ASSERT_EQ(DC_OK,
                   dc_http_request_set_url(
                       &request,
                       "https://discord.com/api/v10/channels/1?around=2"),
                   "HTTP URL setter accepts explicit Discord v10 URL");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_http_request_set_url(&request, "https://example.com/api/v10"),
                   "HTTP URL setter rejects another host");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_http_request_set_url(&request, "/users\r\nX-Evil: yes"),
                   "HTTP URL setter rejects CRLF");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_request_add_header(NULL, "X-Test", "v"),
                   "HTTP header setter rejects null request");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_request_add_header(&request, NULL, "v"),
                   "HTTP header setter rejects null name");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_request_add_header(&request, "X-Test", NULL),
                   "HTTP header setter rejects null value");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_http_request_add_header(&request, "", "v"),
                   "HTTP header setter rejects empty name");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_http_request_add_header(&request, "X-Test\nInjected", "v"),
                   "HTTP header setter rejects newline in name");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_http_request_add_header(&request, "X-Test", "v\r\nInjected"),
                   "HTTP header setter rejects CRLF in value");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_http_request_add_header(&request, "Content-Type", "text/plain"),
                   "HTTP header setter rejects unsupported content type");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_http_request_add_header(&request, "User-Agent", "curl/8"),
                   "HTTP header setter rejects malformed user agent");
    TEST_ASSERT_EQ(DC_OK,
                   dc_http_request_add_header(
                       &request, "content-type",
                       "Application/JSON ; charset=utf-8"),
                   "HTTP header setter accepts content type case and OWS");
    TEST_ASSERT_EQ(DC_OK,
                   dc_http_request_add_header(
                       &request, "USER-AGENT",
                       "DiscordBot (https://example.test, 1.0) extended"),
                   "HTTP header setter accepts valid user agent case-insensitively");
    TEST_ASSERT_EQ(DC_OK,
                   dc_http_request_add_header(&request, "X-Correlation", "one"),
                   "HTTP header setter accepts extension header");
    TEST_ASSERT_EQ(DC_OK,
                   dc_http_request_add_header(&request, "x-correlation", "two"),
                   "HTTP header setter replaces case-insensitive duplicate");
    TEST_ASSERT_EQ(3u, dc_vec_length(&request.headers),
                   "HTTP header replacement does not append duplicate");
    header = dc_vec_at(&request.headers, (size_t)2);
    TEST_ASSERT_NOT_NULL(header, "HTTP replaced header remains available");
    TEST_ASSERT_STR_EQ("two", dc_string_cstr(&header->value),
                       "HTTP replacement stores latest value");

    dc_http_request_free(&request);
}

static void test_http_json_response_and_execute_guards(void) {
    dc_http_request_t request;
    dc_http_response_t response;
    dc_http_rate_limit_t rate_limit;
    dc_http_client_t* client = NULL;
    const char* value = (const char*)1;
    const unsigned char binary[] = {0x41u, 0x00u, 0x42u};
    const size_t expected_header_size = sizeof(dc_http_header_t);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_http_response_init(NULL),
                   "HTTP response init rejects null");
    TEST_ASSERT_EQ(DC_OK, dc_http_response_init(&response),
                   "HTTP response initializes");
    TEST_ASSERT_EQ(DC_OK, dc_http_rate_limit_init(&rate_limit),
                   "HTTP response rate-limit output initializes");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_response_parse_rate_limit(NULL, &rate_limit),
                   "HTTP response rate-limit parser rejects null response");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_response_parse_rate_limit(&response, NULL),
                   "HTTP response rate-limit parser rejects null output");
    TEST_ASSERT_EQ(DC_OK,
                   dc_http_response_parse_rate_limit(&response, &rate_limit),
                   "HTTP response without rate headers parses to defaults");
    TEST_ASSERT_EQ(0, response.status_code,
                   "HTTP response starts with zero status");
    TEST_ASSERT_EQ(0u, dc_vec_length(&response.headers),
                   "HTTP response starts without headers");
    TEST_ASSERT_EQ(DC_OK, add_response_header(&response, "ETag", "abc"),
                   "HTTP response test header appends");
    TEST_ASSERT_EQ(DC_OK,
                   dc_http_response_get_header(&response, "etag", &value),
                   "HTTP response header lookup ignores case");
    TEST_ASSERT_STR_EQ("abc", value,
                       "HTTP response header lookup returns value");
    value = (const char*)1;
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND,
                   dc_http_response_get_header(&response, "missing", &value),
                   "HTTP response lookup reports missing header");
    TEST_ASSERT_NULL(value, "HTTP missing lookup clears output pointer");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_response_get_header(NULL, "etag", &value),
                   "HTTP response lookup rejects null response");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_response_get_header(&response, NULL, &value),
                   "HTTP response lookup rejects null name");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_response_get_header(&response, "etag", NULL),
                   "HTTP response lookup rejects null output");

    TEST_ASSERT_EQ(DC_OK, dc_http_request_init(&request),
                   "HTTP execute test request initializes");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_request_set_json_body(NULL, "{}"),
                   "HTTP JSON setter rejects null request");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_request_set_json_body(&request, NULL),
                   "HTTP JSON setter rejects null JSON");
    TEST_ASSERT_EQ(DC_ERROR_JSON,
                   dc_http_request_set_json_body(&request, "{]"),
                   "HTTP JSON setter rejects invalid JSON");
    TEST_ASSERT_EQ(DC_OK,
                   dc_http_request_set_json_body(&request, "{\"ok\":true}"),
                   "HTTP JSON setter accepts valid object");
    TEST_ASSERT_STR_EQ("{\"ok\":true}", dc_string_cstr(&request.body),
                       "HTTP JSON setter stores input");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_http_client_create(NULL),
                   "HTTP client create rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_http_client_create(&client),
                   "HTTP client creates for guard tests");
    TEST_ASSERT_NOT_NULL(client, "HTTP client output is populated");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_client_execute(NULL, &request, &response),
                   "HTTP execute rejects null client");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_client_execute(client, NULL, &response),
                   "HTTP execute rejects null request");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_client_execute(client, &request, NULL),
                   "HTTP execute rejects null response");

    TEST_ASSERT_EQ(DC_OK, dc_string_clear(&request.url),
                   "HTTP execute test clears request URL");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_http_client_execute(client, &request, &response),
                   "HTTP execute rejects empty URL");
    TEST_ASSERT_EQ(DC_OK, dc_http_request_set_url(&request, "/test"),
                   "HTTP execute test sets safe URL");
    response.headers.element_size = 1u;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_http_client_execute(client, &request, &response),
                   "HTTP execute rejects incorrectly initialized response vector");
    response.headers.element_size = expected_header_size;

    TEST_ASSERT_EQ(DC_OK,
                   dc_http_request_set_body_buffer(&request, binary, sizeof(binary)),
                   "HTTP execute test installs binary body");
    for (size_t i = 0; i < dc_vec_length(&request.headers); i++) {
        dc_http_header_t* item = dc_vec_at(&request.headers, i);
        if (item) {
            dc_string_free(&item->name);
            dc_string_free(&item->value);
        }
    }
    TEST_ASSERT_EQ(DC_OK, dc_vec_clear(&request.headers),
                   "HTTP execute test clears content type");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_http_client_execute(client, &request, &response),
                   "HTTP execute rejects body without content type");

    dc_http_client_free(client);
    dc_http_client_free(NULL);
    dc_http_request_free(&request);
    dc_http_rate_limit_free(&rate_limit);
    dc_http_response_free(&response);
    dc_http_response_free(NULL);
}

static void test_http_compliance_urls_and_user_agents(void) {
    dc_string_t output;
    dc_user_agent_t ua;

    TEST_ASSERT_EQ(0, dc_http_is_discord_api_url(NULL),
                   "Discord URL validator rejects null");
    TEST_ASSERT_EQ(1,
                   dc_http_is_discord_api_url("https://discord.com/api/v10"),
                   "Discord URL validator accepts exact base");
    TEST_ASSERT_EQ(1,
                   dc_http_is_discord_api_url(
                       "https://discord.com/api/v10/users/@me?x=1"),
                   "Discord URL validator accepts v10 endpoint");
    TEST_ASSERT_EQ(0,
                   dc_http_is_discord_api_url("http://discord.com/api/v10"),
                   "Discord URL validator requires TLS");
    TEST_ASSERT_EQ(0,
                   dc_http_is_discord_api_url("https://discord.com/api/v9"),
                   "Discord URL validator rejects old version");
    TEST_ASSERT_EQ(0,
                   dc_http_is_discord_api_url(
                       "https://discord.com/api/v100/users/@me"),
                   "Discord URL validator rejects v10 prefix confusion");
    TEST_ASSERT_EQ(0,
                   dc_http_is_discord_api_url(
                       "https://discord.com.evil.test/api/v10"),
                   "Discord URL validator rejects host suffix confusion");
    TEST_ASSERT_EQ(0,
                   dc_http_is_discord_api_url(
                       "https://discordapp.com/api/v10/users/@me"),
                   "Discord URL validator rejects legacy domain");

    TEST_ASSERT_EQ(DC_OK, dc_string_init(&output),
                   "compliance output string initializes");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_build_discord_api_url(NULL, &output),
                   "URL builder rejects null path");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_build_discord_api_url("/x", NULL),
                   "URL builder rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_http_build_discord_api_url("", &output),
                   "URL builder accepts empty path as API root");
    TEST_ASSERT_STR_EQ(DC_DISCORD_API_BASE_URL, dc_string_cstr(&output),
                       "URL builder emits API root");
    TEST_ASSERT_EQ(DC_OK, dc_http_build_discord_api_url("users/@me", &output),
                   "URL builder accepts path without slash");
    TEST_ASSERT_STR_EQ("https://discord.com/api/v10/users/@me",
                       dc_string_cstr(&output),
                       "URL builder inserts path slash");
    TEST_ASSERT_EQ(DC_OK,
                   dc_http_build_discord_api_url(
                       "https://discord.com/api/v10/gateway/bot", &output),
                   "URL builder accepts already complete API URL");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_http_build_discord_api_url(
                       "https://example.test/api/v10", &output),
                   "URL builder rejects external URL");

    memset(&ua, 0, sizeof(ua));
    ua.name = "suite";
    ua.version = "1.2.3";
    ua.url = "https://example.test/project";
    ua.extra = "integration";
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_format_user_agent(NULL, &output),
                   "user agent formatter rejects null descriptor");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_format_user_agent(&ua, NULL),
                   "user agent formatter rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_http_format_user_agent(&ua, &output),
                   "user agent formatter accepts complete descriptor");
    TEST_ASSERT_STR_EQ(
        "DiscordBot (https://example.test/project, 1.2.3) suite integration",
        dc_string_cstr(&output), "user agent formatter emits canonical form");
    TEST_ASSERT_EQ(1, dc_http_user_agent_is_valid(dc_string_cstr(&output)),
                   "user agent validator accepts formatter output");
    ua.version = NULL;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_http_format_user_agent(&ua, &output),
                   "user agent formatter rejects null version");
    ua.version = "";
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_http_format_user_agent(&ua, &output),
                   "user agent formatter rejects empty version");
    ua.version = "1";
    ua.url = "";
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_http_format_user_agent(&ua, &output),
                   "user agent formatter rejects empty URL");
    TEST_ASSERT_EQ(0, dc_http_user_agent_is_valid(NULL),
                   "user agent validator rejects null");
    TEST_ASSERT_EQ(0, dc_http_user_agent_is_valid("DiscordBot ()"),
                   "user agent validator rejects empty tuple");
    TEST_ASSERT_EQ(0,
                   dc_http_user_agent_is_valid(
                       "DiscordBot (https://x, 1)suffix"),
                   "user agent validator requires suffix separator");
    TEST_ASSERT_EQ(1,
                   dc_http_user_agent_is_valid(
                       "DiscordBot (https://x, 1) suffix"),
                   "user agent validator accepts spaced suffix");
    TEST_ASSERT_EQ(DC_OK, dc_http_format_default_user_agent(&output),
                   "default user agent formatter succeeds");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_http_format_default_user_agent(NULL),
                   "default user agent formatter rejects null output");
    TEST_ASSERT_EQ(1, dc_http_user_agent_is_valid(dc_string_cstr(&output)),
                   "default user agent is valid");
    dc_string_free(&output);
}

static void test_http_compliance_content_auth_and_query(void) {
    dc_string_t output;

    TEST_ASSERT_STR_EQ("application/json",
                       dc_http_content_type_string(DC_HTTP_CONTENT_TYPE_JSON),
                       "JSON content type string");
    TEST_ASSERT_STR_EQ(
        "application/x-www-form-urlencoded",
        dc_http_content_type_string(DC_HTTP_CONTENT_TYPE_FORM_URLENCODED),
        "form content type string");
    TEST_ASSERT_STR_EQ("multipart/form-data",
                       dc_http_content_type_string(DC_HTTP_CONTENT_TYPE_MULTIPART),
                       "multipart content type string");
    TEST_ASSERT_STR_EQ("",
                       dc_http_content_type_string((dc_http_content_type_t)99),
                       "unknown content type maps to empty string");
    TEST_ASSERT_EQ(0, dc_http_content_type_is_allowed(NULL),
                   "content type validator rejects null");
    TEST_ASSERT_EQ(1, dc_http_content_type_is_allowed("application/json"),
                   "content type validator accepts JSON");
    TEST_ASSERT_EQ(1,
                   dc_http_content_type_is_allowed(
                       " APPLICATION/JSON ; charset=utf-8"),
                   "content type validator is case insensitive with OWS");
    TEST_ASSERT_EQ(1,
                   dc_http_content_type_is_allowed(
                       "application/x-www-form-urlencoded;charset=utf-8"),
                   "content type validator accepts form parameters");
    TEST_ASSERT_EQ(1,
                   dc_http_content_type_is_allowed(
                       "multipart/form-data; boundary=x"),
                   "content type validator accepts multipart boundary");
    TEST_ASSERT_EQ(0,
                   dc_http_content_type_is_allowed("application/jsonp"),
                   "content type validator rejects token prefix confusion");
    TEST_ASSERT_EQ(0, dc_http_content_type_is_allowed("text/plain"),
                   "content type validator rejects text/plain");

    TEST_ASSERT_EQ(DC_OK, dc_string_init(&output),
                   "auth/query output initializes");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_format_auth_header(DC_HTTP_AUTH_BOT, NULL, &output),
                   "auth formatter rejects null token");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_format_auth_header(DC_HTTP_AUTH_BOT, "token", NULL),
                   "auth formatter rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_http_format_auth_header(DC_HTTP_AUTH_BOT, "", &output),
                   "auth formatter rejects empty token");
    TEST_ASSERT_EQ(DC_OK,
                   dc_http_format_auth_header(
                       DC_HTTP_AUTH_BOT, "secret", &output),
                   "auth formatter accepts bot token");
    TEST_ASSERT_STR_EQ("Bot secret", dc_string_cstr(&output),
                       "auth formatter prefixes bot token");
    TEST_ASSERT_EQ(DC_OK,
                   dc_http_format_auth_header(
                       DC_HTTP_AUTH_BEARER, "oauth", &output),
                   "auth formatter accepts bearer token");
    TEST_ASSERT_STR_EQ("Bearer oauth", dc_string_cstr(&output),
                       "auth formatter prefixes bearer token");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_http_format_auth_header(
                       (dc_http_auth_type_t)99, "x", &output),
                   "auth formatter rejects unknown auth type");

    TEST_ASSERT_EQ(DC_OK, dc_string_clear(&output),
                   "query output clears");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_append_query_bool(NULL, "x", 1,
                                             DC_HTTP_BOOL_TRUE_FALSE),
                   "query bool rejects null query");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_append_query_bool(&output, NULL, 1,
                                             DC_HTTP_BOOL_TRUE_FALSE),
                   "query bool rejects null key");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_http_append_query_bool(&output, "", 1,
                                             DC_HTTP_BOOL_TRUE_FALSE),
                   "query bool rejects empty key");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_http_append_query_bool(&output, "x", 1,
                                             (dc_http_bool_format_t)99),
                   "query bool rejects unknown format");
    TEST_ASSERT_EQ(DC_OK,
                   dc_http_append_query_bool(&output, "enabled", 7,
                                             DC_HTTP_BOOL_TRUE_FALSE),
                   "query bool normalizes truthy value");
    TEST_ASSERT_EQ(DC_OK,
                   dc_http_append_query_bool(&output, "archived", 0,
                                             DC_HTTP_BOOL_ONE_ZERO),
                   "query bool appends false numeric value");
    TEST_ASSERT_STR_EQ("?enabled=true&archived=0", dc_string_cstr(&output),
                       "query bool emits delimiters and values");
    dc_string_free(&output);
}

typedef struct {
    const char* name;
    const char* value;
} rate_header_t;

typedef struct {
    const rate_header_t* headers;
    size_t count;
} rate_headers_t;

static dc_status_t rate_header_get(const void* userdata, const char* name,
                                   const char** value) {
    const rate_headers_t* table = userdata;
    if (!table || !name || !value) return DC_ERROR_NULL_POINTER;
    *value = NULL;
    for (size_t i = 0; i < table->count; i++) {
        if (strcmp(table->headers[i].name, name) == 0) {
            *value = table->headers[i].value;
            return DC_OK;
        }
    }
    return DC_ERROR_NOT_FOUND;
}

static void test_http_compliance_json_error_and_rate_limits(void) {
    static const rate_header_t headers[] = {
        {"X-RateLimit-Limit", "25"},
        {"X-RateLimit-Remaining", "7"},
        {"X-RateLimit-Reset", "1700000000.25"},
        {"X-RateLimit-Reset-After", "1.75"},
        {"X-RateLimit-Bucket", "bucket-A"},
        {"X-RateLimit-Global", "true"},
        {"X-RateLimit-Scope", "shared"},
        {"Retry-After", "2.5"}
    };
    const rate_headers_t table = {headers, sizeof(headers) / sizeof(headers[0])};
    const char explicit_json[] = {'{', '"', 'x', '"', ':', '1', '}'};
    dc_http_error_t error;
    dc_http_rate_limit_t limit;
    dc_http_rate_limit_response_t response;

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_validate_json_body(NULL, (size_t)0),
                   "JSON validator rejects null");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   dc_http_validate_json_body("", (size_t)0),
                   "JSON validator rejects empty text");
    TEST_ASSERT_EQ(DC_OK,
                   dc_http_validate_json_body(explicit_json,
                                              sizeof(explicit_json)),
                   "JSON validator accepts explicit non-terminated buffer");
    TEST_ASSERT_EQ(DC_ERROR_JSON,
                   dc_http_validate_json_body("{\"x\":1} trailing", (size_t)0),
                   "JSON validator rejects trailing garbage");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_http_error_init(NULL),
                   "HTTP error init rejects null");
    TEST_ASSERT_EQ(DC_OK, dc_http_error_init(&error),
                   "HTTP error initializes");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_error_parse(NULL, (size_t)0, &error),
                   "HTTP error parser rejects null body");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_error_parse("{}", (size_t)0, NULL),
                   "HTTP error parser rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_JSON,
                   dc_http_error_parse("{", (size_t)0, &error),
                   "HTTP error parser rejects malformed JSON");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   dc_http_error_parse("[]", (size_t)0, &error),
                   "HTTP error parser requires object root");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   dc_http_error_parse("{\"message\":7}", (size_t)0, &error),
                   "HTTP error parser requires string message");
    TEST_ASSERT_EQ(
        DC_OK,
        dc_http_error_parse(
            "{\"code\":50035,\"message\":\"Invalid Form Body\","
            "\"errors\":{\"content\":{\"_errors\":[]}}}",
            (size_t)0, &error),
        "HTTP error parser accepts Discord error object");
    TEST_ASSERT_EQ(50035, error.code, "HTTP error parser stores code");
    TEST_ASSERT_STR_EQ("Invalid Form Body", dc_string_cstr(&error.message),
                       "HTTP error parser stores message");
    TEST_ASSERT(strstr(dc_string_cstr(&error.errors), "content") != NULL,
                "HTTP error parser stores nested errors JSON");
    TEST_ASSERT_EQ(DC_OK,
                   dc_http_error_parse("{\"message\":\"simple\"}",
                                       (size_t)0, &error),
                   "HTTP error parser accepts absent optional fields");
    TEST_ASSERT_EQ(0, error.code,
                   "HTTP error parser resets absent code");
    TEST_ASSERT_EQ(0u, dc_string_length(&error.errors),
                   "HTTP error parser clears absent nested errors");
    dc_http_error_free(&error);
    dc_http_error_free(NULL);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_http_rate_limit_init(NULL),
                   "rate limit init rejects null");
    TEST_ASSERT_EQ(DC_OK, dc_http_rate_limit_init(&limit),
                   "rate limit initializes");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_rate_limit_parse(NULL, &table, &limit),
                   "rate limit parser rejects null callback");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_rate_limit_parse(rate_header_get, &table, NULL),
                   "rate limit parser rejects null output");
    TEST_ASSERT_EQ(DC_OK,
                   dc_http_rate_limit_parse(rate_header_get, &table, &limit),
                   "rate limit parser accepts complete header set");
    TEST_ASSERT_EQ(25, limit.limit, "rate limit parser stores limit");
    TEST_ASSERT_EQ(7, limit.remaining,
                   "rate limit parser stores remaining");
    TEST_ASSERT(limit.reset > 1700000000.0 && limit.reset < 1700000001.0,
                "rate limit parser stores decimal reset");
    TEST_ASSERT(limit.reset_after > 1.7 && limit.reset_after < 1.8,
                "rate limit parser stores reset-after");
    TEST_ASSERT(limit.retry_after > 2.4 && limit.retry_after < 2.6,
                "rate limit parser stores retry-after");
    TEST_ASSERT_STR_EQ("bucket-A", dc_string_cstr(&limit.bucket),
                       "rate limit parser stores bucket");
    TEST_ASSERT_EQ(1, limit.global, "rate limit parser stores global flag");
    TEST_ASSERT_EQ(DC_HTTP_RATE_LIMIT_SCOPE_SHARED, limit.scope,
                   "rate limit parser stores scope");
    dc_http_rate_limit_free(&limit);
    dc_http_rate_limit_free(NULL);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_rate_limit_response_init(NULL),
                   "429 response init rejects null");
    TEST_ASSERT_EQ(DC_OK, dc_http_rate_limit_response_init(&response),
                   "429 response initializes");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_http_rate_limit_response_parse(NULL, (size_t)0,
                                                     &response),
                   "429 parser rejects null body");
    TEST_ASSERT_EQ(DC_ERROR_JSON,
                   dc_http_rate_limit_response_parse("{", (size_t)0,
                                                     &response),
                   "429 parser rejects malformed JSON");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   dc_http_rate_limit_response_parse(
                       "{\"message\":3}", (size_t)0, &response),
                   "429 parser requires string message");
    TEST_ASSERT_EQ(
        DC_OK,
        dc_http_rate_limit_response_parse(
            "{\"message\":\"limited\",\"retry_after\":0.25,"
            "\"global\":true,\"code\":20028}",
            (size_t)0, &response),
        "429 parser accepts complete body");
    TEST_ASSERT_STR_EQ("limited", dc_string_cstr(&response.message),
                       "429 parser stores message");
    TEST_ASSERT(response.retry_after > 0.24 && response.retry_after < 0.26,
                "429 parser stores retry delay");
    TEST_ASSERT_EQ(1, response.global, "429 parser stores global bool");
    TEST_ASSERT_EQ(20028, response.code, "429 parser stores code");
    dc_http_rate_limit_response_free(&response);
    dc_http_rate_limit_response_free(NULL);
}

static void test_multipart_lifecycle_boundaries_and_limits(void) {
    dc_multipart_t first;
    dc_multipart_t second;
    dc_multipart_t exact;
    dc_multipart_t short_limit;
    dc_string_t content_type;
    char boundary_70[71];
    size_t reference_size = 0u;

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_multipart_init(NULL),
                   "multipart init rejects null");
    TEST_ASSERT_EQ(DC_OK, dc_multipart_init(&first),
                   "first multipart initializes");
    TEST_ASSERT_EQ(DC_OK, dc_multipart_init(&second),
                   "second multipart initializes");
    TEST_ASSERT(dc_string_length(&first.boundary) > 0u,
                "multipart init generates boundary");
    TEST_ASSERT(strcmp(dc_string_cstr(&first.boundary),
                       dc_string_cstr(&second.boundary)) != 0,
                "multipart generated boundaries are unique");
    TEST_ASSERT_EQ(0u, first.part_count,
                   "multipart starts with zero parts");
    TEST_ASSERT_EQ(0u, first.file_count,
                   "multipart starts with zero files");
    TEST_ASSERT_EQ(0u, first.total_size,
                   "multipart starts with zero total size");
    TEST_ASSERT_EQ(0, first.finalized,
                   "multipart starts unfinished");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_multipart_set_boundary(NULL, "x"),
                   "multipart boundary setter rejects null builder");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_multipart_set_boundary(&first, NULL),
                   "multipart boundary setter rejects null boundary");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_multipart_set_boundary(&first, ""),
                   "multipart boundary setter rejects empty boundary");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_multipart_set_boundary(&first, "contains space"),
                   "multipart boundary setter rejects space");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_multipart_set_boundary(&first, "line\rbreak"),
                   "multipart boundary setter rejects CR");
    fill_ascii(boundary_70, (size_t)70, 'a');
    TEST_ASSERT_EQ(DC_OK,
                   dc_multipart_set_boundary(&first, boundary_70),
                   "multipart boundary accepts exactly 70 characters");
    boundary_70[70] = 'b';
    {
        char boundary_71[72];
        fill_ascii(boundary_71, (size_t)71, 'a');
        TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                       dc_multipart_set_boundary(&first, boundary_71),
                       "multipart boundary rejects 71 characters");
    }
    TEST_ASSERT_EQ(DC_OK,
                   dc_multipart_set_boundary(&first, "AZaz09'()+_,-./:=?"),
                   "multipart boundary accepts RFC boundary punctuation");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_multipart_get_content_type(NULL, &content_type),
                   "multipart content type rejects null builder");
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&content_type),
                   "multipart content type output initializes");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_multipart_get_content_type(&first, NULL),
                   "multipart content type rejects null output");
    TEST_ASSERT_EQ(DC_OK,
                   dc_multipart_get_content_type(&first, &content_type),
                   "multipart content type builds");
    TEST_ASSERT_STR_EQ(
        "multipart/form-data; boundary=AZaz09'()+_,-./:=?",
        dc_string_cstr(&content_type),
        "multipart content type includes exact boundary");
    dc_string_free(&content_type);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_multipart_set_limits(NULL, (size_t)1, (size_t)2),
                   "multipart limit setter rejects null");
    TEST_ASSERT_EQ(DC_OK,
                   dc_multipart_set_limits(&first, (size_t)10,
                                           (size_t)1000),
                   "multipart limit setter accepts finite limits");
    TEST_ASSERT_EQ(10u, first.max_file_size,
                   "multipart stores file limit");
    TEST_ASSERT_EQ(1000u, first.max_total_size,
                   "multipart stores total limit");
    TEST_ASSERT_EQ(DC_OK,
                   dc_multipart_set_limits(&first, (size_t)0, (size_t)0),
                   "multipart zero limits disable checks");

    TEST_ASSERT_EQ(DC_OK,
                   dc_multipart_set_boundary(&second, "exact-boundary"),
                   "multipart reference boundary sets");
    TEST_ASSERT_EQ(DC_OK,
                   dc_multipart_add_field(&second, "field", "value"),
                   "multipart reference field adds");
    TEST_ASSERT_EQ(DC_OK, dc_multipart_finish(&second),
                   "multipart reference finishes");
    reference_size = dc_string_length(&second.body);
    TEST_ASSERT_EQ(reference_size, second.total_size,
                   "multipart total size matches body length");

    TEST_ASSERT_EQ(DC_OK, dc_multipart_init(&exact),
                   "multipart exact-limit builder initializes");
    TEST_ASSERT_EQ(DC_OK,
                   dc_multipart_set_boundary(&exact, "exact-boundary"),
                   "multipart exact-limit boundary sets");
    TEST_ASSERT_EQ(DC_OK,
                   dc_multipart_set_limits(&exact, (size_t)0,
                                           reference_size),
                   "multipart exact total limit sets");
    TEST_ASSERT_EQ(DC_OK,
                   dc_multipart_add_field(&exact, "field", "value"),
                   "multipart exact total limit accepts part");
    TEST_ASSERT_EQ(DC_OK, dc_multipart_finish(&exact),
                   "multipart exact total limit accepts closing boundary");
    TEST_ASSERT_EQ(reference_size, exact.total_size,
                   "multipart exact total limit is fully used");

    TEST_ASSERT_EQ(DC_OK, dc_multipart_init(&short_limit),
                   "multipart short-limit builder initializes");
    TEST_ASSERT_EQ(DC_OK,
                   dc_multipart_set_boundary(&short_limit, "exact-boundary"),
                   "multipart short-limit boundary sets");
    TEST_ASSERT_EQ(DC_OK,
                   dc_multipart_set_limits(&short_limit, (size_t)0,
                                           reference_size - 1u),
                   "multipart short total limit sets");
    TEST_ASSERT_EQ(DC_OK,
                   dc_multipart_add_field(&short_limit, "field", "value"),
                   "multipart short total limit accepts part before close");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_multipart_finish(&short_limit),
                   "multipart total limit includes closing boundary");
    TEST_ASSERT_EQ(0, short_limit.finalized,
                   "multipart failed finish remains unfinished");

    dc_multipart_free(&short_limit);
    dc_multipart_free(&exact);
    dc_multipart_free(&second);
    dc_multipart_free(&first);
    dc_multipart_free(NULL);
}

static void test_multipart_fields_files_and_binary_integrity(void) {
    static const unsigned char binary[] = {
        0x89u, 0x50u, 0x00u, 0x4eu, 0x47u, 0x00u, 0xffu
    };
    dc_multipart_t multipart;
    dc_multipart_t limited;
    size_t first_index = SIZE_MAX;
    size_t second_index = SIZE_MAX;
    size_t finished_length = 0u;

    TEST_ASSERT_EQ(DC_OK, dc_multipart_init(&multipart),
                   "multipart binary builder initializes");
    TEST_ASSERT_EQ(DC_OK,
                   dc_multipart_set_boundary(&multipart, "binary-boundary"),
                   "multipart binary boundary sets");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_multipart_add_field(NULL, "x", "y"),
                   "multipart field rejects null builder");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_multipart_add_field(&multipart, NULL, "y"),
                   "multipart field rejects null name");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_multipart_add_field(&multipart, "x", NULL),
                   "multipart field rejects null value");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_multipart_add_field(&multipart, "", "y"),
                   "multipart field rejects empty name");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_multipart_add_field(&multipart, "x\r\ny", "z"),
                   "multipart field rejects header injection name");
    TEST_ASSERT_EQ(DC_OK,
                   dc_multipart_add_field(&multipart, "empty", ""),
                   "multipart field accepts empty value");
    TEST_ASSERT_EQ(1u, multipart.part_count,
                   "multipart field increments part count");
    TEST_ASSERT(strstr(dc_string_cstr(&multipart.body),
                       "name=\"empty\"\r\n\r\n\r\n") != NULL,
                "multipart empty field has valid separator");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_multipart_add_payload_json(NULL, "{}"),
                   "multipart payload JSON rejects null builder");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_multipart_add_payload_json(&multipart, NULL),
                   "multipart payload JSON rejects null JSON");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_multipart_add_payload_json(&multipart, ""),
                   "multipart payload JSON rejects empty JSON");
    TEST_ASSERT_EQ(DC_OK,
                   dc_multipart_add_payload_json(
                       &multipart, "{\"content\":\"hi\"}"),
                   "multipart payload JSON adds");
    TEST_ASSERT(strstr(dc_string_cstr(&multipart.body),
                       "name=\"payload_json\"") != NULL,
                "multipart payload JSON has canonical field name");
    TEST_ASSERT(strstr(dc_string_cstr(&multipart.body),
                       "Content-Type: application/json") != NULL,
                "multipart payload JSON has JSON content type");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_multipart_add_file(NULL, "a.png", binary,
                                         sizeof(binary), "image/png", NULL),
                   "multipart file rejects null builder");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_multipart_add_file(&multipart, NULL, binary,
                                         sizeof(binary), "image/png", NULL),
                   "multipart file rejects null filename");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_multipart_add_file(&multipart, "a.png", NULL,
                                         sizeof(binary), "image/png", NULL),
                   "multipart file rejects null non-empty data");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_multipart_add_file(&multipart, "../a.png", binary,
                                         sizeof(binary), "image/png", NULL),
                   "multipart file rejects unsafe filename");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_multipart_add_file_named(
                       &multipart, "bad\nname", "a.png", binary,
                       sizeof(binary), "image/png"),
                   "multipart named file rejects CRLF field");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_multipart_add_file_named(
                       &multipart, "custom", "a.png", binary,
                       sizeof(binary), "image/png\r\nX: y"),
                   "multipart named file rejects CRLF content type");
    TEST_ASSERT_EQ(DC_OK,
                   dc_multipart_add_file(&multipart, "a.png", binary,
                                         sizeof(binary), "image/png",
                                         &first_index),
                   "multipart file accepts binary data");
    TEST_ASSERT_EQ(0u, first_index,
                   "multipart first file index is zero");
    TEST_ASSERT_EQ(1u, multipart.file_count,
                   "multipart file count increments");
    TEST_ASSERT(find_bytes((const unsigned char*)multipart.body.data,
                           dc_string_length(&multipart.body), binary,
                           sizeof(binary)) != NULL,
                "multipart body preserves embedded null binary data");
    TEST_ASSERT(strstr(dc_string_cstr(&multipart.body), "files[0]") != NULL,
                "multipart auto file uses files[0] field");

    TEST_ASSERT_EQ(DC_OK,
                   dc_multipart_add_file(&multipart, "zero.bin", NULL,
                                         (size_t)0, NULL, &second_index),
                   "multipart file accepts null zero-length data");
    TEST_ASSERT_EQ(1u, second_index,
                   "multipart second file index increments");
    TEST_ASSERT(find_bytes(
                    (const unsigned char*)multipart.body.data,
                    dc_string_length(&multipart.body),
                    (const unsigned char*)"files[1]", strlen("files[1]")) != NULL,
                "multipart second auto file uses files[1]");
    TEST_ASSERT_EQ(DC_OK,
                   dc_multipart_add_file_named(
                       &multipart, "quoted\"field\\name", "named.bin",
                       binary, sizeof(binary), NULL),
                   "multipart named file escapes disposition field");
    TEST_ASSERT(find_bytes(
                    (const unsigned char*)multipart.body.data,
                    dc_string_length(&multipart.body),
                    (const unsigned char*)"name=\"quoted\\\"field\\\\name\"",
                    strlen("name=\"quoted\\\"field\\\\name\"")) != NULL,
                "multipart named file emits escaped disposition field");

    TEST_ASSERT_EQ(DC_ERROR_INVALID_STATE,
                   dc_multipart_set_boundary(&multipart, "too-late"),
                   "multipart boundary cannot change after parts");
    TEST_ASSERT_EQ(DC_OK, dc_multipart_finish(&multipart),
                   "multipart binary body finishes");
    TEST_ASSERT_EQ(1, multipart.finalized,
                   "multipart finish sets finalized flag");
    TEST_ASSERT(multipart.total_size == dc_string_length(&multipart.body),
                "multipart finished total size equals binary body length");
    TEST_ASSERT(find_bytes((const unsigned char*)multipart.body.data,
                           dc_string_length(&multipart.body), binary,
                           sizeof(binary)) != NULL,
                "multipart finish does not truncate binary data");
    TEST_ASSERT(find_bytes(
                    (const unsigned char*)multipart.body.data,
                    dc_string_length(&multipart.body),
                    (const unsigned char*)"--binary-boundary--\r\n",
                    strlen("--binary-boundary--\r\n")) != NULL,
                "multipart finish appends exact closing boundary");
    finished_length = dc_string_length(&multipart.body);
    TEST_ASSERT_EQ(DC_OK, dc_multipart_finish(&multipart),
                   "multipart finish is idempotent");
    TEST_ASSERT_EQ(finished_length, dc_string_length(&multipart.body),
                   "multipart repeated finish does not append data");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_STATE,
                   dc_multipart_add_field(&multipart, "late", "value"),
                   "multipart rejects field after finish");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_STATE,
                   dc_multipart_add_payload_json(&multipart, "{}"),
                   "multipart rejects payload JSON after finish");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_STATE,
                   dc_multipart_add_file(&multipart, "late.bin", binary,
                                         sizeof(binary), NULL, NULL),
                   "multipart rejects file after finish");

    TEST_ASSERT_EQ(DC_OK, dc_multipart_init(&limited),
                   "multipart per-file limit builder initializes");
    TEST_ASSERT_EQ(DC_OK,
                   dc_multipart_set_limits(&limited, sizeof(binary),
                                           (size_t)0),
                   "multipart per-file exact limit sets");
    TEST_ASSERT_EQ(DC_OK,
                   dc_multipart_add_file(&limited, "exact.bin", binary,
                                         sizeof(binary), NULL, NULL),
                   "multipart accepts exact file size limit");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_multipart_add_file(&limited, "over.bin", binary,
                                         sizeof(binary) + 1u, NULL, NULL),
                   "multipart rejects file over size limit");

    dc_multipart_free(&limited);
    dc_multipart_free(&multipart);
}

typedef struct {
    dc_http_request_t captured;
    int captured_initialized;
    int calls;
    long status_code;
    const char* response_body;
} rest_capture_t;

static dc_status_t rest_capture_init(rest_capture_t* capture) {
    if (!capture) return DC_ERROR_NULL_POINTER;
    memset(capture, 0, sizeof(*capture));
    capture->status_code = 200;
    capture->response_body = "{}";
    dc_status_t st = dc_http_request_init(&capture->captured);
    if (st == DC_OK) capture->captured_initialized = 1;
    return st;
}

static void rest_capture_free(rest_capture_t* capture) {
    if (!capture) return;
    if (capture->captured_initialized) {
        dc_http_request_free(&capture->captured);
    }
    memset(capture, 0, sizeof(*capture));
}

static dc_status_t rest_capture_transport(void* userdata,
                                          const dc_http_request_t* request,
                                          dc_http_response_t* response) {
    rest_capture_t* capture = userdata;
    dc_status_t st = DC_OK;
    if (!capture || !request || !response) return DC_ERROR_NULL_POINTER;
    capture->calls++;
    if (capture->captured_initialized) {
        dc_http_request_free(&capture->captured);
        capture->captured_initialized = 0;
    }
    st = dc_http_request_init(&capture->captured);
    if (st != DC_OK) return st;
    capture->captured_initialized = 1;
    capture->captured.method = request->method;
    capture->captured.timeout_ms = request->timeout_ms;
    st = dc_string_set_cstr(&capture->captured.url,
                            dc_string_cstr(&request->url));
    if (st != DC_OK) return st;
    st = dc_string_set_buffer(&capture->captured.body, request->body.data,
                              request->body.length);
    if (st != DC_OK) return st;
    for (size_t i = 0; i < dc_vec_length(&request->headers); i++) {
        const dc_http_header_t* header = dc_vec_at(&request->headers, i);
        if (!header) continue;
        st = dc_http_request_add_header(
            &capture->captured, dc_string_cstr(&header->name),
            dc_string_cstr(&header->value));
        if (st != DC_OK) return st;
    }
    response->status_code = capture->status_code;
    return dc_string_set_cstr(&response->body, capture->response_body);
}

static dc_rest_client_config_t rest_test_config(rest_capture_t* capture) {
    dc_rest_client_config_t config;
    memset(&config, 0, sizeof(config));
    config.token = "test-token";
    config.auth_type = DC_HTTP_AUTH_BOT;
    config.user_agent =
        "DiscordBot (https://example.test/fishydslib, 1.0) tests";
    config.timeout_ms = 7000u;
    config.max_retries = 1u;
    config.global_rate_limit_per_sec = 50u;
    config.global_window_ms = 1000u;
    config.invalid_request_limit = 10000u;
    config.invalid_request_window_ms = 600000u;
    config.transport = rest_capture_transport;
    config.transport_userdata = capture;
    return config;
}

static void test_rest_request_lifecycle_and_guards(void) {
    static const unsigned char binary[] = {
        0x41u, 0x00u, 0x42u, 0xffu, 0x00u
    };
    dc_rest_request_t request;

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_rest_request_init(NULL),
                   "REST request init rejects null");
    TEST_ASSERT_EQ(DC_OK, dc_rest_request_init(&request),
                   "REST request initializes");
    TEST_ASSERT_EQ(DC_HTTP_GET, request.method,
                   "REST request defaults to GET");
    TEST_ASSERT_EQ(0, request.body_is_json,
                   "REST request defaults to non-JSON");
    TEST_ASSERT_EQ(0, request.is_interaction,
                   "REST request defaults to non-interaction");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_rest_request_set_method(NULL, DC_HTTP_POST),
                   "REST method setter rejects null");
    TEST_ASSERT_EQ(DC_OK,
                   dc_rest_request_set_method(&request, DC_HTTP_POST),
                   "REST method setter accepts POST");
    TEST_ASSERT_EQ(DC_HTTP_POST, request.method,
                   "REST method setter stores POST");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_rest_request_set_path(NULL, "/x"),
                   "REST path setter rejects null request");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_rest_request_set_path(&request, NULL),
                   "REST path setter rejects null path");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_rest_request_set_path(&request, "/x\r\nY: z"),
                   "REST path setter rejects CRLF");
    TEST_ASSERT_EQ(DC_OK,
                   dc_rest_request_set_path(&request, "/channels/1/messages"),
                   "REST path setter accepts API path");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_rest_request_add_header(NULL, "X-Test", "v"),
                   "REST header setter rejects null request");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_rest_request_add_header(&request, "Authorization", "x"),
                   "REST header setter protects Authorization");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_rest_request_add_header(&request, "user-agent", "x"),
                   "REST header setter protects User-Agent case-insensitively");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_rest_request_add_header(&request, "Content-Type",
                                              "text/plain"),
                   "REST header setter rejects unsupported content type");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_rest_request_add_header(&request, "X\nBad", "v"),
                   "REST header setter rejects newline name");
    TEST_ASSERT_EQ(DC_OK,
                   dc_rest_request_add_header(&request, "X-Test", "one"),
                   "REST header setter accepts extension header");
    TEST_ASSERT_EQ(DC_OK,
                   dc_rest_request_add_header(&request, "x-test", "two"),
                   "REST header setter replaces case-insensitive duplicate");
    TEST_ASSERT_EQ(1u, dc_vec_length(&request.headers),
                   "REST header replacement does not append duplicate");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_rest_request_set_body_buffer(NULL, binary,
                                                   sizeof(binary)),
                   "REST binary setter rejects null request");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_rest_request_set_body_buffer(&request, NULL,
                                                   sizeof(binary)),
                   "REST binary setter rejects null non-empty buffer");
    TEST_ASSERT_EQ(DC_OK,
                   dc_rest_request_set_body_buffer(&request, binary,
                                                   sizeof(binary)),
                   "REST binary setter accepts embedded nulls");
    TEST_ASSERT_EQ(sizeof(binary), dc_string_length(&request.body),
                   "REST binary setter preserves explicit length");
    TEST_ASSERT(memcmp(request.body.data, binary, sizeof(binary)) == 0,
                "REST binary setter preserves bytes");
    TEST_ASSERT_EQ(0, request.body_is_json,
                   "REST binary setter clears JSON mode");
    TEST_ASSERT_EQ(DC_OK,
                   dc_rest_request_set_body_buffer(&request, NULL, (size_t)0),
                   "REST null zero buffer clears body");
    TEST_ASSERT_EQ(DC_OK, dc_rest_request_set_body(&request, "text"),
                   "REST text setter accepts text");
    TEST_ASSERT_EQ(DC_OK, dc_rest_request_set_body(&request, NULL),
                   "REST null text clears body");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_rest_request_set_json_body(NULL, "{}"),
                   "REST JSON setter rejects null request");
    TEST_ASSERT_EQ(DC_ERROR_JSON,
                   dc_rest_request_set_json_body(&request, "{]"),
                   "REST JSON setter rejects malformed JSON");
    TEST_ASSERT_EQ(DC_OK,
                   dc_rest_request_set_json_body(&request, "{\"x\":1}"),
                   "REST JSON setter accepts object");
    TEST_ASSERT_EQ(1, request.body_is_json,
                   "REST JSON setter marks JSON mode");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_rest_request_add_header(&request, "Content-Type",
                                              "application/json"),
                   "REST JSON mode prevents caller content-type replacement");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_rest_request_set_timeout(NULL, 1u),
                   "REST timeout setter rejects null");
    TEST_ASSERT_EQ(DC_OK, dc_rest_request_set_timeout(&request, UINT32_MAX),
                   "REST timeout setter accepts uint32 maximum");
    TEST_ASSERT_EQ(UINT32_MAX, request.timeout_ms,
                   "REST timeout setter stores uint32 maximum");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_rest_request_set_interaction(NULL, 1),
                   "REST interaction setter rejects null");
    TEST_ASSERT_EQ(DC_OK, dc_rest_request_set_interaction(&request, -7),
                   "REST interaction setter normalizes truthy input");
    TEST_ASSERT_EQ(1, request.is_interaction,
                   "REST interaction setter stores normalized true");
    TEST_ASSERT_EQ(DC_OK, dc_rest_request_set_interaction(&request, 0),
                   "REST interaction setter accepts false");
    TEST_ASSERT_EQ(0, request.is_interaction,
                   "REST interaction setter stores false");

    dc_rest_request_free(&request);
    dc_rest_request_free(NULL);
}

static void test_rest_client_binary_transport_and_status(void) {
    static const unsigned char binary[] = {
        0x00u, 0x01u, 0x00u, 0x7fu, 0x80u, 0xffu
    };
    rest_capture_t capture;
    dc_rest_client_config_t config;
    dc_rest_client_t* client = NULL;
    dc_rest_request_t request;
    dc_rest_response_t response;

    TEST_ASSERT_EQ(DC_OK, rest_capture_init(&capture),
                   "REST transport capture initializes");
    config = rest_test_config(&capture);
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_rest_client_create(NULL, &client),
                   "REST client create rejects null config");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_rest_client_create(&config, NULL),
                   "REST client create rejects null output");
    config.token = NULL;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_rest_client_create(&config, &client),
                   "REST client create rejects null token");
    config = rest_test_config(&capture);
    config.token = "";
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_rest_client_create(&config, &client),
                   "REST client create rejects empty token");
    config = rest_test_config(&capture);
    config.user_agent = "curl/8";
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_rest_client_create(&config, &client),
                   "REST client create rejects invalid user agent");
    config = rest_test_config(&capture);
    TEST_ASSERT_EQ(DC_OK, dc_rest_client_create(&config, &client),
                   "REST client creates with mock transport");
    TEST_ASSERT_NOT_NULL(client, "REST client output is populated");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_rest_response_init(NULL),
                   "REST response init rejects null");
    TEST_ASSERT_EQ(DC_OK, dc_rest_response_init(&response),
                   "REST response initializes nested state");
    TEST_ASSERT_EQ(DC_OK, dc_rest_request_init(&request),
                   "REST execute request initializes");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_rest_execute(NULL, &request, &response),
                   "REST execute rejects null client");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_rest_execute(client, NULL, &response),
                   "REST execute rejects null request");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_rest_execute(client, &request, NULL),
                   "REST execute rejects null response");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_rest_execute(client, &request, &response),
                   "REST execute rejects empty path");

    TEST_ASSERT_EQ(DC_OK,
                   dc_rest_request_set_method(&request, DC_HTTP_PATCH),
                   "REST binary request sets PATCH");
    TEST_ASSERT_EQ(DC_OK,
                   dc_rest_request_set_path(&request, "/channels/1/messages/2"),
                   "REST binary request sets path");
    TEST_ASSERT_EQ(DC_OK,
                   dc_rest_request_set_body_buffer(&request, binary,
                                                   sizeof(binary)),
                   "REST binary request sets body");
    TEST_ASSERT_EQ(DC_OK,
                   dc_rest_request_add_header(
                       &request, "Content-Type",
                       "multipart/form-data; boundary=binary"),
                   "REST binary request sets multipart content type");
    TEST_ASSERT_EQ(DC_OK, dc_rest_request_set_timeout(&request, 1234u),
                   "REST binary request sets timeout override");
    TEST_ASSERT_EQ(DC_OK, dc_rest_execute(client, &request, &response),
                   "REST binary request executes through mock transport");
    TEST_ASSERT_EQ(1, capture.calls,
                   "REST binary request reaches transport once");
    TEST_ASSERT_EQ(DC_HTTP_PATCH, capture.captured.method,
                   "REST transport receives PATCH method");
    TEST_ASSERT_STR_EQ(
        "https://discord.com/api/v10/channels/1/messages/2",
        dc_string_cstr(&capture.captured.url),
        "REST transport receives expanded API URL");
    TEST_ASSERT_EQ(1234u, capture.captured.timeout_ms,
                   "REST transport receives request timeout override");
    TEST_ASSERT_EQ(sizeof(binary),
                   dc_string_length(&capture.captured.body),
                   "REST transport preserves binary body length");
    TEST_ASSERT(memcmp(capture.captured.body.data, binary,
                       sizeof(binary)) == 0,
                "REST transport preserves every binary body byte");
    TEST_ASSERT_STR_EQ(
        "multipart/form-data; boundary=binary",
        request_header_value(&capture.captured, "Content-Type"),
        "REST transport receives multipart content type");
    TEST_ASSERT_STR_EQ("Bot test-token",
                       request_header_value(&capture.captured,
                                            "Authorization"),
                       "REST transport receives bot authorization");
    TEST_ASSERT_STR_EQ(
        "DiscordBot (https://example.test/fishydslib, 1.0) tests",
        request_header_value(&capture.captured, "User-Agent"),
        "REST transport receives configured user agent");
    TEST_ASSERT_EQ(200, response.http.status_code,
                   "REST response stores successful HTTP status");

    capture.status_code = 403;
    capture.response_body =
        "{\"code\":50013,\"message\":\"Missing Permissions\"}";
    TEST_ASSERT_EQ(DC_OK,
                   dc_rest_request_set_body_buffer(&request, NULL, (size_t)0),
                   "REST error request clears binary body");
    TEST_ASSERT_EQ(DC_OK,
                   dc_rest_request_set_method(&request, DC_HTTP_GET),
                   "REST error request sets GET");
    TEST_ASSERT_EQ(DC_ERROR_FORBIDDEN,
                   dc_rest_execute(client, &request, &response),
                   "REST maps HTTP 403 to forbidden");
    TEST_ASSERT_EQ(403, response.http.status_code,
                   "REST error response stores HTTP status");
    TEST_ASSERT_EQ(50013, response.error.code,
                   "REST parses Discord error code");
    TEST_ASSERT_STR_EQ("Missing Permissions",
                       dc_string_cstr(&response.error.message),
                       "REST parses Discord error message");

    dc_rest_request_free(&request);
    dc_rest_response_free(&response);
    dc_rest_response_free(NULL);
    dc_rest_client_free(client);
    dc_rest_client_free(NULL);
    rest_capture_free(&capture);
}

static void test_component_v2_constructors_and_scalar_boundaries(void) {
    dc_component_t component;
    char label_80[81];
    char label_81[82];
    char custom_100[101];
    char custom_101[102];
    char url_512[513];
    char url_513[514];

    fill_ascii(label_80, (size_t)80, 'L');
    fill_ascii(label_81, (size_t)81, 'L');
    fill_ascii(custom_100, (size_t)100, 'c');
    fill_ascii(custom_101, (size_t)101, 'c');
    fill_ascii(url_512, (size_t)512, 'u');
    fill_ascii(url_513, (size_t)513, 'u');

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_action_row_init(NULL),
                   "V2 action row constructor rejects null");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_action_row_init(&component),
                   "V2 action row constructor succeeds");
    TEST_ASSERT_EQ(DC_COMPONENT_TYPE_ACTION_ROW, component.type,
                   "V2 action row constructor sets type");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_validate(&component),
                   "V2 empty action row is invalid");
    dc_component_free(&component);

    for (int style = (int)DC_BUTTON_STYLE_PRIMARY;
         style <= (int)DC_BUTTON_STYLE_DANGER; style++) {
        TEST_ASSERT_EQ(
            DC_OK,
            dc_component_v2_button_init(&component, (dc_button_style_t)style,
                                        "Button", "button:id"),
            "V2 interactive button constructor accepts bot styles");
        TEST_ASSERT_EQ(DC_OK, dc_component_v2_validate(&component),
                       "V2 interactive button validates");
        TEST_ASSERT_EQ(style, component.style.value,
                       "V2 interactive button stores style");
        dc_component_free(&component);
    }
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_button_init(
                       NULL, DC_BUTTON_STYLE_PRIMARY, "x", "y"),
                   "V2 button constructor rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_button_init(
                       &component, DC_BUTTON_STYLE_PRIMARY, NULL, "y"),
                   "V2 button constructor rejects null label");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_button_init(
                       &component, DC_BUTTON_STYLE_PRIMARY, "x", NULL),
                   "V2 button constructor rejects null custom id");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_button_init(
                       &component, DC_BUTTON_STYLE_LINK, "x", "y"),
                   "V2 interactive button rejects link style");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_button_init(
                       &component, DC_BUTTON_STYLE_PREMIUM, "x", "y"),
                   "V2 interactive button rejects premium style");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_button_init(
                       &component, DC_BUTTON_STYLE_PRIMARY, "", "y"),
                   "V2 button rejects empty label");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_button_init(
                       &component, DC_BUTTON_STYLE_PRIMARY, "x", ""),
                   "V2 button rejects empty custom id");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_button_init(
                       &component, DC_BUTTON_STYLE_PRIMARY, label_80,
                       custom_100),
                   "V2 button accepts exact label and custom-id maxima");
    dc_component_free(&component);
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_button_init(
                       &component, DC_BUTTON_STYLE_PRIMARY, label_81,
                       "id"),
                   "V2 button rejects label over maximum");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_button_init(
                       &component, DC_BUTTON_STYLE_PRIMARY, "x",
                       custom_101),
                   "V2 button rejects custom id over maximum");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_link_button_init(NULL, "x", "https://x"),
                   "V2 link button rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_link_button_init(&component, "", "https://x"),
                   "V2 link button rejects empty label");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_link_button_init(&component, "x", ""),
                   "V2 link button rejects empty URL");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_link_button_init(&component, label_80,
                                                    url_512),
                   "V2 link button accepts exact text maxima");
    TEST_ASSERT_EQ(DC_BUTTON_STYLE_LINK, component.style.value,
                   "V2 link button stores link style");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_validate(&component),
                   "V2 link button validates");
    dc_component_free(&component);
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_link_button_init(&component, "x", url_513),
                   "V2 link button rejects URL over maximum");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_string_select_init(NULL, "select"),
                   "V2 string select rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_string_select_init(&component, ""),
                   "V2 string select rejects empty custom id");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_string_select_init(&component, custom_100),
                   "V2 string select accepts exact custom-id maximum");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_validate(&component),
                   "V2 empty string select does not validate");
    dc_component_free(&component);
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_string_select_init(&component, custom_101),
                   "V2 string select rejects custom id over maximum");

    {
        static const dc_component_type_t auto_types[] = {
            DC_COMPONENT_TYPE_USER_SELECT,
            DC_COMPONENT_TYPE_ROLE_SELECT,
            DC_COMPONENT_TYPE_MENTIONABLE_SELECT,
            DC_COMPONENT_TYPE_CHANNEL_SELECT
        };
        for (size_t i = 0; i < sizeof(auto_types) / sizeof(auto_types[0]); i++) {
            TEST_ASSERT_EQ(
                DC_OK,
                dc_component_v2_auto_select_init(&component, auto_types[i],
                                                 "auto:id"),
                "V2 auto select accepts supported type");
            TEST_ASSERT_EQ(DC_OK, dc_component_v2_validate(&component),
                           "V2 empty auto select validates");
            dc_component_free(&component);
        }
    }
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_auto_select_init(
                       NULL, DC_COMPONENT_TYPE_USER_SELECT, "x"),
                   "V2 auto select rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_auto_select_init(
                       &component, DC_COMPONENT_TYPE_STRING_SELECT, "x"),
                   "V2 auto select rejects string-select type");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_auto_select_init(
                       &component, DC_COMPONENT_TYPE_BUTTON, "x"),
                   "V2 auto select rejects unrelated type");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_text_display_init(NULL, "x"),
                   "V2 text display rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_text_display_init(&component, NULL),
                   "V2 text display rejects null content");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_text_display_init(&component, ""),
                   "V2 text display rejects empty content");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_text_display_init(&component, "# heading"),
                   "V2 text display accepts markdown");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_validate(&component),
                   "V2 text display validates");
    dc_component_free(&component);

    TEST_ASSERT_EQ(DC_OK, dc_component_v2_section_init(&component),
                   "V2 section constructor succeeds");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_validate(&component),
                   "V2 empty section is invalid");
    dc_component_free(&component);
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_media_gallery_init(&component),
                   "V2 gallery constructor succeeds");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_validate(&component),
                   "V2 empty gallery is invalid");
    dc_component_free(&component);
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_container_init(&component),
                   "V2 container constructor succeeds");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_validate(&component),
                   "V2 empty container is invalid");
    dc_component_free(&component);
}

static void test_component_v2_media_file_separator_and_setters(void) {
    dc_component_t component;
    dc_component_t wrong_type;
    char placeholder_150[151];
    char placeholder_151[152];

    fill_ascii(placeholder_150, (size_t)150, 'p');
    fill_ascii(placeholder_151, (size_t)151, 'p');

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_thumbnail_init(NULL, "https://x"),
                   "V2 thumbnail rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_thumbnail_init(&component, NULL),
                   "V2 thumbnail rejects null media");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_thumbnail_init(&component, ""),
                   "V2 thumbnail rejects empty media");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_thumbnail_init(
                       &component, "attachment://thumb.png"),
                   "V2 thumbnail accepts attachment URL");
    TEST_ASSERT_NOT_NULL(component.media,
                         "V2 thumbnail allocates owned media");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_validate(&component),
                   "V2 thumbnail validates");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_set_spoiler(&component, -1),
                   "V2 thumbnail spoiler setter normalizes true");
    TEST_ASSERT_EQ(1, component.spoiler.value,
                   "V2 thumbnail spoiler stores normalized true");
    dc_component_free(&component);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_file_init(NULL, "attachment://x.txt"),
                   "V2 file rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_file_init(&component, NULL),
                   "V2 file rejects null URL");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_file_init(&component, "https://x/file.txt"),
                   "V2 file requires attachment URL");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_file_init(&component, "attachment://"),
                   "V2 file requires attachment filename");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_file_init(&component,
                                             "attachment://report.txt"),
                   "V2 file accepts attachment URL");
    TEST_ASSERT_NOT_NULL(component.file, "V2 file allocates owned media");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_set_spoiler(&component, 0),
                   "V2 file spoiler setter accepts false");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_validate(&component),
                   "V2 file validates");
    dc_component_free(&component);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_separator_init(NULL, 1, 1),
                   "V2 separator rejects null output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_separator_init(&component, 1, 0),
                   "V2 separator rejects spacing zero");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_separator_init(&component, 1, 3),
                   "V2 separator rejects spacing three");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_separator_init(&component, -1, 1),
                   "V2 separator accepts small spacing");
    TEST_ASSERT_EQ(1, component.divider.value,
                   "V2 separator normalizes divider true");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_validate(&component),
                   "V2 separator small spacing validates");
    dc_component_free(&component);
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_separator_init(&component, 0, 2),
                   "V2 separator accepts large spacing");
    TEST_ASSERT_EQ(0, component.divider.value,
                   "V2 separator stores divider false");
    dc_component_free(&component);

    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_button_init(
                       &component, DC_BUTTON_STYLE_PRIMARY, "x", "id"),
                   "V2 scalar test button initializes");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_set_id(NULL, 1),
                   "V2 id setter rejects null");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_set_id(&component, INT32_MAX),
                   "V2 id setter accepts int32 maximum");
    TEST_ASSERT_EQ(INT32_MAX, component.id.value,
                   "V2 id setter stores int32 maximum");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_set_disabled(NULL, 1),
                   "V2 disabled setter rejects null");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_set_disabled(&component, -4),
                   "V2 button disabled setter normalizes true");
    TEST_ASSERT_EQ(1, component.disabled.value,
                   "V2 button disabled setter stores true");
    dc_component_free(&component);

    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_text_display_init(&wrong_type, "text"),
                   "V2 wrong-type text initializes");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_set_disabled(&wrong_type, 1),
                   "V2 disabled setter rejects text display");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_set_placeholder(&wrong_type, "x"),
                   "V2 placeholder setter rejects text display");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_set_select_range(&wrong_type, 0, 1),
                   "V2 range setter rejects text display");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_set_accent_color(&wrong_type, 1u),
                   "V2 accent setter rejects text display");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_set_spoiler(&wrong_type, 1),
                   "V2 spoiler setter rejects text display");
    dc_component_free(&wrong_type);

    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_string_select_init(&component, "select"),
                   "V2 scalar test select initializes");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_set_placeholder(NULL, "x"),
                   "V2 placeholder setter rejects null component");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_set_placeholder(&component, NULL),
                   "V2 placeholder setter rejects null text");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_set_placeholder(&component, ""),
                   "V2 placeholder setter rejects empty text");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_set_placeholder(&component,
                                                   placeholder_150),
                   "V2 placeholder accepts exact maximum");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_set_placeholder(&component,
                                                   placeholder_151),
                   "V2 placeholder rejects over maximum");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_set_select_range(NULL, 0, 1),
                   "V2 range setter rejects null");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_set_select_range(&component, -1, 1),
                   "V2 range setter rejects negative minimum");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_set_select_range(&component, 0, 0),
                   "V2 range setter rejects zero maximum");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_set_select_range(&component, 2, 1),
                   "V2 range setter rejects reversed range");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_set_select_range(&component, 0, 26),
                   "V2 range setter rejects maximum over 25");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_set_select_range(&component, 0, 25),
                   "V2 range setter accepts full legal range");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_set_disabled(&component, 0),
                   "V2 select disabled setter accepts false");
    dc_component_free(&component);

    TEST_ASSERT_EQ(DC_OK, dc_component_v2_container_init(&component),
                   "V2 scalar test container initializes");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_set_accent_color(NULL, 0u),
                   "V2 accent setter rejects null");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_set_accent_color(&component, 0u),
                   "V2 accent setter accepts black");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_set_accent_color(&component, 0xffffffu),
                   "V2 accent setter accepts maximum RGB");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_set_accent_color(&component, 0x1000000u),
                   "V2 accent setter rejects value beyond RGB");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_set_spoiler(&component, 1),
                   "V2 container spoiler setter succeeds");
    dc_component_free(&component);
}

static void test_component_v2_child_and_accessory_ownership(void) {
    dc_component_t row;
    dc_component_t child;
    dc_component_t sixth;
    dc_component_t select;
    dc_component_t section;
    dc_component_t accessory;
    dc_component_t second_accessory;
    dc_component_t container;
    dc_component_t invalid_parent;
    char label[24];
    char custom_id[24];

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_add_child_move(NULL, &child),
                   "V2 child move rejects null parent");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_action_row_init(&row),
                   "V2 ownership row initializes");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_add_child_move(&row, NULL),
                   "V2 child move rejects null child");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_add_child_move(&row, &row),
                   "V2 child move rejects self ownership");
    memset(&child, 0, sizeof(child));
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_add_child_move(&row, &child),
                   "V2 child move rejects uninitialized child");

    for (size_t i = 0; i < DC_COMPONENT_ACTION_ROW_MAX_BUTTONS; i++) {
        int label_written = snprintf(label, sizeof(label), "Button %zu", i);
        int id_written = snprintf(custom_id, sizeof(custom_id), "row:%zu", i);
        TEST_ASSERT(label_written > 0 && (size_t)label_written < sizeof(label),
                    "V2 ownership button label formats");
        TEST_ASSERT(id_written > 0 && (size_t)id_written < sizeof(custom_id),
                    "V2 ownership button custom id formats");
        TEST_ASSERT_EQ(
            DC_OK,
            dc_component_v2_button_init(&child, DC_BUTTON_STYLE_PRIMARY,
                                        label, custom_id),
            "V2 ownership button initializes");
        TEST_ASSERT_EQ(DC_OK,
                       dc_component_v2_add_child_move(&row, &child),
                       "V2 action row accepts button move");
        TEST_ASSERT_EQ(0, child.type,
                       "V2 successful child move resets source type");
        TEST_ASSERT_NULL(child.label.value.data,
                         "V2 successful child move clears source ownership");
    }
    TEST_ASSERT_EQ(DC_COMPONENT_ACTION_ROW_MAX_BUTTONS,
                   dc_vec_length(&row.components),
                   "V2 row reaches exact five-button maximum");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_button_init(
                       &sixth, DC_BUTTON_STYLE_DANGER, "Sixth", "row:sixth"),
                   "V2 sixth button initializes");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_add_child_move(&row, &sixth),
                   "V2 row rejects sixth button");
    TEST_ASSERT_EQ(DC_COMPONENT_TYPE_BUTTON, sixth.type,
                   "V2 failed child move preserves source type");
    TEST_ASSERT_STR_EQ("Sixth", dc_string_cstr(&sixth.label.value),
                       "V2 failed child move preserves source data");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_validate(&row),
                   "V2 five-button row validates");
    dc_component_free(&sixth);
    dc_component_free(&row);

    TEST_ASSERT_EQ(DC_OK, dc_component_v2_action_row_init(&row),
                   "V2 select row initializes");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_string_select_init(&select, "select:one"),
                   "V2 row select initializes");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_select_add_option(
                       &select, "One", "one", NULL, 0),
                   "V2 row select option adds");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_add_child_move(&row, &select),
                   "V2 empty row accepts one select");
    TEST_ASSERT_EQ(0, select.type,
                   "V2 select move resets source");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_button_init(
                       &child, DC_BUTTON_STYLE_PRIMARY, "Button", "mixed"),
                   "V2 mixed-row button initializes");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_add_child_move(&row, &child),
                   "V2 select row rejects additional button");
    TEST_ASSERT_EQ(DC_COMPONENT_TYPE_BUTTON, child.type,
                   "V2 rejected mixed child retains ownership");
    dc_component_free(&child);
    dc_component_free(&row);

    TEST_ASSERT_EQ(DC_OK, dc_component_v2_section_init(&section),
                   "V2 ownership section initializes");
    for (size_t i = 0; i < DC_COMPONENT_SECTION_MAX_CHILDREN; i++) {
        int written = snprintf(label, sizeof(label), "Line %zu", i);
        TEST_ASSERT(written > 0 && (size_t)written < sizeof(label),
                    "V2 section text formats");
        TEST_ASSERT_EQ(DC_OK,
                       dc_component_v2_text_display_init(&child, label),
                       "V2 section text initializes");
        TEST_ASSERT_EQ(DC_OK,
                       dc_component_v2_add_child_move(&section, &child),
                       "V2 section accepts text child");
    }
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_text_display_init(&child, "Fourth"),
                   "V2 fourth section text initializes");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_add_child_move(&section, &child),
                   "V2 section rejects fourth text child");
    TEST_ASSERT_EQ(DC_COMPONENT_TYPE_TEXT_DISPLAY, child.type,
                   "V2 rejected fourth text remains owned by caller");
    dc_component_free(&child);
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_set_accessory_move(NULL, &accessory),
                   "V2 accessory move rejects null section");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_thumbnail_init(
                       &accessory, "https://example.test/thumb.png"),
                   "V2 section thumbnail accessory initializes");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_set_accessory_move(&section, NULL),
                   "V2 accessory move rejects null accessory");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_set_accessory_move(&section, &section),
                   "V2 accessory move rejects self");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_set_accessory_move(&section, &accessory),
                   "V2 section accepts thumbnail accessory move");
    TEST_ASSERT_EQ(0, accessory.type,
                   "V2 successful accessory move resets source");
    TEST_ASSERT_NOT_NULL(section.accessory,
                         "V2 section owns moved accessory");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_button_init(
                       &second_accessory, DC_BUTTON_STYLE_PRIMARY,
                       "Other", "other"),
                   "V2 second accessory initializes");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_set_accessory_move(
                       &section, &second_accessory),
                   "V2 section rejects second accessory");
    TEST_ASSERT_EQ(DC_COMPONENT_TYPE_BUTTON, second_accessory.type,
                   "V2 rejected second accessory remains caller-owned");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_validate(&section),
                   "V2 complete section validates");
    dc_component_free(&second_accessory);
    dc_component_free(&section);

    TEST_ASSERT_EQ(DC_OK, dc_component_v2_container_init(&container),
                   "V2 ownership container initializes");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_text_display_init(&child, "Container text"),
                   "V2 container text initializes");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_add_child_move(&container, &child),
                   "V2 container accepts text display");
    TEST_ASSERT_EQ(0, child.type,
                   "V2 container child move resets source");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_separator_init(&child, 1, 2),
                   "V2 container separator initializes");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_add_child_move(&container, &child),
                   "V2 container accepts separator");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_file_init(&child, "attachment://file.txt"),
                   "V2 container file initializes");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_add_child_move(&container, &child),
                   "V2 container accepts file");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_validate(&container),
                   "V2 container with accepted children validates");

    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_button_init(
                       &child, DC_BUTTON_STYLE_PRIMARY, "No", "no"),
                   "V2 rejected direct button initializes");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_add_child_move(&container, &child),
                   "V2 container rejects direct button child");
    TEST_ASSERT_EQ(DC_COMPONENT_TYPE_BUTTON, child.type,
                   "V2 rejected direct button remains caller-owned");
    dc_component_free(&child);
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_thumbnail_init(&child, "https://x/thumb"),
                   "V2 rejected direct thumbnail initializes");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_add_child_move(&container, &child),
                   "V2 container rejects direct thumbnail child");
    dc_component_free(&child);
    dc_component_free(&container);

    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_text_display_init(&invalid_parent, "Parent"),
                   "V2 invalid parent text initializes");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_text_display_init(&child, "Child"),
                   "V2 invalid-parent child initializes");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_add_child_move(&invalid_parent, &child),
                   "V2 text display rejects children");
    TEST_ASSERT_EQ(DC_COMPONENT_TYPE_TEXT_DISPLAY, child.type,
                   "V2 invalid-parent failure preserves child");
    dc_component_free(&child);
    dc_component_free(&invalid_parent);
}

static void test_component_v2_select_gallery_and_manual_validation(void) {
    dc_component_t select;
    dc_component_t gallery;
    dc_component_t channel_select;
    dc_component_t malformed;
    dc_select_default_value_t default_value;
    char label[32];
    char value[32];
    char text_100[101];
    char text_101[102];
    char description_1024[1025];
    char description_1025[1026];

    fill_ascii(text_100, (size_t)100, 'x');
    fill_ascii(text_101, (size_t)101, 'x');
    fill_ascii(description_1024, (size_t)1024, 'd');
    fill_ascii(description_1025, (size_t)1025, 'd');

    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_string_select_init(&select, "options"),
                   "V2 option-limit select initializes");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_select_add_option(
                       NULL, "x", "x", NULL, 0),
                   "V2 option builder rejects null select");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_select_add_option(
                       &select, NULL, "x", NULL, 0),
                   "V2 option builder rejects null label");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_select_add_option(
                       &select, "x", NULL, NULL, 0),
                   "V2 option builder rejects null value");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_select_add_option(
                       &select, "", "x", NULL, 0),
                   "V2 option builder rejects empty label");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_select_add_option(
                       &select, "x", "", NULL, 0),
                   "V2 option builder rejects empty value");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_select_add_option(
                       &select, text_100, text_100, text_100, 1),
                   "V2 option builder accepts exact string maxima");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_select_add_option(
                       &select, text_101, "x", NULL, 0),
                   "V2 option builder rejects long label");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_select_add_option(
                       &select, "x", text_101, NULL, 0),
                   "V2 option builder rejects long value");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_select_add_option(
                       &select, "x", "x", text_101, 0),
                   "V2 option builder rejects long description");
    for (size_t i = 1; i < DC_COMPONENT_SELECT_MAX_OPTIONS; i++) {
        int label_written = snprintf(label, sizeof(label), "Label %zu", i);
        int value_written = snprintf(value, sizeof(value), "value-%zu", i);
        TEST_ASSERT(label_written > 0 && (size_t)label_written < sizeof(label),
                    "V2 select option label formats");
        TEST_ASSERT(value_written > 0 && (size_t)value_written < sizeof(value),
                    "V2 select option value formats");
        TEST_ASSERT_EQ(DC_OK,
                       dc_component_v2_select_add_option(
                           &select, label, value, NULL, 0),
                       "V2 select accepts option through maximum");
    }
    TEST_ASSERT_EQ(DC_COMPONENT_SELECT_MAX_OPTIONS,
                   dc_vec_length(&select.options),
                   "V2 select reaches 25 options");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_select_add_option(
                       &select, "Overflow", "overflow", NULL, 0),
                   "V2 select rejects 26th option");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_set_select_range(&select, 0, 25),
                   "V2 select accepts range spanning all options");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_validate(&select),
                   "V2 25-option select validates");
    select.max_values.value = 26;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_validate(&select),
                   "V2 validator rejects manually oversized select range");
    select.max_values.value = 25;
    dc_component_free(&select);

    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_auto_select_init(
                       &channel_select, DC_COMPONENT_TYPE_CHANNEL_SELECT,
                       "channels"),
                   "V2 channel select initializes");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_channel_select_add_channel_type(NULL, 0),
                   "V2 channel filter rejects null select");
    {
        static const int valid_types[] = {0, 1, 2, 3, 4, 5, 10,
                                          11, 12, 13, 14, 15, 16};
        for (size_t i = 0; i < sizeof(valid_types) / sizeof(valid_types[0]); i++) {
            TEST_ASSERT_EQ(
                DC_OK,
                dc_component_v2_channel_select_add_channel_type(
                    &channel_select, valid_types[i]),
                "V2 channel select accepts documented channel type");
        }
    }
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_channel_select_add_channel_type(
                       &channel_select, 6),
                   "V2 channel select rejects undocumented channel type");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_validate(&channel_select),
                   "V2 filtered channel select validates");
    memset(&default_value, 0, sizeof(default_value));
    default_value.id = (dc_snowflake_t)123;
    default_value.type = DC_SELECT_DEFAULT_VALUE_TYPE_CHANNEL;
    TEST_ASSERT_EQ(DC_OK,
                   dc_vec_push(&channel_select.default_values,
                               &default_value),
                   "V2 test adds matching channel default");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_validate(&channel_select),
                   "V2 channel default type validates");
    {
        dc_select_default_value_t* stored =
            dc_vec_at(&channel_select.default_values, (size_t)0);
        TEST_ASSERT_NOT_NULL(stored,
                             "V2 stored channel default is accessible");
        stored->type = DC_SELECT_DEFAULT_VALUE_TYPE_USER;
    }
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_validate(&channel_select),
                   "V2 channel select rejects user default type");
    dc_component_free(&channel_select);

    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_string_select_init(&select, "wrong-filter"),
                   "V2 non-channel select initializes");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_channel_select_add_channel_type(
                       &select, DC_CHANNEL_TYPE_GUILD_TEXT),
                   "V2 channel filter rejects non-channel select");
    dc_component_free(&select);

    TEST_ASSERT_EQ(DC_OK, dc_component_v2_media_gallery_init(&gallery),
                   "V2 gallery-limit builder initializes");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_gallery_add_item(
                       NULL, "https://x", NULL, 0),
                   "V2 gallery item rejects null gallery");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_component_v2_gallery_add_item(&gallery, NULL, NULL, 0),
                   "V2 gallery item rejects null media URL");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_gallery_add_item(&gallery, "", NULL, 0),
                   "V2 gallery item rejects empty media URL");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_gallery_add_item(
                       &gallery, "https://example.test/0.png",
                       description_1024, -1),
                   "V2 gallery item accepts exact description maximum");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_gallery_add_item(
                       &gallery, "https://example.test/x.png",
                       description_1025, 0),
                   "V2 gallery item rejects long description");
    for (size_t i = 1; i < DC_COMPONENT_MEDIA_GALLERY_MAX_ITEMS; i++) {
        int written = snprintf(value, sizeof(value), "attachment://%zu.png", i);
        TEST_ASSERT(written > 0 && (size_t)written < sizeof(value),
                    "V2 gallery attachment URL formats");
        TEST_ASSERT_EQ(DC_OK,
                       dc_component_v2_gallery_add_item(
                           &gallery, value, NULL, 0),
                       "V2 gallery accepts item through maximum");
    }
    TEST_ASSERT_EQ(DC_COMPONENT_MEDIA_GALLERY_MAX_ITEMS,
                   dc_vec_length(&gallery.items),
                   "V2 gallery reaches ten items");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_gallery_add_item(
                       &gallery, "https://example.test/overflow.png", NULL,
                       0),
                   "V2 gallery rejects eleventh item");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_validate(&gallery),
                   "V2 ten-item gallery validates");
    dc_component_free(&gallery);

    TEST_ASSERT_EQ(DC_OK, dc_component_init(&malformed),
                   "V2 malformed component initializes");
    malformed.type = DC_COMPONENT_TYPE_TEXT_INPUT;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_validate(&malformed),
                   "V2 message validator rejects modal text input");
    malformed.type = DC_COMPONENT_TYPE_TEXT_DISPLAY;
    malformed.uses_component_type = 1;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_validate(&malformed),
                   "V2 validator rejects interaction response shape");
    malformed.uses_component_type = 0;
    malformed.has_values = 1;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_component_v2_validate(&malformed),
                   "V2 validator rejects interaction values on message component");
    dc_component_free(&malformed);
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_component_v2_validate(NULL),
                   "V2 validator rejects null component");
}

static dc_status_t add_payload_text(dc_message_payload_t* payload,
                                    const char* content,
                                    int32_t id) {
    dc_component_t text;
    dc_status_t st = dc_component_v2_text_display_init(&text, content);
    if (st != DC_OK) return st;
    if (id != 0) {
        st = dc_component_v2_set_id(&text, id);
    }
    if (st == DC_OK) {
        st = dc_message_payload_add_component_move(payload, &text);
    }
    if (st != DC_OK) dc_component_free(&text);
    return st;
}

static dc_status_t add_payload_button_row(dc_message_payload_t* payload,
                                          const char* label,
                                          const char* custom_id) {
    dc_component_t row;
    dc_component_t button;
    dc_status_t st = dc_component_v2_action_row_init(&row);
    if (st != DC_OK) return st;
    st = dc_component_v2_button_init(&button, DC_BUTTON_STYLE_PRIMARY,
                                     label, custom_id);
    if (st == DC_OK) st = dc_component_v2_add_child_move(&row, &button);
    if (st == DC_OK) st = dc_message_payload_add_component_move(payload, &row);
    if (st != DC_OK) {
        dc_component_free(&button);
        dc_component_free(&row);
    }
    return st;
}

static void test_message_payload_modes_flags_and_content(void) {
    dc_message_payload_t payload;
    dc_allowed_mentions_t* mentions = NULL;
    char content_2000[2001];
    char content_2001[2002];

    fill_ascii(content_2000, (size_t)2000, 'm');
    fill_ascii(content_2001, (size_t)2001, 'm');

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_message_payload_init(NULL),
                   "message payload init rejects null");
    TEST_ASSERT_EQ(DC_OK, dc_message_payload_init(&payload),
                   "standard message payload initializes");
    TEST_ASSERT_EQ(0u, payload.flags,
                   "standard payload starts without flags");
    TEST_ASSERT_EQ(0, payload.flags_set,
                   "standard payload starts with flags omitted");
    TEST_ASSERT_EQ(1, payload.has_allowed_mentions,
                   "standard payload enables safe allowed mentions");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_message_payload_validate(&payload),
                   "empty standard payload is invalid");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_message_payload_set_content(NULL, "x"),
                   "message content setter rejects null payload");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_message_payload_set_content(&payload, NULL),
                   "message content setter rejects null content");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_message_payload_set_content(&payload, ""),
                   "message content setter rejects empty content");
    TEST_ASSERT_EQ(DC_OK,
                   dc_message_payload_set_content(&payload, content_2000),
                   "message content setter accepts exact maximum");
    TEST_ASSERT_EQ(2000u, dc_string_length(&payload.content.value),
                   "message content stores exact maximum");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_message_payload_set_content(&payload, content_2001),
                   "message content setter rejects over maximum");
    TEST_ASSERT_EQ(DC_OK, dc_message_payload_validate(&payload),
                   "content-only standard payload validates");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_message_payload_set_flags(NULL, (uint64_t)1u),
                   "message flags setter rejects null payload");
    TEST_ASSERT_EQ(DC_OK,
                   dc_message_payload_set_flags(
                       &payload, (uint64_t)DC_MESSAGE_FLAG_SUPPRESS_EMBEDS),
                   "message flags setter accepts standard flag");
    TEST_ASSERT_EQ((uint64_t)DC_MESSAGE_FLAG_SUPPRESS_EMBEDS, payload.flags,
                   "message flags setter replaces flags");
    TEST_ASSERT_EQ(1, payload.flags_set,
                   "message flags setter marks flags present");
    TEST_ASSERT_EQ(DC_OK,
                   dc_message_payload_add_flags(
                       &payload, (uint64_t)DC_MESSAGE_FLAG_SUPPRESS_NOTIFICATIONS),
                   "message add flags combines flags");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_message_payload_add_flags(
                       NULL, (uint64_t)DC_MESSAGE_FLAG_SUPPRESS_NOTIFICATIONS),
                   "message add flags rejects null payload");
    TEST_ASSERT((payload.flags &
                 (uint64_t)DC_MESSAGE_FLAG_SUPPRESS_NOTIFICATIONS) != 0u,
                "message add flags stores added flag");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_message_payload_enable_components_v2(&payload),
                   "message cannot enable V2 while content is set");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_message_payload_enable_components_v2(NULL),
                   "message V2 enable rejects null payload");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_message_payload_set_flags(
                       &payload, (uint64_t)DC_MESSAGE_FLAG_IS_COMPONENTS_V2),
                   "message cannot replace flags with V2 while content is set");

    mentions = dc_message_payload_allowed_mentions(&payload);
    TEST_ASSERT_NOT_NULL(mentions,
                         "message payload exposes mutable allowed mentions");
    TEST_ASSERT_NULL(dc_message_payload_allowed_mentions(NULL),
                     "message allowed mentions rejects null payload");
    dc_message_payload_free(&payload);
    dc_message_payload_free(&payload);
    dc_message_payload_free(NULL);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_message_payload_init_components_v2(NULL),
                   "V2 message init rejects null");
    TEST_ASSERT_EQ(DC_OK,
                   dc_message_payload_init_components_v2(&payload),
                   "V2 message payload initializes");
    TEST_ASSERT((payload.flags &
                 (uint64_t)DC_MESSAGE_FLAG_IS_COMPONENTS_V2) != 0u,
                "V2 message init sets V2 flag");
    TEST_ASSERT_EQ(1, payload.flags_set,
                   "V2 message init marks flags present");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_message_payload_set_content(&payload, "not allowed"),
                   "V2 message rejects content");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_message_payload_validate(&payload),
                   "empty V2 message is invalid");
    TEST_ASSERT_EQ(DC_OK, add_payload_text(&payload, "V2 content", 0),
                   "V2 message accepts text component");
    TEST_ASSERT_EQ(DC_OK, dc_message_payload_validate(&payload),
                   "V2 message with component validates");
    dc_message_payload_free(&payload);
}

static void test_message_payload_component_limits_and_uniqueness(void) {
    dc_message_payload_t payload;
    dc_component_t component;
    char content[32];

    TEST_ASSERT_EQ(DC_OK,
                   dc_message_payload_init_components_v2(&payload),
                   "V2 40-component payload initializes");
    for (size_t i = 0; i < DC_COMPONENTS_V2_MAX_TOTAL; i++) {
        int written = snprintf(content, sizeof(content), "Component %zu", i);
        TEST_ASSERT(written > 0 && (size_t)written < sizeof(content),
                    "V2 component-limit text formats");
        TEST_ASSERT_EQ(DC_OK, add_payload_text(&payload, content, 0),
                       "V2 payload accepts component through total maximum");
    }
    TEST_ASSERT_EQ(DC_COMPONENTS_V2_MAX_TOTAL,
                   dc_vec_length(&payload.components),
                   "V2 payload reaches exactly 40 total components");
    TEST_ASSERT_EQ(DC_OK, dc_message_payload_validate(&payload),
                   "V2 payload validates at exactly 40 components");
    TEST_ASSERT_EQ(DC_OK, add_payload_text(&payload, "Forty one", 0),
                   "V2 payload composition can stage 41st component");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_message_payload_validate(&payload),
                   "V2 payload rejects 41 total components");
    dc_message_payload_free(&payload);

    TEST_ASSERT_EQ(DC_OK,
                   dc_message_payload_init_components_v2(&payload),
                   "V2 duplicate numeric-id payload initializes");
    TEST_ASSERT_EQ(DC_OK, add_payload_text(&payload, "One", 7),
                   "V2 first numeric id adds");
    TEST_ASSERT_EQ(DC_OK, add_payload_text(&payload, "Two", 7),
                   "V2 second numeric id stages");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_message_payload_validate(&payload),
                   "V2 payload rejects duplicate nonzero component ids");
    dc_message_payload_free(&payload);

    TEST_ASSERT_EQ(DC_OK,
                   dc_message_payload_init_components_v2(&payload),
                   "V2 duplicate zero-id payload initializes");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_text_display_init(&component, "Zero one"),
                   "V2 first explicit-zero component initializes");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_set_id(&component, 0),
                   "V2 first explicit zero id sets");
    TEST_ASSERT_EQ(DC_OK,
                   dc_message_payload_add_component_move(&payload, &component),
                   "V2 first explicit zero component moves");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_text_display_init(&component, "Zero two"),
                   "V2 second explicit-zero component initializes");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_set_id(&component, 0),
                   "V2 second explicit zero id sets");
    TEST_ASSERT_EQ(DC_OK,
                   dc_message_payload_add_component_move(&payload, &component),
                   "V2 second explicit zero component moves");
    TEST_ASSERT_EQ(DC_OK, dc_message_payload_validate(&payload),
                   "V2 payload permits repeated id zero for Discord generation");
    dc_message_payload_free(&payload);

    TEST_ASSERT_EQ(DC_OK,
                   dc_message_payload_init_components_v2(&payload),
                   "V2 duplicate custom-id payload initializes");
    TEST_ASSERT_EQ(DC_OK,
                   add_payload_button_row(&payload, "One", "duplicate"),
                   "V2 first duplicate custom id stages");
    TEST_ASSERT_EQ(DC_OK,
                   add_payload_button_row(&payload, "Two", "duplicate"),
                   "V2 second duplicate custom id stages");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_message_payload_validate(&payload),
                   "V2 payload rejects duplicate custom ids across rows");
    dc_message_payload_free(&payload);

    TEST_ASSERT_EQ(DC_OK, dc_message_payload_init(&payload),
                   "standard five-row payload initializes");
    for (size_t i = 0; i < (size_t)5; i++) {
        int written = snprintf(content, sizeof(content), "standard:%zu", i);
        TEST_ASSERT(written > 0 && (size_t)written < sizeof(content),
                    "standard row custom id formats");
        TEST_ASSERT_EQ(DC_OK,
                       add_payload_button_row(&payload, "Button", content),
                       "standard payload accepts action row through maximum");
    }
    TEST_ASSERT_EQ(DC_OK, dc_message_payload_validate(&payload),
                   "standard payload validates with five action rows");
    TEST_ASSERT_EQ(DC_OK,
                   add_payload_button_row(&payload, "Sixth", "standard:5"),
                   "standard payload stages sixth action row");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_message_payload_validate(&payload),
                   "standard payload rejects sixth action row");
    dc_message_payload_free(&payload);

    TEST_ASSERT_EQ(DC_OK, dc_message_payload_init(&payload),
                   "standard top-level-type payload initializes");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_text_display_init(&component, "Not standard"),
                   "standard invalid top-level component initializes");
    TEST_ASSERT_EQ(DC_OK,
                   dc_message_payload_add_component_move(&payload, &component),
                   "standard payload stages V2-only top-level component");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_message_payload_validate(&payload),
                   "standard payload rejects non-action-row top level");
    dc_message_payload_free(&payload);

    TEST_ASSERT_EQ(DC_OK,
                   dc_message_payload_init_components_v2(&payload),
                   "V2 move-failure payload initializes");
    memset(&component, 0, sizeof(component));
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_message_payload_add_component_move(NULL, &component),
                   "payload component move rejects null payload");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_message_payload_add_component_move(&payload, NULL),
                   "payload component move rejects null component");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_message_payload_add_component_move(&payload, &component),
                   "payload component move rejects uninitialized component");
    TEST_ASSERT_EQ(0, component.type,
                   "payload rejected uninitialized component remains zero");
    TEST_ASSERT_EQ(DC_OK,
                   dc_component_v2_text_display_init(&component, "Owned"),
                   "payload owned component initializes");
    TEST_ASSERT_EQ(DC_OK,
                   dc_message_payload_add_component_move(&payload, &component),
                   "payload accepts valid component move");
    TEST_ASSERT_EQ(0, component.type,
                   "payload successful move resets source type");
    TEST_ASSERT_NULL(component.content.value.data,
                     "payload successful move clears source ownership");
    dc_message_payload_free(&payload);
}

static void test_message_payload_uploads_and_serialization(void) {
    dc_message_payload_t payload;
    dc_string_t json;
    dc_json_doc_t document;
    char filename_255[256];
    char filename_256[257];
    char description_1024[1025];
    char description_1025[1026];

    fill_ascii(filename_255, (size_t)255, 'f');
    fill_ascii(filename_256, (size_t)256, 'f');
    fill_ascii(description_1024, (size_t)1024, 'd');
    fill_ascii(description_1025, (size_t)1025, 'd');

    TEST_ASSERT_EQ(DC_OK, dc_message_payload_init(&payload),
                   "upload payload initializes");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_message_payload_add_upload(NULL, 0u, "x", NULL),
                   "upload metadata rejects null payload");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_message_payload_add_upload(&payload, 0u, NULL, NULL),
                   "upload metadata rejects null filename");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_message_payload_add_upload(&payload, 0u, "", NULL),
                   "upload metadata rejects empty filename");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_message_payload_add_upload(
                       &payload, 0u, filename_256, NULL),
                   "upload metadata rejects filename over maximum");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_message_payload_add_upload(
                       &payload, 0u, "x.bin", description_1025),
                   "upload metadata rejects description over maximum");
    TEST_ASSERT_EQ(DC_OK,
                   dc_message_payload_add_upload(
                       &payload, 0u, filename_255, description_1024),
                   "upload metadata accepts exact string maxima");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_message_payload_add_upload(
                       &payload, 0u, "other.bin", NULL),
                   "upload metadata rejects duplicate index");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_message_payload_add_upload(
                       &payload, 1u, filename_255, NULL),
                   "upload metadata rejects duplicate filename");
    TEST_ASSERT_EQ(DC_OK,
                   dc_message_payload_add_upload(
                       &payload, UINT32_MAX, "last.bin", NULL),
                   "upload metadata accepts uint32 maximum id");
    TEST_ASSERT_EQ(2u, dc_vec_length(&payload.uploads),
                   "upload payload stores unique entries");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_message_payload_validate(&payload),
                   "uploads alone do not make a sendable message");
    TEST_ASSERT_EQ(DC_OK, dc_message_payload_set_content(&payload, "files"),
                   "upload payload adds standard content");
    TEST_ASSERT_EQ(DC_OK, dc_message_payload_validate(&payload),
                   "content plus upload metadata validates");

    TEST_ASSERT_EQ(DC_OK, dc_string_init_from_cstr(&json, "old data"),
                   "serialization output initializes with old data");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_message_payload_to_json(NULL, &json),
                   "payload serializer rejects null payload");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_message_payload_to_json(&payload, NULL),
                   "payload serializer rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_message_payload_to_json(&payload, &json),
                   "payload serializer emits standard payload");
    TEST_ASSERT_EQ('{', dc_string_cstr(&json)[0],
                   "payload serializer overwrites previous output");
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(dc_string_cstr(&json), &document),
                   "serialized upload payload parses as JSON");
    {
        yyjson_val* attachments = yyjson_obj_get(document.root, "attachments");
        yyjson_val* first = yyjson_arr_get(attachments, (size_t)0);
        yyjson_val* second = yyjson_arr_get(attachments, (size_t)1);
        TEST_ASSERT_NOT_NULL(attachments,
                             "serialized payload contains attachments");
        TEST_ASSERT_EQ(2u, yyjson_arr_size(attachments),
                       "serialized payload contains both uploads");
        TEST_ASSERT_EQ(0u, yyjson_get_uint(yyjson_obj_get(first, "id")),
                       "serialized first upload keeps id zero");
        TEST_ASSERT_EQ((uint64_t)UINT32_MAX,
                       yyjson_get_uint(yyjson_obj_get(second, "id")),
                       "serialized second upload keeps uint32 maximum id");
        TEST_ASSERT_STR_EQ(description_1024,
                           yyjson_get_str(yyjson_obj_get(first,
                                                        "description")),
                           "serialized upload keeps max description");
        TEST_ASSERT_NULL(yyjson_obj_get(second, "description"),
                         "serialized upload omits absent description");
        TEST_ASSERT_NOT_NULL(yyjson_obj_get(document.root,
                                            "allowed_mentions"),
                             "serialized payload includes safe mentions");
    }
    dc_json_doc_free(&document);
    dc_string_free(&json);
    dc_message_payload_free(&payload);

    TEST_ASSERT_EQ(DC_OK, dc_message_payload_init(&payload),
                   "oversized-flags payload initializes");
    TEST_ASSERT_EQ(DC_OK, dc_message_payload_set_content(&payload, "flags"),
                   "oversized-flags payload adds content");
    TEST_ASSERT_EQ(DC_OK,
                   dc_message_payload_set_flags(
                       &payload, (uint64_t)INT64_MAX + 1u),
                   "flags setter stores full uint64 domain");
    TEST_ASSERT_EQ(DC_OK, dc_message_payload_validate(&payload),
                   "payload structural validation accepts stored uint64 flag");
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&json),
                   "oversized-flags output initializes");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_message_payload_to_json(&payload, &json),
                   "serializer rejects flags beyond signed JSON writer range");
    dc_string_free(&json);
    dc_message_payload_free(&payload);
}

static dc_gateway_config_t gateway_test_config(void) {
    dc_gateway_config_t config;
    memset(&config, 0, sizeof(config));
    config.token = "gateway-token";
    config.user_agent =
        "DiscordBot (https://example.test/fishydslib, 1.0) tests";
    return config;
}

typedef struct {
    int calls;
    dc_gateway_state_t last_state;
} gateway_state_capture_t;

static void gateway_state_capture(dc_gateway_state_t state, void* userdata) {
    gateway_state_capture_t* capture = userdata;
    if (!capture) return;
    capture->calls++;
    capture->last_state = state;
}

static void test_gateway_close_codes(void) {
    typedef struct {
        int code;
        const char* text;
        int reconnect;
    } close_case_t;
    static const close_case_t cases[] = {
        {4000, "Unknown error", 1},
        {4001, "Unknown opcode", 1},
        {4002, "Decode error", 1},
        {4003, "Not authenticated", 1},
        {4004, "Authentication failed", 0},
        {4005, "Already authenticated", 1},
        {4007, "Invalid seq", 1},
        {4008, "Rate limited", 1},
        {4009, "Session timed out", 1},
        {4010, "Invalid shard", 0},
        {4011, "Sharding required", 0},
        {4012, "Invalid API version", 0},
        {4013, "Invalid intent(s)", 0},
        {4014, "Disallowed intent(s)", 0}
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        TEST_ASSERT_STR_EQ(cases[i].text,
                           dc_gateway_close_code_string(cases[i].code),
                           "gateway close code maps to documented text");
        TEST_ASSERT_EQ(cases[i].reconnect,
                       dc_gateway_close_code_should_reconnect(cases[i].code),
                       "gateway close code maps to reconnect policy");
    }
    TEST_ASSERT_STR_EQ("Unknown close code",
                       dc_gateway_close_code_string(0),
                       "gateway unknown close code maps to fallback text");
    TEST_ASSERT_EQ(1, dc_gateway_close_code_should_reconnect(0),
                   "gateway ordinary close code remains reconnectable");
    TEST_ASSERT_EQ(1, dc_gateway_close_code_should_reconnect(4999),
                   "gateway unknown application code remains reconnectable");
}

static void test_gateway_client_configuration_and_state(void) {
    dc_gateway_config_t config = gateway_test_config();
    dc_gateway_client_t* client = (dc_gateway_client_t*)1;
    dc_gateway_state_t state = DC_GATEWAY_READY;
    gateway_state_capture_t capture;

    memset(&capture, 0, sizeof(capture));
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_gateway_client_create(NULL, &client),
                   "gateway client create rejects null config");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_gateway_client_create(&config, NULL),
                   "gateway client create rejects null output");
    config.token = NULL;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_gateway_client_create(&config, &client),
                   "gateway client create rejects null token");
    config = gateway_test_config();
    config.token = "";
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_gateway_client_create(&config, &client),
                   "gateway client create rejects empty token");

    config = gateway_test_config();
    config.shard_id = 1u;
    config.shard_count = 0u;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_gateway_client_create(&config, &client),
                   "gateway client rejects shard id without count");
    config = gateway_test_config();
    config.shard_id = 2u;
    config.shard_count = 2u;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_gateway_client_create(&config, &client),
                   "gateway client rejects shard id equal to count");
    config = gateway_test_config();
    config.shard_id = 1u;
    config.shard_count = 2u;
    TEST_ASSERT_EQ(DC_OK, dc_gateway_client_create(&config, &client),
                   "gateway client accepts shard id below count");
    dc_gateway_client_free(client);

    config = gateway_test_config();
    config.large_threshold = 49u;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_gateway_client_create(&config, &client),
                   "gateway client rejects threshold below 50");
    config.large_threshold = 50u;
    TEST_ASSERT_EQ(DC_OK, dc_gateway_client_create(&config, &client),
                   "gateway client accepts threshold 50");
    dc_gateway_client_free(client);
    config = gateway_test_config();
    config.large_threshold = 250u;
    TEST_ASSERT_EQ(DC_OK, dc_gateway_client_create(&config, &client),
                   "gateway client accepts threshold 250");
    dc_gateway_client_free(client);
    config = gateway_test_config();
    config.large_threshold = 251u;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_gateway_client_create(&config, &client),
                   "gateway client rejects threshold above 250");

    config = gateway_test_config();
    config.enable_compression = 1;
    config.enable_payload_compression = 1;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_gateway_client_create(&config, &client),
                   "gateway client rejects both compression modes together");
    config = gateway_test_config();
    config.user_agent = "curl/8";
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_gateway_client_create(&config, &client),
                   "gateway client rejects invalid user agent");

    config = gateway_test_config();
    config.enable_compression = 1;
    TEST_ASSERT_EQ(DC_OK, dc_gateway_client_create(&config, &client),
                   "gateway client accepts zlib-stream compression");
    dc_gateway_client_free(client);
    config = gateway_test_config();
    config.enable_payload_compression = 1;
    TEST_ASSERT_EQ(DC_OK, dc_gateway_client_create(&config, &client),
                   "gateway client accepts identify payload compression");
    dc_gateway_client_free(client);

    config = gateway_test_config();
    config.state_callback = gateway_state_capture;
    config.user_data = &capture;
    TEST_ASSERT_EQ(DC_OK, dc_gateway_client_create(&config, &client),
                   "gateway client creates with callbacks");
    TEST_ASSERT_NOT_NULL(client, "gateway client output is populated");
    TEST_ASSERT_EQ(0, capture.calls,
                   "gateway create does not synthesize state callback");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_gateway_client_get_state(NULL, &state),
                   "gateway get state rejects null client");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_gateway_client_get_state(client, NULL),
                   "gateway get state rejects null output");
    TEST_ASSERT_EQ(DC_OK, dc_gateway_client_get_state(client, &state),
                   "gateway get state succeeds");
    TEST_ASSERT_EQ(DC_GATEWAY_DISCONNECTED, state,
                   "gateway client starts disconnected");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_gateway_client_disconnect(NULL),
                   "gateway disconnect rejects null client");
    TEST_ASSERT_EQ(DC_OK, dc_gateway_client_disconnect(client),
                   "gateway disconnected client disconnect is idempotent");
    TEST_ASSERT_EQ(1, capture.calls,
                   "gateway disconnect emits state callback");
    TEST_ASSERT_EQ(DC_GATEWAY_DISCONNECTED, capture.last_state,
                   "gateway disconnect callback reports disconnected");
    dc_gateway_client_free(client);
    dc_gateway_client_free(NULL);
}

static void test_gateway_disconnected_guard_paths(void) {
    dc_gateway_config_t config = gateway_test_config();
    dc_gateway_client_t* client = NULL;
    dc_snowflake_t one_id[] = {(dc_snowflake_t)123};
    dc_snowflake_t many_ids[101];
    char nonce_33[34];

    for (size_t i = 0; i < sizeof(many_ids) / sizeof(many_ids[0]); i++) {
        many_ids[i] = (dc_snowflake_t)(i + 1u);
    }
    fill_ascii(nonce_33, (size_t)33, 'n');
    TEST_ASSERT_EQ(DC_OK, dc_gateway_client_create(&config, &client),
                   "gateway guard client creates");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_gateway_client_connect(NULL, "wss://gateway.discord.gg"),
                   "gateway connect rejects null client");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_gateway_client_connect(client, NULL),
                   "gateway connect rejects null without cached URL");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_gateway_client_connect(client, ""),
                   "gateway connect rejects empty without cached URL");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_gateway_client_process(NULL, 0u),
                   "gateway process rejects null client");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_STATE,
                   dc_gateway_client_process(client, 0u),
                   "gateway process rejects client without context");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_gateway_client_update_presence(NULL, "online", NULL, 0),
                   "gateway presence rejects null client");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_gateway_client_update_presence(client, NULL, NULL, 0),
                   "gateway presence rejects null status");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_STATE,
                   dc_gateway_client_update_presence(client, "online", NULL, 0),
                   "gateway presence requires ready connection");

    TEST_ASSERT_EQ(
        DC_ERROR_NULL_POINTER,
        dc_gateway_client_request_guild_members(
            NULL, (dc_snowflake_t)1, "a", 1u, 0, NULL, (size_t)0,
            NULL),
        "gateway member request rejects null client");
    TEST_ASSERT_EQ(
        DC_ERROR_INVALID_PARAM,
        dc_gateway_client_request_guild_members(
            client, DC_SNOWFLAKE_NULL, "a", 1u, 0, NULL, (size_t)0,
            NULL),
        "gateway member request rejects null guild id");
    TEST_ASSERT_EQ(
        DC_ERROR_INVALID_PARAM,
        dc_gateway_client_request_guild_members(
            client, (dc_snowflake_t)1, NULL, 1u, 0, NULL, (size_t)0,
            NULL),
        "gateway member request requires query or ids");
    TEST_ASSERT_EQ(
        DC_ERROR_INVALID_PARAM,
        dc_gateway_client_request_guild_members(
            client, (dc_snowflake_t)1, "", 0u, 0, one_id, (size_t)1,
            NULL),
        "gateway member request rejects query and ids together");
    TEST_ASSERT_EQ(
        DC_ERROR_INVALID_PARAM,
        dc_gateway_client_request_guild_members(
            client, (dc_snowflake_t)1, "a", 101u, 0, NULL,
            (size_t)0, NULL),
        "gateway member request rejects prefix limit over 100");
    TEST_ASSERT_EQ(
        DC_ERROR_INVALID_PARAM,
        dc_gateway_client_request_guild_members(
            client, (dc_snowflake_t)1, NULL, 0u, 0, many_ids,
            (size_t)101, NULL),
        "gateway member request rejects over 100 user ids");
    TEST_ASSERT_EQ(
        DC_ERROR_INVALID_PARAM,
        dc_gateway_client_request_guild_members(
            client, (dc_snowflake_t)1, "a", 1u, 0, NULL, (size_t)0,
            nonce_33),
        "gateway member request rejects nonce over 32 bytes");
    one_id[0] = DC_SNOWFLAKE_NULL;
    TEST_ASSERT_EQ(
        DC_ERROR_INVALID_PARAM,
        dc_gateway_client_request_guild_members(
            client, (dc_snowflake_t)1, NULL, 0u, 0, one_id, (size_t)1,
            NULL),
        "gateway member request rejects invalid user id");
    one_id[0] = (dc_snowflake_t)123;
    TEST_ASSERT_EQ(
        DC_ERROR_INVALID_PARAM,
        dc_gateway_client_request_guild_members(
            client, (dc_snowflake_t)1, "", 0u, 0, NULL, (size_t)0,
            NULL),
        "gateway all-member request requires member intent");
    TEST_ASSERT_EQ(
        DC_ERROR_INVALID_PARAM,
        dc_gateway_client_request_guild_members(
            client, (dc_snowflake_t)1, "a", 1u, 1, NULL, (size_t)0,
            NULL),
        "gateway presence member request requires presence intent");
    TEST_ASSERT_EQ(
        DC_ERROR_INVALID_STATE,
        dc_gateway_client_request_guild_members(
            client, (dc_snowflake_t)1, "a", 1u, 0, NULL, (size_t)0,
            "nonce"),
        "gateway valid prefix member request reaches state guard");
    TEST_ASSERT_EQ(
        DC_ERROR_INVALID_STATE,
        dc_gateway_client_request_guild_members(
            client, (dc_snowflake_t)1, NULL, 0u, 0, one_id, (size_t)1,
            NULL),
        "gateway valid id member request reaches state guard");
    dc_gateway_client_free(client);

    config = gateway_test_config();
    config.intents = (uint32_t)DC_INTENT_GUILD_MEMBERS |
                     (uint32_t)DC_INTENT_GUILD_PRESENCES;
    TEST_ASSERT_EQ(DC_OK, dc_gateway_client_create(&config, &client),
                   "gateway intent guard client creates");
    TEST_ASSERT_EQ(
        DC_ERROR_INVALID_STATE,
        dc_gateway_client_request_guild_members(
            client, (dc_snowflake_t)1, "", 0u, 1, NULL, (size_t)0,
            NULL),
        "gateway intended all-member request reaches state guard");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_gateway_client_request_soundboard_sounds(
                       NULL, one_id, (size_t)1),
                   "gateway soundboard request rejects null client");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_gateway_client_request_soundboard_sounds(
                       client, NULL, (size_t)1),
                   "gateway soundboard request rejects null ids");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_gateway_client_request_soundboard_sounds(
                       client, one_id, (size_t)0),
                   "gateway soundboard request rejects zero ids");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_STATE,
                   dc_gateway_client_request_soundboard_sounds(
                       client, one_id, (size_t)1),
                   "gateway valid soundboard request reaches state guard");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_gateway_client_update_voice_state(
                       NULL, (dc_snowflake_t)1, DC_SNOWFLAKE_NULL, 0, 0),
                   "gateway voice state rejects null client");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_gateway_client_update_voice_state(
                       client, DC_SNOWFLAKE_NULL, DC_SNOWFLAKE_NULL, 0, 0),
                   "gateway voice state rejects null guild id");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_STATE,
                   dc_gateway_client_update_voice_state(
                       client, (dc_snowflake_t)1, DC_SNOWFLAKE_NULL, -1, 7),
                   "gateway valid disconnect voice update reaches state guard");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_STATE,
                   dc_gateway_client_update_voice_state(
                       client, (dc_snowflake_t)1, (dc_snowflake_t)2, 0, 0),
                   "gateway valid connect voice update reaches state guard");
    dc_gateway_client_free(client);
}

static void test_gateway_event_name_classification(void) {
    typedef struct {
        const char* name;
        dc_gateway_event_kind_t kind;
        int is_thread;
    } event_case_t;
    static const event_case_t cases[] = {
        {"GUILD_UPDATE", DC_GATEWAY_EVENT_GUILD_UPDATE, 0},
        {"GUILD_DELETE", DC_GATEWAY_EVENT_GUILD_DELETE, 0},
        {"CHANNEL_CREATE", DC_GATEWAY_EVENT_CHANNEL_CREATE, 0},
        {"CHANNEL_UPDATE", DC_GATEWAY_EVENT_CHANNEL_UPDATE, 0},
        {"CHANNEL_DELETE", DC_GATEWAY_EVENT_CHANNEL_DELETE, 0},
        {"THREAD_CREATE", DC_GATEWAY_EVENT_THREAD_CREATE, 1},
        {"THREAD_UPDATE", DC_GATEWAY_EVENT_THREAD_UPDATE, 1},
        {"THREAD_DELETE", DC_GATEWAY_EVENT_THREAD_DELETE, 1},
        {"THREAD_LIST_SYNC", DC_GATEWAY_EVENT_THREAD_LIST_SYNC, 1},
        {"THREAD_MEMBER_UPDATE", DC_GATEWAY_EVENT_THREAD_MEMBER_UPDATE, 1},
        {"THREAD_MEMBERS_UPDATE", DC_GATEWAY_EVENT_THREAD_MEMBERS_UPDATE, 1},
        {"READY", DC_GATEWAY_EVENT_READY, 0},
        {"GUILD_CREATE", DC_GATEWAY_EVENT_GUILD_CREATE, 0},
        {"MESSAGE_CREATE", DC_GATEWAY_EVENT_MESSAGE_CREATE, 0},
        {"MESSAGE_UPDATE", DC_GATEWAY_EVENT_MESSAGE_UPDATE, 0},
        {"MESSAGE_DELETE", DC_GATEWAY_EVENT_MESSAGE_DELETE, 0},
        {"MESSAGE_DELETE_BULK", DC_GATEWAY_EVENT_MESSAGE_DELETE_BULK, 0},
        {"INTERACTION_CREATE", DC_GATEWAY_EVENT_INTERACTION_CREATE, 0}
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        TEST_ASSERT_EQ(cases[i].kind,
                       dc_gateway_event_kind_from_name(cases[i].name),
                       "gateway event name maps to kind");
        TEST_ASSERT_EQ(cases[i].is_thread,
                       dc_gateway_event_is_thread_event(cases[i].name),
                       "gateway event name maps to thread classification");
    }
    TEST_ASSERT_EQ(DC_GATEWAY_EVENT_UNKNOWN,
                   dc_gateway_event_kind_from_name(NULL),
                   "gateway event kind rejects null as unknown");
    TEST_ASSERT_EQ(DC_GATEWAY_EVENT_UNKNOWN,
                   dc_gateway_event_kind_from_name(""),
                   "gateway event kind treats empty as unknown");
    TEST_ASSERT_EQ(DC_GATEWAY_EVENT_UNKNOWN,
                   dc_gateway_event_kind_from_name("ready"),
                   "gateway event kind is case sensitive");
    TEST_ASSERT_EQ(0, dc_gateway_event_is_thread_event(NULL),
                   "gateway thread classifier rejects null");
    TEST_ASSERT_EQ(0, dc_gateway_event_is_thread_event("THREAD_CREATE_EXTRA"),
                   "gateway thread classifier requires exact event name");
}

static void test_gateway_event_struct_lifecycles(void) {
    dc_gateway_ready_t ready;
    dc_gateway_guild_create_t guild_create;
    dc_gateway_guild_delete_t guild_delete;
    dc_gateway_message_create_t message_create;
    dc_gateway_message_update_t message_update;
    dc_gateway_message_delete_t message_delete;
    dc_gateway_message_delete_bulk_t bulk_delete;
    dc_gateway_thread_members_update_t members_update;
    dc_gateway_thread_list_sync_t list_sync;

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_gateway_ready_init(NULL),
                   "gateway ready init rejects null");
    TEST_ASSERT_EQ(DC_OK, dc_gateway_ready_init(&ready),
                   "gateway ready initializes");
    TEST_ASSERT_EQ(0u, dc_vec_length(&ready.guilds),
                   "gateway ready starts with no guilds");
    TEST_ASSERT_EQ(0u, dc_vec_length(&ready.shard),
                   "gateway ready starts with no shard values");
    dc_gateway_ready_free(&ready);
    dc_gateway_ready_free(&ready);
    dc_gateway_ready_free(NULL);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_gateway_guild_create_init(NULL),
                   "gateway guild-create init rejects null");
    TEST_ASSERT_EQ(DC_OK, dc_gateway_guild_create_init(&guild_create),
                   "gateway guild-create initializes");
    TEST_ASSERT_EQ(0u, dc_vec_length(&guild_create.members),
                   "gateway guild-create starts with no members");
    TEST_ASSERT_EQ(0u, dc_vec_length(&guild_create.channels),
                   "gateway guild-create starts with no channels");
    dc_gateway_guild_create_free(&guild_create);
    dc_gateway_guild_create_free(&guild_create);
    dc_gateway_guild_create_free(NULL);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_gateway_guild_delete_init(NULL),
                   "gateway guild-delete init rejects null");
    TEST_ASSERT_EQ(DC_OK, dc_gateway_guild_delete_init(&guild_delete),
                   "gateway guild-delete initializes");
    TEST_ASSERT_EQ(0, guild_delete.unavailable.is_set,
                   "gateway guild-delete unavailable starts absent");
    dc_gateway_guild_delete_free(&guild_delete);
    dc_gateway_guild_delete_free(NULL);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_gateway_message_create_init(NULL),
                   "gateway message-create init rejects null");
    TEST_ASSERT_EQ(DC_OK,
                   dc_gateway_message_create_init(&message_create),
                   "gateway message-create initializes");
    TEST_ASSERT_EQ(0, message_create.has_member,
                   "gateway message-create starts without member");
    dc_gateway_message_create_free(&message_create);
    dc_gateway_message_create_free(&message_create);
    dc_gateway_message_create_free(NULL);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_gateway_message_update_init(NULL),
                   "gateway message-update init rejects null");
    TEST_ASSERT_EQ(DC_OK,
                   dc_gateway_message_update_init(&message_update),
                   "gateway message-update initializes");
    TEST_ASSERT_EQ(0, message_update.content.is_set,
                   "gateway message-update starts without content");
    dc_gateway_message_update_free(&message_update);
    dc_gateway_message_update_free(&message_update);
    dc_gateway_message_update_free(NULL);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_gateway_message_delete_init(NULL),
                   "gateway message-delete init rejects null");
    TEST_ASSERT_EQ(DC_OK,
                   dc_gateway_message_delete_init(&message_delete),
                   "gateway message-delete initializes");
    dc_gateway_message_delete_free(&message_delete);
    dc_gateway_message_delete_free(NULL);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_gateway_message_delete_bulk_init(NULL),
                   "gateway bulk-delete init rejects null");
    TEST_ASSERT_EQ(DC_OK,
                   dc_gateway_message_delete_bulk_init(&bulk_delete),
                   "gateway bulk-delete initializes");
    TEST_ASSERT_EQ(0u, dc_vec_length(&bulk_delete.ids),
                   "gateway bulk-delete starts with no ids");
    dc_gateway_message_delete_bulk_free(&bulk_delete);
    dc_gateway_message_delete_bulk_free(&bulk_delete);
    dc_gateway_message_delete_bulk_free(NULL);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_gateway_thread_members_update_init(NULL),
                   "gateway thread-members init rejects null");
    TEST_ASSERT_EQ(DC_OK,
                   dc_gateway_thread_members_update_init(&members_update),
                   "gateway thread-members initializes");
    TEST_ASSERT_EQ(0u, dc_vec_length(&members_update.members),
                   "gateway thread-members starts empty");
    dc_gateway_thread_members_update_free(&members_update);
    dc_gateway_thread_members_update_free(&members_update);
    dc_gateway_thread_members_update_free(NULL);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_gateway_thread_list_sync_init(NULL),
                   "gateway thread-list init rejects null");
    TEST_ASSERT_EQ(DC_OK, dc_gateway_thread_list_sync_init(&list_sync),
                   "gateway thread-list initializes");
    TEST_ASSERT_EQ(0u, dc_vec_length(&list_sync.channel_ids),
                   "gateway thread-list starts without channel ids");
    TEST_ASSERT_EQ(0u, dc_vec_length(&list_sync.threads),
                   "gateway thread-list starts without threads");
    dc_gateway_thread_list_sync_free(&list_sync);
    dc_gateway_thread_list_sync_free(&list_sync);
    dc_gateway_thread_list_sync_free(NULL);
}

static void test_gateway_event_parser_null_and_malformed_guards(void) {
    dc_gateway_ready_t ready;
    dc_gateway_guild_create_t guild_create;
    dc_guild_t guild;
    dc_gateway_guild_delete_t guild_delete;
    dc_message_t message;
    dc_gateway_message_create_t full_message;
    dc_gateway_message_update_t message_update;
    dc_gateway_message_delete_t message_delete;
    dc_gateway_message_delete_bulk_t bulk_delete;
    dc_interaction_t interaction;
    dc_channel_t channel;
    dc_channel_thread_member_t thread_member;
    dc_gateway_thread_members_update_t members_update;
    dc_gateway_thread_list_sync_t list_sync;

#define TEST_EVENT_NULL_GUARDS(function_name, output_ptr, label_text)          \
    do {                                                                       \
        TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,                                  \
                       function_name(NULL, output_ptr),                        \
                       label_text " rejects null JSON");                      \
        TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, function_name("{}", NULL),      \
                       label_text " rejects null output");                    \
        TEST_ASSERT_EQ(DC_ERROR_JSON, function_name("{", output_ptr),         \
                       label_text " rejects malformed JSON");                 \
    } while (0)

    TEST_EVENT_NULL_GUARDS(dc_gateway_event_parse_ready, &ready,
                           "gateway READY parser");
    TEST_EVENT_NULL_GUARDS(dc_gateway_event_parse_guild_create, &guild_create,
                           "gateway GUILD_CREATE parser");
    TEST_EVENT_NULL_GUARDS(dc_gateway_event_parse_guild_update, &guild,
                           "gateway GUILD_UPDATE parser");
    TEST_EVENT_NULL_GUARDS(dc_gateway_event_parse_guild_delete, &guild_delete,
                           "gateway GUILD_DELETE parser");
    TEST_EVENT_NULL_GUARDS(dc_gateway_event_parse_message_create, &message,
                           "gateway MESSAGE_CREATE parser");
    TEST_EVENT_NULL_GUARDS(dc_gateway_event_parse_message_create_full,
                           &full_message,
                           "gateway full MESSAGE_CREATE parser");
    TEST_EVENT_NULL_GUARDS(dc_gateway_event_parse_message_update,
                           &message_update,
                           "gateway MESSAGE_UPDATE parser");
    TEST_EVENT_NULL_GUARDS(dc_gateway_event_parse_message_delete,
                           &message_delete,
                           "gateway MESSAGE_DELETE parser");
    TEST_EVENT_NULL_GUARDS(dc_gateway_event_parse_message_delete_bulk,
                           &bulk_delete,
                           "gateway bulk MESSAGE_DELETE parser");
    TEST_EVENT_NULL_GUARDS(dc_gateway_event_parse_interaction_create,
                           &interaction,
                           "gateway INTERACTION_CREATE parser");
    TEST_EVENT_NULL_GUARDS(dc_gateway_event_parse_channel, &channel,
                           "gateway channel parser");
    TEST_EVENT_NULL_GUARDS(dc_gateway_event_parse_thread_channel, &channel,
                           "gateway thread channel parser");
    TEST_EVENT_NULL_GUARDS(dc_gateway_event_parse_thread_member, &thread_member,
                           "gateway thread member parser");
    TEST_EVENT_NULL_GUARDS(dc_gateway_event_parse_thread_members_update,
                           &members_update,
                           "gateway thread members parser");
    TEST_EVENT_NULL_GUARDS(dc_gateway_event_parse_thread_list_sync, &list_sync,
                           "gateway thread list parser");

#undef TEST_EVENT_NULL_GUARDS
}

static void test_gateway_event_parser_representative_payloads(void) {
    static const char ready_json[] =
        "{\"v\":10,\"user\":{\"id\":\"12345\",\"username\":\"Bot\"},"
        "\"guilds\":[{\"id\":\"22222\",\"unavailable\":true}],"
        "\"session_id\":\"session\","
        "\"resume_gateway_url\":\"wss://resume.discord.gg\","
        "\"shard\":[0,2],\"application\":{\"id\":\"98765\"}}";
    static const char guild_create_json[] =
        "{\"id\":\"1001\",\"name\":\"Guild\","
        "\"joined_at\":\"2024-01-01T00:00:00.000Z\","
        "\"large\":false,\"unavailable\":false,\"member_count\":2,"
        "\"members\":[],\"channels\":[],\"threads\":[],"
        "\"voice_states\":[],\"presences\":[]}";
    static const char guild_update_json[] =
        "{\"id\":\"1001\",\"name\":\"Renamed\","
        "\"owner_id\":\"5\",\"features\":[\"COMMUNITY\"]}";
    static const char message_json[] =
        "{\"id\":\"9001\",\"channel_id\":\"9002\","
        "\"guild_id\":\"9003\",\"content\":\"hello\","
        "\"author\":{\"id\":\"9004\",\"username\":\"User\"},"
        "\"timestamp\":\"2024-01-01T00:00:00.000Z\"}";
    dc_gateway_ready_t ready;
    dc_gateway_guild_create_t guild_create;
    dc_guild_t guild;
    dc_gateway_guild_delete_t guild_delete;
    dc_message_t legacy_message;
    dc_gateway_message_create_t message;
    dc_gateway_message_update_t update;
    dc_gateway_message_delete_t message_delete;
    dc_gateway_message_delete_bulk_t bulk_delete;
    dc_interaction_t interaction;
    dc_channel_t channel;
    dc_channel_thread_member_t thread_member;
    dc_gateway_thread_members_update_t members_update;
    dc_gateway_thread_list_sync_t list_sync;

    TEST_ASSERT_EQ(DC_OK, dc_gateway_event_parse_ready(ready_json, &ready),
                   "gateway READY parser accepts representative payload");
    TEST_ASSERT_EQ(10, ready.v, "gateway READY stores version");
    TEST_ASSERT_EQ((dc_snowflake_t)98765, ready.application_id.value,
                   "gateway READY extracts application object id");
    TEST_ASSERT_EQ(2u, dc_vec_length(&ready.shard),
                   "gateway READY stores shard pair");
    dc_gateway_ready_free(&ready);

    TEST_ASSERT_EQ(DC_OK,
                   dc_gateway_event_parse_guild_create(guild_create_json,
                                                       &guild_create),
                   "gateway GUILD_CREATE accepts representative payload");
    TEST_ASSERT_EQ((dc_snowflake_t)1001, guild_create.guild.id,
                   "gateway GUILD_CREATE stores guild id");
    TEST_ASSERT_EQ(2, guild_create.member_count,
                   "gateway GUILD_CREATE stores member count");
    dc_gateway_guild_create_free(&guild_create);

    TEST_ASSERT_EQ(DC_OK,
                   dc_gateway_event_parse_guild_update(guild_update_json,
                                                       &guild),
                   "gateway GUILD_UPDATE accepts representative payload");
    TEST_ASSERT_STR_EQ("Renamed", dc_string_cstr(&guild.name),
                       "gateway GUILD_UPDATE stores name");
    dc_guild_free(&guild);

    TEST_ASSERT_EQ(DC_OK,
                   dc_gateway_event_parse_guild_delete(
                       "{\"id\":\"1001\",\"unavailable\":true}",
                       &guild_delete),
                   "gateway GUILD_DELETE accepts unavailable payload");
    TEST_ASSERT_EQ(1, guild_delete.unavailable.value,
                   "gateway GUILD_DELETE stores unavailable true");
    dc_gateway_guild_delete_free(&guild_delete);

    TEST_ASSERT_EQ(DC_OK,
                   dc_gateway_event_parse_message_create(message_json,
                                                         &legacy_message),
                   "gateway legacy MESSAGE_CREATE accepts representative payload");
    TEST_ASSERT_EQ((dc_snowflake_t)9001, legacy_message.id,
                   "gateway legacy MESSAGE_CREATE stores message id");
    dc_message_free(&legacy_message);

    TEST_ASSERT_EQ(DC_OK,
                   dc_gateway_event_parse_message_create_full(message_json,
                                                              &message),
                   "gateway MESSAGE_CREATE accepts representative payload");
    TEST_ASSERT_EQ((dc_snowflake_t)9001, message.message.id,
                   "gateway MESSAGE_CREATE stores message id");
    TEST_ASSERT_EQ((dc_snowflake_t)9003, message.guild_id.value,
                   "gateway MESSAGE_CREATE stores guild context");
    dc_gateway_message_create_free(&message);

    TEST_ASSERT_EQ(DC_OK,
                   dc_gateway_event_parse_message_update(
                       "{\"id\":\"9001\",\"channel_id\":\"9002\","
                       "\"content\":\"edited\",\"pinned\":true}",
                       &update),
                   "gateway MESSAGE_UPDATE accepts partial payload");
    TEST_ASSERT_EQ(1, update.content.is_set,
                   "gateway MESSAGE_UPDATE marks content present");
    TEST_ASSERT_EQ(1, update.pinned.value,
                   "gateway MESSAGE_UPDATE stores pinned true");
    dc_gateway_message_update_free(&update);

    TEST_ASSERT_EQ(DC_OK,
                   dc_gateway_event_parse_message_delete(
                       "{\"id\":\"1\",\"channel_id\":\"2\"}",
                       &message_delete),
                   "gateway MESSAGE_DELETE accepts DM payload");
    TEST_ASSERT_EQ(0, message_delete.guild_id.is_set,
                   "gateway MESSAGE_DELETE leaves absent guild unset");
    dc_gateway_message_delete_free(&message_delete);

    TEST_ASSERT_EQ(DC_OK,
                   dc_gateway_event_parse_message_delete_bulk(
                       "{\"ids\":[\"1\",\"2\"],\"channel_id\":\"3\","
                       "\"guild_id\":\"4\"}",
                       &bulk_delete),
                   "gateway bulk MESSAGE_DELETE accepts id array");
    TEST_ASSERT_EQ(2u, dc_vec_length(&bulk_delete.ids),
                   "gateway bulk MESSAGE_DELETE stores all ids");
    dc_gateway_message_delete_bulk_free(&bulk_delete);

    TEST_ASSERT_EQ(
        DC_OK,
        dc_gateway_event_parse_interaction_create(
            "{\"id\":\"101\",\"application_id\":\"202\",\"type\":2,"
            "\"data\":{\"id\":\"303\",\"name\":\"ping\",\"type\":1},"
            "\"channel_id\":\"404\","
            "\"user\":{\"id\":\"505\",\"username\":\"User\"},"
            "\"token\":\"interaction-token\",\"version\":1}",
            &interaction),
        "gateway INTERACTION_CREATE accepts command payload");
    TEST_ASSERT_EQ(DC_INTERACTION_TYPE_APPLICATION_COMMAND, interaction.type,
                   "gateway INTERACTION_CREATE stores interaction type");
    TEST_ASSERT_STR_EQ("ping", dc_string_cstr(&interaction.data.name),
                       "gateway INTERACTION_CREATE stores command name");
    dc_interaction_free(&interaction);

    TEST_ASSERT_EQ(DC_OK,
                   dc_gateway_event_parse_channel(
                       "{\"id\":\"10\",\"type\":0,\"name\":\"general\"}",
                       &channel),
                   "gateway channel parser accepts basic channel");
    TEST_ASSERT_EQ((dc_snowflake_t)10, channel.id,
                   "gateway channel parser stores id");
    dc_channel_free(&channel);
    TEST_ASSERT_EQ(DC_OK,
                   dc_gateway_event_parse_thread_channel(
                       "{\"id\":\"11\",\"type\":11,\"name\":\"thread\"}",
                       &channel),
                   "gateway thread channel parser accepts public thread");
    TEST_ASSERT_EQ(DC_CHANNEL_TYPE_PUBLIC_THREAD, channel.type,
                   "gateway thread channel parser stores type");
    dc_channel_free(&channel);

    TEST_ASSERT_EQ(DC_OK,
                   dc_gateway_event_parse_thread_member(
                       "{\"id\":\"11\",\"user_id\":\"12\","
                       "\"join_timestamp\":\"2024-01-01T00:00:00.000Z\","
                       "\"flags\":0}",
                       &thread_member),
                   "gateway thread member parser accepts representative payload");
    TEST_ASSERT_EQ((dc_snowflake_t)12, thread_member.user_id.value,
                   "gateway thread member parser stores user id");
    dc_channel_thread_member_free(&thread_member);

    TEST_ASSERT_EQ(DC_OK,
                   dc_gateway_event_parse_thread_members_update(
                       "{\"guild_id\":\"20\",\"id\":\"21\","
                       "\"added_members\":[],\"removed_member_ids\":[\"22\"]}",
                       &members_update),
                   "gateway thread members parser accepts delta payload");
    TEST_ASSERT_EQ(1u, dc_vec_length(&members_update.removed_member_ids),
                   "gateway thread members parser stores removed ids");
    dc_gateway_thread_members_update_free(&members_update);

    TEST_ASSERT_EQ(DC_OK,
                   dc_gateway_event_parse_thread_list_sync(
                       "{\"guild_id\":\"20\",\"channel_ids\":[\"30\"],"
                       "\"threads\":[],\"members\":[]}",
                       &list_sync),
                   "gateway thread list parser accepts empty sync payload");
    TEST_ASSERT_EQ(1u, dc_vec_length(&list_sync.channel_ids),
                   "gateway thread list parser stores channel ids");
    dc_gateway_thread_list_sync_free(&list_sync);

    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   dc_gateway_event_parse_thread_member(
                       "{\"id\":7,\"user_id\":\"8\"}",
                       &thread_member),
                   "gateway thread member rejects numeric snowflake");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   dc_gateway_event_parse_thread_members_update(
                       "{\"removed_member_ids\":[7]}", &members_update),
                   "gateway thread members rejects numeric removed id");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   dc_gateway_event_parse_thread_list_sync(
                       "{\"channel_ids\":{}}", &list_sync),
                   "gateway thread list rejects non-array channel ids");
}

int main(void) {
    test_init();
    TEST_SUITE_BEGIN("Extended Transport, Gateway, and Components V2 Tests");

    test_http_request_lifecycle_and_binary_body();
    test_http_url_and_header_validation();
    test_http_json_response_and_execute_guards();
    test_http_compliance_urls_and_user_agents();
    test_http_compliance_content_auth_and_query();
    test_http_compliance_json_error_and_rate_limits();
    test_multipart_lifecycle_boundaries_and_limits();
    test_multipart_fields_files_and_binary_integrity();
    test_rest_request_lifecycle_and_guards();
    test_rest_client_binary_transport_and_status();
    test_component_v2_constructors_and_scalar_boundaries();
    test_component_v2_media_file_separator_and_setters();
    test_component_v2_child_and_accessory_ownership();
    test_component_v2_select_gallery_and_manual_validation();
    test_message_payload_modes_flags_and_content();
    test_message_payload_component_limits_and_uniqueness();
    test_message_payload_uploads_and_serialization();
    test_gateway_close_codes();
    test_gateway_client_configuration_and_state();
    test_gateway_disconnected_guard_paths();
    test_gateway_event_name_classification();
    test_gateway_event_struct_lifecycles();
    test_gateway_event_parser_null_and_malformed_guards();
    test_gateway_event_parser_representative_payloads();

    test_cleanup();
    TEST_SUITE_END("Extended Transport, Gateway, and Components V2 Tests");
}
