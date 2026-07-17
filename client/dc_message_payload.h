#ifndef DC_MESSAGE_PAYLOAD_H
#define DC_MESSAGE_PAYLOAD_H

/**
 * @file dc_message_payload.h
 * @brief Typed high-level payloads for message creation and interaction replies
 */

#include <stdint.h>

#include "core/dc_allowed_mentions.h"
#include "core/dc_status.h"
#include "core/dc_string.h"
#include "core/dc_vec.h"
#include "model/dc_component.h"
#include "model/dc_message.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Metadata linking a multipart file index to a message attachment. */
typedef struct {
    uint32_t id;
    dc_string_t filename;
    dc_optional_string_t description;
} dc_message_upload_t;

/**
 * @brief Typed message payload owned by the caller.
 *
 * The components vector stores dc_component_t values. Use the move helper to
 * transfer ownership into the payload. Allowed mentions default to an empty
 * parse list, so high-level payloads do not ping users, roles, or everyone
 * unless the caller explicitly opts in.
 */
typedef struct {
    dc_optional_string_t content;
    uint64_t flags;
    int flags_set;
    dc_allowed_mentions_t allowed_mentions;
    int has_allowed_mentions;
    dc_vec_t components;
    dc_vec_t uploads; /* dc_message_upload_t */
} dc_message_payload_t;

/** Initialize a standard message payload with mention-safe defaults. */
dc_status_t dc_message_payload_init(dc_message_payload_t* payload);

/** Initialize a Components V2 payload and set IS_COMPONENTS_V2. */
dc_status_t dc_message_payload_init_components_v2(dc_message_payload_t* payload);

/** Free all payload-owned fields and components. */
void dc_message_payload_free(dc_message_payload_t* payload);

/** Set standard message content. Components V2 payloads reject content. */
dc_status_t dc_message_payload_set_content(dc_message_payload_t* payload,
                                           const char* content);

/** Replace the message flags. */
dc_status_t dc_message_payload_set_flags(dc_message_payload_t* payload,
                                         uint64_t flags);

/** Add message flags without clearing existing flags. */
dc_status_t dc_message_payload_add_flags(dc_message_payload_t* payload,
                                         uint64_t flags);

/** Enable Components V2. Existing standard content makes this fail. */
dc_status_t dc_message_payload_enable_components_v2(dc_message_payload_t* payload);

/**
 * Return mutable allowed-mention controls and mark them for serialization.
 * The returned pointer remains valid until the payload is freed.
 */
dc_allowed_mentions_t* dc_message_payload_allowed_mentions(dc_message_payload_t* payload);

/**
 * Add a top-level component and transfer ownership to the payload.
 *
 * On success, component is reset to a safe moved-from state.
 */
dc_status_t dc_message_payload_add_component_move(dc_message_payload_t* payload,
                                                   dc_component_t* component);

/**
 * Add metadata for a multipart file referenced by attachment://filename.
 * The id must match the files[id] multipart field index.
 */
dc_status_t dc_message_payload_add_upload(dc_message_payload_t* payload,
                                          uint32_t id,
                                          const char* filename,
                                          const char* description);

/** Validate payload mode, component layout, limits, and identifier uniqueness. */
dc_status_t dc_message_payload_validate(const dc_message_payload_t* payload);

/** Serialize a validated payload to JSON, overwriting out_json. */
dc_status_t dc_message_payload_to_json(const dc_message_payload_t* payload,
                                       dc_string_t* out_json);

#ifdef __cplusplus
}
#endif

#endif /* DC_MESSAGE_PAYLOAD_H */
