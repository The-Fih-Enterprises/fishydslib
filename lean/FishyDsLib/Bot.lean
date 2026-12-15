import FishyDsLib.Status
import FishyDsLib.Discord
import FishyDsLib.Models
import FishyDsLib.ComponentsV2
import FishyDsLib.Commands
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

inductive InteractionKind where
  | applicationCommand
  | button
  | selectMenu
  | modalSubmit
  | autocomplete
  deriving DecidableEq, BEq, Repr

/-- Incoming Discord `INTERACTION_CREATE` event model. -/
structure InteractionEvent where
  id : Snowflake
  channelId : Snowflake
  guildId : Option Snowflake := none
  token : String
  kind : InteractionKind := .applicationCommand
  commandName : Option String := none
  customId : Option String := none
  values : List String := []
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

/-- Result of a validated Components V2 or Interaction Response dispatch. -/
inductive WireDispatchOutcome where
  | ready (route : RestRoute) (wireJson : String)
  | rateLimited (verdict : RlVerdict) (waitMs : UInt64)
  | invalid (status : Status)
  deriving Repr, BEq

/-- Ergonomic developer context passed to slash-command, button, select, and modal handlers. -/
structure InteractionContext where
  interaction : InteractionEvent
  rateLimiter : RestRateLimiter
  outbox : IO.Ref (Array WireDispatchOutcome)

def InteractionContext.respond (ctx : InteractionContext) (resp : InteractionResponse)
    (nowMs : UInt64 := 0) : IO WireDispatchOutcome := do
  let route := RestRoute.interactionCallback ctx.interaction.id ctx.interaction.token
  let valid : Except Status String := match resp with
    | .replyV2 msg _ => (msg.validate).map (fun _ => resp.toJson)
    | .updateMessageV2 msg => (msg.validate).map (fun _ => resp.toJson)
    | .modal m => (m.validate).map (fun _ => resp.toJson)
    | _ => .ok resp.toJson
  let outcome ← match valid with
    | .error st => pure (.invalid st)
    | .ok json =>
      let (verdict, waitMs) ← ctx.rateLimiter.acquire route nowMs
      if verdict == .allow then pure (.ready route json)
      else pure (.rateLimited verdict waitMs)
  ctx.outbox.modify (·.push outcome)
  pure outcome

def InteractionContext.reply (ctx : InteractionContext) (content : String)
    (ephemeral : Bool := false) : IO WireDispatchOutcome :=
  ctx.respond (.replyText content ephemeral)

def InteractionContext.replyV2 (ctx : InteractionContext) (nodes : List MessageV2Node)
    (ephemeral : Bool := false) : IO WireDispatchOutcome :=
  ctx.respond (.replyV2 { nodes } ephemeral)

def InteractionContext.replyEphemeralV2 (ctx : InteractionContext) (nodes : List MessageV2Node) :
    IO WireDispatchOutcome :=
  ctx.replyV2 nodes (ephemeral := true)

def InteractionContext.updateV2 (ctx : InteractionContext) (nodes : List MessageV2Node) :
    IO WireDispatchOutcome :=
  ctx.respond (.updateMessageV2 { nodes })

def InteractionContext.showModal (ctx : InteractionContext) (m : ModalV2) :
    IO WireDispatchOutcome :=
  ctx.respond (.modal m)

def InteractionContext.defer (ctx : InteractionContext) (ephemeral : Bool := false) :
    IO WireDispatchOutcome :=
  ctx.respond (.defer ephemeral)

/-- Ergonomic, formally verified, multi-core async Discord Bot framework.
    Combines:
    - C17 O(1) `RestRateLimiter` (`dc_rl_engine_t`)
    - Per-shard C17 `GatewaySession` FSMs (`dc_gw_fsm_t`)
    - Multi-core C `WorkerRuntime` (`dc_runtime_t`)
    - Lock-free `SpscChannel` (`dc_spsc_t`)
    - Typed slash-command, button, select, and modal prefix routing
    - Lean 4 native multi-core `Task` affinity-bucket fan-out -/
structure Bot where
  config : BotConfig
  rateLimiter : RestRateLimiter
  shards : Array GatewaySession
  runtime : Async.WorkerRuntime
  eventChannel : Async.SpscChannel
  outbox : IO.Ref (Array WireDispatchOutcome)
  messageHandlers : Array (MessageEvent → IO Unit) := #[]
  interactionHandlers : Array (InteractionEvent → IO Unit) := #[]
  commandRoutes : Array (String × (InteractionContext → IO Unit)) := #[]
  buttonRoutes : Array (String × (InteractionContext → IO Unit)) := #[]
  selectRoutes : Array (String × (InteractionContext → IO Unit)) := #[]
  modalRoutes : Array (String × (InteractionContext → IO Unit)) := #[]

def Bot.create (config : BotConfig) : IO Bot := do
  let rl ← RestRateLimiter.create
  let nShards := if config.shardCount == 0 then 1 else config.shardCount
  let mut shards : Array GatewaySession := Array.mkEmpty nShards.toNat
  for _ in [:nShards.toNat] do
    let s ← GatewaySession.create
    shards := shards.push s
  let rt ← Async.WorkerRuntime.create (workerCount := config.workerCount)
  let ch ← Async.SpscChannel.create 4096
  let outbox ← IO.mkRef #[]
  pure {
    config := config
    rateLimiter := rl
    shards := shards
    runtime := rt
    eventChannel := ch
    outbox := outbox
  }

def Bot.onMessage (bot : Bot) (handler : MessageEvent → IO Unit) : Bot :=
  { bot with messageHandlers := bot.messageHandlers.push handler }

def Bot.onInteraction (bot : Bot) (handler : InteractionEvent → IO Unit) : Bot :=
  { bot with interactionHandlers := bot.interactionHandlers.push handler }

/-- Register a slash command handler by exact command name. -/
def Bot.command (bot : Bot) (name : String) (handler : InteractionContext → IO Unit) : Bot :=
  { bot with commandRoutes := bot.commandRoutes.push (name, handler) }

/-- Register a button handler matched by `custom_id` prefix (e.g. `"ticket:"`). -/
def Bot.onButton (bot : Bot) (customIdPrefix : String) (handler : InteractionContext → IO Unit) : Bot :=
  { bot with buttonRoutes := bot.buttonRoutes.push (customIdPrefix, handler) }

/-- Register a select-menu handler matched by `custom_id` prefix. -/
def Bot.onSelect (bot : Bot) (customIdPrefix : String) (handler : InteractionContext → IO Unit) : Bot :=
  { bot with selectRoutes := bot.selectRoutes.push (customIdPrefix, handler) }

/-- Register a modal-submit handler matched by `custom_id` prefix. -/
def Bot.onModal (bot : Bot) (customIdPrefix : String) (handler : InteractionContext → IO Unit) : Bot :=
  { bot with modalRoutes := bot.modalRoutes.push (customIdPrefix, handler) }

/-- Validate a declarative `MessageV2` tree, reserve O(1) rate-limit budget, and emit compact wire JSON. -/
def Bot.prepareSendV2 (bot : Bot) (channelId : Snowflake) (msg : MessageV2)
    (nowMs : UInt64) : IO WireDispatchOutcome := do
  match msg.validate with
  | .error st => pure (.invalid st)
  | .ok valid =>
    let route := RestRoute.createMessage channelId
    let (verdict, waitMs) ← bot.rateLimiter.acquire route nowMs
    if verdict == .allow then
      pure (.ready route valid.toJson)
    else
      pure (.rateLimited verdict waitMs)

/-- Dispatch a single gateway event to all matching registered handlers & command/component routes. -/
def Bot.dispatchOne (bot : Bot) (ev : GatewayEvent) : IO Unit := do
  match ev with
  | .messageCreate msg =>
    for h in bot.messageHandlers do
      h msg
  | .interactionCreate inter =>
    for h in bot.interactionHandlers do
      h inter
    let ctx : InteractionContext := {
      interaction := inter
      rateLimiter := bot.rateLimiter
      outbox := bot.outbox
    }
    match inter.kind with
    | .applicationCommand =>
      if let some cmdName := inter.commandName then
        for (name, h) in bot.commandRoutes do
          if name == cmdName then h ctx
    | .button =>
      if let some cid := inter.customId then
        for (pfx, h) in bot.buttonRoutes do
          if cid.startsWith pfx then h ctx
    | .selectMenu =>
      if let some cid := inter.customId then
        for (pfx, h) in bot.selectRoutes do
          if cid.startsWith pfx then h ctx
    | .modalSubmit =>
      if let some cid := inter.customId then
        for (pfx, h) in bot.modalRoutes do
          if cid.startsWith pfx then h ctx
    | .autocomplete => pure ()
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
