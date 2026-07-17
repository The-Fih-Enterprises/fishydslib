/**
 * @file test_parser_matrix_extended.c
 * @brief Deterministic contract matrices for JSON, model, and Gateway parsers.
 *
 * Every table entry is parsed repeatedly.  Besides the expected status, the
 * suite checks that observations are deterministic and that model cleanup is
 * idempotent after both successful and partially successful parses.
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
#include "model/dc_interaction.h"
#include "model/dc_message.h"
#include "model/dc_presence.h"
#include "model/dc_role.h"
#include "model/dc_user.h"
#include "model/dc_voice_state.h"

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <yyjson.h>

#define ARRAY_COUNT(values) (sizeof(values) / sizeof((values)[0]))
#define MATRIX_REPETITIONS 3u

static size_t assertion_count;
static size_t failure_count;

static void check_true(int condition, const char* group, const char* name,
                       const char* property, size_t repetition, int line) {
    assertion_count++;
    if (condition) return;
    failure_count++;
    fprintf(stderr,
            "FAIL line=%d group=%s case=%s property=%s repetition=%zu\n",
            line, group, name, property, repetition);
}

#define CHECK_CASE(condition, group, name, property, repetition)             \
    check_true((condition) ? 1 : 0, (group), (name), (property),             \
               (repetition), __LINE__)

#define CHECK(condition, property)                                           \
    check_true((condition) ? 1 : 0, "direct", __func__, (property),         \
               (size_t)0, __LINE__)

static int status_is_public(dc_status_t status) {
    const int value = (int)status;
    return value >= (int)DC_OK && value <= (int)DC_ERROR_TRY_AGAIN;
}

static int bytes_are_zero(const void* data, size_t size) {
    const unsigned char* bytes = (const unsigned char*)data;
    if (!data) return 0;
    for (size_t i = 0; i < size; i++) {
        if (bytes[i] != 0u) return 0;
    }
    return 1;
}

typedef struct {
    dc_status_t status;
    int clean_first;
    int clean_second;
    uint64_t primary;
    uint64_t secondary;
    size_t count;
    int enum_value;
    int representative_ok;
} parse_result_t;

typedef parse_result_t (*matrix_parser_fn)(const char* json);

typedef struct {
    const char* name;
    const char* json;
    dc_status_t expected;
} parser_case_t;

static int observations_equal(const parse_result_t* left,
                              const parse_result_t* right) {
    if (!left || !right) return 0;
    return left->status == right->status &&
           left->primary == right->primary &&
           left->secondary == right->secondary &&
           left->count == right->count &&
           left->enum_value == right->enum_value &&
           left->representative_ok == right->representative_ok;
}

static void run_parser_cases(const char* group, matrix_parser_fn parser,
                             const parser_case_t* cases, size_t count) {
    for (size_t i = 0; i < count; i++) {
        parse_result_t baseline;
        memset(&baseline, 0, sizeof(baseline));
        for (size_t repetition = 0; repetition < MATRIX_REPETITIONS;
             repetition++) {
            const parse_result_t result = parser(cases[i].json);
            CHECK_CASE(result.status == cases[i].expected, group,
                       cases[i].name, "expected status", repetition);
            CHECK_CASE(status_is_public(result.status), group, cases[i].name,
                       "status belongs to public domain", repetition);
            CHECK_CASE(result.clean_first, group, cases[i].name,
                       "first free clears output", repetition);
            CHECK_CASE(result.clean_second, group, cases[i].name,
                       "second free remains clean", repetition);
            if (cases[i].expected == DC_OK) {
                CHECK_CASE(result.representative_ok, group, cases[i].name,
                           "successful model is internally observable",
                           repetition);
            }
            if (repetition == 0u) {
                baseline = result;
            } else {
                CHECK_CASE(observations_equal(&baseline, &result), group,
                           cases[i].name, "deterministic observation",
                           repetition);
            }
        }
    }
}

static void observe_user(parse_result_t* result, const dc_user_t* user) {
    result->primary = user->id;
    result->secondary = user->flags;
    result->enum_value = (int)user->premium_type;
    result->representative_ok =
        dc_string_cstr(&user->username) != NULL &&
        (user->id == 0u || dc_string_length(&user->username) > 0u);
}

static void observe_guild(parse_result_t* result, const dc_guild_t* guild) {
    result->primary = guild->id;
    result->secondary = guild->system_channel_flags;
    result->count = dc_vec_length(&guild->features) +
                    dc_vec_length(&guild->roles.items);
    result->enum_value = guild->verification_level;
    result->representative_ok =
        dc_string_cstr(&guild->name) != NULL &&
        (guild->id == 0u || dc_string_length(&guild->name) > 0u);
}

static void observe_member(parse_result_t* result,
                           const dc_guild_member_t* member) {
    result->primary = member->has_user ? member->user.id : 0u;
    result->secondary = member->flags;
    result->count = dc_vec_length(&member->roles);
    result->enum_value = member->pending.is_set ? member->pending.value : -1;
    result->representative_ok = dc_string_cstr(&member->joined_at) != NULL;
}

static void observe_role(parse_result_t* result, const dc_role_t* role) {
    result->primary = role->id;
    result->secondary = role->permissions;
    result->enum_value = role->position;
    result->representative_ok =
        dc_string_cstr(&role->name) != NULL &&
        (role->id == 0u || dc_string_length(&role->name) > 0u);
}

static void observe_channel(parse_result_t* result,
                            const dc_channel_t* channel) {
    result->primary = channel->id;
    result->secondary = channel->flags;
    result->count = dc_vec_length(&channel->permission_overwrites) +
                    dc_vec_length(&channel->available_tags) +
                    dc_vec_length(&channel->applied_tags);
    result->enum_value = (int)channel->type;
    result->representative_ok = dc_string_cstr(&channel->name) != NULL;
}

static void observe_message(parse_result_t* result,
                            const dc_message_t* message) {
    result->primary = message->id;
    result->secondary = message->flags;
    result->count = dc_vec_length(&message->components) +
                    dc_vec_length(&message->attachments) +
                    dc_vec_length(&message->embeds) +
                    dc_vec_length(&message->mentions);
    result->enum_value = (int)message->type;
    result->representative_ok =
        dc_string_cstr(&message->timestamp) != NULL &&
        (message->id == 0u || dc_string_length(&message->timestamp) > 0u);
}

static void observe_component(parse_result_t* result,
                              const dc_component_t* component) {
    result->primary = component->id.is_set ?
        (uint64_t)(uint32_t)component->id.value : 0u;
    result->secondary = component->has_snowflake_values ? 1u : 0u;
    result->count = dc_vec_length(&component->options) +
                    dc_vec_length(&component->default_values) +
                    dc_vec_length(&component->components) +
                    dc_vec_length(&component->items) +
                    dc_vec_length(&component->values) +
                    dc_vec_length(&component->snowflake_values);
    result->enum_value = (int)component->type;
    result->representative_ok = 1;
}

static void observe_thread_member(parse_result_t* result,
                                  const dc_channel_thread_member_t* member) {
    result->primary = member->id.is_set ? member->id.value : 0u;
    result->secondary = member->user_id.is_set ? member->user_id.value : 0u;
    result->enum_value = (int)member->flags;
    result->representative_ok = dc_string_cstr(&member->join_timestamp) != NULL;
}

static void observe_voice(parse_result_t* result,
                          const dc_voice_state_t* voice) {
    result->primary = voice->channel_id;
    result->secondary = voice->user_id;
    result->enum_value = voice->self_mute;
    result->representative_ok = dc_string_cstr(&voice->session_id) != NULL;
}

static void observe_presence(parse_result_t* result,
                             const dc_presence_t* presence) {
    result->primary = presence->user_id;
    result->secondary = presence->has_activities ? 1u : 0u;
    result->count = presence->has_client_status ? 1u : 0u;
    result->enum_value = (int)presence->status;
    result->representative_ok = dc_string_cstr(&presence->status_str) != NULL;
}

static void observe_attachment(parse_result_t* result,
                               const dc_attachment_t* attachment) {
    result->primary = attachment->id;
    result->secondary = (uint64_t)attachment->size;
    result->count = attachment->height.is_set ? 1u : 0u;
    result->enum_value = attachment->ephemeral;
    result->representative_ok =
        dc_string_cstr(&attachment->filename) != NULL &&
        dc_string_cstr(&attachment->url) != NULL;
}

static void observe_embed(parse_result_t* result, const dc_embed_t* embed) {
    result->primary = (uint64_t)(uint32_t)embed->color;
    result->secondary = embed->has_image ? 1u : 0u;
    result->count = dc_vec_length(&embed->fields);
    result->enum_value = embed->has_footer;
    result->representative_ok = dc_string_cstr(&embed->title.value) != NULL;
}

static void observe_mention(parse_result_t* result,
                            const dc_guild_member_t* mention) {
    observe_member(result, mention);
    result->representative_ok = mention->has_user &&
        dc_string_cstr(&mention->user.username) != NULL;
}

#define DEFINE_PUBLIC_MODEL_PARSER(wrapper_name, model_type, parse_function,  \
                                   free_function, observe_function)           \
    static parse_result_t wrapper_name(const char* json) {                    \
        parse_result_t result;                                                 \
        model_type value;                                                      \
        memset(&result, 0, sizeof(result));                                    \
        memset(&value, 0, sizeof(value));                                      \
        result.status = parse_function(json, &value);                          \
        if (result.status == DC_OK) observe_function(&result, &value);         \
        free_function(&value);                                                 \
        result.clean_first = bytes_are_zero(&value, sizeof(value));            \
        free_function(&value);                                                 \
        result.clean_second = bytes_are_zero(&value, sizeof(value));           \
        return result;                                                         \
    }

#define DEFINE_VALUE_MODEL_PARSER(wrapper_name, model_type, init_function,   \
                                  parse_function, free_function,              \
                                  observe_function)                           \
    static parse_result_t wrapper_name(const char* json) {                    \
        parse_result_t result;                                                 \
        dc_json_doc_t document;                                                \
        model_type value;                                                      \
        memset(&result, 0, sizeof(result));                                    \
        memset(&document, 0, sizeof(document));                               \
        memset(&value, 0, sizeof(value));                                      \
        result.status = dc_json_parse(json, &document);                        \
        if (result.status == DC_OK) {                                          \
            result.status = init_function(&value);                             \
            if (result.status == DC_OK) {                                      \
                result.status = parse_function(document.root, &value);         \
                if (result.status == DC_OK) {                                  \
                    observe_function(&result, &value);                         \
                }                                                              \
            }                                                                  \
        }                                                                      \
        free_function(&value);                                                 \
        result.clean_first = bytes_are_zero(&value, sizeof(value));            \
        free_function(&value);                                                 \
        result.clean_second = bytes_are_zero(&value, sizeof(value));           \
        dc_json_doc_free(&document);                                           \
        return result;                                                         \
    }

DEFINE_PUBLIC_MODEL_PARSER(parse_user_public, dc_user_t, dc_user_from_json,
                           dc_user_free, observe_user)
DEFINE_PUBLIC_MODEL_PARSER(parse_guild_public, dc_guild_t, dc_guild_from_json,
                           dc_guild_free, observe_guild)
DEFINE_PUBLIC_MODEL_PARSER(parse_member_public, dc_guild_member_t,
                           dc_guild_member_from_json, dc_guild_member_free,
                           observe_member)
DEFINE_PUBLIC_MODEL_PARSER(parse_role_public, dc_role_t, dc_role_from_json,
                           dc_role_free, observe_role)
DEFINE_PUBLIC_MODEL_PARSER(parse_channel_public, dc_channel_t,
                           dc_channel_from_json, dc_channel_free,
                           observe_channel)
DEFINE_PUBLIC_MODEL_PARSER(parse_message_public, dc_message_t,
                           dc_message_from_json, dc_message_free,
                           observe_message)

DEFINE_VALUE_MODEL_PARSER(parse_user_value, dc_user_t, dc_user_init,
                          dc_json_model_user_from_val, dc_user_free,
                          observe_user)
DEFINE_VALUE_MODEL_PARSER(parse_guild_value, dc_guild_t, dc_guild_init,
                          dc_json_model_guild_from_val, dc_guild_free,
                          observe_guild)
DEFINE_VALUE_MODEL_PARSER(parse_member_value, dc_guild_member_t,
                          dc_guild_member_init,
                          dc_json_model_guild_member_from_val,
                          dc_guild_member_free, observe_member)
DEFINE_VALUE_MODEL_PARSER(parse_role_value, dc_role_t, dc_role_init,
                          dc_json_model_role_from_val, dc_role_free,
                          observe_role)
DEFINE_VALUE_MODEL_PARSER(parse_channel_value, dc_channel_t, dc_channel_init,
                          dc_json_model_channel_from_val, dc_channel_free,
                          observe_channel)
DEFINE_VALUE_MODEL_PARSER(parse_message_value, dc_message_t, dc_message_init,
                          dc_json_model_message_from_val, dc_message_free,
                          observe_message)
DEFINE_VALUE_MODEL_PARSER(parse_component_value, dc_component_t,
                          dc_component_init,
                          dc_json_model_component_from_val,
                          dc_component_free, observe_component)
DEFINE_VALUE_MODEL_PARSER(parse_thread_member_value,
                          dc_channel_thread_member_t,
                          dc_channel_thread_member_init,
                          dc_json_model_thread_member_from_val,
                          dc_channel_thread_member_free,
                          observe_thread_member)
DEFINE_VALUE_MODEL_PARSER(parse_voice_value, dc_voice_state_t,
                          dc_voice_state_init,
                          dc_json_model_voice_state_from_val,
                          dc_voice_state_free, observe_voice)
DEFINE_VALUE_MODEL_PARSER(parse_presence_value, dc_presence_t,
                          dc_presence_init,
                          dc_json_model_presence_from_val,
                          dc_presence_free, observe_presence)
DEFINE_VALUE_MODEL_PARSER(parse_attachment_value, dc_attachment_t,
                          dc_attachment_init,
                          dc_json_model_attachment_from_val,
                          dc_attachment_free, observe_attachment)
DEFINE_VALUE_MODEL_PARSER(parse_embed_value, dc_embed_t, dc_embed_init,
                          dc_json_model_embed_from_val, dc_embed_free,
                          observe_embed)
DEFINE_VALUE_MODEL_PARSER(parse_mention_value, dc_guild_member_t,
                          dc_guild_member_init,
                          dc_json_model_mention_from_val,
                          dc_guild_member_free, observe_mention)

#undef DEFINE_VALUE_MODEL_PARSER
#undef DEFINE_PUBLIC_MODEL_PARSER

static void observe_ready(parse_result_t* result,
                          const dc_gateway_ready_t* ready) {
    result->primary = ready->user.id;
    result->secondary = ready->application_id.is_set ?
        ready->application_id.value : 0u;
    result->count = dc_vec_length(&ready->guilds) +
                    dc_vec_length(&ready->shard);
    result->enum_value = ready->v;
    result->representative_ok =
        dc_string_cstr(&ready->session_id) != NULL &&
        dc_string_cstr(&ready->resume_gateway_url) != NULL;
}

static void observe_guild_create(parse_result_t* result,
                                 const dc_gateway_guild_create_t* guild) {
    result->primary = guild->guild.id;
    result->secondary = (uint64_t)(unsigned int)guild->member_count;
    result->count = dc_vec_length(&guild->members) +
                    dc_vec_length(&guild->channels) +
                    dc_vec_length(&guild->threads) +
                    dc_vec_length(&guild->voice_states) +
                    dc_vec_length(&guild->presences);
    result->enum_value = guild->large;
    result->representative_ok =
        dc_string_cstr(&guild->guild.name) != NULL &&
        dc_string_cstr(&guild->joined_at) != NULL;
}

static void observe_guild_delete(parse_result_t* result,
                                 const dc_gateway_guild_delete_t* value) {
    result->primary = value->id;
    result->secondary = value->unavailable.is_set ? 1u : 0u;
    result->enum_value = value->unavailable.value;
    result->representative_ok = 1;
}

static void observe_message_create(
    parse_result_t* result, const dc_gateway_message_create_t* value) {
    observe_message(result, &value->message);
    result->secondary = value->guild_id.is_set ? value->guild_id.value : 0u;
    result->count += value->has_member ? 1u : 0u;
}

static void observe_message_update(
    parse_result_t* result, const dc_gateway_message_update_t* value) {
    result->primary = value->id;
    result->secondary = value->channel_id;
    result->count = (value->content.is_set ? 1u : 0u) +
                    (value->has_author ? 1u : 0u) +
                    (value->has_member ? 1u : 0u);
    result->enum_value = value->has_type ? (int)value->type : -1;
    result->representative_ok = dc_string_cstr(&value->raw_json) != NULL &&
                                dc_string_length(&value->raw_json) > 0u;
}

static void observe_message_delete(
    parse_result_t* result, const dc_gateway_message_delete_t* value) {
    result->primary = value->id;
    result->secondary = value->channel_id;
    result->count = value->guild_id.is_set ? 1u : 0u;
    result->representative_ok = 1;
}

static void observe_bulk_delete(
    parse_result_t* result, const dc_gateway_message_delete_bulk_t* value) {
    result->primary = value->channel_id;
    result->secondary = value->guild_id.is_set ? value->guild_id.value : 0u;
    result->count = dc_vec_length(&value->ids);
    result->representative_ok = 1;
}

static void observe_interaction(parse_result_t* result,
                                const dc_interaction_t* value) {
    result->primary = value->id;
    result->secondary = value->application_id;
    result->count = (value->has_data ? 1u : 0u) +
                    (value->has_member ? 1u : 0u) +
                    (value->has_user ? 1u : 0u) +
                    (value->has_message ? 1u : 0u);
    result->enum_value = (int)value->type;
    result->representative_ok = dc_string_cstr(&value->token) != NULL &&
                                dc_string_length(&value->token) > 0u;
}

static void observe_members_update(
    parse_result_t* result,
    const dc_gateway_thread_members_update_t* value) {
    result->primary = value->guild_id.is_set ? value->guild_id.value : 0u;
    result->secondary = value->thread_id.is_set ? value->thread_id.value : 0u;
    result->count = dc_vec_length(&value->members) +
                    dc_vec_length(&value->removed_member_ids);
    result->representative_ok = 1;
}

static void observe_list_sync(parse_result_t* result,
                              const dc_gateway_thread_list_sync_t* value) {
    result->primary = value->guild_id.is_set ? value->guild_id.value : 0u;
    result->count = dc_vec_length(&value->channel_ids) +
                    dc_vec_length(&value->threads) +
                    dc_vec_length(&value->members);
    result->representative_ok = 1;
}

#define DEFINE_GATEWAY_PARSER(wrapper_name, model_type, parse_function,       \
                              free_function, observe_function)                \
    static parse_result_t wrapper_name(const char* json) {                    \
        parse_result_t result;                                                 \
        model_type value;                                                      \
        memset(&result, 0, sizeof(result));                                    \
        memset(&value, 0, sizeof(value));                                      \
        result.status = parse_function(json, &value);                          \
        if (result.status == DC_OK) observe_function(&result, &value);         \
        free_function(&value);                                                 \
        result.clean_first = bytes_are_zero(&value, sizeof(value));            \
        free_function(&value);                                                 \
        result.clean_second = bytes_are_zero(&value, sizeof(value));           \
        return result;                                                         \
    }

DEFINE_GATEWAY_PARSER(parse_ready_gateway, dc_gateway_ready_t,
                      dc_gateway_event_parse_ready, dc_gateway_ready_free,
                      observe_ready)
DEFINE_GATEWAY_PARSER(parse_guild_create_gateway,
                      dc_gateway_guild_create_t,
                      dc_gateway_event_parse_guild_create,
                      dc_gateway_guild_create_free, observe_guild_create)
DEFINE_GATEWAY_PARSER(parse_guild_update_gateway, dc_guild_t,
                      dc_gateway_event_parse_guild_update, dc_guild_free,
                      observe_guild)
DEFINE_GATEWAY_PARSER(parse_guild_delete_gateway,
                      dc_gateway_guild_delete_t,
                      dc_gateway_event_parse_guild_delete,
                      dc_gateway_guild_delete_free, observe_guild_delete)
DEFINE_GATEWAY_PARSER(parse_message_create_gateway, dc_message_t,
                      dc_gateway_event_parse_message_create, dc_message_free,
                      observe_message)
DEFINE_GATEWAY_PARSER(parse_message_create_full_gateway,
                      dc_gateway_message_create_t,
                      dc_gateway_event_parse_message_create_full,
                      dc_gateway_message_create_free,
                      observe_message_create)
DEFINE_GATEWAY_PARSER(parse_message_update_gateway,
                      dc_gateway_message_update_t,
                      dc_gateway_event_parse_message_update,
                      dc_gateway_message_update_free,
                      observe_message_update)
DEFINE_GATEWAY_PARSER(parse_message_delete_gateway,
                      dc_gateway_message_delete_t,
                      dc_gateway_event_parse_message_delete,
                      dc_gateway_message_delete_free,
                      observe_message_delete)
DEFINE_GATEWAY_PARSER(parse_bulk_delete_gateway,
                      dc_gateway_message_delete_bulk_t,
                      dc_gateway_event_parse_message_delete_bulk,
                      dc_gateway_message_delete_bulk_free,
                      observe_bulk_delete)
DEFINE_GATEWAY_PARSER(parse_interaction_gateway, dc_interaction_t,
                      dc_gateway_event_parse_interaction_create,
                      dc_interaction_free, observe_interaction)
DEFINE_GATEWAY_PARSER(parse_channel_gateway, dc_channel_t,
                      dc_gateway_event_parse_channel, dc_channel_free,
                      observe_channel)
DEFINE_GATEWAY_PARSER(parse_thread_channel_gateway, dc_channel_t,
                      dc_gateway_event_parse_thread_channel, dc_channel_free,
                      observe_channel)
DEFINE_GATEWAY_PARSER(parse_thread_member_gateway,
                      dc_channel_thread_member_t,
                      dc_gateway_event_parse_thread_member,
                      dc_channel_thread_member_free, observe_thread_member)
DEFINE_GATEWAY_PARSER(parse_members_update_gateway,
                      dc_gateway_thread_members_update_t,
                      dc_gateway_event_parse_thread_members_update,
                      dc_gateway_thread_members_update_free,
                      observe_members_update)
DEFINE_GATEWAY_PARSER(parse_list_sync_gateway,
                      dc_gateway_thread_list_sync_t,
                      dc_gateway_event_parse_thread_list_sync,
                      dc_gateway_thread_list_sync_free, observe_list_sync)

#undef DEFINE_GATEWAY_PARSER

typedef struct {
    const char* name;
    const char* json;
    dc_status_t strict_status;
    dc_status_t relaxed_status;
} json_document_case_t;

static void check_document_result(const char* parser_name,
                                  const json_document_case_t* item,
                                  dc_status_t expected,
                                  dc_status_t actual,
                                  dc_json_doc_t* document,
                                  size_t repetition) {
    CHECK_CASE(actual == expected, parser_name, item->name,
               "document status", repetition);
    CHECK_CASE(status_is_public(actual), parser_name, item->name,
               "document status domain", repetition);
    if (actual == DC_OK) {
        CHECK_CASE(document->doc != NULL, parser_name, item->name,
                   "successful document is owned", repetition);
        CHECK_CASE(document->root != NULL, parser_name, item->name,
                   "successful document has root", repetition);
    } else {
        CHECK_CASE(document->doc == NULL, parser_name, item->name,
                   "failed document owns nothing", repetition);
        CHECK_CASE(document->root == NULL, parser_name, item->name,
                   "failed document has no root", repetition);
    }
    dc_json_doc_free(document);
    CHECK_CASE(document->doc == NULL && document->root == NULL,
               parser_name, item->name, "document free clears wrapper",
               repetition);
    dc_json_doc_free(document);
    CHECK_CASE(document->doc == NULL && document->root == NULL,
               parser_name, item->name, "document free is idempotent",
               repetition);
}

static void test_json_document_matrix(void) {
    static const json_document_case_t cases[] = {
        {"empty input", "", DC_ERROR_INVALID_PARAM,
         DC_ERROR_INVALID_PARAM},
        {"whitespace only", " \t\r\n", DC_ERROR_JSON, DC_ERROR_JSON},
        {"object", "{}", DC_OK, DC_OK},
        {"array", "[null,true,false,0]", DC_OK, DC_OK},
        {"null scalar", "null", DC_OK, DC_OK},
        {"string scalar", "\"value\"", DC_OK, DC_OK},
        {"signed minimum", "-9223372036854775808", DC_OK, DC_OK},
        {"unsigned maximum", "18446744073709551615", DC_OK, DC_OK},
        {"nested representative",
         "{\"a\":[{\"b\":1}],\"c\":{\"d\":null}}", DC_OK, DC_OK},
        {"truncated object", "{\"a\":1", DC_ERROR_JSON, DC_ERROR_JSON},
        {"truncated array", "[1,2", DC_ERROR_JSON, DC_ERROR_JSON},
        {"missing value", "{\"a\":}", DC_ERROR_JSON, DC_ERROR_JSON},
        {"two roots", "{}[]", DC_ERROR_JSON, DC_ERROR_JSON},
        {"line comment", "// comment\n{\"a\":1}", DC_ERROR_JSON, DC_OK},
        {"block comment", "/* comment */{\"a\":1}", DC_ERROR_JSON, DC_OK},
        {"object trailing comma", "{\"a\":1,}", DC_ERROR_JSON, DC_OK},
        {"array trailing comma", "[1,2,]", DC_ERROR_JSON, DC_OK},
        {"comment and trailing comma",
         "/* c */{\"a\":[1,2,],}", DC_ERROR_JSON, DC_OK},
        {"invalid escape", "{\"a\":\"\\x\"}", DC_ERROR_JSON,
         DC_ERROR_JSON},
        {"unterminated string", "{\"a\":\"x}", DC_ERROR_JSON,
         DC_ERROR_JSON}
    };

    for (size_t i = 0; i < ARRAY_COUNT(cases); i++) {
        for (size_t repetition = 0; repetition < 2u; repetition++) {
            dc_json_doc_t document = {0};
            dc_status_t status = dc_json_parse(cases[i].json, &document);
            check_document_result("json strict string", &cases[i],
                                  cases[i].strict_status, status, &document,
                                  repetition);

            document = (dc_json_doc_t){0};
            status = dc_json_parse_relaxed(cases[i].json, &document);
            check_document_result("json relaxed string", &cases[i],
                                  cases[i].relaxed_status, status, &document,
                                  repetition);

            document = (dc_json_doc_t){0};
            status = dc_json_parse_buffer(cases[i].json,
                                          strlen(cases[i].json), &document);
            check_document_result("json strict buffer", &cases[i],
                                  cases[i].strict_status, status, &document,
                                  repetition);

            document = (dc_json_doc_t){0};
            status = dc_json_parse_buffer_relaxed(cases[i].json,
                                                  strlen(cases[i].json),
                                                  &document);
            check_document_result("json relaxed buffer", &cases[i],
                                  cases[i].relaxed_status, status, &document,
                                  repetition);
        }
    }

    {
        static const char embedded_nul[] = {
            '{', '"', 'a', '"', ':', '1', '}', '\0',
            '{', '"', 'b', '"', ':', '2', '}'
        };
        dc_json_doc_t document = {0};
        CHECK(dc_json_parse(embedded_nul, &document) == DC_OK,
              "string parser stops at embedded null terminator");
        dc_json_doc_free(&document);
        CHECK(dc_json_parse_buffer(embedded_nul, sizeof(embedded_nul),
                                   &document) == DC_ERROR_JSON,
              "buffer parser evaluates bytes after embedded null");
        CHECK(document.doc == NULL && document.root == NULL,
              "embedded-null buffer failure is clean");
        dc_json_doc_free(&document);
    }

    {
        dc_json_doc_t document = {0};
        CHECK(dc_json_parse(NULL, &document) == DC_ERROR_NULL_POINTER,
              "strict string parser rejects null input");
        CHECK(dc_json_parse("{}", NULL) == DC_ERROR_NULL_POINTER,
              "strict string parser rejects null output");
        CHECK(dc_json_parse_relaxed(NULL, &document) == DC_ERROR_NULL_POINTER,
              "relaxed string parser rejects null input");
        CHECK(dc_json_parse_buffer(NULL, (size_t)1, &document) ==
                  DC_ERROR_NULL_POINTER,
              "strict buffer parser rejects null input");
        CHECK(dc_json_parse_buffer("{}", (size_t)0, &document) ==
                  DC_ERROR_INVALID_PARAM,
              "strict buffer parser rejects zero length");
        CHECK(dc_json_parse_buffer_relaxed("{}", (size_t)0, &document) ==
                  DC_ERROR_INVALID_PARAM,
              "relaxed buffer parser rejects zero length");
        CHECK(document.doc == NULL && document.root == NULL,
              "document guards leave empty wrapper clean");
    }
}

static void test_json_getter_matrix(void) {
    static const char fixture[] =
        "{"
        "\"null\":null,\"string\":\"value\",\"empty\":\"\","
        "\"integer\":-7,\"i_min\":-9223372036854775808,"
        "\"i_max\":9223372036854775807,"
        "\"unsigned\":18446744073709551615,"
        "\"boolean\":true,\"false_value\":false,\"real\":1.25,"
        "\"object\":{\"x\":1},\"array\":[1,2],"
        "\"snowflake\":\"18446744073709551615\","
        "\"bad_snowflake\":\"18446744073709551616\","
        "\"permission\":\"18446744073709551615\""
        "}";
    dc_json_doc_t document = {0};
    const char* string_value = (const char*)(uintptr_t)1u;
    int64_t signed_value = INT64_C(123);
    uint64_t unsigned_value = UINT64_C(123);
    int bool_value = -1;
    double real_value = -1.0;
    yyjson_val* value = (yyjson_val*)(uintptr_t)1u;

    CHECK(dc_json_parse(fixture, &document) == DC_OK,
          "getter fixture parses");

    CHECK(dc_json_get_string(document.root, "string", &string_value) == DC_OK,
          "required string accepts string");
    CHECK(strcmp(string_value, "value") == 0,
          "required string preserves value");
    CHECK(dc_json_get_string(document.root, "empty", &string_value) == DC_OK,
          "required string accepts empty string");
    CHECK(strcmp(string_value, "") == 0,
          "required string preserves empty value");
    CHECK(dc_json_get_string(document.root, "missing", &string_value) ==
              DC_ERROR_NOT_FOUND,
          "required string distinguishes missing");
    CHECK(dc_json_get_string(document.root, "null", &string_value) ==
              DC_ERROR_INVALID_FORMAT,
          "required string rejects null");
    CHECK(dc_json_get_string(document.root, "integer", &string_value) ==
              DC_ERROR_INVALID_FORMAT,
          "required string rejects wrong scalar");

    CHECK(dc_json_get_int64(document.root, "i_min", &signed_value) == DC_OK,
          "required int64 accepts minimum");
    CHECK(signed_value == INT64_MIN, "required int64 preserves minimum");
    CHECK(dc_json_get_int64(document.root, "i_max", &signed_value) == DC_OK,
          "required int64 accepts maximum");
    CHECK(signed_value == INT64_MAX, "required int64 preserves maximum");
    CHECK(dc_json_get_int64(document.root, "missing", &signed_value) ==
              DC_ERROR_NOT_FOUND,
          "required int64 distinguishes missing");
    CHECK(dc_json_get_int64(document.root, "null", &signed_value) ==
              DC_ERROR_INVALID_FORMAT,
          "required int64 rejects null");
    CHECK(dc_json_get_int64(document.root, "string", &signed_value) ==
              DC_ERROR_INVALID_FORMAT,
          "required int64 rejects wrong scalar");

    CHECK(dc_json_get_uint64(document.root, "unsigned", &unsigned_value) ==
              DC_OK,
          "required uint64 accepts maximum");
    CHECK(unsigned_value == UINT64_MAX,
          "required uint64 preserves maximum");
    CHECK(dc_json_get_uint64(document.root, "integer", &unsigned_value) ==
              DC_ERROR_INVALID_FORMAT,
          "required uint64 rejects negative integer");
    CHECK(dc_json_get_uint64(document.root, "null", &unsigned_value) ==
              DC_ERROR_INVALID_FORMAT,
          "required uint64 rejects null");

    CHECK(dc_json_get_bool(document.root, "boolean", &bool_value) == DC_OK,
          "required bool accepts true");
    CHECK(bool_value == 1, "required bool preserves true");
    CHECK(dc_json_get_bool(document.root, "false_value", &bool_value) == DC_OK,
          "required bool accepts false");
    CHECK(bool_value == 0, "required bool preserves false");
    CHECK(dc_json_get_bool(document.root, "integer", &bool_value) ==
              DC_ERROR_INVALID_FORMAT,
          "required bool rejects integer");

    CHECK(dc_json_get_double(document.root, "real", &real_value) == DC_OK,
          "required double accepts real");
    CHECK(real_value == 1.25, "required double preserves real");
    CHECK(dc_json_get_double(document.root, "integer", &real_value) == DC_OK,
          "required double accepts integer number");
    CHECK(real_value == -7.0, "required double converts integer number");
    CHECK(dc_json_get_double(document.root, "string", &real_value) ==
              DC_ERROR_INVALID_FORMAT,
          "required double rejects string");

    CHECK(dc_json_get_object(document.root, "object", &value) == DC_OK,
          "required object accepts object");
    CHECK(value != NULL && yyjson_is_obj(value),
          "required object returns object value");
    CHECK(dc_json_get_object(document.root, "array", &value) ==
              DC_ERROR_INVALID_FORMAT,
          "required object rejects array");
    CHECK(dc_json_get_array(document.root, "array", &value) == DC_OK,
          "required array accepts array");
    CHECK(value != NULL && yyjson_arr_size(value) == (size_t)2,
          "required array preserves child count");
    CHECK(dc_json_get_array(document.root, "object", &value) ==
              DC_ERROR_INVALID_FORMAT,
          "required array rejects object");

    CHECK(dc_json_get_string_opt(document.root, "missing", &string_value,
                                 "fallback") == DC_OK,
          "optional string defaults missing");
    CHECK(strcmp(string_value, "fallback") == 0,
          "optional string stores missing default");
    CHECK(dc_json_get_string_opt(document.root, "null", &string_value,
                                 "fallback") == DC_OK,
          "optional string defaults null");
    CHECK(strcmp(string_value, "fallback") == 0,
          "optional string stores null default");
    CHECK(dc_json_get_int64_opt(document.root, "missing", &signed_value,
                                INT64_MIN) == DC_OK,
          "optional int64 defaults missing");
    CHECK(signed_value == INT64_MIN,
          "optional int64 preserves boundary default");
    CHECK(dc_json_get_uint64_opt(document.root, "null", &unsigned_value,
                                 UINT64_MAX) == DC_OK,
          "optional uint64 defaults null");
    CHECK(unsigned_value == UINT64_MAX,
          "optional uint64 preserves boundary default");
    CHECK(dc_json_get_bool_opt(document.root, "missing", &bool_value, 7) ==
              DC_OK,
          "optional bool defaults missing");
    CHECK(bool_value == 7, "optional bool preserves caller default");
    CHECK(dc_json_get_double_opt(document.root, "null", &real_value, 9.5) ==
              DC_OK,
          "optional double defaults null");
    CHECK(real_value == 9.5, "optional double preserves caller default");

    value = (yyjson_val*)(uintptr_t)1u;
    CHECK(dc_json_get_object_opt(document.root, "missing", &value) == DC_OK,
          "optional object accepts missing");
    CHECK(value == NULL, "optional object clears missing result");
    value = (yyjson_val*)(uintptr_t)1u;
    CHECK(dc_json_get_array_opt(document.root, "null", &value) == DC_OK,
          "optional array accepts null");
    CHECK(value == NULL, "optional array clears null result");

    {
        dc_optional_cstr_t optional_string = {1, "sentinel"};
        dc_nullable_cstr_t nullable_string = {0, "sentinel"};
        dc_optional_i64_t optional_i64 = {1, INT64_C(99)};
        dc_nullable_i64_t nullable_i64 = {0, INT64_C(99)};
        dc_optional_u64_t optional_u64 = {1, UINT64_C(99)};
        dc_nullable_u64_t nullable_u64 = {0, UINT64_C(99)};
        dc_optional_int_t optional_bool = {1, 9};
        dc_nullable_int_t nullable_bool = {0, 9};
        dc_optional_double_t optional_double = {1, 9.0};
        dc_nullable_double_t nullable_double = {0, 9.0};

        CHECK(dc_json_get_string_optional(document.root, "missing",
                                          &optional_string) == DC_OK,
              "presence string accepts missing");
        CHECK(!optional_string.is_set && optional_string.value == NULL,
              "presence string marks missing unset");
        CHECK(dc_json_get_string_optional(document.root, "null",
                                          &optional_string) ==
                  DC_ERROR_INVALID_FORMAT,
              "presence string rejects explicit null");
        CHECK(dc_json_get_string_nullable(document.root, "missing",
                                          &nullable_string) ==
                  DC_ERROR_NOT_FOUND,
              "nullable string distinguishes missing");
        CHECK(dc_json_get_string_nullable(document.root, "null",
                                          &nullable_string) == DC_OK,
              "nullable string accepts explicit null");
        CHECK(nullable_string.is_null && nullable_string.value == NULL,
              "nullable string marks explicit null");

        CHECK(dc_json_get_int64_optional(document.root, "missing",
                                         &optional_i64) == DC_OK,
              "presence int64 accepts missing");
        CHECK(!optional_i64.is_set && optional_i64.value == 0,
              "presence int64 clears missing value");
        CHECK(dc_json_get_int64_nullable(document.root, "null",
                                         &nullable_i64) == DC_OK,
              "nullable int64 accepts null");
        CHECK(nullable_i64.is_null && nullable_i64.value == 0,
              "nullable int64 clears null value");

        CHECK(dc_json_get_uint64_optional(document.root, "missing",
                                          &optional_u64) == DC_OK,
              "presence uint64 accepts missing");
        CHECK(!optional_u64.is_set && optional_u64.value == 0u,
              "presence uint64 clears missing value");
        CHECK(dc_json_get_uint64_nullable(document.root, "null",
                                          &nullable_u64) == DC_OK,
              "nullable uint64 accepts null");
        CHECK(nullable_u64.is_null && nullable_u64.value == 0u,
              "nullable uint64 clears null value");

        CHECK(dc_json_get_bool_optional(document.root, "missing",
                                        &optional_bool) == DC_OK,
              "presence bool accepts missing");
        CHECK(!optional_bool.is_set && optional_bool.value == 0,
              "presence bool clears missing value");
        CHECK(dc_json_get_bool_nullable(document.root, "null",
                                        &nullable_bool) == DC_OK,
              "nullable bool accepts null");
        CHECK(nullable_bool.is_null && nullable_bool.value == 0,
              "nullable bool clears null value");

        CHECK(dc_json_get_double_optional(document.root, "missing",
                                          &optional_double) == DC_OK,
              "presence double accepts missing");
        CHECK(!optional_double.is_set && optional_double.value == 0.0,
              "presence double clears missing value");
        CHECK(dc_json_get_double_nullable(document.root, "null",
                                          &nullable_double) == DC_OK,
              "nullable double accepts null");
        CHECK(nullable_double.is_null && nullable_double.value == 0.0,
              "nullable double clears null value");
    }

    CHECK(dc_json_get_snowflake(document.root, "snowflake", &unsigned_value) ==
              DC_OK,
          "snowflake accepts uint64 maximum string");
    CHECK(unsigned_value == UINT64_MAX,
          "snowflake preserves uint64 maximum");
    CHECK(dc_json_get_snowflake(document.root, "bad_snowflake",
                                &unsigned_value) == DC_ERROR_PARSE_ERROR,
          "snowflake rejects overflow string");
    CHECK(dc_json_get_snowflake(document.root, "integer", &unsigned_value) ==
              DC_ERROR_INVALID_FORMAT,
          "snowflake rejects numeric JSON scalar");
    CHECK(dc_json_get_permission(document.root, "permission",
                                 &unsigned_value) == DC_OK,
          "permission accepts uint64 maximum string");
    CHECK(unsigned_value == UINT64_MAX,
          "permission preserves uint64 maximum");

    CHECK(dc_json_get_string(NULL, "string", &string_value) ==
              DC_ERROR_NULL_POINTER,
          "getter rejects null root");
    CHECK(dc_json_get_string(document.root, NULL, &string_value) ==
              DC_ERROR_NULL_POINTER,
          "getter rejects null key");
    CHECK(dc_json_get_string(document.root, "string", NULL) ==
              DC_ERROR_NULL_POINTER,
          "getter rejects null output");
    CHECK(dc_json_get_string(yyjson_obj_get(document.root, "array"),
                             "x", &string_value) ==
              DC_ERROR_INVALID_FORMAT,
          "getter rejects non-object container");

    dc_json_doc_free(&document);
    CHECK(document.doc == NULL && document.root == NULL,
          "getter fixture cleanup clears document");
}

static const parser_case_t user_cases[] = {
    {"null root", "null", DC_ERROR_INVALID_FORMAT},
    {"array root", "[]", DC_ERROR_INVALID_FORMAT},
    {"missing id", "{}", DC_ERROR_NOT_FOUND},
    {"null id", "{\"id\":null,\"username\":\"u\"}",
     DC_ERROR_INVALID_FORMAT},
    {"numeric id", "{\"id\":1,\"username\":\"u\"}",
     DC_ERROR_INVALID_FORMAT},
    {"overflow id",
     "{\"id\":\"18446744073709551616\",\"username\":\"u\"}",
     DC_ERROR_PARSE_ERROR},
    {"missing username", "{\"id\":\"1\"}", DC_ERROR_NOT_FOUND},
    {"wrong username scalar", "{\"id\":\"1\",\"username\":7}",
     DC_ERROR_INVALID_FORMAT},
    {"minimal valid", "{\"id\":\"1\",\"username\":\"u\"}", DC_OK},
    {"boundary and forward enum",
     "{\"id\":\"18446744073709551615\",\"username\":\"u\","
     "\"flags\":4294967295,\"public_flags\":4294967295,"
     "\"premium_type\":99}", DC_OK},
    {"flags overflow",
     "{\"id\":\"1\",\"username\":\"u\",\"flags\":4294967296}",
     DC_ERROR_INVALID_FORMAT},
    {"wrong decoration container",
     "{\"id\":\"1\",\"username\":\"u\","
     "\"avatar_decoration_data\":[]}", DC_ERROR_INVALID_FORMAT},
    {"malformed decoration child",
     "{\"id\":\"1\",\"username\":\"u\","
     "\"avatar_decoration_data\":{}}", DC_ERROR_NOT_FOUND},
    {"unknown future field",
     "{\"id\":\"1\",\"username\":\"u\","
     "\"future_user_field\":{\"nested\":true}}", DC_OK}
};

static const parser_case_t guild_cases[] = {
    {"null root", "null", DC_ERROR_INVALID_FORMAT},
    {"array root", "[]", DC_ERROR_INVALID_FORMAT},
    {"missing id", "{}", DC_ERROR_NOT_FOUND},
    {"missing name", "{\"id\":\"1\"}", DC_ERROR_NOT_FOUND},
    {"numeric id", "{\"id\":1,\"name\":\"g\"}",
     DC_ERROR_INVALID_FORMAT},
    {"null name", "{\"id\":\"1\",\"name\":null}",
     DC_ERROR_INVALID_FORMAT},
    {"minimal valid", "{\"id\":\"1\",\"name\":\"g\"}", DC_OK},
    {"max id and forward enums",
     "{\"id\":\"18446744073709551615\",\"name\":\"g\","
     "\"verification_level\":99,\"premium_tier\":99,\"nsfw_level\":99}",
     DC_OK},
    {"wrong features container",
     "{\"id\":\"1\",\"name\":\"g\",\"features\":{}}",
     DC_ERROR_INVALID_FORMAT},
    {"malformed feature child",
     "{\"id\":\"1\",\"name\":\"g\",\"features\":[1]}",
     DC_ERROR_INVALID_FORMAT},
    {"wrong roles container",
     "{\"id\":\"1\",\"name\":\"g\",\"roles\":{}}",
     DC_ERROR_INVALID_FORMAT},
    {"malformed role child",
     "{\"id\":\"1\",\"name\":\"g\",\"roles\":[{}]}",
     DC_ERROR_NOT_FOUND},
    {"int maximum",
     "{\"id\":\"1\",\"name\":\"g\",\"afk_timeout\":2147483647}",
     DC_OK},
    {"int overflow",
     "{\"id\":\"1\",\"name\":\"g\",\"afk_timeout\":2147483648}",
     DC_ERROR_INVALID_FORMAT},
    {"negative bit field",
     "{\"id\":\"1\",\"name\":\"g\",\"system_channel_flags\":-1}",
     DC_ERROR_INVALID_FORMAT}
};

static const parser_case_t member_cases[] = {
    {"null root", "null", DC_ERROR_INVALID_FORMAT},
    {"array root", "[]", DC_ERROR_INVALID_FORMAT},
    {"empty partial valid", "{}", DC_OK},
    {"null user valid", "{\"user\":null}", DC_OK},
    {"wrong user container", "{\"user\":[]}", DC_ERROR_INVALID_FORMAT},
    {"malformed user child", "{\"user\":{}}", DC_ERROR_NOT_FOUND},
    {"null roles", "{\"roles\":null}", DC_ERROR_INVALID_FORMAT},
    {"wrong roles container", "{\"roles\":{}}", DC_ERROR_INVALID_FORMAT},
    {"wrong role scalar", "{\"roles\":[1]}", DC_ERROR_INVALID_FORMAT},
    {"malformed joined timestamp",
     "{\"joined_at\":\"not-a-timestamp\"}", DC_ERROR_INVALID_FORMAT},
    {"wrong joined scalar", "{\"joined_at\":7}",
     DC_ERROR_INVALID_FORMAT},
    {"uint32 flags boundary", "{\"flags\":4294967295}", DC_OK},
    {"uint32 flags overflow", "{\"flags\":4294967296}",
     DC_ERROR_INVALID_FORMAT},
    {"permission boundary",
     "{\"permissions\":\"18446744073709551615\"}", DC_OK},
    {"representative partial",
     "{\"user\":{\"id\":\"2\",\"username\":\"member\"},"
     "\"nick\":null,\"roles\":[\"3\",\"4\"],"
     "\"joined_at\":\"2026-01-02T03:04:05Z\","
     "\"deaf\":false,\"mute\":true,\"pending\":false}", DC_OK}
};

static const parser_case_t role_cases[] = {
    {"null root", "null", DC_ERROR_INVALID_FORMAT},
    {"array root", "[]", DC_ERROR_INVALID_FORMAT},
    {"missing id", "{}", DC_ERROR_NOT_FOUND},
    {"missing name", "{\"id\":\"1\"}", DC_ERROR_NOT_FOUND},
    {"numeric id", "{\"id\":1,\"name\":\"r\"}",
     DC_ERROR_INVALID_FORMAT},
    {"minimal valid", "{\"id\":\"1\",\"name\":\"r\"}", DC_OK},
    {"uint32 color and flags boundary",
     "{\"id\":\"1\",\"name\":\"r\",\"color\":4294967295,"
     "\"flags\":4294967295}", DC_OK},
    {"color overflow",
     "{\"id\":\"1\",\"name\":\"r\",\"color\":4294967296}",
     DC_ERROR_INVALID_FORMAT},
    {"position minimum",
     "{\"id\":\"1\",\"name\":\"r\",\"position\":-2147483648}",
     DC_OK},
    {"position overflow",
     "{\"id\":\"1\",\"name\":\"r\",\"position\":2147483648}",
     DC_ERROR_INVALID_FORMAT},
    {"wrong tags container",
     "{\"id\":\"1\",\"name\":\"r\",\"tags\":[]}",
     DC_ERROR_INVALID_FORMAT},
    {"forward tag fields",
     "{\"id\":\"1\",\"name\":\"r\",\"tags\":{"
     "\"premium_subscriber\":null,\"available_for_purchase\":false}}",
     DC_OK},
    {"permission boundary",
     "{\"id\":\"1\",\"name\":\"r\","
     "\"permissions\":\"18446744073709551615\"}", DC_OK}
};

static const parser_case_t channel_cases[] = {
    {"null root", "null", DC_ERROR_INVALID_FORMAT},
    {"array root", "[]", DC_ERROR_INVALID_FORMAT},
    {"missing id", "{}", DC_ERROR_NOT_FOUND},
    {"missing type", "{\"id\":\"1\"}", DC_ERROR_NOT_FOUND},
    {"numeric id", "{\"id\":1,\"type\":0}", DC_ERROR_INVALID_FORMAT},
    {"wrong type scalar", "{\"id\":\"1\",\"type\":\"0\"}",
     DC_ERROR_INVALID_FORMAT},
    {"minimal valid", "{\"id\":\"1\",\"type\":0}", DC_OK},
    {"forward channel type", "{\"id\":\"1\",\"type\":999}", DC_OK},
    {"type int maximum",
     "{\"id\":\"1\",\"type\":2147483647}", DC_OK},
    {"type int overflow", "{\"id\":\"1\",\"type\":2147483648}",
     DC_ERROR_INVALID_FORMAT},
    {"flags boundary",
     "{\"id\":\"1\",\"type\":0,\"flags\":4294967295}", DC_OK},
    {"flags overflow",
     "{\"id\":\"1\",\"type\":0,\"flags\":4294967296}",
     DC_ERROR_INVALID_FORMAT},
    {"wrong overwrite container",
     "{\"id\":\"1\",\"type\":0,\"permission_overwrites\":{}}",
     DC_ERROR_INVALID_FORMAT},
    {"malformed overwrite child",
     "{\"id\":\"1\",\"type\":0,\"permission_overwrites\":[{}]}",
     DC_ERROR_NOT_FOUND},
    {"malformed thread metadata",
     "{\"id\":\"1\",\"type\":11,\"thread_metadata\":{}}",
     DC_ERROR_NOT_FOUND},
    {"invalid pin timestamp",
     "{\"id\":\"1\",\"type\":0,"
     "\"last_pin_timestamp\":\"invalid\"}", DC_ERROR_INVALID_FORMAT},
    {"representative future fields",
     "{\"id\":\"18446744073709551615\",\"type\":999,"
     "\"name\":\"future\",\"future_channel_field\":true}", DC_OK}
};

#define MINIMAL_MESSAGE_JSON                                                   \
    "{\"id\":\"1\",\"channel_id\":\"2\",\"author\":{"                \
    "\"id\":\"3\",\"username\":\"user\"},"                           \
    "\"timestamp\":\"2026-01-02T03:04:05Z\"}"

static const parser_case_t message_cases[] = {
    {"null root", "null", DC_ERROR_INVALID_FORMAT},
    {"array root", "[]", DC_ERROR_INVALID_FORMAT},
    {"missing id", "{}", DC_ERROR_NOT_FOUND},
    {"missing channel",
     "{\"id\":\"1\"}", DC_ERROR_NOT_FOUND},
    {"missing author",
     "{\"id\":\"1\",\"channel_id\":\"2\"}", DC_ERROR_NOT_FOUND},
    {"null author",
     "{\"id\":\"1\",\"channel_id\":\"2\",\"author\":null}",
     DC_ERROR_INVALID_FORMAT},
    {"wrong author container",
     "{\"id\":\"1\",\"channel_id\":\"2\",\"author\":[]}",
     DC_ERROR_INVALID_FORMAT},
    {"missing timestamp",
     "{\"id\":\"1\",\"channel_id\":\"2\","
     "\"author\":{\"id\":\"3\",\"username\":\"u\"}}",
     DC_ERROR_NOT_FOUND},
    {"wrong timestamp scalar",
     "{\"id\":\"1\",\"channel_id\":\"2\","
     "\"author\":{\"id\":\"3\",\"username\":\"u\"},"
     "\"timestamp\":7}", DC_ERROR_INVALID_FORMAT},
    {"malformed timestamp",
     "{\"id\":\"1\",\"channel_id\":\"2\","
     "\"author\":{\"id\":\"3\",\"username\":\"u\"},"
     "\"timestamp\":\"invalid\"}", DC_ERROR_INVALID_FORMAT},
    {"minimal valid", MINIMAL_MESSAGE_JSON, DC_OK},
    {"forward message type",
     "{\"id\":\"1\",\"channel_id\":\"2\","
     "\"author\":{\"id\":\"3\",\"username\":\"u\"},"
     "\"timestamp\":\"2026-01-02T03:04:05Z\",\"type\":999}", DC_OK},
    {"flags boundary",
     "{\"id\":\"1\",\"channel_id\":\"2\","
     "\"author\":{\"id\":\"3\",\"username\":\"u\"},"
     "\"timestamp\":\"2026-01-02T03:04:05Z\","
     "\"flags\":4294967295}", DC_OK},
    {"flags overflow",
     "{\"id\":\"1\",\"channel_id\":\"2\","
     "\"author\":{\"id\":\"3\",\"username\":\"u\"},"
     "\"timestamp\":\"2026-01-02T03:04:05Z\","
     "\"flags\":4294967296}", DC_ERROR_INVALID_FORMAT},
    {"wrong components container",
     "{\"id\":\"1\",\"channel_id\":\"2\","
     "\"author\":{\"id\":\"3\",\"username\":\"u\"},"
     "\"timestamp\":\"2026-01-02T03:04:05Z\",\"components\":{}}",
     DC_ERROR_INVALID_FORMAT},
    {"malformed component child",
     "{\"id\":\"1\",\"channel_id\":\"2\","
     "\"author\":{\"id\":\"3\",\"username\":\"u\"},"
     "\"timestamp\":\"2026-01-02T03:04:05Z\",\"components\":[{}]}",
     DC_ERROR_NOT_FOUND},
    {"malformed attachment child",
     "{\"id\":\"1\",\"channel_id\":\"2\","
     "\"author\":{\"id\":\"3\",\"username\":\"u\"},"
     "\"timestamp\":\"2026-01-02T03:04:05Z\",\"attachments\":[{}]}",
     DC_ERROR_NOT_FOUND}
};

static const parser_case_t component_cases[] = {
    {"null root", "null", DC_ERROR_INVALID_FORMAT},
    {"array root", "[]", DC_ERROR_INVALID_FORMAT},
    {"missing type", "{}", DC_ERROR_NOT_FOUND},
    {"null type", "{\"type\":null}", DC_ERROR_NOT_FOUND},
    {"wrong type scalar", "{\"type\":\"2\"}",
     DC_ERROR_INVALID_FORMAT},
    {"minimal valid", "{\"type\":2}", DC_OK},
    {"component_type alias", "{\"component_type\":2}", DC_OK},
    {"matching aliases", "{\"type\":2,\"component_type\":2}", DC_OK},
    {"conflicting aliases", "{\"type\":2,\"component_type\":3}",
     DC_ERROR_INVALID_FORMAT},
    {"forward component type", "{\"type\":999}", DC_OK},
    {"type int maximum", "{\"type\":2147483647}", DC_OK},
    {"type int overflow", "{\"type\":2147483648}",
     DC_ERROR_INVALID_FORMAT},
    {"id int minimum", "{\"type\":2,\"id\":-2147483648}", DC_OK},
    {"id int overflow", "{\"type\":2,\"id\":2147483648}",
     DC_ERROR_INVALID_FORMAT},
    {"wrong options container", "{\"type\":3,\"options\":{}}",
     DC_ERROR_INVALID_FORMAT},
    {"malformed option child", "{\"type\":3,\"options\":[{}]}",
     DC_ERROR_NOT_FOUND},
    {"wrong children container", "{\"type\":1,\"components\":{}}",
     DC_ERROR_INVALID_FORMAT},
    {"malformed child component", "{\"type\":1,\"components\":[{}]}",
     DC_ERROR_NOT_FOUND},
    {"boolean response value", "{\"type\":22,\"value\":true}", DC_OK},
    {"string response value", "{\"type\":18,\"value\":\"answer\"}",
     DC_OK},
    {"wrong response value", "{\"type\":18,\"value\":7}",
     DC_ERROR_INVALID_FORMAT},
    {"unknown future field", "{\"type\":999,\"future\":{}}", DC_OK}
};

static const parser_case_t thread_member_cases[] = {
    {"null root", "null", DC_ERROR_INVALID_FORMAT},
    {"array root", "[]", DC_ERROR_INVALID_FORMAT},
    {"missing timestamp", "{}", DC_ERROR_NOT_FOUND},
    {"missing flags",
     "{\"join_timestamp\":\"2026-01-02T03:04:05Z\"}",
     DC_ERROR_NOT_FOUND},
    {"numeric id",
     "{\"id\":1,\"join_timestamp\":\"2026-01-02T03:04:05Z\","
     "\"flags\":0}", DC_ERROR_INVALID_FORMAT},
    {"wrong timestamp scalar", "{\"join_timestamp\":7,\"flags\":0}",
     DC_ERROR_INVALID_FORMAT},
    {"malformed timestamp",
     "{\"join_timestamp\":\"invalid\",\"flags\":0}",
     DC_ERROR_INVALID_FORMAT},
    {"flags boundary",
     "{\"id\":\"1\",\"user_id\":\"2\","
     "\"join_timestamp\":\"2026-01-02T03:04:05Z\","
     "\"flags\":4294967295}", DC_OK},
    {"flags overflow",
     "{\"join_timestamp\":\"2026-01-02T03:04:05Z\","
     "\"flags\":4294967296}", DC_ERROR_INVALID_FORMAT},
    {"representative valid",
     "{\"id\":\"1\",\"user_id\":\"2\","
     "\"join_timestamp\":\"2026-01-02T03:04:05Z\",\"flags\":0}",
     DC_OK}
};

static const parser_case_t voice_cases[] = {
    {"null root", "null", DC_ERROR_INVALID_FORMAT},
    {"array root", "[]", DC_ERROR_INVALID_FORMAT},
    {"missing channel", "{}", DC_ERROR_NOT_FOUND},
    {"missing user", "{\"channel_id\":\"1\"}", DC_ERROR_NOT_FOUND},
    {"numeric channel", "{\"channel_id\":1,\"user_id\":\"2\"}",
     DC_ERROR_INVALID_FORMAT},
    {"null channel", "{\"channel_id\":null,\"user_id\":\"2\"}",
     DC_ERROR_INVALID_FORMAT},
    {"wrong bool scalar",
     "{\"channel_id\":\"1\",\"user_id\":\"2\",\"deaf\":1}",
     DC_ERROR_INVALID_FORMAT},
    {"wrong request timestamp scalar",
     "{\"channel_id\":\"1\",\"user_id\":\"2\","
     "\"request_to_speak_timestamp\":7}", DC_ERROR_INVALID_FORMAT},
    {"minimal valid", "{\"channel_id\":\"1\",\"user_id\":\"2\"}",
     DC_OK},
    {"max ids",
     "{\"channel_id\":\"18446744073709551615\","
     "\"user_id\":\"18446744073709551615\",\"self_mute\":true}",
     DC_OK}
};

static const parser_case_t presence_cases[] = {
    {"null root", "null", DC_ERROR_INVALID_FORMAT},
    {"array root", "[]", DC_ERROR_INVALID_FORMAT},
    {"empty partial valid", "{}", DC_OK},
    {"wrong status scalar", "{\"status\":1}", DC_ERROR_INVALID_FORMAT},
    {"forward status string", "{\"status\":\"future_status\"}", DC_OK},
    {"wrong activities container", "{\"activities\":{}}",
     DC_ERROR_INVALID_FORMAT},
    {"wrong client status container", "{\"client_status\":[]}",
     DC_ERROR_INVALID_FORMAT},
    {"malformed user id", "{\"user\":{\"id\":1}}",
     DC_ERROR_INVALID_FORMAT},
    {"representative valid",
     "{\"user\":{\"id\":\"2\"},\"status\":\"dnd\","
     "\"activities\":[{\"name\":\"Testing\",\"type\":99}],"
     "\"client_status\":{\"desktop\":\"dnd\"}}", DC_OK}
};

#define MINIMAL_ATTACHMENT_JSON                                                \
    "{\"id\":\"1\",\"filename\":\"f\",\"size\":0,"                 \
    "\"url\":\"https://cdn.example/f\",\"proxy_url\":\"https://p/f\"}"

static const parser_case_t attachment_cases[] = {
    {"null root", "null", DC_ERROR_INVALID_FORMAT},
    {"array root", "[]", DC_ERROR_INVALID_FORMAT},
    {"missing id", "{}", DC_ERROR_NOT_FOUND},
    {"missing filename", "{\"id\":\"1\"}", DC_ERROR_NOT_FOUND},
    {"missing size", "{\"id\":\"1\",\"filename\":\"f\"}",
     DC_ERROR_NOT_FOUND},
    {"numeric id",
     "{\"id\":1,\"filename\":\"f\",\"size\":0,\"url\":\"u\","
     "\"proxy_url\":\"p\"}", DC_ERROR_INVALID_FORMAT},
    {"wrong size scalar",
     "{\"id\":\"1\",\"filename\":\"f\",\"size\":\"0\","
     "\"url\":\"u\",\"proxy_url\":\"p\"}", DC_ERROR_INVALID_FORMAT},
    {"minimal valid", MINIMAL_ATTACHMENT_JSON, DC_OK},
    {"size maximum",
     "{\"id\":\"1\",\"filename\":\"f\","
     "\"size\":9223372036854775807,\"url\":\"u\",\"proxy_url\":\"p\"}",
     DC_OK},
    {"negative height",
     "{\"id\":\"1\",\"filename\":\"f\",\"size\":0,"
     "\"url\":\"u\",\"proxy_url\":\"p\",\"height\":-1}",
     DC_ERROR_INVALID_FORMAT},
    {"wrong width scalar",
     "{\"id\":\"1\",\"filename\":\"f\",\"size\":0,"
     "\"url\":\"u\",\"proxy_url\":\"p\",\"width\":\"1\"}",
     DC_ERROR_INVALID_FORMAT},
    {"wrong ephemeral scalar",
     "{\"id\":\"1\",\"filename\":\"f\",\"size\":0,"
     "\"url\":\"u\",\"proxy_url\":\"p\",\"ephemeral\":1}",
     DC_ERROR_INVALID_FORMAT},
    {"nullable image dimensions",
     "{\"id\":\"1\",\"filename\":\"f\",\"size\":0,"
     "\"url\":\"u\",\"proxy_url\":\"p\","
     "\"height\":null,\"width\":null}", DC_OK}
};

static const parser_case_t embed_cases[] = {
    {"null root", "null", DC_ERROR_INVALID_FORMAT},
    {"array root", "[]", DC_ERROR_INVALID_FORMAT},
    {"empty embed valid", "{}", DC_OK},
    {"null nullable strings",
     "{\"title\":null,\"description\":null,\"timestamp\":null}", DC_OK},
    {"wrong title scalar", "{\"title\":1}", DC_ERROR_INVALID_FORMAT},
    {"color int maximum", "{\"color\":2147483647}", DC_OK},
    {"wrong color scalar", "{\"color\":\"1\"}",
     DC_ERROR_INVALID_FORMAT},
    {"wrong footer container", "{\"footer\":[]}",
     DC_ERROR_INVALID_FORMAT},
    {"malformed footer child", "{\"footer\":{}}", DC_ERROR_NOT_FOUND},
    {"wrong image container", "{\"image\":[]}",
     DC_ERROR_INVALID_FORMAT},
    {"malformed image child", "{\"image\":{}}", DC_ERROR_NOT_FOUND},
    {"wrong fields container", "{\"fields\":{}}",
     DC_ERROR_INVALID_FORMAT},
    {"wrong field child", "{\"fields\":[1]}",
     DC_ERROR_INVALID_FORMAT},
    {"malformed field child", "{\"fields\":[{\"name\":\"n\"}]}",
     DC_ERROR_NOT_FOUND},
    {"representative valid",
     "{\"title\":\"Title\",\"description\":\"Body\","
     "\"color\":16711935,\"footer\":{\"text\":\"footer\"},"
     "\"image\":{\"url\":\"https://example/image.png\","
     "\"height\":64,\"width\":128},"
     "\"fields\":[{\"name\":\"n\",\"value\":\"v\","
     "\"inline\":true}]}", DC_OK}
};

static const parser_case_t mention_cases[] = {
    {"null root", "null", DC_ERROR_INVALID_FORMAT},
    {"array root", "[]", DC_ERROR_INVALID_FORMAT},
    {"missing user id", "{}", DC_ERROR_NOT_FOUND},
    {"missing username", "{\"id\":\"1\"}", DC_ERROR_NOT_FOUND},
    {"numeric id", "{\"id\":1,\"username\":\"u\"}",
     DC_ERROR_INVALID_FORMAT},
    {"minimal mention", "{\"id\":\"1\",\"username\":\"u\"}", DC_OK},
    {"malformed member roles",
     "{\"id\":\"1\",\"username\":\"u\","
     "\"member\":{\"roles\":[1]}}", DC_ERROR_INVALID_FORMAT},
    {"representative mention",
     "{\"id\":\"1\",\"username\":\"u\","
     "\"member\":{\"nick\":\"nick\",\"roles\":[\"2\"],"
     "\"joined_at\":\"2026-01-02T03:04:05Z\"}}", DC_OK}
};

static void test_model_parser_matrices(void) {
    run_parser_cases("user public", parse_user_public, user_cases,
                     ARRAY_COUNT(user_cases));
    run_parser_cases("user value", parse_user_value, user_cases,
                     ARRAY_COUNT(user_cases));
    run_parser_cases("guild public", parse_guild_public, guild_cases,
                     ARRAY_COUNT(guild_cases));
    run_parser_cases("guild value", parse_guild_value, guild_cases,
                     ARRAY_COUNT(guild_cases));
    run_parser_cases("member public", parse_member_public, member_cases,
                     ARRAY_COUNT(member_cases));
    run_parser_cases("member value", parse_member_value, member_cases,
                     ARRAY_COUNT(member_cases));
    run_parser_cases("role public", parse_role_public, role_cases,
                     ARRAY_COUNT(role_cases));
    run_parser_cases("role value", parse_role_value, role_cases,
                     ARRAY_COUNT(role_cases));
    run_parser_cases("channel public", parse_channel_public, channel_cases,
                     ARRAY_COUNT(channel_cases));
    run_parser_cases("channel value", parse_channel_value, channel_cases,
                     ARRAY_COUNT(channel_cases));
    run_parser_cases("message public", parse_message_public, message_cases,
                     ARRAY_COUNT(message_cases));
    run_parser_cases("message value", parse_message_value, message_cases,
                     ARRAY_COUNT(message_cases));
    run_parser_cases("component value", parse_component_value,
                     component_cases, ARRAY_COUNT(component_cases));
    run_parser_cases("thread member value", parse_thread_member_value,
                     thread_member_cases, ARRAY_COUNT(thread_member_cases));
    run_parser_cases("voice value", parse_voice_value, voice_cases,
                     ARRAY_COUNT(voice_cases));
    run_parser_cases("presence value", parse_presence_value, presence_cases,
                     ARRAY_COUNT(presence_cases));
    run_parser_cases("attachment value", parse_attachment_value,
                     attachment_cases, ARRAY_COUNT(attachment_cases));
    run_parser_cases("embed value", parse_embed_value, embed_cases,
                     ARRAY_COUNT(embed_cases));
    run_parser_cases("mention value", parse_mention_value, mention_cases,
                     ARRAY_COUNT(mention_cases));
}

#undef MINIMAL_ATTACHMENT_JSON
#undef MINIMAL_MESSAGE_JSON

static const parser_case_t ready_gateway_cases[] = {
    {"null root", "null", DC_ERROR_INVALID_FORMAT},
    {"array root", "[]", DC_ERROR_INVALID_FORMAT},
    {"missing version", "{}", DC_ERROR_NOT_FOUND},
    {"null version", "{\"v\":null}", DC_ERROR_INVALID_FORMAT},
    {"wrong version scalar", "{\"v\":\"10\"}",
     DC_ERROR_INVALID_FORMAT},
    {"missing session", "{\"v\":10}", DC_ERROR_NOT_FOUND},
    {"missing resume URL", "{\"v\":10,\"session_id\":\"s\"}",
     DC_ERROR_NOT_FOUND},
    {"minimal valid",
     "{\"v\":10,\"session_id\":\"s\",\"resume_gateway_url\":\"wss://r\"}",
     DC_OK},
    {"forward Gateway version",
     "{\"v\":11,\"session_id\":\"s\",\"resume_gateway_url\":\"wss://r\"}",
     DC_OK},
    {"null user",
     "{\"v\":10,\"user\":null,\"session_id\":\"s\","
     "\"resume_gateway_url\":\"wss://r\"}", DC_ERROR_INVALID_FORMAT},
    {"wrong user container",
     "{\"v\":10,\"user\":[],\"session_id\":\"s\","
     "\"resume_gateway_url\":\"wss://r\"}", DC_ERROR_INVALID_FORMAT},
    {"malformed guild child",
     "{\"v\":10,\"guilds\":[{}],\"session_id\":\"s\","
     "\"resume_gateway_url\":\"wss://r\"}", DC_ERROR_NOT_FOUND},
    {"wrong guild child",
     "{\"v\":10,\"guilds\":[1],\"session_id\":\"s\","
     "\"resume_gateway_url\":\"wss://r\"}", DC_ERROR_INVALID_FORMAT},
    {"malformed application child",
     "{\"v\":10,\"application\":{},\"session_id\":\"s\","
     "\"resume_gateway_url\":\"wss://r\"}", DC_ERROR_INVALID_FORMAT},
    {"representative valid",
     "{\"v\":10,\"user\":{\"id\":\"1\",\"username\":\"bot\"},"
     "\"guilds\":[{\"id\":\"2\",\"unavailable\":true}],"
     "\"session_id\":\"session\",\"resume_gateway_url\":\"wss://r\","
     "\"shard\":[0,2147483647],\"application\":{\"id\":\"3\"}}",
     DC_OK}
};

static const parser_case_t guild_create_gateway_cases[] = {
    {"null root", "null", DC_ERROR_INVALID_FORMAT},
    {"array root", "[]", DC_ERROR_INVALID_FORMAT},
    {"missing guild id", "{}", DC_ERROR_NOT_FOUND},
    {"missing guild name", "{\"id\":\"1\"}", DC_ERROR_NOT_FOUND},
    {"minimal valid", "{\"id\":\"1\",\"name\":\"guild\"}", DC_OK},
    {"wrong joined scalar",
     "{\"id\":\"1\",\"name\":\"guild\",\"joined_at\":7}",
     DC_ERROR_INVALID_FORMAT},
    {"wrong large scalar",
     "{\"id\":\"1\",\"name\":\"guild\",\"large\":1}",
     DC_ERROR_INVALID_FORMAT},
    {"member count int maximum",
     "{\"id\":\"1\",\"name\":\"guild\","
     "\"member_count\":2147483647}", DC_OK},
    {"wrong member child",
     "{\"id\":\"1\",\"name\":\"guild\",\"members\":[[]]}",
     DC_ERROR_INVALID_FORMAT},
    {"malformed channel child",
     "{\"id\":\"1\",\"name\":\"guild\",\"channels\":[{}]}",
     DC_ERROR_NOT_FOUND},
    {"malformed thread child",
     "{\"id\":\"1\",\"name\":\"guild\",\"threads\":[{}]}",
     DC_ERROR_NOT_FOUND},
    {"malformed voice child",
     "{\"id\":\"1\",\"name\":\"guild\",\"voice_states\":[{}]}",
     DC_ERROR_NOT_FOUND},
    {"wrong presence child",
     "{\"id\":\"1\",\"name\":\"guild\",\"presences\":[[]]}",
     DC_ERROR_INVALID_FORMAT},
    {"representative valid",
     "{\"id\":\"1\",\"name\":\"guild\","
     "\"joined_at\":\"2026-01-02T03:04:05Z\",\"large\":false,"
     "\"unavailable\":false,\"member_count\":1,"
     "\"members\":[{\"user\":{\"id\":\"2\",\"username\":\"u\"},"
     "\"roles\":[\"3\"]}],"
     "\"channels\":[{\"id\":\"4\",\"type\":0}],"
     "\"threads\":[{\"id\":\"5\",\"type\":11}],"
     "\"voice_states\":[{\"channel_id\":\"4\",\"user_id\":\"2\"}],"
     "\"presences\":[{\"user\":{\"id\":\"2\"},"
     "\"status\":\"online\"}]}", DC_OK}
};

#define GATEWAY_MESSAGE_JSON                                                   \
    "{\"id\":\"1\",\"channel_id\":\"2\",\"author\":{"                \
    "\"id\":\"3\",\"username\":\"user\"},"                           \
    "\"timestamp\":\"2026-01-02T03:04:05Z\"}"

static const parser_case_t full_message_gateway_cases[] = {
    {"minimal valid", GATEWAY_MESSAGE_JSON, DC_OK},
    {"valid guild context",
     "{\"id\":\"1\",\"channel_id\":\"2\",\"guild_id\":\"4\","
     "\"author\":{\"id\":\"3\",\"username\":\"user\"},"
     "\"timestamp\":\"2026-01-02T03:04:05Z\"}", DC_OK},
    {"numeric guild id",
     "{\"id\":\"1\",\"channel_id\":\"2\",\"guild_id\":4,"
     "\"author\":{\"id\":\"3\",\"username\":\"user\"},"
     "\"timestamp\":\"2026-01-02T03:04:05Z\"}",
     DC_ERROR_INVALID_FORMAT},
    {"wrong member container",
     "{\"id\":\"1\",\"channel_id\":\"2\",\"member\":[],"
     "\"author\":{\"id\":\"3\",\"username\":\"user\"},"
     "\"timestamp\":\"2026-01-02T03:04:05Z\"}",
     DC_ERROR_INVALID_FORMAT},
    {"valid member partial",
     "{\"id\":\"1\",\"channel_id\":\"2\",\"guild_id\":\"4\","
     "\"member\":{\"nick\":\"member\",\"roles\":[\"5\"]},"
     "\"author\":{\"id\":\"3\",\"username\":\"user\"},"
     "\"timestamp\":\"2026-01-02T03:04:05Z\"}", DC_OK}
};

static const parser_case_t message_update_gateway_cases[] = {
    {"null root", "null", DC_ERROR_INVALID_FORMAT},
    {"array root", "[]", DC_ERROR_INVALID_FORMAT},
    {"missing id", "{}", DC_ERROR_NOT_FOUND},
    {"missing channel", "{\"id\":\"1\"}", DC_ERROR_NOT_FOUND},
    {"numeric id", "{\"id\":1,\"channel_id\":\"2\"}",
     DC_ERROR_INVALID_FORMAT},
    {"minimal valid", "{\"id\":\"1\",\"channel_id\":\"2\"}", DC_OK},
    {"null content",
     "{\"id\":\"1\",\"channel_id\":\"2\",\"content\":null}",
     DC_ERROR_INVALID_FORMAT},
    {"wrong content scalar",
     "{\"id\":\"1\",\"channel_id\":\"2\",\"content\":1}",
     DC_ERROR_INVALID_FORMAT},
    {"malformed timestamp",
     "{\"id\":\"1\",\"channel_id\":\"2\","
     "\"timestamp\":\"invalid\"}", DC_ERROR_INVALID_FORMAT},
    {"null edited timestamp",
     "{\"id\":\"1\",\"channel_id\":\"2\","
     "\"edited_timestamp\":null}", DC_OK},
    {"wrong author container",
     "{\"id\":\"1\",\"channel_id\":\"2\",\"author\":[]}",
     DC_ERROR_INVALID_FORMAT},
    {"wrong member container",
     "{\"id\":\"1\",\"channel_id\":\"2\",\"member\":[]}",
     DC_ERROR_INVALID_FORMAT},
    {"forward message type",
     "{\"id\":\"1\",\"channel_id\":\"2\",\"type\":999}", DC_OK},
    {"type int overflow",
     "{\"id\":\"1\",\"channel_id\":\"2\",\"type\":2147483648}",
     DC_ERROR_INVALID_FORMAT},
    {"flags boundary",
     "{\"id\":\"1\",\"channel_id\":\"2\",\"flags\":4294967295}",
     DC_OK},
    {"flags overflow",
     "{\"id\":\"1\",\"channel_id\":\"2\",\"flags\":4294967296}",
     DC_ERROR_INVALID_FORMAT},
    {"representative valid",
     "{\"id\":\"1\",\"channel_id\":\"2\",\"guild_id\":\"4\","
     "\"author\":{\"id\":\"3\",\"username\":\"user\"},"
     "\"content\":\"edited\","
     "\"timestamp\":\"2026-01-02T03:04:05Z\","
     "\"edited_timestamp\":null,\"tts\":false,\"pinned\":true}", DC_OK}
};

static const parser_case_t message_delete_gateway_cases[] = {
    {"null root", "null", DC_ERROR_INVALID_FORMAT},
    {"array root", "[]", DC_ERROR_INVALID_FORMAT},
    {"missing id", "{}", DC_ERROR_NOT_FOUND},
    {"missing channel", "{\"id\":\"1\"}", DC_ERROR_NOT_FOUND},
    {"numeric id", "{\"id\":1,\"channel_id\":\"2\"}",
     DC_ERROR_INVALID_FORMAT},
    {"numeric guild",
     "{\"id\":\"1\",\"channel_id\":\"2\",\"guild_id\":3}",
     DC_ERROR_INVALID_FORMAT},
    {"minimal valid", "{\"id\":\"1\",\"channel_id\":\"2\"}", DC_OK},
    {"max identifiers",
     "{\"id\":\"18446744073709551615\","
     "\"channel_id\":\"18446744073709551615\","
     "\"guild_id\":\"18446744073709551615\"}", DC_OK}
};

static const parser_case_t guild_delete_gateway_cases[] = {
    {"null root", "null", DC_ERROR_INVALID_FORMAT},
    {"array root", "[]", DC_ERROR_INVALID_FORMAT},
    {"missing id", "{}", DC_ERROR_NOT_FOUND},
    {"numeric id", "{\"id\":1}", DC_ERROR_INVALID_FORMAT},
    {"null unavailable", "{\"id\":\"1\",\"unavailable\":null}",
     DC_ERROR_INVALID_FORMAT},
    {"wrong unavailable scalar",
     "{\"id\":\"1\",\"unavailable\":1}", DC_ERROR_INVALID_FORMAT},
    {"minimal valid", "{\"id\":\"1\"}", DC_OK},
    {"representative unavailable",
     "{\"id\":\"18446744073709551615\",\"unavailable\":true,"
     "\"future_delete_field\":99}", DC_OK}
};

static const parser_case_t bulk_delete_gateway_cases[] = {
    {"null root", "null", DC_ERROR_NOT_FOUND},
    {"array root", "[]", DC_ERROR_NOT_FOUND},
    {"missing ids", "{}", DC_ERROR_NOT_FOUND},
    {"wrong ids container", "{\"ids\":{},\"channel_id\":\"2\"}",
     DC_ERROR_INVALID_FORMAT},
    {"numeric id child", "{\"ids\":[1],\"channel_id\":\"2\"}",
     DC_ERROR_INVALID_FORMAT},
    {"missing channel", "{\"ids\":[\"1\"]}", DC_ERROR_NOT_FOUND},
    {"empty ids valid", "{\"ids\":[],\"channel_id\":\"2\"}", DC_OK},
    {"representative valid",
     "{\"ids\":[\"1\",\"18446744073709551615\"],"
     "\"channel_id\":\"2\",\"guild_id\":\"3\"}", DC_OK}
};

static const parser_case_t interaction_gateway_cases[] = {
    {"null root", "null", DC_ERROR_INVALID_FORMAT},
    {"array root", "[]", DC_ERROR_INVALID_FORMAT},
    {"missing id", "{}", DC_ERROR_NOT_FOUND},
    {"missing application",
     "{\"id\":\"1\"}", DC_ERROR_NOT_FOUND},
    {"missing type",
     "{\"id\":\"1\",\"application_id\":\"2\"}",
     DC_ERROR_NOT_FOUND},
    {"missing token",
     "{\"id\":\"1\",\"application_id\":\"2\",\"type\":2}",
     DC_ERROR_NOT_FOUND},
    {"missing version",
     "{\"id\":\"1\",\"application_id\":\"2\",\"type\":2,"
     "\"token\":\"t\"}", DC_ERROR_NOT_FOUND},
    {"minimal valid",
     "{\"id\":\"1\",\"application_id\":\"2\",\"type\":2,"
     "\"token\":\"t\",\"version\":1}", DC_OK},
    {"numeric snowflake",
     "{\"id\":1,\"application_id\":\"2\",\"type\":2,"
     "\"token\":\"t\",\"version\":1}", DC_ERROR_INVALID_FORMAT},
    {"wrong data container",
     "{\"id\":\"1\",\"application_id\":\"2\",\"type\":2,"
     "\"token\":\"t\",\"version\":1,\"data\":[]}",
     DC_ERROR_INVALID_FORMAT},
    {"wrong user container",
     "{\"id\":\"1\",\"application_id\":\"2\",\"type\":2,"
     "\"token\":\"t\",\"version\":1,\"user\":[]}",
     DC_ERROR_INVALID_FORMAT},
    {"wrong member container",
     "{\"id\":\"1\",\"application_id\":\"2\",\"type\":2,"
     "\"token\":\"t\",\"version\":1,\"member\":[]}",
     DC_ERROR_INVALID_FORMAT},
    {"wrong message container",
     "{\"id\":\"1\",\"application_id\":\"2\",\"type\":2,"
     "\"token\":\"t\",\"version\":1,\"message\":[]}",
     DC_ERROR_INVALID_FORMAT},
    {"component integer id boundary",
     "{\"id\":\"1\",\"application_id\":\"2\",\"type\":3,"
     "\"token\":\"t\",\"version\":1,"
     "\"data\":{\"id\":2147483647,\"custom_id\":\"button\","
     "\"component_type\":2}}", DC_OK},
    {"component integer id overflow",
     "{\"id\":\"1\",\"application_id\":\"2\",\"type\":3,"
     "\"token\":\"t\",\"version\":1,"
     "\"data\":{\"id\":2147483648}}", DC_ERROR_INVALID_FORMAT},
    {"forward interaction type and context",
     "{\"id\":\"1\",\"application_id\":\"2\",\"type\":999,"
     "\"token\":\"t\",\"version\":1,\"context\":999}", DC_OK},
    {"representative command",
     "{\"id\":\"1\",\"application_id\":\"2\",\"type\":2,"
     "\"channel_id\":\"3\",\"user\":{\"id\":\"4\","
     "\"username\":\"user\"},\"data\":{\"id\":\"5\","
     "\"name\":\"ping\",\"type\":1,\"options\":[]},"
     "\"token\":\"token\",\"version\":1,\"locale\":\"en-US\"}",
     DC_OK}
};

static const parser_case_t members_update_gateway_cases[] = {
    {"empty partial valid", "{}", DC_OK},
    {"null optional fields",
     "{\"guild_id\":null,\"id\":null,\"members\":null,"
     "\"removed_member_ids\":null}", DC_OK},
    {"numeric guild", "{\"guild_id\":1}", DC_ERROR_INVALID_FORMAT},
    {"wrong members container", "{\"members\":{}}",
     DC_ERROR_INVALID_FORMAT},
    {"malformed member child", "{\"members\":[{}]}",
     DC_ERROR_NOT_FOUND},
    {"wrong added members container", "{\"added_members\":{}}",
     DC_ERROR_INVALID_FORMAT},
    {"wrong removed container", "{\"removed_member_ids\":{}}",
     DC_ERROR_INVALID_FORMAT},
    {"numeric removed id", "{\"removed_member_ids\":[1]}",
     DC_ERROR_INVALID_FORMAT},
    {"representative delta",
     "{\"guild_id\":\"1\",\"id\":\"2\","
     "\"added_members\":[{\"id\":\"2\",\"user_id\":\"3\","
     "\"join_timestamp\":\"2026-01-02T03:04:05Z\",\"flags\":0}],"
     "\"removed_member_ids\":[\"4\"]}", DC_OK}
};

static const parser_case_t list_sync_gateway_cases[] = {
    {"empty partial valid", "{}", DC_OK},
    {"null optional fields",
     "{\"guild_id\":null,\"channel_ids\":null,\"threads\":null,"
     "\"members\":null}", DC_OK},
    {"numeric guild", "{\"guild_id\":1}", DC_ERROR_INVALID_FORMAT},
    {"wrong channel ids container", "{\"channel_ids\":{}}",
     DC_ERROR_INVALID_FORMAT},
    {"numeric channel id", "{\"channel_ids\":[1]}",
     DC_ERROR_INVALID_FORMAT},
    {"wrong threads container", "{\"threads\":{}}",
     DC_ERROR_INVALID_FORMAT},
    {"malformed thread child", "{\"threads\":[{}]}",
     DC_ERROR_NOT_FOUND},
    {"wrong members container", "{\"members\":{}}",
     DC_ERROR_INVALID_FORMAT},
    {"malformed member child", "{\"members\":[{}]}",
     DC_ERROR_NOT_FOUND},
    {"representative sync",
     "{\"guild_id\":\"1\",\"channel_ids\":[\"2\"],"
     "\"threads\":[{\"id\":\"3\",\"type\":11,\"name\":\"thread\"}],"
     "\"members\":[{\"id\":\"3\",\"user_id\":\"4\","
     "\"join_timestamp\":\"2026-01-02T03:04:05Z\",\"flags\":0}]}",
     DC_OK}
};

static void test_gateway_parser_matrices(void) {
    run_parser_cases("gateway READY", parse_ready_gateway,
                     ready_gateway_cases, ARRAY_COUNT(ready_gateway_cases));
    run_parser_cases("gateway GUILD_CREATE", parse_guild_create_gateway,
                     guild_create_gateway_cases,
                     ARRAY_COUNT(guild_create_gateway_cases));
    run_parser_cases("gateway GUILD_UPDATE", parse_guild_update_gateway,
                     guild_cases, ARRAY_COUNT(guild_cases));
    run_parser_cases("gateway GUILD_DELETE", parse_guild_delete_gateway,
                     guild_delete_gateway_cases,
                     ARRAY_COUNT(guild_delete_gateway_cases));
    run_parser_cases("gateway MESSAGE_CREATE", parse_message_create_gateway,
                     message_cases, ARRAY_COUNT(message_cases));
    run_parser_cases("gateway MESSAGE_CREATE full core",
                     parse_message_create_full_gateway, message_cases,
                     ARRAY_COUNT(message_cases));
    run_parser_cases("gateway MESSAGE_CREATE full context",
                     parse_message_create_full_gateway,
                     full_message_gateway_cases,
                     ARRAY_COUNT(full_message_gateway_cases));
    run_parser_cases("gateway MESSAGE_UPDATE", parse_message_update_gateway,
                     message_update_gateway_cases,
                     ARRAY_COUNT(message_update_gateway_cases));
    run_parser_cases("gateway MESSAGE_DELETE", parse_message_delete_gateway,
                     message_delete_gateway_cases,
                     ARRAY_COUNT(message_delete_gateway_cases));
    run_parser_cases("gateway MESSAGE_DELETE_BULK", parse_bulk_delete_gateway,
                     bulk_delete_gateway_cases,
                     ARRAY_COUNT(bulk_delete_gateway_cases));
    run_parser_cases("gateway INTERACTION_CREATE", parse_interaction_gateway,
                     interaction_gateway_cases,
                     ARRAY_COUNT(interaction_gateway_cases));
    run_parser_cases("gateway channel", parse_channel_gateway, channel_cases,
                     ARRAY_COUNT(channel_cases));
    run_parser_cases("gateway thread channel", parse_thread_channel_gateway,
                     channel_cases, ARRAY_COUNT(channel_cases));
    run_parser_cases("gateway thread member", parse_thread_member_gateway,
                     thread_member_cases, ARRAY_COUNT(thread_member_cases));
    run_parser_cases("gateway thread members update",
                     parse_members_update_gateway,
                     members_update_gateway_cases,
                     ARRAY_COUNT(members_update_gateway_cases));
    run_parser_cases("gateway thread list sync", parse_list_sync_gateway,
                     list_sync_gateway_cases,
                     ARRAY_COUNT(list_sync_gateway_cases));
}

#undef GATEWAY_MESSAGE_JSON

static void test_parser_pointer_guards(void) {
    dc_json_doc_t document = {0};
    dc_user_t user = {0};
    dc_guild_t guild = {0};
    dc_guild_member_t member = {0};
    dc_role_t role = {0};
    dc_channel_t channel = {0};
    dc_message_t message = {0};
    dc_component_t component = {0};
    dc_channel_thread_member_t thread_member = {0};
    dc_voice_state_t voice = {0};
    dc_presence_t presence = {0};
    dc_attachment_t attachment = {0};
    dc_embed_t embed = {0};
    dc_gateway_ready_t ready = {0};
    dc_gateway_guild_create_t guild_create = {0};
    dc_gateway_guild_delete_t guild_delete = {0};
    dc_gateway_message_create_t message_create = {0};
    dc_gateway_message_update_t message_update = {0};
    dc_gateway_message_delete_t message_delete = {0};
    dc_gateway_message_delete_bulk_t bulk_delete = {0};
    dc_interaction_t interaction = {0};
    dc_gateway_thread_members_update_t members_update = {0};
    dc_gateway_thread_list_sync_t list_sync = {0};

    CHECK(dc_json_parse("{}", &document) == DC_OK,
          "pointer-guard root parses");

#define CHECK_VALUE_GUARDS(function_name, output_pointer)                    \
    do {                                                                       \
        CHECK(function_name(NULL, output_pointer) == DC_ERROR_NULL_POINTER,   \
              #function_name " rejects null value");                         \
        CHECK(function_name(document.root, NULL) == DC_ERROR_NULL_POINTER,    \
              #function_name " rejects null output");                        \
    } while (0)

    CHECK_VALUE_GUARDS(dc_json_model_user_from_val, &user);
    CHECK_VALUE_GUARDS(dc_json_model_guild_from_val, &guild);
    CHECK_VALUE_GUARDS(dc_json_model_guild_member_from_val, &member);
    CHECK_VALUE_GUARDS(dc_json_model_role_from_val, &role);
    CHECK_VALUE_GUARDS(dc_json_model_channel_from_val, &channel);
    CHECK_VALUE_GUARDS(dc_json_model_message_from_val, &message);
    CHECK_VALUE_GUARDS(dc_json_model_component_from_val, &component);
    CHECK_VALUE_GUARDS(dc_json_model_thread_member_from_val, &thread_member);
    CHECK_VALUE_GUARDS(dc_json_model_voice_state_from_val, &voice);
    CHECK_VALUE_GUARDS(dc_json_model_presence_from_val, &presence);
    CHECK_VALUE_GUARDS(dc_json_model_attachment_from_val, &attachment);
    CHECK_VALUE_GUARDS(dc_json_model_embed_from_val, &embed);
    CHECK_VALUE_GUARDS(dc_json_model_mention_from_val, &member);

#undef CHECK_VALUE_GUARDS

#define CHECK_STRING_GUARDS(function_name, output_pointer)                   \
    do {                                                                       \
        CHECK(function_name(NULL, output_pointer) == DC_ERROR_NULL_POINTER,   \
              #function_name " rejects null JSON");                          \
        CHECK(function_name("{}", NULL) == DC_ERROR_NULL_POINTER,            \
              #function_name " rejects null output");                        \
    } while (0)

    CHECK_STRING_GUARDS(dc_user_from_json, &user);
    CHECK_STRING_GUARDS(dc_guild_from_json, &guild);
    CHECK_STRING_GUARDS(dc_guild_member_from_json, &member);
    CHECK_STRING_GUARDS(dc_role_from_json, &role);
    CHECK_STRING_GUARDS(dc_channel_from_json, &channel);
    CHECK_STRING_GUARDS(dc_message_from_json, &message);

    CHECK_STRING_GUARDS(dc_gateway_event_parse_ready, &ready);
    CHECK_STRING_GUARDS(dc_gateway_event_parse_guild_create, &guild_create);
    CHECK_STRING_GUARDS(dc_gateway_event_parse_guild_update, &guild);
    CHECK_STRING_GUARDS(dc_gateway_event_parse_guild_delete, &guild_delete);
    CHECK_STRING_GUARDS(dc_gateway_event_parse_message_create, &message);
    CHECK_STRING_GUARDS(dc_gateway_event_parse_message_create_full,
                        &message_create);
    CHECK_STRING_GUARDS(dc_gateway_event_parse_message_update, &message_update);
    CHECK_STRING_GUARDS(dc_gateway_event_parse_message_delete, &message_delete);
    CHECK_STRING_GUARDS(dc_gateway_event_parse_message_delete_bulk,
                        &bulk_delete);
    CHECK_STRING_GUARDS(dc_gateway_event_parse_interaction_create,
                        &interaction);
    CHECK_STRING_GUARDS(dc_gateway_event_parse_channel, &channel);
    CHECK_STRING_GUARDS(dc_gateway_event_parse_thread_channel, &channel);
    CHECK_STRING_GUARDS(dc_gateway_event_parse_thread_member, &thread_member);
    CHECK_STRING_GUARDS(dc_gateway_event_parse_thread_members_update,
                        &members_update);
    CHECK_STRING_GUARDS(dc_gateway_event_parse_thread_list_sync, &list_sync);

#undef CHECK_STRING_GUARDS

    dc_json_doc_free(&document);
    CHECK(document.doc == NULL && document.root == NULL,
          "pointer-guard document cleanup is clean");
}

static void test_forward_compatible_values(void) {
    parse_result_t result = parse_user_value(
        "{\"id\":\"18446744073709551615\",\"username\":\"u\","
        "\"flags\":4294967295,\"premium_type\":99}");
    CHECK(result.status == DC_OK, "forward user parses");
    CHECK(result.primary == UINT64_MAX, "forward user preserves max id");
    CHECK(result.secondary == UINT32_MAX, "forward user preserves flag bits");
    CHECK(result.enum_value == 99, "forward user preserves premium enum");

    result = parse_role_value(
        "{\"id\":\"1\",\"name\":\"role\","
        "\"permissions\":\"18446744073709551615\","
        "\"flags\":4294967295}");
    CHECK(result.status == DC_OK, "boundary role parses");
    CHECK(result.secondary == UINT64_MAX,
          "boundary role preserves all permission bits");

    result = parse_channel_value(
        "{\"id\":\"1\",\"type\":999,\"flags\":4294967295}");
    CHECK(result.status == DC_OK, "forward channel parses");
    CHECK(result.enum_value == 999, "forward channel preserves unknown type");
    CHECK(result.secondary == UINT32_MAX,
          "forward channel preserves supported flag width");

    result = parse_message_value(
        "{\"id\":\"1\",\"channel_id\":\"2\","
        "\"author\":{\"id\":\"3\",\"username\":\"u\"},"
        "\"timestamp\":\"2026-01-02T03:04:05Z\","
        "\"type\":999,\"flags\":4294967295}");
    CHECK(result.status == DC_OK, "forward message parses");
    CHECK(result.enum_value == 999, "forward message preserves unknown type");
    CHECK(result.secondary == UINT32_MAX,
          "forward message preserves supported flag width");

    result = parse_component_value("{\"type\":999,\"future\":true}");
    CHECK(result.status == DC_OK, "forward component parses");
    CHECK(result.enum_value == 999,
          "forward component preserves unknown component type");

    result = parse_interaction_gateway(
        "{\"id\":\"1\",\"application_id\":\"2\",\"type\":999,"
        "\"token\":\"token\",\"version\":1,\"context\":999}");
    CHECK(result.status == DC_OK, "forward interaction parses");
    CHECK(result.enum_value == 999,
          "forward interaction preserves unknown interaction type");
    CHECK(result.clean_first && result.clean_second,
          "forward interaction cleanup is repeatable");
}

static void test_repeated_deep_lifecycles(void) {
    static const char message_json[] =
        "{\"id\":\"1\",\"channel_id\":\"2\","
        "\"author\":{\"id\":\"3\",\"username\":\"user\"},"
        "\"content\":\"message\","
        "\"timestamp\":\"2026-01-02T03:04:05Z\","
        "\"components\":[{\"type\":1,\"components\":[{\"type\":2,"
        "\"custom_id\":\"button\",\"style\":1}]}],"
        "\"attachments\":[{\"id\":\"4\",\"filename\":\"f\","
        "\"size\":1,\"url\":\"u\",\"proxy_url\":\"p\"}],"
        "\"embeds\":[{\"title\":\"title\","
        "\"fields\":[{\"name\":\"n\",\"value\":\"v\"}]}]}";
    static const char interaction_json[] =
        "{\"id\":\"1\",\"application_id\":\"2\",\"type\":2,"
        "\"token\":\"token\",\"version\":1,"
        "\"user\":{\"id\":\"3\",\"username\":\"user\"},"
        "\"data\":{\"id\":\"4\",\"name\":\"command\",\"type\":1,"
        "\"options\":[{\"name\":\"value\",\"type\":3,"
        "\"value\":\"text\"}]}}";

    for (size_t iteration = 0; iteration < 64u; iteration++) {
        parse_result_t result = parse_message_value(message_json);
        CHECK_CASE(result.status == DC_OK, "deep lifecycle", "message",
                   "repeated parse succeeds", iteration);
        CHECK_CASE(result.clean_first && result.clean_second,
                   "deep lifecycle", "message", "repeated free is clean",
                   iteration);
        CHECK_CASE(result.count == (size_t)3, "deep lifecycle", "message",
                   "nested collections remain deterministic", iteration);

        result = parse_interaction_gateway(interaction_json);
        CHECK_CASE(result.status == DC_OK, "deep lifecycle", "interaction",
                   "repeated parse succeeds", iteration);
        CHECK_CASE(result.clean_first && result.clean_second,
                   "deep lifecycle", "interaction",
                   "repeated free is clean", iteration);
        CHECK_CASE(result.count == (size_t)2, "deep lifecycle", "interaction",
                   "nested presence flags remain deterministic", iteration);
    }
}

int main(void) {
    test_json_document_matrix();
    test_json_getter_matrix();
    test_parser_pointer_guards();
    test_model_parser_matrices();
    test_gateway_parser_matrices();
    test_forward_compatible_values();
    test_repeated_deep_lifecycles();

    printf("Parser matrix assertions: %zu, failures: %zu\n",
           assertion_count, failure_count);
    return failure_count == 0u ? 0 : 1;
}
