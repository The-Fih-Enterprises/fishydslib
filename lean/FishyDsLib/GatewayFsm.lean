namespace FishyDsLib

/-- Discord Gateway v10 connection state matching `gw/dc_gateway.h`. -/
inductive GwState where
  | disconnected
  | connecting
  | connected
  | identifying
  | ready
  | resuming
  | reconnecting
  deriving DecidableEq, Repr, BEq

/-- Deterministic action emitted by the pure Gateway FSM (`gw/dc_gateway_fsm.h`). -/
inductive GwAction where
  | none
  | sendIdentify
  | sendResume
  | sendHeartbeat
  | reconnectResume
  | reconnectIdentify
  | fatalStop
  deriving DecidableEq, Repr, BEq

def GwAction.toUInt32 : GwAction → UInt32
  | .none => 0
  | .sendIdentify => 1
  | .sendResume => 2
  | .sendHeartbeat => 3
  | .reconnectResume => 4
  | .reconnectIdentify => 5
  | .fatalStop => 6

/-- Discord API v10 Gateway fatal close codes (must NEVER auto-reconnect). -/
def isFatalCloseCode (code : Nat) : Bool :=
  code == 4004 || code == 4010 || code == 4011 ||
  code == 4012 || code == 4013 || code == 4014

/-- Discord API v10 Gateway close codes that invalidate the session (must re-Identify). -/
def requiresFreshSession (code : Nat) : Bool :=
  code == 4007 || code == 4009

structure GwFsmState where
  state            : GwState
  heartbeatMs      : Nat
  awaitingAck      : Bool
  hasSession       : Bool
  hasSeq           : Bool
  lastSeq          : Int
  fatalStopped     : Bool
  deriving DecidableEq, Repr

def GwFsmState.init : GwFsmState :=
  { state := .disconnected
    heartbeatMs := 0
    awaitingAck := false
    hasSession := false
    hasSeq := false
    lastSeq := 0
    fatalStopped := false }

def GwFsmState.clearSession (s : GwFsmState) : GwFsmState :=
  { s with hasSession := false, hasSeq := false, lastSeq := 0 }

def GwFsmState.onHello (s : GwFsmState) (intervalMs : Nat) : GwAction × GwFsmState :=
  if s.fatalStopped then
    (.fatalStop, s)
  else if s.hasSession && s.hasSeq then
    (.sendResume, { s with heartbeatMs := intervalMs, awaitingAck := false, state := .resuming })
  else
    (.sendIdentify, { s with heartbeatMs := intervalMs, awaitingAck := false, state := .identifying })

def GwFsmState.onDispatch (s : GwFsmState) (seq : Int) (isReady isResumed : Bool) :
    Bool × GwFsmState :=
  if s.fatalStopped then
    (false, s)
  else if s.hasSeq && seq ≤ s.lastSeq then
    (false, s)
  else
    let s1 := { s with hasSeq := true, lastSeq := seq }
    let s2 :=
      if isReady then { s1 with hasSession := true, state := .ready }
      else if isResumed then { s1 with state := .ready }
      else s1
    (true, s2)

def GwFsmState.onHeartbeatTick (s : GwFsmState) : GwAction × GwFsmState :=
  if s.fatalStopped then
    (.fatalStop, s)
  else if s.awaitingAck then
    let act := if s.hasSession && s.hasSeq then .reconnectResume else .reconnectIdentify
    (act, { s with state := .reconnecting, awaitingAck := false })
  else
    (.sendHeartbeat, { s with awaitingAck := true })

def GwFsmState.onClose (s : GwFsmState) (code : Nat) : GwAction × GwFsmState :=
  if isFatalCloseCode code then
    (.fatalStop, { s.clearSession with state := .disconnected, awaitingAck := false, fatalStopped := true })
  else
    let s1 := if requiresFreshSession code then s.clearSession else s
    let act := if s1.hasSession && s1.hasSeq then .reconnectResume else .reconnectIdentify
    (act, { s1 with state := .reconnecting, awaitingAck := false })

/-- Theorem 1: Any fatal close code (4004, 4010..4014) terminates permanently and wipes session state. -/
theorem fatal_close_stops_and_clears (s : GwFsmState) (code : Nat)
    (hfatal : isFatalCloseCode code = true) :
    let (act, s') := s.onClose code
    act = .fatalStop ∧ s'.fatalStopped = true ∧ s'.hasSession = false ∧ s'.hasSeq = false := by
  unfold GwFsmState.onClose GwFsmState.clearSession
  simp [hfatal]

/-- Theorem 2: Close codes 4007 (Invalid Seq) and 4009 (Session Timed Out) always force fresh IDENTIFY. -/
theorem session_invalidating_close_forces_identify (s : GwFsmState) (code : Nat)
    (hfresh : requiresFreshSession code = true) :
    let (act, s') := s.onClose code
    act = .reconnectIdentify ∧ s'.hasSession = false ∧ s'.hasSeq = false := by
  have hnotfatal : isFatalCloseCode code = false := by
    simp [requiresFreshSession] at hfresh
    rcases hfresh with rfl | rfl <;> rfl
  unfold GwFsmState.onClose GwFsmState.clearSession
  simp [hnotfatal, hfresh]

/-- Theorem 3: Sequence numbers never decrease across DISPATCH events. -/
theorem dispatch_seq_monotone (s : GwFsmState) (seq : Int) (isReady isResumed : Bool)
    (hHas : s.hasSeq = true) :
    s.lastSeq ≤ (s.onDispatch seq isReady isResumed).2.lastSeq := by
  unfold GwFsmState.onDispatch
  split
  · exact Int.le_refl _
  · split
    · exact Int.le_refl _
    · rename_i hNotDup
      simp [hHas] at hNotDup
      cases isReady <;> cases isResumed <;> simp <;> omega

/-- Theorem 4: Missing a Heartbeat ACK before the next tick ALWAYS triggers zombie reconnect. -/
theorem zombie_heartbeat_triggers_reconnect (s : GwFsmState)
    (hAlive : s.fatalStopped = false)
    (hAwaiting : s.awaitingAck = true) :
    (s.onHeartbeatTick).2.state = .reconnecting ∧
    ((s.onHeartbeatTick).1 = .reconnectResume ∨ (s.onHeartbeatTick).1 = .reconnectIdentify) := by
  unfold GwFsmState.onHeartbeatTick
  cases s.hasSession <;> cases s.hasSeq <;> simp [hAlive, hAwaiting]

/-- Theorem 5: HELLO emits RESUME if and only if both session and sequence are active. -/
theorem hello_selects_resume_iff (s : GwFsmState) (intervalMs : Nat)
    (hAlive : s.fatalStopped = false) :
    (s.onHello intervalMs).1 = .sendResume ↔ (s.hasSession = true ∧ s.hasSeq = true) := by
  unfold GwFsmState.onHello
  simp [hAlive]
  cases s.hasSession <;> cases s.hasSeq <;> simp

end FishyDsLib
