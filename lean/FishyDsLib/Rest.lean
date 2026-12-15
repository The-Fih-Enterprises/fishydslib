import FishyDsLib.Status
import FishyDsLib.RateLimit
import FishyDsLib.Discord
import FishyDsLib.FFI

namespace FishyDsLib.Discord

inductive HttpMethod where
  | get | post | put | patch | delete
  deriving DecidableEq, BEq, Repr

def HttpMethod.asString : HttpMethod → String
  | .get => "GET"
  | .post => "POST"
  | .put => "PUT"
  | .patch => "PATCH"
  | .delete => "DELETE"

/-- Typed Discord API v10 REST endpoints with automatic major-parameter & interaction tagging. -/
inductive RestRoute where
  | getCurrentUser
  | getGatewayBot
  | getChannel (channelId : Snowflake)
  | createMessage (channelId : Snowflake)
  | editMessage (channelId messageId : Snowflake)
  | deleteMessage (channelId messageId : Snowflake)
  | getGuild (guildId : Snowflake)
  | interactionCallback (interactionId : Snowflake) (token : String)
  deriving Repr

def RestRoute.method : RestRoute → HttpMethod
  | .getCurrentUser | .getGatewayBot | .getChannel _ | .getGuild _ => .get
  | .createMessage _ | .interactionCallback _ _ => .post
  | .editMessage _ _ => .patch
  | .deleteMessage _ _ => .delete

def RestRoute.path : RestRoute → String
  | .getCurrentUser => "/users/@me"
  | .getGatewayBot => "/gateway/bot"
  | .getChannel cid => s!"/channels/{cid}"
  | .createMessage cid => s!"/channels/{cid}/messages"
  | .editMessage cid mid => s!"/channels/{cid}/messages/{mid}"
  | .deleteMessage cid mid => s!"/channels/{cid}/messages/{mid}"
  | .getGuild gid => s!"/guilds/{gid}"
  | .interactionCallback iid tok => s!"/interactions/{iid}/{tok}/callback"

def RestRoute.bucketKey : RestRoute → String
  | .getCurrentUser => "GET /users/@me|global"
  | .getGatewayBot => "GET /gateway/bot|global"
  | .getChannel cid => s!"GET /channels/:id|channels/{cid}"
  | .createMessage cid => s!"POST /channels/:id/messages|channels/{cid}"
  | .editMessage cid _ => s!"PATCH /channels/:id/messages/:id|channels/{cid}"
  | .deleteMessage cid _ => s!"DELETE /channels/:id/messages/:id|channels/{cid}"
  | .getGuild gid => s!"GET /guilds/:id|guilds/{gid}"
  | .interactionCallback iid _ => s!"POST /interactions/:id/:token/callback|interactions/{iid}"

def RestRoute.isInteraction : RestRoute → Bool
  | .interactionCallback _ _ => true
  | _ => false

/-- Live O(1) Discord REST rate limiter backed by our GC-finalized C `dc_rl_engine_t`. -/
structure RestRateLimiter where
  handle : FFI.RateLimitHandle

def RestRateLimiter.create (globalLimit : UInt32 := 50) (globalWinMs : UInt32 := 1000)
    (invalidLimit : UInt32 := 10000) (invalidWinMs : UInt32 := 600000)
    (tableCap : UInt32 := 256) : IO RestRateLimiter := do
  let h ← FFI.rlCreate globalLimit globalWinMs invalidLimit invalidWinMs tableCap
  pure ⟨h⟩

def RlVerdict.ofUInt32 : UInt32 → RlVerdict
  | 0 => .allow
  | 1 => .waitGlobal
  | 2 => .waitBucket
  | _ => .waitInvalidShield

def RestRateLimiter.acquire (rl : RestRateLimiter) (route : RestRoute) (nowMs : UInt64) :
    IO (RlVerdict × UInt64) := do
  let rhash := FFI.sliceHashFnv1a route.bucketKey
  let (v, waitMs) ← FFI.rlAcquire rl.handle rhash route.isInteraction nowMs
  pure (RlVerdict.ofUInt32 v, waitMs)

def RestRateLimiter.record (rl : RestRateLimiter) (route : RestRoute)
    (bucketHeader : Option String) (httpStatus : UInt32) (hasHeaders : Bool)
    (limit remaining : UInt32) (resetAfterMs : UInt64)
    (isGlobal429 isShared429 : Bool) (nowMs : UInt64) : IO Status := do
  let rhash := FFI.sliceHashFnv1a route.bucketKey
  let bhash := match bucketHeader with
    | some b => FFI.sliceHashFnv1a b
    | none => 0
  let st ← FFI.rlRecord rl.handle rhash bhash httpStatus hasHeaders limit remaining
    resetAfterMs isGlobal429 isShared429 nowMs
  pure (Status.ofUInt32 st)

end FishyDsLib.Discord
