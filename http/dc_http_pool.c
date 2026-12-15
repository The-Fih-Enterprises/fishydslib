/**
 * @file dc_http_pool.c
 * @brief Async multiplexed HTTP/2+3 pool implementation using curl_multi + CURLSH.
 */

#include "dc_http_pool.h"
#include "core/dc_alloc.h"
#include "core/dc_slice.h"
#include <curl/curl.h>
#include <string.h>

#define DC_HTTP_POOL_DEFAULT_CONCURRENT 64u
#define DC_HTTP_POOL_DEFAULT_HOST_CONNS 8u
#define DC_HTTP_POOL_DEFAULT_CONNECT_TIMEOUT_MS 10000u

typedef struct {
    int active;
    uint64_t request_id;
    CURL* easy;
    struct curl_slist* req_headers;
    dc_string_t url;
    dc_string_t body;
    dc_http_response_t response;
    dc_http_pool_complete_fn on_complete;
    void* userdata;
    dc_status_t alloc_error;
} dc_http_pool_slot_t;

struct dc_http_pool {
    CURLM* multi;
    CURLSH* share;
    dc_http_pool_slot_t* slots;
    size_t max_concurrent;
    size_t in_flight;
    uint64_t next_request_id;
    int enable_http2;
    int enable_http3;
    uint32_t connect_timeout_ms;
};

static size_t dc_pool_write_cb(char* ptr, size_t size, size_t nmemb, void* userdata) {
    dc_http_pool_slot_t* slot = (dc_http_pool_slot_t*)userdata;
    if (!slot || slot->alloc_error != DC_OK) return 0;
    if (size == 0 || nmemb == 0) return 0;
    if (size > SIZE_MAX / nmemb) {
        slot->alloc_error = DC_ERROR_OUT_OF_MEMORY;
        return 0;
    }
    size_t total = size * nmemb;
    dc_status_t st = dc_string_append_buffer(&slot->response.body, ptr, total);
    if (st != DC_OK) {
        slot->alloc_error = st;
        return 0;
    }
    return total;
}

static size_t dc_pool_header_cb(char* buffer, size_t size, size_t nitems, void* userdata) {
    dc_http_pool_slot_t* slot = (dc_http_pool_slot_t*)userdata;
    if (!slot || slot->alloc_error != DC_OK) return 0;
    if (size == 0 || nitems == 0) return 0;
    if (size > SIZE_MAX / nitems) {
        slot->alloc_error = DC_ERROR_OUT_OF_MEMORY;
        return 0;
    }
    size_t total = size * nitems;
    const char* colon = (const char*)memchr(buffer, ':', total);
    if (!colon) return total;

    size_t name_len = (size_t)(colon - buffer);
    const char* val_start = colon + 1;
    size_t val_len = total - name_len - 1u;
    while (val_len > 0 && (*val_start == ' ' || *val_start == '\t')) {
        val_start++;
        val_len--;
    }
    while (val_len > 0 && (val_start[val_len - 1u] == '\r' || val_start[val_len - 1u] == '\n' ||
                           val_start[val_len - 1u] == ' ' || val_start[val_len - 1u] == '\t')) {
        val_len--;
    }

    if (name_len > 0) {
        dc_http_header_t hdr;
        if (dc_string_init_from_buffer(&hdr.name, buffer, name_len) != DC_OK) {
            slot->alloc_error = DC_ERROR_OUT_OF_MEMORY;
            return 0;
        }
        if (dc_string_init_from_buffer(&hdr.value, val_start, val_len) != DC_OK) {
            dc_string_free(&hdr.name);
            slot->alloc_error = DC_ERROR_OUT_OF_MEMORY;
            return 0;
        }
        if (dc_vec_push(&slot->response.headers, &hdr) != DC_OK) {
            dc_string_free(&hdr.name);
            dc_string_free(&hdr.value);
            slot->alloc_error = DC_ERROR_OUT_OF_MEMORY;
            return 0;
        }
    }
    return total;
}

static void dc_pool_slot_reset(dc_http_pool_slot_t* slot) {
    if (!slot) return;
    if (slot->req_headers) {
        curl_slist_free_all(slot->req_headers);
        slot->req_headers = NULL;
    }
    dc_string_clear(&slot->url);
    dc_string_clear(&slot->body);
    dc_http_response_free(&slot->response);
    (void)dc_http_response_init(&slot->response);
    slot->on_complete = NULL;
    slot->userdata = NULL;
    slot->request_id = 0;
    slot->alloc_error = DC_OK;
    slot->active = 0;
    if (slot->easy) {
        curl_easy_reset(slot->easy);
    }
}

static dc_status_t dc_pool_map_curl_error(CURLcode code) {
    switch (code) {
        case CURLE_OK: return DC_OK;
        case CURLE_OPERATION_TIMEDOUT: return DC_ERROR_TIMEOUT;
        case CURLE_OUT_OF_MEMORY: return DC_ERROR_OUT_OF_MEMORY;
        default: return DC_ERROR_NETWORK;
    }
}

dc_status_t dc_http_pool_create(const dc_http_pool_config_t* config, dc_http_pool_t** out_pool) {
    if (!out_pool) return DC_ERROR_NULL_POINTER;
    *out_pool = NULL;

    size_t max_conc = (config && config->max_concurrent > 0)
                          ? config->max_concurrent
                          : DC_HTTP_POOL_DEFAULT_CONCURRENT;
    size_t max_host = (config && config->max_host_connections > 0)
                          ? config->max_host_connections
                          : DC_HTTP_POOL_DEFAULT_HOST_CONNS;

    if (curl_global_init((long)CURL_GLOBAL_DEFAULT) != 0) {
        return DC_ERROR_NETWORK;
    }

    dc_http_pool_t* pool = (dc_http_pool_t*)dc_calloc(1u, sizeof(dc_http_pool_t));
    if (!pool) return DC_ERROR_OUT_OF_MEMORY;

    pool->multi = curl_multi_init();
    pool->share = curl_share_init();
    pool->slots = (dc_http_pool_slot_t*)dc_calloc(max_conc, sizeof(dc_http_pool_slot_t));
    if (!pool->multi || !pool->share || !pool->slots) {
        dc_http_pool_free(pool);
        return DC_ERROR_OUT_OF_MEMORY;
    }

    pool->max_concurrent = max_conc;
    pool->next_request_id = 1u;
    pool->enable_http2 = config ? config->enable_http2 : 1;
    pool->enable_http3 = config ? config->enable_http3 : 0;
    pool->connect_timeout_ms = (config && config->connect_timeout_ms > 0)
                                   ? config->connect_timeout_ms
                                   : DC_HTTP_POOL_DEFAULT_CONNECT_TIMEOUT_MS;

    (void)curl_share_setopt(pool->share, CURLSHOPT_SHARE, CURL_LOCK_DATA_DNS);
    (void)curl_share_setopt(pool->share, CURLSHOPT_SHARE, CURL_LOCK_DATA_SSL_SESSION);
    (void)curl_share_setopt(pool->share, CURLSHOPT_SHARE, CURL_LOCK_DATA_CONNECT);

    (void)curl_multi_setopt(pool->multi, CURLMOPT_PIPELINING, (long)CURLPIPE_MULTIPLEX);
    (void)curl_multi_setopt(pool->multi, CURLMOPT_MAX_HOST_CONNECTIONS, (long)max_host);
    (void)curl_multi_setopt(pool->multi, CURLMOPT_MAX_TOTAL_CONNECTIONS, (long)max_conc);

    for (size_t i = 0; i < max_conc; i++) {
        dc_http_pool_slot_t* s = &pool->slots[i];
        s->easy = curl_easy_init();
        if (!s->easy ||
            dc_string_init(&s->url) != DC_OK ||
            dc_string_init(&s->body) != DC_OK ||
            dc_http_response_init(&s->response) != DC_OK) {
            dc_http_pool_free(pool);
            return DC_ERROR_OUT_OF_MEMORY;
        }
    }

    *out_pool = pool;
    return DC_OK;
}

void dc_http_pool_free(dc_http_pool_t* pool) {
    if (!pool) return;
    if (pool->slots) {
        for (size_t i = 0; i < pool->max_concurrent; i++) {
            dc_http_pool_slot_t* s = &pool->slots[i];
            if (s->active && pool->multi && s->easy) {
                curl_multi_remove_handle(pool->multi, s->easy);
            }
            if (s->req_headers) {
                curl_slist_free_all(s->req_headers);
            }
            if (s->easy) {
                curl_easy_cleanup(s->easy);
            }
            dc_string_free(&s->url);
            dc_string_free(&s->body);
            dc_http_response_free(&s->response);
        }
        dc_free(pool->slots);
    }
    if (pool->multi) curl_multi_cleanup(pool->multi);
    if (pool->share) curl_share_cleanup(pool->share);
    dc_free(pool);
}

dc_status_t dc_http_pool_submit(dc_http_pool_t* pool,
                                const dc_http_request_t* request,
                                dc_http_pool_complete_fn on_complete,
                                void* userdata,
                                uint64_t* out_request_id) {
    if (!pool || !request) return DC_ERROR_NULL_POINTER;
    if (dc_string_is_empty(&request->url)) return DC_ERROR_INVALID_PARAM;

    dc_http_pool_slot_t* slot = NULL;
    for (size_t i = 0; i < pool->max_concurrent; i++) {
        if (!pool->slots[i].active) {
            slot = &pool->slots[i];
            break;
        }
    }
    if (!slot) return DC_ERROR_TRY_AGAIN;

    dc_pool_slot_reset(slot);

    dc_status_t st = dc_string_set_buffer(&slot->url,
                                          dc_string_cstr(&request->url),
                                          dc_string_length(&request->url));
    if (st != DC_OK) return st;

    if (dc_string_length(&request->body) > 0) {
        st = dc_string_set_buffer(&slot->body,
                                  dc_string_cstr(&request->body),
                                  dc_string_length(&request->body));
        if (st != DC_OK) return st;
    }

    for (size_t i = 0; i < dc_vec_length(&request->headers); i++) {
        const dc_http_header_t* h = (const dc_http_header_t*)dc_vec_at(&request->headers, i);
        if (!h) continue;
        dc_string_t line;
        if (dc_string_init(&line) != DC_OK) {
            dc_pool_slot_reset(slot);
            return DC_ERROR_OUT_OF_MEMORY;
        }
        if (dc_string_printf(&line, "%s: %s",
                             dc_string_cstr(&h->name),
                             dc_string_cstr(&h->value)) != DC_OK) {
            dc_string_free(&line);
            dc_pool_slot_reset(slot);
            return DC_ERROR_OUT_OF_MEMORY;
        }
        struct curl_slist* next = curl_slist_append(slot->req_headers, dc_string_cstr(&line));
        dc_string_free(&line);
        if (!next) {
            dc_pool_slot_reset(slot);
            return DC_ERROR_OUT_OF_MEMORY;
        }
        slot->req_headers = next;
    }

    CURL* easy = slot->easy;
    (void)curl_easy_setopt(easy, CURLOPT_SHARE, pool->share);
#if defined(_WIN32) && defined(CURLSSLOPT_NATIVE_CA)
    (void)curl_easy_setopt(easy, CURLOPT_SSL_OPTIONS, (long)CURLSSLOPT_NATIVE_CA);
#endif
    (void)curl_easy_setopt(easy, CURLOPT_URL, dc_string_cstr(&slot->url));
    (void)curl_easy_setopt(easy, CURLOPT_PRIVATE, slot);
    (void)curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, dc_pool_write_cb);
    (void)curl_easy_setopt(easy, CURLOPT_WRITEDATA, slot);
    (void)curl_easy_setopt(easy, CURLOPT_HEADERFUNCTION, dc_pool_header_cb);
    (void)curl_easy_setopt(easy, CURLOPT_HEADERDATA, slot);
    (void)curl_easy_setopt(easy, CURLOPT_ACCEPT_ENCODING, "");
    (void)curl_easy_setopt(easy, CURLOPT_TCP_KEEPALIVE, 1L);
    (void)curl_easy_setopt(easy, CURLOPT_PIPEWAIT, 1L);
    (void)curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT_MS, (long)pool->connect_timeout_ms);
    if (request->timeout_ms > 0) {
        (void)curl_easy_setopt(easy, CURLOPT_TIMEOUT_MS, (long)request->timeout_ms);
    }

    if (pool->enable_http3) {
#ifdef CURL_HTTP_VERSION_3
        (void)curl_easy_setopt(easy, CURLOPT_HTTP_VERSION, (long)CURL_HTTP_VERSION_3);
#endif
    } else if (pool->enable_http2) {
        (void)curl_easy_setopt(easy, CURLOPT_HTTP_VERSION, (long)CURL_HTTP_VERSION_2TLS);
    }

    if (slot->req_headers) {
        (void)curl_easy_setopt(easy, CURLOPT_HTTPHEADER, slot->req_headers);
    }

    switch (request->method) {
        case DC_HTTP_GET: (void)curl_easy_setopt(easy, CURLOPT_HTTPGET, 1L); break;
        case DC_HTTP_POST: (void)curl_easy_setopt(easy, CURLOPT_POST, 1L); break;
        case DC_HTTP_PUT: (void)curl_easy_setopt(easy, CURLOPT_CUSTOMREQUEST, "PUT"); break;
        case DC_HTTP_PATCH: (void)curl_easy_setopt(easy, CURLOPT_CUSTOMREQUEST, "PATCH"); break;
        case DC_HTTP_DELETE: (void)curl_easy_setopt(easy, CURLOPT_CUSTOMREQUEST, "DELETE"); break;
        case DC_HTTP_HEAD: (void)curl_easy_setopt(easy, CURLOPT_NOBODY, 1L); break;
        case DC_HTTP_OPTIONS: (void)curl_easy_setopt(easy, CURLOPT_CUSTOMREQUEST, "OPTIONS"); break;
    }

    if (dc_string_length(&slot->body) > 0) {
        (void)curl_easy_setopt(easy, CURLOPT_POSTFIELDS, dc_string_cstr(&slot->body));
        (void)curl_easy_setopt(easy, CURLOPT_POSTFIELDSIZE_LARGE,
                               (curl_off_t)dc_string_length(&slot->body));
    }

    CURLMcode mc = curl_multi_add_handle(pool->multi, easy);
    if (mc != CURLM_OK) {
        dc_pool_slot_reset(slot);
        return DC_ERROR_NETWORK;
    }

    slot->active = 1;
    slot->request_id = pool->next_request_id++;
    slot->on_complete = on_complete;
    slot->userdata = userdata;
    pool->in_flight++;

    if (out_request_id) {
        *out_request_id = slot->request_id;
    }
    return DC_OK;
}

dc_status_t dc_http_pool_cancel(dc_http_pool_t* pool, uint64_t request_id) {
    if (!pool) return DC_ERROR_NULL_POINTER;
    if (request_id == 0) return DC_ERROR_INVALID_PARAM;

    for (size_t i = 0; i < pool->max_concurrent; i++) {
        dc_http_pool_slot_t* s = &pool->slots[i];
        if (s->active && s->request_id == request_id) {
            curl_multi_remove_handle(pool->multi, s->easy);
            dc_pool_slot_reset(s);
            if (pool->in_flight > 0) pool->in_flight--;
            return DC_OK;
        }
    }
    return DC_ERROR_NOT_FOUND;
}

dc_status_t dc_http_pool_poll(dc_http_pool_t* pool, uint32_t timeout_ms, size_t* out_completed) {
    if (!pool) return DC_ERROR_NULL_POINTER;
    if (out_completed) *out_completed = 0;

    if (timeout_ms > 0 && pool->in_flight > 0) {
        int numfds = 0;
        CURLMcode pmc = curl_multi_poll(pool->multi, NULL, 0, (int)timeout_ms, &numfds);
        if (pmc != CURLM_OK) return DC_ERROR_NETWORK;
    }

    int still_running = 0;
    CURLMcode mc = curl_multi_perform(pool->multi, &still_running);
    if (mc != CURLM_OK) return DC_ERROR_NETWORK;

    size_t completed = 0;
    int msgs_left = 0;
    CURLMsg* msg = NULL;
    while ((msg = curl_multi_info_read(pool->multi, &msgs_left)) != NULL) {
        if (msg->msg != CURLMSG_DONE) continue;

        CURL* easy = msg->easy_handle;
        dc_http_pool_slot_t* slot = NULL;
        (void)curl_easy_getinfo(easy, CURLINFO_PRIVATE, &slot);

        CURLcode res = msg->data.result;
        curl_multi_remove_handle(pool->multi, easy);

        if (slot && slot->active) {
            if (pool->in_flight > 0) pool->in_flight--;
            long status_code = 0;
            double total_time = 0.0;
            (void)curl_easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &status_code);
            (void)curl_easy_getinfo(easy, CURLINFO_TOTAL_TIME, &total_time);
            slot->response.status_code = status_code;
            slot->response.total_time = total_time;

            dc_status_t final_status =
                (slot->alloc_error != DC_OK) ? slot->alloc_error : dc_pool_map_curl_error(res);

            dc_http_pool_complete_fn cb = slot->on_complete;
            void* ud = slot->userdata;
            uint64_t req_id = slot->request_id;

            if (cb) {
                cb(req_id, final_status, &slot->response, ud);
            }
            dc_pool_slot_reset(slot);
            completed++;
        }
    }

    if (out_completed) *out_completed = completed;
    return DC_OK;
}

size_t dc_http_pool_in_flight(const dc_http_pool_t* pool) {
    return pool ? pool->in_flight : 0;
}
