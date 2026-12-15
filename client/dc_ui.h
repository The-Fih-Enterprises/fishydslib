#ifndef DC_UI_H
#define DC_UI_H

/**
 * @file dc_ui.h
 * @brief Zero-malloc Arena-backed Discord Components V2 & Modals V2 Wire Builder.
 *
 * Builds validated, compact Discord API v10 wire JSON directly inside a reusable
 * `dc_arena_t` in a single pass with zero per-component heap allocations and
 * sticky error propagation (check status once at `dc_ui_finish`).
 *
 * Supports all Discord Components V2 message types (Action Row, Button/Link/Premium,
 * String/User/Role/Mentionable/Channel Select, Section, Text Display, Thumbnail,
 * Media Gallery, File, Separator, Container) and Modal V2 types (Label, Text Input,
 * File Upload, Radio Group, Checkbox Group, Checkbox).
 */

#include <stddef.h>
#include <stdint.h>
#include "core/dc_status.h"
#include "core/dc_arena.h"
#include "core/dc_slice.h"
#include "core/dc_snowflake.h"
#include "json/dc_json.h"
#include "model/dc_component.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DC_UI_MAX_COMPONENTS         40u
#define DC_UI_MAX_TEXT_DISPLAY_CHARS 4000u
#define DC_UI_MAX_MODAL_COMPONENTS   5u
#define DC_UI_MAX_NEST_DEPTH         8u

typedef enum {
    DC_UI_MODE_MESSAGE_V2 = 1,
    DC_UI_MODE_INTERACTION_V2 = 2,
    DC_UI_MODE_MODAL_V2 = 3
} dc_ui_mode_t;

typedef enum {
    DC_UI_SCOPE_ROOT = 0,
    DC_UI_SCOPE_CONTAINER = 1,
    DC_UI_SCOPE_SECTION = 2,
    DC_UI_SCOPE_ACTION_ROW = 3,
    DC_UI_SCOPE_GALLERY = 4,
    DC_UI_SCOPE_STRING_SELECT = 5,
    DC_UI_SCOPE_LABEL = 6,
    DC_UI_SCOPE_RADIO_GROUP = 7,
    DC_UI_SCOPE_CHECKBOX_GROUP = 8
} dc_ui_scope_kind_t;

typedef struct {
    dc_ui_scope_kind_t kind;
    yyjson_mut_val* obj;
    yyjson_mut_val* arr;
    size_t child_count;
    int has_accessory;
    int row_mode; /**< 0=empty, 1=buttons, 2=select */
    int min_values;
    int max_values;
} dc_ui_scope_t;

typedef struct {
    dc_arena_t* arena;
    dc_json_mut_doc_t doc;
    yyjson_mut_val* payload_obj;
    yyjson_mut_val* attachments_arr;
    dc_ui_mode_t mode;
    dc_status_t status;
    uint64_t flags;
    size_t total_components;
    size_t total_text_chars;
    size_t depth;
    dc_ui_scope_t stack[DC_UI_MAX_NEST_DEPTH];
    uint64_t custom_id_hashes[DC_UI_MAX_COMPONENTS];
    size_t custom_id_count;
    uint32_t upload_ids[16];
    size_t upload_count;
} dc_ui_t;

/* ---- Root Builders ---- */

dc_status_t dc_ui_begin_message_v2(dc_ui_t* ui, dc_arena_t* arena);
dc_status_t dc_ui_begin_interaction_v2(dc_ui_t* ui, dc_arena_t* arena,
                                       int callback_type, int ephemeral);
dc_status_t dc_ui_begin_modal(dc_ui_t* ui, dc_arena_t* arena,
                              const char* custom_id, const char* title);

/* ---- Message Flags & Attachments ---- */

dc_status_t dc_ui_add_flags(dc_ui_t* ui, uint64_t flags);
dc_status_t dc_ui_add_upload(dc_ui_t* ui, uint32_t id,
                             const char* filename, const char* description);

/* ---- Layout & Content Components V2 ---- */

dc_status_t dc_ui_text(dc_ui_t* ui, const char* markdown);
dc_status_t dc_ui_separator(dc_ui_t* ui, int divider, int spacing);
dc_status_t dc_ui_file(dc_ui_t* ui, const char* attachment_url, int spoiler);

dc_status_t dc_ui_container_begin(dc_ui_t* ui, int has_accent,
                                  uint32_t accent_rgb, int spoiler);
dc_status_t dc_ui_container_end(dc_ui_t* ui);

dc_status_t dc_ui_section_begin(dc_ui_t* ui);
dc_status_t dc_ui_section_thumbnail(dc_ui_t* ui, const char* media_url,
                                    const char* description, int spoiler);
dc_status_t dc_ui_section_button(dc_ui_t* ui, dc_button_style_t style,
                                 const char* label, const char* custom_id, int disabled);
dc_status_t dc_ui_section_link_button(dc_ui_t* ui, const char* label,
                                      const char* url, int disabled);
dc_status_t dc_ui_section_end(dc_ui_t* ui);

dc_status_t dc_ui_gallery_begin(dc_ui_t* ui);
dc_status_t dc_ui_gallery_item(dc_ui_t* ui, const char* media_url,
                               const char* description, int spoiler);
dc_status_t dc_ui_gallery_end(dc_ui_t* ui);

/* ---- Interactive Components ---- */

dc_status_t dc_ui_action_row_begin(dc_ui_t* ui);
dc_status_t dc_ui_action_row_end(dc_ui_t* ui);

dc_status_t dc_ui_button(dc_ui_t* ui, dc_button_style_t style,
                         const char* label, const char* custom_id, int disabled);
dc_status_t dc_ui_link_button(dc_ui_t* ui, const char* label,
                              const char* url, int disabled);
dc_status_t dc_ui_premium_button(dc_ui_t* ui, dc_snowflake_t sku_id, int disabled);

dc_status_t dc_ui_string_select_begin(dc_ui_t* ui, const char* custom_id,
                                      const char* placeholder, int min_values,
                                      int max_values, int disabled);
dc_status_t dc_ui_select_option(dc_ui_t* ui, const char* label, const char* value,
                                const char* description, int is_default);
dc_status_t dc_ui_string_select_end(dc_ui_t* ui);

dc_status_t dc_ui_auto_select(dc_ui_t* ui, dc_component_type_t select_type,
                              const char* custom_id, const char* placeholder,
                              int min_values, int max_values, int disabled);

/* ---- Modal V2 Components (Types 18, 4, 19, 21, 22, 23) ---- */

dc_status_t dc_ui_label_begin(dc_ui_t* ui, const char* label, const char* description);
dc_status_t dc_ui_label_end(dc_ui_t* ui);

dc_status_t dc_ui_text_input(dc_ui_t* ui, const char* custom_id,
                             dc_text_input_style_t style, const char* placeholder,
                             const char* value, int min_len, int max_len, int required);
dc_status_t dc_ui_file_upload(dc_ui_t* ui, const char* custom_id,
                              int min_values, int max_values, int required);

dc_status_t dc_ui_radio_group_begin(dc_ui_t* ui, const char* custom_id, int required);
dc_status_t dc_ui_checkbox_group_begin(dc_ui_t* ui, const char* custom_id,
                                       int min_values, int max_values, int required);
dc_status_t dc_ui_choice_option(dc_ui_t* ui, const char* label, const char* value,
                                const char* description, int is_default);
dc_status_t dc_ui_radio_group_end(dc_ui_t* ui);
dc_status_t dc_ui_checkbox_group_end(dc_ui_t* ui);

dc_status_t dc_ui_checkbox(dc_ui_t* ui, const char* custom_id, int default_checked);

/* ---- Finalize ---- */

dc_status_t dc_ui_status(const dc_ui_t* ui);
dc_status_t dc_ui_finish(dc_ui_t* ui, dc_slice_t* out_json);

#ifdef __cplusplus
}
#endif

#endif /* DC_UI_H */
