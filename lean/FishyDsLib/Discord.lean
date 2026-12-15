import FishyDsLib.Status
import FishyDsLib.Snowflake
import FishyDsLib.Permissions
import FishyDsLib.GatewayFsm
import FishyDsLib.FFI

namespace FishyDsLib.Discord

/-- Verified Discord Snowflake backed by the SWAR-accelerated C low-level core. -/
structure Snowflake where
  raw : UInt64
  deriving DecidableEq, BEq, Ord, Repr, Inhabited

namespace Snowflake

def isValid (s : Snowflake) : Bool := s.raw != 0

def parse? (str : String) : Option Snowflake :=
  let (st, val) := FFI.snowflakeFromString str
  if st == 0 then some ⟨val⟩ else none

def toString (s : Snowflake) : String :=
  FFI.snowflakeToString s.raw

def compose? (timestampMs : UInt64) (workerId processId : UInt8) (increment : UInt16) : Option Snowflake :=
  let (st, val) := FFI.snowflakeCompose timestampMs workerId processId increment
  if st == 0 then some ⟨val⟩ else none

def timestampMs (s : Snowflake) : UInt64 := FFI.snowflakeTimestamp s.raw
def workerId (s : Snowflake) : UInt8 := FFI.snowflakeWorkerId s.raw
def processId (s : Snowflake) : UInt8 := FFI.snowflakeProcessId s.raw
def increment (s : Snowflake) : UInt16 := FFI.snowflakeIncrement s.raw

instance : ToString Snowflake := ⟨Snowflake.toString⟩

end Snowflake

/-- Discord API v10 Gateway Intents bitset (including Polls & Expressions). -/
structure GatewayIntents where
  bits : UInt32
  deriving DecidableEq, BEq, Repr

namespace GatewayIntents

def empty : GatewayIntents := ⟨0⟩
def guilds : GatewayIntents := ⟨(1 : UInt32) <<< 0⟩
def guildMembers : GatewayIntents := ⟨(1 : UInt32) <<< 1⟩
def guildModeration : GatewayIntents := ⟨(1 : UInt32) <<< 2⟩
def guildExpressions : GatewayIntents := ⟨(1 : UInt32) <<< 3⟩
def guildIntegrations : GatewayIntents := ⟨(1 : UInt32) <<< 4⟩
def guildWebhooks : GatewayIntents := ⟨(1 : UInt32) <<< 5⟩
def guildInvites : GatewayIntents := ⟨(1 : UInt32) <<< 6⟩
def guildVoiceStates : GatewayIntents := ⟨(1 : UInt32) <<< 7⟩
def guildPresences : GatewayIntents := ⟨(1 : UInt32) <<< 8⟩
def guildMessages : GatewayIntents := ⟨(1 : UInt32) <<< 9⟩
def guildMessageReactions : GatewayIntents := ⟨(1 : UInt32) <<< 10⟩
def guildMessageTyping : GatewayIntents := ⟨(1 : UInt32) <<< 11⟩
def directMessages : GatewayIntents := ⟨(1 : UInt32) <<< 12⟩
def directMessageReactions : GatewayIntents := ⟨(1 : UInt32) <<< 13⟩
def directMessageTyping : GatewayIntents := ⟨(1 : UInt32) <<< 14⟩
def messageContent : GatewayIntents := ⟨(1 : UInt32) <<< 15⟩
def guildScheduledEvents : GatewayIntents := ⟨(1 : UInt32) <<< 16⟩
def autoModerationConfig : GatewayIntents := ⟨(1 : UInt32) <<< 20⟩
def autoModerationExecution : GatewayIntents := ⟨(1 : UInt32) <<< 21⟩
def guildMessagePolls : GatewayIntents := ⟨(1 : UInt32) <<< 24⟩
def directMessagePolls : GatewayIntents := ⟨(1 : UInt32) <<< 25⟩

instance : OrOp GatewayIntents := ⟨fun a b => ⟨a.bits ||| b.bits⟩⟩
instance : AndOp GatewayIntents := ⟨fun a b => ⟨a.bits &&& b.bits⟩⟩

def contains (mask flag : GatewayIntents) : Bool :=
  (mask.bits &&& flag.bits) == flag.bits

end GatewayIntents

/-- Discord API v10 Gateway transport compression mode. -/
inductive CompressMode where
  | none
  | zlibStream
  | zstdStream
  deriving DecidableEq, BEq, Repr

/-- Verified upper-level Discord client configuration (replaces C `dc_client_config_t`). -/
structure ClientConfig where
  token : String
  intents : GatewayIntents := GatewayIntents.guilds ||| GatewayIntents.guildMessages
  shardCount : UInt32 := 1
  maxConcurrency : UInt32 := 1
  compressMode : CompressMode := .zstdStream
  apiBaseUrl : String := "https://discord.com/api/v10"
  deriving Repr

def ClientConfig.validate (cfg : ClientConfig) : Except Status ClientConfig :=
  if cfg.token.isEmpty then
    .error .invalidParam
  else if cfg.shardCount == 0 || cfg.maxConcurrency == 0 then
    .error .invalidParam
  else if !cfg.apiBaseUrl.startsWith "https://discord.com/api/v10" then
    .error .invalidFormat
  else
    .ok cfg

end FishyDsLib.Discord
