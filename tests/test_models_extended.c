/**
 * @file test_models_extended.c
 * @brief Extended ownership, parsing, serialization, and helper tests for models.
 *
 * This file intentionally has its own main so it can be built as an isolated
 * model test executable.  Keep fixtures local: model parsers transfer owned
 * allocations into the output object on success.
 */

#include "test_utils.h"

#include "core/dc_alloc.h"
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
#include "model/dc_model_common.h"
#include "model/dc_permissions.h"
#include "model/dc_presence.h"
#include "model/dc_role.h"
#include "model/dc_user.h"
#include "model/dc_voice_state.h"

#include <yyjson.h>

#include <inttypes.h>
#include <limits.h>
#include <stdint.h>
#include <string.h>

static const uint64_t test_flag_boundaries[] = {
    (uint64_t)UINT32_MAX, (uint64_t)UINT32_MAX + UINT64_C(1),
    (uint64_t)INT64_MAX, (uint64_t)INT64_MAX + UINT64_C(1), UINT64_MAX
};

static void test_model_common_helpers(void) {
    dc_optional_string_t optional_string;
    memset(&optional_string, 0xA5, sizeof(optional_string));
    TEST_ASSERT_EQ(DC_OK, dc_optional_string_init(&optional_string),
                   "optional string init succeeds");
    TEST_ASSERT_EQ(0, optional_string.is_set, "optional string starts unset");
    TEST_ASSERT_STR_EQ("", dc_string_cstr(&optional_string.value),
                       "optional string starts empty");
    TEST_ASSERT_EQ(DC_OK, dc_string_set_cstr(&optional_string.value, "set"),
                   "optional string value can be assigned");
    optional_string.is_set = 1;
    dc_optional_string_free(&optional_string);
    TEST_ASSERT_EQ(0, optional_string.is_set, "optional string free clears presence");
    dc_optional_string_free(NULL);
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_optional_string_init(NULL),
                   "optional string init rejects NULL");

    dc_nullable_string_t nullable_string;
    memset(&nullable_string, 0xA5, sizeof(nullable_string));
    TEST_ASSERT_EQ(DC_OK, dc_nullable_string_init(&nullable_string),
                   "nullable string init succeeds");
    TEST_ASSERT_EQ(1, nullable_string.is_null, "nullable string starts null");
    TEST_ASSERT_STR_EQ("", dc_string_cstr(&nullable_string.value),
                       "nullable string starts empty");
    nullable_string.is_null = 0;
    TEST_ASSERT_EQ(DC_OK, dc_string_set_cstr(&nullable_string.value, "value"),
                   "nullable string value can be assigned");
    dc_nullable_string_free(&nullable_string);
    TEST_ASSERT_EQ(1, nullable_string.is_null, "nullable string free restores null state");
    dc_nullable_string_free(NULL);
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_nullable_string_init(NULL),
                   "nullable string init rejects NULL");

    dc_optional_snowflake_t optional_snowflake = {1, UINT64_MAX};
    dc_optional_snowflake_clear(&optional_snowflake);
    TEST_ASSERT_EQ(0, optional_snowflake.is_set, "optional snowflake clear unsets value");
    TEST_ASSERT_EQ(0ULL, optional_snowflake.value, "optional snowflake clear zeroes value");
    dc_optional_snowflake_clear(NULL);

    dc_nullable_snowflake_t nullable_snowflake = {0, UINT64_MAX};
    dc_nullable_snowflake_set_null(&nullable_snowflake);
    TEST_ASSERT_EQ(1, nullable_snowflake.is_null, "nullable snowflake set-null marks null");
    TEST_ASSERT_EQ(0ULL, nullable_snowflake.value, "nullable snowflake set-null zeroes value");
    dc_nullable_snowflake_set_null(NULL);

    dc_optional_i32_t optional_i32 = {1, INT32_MAX};
    dc_optional_i32_clear(&optional_i32);
    TEST_ASSERT_EQ(0, optional_i32.is_set, "optional i32 clear unsets value");
    TEST_ASSERT_EQ(0, optional_i32.value, "optional i32 clear zeroes value");
    dc_optional_i32_clear(NULL);

    dc_optional_bool_t optional_bool = {1, 1};
    dc_optional_bool_clear(&optional_bool);
    TEST_ASSERT_EQ(0, optional_bool.is_set, "optional bool clear unsets value");
    TEST_ASSERT_EQ(0, optional_bool.value, "optional bool clear zeroes value");
    dc_optional_bool_clear(NULL);

    dc_nullable_bool_t nullable_bool = {0, 1};
    dc_nullable_bool_set_null(&nullable_bool);
    TEST_ASSERT_EQ(1, nullable_bool.is_null, "nullable bool set-null marks null");
    TEST_ASSERT_EQ(0, nullable_bool.value, "nullable bool set-null zeroes value");
    dc_nullable_bool_set_null(NULL);
}

static void test_simple_init_free_contracts(void) {
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_attachment_init(NULL),
                   "attachment init rejects NULL");
    dc_attachment_free(NULL);
    dc_attachment_t attachment;
    TEST_ASSERT_EQ(DC_OK, dc_attachment_init(&attachment), "attachment init succeeds");
    TEST_ASSERT_EQ(1, attachment.description.is_null, "attachment description starts null");
    TEST_ASSERT_EQ(1, attachment.content_type.is_null, "attachment content type starts null");
    dc_attachment_free(&attachment);
    dc_attachment_free(&attachment);
    TEST_ASSERT_EQ(0ULL, attachment.id, "attachment free is idempotent and clears state");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_channel_thread_member_init(NULL),
                   "thread member init rejects NULL");
    dc_channel_thread_member_free(NULL);
    dc_channel_thread_member_t thread_member;
    TEST_ASSERT_EQ(DC_OK, dc_channel_thread_member_init(&thread_member),
                   "thread member init succeeds");
    TEST_ASSERT_STR_EQ("", dc_string_cstr(&thread_member.join_timestamp),
                       "thread member timestamp starts empty");
    dc_channel_thread_member_free(&thread_member);
    dc_channel_thread_member_free(&thread_member);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_presence_init(NULL),
                   "presence init rejects NULL");
    dc_presence_free(NULL);
    dc_presence_t presence;
    TEST_ASSERT_EQ(DC_OK, dc_presence_init(&presence), "presence init succeeds");
    TEST_ASSERT_EQ(DC_PRESENCE_STATUS_OFFLINE, presence.status,
                   "presence init defaults offline");
    TEST_ASSERT_EQ(0, presence.has_activities, "presence init has no activities");
    TEST_ASSERT_EQ(0, presence.has_client_status, "presence init has no client status");
    dc_presence_free(&presence);
    dc_presence_free(&presence);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_voice_state_init(NULL),
                   "voice state init rejects NULL");
    dc_voice_state_free(NULL);
    dc_voice_state_t voice_state;
    TEST_ASSERT_EQ(DC_OK, dc_voice_state_init(&voice_state), "voice state init succeeds");
    TEST_ASSERT_EQ(1, voice_state.request_to_speak_timestamp.is_null,
                   "voice request timestamp starts null");
    dc_voice_state_free(&voice_state);
    dc_voice_state_free(&voice_state);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_interaction_data_init(NULL),
                   "interaction data init rejects NULL");
    dc_interaction_data_free(NULL);
    dc_interaction_data_t interaction_data;
    TEST_ASSERT_EQ(DC_OK, dc_interaction_data_init(&interaction_data),
                   "interaction data init succeeds");
    TEST_ASSERT_EQ(0, interaction_data.has_name, "interaction data starts without name");
    dc_interaction_data_free(&interaction_data);
    dc_interaction_data_free(&interaction_data);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_interaction_init(NULL),
                   "interaction init rejects NULL");
    dc_interaction_free(NULL);
    dc_interaction_t interaction;
    TEST_ASSERT_EQ(DC_OK, dc_interaction_init(&interaction), "interaction init succeeds");
    TEST_ASSERT_EQ(0, interaction.has_member, "interaction starts without member");
    TEST_ASSERT_EQ(0, interaction.has_message, "interaction starts without message");
    dc_interaction_free(&interaction);
    dc_interaction_free(&interaction);
}

static void test_component_init_free_contracts(void) {
    dc_partial_emoji_t emoji;
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_partial_emoji_init(NULL),
                   "partial emoji init rejects NULL");
    TEST_ASSERT_EQ(DC_OK, dc_partial_emoji_init(&emoji), "partial emoji init succeeds");
    TEST_ASSERT_EQ(0, emoji.id.is_set, "partial emoji id starts unset");
    TEST_ASSERT_EQ(0, emoji.name.is_set, "partial emoji name starts unset");
    dc_partial_emoji_free(&emoji);
    dc_partial_emoji_free(&emoji);
    dc_partial_emoji_free(NULL);

    dc_select_default_value_t default_value;
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_select_default_value_init(NULL),
                   "select default init rejects NULL");
    TEST_ASSERT_EQ(DC_OK, dc_select_default_value_init(&default_value),
                   "select default init succeeds");
    default_value.id = 42;
    default_value.type = DC_SELECT_DEFAULT_VALUE_TYPE_CHANNEL;
    dc_select_default_value_free(&default_value);
    TEST_ASSERT_EQ(0ULL, default_value.id, "select default free clears id");
    dc_select_default_value_free(NULL);

    dc_unfurled_media_item_t media;
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_unfurled_media_item_init(NULL),
                   "media item init rejects NULL");
    TEST_ASSERT_EQ(DC_OK, dc_unfurled_media_item_init(&media), "media item init succeeds");
    TEST_ASSERT_EQ(0, media.proxy_url.is_set, "media proxy starts unset");
    TEST_ASSERT_EQ(0, media.height.is_set, "media height starts unset");
    dc_unfurled_media_item_free(&media);
    dc_unfurled_media_item_free(&media);
    dc_unfurled_media_item_free(NULL);

    dc_select_option_t option;
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_select_option_init(NULL),
                   "select option init rejects NULL");
    TEST_ASSERT_EQ(DC_OK, dc_select_option_init(&option), "select option init succeeds");
    option.emoji = (dc_partial_emoji_t*)dc_calloc((size_t)1, sizeof(*option.emoji));
    TEST_ASSERT_NOT_NULL(option.emoji, "select option emoji allocation succeeds");
    if (option.emoji) {
        TEST_ASSERT_EQ(DC_OK, dc_partial_emoji_init(option.emoji),
                       "select option owned emoji initializes");
    }
    dc_select_option_free(&option);
    TEST_ASSERT_NULL(option.emoji, "select option free releases owned emoji");
    dc_select_option_free(&option);
    dc_select_option_free(NULL);

    dc_media_gallery_item_t gallery_item;
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_media_gallery_item_init(NULL),
                   "gallery item init rejects NULL");
    TEST_ASSERT_EQ(DC_OK, dc_media_gallery_item_init(&gallery_item),
                   "gallery item init succeeds");
    TEST_ASSERT_EQ(0, gallery_item.spoiler.is_set, "gallery spoiler starts unset");
    dc_media_gallery_item_free(&gallery_item);
    dc_media_gallery_item_free(&gallery_item);
    dc_media_gallery_item_free(NULL);

    dc_component_t component;
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_component_init(NULL),
                   "component init rejects NULL");
    TEST_ASSERT_EQ(DC_OK, dc_component_init(&component), "component init succeeds");
    TEST_ASSERT_EQ(0, component.id.is_set, "component id starts unset");
    TEST_ASSERT_EQ(0, component.spacing.is_set, "component spacing starts unset");
    TEST_ASSERT_EQ(1, component.spacing.value, "component spacing carries Discord default");
    TEST_ASSERT_EQ(0u, dc_vec_length(&component.components), "component children start empty");

    component.accessory = (dc_component_t*)dc_calloc((size_t)1, sizeof(*component.accessory));
    component.media = (dc_unfurled_media_item_t*)dc_calloc((size_t)1, sizeof(*component.media));
    component.file = (dc_unfurled_media_item_t*)dc_calloc((size_t)1, sizeof(*component.file));
    TEST_ASSERT_NOT_NULL(component.accessory, "component accessory allocation succeeds");
    TEST_ASSERT_NOT_NULL(component.media, "component media allocation succeeds");
    TEST_ASSERT_NOT_NULL(component.file, "component file allocation succeeds");
    if (component.accessory) {
        TEST_ASSERT_EQ(DC_OK, dc_component_init(component.accessory),
                       "component accessory initializes");
    }
    if (component.media) {
        TEST_ASSERT_EQ(DC_OK, dc_unfurled_media_item_init(component.media),
                       "component media initializes");
    }
    if (component.file) {
        TEST_ASSERT_EQ(DC_OK, dc_unfurled_media_item_init(component.file),
                       "component file initializes");
    }
    dc_component_free(&component);
    TEST_ASSERT_NULL(component.accessory, "component free clears accessory");
    TEST_ASSERT_NULL(component.media, "component free clears media");
    TEST_ASSERT_NULL(component.file, "component free clears file");
    dc_component_free(&component);
    dc_component_free(NULL);
}

static void test_user_init_helpers_and_roundtrip(void) {
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_avatar_decoration_data_init(NULL),
                   "avatar decoration init rejects NULL");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_nameplate_data_init(NULL),
                   "nameplate init rejects NULL");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_collectibles_init(NULL),
                   "collectibles init rejects NULL");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_user_primary_guild_init(NULL),
                   "primary guild init rejects NULL");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_user_init(NULL), "user init rejects NULL");
    dc_avatar_decoration_data_free(NULL);
    dc_nameplate_data_free(NULL);
    dc_collectibles_free(NULL);
    dc_user_primary_guild_free(NULL);
    dc_user_free(NULL);

    dc_avatar_decoration_data_t decoration;
    TEST_ASSERT_EQ(DC_OK, dc_avatar_decoration_data_init(&decoration),
                   "avatar decoration init succeeds");
    dc_avatar_decoration_data_free(&decoration);
    dc_avatar_decoration_data_free(&decoration);

    dc_nameplate_data_t nameplate;
    TEST_ASSERT_EQ(DC_OK, dc_nameplate_data_init(&nameplate), "nameplate init succeeds");
    dc_nameplate_data_free(&nameplate);
    dc_nameplate_data_free(&nameplate);

    dc_collectibles_t collectibles;
    TEST_ASSERT_EQ(DC_OK, dc_collectibles_init(&collectibles), "collectibles init succeeds");
    dc_collectibles_free(&collectibles);
    dc_collectibles_free(&collectibles);

    dc_user_primary_guild_t primary_guild;
    TEST_ASSERT_EQ(DC_OK, dc_user_primary_guild_init(&primary_guild),
                   "primary guild init succeeds");
    TEST_ASSERT_EQ(1, primary_guild.identity_guild_id.is_null,
                   "primary guild identity id starts null");
    TEST_ASSERT_EQ(1, primary_guild.identity_enabled.is_null,
                   "primary guild identity flag starts null");
    dc_user_primary_guild_free(&primary_guild);
    dc_user_primary_guild_free(&primary_guild);

    const char* json =
        "{\"id\":\"4194304\",\"username\":\"alice\",\"discriminator\":\"1234\","
        "\"global_name\":\"Alice A.\",\"avatar\":\"a_avatarhash\","
        "\"banner\":\"bannerhash\",\"accent_color\":16711935,\"locale\":\"en-US\","
        "\"email\":\"alice@example.test\",\"flags\":4194305,\"premium_type\":2,"
        "\"public_flags\":65536,\"avatar_decoration\":\"legacy\",\"bot\":true,"
        "\"system\":true,\"mfa_enabled\":true,\"verified\":true,"
        "\"avatar_decoration_data\":{\"asset\":\"asset_hash\",\"sku_id\":\"77\"},"
        "\"collectibles\":{\"nameplate\":{\"sku_id\":\"88\",\"asset\":\"asset/path\","
        "\"label\":\"Builder\",\"palette\":\"violet\"}},"
        "\"primary_guild\":{\"identity_guild_id\":\"99\",\"identity_enabled\":true,"
        "\"tag\":\"ACI\",\"badge\":null}}";
    dc_user_t user;
    memset(&user, 0, sizeof(user));
    TEST_ASSERT_EQ(DC_OK, dc_user_from_json(json, &user), "full user parses");
    TEST_ASSERT_EQ(4194304ULL, user.id, "user id parses");
    TEST_ASSERT_STR_EQ("Alice A.", dc_string_cstr(&user.global_name),
                       "user global name parses");
    TEST_ASSERT_EQ(1, user.has_avatar_decoration_data, "user decoration object present");
    TEST_ASSERT_EQ(77ULL, user.avatar_decoration_data.sku_id, "user decoration SKU parses");
    TEST_ASSERT_EQ(1, user.has_collectibles, "user collectibles present");
    TEST_ASSERT_EQ(1, user.collectibles.has_nameplate, "user nameplate present");
    TEST_ASSERT_STR_EQ("Builder", dc_string_cstr(&user.collectibles.nameplate.label),
                       "user nameplate label parses");
    TEST_ASSERT_EQ(1, user.has_primary_guild, "user primary guild present");
    TEST_ASSERT_EQ(0, user.primary_guild.identity_guild_id.is_null,
                   "primary guild id is non-null");
    TEST_ASSERT_EQ(99ULL, user.primary_guild.identity_guild_id.value,
                   "primary guild id parses");
    TEST_ASSERT_EQ(1, user.primary_guild.badge.is_null, "primary guild badge null parses");

    dc_string_t text;
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&text), "user helper output initializes");
    TEST_ASSERT_EQ(DC_OK, dc_user_get_mention(&user, &text), "user mention builds");
    TEST_ASSERT_STR_EQ("<@4194304>", dc_string_cstr(&text), "user mention is exact");
    TEST_ASSERT_EQ(DC_OK, dc_user_get_avatar_url(&user, 16u, "png", &text),
                   "minimum avatar size accepted");
    TEST_ASSERT_STR_EQ("https://cdn.discordapp.com/avatars/4194304/a_avatarhash.png?size=16",
                       dc_string_cstr(&text), "avatar URL is exact");
    TEST_ASSERT_EQ(DC_OK, dc_user_get_avatar_url(&user, 4096u, "jpeg", &text),
                   "maximum avatar size and jpeg accepted");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_user_get_avatar_url(&user, 15u, "png", &text),
                   "avatar size below minimum rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_user_get_avatar_url(&user, 24u, "png", &text),
                   "avatar non-power-of-two size rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_user_get_avatar_url(&user, 4097u, "png", &text),
                   "avatar size above maximum rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_user_get_avatar_url(&user, 128u, "svg", &text),
                   "avatar unsupported format rejected");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_user_get_avatar_url(&user, 128u, NULL, &text),
                   "avatar NULL format rejected");
    TEST_ASSERT_EQ(DC_OK, dc_user_get_banner_url(&user, 256u, "webp", &text),
                   "banner URL builds");
    TEST_ASSERT_STR_EQ("https://cdn.discordapp.com/banners/4194304/bannerhash.webp?size=256",
                       dc_string_cstr(&text), "banner URL is exact");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_user_get_banner_url(&user, 0u, "png", &text),
                   "banner zero size rejected");
    TEST_ASSERT_EQ(DC_OK, dc_user_get_default_avatar_url(&user, 64u, &text),
                   "legacy default avatar URL builds");
    TEST_ASSERT_STR_EQ("https://cdn.discordapp.com/embed/avatars/4.png?size=64",
                       dc_string_cstr(&text), "legacy discriminator selects modulo-five avatar");
    TEST_ASSERT_EQ(1, dc_user_has_flag(&user, DC_USER_FLAG_STAFF), "user staff flag detected");
    TEST_ASSERT_EQ(1, dc_user_has_flag(&user, DC_USER_FLAG_ACTIVE_DEVELOPER),
                   "user active developer flag detected");
    TEST_ASSERT_EQ(0, dc_user_has_flag(&user, DC_USER_FLAG_PARTNER),
                   "absent user flag not detected");
    TEST_ASSERT_STR_EQ("Alice A.", dc_user_get_display_name(&user),
                       "global name is preferred display name");

    dc_string_t serialized;
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&serialized), "user JSON output initializes");
    TEST_ASSERT_EQ(DC_OK, dc_user_to_json(&user, &serialized), "full user serializes");
    dc_user_t roundtrip;
    memset(&roundtrip, 0, sizeof(roundtrip));
    TEST_ASSERT_EQ(DC_OK, dc_user_from_json(dc_string_cstr(&serialized), &roundtrip),
                   "serialized user reparses");
    TEST_ASSERT_EQ(user.id, roundtrip.id, "user roundtrip preserves id");
    TEST_ASSERT_STR_EQ(dc_string_cstr(&user.username), dc_string_cstr(&roundtrip.username),
                       "user roundtrip preserves username");
    TEST_ASSERT_EQ(user.flags, roundtrip.flags, "user roundtrip preserves flags");
    TEST_ASSERT_EQ(1, roundtrip.has_collectibles, "user roundtrip preserves collectibles");
    TEST_ASSERT_EQ(1, roundtrip.primary_guild.badge.is_null,
                   "user roundtrip preserves nullable primary badge");
    dc_user_free(&roundtrip);
    dc_string_free(&serialized);

    TEST_ASSERT_EQ(DC_OK, dc_string_clear(&user.global_name), "global name can be cleared");
    TEST_ASSERT_STR_EQ("alice", dc_user_get_display_name(&user),
                       "username is display fallback");
    TEST_ASSERT_EQ(DC_OK, dc_string_clear(&user.avatar), "avatar can be cleared");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND, dc_user_get_avatar_url(&user, 128u, "png", &text),
                   "missing avatar returns not found");
    TEST_ASSERT_EQ(DC_OK, dc_string_clear(&user.banner), "banner can be cleared");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND, dc_user_get_banner_url(&user, 128u, "png", &text),
                   "missing banner returns not found");
    TEST_ASSERT_EQ(DC_OK, dc_string_set_cstr(&user.discriminator, "0"),
                   "modern discriminator can be set");
    TEST_ASSERT_EQ(DC_OK, dc_user_get_default_avatar_url(&user, 128u, &text),
                   "modern default avatar URL builds");
    TEST_ASSERT_STR_EQ("https://cdn.discordapp.com/embed/avatars/1.png?size=128",
                       dc_string_cstr(&text), "modern user id selects modulo-six avatar");
    dc_string_free(&text);
    dc_user_free(&user);
    dc_user_free(&user);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_user_from_json(NULL, &user),
                   "user parser rejects NULL JSON");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_user_from_json("{}", NULL),
                   "user parser rejects NULL output");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_user_to_json(NULL, &serialized),
                   "user serializer rejects NULL model");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_user_to_json(&user, NULL),
                   "user serializer rejects NULL output");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_user_get_mention(NULL, &text),
                   "mention helper rejects NULL user");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_user_get_mention(&user, NULL),
                   "mention helper rejects NULL output");
    TEST_ASSERT_EQ(0, dc_user_has_flag(NULL, DC_USER_FLAG_STAFF),
                   "flag helper safely handles NULL user");
    TEST_ASSERT_STR_EQ("", dc_user_get_display_name(NULL),
                       "display helper safely handles NULL user");
}

static void test_user_parse_rejections(void) {
    static const struct {
        const char* json;
        dc_status_t expected;
        const char* description;
    } cases[] = {
        {"[]", DC_ERROR_INVALID_FORMAT, "user root array rejected"},
        {"{}", DC_ERROR_NOT_FOUND, "user missing id rejected"},
        {"{\"id\":\"0\",\"username\":\"x\"}", DC_ERROR_INVALID_FORMAT,
         "user zero id rejected"},
        {"{\"id\":1,\"username\":\"x\"}", DC_ERROR_INVALID_FORMAT,
         "user numeric id rejected"},
        {"{\"id\":\"1\"}", DC_ERROR_NOT_FOUND, "user missing username rejected"},
        {"{\"id\":\"1\",\"username\":1}", DC_ERROR_INVALID_FORMAT,
         "user numeric username rejected"},
        {"{\"id\":\"1\",\"username\":\"x\",\"bot\":1}", DC_ERROR_INVALID_FORMAT,
         "user numeric bot flag rejected"},
        {"{\"id\":\"1\",\"username\":\"x\",\"accent_color\":-1}",
         DC_ERROR_INVALID_FORMAT, "user negative accent color rejected"},
        {"{\"id\":\"1\",\"username\":\"x\",\"accent_color\":4294967296}",
         DC_ERROR_INVALID_FORMAT, "user accent color above u32 rejected"},
        {"{\"id\":\"1\",\"username\":\"x\",\"flags\":-1}",
         DC_ERROR_INVALID_FORMAT, "user negative flags rejected"},
        {"{\"id\":\"1\",\"username\":\"x\",\"public_flags\":4294967296}",
         DC_ERROR_INVALID_FORMAT, "user public flags above u32 rejected"},
        {"{\"id\":\"1\",\"username\":\"x\",\"avatar_decoration_data\":[]}",
         DC_ERROR_INVALID_FORMAT, "user decoration array rejected"},
        {"{\"id\":\"1\",\"username\":\"x\",\"avatar_decoration_data\":{\"asset\":\"a\"}}",
         DC_ERROR_NOT_FOUND, "user decoration missing SKU rejected"},
        {"{\"id\":\"1\",\"username\":\"x\",\"avatar_decoration_data\":{\"asset\":\"a\",\"sku_id\":\"0\"}}",
         DC_ERROR_INVALID_FORMAT, "user decoration zero SKU rejected"},
        {"{\"id\":\"1\",\"username\":\"x\",\"collectibles\":{\"nameplate\":{\"sku_id\":\"2\",\"asset\":\"a\",\"label\":\"l\"}}}",
         DC_ERROR_NOT_FOUND, "user nameplate missing palette rejected"},
        {"{\"id\":\"1\",\"username\":\"x\",\"primary_guild\":{\"identity_enabled\":1}}",
         DC_ERROR_INVALID_FORMAT, "user primary guild numeric bool rejected"}
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        dc_user_t user;
        memset(&user, 0, sizeof(user));
        TEST_ASSERT_EQ(cases[i].expected, dc_user_from_json(cases[i].json, &user),
                       cases[i].description);
    }

    dc_user_t nullable;
    memset(&nullable, 0, sizeof(nullable));
    TEST_ASSERT_EQ(DC_OK,
                   dc_user_from_json("{\"id\":\"1\",\"username\":\"x\",\"global_name\":null,\"avatar\":null,\"banner\":null}",
                                     &nullable),
                   "nullable Discord user strings parse as empty values");
    TEST_ASSERT_STR_EQ("", dc_string_cstr(&nullable.global_name),
                       "null global name maps to empty string");
    TEST_ASSERT_STR_EQ("", dc_string_cstr(&nullable.avatar),
                       "null avatar maps to empty string");
    dc_user_free(&nullable);

    memset(&nullable, 0, sizeof(nullable));
    TEST_ASSERT_EQ(
        DC_OK,
        dc_user_from_json(
            "{\"id\":\"18446744073709551615\",\"username\":\"max\"}",
            &nullable),
        "required model snowflake accepts UINT64_MAX");
    TEST_ASSERT_EQ(UINT64_MAX, nullable.id,
                   "required model snowflake retains UINT64_MAX");
    dc_user_free(&nullable);
}

static void test_role_model(void) {
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_role_init(NULL), "role init rejects NULL");
    dc_role_free(NULL);
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_role_from_json(NULL, NULL),
                   "role parser rejects NULL arguments");

    const char* json =
        "{\"id\":\"10\",\"name\":\"Moderators\",\"color\":4294967295,"
        "\"hoist\":true,\"icon\":\"icon_hash\",\"unicode_emoji\":null,"
        "\"description\":\"Keeps things tidy\",\"position\":-3,"
        "\"permissions\":\"18446744073709551615\",\"managed\":true,"
        "\"mentionable\":false,\"flags\":18446744073709551615,"
        "\"tags\":{\"bot_id\":\"20\",\"integration_id\":\"30\","
        "\"subscription_listing_id\":\"40\",\"premium_subscriber\":null,"
        "\"available_for_purchase\":false,\"guild_connections\":null}}";
    dc_role_t role;
    memset(&role, 0, sizeof(role));
    TEST_ASSERT_EQ(DC_OK, dc_role_from_json(json, &role), "full role parses");
    TEST_ASSERT_EQ(10ULL, role.id, "role id parses");
    TEST_ASSERT_EQ(UINT32_MAX, role.color, "role u32 max color parses");
    TEST_ASSERT_EQ(-3, role.position, "role negative position parses");
    TEST_ASSERT_EQ(UINT64_MAX, role.permissions, "role u64 max permissions parse");
    TEST_ASSERT_EQ(UINT64_MAX, role.flags, "role u64 max flags parse");
    TEST_ASSERT_EQ(1, role.tags.bot_id.is_set, "role bot tag present");
    TEST_ASSERT_EQ(20ULL, role.tags.bot_id.value, "role bot tag value parses");
    TEST_ASSERT_EQ(1, role.tags.premium_subscriber.is_set,
                   "null marker role tag is present");
    TEST_ASSERT_EQ(1, role.tags.premium_subscriber.value,
                   "null marker role tag maps to true marker");
    TEST_ASSERT_EQ(1, role.tags.available_for_purchase.is_set,
                   "false marker role tag is present");
    TEST_ASSERT_EQ(0, role.tags.available_for_purchase.value,
                   "false marker role tag preserves false");

    dc_string_t serialized;
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&serialized), "role JSON output initializes");
    TEST_ASSERT_EQ(DC_OK, dc_role_to_json(&role, &serialized), "full role serializes");
    dc_role_t roundtrip;
    memset(&roundtrip, 0, sizeof(roundtrip));
    TEST_ASSERT_EQ(DC_OK, dc_role_from_json(dc_string_cstr(&serialized), &roundtrip),
                   "serialized role reparses");
    TEST_ASSERT_EQ(role.id, roundtrip.id, "role roundtrip preserves id");
    TEST_ASSERT_EQ(role.permissions, roundtrip.permissions,
                   "role roundtrip preserves permissions");
    TEST_ASSERT_EQ(1, roundtrip.tags.premium_subscriber.value,
                   "role roundtrip preserves null marker tag");
    TEST_ASSERT_EQ(1, roundtrip.unicode_emoji.is_null,
                   "role roundtrip preserves null unicode emoji");
    dc_role_free(&roundtrip);
    dc_string_free(&serialized);
    dc_role_free(&role);
    dc_role_free(&role);

    dc_role_t minimal;
    memset(&minimal, 0, sizeof(minimal));
    TEST_ASSERT_EQ(DC_OK, dc_role_from_json("{\"id\":\"1\",\"name\":\"x\"}", &minimal),
                   "minimal role parses with defaults");
    TEST_ASSERT_EQ(0u, minimal.color, "minimal role color defaults zero");
    TEST_ASSERT_EQ(1, minimal.icon.is_null, "minimal role icon defaults null");
    TEST_ASSERT_EQ(0, minimal.tags.bot_id.is_set, "minimal role tags default absent");
    dc_role_free(&minimal);

    dc_string_t flags_json;
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&flags_json),
                   "role flags boundary fixture initializes");
    for (size_t i = 0;
         i < sizeof(test_flag_boundaries) / sizeof(test_flag_boundaries[0]); i++) {
        TEST_ASSERT_EQ(DC_OK,
                       dc_string_printf(&flags_json,
                                        "{\"id\":\"1\",\"name\":\"x\","
                                        "\"flags\":%" PRIu64 "}",
                                        test_flag_boundaries[i]),
                       "role flags boundary fixture formats");
        dc_role_t boundary_role;
        memset(&boundary_role, 0, sizeof(boundary_role));
        TEST_ASSERT_EQ(DC_OK,
                       dc_role_from_json(dc_string_cstr(&flags_json), &boundary_role),
                       "role accepts declared uint64 flag boundary");
        TEST_ASSERT_EQ(test_flag_boundaries[i], boundary_role.flags,
                       "role retains uint64 flag boundary");
        dc_role_free(&boundary_role);
    }
    dc_string_free(&flags_json);

    static const struct {
        const char* json;
        dc_status_t expected;
        const char* description;
    } cases[] = {
        {"[]", DC_ERROR_INVALID_FORMAT, "role root array rejected"},
        {"{\"name\":\"x\"}", DC_ERROR_NOT_FOUND, "role missing id rejected"},
        {"{\"id\":\"0\",\"name\":\"x\"}", DC_ERROR_INVALID_FORMAT,
         "role zero id rejected"},
        {"{\"id\":\"1\"}", DC_ERROR_NOT_FOUND, "role missing name rejected"},
        {"{\"id\":1,\"name\":\"x\"}", DC_ERROR_INVALID_FORMAT,
         "role numeric id rejected"},
        {"{\"id\":\"1\",\"name\":2}", DC_ERROR_INVALID_FORMAT,
         "role numeric name rejected"},
        {"{\"id\":\"1\",\"name\":\"x\",\"color\":-1}", DC_ERROR_INVALID_FORMAT,
         "role negative color rejected"},
        {"{\"id\":\"1\",\"name\":\"x\",\"color\":4294967296}",
         DC_ERROR_INVALID_FORMAT, "role color above u32 rejected"},
        {"{\"id\":\"1\",\"name\":\"x\",\"position\":2147483648}",
         DC_ERROR_INVALID_FORMAT, "role position above int rejected"},
        {"{\"id\":\"1\",\"name\":\"x\",\"permissions\":8}",
         DC_ERROR_INVALID_FORMAT, "role numeric permissions rejected"},
        {"{\"id\":\"1\",\"name\":\"x\",\"hoist\":1}",
         DC_ERROR_INVALID_FORMAT, "role numeric bool rejected"},
        {"{\"id\":\"1\",\"name\":\"x\",\"icon\":5}",
         DC_ERROR_INVALID_FORMAT, "role numeric nullable icon rejected"},
        {"{\"id\":\"1\",\"name\":\"x\",\"tags\":[]}",
         DC_ERROR_INVALID_FORMAT, "role tags array rejected"},
        {"{\"id\":\"1\",\"name\":\"x\",\"tags\":{\"premium_subscriber\":\"yes\"}}",
         DC_ERROR_INVALID_FORMAT, "role marker tag string rejected"}
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        dc_role_t invalid;
        memset(&invalid, 0, sizeof(invalid));
        TEST_ASSERT_EQ(cases[i].expected, dc_role_from_json(cases[i].json, &invalid),
                       cases[i].description);
    }

    dc_role_list_t list;
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_role_list_init(NULL),
                   "role list init rejects NULL");
    dc_role_list_free(NULL);
    TEST_ASSERT_EQ(DC_OK, dc_role_list_init(&list), "role list init succeeds");
    dc_role_t item;
    TEST_ASSERT_EQ(DC_OK, dc_role_init(&item), "role list item initializes");
    item.id = 1;
    TEST_ASSERT_EQ(DC_OK, dc_string_set_cstr(&item.name, "owned"),
                   "role list item name assigns");
    TEST_ASSERT_EQ(DC_OK, dc_vec_push(&list.items, &item), "role list accepts owned item");
    dc_role_list_free(&list);
    TEST_ASSERT_EQ(0u, dc_vec_length(&list.items), "role list free clears vector");
    dc_role_list_free(&list);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_role_to_json(NULL, &serialized),
                   "role serializer rejects NULL model");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_role_to_json(&role, NULL),
                   "role serializer rejects NULL output");
}

static void test_guild_member_model(void) {
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_guild_member_init(NULL),
                   "guild member init rejects NULL");
    dc_guild_member_free(NULL);
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_guild_member_from_json(NULL, NULL),
                   "guild member parser rejects NULL arguments");

    const char* json =
        "{\"user\":{\"id\":\"100\",\"username\":\"member\"},\"nick\":\"M\","
        "\"avatar\":null,\"banner\":\"banner\",\"roles\":[\"10\",\"20\"],"
        "\"joined_at\":\"2024-02-29T12:34:56.789Z\","
        "\"premium_since\":\"2024-03-01T00:00:00+00:00\",\"deaf\":true,\"mute\":false,"
        "\"pending\":true,\"permissions\":\"18446744073709551615\","
        "\"communication_disabled_until\":\"2025-01-01T00:00:00Z\",\"flags\":4294967295}";
    dc_guild_member_t member;
    memset(&member, 0, sizeof(member));
    TEST_ASSERT_EQ(DC_OK, dc_guild_member_from_json(json, &member), "full guild member parses");
    TEST_ASSERT_EQ(1, member.has_user, "guild member has user");
    TEST_ASSERT_EQ(100ULL, member.user.id, "guild member user id parses");
    TEST_ASSERT_EQ(2u, dc_vec_length(&member.roles), "guild member role array parses");
    TEST_ASSERT_EQ(20ULL, *(const dc_snowflake_t*)dc_vec_at(&member.roles, (size_t)1),
                   "guild member second role parses");
    TEST_ASSERT_EQ(1, member.pending.is_set, "guild member pending presence parses");
    TEST_ASSERT_EQ(1, member.pending.value, "guild member pending value parses");
    TEST_ASSERT_EQ(UINT64_MAX, member.permissions.value,
                   "guild member maximum permissions parse");
    TEST_ASSERT_EQ(UINT32_MAX, member.flags, "guild member maximum flags parse");

    dc_string_t serialized;
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&serialized), "member JSON output initializes");
    TEST_ASSERT_EQ(DC_OK, dc_guild_member_to_json(&member, &serialized),
                   "full guild member serializes");
    dc_guild_member_t roundtrip;
    memset(&roundtrip, 0, sizeof(roundtrip));
    TEST_ASSERT_EQ(DC_OK, dc_guild_member_from_json(dc_string_cstr(&serialized), &roundtrip),
                   "serialized guild member reparses");
    TEST_ASSERT_EQ(member.user.id, roundtrip.user.id,
                   "guild member roundtrip preserves user id");
    TEST_ASSERT_EQ(dc_vec_length(&member.roles), dc_vec_length(&roundtrip.roles),
                   "guild member roundtrip preserves roles");
    TEST_ASSERT_EQ(member.permissions.value, roundtrip.permissions.value,
                   "guild member roundtrip preserves permissions");
    dc_guild_member_free(&roundtrip);
    dc_string_free(&serialized);
    dc_guild_member_free(&member);
    dc_guild_member_free(&member);

    dc_guild_member_t minimal;
    memset(&minimal, 0, sizeof(minimal));
    TEST_ASSERT_EQ(DC_OK, dc_guild_member_from_json("{}", &minimal),
                   "empty partial guild member parses");
    TEST_ASSERT_EQ(0, minimal.has_user, "partial guild member may omit user");
    TEST_ASSERT_EQ(1, minimal.nick.is_null, "missing member nick defaults null");
    TEST_ASSERT_EQ(0u, dc_vec_length(&minimal.roles), "missing member roles defaults empty");
    TEST_ASSERT_EQ(0, minimal.pending.is_set, "missing member pending defaults unset");
    dc_guild_member_free(&minimal);

    static const struct {
        const char* json;
        dc_status_t expected;
        const char* description;
    } cases[] = {
        {"[]", DC_ERROR_INVALID_FORMAT, "member root array rejected"},
        {"{\"user\":[]}", DC_ERROR_INVALID_FORMAT, "member user array rejected"},
        {"{\"nick\":3}", DC_ERROR_INVALID_FORMAT, "member numeric nick rejected"},
        {"{\"roles\":{}}", DC_ERROR_INVALID_FORMAT, "member roles object rejected"},
        {"{\"roles\":[1]}", DC_ERROR_INVALID_FORMAT, "member numeric role rejected"},
        {"{\"joined_at\":\"not-a-date\"}", DC_ERROR_INVALID_FORMAT,
         "member invalid join timestamp rejected"},
        {"{\"premium_since\":\"not-a-date\"}", DC_ERROR_INVALID_FORMAT,
         "member invalid premium timestamp rejected"},
        {"{\"deaf\":1}", DC_ERROR_INVALID_FORMAT, "member numeric deaf flag rejected"},
        {"{\"pending\":\"yes\"}", DC_ERROR_INVALID_FORMAT,
         "member string pending flag rejected"},
        {"{\"permissions\":8}", DC_ERROR_INVALID_FORMAT,
         "member numeric permissions rejected"},
        {"{\"flags\":-1}", DC_ERROR_INVALID_FORMAT, "member negative flags rejected"},
        {"{\"flags\":4294967296}", DC_ERROR_INVALID_FORMAT,
         "member flags above u32 rejected"}
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        dc_guild_member_t invalid;
        memset(&invalid, 0, sizeof(invalid));
        TEST_ASSERT_EQ(cases[i].expected,
                       dc_guild_member_from_json(cases[i].json, &invalid),
                       cases[i].description);
    }

    dc_guild_member_list_t list;
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_guild_member_list_init(NULL),
                   "guild member list init rejects NULL");
    dc_guild_member_list_free(NULL);
    TEST_ASSERT_EQ(DC_OK, dc_guild_member_list_init(&list),
                   "guild member list initializes");
    dc_guild_member_t list_item;
    TEST_ASSERT_EQ(DC_OK, dc_guild_member_init(&list_item),
                   "guild member list item initializes");
    TEST_ASSERT_EQ(DC_OK, dc_vec_push(&list.items, &list_item),
                   "guild member list accepts owned item");
    dc_guild_member_list_free(&list);
    TEST_ASSERT_EQ(0u, dc_vec_length(&list.items), "guild member list free clears vector");
    dc_guild_member_list_free(&list);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_guild_member_to_json(NULL, &serialized),
                   "guild member serializer rejects NULL model");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_guild_member_to_json(&member, NULL),
                   "guild member serializer rejects NULL output");
}

static void test_channel_model(void) {
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_channel_init(NULL), "channel init rejects NULL");
    dc_channel_free(NULL);
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_channel_from_json(NULL, NULL),
                   "channel parser rejects NULL arguments");

    const char* json =
        "{\"id\":\"500\",\"type\":15,\"guild_id\":\"1\",\"parent_id\":\"2\","
        "\"last_message_id\":\"3\",\"owner_id\":\"4\",\"application_id\":\"5\","
        "\"name\":\"forum\",\"topic\":\"A topic\",\"icon\":\"icon\","
        "\"last_pin_timestamp\":\"2024-01-01T00:00:00Z\",\"rtc_region\":\"us-east\","
        "\"position\":-1,\"nsfw\":true,\"bitrate\":96000,\"user_limit\":10,"
        "\"rate_limit_per_user\":5,\"default_auto_archive_duration\":1440,"
        "\"default_thread_rate_limit_per_user\":9,\"video_quality_mode\":2,"
        "\"message_count\":100,\"member_count\":12,\"flags\":18446744073709551615,"
        "\"permissions\":\"18446744073709551615\",\"total_message_sent\":120,"
        "\"permission_overwrites\":[{\"id\":\"1\",\"type\":0,\"allow\":\"8\",\"deny\":\"4\"},"
        "{\"id\":\"9\",\"type\":1,\"allow\":\"16\",\"deny\":\"0\"}],"
        "\"thread_metadata\":{\"archived\":false,\"auto_archive_duration\":60,"
        "\"archive_timestamp\":\"2024-01-01T00:00:00.000Z\",\"locked\":true,"
        "\"invitable\":false,\"create_timestamp\":\"2023-12-01T00:00:00Z\"},"
        "\"member\":{\"id\":\"500\",\"user_id\":\"100\","
        "\"join_timestamp\":\"2024-01-02T00:00:00Z\",\"flags\":4294967295},"
        "\"available_tags\":[{\"id\":\"60\",\"name\":\"Help\",\"moderated\":true,"
        "\"emoji_id\":null,\"emoji_name\":\"help\"}],\"applied_tags\":[\"60\"],"
        "\"default_reaction_emoji\":{\"emoji_id\":\"70\",\"emoji_name\":null},"
        "\"default_sort_order\":1,\"default_forum_layout\":2}";
    dc_channel_t channel;
    memset(&channel, 0, sizeof(channel));
    TEST_ASSERT_EQ(DC_OK, dc_channel_from_json(json, &channel), "full channel parses");
    TEST_ASSERT_EQ(500ULL, channel.id, "channel id parses");
    TEST_ASSERT_EQ(DC_CHANNEL_TYPE_GUILD_FORUM, channel.type, "channel type parses");
    TEST_ASSERT_EQ(1, channel.guild_id.is_set, "channel guild id present");
    TEST_ASSERT_EQ(-1, channel.position, "channel negative position parses");
    TEST_ASSERT_EQ(UINT64_MAX, channel.flags, "channel maximum parsed flags retained");
    TEST_ASSERT_EQ(UINT64_MAX, channel.permissions.value,
                   "channel maximum permissions parse");
    TEST_ASSERT_EQ(2u, dc_vec_length(&channel.permission_overwrites),
                   "channel permission overwrites parse");
    TEST_ASSERT_EQ(1, channel.has_thread_metadata, "channel thread metadata present");
    TEST_ASSERT_EQ(1, channel.thread_metadata.invitable.is_set,
                   "thread metadata optional invite flag present");
    TEST_ASSERT_EQ(0, channel.thread_metadata.invitable.value,
                   "thread metadata false invite flag preserved");
    TEST_ASSERT_EQ(1, channel.has_thread_member, "channel thread member present");
    TEST_ASSERT_EQ(UINT32_MAX, channel.thread_member.flags,
                   "thread member maximum flags parse");
    TEST_ASSERT_EQ(1u, dc_vec_length(&channel.available_tags),
                   "channel forum tags parse");
    const dc_channel_forum_tag_t* tag =
        (const dc_channel_forum_tag_t*)dc_vec_at(&channel.available_tags, (size_t)0);
    TEST_ASSERT_NOT_NULL(tag, "channel forum tag exists");
    if (tag) {
        TEST_ASSERT_STR_EQ("Help", dc_string_cstr(&tag->name), "channel forum tag name parses");
        TEST_ASSERT_EQ(1, tag->emoji_name.is_set, "channel forum tag emoji name present");
    }
    TEST_ASSERT_EQ(1, channel.has_default_reaction_emoji,
                   "channel default reaction object present");
    TEST_ASSERT_EQ(1, channel.default_reaction_emoji.emoji_id.is_set,
                   "channel default reaction id present");
    TEST_ASSERT_EQ(0, channel.default_reaction_emoji.emoji_name.is_set,
                   "channel null default reaction name maps absent");

    dc_string_t serialized;
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&serialized), "channel JSON output initializes");
    TEST_ASSERT_EQ(DC_OK, dc_channel_to_json(&channel, &serialized),
                   "full channel serializes");
    dc_channel_t roundtrip;
    memset(&roundtrip, 0, sizeof(roundtrip));
    TEST_ASSERT_EQ(DC_OK, dc_channel_from_json(dc_string_cstr(&serialized), &roundtrip),
                   "serialized channel reparses");
    TEST_ASSERT_EQ(channel.id, roundtrip.id, "channel roundtrip preserves id");
    TEST_ASSERT_EQ(channel.flags, roundtrip.flags, "channel roundtrip preserves flags");
    TEST_ASSERT_EQ(dc_vec_length(&channel.permission_overwrites),
                   dc_vec_length(&roundtrip.permission_overwrites),
                   "channel roundtrip preserves overwrites");
    TEST_ASSERT_EQ(1, roundtrip.has_thread_metadata,
                   "channel roundtrip preserves thread metadata");
    TEST_ASSERT_EQ(1u, dc_vec_length(&roundtrip.available_tags),
                   "channel roundtrip preserves forum tags");
    dc_channel_free(&roundtrip);
    dc_string_free(&serialized);
    dc_channel_free(&channel);
    dc_channel_free(&channel);

    dc_channel_t minimal;
    memset(&minimal, 0, sizeof(minimal));
    TEST_ASSERT_EQ(DC_OK, dc_channel_from_json("{\"id\":\"1\",\"type\":0}", &minimal),
                   "minimal channel parses");
    TEST_ASSERT_STR_EQ("", dc_string_cstr(&minimal.name), "minimal channel name defaults empty");
    TEST_ASSERT_EQ(0, minimal.guild_id.is_set, "minimal channel guild id defaults absent");
    TEST_ASSERT_EQ(0u, dc_vec_length(&minimal.permission_overwrites),
                   "minimal channel overwrites default empty");
    dc_channel_free(&minimal);

    dc_string_t flags_json;
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&flags_json),
                   "channel flags boundary fixture initializes");
    for (size_t i = 0;
         i < sizeof(test_flag_boundaries) / sizeof(test_flag_boundaries[0]); i++) {
        TEST_ASSERT_EQ(DC_OK,
                       dc_string_printf(&flags_json,
                                        "{\"id\":\"1\",\"type\":0,"
                                        "\"flags\":%" PRIu64 "}",
                                        test_flag_boundaries[i]),
                       "channel flags boundary fixture formats");
        dc_channel_t boundary_channel;
        memset(&boundary_channel, 0, sizeof(boundary_channel));
        TEST_ASSERT_EQ(DC_OK,
                       dc_channel_from_json(dc_string_cstr(&flags_json),
                                            &boundary_channel),
                       "channel accepts declared uint64 flag boundary");
        TEST_ASSERT_EQ(test_flag_boundaries[i], boundary_channel.flags,
                       "channel retains uint64 flag boundary");
        dc_channel_free(&boundary_channel);
    }
    dc_string_free(&flags_json);

    static const struct {
        const char* json;
        dc_status_t expected;
        const char* description;
    } cases[] = {
        {"[]", DC_ERROR_INVALID_FORMAT, "channel root array rejected"},
        {"{\"type\":0}", DC_ERROR_NOT_FOUND, "channel missing id rejected"},
        {"{\"id\":\"0\",\"type\":0}", DC_ERROR_INVALID_FORMAT,
         "channel zero id rejected"},
        {"{\"id\":\"1\"}", DC_ERROR_NOT_FOUND, "channel missing type rejected"},
        {"{\"id\":1,\"type\":0}", DC_ERROR_INVALID_FORMAT,
         "channel numeric id rejected"},
        {"{\"id\":\"1\",\"type\":\"0\"}", DC_ERROR_INVALID_FORMAT,
         "channel string type rejected"},
        {"{\"id\":\"1\",\"type\":2147483648}", DC_ERROR_INVALID_FORMAT,
         "channel type above int rejected"},
        {"{\"id\":\"1\",\"type\":0,\"position\":2147483648}",
         DC_ERROR_INVALID_FORMAT, "channel position above int rejected"},
        {"{\"id\":\"1\",\"type\":0,\"flags\":-1}", DC_ERROR_INVALID_FORMAT,
         "channel negative flags rejected"},
        {"{\"id\":\"1\",\"type\":0,\"flags\":18446744073709551616}",
         DC_ERROR_INVALID_FORMAT, "channel flags above u64 rejected"},
        {"{\"id\":\"1\",\"type\":0,\"last_pin_timestamp\":\"bad\"}",
         DC_ERROR_INVALID_FORMAT, "channel invalid pin timestamp rejected"},
        {"{\"id\":\"1\",\"type\":0,\"nsfw\":1}", DC_ERROR_INVALID_FORMAT,
         "channel numeric NSFW flag rejected"},
        {"{\"id\":\"1\",\"type\":0,\"permission_overwrites\":{}}",
         DC_ERROR_INVALID_FORMAT, "channel overwrite object rejected"},
        {"{\"id\":\"1\",\"type\":0,\"permission_overwrites\":[{\"id\":\"2\",\"type\":2}]}",
         DC_ERROR_INVALID_FORMAT, "channel invalid overwrite type rejected"},
        {"{\"id\":\"1\",\"type\":0,\"permission_overwrites\":[{\"id\":\"0\",\"type\":0}]}",
         DC_ERROR_INVALID_FORMAT, "channel overwrite zero id rejected"},
        {"{\"id\":\"1\",\"type\":0,\"thread_metadata\":[]}",
         DC_ERROR_INVALID_FORMAT, "channel thread metadata array rejected"},
        {"{\"id\":\"1\",\"type\":0,\"thread_metadata\":{\"archived\":false,\"auto_archive_duration\":60,\"archive_timestamp\":\"bad\"}}",
         DC_ERROR_INVALID_FORMAT, "channel invalid archive timestamp rejected"},
        {"{\"id\":\"1\",\"type\":0,\"member\":{\"join_timestamp\":\"2024-01-01T00:00:00Z\",\"flags\":-1}}",
         DC_ERROR_INVALID_FORMAT, "channel negative thread member flags rejected"},
        {"{\"id\":\"1\",\"type\":0,\"available_tags\":{}}",
         DC_ERROR_INVALID_FORMAT, "channel forum tag object rejected"},
        {"{\"id\":\"1\",\"type\":0,\"available_tags\":[{\"id\":\"0\",\"name\":\"x\"}]}",
         DC_ERROR_INVALID_FORMAT, "channel forum tag zero id rejected"},
        {"{\"id\":\"1\",\"type\":0,\"applied_tags\":[1]}",
         DC_ERROR_INVALID_FORMAT, "channel numeric applied tag rejected"},
        {"{\"id\":\"1\",\"type\":0,\"default_reaction_emoji\":[]}",
         DC_ERROR_INVALID_FORMAT, "channel default reaction array rejected"}
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        dc_channel_t invalid;
        memset(&invalid, 0, sizeof(invalid));
        TEST_ASSERT_EQ(cases[i].expected, dc_channel_from_json(cases[i].json, &invalid),
                       cases[i].description);
    }

    dc_channel_list_t list;
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_channel_list_init(NULL),
                   "channel list init rejects NULL");
    dc_channel_list_free(NULL);
    TEST_ASSERT_EQ(DC_OK, dc_channel_list_init(&list), "channel list initializes");
    dc_channel_t item;
    TEST_ASSERT_EQ(DC_OK, dc_channel_init(&item), "channel list item initializes");
    item.id = 1;
    TEST_ASSERT_EQ(DC_OK, dc_vec_push(&list.items, &item),
                   "channel list accepts owned item");
    dc_channel_list_free(&list);
    TEST_ASSERT_EQ(0u, dc_vec_length(&list.items), "channel list free clears vector");
    dc_channel_list_free(&list);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_channel_to_json(NULL, &serialized),
                   "channel serializer rejects NULL model");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_channel_to_json(&channel, NULL),
                   "channel serializer rejects NULL output");
}

static void test_guild_model(void) {
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_guild_init(NULL), "guild init rejects NULL");
    dc_guild_free(NULL);
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_guild_from_json(NULL, NULL),
                   "guild parser rejects NULL arguments");

    const char* json =
        "{\"id\":\"1000\",\"name\":\"Guild\",\"icon\":null,\"icon_hash\":\"ih\","
        "\"splash\":\"s\",\"discovery_splash\":null,\"owner\":false,\"owner_id\":\"10\","
        "\"permissions\":\"18446744073709551615\",\"afk_channel_id\":null,\"afk_timeout\":300,"
        "\"widget_enabled\":true,\"widget_channel_id\":\"11\",\"verification_level\":4,"
        "\"default_message_notifications\":1,\"explicit_content_filter\":2,\"mfa_level\":1,"
        "\"application_id\":\"12\",\"system_channel_id\":\"13\","
        "\"system_channel_flags\":9223372036854775807,\"rules_channel_id\":\"14\","
        "\"max_presences\":2147483647,\"max_members\":2147483647,\"vanity_url_code\":\"aci\","
        "\"description\":\"Description\",\"banner\":null,\"features\":[\"COMMUNITY\"],"
        "\"roles\":[{\"id\":\"1000\",\"name\":\"@everyone\",\"permissions\":\"0\"}],"
        "\"emojis\":[],\"welcome_screen\":null,\"stickers\":[],\"incidents_data\":null,"
        "\"premium_tier\":3,\"premium_subscription_count\":2147483647,"
        "\"preferred_locale\":\"ro\",\"public_updates_channel_id\":\"15\","
        "\"max_video_channel_users\":2147483647,\"max_stage_video_channel_users\":2147483647,"
        "\"approximate_member_count\":2147483647,\"approximate_presence_count\":0,"
        "\"nsfw_level\":3,\"premium_progress_bar_enabled\":true,"
        "\"safety_alerts_channel_id\":\"16\"}";
    dc_guild_t guild;
    memset(&guild, 0, sizeof(guild));
    TEST_ASSERT_EQ(DC_OK, dc_guild_from_json(json, &guild), "full guild parses");
    TEST_ASSERT_EQ(1000ULL, guild.id, "guild id parses");
    TEST_ASSERT_EQ(1, guild.owner.is_set, "guild owner optional present");
    TEST_ASSERT_EQ(0, guild.owner.value, "guild false owner value preserved");
    TEST_ASSERT_EQ(UINT64_MAX, guild.permissions.value, "guild max permissions parse");
    TEST_ASSERT_EQ(0, guild.afk_channel_id.is_set, "guild null optional snowflake maps absent");
    TEST_ASSERT_EQ(INT64_MAX, guild.system_channel_flags,
                   "guild max signed JSON system flags parse");
    TEST_ASSERT_EQ(INT32_MAX, guild.max_members.value, "guild max i32 count parses");
    TEST_ASSERT_EQ(1, guild.has_features, "guild features presence captured");
    TEST_ASSERT_EQ(1u, dc_vec_length(&guild.features), "guild feature parses");
    TEST_ASSERT_EQ(1, guild.has_roles, "guild roles presence captured");
    TEST_ASSERT_EQ(1u, dc_vec_length(&guild.roles.items), "guild typed role parses");
    TEST_ASSERT_EQ(1, guild.has_emojis, "empty guild emoji array remains present");
    TEST_ASSERT_EQ(0u, dc_vec_length(&guild.emojis.items), "empty guild emoji array stays empty");
    TEST_ASSERT_EQ(0, guild.has_welcome_screen, "null guild welcome screen maps absent");
    TEST_ASSERT_EQ(1, guild.approximate_presence_count.is_set,
                   "zero approximate presence is still present");
    TEST_ASSERT_EQ(0, guild.approximate_presence_count.value,
                   "zero approximate presence value preserved");

    dc_string_t serialized;
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&serialized), "guild JSON output initializes");
    TEST_ASSERT_EQ(DC_OK, dc_guild_to_json(&guild, &serialized), "full guild serializes");
    dc_guild_t roundtrip;
    memset(&roundtrip, 0, sizeof(roundtrip));
    TEST_ASSERT_EQ(DC_OK, dc_guild_from_json(dc_string_cstr(&serialized), &roundtrip),
                   "serialized guild reparses");
    TEST_ASSERT_EQ(guild.id, roundtrip.id, "guild roundtrip preserves id");
    TEST_ASSERT_EQ(guild.permissions.value, roundtrip.permissions.value,
                   "guild roundtrip preserves permissions");
    TEST_ASSERT_EQ(guild.system_channel_flags, roundtrip.system_channel_flags,
                   "guild roundtrip preserves system flags");
    TEST_ASSERT_EQ(1, roundtrip.has_features, "guild roundtrip preserves feature presence");
    TEST_ASSERT_EQ(1, roundtrip.has_roles, "guild roundtrip preserves role presence");
    dc_guild_free(&roundtrip);
    dc_string_free(&serialized);
    dc_guild_free(&guild);
    dc_guild_free(&guild);

    dc_guild_t minimal;
    memset(&minimal, 0, sizeof(minimal));
    TEST_ASSERT_EQ(DC_OK, dc_guild_from_json("{\"id\":\"1\",\"name\":\"g\"}", &minimal),
                   "minimal guild parses");
    TEST_ASSERT_STR_EQ("en-US", dc_string_cstr(&minimal.preferred_locale),
                       "minimal guild locale defaults en-US");
    TEST_ASSERT_EQ(1, minimal.icon.is_null, "minimal guild nullable icon defaults null");
    TEST_ASSERT_EQ(0, minimal.has_features, "minimal guild features absent");
    dc_guild_free(&minimal);

    static const struct {
        const char* json;
        dc_status_t expected;
        const char* description;
    } cases[] = {
        {"[]", DC_ERROR_INVALID_FORMAT, "guild root array rejected"},
        {"{\"name\":\"g\"}", DC_ERROR_NOT_FOUND, "guild missing id rejected"},
        {"{\"id\":\"1\"}", DC_ERROR_NOT_FOUND, "guild missing name rejected"},
        {"{\"id\":1,\"name\":\"g\"}", DC_ERROR_INVALID_FORMAT,
         "guild numeric id rejected"},
        {"{\"id\":\"1\",\"name\":2}", DC_ERROR_INVALID_FORMAT,
         "guild numeric name rejected"},
        {"{\"id\":\"1\",\"name\":\"g\",\"owner\":1}", DC_ERROR_INVALID_FORMAT,
         "guild numeric optional bool rejected"},
        {"{\"id\":\"1\",\"name\":\"g\",\"permissions\":8}",
         DC_ERROR_INVALID_FORMAT, "guild numeric permissions rejected"},
        {"{\"id\":\"1\",\"name\":\"g\",\"features\":{}}",
         DC_ERROR_INVALID_FORMAT, "guild feature object rejected"},
        {"{\"id\":\"1\",\"name\":\"g\",\"features\":[1]}",
         DC_ERROR_INVALID_FORMAT, "guild numeric feature rejected"},
        {"{\"id\":\"1\",\"name\":\"g\",\"roles\":{}}",
         DC_ERROR_INVALID_FORMAT, "guild role object rejected"},
        {"{\"id\":\"1\",\"name\":\"g\",\"emojis\":{}}",
         DC_ERROR_INVALID_FORMAT, "guild emoji object rejected"},
        {"{\"id\":\"1\",\"name\":\"g\",\"welcome_screen\":[]}",
         DC_ERROR_INVALID_FORMAT, "guild welcome screen array rejected"},
        {"{\"id\":\"1\",\"name\":\"g\",\"stickers\":{}}",
         DC_ERROR_INVALID_FORMAT, "guild sticker object rejected"},
        {"{\"id\":\"1\",\"name\":\"g\",\"incidents_data\":[]}",
         DC_ERROR_INVALID_FORMAT, "guild incidents array rejected"},
        {"{\"id\":\"1\",\"name\":\"g\",\"max_members\":2147483648}",
         DC_ERROR_INVALID_FORMAT, "guild optional count above i32 rejected"},
        {"{\"id\":\"1\",\"name\":\"g\",\"system_channel_flags\":-1}",
         DC_ERROR_INVALID_FORMAT, "guild negative system flags rejected"},
        {"{\"id\":\"1\",\"name\":\"g\",\"afk_timeout\":2147483648}",
         DC_ERROR_INVALID_FORMAT, "guild timeout above int rejected"},
        {"{\"id\":\"1\",\"name\":\"g\",\"preferred_locale\":1}",
         DC_ERROR_INVALID_FORMAT, "guild numeric locale rejected"}
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        dc_guild_t invalid;
        memset(&invalid, 0, sizeof(invalid));
        TEST_ASSERT_EQ(cases[i].expected, dc_guild_from_json(cases[i].json, &invalid),
                       cases[i].description);
    }

    dc_guild_t invalid_serialize;
    TEST_ASSERT_EQ(DC_OK, dc_guild_init(&invalid_serialize),
                   "guild invalid serialization fixture initializes");
    invalid_serialize.system_channel_flags = UINT64_MAX;
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&serialized),
                   "guild invalid serialization output initializes");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_guild_to_json(&invalid_serialize, &serialized),
                   "guild serializer rejects system flags above signed JSON range");
    dc_string_free(&serialized);
    dc_guild_free(&invalid_serialize);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_guild_to_json(NULL, &serialized),
                   "guild serializer rejects NULL model");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_guild_to_json(&guild, NULL),
                   "guild serializer rejects NULL output");
}

static void test_embed_and_message_init_contracts(void) {
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_embed_init(NULL), "embed init rejects NULL");
    dc_embed_free(NULL);
    dc_embed_t embed;
    TEST_ASSERT_EQ(DC_OK, dc_embed_init(&embed), "embed init succeeds");
    TEST_ASSERT_EQ(1, embed.title.is_null, "embed title starts null");
    TEST_ASSERT_EQ(0u, dc_vec_length(&embed.fields), "embed fields start empty");
    dc_embed_field_t field;
    memset(&field, 0, sizeof(field));
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&field.name), "embed field name initializes");
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&field.value), "embed field value initializes");
    TEST_ASSERT_EQ(DC_OK, dc_string_set_cstr(&field.name, "Name"), "embed field name assigns");
    TEST_ASSERT_EQ(DC_OK, dc_string_set_cstr(&field.value, "Value"), "embed field value assigns");
    TEST_ASSERT_EQ(DC_OK, dc_vec_push(&embed.fields, &field), "embed accepts owned field");
    dc_embed_free(&embed);
    dc_embed_free(&embed);

    dc_embed_footer_t footer;
    memset(&footer, 0, sizeof(footer));
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&footer.text), "embed footer text initializes");
    TEST_ASSERT_EQ(DC_OK, dc_nullable_string_init(&footer.icon_url),
                   "embed footer icon initializes");
    TEST_ASSERT_EQ(DC_OK, dc_nullable_string_init(&footer.proxy_icon_url),
                   "embed footer proxy initializes");
    dc_embed_footer_free(&footer);
    dc_embed_footer_free(&footer);
    TEST_ASSERT_NULL(footer.text.data, "embed footer free is idempotent");

    dc_embed_image_t image;
    memset(&image, 0, sizeof(image));
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&image.url), "embed image URL initializes");
    TEST_ASSERT_EQ(DC_OK, dc_nullable_string_init(&image.proxy_url),
                   "embed image proxy initializes");
    dc_embed_image_free(&image);
    dc_embed_image_free(&image);
    TEST_ASSERT_NULL(image.url.data, "embed image free is idempotent");

    dc_embed_thumbnail_t thumbnail;
    memset(&thumbnail, 0, sizeof(thumbnail));
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&thumbnail.url), "embed thumbnail URL initializes");
    TEST_ASSERT_EQ(DC_OK, dc_nullable_string_init(&thumbnail.proxy_url),
                   "embed thumbnail proxy initializes");
    dc_embed_thumbnail_free(&thumbnail);
    dc_embed_thumbnail_free(&thumbnail);
    TEST_ASSERT_NULL(thumbnail.url.data, "embed thumbnail free is idempotent");

    dc_embed_video_t video;
    memset(&video, 0, sizeof(video));
    TEST_ASSERT_EQ(DC_OK, dc_nullable_string_init(&video.url), "embed video URL initializes");
    TEST_ASSERT_EQ(DC_OK, dc_nullable_string_init(&video.proxy_url),
                   "embed video proxy initializes");
    dc_embed_video_free(&video);
    dc_embed_video_free(&video);
    TEST_ASSERT_NULL(video.url.value.data, "embed video free is idempotent");

    dc_embed_provider_t provider;
    memset(&provider, 0, sizeof(provider));
    TEST_ASSERT_EQ(DC_OK, dc_nullable_string_init(&provider.name),
                   "embed provider name initializes");
    TEST_ASSERT_EQ(DC_OK, dc_nullable_string_init(&provider.url),
                   "embed provider URL initializes");
    dc_embed_provider_free(&provider);
    dc_embed_provider_free(&provider);
    TEST_ASSERT_NULL(provider.name.value.data, "embed provider free is idempotent");

    dc_embed_author_t author;
    memset(&author, 0, sizeof(author));
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&author.name), "embed author name initializes");
    TEST_ASSERT_EQ(DC_OK, dc_nullable_string_init(&author.url),
                   "embed author URL initializes");
    TEST_ASSERT_EQ(DC_OK, dc_nullable_string_init(&author.icon_url),
                   "embed author icon initializes");
    TEST_ASSERT_EQ(DC_OK, dc_nullable_string_init(&author.proxy_icon_url),
                   "embed author proxy initializes");
    dc_embed_author_free(&author);
    dc_embed_author_free(&author);
    TEST_ASSERT_NULL(author.name.data, "embed author free is idempotent");

    memset(&field, 0, sizeof(field));
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&field.name), "standalone embed field name initializes");
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&field.value), "standalone embed field value initializes");
    dc_embed_field_free(&field);
    dc_embed_field_free(&field);
    TEST_ASSERT_NULL(field.name.data, "embed field free is idempotent");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_message_reference_init(NULL),
                   "message reference init rejects NULL");
    dc_message_reference_free(NULL);
    dc_message_reference_t reference;
    TEST_ASSERT_EQ(DC_OK, dc_message_reference_init(&reference),
                   "message reference init succeeds");
    TEST_ASSERT_EQ(1, reference.fail_if_not_exists,
                   "message reference defaults fail-if-not-exists true");
    dc_message_reference_free(&reference);
    TEST_ASSERT_EQ(0, reference.fail_if_not_exists, "message reference free clears default");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_reaction_init(NULL),
                   "reaction init rejects NULL");
    dc_reaction_free(NULL);
    dc_reaction_t reaction;
    TEST_ASSERT_EQ(DC_OK, dc_reaction_init(&reaction), "reaction init succeeds");
    dc_string_t burst_color;
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&burst_color), "reaction burst color initializes");
    TEST_ASSERT_EQ(DC_OK, dc_string_set_cstr(&burst_color, "#ABCDEF"),
                   "reaction burst color assigns");
    TEST_ASSERT_EQ(DC_OK, dc_vec_push(&reaction.burst_colors, &burst_color),
                   "reaction accepts owned burst color");
    dc_reaction_free(&reaction);
    dc_reaction_free(&reaction);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_sticker_item_init(NULL),
                   "sticker item init rejects NULL");
    dc_sticker_item_free(NULL);
    dc_sticker_item_t sticker;
    TEST_ASSERT_EQ(DC_OK, dc_sticker_item_init(&sticker), "sticker item init succeeds");
    dc_sticker_item_free(&sticker);
    dc_sticker_item_free(&sticker);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_channel_mention_init(NULL),
                   "channel mention init rejects NULL");
    dc_channel_mention_free(NULL);
    dc_channel_mention_t mention;
    TEST_ASSERT_EQ(DC_OK, dc_channel_mention_init(&mention), "channel mention init succeeds");
    dc_channel_mention_free(&mention);
    dc_channel_mention_free(&mention);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_role_subscription_data_init(NULL),
                   "role subscription init rejects NULL");
    dc_role_subscription_data_free(NULL);
    dc_role_subscription_data_t subscription;
    TEST_ASSERT_EQ(DC_OK, dc_role_subscription_data_init(&subscription),
                   "role subscription init succeeds");
    dc_role_subscription_data_free(&subscription);
    dc_role_subscription_data_free(&subscription);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_message_call_init(NULL),
                   "message call init rejects NULL");
    dc_message_call_free(NULL);
    dc_message_call_t call;
    TEST_ASSERT_EQ(DC_OK, dc_message_call_init(&call), "message call init succeeds");
    TEST_ASSERT_EQ(1, call.ended_timestamp.is_null, "message call end starts null");
    dc_message_call_free(&call);
    dc_message_call_free(&call);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_message_activity_init(NULL),
                   "message activity init rejects NULL");
    dc_message_activity_free(NULL);
    dc_message_activity_t activity;
    TEST_ASSERT_EQ(DC_OK, dc_message_activity_init(&activity),
                   "message activity init succeeds");
    TEST_ASSERT_EQ(0, activity.party_id.is_set, "message activity party starts absent");
    dc_message_activity_free(&activity);
    dc_message_activity_free(&activity);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_message_init(NULL), "message init rejects NULL");
    dc_message_free(NULL);
    dc_message_t message;
    TEST_ASSERT_EQ(DC_OK, dc_message_init(&message), "message init succeeds");
    TEST_ASSERT_EQ(1, message.edited_timestamp.is_null, "message edit timestamp starts null");
    TEST_ASSERT_EQ(1, message.message_reference.fail_if_not_exists,
                   "message nested reference has documented default");
    TEST_ASSERT_EQ(0u, dc_vec_length(&message.attachments),
                   "message attachment vector starts empty");
    dc_message_free(&message);
    dc_message_free(&message);
}

static dc_status_t parse_voice_fixture(const char* json, dc_voice_state_t* voice) {
    dc_json_doc_t doc;
    dc_status_t st = dc_json_parse(json, &doc);
    if (st != DC_OK) return st;
    st = dc_voice_state_init(voice);
    if (st == DC_OK) st = dc_json_model_voice_state_from_val(doc.root, voice);
    dc_json_doc_free(&doc);
    if (st != DC_OK) dc_voice_state_free(voice);
    return st;
}

static dc_status_t parse_presence_fixture(const char* json, dc_presence_t* presence) {
    dc_json_doc_t doc;
    dc_status_t st = dc_json_parse(json, &doc);
    if (st != DC_OK) return st;
    st = dc_presence_init(presence);
    if (st == DC_OK) st = dc_json_model_presence_from_val(doc.root, presence);
    dc_json_doc_free(&doc);
    if (st != DC_OK) dc_presence_free(presence);
    return st;
}

static dc_status_t parse_attachment_fixture(const char* json, dc_attachment_t* attachment) {
    dc_json_doc_t doc;
    dc_status_t st = dc_json_parse(json, &doc);
    if (st != DC_OK) return st;
    st = dc_attachment_init(attachment);
    if (st == DC_OK) st = dc_json_model_attachment_from_val(doc.root, attachment);
    dc_json_doc_free(&doc);
    if (st != DC_OK) dc_attachment_free(attachment);
    return st;
}

static dc_status_t parse_embed_fixture(const char* json, dc_embed_t* embed) {
    dc_json_doc_t doc;
    dc_status_t st = dc_json_parse(json, &doc);
    if (st != DC_OK) return st;
    st = dc_embed_init(embed);
    if (st == DC_OK) st = dc_json_model_embed_from_val(doc.root, embed);
    dc_json_doc_free(&doc);
    if (st != DC_OK) dc_embed_free(embed);
    return st;
}

static dc_status_t parse_component_fixture(const char* json, dc_component_t* component) {
    dc_json_doc_t doc;
    dc_status_t st = dc_json_parse(json, &doc);
    if (st != DC_OK) return st;
    st = dc_component_init(component);
    if (st == DC_OK) st = dc_json_model_component_from_val(doc.root, component);
    dc_json_doc_free(&doc);
    if (st != DC_OK) dc_component_free(component);
    return st;
}

static void test_embedded_json_models(void) {
    dc_voice_state_t voice;
    TEST_ASSERT_EQ(DC_OK,
                   parse_voice_fixture(
                       "{\"guild_id\":\"1\",\"channel_id\":\"2\",\"user_id\":\"3\","
                       "\"session_id\":\"session\",\"deaf\":true,\"mute\":false,"
                       "\"self_deaf\":true,\"self_mute\":false,\"self_stream\":true,"
                       "\"self_video\":true,\"suppress\":false,"
                       "\"request_to_speak_timestamp\":\"2024-01-01T00:00:00Z\"}",
                       &voice),
                   "full voice state parses");
    TEST_ASSERT_EQ(1, voice.guild_id.is_set, "voice guild id present");
    TEST_ASSERT_EQ(2ULL, voice.channel_id, "voice channel id parses");
    TEST_ASSERT_EQ(1, voice.self_stream, "voice stream flag parses");
    TEST_ASSERT_EQ(0, voice.request_to_speak_timestamp.is_null,
                   "voice request timestamp present");
    dc_voice_state_free(&voice);
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND, parse_voice_fixture("{}", &voice),
                   "voice missing channel id rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   parse_voice_fixture("{\"channel_id\":\"2\",\"user_id\":\"3\",\"deaf\":1}",
                                       &voice),
                   "voice numeric bool rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   parse_voice_fixture("{\"channel_id\":2,\"user_id\":\"3\"}", &voice),
                   "voice numeric snowflake rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   parse_voice_fixture("{\"channel_id\":\"0\",\"user_id\":\"3\"}",
                                       &voice),
                   "voice zero channel id rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   parse_voice_fixture("{\"channel_id\":\"2\",\"user_id\":\"0\"}",
                                       &voice),
                   "voice zero user id rejected");
    TEST_ASSERT_EQ(DC_PRESENCE_STATUS_ONLINE, dc_presence_status_from_string("online"),
                   "presence online string maps online");
    TEST_ASSERT_EQ(DC_PRESENCE_STATUS_IDLE, dc_presence_status_from_string("idle"),
                   "presence idle string maps idle");
    TEST_ASSERT_EQ(DC_PRESENCE_STATUS_DND, dc_presence_status_from_string("dnd"),
                   "presence dnd string maps dnd");
    TEST_ASSERT_EQ(DC_PRESENCE_STATUS_OFFLINE, dc_presence_status_from_string("offline"),
                   "presence offline string maps offline");
    TEST_ASSERT_EQ(DC_PRESENCE_STATUS_OFFLINE, dc_presence_status_from_string("unknown"),
                   "unknown presence string maps offline");
    TEST_ASSERT_EQ(DC_PRESENCE_STATUS_OFFLINE, dc_presence_status_from_string(NULL),
                   "NULL presence string maps offline");

    dc_presence_t presence;
    TEST_ASSERT_EQ(DC_OK,
                   parse_presence_fixture(
                       "{\"user\":{\"id\":\"4\"},\"status\":\"idle\","
                       "\"activities\":[{\"name\":\"Game\"}],"
                       "\"client_status\":{\"desktop\":\"idle\"}}",
                       &presence),
                   "full presence parses");
    TEST_ASSERT_EQ(4ULL, presence.user_id, "presence user id parses");
    TEST_ASSERT_EQ(DC_PRESENCE_STATUS_IDLE, presence.status, "presence status enum parses");
    TEST_ASSERT_EQ(1, presence.has_activities, "presence activities captured");
    TEST_ASSERT_EQ(1, presence.has_client_status, "presence client status captured");
    TEST_ASSERT_NOT_NULL(strstr(dc_string_cstr(&presence.activities_json), "Game"),
                         "presence raw activities retain content");
    dc_presence_free(&presence);
    TEST_ASSERT_EQ(DC_OK, parse_presence_fixture("{}", &presence),
                   "empty presence defaults offline");
    TEST_ASSERT_EQ(DC_PRESENCE_STATUS_OFFLINE, presence.status,
                   "empty presence enum is offline");
    dc_presence_free(&presence);
    TEST_ASSERT_EQ(DC_OK, parse_presence_fixture("{\"user\":null}", &presence),
                   "presence null user defaults to absent");
    dc_presence_free(&presence);
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND,
                   parse_presence_fixture("{\"user\":{}}", &presence),
                   "presence empty user object rejects missing id");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   parse_presence_fixture("{\"user\":[]}", &presence),
                   "presence user array rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   parse_presence_fixture("{\"user\":{\"id\":1}}", &presence),
                   "presence malformed user id rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   parse_presence_fixture("{\"user\":{\"id\":\"0\"}}", &presence),
                   "presence zero user id rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   parse_presence_fixture("{\"activities\":{}}", &presence),
                   "presence activities object rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   parse_presence_fixture("{\"client_status\":[]}", &presence),
                   "presence client status array rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   parse_presence_fixture("{\"status\":1}", &presence),
                   "presence numeric status rejected");

    dc_attachment_t attachment;
    TEST_ASSERT_EQ(DC_OK,
                   parse_attachment_fixture(
                       "{\"id\":\"9\",\"filename\":\"file.png\",\"description\":null,"
                       "\"content_type\":\"image/png\",\"size\":123,"
                       "\"url\":\"https://cdn.example/file.png\","
                       "\"proxy_url\":\"https://proxy.example/file.png\","
                       "\"height\":1080,\"width\":1920,\"ephemeral\":true}",
                       &attachment),
                   "full attachment parses");
    TEST_ASSERT_EQ(9ULL, attachment.id, "attachment id parses");
    TEST_ASSERT_EQ((size_t)123, attachment.size, "attachment size parses");
    TEST_ASSERT_EQ(1, attachment.description.is_null, "attachment null description parses");
    TEST_ASSERT_EQ(1, attachment.height.is_set, "attachment height present");
    TEST_ASSERT_EQ(1080ULL, attachment.height.value, "attachment height parses");
    TEST_ASSERT_EQ(1, attachment.ephemeral, "attachment ephemeral flag parses");
    dc_attachment_free(&attachment);
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND, parse_attachment_fixture("{}", &attachment),
                   "attachment missing id rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   parse_attachment_fixture(
                       "{\"id\":\"0\",\"filename\":\"f\",\"size\":1,\"url\":\"u\",\"proxy_url\":\"p\"}",
                       &attachment),
                   "attachment zero id rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   parse_attachment_fixture(
                       "{\"id\":\"1\",\"filename\":\"f\",\"size\":-1,\"url\":\"u\",\"proxy_url\":\"p\"}",
                       &attachment),
                   "attachment negative size rejected");
    TEST_ASSERT_EQ(DC_OK,
                   parse_attachment_fixture(
                       "{\"id\":\"1\",\"filename\":\"f\",\"size\":0,\"url\":\"u\",\"proxy_url\":\"p\"}",
                       &attachment),
                   "attachment zero size accepted");
    TEST_ASSERT_EQ((size_t)0, attachment.size, "attachment zero size retained");
    dc_attachment_free(&attachment);

    dc_string_t size_fixture;
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&size_fixture),
                   "attachment size boundary fixture initializes");
    TEST_ASSERT_EQ(
        DC_OK,
        dc_string_printf(&size_fixture,
                         "{\"id\":\"1\",\"filename\":\"f\",\"size\":%" PRIuMAX
                         ",\"url\":\"u\",\"proxy_url\":\"p\"}",
                         (uintmax_t)SIZE_MAX),
        "attachment SIZE_MAX fixture formats");
    TEST_ASSERT_EQ(DC_OK,
                   parse_attachment_fixture(dc_string_cstr(&size_fixture), &attachment),
                   "attachment SIZE_MAX accepted");
    TEST_ASSERT_EQ(SIZE_MAX, attachment.size, "attachment SIZE_MAX retained");
    dc_attachment_free(&attachment);
#if SIZE_MAX < UINT64_MAX
    TEST_ASSERT_EQ(
        DC_OK,
        dc_string_printf(&size_fixture,
                         "{\"id\":\"1\",\"filename\":\"f\",\"size\":%" PRIu64
                         ",\"url\":\"u\",\"proxy_url\":\"p\"}",
                         (uint64_t)SIZE_MAX + UINT64_C(1)),
        "attachment one-over-SIZE_MAX fixture formats");
#else
    TEST_ASSERT_EQ(
        DC_OK,
        dc_string_set_cstr(
            &size_fixture,
            "{\"id\":\"1\",\"filename\":\"f\",\"size\":18446744073709551616,"
            "\"url\":\"u\",\"proxy_url\":\"p\"}"),
        "attachment one-over-uint64 fixture assigns");
#endif
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   parse_attachment_fixture(dc_string_cstr(&size_fixture), &attachment),
                   "attachment one-over-target size rejected");
    dc_string_free(&size_fixture);
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   parse_attachment_fixture(
                       "{\"id\":\"1\",\"filename\":\"f\",\"size\":1,\"url\":\"u\",\"proxy_url\":\"p\",\"height\":-1}",
                       &attachment),
                   "attachment negative height rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   parse_attachment_fixture(
                       "{\"id\":\"1\",\"filename\":\"f\",\"size\":1,\"url\":\"u\",\"proxy_url\":\"p\",\"width\":\"1\"}",
                       &attachment),
                   "attachment string width rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   parse_attachment_fixture(
                       "{\"id\":\"1\",\"filename\":\"f\",\"size\":1,\"url\":\"u\",\"proxy_url\":\"p\",\"ephemeral\":1}",
                       &attachment),
                   "attachment numeric ephemeral flag rejected");

    dc_embed_t parsed_embed;
    TEST_ASSERT_EQ(DC_OK,
                   parse_embed_fixture(
                       "{\"title\":\"Title\",\"type\":\"rich\",\"description\":null,"
                       "\"url\":\"https://example.test\",\"timestamp\":\"2024-01-01T00:00:00Z\","
                       "\"color\":16711935,\"footer\":{\"text\":\"Footer\",\"icon_url\":null},"
                       "\"image\":{\"url\":\"https://example.test/i.png\",\"height\":100,\"width\":200},"
                       "\"thumbnail\":{\"url\":\"https://example.test/t.png\",\"height\":10,\"width\":20},"
                       "\"video\":{\"url\":null,\"height\":720,\"width\":1280},"
                       "\"provider\":{\"name\":\"Provider\",\"url\":null},"
                       "\"author\":{\"name\":\"Author\",\"url\":\"https://example.test/a\"},"
                       "\"fields\":[{\"name\":\"N\",\"value\":\"V\",\"inline\":true}]}",
                       &parsed_embed),
                   "full embed parses");
    TEST_ASSERT_EQ(0, parsed_embed.title.is_null, "embed title present");
    TEST_ASSERT_EQ(1, parsed_embed.description.is_null, "embed null description parses");
    TEST_ASSERT_EQ(1, parsed_embed.has_footer, "embed footer present");
    TEST_ASSERT_EQ(1, parsed_embed.has_image, "embed image present");
    TEST_ASSERT_EQ(100, parsed_embed.image.height, "embed image height parses");
    TEST_ASSERT_EQ(1, parsed_embed.has_thumbnail, "embed thumbnail present");
    TEST_ASSERT_EQ(1, parsed_embed.has_video, "embed video present");
    TEST_ASSERT_EQ(1, parsed_embed.has_provider, "embed provider present");
    TEST_ASSERT_EQ(1, parsed_embed.has_author, "embed author present");
    TEST_ASSERT_EQ(1u, dc_vec_length(&parsed_embed.fields), "embed fields parse");
    dc_embed_free(&parsed_embed);

    TEST_ASSERT_EQ(DC_OK, parse_embed_fixture("{}", &parsed_embed),
                   "embed missing numeric fields defaults to zero");
    TEST_ASSERT_EQ(0, parsed_embed.color, "embed missing color defaults to zero");
    dc_embed_free(&parsed_embed);
    static const struct {
        const char* prefix;
        const char* suffix;
    } embed_numeric_fields[] = {
        { "{\"color\":", "}" },
        { "{\"image\":{\"url\":\"u\",\"height\":", "}}" },
        { "{\"image\":{\"url\":\"u\",\"width\":", "}}" },
        { "{\"thumbnail\":{\"url\":\"u\",\"height\":", "}}" },
        { "{\"thumbnail\":{\"url\":\"u\",\"width\":", "}}" },
        { "{\"video\":{\"height\":", "}}" },
        { "{\"video\":{\"width\":", "}}" }
    };
    _Static_assert(INT_MAX < INT64_MAX,
                   "embed one-over-int tests require int narrower than int64_t");
    dc_string_t embed_numeric_json;
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&embed_numeric_json),
                   "embed numeric matrix fixture initializes");
    for (size_t i = 0;
         i < sizeof(embed_numeric_fields) / sizeof(embed_numeric_fields[0]); i++) {
        TEST_ASSERT_EQ(DC_OK,
                       dc_string_printf(&embed_numeric_json, "%snull%s",
                                        embed_numeric_fields[i].prefix,
                                        embed_numeric_fields[i].suffix),
                       "embed null numeric fixture formats");
        TEST_ASSERT_EQ(DC_OK,
                       parse_embed_fixture(dc_string_cstr(&embed_numeric_json), &parsed_embed),
                       "embed null numeric field defaults to zero");
        dc_embed_free(&parsed_embed);

        TEST_ASSERT_EQ(DC_OK,
                       dc_string_printf(&embed_numeric_json, "%s\"large\"%s",
                                        embed_numeric_fields[i].prefix,
                                        embed_numeric_fields[i].suffix),
                       "embed wrong-type numeric fixture formats");
        TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                       parse_embed_fixture(dc_string_cstr(&embed_numeric_json), &parsed_embed),
                       "embed wrong-type numeric field is rejected");

        TEST_ASSERT_EQ(DC_OK,
                       dc_string_printf(&embed_numeric_json, "%s-1%s",
                                        embed_numeric_fields[i].prefix,
                                        embed_numeric_fields[i].suffix),
                       "embed negative numeric fixture formats");
        TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                       parse_embed_fixture(dc_string_cstr(&embed_numeric_json), &parsed_embed),
                       "embed negative numeric field is rejected");

        TEST_ASSERT_EQ(DC_OK,
                       dc_string_printf(&embed_numeric_json, "%s%" PRId64 "%s",
                                        embed_numeric_fields[i].prefix,
                                        (int64_t)INT_MAX,
                                        embed_numeric_fields[i].suffix),
                       "embed INT_MAX fixture formats");
        TEST_ASSERT_EQ(DC_OK,
                       parse_embed_fixture(dc_string_cstr(&embed_numeric_json), &parsed_embed),
                       "embed INT_MAX numeric field is accepted");
        dc_embed_free(&parsed_embed);

        TEST_ASSERT_EQ(DC_OK,
                       dc_string_printf(&embed_numeric_json, "%s%" PRId64 "%s",
                                        embed_numeric_fields[i].prefix,
                                        (int64_t)INT_MAX + INT64_C(1),
                                        embed_numeric_fields[i].suffix),
                       "embed one-over-INT_MAX fixture formats");
        TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                       parse_embed_fixture(dc_string_cstr(&embed_numeric_json), &parsed_embed),
                       "embed one-over-INT_MAX numeric field is rejected");
    }
    dc_string_free(&embed_numeric_json);

    TEST_ASSERT_EQ(DC_OK,
                   parse_embed_fixture("{\"timestamp\":null}", &parsed_embed),
                   "embed null timestamp accepted");
    dc_embed_free(&parsed_embed);
    TEST_ASSERT_EQ(DC_OK,
                   parse_embed_fixture(
                       "{\"timestamp\":\"2024-02-29T23:59:59.999+14:00\"}",
                       &parsed_embed),
                   "embed valid timestamp accepted");
    dc_embed_free(&parsed_embed);
    TEST_ASSERT_NEQ(DC_OK,
                    parse_embed_fixture("{\"timestamp\":\"2023-02-29T00:00:00Z\"}",
                                        &parsed_embed),
                    "embed invalid timestamp rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   parse_embed_fixture("{\"timestamp\":123}", &parsed_embed),
                   "embed numeric timestamp rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT, parse_embed_fixture("[]", &parsed_embed),
                   "embed root array rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   parse_embed_fixture("{\"title\":1}", &parsed_embed),
                   "embed numeric title rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   parse_embed_fixture("{\"footer\":[]}", &parsed_embed),
                   "embed footer array rejected");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND,
                   parse_embed_fixture("{\"footer\":{}}", &parsed_embed),
                   "embed footer missing text rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   parse_embed_fixture("{\"fields\":{}}", &parsed_embed),
                   "embed fields object rejected");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND,
                   parse_embed_fixture("{\"fields\":[{\"name\":\"N\"}]}", &parsed_embed),
                   "embed field missing value rejected");

    dc_component_t component;
    const char* component_json =
        "{\"type\":3,\"id\":2147483647,\"custom_id\":\"select\",\"placeholder\":\"Pick\","
        "\"min_values\":0,\"max_values\":2,\"disabled\":false,"
        "\"options\":[{\"label\":\"One\",\"value\":\"1\",\"description\":\"First\","
        "\"emoji\":{\"id\":\"5\",\"name\":\"one\",\"animated\":true},\"default\":true}],"
        "\"default_values\":[{\"id\":\"8\",\"type\":\"role\"}],\"channel_types\":[0,2]}";
    TEST_ASSERT_EQ(DC_OK, parse_component_fixture(component_json, &component),
                   "full select component parses");
    TEST_ASSERT_EQ(DC_COMPONENT_TYPE_STRING_SELECT, component.type, "component type parses");
    TEST_ASSERT_EQ(INT32_MAX, component.id.value, "component maximum i32 id parses");
    TEST_ASSERT_EQ(1u, dc_vec_length(&component.options), "component option parses");
    const dc_select_option_t* option =
        (const dc_select_option_t*)dc_vec_at(&component.options, (size_t)0);
    TEST_ASSERT_NOT_NULL(option, "component option exists");
    if (option) {
        TEST_ASSERT_NOT_NULL(option->emoji, "component option emoji parses");
        TEST_ASSERT_EQ(1, option->default_val.value, "component option default parses");
    }
    TEST_ASSERT_EQ(1u, dc_vec_length(&component.default_values),
                   "component default value parses");
    TEST_ASSERT_EQ(2u, dc_vec_length(&component.channel_types),
                   "component channel types parse");

    dc_json_mut_doc_t mutable_doc;
    dc_string_t component_output;
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_create(&mutable_doc),
                   "component mutable JSON initializes");
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&component_output),
                   "component JSON output initializes");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_component_to_mut(&mutable_doc, mutable_doc.root, &component),
                   "full select component serializes");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_serialize(&mutable_doc, &component_output),
                   "component mutable JSON renders");
    dc_component_t component_roundtrip;
    TEST_ASSERT_EQ(DC_OK,
                   parse_component_fixture(dc_string_cstr(&component_output), &component_roundtrip),
                   "serialized component reparses");
    TEST_ASSERT_EQ(component.type, component_roundtrip.type,
                   "component roundtrip preserves type");
    TEST_ASSERT_EQ(dc_vec_length(&component.options), dc_vec_length(&component_roundtrip.options),
                   "component roundtrip preserves options");
    dc_component_free(&component_roundtrip);
    dc_string_free(&component_output);
    dc_json_mut_doc_free(&mutable_doc);
    dc_component_free(&component);

    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT, parse_component_fixture("[]", &component),
                   "component root array rejected");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND, parse_component_fixture("{}", &component),
                   "component missing type rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   parse_component_fixture("{\"type\":\"2\"}", &component),
                   "component string type rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   parse_component_fixture("{\"type\":2,\"component_type\":3}", &component),
                   "component conflicting type fields rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   parse_component_fixture("{\"type\":2,\"id\":2147483648}", &component),
                   "component id above i32 rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   parse_component_fixture("{\"type\":3,\"options\":{}}", &component),
                   "component options object rejected");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND,
                   parse_component_fixture("{\"type\":3,\"options\":[{\"label\":\"x\"}]}",
                                           &component),
                   "component option missing value rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   parse_component_fixture("{\"type\":5,\"default_values\":[{\"id\":\"1\",\"type\":\"bad\"}]}",
                                           &component),
                   "component unknown default value type rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   parse_component_fixture("{\"type\":5,\"values\":[1]}", &component),
                   "component numeric snowflake value rejected");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   parse_component_fixture("{\"type\":22,\"values\":[1]}", &component),
                   "component numeric string value rejected");
}

static dc_status_t build_nested_message_json(size_t node_count, dc_string_t* json) {
    static const char prefix[] =
        "{\"id\":\"1\",\"channel_id\":\"2\","
        "\"author\":{\"id\":\"3\",\"username\":\"u\"},"
        "\"timestamp\":\"2024-01-01T00:00:00Z\",\"referenced_message\":";
    static const char leaf[] =
        "{\"id\":\"1\",\"channel_id\":\"2\","
        "\"author\":{\"id\":\"3\",\"username\":\"u\"},"
        "\"timestamp\":\"2024-01-01T00:00:00Z\"}";
    if (!json) return DC_ERROR_NULL_POINTER;
    if (node_count == 0u) return DC_ERROR_INVALID_PARAM;
    dc_status_t st = dc_string_clear(json);
    for (size_t i = 1; st == DC_OK && i < node_count; i++) {
        st = dc_string_append_cstr(json, prefix);
    }
    if (st == DC_OK) st = dc_string_append_cstr(json, leaf);
    for (size_t i = 1; st == DC_OK && i < node_count; i++) {
        st = dc_string_append_char(json, '}');
    }
    return st;
}

static void test_message_model(void) {
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_message_from_json(NULL, NULL),
                   "message parser rejects NULL arguments");

    const char* json =
        "{\"id\":\"900\",\"channel_id\":\"901\","
        "\"author\":{\"id\":\"100\",\"username\":\"author\",\"global_name\":\"Author\"},"
        "\"content\":\"Hello\",\"timestamp\":\"2024-01-01T00:00:00.000Z\","
        "\"edited_timestamp\":\"2024-01-01T00:01:00Z\",\"tts\":true,"
        "\"mention_everyone\":true,\"pinned\":true,\"type\":46,"
        "\"flags\":18446744073709551615,"
        "\"webhook_id\":\"902\",\"application_id\":\"903\","
        "\"application\":{\"id\":\"903\",\"name\":\"App\"},\"mention_roles\":[\"10\",\"20\"],"
        "\"thread\":{\"id\":\"904\",\"type\":11,\"name\":\"thread\"},"
        "\"components\":[{\"type\":2,\"custom_id\":\"button\",\"style\":1,\"label\":\"Click\"}],"
        "\"attachments\":[{\"id\":\"905\",\"filename\":\"a.txt\",\"description\":\"\","
        "\"content_type\":\"text/plain\",\"size\":5,\"url\":\"https://cdn.example/a\","
        "\"proxy_url\":\"https://proxy.example/a\",\"height\":64,\"width\":32,"
        "\"ephemeral\":true}],"
        "\"embeds\":[{\"title\":\"Embedded\",\"type\":\"rich\",\"description\":\"Body\","
        "\"url\":\"https://example/embed\",\"timestamp\":\"2024-01-01T00:00:00Z\","
        "\"color\":1122867,\"footer\":{\"text\":\"Footer\",\"icon_url\":\"\","
        "\"proxy_icon_url\":\"https://proxy/footer\"},"
        "\"image\":{\"url\":\"https://image\",\"proxy_url\":\"https://proxy/image\","
        "\"height\":480,\"width\":640},"
        "\"thumbnail\":{\"url\":\"https://thumb\",\"proxy_url\":null,"
        "\"height\":120,\"width\":160},"
        "\"video\":{\"url\":\"https://video\",\"proxy_url\":\"\","
        "\"height\":720,\"width\":1280},"
        "\"provider\":{\"name\":\"Provider\",\"url\":\"https://provider\"},"
        "\"author\":{\"name\":\"Embed Author\",\"url\":\"https://author\","
        "\"icon_url\":\"https://icon\",\"proxy_icon_url\":\"https://proxy/icon\"},"
        "\"fields\":[{\"name\":\"N\",\"value\":\"V\",\"inline\":true}]}],"
        "\"mentions\":[{\"id\":\"101\",\"username\":\"mentioned\","
        "\"member\":{\"nick\":\"M\",\"roles\":[\"10\"],\"joined_at\":\"2024-01-01T00:00:00Z\"}}],"
        "\"message_reference\":{\"type\":1,\"message_id\":\"800\",\"channel_id\":\"801\","
        "\"guild_id\":\"802\",\"fail_if_not_exists\":false},"
        "\"referenced_message\":{\"id\":\"800\",\"channel_id\":\"801\","
        "\"author\":{\"id\":\"102\",\"username\":\"referenced\"},\"content\":\"Earlier\","
        "\"timestamp\":\"2024-01-01T00:00:00Z\"},"
        "\"message_snapshots\":[{\"message\":{\"content\":\"snapshot\"}}],"
        "\"interaction_metadata\":{\"id\":\"700\",\"type\":2},\"nonce\":12345,"
        "\"reactions\":[{\"count\":3,\"count_details\":{\"burst\":1,\"normal\":2},"
        "\"me\":true,\"me_burst\":false,\"emoji\":{\"id\":null,\"name\":\"wave\"},"
        "\"burst_colors\":[\"#112233\",\"#AABBCC\"]}],"
        "\"sticker_items\":[{\"id\":\"906\",\"name\":\"Sticker\",\"format_type\":4}],"
        "\"mention_channels\":[{\"id\":\"907\",\"guild_id\":\"1\",\"type\":0,\"name\":\"general\"}],"
        "\"position\":2147483647,"
        "\"role_subscription_data\":{\"role_subscription_listing_id\":\"908\","
        "\"tier_name\":\"Gold\",\"total_months_subscribed\":12,\"is_renewal\":true},"
        "\"resolved\":{\"users\":{}},\"poll\":{\"question\":{\"text\":\"Q\"}},"
        "\"call\":{\"participants\":[\"100\",\"101\"],\"ended_timestamp\":null},"
        "\"activity\":{\"type\":1,\"party_id\":\"party\"}}";

    dc_message_t message;
    memset(&message, 0, sizeof(message));
    TEST_ASSERT_EQ(DC_OK, dc_message_from_json(json, &message), "full message parses");
    TEST_ASSERT_EQ(900ULL, message.id, "message id parses");
    TEST_ASSERT_EQ(901ULL, message.channel_id, "message channel id parses");
    TEST_ASSERT_EQ(UINT64_MAX, message.flags, "message maximum parsed flags retained");
    TEST_ASSERT_EQ(1, message.webhook_id.is_set, "message webhook id present");
    TEST_ASSERT_EQ(1, message.has_application, "message raw application captured");
    TEST_ASSERT_EQ(2u, dc_vec_length(&message.mention_roles), "message role mentions parse");
    TEST_ASSERT_EQ(1, message.has_thread, "message thread parses");
    TEST_ASSERT_EQ(1u, dc_vec_length(&message.components), "message components parse");
    TEST_ASSERT_EQ(1u, dc_vec_length(&message.attachments), "message attachments parse");
    TEST_ASSERT_EQ(1u, dc_vec_length(&message.embeds), "message embeds parse");
    TEST_ASSERT_EQ(1u, dc_vec_length(&message.mentions), "message user mentions parse");
    const dc_guild_member_t* mentioned =
        (const dc_guild_member_t*)dc_vec_at(&message.mentions, (size_t)0);
    TEST_ASSERT_NOT_NULL(mentioned, "message mentioned member exists");
    if (mentioned) {
        TEST_ASSERT_EQ(1, mentioned->has_user, "message mention preserves parent user");
        TEST_ASSERT_EQ(101ULL, mentioned->user.id, "message mention user id parses");
        TEST_ASSERT_STR_EQ("M", dc_string_cstr(&mentioned->nick.value),
                           "message mention partial member parses");
    }
    TEST_ASSERT_EQ(1, message.has_message_reference, "message reference present");
    TEST_ASSERT_EQ(DC_MESSAGE_REFERENCE_TYPE_FORWARD, message.message_reference.type,
                   "message reference type parses");
    TEST_ASSERT_EQ(0, message.message_reference.fail_if_not_exists,
                   "message reference false fail policy parses");
    TEST_ASSERT_NOT_NULL(message.referenced_message, "referenced message parses");
    if (message.referenced_message) {
        TEST_ASSERT_EQ(800ULL, message.referenced_message->id,
                       "referenced message id parses");
    }
    TEST_ASSERT_EQ(1, message.has_message_snapshots, "message snapshots captured");
    TEST_ASSERT_EQ(1, message.has_interaction_metadata, "interaction metadata captured");
    TEST_ASSERT_EQ(1, message.nonce.is_set, "numeric message nonce present");
    TEST_ASSERT_STR_EQ("12345", dc_string_cstr(&message.nonce.value),
                       "numeric message nonce normalized to string");
    TEST_ASSERT_EQ(1u, dc_vec_length(&message.reactions), "message reactions parse");
    const dc_reaction_t* reaction =
        (const dc_reaction_t*)dc_vec_at(&message.reactions, (size_t)0);
    TEST_ASSERT_NOT_NULL(reaction, "message reaction exists");
    if (reaction) {
        TEST_ASSERT_EQ(3, reaction->count, "message reaction count parses");
        TEST_ASSERT_EQ(2u, dc_vec_length(&reaction->burst_colors),
                       "message reaction burst colors parse");
    }
    TEST_ASSERT_EQ(1u, dc_vec_length(&message.sticker_items), "message sticker items parse");
    TEST_ASSERT_EQ(1u, dc_vec_length(&message.mention_channels),
                   "message channel mentions parse");
    TEST_ASSERT_EQ(1, message.position.is_set, "message position present");
    TEST_ASSERT_EQ(INT32_MAX, message.position.value, "message maximum i32 position parses");
    TEST_ASSERT_EQ(1, message.has_role_subscription_data,
                   "message role subscription data parses");
    TEST_ASSERT_EQ(1, message.has_resolved, "message raw resolved data captured");
    TEST_ASSERT_EQ(1, message.has_poll, "message raw poll captured");
    TEST_ASSERT_EQ(1, message.has_call, "message call parses");
    TEST_ASSERT_EQ(2u, dc_vec_length(&message.call.participants),
                   "message call participants parse");
    TEST_ASSERT_EQ(1, message.has_activity, "message activity parses");
    TEST_ASSERT_EQ(1, message.activity.party_id.is_set, "message activity party parses");

    dc_string_t serialized;
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&serialized), "message JSON output initializes");
    TEST_ASSERT_EQ(DC_OK, dc_message_to_json(&message, &serialized), "full message serializes");
    dc_message_t roundtrip;
    memset(&roundtrip, 0, sizeof(roundtrip));
    TEST_ASSERT_EQ(DC_OK, dc_message_from_json(dc_string_cstr(&serialized), &roundtrip),
                   "serialized message reparses");
    TEST_ASSERT_EQ(message.id, roundtrip.id, "message roundtrip preserves id");
    TEST_ASSERT_EQ(message.flags, roundtrip.flags, "message roundtrip preserves flags");
    TEST_ASSERT_EQ(dc_vec_length(&message.components), dc_vec_length(&roundtrip.components),
                   "message roundtrip preserves components");
    TEST_ASSERT_EQ(dc_vec_length(&message.attachments),
                   dc_vec_length(&roundtrip.attachments),
                   "message roundtrip preserves attachments");
    TEST_ASSERT_EQ(dc_vec_length(&message.embeds), dc_vec_length(&roundtrip.embeds),
                   "message roundtrip preserves embeds");
    TEST_ASSERT_EQ(dc_vec_length(&message.mentions), dc_vec_length(&roundtrip.mentions),
                   "message roundtrip preserves mentions");
    TEST_ASSERT_EQ(1, roundtrip.has_message_reference,
                   "message roundtrip preserves reference presence");
    TEST_ASSERT_EQ(0, roundtrip.message_reference.fail_if_not_exists,
                   "message roundtrip preserves false reference failure policy");
    TEST_ASSERT_NOT_NULL(roundtrip.referenced_message,
                         "message roundtrip preserves referenced message");
    if (roundtrip.referenced_message) {
        TEST_ASSERT_EQ(800ULL, roundtrip.referenced_message->id,
                       "message roundtrip preserves referenced message id");
        TEST_ASSERT_STR_EQ("Earlier",
                           dc_string_cstr(&roundtrip.referenced_message->content),
                           "message roundtrip preserves referenced message content");
    }
    const dc_attachment_t* roundtrip_attachment =
        (const dc_attachment_t*)dc_vec_at(&roundtrip.attachments, (size_t)0);
    TEST_ASSERT_NOT_NULL(roundtrip_attachment,
                         "message roundtrip attachment remains accessible");
    if (roundtrip_attachment) {
        TEST_ASSERT_EQ(905ULL, roundtrip_attachment->id,
                       "message roundtrip preserves attachment id");
        TEST_ASSERT_EQ((size_t)5, roundtrip_attachment->size,
                       "message roundtrip preserves attachment size");
        TEST_ASSERT_EQ(0, roundtrip_attachment->description.is_null,
                       "message roundtrip preserves non-null empty attachment description");
        TEST_ASSERT_STR_EQ("", dc_string_cstr(&roundtrip_attachment->description.value),
                           "message roundtrip preserves empty attachment description");
        TEST_ASSERT_STR_EQ("text/plain",
                           dc_string_cstr(&roundtrip_attachment->content_type.value),
                           "message roundtrip preserves attachment content type");
        TEST_ASSERT_EQ(1, roundtrip_attachment->height.is_set,
                       "message roundtrip preserves attachment height presence");
        TEST_ASSERT_EQ(64ULL, roundtrip_attachment->height.value,
                       "message roundtrip preserves attachment height");
        TEST_ASSERT_EQ(32ULL, roundtrip_attachment->width.value,
                       "message roundtrip preserves attachment width");
        TEST_ASSERT_EQ(1, roundtrip_attachment->ephemeral,
                       "message roundtrip preserves attachment ephemeral flag");
    }
    const dc_embed_t* roundtrip_embed =
        (const dc_embed_t*)dc_vec_at(&roundtrip.embeds, (size_t)0);
    TEST_ASSERT_NOT_NULL(roundtrip_embed, "message roundtrip embed remains accessible");
    if (roundtrip_embed) {
        TEST_ASSERT_STR_EQ("Embedded", dc_string_cstr(&roundtrip_embed->title.value),
                           "message roundtrip preserves embed title");
        TEST_ASSERT_STR_EQ("rich", dc_string_cstr(&roundtrip_embed->type.value),
                           "message roundtrip preserves embed type");
        TEST_ASSERT_STR_EQ("2024-01-01T00:00:00Z",
                           dc_string_cstr(&roundtrip_embed->timestamp.value),
                           "message roundtrip preserves embed timestamp");
        TEST_ASSERT_EQ(1122867, roundtrip_embed->color,
                       "message roundtrip preserves embed color");
        TEST_ASSERT_EQ(1, roundtrip_embed->has_footer,
                       "message roundtrip preserves embed footer");
        TEST_ASSERT_EQ(0, roundtrip_embed->footer.icon_url.is_null,
                       "message roundtrip preserves non-null empty footer icon");
        TEST_ASSERT_EQ(1, roundtrip_embed->has_image,
                       "message roundtrip preserves embed image");
        TEST_ASSERT_EQ(480, roundtrip_embed->image.height,
                       "message roundtrip preserves embed image height");
        TEST_ASSERT_EQ(1, roundtrip_embed->has_thumbnail,
                       "message roundtrip preserves embed thumbnail");
        TEST_ASSERT_EQ(1, roundtrip_embed->thumbnail.proxy_url.is_null,
                       "message roundtrip preserves nullable thumbnail proxy");
        TEST_ASSERT_EQ(1, roundtrip_embed->has_video,
                       "message roundtrip preserves embed video");
        TEST_ASSERT_EQ(0, roundtrip_embed->video.proxy_url.is_null,
                       "message roundtrip preserves non-null empty video proxy");
        TEST_ASSERT_EQ(1, roundtrip_embed->has_provider,
                       "message roundtrip preserves embed provider");
        TEST_ASSERT_EQ(1, roundtrip_embed->has_author,
                       "message roundtrip preserves embed author");
        TEST_ASSERT_EQ(1u, dc_vec_length(&roundtrip_embed->fields),
                       "message roundtrip preserves embed fields");
        const dc_embed_field_t* roundtrip_field =
            (const dc_embed_field_t*)dc_vec_at(&roundtrip_embed->fields, (size_t)0);
        TEST_ASSERT_NOT_NULL(roundtrip_field,
                             "message roundtrip embed field remains accessible");
        if (roundtrip_field) {
            TEST_ASSERT_EQ(1, roundtrip_field->is_inline,
                           "message roundtrip preserves inline embed field");
        }
    }
    const dc_guild_member_t* roundtrip_mention =
        (const dc_guild_member_t*)dc_vec_at(&roundtrip.mentions, (size_t)0);
    TEST_ASSERT_NOT_NULL(roundtrip_mention,
                         "message roundtrip mention remains accessible");
    if (roundtrip_mention) {
        TEST_ASSERT_EQ(101ULL, roundtrip_mention->user.id,
                       "message roundtrip preserves mentioned user id");
        TEST_ASSERT_STR_EQ("M", dc_string_cstr(&roundtrip_mention->nick.value),
                           "message roundtrip preserves mentioned member nick");
        TEST_ASSERT_EQ(1u, dc_vec_length(&roundtrip_mention->roles),
                       "message roundtrip preserves mentioned member roles");
    }
    TEST_ASSERT_EQ(dc_vec_length(&message.reactions), dc_vec_length(&roundtrip.reactions),
                   "message roundtrip preserves reactions");
    TEST_ASSERT_EQ(dc_vec_length(&message.sticker_items),
                   dc_vec_length(&roundtrip.sticker_items),
                   "message roundtrip preserves sticker items");
    TEST_ASSERT_EQ(dc_vec_length(&message.mention_channels),
                   dc_vec_length(&roundtrip.mention_channels),
                   "message roundtrip preserves channel mentions");
    TEST_ASSERT_EQ(1, roundtrip.has_role_subscription_data,
                   "message roundtrip preserves subscription data");
    TEST_ASSERT_EQ(1, roundtrip.has_call, "message roundtrip preserves call");
    TEST_ASSERT_EQ(1, roundtrip.has_activity, "message roundtrip preserves activity");
    dc_message_free(&roundtrip);

    message.message_reference.fail_if_not_exists = 1;
    TEST_ASSERT_EQ(DC_OK, dc_message_to_json(&message, &serialized),
                   "message with true reference policy serializes");
    memset(&roundtrip, 0, sizeof(roundtrip));
    TEST_ASSERT_EQ(DC_OK, dc_message_from_json(dc_string_cstr(&serialized), &roundtrip),
                   "message with true reference policy reparses");
    TEST_ASSERT_EQ(1, roundtrip.message_reference.fail_if_not_exists,
                   "message roundtrip preserves true reference failure policy");
    dc_message_free(&roundtrip);
    dc_string_free(&serialized);
    dc_message_free(&message);
    dc_message_free(&message);

    dc_message_t minimal;
    memset(&minimal, 0, sizeof(minimal));
    TEST_ASSERT_EQ(
        DC_OK,
        dc_message_from_json(
            "{\"id\":\"1\",\"channel_id\":\"2\",\"author\":{\"id\":\"3\",\"username\":\"u\"},\"timestamp\":\"2024-01-01T00:00:00Z\"}",
            &minimal),
        "minimal message parses");
    TEST_ASSERT_STR_EQ("", dc_string_cstr(&minimal.content),
                       "minimal message content defaults empty");
    TEST_ASSERT_EQ(DC_MESSAGE_TYPE_DEFAULT, minimal.type, "minimal message type defaults normal");
    TEST_ASSERT_EQ(1, minimal.edited_timestamp.is_null,
                   "minimal message edited timestamp defaults null");
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&serialized),
                   "minimal message serialization output initializes");
    TEST_ASSERT_EQ(DC_OK, dc_message_to_json(&minimal, &serialized),
                   "minimal message serializes with empty collections");
    dc_json_doc_t minimal_document;
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(dc_string_cstr(&serialized), &minimal_document),
                   "minimal serialized message parses as JSON");
    TEST_ASSERT_EQ(0u, yyjson_arr_size(yyjson_obj_get(minimal_document.root, "attachments")),
                   "minimal message emits empty attachments");
    TEST_ASSERT_EQ(0u, yyjson_arr_size(yyjson_obj_get(minimal_document.root, "embeds")),
                   "minimal message emits empty embeds");
    TEST_ASSERT_EQ(0u, yyjson_arr_size(yyjson_obj_get(minimal_document.root, "mentions")),
                   "minimal message emits empty mentions");
    dc_json_doc_free(&minimal_document);
    dc_string_free(&serialized);
    dc_message_free(&minimal);

    dc_string_t flags_json;
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&flags_json),
                   "message flags boundary fixture initializes");
    for (size_t i = 0;
         i < sizeof(test_flag_boundaries) / sizeof(test_flag_boundaries[0]); i++) {
        TEST_ASSERT_EQ(
            DC_OK,
            dc_string_printf(
                &flags_json,
                "{\"id\":\"1\",\"channel_id\":\"2\","
                "\"author\":{\"id\":\"3\",\"username\":\"u\"},"
                "\"timestamp\":\"2024-01-01T00:00:00Z\",\"flags\":%" PRIu64 "}",
                test_flag_boundaries[i]),
            "message flags boundary fixture formats");
        dc_message_t boundary_message;
        memset(&boundary_message, 0, sizeof(boundary_message));
        TEST_ASSERT_EQ(DC_OK,
                       dc_message_from_json(dc_string_cstr(&flags_json),
                                            &boundary_message),
                       "message accepts declared uint64 flag boundary");
        TEST_ASSERT_EQ(test_flag_boundaries[i], boundary_message.flags,
                       "message retains uint64 flag boundary");
        dc_message_free(&boundary_message);
    }
    dc_string_free(&flags_json);

    static const char* strict_message_array_fields[] = {
        "attachments", "embeds", "mentions", "reactions", "sticker_items",
        "mention_channels"
    };
    dc_string_t strict_message_json;
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&strict_message_json),
                   "strict message container fixture initializes");
    for (size_t i = 0;
         i < sizeof(strict_message_array_fields) /
                 sizeof(strict_message_array_fields[0]);
         i++) {
        TEST_ASSERT_EQ(
            DC_OK,
            dc_string_printf(
                &strict_message_json,
                "{\"id\":\"1\",\"channel_id\":\"2\","
                "\"author\":{\"id\":\"3\",\"username\":\"u\"},"
                "\"timestamp\":\"2024-01-01T00:00:00Z\",\"%s\":null}",
                strict_message_array_fields[i]),
            "null message container fixture formats");
        dc_message_t strict_message;
        memset(&strict_message, 0, sizeof(strict_message));
        TEST_ASSERT_EQ(DC_OK,
                       dc_message_from_json(dc_string_cstr(&strict_message_json),
                                            &strict_message),
                       "null optional message container is accepted");
        dc_message_free(&strict_message);

        TEST_ASSERT_EQ(
            DC_OK,
            dc_string_printf(
                &strict_message_json,
                "{\"id\":\"1\",\"channel_id\":\"2\","
                "\"author\":{\"id\":\"3\",\"username\":\"u\"},"
                "\"timestamp\":\"2024-01-01T00:00:00Z\",\"%s\":[]}",
                strict_message_array_fields[i]),
            "empty message container fixture formats");
        memset(&strict_message, 0, sizeof(strict_message));
        TEST_ASSERT_EQ(DC_OK,
                       dc_message_from_json(dc_string_cstr(&strict_message_json),
                                            &strict_message),
                       "empty optional message array is accepted");
        dc_message_free(&strict_message);

        TEST_ASSERT_EQ(
            DC_OK,
            dc_string_printf(
                &strict_message_json,
                "{\"id\":\"1\",\"channel_id\":\"2\","
                "\"author\":{\"id\":\"3\",\"username\":\"u\"},"
                "\"timestamp\":\"2024-01-01T00:00:00Z\",\"%s\":{}}",
                strict_message_array_fields[i]),
            "wrong message container fixture formats");
        memset(&strict_message, 0, sizeof(strict_message));
        TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                       dc_message_from_json(dc_string_cstr(&strict_message_json),
                                            &strict_message),
                       "present wrong message container is rejected");

        TEST_ASSERT_EQ(
            DC_OK,
            dc_string_printf(
                &strict_message_json,
                "{\"id\":\"1\",\"channel_id\":\"2\","
                "\"author\":{\"id\":\"3\",\"username\":\"u\"},"
                "\"timestamp\":\"2024-01-01T00:00:00Z\",\"%s\":[1]}",
                strict_message_array_fields[i]),
            "malformed message child fixture formats");
        memset(&strict_message, 0, sizeof(strict_message));
        TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                       dc_message_from_json(dc_string_cstr(&strict_message_json),
                                            &strict_message),
                       "malformed message array child is rejected");
    }

    static const char* strict_reaction_fields[] = {
        "\"count_details\":[]", "\"count_details\":{\"burst\":\"x\"}",
        "\"emoji\":[]", "\"emoji\":{\"id\":1}",
        "\"burst_colors\":{}", "\"burst_colors\":[1]"
    };
    for (size_t i = 0;
         i < sizeof(strict_reaction_fields) / sizeof(strict_reaction_fields[0]);
         i++) {
        TEST_ASSERT_EQ(
            DC_OK,
            dc_string_printf(
                &strict_message_json,
                "{\"id\":\"1\",\"channel_id\":\"2\","
                "\"author\":{\"id\":\"3\",\"username\":\"u\"},"
                "\"timestamp\":\"2024-01-01T00:00:00Z\","
                "\"reactions\":[{%s}]}",
                strict_reaction_fields[i]),
            "malformed reaction child fixture formats");
        dc_message_t strict_message;
        memset(&strict_message, 0, sizeof(strict_message));
        TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                       dc_message_from_json(dc_string_cstr(&strict_message_json),
                                            &strict_message),
                       "malformed reaction child is rejected");
    }
    static const char* valid_reaction_fields[] = {
        "\"count_details\":null", "\"count_details\":{}", "\"emoji\":null",
        "\"emoji\":{}", "\"burst_colors\":null", "\"burst_colors\":[]"
    };
    for (size_t i = 0;
         i < sizeof(valid_reaction_fields) / sizeof(valid_reaction_fields[0]); i++) {
        TEST_ASSERT_EQ(
            DC_OK,
            dc_string_printf(
                &strict_message_json,
                "{\"id\":\"1\",\"channel_id\":\"2\","
                "\"author\":{\"id\":\"3\",\"username\":\"u\"},"
                "\"timestamp\":\"2024-01-01T00:00:00Z\","
                "\"reactions\":[{%s}]}",
                valid_reaction_fields[i]),
            "valid empty reaction child fixture formats");
        dc_message_t strict_message;
        memset(&strict_message, 0, sizeof(strict_message));
        TEST_ASSERT_EQ(DC_OK,
                       dc_message_from_json(dc_string_cstr(&strict_message_json),
                                            &strict_message),
                       "null or empty reaction child is accepted");
        dc_message_free(&strict_message);
    }
    TEST_ASSERT_EQ(
        DC_OK,
        dc_string_set_cstr(
            &strict_message_json,
            "{\"id\":\"1\",\"channel_id\":\"2\","
            "\"author\":{\"id\":\"3\",\"username\":\"u\"},"
            "\"timestamp\":\"2024-01-01T00:00:00Z\","
            "\"activity\":{\"type\":1,\"party_id\":null}}"),
        "null activity party fixture assigns");
    dc_message_t activity_message;
    memset(&activity_message, 0, sizeof(activity_message));
    TEST_ASSERT_EQ(DC_OK,
                   dc_message_from_json(dc_string_cstr(&strict_message_json),
                                        &activity_message),
                   "null activity party id is accepted");
    TEST_ASSERT_EQ(0, activity_message.activity.party_id.is_set,
                   "null activity party id remains unset");
    dc_message_free(&activity_message);
    TEST_ASSERT_EQ(
        DC_OK,
        dc_string_set_cstr(
            &strict_message_json,
            "{\"id\":\"1\",\"channel_id\":\"2\","
            "\"author\":{\"id\":\"3\",\"username\":\"u\"},"
            "\"timestamp\":\"2024-01-01T00:00:00Z\","
            "\"activity\":{\"type\":1,\"party_id\":[]}}"),
        "wrong activity party fixture assigns");
    memset(&activity_message, 0, sizeof(activity_message));
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   dc_message_from_json(dc_string_cstr(&strict_message_json),
                                        &activity_message),
                   "wrong-type activity party id is rejected");
    dc_string_free(&strict_message_json);

    dc_string_t nested_json;
    dc_string_t nested_output;
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&nested_json),
                   "nested message JSON builder initializes");
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&nested_output),
                   "nested message serialization output initializes");
    TEST_ASSERT_EQ(DC_OK, build_nested_message_json((size_t)16, &nested_json),
                   "maximum-depth message JSON builds");
    dc_message_t nested_message;
    memset(&nested_message, 0, sizeof(nested_message));
    TEST_ASSERT_EQ(DC_OK,
                   dc_message_from_json(dc_string_cstr(&nested_json), &nested_message),
                   "maximum referenced-message depth parses");
    TEST_ASSERT_EQ(DC_OK, dc_message_to_json(&nested_message, &nested_output),
                   "maximum referenced-message depth serializes");

    dc_message_t* deepest = &nested_message;
    for (size_t i = 1; i < (size_t)16; i++) {
        TEST_ASSERT_NOT_NULL(deepest->referenced_message,
                             "maximum-depth message chain remains linked");
        if (!deepest->referenced_message) break;
        deepest = deepest->referenced_message;
    }
    dc_message_t* extra = (dc_message_t*)dc_calloc((size_t)1, sizeof(*extra));
    TEST_ASSERT_NOT_NULL(extra, "one-over-depth message node allocates");
    if (extra) {
        TEST_ASSERT_EQ(DC_OK, build_nested_message_json((size_t)1, &nested_json),
                       "single extra message JSON builds");
        TEST_ASSERT_EQ(DC_OK, dc_message_from_json(dc_string_cstr(&nested_json), extra),
                       "single extra message parses");
        deepest->referenced_message = extra;
        TEST_ASSERT_EQ(DC_OK, dc_string_set_cstr(&nested_output, "sentinel"),
                       "depth failure sentinel initializes");
        TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                       dc_message_to_json(&nested_message, &nested_output),
                       "one-over referenced-message serialization depth is rejected");
        TEST_ASSERT_STR_EQ("sentinel", dc_string_cstr(&nested_output),
                           "depth failure preserves serialization output");
        deepest->referenced_message = NULL;
        dc_message_free(extra);
        dc_free(extra);
    }
    dc_message_free(&nested_message);

    TEST_ASSERT_EQ(DC_OK, build_nested_message_json((size_t)17, &nested_json),
                   "one-over-depth message JSON builds");
    dc_message_t excessive_depth;
    memset(&excessive_depth, 0, sizeof(excessive_depth));
    TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                   dc_message_from_json(dc_string_cstr(&nested_json), &excessive_depth),
                   "one-over referenced-message parse depth is rejected");
    TEST_ASSERT_EQ(0ULL, excessive_depth.id,
                   "failed deep parser leaves caller output clean");
    TEST_ASSERT_NULL(excessive_depth.referenced_message,
                     "failed deep parser publishes no nested ownership");
    dc_string_free(&nested_output);
    dc_string_free(&nested_json);

    static const struct {
        const char* json;
        dc_status_t expected;
        const char* description;
    } cases[] = {
        {"[]", DC_ERROR_INVALID_FORMAT, "message root array rejected"},
        {"{}", DC_ERROR_NOT_FOUND, "message missing id rejected"},
        {"{\"id\":\"1\"}", DC_ERROR_NOT_FOUND, "message missing channel rejected"},
        {"{\"id\":\"0\",\"channel_id\":\"2\",\"author\":{\"id\":\"3\",\"username\":\"u\"},\"timestamp\":\"2024-01-01T00:00:00Z\"}",
         DC_ERROR_INVALID_FORMAT, "message zero id rejected"},
        {"{\"id\":\"1\",\"channel_id\":\"0\",\"author\":{\"id\":\"3\",\"username\":\"u\"},\"timestamp\":\"2024-01-01T00:00:00Z\"}",
         DC_ERROR_INVALID_FORMAT, "message zero channel id rejected"},
        {"{\"id\":\"1\",\"channel_id\":\"2\"}", DC_ERROR_NOT_FOUND,
         "message missing author rejected"},
        {"{\"id\":\"1\",\"channel_id\":\"2\",\"author\":{\"id\":\"3\",\"username\":\"u\"}}",
         DC_ERROR_NOT_FOUND, "message missing timestamp rejected"},
        {"{\"id\":1,\"channel_id\":\"2\",\"author\":{\"id\":\"3\",\"username\":\"u\"},\"timestamp\":\"2024-01-01T00:00:00Z\"}",
         DC_ERROR_INVALID_FORMAT, "message numeric id rejected"},
        {"{\"id\":\"1\",\"channel_id\":\"2\",\"author\":[],\"timestamp\":\"2024-01-01T00:00:00Z\"}",
         DC_ERROR_INVALID_FORMAT, "message author array rejected"},
        {"{\"id\":\"1\",\"channel_id\":\"2\",\"author\":{\"id\":\"3\",\"username\":\"u\"},\"timestamp\":\"bad\"}",
         DC_ERROR_INVALID_FORMAT, "message invalid timestamp rejected"},
        {"{\"id\":\"1\",\"channel_id\":\"2\",\"author\":{\"id\":\"3\",\"username\":\"u\"},\"timestamp\":\"2024-01-01T00:00:00Z\",\"flags\":-1}",
         DC_ERROR_INVALID_FORMAT, "message negative flags rejected"},
        {"{\"id\":\"1\",\"channel_id\":\"2\",\"author\":{\"id\":\"3\",\"username\":\"u\"},\"timestamp\":\"2024-01-01T00:00:00Z\",\"flags\":18446744073709551616}",
         DC_ERROR_INVALID_FORMAT, "message flags above u64 rejected"},
        {"{\"id\":\"1\",\"channel_id\":\"2\",\"author\":{\"id\":\"3\",\"username\":\"u\"},\"timestamp\":\"2024-01-01T00:00:00Z\",\"components\":{}}",
         DC_ERROR_INVALID_FORMAT, "message component object rejected"},
        {"{\"id\":\"1\",\"channel_id\":\"2\",\"author\":{\"id\":\"3\",\"username\":\"u\"},\"timestamp\":\"2024-01-01T00:00:00Z\",\"mention_roles\":[1]}",
         DC_ERROR_INVALID_FORMAT, "message numeric role mention rejected"},
        {"{\"id\":\"1\",\"channel_id\":\"2\",\"author\":{\"id\":\"3\",\"username\":\"u\"},\"timestamp\":\"2024-01-01T00:00:00Z\",\"message_reference\":[]}",
         DC_ERROR_INVALID_FORMAT, "message reference array rejected"},
        {"{\"id\":\"1\",\"channel_id\":\"2\",\"author\":{\"id\":\"3\",\"username\":\"u\"},\"timestamp\":\"2024-01-01T00:00:00Z\",\"message_snapshots\":{}}",
         DC_ERROR_INVALID_FORMAT, "message snapshots object rejected"},
        {"{\"id\":\"1\",\"channel_id\":\"2\",\"author\":{\"id\":\"3\",\"username\":\"u\"},\"timestamp\":\"2024-01-01T00:00:00Z\",\"interaction_metadata\":[]}",
         DC_ERROR_INVALID_FORMAT, "message interaction metadata array rejected"},
        {"{\"id\":\"1\",\"channel_id\":\"2\",\"author\":{\"id\":\"3\",\"username\":\"u\"},\"timestamp\":\"2024-01-01T00:00:00Z\",\"nonce\":true}",
         DC_ERROR_INVALID_FORMAT, "message boolean nonce rejected"},
        {"{\"id\":\"1\",\"channel_id\":\"2\",\"author\":{\"id\":\"0\",\"username\":\"u\"},\"timestamp\":\"2024-01-01T00:00:00Z\"}",
         DC_ERROR_INVALID_FORMAT, "message author zero id rejected"},
        {"{\"id\":\"1\",\"channel_id\":\"2\",\"author\":{\"id\":\"3\",\"username\":\"u\"},\"timestamp\":\"2024-01-01T00:00:00Z\",\"attachments\":[{\"id\":\"0\",\"filename\":\"f\",\"size\":1,\"url\":\"u\",\"proxy_url\":\"p\"}]}",
         DC_ERROR_INVALID_FORMAT, "message attachment zero id rejected"},
        {"{\"id\":\"1\",\"channel_id\":\"2\",\"author\":{\"id\":\"3\",\"username\":\"u\"},\"timestamp\":\"2024-01-01T00:00:00Z\",\"mentions\":[{\"id\":\"0\",\"username\":\"u\"}]}",
         DC_ERROR_INVALID_FORMAT, "message mention zero user id rejected"},
        {"{\"id\":\"1\",\"channel_id\":\"2\",\"author\":{\"id\":\"3\",\"username\":\"u\"},\"timestamp\":\"2024-01-01T00:00:00Z\",\"sticker_items\":[{\"id\":\"0\",\"name\":\"s\",\"format_type\":1}]}",
         DC_ERROR_INVALID_FORMAT, "message sticker zero id rejected"},
        {"{\"id\":\"1\",\"channel_id\":\"2\",\"author\":{\"id\":\"3\",\"username\":\"u\"},\"timestamp\":\"2024-01-01T00:00:00Z\",\"mention_channels\":[{\"id\":\"0\",\"guild_id\":\"1\",\"type\":0,\"name\":\"c\"}]}",
         DC_ERROR_INVALID_FORMAT, "message channel mention zero id rejected"},
        {"{\"id\":\"1\",\"channel_id\":\"2\",\"author\":{\"id\":\"3\",\"username\":\"u\"},\"timestamp\":\"2024-01-01T00:00:00Z\",\"mention_channels\":[{\"id\":\"4\",\"guild_id\":\"0\",\"type\":0,\"name\":\"c\"}]}",
         DC_ERROR_INVALID_FORMAT, "message channel mention zero guild id rejected"},
        {"{\"id\":\"1\",\"channel_id\":\"2\",\"author\":{\"id\":\"3\",\"username\":\"u\"},\"timestamp\":\"2024-01-01T00:00:00Z\",\"position\":2147483648}",
         DC_ERROR_INVALID_FORMAT, "message position above i32 rejected"},
        {"{\"id\":\"1\",\"channel_id\":\"2\",\"author\":{\"id\":\"3\",\"username\":\"u\"},\"timestamp\":\"2024-01-01T00:00:00Z\",\"role_subscription_data\":[]}",
         DC_ERROR_INVALID_FORMAT, "message subscription array rejected"},
        {"{\"id\":\"1\",\"channel_id\":\"2\",\"author\":{\"id\":\"3\",\"username\":\"u\"},\"timestamp\":\"2024-01-01T00:00:00Z\",\"resolved\":[]}",
         DC_ERROR_INVALID_FORMAT, "message resolved array rejected"},
        {"{\"id\":\"1\",\"channel_id\":\"2\",\"author\":{\"id\":\"3\",\"username\":\"u\"},\"timestamp\":\"2024-01-01T00:00:00Z\",\"poll\":[]}",
         DC_ERROR_INVALID_FORMAT, "message poll array rejected"},
        {"{\"id\":\"1\",\"channel_id\":\"2\",\"author\":{\"id\":\"3\",\"username\":\"u\"},\"timestamp\":\"2024-01-01T00:00:00Z\",\"call\":{\"participants\":[1]}}",
         DC_ERROR_INVALID_FORMAT, "message numeric call participant rejected"},
        {"{\"id\":\"1\",\"channel_id\":\"2\",\"author\":{\"id\":\"3\",\"username\":\"u\"},\"timestamp\":\"2024-01-01T00:00:00Z\",\"activity\":{}}",
         DC_ERROR_NOT_FOUND, "message activity missing type rejected"}
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        dc_message_t invalid;
        memset(&invalid, 0, sizeof(invalid));
        TEST_ASSERT_EQ(cases[i].expected, dc_message_from_json(cases[i].json, &invalid),
                       cases[i].description);
    }

    dc_message_t invalid_raw;
    TEST_ASSERT_EQ(DC_OK, dc_message_init(&invalid_raw),
                   "invalid raw message fixture initializes");
    invalid_raw.id = 1;
    invalid_raw.channel_id = 2;
    invalid_raw.author.id = 3;
    TEST_ASSERT_EQ(DC_OK, dc_string_set_cstr(&invalid_raw.author.username, "u"),
                   "invalid raw message author assigns");
    TEST_ASSERT_EQ(DC_OK, dc_string_set_cstr(&invalid_raw.timestamp, "2024-01-01T00:00:00Z"),
                   "invalid raw message timestamp assigns");
    invalid_raw.has_poll = 1;
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&serialized),
                   "invalid raw message output initializes");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_message_to_json(&invalid_raw, &serialized),
                   "message serializer rejects empty asserted raw JSON field");
    TEST_ASSERT_EQ(DC_OK, dc_string_set_cstr(&invalid_raw.poll_json, "not-json"),
                   "invalid raw poll string assigns");
    TEST_ASSERT_NEQ(DC_OK, dc_message_to_json(&invalid_raw, &serialized),
                    "message serializer rejects malformed raw JSON field");
    invalid_raw.has_poll = 0;
    invalid_raw.referenced_message = &invalid_raw;
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_message_to_json(&invalid_raw, &serialized),
                   "message serializer rejects referenced-message cycle");
    invalid_raw.referenced_message = NULL;
    dc_string_free(&serialized);
    dc_message_free(&invalid_raw);

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_message_to_json(NULL, &serialized),
                   "message serializer rejects NULL model");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER, dc_message_to_json(&message, NULL),
                   "message serializer rejects NULL output");
}

static dc_status_t add_test_role(dc_role_list_t* roles, dc_snowflake_t id,
                                 dc_permissions_t permissions) {
    dc_role_t role;
    dc_status_t st = dc_role_init(&role);
    if (st != DC_OK) return st;
    role.id = id;
    role.permissions = permissions;
    st = dc_vec_push(&roles->items, &role);
    if (st != DC_OK) dc_role_free(&role);
    return st;
}

static void test_permission_edge_contracts(void) {
    const dc_snowflake_t guild_id = 1;
    const dc_snowflake_t owner_id = 2;
    const dc_snowflake_t member_id = 3;
    const dc_snowflake_t member_role_id = 4;

    TEST_ASSERT_EQ(1, dc_permissions_has(DC_PERMISSION_VIEW_CHANNEL,
                                         DC_PERMISSION_VIEW_CHANNEL),
                   "permission has detects one bit");
    TEST_ASSERT_EQ(1, dc_permissions_has(DC_PERMISSION_VIEW_CHANNEL |
                                             DC_PERMISSION_SEND_MESSAGES,
                                         DC_PERMISSION_VIEW_CHANNEL |
                                             DC_PERMISSION_SEND_MESSAGES),
                   "permission has detects combined mask");
    TEST_ASSERT_EQ(0, dc_permissions_has(DC_PERMISSION_VIEW_CHANNEL,
                                         DC_PERMISSION_SEND_MESSAGES),
                   "permission has rejects absent bit");
    TEST_ASSERT_EQ(1, dc_permissions_has(DC_PERMISSIONS_NONE, DC_PERMISSIONS_NONE),
                   "permission has treats empty mask as contained");

    dc_permissions_t output = 123;
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_permissions_compute_base(guild_id, owner_id, member_id,
                                               NULL, NULL, &output),
                   "base permission computation rejects NULL roles");
    dc_role_list_t roles;
    TEST_ASSERT_EQ(DC_OK, dc_role_list_init(&roles), "permission test roles initialize");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_permissions_compute_base(guild_id, owner_id, member_id,
                                               &roles, NULL, NULL),
                   "base permission computation rejects NULL output");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND,
                   dc_permissions_compute_base(guild_id, owner_id, member_id,
                                               &roles, NULL, &output),
                   "base permission computation requires everyone role");
    TEST_ASSERT_EQ(DC_OK, add_test_role(&roles, guild_id, DC_PERMISSION_VIEW_CHANNEL),
                   "permission everyone role adds");
    TEST_ASSERT_EQ(DC_OK, add_test_role(&roles, member_role_id, DC_PERMISSION_SEND_MESSAGES),
                   "permission member role adds");
    dc_vec_t member_roles;
    TEST_ASSERT_EQ(DC_OK, dc_vec_init(&member_roles, sizeof(dc_snowflake_t)),
                   "permission member role ids initialize");
    dc_snowflake_t missing_id = 99;
    TEST_ASSERT_EQ(DC_OK, dc_vec_push(&member_roles, &missing_id),
                   "missing role id adds");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND,
                   dc_permissions_compute_base(guild_id, owner_id, member_id,
                                               &roles, &member_roles, &output),
                   "base permission computation rejects unknown member role");
    dc_vec_clear(&member_roles);
    dc_snowflake_t role_id = member_role_id;
    TEST_ASSERT_EQ(DC_OK, dc_vec_push(&member_roles, &role_id), "known role id adds");
    TEST_ASSERT_EQ(DC_OK,
                   dc_permissions_compute_base(guild_id, owner_id, member_id,
                                               &roles, &member_roles, &output),
                   "base permission computation accepts known role");
    TEST_ASSERT_EQ(DC_PERMISSION_VIEW_CHANNEL | DC_PERMISSION_SEND_MESSAGES, output,
                   "base permission computation combines roles");
    TEST_ASSERT_EQ(DC_OK,
                   dc_permissions_compute_base(guild_id, member_id, member_id,
                                               &roles, NULL, &output),
                   "owner base computation succeeds before role lookup");
    TEST_ASSERT_EQ(DC_PERMISSIONS_ALL, output, "owner base computation grants all");

    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_permissions_compute_overwrites(DC_PERMISSIONS_NONE, guild_id, member_id,
                                                     NULL, NULL, NULL),
                   "overwrite computation rejects NULL output");
    TEST_ASSERT_EQ(DC_OK,
                   dc_permissions_compute_overwrites(DC_PERMISSION_ADMINISTRATOR,
                                                     guild_id, member_id,
                                                     NULL, NULL, &output),
                   "administrator overwrite computation succeeds without vectors");
    TEST_ASSERT_EQ(DC_PERMISSIONS_ALL, output, "administrator overwrites grant all");
    TEST_ASSERT_EQ(DC_OK,
                   dc_permissions_compute_overwrites(DC_PERMISSION_VIEW_CHANNEL,
                                                     guild_id, member_id,
                                                     NULL, NULL, &output),
                   "overwrite computation accepts absent optional vectors");
    TEST_ASSERT_EQ(DC_PERMISSION_VIEW_CHANNEL, output,
                   "absent overwrite vectors preserve base permissions");

    dc_guild_member_t member;
    dc_channel_t channel;
    TEST_ASSERT_EQ(DC_OK, dc_guild_member_init(&member),
                   "permission channel member initializes");
    TEST_ASSERT_EQ(DC_OK, dc_channel_init(&channel),
                   "permission channel initializes");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_permissions_compute_channel(guild_id, owner_id, NULL,
                                                  &member, &channel, &output),
                   "channel permission computation rejects NULL roles");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_permissions_compute_channel(guild_id, owner_id, &roles,
                                                  NULL, &channel, &output),
                   "channel permission computation rejects NULL member");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_permissions_compute_channel(guild_id, owner_id, &roles,
                                                  &member, NULL, &output),
                   "channel permission computation rejects NULL channel");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_permissions_compute_channel(guild_id, owner_id, &roles,
                                                  &member, &channel, NULL),
                   "channel permission computation rejects NULL output");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_permissions_compute_channel(guild_id, owner_id, &roles,
                                                  &member, &channel, &output),
                   "channel permission computation requires member user");
    member.has_user = 1;
    member.user.id = 3;
    TEST_ASSERT_EQ(DC_OK, dc_vec_push(&member.roles, &role_id),
                   "permission channel member role adds");
    TEST_ASSERT_EQ(DC_OK,
                   dc_permissions_compute_channel(guild_id, owner_id, &roles,
                                                  &member, &channel, &output),
                   "channel permission computation succeeds without overwrites");
    TEST_ASSERT_EQ(DC_PERMISSION_VIEW_CHANNEL | DC_PERMISSION_SEND_MESSAGES, output,
                   "channel permission computation preserves base without overwrites");

    dc_permissions_t all_send_bits =
        DC_PERMISSION_VIEW_CHANNEL | DC_PERMISSION_SEND_MESSAGES |
        DC_PERMISSION_SEND_TTS_MESSAGES | DC_PERMISSION_MENTION_EVERYONE |
        DC_PERMISSION_ATTACH_FILES | DC_PERMISSION_EMBED_LINKS |
        DC_PERMISSION_MANAGE_MESSAGES;
    TEST_ASSERT_EQ(all_send_bits, dc_permissions_apply_implicit_text(all_send_bits),
                   "implicit text keeps permissions when view and send are present");
    TEST_ASSERT_EQ(DC_PERMISSIONS_NONE,
                   dc_permissions_apply_implicit_text(DC_PERMISSION_SEND_MESSAGES |
                                                      DC_PERMISSION_MANAGE_MESSAGES),
                   "implicit text clears everything without view permission");
    dc_permissions_t without_send =
        DC_PERMISSION_VIEW_CHANNEL | DC_PERMISSION_SEND_TTS_MESSAGES |
        DC_PERMISSION_MENTION_EVERYONE | DC_PERMISSION_ATTACH_FILES |
        DC_PERMISSION_EMBED_LINKS | DC_PERMISSION_MANAGE_MESSAGES;
    TEST_ASSERT_EQ(DC_PERMISSION_VIEW_CHANNEL | DC_PERMISSION_MANAGE_MESSAGES,
                   dc_permissions_apply_implicit_text(without_send),
                   "implicit text clears only send-dependent bits");
    TEST_ASSERT_EQ(DC_PERMISSION_VIEW_CHANNEL,
                   dc_permissions_apply_thread_rules(DC_PERMISSION_VIEW_CHANNEL |
                                                         DC_PERMISSION_SEND_MESSAGES,
                                                     DC_CHANNEL_TYPE_PRIVATE_THREAD),
                   "private thread rules remove send messages");
    TEST_ASSERT_EQ(DC_PERMISSION_VIEW_CHANNEL | DC_PERMISSION_SEND_MESSAGES,
                   dc_permissions_apply_thread_rules(DC_PERMISSION_VIEW_CHANNEL |
                                                         DC_PERMISSION_SEND_MESSAGES,
                                                     DC_CHANNEL_TYPE_GUILD_TEXT),
                   "non-thread rules leave send messages");
    TEST_ASSERT_EQ(DC_PERMISSION_VIEW_CHANNEL | DC_PERMISSION_READ_MESSAGE_HISTORY,
                   dc_permissions_apply_timed_out_mask(DC_PERMISSIONS_ALL),
                   "timeout mask retains only documented permissions");
    TEST_ASSERT_EQ(DC_PERMISSIONS_NONE,
                   dc_permissions_apply_timed_out_mask(DC_PERMISSION_SEND_MESSAGES),
                   "timeout mask removes unrelated permission");

    dc_channel_free(&channel);
    dc_guild_member_free(&member);
    dc_vec_free(&member_roles);
    dc_role_list_free(&roles);
}

int main(void) {
    TEST_SUITE_BEGIN("Extended Model Tests");

    test_model_common_helpers();
    test_simple_init_free_contracts();
    test_component_init_free_contracts();
    test_user_init_helpers_and_roundtrip();
    test_user_parse_rejections();
    test_role_model();
    test_guild_member_model();
    test_channel_model();
    test_guild_model();
    test_embed_and_message_init_contracts();
    test_embedded_json_models();
    test_message_model();
    test_permission_edge_contracts();

    TEST_SUITE_END("Extended Model Tests");
}
