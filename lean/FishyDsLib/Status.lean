namespace FishyDsLib

/-- Formal specification of `dc_status_t` error codes matching `core/dc_status.h`. -/
inductive Status where
  | ok
  | invalidParam
  | nullPointer
  | outOfMemory
  | bufferTooSmall
  | invalidFormat
  | parseError
  | network
  | http
  | websocket
  | json
  | rateLimited
  | unauthorized
  | forbidden
  | notFound
  | timeout
  | notImplemented
  | unknown
  | badRequest
  | notModified
  | methodNotAllowed
  | conflict
  | unavailable
  | server
  | invalidState
  | tryAgain
  deriving DecidableEq, Repr, BEq

def Status.toUInt32 : Status → UInt32
  | .ok => 0
  | .invalidParam => 1
  | .nullPointer => 2
  | .outOfMemory => 3
  | .bufferTooSmall => 4
  | .invalidFormat => 5
  | .parseError => 6
  | .network => 7
  | .http => 8
  | .websocket => 9
  | .json => 10
  | .rateLimited => 11
  | .unauthorized => 12
  | .forbidden => 13
  | .notFound => 14
  | .timeout => 15
  | .notImplemented => 16
  | .unknown => 17
  | .badRequest => 18
  | .notModified => 19
  | .methodNotAllowed => 20
  | .conflict => 21
  | .unavailable => 22
  | .server => 23
  | .invalidState => 24
  | .tryAgain => 25

def Status.ofUInt32 : UInt32 → Status
  | 0 => .ok
  | 1 => .invalidParam
  | 2 => .nullPointer
  | 3 => .outOfMemory
  | 4 => .bufferTooSmall
  | 5 => .invalidFormat
  | 6 => .parseError
  | 7 => .network
  | 8 => .http
  | 9 => .websocket
  | 10 => .json
  | 11 => .rateLimited
  | 12 => .unauthorized
  | 13 => .forbidden
  | 14 => .notFound
  | 15 => .timeout
  | 16 => .notImplemented
  | 17 => .unknown
  | 18 => .badRequest
  | 19 => .notModified
  | 20 => .methodNotAllowed
  | 21 => .conflict
  | 22 => .unavailable
  | 23 => .server
  | 24 => .invalidState
  | 25 => .tryAgain
  | _ => .unknown

theorem Status.ofUInt32_toUInt32 (s : Status) : Status.ofUInt32 (Status.toUInt32 s) = s := by
  cases s <;> rfl

/-- HTTP status code mapping specification (Discord API v10). -/
def Status.fromHttp (code : Nat) : Status :=
  if 200 ≤ code ∧ code < 300 then .ok
  else if code = 304 then .notModified
  else if code = 400 then .badRequest
  else if code = 401 then .unauthorized
  else if code = 403 then .forbidden
  else if code = 404 then .notFound
  else if code = 405 then .methodNotAllowed
  else if code = 409 then .conflict
  else if code = 429 then .rateLimited
  else if code = 502 ∨ code = 503 then .unavailable
  else if 500 ≤ code ∧ code < 600 then .server
  else .http

def Status.isRecoverable : Status → Bool
  | .rateLimited | .timeout | .network | .unavailable | .server | .tryAgain => true
  | _ => false

theorem Status.fromHttp_2xx_ok (code : Nat) (h1 : 200 ≤ code) (h2 : code < 300) :
    Status.fromHttp code = .ok := by
  simp [Status.fromHttp, h1, h2]

theorem Status.fromHttp_429_recoverable :
    Status.isRecoverable (Status.fromHttp 429) = true := by
  decide

theorem Status.fromHttp_401_not_recoverable :
    Status.isRecoverable (Status.fromHttp 401) = false := by
  decide

end FishyDsLib
