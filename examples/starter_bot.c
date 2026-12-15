/**
 * @file starter_bot.c
 * @brief Clean, modern FishyDsLib v0.2.0 Discord Bot example.
 *
 * Showcases:
 *   - `.env` token loading via `dc_env_*` (copy `examples/.env.example` -> `examples/.env`)
 *   - Multi-core worker pool (`dc_runtime_t`) + per-worker bump arenas
 *   - Non-blocking HTTP/2+3 Async REST reactor (`dc_async_rest_t`) with O(1) rate limits
 *   - Multi-shard zstd-stream Gateway v10 manager (`dc_shard_manager_t`)
 *   - Zero-malloc Components V2 & Modals V2 builder (`dc_ui_t`)
 *
 * Commands (enable Message Content Intent in Discord Developer Portal):
 *   !ping      - Components V2 status card with live Refresh button
 *   !help      - Components V2 command guide
 *   !feedback  - Components V2 card that opens a Modal V2 form (Label, TextInput, RadioGroup, Checkbox)
 */

#include "fishydslib.h"
#include "core/dc_platform.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct {
    dc_runtime_t* runtime;
    dc_async_rest_t* rest;
    char prefix[16];
    uint64_t started_ms;
    uint32_t worker_cores;
} starter_bot_t;

static volatile sig_atomic_t g_running = 1;

static void on_signal(int sig) {
    (void)sig;
    g_running = 0;
}

static void on_rest_done(uint64_t req_id, dc_status_t st,
                         const dc_rest_response_t* resp, void* userdata) {
    (void)userdata;
    if (st != DC_OK || (resp && resp->http.status_code >= 400L)) {
        long code = resp ? resp->http.status_code : 0L;
        fprintf(stderr, "[rest] req #%llu failed (status=%d, http=%ld)\n",
                (unsigned long long)req_id, (int)st, code);
    }
}

static void send_json_async(starter_bot_t* bot, const char* path,
                            dc_slice_t wire_json, uint64_t affinity_key,
                            int is_interaction) {
    dc_rest_request_t req;
    if (dc_rest_request_init(&req) != DC_OK) return;
    (void)dc_rest_request_set_method(&req, DC_HTTP_POST);
    (void)dc_rest_request_set_path(&req, path);
    (void)dc_rest_request_set_body_buffer(&req, wire_json.data, wire_json.len);
    req.body_is_json = 1;
    (void)dc_rest_request_set_interaction(&req, is_interaction);
    (void)dc_async_rest_submit(bot->rest, &req, affinity_key, on_rest_done, bot, NULL);
    dc_rest_request_free(&req);
}

static dc_status_t build_status_card(dc_ui_t* ui, starter_bot_t* bot,
                                     dc_arena_t* arena, int is_interaction_update) {
    uint64_t now_ms = 0;
    (void)dc_platform_now_monotonic_ms(&now_ms);
    uint64_t uptime_sec = (now_ms >= bot->started_ms) ? ((now_ms - bot->started_ms) / 1000ULL) : 0ULL;

    dc_runtime_stats_t stats;
    memset(&stats, 0, sizeof(stats));
    (void)dc_runtime_stats(bot->runtime, &stats);

    char body[256];
    (void)snprintf(body, sizeof(body),
                   "Running on **%u CPU cores** with zero-malloc Components V2.\n"
                   "Uptime: `%llus` | Async tasks completed: `%llu`",
                   bot->worker_cores,
                   (unsigned long long)uptime_sec,
                   (unsigned long long)stats.completed_tasks);

    if (is_interaction_update) {
        dc_ui_begin_interaction_v2(ui, arena, 7, 0); /* 7 = UPDATE_MESSAGE */
    } else {
        dc_ui_begin_message_v2(ui, arena);
    }

    dc_ui_container_begin(ui, 1, 0x5865F2u, 0);
        dc_ui_section_begin(ui);
            dc_ui_text(ui, "## FishyDsLib Starter Bot");
            dc_ui_text(ui, body);
            dc_ui_section_button(ui, DC_BUTTON_STYLE_PRIMARY, "Refresh", "starter:refresh", 0);
        dc_ui_section_end(ui);
        dc_ui_separator(ui, 1, 1);
        dc_ui_action_row_begin(ui);
            dc_ui_button(ui, DC_BUTTON_STYLE_SUCCESS, "Send Feedback", "starter:open_feedback", 0);
            dc_ui_link_button(ui, "Discord API Docs", "https://discord.com/developers/docs/intro", 0);
        dc_ui_action_row_end(ui);
    dc_ui_container_end(ui);

    return dc_ui_status(ui);
}

static void handle_message_create(starter_bot_t* bot, const char* event_data) {
    dc_arena_t arena;
    if (dc_arena_init(&arena, 16384u) != DC_OK) return;

    dc_json_doc_t doc;
    if (dc_json_parse_arena(event_data, strlen(event_data), &arena, &doc) != DC_OK) {
        dc_arena_free(&arena);
        return;
    }

    /* Ignore bot messages */
    yyjson_val* author = NULL;
    if (dc_json_get_object(doc.root, "author", &author) == DC_OK) {
        int is_bot = 0;
        if (dc_json_get_bool(author, "bot", &is_bot) == DC_OK && is_bot) {
            dc_arena_free(&arena);
            return;
        }
    }

    dc_slice_t content = DC_SLICE_EMPTY;
    uint64_t channel_id = 0;
    if (dc_json_get_slice(doc.root, "content", &content) != DC_OK ||
        dc_json_get_snowflake(doc.root, "channel_id", &channel_id) != DC_OK) {
        dc_arena_free(&arena);
        return;
    }

    size_t pfx_len = strlen(bot->prefix);
    if (content.len <= pfx_len || memcmp(content.data, bot->prefix, pfx_len) != 0) {
        dc_arena_free(&arena);
        return;
    }

    dc_slice_t cmd = dc_slice_from_buf(content.data + pfx_len, content.len - pfx_len);
    char chan_buf[32];
    char path[96];
    if (dc_snowflake_to_cstr(channel_id, chan_buf, sizeof(chan_buf)) != DC_OK) {
        dc_arena_free(&arena);
        return;
    }
    (void)snprintf(path, sizeof(path), "/channels/%s/messages", chan_buf);

    dc_ui_t ui;
    dc_slice_t wire = DC_SLICE_EMPTY;

    if (dc_slice_eq(cmd, DC_SLICE_LIT("ping"))) {
        if (build_status_card(&ui, bot, &arena, 0) == DC_OK &&
            dc_ui_finish(&ui, &wire) == DC_OK) {
            send_json_async(bot, path, wire, channel_id, 0);
        }
    } else if (dc_slice_eq(cmd, DC_SLICE_LIT("help"))) {
        char help_body[256];
        (void)snprintf(help_body, sizeof(help_body),
                       "`%sping` — Live multi-core status card with interactive Refresh button\n"
                       "`%sfeedback` — Components V2 card with a Modal V2 form\n"
                       "`%shelp` — Show this message",
                       bot->prefix, bot->prefix, bot->prefix);

        dc_ui_begin_message_v2(&ui, &arena);
        dc_ui_container_begin(&ui, 1, 0x57F287u, 0);
            dc_ui_text(&ui, "## Available Commands");
            dc_ui_separator(&ui, 1, 1);
            dc_ui_text(&ui, help_body);
        dc_ui_container_end(&ui);
        if (dc_ui_finish(&ui, &wire) == DC_OK) {
            send_json_async(bot, path, wire, channel_id, 0);
        }
    } else if (dc_slice_eq(cmd, DC_SLICE_LIT("feedback"))) {
        dc_ui_begin_message_v2(&ui, &arena);
        dc_ui_container_begin(&ui, 1, 0xFEE75Cu, 0);
            dc_ui_section_begin(&ui);
                dc_ui_text(&ui, "## Share Feedback");
                dc_ui_text(&ui, "Click the button to test Discord's Modal V2 inputs.");
                dc_ui_section_button(&ui, DC_BUTTON_STYLE_PRIMARY, "Open Form", "starter:open_feedback", 0);
            dc_ui_section_end(&ui);
        dc_ui_container_end(&ui);
        if (dc_ui_finish(&ui, &wire) == DC_OK) {
            send_json_async(bot, path, wire, channel_id, 0);
        }
    }

    dc_arena_free(&arena);
}

static void handle_interaction_create(starter_bot_t* bot, const char* event_data) {
    dc_arena_t arena;
    if (dc_arena_init(&arena, 16384u) != DC_OK) return;

    dc_json_doc_t doc;
    if (dc_json_parse_arena(event_data, strlen(event_data), &arena, &doc) != DC_OK) {
        dc_arena_free(&arena);
        return;
    }

    uint64_t interaction_id = 0;
    int64_t interaction_type = 0;
    dc_slice_t token = DC_SLICE_EMPTY;
    yyjson_val* data = NULL;
    if (dc_json_get_snowflake(doc.root, "id", &interaction_id) != DC_OK ||
        dc_json_get_int64(doc.root, "type", &interaction_type) != DC_OK ||
        dc_json_get_slice(doc.root, "token", &token) != DC_OK ||
        dc_json_get_object(doc.root, "data", &data) != DC_OK) {
        dc_arena_free(&arena);
        return;
    }

    dc_slice_t custom_id = DC_SLICE_EMPTY;
    if (dc_json_get_slice(data, "custom_id", &custom_id) != DC_OK) {
        dc_arena_free(&arena);
        return;
    }

    char id_buf[32];
    char path[512];
    if (dc_snowflake_to_cstr(interaction_id, id_buf, sizeof(id_buf)) != DC_OK) {
        dc_arena_free(&arena);
        return;
    }
    (void)snprintf(path, sizeof(path), "/interactions/%s/%.*s/callback",
                   id_buf, (int)token.len, token.data);

    dc_ui_t ui;
    dc_slice_t wire = DC_SLICE_EMPTY;

    if (interaction_type == 3 && dc_slice_eq(custom_id, DC_SLICE_LIT("starter:refresh"))) {
        if (build_status_card(&ui, bot, &arena, 1) == DC_OK &&
            dc_ui_finish(&ui, &wire) == DC_OK) {
            send_json_async(bot, path, wire, interaction_id, 1);
        }
    } else if (interaction_type == 3 && dc_slice_eq(custom_id, DC_SLICE_LIT("starter:open_feedback"))) {
        dc_ui_begin_modal(&ui, &arena, "starter:feedback_modal", "FishyDsLib Feedback");
        dc_ui_label_begin(&ui, "Comments", "How does the bot feel?");
            dc_ui_text_input(&ui, "fb:notes", DC_TEXT_INPUT_STYLE_PARAGRAPH,
                             "Write a short note...", NULL, 1, 500, 1);
        dc_ui_label_end(&ui);
        dc_ui_label_begin(&ui, "Speed Rating", NULL);
            dc_ui_radio_group_begin(&ui, "fb:rating", 1);
                dc_ui_choice_option(&ui, "Blazing Fast", "fast", NULL, 1);
                dc_ui_choice_option(&ui, "Solid", "solid", NULL, 0);
            dc_ui_radio_group_end(&ui);
        dc_ui_label_end(&ui);
        dc_ui_label_begin(&ui, "Public", NULL);
            dc_ui_checkbox(&ui, "fb:public", 1);
        dc_ui_label_end(&ui);
        if (dc_ui_finish(&ui, &wire) == DC_OK) {
            send_json_async(bot, path, wire, interaction_id, 1);
        }
    } else if (interaction_type == 5 && dc_slice_eq(custom_id, DC_SLICE_LIT("starter:feedback_modal"))) {
        dc_ui_begin_interaction_v2(&ui, &arena, 4, 1); /* 4 = CHANNEL_MESSAGE_WITH_SOURCE, ephemeral */
        dc_ui_container_begin(&ui, 1, 0x57F287u, 0);
            dc_ui_text(&ui, "## Thanks for your feedback!");
            dc_ui_text(&ui, "Your Modal V2 submission was received.");
        dc_ui_container_end(&ui);
        if (dc_ui_finish(&ui, &wire) == DC_OK) {
            send_json_async(bot, path, wire, interaction_id, 1);
        }
    }

    dc_arena_free(&arena);
}

static void on_shard_event(uint32_t shard_id, const char* event_name,
                           const char* event_data, void* user_data) {
    starter_bot_t* bot = (starter_bot_t*)user_data;
    if (!bot || !event_name || !event_data) return;

    if (strcmp(event_name, "READY") == 0) {
        printf("[shard %u] Bot is online! Try '%sping', '%shelp', or '%sfeedback'.\n",
               shard_id, bot->prefix, bot->prefix, bot->prefix);
        fflush(stdout);
    } else if (strcmp(event_name, "MESSAGE_CREATE") == 0) {
        handle_message_create(bot, event_data);
    } else if (strcmp(event_name, "INTERACTION_CREATE") == 0) {
        handle_interaction_create(bot, event_data);
    }
}

static const char* gateway_state_name(dc_gateway_state_t state) {
    switch (state) {
        case DC_GATEWAY_DISCONNECTED: return "DISCONNECTED";
        case DC_GATEWAY_CONNECTING:   return "CONNECTING";
        case DC_GATEWAY_CONNECTED:    return "CONNECTED";
        case DC_GATEWAY_IDENTIFYING:  return "IDENTIFYING";
        case DC_GATEWAY_READY:        return "READY";
        case DC_GATEWAY_RECONNECTING: return "RECONNECTING";
        case DC_GATEWAY_RESUMING:     return "RESUMING";
        default:                      return "UNKNOWN";
    }
}

static void on_shard_state(uint32_t shard_id, dc_gateway_state_t state, void* user_data) {
    (void)user_data;
    printf("[shard %u] gateway state -> %s\n", shard_id, gateway_state_name(state));
    fflush(stdout);
}

static uint32_t load_env_u32(const char* key, uint32_t fallback) {
    dc_string_t val;
    if (dc_string_init(&val) != DC_OK) return fallback;
    uint32_t result = fallback;
    if (dc_env_get_process(key, &val) == DC_OK) {
        unsigned long parsed = strtoul(dc_string_cstr(&val), NULL, 10);
        if (parsed <= 128UL) result = (uint32_t)parsed;
    }
    dc_string_free(&val);
    return result;
}

int main(void) {
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    /* Load `.env` from examples/.env or repo root `.env` if present */
    (void)dc_env_load_dotenv("examples/.env", 0u, NULL);
    (void)dc_env_load_dotenv(NULL, 0u, NULL);

    dc_string_t token;
    if (dc_string_init(&token) != DC_OK) return 1;

    static const char* kEnvPaths[] = { "examples/.env", ".env" };
    if (dc_env_get_discord_token(kEnvPaths, 2u, 0u, &token) != DC_OK ||
        strcmp(dc_string_cstr(&token), "your_discord_bot_token_here") == 0) {
        fprintf(stderr,
                "Missing DISCORD_TOKEN.\n"
                "Copy `examples/.env.example` to `examples/.env` and set DISCORD_TOKEN.\n");
        dc_env_secure_clear_string(&token);
        dc_string_free(&token);
        return 1;
    }

    starter_bot_t bot;
    memset(&bot, 0, sizeof(bot));
    (void)dc_platform_now_monotonic_ms(&bot.started_ms);

    dc_string_t prefix_str;
    if (dc_string_init(&prefix_str) == DC_OK &&
        dc_env_get_process("DISCORD_PREFIX", &prefix_str) == DC_OK &&
        dc_string_length(&prefix_str) > 0u &&
        dc_string_length(&prefix_str) < sizeof(bot.prefix)) {
        memcpy(bot.prefix, dc_string_cstr(&prefix_str), dc_string_length(&prefix_str) + 1u);
    } else {
        memcpy(bot.prefix, "!", 2u);
    }
    dc_string_free(&prefix_str);

    uint32_t shard_count = load_env_u32("DISCORD_SHARD_COUNT", 1u);
    if (shard_count == 0u) shard_count = 1u;
    uint32_t worker_count = load_env_u32("DISCORD_WORKERS", 0u);

    /* 1. Start multi-core worker runtime */
    dc_runtime_config_t rt_cfg;
    memset(&rt_cfg, 0, sizeof(rt_cfg));
    rt_cfg.worker_count = worker_count; /* 0 = auto-detect all hardware CPU cores */
    if (dc_runtime_create(&rt_cfg, &bot.runtime) != DC_OK) {
        fprintf(stderr, "Failed to create multi-core runtime.\n");
        dc_env_secure_clear_string(&token);
        dc_string_free(&token);
        return 1;
    }
    bot.worker_cores = dc_runtime_worker_count(bot.runtime);

    /* 2. Start non-blocking HTTP/2 Async REST reactor */
    dc_async_rest_config_t rest_cfg;
    memset(&rest_cfg, 0, sizeof(rest_cfg));
    rest_cfg.token = dc_string_cstr(&token);
    rest_cfg.auth_type = DC_HTTP_AUTH_BOT;
    rest_cfg.enable_http2 = 1;
    rest_cfg.callback_runtime = bot.runtime;
    if (dc_async_rest_create(&rest_cfg, &bot.rest) != DC_OK) {
        fprintf(stderr, "Failed to create async REST client.\n");
        dc_runtime_free(bot.runtime);
        dc_env_secure_clear_string(&token);
        dc_string_free(&token);
        return 1;
    }

    /* 3. Start multi-shard Gateway manager with off-thread event dispatch */
    dc_shard_manager_config_t gw_cfg;
    memset(&gw_cfg, 0, sizeof(gw_cfg));
    gw_cfg.token = dc_string_cstr(&token);
    gw_cfg.intents = DC_INTENT_GUILDS | DC_INTENT_GUILD_MESSAGES | DC_INTENT_MESSAGE_CONTENT;
    gw_cfg.shard_count = shard_count;
    gw_cfg.max_concurrency = 1u;
#if defined(DC_HAS_ZSTD)
    gw_cfg.compress_mode = DC_GATEWAY_COMPRESS_ZSTD_STREAM;
#else
    gw_cfg.compress_mode = DC_GATEWAY_COMPRESS_ZLIB_STREAM;
#endif
    gw_cfg.event_callback = on_shard_event;
    gw_cfg.state_callback = on_shard_state;
    gw_cfg.user_data = &bot;

    dc_shard_manager_t* shards = NULL;
    if (dc_shard_manager_create(&gw_cfg, &shards) != DC_OK) {
        fprintf(stderr, "Failed to create gateway shard manager.\n");
        dc_async_rest_free(bot.rest);
        dc_runtime_free(bot.runtime);
        dc_env_secure_clear_string(&token);
        dc_string_free(&token);
        return 1;
    }
    (void)dc_shard_manager_set_runtime(shards, bot.runtime);
    (void)dc_shard_manager_start(shards);

    printf("Starting FishyDsLib Starter Bot (%u shard(s), %u worker core(s), prefix '%s')...\n",
           shard_count, bot.worker_cores, bot.prefix);
    fflush(stdout);

    while (g_running) {
        (void)dc_shard_manager_process(shards, 50u);
    }

    printf("\nShutting down cleanly...\n");
    (void)dc_shard_manager_stop(shards);
    dc_shard_manager_free(shards);
    (void)dc_runtime_drain(bot.runtime);
    dc_async_rest_free(bot.rest);
    dc_runtime_free(bot.runtime);
    dc_env_secure_clear_string(&token);
    dc_string_free(&token);
    return 0;
}
