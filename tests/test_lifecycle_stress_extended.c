/**
 * @file test_lifecycle_stress_extended.c
 * @brief Deterministic ownership and lifecycle stress tests for public APIs.
 *
 * The loops deliberately aggregate their assertions.  This keeps CTest output
 * useful while still running thousands of repetitions and tens of thousands
 * of init/use/clear/free operations under sanitizers.
 */

#include "test_utils.h"

#include "client/dc_components_v2.h"
#include "client/dc_message_payload.h"
#include "core/dc_string.h"
#include "core/dc_vec.h"
#include "gw/dc_events.h"
#include "http/dc_http.h"
#include "http/dc_http_compliance.h"
#include "http/dc_multipart.h"
#include "http/dc_rest.h"
#include "json/dc_json.h"
#include "model/dc_attachment.h"
#include "model/dc_channel.h"
#include "model/dc_component.h"
#include "model/dc_embed.h"
#include "model/dc_guild.h"
#include "model/dc_guild_member.h"
#include "model/dc_interaction.h"
#include "model/dc_message.h"
#include "model/dc_model_common.h"
#include "model/dc_presence.h"
#include "model/dc_role.h"
#include "model/dc_user.h"
#include "model/dc_voice_state.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum {
    CORE_REPETITIONS = 1024,
    MODEL_LIFECYCLE_REPETITIONS = 128,
    MODEL_ROUNDTRIP_REPETITIONS = 256,
    COMPONENT_REPETITIONS = 256,
    JSON_REPETITIONS = 1024,
    TRANSPORT_REPETITIONS = 512,
    GATEWAY_REPETITIONS = 256
};

static size_t stress_repetitions;
static size_t lifecycle_cycles;

static void stress_core_containers(void) {
    int init_ok = 1;
    int content_ok = 1;
    int clear_reuse_ok = 1;
    int released_ok = 1;

    for (size_t iteration = 0u; iteration < (size_t)CORE_REPETITIONS;
         iteration++) {
        dc_string_t string;
        dc_vec_t vector;
        int values[12];
        int popped = 0;

        memset(&string, 0, sizeof(string));
        memset(&vector, 0, sizeof(vector));
        for (size_t index = 0u; index < (size_t)12; index++) {
            values[index] = (int)index;
        }

        if (dc_string_init_with_capacity(&string, (size_t)8) != DC_OK ||
            dc_string_append_cstr(&string, "alpha") != DC_OK ||
            dc_string_append_char(&string, '-') != DC_OK ||
            dc_string_append_printf(&string, "%u", 17u) != DC_OK) {
            init_ok = 0;
        }
        if (strcmp(dc_string_cstr(&string), "alpha-17") != 0 ||
            dc_string_length(&string) != (size_t)8) {
            content_ok = 0;
        }

        const size_t string_capacity = dc_string_capacity(&string);
        if (dc_string_clear(&string) != DC_OK ||
            dc_string_append_buffer(&string, "reuse", (size_t)5) != DC_OK ||
            strcmp(dc_string_cstr(&string), "reuse") != 0 ||
            dc_string_capacity(&string) != string_capacity) {
            clear_reuse_ok = 0;
        }

        if (dc_vec_init_with_capacity(&vector, sizeof(int), (size_t)4) != DC_OK ||
            dc_vec_append(&vector, values, (size_t)12) != DC_OK ||
            dc_vec_length(&vector) != (size_t)12) {
            init_ok = 0;
        }
        const int* middle = (const int*)dc_vec_at(&vector, (size_t)6);
        if (!middle || *middle != 6) content_ok = 0;

        const size_t vector_capacity = dc_vec_capacity(&vector);
        if (dc_vec_clear(&vector) != DC_OK ||
            dc_vec_capacity(&vector) != vector_capacity ||
            dc_vec_push(&vector, &values[9]) != DC_OK ||
            dc_vec_pop(&vector, &popped) != DC_OK || popped != 9 ||
            !dc_vec_is_empty(&vector)) {
            clear_reuse_ok = 0;
        }

        dc_vec_free(&vector);
        dc_vec_free(&vector);
        dc_string_free(&string);
        dc_string_free(&string);
        if (vector.data != NULL || vector.length != 0u ||
            vector.capacity != 0u || string.data != NULL ||
            string.length != 0u || string.capacity != 0u) {
            released_ok = 0;
        }

        stress_repetitions++;
        lifecycle_cycles += (size_t)2;
    }

    TEST_ASSERT(init_ok, "core string/vector initialization and growth survive repeated cycles");
    TEST_ASSERT(content_ok, "core string/vector content remains correct across growth");
    TEST_ASSERT(clear_reuse_ok, "core clear operations preserve reusable allocations");
    TEST_ASSERT(released_ok, "core string/vector frees remain idempotent and reset ownership");
}

#define SIMPLE_MODEL_LIFECYCLE(type_name, init_function, free_function)       \
    do {                                                                      \
        type_name value;                                                      \
        memset(&value, 0, sizeof(value));                                     \
        if (init_function(&value) != DC_OK) model_init_ok = 0;                \
        free_function(&value);                                                \
        free_function(&value);                                                \
        lifecycle_cycles++;                                                   \
    } while (0)

static void stress_embed_subobjects(int* model_init_ok) {
    dc_embed_footer_t footer;
    dc_embed_image_t image;
    dc_embed_thumbnail_t thumbnail;
    dc_embed_video_t video;
    dc_embed_provider_t provider;
    dc_embed_author_t author;
    dc_embed_field_t field;

    memset(&footer, 0, sizeof(footer));
    if (dc_string_init(&footer.text) != DC_OK ||
        dc_nullable_string_init(&footer.icon_url) != DC_OK ||
        dc_nullable_string_init(&footer.proxy_icon_url) != DC_OK ||
        dc_string_set_cstr(&footer.text, "footer") != DC_OK) {
        *model_init_ok = 0;
    }
    dc_embed_footer_free(&footer);
    dc_embed_footer_free(&footer);

    memset(&image, 0, sizeof(image));
    if (dc_string_init(&image.url) != DC_OK ||
        dc_nullable_string_init(&image.proxy_url) != DC_OK ||
        dc_string_set_cstr(&image.url, "https://example.test/image.png") != DC_OK) {
        *model_init_ok = 0;
    }
    dc_embed_image_free(&image);
    dc_embed_image_free(&image);

    memset(&thumbnail, 0, sizeof(thumbnail));
    if (dc_string_init(&thumbnail.url) != DC_OK ||
        dc_nullable_string_init(&thumbnail.proxy_url) != DC_OK) {
        *model_init_ok = 0;
    }
    dc_embed_thumbnail_free(&thumbnail);
    dc_embed_thumbnail_free(&thumbnail);

    memset(&video, 0, sizeof(video));
    if (dc_nullable_string_init(&video.url) != DC_OK ||
        dc_nullable_string_init(&video.proxy_url) != DC_OK) {
        *model_init_ok = 0;
    }
    dc_embed_video_free(&video);
    dc_embed_video_free(&video);

    memset(&provider, 0, sizeof(provider));
    if (dc_nullable_string_init(&provider.name) != DC_OK ||
        dc_nullable_string_init(&provider.url) != DC_OK) {
        *model_init_ok = 0;
    }
    dc_embed_provider_free(&provider);
    dc_embed_provider_free(&provider);

    memset(&author, 0, sizeof(author));
    if (dc_string_init(&author.name) != DC_OK ||
        dc_nullable_string_init(&author.url) != DC_OK ||
        dc_nullable_string_init(&author.icon_url) != DC_OK ||
        dc_nullable_string_init(&author.proxy_icon_url) != DC_OK) {
        *model_init_ok = 0;
    }
    dc_embed_author_free(&author);
    dc_embed_author_free(&author);

    memset(&field, 0, sizeof(field));
    if (dc_string_init(&field.name) != DC_OK ||
        dc_string_init(&field.value) != DC_OK ||
        dc_string_set_cstr(&field.name, "name") != DC_OK ||
        dc_string_set_cstr(&field.value, "value") != DC_OK) {
        *model_init_ok = 0;
    }
    dc_embed_field_free(&field);
    dc_embed_field_free(&field);

    lifecycle_cycles += (size_t)7;
}

static void stress_model_lists(int* model_init_ok, int* ownership_ok) {
    dc_role_list_t roles;
    dc_guild_member_list_t members;
    dc_channel_list_t channels;
    dc_role_t role;
    dc_guild_member_t member;
    dc_channel_t channel;

    memset(&roles, 0, sizeof(roles));
    memset(&role, 0, sizeof(role));
    if (dc_role_list_init(&roles) != DC_OK || dc_role_init(&role) != DC_OK ||
        dc_string_set_cstr(&role.name, "owned role") != DC_OK ||
        dc_vec_push(&roles.items, &role) != DC_OK) {
        *model_init_ok = 0;
        dc_role_free(&role);
    } else {
        memset(&role, 0, sizeof(role));
        const dc_role_t* owned =
            (const dc_role_t*)dc_vec_at(&roles.items, (size_t)0);
        if (!owned || strcmp(dc_string_cstr(&owned->name), "owned role") != 0) {
            *ownership_ok = 0;
        }
    }
    dc_role_list_free(&roles);
    dc_role_list_free(&roles);

    memset(&members, 0, sizeof(members));
    memset(&member, 0, sizeof(member));
    if (dc_guild_member_list_init(&members) != DC_OK ||
        dc_guild_member_init(&member) != DC_OK ||
        dc_string_set_cstr(&member.joined_at,
                           "2024-01-01T00:00:00.000Z") != DC_OK ||
        dc_vec_push(&members.items, &member) != DC_OK) {
        *model_init_ok = 0;
        dc_guild_member_free(&member);
    } else {
        memset(&member, 0, sizeof(member));
        if (dc_vec_length(&members.items) != (size_t)1) *ownership_ok = 0;
    }
    dc_guild_member_list_free(&members);
    dc_guild_member_list_free(&members);

    memset(&channels, 0, sizeof(channels));
    memset(&channel, 0, sizeof(channel));
    if (dc_channel_list_init(&channels) != DC_OK ||
        dc_channel_init(&channel) != DC_OK ||
        dc_string_set_cstr(&channel.name, "owned channel") != DC_OK ||
        dc_vec_push(&channels.items, &channel) != DC_OK) {
        *model_init_ok = 0;
        dc_channel_free(&channel);
    } else {
        memset(&channel, 0, sizeof(channel));
        if (dc_vec_length(&channels.items) != (size_t)1) *ownership_ok = 0;
    }
    dc_channel_list_free(&channels);
    dc_channel_list_free(&channels);

    lifecycle_cycles += (size_t)6;
}

static void stress_all_model_lifecycles(void) {
    int model_init_ok = 1;
    int ownership_ok = 1;
    int released_ok = 1;

    for (size_t iteration = 0u;
         iteration < (size_t)MODEL_LIFECYCLE_REPETITIONS; iteration++) {
        dc_optional_string_t optional_string;
        dc_nullable_string_t nullable_string;

        memset(&optional_string, 0, sizeof(optional_string));
        if (dc_optional_string_init(&optional_string) != DC_OK ||
            dc_string_set_cstr(&optional_string.value, "optional") != DC_OK) {
            model_init_ok = 0;
        }
        optional_string.is_set = 1;
        dc_optional_string_free(&optional_string);
        dc_optional_string_free(&optional_string);

        memset(&nullable_string, 0, sizeof(nullable_string));
        if (dc_nullable_string_init(&nullable_string) != DC_OK ||
            dc_string_set_cstr(&nullable_string.value, "nullable") != DC_OK) {
            model_init_ok = 0;
        }
        nullable_string.is_null = 0;
        dc_nullable_string_free(&nullable_string);
        dc_nullable_string_free(&nullable_string);
        if (optional_string.value.data != NULL ||
            nullable_string.value.data != NULL) {
            released_ok = 0;
        }
        lifecycle_cycles += (size_t)2;

        SIMPLE_MODEL_LIFECYCLE(dc_attachment_t, dc_attachment_init,
                               dc_attachment_free);
        SIMPLE_MODEL_LIFECYCLE(dc_channel_thread_member_t,
                               dc_channel_thread_member_init,
                               dc_channel_thread_member_free);
        SIMPLE_MODEL_LIFECYCLE(dc_channel_t, dc_channel_init, dc_channel_free);
        SIMPLE_MODEL_LIFECYCLE(dc_partial_emoji_t, dc_partial_emoji_init,
                               dc_partial_emoji_free);
        SIMPLE_MODEL_LIFECYCLE(dc_select_default_value_t,
                               dc_select_default_value_init,
                               dc_select_default_value_free);
        SIMPLE_MODEL_LIFECYCLE(dc_unfurled_media_item_t,
                               dc_unfurled_media_item_init,
                               dc_unfurled_media_item_free);
        SIMPLE_MODEL_LIFECYCLE(dc_select_option_t, dc_select_option_init,
                               dc_select_option_free);
        SIMPLE_MODEL_LIFECYCLE(dc_media_gallery_item_t,
                               dc_media_gallery_item_init,
                               dc_media_gallery_item_free);
        SIMPLE_MODEL_LIFECYCLE(dc_component_t, dc_component_init,
                               dc_component_free);
        SIMPLE_MODEL_LIFECYCLE(dc_embed_t, dc_embed_init, dc_embed_free);
        SIMPLE_MODEL_LIFECYCLE(dc_guild_t, dc_guild_init, dc_guild_free);
        SIMPLE_MODEL_LIFECYCLE(dc_guild_member_t, dc_guild_member_init,
                               dc_guild_member_free);
        SIMPLE_MODEL_LIFECYCLE(dc_interaction_data_t, dc_interaction_data_init,
                               dc_interaction_data_free);
        SIMPLE_MODEL_LIFECYCLE(dc_interaction_t, dc_interaction_init,
                               dc_interaction_free);
        SIMPLE_MODEL_LIFECYCLE(dc_message_reference_t,
                               dc_message_reference_init,
                               dc_message_reference_free);
        SIMPLE_MODEL_LIFECYCLE(dc_reaction_t, dc_reaction_init,
                               dc_reaction_free);
        SIMPLE_MODEL_LIFECYCLE(dc_sticker_item_t, dc_sticker_item_init,
                               dc_sticker_item_free);
        SIMPLE_MODEL_LIFECYCLE(dc_channel_mention_t, dc_channel_mention_init,
                               dc_channel_mention_free);
        SIMPLE_MODEL_LIFECYCLE(dc_role_subscription_data_t,
                               dc_role_subscription_data_init,
                               dc_role_subscription_data_free);
        SIMPLE_MODEL_LIFECYCLE(dc_message_call_t, dc_message_call_init,
                               dc_message_call_free);
        SIMPLE_MODEL_LIFECYCLE(dc_message_activity_t, dc_message_activity_init,
                               dc_message_activity_free);
        SIMPLE_MODEL_LIFECYCLE(dc_message_t, dc_message_init, dc_message_free);
        SIMPLE_MODEL_LIFECYCLE(dc_presence_t, dc_presence_init,
                               dc_presence_free);
        SIMPLE_MODEL_LIFECYCLE(dc_role_t, dc_role_init, dc_role_free);
        SIMPLE_MODEL_LIFECYCLE(dc_avatar_decoration_data_t,
                               dc_avatar_decoration_data_init,
                               dc_avatar_decoration_data_free);
        SIMPLE_MODEL_LIFECYCLE(dc_nameplate_data_t, dc_nameplate_data_init,
                               dc_nameplate_data_free);
        SIMPLE_MODEL_LIFECYCLE(dc_collectibles_t, dc_collectibles_init,
                               dc_collectibles_free);
        SIMPLE_MODEL_LIFECYCLE(dc_user_primary_guild_t,
                               dc_user_primary_guild_init,
                               dc_user_primary_guild_free);
        SIMPLE_MODEL_LIFECYCLE(dc_user_t, dc_user_init, dc_user_free);
        SIMPLE_MODEL_LIFECYCLE(dc_voice_state_t, dc_voice_state_init,
                               dc_voice_state_free);

        stress_embed_subobjects(&model_init_ok);
        stress_model_lists(&model_init_ok, &ownership_ok);

        stress_repetitions++;
    }

    TEST_ASSERT(model_init_ok, "every public model lifecycle initializes repeatedly");
    TEST_ASSERT(ownership_ok, "public model lists release moved nested ownership");
    TEST_ASSERT(released_ok, "model common frees reset and remain idempotent");
    TEST_ASSERT(lifecycle_cycles >= (size_t)MODEL_LIFECYCLE_REPETITIONS,
                "model lifecycle stress records owned-object cycles");
}

#undef SIMPLE_MODEL_LIFECYCLE

#define MODEL_ROUNDTRIP(type_name, from_function, to_function, free_function,  \
                        fixture_json, verify_expression)                      \
    do {                                                                       \
        type_name source;                                                      \
        type_name reparsed;                                                    \
        dc_string_t serialized;                                                \
        dc_status_t parse_status;                                              \
        memset(&source, 0, sizeof(source));                                    \
        memset(&reparsed, 0, sizeof(reparsed));                                \
        memset(&serialized, 0, sizeof(serialized));                            \
        parse_status = from_function(fixture_json, &source);                   \
        if (parse_status != DC_OK) {                                           \
            parse_ok = 0;                                                      \
        } else if (dc_string_init(&serialized) != DC_OK) {                     \
            serialize_ok = 0;                                                  \
        } else if (to_function(&source, &serialized) != DC_OK ||               \
                   dc_string_is_empty(&serialized)) {                          \
            serialize_ok = 0;                                                  \
        } else if (from_function(dc_string_cstr(&serialized),                  \
                                 &reparsed) != DC_OK) {                        \
            reparse_ok = 0;                                                    \
        } else if (!(verify_expression)) {                                     \
            fields_ok = 0;                                                     \
        }                                                                      \
        free_function(&reparsed);                                              \
        free_function(&reparsed);                                              \
        free_function(&source);                                                \
        free_function(&source);                                                \
        dc_string_free(&serialized);                                           \
        dc_string_free(&serialized);                                           \
        lifecycle_cycles += (size_t)2;                                         \
    } while (0)

static void stress_model_parse_serialize_roundtrips(void) {
    static const char user_json[] =
        "{\"id\":\"101\",\"username\":\"cycle-user\","
        "\"global_name\":\"Cycle User\",\"avatar\":\"hash\"}";
    static const char role_json[] =
        "{\"id\":\"102\",\"name\":\"cycle-role\","
        "\"permissions\":\"8\"}";
    static const char member_json[] =
        "{\"user\":{\"id\":\"103\",\"username\":\"member\"},"
        "\"roles\":[\"102\"],"
        "\"joined_at\":\"2024-01-01T00:00:00.000Z\"}";
    static const char channel_json[] =
        "{\"id\":\"104\",\"type\":0,\"name\":\"general\"}";
    static const char guild_json[] =
        "{\"id\":\"105\",\"name\":\"cycle-guild\","
        "\"features\":[\"COMMUNITY\"]}";
    static const char message_json[] =
        "{\"id\":\"106\",\"channel_id\":\"104\","
        "\"author\":{\"id\":\"103\",\"username\":\"member\"},"
        "\"content\":\"cycle message\","
        "\"timestamp\":\"2024-01-01T00:00:00.000Z\"}";
    int parse_ok = 1;
    int serialize_ok = 1;
    int reparse_ok = 1;
    int fields_ok = 1;

    for (size_t iteration = 0u;
         iteration < (size_t)MODEL_ROUNDTRIP_REPETITIONS; iteration++) {
        MODEL_ROUNDTRIP(dc_user_t, dc_user_from_json, dc_user_to_json,
                        dc_user_free, user_json,
                        source.id == reparsed.id &&
                            strcmp(dc_string_cstr(&source.username),
                                   dc_string_cstr(&reparsed.username)) == 0);
        MODEL_ROUNDTRIP(dc_role_t, dc_role_from_json, dc_role_to_json,
                        dc_role_free, role_json,
                        source.id == reparsed.id &&
                            source.permissions == reparsed.permissions);
        MODEL_ROUNDTRIP(dc_guild_member_t, dc_guild_member_from_json,
                        dc_guild_member_to_json, dc_guild_member_free,
                        member_json,
                        source.has_user == reparsed.has_user &&
                            source.user.id == reparsed.user.id &&
                            dc_vec_length(&source.roles) ==
                                dc_vec_length(&reparsed.roles));
        MODEL_ROUNDTRIP(dc_channel_t, dc_channel_from_json,
                        dc_channel_to_json, dc_channel_free, channel_json,
                        source.id == reparsed.id &&
                            source.type == reparsed.type);
        MODEL_ROUNDTRIP(dc_guild_t, dc_guild_from_json, dc_guild_to_json,
                        dc_guild_free, guild_json,
                        source.id == reparsed.id &&
                            strcmp(dc_string_cstr(&source.name),
                                   dc_string_cstr(&reparsed.name)) == 0);
        MODEL_ROUNDTRIP(dc_message_t, dc_message_from_json,
                        dc_message_to_json, dc_message_free, message_json,
                        source.id == reparsed.id &&
                            source.channel_id == reparsed.channel_id &&
                            strcmp(dc_string_cstr(&source.content),
                                   dc_string_cstr(&reparsed.content)) == 0);

        stress_repetitions++;
    }

    TEST_ASSERT(parse_ok, "representative public models repeatedly parse into owned objects");
    TEST_ASSERT(serialize_ok, "parsed public models repeatedly serialize to reusable strings");
    TEST_ASSERT(reparse_ok, "serialized public models repeatedly parse a second time");
    TEST_ASSERT(fields_ok, "model parse/serialize cycles preserve representative fields");
}

#undef MODEL_ROUNDTRIP

static void run_valid_component_payload_cycle(int* constructors_ok,
                                              int* move_ok,
                                              int* validation_ok,
                                              int* serialization_ok,
                                              int* released_ok) {
    dc_component_t container;
    dc_component_t text;
    dc_component_t row;
    dc_component_t primary_button;
    dc_component_t link_button;
    dc_component_t section;
    dc_component_t section_text;
    dc_component_t thumbnail;
    dc_component_t gallery;
    dc_component_t separator;
    dc_component_t file;
    dc_component_t string_select;
    dc_component_t channel_select;
    dc_message_payload_t payload;
    dc_message_payload_t standard_payload;
    dc_string_t json;
    dc_json_doc_t parsed;
    dc_status_t status = DC_OK;

    memset(&container, 0, sizeof(container));
    memset(&text, 0, sizeof(text));
    memset(&row, 0, sizeof(row));
    memset(&primary_button, 0, sizeof(primary_button));
    memset(&link_button, 0, sizeof(link_button));
    memset(&section, 0, sizeof(section));
    memset(&section_text, 0, sizeof(section_text));
    memset(&thumbnail, 0, sizeof(thumbnail));
    memset(&gallery, 0, sizeof(gallery));
    memset(&separator, 0, sizeof(separator));
    memset(&file, 0, sizeof(file));
    memset(&string_select, 0, sizeof(string_select));
    memset(&channel_select, 0, sizeof(channel_select));
    memset(&payload, 0, sizeof(payload));
    memset(&standard_payload, 0, sizeof(standard_payload));
    memset(&json, 0, sizeof(json));
    memset(&parsed, 0, sizeof(parsed));

    status = dc_component_v2_container_init(&container);
    if (status == DC_OK) status = dc_component_v2_set_id(&container, 100);
    if (status == DC_OK) {
        status = dc_component_v2_set_accent_color(&container, 0x3366CCu);
    }
    if (status == DC_OK) status = dc_component_v2_set_spoiler(&container, 0);

    if (status == DC_OK) {
        status = dc_component_v2_text_display_init(&text, "Lifecycle text");
    }
    if (status == DC_OK) status = dc_component_v2_set_id(&text, 101);
    if (status == DC_OK) {
        status = dc_component_v2_add_child_move(&container, &text);
        if (status == DC_OK && text.type != 0) *move_ok = 0;
    }

    if (status == DC_OK) status = dc_component_v2_action_row_init(&row);
    if (status == DC_OK) {
        status = dc_component_v2_button_init(&primary_button,
                                             DC_BUTTON_STYLE_PRIMARY,
                                             "Continue", "cycle:continue");
    }
    if (status == DC_OK) {
        status = dc_component_v2_set_disabled(&primary_button, 0);
    }
    if (status == DC_OK) {
        status = dc_component_v2_add_child_move(&row, &primary_button);
        if (status == DC_OK && primary_button.type != 0) *move_ok = 0;
    }
    if (status == DC_OK) {
        status = dc_component_v2_link_button_init(
            &link_button, "Documentation", "https://discord.com/developers/docs");
    }
    if (status == DC_OK) {
        status = dc_component_v2_add_child_move(&row, &link_button);
        if (status == DC_OK && link_button.type != 0) *move_ok = 0;
    }
    if (status == DC_OK) {
        status = dc_component_v2_add_child_move(&container, &row);
        if (status == DC_OK && row.type != 0) *move_ok = 0;
    }

    if (status == DC_OK) status = dc_component_v2_section_init(&section);
    if (status == DC_OK) {
        status = dc_component_v2_text_display_init(&section_text,
                                                   "Section details");
    }
    if (status == DC_OK) {
        status = dc_component_v2_add_child_move(&section, &section_text);
    }
    if (status == DC_OK) {
        status = dc_component_v2_thumbnail_init(
            &thumbnail, "https://cdn.discordapp.com/embed/avatars/0.png");
    }
    if (status == DC_OK) status = dc_component_v2_set_spoiler(&thumbnail, 1);
    if (status == DC_OK) {
        status = dc_component_v2_set_accessory_move(&section, &thumbnail);
        if (status == DC_OK && thumbnail.type != 0) *move_ok = 0;
    }
    if (status == DC_OK) {
        status = dc_component_v2_add_child_move(&container, &section);
    }

    if (status == DC_OK) status = dc_component_v2_media_gallery_init(&gallery);
    if (status == DC_OK) {
        status = dc_component_v2_gallery_add_item(
            &gallery, "https://cdn.discordapp.com/embed/avatars/1.png",
            "Lifecycle gallery item", 0);
    }
    if (status == DC_OK) {
        status = dc_component_v2_add_child_move(&container, &gallery);
    }
    if (status == DC_OK) {
        status = dc_component_v2_separator_init(&separator, 1, 2);
    }
    if (status == DC_OK) {
        status = dc_component_v2_add_child_move(&container, &separator);
    }
    if (status == DC_OK) {
        status = dc_component_v2_file_init(&file, "attachment://cycle.bin");
    }
    if (status == DC_OK) status = dc_component_v2_set_spoiler(&file, 0);
    if (status == DC_OK) {
        status = dc_component_v2_add_child_move(&container, &file);
    }

    if (status == DC_OK) {
        status = dc_component_v2_string_select_init(&string_select,
                                                    "cycle:select");
    }
    if (status == DC_OK) {
        status = dc_component_v2_select_add_option(
            &string_select, "First", "first", "First choice", 1);
    }
    if (status == DC_OK) {
        status = dc_component_v2_set_placeholder(&string_select,
                                                 "Choose an option");
    }
    if (status == DC_OK) {
        status = dc_component_v2_set_select_range(&string_select, 0, 1);
    }
    if (status == DC_OK && dc_component_v2_validate(&string_select) != DC_OK) {
        *validation_ok = 0;
        status = DC_ERROR_INVALID_STATE;
    }

    if (status == DC_OK) {
        status = dc_component_v2_auto_select_init(
            &channel_select, DC_COMPONENT_TYPE_CHANNEL_SELECT,
            "cycle:channel");
    }
    if (status == DC_OK) {
        status = dc_component_v2_channel_select_add_channel_type(
            &channel_select, (int)DC_CHANNEL_TYPE_GUILD_TEXT);
    }
    if (status == DC_OK && dc_component_v2_validate(&channel_select) != DC_OK) {
        *validation_ok = 0;
        status = DC_ERROR_INVALID_STATE;
    }

    if (status != DC_OK) *constructors_ok = 0;
    if (status == DC_OK && dc_component_v2_validate(&container) != DC_OK) {
        *validation_ok = 0;
        status = DC_ERROR_INVALID_STATE;
    }
    if (status == DC_OK) status = dc_message_payload_init_components_v2(&payload);
    if (status == DC_OK) {
        status = dc_message_payload_add_upload(&payload, 0u, "cycle.bin",
                                               "Lifecycle attachment");
    }
    if (status == DC_OK) {
        status = dc_message_payload_add_component_move(&payload, &container);
        if (status == DC_OK && container.type != 0) *move_ok = 0;
    }
    if (status == DC_OK && dc_message_payload_validate(&payload) != DC_OK) {
        *validation_ok = 0;
        status = DC_ERROR_INVALID_STATE;
    }
    if (status == DC_OK) status = dc_string_init(&json);
    if (status == DC_OK) status = dc_message_payload_to_json(&payload, &json);
    if (status == DC_OK) status = dc_json_parse(dc_string_cstr(&json), &parsed);
    if (status != DC_OK || dc_string_is_empty(&json) || !parsed.root) {
        *serialization_ok = 0;
    }

    dc_json_doc_free(&parsed);
    dc_json_doc_free(&parsed);
    dc_string_free(&json);
    dc_string_free(&json);

    status = dc_message_payload_init(&standard_payload);
    if (status == DC_OK) {
        status = dc_message_payload_set_content(&standard_payload,
                                                "standard lifecycle payload");
    }
    if (status == DC_OK) status = dc_string_init(&json);
    if (status == DC_OK) {
        status = dc_message_payload_to_json(&standard_payload, &json);
    }
    if (status != DC_OK || dc_string_is_empty(&json)) *serialization_ok = 0;

    dc_string_free(&json);
    dc_string_free(&json);
    dc_message_payload_free(&standard_payload);
    dc_message_payload_free(&standard_payload);
    dc_message_payload_free(&payload);
    dc_message_payload_free(&payload);
    dc_component_free(&channel_select);
    dc_component_free(&channel_select);
    dc_component_free(&string_select);
    dc_component_free(&string_select);
    dc_component_free(&file);
    dc_component_free(&separator);
    dc_component_free(&gallery);
    dc_component_free(&thumbnail);
    dc_component_free(&section_text);
    dc_component_free(&section);
    dc_component_free(&link_button);
    dc_component_free(&primary_button);
    dc_component_free(&row);
    dc_component_free(&text);
    dc_component_free(&container);

    if (payload.components.data != NULL || standard_payload.components.data != NULL ||
        json.data != NULL) {
        *released_ok = 0;
    }
    lifecycle_cycles += (size_t)17;
}

static void run_rejected_component_moves(int* preserve_ok, int* move_ok) {
    dc_component_t invalid_parent;
    dc_component_t child;
    dc_component_t invalid_accessory_parent;
    dc_component_t accessory;
    dc_component_t initially_invalid_container;
    dc_component_t repair_child;
    dc_message_payload_t payload;

    memset(&invalid_parent, 0, sizeof(invalid_parent));
    memset(&child, 0, sizeof(child));
    memset(&invalid_accessory_parent, 0, sizeof(invalid_accessory_parent));
    memset(&accessory, 0, sizeof(accessory));
    memset(&initially_invalid_container, 0, sizeof(initially_invalid_container));
    memset(&repair_child, 0, sizeof(repair_child));
    memset(&payload, 0, sizeof(payload));

    if (dc_component_v2_text_display_init(&invalid_parent, "no children") != DC_OK ||
        dc_component_v2_button_init(&child, DC_BUTTON_STYLE_SUCCESS,
                                    "Preserved", "cycle:preserved") != DC_OK) {
        *preserve_ok = 0;
    } else if (dc_component_v2_add_child_move(&invalid_parent, &child) !=
                   DC_ERROR_INVALID_PARAM ||
               child.type != DC_COMPONENT_TYPE_BUTTON ||
               strcmp(dc_string_cstr(&child.custom_id.value),
                      "cycle:preserved") != 0 ||
               dc_component_v2_validate(&child) != DC_OK) {
        *preserve_ok = 0;
    }

    if (dc_component_v2_container_init(&invalid_accessory_parent) != DC_OK ||
        dc_component_v2_thumbnail_init(
            &accessory, "https://cdn.discordapp.com/embed/avatars/2.png") != DC_OK) {
        *preserve_ok = 0;
    } else if (dc_component_v2_set_accessory_move(&invalid_accessory_parent,
                                                   &accessory) !=
                   DC_ERROR_INVALID_PARAM ||
               accessory.type != DC_COMPONENT_TYPE_THUMBNAIL ||
               dc_component_v2_validate(&accessory) != DC_OK) {
        *preserve_ok = 0;
    }

    if (dc_component_v2_container_init(&initially_invalid_container) != DC_OK ||
        dc_message_payload_init_components_v2(&payload) != DC_OK) {
        *preserve_ok = 0;
    } else if (dc_message_payload_add_component_move(
                   &payload, &initially_invalid_container) !=
                   DC_ERROR_INVALID_PARAM ||
               initially_invalid_container.type != DC_COMPONENT_TYPE_CONTAINER ||
               dc_component_v2_text_display_init(&repair_child,
                                                  "Repair after rejection") != DC_OK ||
               dc_component_v2_add_child_move(&initially_invalid_container,
                                              &repair_child) != DC_OK ||
               dc_message_payload_add_component_move(
                   &payload, &initially_invalid_container) != DC_OK ||
               initially_invalid_container.type != 0 ||
               dc_message_payload_validate(&payload) != DC_OK) {
        *preserve_ok = 0;
    } else {
        *move_ok = *move_ok && 1;
    }

    dc_message_payload_free(&payload);
    dc_message_payload_free(&payload);
    dc_component_free(&repair_child);
    dc_component_free(&initially_invalid_container);
    dc_component_free(&accessory);
    dc_component_free(&invalid_accessory_parent);
    dc_component_free(&child);
    dc_component_free(&invalid_parent);
    lifecycle_cycles += (size_t)7;
}

static void stress_components_and_payloads(void) {
    int constructors_ok = 1;
    int move_ok = 1;
    int preserve_ok = 1;
    int validation_ok = 1;
    int serialization_ok = 1;
    int released_ok = 1;

    for (size_t iteration = 0u; iteration < (size_t)COMPONENT_REPETITIONS;
         iteration++) {
        run_valid_component_payload_cycle(&constructors_ok, &move_ok,
                                          &validation_ok, &serialization_ok,
                                          &released_ok);
        run_rejected_component_moves(&preserve_ok, &move_ok);
        stress_repetitions++;
    }

    TEST_ASSERT(constructors_ok, "typed Components V2 builders survive repeated ownership cycles");
    TEST_ASSERT(move_ok, "successful Components V2 moves reset their source objects");
    TEST_ASSERT(preserve_ok, "rejected component moves preserve reusable source ownership");
    TEST_ASSERT(validation_ok, "nested typed Components V2 trees validate repeatedly");
    TEST_ASSERT(serialization_ok, "standard and Components V2 payloads repeatedly serialize");
    TEST_ASSERT(released_ok, "typed payload and component ownership is fully released");
}

static void stress_json_documents(void) {
    static const char strict_json[] =
        "{\"name\":\"cycle\",\"count\":17,\"enabled\":true,"
        "\"items\":[1,2,3]}";
    static const char relaxed_json[] =
        "{/* lifecycle */\"name\":\"relaxed\",\"count\":18,}";
    int immutable_ok = 1;
    int access_ok = 1;
    int mutable_ok = 1;
    int serialize_ok = 1;
    int reuse_ok = 1;
    int released_ok = 1;

    for (size_t iteration = 0u; iteration < (size_t)JSON_REPETITIONS;
         iteration++) {
        dc_json_doc_t document;
        dc_json_doc_t serialized_document;
        dc_json_mut_doc_t mutable_document;
        dc_string_t output;
        const char* name = NULL;
        int64_t count = 0;
        int enabled = 0;

        memset(&document, 0, sizeof(document));
        memset(&serialized_document, 0, sizeof(serialized_document));
        memset(&mutable_document, 0, sizeof(mutable_document));
        memset(&output, 0, sizeof(output));

        if (dc_json_parse(strict_json, &document) != DC_OK || !document.root) {
            immutable_ok = 0;
        } else if (dc_json_get_string(document.root, "name", &name) != DC_OK ||
                   dc_json_get_int64(document.root, "count", &count) != DC_OK ||
                   dc_json_get_bool(document.root, "enabled", &enabled) != DC_OK ||
                   !name || strcmp(name, "cycle") != 0 || count != INT64_C(17) ||
                   enabled != 1) {
            access_ok = 0;
        }
        dc_json_doc_free(&document);
        dc_json_doc_free(&document);

        if (dc_json_parse_buffer_relaxed(relaxed_json,
                                         sizeof(relaxed_json) - (size_t)1,
                                         &document) != DC_OK ||
            !document.root) {
            reuse_ok = 0;
        }
        dc_json_doc_free(&document);
        dc_json_doc_free(&document);

        if (dc_json_mut_doc_create(&mutable_document) != DC_OK ||
            !mutable_document.root ||
            dc_json_mut_set_string(&mutable_document, mutable_document.root,
                                   "phase", "mutable") != DC_OK ||
            dc_json_mut_set_int64(&mutable_document, mutable_document.root,
                                  "iteration", INT64_C(23)) != DC_OK ||
            dc_json_mut_set_bool(&mutable_document, mutable_document.root,
                                 "ok", 1) != DC_OK) {
            mutable_ok = 0;
        }
        if (dc_string_init(&output) != DC_OK ||
            dc_json_mut_doc_serialize(&mutable_document, &output) != DC_OK ||
            dc_string_is_empty(&output) ||
            dc_json_parse(dc_string_cstr(&output), &serialized_document) != DC_OK) {
            serialize_ok = 0;
        }

        dc_json_doc_free(&serialized_document);
        dc_json_doc_free(&serialized_document);
        dc_json_mut_doc_free(&mutable_document);
        dc_json_mut_doc_free(&mutable_document);

        if (dc_json_mut_doc_create(&mutable_document) != DC_OK ||
            dc_json_mut_set_string(&mutable_document, mutable_document.root,
                                   "reused", "yes") != DC_OK ||
            dc_string_clear(&output) != DC_OK ||
            dc_json_mut_doc_serialize(&mutable_document, &output) != DC_OK ||
            strstr(dc_string_cstr(&output), "reused") == NULL) {
            reuse_ok = 0;
        }

        dc_json_mut_doc_free(&mutable_document);
        dc_json_mut_doc_free(&mutable_document);
        dc_string_free(&output);
        dc_string_free(&output);
        if (document.doc != NULL || document.root != NULL ||
            serialized_document.doc != NULL ||
            serialized_document.root != NULL || mutable_document.doc != NULL ||
            mutable_document.root != NULL || output.data != NULL) {
            released_ok = 0;
        }

        stress_repetitions++;
        lifecycle_cycles += (size_t)5;
    }

    TEST_ASSERT(immutable_ok, "strict and relaxed JSON documents repeatedly parse");
    TEST_ASSERT(access_ok, "JSON values remain accessible for each document lifetime");
    TEST_ASSERT(mutable_ok, "mutable JSON documents repeatedly accept owned values");
    TEST_ASSERT(serialize_ok, "mutable JSON documents repeatedly serialize and reparse");
    TEST_ASSERT(reuse_ok, "freed JSON wrappers and cleared outputs are safely reusable");
    TEST_ASSERT(released_ok, "JSON document frees remain idempotent and reset wrappers");
}

static void stress_transport_objects(void) {
    static const unsigned char file_data[] = {0x00u, 0x11u, 0x7fu, 0xffu};
    static const char error_json[] =
        "{\"code\":50035,\"message\":\"Invalid Form Body\","
        "\"errors\":{\"field\":{\"_errors\":[]}}}";
    static const char rate_limit_json[] =
        "{\"message\":\"You are being rate limited.\","
        "\"retry_after\":0.25,\"global\":false,\"code\":20028}";
    int http_request_ok = 1;
    int http_response_ok = 1;
    int rest_ok = 1;
    int multipart_ok = 1;
    int rejection_preserve_ok = 1;
    int released_ok = 1;

    for (size_t iteration = 0u;
         iteration < (size_t)TRANSPORT_REPETITIONS; iteration++) {
        dc_http_request_t http_request;
        dc_http_response_t http_response;
        dc_http_rate_limit_t rate_limit;
        dc_rest_request_t rest_request;
        dc_rest_response_t rest_response;
        dc_multipart_t multipart;
        dc_string_t content_type;
        size_t file_index = SIZE_MAX;
        size_t finalized_length = 0u;
        size_t finalized_parts = 0u;

        memset(&http_request, 0, sizeof(http_request));
        memset(&http_response, 0, sizeof(http_response));
        memset(&rate_limit, 0, sizeof(rate_limit));
        memset(&rest_request, 0, sizeof(rest_request));
        memset(&rest_response, 0, sizeof(rest_response));
        memset(&multipart, 0, sizeof(multipart));
        memset(&content_type, 0, sizeof(content_type));

        if (dc_http_request_init(&http_request) != DC_OK ||
            dc_http_request_set_method(&http_request, DC_HTTP_POST) != DC_OK ||
            dc_http_request_set_url(&http_request, "/channels/1/messages") != DC_OK ||
            dc_http_request_add_header(&http_request, "X-Cycle", "one") != DC_OK ||
            dc_http_request_set_json_body(&http_request,
                                          "{\"content\":\"cycle\"}") != DC_OK ||
            dc_http_request_set_timeout(&http_request, 2500u) != DC_OK ||
            dc_string_is_empty(&http_request.url) ||
            dc_string_is_empty(&http_request.body)) {
            http_request_ok = 0;
        }

        if (dc_http_response_init(&http_response) != DC_OK ||
            dc_string_set_cstr(&http_response.body, "{\"ok\":true}") != DC_OK ||
            dc_http_rate_limit_init(&rate_limit) != DC_OK ||
            dc_http_response_parse_rate_limit(&http_response, &rate_limit) != DC_OK) {
            http_response_ok = 0;
        }
        http_response.status_code = 200L;
        http_response.total_time = 0.01;

        if (dc_rest_request_init(&rest_request) != DC_OK ||
            dc_rest_request_set_method(&rest_request, DC_HTTP_PATCH) != DC_OK ||
            dc_rest_request_set_path(&rest_request,
                                     "/channels/1/messages/2") != DC_OK ||
            dc_rest_request_add_header(&rest_request, "X-Cycle", "two") != DC_OK ||
            dc_rest_request_set_json_body(&rest_request,
                                          "{\"content\":\"edited\"}") != DC_OK ||
            dc_rest_request_set_timeout(&rest_request, 1750u) != DC_OK ||
            dc_rest_request_set_interaction(&rest_request, 1) != DC_OK ||
            !rest_request.body_is_json || !rest_request.is_interaction) {
            rest_ok = 0;
        }
        const size_t rest_header_count = dc_vec_length(&rest_request.headers);
        if (dc_rest_request_add_header(&rest_request, "Authorization",
                                       "Bot forbidden") !=
                DC_ERROR_INVALID_PARAM ||
            dc_vec_length(&rest_request.headers) != rest_header_count) {
            rejection_preserve_ok = 0;
        }

        if (dc_rest_response_init(&rest_response) != DC_OK ||
            dc_http_error_parse(error_json, sizeof(error_json) - (size_t)1,
                                &rest_response.error) != DC_OK ||
            dc_http_rate_limit_response_parse(
                rate_limit_json, sizeof(rate_limit_json) - (size_t)1,
                &rest_response.rate_limit_response) != DC_OK ||
            rest_response.error.code != 50035 ||
            rest_response.rate_limit_response.code != 20028) {
            rest_ok = 0;
        }

        if (dc_multipart_init(&multipart) != DC_OK ||
            dc_multipart_set_boundary(&multipart,
                                      "fishyds-lifecycle-boundary") != DC_OK ||
            dc_multipart_set_limits(&multipart, (size_t)1024,
                                    (size_t)8192) != DC_OK ||
            dc_multipart_add_payload_json(
                &multipart, "{\"content\":\"multipart cycle\"}") != DC_OK ||
            dc_multipart_add_file(&multipart, "cycle.bin", file_data,
                                  sizeof(file_data), "application/octet-stream",
                                  &file_index) != DC_OK ||
            file_index != 0u || dc_multipart_finish(&multipart) != DC_OK ||
            dc_string_init(&content_type) != DC_OK ||
            dc_multipart_get_content_type(&multipart, &content_type) != DC_OK ||
            strstr(dc_string_cstr(&content_type),
                   "fishyds-lifecycle-boundary") == NULL) {
            multipart_ok = 0;
        }
        finalized_length = dc_string_length(&multipart.body);
        finalized_parts = multipart.part_count;
        if (dc_multipart_add_field(&multipart, "late", "value") !=
                DC_ERROR_INVALID_STATE ||
            dc_string_length(&multipart.body) != finalized_length ||
            multipart.part_count != finalized_parts) {
            rejection_preserve_ok = 0;
        }

        dc_string_free(&content_type);
        dc_string_free(&content_type);
        dc_multipart_free(&multipart);
        dc_multipart_free(&multipart);
        dc_rest_response_free(&rest_response);
        dc_rest_response_free(&rest_response);
        dc_rest_request_free(&rest_request);
        dc_rest_request_free(&rest_request);
        dc_http_rate_limit_free(&rate_limit);
        dc_http_rate_limit_free(&rate_limit);
        dc_http_response_free(&http_response);
        dc_http_response_free(&http_response);
        dc_http_request_free(&http_request);
        dc_http_request_free(&http_request);

        if (content_type.data != NULL || multipart.body.data != NULL ||
            rest_response.http.body.data != NULL || rest_request.body.data != NULL ||
            rate_limit.bucket.data != NULL || http_response.body.data != NULL ||
            http_request.body.data != NULL) {
            released_ok = 0;
        }

        stress_repetitions++;
        lifecycle_cycles += (size_t)7;
    }

    TEST_ASSERT(http_request_ok, "HTTP request init/use/free cycles remain stable");
    TEST_ASSERT(http_response_ok, "HTTP response and rate-limit lifecycles remain stable");
    TEST_ASSERT(rest_ok, "REST request/response ownership cycles remain stable");
    TEST_ASSERT(multipart_ok, "multipart fields, binary files, and finalization cycle safely");
    TEST_ASSERT(rejection_preserve_ok, "rejected transport additions preserve existing state");
    TEST_ASSERT(released_ok, "transport frees remain idempotent and release nested buffers");
}

#define GATEWAY_EMPTY_LIFECYCLE(type_name, init_function, free_function)      \
    do {                                                                      \
        type_name value;                                                      \
        memset(&value, 0, sizeof(value));                                     \
        if (init_function(&value) != DC_OK) gateway_init_ok = 0;              \
        free_function(&value);                                                \
        free_function(&value);                                                \
        lifecycle_cycles++;                                                   \
    } while (0)

static void stress_gateway_events(void) {
    static const char ready_json[] =
        "{\"v\":10,\"user\":{\"id\":\"12345\","
        "\"username\":\"Bot\"},"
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
    static const char message_json[] =
        "{\"id\":\"9001\",\"channel_id\":\"9002\","
        "\"guild_id\":\"9003\",\"content\":\"hello\","
        "\"author\":{\"id\":\"9004\",\"username\":\"User\"},"
        "\"timestamp\":\"2024-01-01T00:00:00.000Z\"}";
    static const char interaction_json[] =
        "{\"id\":\"101\",\"application_id\":\"202\",\"type\":2,"
        "\"data\":{\"id\":\"303\",\"name\":\"ping\",\"type\":1},"
        "\"channel_id\":\"404\","
        "\"user\":{\"id\":\"505\",\"username\":\"User\"},"
        "\"token\":\"interaction-token\",\"version\":1}";
    int gateway_init_ok = 1;
    int parse_ok = 1;
    int fields_ok = 1;
    int released_ok = 1;

    for (size_t iteration = 0u; iteration < (size_t)GATEWAY_REPETITIONS;
         iteration++) {
        dc_gateway_ready_t ready;
        dc_gateway_guild_create_t guild_create;
        dc_guild_t guild_update;
        dc_gateway_guild_delete_t guild_delete;
        dc_message_t legacy_message;
        dc_gateway_message_create_t message_create;
        dc_gateway_message_update_t message_update;
        dc_gateway_message_delete_t message_delete;
        dc_gateway_message_delete_bulk_t bulk_delete;
        dc_interaction_t interaction;
        dc_channel_t channel;
        dc_channel_thread_member_t thread_member;
        dc_gateway_thread_members_update_t members_update;
        dc_gateway_thread_list_sync_t list_sync;

        GATEWAY_EMPTY_LIFECYCLE(dc_gateway_ready_t, dc_gateway_ready_init,
                                dc_gateway_ready_free);
        GATEWAY_EMPTY_LIFECYCLE(dc_gateway_guild_create_t,
                                dc_gateway_guild_create_init,
                                dc_gateway_guild_create_free);
        GATEWAY_EMPTY_LIFECYCLE(dc_gateway_guild_delete_t,
                                dc_gateway_guild_delete_init,
                                dc_gateway_guild_delete_free);
        GATEWAY_EMPTY_LIFECYCLE(dc_gateway_message_create_t,
                                dc_gateway_message_create_init,
                                dc_gateway_message_create_free);
        GATEWAY_EMPTY_LIFECYCLE(dc_gateway_message_update_t,
                                dc_gateway_message_update_init,
                                dc_gateway_message_update_free);
        GATEWAY_EMPTY_LIFECYCLE(dc_gateway_message_delete_t,
                                dc_gateway_message_delete_init,
                                dc_gateway_message_delete_free);
        GATEWAY_EMPTY_LIFECYCLE(dc_gateway_message_delete_bulk_t,
                                dc_gateway_message_delete_bulk_init,
                                dc_gateway_message_delete_bulk_free);
        GATEWAY_EMPTY_LIFECYCLE(dc_gateway_thread_members_update_t,
                                dc_gateway_thread_members_update_init,
                                dc_gateway_thread_members_update_free);
        GATEWAY_EMPTY_LIFECYCLE(dc_gateway_thread_list_sync_t,
                                dc_gateway_thread_list_sync_init,
                                dc_gateway_thread_list_sync_free);

        memset(&ready, 0, sizeof(ready));
        if (dc_gateway_event_parse_ready(ready_json, &ready) != DC_OK) {
            parse_ok = 0;
        } else if (ready.v != 10 || ready.user.id != (dc_snowflake_t)12345 ||
                   ready.application_id.value != (dc_snowflake_t)98765 ||
                   dc_vec_length(&ready.guilds) != (size_t)1) {
            fields_ok = 0;
        }
        dc_gateway_ready_free(&ready);
        dc_gateway_ready_free(&ready);

        memset(&guild_create, 0, sizeof(guild_create));
        if (dc_gateway_event_parse_guild_create(guild_create_json,
                                                &guild_create) != DC_OK) {
            parse_ok = 0;
        } else if (guild_create.guild.id != (dc_snowflake_t)1001 ||
                   guild_create.member_count != 2) {
            fields_ok = 0;
        }
        dc_gateway_guild_create_free(&guild_create);
        dc_gateway_guild_create_free(&guild_create);

        memset(&guild_update, 0, sizeof(guild_update));
        if (dc_gateway_event_parse_guild_update(
                "{\"id\":\"1001\",\"name\":\"Renamed\","
                "\"features\":[\"COMMUNITY\"]}",
                &guild_update) != DC_OK) {
            parse_ok = 0;
        } else if (strcmp(dc_string_cstr(&guild_update.name), "Renamed") != 0) {
            fields_ok = 0;
        }
        dc_guild_free(&guild_update);
        dc_guild_free(&guild_update);

        memset(&guild_delete, 0, sizeof(guild_delete));
        if (dc_gateway_event_parse_guild_delete(
                "{\"id\":\"1001\",\"unavailable\":true}",
                &guild_delete) != DC_OK) {
            parse_ok = 0;
        } else if (guild_delete.id != (dc_snowflake_t)1001 ||
                   guild_delete.unavailable.value != 1) {
            fields_ok = 0;
        }
        dc_gateway_guild_delete_free(&guild_delete);
        dc_gateway_guild_delete_free(&guild_delete);

        memset(&legacy_message, 0, sizeof(legacy_message));
        if (dc_gateway_event_parse_message_create(message_json,
                                                  &legacy_message) != DC_OK) {
            parse_ok = 0;
        } else if (legacy_message.id != (dc_snowflake_t)9001) {
            fields_ok = 0;
        }
        dc_message_free(&legacy_message);
        dc_message_free(&legacy_message);

        memset(&message_create, 0, sizeof(message_create));
        if (dc_gateway_event_parse_message_create_full(
                message_json, &message_create) != DC_OK) {
            parse_ok = 0;
        } else if (message_create.message.id != (dc_snowflake_t)9001 ||
                   message_create.guild_id.value != (dc_snowflake_t)9003) {
            fields_ok = 0;
        }
        dc_gateway_message_create_free(&message_create);
        dc_gateway_message_create_free(&message_create);

        memset(&message_update, 0, sizeof(message_update));
        if (dc_gateway_event_parse_message_update(
                "{\"id\":\"9001\",\"channel_id\":\"9002\","
                "\"content\":\"edited\",\"pinned\":true}",
                &message_update) != DC_OK) {
            parse_ok = 0;
        } else if (!message_update.content.is_set ||
                   strcmp(dc_string_cstr(&message_update.content.value),
                          "edited") != 0 ||
                   message_update.pinned.value != 1) {
            fields_ok = 0;
        }
        dc_gateway_message_update_free(&message_update);
        dc_gateway_message_update_free(&message_update);

        memset(&message_delete, 0, sizeof(message_delete));
        if (dc_gateway_event_parse_message_delete(
                "{\"id\":\"1\",\"channel_id\":\"2\"}",
                &message_delete) != DC_OK) {
            parse_ok = 0;
        } else if (message_delete.id != (dc_snowflake_t)1 ||
                   message_delete.channel_id != (dc_snowflake_t)2) {
            fields_ok = 0;
        }
        dc_gateway_message_delete_free(&message_delete);
        dc_gateway_message_delete_free(&message_delete);

        memset(&bulk_delete, 0, sizeof(bulk_delete));
        if (dc_gateway_event_parse_message_delete_bulk(
                "{\"ids\":[\"1\",\"2\"],\"channel_id\":\"3\","
                "\"guild_id\":\"4\"}",
                &bulk_delete) != DC_OK) {
            parse_ok = 0;
        } else if (dc_vec_length(&bulk_delete.ids) != (size_t)2 ||
                   bulk_delete.channel_id != (dc_snowflake_t)3) {
            fields_ok = 0;
        }
        dc_gateway_message_delete_bulk_free(&bulk_delete);
        dc_gateway_message_delete_bulk_free(&bulk_delete);

        memset(&interaction, 0, sizeof(interaction));
        if (dc_gateway_event_parse_interaction_create(interaction_json,
                                                      &interaction) != DC_OK) {
            parse_ok = 0;
        } else if (interaction.type !=
                       DC_INTERACTION_TYPE_APPLICATION_COMMAND ||
                   strcmp(dc_string_cstr(&interaction.data.name), "ping") != 0) {
            fields_ok = 0;
        }
        dc_interaction_free(&interaction);
        dc_interaction_free(&interaction);

        memset(&channel, 0, sizeof(channel));
        if (dc_gateway_event_parse_channel(
                "{\"id\":\"10\",\"type\":0,\"name\":\"general\"}",
                &channel) != DC_OK) {
            parse_ok = 0;
        } else if (channel.id != (dc_snowflake_t)10) {
            fields_ok = 0;
        }
        dc_channel_free(&channel);
        dc_channel_free(&channel);

        memset(&channel, 0, sizeof(channel));
        if (dc_gateway_event_parse_thread_channel(
                "{\"id\":\"11\",\"type\":11,\"name\":\"thread\"}",
                &channel) != DC_OK) {
            parse_ok = 0;
        } else if (channel.type != DC_CHANNEL_TYPE_PUBLIC_THREAD) {
            fields_ok = 0;
        }
        dc_channel_free(&channel);
        dc_channel_free(&channel);

        memset(&thread_member, 0, sizeof(thread_member));
        if (dc_gateway_event_parse_thread_member(
                "{\"id\":\"11\",\"user_id\":\"12\","
                "\"join_timestamp\":\"2024-01-01T00:00:00.000Z\","
                "\"flags\":0}",
                &thread_member) != DC_OK) {
            parse_ok = 0;
        } else if (thread_member.user_id.value != (dc_snowflake_t)12) {
            fields_ok = 0;
        }
        dc_channel_thread_member_free(&thread_member);
        dc_channel_thread_member_free(&thread_member);

        memset(&members_update, 0, sizeof(members_update));
        if (dc_gateway_event_parse_thread_members_update(
                "{\"guild_id\":\"20\",\"id\":\"21\","
                "\"added_members\":[],\"removed_member_ids\":[\"22\"]}",
                &members_update) != DC_OK) {
            parse_ok = 0;
        } else if (dc_vec_length(&members_update.removed_member_ids) !=
                   (size_t)1) {
            fields_ok = 0;
        }
        dc_gateway_thread_members_update_free(&members_update);
        dc_gateway_thread_members_update_free(&members_update);

        memset(&list_sync, 0, sizeof(list_sync));
        if (dc_gateway_event_parse_thread_list_sync(
                "{\"guild_id\":\"20\",\"channel_ids\":[\"30\"],"
                "\"threads\":[],\"members\":[]}",
                &list_sync) != DC_OK) {
            parse_ok = 0;
        } else if (dc_vec_length(&list_sync.channel_ids) != (size_t)1) {
            fields_ok = 0;
        }
        dc_gateway_thread_list_sync_free(&list_sync);
        dc_gateway_thread_list_sync_free(&list_sync);

        if (ready.session_id.data != NULL || guild_create.joined_at.data != NULL ||
            guild_update.name.data != NULL || legacy_message.content.data != NULL ||
            message_create.message.content.data != NULL ||
            message_update.raw_json.data != NULL || bulk_delete.ids.data != NULL ||
            interaction.token.data != NULL || channel.name.data != NULL ||
            thread_member.join_timestamp.data != NULL ||
            members_update.members.data != NULL || list_sync.threads.data != NULL) {
            released_ok = 0;
        }

        stress_repetitions++;
        lifecycle_cycles += (size_t)15;
    }

    TEST_ASSERT(gateway_init_ok, "all public Gateway event wrappers repeatedly init/free");
    TEST_ASSERT(parse_ok, "representative Gateway event payloads repeatedly parse");
    TEST_ASSERT(fields_ok, "Gateway parse/free cycles preserve representative typed fields");
    TEST_ASSERT(released_ok, "Gateway event frees remain idempotent and release nested ownership");
}

#undef GATEWAY_EMPTY_LIFECYCLE

int main(void) {
    const size_t expected_repetitions =
        (size_t)CORE_REPETITIONS + (size_t)MODEL_LIFECYCLE_REPETITIONS +
        (size_t)MODEL_ROUNDTRIP_REPETITIONS +
        (size_t)COMPONENT_REPETITIONS + (size_t)JSON_REPETITIONS +
        (size_t)TRANSPORT_REPETITIONS + (size_t)GATEWAY_REPETITIONS;

    test_init();
    TEST_SUITE_BEGIN("Extended Lifecycle and Ownership Stress Tests");

    stress_core_containers();
    stress_all_model_lifecycles();
    stress_model_parse_serialize_roundtrips();
    stress_components_and_payloads();
    stress_json_documents();
    stress_transport_objects();
    stress_gateway_events();

    TEST_ASSERT(stress_repetitions == expected_repetitions,
                "every configured deterministic stress repetition ran");
    TEST_ASSERT(lifecycle_cycles >= (size_t)20000,
                "at least twenty thousand owned lifecycle cycles ran");
    printf("Stress repetitions: %zu\n", stress_repetitions);
    printf("Owned lifecycle cycles: %zu\n", lifecycle_cycles);

    test_cleanup();
    TEST_SUITE_END("Extended Lifecycle and Ownership Stress Tests");
}
