/**
 * @file dc_components_v2.c
 * @brief Validated high-level authoring helpers for Discord message components
 */

#include "client/dc_components_v2.h"

#include <string.h>

#include "core/dc_alloc.h"
#include "model/dc_channel.h"

#define DC_COMPONENT_CUSTOM_ID_MAX_LEN ((size_t)100)
#define DC_COMPONENT_BUTTON_LABEL_MAX_LEN ((size_t)80)
#define DC_COMPONENT_BUTTON_URL_MAX_LEN ((size_t)512)
#define DC_COMPONENT_SELECT_TEXT_MAX_LEN ((size_t)100)
#define DC_COMPONENT_SELECT_PLACEHOLDER_MAX_LEN ((size_t)150)
#define DC_COMPONENT_MEDIA_DESCRIPTION_MAX_LEN ((size_t)1024)
#define DC_COMPONENT_ATTACHMENT_PREFIX_LEN ((size_t)13)

static int dc_component_v2_is_select(dc_component_type_t type) {
    return type == DC_COMPONENT_TYPE_STRING_SELECT ||
           type == DC_COMPONENT_TYPE_USER_SELECT ||
           type == DC_COMPONENT_TYPE_ROLE_SELECT ||
           type == DC_COMPONENT_TYPE_MENTIONABLE_SELECT ||
           type == DC_COMPONENT_TYPE_CHANNEL_SELECT;
}

static int dc_component_v2_is_auto_select(dc_component_type_t type) {
    return type == DC_COMPONENT_TYPE_USER_SELECT ||
           type == DC_COMPONENT_TYPE_ROLE_SELECT ||
           type == DC_COMPONENT_TYPE_MENTIONABLE_SELECT ||
           type == DC_COMPONENT_TYPE_CHANNEL_SELECT;
}

static int dc_component_v2_is_channel_type(int type) {
    switch (type) {
        case DC_CHANNEL_TYPE_GUILD_TEXT:
        case DC_CHANNEL_TYPE_DM:
        case DC_CHANNEL_TYPE_GUILD_VOICE:
        case DC_CHANNEL_TYPE_GROUP_DM:
        case DC_CHANNEL_TYPE_GUILD_CATEGORY:
        case DC_CHANNEL_TYPE_GUILD_ANNOUNCEMENT:
        case DC_CHANNEL_TYPE_ANNOUNCEMENT_THREAD:
        case DC_CHANNEL_TYPE_PUBLIC_THREAD:
        case DC_CHANNEL_TYPE_PRIVATE_THREAD:
        case DC_CHANNEL_TYPE_GUILD_STAGE_VOICE:
        case DC_CHANNEL_TYPE_GUILD_DIRECTORY:
        case DC_CHANNEL_TYPE_GUILD_FORUM:
        case DC_CHANNEL_TYPE_GUILD_MEDIA:
            return 1;
        default:
            return 0;
    }
}

static int dc_component_v2_is_nonempty_bounded(const char* value, size_t max_len) {
    size_t len = 0;
    if (!value) return 0;
    len = strlen(value);
    return len > 0u && len <= max_len;
}

static int dc_component_v2_optional_string_valid(const dc_optional_string_t* value,
                                                  size_t min_len,
                                                  size_t max_len) {
    size_t len = 0;
    if (!value || !value->is_set) return 0;
    len = dc_string_length(&value->value);
    return len >= min_len && len <= max_len;
}

static dc_status_t dc_component_v2_set_optional_string(dc_optional_string_t* dst,
                                                        const char* value) {
    dc_status_t st = DC_OK;
    if (!dst || !value) return DC_ERROR_NULL_POINTER;
    st = dc_string_set_cstr(&dst->value, value);
    if (st == DC_OK) dst->is_set = 1;
    return st;
}

static dc_status_t dc_component_v2_init_type(dc_component_t* component,
                                              dc_component_type_t type) {
    dc_status_t st = DC_OK;
    if (!component) return DC_ERROR_NULL_POINTER;
    st = dc_component_init(component);
    if (st == DC_OK) component->type = type;
    return st;
}

static void dc_component_v2_move_reset(dc_component_t* component) {
    if (component) memset(component, 0, sizeof(*component));
}

dc_status_t dc_component_v2_action_row_init(dc_component_t* component) {
    return dc_component_v2_init_type(component, DC_COMPONENT_TYPE_ACTION_ROW);
}

dc_status_t dc_component_v2_button_init(dc_component_t* component,
                                         dc_button_style_t style,
                                         const char* label,
                                         const char* custom_id) {
    dc_status_t st = DC_OK;
    if (!component || !label || !custom_id) return DC_ERROR_NULL_POINTER;
    if (style < DC_BUTTON_STYLE_PRIMARY || style > DC_BUTTON_STYLE_DANGER) {
        return DC_ERROR_INVALID_PARAM;
    }
    if (!dc_component_v2_is_nonempty_bounded(label, DC_COMPONENT_BUTTON_LABEL_MAX_LEN) ||
        !dc_component_v2_is_nonempty_bounded(custom_id, DC_COMPONENT_CUSTOM_ID_MAX_LEN)) {
        return DC_ERROR_INVALID_PARAM;
    }

    st = dc_component_v2_init_type(component, DC_COMPONENT_TYPE_BUTTON);
    if (st != DC_OK) return st;
    component->style.is_set = 1;
    component->style.value = (int32_t)style;
    st = dc_component_v2_set_optional_string(&component->label, label);
    if (st == DC_OK) {
        st = dc_component_v2_set_optional_string(&component->custom_id, custom_id);
    }
    if (st != DC_OK) dc_component_free(component);
    return st;
}

dc_status_t dc_component_v2_link_button_init(dc_component_t* component,
                                              const char* label,
                                              const char* url) {
    dc_status_t st = DC_OK;
    if (!component || !label || !url) return DC_ERROR_NULL_POINTER;
    if (!dc_component_v2_is_nonempty_bounded(label, DC_COMPONENT_BUTTON_LABEL_MAX_LEN) ||
        !dc_component_v2_is_nonempty_bounded(url, DC_COMPONENT_BUTTON_URL_MAX_LEN)) {
        return DC_ERROR_INVALID_PARAM;
    }

    st = dc_component_v2_init_type(component, DC_COMPONENT_TYPE_BUTTON);
    if (st != DC_OK) return st;
    component->style.is_set = 1;
    component->style.value = (int32_t)DC_BUTTON_STYLE_LINK;
    st = dc_component_v2_set_optional_string(&component->label, label);
    if (st == DC_OK) st = dc_component_v2_set_optional_string(&component->url, url);
    if (st != DC_OK) dc_component_free(component);
    return st;
}

dc_status_t dc_component_v2_string_select_init(dc_component_t* component,
                                                const char* custom_id) {
    dc_status_t st = DC_OK;
    if (!component || !custom_id) return DC_ERROR_NULL_POINTER;
    if (!dc_component_v2_is_nonempty_bounded(custom_id, DC_COMPONENT_CUSTOM_ID_MAX_LEN)) {
        return DC_ERROR_INVALID_PARAM;
    }
    st = dc_component_v2_init_type(component, DC_COMPONENT_TYPE_STRING_SELECT);
    if (st != DC_OK) return st;
    st = dc_component_v2_set_optional_string(&component->custom_id, custom_id);
    if (st != DC_OK) dc_component_free(component);
    return st;
}

dc_status_t dc_component_v2_auto_select_init(dc_component_t* component,
                                              dc_component_type_t type,
                                              const char* custom_id) {
    dc_status_t st = DC_OK;
    if (!component || !custom_id) return DC_ERROR_NULL_POINTER;
    if (!dc_component_v2_is_auto_select(type) ||
        !dc_component_v2_is_nonempty_bounded(custom_id, DC_COMPONENT_CUSTOM_ID_MAX_LEN)) {
        return DC_ERROR_INVALID_PARAM;
    }
    st = dc_component_v2_init_type(component, type);
    if (st != DC_OK) return st;
    st = dc_component_v2_set_optional_string(&component->custom_id, custom_id);
    if (st != DC_OK) dc_component_free(component);
    return st;
}

dc_status_t dc_component_v2_text_display_init(dc_component_t* component,
                                               const char* content) {
    dc_status_t st = DC_OK;
    if (!component || !content) return DC_ERROR_NULL_POINTER;
    if (content[0] == '\0') return DC_ERROR_INVALID_PARAM;
    st = dc_component_v2_init_type(component, DC_COMPONENT_TYPE_TEXT_DISPLAY);
    if (st != DC_OK) return st;
    st = dc_component_v2_set_optional_string(&component->content, content);
    if (st != DC_OK) dc_component_free(component);
    return st;
}

dc_status_t dc_component_v2_section_init(dc_component_t* component) {
    return dc_component_v2_init_type(component, DC_COMPONENT_TYPE_SECTION);
}

dc_status_t dc_component_v2_thumbnail_init(dc_component_t* component,
                                            const char* media_url) {
    dc_status_t st = DC_OK;
    if (!component || !media_url) return DC_ERROR_NULL_POINTER;
    if (media_url[0] == '\0') return DC_ERROR_INVALID_PARAM;
    st = dc_component_v2_init_type(component, DC_COMPONENT_TYPE_THUMBNAIL);
    if (st != DC_OK) return st;
    component->media = (dc_unfurled_media_item_t*)dc_alloc(sizeof(*component->media));
    if (!component->media) {
        dc_component_free(component);
        return DC_ERROR_OUT_OF_MEMORY;
    }
    st = dc_unfurled_media_item_init(component->media);
    if (st == DC_OK) st = dc_string_set_cstr(&component->media->url, media_url);
    if (st != DC_OK) dc_component_free(component);
    return st;
}

dc_status_t dc_component_v2_media_gallery_init(dc_component_t* component) {
    return dc_component_v2_init_type(component, DC_COMPONENT_TYPE_MEDIA_GALLERY);
}

dc_status_t dc_component_v2_file_init(dc_component_t* component,
                                       const char* attachment_url) {
    dc_status_t st = DC_OK;
    if (!component || !attachment_url) return DC_ERROR_NULL_POINTER;
    if (strncmp(attachment_url, "attachment://", DC_COMPONENT_ATTACHMENT_PREFIX_LEN) != 0 ||
        attachment_url[DC_COMPONENT_ATTACHMENT_PREFIX_LEN] == '\0') {
        return DC_ERROR_INVALID_PARAM;
    }
    st = dc_component_v2_init_type(component, DC_COMPONENT_TYPE_FILE);
    if (st != DC_OK) return st;
    component->file = (dc_unfurled_media_item_t*)dc_alloc(sizeof(*component->file));
    if (!component->file) {
        dc_component_free(component);
        return DC_ERROR_OUT_OF_MEMORY;
    }
    st = dc_unfurled_media_item_init(component->file);
    if (st == DC_OK) st = dc_string_set_cstr(&component->file->url, attachment_url);
    if (st != DC_OK) dc_component_free(component);
    return st;
}

dc_status_t dc_component_v2_separator_init(dc_component_t* component,
                                            int divider,
                                            int spacing) {
    dc_status_t st = DC_OK;
    if (!component) return DC_ERROR_NULL_POINTER;
    if (spacing != 1 && spacing != 2) return DC_ERROR_INVALID_PARAM;
    st = dc_component_v2_init_type(component, DC_COMPONENT_TYPE_SEPARATOR);
    if (st != DC_OK) return st;
    component->divider.is_set = 1;
    component->divider.value = divider ? 1 : 0;
    component->spacing.is_set = 1;
    component->spacing.value = spacing;
    return DC_OK;
}

dc_status_t dc_component_v2_container_init(dc_component_t* component) {
    return dc_component_v2_init_type(component, DC_COMPONENT_TYPE_CONTAINER);
}

dc_status_t dc_component_v2_set_id(dc_component_t* component, int32_t id) {
    if (!component) return DC_ERROR_NULL_POINTER;
    component->id.is_set = 1;
    component->id.value = id;
    return DC_OK;
}

dc_status_t dc_component_v2_set_disabled(dc_component_t* component, int disabled) {
    if (!component) return DC_ERROR_NULL_POINTER;
    if (component->type != DC_COMPONENT_TYPE_BUTTON &&
        !dc_component_v2_is_select(component->type)) {
        return DC_ERROR_INVALID_PARAM;
    }
    component->disabled.is_set = 1;
    component->disabled.value = disabled ? 1 : 0;
    return DC_OK;
}

dc_status_t dc_component_v2_set_placeholder(dc_component_t* component,
                                             const char* placeholder) {
    if (!component || !placeholder) return DC_ERROR_NULL_POINTER;
    if (!dc_component_v2_is_select(component->type) ||
        !dc_component_v2_is_nonempty_bounded(placeholder,
                                              DC_COMPONENT_SELECT_PLACEHOLDER_MAX_LEN)) {
        return DC_ERROR_INVALID_PARAM;
    }
    return dc_component_v2_set_optional_string(&component->placeholder, placeholder);
}

dc_status_t dc_component_v2_set_select_range(dc_component_t* component,
                                              int min_values,
                                              int max_values) {
    if (!component) return DC_ERROR_NULL_POINTER;
    if (!dc_component_v2_is_select(component->type) || min_values < 0 ||
        max_values < 1 || min_values > max_values || max_values > 25) {
        return DC_ERROR_INVALID_PARAM;
    }
    component->min_values.is_set = 1;
    component->min_values.value = min_values;
    component->max_values.is_set = 1;
    component->max_values.value = max_values;
    return DC_OK;
}

dc_status_t dc_component_v2_set_accent_color(dc_component_t* component,
                                              uint32_t rgb) {
    if (!component) return DC_ERROR_NULL_POINTER;
    if (component->type != DC_COMPONENT_TYPE_CONTAINER || rgb > 0xFFFFFFu) {
        return DC_ERROR_INVALID_PARAM;
    }
    component->accent_color.is_set = 1;
    component->accent_color.value = (int32_t)rgb;
    return DC_OK;
}

dc_status_t dc_component_v2_set_spoiler(dc_component_t* component, int spoiler) {
    if (!component) return DC_ERROR_NULL_POINTER;
    if (component->type != DC_COMPONENT_TYPE_CONTAINER &&
        component->type != DC_COMPONENT_TYPE_THUMBNAIL &&
        component->type != DC_COMPONENT_TYPE_FILE) {
        return DC_ERROR_INVALID_PARAM;
    }
    component->spoiler.is_set = 1;
    component->spoiler.value = spoiler ? 1 : 0;
    return DC_OK;
}

static int dc_component_v2_container_accepts(dc_component_type_t type) {
    return type == DC_COMPONENT_TYPE_ACTION_ROW ||
           type == DC_COMPONENT_TYPE_TEXT_DISPLAY ||
           type == DC_COMPONENT_TYPE_SECTION ||
           type == DC_COMPONENT_TYPE_MEDIA_GALLERY ||
           type == DC_COMPONENT_TYPE_SEPARATOR ||
           type == DC_COMPONENT_TYPE_FILE;
}

dc_status_t dc_component_v2_add_child_move(dc_component_t* parent,
                                            dc_component_t* child) {
    size_t child_count = 0;
    dc_status_t st = DC_OK;
    if (!parent || !child) return DC_ERROR_NULL_POINTER;
    if (parent == child || child->type == 0) return DC_ERROR_INVALID_PARAM;
    child_count = dc_vec_length(&parent->components);

    if (parent->type == DC_COMPONENT_TYPE_ACTION_ROW) {
        if (child->type == DC_COMPONENT_TYPE_BUTTON) {
            if (child_count >= DC_COMPONENT_ACTION_ROW_MAX_BUTTONS) {
                return DC_ERROR_INVALID_PARAM;
            }
            for (size_t i = 0; i < child_count; i++) {
                const dc_component_t* existing = dc_vec_at(&parent->components, i);
                if (!existing || existing->type != DC_COMPONENT_TYPE_BUTTON) {
                    return DC_ERROR_INVALID_PARAM;
                }
            }
        } else if (dc_component_v2_is_select(child->type)) {
            if (child_count != 0u) return DC_ERROR_INVALID_PARAM;
        } else {
            return DC_ERROR_INVALID_PARAM;
        }
    } else if (parent->type == DC_COMPONENT_TYPE_SECTION) {
        if (child->type != DC_COMPONENT_TYPE_TEXT_DISPLAY ||
            child_count >= DC_COMPONENT_SECTION_MAX_CHILDREN) {
            return DC_ERROR_INVALID_PARAM;
        }
    } else if (parent->type == DC_COMPONENT_TYPE_CONTAINER) {
        if (!dc_component_v2_container_accepts(child->type)) {
            return DC_ERROR_INVALID_PARAM;
        }
    } else {
        return DC_ERROR_INVALID_PARAM;
    }

    st = dc_component_v2_validate(child);
    if (st != DC_OK) return st;
    st = dc_vec_push(&parent->components, child);
    if (st == DC_OK) dc_component_v2_move_reset(child);
    return st;
}

dc_status_t dc_component_v2_set_accessory_move(dc_component_t* section,
                                                dc_component_t* accessory) {
    dc_status_t st = DC_OK;
    if (!section || !accessory) return DC_ERROR_NULL_POINTER;
    if (section == accessory || section->type != DC_COMPONENT_TYPE_SECTION ||
        section->accessory ||
        (accessory->type != DC_COMPONENT_TYPE_BUTTON &&
         accessory->type != DC_COMPONENT_TYPE_THUMBNAIL)) {
        return DC_ERROR_INVALID_PARAM;
    }
    st = dc_component_v2_validate(accessory);
    if (st != DC_OK) return st;
    section->accessory = (dc_component_t*)dc_alloc(sizeof(*section->accessory));
    if (!section->accessory) return DC_ERROR_OUT_OF_MEMORY;
    *section->accessory = *accessory;
    dc_component_v2_move_reset(accessory);
    return DC_OK;
}

dc_status_t dc_component_v2_select_add_option(dc_component_t* select,
                                               const char* label,
                                               const char* value,
                                               const char* description,
                                               int is_default) {
    dc_select_option_t option;
    dc_status_t st = DC_OK;
    if (!select || !label || !value) return DC_ERROR_NULL_POINTER;
    if (select->type != DC_COMPONENT_TYPE_STRING_SELECT ||
        dc_vec_length(&select->options) >= DC_COMPONENT_SELECT_MAX_OPTIONS ||
        !dc_component_v2_is_nonempty_bounded(label, DC_COMPONENT_SELECT_TEXT_MAX_LEN) ||
        !dc_component_v2_is_nonempty_bounded(value, DC_COMPONENT_SELECT_TEXT_MAX_LEN) ||
        (description && strlen(description) > DC_COMPONENT_SELECT_TEXT_MAX_LEN)) {
        return DC_ERROR_INVALID_PARAM;
    }

    st = dc_select_option_init(&option);
    if (st != DC_OK) return st;
    st = dc_string_set_cstr(&option.label, label);
    if (st == DC_OK) st = dc_string_set_cstr(&option.value, value);
    if (st == DC_OK && description) {
        st = dc_component_v2_set_optional_string(&option.description, description);
    }
    if (st == DC_OK) {
        option.default_val.is_set = 1;
        option.default_val.value = is_default ? 1 : 0;
        st = dc_vec_push(&select->options, &option);
    }
    if (st != DC_OK) dc_select_option_free(&option);
    return st;
}

dc_status_t dc_component_v2_gallery_add_item(dc_component_t* gallery,
                                              const char* media_url,
                                              const char* description,
                                              int spoiler) {
    dc_media_gallery_item_t item;
    dc_status_t st = DC_OK;
    if (!gallery || !media_url) return DC_ERROR_NULL_POINTER;
    if (gallery->type != DC_COMPONENT_TYPE_MEDIA_GALLERY || media_url[0] == '\0' ||
        dc_vec_length(&gallery->items) >= DC_COMPONENT_MEDIA_GALLERY_MAX_ITEMS ||
        (description && strlen(description) > DC_COMPONENT_MEDIA_DESCRIPTION_MAX_LEN)) {
        return DC_ERROR_INVALID_PARAM;
    }

    st = dc_media_gallery_item_init(&item);
    if (st != DC_OK) return st;
    st = dc_string_set_cstr(&item.media.url, media_url);
    if (st == DC_OK && description) {
        st = dc_component_v2_set_optional_string(&item.description, description);
    }
    if (st == DC_OK) {
        item.spoiler.is_set = 1;
        item.spoiler.value = spoiler ? 1 : 0;
        st = dc_vec_push(&gallery->items, &item);
    }
    if (st != DC_OK) dc_media_gallery_item_free(&item);
    return st;
}

dc_status_t dc_component_v2_channel_select_add_channel_type(dc_component_t* select,
                                                             int channel_type) {
    if (!select) return DC_ERROR_NULL_POINTER;
    if (select->type != DC_COMPONENT_TYPE_CHANNEL_SELECT ||
        !dc_component_v2_is_channel_type(channel_type)) {
        return DC_ERROR_INVALID_PARAM;
    }
    return dc_vec_push(&select->channel_types, &channel_type);
}

static dc_status_t dc_component_v2_validate_button(const dc_component_t* component) {
    int style = 0;
    int has_visual = 0;
    if (!component->style.is_set) return DC_ERROR_INVALID_PARAM;
    style = component->style.value;
    if (component->label.is_set &&
        !dc_component_v2_optional_string_valid(&component->label, (size_t)1,
                                                DC_COMPONENT_BUTTON_LABEL_MAX_LEN)) {
        return DC_ERROR_INVALID_PARAM;
    }
    has_visual = component->label.is_set || component->emoji != NULL;
    if (!has_visual) return DC_ERROR_INVALID_PARAM;

    if (style >= DC_BUTTON_STYLE_PRIMARY && style <= DC_BUTTON_STYLE_DANGER) {
        if (!dc_component_v2_optional_string_valid(&component->custom_id, (size_t)1,
                                                    DC_COMPONENT_CUSTOM_ID_MAX_LEN) ||
            component->url.is_set || component->sku_id.is_set) {
            return DC_ERROR_INVALID_PARAM;
        }
        return DC_OK;
    }
    if (style == DC_BUTTON_STYLE_LINK) {
        if (!dc_component_v2_optional_string_valid(&component->url, (size_t)1,
                                                    DC_COMPONENT_BUTTON_URL_MAX_LEN) ||
            component->custom_id.is_set || component->sku_id.is_set) {
            return DC_ERROR_INVALID_PARAM;
        }
        return DC_OK;
    }

    /* Premium buttons are intentionally outside this bot-focused layer. */
    return DC_ERROR_INVALID_PARAM;
}

static dc_status_t dc_component_v2_validate_select(const dc_component_t* component) {
    size_t option_count = dc_vec_length(&component->options);
    size_t default_count = dc_vec_length(&component->default_values);
    int min_values = component->min_values.is_set ? component->min_values.value : 1;
    int max_values = component->max_values.is_set ? component->max_values.value : 1;
    if (!dc_component_v2_optional_string_valid(&component->custom_id, (size_t)1,
                                                DC_COMPONENT_CUSTOM_ID_MAX_LEN) ||
        min_values < 0 || max_values < 1 || min_values > max_values || max_values > 25) {
        return DC_ERROR_INVALID_PARAM;
    }
    if (component->placeholder.is_set &&
        !dc_component_v2_optional_string_valid(&component->placeholder, (size_t)1,
                                                DC_COMPONENT_SELECT_PLACEHOLDER_MAX_LEN)) {
        return DC_ERROR_INVALID_PARAM;
    }

    if (component->type == DC_COMPONENT_TYPE_STRING_SELECT) {
        if (option_count == 0u || option_count > DC_COMPONENT_SELECT_MAX_OPTIONS ||
            max_values > (int)option_count ||
            !dc_vec_is_empty(&component->default_values) ||
            !dc_vec_is_empty(&component->channel_types)) {
            return DC_ERROR_INVALID_PARAM;
        }
        for (size_t i = 0; i < option_count; i++) {
            const dc_select_option_t* option = dc_vec_at(&component->options, i);
            if (!option || dc_string_length(&option->label) == 0u ||
                dc_string_length(&option->label) > DC_COMPONENT_SELECT_TEXT_MAX_LEN ||
                dc_string_length(&option->value) == 0u ||
                dc_string_length(&option->value) > DC_COMPONENT_SELECT_TEXT_MAX_LEN ||
                (option->description.is_set &&
                 dc_string_length(&option->description.value) > DC_COMPONENT_SELECT_TEXT_MAX_LEN)) {
                return DC_ERROR_INVALID_PARAM;
            }
        }
    } else {
        if (option_count != 0u || default_count > (size_t)max_values ||
            (default_count != 0u && default_count < (size_t)min_values)) {
            return DC_ERROR_INVALID_PARAM;
        }
        for (size_t i = 0; i < default_count; i++) {
            const dc_select_default_value_t* default_value =
                dc_vec_at(&component->default_values, i);
            if (!default_value || !dc_snowflake_is_valid(default_value->id)) {
                return DC_ERROR_INVALID_PARAM;
            }
            if ((component->type == DC_COMPONENT_TYPE_USER_SELECT &&
                 default_value->type != DC_SELECT_DEFAULT_VALUE_TYPE_USER) ||
                (component->type == DC_COMPONENT_TYPE_ROLE_SELECT &&
                 default_value->type != DC_SELECT_DEFAULT_VALUE_TYPE_ROLE) ||
                (component->type == DC_COMPONENT_TYPE_CHANNEL_SELECT &&
                 default_value->type != DC_SELECT_DEFAULT_VALUE_TYPE_CHANNEL) ||
                (component->type == DC_COMPONENT_TYPE_MENTIONABLE_SELECT &&
                 default_value->type != DC_SELECT_DEFAULT_VALUE_TYPE_USER &&
                 default_value->type != DC_SELECT_DEFAULT_VALUE_TYPE_ROLE)) {
                return DC_ERROR_INVALID_PARAM;
            }
        }
    }
    if (component->type != DC_COMPONENT_TYPE_CHANNEL_SELECT &&
        !dc_vec_is_empty(&component->channel_types)) {
        return DC_ERROR_INVALID_PARAM;
    }
    for (size_t i = 0; i < dc_vec_length(&component->channel_types); i++) {
        const int* channel_type = dc_vec_at(&component->channel_types, i);
        if (!channel_type || !dc_component_v2_is_channel_type(*channel_type)) {
            return DC_ERROR_INVALID_PARAM;
        }
    }
    return DC_OK;
}

static dc_status_t dc_component_v2_validate_children(const dc_component_t* component) {
    size_t count = dc_vec_length(&component->components);
    for (size_t i = 0; i < count; i++) {
        const dc_component_t* child = dc_vec_at(&component->components, i);
        dc_status_t st = DC_OK;
        if (!child) return DC_ERROR_INVALID_PARAM;
        if (component->type == DC_COMPONENT_TYPE_ACTION_ROW) {
            if (child->type == DC_COMPONENT_TYPE_BUTTON) {
                if (count > DC_COMPONENT_ACTION_ROW_MAX_BUTTONS) return DC_ERROR_INVALID_PARAM;
                for (size_t j = 0; j < count; j++) {
                    const dc_component_t* sibling = dc_vec_at(&component->components, j);
                    if (!sibling || sibling->type != DC_COMPONENT_TYPE_BUTTON) {
                        return DC_ERROR_INVALID_PARAM;
                    }
                }
            } else if (!dc_component_v2_is_select(child->type) || count != 1u) {
                return DC_ERROR_INVALID_PARAM;
            }
        } else if (component->type == DC_COMPONENT_TYPE_SECTION) {
            if (count > DC_COMPONENT_SECTION_MAX_CHILDREN ||
                child->type != DC_COMPONENT_TYPE_TEXT_DISPLAY) {
                return DC_ERROR_INVALID_PARAM;
            }
        } else if (component->type == DC_COMPONENT_TYPE_CONTAINER) {
            if (!dc_component_v2_container_accepts(child->type)) {
                return DC_ERROR_INVALID_PARAM;
            }
        }
        st = dc_component_v2_validate(child);
        if (st != DC_OK) return st;
    }
    return DC_OK;
}

dc_status_t dc_component_v2_validate(const dc_component_t* component) {
    size_t child_count = 0;
    if (!component) return DC_ERROR_NULL_POINTER;
    if (component->uses_component_type || component->component ||
        component->has_values || component->has_snowflake_values ||
        !dc_vec_is_empty(&component->values) ||
        !dc_vec_is_empty(&component->snowflake_values) ||
        component->value.is_set || component->value_bool.is_set) {
        return DC_ERROR_INVALID_PARAM;
    }
    child_count = dc_vec_length(&component->components);
    if (component->type != DC_COMPONENT_TYPE_ACTION_ROW &&
        component->type != DC_COMPONENT_TYPE_SECTION &&
        component->type != DC_COMPONENT_TYPE_CONTAINER && child_count != 0u) {
        return DC_ERROR_INVALID_PARAM;
    }
    if (component->type != DC_COMPONENT_TYPE_SECTION && component->accessory) {
        return DC_ERROR_INVALID_PARAM;
    }
    if (component->type != DC_COMPONENT_TYPE_THUMBNAIL && component->media) {
        return DC_ERROR_INVALID_PARAM;
    }
    if (component->type != DC_COMPONENT_TYPE_FILE && component->file) {
        return DC_ERROR_INVALID_PARAM;
    }
    if (component->type != DC_COMPONENT_TYPE_MEDIA_GALLERY &&
        !dc_vec_is_empty(&component->items)) {
        return DC_ERROR_INVALID_PARAM;
    }

    switch (component->type) {
        case DC_COMPONENT_TYPE_ACTION_ROW:
            if (child_count == 0u) return DC_ERROR_INVALID_PARAM;
            break;
        case DC_COMPONENT_TYPE_BUTTON:
            return dc_component_v2_validate_button(component);
        case DC_COMPONENT_TYPE_STRING_SELECT:
        case DC_COMPONENT_TYPE_USER_SELECT:
        case DC_COMPONENT_TYPE_ROLE_SELECT:
        case DC_COMPONENT_TYPE_MENTIONABLE_SELECT:
        case DC_COMPONENT_TYPE_CHANNEL_SELECT:
            return dc_component_v2_validate_select(component);
        case DC_COMPONENT_TYPE_SECTION:
            if (child_count == 0u || child_count > DC_COMPONENT_SECTION_MAX_CHILDREN ||
                !component->accessory ||
                (component->accessory->type != DC_COMPONENT_TYPE_BUTTON &&
                 component->accessory->type != DC_COMPONENT_TYPE_THUMBNAIL)) {
                return DC_ERROR_INVALID_PARAM;
            }
            if (dc_component_v2_validate(component->accessory) != DC_OK) {
                return DC_ERROR_INVALID_PARAM;
            }
            break;
        case DC_COMPONENT_TYPE_TEXT_DISPLAY:
            if (!dc_component_v2_optional_string_valid(&component->content,
                                                        (size_t)1, SIZE_MAX)) {
                return DC_ERROR_INVALID_PARAM;
            }
            break;
        case DC_COMPONENT_TYPE_THUMBNAIL:
            if (!component->media || dc_string_is_empty(&component->media->url)) {
                return DC_ERROR_INVALID_PARAM;
            }
            if (component->description.is_set &&
                dc_string_length(&component->description.value) >
                    DC_COMPONENT_MEDIA_DESCRIPTION_MAX_LEN) {
                return DC_ERROR_INVALID_PARAM;
            }
            break;
        case DC_COMPONENT_TYPE_MEDIA_GALLERY: {
            size_t item_count = dc_vec_length(&component->items);
            if (item_count == 0u || item_count > DC_COMPONENT_MEDIA_GALLERY_MAX_ITEMS) {
                return DC_ERROR_INVALID_PARAM;
            }
            for (size_t i = 0; i < item_count; i++) {
                const dc_media_gallery_item_t* item = dc_vec_at(&component->items, i);
                if (!item || dc_string_is_empty(&item->media.url) ||
                    (item->description.is_set &&
                     dc_string_length(&item->description.value) >
                         DC_COMPONENT_MEDIA_DESCRIPTION_MAX_LEN)) {
                    return DC_ERROR_INVALID_PARAM;
                }
            }
            break;
        }
        case DC_COMPONENT_TYPE_FILE:
            if (!component->file ||
                strncmp(dc_string_cstr(&component->file->url), "attachment://",
                        DC_COMPONENT_ATTACHMENT_PREFIX_LEN) != 0 ||
                dc_string_length(&component->file->url) <= DC_COMPONENT_ATTACHMENT_PREFIX_LEN) {
                return DC_ERROR_INVALID_PARAM;
            }
            break;
        case DC_COMPONENT_TYPE_SEPARATOR:
            if (component->spacing.is_set && component->spacing.value != 1 &&
                component->spacing.value != 2) {
                return DC_ERROR_INVALID_PARAM;
            }
            break;
        case DC_COMPONENT_TYPE_CONTAINER:
            if (child_count == 0u ||
                (component->accent_color.is_set &&
                 (component->accent_color.value < 0 ||
                  component->accent_color.value > 0xFFFFFF))) {
                return DC_ERROR_INVALID_PARAM;
            }
            break;
        default:
            return DC_ERROR_INVALID_PARAM;
    }

    return dc_component_v2_validate_children(component);
}
