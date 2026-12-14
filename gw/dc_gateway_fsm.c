/**
 * @file dc_gateway_fsm.c
 * @brief Pure Discord Gateway API v10 state machine implementation.
 */

#include "dc_gateway_fsm.h"
#include <string.h>

static void dc_gw_fsm_clear_session(dc_gw_fsm_t* fsm) {
    fsm->has_session = 0;
    fsm->has_seq = 0;
    fsm->last_seq = 0;
}

static int dc_gw_fsm_is_fatal_close(int code) {
    switch (code) {
        case DC_GATEWAY_CLOSE_AUTHENTICATION_FAILED: /* 4004 */
        case DC_GATEWAY_CLOSE_INVALID_SHARD:         /* 4010 */
        case DC_GATEWAY_CLOSE_SHARDING_REQUIRED:     /* 4011 */
        case DC_GATEWAY_CLOSE_INVALID_API_VERSION:   /* 4012 */
        case DC_GATEWAY_CLOSE_INVALID_INTENTS:       /* 4013 */
        case DC_GATEWAY_CLOSE_DISALLOWED_INTENTS:    /* 4014 */
            return 1;
        default:
            return 0;
    }
}

static int dc_gw_fsm_requires_fresh_session(int code) {
    return (code == DC_GATEWAY_CLOSE_INVALID_SEQ ||
            code == DC_GATEWAY_CLOSE_SESSION_TIMED_OUT);
}

void dc_gw_fsm_init(dc_gw_fsm_t* fsm) {
    if (!fsm) return;
    memset(fsm, 0, sizeof(*fsm));
    fsm->state = DC_GATEWAY_DISCONNECTED;
}

dc_gw_fsm_action_t dc_gw_fsm_on_hello(dc_gw_fsm_t* fsm, uint32_t heartbeat_interval_ms) {
    if (!fsm) return DC_GW_ACTION_NONE;
    if (fsm->fatal_stopped) return DC_GW_ACTION_FATAL_STOP;

    fsm->heartbeat_interval_ms = heartbeat_interval_ms;
    fsm->awaiting_heartbeat_ack = 0;

    if (fsm->has_session && fsm->has_seq) {
        fsm->state = DC_GATEWAY_RESUMING;
        return DC_GW_ACTION_SEND_RESUME;
    }
    fsm->state = DC_GATEWAY_IDENTIFYING;
    return DC_GW_ACTION_SEND_IDENTIFY;
}

int dc_gw_fsm_on_dispatch(dc_gw_fsm_t* fsm, int64_t seq, int is_ready, int is_resumed) {
    if (!fsm || fsm->fatal_stopped) return 0;

    if (fsm->has_seq && seq <= fsm->last_seq) {
        return 0; /* Duplicate or out-of-order dispatch dropped */
    }
    fsm->has_seq = 1;
    fsm->last_seq = seq;

    if (is_ready) {
        fsm->has_session = 1;
        fsm->state = DC_GATEWAY_READY;
    } else if (is_resumed) {
        fsm->state = DC_GATEWAY_READY;
    }
    return 1;
}

dc_gw_fsm_action_t dc_gw_fsm_on_heartbeat_tick(dc_gw_fsm_t* fsm) {
    if (!fsm) return DC_GW_ACTION_NONE;
    if (fsm->fatal_stopped) return DC_GW_ACTION_FATAL_STOP;

    if (fsm->awaiting_heartbeat_ack) {
        /* Zombie connection detected: previous heartbeat was never ACKed */
        fsm->state = DC_GATEWAY_RECONNECTING;
        fsm->awaiting_heartbeat_ack = 0;
        return (fsm->has_session && fsm->has_seq)
                   ? DC_GW_ACTION_RECONNECT_RESUME
                   : DC_GW_ACTION_RECONNECT_IDENTIFY;
    }
    fsm->awaiting_heartbeat_ack = 1;
    return DC_GW_ACTION_SEND_HEARTBEAT;
}

void dc_gw_fsm_on_heartbeat_ack(dc_gw_fsm_t* fsm) {
    if (!fsm) return;
    fsm->awaiting_heartbeat_ack = 0;
}

dc_gw_fsm_action_t dc_gw_fsm_on_reconnect(dc_gw_fsm_t* fsm) {
    if (!fsm) return DC_GW_ACTION_NONE;
    if (fsm->fatal_stopped) return DC_GW_ACTION_FATAL_STOP;

    fsm->state = DC_GATEWAY_RECONNECTING;
    fsm->awaiting_heartbeat_ack = 0;
    return (fsm->has_session && fsm->has_seq)
               ? DC_GW_ACTION_RECONNECT_RESUME
               : DC_GW_ACTION_RECONNECT_IDENTIFY;
}

dc_gw_fsm_action_t dc_gw_fsm_on_invalid_session(dc_gw_fsm_t* fsm, int resumable) {
    if (!fsm) return DC_GW_ACTION_NONE;
    if (fsm->fatal_stopped) return DC_GW_ACTION_FATAL_STOP;

    fsm->state = DC_GATEWAY_RECONNECTING;
    fsm->awaiting_heartbeat_ack = 0;
    if (resumable && fsm->has_session && fsm->has_seq) {
        return DC_GW_ACTION_RECONNECT_RESUME;
    }
    dc_gw_fsm_clear_session(fsm);
    return DC_GW_ACTION_RECONNECT_IDENTIFY;
}

dc_gw_fsm_action_t dc_gw_fsm_on_close(dc_gw_fsm_t* fsm, int close_code) {
    if (!fsm) return DC_GW_ACTION_NONE;
    fsm->last_close_code = close_code;
    fsm->awaiting_heartbeat_ack = 0;

    if (dc_gw_fsm_is_fatal_close(close_code)) {
        dc_gw_fsm_clear_session(fsm);
        fsm->state = DC_GATEWAY_DISCONNECTED;
        fsm->fatal_stopped = 1;
        return DC_GW_ACTION_FATAL_STOP;
    }

    if (dc_gw_fsm_requires_fresh_session(close_code)) {
        dc_gw_fsm_clear_session(fsm);
    }

    fsm->state = DC_GATEWAY_RECONNECTING;
    return (fsm->has_session && fsm->has_seq)
               ? DC_GW_ACTION_RECONNECT_RESUME
               : DC_GW_ACTION_RECONNECT_IDENTIFY;
}
