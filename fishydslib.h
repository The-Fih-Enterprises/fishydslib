#ifndef FISHYDSLIB_H
#define FISHYDSLIB_H

/**
 * @file fishydslib.h
 * @brief Single-include umbrella header for the FishyDsLib v0.2.0 Discord API v10 library.
 *
 * Gives bot developers one clean `#include "fishydslib.h"` covering:
 *   - Core primitives (status, alloc, arena, slab, ring, slice, snowflake, string, env, spsc, runtime)
 *   - Arena-backed JSON (dc_json.h — hides yyjson implementation details)
 *   - Async HTTP/2+3 REST reactor, O(1) rate limits, and multipart uploads
 *   - Zstd-stream Multi-Shard Gateway v10 & formally verified FSM
 *   - Zero-malloc Components V2 & Modals V2 Wire Builder (dc_ui.h)
 */

#include "core/dc_status.h"
#include "core/dc_alloc.h"
#include "core/dc_arena.h"
#include "core/dc_ring.h"
#include "core/dc_slab.h"
#include "core/dc_slice.h"
#include "core/dc_snowflake.h"
#include "core/dc_string.h"
#include "core/dc_format.h"
#include "core/dc_env.h"
#include "core/dc_log.h"
#include "core/dc_spsc.h"
#include "core/dc_runtime.h"

#include "json/dc_json.h"

#include "http/dc_http.h"
#include "http/dc_http_pool.h"
#include "http/dc_ratelimit.h"
#include "http/dc_multipart.h"
#include "http/dc_rest.h"
#include "http/dc_async_rest.h"

#include "gw/dc_gateway.h"
#include "gw/dc_gateway_fsm.h"
#include "gw/dc_shard_manager.h"

#include "client/dc_ui.h"

#endif /* FISHYDSLIB_H */
