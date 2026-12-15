import FishyDsLib.Status

namespace FishyDsLib.FFI

@[extern "fishyds_ffi_status_from_http"]
opaque statusFromHttp (code : UInt32) : UInt32

@[extern "fishyds_ffi_status_is_recoverable"]
opaque statusIsRecoverable (st : UInt32) : Bool

@[extern "fishyds_ffi_snowflake_compose"]
opaque snowflakeCompose (timestampMs : UInt64) (workerId processId : UInt8) (increment : UInt16) : UInt32 × UInt64

@[extern "fishyds_ffi_snowflake_timestamp"]
opaque snowflakeTimestamp (snow : UInt64) : UInt64

@[extern "fishyds_ffi_snowflake_worker_id"]
opaque snowflakeWorkerId (snow : UInt64) : UInt8

@[extern "fishyds_ffi_snowflake_process_id"]
opaque snowflakeProcessId (snow : UInt64) : UInt8

@[extern "fishyds_ffi_snowflake_increment"]
opaque snowflakeIncrement (snow : UInt64) : UInt16

@[extern "fishyds_ffi_snowflake_from_string"]
opaque snowflakeFromString (s : @& String) : UInt32 × UInt64

@[extern "fishyds_ffi_snowflake_to_string"]
opaque snowflakeToString (snow : UInt64) : String

@[extern "fishyds_ffi_ring_verify_ops"]
opaque ringVerifyOps (minCap rounds : UInt32) : UInt32

@[extern "fishyds_ffi_arena_verify_ops"]
opaque arenaVerifyOps (blockSize allocCount : UInt32) : UInt32

@[extern "fishyds_ffi_slab_verify_ops"]
opaque slabVerifyOps (itemSize capacity : UInt32) : UInt32

@[extern "fishyds_ffi_ratelimit_verify_suite"]
opaque rateLimitVerifySuite : Unit → UInt32

@[extern "fishyds_ffi_gw_close_action"]
opaque gwCloseAction (closeCode : UInt32) (hasSession hasSeq : Bool) : UInt32

@[extern "fishyds_ffi_gw_fsm_verify_lifecycle"]
opaque gwFsmVerifyLifecycle : Unit → UInt32

@[extern "fishyds_ffi_slice_hash_fnv1a"]
opaque sliceHashFnv1a (s : @& String) : UInt64

opaque RateLimitHandlePointed : NonemptyType
def RateLimitHandle : Type := RateLimitHandlePointed.type
instance : Nonempty RateLimitHandle := RateLimitHandlePointed.property

@[extern "fishyds_ffi_rl_create"]
opaque rlCreate (globalLimit globalWinMs invalidLimit invalidWinMs tableCap : UInt32) : IO RateLimitHandle

@[extern "fishyds_ffi_rl_acquire"]
opaque rlAcquire (h : @& RateLimitHandle) (routeHash : UInt64) (isInteraction : Bool) (nowMs : UInt64) :
    IO (UInt32 × UInt64)

@[extern "fishyds_ffi_rl_record"]
opaque rlRecord (h : @& RateLimitHandle) (routeHash bucketHash : UInt64)
    (httpStatus : UInt32) (hasHeaders : Bool) (limit remaining : UInt32)
    (resetAfterMs : UInt64) (isGlobal429 isShared429 : Bool) (nowMs : UInt64) : IO UInt32

opaque GatewayFsmHandlePointed : NonemptyType
def GatewayFsmHandle : Type := GatewayFsmHandlePointed.type
instance : Nonempty GatewayFsmHandle := GatewayFsmHandlePointed.property

@[extern "fishyds_ffi_gw_fsm_create"]
opaque gwFsmCreate : IO GatewayFsmHandle

@[extern "fishyds_ffi_gw_fsm_on_hello"]
opaque gwFsmOnHello (h : @& GatewayFsmHandle) (intervalMs : UInt32) : IO UInt32

@[extern "fishyds_ffi_gw_fsm_on_dispatch"]
opaque gwFsmOnDispatch (h : @& GatewayFsmHandle) (seq : Int64) (isReady isResumed : Bool) : IO Bool

@[extern "fishyds_ffi_gw_fsm_on_heartbeat_tick"]
opaque gwFsmOnHeartbeatTick (h : @& GatewayFsmHandle) : IO UInt32

@[extern "fishyds_ffi_gw_fsm_on_heartbeat_ack"]
opaque gwFsmOnHeartbeatAck (h : @& GatewayFsmHandle) : IO Unit

@[extern "fishyds_ffi_gw_fsm_on_close"]
opaque gwFsmOnClose (h : @& GatewayFsmHandle) (closeCode : UInt32) : IO UInt32

opaque SpscHandlePointed : NonemptyType
def SpscHandle : Type := SpscHandlePointed.type
instance : Nonempty SpscHandle := SpscHandlePointed.property

@[extern "fishyds_ffi_spsc_create"]
opaque spscCreate (minCap : UInt32) : IO SpscHandle

@[extern "fishyds_ffi_spsc_try_push"]
opaque spscTryPush (h : @& SpscHandle) (val : UInt64) : IO Bool

@[extern "fishyds_ffi_spsc_try_pop"]
opaque spscTryPop (h : @& SpscHandle) : IO (Bool × UInt64)

@[extern "fishyds_ffi_spsc_len"]
opaque spscLen (h : @& SpscHandle) : IO UInt32

@[extern "fishyds_ffi_spsc_capacity"]
opaque spscCapacity (h : @& SpscHandle) : IO UInt32

opaque RuntimeHandlePointed : NonemptyType
def RuntimeHandle : Type := RuntimeHandlePointed.type
instance : Nonempty RuntimeHandle := RuntimeHandlePointed.property

@[extern "fishyds_ffi_runtime_hardware_cores"]
opaque runtimeHardwareCores : Unit → UInt32

@[extern "fishyds_ffi_runtime_worker_for_key"]
opaque runtimeWorkerForKey (shardKey : UInt64) (workerCount : UInt32) : UInt32

@[extern "fishyds_ffi_runtime_create"]
opaque runtimeCreate (workerCount queueCap arenaBytes : UInt32) : IO RuntimeHandle

@[extern "fishyds_ffi_runtime_worker_count"]
opaque runtimeWorkerCount (h : @& RuntimeHandle) : IO UInt32

@[extern "fishyds_ffi_runtime_drain"]
opaque runtimeDrain (h : @& RuntimeHandle) : IO UInt32

@[extern "fishyds_ffi_runtime_parallel_dispatch"]
opaque runtimeParallelDispatch (h : @& RuntimeHandle) (taskCount : UInt32) : IO (UInt64 × UInt64)

end FishyDsLib.FFI
