/**
 * @file dc_format.c
 * @brief High-performance zero-extra-allocation message formatting helpers.
 */

#include "dc_format.h"
#include <string.h>

static const unsigned char DC_ESCAPE_LUT[256] = {
    ['\\'] = 1u, ['*'] = 1u, ['_'] = 1u, ['~'] = 1u, ['`'] = 1u,
    ['|']  = 1u, ['<'] = 1u, ['>'] = 1u, ['@'] = 1u, ['#'] = 1u
};

static size_t dc_format_u64_to_buf(uint64_t value, char* dst) {
    char buf[24];
    (void)dc_snowflake_to_cstr((dc_snowflake_t)value, buf, sizeof(buf));
    size_t len = strlen(buf);
    memcpy(dst, buf, len);
    return len;
}

static dc_status_t dc_format_build_with_id(const char* prefix, size_t prefix_len,
                                           const char* suffix, size_t suffix_len,
                                           dc_snowflake_t id, dc_string_t* out) {
    if (!prefix || !suffix || !out) return DC_ERROR_NULL_POINTER;
    if (!dc_snowflake_is_valid(id)) return DC_ERROR_INVALID_PARAM;

    char stack_buf[48];
    memcpy(stack_buf, prefix, prefix_len);
    size_t id_len = dc_format_u64_to_buf((uint64_t)id, stack_buf + prefix_len);
    memcpy(stack_buf + prefix_len + id_len, suffix, suffix_len);
    size_t total = prefix_len + id_len + suffix_len;

    return dc_string_set_buffer(out, stack_buf, total);
}

int dc_format_timestamp_style_is_valid(int style) {
    if (style == '\0') return 1;
    switch (style) {
        case 't':
        case 'T':
        case 'd':
        case 'D':
        case 'f':
        case 'F':
        case 'R':
            return 1;
        default:
            return 0;
    }
}

dc_status_t dc_format_mention_user(dc_snowflake_t user_id, dc_string_t* out) {
    return dc_format_build_with_id("<@", 2u, ">", 1u, user_id, out);
}

dc_status_t dc_format_mention_user_nick(dc_snowflake_t user_id, dc_string_t* out) {
    return dc_format_build_with_id("<@!", 3u, ">", 1u, user_id, out);
}

dc_status_t dc_format_mention_channel(dc_snowflake_t channel_id, dc_string_t* out) {
    return dc_format_build_with_id("<#", 2u, ">", 1u, channel_id, out);
}

dc_status_t dc_format_mention_role(dc_snowflake_t role_id, dc_string_t* out) {
    return dc_format_build_with_id("<@&", 3u, ">", 1u, role_id, out);
}

dc_status_t dc_format_slash_command_mention(const char* name, dc_snowflake_t command_id,
                                            dc_string_t* out) {
    if (!name || !out) return DC_ERROR_NULL_POINTER;
    if (name[0] == '\0') return DC_ERROR_INVALID_PARAM;
    if (!dc_snowflake_is_valid(command_id)) return DC_ERROR_INVALID_PARAM;

    size_t name_len = 0;
    for (const char* p = name; *p; p++) {
        if (*p == '<' || *p == '>' || *p == ':') return DC_ERROR_INVALID_PARAM;
        name_len++;
    }

    char id_buf[24];
    size_t id_len = dc_format_u64_to_buf((uint64_t)command_id, id_buf);
    size_t total = 2u + name_len + 1u + id_len + 1u;

    if (total <= 128u) {
        char stack_buf[128];
        size_t pos = 0;
        stack_buf[pos++] = '<';
        stack_buf[pos++] = '/';
        memcpy(stack_buf + pos, name, name_len);
        pos += name_len;
        stack_buf[pos++] = ':';
        memcpy(stack_buf + pos, id_buf, id_len);
        pos += id_len;
        stack_buf[pos++] = '>';
        return dc_string_set_buffer(out, stack_buf, pos);
    }

    dc_string_t tmp;
    dc_status_t st = dc_string_init_with_capacity(&tmp, total + 1u);
    if (st != DC_OK) return st;
    memcpy(tmp.data, "</", 2u);
    memcpy(tmp.data + 2u, name, name_len);
    tmp.data[2u + name_len] = ':';
    memcpy(tmp.data + 3u + name_len, id_buf, id_len);
    tmp.data[3u + name_len + id_len] = '>';
    tmp.data[total] = '\0';
    tmp.length = total;

    dc_string_free(out);
    *out = tmp;
    return DC_OK;
}

static int dc_format_name_is_valid(const char* name, size_t* out_len) {
    if (!name || name[0] == '\0') return 0;
    const unsigned char* p = (const unsigned char*)name;
    size_t len = 0;
    while (*p) {
        unsigned char c = *p++;
        if (c <= 0x20u || c == '<' || c == '>' || c == ':') return 0;
        len++;
    }
    *out_len = len;
    return 1;
}

dc_status_t dc_format_mention_emoji(const char* name, dc_snowflake_t emoji_id, int animated,
                                    dc_string_t* out) {
    if (!name || !out) return DC_ERROR_NULL_POINTER;
    size_t name_len = 0;
    if (!dc_format_name_is_valid(name, &name_len)) return DC_ERROR_INVALID_PARAM;
    if (!dc_snowflake_is_valid(emoji_id)) return DC_ERROR_INVALID_PARAM;

    const char* prefix = animated ? "<a:" : "<:";
    size_t prefix_len = animated ? 3u : 2u;
    char id_buf[24];
    size_t id_len = dc_format_u64_to_buf((uint64_t)emoji_id, id_buf);
    size_t total = prefix_len + name_len + 1u + id_len + 1u;

    if (total <= 128u) {
        char stack_buf[128];
        size_t pos = 0;
        memcpy(stack_buf + pos, prefix, prefix_len);
        pos += prefix_len;
        memcpy(stack_buf + pos, name, name_len);
        pos += name_len;
        stack_buf[pos++] = ':';
        memcpy(stack_buf + pos, id_buf, id_len);
        pos += id_len;
        stack_buf[pos++] = '>';
        return dc_string_set_buffer(out, stack_buf, pos);
    }

    dc_string_t tmp;
    dc_status_t st = dc_string_init_with_capacity(&tmp, total + 1u);
    if (st != DC_OK) return st;
    size_t pos = 0;
    memcpy(tmp.data + pos, prefix, prefix_len);
    pos += prefix_len;
    memcpy(tmp.data + pos, name, name_len);
    pos += name_len;
    tmp.data[pos++] = ':';
    memcpy(tmp.data + pos, id_buf, id_len);
    pos += id_len;
    tmp.data[pos++] = '>';
    tmp.data[pos] = '\0';
    tmp.length = pos;

    dc_string_free(out);
    *out = tmp;
    return DC_OK;
}

dc_status_t dc_format_timestamp(int64_t unix_seconds, int style, dc_string_t* out) {
    if (!out) return DC_ERROR_NULL_POINTER;
    if (unix_seconds < 0) return DC_ERROR_INVALID_PARAM;
    if (!dc_format_timestamp_style_is_valid(style)) return DC_ERROR_INVALID_PARAM;

    char stack_buf[40];
    size_t pos = 0;
    stack_buf[pos++] = '<';
    stack_buf[pos++] = 't';
    stack_buf[pos++] = ':';
    pos += dc_format_u64_to_buf((uint64_t)unix_seconds, stack_buf + pos);
    if (style != '\0') {
        stack_buf[pos++] = ':';
        stack_buf[pos++] = (char)style;
    }
    stack_buf[pos++] = '>';

    return dc_string_set_buffer(out, stack_buf, pos);
}

dc_status_t dc_format_timestamp_ms(int64_t unix_ms, int style, dc_string_t* out) {
    if (!out) return DC_ERROR_NULL_POINTER;
    if (unix_ms < 0) return DC_ERROR_INVALID_PARAM;
    return dc_format_timestamp(unix_ms / 1000, style, out);
}

dc_status_t dc_format_escape_content(const char* input, dc_string_t* out) {
    if (!input || !out) return DC_ERROR_NULL_POINTER;

    /* Pass 1: compute exact escaped output length using O(1) LUT. */
    size_t in_len = 0;
    size_t extra = 0;
    for (const unsigned char* p = (const unsigned char*)input; *p; p++) {
        in_len++;
        extra += DC_ESCAPE_LUT[*p];
    }

    /* Fast path: nothing to escape */
    if (extra == 0) {
        return dc_string_set_buffer(out, input, in_len);
    }
    if (in_len > SIZE_MAX - extra - 1u) return DC_ERROR_INVALID_PARAM;
    size_t total = in_len + extra;

    /* Handle aliasing safely when input points into out->data */
    dc_string_t tmp;
    dc_status_t st = dc_string_init_with_capacity(&tmp, total + 1u);
    if (st != DC_OK) return st;

    char* dst = tmp.data;
    const unsigned char* src = (const unsigned char*)input;
    for (size_t i = 0; i < in_len; i++) {
        unsigned char c = src[i];
        if (DC_ESCAPE_LUT[c]) {
            *dst++ = '\\';
        }
        *dst++ = (char)c;
    }
    *dst = '\0';
    tmp.length = total;

    dc_string_free(out);
    *out = tmp;
    return DC_OK;
}
