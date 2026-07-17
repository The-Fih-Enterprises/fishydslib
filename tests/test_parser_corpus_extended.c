/*
 * Deterministic parser corpus and mutation tests.
 *
 * This file is intentionally standalone: it uses no test framework, performs
 * no I/O other than diagnostics, and needs no network access.  Every parser
 * result is checked against the public dc_status_t domain.  Model value
 * parsers receive initialized storage which is freed after both success and
 * failure; public string/Gateway parsers receive zeroed commit-on-success
 * storage which is likewise freed unconditionally.
 */

#include "core/dc_status.h"
#include "core/dc_string.h"
#include "core/dc_vec.h"
#include "gw/dc_events.h"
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

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef dc_status_t (*corpus_parser_fn)(const char* data, size_t length,
                                        int check_fields);

typedef struct {
    const char* name;
    const char* json;
    corpus_parser_fn parser;
} corpus_seed_t;

static size_t g_assertions;
static size_t g_failures;
static size_t g_parser_cases;
static size_t g_mutation_cases;
static size_t g_known_gap_acceptances;
static size_t g_new_gap_acceptances;

static void check_impl(int condition, const char* expression, const char* file,
                       int line) {
    g_assertions++;
    if (!condition) {
        g_failures++;
        fprintf(stderr, "FAIL %s:%d: %s\n", file, line, expression);
    }
}

#define CHECK(expression) \
    check_impl((expression) ? 1 : 0, #expression, __FILE__, __LINE__)

static int status_is_declared(dc_status_t status) {
    const int value = (int)status;
    return value >= (int)DC_OK && value <= (int)DC_ERROR_TRY_AGAIN;
}

static void record_case_status(const corpus_seed_t* seed, const char* operation,
                               size_t position, unsigned int mutation_byte,
                               dc_status_t status) {
    g_parser_cases++;
    if (!status_is_declared(status)) {
        g_failures++;
        fprintf(stderr,
                "FAIL status-domain seed=%s operation=%s position=%zu "
                "byte=0x%02x status=%d\n",
                seed->name, operation, position, mutation_byte, (int)status);
    }
}

static const char seed_json[] =
    "{\"op\":0,\"d\":{\"id\":\"101\",\"event\":\"READY\"},\"ok\":true}";

static const char seed_json_relaxed[] =
    "/* captured gateway frame */{\"op\":0,\"d\":{\"id\":\"101\"},}";

static const char seed_user[] =
    "{\"id\":\"101\",\"username\":\"CorpusBot\",\"discriminator\":\"0\","
    "\"global_name\":\"Corpus Bot\",\"bot\":true,\"flags\":65536,"
    "\"public_flags\":65536}";

static const char seed_role[] =
    "{\"id\":\"301\",\"name\":\"Bot Role\",\"color\":16711935,"
    "\"hoist\":true,\"position\":2,\"permissions\":\"274877975552\","
    "\"managed\":true,\"mentionable\":false,\"flags\":0}";

static const char seed_guild[] =
    "{\"id\":\"201\",\"name\":\"Corpus Guild\",\"owner_id\":\"101\","
    "\"features\":[\"COMMUNITY\"],\"roles\":[{\"id\":\"301\","
    "\"name\":\"Bot Role\",\"permissions\":\"8\"}],"
    "\"preferred_locale\":\"en-US\"}";

static const char seed_member[] =
    "{\"user\":{\"id\":\"102\",\"username\":\"Member\"},\"nick\":\"M\","
    "\"roles\":[\"301\",\"302\"],"
    "\"joined_at\":\"2026-01-02T03:04:05.000Z\",\"deaf\":false,"
    "\"mute\":false,\"pending\":false,\"permissions\":\"8\",\"flags\":0}";

static const char seed_channel[] =
    "{\"id\":\"401\",\"type\":0,\"guild_id\":\"201\","
    "\"name\":\"bot-commands\",\"topic\":\"Commands\",\"position\":2,"
    "\"nsfw\":false,\"permission_overwrites\":[{\"id\":\"301\","
    "\"type\":0,\"allow\":\"8\",\"deny\":\"0\"}]}";

static const char seed_component[] =
    "{\"type\":3,\"id\":2147483647,\"custom_id\":\"corpus-select\","
    "\"placeholder\":\"Pick\",\"min_values\":0,\"max_values\":2,"
    "\"disabled\":false,\"options\":[{\"label\":\"One\",\"value\":\"1\","
    "\"description\":\"First\",\"emoji\":{\"id\":\"5\",\"name\":\"one\","
    "\"animated\":true},\"default\":true}],"
    "\"default_values\":[{\"id\":\"301\",\"type\":\"role\"}],"
    "\"channel_types\":[0,2]}";

static const char seed_attachment[] =
    "{\"id\":\"701\",\"filename\":\"log.txt\",\"description\":\"result\","
    "\"content_type\":\"text/plain\",\"size\":42,"
    "\"url\":\"https://cdn.example/log.txt\","
    "\"proxy_url\":\"https://proxy.example/log.txt\","
    "\"height\":null,\"width\":null,\"ephemeral\":true}";

static const char seed_embed[] =
    "{\"title\":\"Result\",\"type\":\"rich\",\"description\":\"Complete\","
    "\"url\":\"https://example.test/result\","
    "\"timestamp\":\"2026-01-02T03:04:05Z\",\"color\":65280,"
    "\"footer\":{\"text\":\"Corpus\"},"
    "\"image\":{\"url\":\"https://example.test/image.png\","
    "\"height\":64,\"width\":128},"
    "\"fields\":[{\"name\":\"status\",\"value\":\"ok\",\"inline\":true}]}";

static const char seed_thread_member[] =
    "{\"id\":\"601\",\"user_id\":\"102\","
    "\"join_timestamp\":\"2026-01-02T03:04:05Z\",\"flags\":0}";

static const char seed_voice_state[] =
    "{\"guild_id\":\"201\",\"channel_id\":\"402\",\"user_id\":\"102\","
    "\"session_id\":\"voice-session\",\"deaf\":false,\"mute\":false,"
    "\"self_deaf\":false,\"self_mute\":true,\"self_stream\":false,"
    "\"self_video\":false,\"suppress\":false,"
    "\"request_to_speak_timestamp\":null}";

static const char seed_presence[] =
    "{\"user\":{\"id\":\"102\"},\"status\":\"dnd\","
    "\"activities\":[{\"name\":\"Testing\",\"type\":0}],"
    "\"client_status\":{\"desktop\":\"dnd\"}}";

static const char seed_mention[] =
    "{\"id\":\"103\",\"username\":\"Mentioned\",\"member\":{\"nick\":\"Ping\","
    "\"roles\":[\"301\"],\"joined_at\":\"2026-01-02T03:04:05Z\"}}";

static const char seed_message[] =
    "{\"id\":\"501\",\"channel_id\":\"401\",\"guild_id\":\"201\","
    "\"author\":{\"id\":\"101\",\"username\":\"CorpusBot\",\"bot\":true},"
    "\"content\":\"pong\",\"timestamp\":\"2026-01-02T03:04:05.000Z\","
    "\"edited_timestamp\":null,\"tts\":false,\"mention_everyone\":false,"
    "\"pinned\":false,\"type\":0,\"flags\":0,"
    "\"components\":[{\"type\":1,\"components\":[{\"type\":2,\"style\":1,"
    "\"custom_id\":\"ping\",\"label\":\"Ping\"}]}],"
    "\"attachments\":[],\"embeds\":[],\"mentions\":[],\"mention_roles\":[]}";

static const char seed_ready[] =
    "{\"v\":10,\"user\":{\"id\":\"101\",\"username\":\"CorpusBot\","
    "\"bot\":true},\"guilds\":[{\"id\":\"201\",\"unavailable\":true}],"
    "\"session_id\":\"gateway-session\","
    "\"resume_gateway_url\":\"wss://resume.discord.gg\",\"shard\":[0,2],"
    "\"application\":{\"id\":\"901\"}}";

static const char seed_guild_create[] =
    "{\"id\":\"201\",\"name\":\"Corpus Guild\","
    "\"joined_at\":\"2026-01-02T03:04:05Z\",\"large\":false,"
    "\"unavailable\":false,\"member_count\":1,"
    "\"members\":[{\"user\":{\"id\":\"102\",\"username\":\"Member\"},"
    "\"nick\":\"M\",\"roles\":[\"301\"]}],"
    "\"channels\":[{\"id\":\"401\",\"type\":0,\"name\":\"bot-commands\"}],"
    "\"threads\":[{\"id\":\"602\",\"type\":11,\"name\":\"support\"}],"
    "\"voice_states\":[{\"channel_id\":\"402\",\"user_id\":\"102\","
    "\"session_id\":\"voice\",\"self_mute\":false}],"
    "\"presences\":[{\"user\":{\"id\":\"102\"},\"status\":\"online\","
    "\"activities\":[],\"client_status\":{}}]}";

static const char seed_guild_delete[] =
    "{\"id\":\"201\",\"unavailable\":true}";

static const char seed_message_update[] =
    "{\"id\":\"501\",\"channel_id\":\"401\",\"guild_id\":\"201\","
    "\"author\":{\"id\":\"101\",\"username\":\"CorpusBot\"},"
    "\"content\":\"edited\",\"edited_timestamp\":\"2026-01-02T03:05:00Z\","
    "\"pinned\":true,\"flags\":4}";

static const char seed_message_delete[] =
    "{\"id\":\"501\",\"channel_id\":\"401\",\"guild_id\":\"201\"}";

static const char seed_message_delete_bulk[] =
    "{\"ids\":[\"501\",\"502\"],\"channel_id\":\"401\","
    "\"guild_id\":\"201\"}";

static const char seed_interaction[] =
    "{\"id\":\"801\",\"application_id\":\"901\",\"type\":2,"
    "\"guild_id\":\"201\",\"channel_id\":\"401\","
    "\"member\":{\"user\":{\"id\":\"102\",\"username\":\"Member\"},"
    "\"nick\":\"M\",\"roles\":[\"301\"]},"
    "\"data\":{\"id\":\"802\",\"name\":\"ping\",\"type\":1,"
    "\"options\":[{\"name\":\"target\",\"type\":3,\"value\":\"bot\"}],"
    "\"resolved\":{\"users\":{}}},\"token\":\"interaction-token\","
    "\"version\":1,\"app_permissions\":\"8\",\"locale\":\"en-US\","
    "\"guild_locale\":\"en-US\",\"context\":0,\"entitlements\":[],"
    "\"authorizing_integration_owners\":{\"0\":\"201\"}}";

static const char seed_thread_channel[] =
    "{\"id\":\"602\",\"type\":11,\"guild_id\":\"201\","
    "\"parent_id\":\"401\",\"name\":\"support\","
    "\"thread_metadata\":{\"archived\":false,\"auto_archive_duration\":60,"
    "\"archive_timestamp\":\"2026-01-02T03:04:05Z\",\"locked\":false}}";

static const char seed_thread_members_update[] =
    "{\"guild_id\":\"201\",\"id\":\"602\",\"member_count\":1,"
    "\"added_members\":[{\"id\":\"602\",\"user_id\":\"102\","
    "\"join_timestamp\":\"2026-01-02T03:04:05Z\",\"flags\":0}],"
    "\"removed_member_ids\":[\"103\"]}";

static const char seed_thread_list_sync[] =
    "{\"guild_id\":\"201\",\"channel_ids\":[\"401\"],"
    "\"threads\":[{\"id\":\"602\",\"type\":11,\"name\":\"support\"}],"
    "\"members\":[{\"id\":\"602\",\"user_id\":\"102\","
    "\"join_timestamp\":\"2026-01-02T03:04:05Z\",\"flags\":0}]}";

static void validate_user(const dc_user_t* user) {
    CHECK(user->id == (dc_snowflake_t)101);
    CHECK(strcmp(dc_string_cstr(&user->username), "CorpusBot") == 0);
    CHECK(user->bot == 1);
    CHECK(user->public_flags == (uint32_t)65536);
}

static void validate_role(const dc_role_t* role) {
    CHECK(role->id == (dc_snowflake_t)301);
    CHECK(strcmp(dc_string_cstr(&role->name), "Bot Role") == 0);
    CHECK(role->permissions == UINT64_C(274877975552));
}

static void validate_guild(const dc_guild_t* guild) {
    CHECK(guild->id == (dc_snowflake_t)201);
    CHECK(strcmp(dc_string_cstr(&guild->name), "Corpus Guild") == 0);
    CHECK(guild->has_features == 1);
    CHECK(dc_vec_length(&guild->features) == (size_t)1);
    CHECK(guild->has_roles == 1);
    CHECK(dc_vec_length(&guild->roles.items) == (size_t)1);
}

static void validate_member(const dc_guild_member_t* member) {
    CHECK(member->has_user == 1);
    CHECK(member->user.id == (dc_snowflake_t)102);
    CHECK(member->nick.is_null == 0);
    CHECK(strcmp(dc_string_cstr(&member->nick.value), "M") == 0);
    CHECK(dc_vec_length(&member->roles) == (size_t)2);
}

static void validate_channel(const dc_channel_t* channel) {
    CHECK(channel->id == (dc_snowflake_t)401);
    CHECK(channel->type == DC_CHANNEL_TYPE_GUILD_TEXT);
    CHECK(strcmp(dc_string_cstr(&channel->name), "bot-commands") == 0);
    CHECK(dc_vec_length(&channel->permission_overwrites) == (size_t)1);
}

static void validate_message(const dc_message_t* message) {
    CHECK(message->id == (dc_snowflake_t)501);
    CHECK(message->channel_id == (dc_snowflake_t)401);
    CHECK(strcmp(dc_string_cstr(&message->content), "pong") == 0);
    CHECK(message->author.id == (dc_snowflake_t)101);
    CHECK(dc_vec_length(&message->components) == (size_t)1);
}

static void validate_component(const dc_component_t* component) {
    CHECK(component->type == DC_COMPONENT_TYPE_STRING_SELECT);
    CHECK(component->id.is_set == 1);
    CHECK(component->id.value == INT32_MAX);
    CHECK(dc_vec_length(&component->options) == (size_t)1);
    CHECK(dc_vec_length(&component->default_values) == (size_t)1);
}

static void validate_thread_member(const dc_channel_thread_member_t* member) {
    CHECK(member->id.is_set == 1);
    CHECK(member->id.value == (dc_snowflake_t)601);
    CHECK(member->user_id.is_set == 1);
    CHECK(member->user_id.value == (dc_snowflake_t)102);
}

static void validate_voice_state(const dc_voice_state_t* voice_state) {
    CHECK(voice_state->channel_id == (dc_snowflake_t)402);
    CHECK(voice_state->user_id == (dc_snowflake_t)102);
    CHECK(strcmp(dc_string_cstr(&voice_state->session_id), "voice-session") == 0);
    CHECK(voice_state->self_mute == 1);
}

static void validate_presence(const dc_presence_t* presence) {
    CHECK(presence->user_id == (dc_snowflake_t)102);
    CHECK(presence->status == DC_PRESENCE_STATUS_DND);
    CHECK(presence->has_activities == 1);
    CHECK(presence->has_client_status == 1);
}

static void validate_attachment(const dc_attachment_t* attachment) {
    CHECK(attachment->id == (dc_snowflake_t)701);
    CHECK(strcmp(dc_string_cstr(&attachment->filename), "log.txt") == 0);
    CHECK(attachment->size == (size_t)42);
    CHECK(attachment->ephemeral == 1);
}

static void validate_embed(const dc_embed_t* embed) {
    CHECK(embed->title.is_null == 0);
    CHECK(strcmp(dc_string_cstr(&embed->title.value), "Result") == 0);
    CHECK(embed->has_image == 1);
    CHECK(embed->image.height == 64);
    CHECK(dc_vec_length(&embed->fields) == (size_t)1);
}

static void validate_mention(const dc_guild_member_t* mention) {
    CHECK(mention->has_user == 1);
    CHECK(mention->user.id == (dc_snowflake_t)103);
    CHECK(mention->nick.is_null == 0);
    CHECK(strcmp(dc_string_cstr(&mention->nick.value), "Ping") == 0);
}

static dc_status_t parse_json_strict(const char* data, size_t length,
                                     int check_fields) {
    dc_json_doc_t document = {0};
    const dc_status_t status = dc_json_parse(data, &document);
    if (status == DC_OK && check_fields) {
        int64_t opcode = -1;
        CHECK(dc_json_get_int64(document.root, "op", &opcode) == DC_OK);
        CHECK(opcode == INT64_C(0));
    }
    dc_json_doc_free(&document);
    (void)length;
    return status;
}

static dc_status_t parse_json_relaxed(const char* data, size_t length,
                                      int check_fields) {
    dc_json_doc_t document = {0};
    const dc_status_t status = dc_json_parse_relaxed(data, &document);
    if (status == DC_OK && check_fields) {
        int64_t opcode = -1;
        CHECK(dc_json_get_int64(document.root, "op", &opcode) == DC_OK);
        CHECK(opcode == INT64_C(0));
    }
    dc_json_doc_free(&document);
    (void)length;
    return status;
}

static dc_status_t parse_json_buffer_strict(const char* data, size_t length,
                                            int check_fields) {
    dc_json_doc_t document = {0};
    const dc_status_t status = dc_json_parse_buffer(data, length, &document);
    if (status == DC_OK && check_fields) {
        int64_t opcode = -1;
        CHECK(dc_json_get_int64(document.root, "op", &opcode) == DC_OK);
        CHECK(opcode == INT64_C(0));
    }
    dc_json_doc_free(&document);
    return status;
}

static dc_status_t parse_json_buffer_relaxed(const char* data, size_t length,
                                             int check_fields) {
    dc_json_doc_t document = {0};
    const dc_status_t status =
        dc_json_parse_buffer_relaxed(data, length, &document);
    if (status == DC_OK && check_fields) {
        int64_t opcode = -1;
        CHECK(dc_json_get_int64(document.root, "op", &opcode) == DC_OK);
        CHECK(opcode == INT64_C(0));
    }
    dc_json_doc_free(&document);
    return status;
}

#define DEFINE_PUBLIC_MODEL_ADAPTER(name, type, parse_function, free_function, \
                                    validate_function)                         \
    static dc_status_t name(const char* data, size_t length,                   \
                            int check_fields) {                                \
        type value;                                                            \
        memset(&value, 0, sizeof(value));                                      \
        const dc_status_t status = parse_function(data, &value);               \
        if (status == DC_OK && check_fields) validate_function(&value);         \
        free_function(&value);                                                 \
        (void)length;                                                          \
        return status;                                                         \
    }

DEFINE_PUBLIC_MODEL_ADAPTER(parse_user_public, dc_user_t, dc_user_from_json,
                            dc_user_free, validate_user)
DEFINE_PUBLIC_MODEL_ADAPTER(parse_guild_public, dc_guild_t, dc_guild_from_json,
                            dc_guild_free, validate_guild)
DEFINE_PUBLIC_MODEL_ADAPTER(parse_member_public, dc_guild_member_t,
                            dc_guild_member_from_json, dc_guild_member_free,
                            validate_member)
DEFINE_PUBLIC_MODEL_ADAPTER(parse_role_public, dc_role_t, dc_role_from_json,
                            dc_role_free, validate_role)
DEFINE_PUBLIC_MODEL_ADAPTER(parse_channel_public, dc_channel_t,
                            dc_channel_from_json, dc_channel_free,
                            validate_channel)
DEFINE_PUBLIC_MODEL_ADAPTER(parse_message_public, dc_message_t,
                            dc_message_from_json, dc_message_free,
                            validate_message)

#define DEFINE_VALUE_MODEL_ADAPTER(name, type, init_function, parse_function, \
                                   free_function, validate_function)           \
    static dc_status_t name(const char* data, size_t length,                   \
                            int check_fields) {                                \
        dc_json_doc_t document = {0};                                          \
        dc_status_t status = dc_json_parse_buffer(data, length, &document);     \
        if (status != DC_OK) {                                                 \
            dc_json_doc_free(&document);                                       \
            return status;                                                     \
        }                                                                      \
        type value;                                                            \
        memset(&value, 0, sizeof(value));                                      \
        status = init_function(&value);                                        \
        if (status == DC_OK) {                                                 \
            status = parse_function(document.root, &value);                    \
            if (status == DC_OK && check_fields) validate_function(&value);    \
        }                                                                      \
        free_function(&value);                                                 \
        dc_json_doc_free(&document);                                           \
        return status;                                                         \
    }

DEFINE_VALUE_MODEL_ADAPTER(parse_user_value, dc_user_t, dc_user_init,
                           dc_json_model_user_from_val, dc_user_free,
                           validate_user)
DEFINE_VALUE_MODEL_ADAPTER(parse_guild_value, dc_guild_t, dc_guild_init,
                           dc_json_model_guild_from_val, dc_guild_free,
                           validate_guild)
DEFINE_VALUE_MODEL_ADAPTER(parse_member_value, dc_guild_member_t,
                           dc_guild_member_init,
                           dc_json_model_guild_member_from_val,
                           dc_guild_member_free, validate_member)
DEFINE_VALUE_MODEL_ADAPTER(parse_role_value, dc_role_t, dc_role_init,
                           dc_json_model_role_from_val, dc_role_free,
                           validate_role)
DEFINE_VALUE_MODEL_ADAPTER(parse_channel_value, dc_channel_t, dc_channel_init,
                           dc_json_model_channel_from_val, dc_channel_free,
                           validate_channel)
DEFINE_VALUE_MODEL_ADAPTER(parse_message_value, dc_message_t, dc_message_init,
                           dc_json_model_message_from_val, dc_message_free,
                           validate_message)
DEFINE_VALUE_MODEL_ADAPTER(parse_component_value, dc_component_t,
                           dc_component_init,
                           dc_json_model_component_from_val,
                           dc_component_free, validate_component)
DEFINE_VALUE_MODEL_ADAPTER(parse_thread_member_value,
                           dc_channel_thread_member_t,
                           dc_channel_thread_member_init,
                           dc_json_model_thread_member_from_val,
                           dc_channel_thread_member_free,
                           validate_thread_member)
DEFINE_VALUE_MODEL_ADAPTER(parse_voice_state_value, dc_voice_state_t,
                           dc_voice_state_init,
                           dc_json_model_voice_state_from_val,
                           dc_voice_state_free, validate_voice_state)
DEFINE_VALUE_MODEL_ADAPTER(parse_presence_value, dc_presence_t,
                           dc_presence_init,
                           dc_json_model_presence_from_val,
                           dc_presence_free, validate_presence)
DEFINE_VALUE_MODEL_ADAPTER(parse_attachment_value, dc_attachment_t,
                           dc_attachment_init,
                           dc_json_model_attachment_from_val,
                           dc_attachment_free, validate_attachment)
DEFINE_VALUE_MODEL_ADAPTER(parse_embed_value, dc_embed_t, dc_embed_init,
                           dc_json_model_embed_from_val, dc_embed_free,
                           validate_embed)
DEFINE_VALUE_MODEL_ADAPTER(parse_mention_value, dc_guild_member_t,
                           dc_guild_member_init,
                           dc_json_model_mention_from_val,
                           dc_guild_member_free, validate_mention)

#undef DEFINE_VALUE_MODEL_ADAPTER
#undef DEFINE_PUBLIC_MODEL_ADAPTER

