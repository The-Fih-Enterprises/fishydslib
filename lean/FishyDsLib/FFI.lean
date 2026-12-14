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

@[extern "fishyds_ffi_ratelimit_verify_suite"]
opaque rateLimitVerifySuite : Unit → UInt32

@[extern "fishyds_ffi_gw_close_action"]
opaque gwCloseAction (closeCode : UInt32) (hasSession hasSeq : Bool) : UInt32

@[extern "fishyds_ffi_gw_fsm_verify_lifecycle"]
opaque gwFsmVerifyLifecycle : Unit → UInt32

end FishyDsLib.FFI
