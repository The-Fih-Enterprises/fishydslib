import FishyDsLib.Status
import FishyDsLib.Concurrency
import FishyDsLib.FFI

namespace FishyDsLib.Async

/-- Lock-free cache-line-aligned SPSC channel backed by our verified C17 `dc_spsc_t`. -/
structure SpscChannel where
  handle : FFI.SpscHandle

def SpscChannel.create (minCapacity : UInt32 := 1024) : IO SpscChannel := do
  let h ← FFI.spscCreate minCapacity
  pure ⟨h⟩

def SpscChannel.tryPush (ch : SpscChannel) (val : UInt64) : IO Bool :=
  FFI.spscTryPush ch.handle val

def SpscChannel.tryPop (ch : SpscChannel) : IO (Option UInt64) := do
  let (ok, val) ← FFI.spscTryPop ch.handle
  pure (if ok then some val else none)

def SpscChannel.len (ch : SpscChannel) : IO UInt32 :=
  FFI.spscLen ch.handle

def SpscChannel.capacity (ch : SpscChannel) : IO UInt32 :=
  FFI.spscCapacity ch.handle

/-- Multi-core affinity-sharded C worker runtime backed by `dc_runtime_t`. -/
structure WorkerRuntime where
  handle : FFI.RuntimeHandle

def WorkerRuntime.hardwareCores : UInt32 :=
  FFI.runtimeHardwareCores ()

/-- Create a multi-core C runtime (`workerCount = 0` auto-detects all CPU cores). -/
def WorkerRuntime.create (workerCount : UInt32 := 0) (queueCap : UInt32 := 4096)
    (workerArenaBytes : UInt32 := 65536) : IO WorkerRuntime := do
  let h ← FFI.runtimeCreate workerCount queueCap workerArenaBytes
  pure ⟨h⟩

def WorkerRuntime.workerCount (rt : WorkerRuntime) : IO UInt32 :=
  FFI.runtimeWorkerCount rt.handle

def WorkerRuntime.workerForKey (rt : WorkerRuntime) (shardKey : UInt64) : IO UInt32 := do
  let n ← rt.workerCount
  pure (FFI.runtimeWorkerForKey shardKey n)

def WorkerRuntime.drain (rt : WorkerRuntime) : IO Status := do
  let st ← FFI.runtimeDrain rt.handle
  pure (Status.ofUInt32 st)

/-- Execute `taskCount` sharded C worker tasks across all hardware cores and return
    `(completedTasks, workerThreadBitmask)`. -/
def WorkerRuntime.parallelDispatch (rt : WorkerRuntime) (taskCount : UInt32) : IO (UInt64 × UInt64) :=
  FFI.runtimeParallelDispatch rt.handle taskCount

/-- Spawn an async IO computation on Lean 4's native multi-core thread pool. -/
def spawnAsync {α : Type} (act : IO α) (prio : Task.Priority := .default) : IO (Task (Except IO.Error α)) :=
  IO.asTask act prio

/-- Await a spawned async IO task. -/
def awaitTask {α : Type} (t : Task (Except IO.Error α)) : IO α :=
  IO.ofExcept t.get

/-- Map an IO function in parallel across all hardware cores using Lean 4 `Task`s. -/
def parMapIO {α β : Type} (items : Array α) (f : α → IO β) : IO (Array β) := do
  let mut tasks : Array (Task (Except IO.Error β)) := Array.mkEmpty items.size
  for item in items do
    let t ← IO.asTask (f item) .default
    tasks := tasks.push t
  let mut out : Array β := Array.mkEmpty items.size
  for t in tasks do
    let v ← IO.ofExcept t.get
    out := out.push v
  return out

/-- Execute an IO side-effect over an array in parallel across all hardware cores. -/
def parForEachIO {α : Type} (items : Array α) (f : α → IO Unit) : IO Unit := do
  let _ ← parMapIO items f
  pure ()

end FishyDsLib.Async
