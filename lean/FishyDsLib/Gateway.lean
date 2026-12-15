import FishyDsLib.GatewayFsm
import FishyDsLib.FFI

namespace FishyDsLib.Discord

def GwAction.ofUInt32 : UInt32 → GwAction
  | 1 => .sendIdentify
  | 2 => .sendResume
  | 3 => .sendHeartbeat
  | 4 => .reconnectResume
  | 5 => .reconnectIdentify
  | 6 => .fatalStop
  | _ => .none

/-- Live Discord Gateway v10 session FSM backed by our GC-finalized C `dc_gw_fsm_t`. -/
structure GatewaySession where
  handle : FFI.GatewayFsmHandle

def GatewaySession.create : IO GatewaySession := do
  let h ← FFI.gwFsmCreate
  pure ⟨h⟩

def GatewaySession.onHello (s : GatewaySession) (intervalMs : UInt32) : IO GwAction := do
  let a ← FFI.gwFsmOnHello s.handle intervalMs
  pure (GwAction.ofUInt32 a)

def GatewaySession.onDispatch (s : GatewaySession) (seq : Int64) (isReady isResumed : Bool) : IO Bool :=
  FFI.gwFsmOnDispatch s.handle seq isReady isResumed

def GatewaySession.onHeartbeatTick (s : GatewaySession) : IO GwAction := do
  let a ← FFI.gwFsmOnHeartbeatTick s.handle
  pure (GwAction.ofUInt32 a)

def GatewaySession.onHeartbeatAck (s : GatewaySession) : IO Unit :=
  FFI.gwFsmOnHeartbeatAck s.handle

def GatewaySession.onClose (s : GatewaySession) (closeCode : UInt32) : IO GwAction := do
  let a ← FFI.gwFsmOnClose s.handle closeCode
  pure (GwAction.ofUInt32 a)

end FishyDsLib.Discord
