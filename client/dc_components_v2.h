#ifndef DC_COMPONENTS_V2_H
#define DC_COMPONENTS_V2_H

/**
 * @file dc_components_v2.h
 * @brief Validated high-level authoring helpers for Discord message components
 *
 * These helpers build the existing dc_component_t wire model. Callers that
 * need fields not covered here may still populate dc_component_t directly or
 * use the raw JSON client APIs.
 */

#include <stdint.h>
#include "core/dc_status.h"
#include "model/dc_component.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DC_COMPONENTS_V2_MAX_TOTAL 40u
#define DC_COMPONENT_ACTION_ROW_MAX_BUTTONS 5u
#define DC_COMPONENT_SECTION_MAX_CHILDREN 3u
#define DC_COMPONENT_MEDIA_GALLERY_MAX_ITEMS 10u
#define DC_COMPONENT_SELECT_MAX_OPTIONS 25u

/** Initialize an empty Action Row. */
dc_status_t dc_component_v2_action_row_init(dc_component_t* component);

/** Initialize an interactive button (styles PRIMARY through DANGER). */
dc_status_t dc_component_v2_button_init(dc_component_t* component,
                                         dc_button_style_t style,
                                         const char* label,
                                         const char* custom_id);

/** Initialize a link button. Link buttons do not emit interactions. */
dc_status_t dc_component_v2_link_button_init(dc_component_t* component,
                                              const char* label,
                                              const char* url);

/** Initialize a String Select with no options. */
dc_status_t dc_component_v2_string_select_init(dc_component_t* component,
                                                const char* custom_id);

/** Initialize a User, Role, Mentionable, or Channel Select. */
dc_status_t dc_component_v2_auto_select_init(dc_component_t* component,
                                              dc_component_type_t type,
                                              const char* custom_id);

/** Initialize a markdown Text Display. */
dc_status_t dc_component_v2_text_display_init(dc_component_t* component,
                                               const char* content);

/** Initialize an empty Section. Add one to three Text Display children. */
dc_status_t dc_component_v2_section_init(dc_component_t* component);

/** Initialize a Thumbnail suitable for a Section accessory. */
dc_status_t dc_component_v2_thumbnail_init(dc_component_t* component,
                                            const char* media_url);

/** Initialize an empty Media Gallery. */
dc_status_t dc_component_v2_media_gallery_init(dc_component_t* component);

/** Initialize a File component referencing attachment://filename. */
dc_status_t dc_component_v2_file_init(dc_component_t* component,
                                       const char* attachment_url);

/** Initialize a Separator. Spacing must be 1 (small) or 2 (large). */
dc_status_t dc_component_v2_separator_init(dc_component_t* component,
                                            int divider,
                                            int spacing);

/** Initialize an empty Container. */
dc_status_t dc_component_v2_container_init(dc_component_t* component);

/** Set an optional component id. Discord replaces id 0 with a generated id. */
dc_status_t dc_component_v2_set_id(dc_component_t* component, int32_t id);

/** Set the disabled state of a message-interactive component. */
dc_status_t dc_component_v2_set_disabled(dc_component_t* component, int disabled);

/** Set optional placeholder text on a select component. */
dc_status_t dc_component_v2_set_placeholder(dc_component_t* component,
                                             const char* placeholder);

/** Set the selection range on a select component. */
dc_status_t dc_component_v2_set_select_range(dc_component_t* component,
                                              int min_values,
                                              int max_values);

/** Set an optional RGB accent color on a Container. */
dc_status_t dc_component_v2_set_accent_color(dc_component_t* component,
                                              uint32_t rgb);

/** Set spoiler state on a Container, Thumbnail, or File. */
dc_status_t dc_component_v2_set_spoiler(dc_component_t* component, int spoiler);

/**
 * Add a child and transfer its ownership to parent.
 *
 * On success, child is reset to a safe moved-from state. The caller may free
 * it or initialize it again before reuse.
 */
dc_status_t dc_component_v2_add_child_move(dc_component_t* parent,
                                            dc_component_t* child);

/** Set a Button or Thumbnail Section accessory and transfer ownership. */
dc_status_t dc_component_v2_set_accessory_move(dc_component_t* section,
                                                dc_component_t* accessory);

/** Add a String Select option. Description may be NULL. */
dc_status_t dc_component_v2_select_add_option(dc_component_t* select,
                                               const char* label,
                                               const char* value,
                                               const char* description,
                                               int is_default);

/** Add a media item to a Media Gallery. Description may be NULL. */
dc_status_t dc_component_v2_gallery_add_item(dc_component_t* gallery,
                                              const char* media_url,
                                              const char* description,
                                              int spoiler);

/** Add a channel type filter to a Channel Select. */
dc_status_t dc_component_v2_channel_select_add_channel_type(dc_component_t* select,
                                                             int channel_type);

/** Validate one component and all of its descendants for message use. */
dc_status_t dc_component_v2_validate(const dc_component_t* component);

#ifdef __cplusplus
}
#endif

#endif /* DC_COMPONENTS_V2_H */
