#ifndef DC_GATEWAY_FSM_H
#define DC_GATEWAY_FSM_H

/**
 * @file dc_gateway_fsm.h
 * @brief Pure, deterministic Discord Gateway API v10 state machine (Lean 4 verified).
 */

#include <stdint.h>
#include "gw/dc_gateway.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    DC_GW_ACTION_NONE = 0,
    DC_GW_ACTION_SEND_IDENTIFY = 1,
    DC_GW_ACTION_SEND_RESUME = 2,
    DC_GW_ACTION_SEND_HEARTBEAT = 3,
    DC_GW_ACTION_RECONNECT_RESUME = 4,
    DC_GW_ACTION_RECONNECT_IDENTIFY = 5,
    DC_GW_ACTION_FATAL_STOP = 6
} dc_gw_fsm_action_t;

typedef struct {
    dc_gateway_state_t state;
    uint32_t heartbeat_interval_ms;
    int awaiting_heartbeat_ack;
    int has_session;
    int has_seq;
    int64_t last_seq;
    int fatal_stopped;
    int last_close_code;
} dc_gw_fsm_t;

void dc_gw_fsm_init(dc_gw_fsm_t* fsm);

/**
 * @brief Handle Gateway OP 10 (HELLO).
 * Returns DC_GW_ACTION_SEND_RESUME iff session & sequence are valid, else DC_GW_ACTION_SEND_IDENTIFY.
 */
dc_gw_fsm_action_t dc_gw_fsm_on_hello(dc_gw_fsm_t* fsm, uint32_t heartbeat_interval_ms);

/**
 * @brief Handle Gateway OP 0 (DISPATCH).
 * @param seq Dispatch sequence number
 * @param is_ready Non-zero if event is READY
 * @param is_resumed Non-zero if event is RESUMED
 * @return 1 if dispatch is fresh and accepted (seq strictly increased), 0 if duplicate/ignored.
 */
int dc_gw_fsm_on_dispatch(dc_gw_fsm_t* fsm, int64_t seq, int is_ready, int is_resumed);

/**
 * @brief Handle periodic heartbeat timer tick.
 * Detects zombie connections (no ACK before next beat) and requests reconnect.
 */
dc_gw_fsm_action_t dc_gw_fsm_on_heartbeat_tick(dc_gw_fsm_t* fsm);

/**
 * @brief Handle Gateway OP 11 (HEARTBEAT_ACK).
 */
void dc_gw_fsm_on_heartbeat_ack(dc_gw_fsm_t* fsm);

/**
 * @brief Handle Gateway OP 7 (RECONNECT).
 */
dc_gw_fsm_action_t dc_gw_fsm_on_reconnect(dc_gw_fsm_t* fsm);

/**
 * @brief Handle Gateway OP 9 (INVALID_SESSION).
 */
dc_gw_fsm_action_t dc_gw_fsm_on_invalid_session(dc_gw_fsm_t* fsm, int resumable);

/**
 * @brief Handle WebSocket close event with Discord close code (e.g., 4000..4014).
 */
dc_gw_fsm_action_t dc_gw_fsm_on_close(dc_gw_fsm_t* fsm, int close_code);

#ifdef __cplusplus
}
#endif

#endif /* DC_GATEWAY_FSM_H */
