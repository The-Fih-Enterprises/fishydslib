/**
 * @file dc_status.c
 * @brief Status codes and error handling implementation
 */

#include "dc_status.h"

const char* dc_status_string(dc_status_t status) {
    switch (status) {
        case DC_OK:                     return "Success";
        case DC_ERROR_INVALID_PARAM:    return "Invalid parameter";
        case DC_ERROR_NULL_POINTER:     return "Null pointer";
        case DC_ERROR_OUT_OF_MEMORY:    return "Out of memory";
        case DC_ERROR_BUFFER_TOO_SMALL: return "Buffer too small";
        case DC_ERROR_INVALID_FORMAT:   return "Invalid format";
        case DC_ERROR_PARSE_ERROR:      return "Parse error";
        case DC_ERROR_NETWORK:          return "Network error";
        case DC_ERROR_HTTP:             return "HTTP error";
        case DC_ERROR_WEBSOCKET:        return "WebSocket error";
        case DC_ERROR_JSON:             return "JSON error";
        case DC_ERROR_RATE_LIMITED:     return "Rate limited";
        case DC_ERROR_UNAUTHORIZED:     return "Unauthorized";
        case DC_ERROR_FORBIDDEN:        return "Forbidden";
        case DC_ERROR_NOT_FOUND:        return "Not found";
        case DC_ERROR_TIMEOUT:          return "Timeout";
        case DC_ERROR_NOT_IMPLEMENTED:  return "Not implemented";
        case DC_ERROR_UNKNOWN:          return "Unknown error";
        case DC_ERROR_BAD_REQUEST:      return "Bad request";
        case DC_ERROR_NOT_MODIFIED:     return "Not modified";
        case DC_ERROR_METHOD_NOT_ALLOWED:return "Method not allowed";
        case DC_ERROR_CONFLICT:         return "Conflict";
        case DC_ERROR_UNAVAILABLE:      return "Unavailable";
        case DC_ERROR_SERVER:           return "Server error";
        case DC_ERROR_INVALID_STATE:    return "Invalid state";
        case DC_ERROR_TRY_AGAIN:        return "Try again";
        default:                        return "Invalid status code";
    }
}

const char* dc_status_string_json(long json_status) {
    switch (json_status) {
        case 0:                         return "General error";
        case 10001:                     return "Unknown account";
        case 10002:                     return "Unknown application";
        case 10003:                     return "Unknown channel";
        case 10062:                     return "Unknown interaction";
        case 40001:                     return "Unauthorized";
        case 40060:                     return "Interaction already acknowledged";
        case 50001:                     return "Missing access";
        case 50013:                     return "Missing permissions";
        case 50035:                     return "Invalid form body";
        default:                        return "Unknown Discord JSON error";
    }
}


int dc_status_is_recoverable(dc_status_t status) {
    switch (status) {
        case DC_ERROR_NETWORK:
        case DC_ERROR_TIMEOUT:
        case DC_ERROR_RATE_LIMITED:
        case DC_ERROR_UNAVAILABLE:
        case DC_ERROR_SERVER:
        case DC_ERROR_TRY_AGAIN:
            return 1;
        default:
            return 0;
    }
}

dc_status_t dc_status_from_http(long http_status) {
    switch (http_status) {
        case 200:
        case 201:
        case 202:
        case 204:
            return DC_OK;
        case 304:
            return DC_ERROR_NOT_MODIFIED;
        case 400:
            return DC_ERROR_BAD_REQUEST;
        case 401:
            return DC_ERROR_UNAUTHORIZED;
        case 403:
            return DC_ERROR_FORBIDDEN;
        case 404:
            return DC_ERROR_NOT_FOUND;
        case 405:
            return DC_ERROR_METHOD_NOT_ALLOWED;
        case 409:
            return DC_ERROR_CONFLICT;
        case 429:
            return DC_ERROR_RATE_LIMITED;
        case 502:
        case 503:
            return DC_ERROR_UNAVAILABLE;
        default:
            if (http_status >= 500 && http_status <= 599) {
                return DC_ERROR_SERVER;
            }
            return DC_ERROR_HTTP;
    }
}


dc_status_t dc_status_from_json(long json_status) {
    switch (json_status) {
        case 0:
            return DC_ERROR_JSON;
        case 10001:
        case 10002:
        case 10003:
        case 10062:
            return DC_ERROR_NOT_FOUND;
        case 40001:
            return DC_ERROR_UNAUTHORIZED;
        case 50001:
        case 50013:
            return DC_ERROR_FORBIDDEN;
        case 40060:
            return DC_ERROR_CONFLICT;
        case 50035:
            return DC_ERROR_INVALID_FORMAT;
        default:
            if (json_status >= 10000 && json_status <= 19999) return DC_ERROR_NOT_FOUND;
            if (json_status >= 20000 && json_status <= 29999) return DC_ERROR_FORBIDDEN;
            if (json_status >= 30000 && json_status <= 39999) return DC_ERROR_CONFLICT;
            if (json_status >= 40000 && json_status <= 59999) return DC_ERROR_BAD_REQUEST;
            return DC_ERROR_JSON;
    }
}
