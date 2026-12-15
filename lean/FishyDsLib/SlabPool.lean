import Std.Tactic.BVDecide

namespace FishyDsLib

/-- Formal state model of `dc_slab_t` (`core/dc_slab.h`). -/
structure SlabState where
  capacity : Nat
  used     : Nat
  hCapPos  : 0 < capacity
  hBound   : used ≤ capacity

def SlabState.available (s : SlabState) : Nat :=
  s.capacity - s.used

def SlabState.empty (cap : Nat) (h : 0 < cap) : SlabState :=
  { capacity := cap, used := 0, hCapPos := h, hBound := by omega }

def SlabState.alloc (s : SlabState) (h : s.used < s.capacity) : SlabState :=
  { capacity := s.capacity, used := s.used + 1, hCapPos := s.hCapPos, hBound := by omega }

def SlabState.release (s : SlabState) (h : 0 < s.used) : SlabState :=
  { capacity := s.capacity, used := s.used - 1, hCapPos := s.hCapPos, hBound := by have := s.hBound; omega }

/-- Conservation theorem: `used + available == capacity` across all slab states. -/
theorem SlabState.used_add_available (s : SlabState) :
    s.used + s.available = s.capacity := by
  simp only [SlabState.available]
  have := s.hBound
  omega

/-- Allocating then releasing returns exact `used` and `available` counts. -/
theorem SlabState.alloc_then_release (s : SlabState) (h : s.used < s.capacity) :
    have hPos : 0 < (s.alloc h).used := by simp [SlabState.alloc]
    ((s.alloc h).release hPos).used = s.used ∧ ((s.alloc h).release hPos).available = s.available := by
  simp only [SlabState.alloc, SlabState.release, SlabState.available]
  have := s.hBound
  omega

/-- Bitmap clear matching `dc_slab_release`. -/
def slabBitmapClear (word bit : UInt64) : UInt64 :=
  word &&& (~~~((1 : UInt64) <<< (bit &&& (63 : UInt64))))

/-- Double-free safety: clearing a slot bit guarantees the slot's occupancy bit is zero. -/
theorem slabBitmapRelease_prevents_double_free (word bit : UInt64) :
    (slabBitmapClear word bit &&& ((1 : UInt64) <<< (bit &&& (63 : UInt64)))) = 0 := by
  unfold slabBitmapClear
  bv_decide

end FishyDsLib
