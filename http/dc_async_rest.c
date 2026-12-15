/**
 * @file dc_async_rest.c
 * @brief Non-blocking multi-core Discord API v10 Async REST reactor implementation.
 */

#include "dc_async_rest.h"
#include "http/dc_http_pool.h"
#include "http/dc_ratelimit.h"
#include "core/dc_alloc.h"
#include "core/dc_platform.h"
#include "core/dc_slice.h"
#include "core/dc_string.h"
#include <stdatomic.h>
#include <string.h>

#define DC_ASYNC_REST_POLL_SLICE_MS 10u

typedef struct dc_async_job {
    uint64_t id;
    uint64_t pool_req_id;
    uint64_t route_hash;
    uint64_t affinity_key;
    uint64_t not_before_ms;
    uint32_t retries_used;
    int is_interaction;
    int in_flight;
    int cancelled;
    dc_http_request_t http_req;
    dc_async_rest_callback_t callback;
    void* userdata;
    struct dc_async_job* next;
} dc_async_job_t;

typedef struct {
    uint64_t request_id;
    dc_status_t status;
    dc_rest_response_t response;
    dc_async_rest_callback_t callback;
    void* userdata;
} dc_async_dispatch_ctx_t;

struct dc_async_rest {
    dc_http_pool_t* pool;
    dc_rl_engine_t rl;
    dc_runtime_t* callback_runtime;
    dc_string_t auth_header;
    dc_string_t user_agent;
    uint32_t default_timeout_ms;
    uint32_t max_retries;

    dc_platform_mutex_t lock;
    dc_platform_cond_t wake_cond;
    dc_platform_thread_t reactor_thread;

    dc_async_job_t* queued_head;
    dc_async_job_t* queued_tail;
    dc_async_job_t* active_head;

    uint64_t next_id;
    _Atomic size_t pending_count;
    int stop;
};

static uint64_t dc_async_route_hash(dc_http_method_t method, const char* path) {
    uint64_t h = 14695981039346656037ULL ^ (uint64_t)method;
    h *= 1099511628211ULL;
    if (!path) return h;
    /* Hash normalized path up to query string */
    size_t len = 0;
    while (path[len] != '\0' && path[len] != '?') len++;
    h ^= dc_slice_hash_fnv1a(dc_slice_from_buf(path, len));
    h *= 1099511628211ULL;
    return h;
}

static dc_status_t dc_async_resp_get_header(const void* userdata, const char* name, const char** value) {
    const dc_http_response_t* resp = (const dc_http_response_t*)userdata;
    return dc_http_response_get_header(resp, name, value);
}

static void dc_async_job_free(dc_async_job_t* job) {
    if (!job) return;
    dc_http_request_free(&job->http_req);
    dc_free(job);
}

static void dc_async_dispatch_worker_fn(void* arg, dc_arena_t* worker_arena, uint32_t worker_id) {
    (void)worker_arena;
    (void)worker_id;
    dc_async_dispatch_ctx_t* ctx = (dc_async_dispatch_ctx_t*)arg;
    if (!ctx) return;
    if (ctx->callback) {
        ctx->callback(ctx->request_id, ctx->status, &ctx->response, ctx->userdata);
    }
    dc_rest_response_free(&ctx->response);
    dc_free(ctx);
}

static void dc_async_deliver(dc_async_rest_t* client,
                             dc_async_job_t* job,
                             dc_status_t status,
                             dc_rest_response_t* owned_resp) {
    if (!job) {
        if (owned_resp) dc_rest_response_free(owned_resp);
        return;
    }
    if (job->cancelled || !job->callback) {
        if (owned_resp) dc_rest_response_free(owned_resp);
        return;
    }

    if (client->callback_runtime) {
        dc_async_dispatch_ctx_t* ctx = (dc_async_dispatch_ctx_t*)dc_calloc(1u, sizeof(dc_async_dispatch_ctx_t));
        if (ctx) {
            ctx->request_id = job->id;
            ctx->status = status;
            if (owned_resp) {
                ctx->response = *owned_resp;
                memset(owned_resp, 0, sizeof(*owned_resp));
            } else {
                (void)dc_rest_response_init(&ctx->response);
            }
            ctx->callback = job->callback;
            ctx->userdata = job->userdata;

            dc_status_t st = dc_runtime_submit_sharded(client->callback_runtime,
                                                       job->affinity_key,
                                                       dc_async_dispatch_worker_fn,
                                                       ctx);
            if (st == DC_OK) return;
            dc_rest_response_free(&ctx->response);
            dc_free(ctx);
            return;
        }
    }

    dc_rest_response_t empty_resp;
    const dc_rest_response_t* resp_ptr = owned_resp;
    if (!resp_ptr) {
        memset(&empty_resp, 0, sizeof(empty_resp));
        (void)dc_rest_response_init(&empty_resp);
        resp_ptr = &empty_resp;
    }
    job->callback(job->id, status, resp_ptr, job->userdata);
    if (owned_resp) {
        dc_rest_response_free(owned_resp);
    } else {
        dc_rest_response_free(&empty_resp);
    }
}

static dc_status_t dc_async_clone_http_response(const dc_http_response_t* src,
                                                dc_http_response_t* dst) {
    dc_status_t st = dc_http_response_init(dst);
    if (st != DC_OK) return st;
    if (!src) return DC_OK;

    dst->status_code = src->status_code;
    if (dc_string_length(&src->body) > 0) {
        st = dc_string_set_buffer(&dst->body, dc_string_cstr(&src->body), dc_string_length(&src->body));
        if (st != DC_OK) {
            dc_http_response_free(dst);
            return st;
        }
    }
    size_t hcount = dc_vec_length(&src->headers);
    for (size_t i = 0; i < hcount; i++) {
        const dc_http_header_t* h = (const dc_http_header_t*)dc_vec_at(&src->headers, i);
        if (!h) continue;
        dc_http_header_t copy;
        st = dc_string_init_from_cstr(&copy.name, dc_string_cstr(&h->name));
        if (st != DC_OK) {
            dc_http_response_free(dst);
            return st;
        }
        st = dc_string_init_from_cstr(&copy.value, dc_string_cstr(&h->value));
        if (st != DC_OK) {
            dc_string_free(&copy.name);
            dc_http_response_free(dst);
            return st;
        }
        st = dc_vec_push(&dst->headers, &copy);
        if (st != DC_OK) {
            dc_string_free(&copy.name);
            dc_string_free(&copy.value);
            dc_http_response_free(dst);
            return st;
        }
    }
    return DC_OK;
}

static void dc_async_requeue_locked(dc_async_rest_t* client, dc_async_job_t* job) {
    job->next = NULL;
    if (!client->queued_tail) {
        client->queued_head = job;
        client->queued_tail = job;
    } else {
        client->queued_tail->next = job;
        client->queued_tail = job;
    }
}

typedef struct {
    dc_async_rest_t* client;
    dc_async_job_t* job;
} dc_async_pool_cb_ctx_t;

static void dc_async_on_pool_complete(uint64_t pool_req_id,
                                      dc_status_t status,
                                      const dc_http_response_t* http_resp,
                                      void* userdata) {
    (void)pool_req_id;
    dc_async_pool_cb_ctx_t* cb_ctx = (dc_async_pool_cb_ctx_t*)userdata;
    if (!cb_ctx) return;
    dc_async_rest_t* client = cb_ctx->client;
    dc_async_job_t* job = cb_ctx->job;
    dc_free(cb_ctx);
    if (!client || !job) return;

    /* Remove job from active list */
    dc_platform_mutex_lock(&client->lock);
    dc_async_job_t** cur = &client->active_head;
    while (*cur) {
        if (*cur == job) {
            *cur = job->next;
            break;
        }
        cur = &(*cur)->next;
    }
    job->next = NULL;
    job->in_flight = 0;
    int cancelled = job->cancelled;
    dc_platform_mutex_unlock(&client->lock);

    if (cancelled) {
        atomic_fetch_sub_explicit(&client->pending_count, 1u, memory_order_release);
        dc_async_job_free(job);
        return;
    }

    uint64_t now_ms = 0;
    (void)dc_platform_now_monotonic_ms(&now_ms);

    dc_rest_response_t rest_resp;
    memset(&rest_resp, 0, sizeof(rest_resp));
    dc_status_t init_st = dc_rest_response_init(&rest_resp);
    if (init_st != DC_OK) {
        atomic_fetch_sub_explicit(&client->pending_count, 1u, memory_order_release);
        dc_async_deliver(client, job, init_st, NULL);
        dc_async_job_free(job);
        return;
    }

    if (http_resp) {
        (void)dc_async_clone_http_response(http_resp, &rest_resp.http);
        (void)dc_http_rate_limit_parse(dc_async_resp_get_header, &rest_resp.http, &rest_resp.rate_limit);

        int is_429 = (rest_resp.http.status_code == 429L);
        if (is_429 && dc_string_length(&rest_resp.http.body) > 0) {
            (void)dc_http_rate_limit_response_parse(dc_string_cstr(&rest_resp.http.body),
                                                    dc_string_length(&rest_resp.http.body),
                                                    &rest_resp.rate_limit_response);
        } else if (rest_resp.http.status_code >= 400L && dc_string_length(&rest_resp.http.body) > 0) {
            (void)dc_http_error_parse(dc_string_cstr(&rest_resp.http.body),
                                      dc_string_length(&rest_resp.http.body),
                                      &rest_resp.error);
        }

        uint64_t bucket_hash = 0;
        if (dc_string_length(&rest_resp.rate_limit.bucket) > 0) {
            bucket_hash = dc_slice_hash_fnv1a(
                dc_slice_from_buf(dc_string_cstr(&rest_resp.rate_limit.bucket),
                                  dc_string_length(&rest_resp.rate_limit.bucket)));
        }
        int has_rl = (rest_resp.rate_limit.limit > 0 || bucket_hash != 0);
        double reset_sec = rest_resp.rate_limit.reset_after > 0.0
                               ? rest_resp.rate_limit.reset_after
                               : (rest_resp.rate_limit_response.retry_after > 0.0
                                      ? rest_resp.rate_limit_response.retry_after
                                      : rest_resp.rate_limit.retry_after);
        uint64_t reset_ms = (reset_sec > 0.0) ? (uint64_t)(reset_sec * 1000.0 + 0.5) : 0ULL;
        int is_global = rest_resp.rate_limit.global || rest_resp.rate_limit_response.global ||
                        (rest_resp.rate_limit.scope == DC_HTTP_RATE_LIMIT_SCOPE_GLOBAL);
        int is_shared = (rest_resp.rate_limit.scope == DC_HTTP_RATE_LIMIT_SCOPE_SHARED);

        (void)dc_rl_engine_record(&client->rl,
                                  job->route_hash,
                                  bucket_hash,
                                  rest_resp.http.status_code,
                                  has_rl,
                                  rest_resp.rate_limit.limit > 0 ? (uint32_t)rest_resp.rate_limit.limit : 0u,
                                  rest_resp.rate_limit.remaining > 0 ? (uint32_t)rest_resp.rate_limit.remaining : 0u,
                                  reset_ms,
                                  is_global,
                                  is_shared,
                                  now_ms);

        /* Non-blocking 429 retry scheduling */
        if (is_429 && job->retries_used < client->max_retries && !client->stop) {
            job->retries_used++;
            uint64_t delay_ms = reset_ms > 0 ? reset_ms : 1000ULL;
            job->not_before_ms = now_ms + delay_ms;
            dc_rest_response_free(&rest_resp);

            dc_platform_mutex_lock(&client->lock);
            if (!client->stop && !job->cancelled) {
                dc_async_requeue_locked(client, job);
                dc_platform_mutex_unlock(&client->lock);
                return;
            }
            dc_platform_mutex_unlock(&client->lock);
            atomic_fetch_sub_explicit(&client->pending_count, 1u, memory_order_release);
            dc_async_job_free(job);
            return;
        }
    }

    atomic_fetch_sub_explicit(&client->pending_count, 1u, memory_order_release);
    dc_async_deliver(client, job, status, &rest_resp);
    dc_async_job_free(job);
}

static void dc_async_reactor_main(void* arg) {
    dc_async_rest_t* client = (dc_async_rest_t*)arg;

    for (;;) {
        uint64_t now_ms = 0;
        (void)dc_platform_now_monotonic_ms(&now_ms);

        /* Drain ready jobs from queue and submit to curl_multi pool */
        dc_platform_mutex_lock(&client->lock);
        if (client->stop) {
            dc_platform_mutex_unlock(&client->lock);
            break;
        }

        dc_async_job_t* ready_list = NULL;
        dc_async_job_t* ready_tail = NULL;
        dc_async_job_t* delayed_head = NULL;
        dc_async_job_t* delayed_tail = NULL;

        dc_async_job_t* job = client->queued_head;
        client->queued_head = NULL;
        client->queued_tail = NULL;

        while (job) {
            dc_async_job_t* next = job->next;
            job->next = NULL;

            if (job->cancelled) {
                atomic_fetch_sub_explicit(&client->pending_count, 1u, memory_order_release);
                dc_async_job_free(job);
            } else if (job->not_before_ms <= now_ms) {
                if (!ready_tail) {
                    ready_list = job;
                    ready_tail = job;
                } else {
                    ready_tail->next = job;
                    ready_tail = job;
                }
            } else {
                if (!delayed_tail) {
                    delayed_head = job;
                    delayed_tail = job;
                } else {
                    delayed_tail->next = job;
                    delayed_tail = job;
                }
            }
            job = next;
        }
        client->queued_head = delayed_head;
        client->queued_tail = delayed_tail;

        int has_queued = (client->queued_head != NULL);
        dc_platform_mutex_unlock(&client->lock);

        /* Submit ready jobs respecting O(1) rate-limit engine */
        while (ready_list) {
            dc_async_job_t* cur = ready_list;
            ready_list = cur->next;
            cur->next = NULL;

            dc_rl_decision_t dec = dc_rl_engine_acquire(&client->rl,
                                                        cur->route_hash,
                                                        cur->is_interaction,
                                                        now_ms);
            if (dec.verdict != DC_RL_ALLOW) {
                cur->not_before_ms = now_ms + (dec.wait_ms > 0 ? dec.wait_ms : 10ULL);
                dc_platform_mutex_lock(&client->lock);
                dc_async_requeue_locked(client, cur);
                has_queued = 1;
                dc_platform_mutex_unlock(&client->lock);
                continue;
            }

            dc_async_pool_cb_ctx_t* cb_ctx =
                (dc_async_pool_cb_ctx_t*)dc_calloc(1u, sizeof(dc_async_pool_cb_ctx_t));
            if (!cb_ctx) {
                atomic_fetch_sub_explicit(&client->pending_count, 1u, memory_order_release);
                dc_async_deliver(client, cur, DC_ERROR_OUT_OF_MEMORY, NULL);
                dc_async_job_free(cur);
                continue;
            }
            cb_ctx->client = client;
            cb_ctx->job = cur;

            uint64_t pool_id = 0;
            dc_status_t st = dc_http_pool_submit(client->pool,
                                                 &cur->http_req,
                                                 dc_async_on_pool_complete,
                                                 cb_ctx,
                                                 &pool_id);
            if (st != DC_OK) {
                dc_free(cb_ctx);
                if (st == DC_ERROR_TRY_AGAIN) {
                    /* Pool at max_concurrent: defer slightly without failing */
                    cur->not_before_ms = now_ms + 5ULL;
                    dc_platform_mutex_lock(&client->lock);
                    dc_async_requeue_locked(client, cur);
                    has_queued = 1;
                    dc_platform_mutex_unlock(&client->lock);
                } else {
                    atomic_fetch_sub_explicit(&client->pending_count, 1u, memory_order_release);
                    dc_async_deliver(client, cur, st, NULL);
                    dc_async_job_free(cur);
                }
                continue;
            }

            dc_platform_mutex_lock(&client->lock);
            cur->pool_req_id = pool_id;
            cur->in_flight = 1;
            cur->next = client->active_head;
            client->active_head = cur;
            dc_platform_mutex_unlock(&client->lock);
        }

        size_t in_flight = dc_http_pool_in_flight(client->pool);
        if (in_flight > 0) {
            (void)dc_http_pool_poll(client->pool, DC_ASYNC_REST_POLL_SLICE_MS, NULL);
        } else {
            dc_platform_mutex_lock(&client->lock);
            if (!client->stop && client->queued_head == NULL) {
                (void)dc_platform_cond_wait(&client->wake_cond, &client->lock);
            } else if (!client->stop && has_queued) {
                (void)dc_platform_cond_wait_ms(&client->wake_cond,
                                               &client->lock,
                                               DC_ASYNC_REST_POLL_SLICE_MS);
            }
            dc_platform_mutex_unlock(&client->lock);
        }
    }
}

dc_status_t dc_async_rest_create(const dc_async_rest_config_t* config,
                                 dc_async_rest_t** out_client) {
    if (!config || !out_client) return DC_ERROR_NULL_POINTER;
    *out_client = NULL;
    if (!config->token || config->token[0] == '\0') return DC_ERROR_INVALID_PARAM;

    dc_async_rest_t* client = (dc_async_rest_t*)dc_calloc(1u, sizeof(dc_async_rest_t));
    if (!client) return DC_ERROR_OUT_OF_MEMORY;

    client->callback_runtime = config->callback_runtime;
    client->default_timeout_ms = config->timeout_ms > 0u ? config->timeout_ms : 30000u;
    client->max_retries = config->max_retries > 0u ? config->max_retries : 2u;
    client->next_id = 1ULL;
    atomic_init(&client->pending_count, 0u);

    dc_status_t st = dc_string_init(&client->auth_header);
    if (st != DC_OK) {
        dc_free(client);
        return st;
    }
    st = dc_http_format_auth_header(config->auth_type, config->token, &client->auth_header);
    if (st != DC_OK) {
        dc_string_free(&client->auth_header);
        dc_free(client);
        return st;
    }

    st = dc_string_init(&client->user_agent);
    if (st == DC_OK) {
        if (config->user_agent && config->user_agent[0] != '\0') {
            st = dc_string_set_cstr(&client->user_agent, config->user_agent);
        } else {
            st = dc_http_format_default_user_agent(&client->user_agent);
        }
    }
    if (st != DC_OK) {
        dc_string_free(&client->user_agent);
        dc_string_free(&client->auth_header);
        dc_free(client);
        return st;
    }

    st = dc_rl_engine_init(&client->rl,
                           config->global_rate_limit_per_sec,
                           config->global_window_ms,
                           config->invalid_request_limit,
                           config->invalid_request_window_ms,
                           DC_RL_DEFAULT_TABLE_CAPACITY);
    if (st != DC_OK) {
        dc_string_free(&client->user_agent);
        dc_string_free(&client->auth_header);
        dc_free(client);
        return st;
    }

    dc_http_pool_config_t pcfg;
    memset(&pcfg, 0, sizeof(pcfg));
    pcfg.max_concurrent = config->max_concurrent > 0u ? config->max_concurrent : 64u;
    pcfg.max_host_connections = 8u;
    pcfg.enable_http2 = config->enable_http2 ? 1 : 0;
    pcfg.enable_http3 = config->enable_http3 ? 1 : 0;
    pcfg.connect_timeout_ms = 10000u;
    st = dc_http_pool_create(&pcfg, &client->pool);
    if (st != DC_OK) {
        dc_rl_engine_free(&client->rl);
        dc_string_free(&client->user_agent);
        dc_string_free(&client->auth_header);
        dc_free(client);
        return st;
    }

    (void)dc_platform_mutex_init(&client->lock);
    (void)dc_platform_cond_init(&client->wake_cond);

    if (!dc_platform_thread_create(&client->reactor_thread, dc_async_reactor_main, client)) {
        dc_platform_cond_destroy(&client->wake_cond);
        dc_platform_mutex_destroy(&client->lock);
        dc_http_pool_free(client->pool);
        dc_rl_engine_free(&client->rl);
        dc_string_free(&client->user_agent);
        dc_string_free(&client->auth_header);
        dc_free(client);
        return DC_ERROR_UNKNOWN;
    }

    *out_client = client;
    return DC_OK;
}

void dc_async_rest_free(dc_async_rest_t* client) {
    if (!client) return;

    dc_platform_mutex_lock(&client->lock);
    client->stop = 1;
    dc_platform_cond_broadcast(&client->wake_cond);
    dc_platform_mutex_unlock(&client->lock);

    (void)dc_platform_thread_join(client->reactor_thread);

    /* Free any remaining queued or active jobs */
    dc_async_job_t* job = client->queued_head;
    while (job) {
        dc_async_job_t* next = job->next;
        dc_async_job_free(job);
        job = next;
    }
    job = client->active_head;
    while (job) {
        dc_async_job_t* next = job->next;
        dc_async_job_free(job);
        job = next;
    }

    dc_http_pool_free(client->pool);
    dc_rl_engine_free(&client->rl);
    dc_platform_cond_destroy(&client->wake_cond);
    dc_platform_mutex_destroy(&client->lock);
    dc_string_free(&client->user_agent);
    dc_string_free(&client->auth_header);
    dc_free(client);
}

dc_status_t dc_async_rest_submit(dc_async_rest_t* client,
                                 const dc_rest_request_t* request,
                                 uint64_t affinity_key,
                                 dc_async_rest_callback_t callback,
                                 void* userdata,
                                 uint64_t* out_request_id) {
    if (!client || !request) return DC_ERROR_NULL_POINTER;
    if (dc_string_length(&request->path) == 0) return DC_ERROR_INVALID_PARAM;

    dc_async_job_t* job = (dc_async_job_t*)dc_calloc(1u, sizeof(dc_async_job_t));
    if (!job) return DC_ERROR_OUT_OF_MEMORY;

    dc_status_t st = dc_http_request_init(&job->http_req);
    if (st != DC_OK) {
        dc_free(job);
        return st;
    }

    dc_string_t url;
    st = dc_string_init(&url);
    if (st == DC_OK) {
        st = dc_http_build_discord_api_url(dc_string_cstr(&request->path), &url);
    }
    if (st == DC_OK) st = dc_http_request_set_method(&job->http_req, request->method);
    if (st == DC_OK) st = dc_http_request_set_url(&job->http_req, dc_string_cstr(&url));
    dc_string_free(&url);

    if (st == DC_OK) {
        st = dc_http_request_add_header(&job->http_req, "Authorization",
                                        dc_string_cstr(&client->auth_header));
    }
    if (st == DC_OK) {
        st = dc_http_request_add_header(&job->http_req, "User-Agent",
                                        dc_string_cstr(&client->user_agent));
    }
    if (st == DC_OK && request->body_is_json) {
        st = dc_http_request_add_header(&job->http_req, "Content-Type",
                                        dc_http_content_type_string(DC_HTTP_CONTENT_TYPE_JSON));
    }
    if (st == DC_OK) {
        size_t hcount = dc_vec_length(&request->headers);
        for (size_t i = 0; i < hcount; i++) {
            const dc_http_header_t* h = (const dc_http_header_t*)dc_vec_at(&request->headers, i);
            if (!h) continue;
            st = dc_http_request_add_header(&job->http_req,
                                            dc_string_cstr(&h->name),
                                            dc_string_cstr(&h->value));
            if (st != DC_OK) break;
        }
    }
    if (st == DC_OK && dc_string_length(&request->body) > 0) {
        st = dc_http_request_set_body_buffer(&job->http_req,
                                             dc_string_cstr(&request->body),
                                             dc_string_length(&request->body));
    }
    if (st == DC_OK) {
        uint32_t tmo = request->timeout_ms > 0u ? request->timeout_ms : client->default_timeout_ms;
        st = dc_http_request_set_timeout(&job->http_req, tmo);
    }
    if (st != DC_OK) {
        dc_async_job_free(job);
        return st;
    }

    job->route_hash = dc_async_route_hash(request->method, dc_string_cstr(&request->path));
    job->affinity_key = affinity_key;
    job->is_interaction = request->is_interaction ? 1 : 0;
    job->callback = callback;
    job->userdata = userdata;

    dc_platform_mutex_lock(&client->lock);
    if (client->stop) {
        dc_platform_mutex_unlock(&client->lock);
        dc_async_job_free(job);
        return DC_ERROR_INVALID_STATE;
    }
    job->id = client->next_id++;
    uint64_t assigned_id = job->id;
    dc_async_requeue_locked(client, job);
    atomic_fetch_add_explicit(&client->pending_count, 1u, memory_order_release);
    dc_platform_cond_signal(&client->wake_cond);
    dc_platform_mutex_unlock(&client->lock);

    if (out_request_id) *out_request_id = assigned_id;
    return DC_OK;
}

dc_status_t dc_async_rest_cancel(dc_async_rest_t* client, uint64_t request_id) {
    if (!client) return DC_ERROR_NULL_POINTER;
    if (request_id == 0ULL) return DC_ERROR_INVALID_PARAM;

    dc_platform_mutex_lock(&client->lock);
    for (dc_async_job_t* j = client->queued_head; j != NULL; j = j->next) {
        if (j->id == request_id) {
            j->cancelled = 1;
            dc_platform_cond_signal(&client->wake_cond);
            dc_platform_mutex_unlock(&client->lock);
            return DC_OK;
        }
    }
    for (dc_async_job_t* j = client->active_head; j != NULL; j = j->next) {
        if (j->id == request_id) {
            j->cancelled = 1;
            dc_platform_mutex_unlock(&client->lock);
            return DC_OK;
        }
    }
    dc_platform_mutex_unlock(&client->lock);
    return DC_ERROR_NOT_FOUND;
}

size_t dc_async_rest_pending(const dc_async_rest_t* client) {
    if (!client) return 0u;
    return atomic_load_explicit(&client->pending_count, memory_order_acquire);
}
