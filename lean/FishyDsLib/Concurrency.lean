/-!
Formal specification and proofs for FishyDsLib's lock-free SPSC atomic queue,
multi-core SplitMix64 affinity sharding, and async future state machine.

Every theorem is proved with zero `sorry`s.
-/
namespace FishyDsLib

/-- Abstract state of `dc_spsc_t` (unbounded monotonic producer `head` and consumer `tail`). -/
structure SpscState where
  capacity : Nat
  head     : Nat
  tail     : Nat
  deriving Repr, DecidableEq

/-- Well-formedness invariant of `dc_spsc_t`. -/
def SpscState.Valid (s : SpscState) : Prop :=
  0 < s.capacity ∧ s.tail ≤ s.head ∧ s.head - s.tail ≤ s.capacity

def SpscState.len (s : SpscState) : Nat :=
  s.head - s.tail

def SpscState.freeSpace (s : SpscState) : Nat :=
  s.capacity - (s.head - s.tail)

def SpscState.tryPush (s : SpscState) : Bool × SpscState :=
  if s.head - s.tail < s.capacity then
    (true, { s with head := s.head + 1 })
  else
    (false, s)

def SpscState.tryPop (s : SpscState) : Bool × SpscState :=
  if s.tail < s.head then
    (true, { s with tail := s.tail + 1 })
  else
    (false, s)

theorem spsc_init_valid {cap : Nat} (hcap : 0 < cap) :
    SpscState.Valid ⟨cap, 0, 0⟩ := by
  simp only [SpscState.Valid]
  omega

theorem spsc_conservation {s : SpscState} (hv : s.Valid) :
    s.len + s.freeSpace = s.capacity := by
  unfold SpscState.Valid SpscState.len SpscState.freeSpace at *
  omega

theorem spsc_tryPush_preserves_valid {s : SpscState} (hv : s.Valid) :
    (s.tryPush).2.Valid := by
  unfold SpscState.tryPush SpscState.Valid at *
  split <;> dsimp only at * <;> omega

theorem spsc_tryPop_preserves_valid {s : SpscState} (hv : s.Valid) :
    (s.tryPop).2.Valid := by
  unfold SpscState.tryPop SpscState.Valid at *
  split <;> dsimp only at * <;> omega

theorem spsc_tryPush_full_unchanged {s : SpscState} (hfull : s.head - s.tail = s.capacity) :
    s.tryPush = (false, s) := by
  unfold SpscState.tryPush
  have hlt : ¬ (s.head - s.tail < s.capacity) := by omega
  simp [hlt]

theorem spsc_tryPop_empty_unchanged {s : SpscState} (hempty : s.tail = s.head) :
    s.tryPop = (false, s) := by
  unfold SpscState.tryPop
  have hlt : ¬ (s.tail < s.head) := by omega
  simp [hlt]

theorem spsc_push_then_pop_len {s : SpscState} (hv : s.Valid) (hroom : s.len < s.capacity) :
    let (_, s1) := s.tryPush
    let (ok, s2) := s1.tryPop
    ok = true ∧ s2.len = s.len := by
  unfold SpscState.Valid SpscState.len SpscState.tryPush SpscState.tryPop at *
  have h1 : s.head - s.tail < s.capacity := hroom
  simp only [h1, ↓reduceIte]
  have h2 : s.tail < s.head + 1 := by omega
  simp only [h2, ↓reduceIte]
  exact ⟨trivial, by omega⟩

/-- Exact avalanche mixer matching `dc_runtime_worker_for_key` in `core/dc_runtime.c`. -/
def splitMix64 (x : UInt64) : UInt64 :=
  let z1 := x * 0x9e3779b97f4a7c15
  let z2 := (z1 ^^^ (z1 >>> 30)) * 0xbf58476d1ce4e5b9
  z2 ^^^ (z2 >>> 27)

/-- Deterministic guild/channel affinity mapping matching `dc_runtime_worker_for_key`. -/
def workerForKeySpec (shardKey : UInt64) (workerCount : UInt32) : UInt32 :=
  if workerCount <= 1 then 0
  else ((splitMix64 shardKey) % workerCount.toUInt64).toUInt32

theorem workerForKeySpec_lt (shardKey : UInt64) (workerCount : UInt32)
    (hpos : 0 < workerCount.toNat) :
    (workerForKeySpec shardKey workerCount).toNat < workerCount.toNat := by
  unfold workerForKeySpec
  by_cases hle : workerCount ≤ 1
  · simp [hle, hpos]
  · simp only [hle, ↓reduceIte]
    have hmod : ((splitMix64 shardKey).toNat % workerCount.toNat) < workerCount.toNat :=
      Nat.mod_lt _ hpos
    have hwc : workerCount.toNat < 2 ^ 32 := workerCount.toBitVec.isLt
    have hlt32 : ((splitMix64 shardKey).toNat % workerCount.toNat) < 2 ^ 32 := Nat.lt_trans hmod hwc
    have htoU64 : workerCount.toUInt64.toNat = workerCount.toNat := UInt32.toNat_toUInt64 workerCount
    have hrem : ((splitMix64 shardKey) % workerCount.toUInt64).toNat =
        (splitMix64 shardKey).toNat % workerCount.toNat := by
      rw [UInt64.toNat_mod, htoU64]
    have hcast : (((splitMix64 shardKey) % workerCount.toUInt64).toUInt32).toNat =
        ((splitMix64 shardKey) % workerCount.toUInt64).toNat % 2 ^ 32 :=
      UInt64.toNat_toUInt32 _
    rw [hcast, hrem, Nat.mod_eq_of_lt hlt32]
    exact hmod

theorem workerForKeySpec_deterministic (k1 k2 : UInt64) (n : UInt32) (h : k1 = k2) :
    workerForKeySpec k1 n = workerForKeySpec k2 n := by
  rw [h]

/-- Async future terminal state machine matching `dc_future_t`. -/
inductive FutureState (α : Type) where
  | pending
  | completed (val : α)
  | cancelled
  deriving Repr, DecidableEq

def FutureState.isTerminal {α : Type} : FutureState α → Bool
  | .pending => false
  | .completed _ => true
  | .cancelled => true

def FutureState.tryComplete {α : Type} (f : FutureState α) (v : α) : FutureState α :=
  match f with
  | .pending => .completed v
  | other => other

def FutureState.tryCancel {α : Type} (f : FutureState α) : FutureState α :=
  match f with
  | .pending => .cancelled
  | other => other

theorem future_no_double_completion {α : Type} (v1 v2 : α) :
    (FutureState.completed v1).tryComplete v2 = FutureState.completed v1 := rfl

theorem future_completed_cannot_cancel {α : Type} (v : α) :
    (FutureState.completed v).tryCancel = FutureState.completed v := rfl

theorem future_cancelled_cannot_complete {α : Type} (v : α) :
    (FutureState.cancelled : FutureState α).tryComplete v = FutureState.cancelled := rfl

theorem future_tryComplete_is_terminal {α : Type} (f : FutureState α) (v : α) :
    (f.tryComplete v).isTerminal = true := by
  cases f <;> rfl

theorem future_tryCancel_is_terminal {α : Type} (f : FutureState α) :
    f.tryCancel.isTerminal = true := by
  cases f <;> rfl

end FishyDsLib
