namespace FishyDsLib

/-- Formal state model of `dc_ring_t` (`core/dc_ring.h`). -/
structure RingState where
  capacity : Nat
  readPos  : Nat
  writePos : Nat
  hCapPos  : 0 < capacity
  hOrder   : readPos ≤ writePos
  hBound   : writePos - readPos ≤ capacity

def RingState.used (r : RingState) : Nat :=
  r.writePos - r.readPos

def RingState.freeSpace (r : RingState) : Nat :=
  r.capacity - r.used

def RingState.readIndex (r : RingState) : Nat :=
  r.readPos % r.capacity

def RingState.writeIndex (r : RingState) : Nat :=
  r.writePos % r.capacity

def RingState.readSpanLen (r : RingState) : Nat :=
  min (r.capacity - r.readIndex) r.used

def RingState.writeSpanLen (r : RingState) : Nat :=
  min (r.capacity - r.writeIndex) r.freeSpace

def RingState.empty (cap : Nat) (h : 0 < cap) : RingState :=
  { capacity := cap
    readPos := 0
    writePos := 0
    hCapPos := h
    hOrder := Nat.le_refl 0
    hBound := by omega }

def RingState.push (r : RingState) (n : Nat) (h : n ≤ r.freeSpace) : RingState :=
  { capacity := r.capacity
    readPos := r.readPos
    writePos := r.writePos + n
    hCapPos := r.hCapPos
    hOrder := by have := r.hOrder; omega
    hBound := by
      unfold RingState.freeSpace RingState.used at h
      have := r.hOrder
      have := r.hBound
      omega }

def RingState.consume (r : RingState) (n : Nat) (h : n ≤ r.used) : RingState :=
  { capacity := r.capacity
    readPos := r.readPos + n
    writePos := r.writePos
    hCapPos := r.hCapPos
    hOrder := by
      unfold RingState.used at h
      have := r.hOrder
      omega
    hBound := by
      unfold RingState.used at h
      have := r.hOrder
      have := r.hBound
      omega }

theorem RingState.used_add_freeSpace (r : RingState) :
    r.used + r.freeSpace = r.capacity := by
  simp only [RingState.used, RingState.freeSpace]
  have := r.hBound
  omega

theorem RingState.push_used (r : RingState) (n : Nat) (h : n ≤ r.freeSpace) :
    (r.push n h).used = r.used + n := by
  simp only [RingState.push, RingState.used]
  have := r.hOrder
  omega

theorem RingState.consume_used (r : RingState) (n : Nat) (h : n ≤ r.used) :
    (r.consume n h).used = r.used - n := by
  simp only [RingState.consume, RingState.used]
  have := r.hOrder
  omega

/-- Memory safety theorem: contiguous read span never overruns the backing buffer. -/
theorem RingState.readSpan_in_bounds (r : RingState) :
    r.readIndex + r.readSpanLen ≤ r.capacity ∧ r.readSpanLen ≤ r.used := by
  unfold RingState.readSpanLen RingState.readIndex
  have hmod : r.readPos % r.capacity < r.capacity := Nat.mod_lt _ r.hCapPos
  omega

/-- Memory safety theorem: contiguous write span never overruns the backing buffer. -/
theorem RingState.writeSpan_in_bounds (r : RingState) :
    r.writeIndex + r.writeSpanLen ≤ r.capacity ∧ r.writeSpanLen ≤ r.freeSpace := by
  unfold RingState.writeSpanLen RingState.writeIndex
  have hmod : r.writePos % r.capacity < r.capacity := Nat.mod_lt _ r.hCapPos
  omega

/-- Push followed by consuming the same length leaves `used` unchanged. -/
theorem RingState.push_then_consume_used (r : RingState) (n : Nat) (h : n ≤ r.freeSpace) :
    let r1 := r.push n h
    have h2 : n ≤ r1.used := by
      rw [RingState.push_used]
      omega
    (r1.consume n h2).used = r.used := by
  dsimp
  rw [RingState.consume_used, RingState.push_used]
  omega

end FishyDsLib
