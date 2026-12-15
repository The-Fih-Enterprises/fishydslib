import FishyDsLib.Status
import FishyDsLib.Discord
import FishyDsLib.Models
import FishyDsLib.Rest
import FishyDsLib.Gateway
import FishyDsLib.Async

namespace FishyDsLib.Discord

/-- Incoming Discord `MESSAGE_CREATE` event model. -/
structure MessageEvent where
  id : Snowflake
  channelId : Snowflake
  guildId : Option Snowflake := none
  author : User
  content : String
  deriving Repr, BEq

/-- Incoming Discord `INTERACTION_CREATE` event model. -/
structure InteractionEvent where
  id : Snowflake
  channelId : Snowflake
  guildId : Option Snowflake := none
  token : String
  commandName : Option String := none
  customId : Option String := none
  deriving Repr, BEq

/-- Typed Discord Gateway v10 dispatch events. -/
inductive GatewayEvent where
  | ready (shardId : UInt32) (sessionId : String)
  | messageCreate (msg : MessageEvent)
  | interactionCreate (interaction : InteractionEvent)
  | raw (shardId : UInt32) (eventName : String) (payload : String)
  deriving Repr

/-- Deterministic affinity key for multi-core sharding (preserves per-guild/per-channel FIFO). -/
def GatewayEvent.affinityKey : GatewayEvent → UInt64
  | .ready shardId _ => shardId.toUInt64
  | .messageCreate m => (m.guildId.getD m.channelId).raw
  | .interactionCreate i => (i.guildId.getD i.channelId).raw
  | .raw shardId _ _ => shardId.toUInt64

/-- Configuration for a multi-core async Lean 4 Discord Bot. -/
structure BotConfig where
  token : String
  intents : UInt32 := 33281 -- GUILDS | GUILD_MESSAGES | MESSAGE_CONTENT
  shardCount : UInt32 := 1
  workerCount : UInt32 := 0 -- 0 = auto-detect all hardware CPU cores
  deriving Repr

/-- Result of a validated, rate-limit-checked Discord REST send attempt. -/
inductive SendOutcome where
  | readyToDispatch (route : RestRoute) (payload : MessagePayload)
  | rateLimited (verdict : RlVerdict) (waitMs : UInt64)
  | invalidPayload (status : Status)
  deriving Repr

/-- Ergonomic, formally verified, multi-core async Discord Bot runtime.
    Combines:
    - C17 O(1) `RestRateLimiter` (`dc_rl_engine_t`)
    - Per-shard C17 `GatewaySession` FSMs (`dc_gw_fsm_t`)
    - Multi-core C `WorkerRuntime` (`dc_runtime_t`)
    - Lock-free `SpscChannel` (`dc_spsc_t`)
    - Lean 4 native multi-core `Task` affinity-bucket fan-out -/
structure Bot where
  config : BotConfig
  rateLimiter : RestRateLimiter
  shards : Array GatewaySession
  runtime : Async.WorkerRuntime
  eventChannel : Async.SpscChannel
  messageHandlers : Array (MessageEvent → IO Unit) := #[]
  interactionHandlers : Array (InteractionEvent → IO Unit) := #[]

def Bot.create (config : BotConfig) : IO Bot := do
  let rl ← RestRateLimiter.create
  let nShards := if config.shardCount == 0 then 1 else config.shardCount
  let mut shards : Array GatewaySession := Array.mkEmpty nShards.toNat
  for _ in [:nShards.toNat] do
    let s ← GatewaySession.create
    shards := shards.push s
  let rt ← Async.WorkerRuntime.create (workerCount := config.workerCount)
  let ch ← Async.SpscChannel.create 4096
  pure {
    config := config
    rateLimiter := rl
    shards := shards
    runtime := rt
    eventChannel := ch
  }

def Bot.onMessage (bot : Bot) (handler : MessageEvent → IO Unit) : Bot :=
  { bot with messageHandlers := bot.messageHandlers.push handler }

def Bot.onInteraction (bot : Bot) (handler : InteractionEvent → IO Unit) : Bot :=
  { bot with interactionHandlers := bot.interactionHandlers.push handler }

/-- Validate payload (Components V2 + 2000-char proofs) and reserve O(1) Discord rate-limit budget. -/
def Bot.prepareSendMessage (bot : Bot) (channelId : Snowflake) (payload : MessagePayload)
    (nowMs : UInt64) : IO SendOutcome := do
  match payload.validate with
  | .error st => pure (.invalidPayload st)
  | .ok validated =>
    let route := RestRoute.createMessage channelId
    let (verdict, waitMs) ← bot.rateLimiter.acquire route nowMs
    if verdict == .allow then
      pure (.readyToDispatch route validated)
    else
      pure (.rateLimited verdict waitMs)

/-- Dispatch a single gateway event to all matching registered handlers. -/
def Bot.dispatchOne (bot : Bot) (ev : GatewayEvent) : IO Unit := do
  match ev with
  | .messageCreate msg =>
    for h in bot.messageHandlers do
      h msg
  | .interactionCreate inter =>
    for h in bot.interactionHandlers do
      h inter
  | .ready _ _ | .raw _ _ _ =>
    pure ()

/-- Multi-core affinity-sharded async batch dispatch:
    Partitions incoming events into `workerCount` affinity lanes using the formally verified
    `workerForKeySpec` (matching `dc_runtime_worker_for_key`), then runs all non-empty lanes
    concurrently across all CPU cores via Lean 4 `Task`s while strictly preserving FIFO order
    within every guild/channel! -/
def Bot.dispatchBatchParallel (bot : Bot) (events : Array GatewayEvent) : IO Nat := do
  let nWorkersU32 ← bot.runtime.workerCount
  let nWorkers := max 1 nWorkersU32.toNat
  let mut lanes : Array (Array GatewayEvent) := Array.replicate nWorkers #[]
  for ev in events do
    let lane := (FFI.runtimeWorkerForKey ev.affinityKey nWorkers.toUInt32).toNat % nWorkers
    let bucket := lanes[lane]!
    lanes := lanes.set! lane (bucket.push ev)

  let counts ← Async.parMapIO lanes fun laneEvents => do
    for ev in laneEvents do
      bot.dispatchOne ev
    pure laneEvents.size

  let mut total := 0
  for c in counts do
    total := total + c
  return total

end FishyDsLib.Discord
