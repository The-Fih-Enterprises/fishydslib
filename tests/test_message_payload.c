/**
 * @file test_message_payload.c
 * @brief High-level Components V2 and typed payload tests
 */

#include "test_utils.h"

#include <yyjson.h>

#include "client/dc_client.h"
#include "client/dc_components_v2.h"
#include "client/dc_message_payload.h"
#include "json/dc_json.h"

static void test_components_v2_payload_serialization(void) {
    dc_message_payload_t payload;
    dc_component_t heading;
    dc_component_t container;
    dc_component_t section;
    dc_component_t section_text;
    dc_component_t thumbnail;
    dc_component_t row;
    dc_component_t primary;
    dc_component_t link;
    dc_string_t json;
    dc_json_doc_t doc;

    TEST_ASSERT_EQ(DC_OK, dc_message_payload_init_components_v2(&payload),
                   "initialize Components V2 payload");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_text_display_init(&heading, "# Typed panel"),
                   "initialize top-level text display");
    TEST_ASSERT_EQ(DC_OK, dc_message_payload_add_component_move(&payload, &heading),
                   "move top-level text display into payload");
    TEST_ASSERT_EQ(0, heading.type, "moved component is reset");

    TEST_ASSERT_EQ(DC_OK, dc_component_v2_container_init(&container),
                   "initialize container");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_set_accent_color(&container, 0x5865F2u),
                   "set container accent color");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_section_init(&section),
                   "initialize section");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_text_display_init(
                              &section_text, "No hand-written JSON is required."),
                   "initialize section text");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_add_child_move(&section, &section_text),
                   "add section text");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_thumbnail_init(
                              &thumbnail, "https://cdn.example.test/fishy.png"),
                   "initialize section thumbnail");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_set_accessory_move(&section, &thumbnail),
                   "set section accessory");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_add_child_move(&container, &section),
                   "add section to container");

    TEST_ASSERT_EQ(DC_OK, dc_component_v2_action_row_init(&row),
                   "initialize action row");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_button_init(
                              &primary, DC_BUTTON_STYLE_PRIMARY, "Run", "typed:run"),
                   "initialize interactive button");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_add_child_move(&row, &primary),
                   "add interactive button");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_link_button_init(
                              &link, "Docs", "https://discord.com/developers/docs/components/reference"),
                   "initialize link button");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_add_child_move(&row, &link),
                   "add link button");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_add_child_move(&container, &row),
                   "add action row to container");
    TEST_ASSERT_EQ(DC_OK, dc_message_payload_add_component_move(&payload, &container),
                   "move container into payload");
    TEST_ASSERT_EQ(DC_OK, dc_message_payload_validate(&payload),
                   "validate complete Components V2 payload");

    TEST_ASSERT_EQ(DC_OK, dc_string_init(&json), "initialize payload JSON string");
    TEST_ASSERT_EQ(DC_OK, dc_message_payload_to_json(&payload, &json),
                   "serialize typed payload");
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(dc_string_cstr(&json), &doc),
                   "parse serialized typed payload");
    TEST_ASSERT_EQ(32768, yyjson_get_int(yyjson_obj_get(doc.root, "flags")),
                   "Components V2 flag serialized");

    yyjson_val* allowed_mentions = yyjson_obj_get(doc.root, "allowed_mentions");
    yyjson_val* parse = allowed_mentions ? yyjson_obj_get(allowed_mentions, "parse") : NULL;
    TEST_ASSERT_NOT_NULL(parse, "mention-safe parse list serialized");
    TEST_ASSERT_EQ(0u, yyjson_arr_size(parse), "mention-safe parse list is empty");

    yyjson_val* components = yyjson_obj_get(doc.root, "components");
    TEST_ASSERT_EQ(2u, yyjson_arr_size(components), "two top-level components serialized");
    yyjson_val* serialized_container = yyjson_arr_get(components, (size_t)1);
    TEST_ASSERT_EQ(DC_COMPONENT_TYPE_CONTAINER,
                   yyjson_get_int(yyjson_obj_get(serialized_container, "type")),
                   "container type serialized");
    TEST_ASSERT_EQ(0x5865F2,
                   yyjson_get_int(yyjson_obj_get(serialized_container, "accent_color")),
                   "container accent serialized");

    dc_json_doc_free(&doc);
    dc_string_free(&json);
    dc_message_payload_free(&payload);
}

static void test_select_and_gallery_builders(void) {
    dc_component_t select;
    dc_component_t row;
    dc_component_t gallery;

    TEST_ASSERT_EQ(DC_OK, dc_component_v2_string_select_init(&select, "fish:kind"),
                   "initialize string select");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_set_placeholder(&select, "Choose a fish"),
                   "set select placeholder");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_select_add_option(
                              &select, "Salmon", "salmon", "Anadromous", 1),
                   "add first select option");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_select_add_option(
                              &select, "Tuna", "tuna", NULL, 0),
                   "add second select option");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_set_select_range(&select, 1, 2),
                   "set select range");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_action_row_init(&row),
                   "initialize select action row");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_add_child_move(&row, &select),
                   "move select into action row");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_validate(&row),
                   "validate select action row");

    TEST_ASSERT_EQ(DC_OK, dc_component_v2_media_gallery_init(&gallery),
                   "initialize media gallery");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_gallery_add_item(
                              &gallery, "https://cdn.example.test/fish.png", "A fish", 0),
                   "add gallery item");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_validate(&gallery),
                   "validate media gallery");

    dc_component_free(&gallery);
    dc_component_free(&row);
}

static void test_multipart_upload_metadata(void) {
    dc_message_payload_t payload;
    dc_component_t gallery;
    dc_string_t json;
    dc_json_doc_t doc;
    TEST_ASSERT_EQ(DC_OK, dc_message_payload_init_components_v2(&payload),
                   "initialize upload payload");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_media_gallery_init(&gallery),
                   "initialize attachment gallery");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_gallery_add_item(
                              &gallery, "attachment://welcome.jpg",
                              "Welcome banner", 0),
                   "reference multipart attachment");
    TEST_ASSERT_EQ(DC_OK, dc_message_payload_add_component_move(&payload, &gallery),
                   "add attachment gallery");
    TEST_ASSERT_EQ(DC_OK, dc_message_payload_add_upload(
                              &payload, 0u, "welcome.jpg", "Welcome banner"),
                   "add typed upload metadata");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_message_payload_add_upload(
                                                  &payload, 0u, "other.jpg", NULL),
                   "reject duplicate multipart index");
    TEST_ASSERT_EQ(DC_OK, dc_message_payload_add_upload(
                              &payload, 1u, "second.jpg", NULL),
                   "add second typed upload metadata");
    TEST_ASSERT_EQ(DC_OK, dc_string_init(&json), "initialize upload JSON");
    TEST_ASSERT_EQ(DC_OK, dc_message_payload_to_json(&payload, &json),
                   "serialize upload metadata");
    TEST_ASSERT_EQ(DC_OK, dc_json_parse(dc_string_cstr(&json), &doc),
                   "parse upload metadata JSON");
    yyjson_val* attachments = yyjson_obj_get(doc.root, "attachments");
    yyjson_val* attachment = yyjson_arr_get(attachments, (size_t)0u);
    yyjson_val* second_attachment = yyjson_arr_get(attachments, (size_t)1u);
    TEST_ASSERT_EQ(2u, yyjson_arr_size(attachments), "two uploads serialized");
    TEST_ASSERT_EQ(0u, yyjson_get_uint(yyjson_obj_get(attachment, "id")),
                   "multipart upload index serialized");
    TEST_ASSERT_STR_EQ("welcome.jpg",
                       yyjson_get_str(yyjson_obj_get(attachment, "filename")),
                       "multipart filename serialized");
    TEST_ASSERT_EQ(1u, yyjson_get_uint(yyjson_obj_get(second_attachment, "id")),
                   "second multipart upload index serialized");
    dc_json_doc_free(&doc);
    dc_string_free(&json);
    dc_message_payload_free(&payload);
}

static void test_payload_rejects_invalid_layouts(void) {
    dc_message_payload_t payload;
    dc_component_t row;
    dc_component_t first;
    dc_component_t duplicate;
    dc_component_t select;

    TEST_ASSERT_EQ(DC_OK, dc_message_payload_init_components_v2(&payload),
                   "initialize validation payload");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM,
                   dc_message_payload_set_content(&payload, "content is disabled in V2"),
                   "Components V2 rejects standard content");

    TEST_ASSERT_EQ(DC_OK, dc_component_v2_action_row_init(&row),
                   "initialize duplicate-id row");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_button_init(
                              &first, DC_BUTTON_STYLE_PRIMARY, "First", "same-id"),
                   "initialize first duplicate button");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_add_child_move(&row, &first),
                   "add first duplicate button");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_button_init(
                              &duplicate, DC_BUTTON_STYLE_SECONDARY, "Second", "same-id"),
                   "initialize second duplicate button");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_add_child_move(&row, &duplicate),
                   "composition accepts button before global id validation");
    TEST_ASSERT_EQ(DC_OK, dc_message_payload_add_component_move(&payload, &row),
                   "move duplicate-id row into payload");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_message_payload_validate(&payload),
                   "payload rejects duplicate custom ids");
    dc_message_payload_free(&payload);

    TEST_ASSERT_EQ(DC_OK, dc_component_v2_action_row_init(&row),
                   "initialize mixed row");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_button_init(
                              &first, DC_BUTTON_STYLE_PRIMARY, "Button", "button-id"),
                   "initialize mixed-row button");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_add_child_move(&row, &first),
                   "add mixed-row button");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_string_select_init(&select, "select-id"),
                   "initialize mixed-row select");
    TEST_ASSERT_EQ(DC_OK, dc_component_v2_select_add_option(
                              &select, "One", "one", NULL, 0),
                   "add mixed-row select option");
    TEST_ASSERT_EQ(DC_ERROR_INVALID_PARAM, dc_component_v2_add_child_move(&row, &select),
                   "action row rejects mixing buttons and a select");
    dc_component_free(&select);
    dc_component_free(&row);
}

static void test_payload_client_guard_paths(void) {
    dc_message_payload_t payload;
    TEST_ASSERT_EQ(DC_OK, dc_message_payload_init_components_v2(&payload),
                   "initialize client guard payload");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_client_create_message_payload(NULL, (dc_snowflake_t)1, &payload, NULL),
                   "typed channel send rejects null client");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_client_interaction_respond_message_payload(
                       NULL, (dc_snowflake_t)1, "token", &payload),
                   "typed interaction response rejects null client");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_client_interaction_update_message_payload(
                       NULL, (dc_snowflake_t)1, "token", &payload),
                   "typed interaction update rejects null client");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_client_edit_message_payload(
                       NULL, (dc_snowflake_t)1, (dc_snowflake_t)2, &payload, NULL),
                   "typed message edit rejects null client");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_client_create_message_payload_multipart(
                       NULL, (dc_snowflake_t)1, &payload, "x", (size_t)1u,
                       "x.jpg", "image/jpeg", NULL),
                   "typed multipart create rejects null client");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_client_edit_message_payload_multipart(
                       NULL, (dc_snowflake_t)1, (dc_snowflake_t)2, &payload,
                       "x", (size_t)1u, "x.jpg", "image/jpeg", NULL),
                   "typed multipart edit rejects null client");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_client_interaction_edit_original_response_payload(
                       NULL, (dc_snowflake_t)1, "token", &payload),
                   "typed original response edit rejects null client");
    TEST_ASSERT_EQ(DC_ERROR_NULL_POINTER,
                   dc_client_interaction_create_followup_message_payload(
                       NULL, (dc_snowflake_t)1, "token", &payload, NULL),
                   "typed follow-up rejects null client");
    dc_message_payload_free(&payload);
}

int main(void) {
    test_init();
    TEST_SUITE_BEGIN("Typed Message Payload Tests");

    test_components_v2_payload_serialization();
    test_select_and_gallery_builders();
    test_multipart_upload_metadata();
    test_payload_rejects_invalid_layouts();
    test_payload_client_guard_paths();

    test_cleanup();
    TEST_SUITE_END("Typed Message Payload Tests");
}
