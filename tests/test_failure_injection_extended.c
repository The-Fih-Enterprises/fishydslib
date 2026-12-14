/**
 * @file test_failure_injection_extended.c
 * @brief Deterministic allocation-failure coverage for multi-allocation APIs.
 *
 * This executable intentionally has a standalone main.  It installs a
 * malloc-backed dc_alloc hook for one scenario at a time, fails the Nth
 * allocation/reallocation attempt, verifies the operation's failure contract,
 * cleans up every object, and restores the previously installed global hooks.
 * Confirmed library defects are emitted as named XFAIL records whose complete
 * repair requirements live in TESTING_TODO.mdx; every other mismatch remains a
 * hard test failure.
 */

#include "client/dc_components_v2.h"
#include "client/dc_message_payload.h"
#include "core/dc_alloc.h"
#include "core/dc_string.h"
#include "core/dc_vec.h"
#include "http/dc_http.h"
#include "http/dc_http_compliance.h"
#include "json/dc_json.h"
#include "model/dc_user.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FI_MAX_LIVE ((size_t)4096)
#define FI_MAX_FAILPOINTS ((size_t)256)

typedef struct {
    void* pointer;
    size_t size;
} fi_record_t;

typedef struct {
    size_t fail_at;
    size_t attempts;
    size_t live_count;
    size_t peak_live_count;
    size_t invalid_free_count;
    size_t invalid_realloc_count;
    int injected;
    int system_oom;
    int record_overflow;
    fi_record_t records[FI_MAX_LIVE];
} fi_state_t;

typedef struct {
    dc_alloc_hooks_t saved_hooks;
    int active;
} fi_scope_t;

typedef struct {
    size_t attempts;
    int injected;
    int succeeded;
} scenario_result_t;

typedef scenario_result_t (*scenario_fn_t)(size_t fail_at);

static fi_state_t g_fi;
static size_t g_failures;
static size_t g_expected_failures;

static void failf(const char* scenario, size_t fail_at, const char* format, ...)
    DC_PRINTF_LIKE(3, 4);
static void failf(const char* scenario, size_t fail_at, const char* format, ...) {
    va_list args;
    g_failures++;
    (void)fprintf(stderr, "FAIL [%s fail_at=%zu] ", scenario, fail_at);
    va_start(args, format);
    (void)vfprintf(stderr, format, args);
    va_end(args);
    (void)fputc('\n', stderr);
}

static void expected_failuref(const char* issue, const char* scenario,
                              size_t fail_at, const char* format, ...)
    DC_PRINTF_LIKE(4, 5);
static void expected_failuref(const char* issue, const char* scenario,
                              size_t fail_at, const char* format, ...) {
    va_list args;
    g_expected_failures++;
    (void)fprintf(stderr, "XFAIL [%s] [%s fail_at=%zu] ", issue, scenario,
                  fail_at);
    va_start(args, format);
    (void)vfprintf(stderr, format, args);
    va_end(args);
    (void)fputc('\n', stderr);
}

static void expect_true(const char* scenario, size_t fail_at, int condition,
                        const char* message) {
    if (!condition) failf(scenario, fail_at, "%s", message);
}

static void expect_status(const char* scenario, size_t fail_at,
                          dc_status_t expected, dc_status_t observed) {
    if (expected != observed) {
        failf(scenario, fail_at, "status: expected %s (%d), observed %s (%d)",
              dc_status_string(expected), (int)expected,
              dc_status_string(observed), (int)observed);
    }
}

static size_t fi_find_record(const void* pointer) {
    size_t i = 0;
    for (i = 0; i < FI_MAX_LIVE; i++) {
        if (g_fi.records[i].pointer == pointer) return i;
    }
    return FI_MAX_LIVE;
}

static size_t fi_find_empty_record(void) {
    size_t i = 0;
    for (i = 0; i < FI_MAX_LIVE; i++) {
        if (!g_fi.records[i].pointer) return i;
    }
    return FI_MAX_LIVE;
}

static int fi_should_fail(void) {
    g_fi.attempts++;
    if (g_fi.attempts == g_fi.fail_at) {
        g_fi.injected = 1;
        return 1;
    }
    return 0;
}

static void* fi_alloc(size_t size) {
    size_t slot = 0;
    void* pointer = NULL;
    if (fi_should_fail()) return NULL;

    pointer = malloc(size);
    if (!pointer) {
        g_fi.system_oom = 1;
        return NULL;
    }
    slot = fi_find_empty_record();
    if (slot == FI_MAX_LIVE) {
        g_fi.record_overflow = 1;
        free(pointer);
        return NULL;
    }
    g_fi.records[slot].pointer = pointer;
    g_fi.records[slot].size = size;
    g_fi.live_count++;
    if (g_fi.live_count > g_fi.peak_live_count) {
        g_fi.peak_live_count = g_fi.live_count;
    }
    return pointer;
}

static void* fi_realloc(void* pointer, size_t size) {
    size_t slot = 0;
    void* resized = NULL;
    if (!pointer) return fi_alloc(size);
    slot = fi_find_record(pointer);
    if (slot == FI_MAX_LIVE) {
        g_fi.invalid_realloc_count++;
        return NULL;
    }
    if (fi_should_fail()) return NULL;

    resized = realloc(pointer, size);
    if (!resized) {
        g_fi.system_oom = 1;
        return NULL;
    }
    g_fi.records[slot].pointer = resized;
    g_fi.records[slot].size = size;
    return resized;
}

static void fi_free(void* pointer) {
    size_t slot = 0;
    if (!pointer) return;
    slot = fi_find_record(pointer);
    if (slot == FI_MAX_LIVE) {
        g_fi.invalid_free_count++;
        return;
    }
    g_fi.records[slot].pointer = NULL;
    g_fi.records[slot].size = 0;
    g_fi.live_count--;
    free(pointer);
}

static int fi_scope_begin(fi_scope_t* scope, const char* scenario,
                          size_t fail_at) {
    dc_alloc_hooks_t hooks;
    dc_status_t status = DC_OK;
    if (!scope) return 0;
    memset(scope, 0, sizeof(*scope));
    memset(&g_fi, 0, sizeof(g_fi));
    g_fi.fail_at = (size_t)-1;

    status = dc_alloc_get_hooks(&scope->saved_hooks);
    if (status != DC_OK) {
        expect_status(scenario, fail_at, DC_OK, status);
        return 0;
    }
    hooks.alloc = fi_alloc;
    hooks.realloc = fi_realloc;
    hooks.free = fi_free;
    status = dc_alloc_set_hooks(&hooks);
    if (status != DC_OK) {
        expect_status(scenario, fail_at, DC_OK, status);
        return 0;
    }
    scope->active = 1;
    return 1;
}

static void fi_arm(size_t fail_at) {
    g_fi.fail_at = fail_at;
    g_fi.attempts = 0;
    g_fi.injected = 0;
}

static scenario_result_t fi_capture_result(dc_status_t status) {
    scenario_result_t result;
    result.attempts = g_fi.attempts;
    result.injected = g_fi.injected;
    result.succeeded = status == DC_OK;
    g_fi.fail_at = (size_t)-1;
    return result;
}

static void fi_force_release_records(void) {
    size_t i = 0;
    for (i = 0; i < FI_MAX_LIVE; i++) {
        if (g_fi.records[i].pointer) {
            free(g_fi.records[i].pointer);
            g_fi.records[i].pointer = NULL;
            g_fi.records[i].size = 0;
        }
    }
    g_fi.live_count = 0;
}

static void fi_scope_end(fi_scope_t* scope, const char* scenario,
                         size_t fail_at) {
    dc_alloc_hooks_t restored;
    dc_status_t status = DC_OK;
    size_t leaked = g_fi.live_count;

    if (g_fi.invalid_free_count != 0) {
        failf(scenario, fail_at,
              "invalid/double free: expected 0, observed %zu",
              g_fi.invalid_free_count);
    }
    if (g_fi.invalid_realloc_count != 0) {
        failf(scenario, fail_at,
              "realloc of unowned pointer: expected 0, observed %zu",
              g_fi.invalid_realloc_count);
    }
    if (leaked != 0) {
        failf(scenario, fail_at,
              "cleanup leak: expected 0 live hook allocations, observed %zu",
              leaked);
    }
    expect_true(scenario, fail_at, !g_fi.record_overflow,
                "allocation record table overflowed");
    expect_true(scenario, fail_at, !g_fi.system_oom,
                "underlying system allocator failed unexpectedly");

    /* Keep later scenarios isolated even when this scenario exposed a leak. */
    fi_force_release_records();

    if (!scope || !scope->active) return;
    status = dc_alloc_set_hooks(&scope->saved_hooks);
    expect_status(scenario, fail_at, DC_OK, status);
    scope->active = 0;

    memset(&restored, 0, sizeof(restored));
    status = dc_alloc_get_hooks(&restored);
    expect_status(scenario, fail_at, DC_OK, status);
    if (status == DC_OK &&
        (restored.alloc != scope->saved_hooks.alloc ||
         restored.realloc != scope->saved_hooks.realloc ||
         restored.free != scope->saved_hooks.free)) {
        failf(scenario, fail_at, "%s",
              "global allocator hooks were not restored exactly");
    }
}

static scenario_result_t scenario_string_printf(size_t fail_at) {
    static const char name[] = "string printf";
    static const char expected[] = "formatted-value-17-with-extra-capacity";
    fi_scope_t scope;
    dc_string_t string;
    dc_status_t status = DC_ERROR_UNKNOWN;
    scenario_result_t result = {0, 0, 0};
    size_t old_capacity = 0;

    memset(&string, 0, sizeof(string));
    if (!fi_scope_begin(&scope, name, fail_at)) return result;
    status = dc_string_init_from_cstr(&string, "sentinel");
    if (status != DC_OK) {
        expect_status(name, fail_at, DC_OK, status);
        dc_string_free(&string);
        fi_scope_end(&scope, name, fail_at);
        return result;
    }
    old_capacity = string.capacity;

    fi_arm(fail_at);
    status = dc_string_printf(&string, "formatted-value-%d-with-extra-capacity", 17);
    result = fi_capture_result(status);

    if (result.injected) {
        expect_status(name, fail_at, DC_ERROR_OUT_OF_MEMORY, status);
        expect_true(name, fail_at,
                    strcmp(dc_string_cstr(&string), "sentinel") == 0,
                    "failed replacement clobbered prior string content");
        expect_true(name, fail_at, string.length == strlen("sentinel"),
                    "failed replacement changed prior string length");
        expect_true(name, fail_at, string.capacity == old_capacity,
                    "failed replacement changed prior string capacity");
    } else {
        expect_status(name, fail_at, DC_OK, status);
        expect_true(name, fail_at,
                    strcmp(dc_string_cstr(&string), expected) == 0,
                    "successful replacement produced unexpected text");
        expect_true(name, fail_at, string.length == strlen(expected),
                    "successful replacement produced unexpected length");
    }

    dc_string_free(&string);
    fi_scope_end(&scope, name, fail_at);
    return result;
}

static scenario_result_t scenario_vector_growth(size_t fail_at) {
    static const char name[] = "vector growth";
    enum { element_count = 40 };
    fi_scope_t scope;
    dc_vec_t vector;
    dc_status_t status = DC_OK;
    scenario_result_t result = {0, 0, 0};
    size_t stopped_at = (size_t)element_count;
    size_t length = 0;
    size_t i = 0;

    memset(&vector, 0, sizeof(vector));
    if (!fi_scope_begin(&scope, name, fail_at)) return result;
    status = dc_vec_init(&vector, sizeof(int));
    if (status != DC_OK) {
        expect_status(name, fail_at, DC_OK, status);
        dc_vec_free(&vector);
        fi_scope_end(&scope, name, fail_at);
        return result;
    }

    fi_arm(fail_at);
    for (i = 0; i < (size_t)element_count; i++) {
        int value = (int)i;
        status = dc_vec_push(&vector, &value);
        if (status != DC_OK) {
            stopped_at = i;
            break;
        }
    }
    result = fi_capture_result(status);
    length = dc_vec_length(&vector);

    if (result.injected) {
        expect_status(name, fail_at, DC_ERROR_OUT_OF_MEMORY, status);
        if (length != stopped_at) {
            failf(name, fail_at,
                  "failed push length: expected %zu, observed %zu",
                  stopped_at, length);
        }
    } else {
        expect_status(name, fail_at, DC_OK, status);
        if (length != (size_t)element_count) {
            failf(name, fail_at,
                  "successful build length: expected %d, observed %zu",
                  element_count, length);
        }
    }
    expect_true(name, fail_at, dc_vec_capacity(&vector) >= length,
                "vector capacity is smaller than its length");
    expect_true(name, fail_at,
                vector.element_size == sizeof(int),
                "vector element size changed during growth");

    if (length > (size_t)element_count) length = (size_t)element_count;
    for (i = 0; i < length; i++) {
        const int* value = (const int*)dc_vec_at(&vector, i);
        if (!value) {
            failf(name, fail_at, "element %zu unexpectedly inaccessible", i);
            break;
        }
        if (*value != (int)i) {
            failf(name, fail_at,
                  "element %zu: expected %d, observed %d",
                  i, (int)i, *value);
            break;
        }
    }

    dc_vec_free(&vector);
    fi_scope_end(&scope, name, fail_at);
    return result;
}

static scenario_result_t scenario_component_button(size_t fail_at) {
    static const char name[] = "model component button init";
    fi_scope_t scope;
    dc_component_t component;
    dc_status_t status = DC_ERROR_UNKNOWN;
    scenario_result_t result = {0, 0, 0};

    memset(&component, 0, sizeof(component));
    if (!fi_scope_begin(&scope, name, fail_at)) return result;

    fi_arm(fail_at);
    status = dc_component_v2_button_init(&component, DC_BUTTON_STYLE_PRIMARY,
                                          "Launch", "launch-action");
    result = fi_capture_result(status);

    if (result.injected) {
        expect_status(name, fail_at, DC_ERROR_OUT_OF_MEMORY, status);
        expect_true(name, fail_at, component.type == 0,
                    "failed initializer did not reset component type");
        expect_true(name, fail_at,
                    component.label.value.data == NULL &&
                    component.custom_id.value.data == NULL,
                    "failed initializer retained owned string storage");
        expect_true(name, fail_at,
                    component.options.data == NULL &&
                    component.components.data == NULL,
                    "failed initializer retained vector storage");
    } else {
        expect_status(name, fail_at, DC_OK, status);
        expect_true(name, fail_at,
                    component.type == DC_COMPONENT_TYPE_BUTTON,
                    "successful initializer produced wrong component type");
        expect_true(name, fail_at,
                    component.style.is_set &&
                    component.style.value == (int32_t)DC_BUTTON_STYLE_PRIMARY,
                    "successful initializer produced wrong button style");
        expect_true(name, fail_at,
                    component.label.is_set &&
                    strcmp(dc_string_cstr(&component.label.value), "Launch") == 0,
                    "successful initializer lost button label");
        expect_true(name, fail_at,
                    component.custom_id.is_set &&
                    strcmp(dc_string_cstr(&component.custom_id.value),
                           "launch-action") == 0,
                    "successful initializer lost custom id");
    }

    dc_component_free(&component);
    fi_scope_end(&scope, name, fail_at);
    return result;
}

static const char user_fixture[] =
    "{\"id\":\"123\",\"username\":\"alice\",\"discriminator\":\"0001\","
    "\"global_name\":\"Alice Example\",\"avatar\":\"avatar-hash\","
    "\"banner\":\"banner-hash\",\"locale\":\"en-US\","
    "\"email\":\"alice@example.test\",\"avatar_decoration\":\"legacy-decoration\","
    "\"avatar_decoration_data\":{\"asset\":\"decoration-asset\",\"sku_id\":\"10\"},"
    "\"collectibles\":{\"nameplate\":{\"sku_id\":\"11\",\"asset\":\"plate-asset\","
    "\"label\":\"Plate Label\",\"palette\":\"crimson\"}},"
    "\"primary_guild\":{\"identity_guild_id\":\"12\",\"identity_enabled\":true,"
    "\"tag\":\"FISH\",\"badge\":\"badge-hash\"}}";

static scenario_result_t scenario_user_parse(size_t fail_at) {
    static const char name[] = "json user parse";
    fi_scope_t scope;
    dc_user_t user;
    dc_status_t status = DC_ERROR_UNKNOWN;
    scenario_result_t result = {0, 0, 0};

    memset(&user, 0, sizeof(user));
    if (!fi_scope_begin(&scope, name, fail_at)) return result;
    status = dc_user_init(&user);
    if (status != DC_OK) {
        expect_status(name, fail_at, DC_OK, status);
        dc_user_free(&user);
        fi_scope_end(&scope, name, fail_at);
        return result;
    }
    user.id = (dc_snowflake_t)777;

    fi_arm(fail_at);
    status = dc_user_from_json(user_fixture, &user);
    result = fi_capture_result(status);

    if (result.injected) {
        expect_status(name, fail_at, DC_ERROR_OUT_OF_MEMORY, status);
        expect_true(name, fail_at, user.id == (dc_snowflake_t)777,
                    "failed parser published a temporary scalar field");
        expect_true(name, fail_at,
                    user.username.data == NULL && user.username.length == 0,
                    "failed parser published temporary owned string data");
    } else {
        expect_status(name, fail_at, DC_OK, status);
        expect_true(name, fail_at, user.id == (dc_snowflake_t)123,
                    "successful parser produced wrong user id");
        expect_true(name, fail_at,
                    strcmp(dc_string_cstr(&user.username), "alice") == 0,
                    "successful parser produced wrong username");
        expect_true(name, fail_at,
                    user.has_avatar_decoration_data && user.has_collectibles &&
                    user.has_primary_guild,
                    "successful parser lost nested user objects");
        expect_true(name, fail_at,
                    strcmp(dc_string_cstr(&user.collectibles.nameplate.label),
                           "Plate Label") == 0,
                    "successful parser produced wrong nested nameplate label");
    }

    dc_user_free(&user);
    fi_scope_end(&scope, name, fail_at);
    return result;
}

static scenario_result_t scenario_user_serialize(size_t fail_at) {
    static const char name[] = "json user serialize";
    fi_scope_t scope;
    dc_user_t user;
    dc_string_t output;
    dc_json_doc_t verify_doc;
    dc_status_t status = DC_ERROR_UNKNOWN;
    scenario_result_t result = {0, 0, 0};
    size_t old_capacity = 0;

    memset(&user, 0, sizeof(user));
    memset(&output, 0, sizeof(output));
    memset(&verify_doc, 0, sizeof(verify_doc));
    if (!fi_scope_begin(&scope, name, fail_at)) return result;

    status = dc_user_init(&user);
    if (status == DC_OK) status = dc_user_from_json(user_fixture, &user);
    if (status == DC_OK) {
        status = dc_string_init_from_cstr(&output, "sentinel-json");
    }
    if (status != DC_OK) {
        expect_status(name, fail_at, DC_OK, status);
        dc_string_free(&output);
        dc_user_free(&user);
        fi_scope_end(&scope, name, fail_at);
        return result;
    }
    old_capacity = output.capacity;

    fi_arm(fail_at);
    status = dc_user_to_json(&user, &output);
    result = fi_capture_result(status);

    if (result.injected) {
        expect_status(name, fail_at, DC_ERROR_OUT_OF_MEMORY, status);
        expect_true(name, fail_at,
                    strcmp(dc_string_cstr(&output), "sentinel-json") == 0,
                    "failed serializer clobbered prior output content");
        expect_true(name, fail_at, output.length == strlen("sentinel-json"),
                    "failed serializer changed prior output length");
        expect_true(name, fail_at, output.capacity == old_capacity,
                    "failed serializer changed prior output capacity");
    } else {
        const char* username = NULL;
        expect_status(name, fail_at, DC_OK, status);
        status = dc_json_parse(dc_string_cstr(&output), &verify_doc);
        expect_status(name, fail_at, DC_OK, status);
        if (status == DC_OK) {
            status = dc_json_get_string(verify_doc.root, "username", &username);
            expect_status(name, fail_at, DC_OK, status);
            expect_true(name, fail_at,
                        username && strcmp(username, "alice") == 0,
                        "serialized JSON contains wrong username");
        }
    }

    dc_json_doc_free(&verify_doc);
    dc_string_free(&output);
    dc_user_free(&user);
    fi_scope_end(&scope, name, fail_at);
    return result;
}

static scenario_result_t scenario_json_mut_writer(size_t fail_at) {
    static const char name[] = "json mutable writer";
    static const char payload[] =
        "a deliberately long JSON string that requires destination growth";
    fi_scope_t scope;
    dc_json_mut_doc_t document;
    dc_string_t output;
    dc_status_t status = DC_ERROR_UNKNOWN;
    scenario_result_t result = {0, 0, 0};
    size_t old_capacity = 0;

    memset(&document, 0, sizeof(document));
    memset(&output, 0, sizeof(output));
    if (!fi_scope_begin(&scope, name, fail_at)) return result;
    status = dc_json_mut_doc_create(&document);
    if (status == DC_OK) {
        status = dc_json_mut_set_string(&document, document.root, "payload", payload);
    }
    if (status == DC_OK) status = dc_string_init_from_cstr(&output, "sentinel");
    if (status != DC_OK) {
        expect_status(name, fail_at, DC_OK, status);
        dc_string_free(&output);
        dc_json_mut_doc_free(&document);
        fi_scope_end(&scope, name, fail_at);
        return result;
    }
    old_capacity = output.capacity;

    fi_arm(fail_at);
    status = dc_json_write_mut_doc_to_string(document.doc, 0u, &output);
    result = fi_capture_result(status);

    if (result.injected) {
        expect_status(name, fail_at, DC_ERROR_OUT_OF_MEMORY, status);
        expect_true(name, fail_at, strcmp(dc_string_cstr(&output), "sentinel") == 0,
                    "failed mutable writer clobbered prior output");
        expect_true(name, fail_at, output.length == strlen("sentinel"),
                    "failed mutable writer changed output length");
        expect_true(name, fail_at, output.capacity == old_capacity,
                    "failed mutable writer changed output capacity");
    } else {
        expect_status(name, fail_at, DC_OK, status);
        expect_true(name, fail_at, strstr(dc_string_cstr(&output), payload) != NULL,
                    "mutable writer omitted payload");
    }

    dc_string_free(&output);
    dc_json_mut_doc_free(&document);
    fi_scope_end(&scope, name, fail_at);
    return result;
}

static scenario_result_t scenario_json_value_writer(size_t fail_at) {
    static const char name[] = "json immutable writer";
    static const char source[] =
        "{\"payload\":\"a deliberately long JSON string that requires destination growth\"}";
    fi_scope_t scope;
    dc_json_doc_t document;
    dc_string_t output;
    dc_status_t status = DC_ERROR_UNKNOWN;
    scenario_result_t result = {0, 0, 0};
    size_t old_capacity = 0;

    memset(&document, 0, sizeof(document));
    memset(&output, 0, sizeof(output));
    if (!fi_scope_begin(&scope, name, fail_at)) return result;
    status = dc_json_parse(source, &document);
    if (status == DC_OK) status = dc_string_init_from_cstr(&output, "sentinel");
    if (status != DC_OK) {
        expect_status(name, fail_at, DC_OK, status);
        dc_string_free(&output);
        dc_json_doc_free(&document);
        fi_scope_end(&scope, name, fail_at);
        return result;
    }
    old_capacity = output.capacity;

    fi_arm(fail_at);
    status = dc_json_write_value_to_string(document.root, 0u, &output);
    result = fi_capture_result(status);

    if (result.injected) {
        expect_status(name, fail_at, DC_ERROR_OUT_OF_MEMORY, status);
        expect_true(name, fail_at, strcmp(dc_string_cstr(&output), "sentinel") == 0,
                    "failed immutable writer clobbered prior output");
        expect_true(name, fail_at, output.length == strlen("sentinel"),
                    "failed immutable writer changed output length");
        expect_true(name, fail_at, output.capacity == old_capacity,
                    "failed immutable writer changed output capacity");
    } else {
        expect_status(name, fail_at, DC_OK, status);
        expect_true(name, fail_at, strcmp(dc_string_cstr(&output), source) == 0,
                    "immutable writer produced unexpected JSON");
    }

    dc_string_free(&output);
    dc_json_doc_free(&document);
    fi_scope_end(&scope, name, fail_at);
    return result;
}

static scenario_result_t scenario_http_add_header(size_t fail_at) {
    static const char name[] = "http add header";
    fi_scope_t scope;
    dc_http_request_t request;
    dc_status_t status = DC_ERROR_UNKNOWN;
    scenario_result_t result = {0, 0, 0};

    memset(&request, 0, sizeof(request));
    if (!fi_scope_begin(&scope, name, fail_at)) return result;
    status = dc_http_request_init(&request);
    if (status != DC_OK) {
        expect_status(name, fail_at, DC_OK, status);
        dc_http_request_free(&request);
        fi_scope_end(&scope, name, fail_at);
        return result;
    }

    fi_arm(fail_at);
    status = dc_http_request_add_header(&request, "X-Failure-Test",
                                        "header-value");
    result = fi_capture_result(status);

    if (result.injected) {
        expect_status(name, fail_at, DC_ERROR_OUT_OF_MEMORY, status);
        expect_true(name, fail_at, dc_vec_length(&request.headers) == 0,
                    "failed header append published a partial header");
    } else {
        const dc_http_header_t* header = NULL;
        expect_status(name, fail_at, DC_OK, status);
        expect_true(name, fail_at, dc_vec_length(&request.headers) == 1,
                    "successful header append produced wrong header count");
        header = (const dc_http_header_t*)dc_vec_at(&request.headers, (size_t)0);
        expect_true(name, fail_at,
                    header &&
                    strcmp(dc_string_cstr(&header->name), "X-Failure-Test") == 0 &&
                    strcmp(dc_string_cstr(&header->value), "header-value") == 0,
                    "successful header append produced wrong header fields");
    }
    expect_true(name, fail_at,
                dc_string_length(&request.url) == 0 &&
                dc_string_length(&request.body) == 0,
                "header append unexpectedly modified URL or body");

    dc_http_request_free(&request);
    fi_scope_end(&scope, name, fail_at);
    return result;
}

static scenario_result_t scenario_http_error_parse(size_t fail_at) {
    static const char name[] = "http error parse";
    static const char body[] =
        "{\"code\":50035,\"message\":\"Invalid Form Body\","
        "\"errors\":{\"content\":{\"_errors\":[{\"code\":\"REQUIRED\","
        "\"message\":\"This field is required\"}]}}}";
    fi_scope_t scope;
    dc_http_error_t error;
    dc_status_t status = DC_ERROR_UNKNOWN;
    scenario_result_t result = {0, 0, 0};
    size_t old_message_capacity = 0;
    size_t old_errors_capacity = 0;

    memset(&error, 0, sizeof(error));
    if (!fi_scope_begin(&scope, name, fail_at)) return result;
    status = dc_http_error_init(&error);
    if (status == DC_OK) status = dc_string_set_cstr(&error.message, "old-message");
    if (status == DC_OK) status = dc_string_set_cstr(&error.errors, "old-errors");
    if (status != DC_OK) {
        expect_status(name, fail_at, DC_OK, status);
        dc_http_error_free(&error);
        fi_scope_end(&scope, name, fail_at);
        return result;
    }
    error.code = 77;
    old_message_capacity = error.message.capacity;
    old_errors_capacity = error.errors.capacity;

    fi_arm(fail_at);
    status = dc_http_error_parse(body, (size_t)0, &error);
    result = fi_capture_result(status);

    if (result.injected) {
        int published_partial_state = 0;
        expect_status(name, fail_at, DC_ERROR_OUT_OF_MEMORY, status);
        if (error.code != 77) {
            published_partial_state = 1;
        }
        if (strcmp(dc_string_cstr(&error.message), "old-message") != 0) {
            published_partial_state = 1;
        }
        if (strcmp(dc_string_cstr(&error.errors), "old-errors") != 0) {
            published_partial_state = 1;
        }
        if (error.message.capacity != old_message_capacity) {
            published_partial_state = 1;
        }
        if (error.errors.capacity != old_errors_capacity) {
            published_partial_state = 1;
        }
        if (published_partial_state) {
            expected_failuref(
                "HTTP-PARSE-STATE-001", name, fail_at,
                "failed parse published code=%d message='%s' errors='%s' capacities=%zu/%zu (expected 77/'old-message'/'old-errors'/%zu/%zu)",
                error.code, dc_string_cstr(&error.message),
                dc_string_cstr(&error.errors), error.message.capacity,
                error.errors.capacity, old_message_capacity,
                old_errors_capacity);
        }
    } else {
        expect_status(name, fail_at, DC_OK, status);
        expect_true(name, fail_at, error.code == 50035,
                    "successful parse produced wrong Discord error code");
        expect_true(name, fail_at,
                    strcmp(dc_string_cstr(&error.message),
                           "Invalid Form Body") == 0,
                    "successful parse produced wrong error message");
        expect_true(name, fail_at, dc_string_length(&error.errors) != 0,
                    "successful parse omitted structured errors");
    }

    dc_http_error_free(&error);
    fi_scope_end(&scope, name, fail_at);
    return result;
}

static scenario_result_t scenario_payload_add_upload(size_t fail_at) {
    static const char name[] = "client payload add upload";
    fi_scope_t scope;
    dc_message_payload_t payload;
    dc_status_t status = DC_ERROR_UNKNOWN;
    scenario_result_t result = {0, 0, 0};

    memset(&payload, 0, sizeof(payload));
    if (!fi_scope_begin(&scope, name, fail_at)) return result;
    status = dc_message_payload_init(&payload);
    if (status != DC_OK) {
        expect_status(name, fail_at, DC_OK, status);
        dc_message_payload_free(&payload);
        fi_scope_end(&scope, name, fail_at);
        return result;
    }

    fi_arm(fail_at);
    status = dc_message_payload_add_upload(&payload, (uint32_t)7,
                                           "report.txt",
                                           "failure injection fixture");
    result = fi_capture_result(status);

    if (result.injected) {
        expect_status(name, fail_at, DC_ERROR_OUT_OF_MEMORY, status);
        expect_true(name, fail_at, dc_vec_length(&payload.uploads) == 0,
                    "failed upload append published a partial upload");
    } else {
        const dc_message_upload_t* upload = NULL;
        expect_status(name, fail_at, DC_OK, status);
        expect_true(name, fail_at, dc_vec_length(&payload.uploads) == 1,
                    "successful upload append produced wrong upload count");
        upload = (const dc_message_upload_t*)dc_vec_at(&payload.uploads,
                                                       (size_t)0);
        expect_true(name, fail_at, upload != NULL,
                    "successful upload append produced no accessible element");
        if (upload) {
            expect_true(name, fail_at, upload->id == (uint32_t)7,
                        "successful upload append lost its id");
            if (strcmp(dc_string_cstr(&upload->filename), "report.txt") != 0) {
                failf(name, fail_at,
                      "upload filename: expected 'report.txt', observed '%s'",
                      dc_string_cstr(&upload->filename));
            }
            expect_true(name, fail_at, upload->description.is_set,
                        "successful upload omitted description presence bit");
            if (strcmp(dc_string_cstr(&upload->description.value),
                       "failure injection fixture") != 0) {
                failf(name, fail_at,
                      "upload description: expected 'failure injection fixture', observed '%s'",
                      dc_string_cstr(&upload->description.value));
            }
        }
    }
    expect_true(name, fail_at, dc_vec_length(&payload.components) == 0,
                "upload append unexpectedly modified components");

    dc_message_payload_free(&payload);
    fi_scope_end(&scope, name, fail_at);
    return result;
}

static void run_sweep(const char* name, scenario_fn_t scenario,
                      size_t minimum_allocations) {
    size_t fail_at = 0;
    for (fail_at = 1; fail_at <= FI_MAX_FAILPOINTS; fail_at++) {
        scenario_result_t result = scenario(fail_at);
        if (!result.injected) {
            expect_true(name, fail_at, result.succeeded,
                        "operation did not eventually succeed past its allocations");
            if (result.attempts < minimum_allocations) {
                failf(name, fail_at,
                      "coverage regression: expected at least %zu allocation attempts, observed %zu",
                      minimum_allocations, result.attempts);
            }
            (void)printf("SWEEP %-30s allocations=%zu failpoints=%zu\n",
                         name, result.attempts, fail_at);
            return;
        }
    }
    failf(name, FI_MAX_FAILPOINTS,
          "no eventual success within %zu failpoints", FI_MAX_FAILPOINTS);
}

int main(void) {
    (void)puts("Deterministic allocation-failure injection tests");

    run_sweep("string printf", scenario_string_printf, (size_t)2);
    run_sweep("vector growth", scenario_vector_growth, (size_t)4);
    run_sweep("model component button init", scenario_component_button,
              (size_t)2);
    run_sweep("json user parse", scenario_user_parse, (size_t)10);
    run_sweep("json mutable writer", scenario_json_mut_writer, (size_t)2);
    run_sweep("json immutable writer", scenario_json_value_writer, (size_t)2);
    /* Zero-copy buffer adoption in dc_json_write_mut_doc_to_string reduced allocations by 1. */
    run_sweep("json user serialize", scenario_user_serialize, (size_t)1);
    run_sweep("http add header", scenario_http_add_header, (size_t)3);
    run_sweep("http error parse", scenario_http_error_parse, (size_t)3);
    run_sweep("client payload add upload", scenario_payload_add_upload,
              (size_t)3);

    if (g_failures != 0) {
        (void)fprintf(stderr, "%zu failure-injection assertion(s) failed\n",
                      g_failures);
        return EXIT_FAILURE;
    }
    (void)printf("Expected documented library failures observed: %zu\n",
                 g_expected_failures);
    (void)puts("All failure-injection assertions passed");
    return EXIT_SUCCESS;
}
