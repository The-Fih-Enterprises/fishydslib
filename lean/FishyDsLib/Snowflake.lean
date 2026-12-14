namespace FishyDsLib

/-- Discord epoch: 2015-01-01T00:00:00.000Z in Unix milliseconds. -/
def discordEpoch : Nat := 1420070400000

/-- Maximum 42-bit timestamp offset in milliseconds. -/
def maxTimestampOffset : Nat := 2 ^ 42 - 1

/-- Formal Discord 64-bit snowflake model (Nat-backed for clean arithmetic proofs, plus BitVec 64 bridge). -/
structure SnowflakeParts where
  timestampMs : Nat
  workerId    : Nat
  processId   : Nat
  increment   : Nat
  hEpoch      : discordEpoch ≤ timestampMs
  hOffset     : timestampMs - discordEpoch < 2 ^ 42
  hWorker     : workerId < 32
  hProcess    : processId < 32
  hInc        : increment < 4096

/-- Pure bit-packing specification matching `dc_snowflake_compose`. -/
def composeSnowflake (p : SnowflakeParts) : Nat :=
  (p.timestampMs - discordEpoch) * 2 ^ 22 +
  p.workerId * 2 ^ 17 +
  p.processId * 2 ^ 12 +
  p.increment

def extractTimestamp (s : Nat) : Nat :=
  (s / 2 ^ 22) + discordEpoch

def extractWorkerId (s : Nat) : Nat :=
  (s / 2 ^ 17) % 32

def extractProcessId (s : Nat) : Nat :=
  (s / 2 ^ 12) % 32

def extractIncrement (s : Nat) : Nat :=
  s % 4096

/-- Bitwise UInt64 version matching C bit operations directly. -/
def composeSnowflakeU64 (timestampMs : UInt64) (workerId processId : UInt8) (increment : UInt16) : UInt64 :=
  let offset := timestampMs - UInt64.ofNat discordEpoch
  (offset <<< 22) |||
  ((UInt64.ofNat (workerId.toNat &&& 0x1F)) <<< 17) |||
  ((UInt64.ofNat (processId.toNat &&& 0x1F)) <<< 12) |||
  (UInt64.ofNat (increment.toNat &&& 0xFFF))

theorem composeSnowflake_lt_2_64 (p : SnowflakeParts) :
    composeSnowflake p < 2 ^ 64 := by
  unfold composeSnowflake
  have h1 := p.hOffset
  have h2 := p.hWorker
  have h3 := p.hProcess
  have h4 := p.hInc
  omega

theorem extractTimestamp_compose (p : SnowflakeParts) :
    extractTimestamp (composeSnowflake p) = p.timestampMs := by
  unfold extractTimestamp composeSnowflake
  have h0 := p.hEpoch
  have h2 := p.hWorker
  have h3 := p.hProcess
  have h4 := p.hInc
  omega

theorem extractWorkerId_compose (p : SnowflakeParts) :
    extractWorkerId (composeSnowflake p) = p.workerId := by
  unfold extractWorkerId composeSnowflake
  have h2 := p.hWorker
  have h3 := p.hProcess
  have h4 := p.hInc
  omega

theorem extractProcessId_compose (p : SnowflakeParts) :
    extractProcessId (composeSnowflake p) = p.processId := by
  unfold extractProcessId composeSnowflake
  have h2 := p.hWorker
  have h3 := p.hProcess
  have h4 := p.hInc
  omega

theorem extractIncrement_compose (p : SnowflakeParts) :
    extractIncrement (composeSnowflake p) = p.increment := by
  unfold extractIncrement composeSnowflake
  have h4 := p.hInc
  omega

/-- Strict chronological monotonicity: larger timestamp always produces a strictly larger snowflake. -/
theorem composeSnowflake_monotone_timestamp (a b : SnowflakeParts)
    (hlt : a.timestampMs < b.timestampMs) :
    composeSnowflake a < composeSnowflake b := by
  unfold composeSnowflake
  have ha0 := a.hEpoch
  have hb0 := b.hEpoch
  have ha2 := a.hWorker
  have ha3 := a.hProcess
  have ha4 := a.hInc
  omega

/-- Injectivity: equal composed snowflakes imply equal fields. -/
theorem composeSnowflake_injective (a b : SnowflakeParts)
    (heq : composeSnowflake a = composeSnowflake b) :
    a.timestampMs = b.timestampMs ∧
    a.workerId = b.workerId ∧
    a.processId = b.processId ∧
    a.increment = b.increment := by
  have ht := congrArg extractTimestamp heq
  have hw := congrArg extractWorkerId heq
  have hp := congrArg extractProcessId heq
  have hi := congrArg extractIncrement heq
  rw [extractTimestamp_compose, extractTimestamp_compose] at ht
  rw [extractWorkerId_compose, extractWorkerId_compose] at hw
  rw [extractProcessId_compose, extractProcessId_compose] at hp
  rw [extractIncrement_compose, extractIncrement_compose] at hi
  exact ⟨ht, hw, hp, hi⟩

end FishyDsLib
