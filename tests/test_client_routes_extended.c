/**
 * @file test_client_routes_extended.c
 * @brief Network-free client lifecycle and REST route guard tests.
 *
 * Every route invocation below is deliberately stopped by a public argument
 * guard (or JSON validation) before dc_rest_execute can be reached.  The file
 * owns its main function so it can also be compiled as a standalone C17 test.
 */

#include "client/dc_client.h"

#include <stdio.h>
#include <string.h>

#define SF(value_) ((dc_snowflake_t)(value_))

static unsigned int checks_run = 0u;
static unsigned int checks_failed = 0u;

static void check_status(dc_status_t expected,
                         dc_status_t actual,
                         const char* expression,
                         int line) {
    checks_run++;
    if (actual != expected) {
        checks_failed++;
        (void)fprintf(stderr,
                      "FAIL line %d: %s: expected %s (%d), observed %s (%d)\n",
                      line,
                      expression,
                      dc_status_string(expected),
                      (int)expected,
                      dc_status_string(actual),
                      (int)actual);
    }
}

static void check_true(int condition, const char* expression, int line) {
    checks_run++;
    if (!condition) {
        checks_failed++;
        (void)fprintf(stderr, "FAIL line %d: %s\n", line, expression);
    }
}

#define CHECK_STATUS(expected_, expression_)                                      \
    do {                                                                          \
        const dc_status_t expected_status_ = (expected_);                         \
        const dc_status_t actual_status_ = (expression_);                         \
        check_status(expected_status_, actual_status_, #expression_, __LINE__);   \
    } while (0)

#define CHECK_TRUE(expression_)                                                   \
    check_true((expression_) ? 1 : 0, #expression_, __LINE__)

typedef struct {
    unsigned int calls;
    dc_log_level_t last_level;
    char last_message[64];
} log_probe_t;

static void probe_logger(dc_log_level_t level, const char* message, void* user_data) {
    log_probe_t* probe = (log_probe_t*)user_data;
    if (!probe) return;
    probe->calls++;
    probe->last_level = level;
    probe->last_message[0] = '\0';
    if (message) {
        size_t length = strlen(message);
        if (length >= sizeof(probe->last_message)) {
            length = sizeof(probe->last_message) - 1u;
        }
        memcpy(probe->last_message, message, length);
        probe->last_message[length] = '\0';
    }
}

static dc_client_t* make_offline_client(void) {
    dc_client_config_t config;
    dc_client_t* client = NULL;
    dc_client_config_init(&config);
    config.token = "offline_unit_test_token";
    CHECK_STATUS(DC_OK, dc_client_create(&config, &client));
    CHECK_TRUE(client != NULL);
    return client;
}

static void test_gateway_info_and_config(void) {
    dc_gateway_info_t info;
    memset(&info, 0xa5, sizeof(info));

    CHECK_STATUS(DC_ERROR_NULL_POINTER, dc_gateway_info_init(NULL));
    CHECK_STATUS(DC_OK, dc_gateway_info_init(&info));
    CHECK_TRUE(dc_string_length(&info.url) == 0u);
    CHECK_TRUE(strcmp(dc_string_cstr(&info.url), "") == 0);
    CHECK_TRUE(info.shards == 0u);
    CHECK_TRUE(info.session_limit_total == 0u);
    CHECK_TRUE(info.session_limit_remaining == 0u);
    CHECK_TRUE(info.session_limit_reset_after_ms == 0u);
    CHECK_TRUE(info.session_limit_max_concurrency == 0u);
    dc_gateway_info_free(&info);
    CHECK_TRUE(info.url.data == NULL);
    CHECK_TRUE(info.url.length == 0u);
    CHECK_TRUE(info.url.capacity == 0u);
    CHECK_TRUE(info.shards == 0u);
    dc_gateway_info_free(&info);
    dc_gateway_info_free(NULL);

    dc_client_config_t config;
    memset(&config, 0xa5, sizeof(config));
    dc_client_config_init(&config);
    CHECK_TRUE(config.token == NULL);
    CHECK_TRUE(config.auth_type == DC_HTTP_AUTH_BOT);
    CHECK_TRUE(config.intents == 0u);
    CHECK_TRUE(config.shard_id == 0u);
    CHECK_TRUE(config.shard_count == 0u);
    CHECK_TRUE(config.large_threshold == 0u);
    CHECK_TRUE(config.user_agent == NULL);
    CHECK_TRUE(config.use_user_agent_info == 0);
    CHECK_TRUE(config.event_callback == NULL);
    CHECK_TRUE(config.state_callback == NULL);
    CHECK_TRUE(config.user_data == NULL);
    CHECK_TRUE(config.http_timeout_ms == 30000u);
    CHECK_TRUE(config.gateway_timeout_ms == 60000u);
    CHECK_TRUE(config.enable_compression == 0);
    CHECK_TRUE(config.enable_payload_compression == 0);
    CHECK_TRUE(config.log_callback == NULL);
    CHECK_TRUE(config.log_user_data == NULL);
    CHECK_TRUE(config.log_level == DC_LOG_INFO);
    dc_client_config_init(NULL);

    const dc_user_agent_t user_agent = {
        .name = "route-tests",
        .version = "1.0.0",
        .url = "https://example.test",
        .extra = "offline"
    };
    config.user_agent = "discarded explicit user agent";
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_config_set_user_agent_info(NULL, &user_agent));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_config_set_user_agent_info(&config, NULL));
    CHECK_STATUS(DC_OK,
                 dc_client_config_set_user_agent_info(&config, &user_agent));
    CHECK_TRUE(config.use_user_agent_info == 1);
    CHECK_TRUE(config.user_agent == NULL);
    CHECK_TRUE(config.user_agent_info.name == user_agent.name);
    CHECK_TRUE(config.user_agent_info.version == user_agent.version);
    CHECK_TRUE(config.user_agent_info.url == user_agent.url);
    CHECK_TRUE(config.user_agent_info.extra == user_agent.extra);
}

static void test_client_lifecycle(void) {
    dc_client_config_t config;
    dc_client_t* client = NULL;
    dc_client_config_init(&config);

    CHECK_STATUS(DC_ERROR_NULL_POINTER, dc_client_create(NULL, &client));
    CHECK_STATUS(DC_ERROR_NULL_POINTER, dc_client_create(&config, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM, dc_client_create(&config, &client));
    config.token = "";
    CHECK_STATUS(DC_ERROR_INVALID_PARAM, dc_client_create(&config, &client));
    CHECK_STATUS(DC_ERROR_NULL_POINTER, dc_client_init(NULL, &client));
    CHECK_STATUS(DC_ERROR_NULL_POINTER, dc_client_init(&config, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM, dc_client_init(&config, &client));

    log_probe_t probe;
    memset(&probe, 0, sizeof(probe));
    dc_client_config_init(&config);
    config.token = "offline_unit_test_token";
    config.log_callback = probe_logger;
    config.log_user_data = &probe;
    config.log_level = DC_LOG_INFO;
    CHECK_STATUS(DC_OK, dc_client_create(&config, &client));
    CHECK_TRUE(client != NULL);
    CHECK_TRUE(probe.calls == 1u);
    CHECK_TRUE(probe.last_level == DC_LOG_INFO);
    CHECK_TRUE(strcmp(probe.last_message, "Client created") == 0);

    CHECK_STATUS(DC_ERROR_NULL_POINTER, dc_client_start(NULL));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_start_with_gateway_url(NULL, "wss://example.test"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_start_with_gateway_url(client, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_start_with_gateway_url(client, ""));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_start_with_gateway_url(client, "http://example.test"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_start_with_gateway_url(client, "ws://example.test"));
    CHECK_STATUS(DC_ERROR_NULL_POINTER, dc_client_stop(NULL));
    CHECK_STATUS(DC_ERROR_NULL_POINTER, dc_client_process(NULL, 0u));
    {
        const dc_status_t process_status = dc_client_process(client, 0u);
        CHECK_TRUE(process_status == DC_OK ||
                   process_status == DC_ERROR_TIMEOUT ||
                   process_status == DC_ERROR_INVALID_STATE);
    }
    CHECK_STATUS(DC_OK, dc_client_stop(client));

    const unsigned int calls_before_disable = probe.calls;
    dc_client_set_logger(client, NULL, NULL, DC_LOG_TRACE);
    CHECK_STATUS(DC_OK, dc_client_stop(client));
    CHECK_TRUE(probe.calls == calls_before_disable);
    dc_client_set_logger(NULL, probe_logger, &probe, DC_LOG_TRACE);

    dc_client_shutdown(client);
    client = NULL;
    config.log_callback = NULL;
    config.log_user_data = NULL;
    CHECK_STATUS(DC_OK, dc_client_init(&config, &client));
    CHECK_TRUE(client != NULL);
    dc_client_free(client);
    dc_client_free(NULL);
    dc_client_shutdown(NULL);

    dc_client_config_init(&config);
    config.token = "bearer_offline_unit_test_token";
    config.auth_type = DC_HTTP_AUTH_BEARER;
    CHECK_STATUS(DC_OK, dc_client_create(&config, &client));
    CHECK_TRUE(client != NULL);
    dc_client_free(client);
}

static void test_user_route_guards(dc_client_t* client) {
    dc_string_t output;
    dc_user_t user = {0};
    dc_guild_member_t member = {0};
    dc_channel_t channel = {0};
    CHECK_STATUS(DC_OK, dc_string_init(&output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER, dc_client_get_gateway_info(client, NULL));
    CHECK_STATUS(DC_ERROR_NULL_POINTER, dc_client_get_current_user(client, NULL));
    CHECK_STATUS(DC_ERROR_NULL_POINTER, dc_client_get_user(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM, dc_client_get_user(client, SF(0), &user));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_current_user_json(client, NULL, &user));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_current_user_json(client, "", &user));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_modify_current_user_json(client, "not-json", &user));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_current_user_guilds_json(client, 1u, SF(0), SF(0), 0, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_current_user_guilds_json(client, 201u, SF(0), SF(0), 0, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_current_user_guilds_json(client, 1u, SF(1), SF(2), 0, &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_current_user_guild_member_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_current_user_guild_member_json(client, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_current_user_guild_member(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_current_user_guild_member(client, SF(0), &member));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM, dc_client_leave_guild(client, SF(0)));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_dm_channel_json(client, NULL, &channel));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_dm_channel_json(client, "", &channel));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_create_dm_channel_json(client, "not-json", &channel));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_dm_channel(client, SF(0), &channel));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_dm_channel(NULL, SF(1), &channel));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_current_user_connections_json(client, NULL));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_current_user_application_role_connection_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_current_user_application_role_connection_json(client, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_update_current_user_application_role_connection_json(
                     client, SF(1), NULL, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_update_current_user_application_role_connection_json(
                     client, SF(1), "{}", NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_update_current_user_application_role_connection_json(
                     client, SF(1), "", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_update_current_user_application_role_connection_json(
                     client, SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_update_current_user_application_role_connection_json(
                     client, SF(1), "not-json", &output));

    dc_string_free(&output);
}

static void test_message_and_channel_route_guards(dc_client_t* client) {
    static const unsigned char file_byte = 0x5au;
    char overlong_content[2002];
    dc_string_t output;
    dc_channel_t channel = {0};
    dc_message_t message = {0};
    dc_snowflake_t message_id = SF(99);
    memset(overlong_content, 'x', sizeof(overlong_content) - 1u);
    overlong_content[sizeof(overlong_content) - 1u] = '\0';
    CHECK_STATUS(DC_OK, dc_string_init(&output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_message(client, SF(1), NULL, &message_id));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_message(client, SF(1), "", &message_id));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_message(client, SF(1), overlong_content, &message_id));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_message(client, SF(0), "x", &message_id));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_message(NULL, SF(1), "x", &message_id));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_message_json(client, SF(1), NULL, &message_id));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_message_json(client, SF(0), "{}", &message_id));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_message_json(client, SF(1), "", &message_id));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_create_message_json(client, SF(1), "not-json", &message_id));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_message_multipart(client, SF(1), NULL,
                                                    &file_byte, (size_t)1u, "x.txt", NULL,
                                                    &message_id));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_message_multipart(client, SF(1), "{}",
                                                    NULL, (size_t)1u, "x.txt", NULL,
                                                    &message_id));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_message_multipart(client, SF(1), "{}",
                                                    &file_byte, (size_t)1u, NULL, NULL,
                                                    &message_id));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_message_multipart(client, SF(1), "",
                                                    &file_byte, (size_t)1u, "x.txt", NULL,
                                                    &message_id));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_message_multipart(client, SF(1), "{}",
                                                    &file_byte, (size_t)0u, "x.txt", NULL,
                                                    &message_id));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_message_multipart(client, SF(1), "{}",
                                                    &file_byte, (size_t)1u, "", NULL,
                                                    &message_id));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_message_multipart(client, SF(0), "{}",
                                                    &file_byte, (size_t)1u, "x.txt", NULL,
                                                    &message_id));

    CHECK_STATUS(DC_ERROR_NULL_POINTER, dc_client_get_channel(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM, dc_client_get_channel(client, SF(0), &channel));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_channel_json(client, SF(1), NULL, &channel));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_channel_json(client, SF(0), "{}", &channel));
    CHECK_STATUS(DC_ERROR_INVALID_FORMAT,
                 dc_client_modify_channel_json(client, SF(1), "", &channel));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_modify_channel_json(client, SF(1), "not-json", &channel));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_channel(client, SF(0), &channel));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_list_channel_messages_json(
                     client, SF(1), 1u, SF(0), SF(0), SF(0), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_list_channel_messages_json(
                     client, SF(0), 1u, SF(0), SF(0), SF(0), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_list_channel_messages_json(
                     client, SF(1), 101u, SF(0), SF(0), SF(0), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_list_channel_messages_json(
                     client, SF(1), 1u, SF(2), SF(3), SF(0), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_list_channel_messages_json(
                     client, SF(1), 1u, SF(2), SF(0), SF(3), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_list_channel_messages_json(
                     client, SF(1), 1u, SF(0), SF(2), SF(3), &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_message(client, SF(1), SF(2), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_message(client, SF(0), SF(2), &message));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_message(client, SF(1), SF(0), &message));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_edit_message_content(client, SF(1), SF(2), NULL, &message));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_edit_message_content(client, SF(0), SF(2), "x", &message));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_edit_message_content(client, SF(1), SF(0), "x", &message));

    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_message(client, SF(0), SF(2)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_message(client, SF(1), SF(0)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_pin_message(client, SF(0), SF(2)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_pin_message(client, SF(1), SF(0)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_unpin_message(client, SF(0), SF(2)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_unpin_message(client, SF(1), SF(0)));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_pinned_messages_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_pinned_messages_json(client, SF(0), &output));

    dc_string_free(&output);
}

static void test_guild_core_route_guards(dc_client_t* client) {
    dc_string_t output;
    dc_guild_t guild = {0};
    dc_channel_t channel = {0};
    dc_channel_list_t channels = {0};
    dc_guild_member_t member = {0};
    dc_guild_member_list_t members = {0};
    dc_role_t role = {0};
    dc_role_list_t roles = {0};
    CHECK_STATUS(DC_OK, dc_string_init(&output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_json(client, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_with_counts_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_with_counts_json(client, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild(client, SF(0), &guild));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_with_counts(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_with_counts(client, SF(0), &guild));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_channels_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_channels_json(client, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_channels(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_channels(client, SF(0), &channels));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_search_guild_messages_json(client, SF(1), NULL, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_search_guild_messages_json(client, SF(0), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_search_guild_messages_json(client, SF(1), "?content=x", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_search_guild_messages_json(client, SF(1), "&content=x", &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_guild_json(client, SF(1), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_json(client, SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_FORMAT,
                 dc_client_modify_guild_json(client, SF(1), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_modify_guild_json(client, SF(1), "not-json", &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_guild(client, SF(1), NULL, &guild));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild(client, SF(0), "{}", &guild));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_modify_guild(client, SF(1), "not-json", &guild));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_guild_channel_json(client, SF(1), NULL, &channel));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_guild_channel_json(client, SF(0), "{}", &channel));
    CHECK_STATUS(DC_ERROR_INVALID_FORMAT,
                 dc_client_create_guild_channel_json(client, SF(1), "", &channel));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_create_guild_channel_json(client, SF(1), "not-json", &channel));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_member_json(client, SF(1), SF(2), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_member_json(client, SF(0), SF(2), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_member_json(client, SF(1), SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_member(client, SF(1), SF(2), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_member(client, SF(0), SF(2), &member));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_member(client, SF(1), SF(0), &member));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_list_guild_members_json(client, SF(1), 1u, SF(0), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_list_guild_members_json(client, SF(0), 1u, SF(0), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_list_guild_members_json(client, SF(1), 1001u, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_list_guild_members(client, SF(1), 1u, SF(0), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_list_guild_members(client, SF(0), 1u, SF(0), &members));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_list_guild_members(client, SF(1), 1001u, SF(0), &members));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_roles_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_roles_json(client, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_roles(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_roles(client, SF(0), &roles));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_guild_role_json(client, SF(1), NULL, &role));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_guild_role_json(client, SF(0), "{}", &role));
    CHECK_STATUS(DC_ERROR_INVALID_FORMAT,
                 dc_client_create_guild_role_json(client, SF(1), "", &role));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_create_guild_role_json(client, SF(1), "not-json", &role));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_guild_role_positions_json(client, SF(1), NULL, &roles));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_role_positions_json(client, SF(0), "[]", &roles));
    CHECK_STATUS(DC_ERROR_INVALID_FORMAT,
                 dc_client_modify_guild_role_positions_json(client, SF(1), "", &roles));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_modify_guild_role_positions_json(client, SF(1), "not-json", &roles));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_guild_role_json(client, SF(1), SF(2), NULL, &role));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_role_json(client, SF(0), SF(2), "{}", &role));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_role_json(client, SF(1), SF(0), "{}", &role));
    CHECK_STATUS(DC_ERROR_INVALID_FORMAT,
                 dc_client_modify_guild_role_json(client, SF(1), SF(2), "", &role));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_modify_guild_role_json(client, SF(1), SF(2), "not-json", &role));

    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_guild_role(client, SF(0), SF(2)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_guild_role(client, SF(1), SF(0)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_remove_guild_member(client, SF(0), SF(2)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_remove_guild_member(client, SF(1), SF(0)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_add_guild_member_role(client, SF(0), SF(2), SF(3)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_add_guild_member_role(client, SF(1), SF(0), SF(3)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_add_guild_member_role(client, SF(1), SF(2), SF(0)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_remove_guild_member_role(client, SF(0), SF(2), SF(3)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_remove_guild_member_role(client, SF(1), SF(0), SF(3)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_remove_guild_member_role(client, SF(1), SF(2), SF(0)));

    dc_string_free(&output);
}

static void test_webhook_route_guards(dc_client_t* client) {
    dc_string_t output;
    CHECK_STATUS(DC_OK, dc_string_init(&output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_channel_webhook_json(client, SF(1), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_channel_webhook_json(client, SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_FORMAT,
                 dc_client_create_channel_webhook_json(client, SF(1), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_create_channel_webhook_json(client, SF(1), "not-json", &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_channel_webhooks_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_channel_webhooks_json(client, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_webhooks_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_webhooks_json(client, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_webhook_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_webhook_json(client, SF(0), &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_webhook_with_token_json(client, SF(1), NULL, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_webhook_with_token_json(client, SF(1), "token", NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_webhook_with_token_json(client, SF(0), "token", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_webhook_with_token_json(client, SF(1), "", &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_webhook_json(client, SF(1), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_webhook_json(client, SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_FORMAT,
                 dc_client_modify_webhook_json(client, SF(1), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_modify_webhook_json(client, SF(1), "not-json", &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_webhook_with_token_json(
                     client, SF(1), NULL, "{}", &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_webhook_with_token_json(
                     client, SF(1), "token", NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_webhook_with_token_json(
                     client, SF(0), "token", "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_webhook_with_token_json(
                     client, SF(1), "", "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_FORMAT,
                 dc_client_modify_webhook_with_token_json(
                     client, SF(1), "token", "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_modify_webhook_with_token_json(
                     client, SF(1), "token", "not-json", &output));

    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_webhook(client, SF(0)));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_delete_webhook_with_token(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_webhook_with_token(client, SF(0), "token"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_webhook_with_token(client, SF(1), ""));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_execute_webhook_json(client, SF(1), NULL, "{}", 0, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_execute_webhook_json(client, SF(1), "token", NULL, 0, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_execute_webhook_json(client, SF(0), "token", "{}", 0, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_execute_webhook_json(client, SF(1), "", "{}", 0, &output));
    CHECK_STATUS(DC_ERROR_INVALID_FORMAT,
                 dc_client_execute_webhook_json(client, SF(1), "token", "", 0, &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_execute_webhook_json(client, SF(1), "token", "not-json", 0, &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_webhook_message_json(
                     client, SF(1), NULL, SF(2), SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_webhook_message_json(
                     client, SF(1), "token", SF(2), SF(0), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_webhook_message_json(
                     client, SF(0), "token", SF(2), SF(0), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_webhook_message_json(
                     client, SF(1), "token", SF(0), SF(0), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_webhook_message_json(
                     client, SF(1), "", SF(2), SF(0), &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_edit_webhook_message_json(
                     client, SF(1), NULL, SF(2), "{}", SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_edit_webhook_message_json(
                     client, SF(1), "token", SF(2), NULL, SF(0), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_edit_webhook_message_json(
                     client, SF(0), "token", SF(2), "{}", SF(0), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_edit_webhook_message_json(
                     client, SF(1), "token", SF(0), "{}", SF(0), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_edit_webhook_message_json(
                     client, SF(1), "", SF(2), "{}", SF(0), &output));
    CHECK_STATUS(DC_ERROR_INVALID_FORMAT,
                 dc_client_edit_webhook_message_json(
                     client, SF(1), "token", SF(2), "", SF(0), &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_edit_webhook_message_json(
                     client, SF(1), "token", SF(2), "not-json", SF(0), &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_delete_webhook_message(
                     client, SF(1), NULL, SF(2), SF(0)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_webhook_message(
                     client, SF(0), "token", SF(2), SF(0)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_webhook_message(
                     client, SF(1), "token", SF(0), SF(0)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_webhook_message(
                     client, SF(1), "", SF(2), SF(0)));

    dc_string_free(&output);
}

static void test_application_command_route_guards(dc_client_t* client) {
    dc_string_t output;
    CHECK_STATUS(DC_OK, dc_string_init(&output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_current_application_json(client, NULL));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_current_application_json(client, NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_current_application_json(client, "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_modify_current_application_json(client, "not-json", &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_application_role_connection_metadata_json(
                     client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_application_role_connection_metadata_json(
                     client, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_update_application_role_connection_metadata_json(
                     client, SF(1), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_update_application_role_connection_metadata_json(
                     client, SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_update_application_role_connection_metadata_json(
                     client, SF(1), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_update_application_role_connection_metadata_json(
                     client, SF(1), "not-json", &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_global_application_commands_json(client, SF(1), 0, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_global_application_commands_json(client, SF(0), 0, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_global_application_command_json(client, SF(1), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_global_application_command_json(client, SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_global_application_command_json(client, SF(1), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_create_global_application_command_json(client, SF(1), "not-json", &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_global_application_command_json(client, SF(1), SF(2), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_global_application_command_json(client, SF(0), SF(2), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_global_application_command_json(client, SF(1), SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_global_application_command_json(
                     client, SF(1), SF(2), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_global_application_command_json(
                     client, SF(0), SF(2), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_global_application_command_json(
                     client, SF(1), SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_global_application_command_json(
                     client, SF(1), SF(2), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_modify_global_application_command_json(
                     client, SF(1), SF(2), "not-json", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_global_application_command(client, SF(0), SF(2)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_global_application_command(client, SF(1), SF(0)));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_bulk_overwrite_global_application_commands_json(
                     client, SF(1), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_bulk_overwrite_global_application_commands_json(
                     client, SF(0), "[]", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_bulk_overwrite_global_application_commands_json(
                     client, SF(1), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_bulk_overwrite_global_application_commands_json(
                     client, SF(1), "not-json", &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_application_commands_json(
                     client, SF(1), SF(2), 0, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_application_commands_json(
                     client, SF(0), SF(2), 0, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_application_commands_json(
                     client, SF(1), SF(0), 0, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_guild_application_command_json(
                     client, SF(1), SF(2), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_guild_application_command_json(
                     client, SF(0), SF(2), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_guild_application_command_json(
                     client, SF(1), SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_guild_application_command_json(
                     client, SF(1), SF(2), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_create_guild_application_command_json(
                     client, SF(1), SF(2), "not-json", &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_application_command_json(
                     client, SF(1), SF(2), SF(3), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_application_command_json(
                     client, SF(0), SF(2), SF(3), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_application_command_json(
                     client, SF(1), SF(0), SF(3), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_application_command_json(
                     client, SF(1), SF(2), SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_guild_application_command_json(
                     client, SF(1), SF(2), SF(3), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_application_command_json(
                     client, SF(0), SF(2), SF(3), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_application_command_json(
                     client, SF(1), SF(0), SF(3), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_application_command_json(
                     client, SF(1), SF(2), SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_application_command_json(
                     client, SF(1), SF(2), SF(3), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_modify_guild_application_command_json(
                     client, SF(1), SF(2), SF(3), "not-json", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_guild_application_command(client, SF(0), SF(2), SF(3)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_guild_application_command(client, SF(1), SF(0), SF(3)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_guild_application_command(client, SF(1), SF(2), SF(0)));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_bulk_overwrite_guild_application_commands_json(
                     client, SF(1), SF(2), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_bulk_overwrite_guild_application_commands_json(
                     client, SF(0), SF(2), "[]", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_bulk_overwrite_guild_application_commands_json(
                     client, SF(1), SF(0), "[]", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_bulk_overwrite_guild_application_commands_json(
                     client, SF(1), SF(2), "", &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_application_command_permissions_json(
                     client, SF(1), SF(2), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_application_command_permissions_json(
                     client, SF(0), SF(2), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_application_command_permissions_json(
                     client, SF(1), SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_application_command_permissions_json(
                     client, SF(1), SF(2), SF(3), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_application_command_permissions_json(
                     client, SF(0), SF(2), SF(3), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_application_command_permissions_json(
                     client, SF(1), SF(0), SF(3), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_application_command_permissions_json(
                     client, SF(1), SF(2), SF(0), &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_edit_application_command_permissions_json(
                     client, SF(1), SF(2), SF(3), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_edit_application_command_permissions_json(
                     client, SF(0), SF(2), SF(3), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_edit_application_command_permissions_json(
                     client, SF(1), SF(0), SF(3), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_edit_application_command_permissions_json(
                     client, SF(1), SF(2), SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_edit_application_command_permissions_json(
                     client, SF(1), SF(2), SF(3), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_edit_application_command_permissions_json(
                     client, SF(1), SF(2), SF(3), "not-json", &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_batch_edit_application_command_permissions_json(
                     client, SF(1), SF(2), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_batch_edit_application_command_permissions_json(
                     client, SF(0), SF(2), "[]", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_batch_edit_application_command_permissions_json(
                     client, SF(1), SF(0), "[]", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_batch_edit_application_command_permissions_json(
                     client, SF(1), SF(2), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_batch_edit_application_command_permissions_json(
                     client, SF(1), SF(2), "not-json", &output));

    dc_string_free(&output);
}

static void test_message_expansion_route_guards(dc_client_t* client) {
    dc_string_t output;
    dc_message_t message = {0};
    CHECK_STATUS(DC_OK, dc_string_init(&output));

    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_crosspost_message_json(client, SF(0), SF(2), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_crosspost_message_json(client, SF(1), SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_edit_message_json(client, SF(1), SF(2), NULL, &message));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_edit_message_json(client, SF(0), SF(2), "{}", &message));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_edit_message_json(client, SF(1), SF(0), "{}", &message));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_edit_message_json(client, SF(1), SF(2), "", &message));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_edit_message_json(client, SF(1), SF(2), "not-json", &message));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_bulk_delete_messages_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_bulk_delete_messages_json(client, SF(0), "{}"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_bulk_delete_messages_json(client, SF(1), ""));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_bulk_delete_messages_json(client, SF(1), "not-json"));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_reaction_encoded(client, SF(1), SF(2), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_reaction_encoded(client, SF(1), SF(2), ""));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_reaction_encoded(client, SF(0), SF(2), "x"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_reaction_encoded(client, SF(1), SF(0), "x"));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_delete_own_reaction_encoded(client, SF(1), SF(2), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_own_reaction_encoded(client, SF(1), SF(2), ""));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_own_reaction_encoded(client, SF(0), SF(2), "x"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_own_reaction_encoded(client, SF(1), SF(0), "x"));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_delete_user_reaction_encoded(
                     client, SF(1), SF(2), NULL, SF(3)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_user_reaction_encoded(
                     client, SF(1), SF(2), "", SF(3)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_user_reaction_encoded(
                     client, SF(0), SF(2), "x", SF(3)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_user_reaction_encoded(
                     client, SF(1), SF(0), "x", SF(3)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_user_reaction_encoded(
                     client, SF(1), SF(2), "x", SF(0)));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_reactions_encoded_json(
                     client, SF(1), SF(2), NULL, 0, SF(0), 1u, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_reactions_encoded_json(
                     client, SF(1), SF(2), "x", 0, SF(0), 1u, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_reactions_encoded_json(
                     client, SF(1), SF(2), "", 0, SF(0), 1u, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_reactions_encoded_json(
                     client, SF(1), SF(2), "x", -1, SF(0), 1u, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_reactions_encoded_json(
                     client, SF(1), SF(2), "x", 2, SF(0), 1u, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_reactions_encoded_json(
                     client, SF(1), SF(2), "x", 0, SF(0), 101u, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_reactions_encoded_json(
                     client, SF(0), SF(2), "x", 0, SF(0), 1u, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_reactions_encoded_json(
                     client, SF(1), SF(0), "x", 0, SF(0), 1u, &output));

    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_all_reactions(client, SF(0), SF(2)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_all_reactions(client, SF(1), SF(0)));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_delete_all_reactions_for_emoji_encoded(
                     client, SF(1), SF(2), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_all_reactions_for_emoji_encoded(
                     client, SF(1), SF(2), ""));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_all_reactions_for_emoji_encoded(
                     client, SF(0), SF(2), "x"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_all_reactions_for_emoji_encoded(
                     client, SF(1), SF(0), "x"));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_channel_pins_json(client, SF(1), NULL, 1u, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_channel_pins_json(client, SF(1), NULL, 51u, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_channel_pins_json(client, SF(1), "", 1u, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_channel_pins_json(client, SF(0), NULL, 1u, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_edit_channel_permissions_json(client, SF(1), SF(2), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_edit_channel_permissions_json(client, SF(1), SF(2), ""));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_edit_channel_permissions_json(client, SF(0), SF(2), "{}"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_edit_channel_permissions_json(client, SF(1), SF(0), "{}"));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_edit_channel_permissions_json(client, SF(1), SF(2), "not-json"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_channel_permission(client, SF(0), SF(2)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_channel_permission(client, SF(1), SF(0)));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_channel_invites_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_channel_invites_json(client, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_channel_invite_json(client, SF(1), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_channel_invite_json(client, SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_FORMAT,
                 dc_client_create_channel_invite_json(client, SF(1), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_create_channel_invite_json(client, SF(1), "not-json", &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_follow_announcement_channel_json(client, SF(1), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_follow_announcement_channel_json(client, SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_follow_announcement_channel_json(client, SF(1), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_follow_announcement_channel_json(client, SF(1), "not-json", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_trigger_typing_indicator(client, SF(0)));

    dc_string_free(&output);
}

static void test_invite_and_thread_route_guards(dc_client_t* client) {
    dc_string_t output;
    CHECK_STATUS(DC_OK, dc_string_init(&output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_invite_json(client, NULL, 0, 0, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_invite_json(client, "code", 0, 0, SF(0), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_invite_json(client, "", 0, 0, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_delete_invite_json(client, NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_invite_json(client, "", &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_start_thread_from_message_json(
                     client, SF(1), SF(2), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_start_thread_from_message_json(
                     client, SF(0), SF(2), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_start_thread_from_message_json(
                     client, SF(1), SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_start_thread_from_message_json(
                     client, SF(1), SF(2), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_start_thread_from_message_json(
                     client, SF(1), SF(2), "not-json", &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_start_thread_without_message_json(
                     client, SF(1), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_start_thread_without_message_json(
                     client, SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_start_thread_without_message_json(
                     client, SF(1), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_start_thread_without_message_json(
                     client, SF(1), "not-json", &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_start_forum_or_media_thread_json(
                     client, SF(1), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_start_forum_or_media_thread_json(
                     client, SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_start_forum_or_media_thread_json(
                     client, SF(1), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_start_forum_or_media_thread_json(
                     client, SF(1), "not-json", &output));

    CHECK_STATUS(DC_ERROR_INVALID_PARAM, dc_client_join_thread(client, SF(0)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_add_thread_member(client, SF(0), SF(2)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_add_thread_member(client, SF(1), SF(0)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM, dc_client_leave_thread(client, SF(0)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_remove_thread_member(client, SF(0), SF(2)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_remove_thread_member(client, SF(1), SF(0)));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_thread_member_json(client, SF(1), SF(2), 0, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_thread_member_json(client, SF(0), SF(2), 0, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_thread_member_json(client, SF(1), SF(0), 0, &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_list_thread_members_json(
                     client, SF(1), 0, SF(0), 1u, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_list_thread_members_json(
                     client, SF(1), 0, SF(0), 101u, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_list_thread_members_json(
                     client, SF(0), 0, SF(0), 1u, &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_list_public_archived_threads_json(
                     client, SF(1), NULL, 1u, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_list_public_archived_threads_json(
                     client, SF(1), "", 1u, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_list_public_archived_threads_json(
                     client, SF(1), NULL, 101u, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_list_public_archived_threads_json(
                     client, SF(0), NULL, 1u, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_list_private_archived_threads_json(
                     client, SF(1), NULL, 1u, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_list_private_archived_threads_json(
                     client, SF(1), "", 1u, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_list_private_archived_threads_json(
                     client, SF(1), NULL, 101u, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_list_private_archived_threads_json(
                     client, SF(0), NULL, 1u, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_list_joined_private_archived_threads_json(
                     client, SF(1), SF(0), 1u, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_list_joined_private_archived_threads_json(
                     client, SF(1), SF(0), 101u, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_list_joined_private_archived_threads_json(
                     client, SF(0), SF(0), 1u, &output));

    dc_string_free(&output);
}

static void test_guild_expansion_route_guards(dc_client_t* client) {
    dc_string_t output;
    CHECK_STATUS(DC_OK, dc_string_init(&output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_preview_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_preview_json(client, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_guild_channel_positions_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_channel_positions_json(client, SF(0), "[]"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_channel_positions_json(client, SF(1), ""));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_modify_guild_channel_positions_json(client, SF(1), "not-json"));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_list_active_guild_threads_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_list_active_guild_threads_json(client, SF(0), &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_search_guild_members_json(client, SF(1), NULL, 1u, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_search_guild_members_json(client, SF(1), "x", 1u, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_search_guild_members_json(client, SF(1), "", 1u, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_search_guild_members_json(client, SF(1), "x", 1001u, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_search_guild_members_json(client, SF(0), "x", 1u, &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_guild_member_json(
                     client, SF(1), SF(2), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_member_json(
                     client, SF(0), SF(2), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_member_json(
                     client, SF(1), SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_member_json(
                     client, SF(1), SF(2), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_modify_guild_member_json(
                     client, SF(1), SF(2), "not-json", &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_current_member_json(client, SF(1), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_current_member_json(client, SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_current_member_json(client, SF(1), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_modify_current_member_json(client, SF(1), "not-json", &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_current_user_nick_json(client, SF(1), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_current_user_nick_json(client, SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_current_user_nick_json(client, SF(1), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_modify_current_user_nick_json(client, SF(1), "not-json", &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_bans_json(
                     client, SF(1), 1u, SF(0), SF(0), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_bans_json(
                     client, SF(1), 1001u, SF(0), SF(0), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_bans_json(
                     client, SF(0), 1u, SF(0), SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_ban_json(client, SF(1), SF(2), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_ban_json(client, SF(0), SF(2), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_ban_json(client, SF(1), SF(0), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_guild_ban(client, SF(1), SF(2), -2));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_guild_ban(client, SF(1), SF(2), 604801));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_guild_ban(client, SF(0), SF(2), -1));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_guild_ban(client, SF(1), SF(0), -1));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_remove_guild_ban(client, SF(0), SF(2)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_remove_guild_ban(client, SF(1), SF(0)));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_bulk_guild_ban_json(client, SF(1), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_bulk_guild_ban_json(client, SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_bulk_guild_ban_json(client, SF(1), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_bulk_guild_ban_json(client, SF(1), "not-json", &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_role_json(client, SF(1), SF(2), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_role_json(client, SF(0), SF(2), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_role_json(client, SF(1), SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_role_member_counts_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_role_member_counts_json(client, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_prune_count_json(client, SF(1), 1u, NULL, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_prune_count_json(client, SF(1), 31u, NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_prune_count_json(client, SF(1), 1u, "", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_prune_count_json(client, SF(0), 1u, NULL, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_begin_guild_prune_json(client, SF(1), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_begin_guild_prune_json(client, SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_begin_guild_prune_json(client, SF(1), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_begin_guild_prune_json(client, SF(1), "not-json", &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_voice_regions_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_voice_regions_json(client, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_invites_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_invites_json(client, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_integrations_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_integrations_json(client, SF(0), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_guild_integration(client, SF(0), SF(2)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_guild_integration(client, SF(1), SF(0)));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_audit_log_json(
                     client, SF(1), SF(0), 0u, SF(0), SF(0), 1u, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_audit_log_json(
                     client, SF(1), SF(0), 0u, SF(0), SF(0), 101u, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_audit_log_json(
                     client, SF(0), SF(0), 0u, SF(0), SF(0), 1u, &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_widget_settings_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_widget_settings_json(client, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_guild_widget_json(client, SF(1), NULL, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_guild_widget_json(client, SF(1), "{}", NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_widget_json(client, SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_widget_json(client, SF(1), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_modify_guild_widget_json(client, SF(1), "not-json", &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_widget_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_widget_json(client, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_vanity_url_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_vanity_url_json(client, SF(0), &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_welcome_screen_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_welcome_screen_json(client, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_guild_welcome_screen_json(client, SF(1), NULL, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_guild_welcome_screen_json(client, SF(1), "{}", NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_welcome_screen_json(client, SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_welcome_screen_json(client, SF(1), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_modify_guild_welcome_screen_json(client, SF(1), "not-json", &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_onboarding_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_onboarding_json(client, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_guild_onboarding_json(client, SF(1), NULL, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_guild_onboarding_json(client, SF(1), "{}", NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_onboarding_json(client, SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_onboarding_json(client, SF(1), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_modify_guild_onboarding_json(client, SF(1), "not-json", &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_guild_incident_actions_json(client, SF(1), NULL, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_guild_incident_actions_json(client, SF(1), "{}", NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_incident_actions_json(client, SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_incident_actions_json(client, SF(1), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_modify_guild_incident_actions_json(client, SF(1), "not-json", &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_list_auto_moderation_rules_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_list_auto_moderation_rules_json(client, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_auto_moderation_rule_json(client, SF(1), SF(2), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_auto_moderation_rule_json(client, SF(0), SF(2), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_auto_moderation_rule_json(client, SF(1), SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_auto_moderation_rule_json(client, SF(1), NULL, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_auto_moderation_rule_json(client, SF(1), "{}", NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_auto_moderation_rule_json(client, SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_auto_moderation_rule_json(client, SF(1), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_create_auto_moderation_rule_json(client, SF(1), "not-json", &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_auto_moderation_rule_json(
                     client, SF(1), SF(2), NULL, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_auto_moderation_rule_json(
                     client, SF(1), SF(2), "{}", NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_auto_moderation_rule_json(
                     client, SF(0), SF(2), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_auto_moderation_rule_json(
                     client, SF(1), SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_auto_moderation_rule_json(
                     client, SF(1), SF(2), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_modify_auto_moderation_rule_json(
                     client, SF(1), SF(2), "not-json", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_auto_moderation_rule(client, SF(0), SF(2)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_auto_moderation_rule(client, SF(1), SF(0)));

    dc_string_free(&output);
}

static void test_stage_poll_sound_and_voice_guards(dc_client_t* client) {
    dc_string_t output;
    CHECK_STATUS(DC_OK, dc_string_init(&output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_stage_instance_json(client, NULL, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_stage_instance_json(client, "{}", NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_stage_instance_json(client, "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_create_stage_instance_json(client, "not-json", &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_stage_instance_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_stage_instance_json(client, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_stage_instance_json(client, SF(1), NULL, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_stage_instance_json(client, SF(1), "{}", NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_stage_instance_json(client, SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_stage_instance_json(client, SF(1), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_modify_stage_instance_json(client, SF(1), "not-json", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_stage_instance(client, SF(0)));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_poll_answer_voters_json(
                     client, SF(1), SF(2), 1u, SF(0), 1u, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_poll_answer_voters_json(
                     client, SF(1), SF(2), 0u, SF(0), 1u, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_poll_answer_voters_json(
                     client, SF(1), SF(2), 1u, SF(0), 101u, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_poll_answer_voters_json(
                     client, SF(0), SF(2), 1u, SF(0), 1u, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_poll_answer_voters_json(
                     client, SF(1), SF(0), 1u, SF(0), 1u, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_end_poll_json(client, SF(1), SF(2), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_end_poll_json(client, SF(0), SF(2), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_end_poll_json(client, SF(1), SF(0), &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_send_soundboard_sound_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_send_soundboard_sound_json(client, SF(0), "{}"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_send_soundboard_sound_json(client, SF(1), ""));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_send_soundboard_sound_json(client, SF(1), "not-json"));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_list_default_soundboard_sounds_json(client, NULL));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_list_guild_soundboard_sounds_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_list_guild_soundboard_sounds_json(client, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_soundboard_sound_json(client, SF(1), SF(2), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_soundboard_sound_json(client, SF(0), SF(2), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_soundboard_sound_json(client, SF(1), SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_guild_soundboard_sound_json(client, SF(1), NULL, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_guild_soundboard_sound_json(client, SF(1), "{}", NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_guild_soundboard_sound_json(client, SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_guild_soundboard_sound_json(client, SF(1), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_create_guild_soundboard_sound_json(client, SF(1), "not-json", &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_guild_soundboard_sound_json(
                     client, SF(1), SF(2), NULL, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_guild_soundboard_sound_json(
                     client, SF(1), SF(2), "{}", NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_soundboard_sound_json(
                     client, SF(0), SF(2), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_soundboard_sound_json(
                     client, SF(1), SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_soundboard_sound_json(
                     client, SF(1), SF(2), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_modify_guild_soundboard_sound_json(
                     client, SF(1), SF(2), "not-json", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_guild_soundboard_sound(client, SF(0), SF(2)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_guild_soundboard_sound(client, SF(1), SF(0)));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_list_voice_regions_json(client, NULL));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_current_user_voice_state_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_current_user_voice_state_json(client, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_user_voice_state_json(client, SF(1), SF(2), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_user_voice_state_json(client, SF(0), SF(2), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_user_voice_state_json(client, SF(1), SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_current_user_voice_state_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_current_user_voice_state_json(client, SF(0), "{}"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_current_user_voice_state_json(client, SF(1), ""));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_modify_current_user_voice_state_json(client, SF(1), "not-json"));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_user_voice_state_json(client, SF(1), SF(2), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_user_voice_state_json(client, SF(0), SF(2), "{}"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_user_voice_state_json(client, SF(1), SF(0), "{}"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_user_voice_state_json(client, SF(1), SF(2), ""));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_modify_user_voice_state_json(client, SF(1), SF(2), "not-json"));

    dc_string_free(&output);
}

static void test_scheduled_event_route_guards(dc_client_t* client) {
    dc_string_t output;
    CHECK_STATUS(DC_OK, dc_string_init(&output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_list_guild_scheduled_events_json(client, SF(1), 0, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_list_guild_scheduled_events_json(client, SF(0), 0, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_guild_scheduled_event_json(client, SF(1), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_guild_scheduled_event_json(client, SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_guild_scheduled_event_json(client, SF(1), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_create_guild_scheduled_event_json(client, SF(1), "not-json", &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_scheduled_event_json(client, SF(1), SF(2), 0, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_scheduled_event_json(client, SF(0), SF(2), 0, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_scheduled_event_json(client, SF(1), SF(0), 0, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_guild_scheduled_event_json(
                     client, SF(1), SF(2), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_scheduled_event_json(
                     client, SF(0), SF(2), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_scheduled_event_json(
                     client, SF(1), SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_scheduled_event_json(
                     client, SF(1), SF(2), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_modify_guild_scheduled_event_json(
                     client, SF(1), SF(2), "not-json", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_guild_scheduled_event(client, SF(0), SF(2)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_guild_scheduled_event(client, SF(1), SF(0)));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_scheduled_event_users_json(
                     client, SF(1), SF(2), 1u, 0, SF(0), SF(0), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_scheduled_event_users_json(
                     client, SF(1), SF(2), 101u, 0, SF(0), SF(0), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_scheduled_event_users_json(
                     client, SF(1), SF(2), 1u, 0, SF(3), SF(4), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_scheduled_event_users_json(
                     client, SF(0), SF(2), 1u, 0, SF(0), SF(0), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_scheduled_event_users_json(
                     client, SF(1), SF(0), 1u, 0, SF(0), SF(0), &output));

    dc_string_free(&output);
}

static void test_emoji_and_sticker_route_guards(dc_client_t* client) {
    static const unsigned char file_byte = 0x7bu;
    dc_string_t output;
    CHECK_STATUS(DC_OK, dc_string_init(&output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_list_guild_emojis_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_list_guild_emojis_json(client, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_emoji_json(client, SF(1), SF(2), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_emoji_json(client, SF(0), SF(2), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_emoji_json(client, SF(1), SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_guild_emoji_json(client, SF(1), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_guild_emoji_json(client, SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_guild_emoji_json(client, SF(1), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_create_guild_emoji_json(client, SF(1), "not-json", &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_guild_emoji_json(client, SF(1), SF(2), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_emoji_json(client, SF(0), SF(2), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_emoji_json(client, SF(1), SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_emoji_json(client, SF(1), SF(2), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_modify_guild_emoji_json(client, SF(1), SF(2), "not-json", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_guild_emoji(client, SF(0), SF(2)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_guild_emoji(client, SF(1), SF(0)));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_sticker_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_sticker_json(client, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_list_sticker_packs_json(client, NULL));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_sticker_pack_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_sticker_pack_json(client, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_list_guild_stickers_json(client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_list_guild_stickers_json(client, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_guild_sticker_json(client, SF(1), SF(2), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_sticker_json(client, SF(0), SF(2), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_get_guild_sticker_json(client, SF(1), SF(0), &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_guild_sticker_multipart(
                     client, SF(1), NULL, NULL, "tag", &file_byte, (size_t)1u,
                     "x.png", NULL, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_guild_sticker_multipart(
                     client, SF(1), "name", NULL, NULL, &file_byte, (size_t)1u,
                     "x.png", NULL, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_guild_sticker_multipart(
                     client, SF(1), "name", NULL, "tag", NULL, (size_t)1u,
                     "x.png", NULL, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_guild_sticker_multipart(
                     client, SF(1), "name", NULL, "tag", &file_byte, (size_t)1u,
                     NULL, NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_guild_sticker_multipart(
                     client, SF(1), "", NULL, "tag", &file_byte, (size_t)1u,
                     "x.png", NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_guild_sticker_multipart(
                     client, SF(1), "name", NULL, "", &file_byte, (size_t)1u,
                     "x.png", NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_guild_sticker_multipart(
                     client, SF(1), "name", NULL, "tag", &file_byte, (size_t)0u,
                     "x.png", NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_guild_sticker_multipart(
                     client, SF(1), "name", NULL, "tag", &file_byte, (size_t)1u,
                     "", NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_guild_sticker_multipart(
                     client, SF(0), "name", NULL, "tag", &file_byte, (size_t)1u,
                     "x.png", NULL, &output));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_modify_guild_sticker_json(
                     client, SF(1), SF(2), NULL, &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_sticker_json(
                     client, SF(0), SF(2), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_sticker_json(
                     client, SF(1), SF(0), "{}", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_modify_guild_sticker_json(
                     client, SF(1), SF(2), "", &output));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_modify_guild_sticker_json(
                     client, SF(1), SF(2), "not-json", &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_guild_sticker(client, SF(0), SF(2)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_delete_guild_sticker(client, SF(1), SF(0)));

    dc_string_free(&output);
}

static void test_typed_payload_route_guards(dc_client_t* client) {
    static const unsigned char file_byte = 0x42u;
    dc_message_payload_t empty_payload;
    dc_message_payload_t valid_payload;
    dc_message_t message = {0};
    dc_snowflake_t message_id = SF(99);

    CHECK_STATUS(DC_OK, dc_message_payload_init(&empty_payload));
    CHECK_STATUS(DC_OK, dc_message_payload_init(&valid_payload));
    CHECK_STATUS(DC_OK,
                 dc_message_payload_set_content(&valid_payload, "offline payload"));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_message_payload(client, SF(1), NULL, &message_id));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_message_payload(NULL, SF(1), &valid_payload, &message_id));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_message_payload(client, SF(1), &empty_payload, &message_id));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_message_payload(client, SF(0), &valid_payload, &message_id));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_edit_message_payload(client, SF(1), SF(2), NULL, &message));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_edit_message_payload(NULL, SF(1), SF(2), &valid_payload, &message));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_edit_message_payload(client, SF(1), SF(2), &empty_payload, &message));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_edit_message_payload(client, SF(0), SF(2), &valid_payload, &message));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_edit_message_payload(client, SF(1), SF(0), &valid_payload, &message));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_edit_message_multipart(
                     client, SF(1), SF(2), NULL, &file_byte, (size_t)1u,
                     "x.txt", NULL, &message));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_edit_message_multipart(
                     client, SF(1), SF(2), "{}", NULL, (size_t)1u,
                     "x.txt", NULL, &message));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_edit_message_multipart(
                     client, SF(1), SF(2), "{}", &file_byte, (size_t)1u,
                     NULL, NULL, &message));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_edit_message_multipart(
                     client, SF(1), SF(2), "", &file_byte, (size_t)1u,
                     "x.txt", NULL, &message));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_edit_message_multipart(
                     client, SF(0), SF(2), "{}", &file_byte, (size_t)1u,
                     "x.txt", NULL, &message));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_edit_message_multipart(
                     client, SF(1), SF(0), "{}", &file_byte, (size_t)1u,
                     "x.txt", NULL, &message));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_edit_message_multipart(
                     client, SF(1), SF(2), "{}", &file_byte, (size_t)0u,
                     "x.txt", NULL, &message));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_message_payload_multipart(
                     client, SF(1), NULL, &file_byte, (size_t)1u, "x.txt", NULL,
                     &message_id));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_message_payload_multipart(
                     client, SF(1), &empty_payload, &file_byte, (size_t)1u,
                     "x.txt", NULL, &message_id));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_message_payload_multipart(
                     client, SF(1), &valid_payload, NULL, (size_t)1u,
                     "x.txt", NULL, &message_id));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_message_payload_multipart(
                     client, SF(0), &valid_payload, &file_byte, (size_t)1u,
                     "x.txt", NULL, &message_id));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_edit_message_payload_multipart(
                     client, SF(1), SF(2), NULL, &file_byte, (size_t)1u,
                     "x.txt", NULL, &message));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_edit_message_payload_multipart(
                     client, SF(1), SF(2), &empty_payload, &file_byte, (size_t)1u,
                     "x.txt", NULL, &message));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_edit_message_payload_multipart(
                     client, SF(1), SF(2), &valid_payload, NULL, (size_t)1u,
                     "x.txt", NULL, &message));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_edit_message_payload_multipart(
                     client, SF(0), SF(2), &valid_payload, &file_byte, (size_t)1u,
                     "x.txt", NULL, &message));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_edit_message_payload_multipart(
                     client, SF(1), SF(0), &valid_payload, &file_byte, (size_t)1u,
                     "x.txt", NULL, &message));

    /* Each interaction payload wrapper receives several independent guards. */
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_interaction_respond_message_payload(
                     client, SF(1), "token", NULL));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_interaction_respond_message_payload(
                     NULL, SF(1), "token", &valid_payload));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_respond_message_payload(
                     client, SF(1), "token", &empty_payload));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_respond_message_payload(
                     client, SF(0), "token", &valid_payload));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_respond_message_payload(
                     client, SF(1), "", &valid_payload));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_interaction_update_message_payload(
                     client, SF(1), "token", NULL));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_interaction_update_message_payload(
                     NULL, SF(1), "token", &valid_payload));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_update_message_payload(
                     client, SF(1), "token", &empty_payload));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_update_message_payload(
                     client, SF(0), "token", &valid_payload));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_update_message_payload(
                     client, SF(1), "", &valid_payload));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_interaction_edit_original_response_payload(
                     client, SF(1), "token", NULL));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_interaction_edit_original_response_payload(
                     NULL, SF(1), "token", &valid_payload));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_edit_original_response_payload(
                     client, SF(1), "token", &empty_payload));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_edit_original_response_payload(
                     client, SF(0), "token", &valid_payload));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_edit_original_response_payload(
                     client, SF(1), NULL, &valid_payload));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_edit_original_response_payload(
                     client, SF(1), "", &valid_payload));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_interaction_create_followup_message_payload(
                     client, SF(1), "token", NULL, &message_id));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_interaction_create_followup_message_payload(
                     NULL, SF(1), "token", &valid_payload, &message_id));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_create_followup_message_payload(
                     client, SF(1), "token", &empty_payload, &message_id));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_create_followup_message_payload(
                     client, SF(0), "token", &valid_payload, &message_id));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_create_followup_message_payload(
                     client, SF(1), NULL, &valid_payload, &message_id));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_create_followup_message_payload(
                     client, SF(1), "", &valid_payload, &message_id));

    dc_message_payload_free(&valid_payload);
    dc_message_payload_free(&empty_payload);
}

static void test_interaction_route_guards(dc_client_t* client) {
    static const unsigned char file_byte = 0x24u;
    dc_string_t output;
    dc_snowflake_t message_id = SF(99);
    CHECK_STATUS(DC_OK, dc_string_init(&output));

    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_callback_json(
                     client, SF(0), "token", DC_INTERACTION_CALLBACK_PONG, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_callback_json(
                     client, SF(1), NULL, DC_INTERACTION_CALLBACK_PONG, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_callback_json(
                     client, SF(1), "", DC_INTERACTION_CALLBACK_PONG, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_callback_json(
                     client, SF(1), "token", (dc_interaction_callback_type_t)0, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_callback_json(
                     client, SF(1), "token", DC_INTERACTION_CALLBACK_PONG, ""));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_interaction_callback_json(
                     client, SF(1), "token", DC_INTERACTION_CALLBACK_PONG, "not-json"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_callback_json(
                     client, SF(1), "token", DC_INTERACTION_CALLBACK_PONG, "[]"));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_interaction_respond_message_json(
                     client, SF(1), "token", NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_respond_message_json(
                     client, SF(1), "token", ""));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_respond_message_json(
                     client, SF(0), "token", "{}"));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_interaction_respond_message_json(
                     client, SF(1), "token", "not-json"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_respond_message_json(
                     client, SF(1), "token", "[]"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_defer_message(client, SF(0), "token", 0));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_defer_message(client, SF(1), "", 1));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_defer_update(client, SF(0), "token"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_defer_update(client, SF(1), ""));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_interaction_update_message_json(
                     client, SF(1), "token", NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_update_message_json(
                     client, SF(1), "token", ""));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_update_message_json(
                     client, SF(0), "token", "{}"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_update_message_json(
                     client, SF(1), "token", "[]"));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_interaction_show_modal_json(client, SF(1), "token", NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_show_modal_json(client, SF(1), "token", ""));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_show_modal_json(client, SF(0), "token", "{}"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_show_modal_json(client, SF(1), "token", "[]"));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_interaction_respond_message(client, SF(1), "token", NULL, 0));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_respond_message(client, SF(0), "token", "x", 0));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_interaction_get_original_response_json(
                     client, SF(1), NULL, SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_interaction_get_original_response_json(
                     client, SF(1), "token", SF(0), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_get_original_response_json(
                     client, SF(0), "token", SF(0), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_get_original_response_json(
                     client, SF(1), "", SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_interaction_edit_original_response_json(
                     client, SF(1), "token", NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_edit_original_response_json(
                     client, SF(0), "token", "{}"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_edit_original_response_json(
                     client, SF(1), NULL, "{}"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_edit_original_response_json(
                     client, SF(1), "token", ""));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_interaction_edit_original_response_json(
                     client, SF(1), "token", "not-json"));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_interaction_edit_original_response_multipart(
                     client, SF(1), "token", NULL, &file_byte, (size_t)1u,
                     "x.txt", NULL));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_interaction_edit_original_response_multipart(
                     client, SF(1), "token", "{}", NULL, (size_t)1u,
                     "x.txt", NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_edit_original_response_multipart(
                     client, SF(0), "token", "{}", &file_byte, (size_t)1u,
                     "x.txt", NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_edit_original_response_multipart(
                     client, SF(1), "", "{}", &file_byte, (size_t)1u,
                     "x.txt", NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_edit_original_response_multipart(
                     client, SF(1), "token", "", &file_byte, (size_t)1u,
                     "x.txt", NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_edit_original_response_multipart(
                     client, SF(1), "token", "{}", &file_byte, (size_t)0u,
                     "x.txt", NULL));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_interaction_edit_original_response(
                     client, SF(1), "token", NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_edit_original_response(
                     client, SF(0), "token", "x"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_delete_original_response(
                     client, SF(0), "token"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_delete_original_response(
                     client, SF(1), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_delete_original_response(
                     client, SF(1), ""));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_interaction_create_followup_message_json(
                     client, SF(1), "token", NULL, &message_id));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_create_followup_message_json(
                     client, SF(0), "token", "{}", &message_id));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_create_followup_message_json(
                     client, SF(1), NULL, "{}", &message_id));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_create_followup_message_json(
                     client, SF(1), "token", "", &message_id));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_interaction_create_followup_message_json(
                     client, SF(1), "token", "not-json", &message_id));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_interaction_create_followup_message_multipart(
                     client, SF(1), "token", NULL, &file_byte, (size_t)1u,
                     "x.txt", NULL, &message_id));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_interaction_create_followup_message_multipart(
                     client, SF(1), "token", "{}", NULL, (size_t)1u,
                     "x.txt", NULL, &message_id));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_create_followup_message_multipart(
                     client, SF(0), "token", "{}", &file_byte, (size_t)1u,
                     "x.txt", NULL, &message_id));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_create_followup_message_multipart(
                     client, SF(1), "", "{}", &file_byte, (size_t)1u,
                     "x.txt", NULL, &message_id));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_create_followup_message_multipart(
                     client, SF(1), "token", "", &file_byte, (size_t)1u,
                     "x.txt", NULL, &message_id));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_create_followup_message_multipart(
                     client, SF(1), "token", "{}", &file_byte, (size_t)0u,
                     "x.txt", NULL, &message_id));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_interaction_create_followup_message(
                     client, SF(1), "token", NULL, 0, &message_id));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_create_followup_message(
                     client, SF(0), "token", "x", 0, &message_id));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_interaction_get_followup_message_json(
                     client, SF(1), "token", SF(2), SF(0), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_get_followup_message_json(
                     client, SF(0), "token", SF(2), SF(0), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_get_followup_message_json(
                     client, SF(1), "token", SF(0), SF(0), &output));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_get_followup_message_json(
                     client, SF(1), "", SF(2), SF(0), &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_interaction_edit_followup_message_json(
                     client, SF(1), "token", SF(2), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_edit_followup_message_json(
                     client, SF(0), "token", SF(2), "{}"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_edit_followup_message_json(
                     client, SF(1), "token", SF(0), "{}"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_edit_followup_message_json(
                     client, SF(1), "", SF(2), "{}"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_edit_followup_message_json(
                     client, SF(1), "token", SF(2), ""));
    CHECK_STATUS(DC_ERROR_JSON,
                 dc_client_interaction_edit_followup_message_json(
                     client, SF(1), "token", SF(2), "not-json"));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_interaction_edit_followup_message(
                     client, SF(1), "token", SF(2), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_edit_followup_message(
                     client, SF(0), "token", SF(2), "x"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_delete_followup_message(
                     client, SF(0), "token", SF(2)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_delete_followup_message(
                     client, SF(1), "token", SF(0)));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_interaction_delete_followup_message(
                     client, SF(1), "", SF(2)));

    dc_string_free(&output);
}

static void test_simple_command_and_gateway_guards(dc_client_t* client) {
    const dc_snowflake_t valid_user_ids[] = {SF(11), SF(12)};
    const dc_snowflake_t invalid_user_ids[] = {SF(11), SF(0)};
    const char nonce_too_long[] = "123456789012345678901234567890123";

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_command_simple(
                     NULL, SF(1), SF(0), "name", "description", "option",
                     "option description", 0));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_command_simple(
                     client, SF(0), SF(0), "name", "description", "option",
                     "option description", 0));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_command_simple(
                     client, SF(1), SF(0), NULL, "description", "option",
                     "option description", 0));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_command_simple(
                     client, SF(1), SF(0), "name", NULL, "option",
                     "option description", 0));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_command_simple(
                     client, SF(1), SF(0), "name", "description", NULL,
                     "option description", 0));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_command_simple(
                     client, SF(1), SF(0), "name", "description", "option",
                     NULL, 0));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_command_simple(
                     client, SF(1), SF(0), "", "description", "option",
                     "option description", 0));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_command_simple(
                     client, SF(1), SF(0), "name", "", "option",
                     "option description", 0));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_user_command_simple(client, SF(1), SF(0), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_user_command_simple(client, SF(0), SF(0), "name"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_user_command_simple(client, SF(1), SF(0), ""));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_create_message_command_simple(client, SF(1), SF(0), NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_message_command_simple(client, SF(0), SF(0), "name"));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_create_message_command_simple(client, SF(1), SF(0), ""));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_update_presence(NULL, "online", NULL, 0));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_update_presence(client, NULL, NULL, 0));
    CHECK_STATUS(DC_ERROR_INVALID_STATE,
                 dc_client_update_presence(client, "online", NULL, 0));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_request_guild_members(
                     NULL, SF(1), "x", 1u, 0, NULL, (size_t)0u, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_request_guild_members(
                     client, SF(0), "x", 1u, 0, NULL, (size_t)0u, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_request_guild_members(
                     client, SF(1), NULL, 1u, 0, NULL, (size_t)0u, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_request_guild_members(
                     client, SF(1), "x", 1u, 0, valid_user_ids, (size_t)2u, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_request_guild_members(
                     client, SF(1), NULL, 1u, 0, valid_user_ids, (size_t)101u, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_request_guild_members(
                     client, SF(1), "x", 101u, 0, NULL, (size_t)0u, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_request_guild_members(
                     client, SF(1), "x", 1u, 0, NULL, (size_t)0u, nonce_too_long));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_request_guild_members(
                     client, SF(1), "", 0u, 0, NULL, (size_t)0u, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_request_guild_members(
                     client, SF(1), "x", 1u, 1, NULL, (size_t)0u, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_request_guild_members(
                     client, SF(1), NULL, 1u, 0, invalid_user_ids, (size_t)2u, NULL));
    CHECK_STATUS(DC_ERROR_INVALID_STATE,
                 dc_client_request_guild_members(
                     client, SF(1), "x", 1u, 0, NULL, (size_t)0u, "nonce"));

    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_request_soundboard_sounds(NULL, valid_user_ids, (size_t)2u));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_request_soundboard_sounds(client, NULL, (size_t)1u));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_request_soundboard_sounds(client, valid_user_ids, (size_t)0u));
    CHECK_STATUS(DC_ERROR_INVALID_STATE,
                 dc_client_request_soundboard_sounds(client, valid_user_ids, (size_t)2u));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_update_voice_state(NULL, SF(1), SF(0), 0, 0));
    CHECK_STATUS(DC_ERROR_INVALID_PARAM,
                 dc_client_update_voice_state(client, SF(0), SF(0), 0, 0));
    CHECK_STATUS(DC_ERROR_INVALID_STATE,
                 dc_client_update_voice_state(client, SF(1), SF(0), 0, 0));
}

static void test_additional_null_client_guards(void) {
    dc_string_t output;
    dc_gateway_info_t info;
    dc_user_t user = {0};
    dc_channel_t channel = {0};
    CHECK_STATUS(DC_OK, dc_string_init(&output));
    CHECK_STATUS(DC_OK, dc_gateway_info_init(&info));

    CHECK_STATUS(DC_ERROR_NULL_POINTER, dc_client_get_gateway_info(NULL, &info));
    CHECK_STATUS(DC_ERROR_NULL_POINTER, dc_client_get_current_user(NULL, &user));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_current_user_connections_json(NULL, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_get_current_application_json(NULL, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_delete_channel(NULL, SF(1), &channel));
    CHECK_STATUS(DC_ERROR_NULL_POINTER, dc_client_leave_guild(NULL, SF(1)));
    CHECK_STATUS(DC_ERROR_NULL_POINTER, dc_client_join_thread(NULL, SF(1)));
    CHECK_STATUS(DC_ERROR_NULL_POINTER, dc_client_leave_thread(NULL, SF(1)));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_delete_stage_instance(NULL, SF(1)));
    CHECK_STATUS(DC_ERROR_NULL_POINTER, dc_client_delete_webhook(NULL, SF(1)));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_list_default_soundboard_sounds_json(NULL, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_list_sticker_packs_json(NULL, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_list_voice_regions_json(NULL, &output));
    CHECK_STATUS(DC_ERROR_NULL_POINTER,
                 dc_client_trigger_typing_indicator(NULL, SF(1)));

    dc_gateway_info_free(&info);
    dc_string_free(&output);
}

int main(void) {
    test_gateway_info_and_config();
    test_client_lifecycle();
    test_additional_null_client_guards();

    dc_client_t* client = make_offline_client();
    if (client) {
        test_user_route_guards(client);
        test_message_and_channel_route_guards(client);
        test_guild_core_route_guards(client);
        test_webhook_route_guards(client);
        test_application_command_route_guards(client);
        test_message_expansion_route_guards(client);
        test_invite_and_thread_route_guards(client);
        test_guild_expansion_route_guards(client);
        test_stage_poll_sound_and_voice_guards(client);
        test_scheduled_event_route_guards(client);
        test_emoji_and_sticker_route_guards(client);
        test_typed_payload_route_guards(client);
        test_interaction_route_guards(client);
        test_simple_command_and_gateway_guards(client);
        dc_client_free(client);
    }

    if (checks_failed != 0u) {
        (void)fprintf(stderr,
                      "client route extended tests: %u/%u checks failed\n",
                      checks_failed,
                      checks_run);
        return 1;
    }

    (void)printf("client route extended tests: %u checks passed\n", checks_run);
    return 0;
}
