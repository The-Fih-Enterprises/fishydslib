/**
 * @file test_client_validation_extended.c
 * @brief Network-free validation tests for high-level client entry points.
 */

#include "test_utils.h"

#include "client/dc_client.h"
#include "client/dc_components_v2.h"
#include "client/dc_message_payload.h"

static dc_client_t* create_test_client(void) {
    dc_client_config_t config;
    dc_client_t* client = NULL;
    dc_client_config_init(&config);
    config.token = "unit_test_token";
    TEST_ASSERT_EQ(DC_OK, dc_client_create(&config, &client),
                   "create disconnected client for validation tests");
    TEST_ASSERT_NOT_NULL(client, "disconnected validation client is returned");
    return client;
}

static void test_raw_multipart_create_validation(void) {
    static const unsigned char byte = 0x2au;
    dc_client_t* client = create_test_client();
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_client_create_message_multipart(
                       NULL, (dc_snowflake_t)1u, "{}", &byte, (size_t)1u,
                       "x.jpg", "image/jpeg", NULL),
                   "multipart create rejects NULL client");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_client_create_message_multipart(
                       client, (dc_snowflake_t)1u, NULL, &byte, (size_t)1u,
                       "x.jpg", "image/jpeg", NULL),
                   "multipart create rejects NULL payload JSON");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_client_create_message_multipart(
                       client, (dc_snowflake_t)1u, "{}", NULL, (size_t)1u,
                       "x.jpg", "image/jpeg", NULL),
                   "multipart create rejects NULL file data");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_client_create_message_multipart(
                       client, (dc_snowflake_t)1u, "{}", &byte, (size_t)1u,
                       NULL, "image/jpeg", NULL),
                   "multipart create rejects NULL filename");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_client_create_message_multipart(
                       client, (dc_snowflake_t)1u, "", &byte, (size_t)1u,
                       "x.jpg", "image/jpeg", NULL),
                   "multipart create rejects empty payload JSON");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_client_create_message_multipart(
                       client, (dc_snowflake_t)1u, "{}", &byte, (size_t)0u,
                       "x.jpg", "image/jpeg", NULL),
                   "multipart create rejects zero-length file");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_client_create_message_multipart(
                       client, (dc_snowflake_t)1u, "{}", &byte, (size_t)1u,
                       "", "image/jpeg", NULL),
                   "multipart create rejects empty filename");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_client_create_message_multipart(
                       client, (dc_snowflake_t)0u, "{}", &byte, (size_t)1u,
                       "x.jpg", "image/jpeg", NULL),
                   "multipart create rejects invalid channel snowflake before I/O");
    dc_client_free(client);
}

static void test_raw_multipart_edit_validation(void) {
    static const unsigned char byte = 0x2au;
    dc_client_t* client = create_test_client();
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_client_edit_message_multipart(
                       client, (dc_snowflake_t)1u, (dc_snowflake_t)2u,
                       NULL, &byte, (size_t)1u, "x.jpg", "image/jpeg", NULL),
                   "multipart edit rejects NULL payload JSON");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_client_edit_message_multipart(
                       client, (dc_snowflake_t)1u, (dc_snowflake_t)2u,
                       "", &byte, (size_t)1u, "x.jpg", "image/jpeg", NULL),
                   "multipart edit rejects empty payload JSON");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_client_edit_message_multipart(
                       client, (dc_snowflake_t)0u, (dc_snowflake_t)2u,
                       "{}", &byte, (size_t)1u, "x.jpg", "image/jpeg", NULL),
                   "multipart edit rejects invalid channel snowflake");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_client_edit_message_multipart(
                       client, (dc_snowflake_t)1u, (dc_snowflake_t)0u,
                       "{}", &byte, (size_t)1u, "x.jpg", "image/jpeg", NULL),
                   "multipart edit rejects invalid message snowflake");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_client_edit_message_multipart(
                       client, (dc_snowflake_t)1u, (dc_snowflake_t)2u,
                       "{}", &byte, (size_t)0u, "x.jpg", "image/jpeg", NULL),
                   "multipart edit rejects zero-length file");
    dc_client_free(client);
}

static void test_typed_payload_wrapper_validation(void) {
    static const unsigned char byte = 0x2au;
    dc_client_t* client = create_test_client();
    dc_message_payload_t empty;
    dc_message_payload_t valid;
    dc_component_t text = {0};
    TEST_ASSERT_EQ(DC_OK, dc_message_payload_init(&empty),
                   "initialize empty typed payload");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_client_create_message_payload_multipart(
                       client, (dc_snowflake_t)1u, &empty, &byte, (size_t)1u,
                       "x.jpg", "image/jpeg", NULL),
                   "typed multipart create rejects empty payload before I/O");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_client_edit_message_payload_multipart(
                       client, (dc_snowflake_t)1u, (dc_snowflake_t)2u,
                       &empty, &byte, (size_t)1u, "x.jpg", "image/jpeg", NULL),
                   "typed multipart edit rejects empty payload before I/O");
    dc_message_payload_free(&empty);

    TEST_ASSERT_EQ(DC_OK, dc_message_payload_init_components_v2(&valid),
                   "initialize valid typed payload");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_text_display_init(&text, "hello"),
                   "initialize typed text display");
    TEST_ASSERT_EQ(DC_OK, dc_message_payload_add_component_move(&valid, &text),
                   "add typed text display");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_client_create_message_payload_multipart(
                       client, (dc_snowflake_t)1u, &valid, NULL, (size_t)1u,
                       "x.jpg", "image/jpeg", NULL),
                   "typed multipart create forwards NULL-file validation");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_client_create_message_payload_multipart(
                       client, (dc_snowflake_t)0u, &valid, &byte, (size_t)1u,
                       "x.jpg", "image/jpeg", NULL),
                   "typed multipart create forwards snowflake validation");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_client_create_message_payload(
                       client, (dc_snowflake_t)0u, &valid, NULL),
                   "typed JSON create rejects invalid channel before I/O");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_client_edit_message_payload(
                       client, (dc_snowflake_t)0u, (dc_snowflake_t)2u,
                       &valid, NULL),
                   "typed JSON edit rejects invalid channel before I/O");
    dc_component_free(&text);
    dc_message_payload_free(&valid);
    dc_client_free(client);
}

static void test_typed_guild_count_validation(void) {
    dc_client_t* client = create_test_client();
    dc_string_t json;
    dc_guild_t guild = {0};
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&json),
                   "initialize guild-count JSON output");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_client_get_guild_with_counts_json(
                       client, (dc_snowflake_t)1u, NULL),
                   "counted guild JSON rejects NULL output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_client_get_guild_with_counts_json(
                       client, (dc_snowflake_t)0u, &json),
                   "counted guild JSON rejects invalid snowflake");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_client_get_guild_with_counts(
                       client, (dc_snowflake_t)1u, NULL),
                   "typed counted guild rejects NULL output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_client_get_guild_with_counts(
                       client, (dc_snowflake_t)0u, &guild),
                   "typed counted guild rejects invalid snowflake");
    dc_guild_free(&guild);
    dc_string_free(&json);
    dc_client_free(client);
}

int main(void) {
    test_init();
    TEST_SUITE_BEGIN("Extended Client Validation Tests");
    test_raw_multipart_create_validation();
    test_raw_multipart_edit_validation();
    test_typed_payload_wrapper_validation();
    test_typed_guild_count_validation();
    test_cleanup();
    TEST_SUITE_END("Extended Client Validation Tests");
}
