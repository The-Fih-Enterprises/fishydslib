/**
 * @file test_properties_extended.c
 * @brief Deterministic property and stress tests for foundational containers.
 *
 * These tests deliberately compare the library against small, independent
 * reference models after every operation.  The fixed seeds make any failure
 * exactly reproducible while still exercising thousands of state transitions.
 */

#include "test_utils.h"

#include <stdint.h>
#include <string.h>

#include "core/dc_snowflake.h"
#include "core/dc_string.h"
#include "core/dc_vec.h"

static uint32_t property_random(uint32_t* state) {
    uint32_t value = *state;
    value ^= value << 13;
    value ^= value >> 17;
    value ^= value << 5;
    *state = value;
    return value;
}

static void report_property_failure(const char* property, size_t iteration) {
    (void)fprintf(stderr, "%s failed at deterministic iteration %zu\n",
                  property, iteration);
}

/*
 * -Wtraditional-conversion diagnoses every direct call to a prototype with
 * narrow integer parameters, even when the argument already has that exact
 * type.  Keep the unavoidable diagnostic isolated while the public API is
 * still exercised with explicitly range-checked values.
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wtraditional-conversion"
#endif
static dc_status_t property_generate_snowflake(unsigned int worker,
                                                unsigned int process,
                                                unsigned int increment,
                                                dc_snowflake_t* snowflake) {
    if (worker > 31u || process > 31u || increment > 4095u) {
        return DC_ERROR_INVALID_PARAM;
    }
    return dc_snowflake_generate((uint8_t)worker, (uint8_t)process,
                                 (uint16_t)increment, snowflake);
}
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif

static void test_string_reference_model(void) {
    enum { ORACLE_CAPACITY = 8192, ITERATIONS = 6000 };
    dc_string_t string;
    char oracle[ORACLE_CAPACITY];
    size_t oracle_length = 0;
    uint32_t random_state = UINT32_C(0x5A17C9E3);
    int statuses_ok = 1;
    int contents_ok = 1;
    int invariants_ok = 1;

    oracle[0] = '\0';
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&string),
                   "property string initializes");

    for (size_t iteration = 0; iteration < (size_t)ITERATIONS; iteration++) {
        uint32_t sample = property_random(&random_state);
        unsigned int operation = (unsigned int)(sample % UINT32_C(7));
        dc_status_t status = DC_OK;

        if (operation == 0u && oracle_length + 1u < (size_t)ORACLE_CAPACITY) {
            char value = (char)('a' + (char)(sample % UINT32_C(26)));
            status = dc_string_append_char(&string, (int)value);
            oracle[oracle_length++] = value;
            oracle[oracle_length] = '\0';
        } else if (operation == 1u &&
                   oracle_length + 9u < (size_t)ORACLE_CAPACITY) {
            char fragment[8];
            size_t count = (size_t)(sample % UINT32_C(8)) + 1u;
            for (size_t index = 0; index < count; index++) {
                fragment[index] = (char)('A' + (char)((sample + (uint32_t)index) %
                                                       UINT32_C(26)));
            }
            status = dc_string_append_buffer(&string, fragment, count);
            (void)memcpy(oracle + oracle_length, fragment, count);
            oracle_length += count;
            oracle[oracle_length] = '\0';
        } else if (operation == 2u && oracle_length > 0u) {
            size_t offset = (size_t)(sample % (uint32_t)oracle_length);
            status = dc_string_set_cstr(&string, dc_string_cstr(&string) + offset);
            oracle_length -= offset;
            (void)memmove(oracle, oracle + offset, oracle_length + 1u);
        } else if (operation == 3u && oracle_length > 0u) {
            size_t offset = (size_t)(sample % (uint32_t)oracle_length);
            size_t available = oracle_length - offset;
            size_t count = (size_t)(property_random(&random_state) %
                                    ((uint32_t)available + UINT32_C(1)));
            status = dc_string_set_buffer(
                &string, dc_string_cstr(&string) + offset, count);
            (void)memmove(oracle, oracle + offset, count);
            oracle_length = count;
            oracle[oracle_length] = '\0';
        } else if (operation == 4u) {
            status = dc_string_clear(&string);
            oracle_length = 0u;
            oracle[0] = '\0';
        } else if (operation == 5u) {
            char replacement[24];
            size_t count = (size_t)(sample % UINT32_C(23));
            for (size_t index = 0; index < count; index++) {
                replacement[index] = (char)('0' + (char)((sample + (uint32_t)index) %
                                                          UINT32_C(10)));
            }
            replacement[count] = '\0';
            status = dc_string_set_cstr(&string, replacement);
            (void)memcpy(oracle, replacement, count + 1u);
            oracle_length = count;
        } else if (oracle_length + 6u < (size_t)ORACLE_CAPACITY) {
            char fragment[6];
            size_t count = (size_t)(sample % UINT32_C(5)) + 1u;
            for (size_t index = 0; index < count; index++) {
                fragment[index] = (char)('k' + (char)(index % (size_t)10u));
            }
            fragment[count] = '\0';
            status = dc_string_append_cstr(&string, fragment);
            (void)memcpy(oracle + oracle_length, fragment, count + 1u);
            oracle_length += count;
        }

        if (status != DC_OK) {
            statuses_ok = 0;
            report_property_failure("string operation status", iteration);
            break;
        }
        if (dc_string_length(&string) != oracle_length ||
            memcmp(dc_string_cstr(&string), oracle, oracle_length + 1u) != 0) {
            contents_ok = 0;
            report_property_failure("string reference model", iteration);
            break;
        }
        if ((string.capacity == 0u && string.data != NULL) ||
            (string.capacity > 0u &&
             (string.data == NULL || string.length >= string.capacity ||
              string.data[string.length] != '\0'))) {
            invariants_ok = 0;
            report_property_failure("string representation invariant", iteration);
            break;
        }
    }

    TEST_ASSERT(statuses_ok, "6,000 randomized string operations succeed");
    TEST_ASSERT(contents_ok,
                "string matches independent reference model after every operation");
    TEST_ASSERT(invariants_ok,
                "string capacity and terminator invariants always hold");
    TEST_ASSERT_EQ(oracle_length, dc_string_length(&string),
                   "final string length matches reference model");
    TEST_ASSERT_STR_EQ(oracle, dc_string_cstr(&string),
                       "final string bytes match reference model");
    dc_string_free(&string);
}

static void test_string_growth_and_overlap(void) {
    enum { REPEAT_COUNT = 4096 };
    dc_string_t string;
    int append_ok = 1;
    TEST_ASSERT_EQ(DC_OK, dc_string_init_with_capacity(&string, (size_t)1u),
                   "growth string starts at minimum nonzero capacity");
    for (size_t index = 0; index < (size_t)REPEAT_COUNT; index++) {
        char expected = (char)('a' + (char)(index % (size_t)26u));
        if (dc_string_append_char(&string, (int)expected) != DC_OK ||
            dc_string_cstr(&string)[index] != expected) {
            append_ok = 0;
            report_property_failure("string repeated growth", index);
            break;
        }
    }
    TEST_ASSERT(append_ok, "4,096 append-and-grow transitions preserve every byte");
    TEST_ASSERT_EQ((size_t)REPEAT_COUNT, dc_string_length(&string),
                   "repeated growth reports exact final length");
    TEST_ASSERT_EQ(DC_OK,
                   dc_string_append_buffer(&string, dc_string_cstr(&string),
                                           dc_string_length(&string)),
                   "self-append survives reallocating overlap");
    TEST_ASSERT_EQ((size_t)REPEAT_COUNT * 2u, dc_string_length(&string),
                   "self-append doubles length exactly");
    TEST_ASSERT(memcmp(dc_string_cstr(&string),
                       dc_string_cstr(&string) + (size_t)REPEAT_COUNT,
                       (size_t)REPEAT_COUNT) == 0,
                "self-append duplicates the original byte sequence");
    dc_string_free(&string);
}

static int vec_matches_reference(const dc_vec_t* vec, const int* oracle,
                                 size_t oracle_length) {
    if (dc_vec_length(vec) != oracle_length) return 0;
    for (size_t index = 0; index < oracle_length; index++) {
        int actual = 0;
        if (dc_vec_get(vec, index, &actual) != DC_OK || actual != oracle[index]) {
            return 0;
        }
    }
    return 1;
}

static void test_vector_reference_model(void) {
    enum { ORACLE_CAPACITY = 256, ITERATIONS = 10000 };
    dc_vec_t vec;
    int oracle[ORACLE_CAPACITY];
    size_t oracle_length = 0u;
    uint32_t random_state = UINT32_C(0xC001D00D);
    int statuses_ok = 1;
    int contents_ok = 1;
    int invariants_ok = 1;

    TEST_ASSERT_EQ(DC_OK, dc_vec_init(&vec, sizeof(int)),
                   "property vector initializes");
    for (size_t iteration = 0; iteration < (size_t)ITERATIONS; iteration++) {
        uint32_t sample = property_random(&random_state);
        unsigned int operation = (unsigned int)(sample % UINT32_C(8));
        dc_status_t status = DC_OK;

        if ((operation == 0u || oracle_length == 0u) &&
            oracle_length < (size_t)ORACLE_CAPACITY) {
            int value = (int)(sample & UINT32_C(0x7fffffff));
            status = dc_vec_push(&vec, &value);
            oracle[oracle_length++] = value;
        } else if (operation == 1u && oracle_length < (size_t)ORACLE_CAPACITY) {
            size_t index = (size_t)(sample % ((uint32_t)oracle_length + UINT32_C(1)));
            int value = -(int)(sample & UINT32_C(0x3fffffff));
            (void)memmove(oracle + index + 1u, oracle + index,
                          (oracle_length - index) * sizeof(int));
            oracle[index] = value;
            oracle_length++;
            status = dc_vec_insert(&vec, index, &value);
        } else if (operation == 2u && oracle_length > 0u) {
            size_t index = (size_t)(sample % (uint32_t)oracle_length);
            int removed = 0;
            int expected = oracle[index];
            status = dc_vec_remove(&vec, index, &removed);
            if (status == DC_OK && removed != expected) status = DC_ERROR_UNKNOWN;
            (void)memmove(oracle + index, oracle + index + 1u,
                          (oracle_length - index - 1u) * sizeof(int));
            oracle_length--;
        } else if (operation == 3u && oracle_length > 0u) {
            int removed = 0;
            int expected = oracle[oracle_length - 1u];
            status = dc_vec_pop(&vec, &removed);
            if (status == DC_OK && removed != expected) status = DC_ERROR_UNKNOWN;
            oracle_length--;
        } else if (operation == 4u && oracle_length > 0u) {
            size_t index = (size_t)(sample % (uint32_t)oracle_length);
            int value = (int)(property_random(&random_state) & UINT32_C(0x7fffffff));
            status = dc_vec_set(&vec, index, &value);
            oracle[index] = value;
        } else if (operation == 5u) {
            size_t new_length = (size_t)(property_random(&random_state) %
                                         ((uint32_t)ORACLE_CAPACITY + UINT32_C(1)));
            if (new_length > oracle_length) {
                (void)memset(oracle + oracle_length, 0,
                             (new_length - oracle_length) * sizeof(int));
            }
            status = dc_vec_resize(&vec, new_length);
            oracle_length = new_length;
        } else if (operation == 6u &&
                   oracle_length + 4u <= (size_t)ORACLE_CAPACITY) {
            int values[4];
            for (size_t index = 0; index < (size_t)4u; index++) {
                values[index] = (int)(sample + (uint32_t)index);
            }
            status = dc_vec_append(&vec, values, (size_t)4u);
            (void)memcpy(oracle + oracle_length, values, sizeof(values));
            oracle_length += 4u;
        } else if (operation == 7u) {
            status = dc_vec_clear(&vec);
            oracle_length = 0u;
        }

        if (status != DC_OK) {
            statuses_ok = 0;
            report_property_failure("vector operation status", iteration);
            break;
        }
        if (!vec_matches_reference(&vec, oracle, oracle_length)) {
            contents_ok = 0;
            report_property_failure("vector reference model", iteration);
            break;
        }
        if (vec.element_size != sizeof(int) || vec.length > vec.capacity ||
            (vec.capacity == 0u && vec.data != NULL) ||
            (vec.capacity > 0u && vec.data == NULL)) {
            invariants_ok = 0;
            report_property_failure("vector representation invariant", iteration);
            break;
        }
    }

    TEST_ASSERT(statuses_ok, "10,000 randomized ordered-vector operations succeed");
    TEST_ASSERT(contents_ok,
                "vector matches independent reference model after every operation");
    TEST_ASSERT(invariants_ok,
                "vector length, capacity, data, and element-size invariants hold");
    TEST_ASSERT(vec_matches_reference(&vec, oracle, oracle_length),
                "final vector contents match reference model");
    dc_vec_free(&vec);
}

static void test_snowflake_bitfield_properties(void) {
    static const uint64_t offsets_ms[] = {
        UINT64_C(0), UINT64_C(1), UINT64_C(999), UINT64_C(1000),
        UINT64_C(86400000), UINT64_C(171234567890)
    };
    int extraction_ok = 1;
    int timestamp_ok = 1;
    int roundtrip_ok = 1;
    size_t cases = 0u;

    for (size_t time_index = 0;
         time_index < sizeof(offsets_ms) / sizeof(offsets_ms[0]); time_index++) {
        for (unsigned int worker_value = 0u; worker_value <= 31u;
             worker_value += 5u) {
            uint8_t worker = (uint8_t)worker_value;
            for (unsigned int process_value = 0u; process_value <= 31u;
                 process_value += 7u) {
                uint8_t process = (uint8_t)process_value;
                uint16_t increment = (uint16_t)((time_index * (size_t)683u +
                                                 (size_t)worker * (size_t)97u +
                                                 (size_t)process) & (size_t)0x0fffu);
                dc_snowflake_t snowflake =
                    (dc_snowflake_t)(offsets_ms[time_index] << 22) |
                    ((dc_snowflake_t)worker << 17) |
                    ((dc_snowflake_t)process << 12) |
                    (dc_snowflake_t)increment;
                uint8_t actual_worker = 0u;
                uint8_t actual_process = 0u;
                uint16_t actual_increment = 0u;
                uint64_t timestamp_ms = 0u;
                time_t timestamp_seconds = (time_t)0;
                char text[32];
                dc_snowflake_t parsed = DC_SNOWFLAKE_NULL;

                if (dc_snowflake_worker_id(snowflake, &actual_worker) != DC_OK ||
                    dc_snowflake_process_id(snowflake, &actual_process) != DC_OK ||
                    dc_snowflake_increment(snowflake, &actual_increment) != DC_OK ||
                    actual_worker != worker || actual_process != process ||
                    actual_increment != increment) {
                    extraction_ok = 0;
                }
                if (dc_snowflake_unix_timestamp_ms(snowflake, &timestamp_ms) != DC_OK ||
                    dc_snowflake_unix_timestamp(snowflake, &timestamp_seconds) != DC_OK ||
                    timestamp_ms != DC_DISCORD_EPOCH + offsets_ms[time_index] ||
                    timestamp_seconds != (time_t)(timestamp_ms / UINT64_C(1000))) {
                    timestamp_ok = 0;
                }
                if (dc_snowflake_to_cstr(snowflake, text, sizeof(text)) != DC_OK ||
                    dc_snowflake_from_string(text, &parsed) != DC_OK ||
                    parsed != snowflake) {
                    roundtrip_ok = 0;
                }
                cases++;
            }
        }
    }

    TEST_ASSERT_EQ((size_t)210u, cases,
                   "snowflake property matrix executes all 210 combinations");
    TEST_ASSERT(extraction_ok,
                "snowflake worker, process, and increment fields round-trip");
    TEST_ASSERT(timestamp_ok,
                "snowflake millisecond and second timestamps agree for every case");
    TEST_ASSERT(roundtrip_ok,
                "snowflake decimal formatting and parsing round-trip every case");
}

static void test_generated_snowflake_properties(void) {
    int generation_ok = 1;
    int fields_ok = 1;
    for (unsigned int increment_value = 0u; increment_value <= 4095u;
         increment_value += 257u) {
        unsigned int worker_value = increment_value & 31u;
        unsigned int process_value = (increment_value >> 3) & 31u;
        uint8_t worker = (uint8_t)worker_value;
        uint8_t process = (uint8_t)process_value;
        uint16_t increment = (uint16_t)increment_value;
        dc_snowflake_t snowflake = DC_SNOWFLAKE_NULL;
        uint8_t actual_worker = 0u;
        uint8_t actual_process = 0u;
        uint16_t actual_increment = 0u;
        if (property_generate_snowflake(worker_value, process_value,
                                        increment_value, &snowflake) != DC_OK ||
            !dc_snowflake_is_valid(snowflake)) {
            generation_ok = 0;
            continue;
        }
        if (dc_snowflake_worker_id(snowflake, &actual_worker) != DC_OK ||
            dc_snowflake_process_id(snowflake, &actual_process) != DC_OK ||
            dc_snowflake_increment(snowflake, &actual_increment) != DC_OK ||
            actual_worker != worker || actual_process != process ||
            actual_increment != increment) {
            fields_ok = 0;
        }
    }
    TEST_ASSERT(generation_ok,
                "generated snowflakes are valid across the increment range");
    TEST_ASSERT(fields_ok,
                "generated snowflakes preserve every supplied bit field");
}

int main(void) {
    test_init();
    TEST_SUITE_BEGIN("Deterministic Property and Stress Tests");
    test_string_reference_model();
    test_string_growth_and_overlap();
    test_vector_reference_model();
    test_snowflake_bitfield_properties();
    test_generated_snowflake_properties();
    test_cleanup();
    TEST_SUITE_END("Deterministic Property and Stress Tests");
}
