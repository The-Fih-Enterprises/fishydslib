/**
 * @file bot_config.h
 * @brief Bot configuration, environment loading, and user definition header.
 *
 * Centralises token handling, gateway URL, guild ID, user agent,
 * REST client setup, and all shared types so the bot source stays clean.
 */

#ifndef BOT_CONFIG_H
#define BOT_CONFIG_H

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <pthread.h>

#include "client/dc_client.h"
#include "client/dc_commands.h"
#include "core/dc_env.h"
#include "core/dc_log.h"
#include "core/dc_status.h"
#include "core/dc_time.h"
#include "core/dc_format.h"
#include "core/dc_snowflake.h"
#include "gw/dc_gateway.h"
#include "json/dc_json.h"
#include "http/dc_rest.h"
#include "model/dc_message.h"
#include "model/dc_user.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ── Bot identity ────────────────────────────────────────────────── */

#ifndef BOT_NAME
#define BOT_NAME            "upd_simple_bot"
#endif
#ifndef BOT_VERSION
#define BOT_VERSION         "1.0.0"
#endif
#ifndef BOT_URL
#define BOT_URL             "https://github.com/DcChamb/fishydslib"
#endif
#ifndef BOT_PREFIX
#define BOT_PREFIX          "!"
#endif
#ifndef BOT_PROCESS_MS
#define BOT_PROCESS_MS      100
#endif

/* ── Bot context ─────────────────────────────────────────────────── */

typedef struct {
    dc_client_t*          client;
    dc_rest_client_t*     rest;
    dc_command_router_t   router;
    dc_snowflake_t        application_id;
    dc_snowflake_t        guild_id;

    /* Timing */
    uint64_t              start_ms;
    uint64_t              last_state_ms;
    uint64_t              ready_ms;

    /* Slash command state */
    int                   slash_registered;

    /* Async task tracking */
    pthread_mutex_t       task_lock;
    pthread_cond_t        task_cv;
    size_t                tasks_inflight;
    int                   async_inited;
    int                   shutting_down;

    /* Optional persistent welcome-hub state (used by showcase_bot). */
    dc_snowflake_t        welcome_channel_id;
    dc_snowflake_t        welcome_message_id;
    uint64_t              welcome_refresh_interval_ms;
    uint64_t              welcome_last_refresh_ms;
    uint64_t              welcome_next_refresh_ms;
    int32_t               welcome_member_count;
    int32_t               welcome_presence_count;
    int                   welcome_counts_valid;
    int                   welcome_refresh_inflight;
    char                  welcome_server_name[64];
} bot_ctx_t;

/* ── Helpers ─────────────────────────────────────────────────────── */

static inline uint64_t bot_now_ms(void) {
    struct timespec ts;
    if (timespec_get(&ts, TIME_UTC) != TIME_UTC)
        return (uint64_t)time(NULL) * 1000u;
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)(ts.tv_nsec / 1000000u);
}

static inline dc_log_level_t bot_parse_log_level(const char* value) {
    if (!value || value[0] == '\0') return DC_LOG_INFO;
    if (value[0] >= '0' && value[0] <= '9') {
        long v = strtol(value, NULL, 10);
        if (v < (long)DC_LOG_ERROR) v = (long)DC_LOG_ERROR;
        if (v > (long)DC_LOG_TRACE) v = (long)DC_LOG_TRACE;
        return (dc_log_level_t)v;
    }
    if (strcasecmp(value, "error") == 0) return DC_LOG_ERROR;
    if (strcasecmp(value, "warn") == 0 || strcasecmp(value, "warning") == 0) return DC_LOG_WARN;
    if (strcasecmp(value, "info") == 0)  return DC_LOG_INFO;
    if (strcasecmp(value, "debug") == 0) return DC_LOG_DEBUG;
    if (strcasecmp(value, "trace") == 0) return DC_LOG_TRACE;
    return DC_LOG_INFO;
}

static inline int bot_parse_snowflake(const char* s, dc_snowflake_t* out) {
    if (!s || s[0] == '\0' || !out) return 0;
    return dc_snowflake_from_string(s, out) == DC_OK;
}

static inline const char* bot_skip_ws(const char* s) {
    if (!s) return "";
    while (*s == ' ' || *s == '\t') s++;
    return s;
}

static inline int bot_next_token(const char** in, char* out, size_t len) {
    if (!in || !out || len == 0) return 0;
    const char* p = bot_skip_ws(*in);
    if (*p == '\0') return 0;
    size_t n = 0;
    while (p[n] && p[n] != ' ' && p[n] != '\t') n++;
    if (n >= len) n = len - 1;
    memcpy(out, p, n);
    out[n] = '\0';
    *in = p + n;
    return 1;
}

/* ── Environment loading ─────────────────────────────────────────── */

/**
 * Builds dotenv search paths relative to __FILE__ (caller's source dir).
 * Returns 1 on success, 0 on failure.
 */
static inline int bot_build_env_paths(const char* src_file,
                                      char* env_path, size_t env_len,
                                      char* env_ex_path, size_t env_ex_len) {
    if (!src_file || !env_path || !env_ex_path) return 0;
    const char* slash = strrchr(src_file, '/');
    if (!slash) return 0;
    size_t dir_len = (size_t)(slash - src_file);
    if (dir_len == 0) return 0;
    int n1 = snprintf(env_path, env_len, "%.*s/.env", (int)dir_len, src_file);
    if (n1 <= 0 || (size_t)n1 >= env_len) return 0;
    int n2 = snprintf(env_ex_path, env_ex_len, "%.*s/.env.ex", (int)dir_len, src_file);
    if (n2 <= 0 || (size_t)n2 >= env_ex_len) return 0;
    return 1;
}

/**
 * Load DISCORD_TOKEN from dotenv files (relative to the caller's __FILE__).
 * Falls back to non-strict mode if file permissions are not private.
 */
static inline dc_status_t bot_load_token(const char* src_file, dc_string_t* token) {
    if (!token) return DC_ERROR_NULL_POINTER;
    char env_path[1024], env_ex_path[1024];
    if (!bot_build_env_paths(src_file, env_path, sizeof(env_path),
                             env_ex_path, sizeof(env_ex_path))) {
        fprintf(stderr, "[config] failed to resolve dotenv paths\n");
        return DC_ERROR_NOT_FOUND;
    }
    const char* paths[] = { env_path, env_ex_path };
    size_t n = sizeof(paths) / sizeof(paths[0]);

    dc_status_t st = dc_env_get_discord_token(paths, n,
                                              DC_ENV_FLAG_REQUIRE_PRIVATE_FILE, token);
    if (st == DC_ERROR_FORBIDDEN) {
        fprintf(stderr, "[config] dotenv perms not private; falling back\n");
        st = dc_env_get_discord_token(paths, n, 0u, token);
    }
    if (st != DC_OK) {
        fprintf(stderr, "[config] DISCORD_TOKEN not found in %s or %s\n",
                env_path, env_ex_path);
    }
    return st;
}

/**
 * Load optional DISCORD_GATEWAY_URL from dotenv.
 */
static inline dc_status_t bot_load_gateway_url(const char* src_file, dc_string_t* url) {
    if (!url) return DC_ERROR_NULL_POINTER;
    char env_path[1024], env_ex_path[1024];
    if (!bot_build_env_paths(src_file, env_path, sizeof(env_path),
                             env_ex_path, sizeof(env_ex_path)))
        return DC_ERROR_NOT_FOUND;
    const char* paths[] = { env_path, env_ex_path };
    return dc_env_get_with_fallback("DISCORD_GATEWAY_URL", paths,
                                    sizeof(paths) / sizeof(paths[0]), 0u, url);
}

/**
 * Load optional DISCORD_GUILD_ID from dotenv.
 */
static inline dc_status_t bot_load_guild_id(const char* src_file, dc_snowflake_t* id) {
    if (!id) return DC_ERROR_NULL_POINTER;
    char env_path[1024], env_ex_path[1024];
    if (!bot_build_env_paths(src_file, env_path, sizeof(env_path),
                             env_ex_path, sizeof(env_ex_path)))
        return DC_ERROR_NOT_FOUND;
    const char* paths[] = { env_path, env_ex_path };
    dc_string_t val;
    if (dc_string_init(&val) != DC_OK) return DC_ERROR_OUT_OF_MEMORY;
    dc_status_t st = dc_env_get_with_fallback("DISCORD_GUILD_ID", paths,
                                               sizeof(paths) / sizeof(paths[0]),
                                               0u, &val);
    if (st == DC_OK && !dc_string_is_empty(&val)) {
        if (!bot_parse_snowflake(dc_string_cstr(&val), id)) st = DC_ERROR_INVALID_PARAM;
    }
    dc_string_free(&val);
    return st;
}

/* ── User agent setup ────────────────────────────────────────────── */

static inline dc_user_agent_t bot_user_agent(void) {
    dc_user_agent_t ua = {
        .name    = BOT_NAME,
        .version = BOT_VERSION,
        .url     = BOT_URL,
        .extra   = NULL
    };
    return ua;
}

/* ── REST client bootstrap ───────────────────────────────────────── */

static inline dc_status_t bot_create_rest(const dc_string_t* token,
                                          const dc_client_config_t* cfg,
                                          dc_rest_client_t** out) {
    if (!token || !cfg || !out) return DC_ERROR_NULL_POINTER;
    dc_user_agent_t ua = bot_user_agent();
    dc_string_t ua_str;
    dc_status_t st = dc_string_init(&ua_str);
    if (st != DC_OK) return st;
    st = dc_http_format_user_agent(&ua, &ua_str);
    if (st != DC_OK) { dc_string_free(&ua_str); return st; }

    dc_rest_client_config_t rcfg;
    memset(&rcfg, 0, sizeof(rcfg));
    rcfg.token       = dc_string_cstr(token);
    rcfg.auth_type   = DC_HTTP_AUTH_BOT;
    rcfg.timeout_ms  = cfg->http_timeout_ms;
    rcfg.max_retries = 1;
    rcfg.user_agent  = dc_string_cstr(&ua_str);

    st = dc_rest_client_create(&rcfg, out);
    dc_string_free(&ua_str);
    return st;
}

/* ── Async task helpers ──────────────────────────────────────────── */

typedef struct {
    bot_ctx_t*  ctx;
    char*       event_name;
    char*       event_data;
} bot_async_task_t;

static inline void bot_async_task_free(bot_async_task_t* t) {
    if (!t) return;
    free(t->event_name);
    free(t->event_data);
    free(t);
}

static inline void* bot_command_worker(void* arg) {
    bot_async_task_t* task = (bot_async_task_t*)arg;
    if (!task || !task->ctx) return NULL;
    bot_ctx_t* ctx = task->ctx;
    if (ctx->client && task->event_name && task->event_data) {
        dc_status_t command_st = dc_command_router_handle_event(
            &ctx->router, ctx->client, task->event_name, task->event_data);
        if (command_st != DC_OK) {
            fprintf(stderr, "[command] handler failed: %s\n",
                    dc_status_string(command_st));
        }
    }
    if (ctx->async_inited) {
        pthread_mutex_lock(&ctx->task_lock);
        if (ctx->tasks_inflight > 0) ctx->tasks_inflight--;
        pthread_cond_signal(&ctx->task_cv);
        pthread_mutex_unlock(&ctx->task_lock);
    }
    bot_async_task_free(task);
    return NULL;
}

static inline void bot_dispatch_async(bot_ctx_t* ctx,
                                      const char* name,
                                      const char* data) {
    if (!ctx || !ctx->client || !name || !data) return;
    if (!ctx->async_inited) {
        dc_status_t command_st = dc_command_router_handle_event(
            &ctx->router, ctx->client, name, data);
        if (command_st != DC_OK) {
            fprintf(stderr, "[command] handler failed: %s\n",
                    dc_status_string(command_st));
        }
        return;
    }
    pthread_mutex_lock(&ctx->task_lock);
    if (ctx->shutting_down) { pthread_mutex_unlock(&ctx->task_lock); return; }
    ctx->tasks_inflight++;
    pthread_mutex_unlock(&ctx->task_lock);

    bot_async_task_t* task = (bot_async_task_t*)calloc((size_t)1, sizeof(*task));
    if (!task) goto dec;
    task->ctx = ctx;
    task->event_name = strdup(name);
    task->event_data = strdup(data);
    if (!task->event_name || !task->event_data) { bot_async_task_free(task); goto dec; }

    pthread_t tid;
    if (pthread_create(&tid, NULL, bot_command_worker, task) != 0) {
        bot_async_task_free(task);
        goto dec_sync;
    }
    pthread_detach(tid);
    return;
dec_sync:
    {
        dc_status_t command_st = dc_command_router_handle_event(
            &ctx->router, ctx->client, name, data);
        if (command_st != DC_OK) {
            fprintf(stderr, "[command] handler failed: %s\n",
                    dc_status_string(command_st));
        }
    }
dec:
    pthread_mutex_lock(&ctx->task_lock);
    if (ctx->tasks_inflight > 0) ctx->tasks_inflight--;
    pthread_cond_signal(&ctx->task_cv);
    pthread_mutex_unlock(&ctx->task_lock);
}

/* ── Context lifecycle ───────────────────────────────────────────── */

static inline int bot_ctx_init_async(bot_ctx_t* ctx) {
    if (pthread_mutex_init(&ctx->task_lock, NULL) != 0) return 0;
    if (pthread_cond_init(&ctx->task_cv, NULL) != 0) {
        pthread_mutex_destroy(&ctx->task_lock);
        return 0;
    }
    ctx->async_inited = 1;
    return 1;
}

static inline void bot_ctx_shutdown_async(bot_ctx_t* ctx) {
    if (!ctx->async_inited) return;
    pthread_mutex_lock(&ctx->task_lock);
    ctx->shutting_down = 1;
    while (ctx->tasks_inflight > 0)
        pthread_cond_wait(&ctx->task_cv, &ctx->task_lock);
    pthread_mutex_unlock(&ctx->task_lock);
    pthread_cond_destroy(&ctx->task_cv);
    pthread_mutex_destroy(&ctx->task_lock);
    ctx->async_inited = 0;
}

#ifdef __cplusplus
}
#endif

#endif /* BOT_CONFIG_H */
