/**
 * @file dc_message_payload.c
 * @brief Typed high-level payloads for message creation and interaction replies
 */

#include "client/dc_message_payload.h"

#include <limits.h>
#include <string.h>

#include <yyjson.h>

#include "client/dc_components_v2.h"
#include "json/dc_json.h"
#include "json/dc_json_model.h"

#define DC_MESSAGE_CONTENT_MAX_LEN_LOCAL 2000u
#define DC_MESSAGE_V2_TEXT_TOTAL_MAX_LEN 4000u
#define DC_MESSAGE_UPLOAD_FILENAME_MAX_LEN 255u
#define DC_MESSAGE_UPLOAD_DESCRIPTION_MAX_LEN 1024u

static void dc_message_upload_free(dc_message_upload_t* upload) {
    if (!upload) return;
    dc_string_free(&upload->filename);
    dc_optional_string_free(&upload->description);
    memset(upload, 0, sizeof(*upload));
}

typedef struct {
    size_t count;
    size_t total_text_chars;
    int32_t ids[DC_COMPONENTS_V2_MAX_TOTAL];
    size_t id_count;
    const char* custom_ids[DC_COMPONENTS_V2_MAX_TOTAL];
    size_t custom_id_count;
} dc_message_payload_component_state_t;

static int dc_message_payload_is_v2(const dc_message_payload_t* payload) {
    return payload &&
           (payload->flags & (uint64_t)DC_MESSAGE_FLAG_IS_COMPONENTS_V2) != 0u;
}

static int dc_message_payload_is_v2_top_level(dc_component_type_t type) {
    return type == DC_COMPONENT_TYPE_ACTION_ROW ||
           type == DC_COMPONENT_TYPE_SECTION ||
           type == DC_COMPONENT_TYPE_TEXT_DISPLAY ||
           type == DC_COMPONENT_TYPE_MEDIA_GALLERY ||
           type == DC_COMPONENT_TYPE_FILE ||
           type == DC_COMPONENT_TYPE_SEPARATOR ||
           type == DC_COMPONENT_TYPE_CONTAINER;
}

static dc_status_t dc_message_payload_track_component(
    const dc_component_t* component,
    dc_message_payload_component_state_t* state) {
    dc_status_t st = DC_OK;
    if (!component || !state) return DC_ERROR_NULL_POINTER;
    if (state->count >= DC_COMPONENTS_V2_MAX_TOTAL) return DC_ERROR_INVALID_PARAM;
    state->count++;

    if (component->type == DC_COMPONENT_TYPE_TEXT_DISPLAY && component->content.is_set) {
        size_t text_len = dc_string_length(&component->content.value);
        if (text_len > DC_MESSAGE_V2_TEXT_TOTAL_MAX_LEN ||
            state->total_text_chars > DC_MESSAGE_V2_TEXT_TOTAL_MAX_LEN - text_len) {
            return DC_ERROR_INVALID_PARAM;
        }
        state->total_text_chars += text_len;
    }

    if (component->id.is_set && component->id.value != 0) {
        for (size_t i = 0; i < state->id_count; i++) {
            if (state->ids[i] == component->id.value) return DC_ERROR_INVALID_PARAM;
        }
        state->ids[state->id_count++] = component->id.value;
    }
    if (component->custom_id.is_set) {
        const char* custom_id = dc_string_cstr(&component->custom_id.value);
        for (size_t i = 0; i < state->custom_id_count; i++) {
            if (strcmp(state->custom_ids[i], custom_id) == 0) {
                return DC_ERROR_INVALID_PARAM;
            }
        }
        state->custom_ids[state->custom_id_count++] = custom_id;
    }

    for (size_t i = 0; i < dc_vec_length(&component->components); i++) {
        const dc_component_t* child = dc_vec_at(&component->components, i);
        st = dc_message_payload_track_component(child, state);
        if (st != DC_OK) return st;
    }
    if (component->accessory) {
        st = dc_message_payload_track_component(component->accessory, state);
        if (st != DC_OK) return st;
    }
    return DC_OK;
}

dc_status_t dc_message_payload_init(dc_message_payload_t* payload) {
    dc_status_t st = DC_OK;
    if (!payload) return DC_ERROR_NULL_POINTER;
    memset(payload, 0, sizeof(*payload));

    st = dc_optional_string_init(&payload->content);
    if (st != DC_OK) goto fail;
    st = dc_allowed_mentions_init(&payload->allowed_mentions);
    if (st != DC_OK) goto fail;
    st = dc_vec_init(&payload->components, sizeof(dc_component_t));
    if (st != DC_OK) goto fail;
    st = dc_vec_init(&payload->uploads, sizeof(dc_message_upload_t));
    if (st != DC_OK) goto fail;

    dc_allowed_mentions_set_parse(&payload->allowed_mentions, 0, 0, 0);
    payload->has_allowed_mentions = 1;
    return DC_OK;

fail:
    dc_message_payload_free(payload);
    return st;
}

dc_status_t dc_message_payload_init_components_v2(dc_message_payload_t* payload) {
    dc_status_t st = dc_message_payload_init(payload);
    if (st != DC_OK) return st;
    payload->flags = (uint64_t)DC_MESSAGE_FLAG_IS_COMPONENTS_V2;
    payload->flags_set = 1;
    return DC_OK;
}

void dc_message_payload_free(dc_message_payload_t* payload) {
    if (!payload) return;
    dc_optional_string_free(&payload->content);
    dc_allowed_mentions_free(&payload->allowed_mentions);
    for (size_t i = 0; i < dc_vec_length(&payload->components); i++) {
        dc_component_t* component = dc_vec_at(&payload->components, i);
        dc_component_free(component);
    }
    dc_vec_free(&payload->components);
    for (size_t i = 0; i < dc_vec_length(&payload->uploads); i++) {
        dc_message_upload_t* upload = dc_vec_at(&payload->uploads, i);
        dc_message_upload_free(upload);
    }
    dc_vec_free(&payload->uploads);
    memset(payload, 0, sizeof(*payload));
}

dc_status_t dc_message_payload_set_content(dc_message_payload_t* payload,
                                           const char* content) {
    dc_status_t st = DC_OK;
    if (!payload || !content) return DC_ERROR_NULL_POINTER;
    if (dc_message_payload_is_v2(payload) || content[0] == '\0' ||
        strlen(content) > DC_MESSAGE_CONTENT_MAX_LEN_LOCAL) {
        return DC_ERROR_INVALID_PARAM;
    }
    st = dc_string_set_cstr(&payload->content.value, content);
    if (st == DC_OK) payload->content.is_set = 1;
    return st;
}

dc_status_t dc_message_payload_set_flags(dc_message_payload_t* payload,
                                         uint64_t flags) {
    if (!payload) return DC_ERROR_NULL_POINTER;
    if ((flags & (uint64_t)DC_MESSAGE_FLAG_IS_COMPONENTS_V2) != 0u &&
        payload->content.is_set) {
        return DC_ERROR_INVALID_PARAM;
    }
    payload->flags = flags;
    payload->flags_set = 1;
    return DC_OK;
}

dc_status_t dc_message_payload_add_flags(dc_message_payload_t* payload,
                                         uint64_t flags) {
    if (!payload) return DC_ERROR_NULL_POINTER;
    return dc_message_payload_set_flags(payload, payload->flags | flags);
}

dc_status_t dc_message_payload_enable_components_v2(dc_message_payload_t* payload) {
    return dc_message_payload_add_flags(payload,
                                        (uint64_t)DC_MESSAGE_FLAG_IS_COMPONENTS_V2);
}

dc_allowed_mentions_t* dc_message_payload_allowed_mentions(dc_message_payload_t* payload) {
    if (!payload) return NULL;
    payload->has_allowed_mentions = 1;
    return &payload->allowed_mentions;
}

dc_status_t dc_message_payload_add_component_move(dc_message_payload_t* payload,
                                                   dc_component_t* component) {
    dc_status_t st = DC_OK;
    if (!payload || !component) return DC_ERROR_NULL_POINTER;
    if (component->type == 0) return DC_ERROR_INVALID_PARAM;
    st = dc_component_v2_validate(component);
    if (st != DC_OK) return st;
    st = dc_vec_push(&payload->components, component);
    if (st == DC_OK) memset(component, 0, sizeof(*component));
    return st;
}

dc_status_t dc_message_payload_add_upload(dc_message_payload_t* payload,
                                          uint32_t id,
                                          const char* filename,
                                          const char* description) {
    dc_message_upload_t upload;
    dc_status_t st = DC_OK;
    size_t filename_length = 0u;
    if (!payload || !filename) return DC_ERROR_NULL_POINTER;
    filename_length = strlen(filename);
    if (filename_length == 0u ||
        filename_length > DC_MESSAGE_UPLOAD_FILENAME_MAX_LEN ||
        (description &&
         strlen(description) > DC_MESSAGE_UPLOAD_DESCRIPTION_MAX_LEN)) {
        return DC_ERROR_INVALID_PARAM;
    }
    for (size_t i = 0; i < dc_vec_length(&payload->uploads); i++) {
        const dc_message_upload_t* existing = dc_vec_at(&payload->uploads, i);
        if (existing->id == id ||
            strcmp(dc_string_cstr(&existing->filename), filename) == 0) {
            return DC_ERROR_INVALID_PARAM;
        }
    }
    memset(&upload, 0, sizeof(upload));
    upload.id = id;
    st = dc_string_init(&upload.filename);
    if (st == DC_OK) st = dc_optional_string_init(&upload.description);
    if (st == DC_OK) st = dc_string_set_cstr(&upload.filename, filename);
    if (st == DC_OK && description) {
        st = dc_string_set_cstr(&upload.description.value, description);
        if (st == DC_OK) upload.description.is_set = 1;
    }
    if (st == DC_OK) st = dc_vec_push(&payload->uploads, &upload);
    if (st != DC_OK) dc_message_upload_free(&upload);
    return st;
}

dc_status_t dc_message_payload_validate(const dc_message_payload_t* payload) {
    size_t component_count = 0;
    int is_v2 = 0;
    dc_message_payload_component_state_t state;
    if (!payload) return DC_ERROR_NULL_POINTER;
    memset(&state, 0, sizeof(state));
    component_count = dc_vec_length(&payload->components);
    is_v2 = dc_message_payload_is_v2(payload);

    if (payload->content.is_set) {
        size_t content_len = dc_string_length(&payload->content.value);
        if (is_v2 || content_len == 0u || content_len > DC_MESSAGE_CONTENT_MAX_LEN_LOCAL) {
            return DC_ERROR_INVALID_PARAM;
        }
    }
    if (!payload->content.is_set && component_count == 0u) {
        return DC_ERROR_INVALID_PARAM;
    }
    if (is_v2) {
        if (component_count == 0u) return DC_ERROR_INVALID_PARAM;
    } else if (component_count > 5u) {
        return DC_ERROR_INVALID_PARAM;
    }

    for (size_t i = 0; i < component_count; i++) {
        const dc_component_t* component = dc_vec_at(&payload->components, i);
        dc_status_t st = DC_OK;
        if (!component) return DC_ERROR_INVALID_PARAM;
        if (is_v2) {
            if (!dc_message_payload_is_v2_top_level(component->type)) {
                return DC_ERROR_INVALID_PARAM;
            }
        } else if (component->type != DC_COMPONENT_TYPE_ACTION_ROW) {
            return DC_ERROR_INVALID_PARAM;
        }
        st = dc_component_v2_validate(component);
        if (st != DC_OK) return st;
        st = dc_message_payload_track_component(component, &state);
        if (st != DC_OK) return st;
    }
    return DC_OK;
}

dc_status_t dc_message_payload_to_json(const dc_message_payload_t* payload,
                                       dc_string_t* out_json) {
    dc_json_mut_doc_t doc;
    dc_status_t st = DC_OK;
    if (!payload || !out_json) return DC_ERROR_NULL_POINTER;
    st = dc_message_payload_validate(payload);
    if (st != DC_OK) return st;
    if (payload->flags > (uint64_t)INT64_MAX) return DC_ERROR_INVALID_PARAM;

    st = dc_json_mut_doc_create(&doc);
    if (st != DC_OK) return st;
    if (payload->content.is_set) {
        st = dc_json_mut_set_string(&doc, doc.root, "content",
                                    dc_string_cstr(&payload->content.value));
    }
    if (st == DC_OK && payload->flags_set) {
        st = dc_json_mut_set_int64(&doc, doc.root, "flags", (int64_t)payload->flags);
    }
    if (st == DC_OK && payload->has_allowed_mentions) {
        st = dc_json_mut_add_allowed_mentions(&doc, doc.root, "allowed_mentions",
                                              &payload->allowed_mentions);
    }
    if (st == DC_OK && !dc_vec_is_empty(&payload->uploads)) {
        yyjson_mut_val* attachments =
            yyjson_mut_obj_add_arr(doc.doc, doc.root, "attachments");
        if (!attachments) {
            st = DC_ERROR_OUT_OF_MEMORY;
        } else {
            for (size_t i = 0; i < dc_vec_length(&payload->uploads); i++) {
                const dc_message_upload_t* upload = dc_vec_at(&payload->uploads, i);
                yyjson_mut_val* object = yyjson_mut_arr_add_obj(doc.doc, attachments);
                if (!object ||
                    !yyjson_mut_obj_add_uint(doc.doc, object, "id",
                                             (uint64_t)upload->id) ||
                    !yyjson_mut_obj_add_strcpy(doc.doc, object, "filename",
                                               dc_string_cstr(&upload->filename))) {
                    st = DC_ERROR_OUT_OF_MEMORY;
                    break;
                }
                if (upload->description.is_set &&
                    !yyjson_mut_obj_add_strcpy(
                        doc.doc, object, "description",
                        dc_string_cstr(&upload->description.value))) {
                    st = DC_ERROR_OUT_OF_MEMORY;
                    break;
                }
            }
        }
    }
    if (st == DC_OK && !dc_vec_is_empty(&payload->components)) {
        yyjson_mut_val* components = yyjson_mut_obj_add_arr(doc.doc, doc.root, "components");
        if (!components) {
            st = DC_ERROR_OUT_OF_MEMORY;
        } else {
            for (size_t i = 0; i < dc_vec_length(&payload->components); i++) {
                const dc_component_t* component = dc_vec_at(&payload->components, i);
                yyjson_mut_val* object = yyjson_mut_arr_add_obj(doc.doc, components);
                if (!object) {
                    st = DC_ERROR_OUT_OF_MEMORY;
                    break;
                }
                st = dc_json_model_component_to_mut(&doc, object, component);
                if (st != DC_OK) break;
            }
        }
    }
    if (st == DC_OK) st = dc_json_mut_doc_serialize_compact(&doc, out_json);
    dc_json_mut_doc_free(&doc);
    return st;
}
