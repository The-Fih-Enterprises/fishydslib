/**
 * @file test_json.c
 * @brief JSON tests
 */

#include "test_utils.h"
#include "json/dc_json.h"
#include "json/dc_json_model.h"
#include "core/dc_string.h"
#include "model/dc_user.h"
#include "model/dc_guild.h"
#include "model/dc_guild_member.h"
#include "model/dc_role.h"
#include "model/dc_channel.h"
#include "model/dc_message.h"
#include <yyjson.h>

int test_json_main(void) {
    TEST_SUITE_BEGIN("JSON Tests");
    
    /* Parse simple JSON */
    const char* simple_json = "{\"name\":\"test\",\"value\":42}";
    dc_json_doc_t doc;
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(simple_json, &doc), "parse simple json");
    TEST_ASSERT_NEQ(NULL, doc.doc, "doc not null");
    TEST_ASSERT_NEQ(NULL, doc.root, "root not null");
    
    /* Get string field */
    const char* name = NULL;
    TEST_ASSERT_EQ(DC_OK, dc_json_get_string(doc.root, "name", &name), "get string");
    TEST_ASSERT_STR_EQ("test", name, "string value");
    
    /* Get int field */
    int64_t value = 0;
    TEST_ASSERT_EQ(DC_OK, dc_json_get_int64(doc.root, "value", &value), "get int64");
    TEST_ASSERT_EQ(42, value, "int64 value");
    
    /* Missing field */
    const char* missing = NULL;
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND, dc_json_get_string(doc.root, "missing", &missing), "missing field");
    
    dc_json_doc_free(&doc);

    const char* signed_boundaries_json =
        "{\"minimum\":-9223372036854775808,\"maximum\":9223372036854775807,"
        "\"above\":9223372036854775808,\"uint_max\":18446744073709551615,"
        "\"null_value\":null}";
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(signed_boundaries_json, &doc),
                   "parse signed getter boundaries");
    value = 0;
    TEST_ASSERT_EQ(DC_OK, dc_json_get_int64(doc.root, "minimum", &value),
                   "required signed getter accepts INT64_MIN");
    TEST_ASSERT_EQ(INT64_MIN, value, "required signed getter INT64_MIN value");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_int64(doc.root, "maximum", &value),
                   "required signed getter accepts INT64_MAX");
    TEST_ASSERT_EQ(INT64_MAX, value, "required signed getter INT64_MAX value");

    static const char* signed_overflow_keys[] = { "above", "uint_max" };
    for (size_t i = 0;
         i < sizeof(signed_overflow_keys) / sizeof(signed_overflow_keys[0]);
         i++) {
        value = INT64_C(123);
        TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                       dc_json_get_int64(doc.root, signed_overflow_keys[i], &value),
                       "required signed getter rejects unsigned overflow");
        TEST_ASSERT_EQ(INT64_C(123), value,
                       "failed required signed getter preserves output");

        value = INT64_C(123);
        TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                       dc_json_get_int64_opt(doc.root, signed_overflow_keys[i],
                                             &value, INT64_C(9)),
                       "defaulting signed getter rejects unsigned overflow");
        TEST_ASSERT_EQ(INT64_C(123), value,
                       "failed defaulting signed getter preserves output");

        dc_optional_i64_t optional_i64 = { .value = INT64_C(123), .is_set = 7 };
        TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                       dc_json_get_int64_optional(doc.root, signed_overflow_keys[i],
                                                  &optional_i64),
                       "optional signed getter rejects unsigned overflow");
        TEST_ASSERT_EQ(7, optional_i64.is_set,
                       "failed optional signed getter preserves presence state");
        TEST_ASSERT_EQ(INT64_C(123), optional_i64.value,
                       "failed optional signed getter preserves value");

        dc_nullable_i64_t nullable_i64 = { .value = INT64_C(123), .is_null = 7 };
        TEST_ASSERT_EQ(DC_ERROR_INVALID_FORMAT,
                       dc_json_get_int64_nullable(doc.root, signed_overflow_keys[i],
                                                  &nullable_i64),
                       "nullable signed getter rejects unsigned overflow");
        TEST_ASSERT_EQ(7, nullable_i64.is_null,
                       "failed nullable signed getter preserves null state");
        TEST_ASSERT_EQ(INT64_C(123), nullable_i64.value,
                       "failed nullable signed getter preserves value");
    }

    value = INT64_C(123);
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_get_int64_opt(doc.root, "missing", &value, INT64_C(9)),
                   "defaulting signed getter handles missing field");
    TEST_ASSERT_EQ(INT64_C(9), value, "missing signed field uses default");
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_get_int64_opt(doc.root, "null_value", &value, INT64_C(8)),
                   "defaulting signed getter handles null field");
    TEST_ASSERT_EQ(INT64_C(8), value, "null signed field uses default");

    dc_optional_i64_t missing_i64 = { .value = INT64_C(123), .is_set = 1 };
    TEST_ASSERT_EQ(DC_OK, dc_json_get_int64_optional(doc.root, "missing", &missing_i64),
                   "optional signed getter handles missing field");
    TEST_ASSERT_EQ(0, missing_i64.is_set, "missing optional signed field is unset");
    TEST_ASSERT_EQ(INT64_C(0), missing_i64.value, "missing optional signed value is zero");

    dc_nullable_i64_t null_i64 = { .value = INT64_C(123), .is_null = 0 };
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_get_int64_nullable(doc.root, "null_value", &null_i64),
                   "nullable signed getter handles null field");
    TEST_ASSERT_EQ(1, null_i64.is_null, "nullable signed field reports null");
    TEST_ASSERT_EQ(INT64_C(0), null_i64.value, "nullable null signed value is zero");
    dc_json_doc_free(&doc);
    
    /* Parse JSON with optional fields */
    const char* opt_json = "{\"required\":\"yes\",\"optional\":null}";
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(opt_json, &doc), "parse optional json");
    
    const char* required = NULL;
    TEST_ASSERT_EQ(DC_OK, dc_json_get_string(doc.root, "required", &required), "get required");
    TEST_ASSERT_STR_EQ("yes", required, "required value");
    
    const char* optional = "default";
    TEST_ASSERT_EQ(DC_OK, dc_json_get_string_opt(doc.root, "optional", &optional, "default"), "get optional null");
    TEST_ASSERT_STR_EQ("default", optional, "optional default");
    
    const char* missing_opt = "default";
    TEST_ASSERT_EQ(DC_OK, dc_json_get_string_opt(doc.root, "missing", &missing_opt, "default"), "get missing optional");
    TEST_ASSERT_STR_EQ("default", missing_opt, "missing optional default");

    /* Optional/nullable helpers */
    dc_optional_cstr_t opt_name = {0};
    TEST_ASSERT_EQ(DC_OK, dc_json_get_string_optional(doc.root, "required", &opt_name), "optional present");
    TEST_ASSERT_EQ(1, opt_name.is_set, "optional is_set");
    TEST_ASSERT_STR_EQ("yes", opt_name.value, "optional value");

    dc_optional_cstr_t opt_missing2 = {0};
    TEST_ASSERT_EQ(DC_OK, dc_json_get_string_optional(doc.root, "missing2", &opt_missing2), "optional missing");
    TEST_ASSERT_EQ(0, opt_missing2.is_set, "optional missing is_set");
    TEST_ASSERT_EQ(NULL, opt_missing2.value, "optional missing value");

    dc_nullable_cstr_t nul_opt = {0};
    TEST_ASSERT_EQ(DC_OK, dc_json_get_string_nullable(doc.root, "optional", &nul_opt), "nullable null");
    TEST_ASSERT_EQ(1, nul_opt.is_null, "nullable is_null");
    TEST_ASSERT_EQ(NULL, nul_opt.value, "nullable value null");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND, dc_json_get_string_nullable(doc.root, "missing2", &nul_opt), "nullable missing");
    
    dc_json_doc_free(&doc);
    
    /* Parse JSON with bool */
    const char* bool_json = "{\"flag\":true}";
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(bool_json, &doc), "parse bool json");
    
    int flag = 0;
    TEST_ASSERT_EQ(DC_OK, dc_json_get_bool(doc.root, "flag", &flag), "get bool");
    TEST_ASSERT_EQ(1, flag, "bool value");
    
    dc_json_doc_free(&doc);
    
    /* Create mutable document */
    dc_json_mut_doc_t mut_doc;
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_create(&mut_doc), "create mut doc");
    TEST_ASSERT_NEQ(NULL, mut_doc.doc, "mut doc not null");
    TEST_ASSERT_NEQ(NULL, mut_doc.root, "mut root not null");
    
    /* Add fields */
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_set_string(&mut_doc, mut_doc.root, "name", "test"), "set string");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_set_int64(&mut_doc, mut_doc.root, "value", (int64_t)42), "set int64");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_set_bool(&mut_doc, mut_doc.root, "flag", 1), "set bool");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_set_null(&mut_doc, mut_doc.root, "optional"), "set null");
    
    /* Serialize */
    dc_string_t result;
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&result), "init result string");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_serialize(&mut_doc, &result), "serialize");
    TEST_ASSERT_NEQ(0u, dc_string_length(&result), "serialized not empty");
    
    dc_string_free(&result);
    dc_json_mut_doc_free(&mut_doc);

    /* Allowed mentions builder */
    dc_allowed_mentions_t mentions;
    TEST_ASSERT_EQ(DC_OK, dc_allowed_mentions_init(&mentions), "allowed mentions init");
    dc_allowed_mentions_set_parse(&mentions, 1, 0, 1);
    dc_allowed_mentions_set_replied_user(&mentions, 1);
    TEST_ASSERT_EQ(DC_OK, dc_allowed_mentions_add_user(&mentions, 123ULL), "allowed mentions add user");
    TEST_ASSERT_EQ(DC_OK, dc_allowed_mentions_add_role(&mentions, 456ULL), "allowed mentions add role");

    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_create(&mut_doc), "create mut doc for allowed mentions");
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_mut_add_allowed_mentions(&mut_doc, mut_doc.root, "allowed_mentions", &mentions),
                   "set allowed mentions");
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&result), "init result for allowed mentions");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_serialize(&mut_doc, &result), "serialize allowed mentions");

    TEST_ASSERT_EQ(DC_OK, dc_json_parse(dc_string_cstr(&result), &doc), "parse allowed mentions");
    yyjson_val* am = yyjson_obj_get(doc.root, "allowed_mentions");
    TEST_ASSERT_NEQ(NULL, am, "allowed mentions object");
    yyjson_val* parse = yyjson_obj_get(am, "parse");
    TEST_ASSERT_NEQ(NULL, parse, "allowed mentions parse");
    TEST_ASSERT_EQ(2u, yyjson_arr_size(parse), "allowed mentions parse size");
    TEST_ASSERT_STR_EQ("users", yyjson_get_str(yyjson_arr_get(parse, (size_t)0)), "allowed mentions parse users");
    TEST_ASSERT_STR_EQ("everyone", yyjson_get_str(yyjson_arr_get(parse, (size_t)1)), "allowed mentions parse everyone");
    yyjson_val* users = yyjson_obj_get(am, "users");
    TEST_ASSERT_NEQ(NULL, users, "allowed mentions users");
    TEST_ASSERT_STR_EQ("123", yyjson_get_str(yyjson_arr_get(users, (size_t)0)), "allowed mentions users value");
    yyjson_val* roles = yyjson_obj_get(am, "roles");
    TEST_ASSERT_NEQ(NULL, roles, "allowed mentions roles");
    TEST_ASSERT_STR_EQ("456", yyjson_get_str(yyjson_arr_get(roles, (size_t)0)), "allowed mentions roles value");
    yyjson_val* replied = yyjson_obj_get(am, "replied_user");
    TEST_ASSERT_NEQ(NULL, replied, "allowed mentions replied user");
    TEST_ASSERT_EQ(1, yyjson_get_bool(replied), "allowed mentions replied user value");

    dc_json_doc_free(&doc);
    dc_string_free(&result);
    dc_json_mut_doc_free(&mut_doc);
    dc_allowed_mentions_free(&mentions);

    /* Attachments builder */
    dc_attachment_descriptor_t attachments[2];
    attachments[0].id = 0;
    attachments[0].filename = "file.png";
    attachments[0].description = "desc";
    attachments[1].id = 999;
    attachments[1].filename = NULL;
    attachments[1].description = NULL;

    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_create(&mut_doc), "create mut doc for attachments");
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_mut_add_attachments(&mut_doc, mut_doc.root, "attachments", attachments, (size_t)2),
                   "set attachments");
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&result), "init result for attachments");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_serialize(&mut_doc, &result), "serialize attachments");
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(dc_string_cstr(&result), &doc), "parse attachments");
    yyjson_val* att_arr = yyjson_obj_get(doc.root, "attachments");
    TEST_ASSERT_NEQ(NULL, att_arr, "attachments array present");
    TEST_ASSERT_EQ(2u, yyjson_arr_size(att_arr), "attachments array size");
    yyjson_val* att0 = yyjson_arr_get(att_arr, (size_t)0);
    yyjson_val* att1 = yyjson_arr_get(att_arr, (size_t)1);
    TEST_ASSERT_STR_EQ("file.png", yyjson_get_str(yyjson_obj_get(att0, "filename")),
                       "attachments filename");
    TEST_ASSERT_STR_EQ("desc", yyjson_get_str(yyjson_obj_get(att0, "description")),
                       "attachments description");
    TEST_ASSERT_EQ(999u, (unsigned)yyjson_get_uint(yyjson_obj_get(att1, "id")), "attachments id");

    dc_json_doc_free(&doc);
    dc_string_free(&result);
    dc_json_mut_doc_free(&mut_doc);

    /* Allowed mentions empty (should not add key) */
    TEST_ASSERT_EQ(DC_OK, dc_allowed_mentions_init(&mentions), "allowed mentions init empty");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_create(&mut_doc), "create mut doc for allowed mentions empty");
    TEST_ASSERT_EQ(DC_OK,
                   dc_json_mut_add_allowed_mentions(&mut_doc, mut_doc.root, "allowed_mentions", &mentions),
                   "set allowed mentions empty");
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&result), "init result for allowed mentions empty");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_serialize(&mut_doc, &result), "serialize allowed mentions empty");
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(dc_string_cstr(&result), &doc), "parse allowed mentions empty");
    TEST_ASSERT_EQ(NULL, yyjson_obj_get(doc.root, "allowed_mentions"), "allowed mentions empty missing");

    dc_json_doc_free(&doc);
    dc_string_free(&result);
    dc_json_mut_doc_free(&mut_doc);
    dc_allowed_mentions_free(&mentions);
    
    /* Parse invalid JSON */
    const char* invalid_json = "{invalid}";
    TEST_ASSERT_NEQ(DC_OK, dc_json_parse(invalid_json, &doc), "parse invalid json");
    
    /* Type mismatch */
    const char* type_json = "{\"num\":42}";
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(type_json, &doc), "parse type json");
    const char* num_str = NULL;
    TEST_ASSERT_NEQ(DC_OK, dc_json_get_string(doc.root, "num", &num_str), "type mismatch");
    dc_json_doc_free(&doc);
    
    /* Snowflake parsing */
    const char* snowflake_json = "{\"id\":\"123456789012345678\"}";
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(snowflake_json, &doc), "parse snowflake json");
    
    uint64_t id = 0;
    TEST_ASSERT_EQ(DC_OK, dc_json_get_snowflake(doc.root, "id", &id), "get snowflake");
    TEST_ASSERT_EQ(123456789012345678ULL, id, "snowflake value");
    
    dc_json_doc_free(&doc);
    
    /* Snowflake optional */
    const char* snowflake_opt_json = "{\"id\":null}";
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(snowflake_opt_json, &doc), "parse snowflake opt json");
    
    uint64_t opt_id = 999;
    TEST_ASSERT_EQ(DC_OK, dc_json_get_snowflake_opt(doc.root, "id", &opt_id, (uint64_t)999), "get snowflake opt null");
    TEST_ASSERT_EQ(999ULL, opt_id, "snowflake opt default");
    
    dc_json_doc_free(&doc);
    
    /* Snowflake mutable */
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_create(&mut_doc), "create mut doc for snowflake");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_set_snowflake(&mut_doc, mut_doc.root, "id", 123456789012345678ULL), "set snowflake");
    
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&result), "init result for snowflake");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_serialize(&mut_doc, &result), "serialize snowflake");
    
    /* Parse back and verify */
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(dc_string_cstr(&result), &doc), "parse serialized snowflake");
    uint64_t parsed_id = 0;
    TEST_ASSERT_EQ(DC_OK, dc_json_get_snowflake(doc.root, "id", &parsed_id), "get parsed snowflake");
    TEST_ASSERT_EQ(123456789012345678ULL, parsed_id, "parsed snowflake value");
    
    dc_json_doc_free(&doc);
    dc_string_free(&result);
    dc_json_mut_doc_free(&mut_doc);

    /* Permission helpers */
    const char* perm_json = "{\"perm\":\"2048\"}";
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(perm_json, &doc), "parse perm json");
    uint64_t perm = 0;
    TEST_ASSERT_EQ(DC_OK, dc_json_get_permission(doc.root, "perm", &perm), "get permission");
    TEST_ASSERT_EQ(2048ULL, perm, "permission value");
    uint64_t perm_def = 99;
    TEST_ASSERT_EQ(DC_OK, dc_json_get_permission_opt(doc.root, "missing", &perm_def, 99ULL), "get permission default");
    TEST_ASSERT_EQ(99ULL, perm_def, "permission default");
    dc_json_doc_free(&doc);

    const char* perm_bad = "{\"perm\":2048}";
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(perm_bad, &doc), "parse perm bad json");
    TEST_ASSERT_NEQ(DC_OK, dc_json_get_permission(doc.root, "perm", &perm), "permission type mismatch");
    dc_json_doc_free(&doc);

    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_create(&mut_doc), "create mut doc for permission");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_set_permission(&mut_doc, mut_doc.root, "perm", 4096ULL), "set permission");
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&result), "init result for permission");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_serialize(&mut_doc, &result), "serialize permission");
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(dc_string_cstr(&result), &doc), "parse serialized permission");
    TEST_ASSERT_EQ(DC_OK, dc_json_get_permission(doc.root, "perm", &perm), "get parsed permission");
    TEST_ASSERT_EQ(4096ULL, perm, "parsed permission value");
    dc_json_doc_free(&doc);
    dc_string_free(&result);
    dc_json_mut_doc_free(&mut_doc);

    /* Model parsing: User */
    const char* user_json = "{\"id\":\"123\",\"username\":\"alice\"}";
    dc_user_t user;
    TEST_ASSERT_EQ(DC_OK, dc_user_init(&user), "init user");
    TEST_ASSERT_EQ(DC_OK, dc_user_from_json(user_json, &user), "parse user json");
    TEST_ASSERT_EQ(123ULL, user.id, "user id parsed");
    TEST_ASSERT_STR_EQ("alice", dc_string_cstr(&user.username), "user username parsed");
    dc_user_free(&user);

    const char* user_missing_id = "{\"username\":\"alice\"}";
    TEST_ASSERT_EQ(DC_OK, dc_user_init(&user), "init user missing id");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND, dc_user_from_json(user_missing_id, &user), "user missing id");
    dc_user_free(&user);

    TEST_ASSERT_EQ(DC_OK, dc_user_init(&user), "init user invalid json");
    TEST_ASSERT_NEQ(DC_OK, dc_user_from_json("{bad json}", &user), "user invalid json");
    dc_user_free(&user);

    /* Model parsing: Guild */
    const char* guild_json =
        "{\"id\":\"42\",\"name\":\"Guild Test\",\"owner_id\":\"7\",\"permissions\":\"8\","
        "\"preferred_locale\":\"en-US\",\"premium_tier\":2,\"premium_progress_bar_enabled\":true,"
        "\"icon\":null,\"description\":\"Testing guild model\",\"approximate_member_count\":123,"
        "\"features\":[\"COMMUNITY\",\"NEWS\"],\"roles\":[{\"id\":\"9\",\"name\":\"Admin\"}],"
        "\"emojis\":[{\"id\":\"77\",\"name\":\"party\",\"roles\":[\"9\"],\"animated\":true,\"available\":true}],"
        "\"welcome_screen\":{\"description\":\"Welcome!\",\"welcome_channels\":[{\"channel_id\":\"1234\","
        "\"description\":\"Read rules\",\"emoji_id\":null,\"emoji_name\":\"wave\"}]},"
        "\"stickers\":[{\"id\":\"888\",\"name\":\"Wobble\",\"description\":\"Hi\",\"tags\":\"wave\","
        "\"type\":2,\"format_type\":1,\"available\":true,\"guild_id\":\"42\"}],"
        "\"incidents_data\":{\"invites_disabled_until\":\"2024-01-02T00:00:00.000Z\","
        "\"dms_disabled_until\":null,\"dm_spam_detected_at\":null,"
        "\"raid_detected_at\":\"2024-01-01T10:00:00.000Z\"}}";
    dc_guild_t guild;
    TEST_ASSERT_EQ(DC_OK, dc_guild_init(&guild), "init guild");
    TEST_ASSERT_EQ(DC_OK, dc_guild_from_json(guild_json, &guild), "parse guild json");
    TEST_ASSERT_EQ(42ULL, guild.id, "guild id parsed");
    TEST_ASSERT_STR_EQ("Guild Test", dc_string_cstr(&guild.name), "guild name parsed");
    TEST_ASSERT_EQ(1, guild.owner_id.is_set, "guild owner_id is_set");
    TEST_ASSERT_EQ(7ULL, guild.owner_id.value, "guild owner_id value");
    TEST_ASSERT_EQ(1, guild.permissions.is_set, "guild permissions is_set");
    TEST_ASSERT_EQ(8ULL, guild.permissions.value, "guild permissions value");
    TEST_ASSERT_EQ(1, guild.icon.is_null, "guild icon null");
    TEST_ASSERT_EQ(0, guild.description.is_null, "guild description present");
    TEST_ASSERT_STR_EQ("Testing guild model", dc_string_cstr(&guild.description.value),
                       "guild description value");
    TEST_ASSERT_EQ(1, guild.approximate_member_count.is_set, "guild approximate member count set");
    TEST_ASSERT_EQ(123, guild.approximate_member_count.value, "guild approximate member count value");
    TEST_ASSERT_EQ(1, guild.has_features, "guild features set");
    TEST_ASSERT_EQ(2u, dc_vec_length(&guild.features), "guild features count");
    {
        const dc_string_t* feature0 = (const dc_string_t*)dc_vec_at(&guild.features, (size_t)0);
        TEST_ASSERT_NEQ(NULL, feature0, "guild feature[0] present");
        TEST_ASSERT_STR_EQ("COMMUNITY", dc_string_cstr(feature0), "guild feature[0] value");
    }
    TEST_ASSERT_EQ(1, guild.has_roles, "guild roles raw set");
    TEST_ASSERT_EQ(1u, dc_vec_length(&guild.roles.items), "guild roles typed count");
    {
        const dc_role_t* guild_role = (const dc_role_t*)dc_vec_at(&guild.roles.items, (size_t)0);
        TEST_ASSERT_NEQ(NULL, guild_role, "guild role[0] present");
        TEST_ASSERT_EQ(9ULL, guild_role->id, "guild role[0] id");
        TEST_ASSERT_STR_EQ("Admin", dc_string_cstr(&guild_role->name), "guild role[0] name");
    }
    TEST_ASSERT_EQ(1, guild.has_emojis, "guild emojis set");
    TEST_ASSERT_EQ(1u, dc_vec_length(&guild.emojis.items), "guild emojis typed count");
    {
        const dc_guild_emoji_t* emoji = (const dc_guild_emoji_t*)dc_vec_at(&guild.emojis.items, (size_t)0);
        TEST_ASSERT_NEQ(NULL, emoji, "guild emoji[0] present");
        TEST_ASSERT_EQ(1, emoji->id.is_set, "guild emoji id set");
        TEST_ASSERT_EQ(77ULL, emoji->id.value, "guild emoji id value");
        TEST_ASSERT_EQ(0, emoji->name.is_null, "guild emoji name present");
        TEST_ASSERT_STR_EQ("party", dc_string_cstr(&emoji->name.value), "guild emoji name value");
        TEST_ASSERT_EQ(1u, dc_vec_length(&emoji->roles), "guild emoji role count");
        TEST_ASSERT_EQ(9ULL, *(dc_snowflake_t*)dc_vec_at(&emoji->roles, (size_t)0),
                       "guild emoji role id");
        TEST_ASSERT_EQ(1, emoji->animated.is_set, "guild emoji animated set");
        TEST_ASSERT_EQ(1, emoji->animated.value, "guild emoji animated value");
    }
    TEST_ASSERT_EQ(1, guild.has_welcome_screen, "guild welcome_screen set");
    TEST_ASSERT_EQ(0, guild.welcome_screen.description.is_null, "welcome_screen description present");
    TEST_ASSERT_STR_EQ("Welcome!", dc_string_cstr(&guild.welcome_screen.description.value),
                       "welcome_screen description value");
    TEST_ASSERT_EQ(1u, dc_vec_length(&guild.welcome_screen.welcome_channels),
                   "welcome_screen channels count");
    {
        const dc_guild_welcome_channel_t* ws_channel =
            (const dc_guild_welcome_channel_t*)dc_vec_at(&guild.welcome_screen.welcome_channels, (size_t)0);
        TEST_ASSERT_NEQ(NULL, ws_channel, "welcome_screen channel[0] present");
        TEST_ASSERT_EQ(1234ULL, ws_channel->channel_id, "welcome_screen channel id");
        TEST_ASSERT_STR_EQ("Read rules", dc_string_cstr(&ws_channel->description),
                           "welcome_screen channel description");
        TEST_ASSERT_EQ(1, ws_channel->emoji_id.is_null, "welcome_screen channel emoji id null");
        TEST_ASSERT_EQ(0, ws_channel->emoji_name.is_null, "welcome_screen channel emoji name present");
        TEST_ASSERT_STR_EQ("wave", dc_string_cstr(&ws_channel->emoji_name.value),
                           "welcome_screen channel emoji name");
    }
    TEST_ASSERT_EQ(1, guild.has_stickers, "guild stickers set");
    TEST_ASSERT_EQ(1u, dc_vec_length(&guild.stickers.items), "guild stickers typed count");
    {
        const dc_guild_sticker_t* sticker =
            (const dc_guild_sticker_t*)dc_vec_at(&guild.stickers.items, (size_t)0);
        TEST_ASSERT_NEQ(NULL, sticker, "guild sticker[0] present");
        TEST_ASSERT_EQ(888ULL, sticker->id, "guild sticker id");
        TEST_ASSERT_STR_EQ("Wobble", dc_string_cstr(&sticker->name), "guild sticker name");
        TEST_ASSERT_EQ(0, sticker->description.is_null, "guild sticker description present");
        TEST_ASSERT_STR_EQ("Hi", dc_string_cstr(&sticker->description.value),
                           "guild sticker description");
        TEST_ASSERT_STR_EQ("wave", dc_string_cstr(&sticker->tags), "guild sticker tags");
        TEST_ASSERT_EQ(2, sticker->type, "guild sticker type");
        TEST_ASSERT_EQ(1, sticker->format_type, "guild sticker format type");
        TEST_ASSERT_EQ(1, sticker->available.is_set, "guild sticker available set");
        TEST_ASSERT_EQ(1, sticker->available.value, "guild sticker available value");
        TEST_ASSERT_EQ(1, sticker->guild_id.is_set, "guild sticker guild_id set");
        TEST_ASSERT_EQ(42ULL, sticker->guild_id.value, "guild sticker guild_id value");
    }
    TEST_ASSERT_EQ(1, guild.has_incidents_data, "guild incidents_data set");
    TEST_ASSERT_EQ(0, guild.incidents_data.invites_disabled_until.is_null,
                   "guild incidents invites_disabled_until present");
    TEST_ASSERT_STR_EQ("2024-01-02T00:00:00.000Z",
                       dc_string_cstr(&guild.incidents_data.invites_disabled_until.value),
                       "guild incidents invites_disabled_until value");
    TEST_ASSERT_EQ(1, guild.incidents_data.dms_disabled_until.is_null,
                   "guild incidents dms_disabled_until null");

    TEST_ASSERT_EQ(DC_OK, dc_string_init(&result), "init guild to_json result");
    TEST_ASSERT_EQ(DC_OK, dc_guild_to_json(&guild, &result), "guild to json");
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(dc_string_cstr(&result), &doc), "parse serialized guild");
    {
        uint64_t guild_id = 0;
        TEST_ASSERT_EQ(DC_OK, dc_json_get_snowflake(doc.root, "id", &guild_id),
                       "serialized guild id");
        TEST_ASSERT_EQ(42ULL, guild_id, "serialized guild id value");
        yyjson_val* features = yyjson_obj_get(doc.root, "features");
        TEST_ASSERT_NEQ(NULL, features, "serialized guild features");
        TEST_ASSERT_EQ(2u, yyjson_arr_size(features), "serialized guild features size");
        TEST_ASSERT_NEQ(NULL, yyjson_obj_get(doc.root, "roles"), "serialized guild roles");
        yyjson_val* emojis = yyjson_obj_get(doc.root, "emojis");
        TEST_ASSERT_NEQ(NULL, emojis, "serialized guild emojis");
        TEST_ASSERT_EQ(1u, yyjson_arr_size(emojis), "serialized guild emojis size");
        yyjson_val* welcome_screen = yyjson_obj_get(doc.root, "welcome_screen");
        TEST_ASSERT_NEQ(NULL, welcome_screen, "serialized guild welcome_screen");
        yyjson_val* welcome_channels = yyjson_obj_get(welcome_screen, "welcome_channels");
        TEST_ASSERT_NEQ(NULL, welcome_channels, "serialized guild welcome channels");
        TEST_ASSERT_EQ(1u, yyjson_arr_size(welcome_channels), "serialized guild welcome channels size");
        yyjson_val* stickers = yyjson_obj_get(doc.root, "stickers");
        TEST_ASSERT_NEQ(NULL, stickers, "serialized guild stickers");
        TEST_ASSERT_EQ(1u, yyjson_arr_size(stickers), "serialized guild stickers size");
        yyjson_val* incidents = yyjson_obj_get(doc.root, "incidents_data");
        TEST_ASSERT_NEQ(NULL, incidents, "serialized guild incidents_data");
        TEST_ASSERT_STR_EQ("2024-01-02T00:00:00.000Z",
                           yyjson_get_str(yyjson_obj_get(incidents, "invites_disabled_until")),
                           "serialized guild incidents invites_disabled_until");
    }
    dc_json_doc_free(&doc);
    dc_string_free(&result);
    dc_guild_free(&guild);

    const char* guild_missing_id = "{\"name\":\"Guild Test\"}";
    TEST_ASSERT_EQ(DC_OK, dc_guild_init(&guild), "init guild missing id");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND, dc_guild_from_json(guild_missing_id, &guild),
                   "guild missing id");
    dc_guild_free(&guild);

    /* Model parsing: Role */
    const char* role_json =
        "{\"id\":\"11\",\"name\":\"Mod\",\"color\":3447003,\"hoist\":true,\"icon\":null,"
        "\"unicode_emoji\":null,\"description\":\"Moderation role\","
        "\"position\":2,\"permissions\":\"12345\",\"managed\":false,"
        "\"mentionable\":true,\"flags\":1,\"tags\":{\"bot_id\":\"222\",\"premium_subscriber\":null}}";
    dc_role_t role;
    TEST_ASSERT_EQ(DC_OK, dc_role_init(&role), "init role");
    TEST_ASSERT_EQ(DC_OK, dc_role_from_json(role_json, &role), "parse role json");
    TEST_ASSERT_EQ(11ULL, role.id, "role id parsed");
    TEST_ASSERT_STR_EQ("Mod", dc_string_cstr(&role.name), "role name parsed");
    TEST_ASSERT_EQ(3447003u, role.color, "role color parsed");
    TEST_ASSERT_EQ(1, role.hoist, "role hoist parsed");
    TEST_ASSERT_EQ(1, role.icon.is_null, "role icon null parsed");
    TEST_ASSERT_EQ(0, role.description.is_null, "role description present");
    TEST_ASSERT_STR_EQ("Moderation role", dc_string_cstr(&role.description.value),
                       "role description parsed");
    TEST_ASSERT_EQ(1, role.tags.bot_id.is_set, "role tags bot_id set");
    TEST_ASSERT_EQ(222ULL, role.tags.bot_id.value, "role tags bot_id value");
    TEST_ASSERT_EQ(1, role.tags.premium_subscriber.is_set, "role tags premium_subscriber set");
    TEST_ASSERT_EQ(1, role.tags.premium_subscriber.value, "role tags premium_subscriber value");

    TEST_ASSERT_EQ(DC_OK, dc_string_init(&result), "init role to_json result");
    TEST_ASSERT_EQ(DC_OK, dc_role_to_json(&role, &result), "role to json");
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(dc_string_cstr(&result), &doc), "parse serialized role");
    {
        uint64_t role_id = 0;
        TEST_ASSERT_EQ(DC_OK, dc_json_get_snowflake(doc.root, "id", &role_id),
                       "serialized role id");
        TEST_ASSERT_EQ(11ULL, role_id, "serialized role id value");
    }
    dc_json_doc_free(&doc);
    dc_string_free(&result);
    dc_role_free(&role);

    /* Model parsing: Guild member */
    const char* guild_member_json =
        "{\"user\":{\"id\":\"123\",\"username\":\"alice\"},\"nick\":\"Ali\",\"avatar\":null,\"banner\":\"banner_hash\","
        "\"roles\":[\"11\",\"22\"],\"joined_at\":\"2024-01-01T00:00:00.000Z\","
        "\"premium_since\":null,\"deaf\":false,\"mute\":true,\"pending\":false,"
        "\"permissions\":\"8\",\"communication_disabled_until\":null,\"flags\":2}";
    dc_guild_member_t member;
    TEST_ASSERT_EQ(DC_OK, dc_guild_member_init(&member), "init guild member");
    TEST_ASSERT_EQ(DC_OK, dc_guild_member_from_json(guild_member_json, &member),
                   "parse guild member json");
    TEST_ASSERT_EQ(1, member.has_user, "guild member user set");
    TEST_ASSERT_EQ(123ULL, member.user.id, "guild member user id parsed");
    TEST_ASSERT_EQ(0, member.nick.is_null, "guild member nick present");
    TEST_ASSERT_STR_EQ("Ali", dc_string_cstr(&member.nick.value), "guild member nick value");
    TEST_ASSERT_EQ(1, member.avatar.is_null, "guild member avatar null");
    TEST_ASSERT_EQ(0, member.banner.is_null, "guild member banner present");
    TEST_ASSERT_STR_EQ("banner_hash", dc_string_cstr(&member.banner.value), "guild member banner value");
    TEST_ASSERT_EQ(2u, dc_vec_length(&member.roles), "guild member roles count");
    TEST_ASSERT_EQ(22ULL, *(dc_snowflake_t*)dc_vec_at(&member.roles, (size_t)1),
                   "guild member roles second value");
    TEST_ASSERT_EQ(0, member.deaf, "guild member deaf parsed");
    TEST_ASSERT_EQ(1, member.mute, "guild member mute parsed");
    TEST_ASSERT_EQ(1, member.pending.is_set, "guild member pending set");
    TEST_ASSERT_EQ(0, member.pending.value, "guild member pending value");
    TEST_ASSERT_EQ(1, member.permissions.is_set, "guild member permissions set");
    TEST_ASSERT_EQ(8ULL, member.permissions.value, "guild member permissions value");

    TEST_ASSERT_EQ(DC_OK, dc_string_init(&result), "init guild member to_json result");
    TEST_ASSERT_EQ(DC_OK, dc_guild_member_to_json(&member, &result), "guild member to json");
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(dc_string_cstr(&result), &doc),
                   "parse serialized guild member");
    {
        yyjson_val* roles = yyjson_obj_get(doc.root, "roles");
        TEST_ASSERT_NEQ(NULL, roles, "serialized guild member roles");
        TEST_ASSERT_EQ(2u, yyjson_arr_size(roles), "serialized guild member roles size");
    }
    dc_json_doc_free(&doc);
    dc_string_free(&result);
    dc_guild_member_free(&member);

    /* Model parsing: Channel */
    const char* channel_json = "{\"id\":\"555\",\"type\":0,\"name\":\"general\"}";
    dc_channel_t channel;
    TEST_ASSERT_EQ(DC_OK, dc_channel_init(&channel), "init channel");
    TEST_ASSERT_EQ(DC_OK, dc_channel_from_json(channel_json, &channel), "parse channel json");
    TEST_ASSERT_EQ(555ULL, channel.id, "channel id parsed");
    TEST_ASSERT_EQ(DC_CHANNEL_TYPE_GUILD_TEXT, channel.type, "channel type parsed");
    TEST_ASSERT_STR_EQ("general", dc_string_cstr(&channel.name), "channel name parsed");
    dc_channel_free(&channel);

    const char* channel_overwrites_json =
        "{\"id\":\"556\",\"type\":0,\"name\":\"general\","
        "\"permission_overwrites\":["
        "{\"id\":\"100\",\"type\":0,\"allow\":\"8\",\"deny\":\"0\"},"
        "{\"id\":\"500\",\"type\":1,\"allow\":null,\"deny\":\"4\"}"
        "]}";
    TEST_ASSERT_EQ(DC_OK, dc_channel_init(&channel), "init channel overwrites");
    TEST_ASSERT_EQ(DC_OK, dc_channel_from_json(channel_overwrites_json, &channel),
                   "parse channel overwrites json");
    TEST_ASSERT_EQ(2u, dc_vec_length(&channel.permission_overwrites), "channel overwrites count");
    {
        const dc_permission_overwrite_t* ow0 = dc_vec_at(&channel.permission_overwrites, (size_t)0);
        TEST_ASSERT_NEQ(NULL, ow0, "overwrite[0] not null");
        TEST_ASSERT_EQ(100ULL, ow0->id, "overwrite[0] id");
        TEST_ASSERT_EQ(DC_PERMISSION_OVERWRITE_TYPE_ROLE, ow0->type, "overwrite[0] type");
        TEST_ASSERT_EQ(8ULL, ow0->allow, "overwrite[0] allow");
        TEST_ASSERT_EQ(0ULL, ow0->deny, "overwrite[0] deny");

        const dc_permission_overwrite_t* ow1 = dc_vec_at(&channel.permission_overwrites, (size_t)1);
        TEST_ASSERT_NEQ(NULL, ow1, "overwrite[1] not null");
        TEST_ASSERT_EQ(500ULL, ow1->id, "overwrite[1] id");
        TEST_ASSERT_EQ(DC_PERMISSION_OVERWRITE_TYPE_MEMBER, ow1->type, "overwrite[1] type");
        TEST_ASSERT_EQ(0ULL, ow1->allow, "overwrite[1] allow default");
        TEST_ASSERT_EQ(4ULL, ow1->deny, "overwrite[1] deny");
    }

    TEST_ASSERT_EQ(DC_OK, dc_string_init(&result), "init channel overwrites to_json result");
    TEST_ASSERT_EQ(DC_OK, dc_channel_to_json(&channel, &result), "channel overwrites to json");
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(dc_string_cstr(&result), &doc),
                   "parse serialized channel overwrites");
    {
        yyjson_val* ovs = yyjson_obj_get(doc.root, "permission_overwrites");
        TEST_ASSERT_NEQ(NULL, ovs, "serialized permission_overwrites exists");
        TEST_ASSERT_EQ(2u, yyjson_arr_size(ovs), "serialized overwrites size");
    }
    dc_json_doc_free(&doc);
    dc_string_free(&result);
    dc_channel_free(&channel);

    const char* channel_missing_id = "{\"type\":0}";
    TEST_ASSERT_EQ(DC_OK, dc_channel_init(&channel), "init channel missing id");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND, dc_channel_from_json(channel_missing_id, &channel), "channel missing id");
    dc_channel_free(&channel);

    /* Model parsing: Message */
    const char* message_json =
        "{\"id\":\"999\",\"channel_id\":\"1000\",\"author\":{\"id\":\"123\",\"username\":\"alice\"},"
        "\"content\":\"hi\",\"timestamp\":\"2024-01-01T00:00:00.000Z\",\"tts\":false,"
        "\"mention_everyone\":false,\"pinned\":false,\"type\":0}";
    dc_message_t message;
    TEST_ASSERT_EQ(DC_OK, dc_message_init(&message), "init message");
    TEST_ASSERT_EQ(DC_OK, dc_message_from_json(message_json, &message), "parse message json");
    TEST_ASSERT_EQ(999ULL, message.id, "message id parsed");
    TEST_ASSERT_EQ(1000ULL, message.channel_id, "message channel id parsed");
    TEST_ASSERT_EQ(DC_MESSAGE_TYPE_DEFAULT, message.type, "message type parsed");
    TEST_ASSERT_STR_EQ("hi", dc_string_cstr(&message.content), "message content parsed");
    dc_message_free(&message);

    const char* message_components_legacy =
        "{\"id\":\"1001\",\"channel_id\":\"1002\",\"author\":{\"id\":\"123\",\"username\":\"alice\"},"
        "\"content\":\"legacy\",\"timestamp\":\"2024-01-01T00:00:00.000Z\",\"tts\":false,"
        "\"mention_everyone\":false,\"pinned\":false,\"type\":0,\"components\":["
        "{\"type\":1,\"components\":[{\"type\":2,\"custom_id\":\"click_me\",\"label\":\"Click\",\"style\":1}]}"
        "]}";
    TEST_ASSERT_EQ(DC_OK, dc_message_init(&message), "init message with legacy components");
    TEST_ASSERT_EQ(DC_OK, dc_message_from_json(message_components_legacy, &message),
                   "parse message with legacy components");
    TEST_ASSERT_EQ(1u, dc_vec_length(&message.components), "legacy top-level component count");
    const dc_component_t* legacy_row = dc_vec_at(&message.components, (size_t)0);
    TEST_ASSERT_EQ(DC_COMPONENT_TYPE_ACTION_ROW, legacy_row->type, "legacy action row type");
    TEST_ASSERT_EQ(1u, dc_vec_length(&legacy_row->components), "legacy action row child count");
    const dc_component_t* legacy_button = dc_vec_at(&legacy_row->components, (size_t)0);
    TEST_ASSERT_EQ(DC_COMPONENT_TYPE_BUTTON, legacy_button->type, "legacy button type");
    TEST_ASSERT_EQ(1, legacy_button->custom_id.is_set, "legacy button custom_id set");
    TEST_ASSERT_STR_EQ("click_me", dc_string_cstr(&legacy_button->custom_id.value),
                       "legacy button custom_id");
    TEST_ASSERT_EQ(1, legacy_button->style.is_set, "legacy button style set");
    TEST_ASSERT_EQ(1, legacy_button->style.value, "legacy button style value");
    dc_message_free(&message);

    const char* message_components_v2 =
        "{\"id\":\"2001\",\"channel_id\":\"2002\",\"author\":{\"id\":\"123\",\"username\":\"alice\"},"
        "\"content\":\"\",\"timestamp\":\"2025-04-22T00:00:00.000Z\",\"tts\":false,"
        "\"mention_everyone\":false,\"pinned\":false,\"type\":0,\"flags\":32768,\"components\":["
        "{\"type\":10,\"id\":7,\"content\":\"# Header\"},"
        "{\"type\":17,\"accent_color\":703487,\"components\":[{\"type\":10,\"content\":\"Inside container\"}]},"
        "{\"type\":12,\"items\":[{\"media\":{\"url\":\"https://example.com/a.png\"},\"description\":\"A\"}]}"
        "]}";
    TEST_ASSERT_EQ(DC_OK, dc_message_init(&message), "init message with v2 components");
    TEST_ASSERT_EQ(DC_OK, dc_message_from_json(message_components_v2, &message),
                   "parse message with v2 components");
    TEST_ASSERT_EQ(3u, dc_vec_length(&message.components), "v2 top-level component count");
    const dc_component_t* text_display = dc_vec_at(&message.components, (size_t)0);
    TEST_ASSERT_EQ(DC_COMPONENT_TYPE_TEXT_DISPLAY, text_display->type, "v2 text display type");
    TEST_ASSERT_EQ(1, text_display->content.is_set, "v2 text display content set");
    TEST_ASSERT_STR_EQ("# Header", dc_string_cstr(&text_display->content.value),
                       "v2 text display content");
    const dc_component_t* container_component = dc_vec_at(&message.components, (size_t)1);
    TEST_ASSERT_EQ(DC_COMPONENT_TYPE_CONTAINER, container_component->type, "v2 container type");
    TEST_ASSERT_EQ(1, container_component->accent_color.is_set, "v2 container accent color set");
    TEST_ASSERT_EQ(703487, container_component->accent_color.value, "v2 container accent color");
    TEST_ASSERT_EQ(1u, dc_vec_length(&container_component->components), "v2 container child count");
    const dc_component_t* gallery_component = dc_vec_at(&message.components, (size_t)2);
    TEST_ASSERT_EQ(DC_COMPONENT_TYPE_MEDIA_GALLERY, gallery_component->type, "v2 gallery type");
    TEST_ASSERT_EQ(1u, dc_vec_length(&gallery_component->items), "v2 gallery item count");
    const dc_media_gallery_item_t* gallery_item = dc_vec_at(&gallery_component->items, (size_t)0);
    TEST_ASSERT_STR_EQ("https://example.com/a.png", dc_string_cstr(&gallery_item->media.url),
                       "v2 gallery media url");

    dc_string_t serialized_message;
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&serialized_message), "init serialized message");
    TEST_ASSERT_EQ(DC_OK, dc_message_to_json(&message, &serialized_message),
                   "serialize message with components");
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(dc_string_cstr(&serialized_message), &doc),
                   "parse serialized message with components");
    yyjson_val* serialized_components = yyjson_obj_get(doc.root, "components");
    TEST_ASSERT_NEQ(NULL, serialized_components, "serialized components field exists");
    TEST_ASSERT_EQ(3u, yyjson_arr_size(serialized_components), "serialized component count");
    yyjson_val* serialized_first = yyjson_arr_get(serialized_components, (size_t)0);
    int64_t serialized_first_type = 0;
    TEST_ASSERT_EQ(DC_OK, dc_json_get_int64(serialized_first, "type", &serialized_first_type),
                   "serialized first type parse");
    TEST_ASSERT_EQ(10, serialized_first_type, "serialized first type");
    TEST_ASSERT_STR_EQ("# Header", yyjson_get_str(yyjson_obj_get(serialized_first, "content")),
                       "serialized first content");
    dc_json_doc_free(&doc);
    dc_string_free(&serialized_message);
    dc_message_free(&message);

    const char* radio_group_json =
        "{\"type\":21,\"custom_id\":\"class_radio\",\"required\":true,\"options\":["
        "{\"value\":\"warrior\",\"label\":\"Warrior\",\"description\":\"Strong and brave\",\"default\":true},"
        "{\"value\":\"rogue\",\"label\":\"Rogue\"}"
        "]}";
    dc_component_t component;
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(radio_group_json, &doc), "parse radio group json");
    TEST_ASSERT_EQ(DC_OK, dc_component_init(&component), "init radio group component");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_component_from_val(doc.root, &component),
                   "parse radio group component");
    TEST_ASSERT_EQ(DC_COMPONENT_TYPE_RADIO_GROUP, component.type, "radio group type");
    TEST_ASSERT_EQ(1, component.required.is_set, "radio group required set");
    TEST_ASSERT_EQ(1, component.required.value, "radio group required value");
    TEST_ASSERT_EQ(2u, dc_vec_length(&component.options), "radio group option count");
    {
        const dc_select_option_t* option = dc_vec_at(&component.options, (size_t)0);
        TEST_ASSERT_NEQ(NULL, option, "radio group first option exists");
        TEST_ASSERT_STR_EQ("warrior", dc_string_cstr(&option->value), "radio group first option value");
        TEST_ASSERT_EQ(1, option->default_val.is_set, "radio group first option default set");
        TEST_ASSERT_EQ(1, option->default_val.value, "radio group first option default value");
    }
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_create(&mut_doc), "create mut doc for radio group");
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&serialized_message), "init serialized radio group");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_component_to_mut(&mut_doc, mut_doc.root, &component),
                   "serialize radio group component");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_serialize(&mut_doc, &serialized_message),
                   "serialize radio group json");
    dc_json_doc_free(&doc);
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(dc_string_cstr(&serialized_message), &doc),
                   "parse serialized radio group");
    TEST_ASSERT_EQ(21, (int)yyjson_get_sint(yyjson_obj_get(doc.root, "type")), "serialized radio group type");
    TEST_ASSERT_EQ(2u, yyjson_arr_size(yyjson_obj_get(doc.root, "options")),
                   "serialized radio group option count");
    dc_json_doc_free(&doc);
    dc_string_free(&serialized_message);
    dc_json_mut_doc_free(&mut_doc);
    dc_component_free(&component);

    const char* checkbox_group_json =
        "{\"type\":22,\"id\":2,\"custom_id\":\"event_checkbox\",\"values\":[\"march-5\",\"march-10\",\"march-4\"]}";
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(checkbox_group_json, &doc), "parse checkbox group json");
    TEST_ASSERT_EQ(DC_OK, dc_component_init(&component), "init checkbox group component");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_component_from_val(doc.root, &component),
                   "parse checkbox group component");
    TEST_ASSERT_EQ(DC_COMPONENT_TYPE_CHECKBOX_GROUP, component.type, "checkbox group type");
    TEST_ASSERT_EQ(1, component.has_values, "checkbox group has values");
    TEST_ASSERT_EQ(3u, dc_vec_length(&component.values), "checkbox group selected values count");
    {
        const dc_string_t* selected = dc_vec_at(&component.values, (size_t)1);
        TEST_ASSERT_NEQ(NULL, selected, "checkbox group selected value exists");
        TEST_ASSERT_STR_EQ("march-10", dc_string_cstr(selected), "checkbox group selected value");
    }
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_create(&mut_doc), "create mut doc for checkbox group");
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&serialized_message), "init serialized checkbox group");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_component_to_mut(&mut_doc, mut_doc.root, &component),
                   "serialize checkbox group component");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_serialize(&mut_doc, &serialized_message),
                   "serialize checkbox group json");
    dc_json_doc_free(&doc);
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(dc_string_cstr(&serialized_message), &doc),
                   "parse serialized checkbox group");
    TEST_ASSERT_EQ(3u, yyjson_arr_size(yyjson_obj_get(doc.root, "values")),
                   "serialized checkbox group values count");
    dc_json_doc_free(&doc);
    dc_string_free(&serialized_message);
    dc_json_mut_doc_free(&mut_doc);
    dc_component_free(&component);

    const char* checkbox_json =
        "{\"type\":23,\"custom_id\":\"like_checkbox\",\"default\":true,\"value\":true}";
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(checkbox_json, &doc), "parse checkbox json");
    TEST_ASSERT_EQ(DC_OK, dc_component_init(&component), "init checkbox component");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_component_from_val(doc.root, &component),
                   "parse checkbox component");
    TEST_ASSERT_EQ(DC_COMPONENT_TYPE_CHECKBOX, component.type, "checkbox type");
    TEST_ASSERT_EQ(1, component.default_val.is_set, "checkbox default set");
    TEST_ASSERT_EQ(1, component.default_val.value, "checkbox default value");
    TEST_ASSERT_EQ(1, component.value_bool.is_set, "checkbox bool value set");
    TEST_ASSERT_EQ(1, component.value_bool.value, "checkbox bool value");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_create(&mut_doc), "create mut doc for checkbox");
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&serialized_message), "init serialized checkbox");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_component_to_mut(&mut_doc, mut_doc.root, &component),
                   "serialize checkbox component");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_serialize(&mut_doc, &serialized_message),
                   "serialize checkbox json");
    dc_json_doc_free(&doc);
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(dc_string_cstr(&serialized_message), &doc),
                   "parse serialized checkbox");
    TEST_ASSERT_EQ(1, yyjson_get_bool(yyjson_obj_get(doc.root, "default")),
                   "serialized checkbox default");
    TEST_ASSERT_EQ(1, yyjson_get_bool(yyjson_obj_get(doc.root, "value")),
                   "serialized checkbox value");
    dc_json_doc_free(&doc);
    dc_string_free(&serialized_message);
    dc_json_mut_doc_free(&mut_doc);
    dc_component_free(&component);

    const char* string_select_response_json =
        "{\"component_type\":3,\"custom_id\":\"flavor_select\",\"values\":[\"vanilla\",\"strawberry\"]}";
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(string_select_response_json, &doc), "parse string select response json");
    TEST_ASSERT_EQ(DC_OK, dc_component_init(&component), "init string select response component");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_component_from_val(doc.root, &component),
                   "parse string select response component");
    TEST_ASSERT_EQ(DC_COMPONENT_TYPE_STRING_SELECT, component.type, "string select response type");
    TEST_ASSERT_EQ(1, component.uses_component_type, "string select response uses component_type");
    TEST_ASSERT_EQ(1, component.has_values, "string select response has string values");
    TEST_ASSERT_EQ(0, component.has_snowflake_values, "string select response has no snowflake values");
    TEST_ASSERT_EQ(2u, dc_vec_length(&component.values), "string select response values count");
    {
        const dc_string_t* selected = dc_vec_at(&component.values, (size_t)0);
        TEST_ASSERT_NEQ(NULL, selected, "string select response first value exists");
        TEST_ASSERT_STR_EQ("vanilla", dc_string_cstr(selected), "string select response first value");
    }
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_create(&mut_doc), "create mut doc for string select response");
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&serialized_message), "init serialized string select response");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_component_to_mut(&mut_doc, mut_doc.root, &component),
                   "serialize string select response component");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_serialize(&mut_doc, &serialized_message),
                   "serialize string select response json");
    dc_json_doc_free(&doc);
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(dc_string_cstr(&serialized_message), &doc),
                   "parse serialized string select response");
    TEST_ASSERT_EQ(3, (int)yyjson_get_sint(yyjson_obj_get(doc.root, "component_type")),
                   "serialized string select response component_type");
    TEST_ASSERT_NULL(yyjson_obj_get(doc.root, "type"), "serialized string select response omits type");
    TEST_ASSERT_EQ(2u, yyjson_arr_size(yyjson_obj_get(doc.root, "values")),
                   "serialized string select response values count");
    TEST_ASSERT_STR_EQ("strawberry", yyjson_get_str(yyjson_arr_get(yyjson_obj_get(doc.root, "values"), (size_t)1)),
                       "serialized string select response second value");
    dc_json_doc_free(&doc);
    dc_string_free(&serialized_message);
    dc_json_mut_doc_free(&mut_doc);
    dc_component_free(&component);

    const char* user_select_response_json =
        "{\"component_type\":5,\"custom_id\":\"user_select\",\"values\":[\"123456789012345678\",\"234567890123456789\"]}";
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(user_select_response_json, &doc), "parse user select response json");
    TEST_ASSERT_EQ(DC_OK, dc_component_init(&component), "init user select response component");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_component_from_val(doc.root, &component),
                   "parse user select response component");
    TEST_ASSERT_EQ(DC_COMPONENT_TYPE_USER_SELECT, component.type, "user select response type");
    TEST_ASSERT_EQ(1, component.uses_component_type, "user select response uses component_type");
    TEST_ASSERT_EQ(0, component.has_values, "user select response has no string values");
    TEST_ASSERT_EQ(1, component.has_snowflake_values, "user select response has snowflake values");
    TEST_ASSERT_EQ(2u, dc_vec_length(&component.snowflake_values),
                   "user select response snowflake values count");
    {
        const dc_snowflake_t* selected = dc_vec_at(&component.snowflake_values, (size_t)1);
        TEST_ASSERT_NEQ(NULL, selected, "user select response second snowflake exists");
        TEST_ASSERT_EQ(234567890123456789ULL, *selected, "user select response second snowflake value");
    }
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_create(&mut_doc), "create mut doc for user select response");
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&serialized_message), "init serialized user select response");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_component_to_mut(&mut_doc, mut_doc.root, &component),
                   "serialize user select response component");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_serialize(&mut_doc, &serialized_message),
                   "serialize user select response json");
    dc_json_doc_free(&doc);
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(dc_string_cstr(&serialized_message), &doc),
                   "parse serialized user select response");
    TEST_ASSERT_EQ(5, (int)yyjson_get_sint(yyjson_obj_get(doc.root, "component_type")),
                   "serialized user select response component_type");
    TEST_ASSERT_NULL(yyjson_obj_get(doc.root, "type"), "serialized user select response omits type");
    TEST_ASSERT_EQ(2u, yyjson_arr_size(yyjson_obj_get(doc.root, "values")),
                   "serialized user select response values count");
    TEST_ASSERT_STR_EQ("123456789012345678", yyjson_get_str(yyjson_arr_get(yyjson_obj_get(doc.root, "values"), (size_t)0)),
                       "serialized user select response first value");
    dc_json_doc_free(&doc);
    dc_string_free(&serialized_message);
    dc_json_mut_doc_free(&mut_doc);
    dc_component_free(&component);

    const char* file_upload_response_json =
        "{\"type\":19,\"custom_id\":\"avatar_upload\",\"values\":[\"345678901234567890\"]}";
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(file_upload_response_json, &doc), "parse file upload response json");
    TEST_ASSERT_EQ(DC_OK, dc_component_init(&component), "init file upload response component");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_component_from_val(doc.root, &component),
                   "parse file upload response component");
    TEST_ASSERT_EQ(DC_COMPONENT_TYPE_FILE_UPLOAD, component.type, "file upload response type");
    TEST_ASSERT_EQ(0, component.uses_component_type, "file upload response keeps type");
    TEST_ASSERT_EQ(1, component.has_snowflake_values, "file upload response has snowflake values");
    TEST_ASSERT_EQ(1u, dc_vec_length(&component.snowflake_values),
                   "file upload response snowflake values count");
    {
        const dc_snowflake_t* uploaded = dc_vec_at(&component.snowflake_values, (size_t)0);
        TEST_ASSERT_NEQ(NULL, uploaded, "file upload response snowflake exists");
        TEST_ASSERT_EQ(345678901234567890ULL, *uploaded, "file upload response snowflake value");
    }
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_create(&mut_doc), "create mut doc for file upload response");
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&serialized_message), "init serialized file upload response");
    TEST_ASSERT_EQ(DC_OK, dc_json_model_component_to_mut(&mut_doc, mut_doc.root, &component),
                   "serialize file upload response component");
    TEST_ASSERT_EQ(DC_OK, dc_json_mut_doc_serialize(&mut_doc, &serialized_message),
                   "serialize file upload response json");
    dc_json_doc_free(&doc);
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(dc_string_cstr(&serialized_message), &doc),
                   "parse serialized file upload response");
    TEST_ASSERT_EQ(19, (int)yyjson_get_sint(yyjson_obj_get(doc.root, "type")),
                   "serialized file upload response type");
    TEST_ASSERT_NULL(yyjson_obj_get(doc.root, "component_type"),
                     "serialized file upload response omits component_type");
    TEST_ASSERT_STR_EQ("345678901234567890",
                       yyjson_get_str(yyjson_arr_get(yyjson_obj_get(doc.root, "values"), (size_t)0)),
                       "serialized file upload response value");
    dc_json_doc_free(&doc);
    dc_string_free(&serialized_message);
    dc_json_mut_doc_free(&mut_doc);
    dc_component_free(&component);

    const char* message_with_extended_fields =
        "{\"id\":\"3001\",\"channel_id\":\"3002\",\"author\":{\"id\":\"123\",\"username\":\"alice\"},"
        "\"content\":\"with extra\",\"timestamp\":\"2024-01-01T00:00:00.000Z\",\"tts\":false,"
        "\"mention_everyone\":false,\"pinned\":false,\"type\":0,"
        "\"application\":{\"id\":\"777\",\"name\":\"Test App\"},"
        "\"message_snapshots\":[{\"message\":{\"type\":0,\"content\":\"forwarded\","
        "\"embeds\":[],\"attachments\":[],\"timestamp\":\"2024-01-01T00:00:00.000Z\","
        "\"edited_timestamp\":null,\"flags\":0,\"mentions\":[],\"mention_roles\":[],"
        "\"sticker_items\":[],\"components\":[]}}],"
        "\"interaction_metadata\":{\"id\":\"333\",\"type\":2,\"user\":{\"id\":\"123\",\"username\":\"alice\"},"
        "\"authorizing_integration_owners\":{\"0\":\"123\"}},"
        "\"resolved\":{\"users\":{\"123\":{\"id\":\"123\",\"username\":\"alice\"}}},"
        "\"poll\":{\"question\":{\"text\":\"Q?\"},\"answers\":[{\"answer_id\":1,\"poll_media\":{\"text\":\"A\"}}],"
        "\"expiry\":\"2025-01-01T00:00:00.000Z\",\"allow_multiselect\":false,\"layout_type\":1}}";
    TEST_ASSERT_EQ(DC_OK, dc_message_init(&message), "init message with extended fields");
    TEST_ASSERT_EQ(DC_OK, dc_message_from_json(message_with_extended_fields, &message),
                   "parse message with extended fields");
    TEST_ASSERT_EQ(1, message.has_application, "message application set");
    TEST_ASSERT_EQ(1, message.has_message_snapshots, "message snapshots set");
    TEST_ASSERT_EQ(1, message.has_interaction_metadata, "message interaction metadata set");
    TEST_ASSERT_EQ(1, message.has_resolved, "message resolved set");
    TEST_ASSERT_EQ(1, message.has_poll, "message poll set");
    TEST_ASSERT_NEQ(0u, dc_string_length(&message.application_json), "application json captured");
    TEST_ASSERT_NEQ(0u, dc_string_length(&message.poll_json), "poll json captured");

    TEST_ASSERT_EQ(DC_OK, dc_string_init(&serialized_message), "init extended serialized message");
    TEST_ASSERT_EQ(DC_OK, dc_message_to_json(&message, &serialized_message),
                   "serialize message with extended fields");
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(dc_string_cstr(&serialized_message), &doc),
                   "parse serialized extended message");
    TEST_ASSERT_EQ(1, yyjson_is_obj(yyjson_obj_get(doc.root, "application")),
                   "serialized application object");
    TEST_ASSERT_EQ(1, yyjson_is_arr(yyjson_obj_get(doc.root, "message_snapshots")),
                   "serialized message_snapshots array");
    TEST_ASSERT_EQ(1, yyjson_is_obj(yyjson_obj_get(doc.root, "interaction_metadata")),
                   "serialized interaction_metadata object");
    TEST_ASSERT_EQ(1, yyjson_is_obj(yyjson_obj_get(doc.root, "resolved")),
                   "serialized resolved object");
    TEST_ASSERT_EQ(1, yyjson_is_obj(yyjson_obj_get(doc.root, "poll")),
                   "serialized poll object");
    dc_json_doc_free(&doc);
    dc_string_free(&serialized_message);
    dc_message_free(&message);

    const char* message_missing_id =
        "{\"channel_id\":\"1000\",\"author\":{\"id\":\"123\",\"username\":\"alice\"},"
        "\"content\":\"hi\",\"timestamp\":\"2024-01-01T00:00:00.000Z\",\"tts\":false,"
        "\"mention_everyone\":false,\"pinned\":false,\"type\":0}";
    TEST_ASSERT_EQ(DC_OK, dc_message_init(&message), "init message missing id");
    TEST_ASSERT_EQ(DC_ERROR_NOT_FOUND, dc_message_from_json(message_missing_id, &message), "message missing id");
    dc_message_free(&message);
    
    TEST_SUITE_END("JSON Tests");
}
