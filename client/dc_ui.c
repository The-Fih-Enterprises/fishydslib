/**
 * @file dc_ui.c
 * @brief Zero-malloc Arena-backed Discord Components V2 & Modals V2 Wire Builder.
 */

#include "client/dc_ui.h"
#include "model/dc_message.h"
#include <string.h>
#include <yyjson.h>

#define DC_UI_CUSTOM_ID_MAX   100u
#define DC_UI_LABEL_MAX       80u
#define DC_UI_MODAL_TITLE_MAX 45u
#define DC_UI_LABEL_TEXT_MAX  45u
#define DC_UI_LABEL_DESC_MAX  100u
#define DC_UI_URL_MAX         512u
#define DC_UI_SELECT_TEXT_MAX 100u
#define DC_UI_PLACEHOLDER_MAX 150u
#define DC_UI_MEDIA_DESC_MAX  1024u
#define DC_UI_SECTION_MAX     3u
#define DC_UI_ROW_BTNS_MAX    5u
#define DC_UI_GALLERY_MAX     10u
#define DC_UI_SELECT_OPTS_MAX 25u
#define DC_UI_CHOICE_OPTS_MAX 10u

static dc_status_t dc_ui_fail(dc_ui_t* ui, dc_status_t st) {
    if (ui && ui->status == DC_OK) ui->status = st;
    return ui ? ui->status : st;
}

static int dc_ui_str_bounded(const char* s, size_t min_len, size_t max_len) {
    if (!s) return 0;
    size_t len = strlen(s);
    return len >= min_len && len <= max_len;
}

static dc_status_t dc_ui_count_component(dc_ui_t* ui) {
    if (ui->total_components >= DC_UI_MAX_COMPONENTS) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    ui->total_components++;
    return DC_OK;
}

static dc_status_t dc_ui_register_custom_id(dc_ui_t* ui, const char* custom_id) {
    if (!dc_ui_str_bounded(custom_id, 1u, DC_UI_CUSTOM_ID_MAX)) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    uint64_t h = dc_slice_hash_fnv1a(dc_slice_from_cstr(custom_id));
    for (size_t i = 0; i < ui->custom_id_count; i++) {
        if (ui->custom_id_hashes[i] == h) {
            return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
        }
    }
    if (ui->custom_id_count >= DC_UI_MAX_COMPONENTS) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    ui->custom_id_hashes[ui->custom_id_count++] = h;
    return DC_OK;
}

static dc_ui_scope_t* dc_ui_top(dc_ui_t* ui) {
    return (ui && ui->depth > 0u) ? &ui->stack[ui->depth - 1u] : NULL;
}

static int dc_ui_is_message_mode(const dc_ui_t* ui) {
    return ui && (ui->mode == DC_UI_MODE_MESSAGE_V2 || ui->mode == DC_UI_MODE_INTERACTION_V2);
}

static yyjson_mut_val* dc_ui_add_child_obj(dc_ui_t* ui, dc_ui_scope_t* scope, dc_component_type_t type) {
    if (dc_ui_count_component(ui) != DC_OK) return NULL;
    yyjson_mut_val* obj = NULL;
    if (scope->kind == DC_UI_SCOPE_LABEL) {
        if (scope->child_count != 0u) {
            (void)dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
            return NULL;
        }
        obj = yyjson_mut_obj_add_obj(ui->doc.doc, scope->obj, "component");
    } else {
        obj = yyjson_mut_arr_add_obj(ui->doc.doc, scope->arr);
    }
    if (!obj || !yyjson_mut_obj_add_int(ui->doc.doc, obj, "type", (int64_t)type)) {
        (void)dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
        return NULL;
    }
    scope->child_count++;
    return obj;
}

static dc_status_t dc_ui_push_scope(dc_ui_t* ui, dc_ui_scope_kind_t kind,
                                    yyjson_mut_val* obj, yyjson_mut_val* arr) {
    if (ui->depth >= DC_UI_MAX_NEST_DEPTH) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    dc_ui_scope_t* s = &ui->stack[ui->depth++];
    memset(s, 0, sizeof(*s));
    s->kind = kind;
    s->obj = obj;
    s->arr = arr;
    return DC_OK;
}

static dc_status_t dc_ui_init_common(dc_ui_t* ui, dc_arena_t* arena, dc_ui_mode_t mode) {
    if (!ui || !arena) return DC_ERROR_NULL_POINTER;
    memset(ui, 0, sizeof(*ui));
    ui->arena = arena;
    ui->mode = mode;
    ui->status = dc_json_mut_doc_create_arena(arena, &ui->doc);
    return ui->status;
}

static dc_status_t dc_ui_attach_mention_safe(dc_ui_t* ui, yyjson_mut_val* target_obj) {
    yyjson_mut_val* am = yyjson_mut_obj_add_obj(ui->doc.doc, target_obj, "allowed_mentions");
    if (!am) return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    yyjson_mut_val* parse = yyjson_mut_obj_add_arr(ui->doc.doc, am, "parse");
    if (!parse) return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    return DC_OK;
}

dc_status_t dc_ui_begin_message_v2(dc_ui_t* ui, dc_arena_t* arena) {
    dc_status_t st = dc_ui_init_common(ui, arena, DC_UI_MODE_MESSAGE_V2);
    if (st != DC_OK) return st;

    ui->payload_obj = ui->doc.root;
    ui->flags = (uint64_t)DC_MESSAGE_FLAG_IS_COMPONENTS_V2;
    st = dc_ui_attach_mention_safe(ui, ui->payload_obj);
    if (st != DC_OK) return st;

    yyjson_mut_val* comps = yyjson_mut_obj_add_arr(ui->doc.doc, ui->payload_obj, "components");
    if (!comps) return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    return dc_ui_push_scope(ui, DC_UI_SCOPE_ROOT, ui->payload_obj, comps);
}

dc_status_t dc_ui_begin_interaction_v2(dc_ui_t* ui, dc_arena_t* arena,
                                       int callback_type, int ephemeral) {
    if (callback_type != 4 && callback_type != 7) return DC_ERROR_INVALID_PARAM;
    dc_status_t st = dc_ui_init_common(ui, arena, DC_UI_MODE_INTERACTION_V2);
    if (st != DC_OK) return st;

    if (!yyjson_mut_obj_add_int(ui->doc.doc, ui->doc.root, "type", (int64_t)callback_type)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    yyjson_mut_val* data = yyjson_mut_obj_add_obj(ui->doc.doc, ui->doc.root, "data");
    if (!data) return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);

    ui->payload_obj = data;
    ui->flags = (uint64_t)DC_MESSAGE_FLAG_IS_COMPONENTS_V2 |
                (ephemeral ? (uint64_t)DC_MESSAGE_FLAG_EPHEMERAL : 0ULL);
    st = dc_ui_attach_mention_safe(ui, ui->payload_obj);
    if (st != DC_OK) return st;

    yyjson_mut_val* comps = yyjson_mut_obj_add_arr(ui->doc.doc, ui->payload_obj, "components");
    if (!comps) return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    return dc_ui_push_scope(ui, DC_UI_SCOPE_ROOT, ui->payload_obj, comps);
}

dc_status_t dc_ui_begin_modal(dc_ui_t* ui, dc_arena_t* arena,
                              const char* custom_id, const char* title) {
    if (!ui || !arena || !custom_id || !title) return DC_ERROR_NULL_POINTER;
    if (!dc_ui_str_bounded(custom_id, 1u, DC_UI_CUSTOM_ID_MAX) ||
        !dc_ui_str_bounded(title, 1u, DC_UI_MODAL_TITLE_MAX)) {
        return DC_ERROR_INVALID_PARAM;
    }
    dc_status_t st = dc_ui_init_common(ui, arena, DC_UI_MODE_MODAL_V2);
    if (st != DC_OK) return st;

    if (!yyjson_mut_obj_add_int(ui->doc.doc, ui->doc.root, "type", 9)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    yyjson_mut_val* data = yyjson_mut_obj_add_obj(ui->doc.doc, ui->doc.root, "data");
    if (!data ||
        !yyjson_mut_obj_add_strcpy(ui->doc.doc, data, "custom_id", custom_id) ||
        !yyjson_mut_obj_add_strcpy(ui->doc.doc, data, "title", title)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    ui->payload_obj = data;
    yyjson_mut_val* comps = yyjson_mut_obj_add_arr(ui->doc.doc, data, "components");
    if (!comps) return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    return dc_ui_push_scope(ui, DC_UI_SCOPE_ROOT, data, comps);
}

dc_status_t dc_ui_add_flags(dc_ui_t* ui, uint64_t flags) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    if (!dc_ui_is_message_mode(ui)) return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    ui->flags |= flags;
    return DC_OK;
}

dc_status_t dc_ui_add_upload(dc_ui_t* ui, uint32_t id,
                             const char* filename, const char* description) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    if (!dc_ui_is_message_mode(ui) || !dc_ui_str_bounded(filename, 1u, 255u) ||
        (description && strlen(description) > DC_UI_MEDIA_DESC_MAX) ||
        ui->upload_count >= 16u) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    for (size_t i = 0; i < ui->upload_count; i++) {
        if (ui->upload_ids[i] == id) return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    ui->upload_ids[ui->upload_count++] = id;

    if (!ui->attachments_arr) {
        ui->attachments_arr = yyjson_mut_obj_add_arr(ui->doc.doc, ui->payload_obj, "attachments");
        if (!ui->attachments_arr) return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    yyjson_mut_val* att = yyjson_mut_arr_add_obj(ui->doc.doc, ui->attachments_arr);
    if (!att ||
        !yyjson_mut_obj_add_uint(ui->doc.doc, att, "id", (uint64_t)id) ||
        !yyjson_mut_obj_add_strcpy(ui->doc.doc, att, "filename", filename)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    if (description && description[0] != '\0') {
        if (!yyjson_mut_obj_add_strcpy(ui->doc.doc, att, "description", description)) {
            return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
        }
    }
    return DC_OK;
}

dc_status_t dc_ui_text(dc_ui_t* ui, const char* markdown) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    if (!markdown || markdown[0] == '\0') return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);

    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!top) return dc_ui_fail(ui, DC_ERROR_INVALID_STATE);

    /* Text Display allowed at Root (message & modal), Container, or Section (up to 3) */
    if (top->kind == DC_UI_SCOPE_SECTION) {
        if (top->child_count >= DC_UI_SECTION_MAX) return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    } else if (top->kind != DC_UI_SCOPE_ROOT && top->kind != DC_UI_SCOPE_CONTAINER) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }

    size_t len = strlen(markdown);
    if (ui->total_text_chars + len > DC_UI_MAX_TEXT_DISPLAY_CHARS) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    ui->total_text_chars += len;

    yyjson_mut_val* obj = dc_ui_add_child_obj(ui, top, DC_COMPONENT_TYPE_TEXT_DISPLAY);
    if (!obj) return ui->status;
    if (!yyjson_mut_obj_add_strncpy(ui->doc.doc, obj, "content", markdown, len)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    return DC_OK;
}

dc_status_t dc_ui_separator(dc_ui_t* ui, int divider, int spacing) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    if (!dc_ui_is_message_mode(ui) || (spacing != 1 && spacing != 2)) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!top || (top->kind != DC_UI_SCOPE_ROOT && top->kind != DC_UI_SCOPE_CONTAINER)) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    yyjson_mut_val* obj = dc_ui_add_child_obj(ui, top, DC_COMPONENT_TYPE_SEPARATOR);
    if (!obj) return ui->status;
    if (!yyjson_mut_obj_add_bool(ui->doc.doc, obj, "divider", divider ? true : false) ||
        !yyjson_mut_obj_add_int(ui->doc.doc, obj, "spacing", (int64_t)spacing)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    return DC_OK;
}

dc_status_t dc_ui_file(dc_ui_t* ui, const char* attachment_url, int spoiler) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    if (!dc_ui_is_message_mode(ui) || !attachment_url ||
        strncmp(attachment_url, "attachment://", 13u) != 0 || attachment_url[13] == '\0') {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!top || (top->kind != DC_UI_SCOPE_ROOT && top->kind != DC_UI_SCOPE_CONTAINER)) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    yyjson_mut_val* obj = dc_ui_add_child_obj(ui, top, DC_COMPONENT_TYPE_FILE);
    if (!obj) return ui->status;
    yyjson_mut_val* file_obj = yyjson_mut_obj_add_obj(ui->doc.doc, obj, "file");
    if (!file_obj || !yyjson_mut_obj_add_strcpy(ui->doc.doc, file_obj, "url", attachment_url)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    if (spoiler && !yyjson_mut_obj_add_bool(ui->doc.doc, obj, "spoiler", true)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    return DC_OK;
}

dc_status_t dc_ui_container_begin(dc_ui_t* ui, int has_accent,
                                  uint32_t accent_rgb, int spoiler) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    /* Discord forbids nested containers: only valid at message Root */
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!dc_ui_is_message_mode(ui) || !top || top->kind != DC_UI_SCOPE_ROOT) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    if (has_accent && accent_rgb > 0xFFFFFFu) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    yyjson_mut_val* obj = dc_ui_add_child_obj(ui, top, DC_COMPONENT_TYPE_CONTAINER);
    if (!obj) return ui->status;
    if (has_accent && !yyjson_mut_obj_add_uint(ui->doc.doc, obj, "accent_color", accent_rgb)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    if (spoiler && !yyjson_mut_obj_add_bool(ui->doc.doc, obj, "spoiler", true)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    yyjson_mut_val* comps = yyjson_mut_obj_add_arr(ui->doc.doc, obj, "components");
    if (!comps) return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    return dc_ui_push_scope(ui, DC_UI_SCOPE_CONTAINER, obj, comps);
}

dc_status_t dc_ui_container_end(dc_ui_t* ui) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!top || top->kind != DC_UI_SCOPE_CONTAINER || top->child_count == 0u) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_STATE);
    }
    ui->depth--;
    return DC_OK;
}

dc_status_t dc_ui_section_begin(dc_ui_t* ui) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!dc_ui_is_message_mode(ui) || !top ||
        (top->kind != DC_UI_SCOPE_ROOT && top->kind != DC_UI_SCOPE_CONTAINER)) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    yyjson_mut_val* obj = dc_ui_add_child_obj(ui, top, DC_COMPONENT_TYPE_SECTION);
    if (!obj) return ui->status;
    yyjson_mut_val* comps = yyjson_mut_obj_add_arr(ui->doc.doc, obj, "components");
    if (!comps) return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    return dc_ui_push_scope(ui, DC_UI_SCOPE_SECTION, obj, comps);
}

dc_status_t dc_ui_section_thumbnail(dc_ui_t* ui, const char* media_url,
                                    const char* description, int spoiler) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!top || top->kind != DC_UI_SCOPE_SECTION || top->has_accessory ||
        !media_url || media_url[0] == '\0' ||
        (description && strlen(description) > DC_UI_MEDIA_DESC_MAX)) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    if (dc_ui_count_component(ui) != DC_OK) return ui->status;

    yyjson_mut_val* acc = yyjson_mut_obj_add_obj(ui->doc.doc, top->obj, "accessory");
    if (!acc || !yyjson_mut_obj_add_int(ui->doc.doc, acc, "type", DC_COMPONENT_TYPE_THUMBNAIL)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    yyjson_mut_val* media = yyjson_mut_obj_add_obj(ui->doc.doc, acc, "media");
    if (!media || !yyjson_mut_obj_add_strcpy(ui->doc.doc, media, "url", media_url)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    if (description && description[0] != '\0') {
        if (!yyjson_mut_obj_add_strcpy(ui->doc.doc, acc, "description", description)) {
            return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
        }
    }
    if (spoiler && !yyjson_mut_obj_add_bool(ui->doc.doc, acc, "spoiler", true)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    top->has_accessory = 1;
    return DC_OK;
}

static dc_status_t dc_ui_fill_button(dc_ui_t* ui, yyjson_mut_val* obj,
                                     dc_button_style_t style, const char* label,
                                     const char* custom_id, const char* url,
                                     dc_snowflake_t sku_id, int disabled) {
    if (!yyjson_mut_obj_add_int(ui->doc.doc, obj, "style", (int64_t)style)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    if (label && !yyjson_mut_obj_add_strcpy(ui->doc.doc, obj, "label", label)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    if (custom_id && !yyjson_mut_obj_add_strcpy(ui->doc.doc, obj, "custom_id", custom_id)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    if (url && !yyjson_mut_obj_add_strcpy(ui->doc.doc, obj, "url", url)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    if (sku_id != DC_SNOWFLAKE_NULL) {
        if (dc_json_mut_set_snowflake(&ui->doc, obj, "sku_id", sku_id) != DC_OK) {
            return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
        }
    }
    if (disabled && !yyjson_mut_obj_add_bool(ui->doc.doc, obj, "disabled", true)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    return DC_OK;
}

dc_status_t dc_ui_section_button(dc_ui_t* ui, dc_button_style_t style,
                                 const char* label, const char* custom_id, int disabled) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!top || top->kind != DC_UI_SCOPE_SECTION || top->has_accessory ||
        style < DC_BUTTON_STYLE_PRIMARY || style > DC_BUTTON_STYLE_DANGER ||
        !dc_ui_str_bounded(label, 1u, DC_UI_LABEL_MAX)) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    if (dc_ui_register_custom_id(ui, custom_id) != DC_OK) return ui->status;
    if (dc_ui_count_component(ui) != DC_OK) return ui->status;

    yyjson_mut_val* acc = yyjson_mut_obj_add_obj(ui->doc.doc, top->obj, "accessory");
    if (!acc || !yyjson_mut_obj_add_int(ui->doc.doc, acc, "type", DC_COMPONENT_TYPE_BUTTON)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    top->has_accessory = 1;
    return dc_ui_fill_button(ui, acc, style, label, custom_id, NULL, DC_SNOWFLAKE_NULL, disabled);
}

dc_status_t dc_ui_section_link_button(dc_ui_t* ui, const char* label,
                                      const char* url, int disabled) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!top || top->kind != DC_UI_SCOPE_SECTION || top->has_accessory ||
        !dc_ui_str_bounded(label, 1u, DC_UI_LABEL_MAX) ||
        !dc_ui_str_bounded(url, 1u, DC_UI_URL_MAX)) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    if (dc_ui_count_component(ui) != DC_OK) return ui->status;

    yyjson_mut_val* acc = yyjson_mut_obj_add_obj(ui->doc.doc, top->obj, "accessory");
    if (!acc || !yyjson_mut_obj_add_int(ui->doc.doc, acc, "type", DC_COMPONENT_TYPE_BUTTON)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    top->has_accessory = 1;
    return dc_ui_fill_button(ui, acc, DC_BUTTON_STYLE_LINK, label, NULL, url, DC_SNOWFLAKE_NULL, disabled);
}

dc_status_t dc_ui_section_end(dc_ui_t* ui) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!top || top->kind != DC_UI_SCOPE_SECTION ||
        top->child_count == 0u || top->child_count > DC_UI_SECTION_MAX ||
        !top->has_accessory) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_STATE);
    }
    ui->depth--;
    return DC_OK;
}

dc_status_t dc_ui_gallery_begin(dc_ui_t* ui) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!dc_ui_is_message_mode(ui) || !top ||
        (top->kind != DC_UI_SCOPE_ROOT && top->kind != DC_UI_SCOPE_CONTAINER)) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    yyjson_mut_val* obj = dc_ui_add_child_obj(ui, top, DC_COMPONENT_TYPE_MEDIA_GALLERY);
    if (!obj) return ui->status;
    yyjson_mut_val* items = yyjson_mut_obj_add_arr(ui->doc.doc, obj, "items");
    if (!items) return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    return dc_ui_push_scope(ui, DC_UI_SCOPE_GALLERY, obj, items);
}

dc_status_t dc_ui_gallery_item(dc_ui_t* ui, const char* media_url,
                               const char* description, int spoiler) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!top || top->kind != DC_UI_SCOPE_GALLERY ||
        top->child_count >= DC_UI_GALLERY_MAX ||
        !media_url || media_url[0] == '\0' ||
        (description && strlen(description) > DC_UI_MEDIA_DESC_MAX)) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    yyjson_mut_val* item = yyjson_mut_arr_add_obj(ui->doc.doc, top->arr);
    if (!item) return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    yyjson_mut_val* media = yyjson_mut_obj_add_obj(ui->doc.doc, item, "media");
    if (!media || !yyjson_mut_obj_add_strcpy(ui->doc.doc, media, "url", media_url)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    if (description && description[0] != '\0') {
        if (!yyjson_mut_obj_add_strcpy(ui->doc.doc, item, "description", description)) {
            return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
        }
    }
    if (spoiler && !yyjson_mut_obj_add_bool(ui->doc.doc, item, "spoiler", true)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    top->child_count++;
    return DC_OK;
}

dc_status_t dc_ui_gallery_end(dc_ui_t* ui) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!top || top->kind != DC_UI_SCOPE_GALLERY || top->child_count == 0u) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_STATE);
    }
    ui->depth--;
    return DC_OK;
}

dc_status_t dc_ui_action_row_begin(dc_ui_t* ui) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!dc_ui_is_message_mode(ui) || !top ||
        (top->kind != DC_UI_SCOPE_ROOT && top->kind != DC_UI_SCOPE_CONTAINER)) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    yyjson_mut_val* obj = dc_ui_add_child_obj(ui, top, DC_COMPONENT_TYPE_ACTION_ROW);
    if (!obj) return ui->status;
    yyjson_mut_val* comps = yyjson_mut_obj_add_arr(ui->doc.doc, obj, "components");
    if (!comps) return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    return dc_ui_push_scope(ui, DC_UI_SCOPE_ACTION_ROW, obj, comps);
}

dc_status_t dc_ui_action_row_end(dc_ui_t* ui) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!top || top->kind != DC_UI_SCOPE_ACTION_ROW || top->child_count == 0u) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_STATE);
    }
    ui->depth--;
    return DC_OK;
}

dc_status_t dc_ui_button(dc_ui_t* ui, dc_button_style_t style,
                         const char* label, const char* custom_id, int disabled) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!top || top->kind != DC_UI_SCOPE_ACTION_ROW ||
        top->row_mode == 2 || top->child_count >= DC_UI_ROW_BTNS_MAX ||
        style < DC_BUTTON_STYLE_PRIMARY || style > DC_BUTTON_STYLE_DANGER ||
        !dc_ui_str_bounded(label, 1u, DC_UI_LABEL_MAX)) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    if (dc_ui_register_custom_id(ui, custom_id) != DC_OK) return ui->status;
    yyjson_mut_val* obj = dc_ui_add_child_obj(ui, top, DC_COMPONENT_TYPE_BUTTON);
    if (!obj) return ui->status;
    top->row_mode = 1;
    return dc_ui_fill_button(ui, obj, style, label, custom_id, NULL, DC_SNOWFLAKE_NULL, disabled);
}

dc_status_t dc_ui_link_button(dc_ui_t* ui, const char* label,
                              const char* url, int disabled) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!top || top->kind != DC_UI_SCOPE_ACTION_ROW ||
        top->row_mode == 2 || top->child_count >= DC_UI_ROW_BTNS_MAX ||
        !dc_ui_str_bounded(label, 1u, DC_UI_LABEL_MAX) ||
        !dc_ui_str_bounded(url, 1u, DC_UI_URL_MAX)) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    yyjson_mut_val* obj = dc_ui_add_child_obj(ui, top, DC_COMPONENT_TYPE_BUTTON);
    if (!obj) return ui->status;
    top->row_mode = 1;
    return dc_ui_fill_button(ui, obj, DC_BUTTON_STYLE_LINK, label, NULL, url, DC_SNOWFLAKE_NULL, disabled);
}

dc_status_t dc_ui_premium_button(dc_ui_t* ui, dc_snowflake_t sku_id, int disabled) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!top || top->kind != DC_UI_SCOPE_ACTION_ROW ||
        top->row_mode == 2 || top->child_count >= DC_UI_ROW_BTNS_MAX ||
        !dc_snowflake_is_valid(sku_id)) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    yyjson_mut_val* obj = dc_ui_add_child_obj(ui, top, DC_COMPONENT_TYPE_BUTTON);
    if (!obj) return ui->status;
    top->row_mode = 1;
    return dc_ui_fill_button(ui, obj, DC_BUTTON_STYLE_PREMIUM, NULL, NULL, NULL, sku_id, disabled);
}

dc_status_t dc_ui_string_select_begin(dc_ui_t* ui, const char* custom_id,
                                      const char* placeholder, int min_values,
                                      int max_values, int disabled) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!top) return dc_ui_fail(ui, DC_ERROR_INVALID_STATE);

    if (top->kind == DC_UI_SCOPE_ACTION_ROW) {
        if (top->child_count != 0u) return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
        top->row_mode = 2;
    } else if (top->kind != DC_UI_SCOPE_LABEL) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }

    int eff_min = min_values < 0 ? 1 : min_values;
    int eff_max = max_values <= 0 ? 1 : max_values;
    if (eff_min > eff_max || eff_max > 25 ||
        (placeholder && !dc_ui_str_bounded(placeholder, 1u, DC_UI_PLACEHOLDER_MAX))) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    if (dc_ui_register_custom_id(ui, custom_id) != DC_OK) return ui->status;

    yyjson_mut_val* obj = dc_ui_add_child_obj(ui, top, DC_COMPONENT_TYPE_STRING_SELECT);
    if (!obj) return ui->status;
    if (!yyjson_mut_obj_add_strcpy(ui->doc.doc, obj, "custom_id", custom_id)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    if (placeholder && !yyjson_mut_obj_add_strcpy(ui->doc.doc, obj, "placeholder", placeholder)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    if (!yyjson_mut_obj_add_int(ui->doc.doc, obj, "min_values", eff_min) ||
        !yyjson_mut_obj_add_int(ui->doc.doc, obj, "max_values", eff_max)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    if (disabled && !yyjson_mut_obj_add_bool(ui->doc.doc, obj, "disabled", true)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    yyjson_mut_val* opts = yyjson_mut_obj_add_arr(ui->doc.doc, obj, "options");
    if (!opts) return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);

    dc_status_t st = dc_ui_push_scope(ui, DC_UI_SCOPE_STRING_SELECT, obj, opts);
    if (st == DC_OK) {
        dc_ui_scope_t* s = dc_ui_top(ui);
        s->min_values = eff_min;
        s->max_values = eff_max;
    }
    return st;
}

dc_status_t dc_ui_select_option(dc_ui_t* ui, const char* label, const char* value,
                                const char* description, int is_default) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!top || top->kind != DC_UI_SCOPE_STRING_SELECT ||
        top->child_count >= DC_UI_SELECT_OPTS_MAX ||
        !dc_ui_str_bounded(label, 1u, DC_UI_SELECT_TEXT_MAX) ||
        !dc_ui_str_bounded(value, 1u, DC_UI_SELECT_TEXT_MAX) ||
        (description && strlen(description) > DC_UI_SELECT_TEXT_MAX)) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    yyjson_mut_val* opt = yyjson_mut_arr_add_obj(ui->doc.doc, top->arr);
    if (!opt ||
        !yyjson_mut_obj_add_strcpy(ui->doc.doc, opt, "label", label) ||
        !yyjson_mut_obj_add_strcpy(ui->doc.doc, opt, "value", value)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    if (description && description[0] != '\0') {
        if (!yyjson_mut_obj_add_strcpy(ui->doc.doc, opt, "description", description)) {
            return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
        }
    }
    if (is_default && !yyjson_mut_obj_add_bool(ui->doc.doc, opt, "default", true)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    top->child_count++;
    return DC_OK;
}

dc_status_t dc_ui_string_select_end(dc_ui_t* ui) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!top || top->kind != DC_UI_SCOPE_STRING_SELECT ||
        top->child_count == 0u || (size_t)top->max_values > top->child_count) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_STATE);
    }
    ui->depth--;
    return DC_OK;
}

dc_status_t dc_ui_auto_select(dc_ui_t* ui, dc_component_type_t select_type,
                              const char* custom_id, const char* placeholder,
                              int min_values, int max_values, int disabled) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    if (select_type != DC_COMPONENT_TYPE_USER_SELECT &&
        select_type != DC_COMPONENT_TYPE_ROLE_SELECT &&
        select_type != DC_COMPONENT_TYPE_MENTIONABLE_SELECT &&
        select_type != DC_COMPONENT_TYPE_CHANNEL_SELECT) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!top) return dc_ui_fail(ui, DC_ERROR_INVALID_STATE);
    if (top->kind == DC_UI_SCOPE_ACTION_ROW) {
        if (top->child_count != 0u) return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
        top->row_mode = 2;
    } else if (top->kind != DC_UI_SCOPE_LABEL) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }

    int eff_min = min_values < 0 ? 1 : min_values;
    int eff_max = max_values <= 0 ? 1 : max_values;
    if (eff_min > eff_max || eff_max > 25 ||
        (placeholder && !dc_ui_str_bounded(placeholder, 1u, DC_UI_PLACEHOLDER_MAX))) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    if (dc_ui_register_custom_id(ui, custom_id) != DC_OK) return ui->status;

    yyjson_mut_val* obj = dc_ui_add_child_obj(ui, top, select_type);
    if (!obj) return ui->status;
    if (!yyjson_mut_obj_add_strcpy(ui->doc.doc, obj, "custom_id", custom_id) ||
        !yyjson_mut_obj_add_int(ui->doc.doc, obj, "min_values", eff_min) ||
        !yyjson_mut_obj_add_int(ui->doc.doc, obj, "max_values", eff_max)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    if (placeholder && !yyjson_mut_obj_add_strcpy(ui->doc.doc, obj, "placeholder", placeholder)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    if (disabled && !yyjson_mut_obj_add_bool(ui->doc.doc, obj, "disabled", true)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    return DC_OK;
}

/* ---- Modal V2 Components ---- */

dc_status_t dc_ui_label_begin(dc_ui_t* ui, const char* label, const char* description) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (ui->mode != DC_UI_MODE_MODAL_V2 || !top || top->kind != DC_UI_SCOPE_ROOT ||
        top->child_count >= DC_UI_MAX_MODAL_COMPONENTS ||
        !dc_ui_str_bounded(label, 1u, DC_UI_LABEL_TEXT_MAX) ||
        (description && strlen(description) > DC_UI_LABEL_DESC_MAX)) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    yyjson_mut_val* obj = dc_ui_add_child_obj(ui, top, DC_COMPONENT_TYPE_LABEL);
    if (!obj) return ui->status;
    if (!yyjson_mut_obj_add_strcpy(ui->doc.doc, obj, "label", label)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    if (description && description[0] != '\0') {
        if (!yyjson_mut_obj_add_strcpy(ui->doc.doc, obj, "description", description)) {
            return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
        }
    }
    return dc_ui_push_scope(ui, DC_UI_SCOPE_LABEL, obj, NULL);
}

dc_status_t dc_ui_label_end(dc_ui_t* ui) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!top || top->kind != DC_UI_SCOPE_LABEL || top->child_count != 1u) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_STATE);
    }
    ui->depth--;
    return DC_OK;
}

dc_status_t dc_ui_text_input(dc_ui_t* ui, const char* custom_id,
                             dc_text_input_style_t style, const char* placeholder,
                             const char* value, int min_len, int max_len, int required) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!top || top->kind != DC_UI_SCOPE_LABEL ||
        (style != DC_TEXT_INPUT_STYLE_SHORT && style != DC_TEXT_INPUT_STYLE_PARAGRAPH) ||
        min_len < 0 || max_len < 0 || max_len > 4000 ||
        (max_len > 0 && min_len > max_len) ||
        (placeholder && strlen(placeholder) > 100u) ||
        (value && strlen(value) > 4000u)) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    if (dc_ui_register_custom_id(ui, custom_id) != DC_OK) return ui->status;

    yyjson_mut_val* obj = dc_ui_add_child_obj(ui, top, DC_COMPONENT_TYPE_TEXT_INPUT);
    if (!obj) return ui->status;
    if (!yyjson_mut_obj_add_strcpy(ui->doc.doc, obj, "custom_id", custom_id) ||
        !yyjson_mut_obj_add_int(ui->doc.doc, obj, "style", (int64_t)style) ||
        !yyjson_mut_obj_add_bool(ui->doc.doc, obj, "required", required ? true : false)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    if (min_len > 0 && !yyjson_mut_obj_add_int(ui->doc.doc, obj, "min_length", min_len)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    if (max_len > 0 && !yyjson_mut_obj_add_int(ui->doc.doc, obj, "max_length", max_len)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    if (placeholder && placeholder[0] != '\0' &&
        !yyjson_mut_obj_add_strcpy(ui->doc.doc, obj, "placeholder", placeholder)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    if (value && value[0] != '\0' &&
        !yyjson_mut_obj_add_strcpy(ui->doc.doc, obj, "value", value)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    return DC_OK;
}

dc_status_t dc_ui_file_upload(dc_ui_t* ui, const char* custom_id,
                              int min_values, int max_values, int required) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!top || top->kind != DC_UI_SCOPE_LABEL) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    int eff_min = min_values < 0 ? 1 : min_values;
    int eff_max = max_values <= 0 ? 1 : max_values;
    if (eff_min > eff_max || eff_max > 10) return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    if (dc_ui_register_custom_id(ui, custom_id) != DC_OK) return ui->status;

    yyjson_mut_val* obj = dc_ui_add_child_obj(ui, top, DC_COMPONENT_TYPE_FILE_UPLOAD);
    if (!obj) return ui->status;
    if (!yyjson_mut_obj_add_strcpy(ui->doc.doc, obj, "custom_id", custom_id) ||
        !yyjson_mut_obj_add_int(ui->doc.doc, obj, "min_values", eff_min) ||
        !yyjson_mut_obj_add_int(ui->doc.doc, obj, "max_values", eff_max) ||
        !yyjson_mut_obj_add_bool(ui->doc.doc, obj, "required", required ? true : false)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    return DC_OK;
}

dc_status_t dc_ui_radio_group_begin(dc_ui_t* ui, const char* custom_id, int required) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!top || top->kind != DC_UI_SCOPE_LABEL) return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    if (dc_ui_register_custom_id(ui, custom_id) != DC_OK) return ui->status;

    yyjson_mut_val* obj = dc_ui_add_child_obj(ui, top, DC_COMPONENT_TYPE_RADIO_GROUP);
    if (!obj) return ui->status;
    if (!yyjson_mut_obj_add_strcpy(ui->doc.doc, obj, "custom_id", custom_id) ||
        !yyjson_mut_obj_add_bool(ui->doc.doc, obj, "required", required ? true : false)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    yyjson_mut_val* opts = yyjson_mut_obj_add_arr(ui->doc.doc, obj, "options");
    if (!opts) return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    return dc_ui_push_scope(ui, DC_UI_SCOPE_RADIO_GROUP, obj, opts);
}

dc_status_t dc_ui_checkbox_group_begin(dc_ui_t* ui, const char* custom_id,
                                       int min_values, int max_values, int required) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!top || top->kind != DC_UI_SCOPE_LABEL) return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    int eff_min = min_values < 0 ? 0 : min_values;
    int eff_max = max_values <= 0 ? 1 : max_values;
    if (eff_min > eff_max || eff_max > 10) return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    if (dc_ui_register_custom_id(ui, custom_id) != DC_OK) return ui->status;

    yyjson_mut_val* obj = dc_ui_add_child_obj(ui, top, DC_COMPONENT_TYPE_CHECKBOX_GROUP);
    if (!obj) return ui->status;
    if (!yyjson_mut_obj_add_strcpy(ui->doc.doc, obj, "custom_id", custom_id) ||
        !yyjson_mut_obj_add_int(ui->doc.doc, obj, "min_values", eff_min) ||
        !yyjson_mut_obj_add_int(ui->doc.doc, obj, "max_values", eff_max) ||
        !yyjson_mut_obj_add_bool(ui->doc.doc, obj, "required", required ? true : false)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    yyjson_mut_val* opts = yyjson_mut_obj_add_arr(ui->doc.doc, obj, "options");
    if (!opts) return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    dc_status_t st = dc_ui_push_scope(ui, DC_UI_SCOPE_CHECKBOX_GROUP, obj, opts);
    if (st == DC_OK) {
        dc_ui_scope_t* s = dc_ui_top(ui);
        s->min_values = eff_min;
        s->max_values = eff_max;
    }
    return st;
}

dc_status_t dc_ui_choice_option(dc_ui_t* ui, const char* label, const char* value,
                                const char* description, int is_default) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!top || (top->kind != DC_UI_SCOPE_RADIO_GROUP && top->kind != DC_UI_SCOPE_CHECKBOX_GROUP) ||
        top->child_count >= DC_UI_CHOICE_OPTS_MAX ||
        !dc_ui_str_bounded(label, 1u, DC_UI_SELECT_TEXT_MAX) ||
        !dc_ui_str_bounded(value, 1u, DC_UI_SELECT_TEXT_MAX) ||
        (description && strlen(description) > DC_UI_SELECT_TEXT_MAX)) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    }
    yyjson_mut_val* opt = yyjson_mut_arr_add_obj(ui->doc.doc, top->arr);
    if (!opt ||
        !yyjson_mut_obj_add_strcpy(ui->doc.doc, opt, "label", label) ||
        !yyjson_mut_obj_add_strcpy(ui->doc.doc, opt, "value", value)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    if (description && description[0] != '\0' &&
        !yyjson_mut_obj_add_strcpy(ui->doc.doc, opt, "description", description)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    if (is_default && !yyjson_mut_obj_add_bool(ui->doc.doc, opt, "default", true)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    top->child_count++;
    return DC_OK;
}

dc_status_t dc_ui_radio_group_end(dc_ui_t* ui) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!top || top->kind != DC_UI_SCOPE_RADIO_GROUP || top->child_count < 2u) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_STATE);
    }
    ui->depth--;
    return DC_OK;
}

dc_status_t dc_ui_checkbox_group_end(dc_ui_t* ui) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!top || top->kind != DC_UI_SCOPE_CHECKBOX_GROUP ||
        top->child_count == 0u || (size_t)top->max_values > top->child_count) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_STATE);
    }
    ui->depth--;
    return DC_OK;
}

dc_status_t dc_ui_checkbox(dc_ui_t* ui, const char* custom_id, int default_checked) {
    if (!ui) return DC_ERROR_NULL_POINTER;
    if (ui->status != DC_OK) return ui->status;
    dc_ui_scope_t* top = dc_ui_top(ui);
    if (!top || top->kind != DC_UI_SCOPE_LABEL) return dc_ui_fail(ui, DC_ERROR_INVALID_PARAM);
    if (dc_ui_register_custom_id(ui, custom_id) != DC_OK) return ui->status;

    yyjson_mut_val* obj = dc_ui_add_child_obj(ui, top, DC_COMPONENT_TYPE_CHECKBOX);
    if (!obj) return ui->status;
    if (!yyjson_mut_obj_add_strcpy(ui->doc.doc, obj, "custom_id", custom_id) ||
        !yyjson_mut_obj_add_bool(ui->doc.doc, obj, "default", default_checked ? true : false)) {
        return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
    }
    return DC_OK;
}

dc_status_t dc_ui_status(const dc_ui_t* ui) {
    return ui ? ui->status : DC_ERROR_NULL_POINTER;
}

dc_status_t dc_ui_finish(dc_ui_t* ui, dc_slice_t* out_json) {
    if (!ui || !out_json) return DC_ERROR_NULL_POINTER;
    *out_json = DC_SLICE_EMPTY;
    if (ui->status != DC_OK) return ui->status;
    if (ui->depth != 1u || ui->stack[0].child_count == 0u) {
        return dc_ui_fail(ui, DC_ERROR_INVALID_STATE);
    }
    if (dc_ui_is_message_mode(ui)) {
        if (!yyjson_mut_obj_add_uint(ui->doc.doc, ui->payload_obj, "flags", ui->flags)) {
            return dc_ui_fail(ui, DC_ERROR_OUT_OF_MEMORY);
        }
    }
    dc_status_t st = dc_json_mut_doc_serialize_arena(&ui->doc, ui->arena, out_json);
    if (st != DC_OK) return dc_ui_fail(ui, st);
    return DC_OK;
}
