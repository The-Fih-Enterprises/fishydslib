/**
 * @file test_commands_extended.c
 * @brief Comprehensive command-router lifecycle and dispatch tests.
 */

#include "test_utils.h"

#include <stdint.h>

#include "client/dc_commands.h"

typedef struct {
    int calls;
    dc_status_t result;
    dc_client_t* client;
    dc_snowflake_t message_id;
    char args[128];
} command_probe_t;

static dc_status_t probe_handler(dc_client_t* client,
                                 const dc_message_t* message,
                                 const char* args,
                                 void* user_data) {
    command_probe_t* probe = (command_probe_t*)user_data;
    if (!probe || !message || !args) return DC_ERROR_NULL_POINTER;
    probe->calls++;
    probe->client = client;
    probe->message_id = message->id;
    (void)snprintf(probe->args, sizeof(probe->args), "%s", args);
    return probe->result;
}

static void test_router_lifecycle_and_configuration(void) {
    dc_command_router_t router;
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_command_router_init(NULL, "!"),
                   "router init rejects NULL output");
    TEST_ASSERT_EQ(DC_OK, dc_command_router_init(&router, NULL),
                   "router init accepts NULL prefix");
    TEST_ASSERT_STR_EQ("!", dc_string_cstr(&router.prefix),
                       "NULL prefix selects exclamation default");
    TEST_ASSERT_EQ(1, router.ignore_bots, "router ignores bots by default");
    TEST_ASSERT_EQ(1, router.case_insensitive,
                   "router matches case-insensitively by default");

    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_command_router_set_prefix(NULL, "$"),
                   "set prefix rejects NULL router");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_command_router_set_prefix(&router, NULL),
                   "set prefix rejects NULL value");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_command_router_set_prefix(&router, ""),
                   "set prefix rejects empty value");
    TEST_ASSERT_EQ(DC_OK, dc_command_router_set_prefix(&router, "::"),
                   "set prefix accepts a multi-byte prefix");
    TEST_ASSERT_STR_EQ("::", dc_string_cstr(&router.prefix),
                       "set prefix replaces prior value");

    dc_command_router_set_ignore_bots(NULL, 1);
    dc_command_router_set_ignore_bots(&router, 0);
    TEST_ASSERT_EQ(0, router.ignore_bots, "ignore-bots toggle normalizes false");
    dc_command_router_set_ignore_bots(&router, -5);
    TEST_ASSERT_EQ(1, router.ignore_bots, "ignore-bots toggle normalizes true");
    dc_command_router_set_case_insensitive(NULL, 0);
    dc_command_router_set_case_insensitive(&router, 0);
    TEST_ASSERT_EQ(0, router.case_insensitive,
                   "case-insensitive toggle normalizes false");
    dc_command_router_set_case_insensitive(&router, 42);
    TEST_ASSERT_EQ(1, router.case_insensitive,
                   "case-insensitive toggle normalizes true");

    dc_command_router_free(&router);
    TEST_ASSERT_EQ(0u, dc_vec_length(&router.commands),
                   "router free resets command storage");
    TEST_ASSERT_NULL(router.prefix.data, "router free resets prefix storage");
    dc_command_router_free(&router);
    dc_command_router_free(NULL);
}

static void test_router_registration(void) {
    dc_command_router_t router;
    command_probe_t probe = {0};
    const dc_command_t ping = {"ping", "Ping", probe_handler};
    const dc_command_t upper = {"PING", "Duplicate", probe_handler};
    const dc_command_t no_handler = {"missing", NULL, NULL};
    const dc_command_t bad_space = {"bad name", NULL, probe_handler};
    const dc_command_t bad_control = {"bad\nname", NULL, probe_handler};
    const dc_command_t many[] = {
        {"one", NULL, probe_handler},
        {"two", NULL, probe_handler}
    };
    TEST_ASSERT_EQ(DC_OK, dc_command_router_init(&router, "!"),
                   "initialize router for registration");
    router.user_data = &probe;
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_command_router_add(NULL, &ping),
                   "add rejects NULL router");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_command_router_add(&router, NULL),
                   "add rejects NULL command");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_command_router_add(&router, &no_handler),
                   "add rejects NULL handler");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_command_router_add(&router, &bad_space),
                   "add rejects whitespace in command name");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_command_router_add(&router, &bad_control),
                   "add rejects control bytes in command name");
    TEST_ASSERT_EQ(DC_OK, dc_command_router_add(&router, &ping),
                   "add registers valid command");
    TEST_ASSERT_EQ(1u, dc_vec_length(&router.commands),
                   "valid command increases registration count");
    TEST_ASSERT_EQ(DC_ERROR_CONFLICT, dc_command_router_add(&router, &upper),
                   "default registration rejects case-folded duplicate");
    TEST_ASSERT_EQ(1u, dc_vec_length(&router.commands),
                   "duplicate does not mutate registrations");

    dc_command_router_set_case_insensitive(&router, 0);
    TEST_ASSERT_EQ(DC_OK, dc_command_router_add(&router, &upper),
                   "case-sensitive router permits differently cased command");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_command_router_add_many(NULL, many, (size_t)2u),
                   "add-many rejects NULL router");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_command_router_add_many(&router, NULL, (size_t)2u),
                   "add-many rejects NULL array");
    TEST_ASSERT_EQ(DC_OK,
                   dc_command_router_add_many(&router, many, (size_t)0u),
                   "add-many accepts empty range with non-NULL array");
    TEST_ASSERT_EQ(DC_OK,
                   dc_command_router_add_many(&router, many, (size_t)2u),
                   "add-many registers an ordered valid range");
    TEST_ASSERT_EQ(4u, dc_vec_length(&router.commands),
                   "add-many appends every command");
    dc_command_router_free(&router);
}

static void test_router_message_dispatch(void) {
    dc_command_router_t router;
    dc_message_t message;
    command_probe_t probe = {0};
    const dc_command_t command = {"echo", NULL, probe_handler};
    dc_client_t* fake_client = (dc_client_t*)(uintptr_t)0x1234u;
    TEST_ASSERT_EQ(DC_OK, dc_command_router_init(&router, "!"),
                   "initialize dispatch router");
    TEST_ASSERT_EQ(DC_OK, dc_message_init(&message),
                   "initialize dispatch message");
    router.user_data = &probe;
    TEST_ASSERT_EQ(DC_OK, dc_command_router_add(&router, &command),
                   "register dispatch command");
    message.id = (dc_snowflake_t)99u;

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_command_router_handle_message(NULL, fake_client, &message),
                   "dispatch rejects NULL router");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_command_router_handle_message(&router, fake_client, NULL),
                   "dispatch rejects NULL message");
    TEST_ASSERT_EQ(DC_OK, dc_command_router_handle_message(&router, NULL, &message),
                   "empty content is an acknowledged no-op");
    TEST_ASSERT_EQ(0, probe.calls, "empty content does not invoke handler");

    TEST_ASSERT_EQ(DC_OK, dc_string_set_cstr(&message.content, "  !EcHo\talpha beta  "),
                   "set whitespace-heavy command content");
    TEST_ASSERT_EQ(DC_OK,
                   dc_command_router_handle_message(&router, fake_client, &message),
                   "dispatch matches after leading whitespace");
    TEST_ASSERT_EQ(1, probe.calls, "matching command invokes handler once");
    TEST_ASSERT(probe.client == fake_client, "dispatch forwards client pointer");
    TEST_ASSERT_EQ((dc_snowflake_t)99u, probe.message_id,
                   "dispatch forwards source message");
    TEST_ASSERT_STR_EQ("alpha beta  ", probe.args,
                       "dispatch trims argument-leading whitespace only");

    TEST_ASSERT_EQ(DC_OK, dc_string_set_cstr(&message.content, "!unknown"),
                   "set unknown command content");
    TEST_ASSERT_EQ(DC_OK,
                   dc_command_router_handle_message(&router, fake_client, &message),
                   "unknown command is an acknowledged no-op");
    TEST_ASSERT_EQ(1, probe.calls, "unknown command does not invoke handler");

    message.author.bot = 1;
    TEST_ASSERT_EQ(DC_OK, dc_string_set_cstr(&message.content, "!echo ignored"),
                   "set bot-authored command");
    TEST_ASSERT_EQ(DC_OK,
                   dc_command_router_handle_message(&router, fake_client, &message),
                   "ignored bot message returns success");
    TEST_ASSERT_EQ(1, probe.calls, "ignored bot message does not invoke handler");
    dc_command_router_set_ignore_bots(&router, 0);
    TEST_ASSERT_EQ(DC_OK,
                   dc_command_router_handle_message(&router, fake_client, &message),
                   "bot dispatch can be explicitly enabled");
    TEST_ASSERT_EQ(2, probe.calls, "enabled bot dispatch invokes handler");

    message.author.bot = 0;
    probe.result = DC_ERROR_TRY_AGAIN;
    TEST_ASSERT_EQ(DC_OK, dc_string_set_cstr(&message.content, "!echo failure"),
                   "set command for handler error propagation");
    TEST_ASSERT_EQ(DC_ERROR_TRY_AGAIN,
                   dc_command_router_handle_message(&router, fake_client, &message),
                   "dispatch propagates handler status unchanged");
    dc_message_free(&message);
    dc_command_router_free(&router);
}

static void test_router_event_dispatch(void) {
    dc_command_router_t router;
    command_probe_t probe = {0};
    const dc_command_t command = {"echo", NULL, probe_handler};
    const char* minimal_event =
        "{\"id\":\"123\",\"channel_id\":\"456\","
        "\"content\":\"!echo event args\","
        "\"author\":{\"username\":\"tester\",\"bot\":false}}";
    TEST_ASSERT_EQ(DC_OK, dc_command_router_init(&router, "!"),
                   "initialize event router");
    router.user_data = &probe;
    TEST_ASSERT_EQ(DC_OK, dc_command_router_add(&router, &command),
                   "register event command");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_command_router_handle_event(NULL, NULL, "MESSAGE_CREATE", "{}"),
                   "event dispatch rejects NULL router");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_command_router_handle_event(&router, NULL, NULL, "{}"),
                   "event dispatch rejects NULL name");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_command_router_handle_event(&router, NULL, "MESSAGE_CREATE", NULL),
                   "event dispatch rejects NULL JSON");
    TEST_ASSERT_EQ(DC_OK,
                   dc_command_router_handle_event(&router, NULL, "READY", "not json"),
                   "unrelated event bypasses JSON parsing");
    TEST_ASSERT_EQ(0, probe.calls, "unrelated event does not invoke handler");
    TEST_ASSERT_NEQ(DC_OK,
                    dc_command_router_handle_event(
                        &router, NULL, "MESSAGE_CREATE", "not json"),
                    "message event rejects malformed JSON");
    TEST_ASSERT_EQ(DC_OK,
                   dc_command_router_handle_event(
                       &router, NULL, "MESSAGE_CREATE", minimal_event),
                   "message event accepts minimal fallback shape");
    TEST_ASSERT_EQ(1, probe.calls, "message event invokes matching command");
    TEST_ASSERT_EQ((dc_snowflake_t)123u, probe.message_id,
                   "event fallback parser preserves message id");
    TEST_ASSERT_STR_EQ("event args", probe.args,
                       "event fallback parser forwards command arguments");
    dc_command_router_free(&router);
}

int main(void) {
    test_init();
    TEST_SUITE_BEGIN("Extended Command Router Tests");
    test_router_lifecycle_and_configuration();
    test_router_registration();
    test_router_message_dispatch();
    test_router_event_dispatch();
    test_cleanup();
    TEST_SUITE_END("Extended Command Router Tests");
}
