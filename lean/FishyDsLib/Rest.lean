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
  | addReaction (channelId messageId : Snowflake) (emojiEncoded : String)
  | createThreadFromMessage (channelId messageId : Snowflake)
  | getGuild (guildId : Snowflake)
  | getGuildMember (guildId userId : Snowflake)
  | addMemberRole (guildId userId roleId : Snowflake)
  | removeMemberRole (guildId userId roleId : Snowflake)
  | createGlobalCommand (applicationId : Snowflake)
  | createGuildCommand (applicationId guildId : Snowflake)
  | interactionCallback (interactionId : Snowflake) (token : String)
  | editOriginalInteraction (applicationId : Snowflake) (token : String)
  | createFollowup (applicationId : Snowflake) (token : String)
  deriving Repr, BEq

def RestRoute.method : RestRoute → HttpMethod
  | .getCurrentUser | .getGatewayBot | .getChannel _ | .getGuild _ | .getGuildMember _ _ => .get
  | .createMessage _ | .createThreadFromMessage _ _ | .createGlobalCommand _
  | .createGuildCommand _ _ | .interactionCallback _ _ | .createFollowup _ _ => .post
  | .addReaction _ _ _ | .addMemberRole _ _ _ => .put
  | .editMessage _ _ | .editOriginalInteraction _ _ => .patch
  | .deleteMessage _ _ | .removeMemberRole _ _ _ => .delete

def RestRoute.path : RestRoute → String
  | .getCurrentUser => "/users/@me"
  | .getGatewayBot => "/gateway/bot"
  | .getChannel cid => s!"/channels/{cid}"
  | .createMessage cid => s!"/channels/{cid}/messages"
  | .editMessage cid mid => s!"/channels/{cid}/messages/{mid}"
  | .deleteMessage cid mid => s!"/channels/{cid}/messages/{mid}"
  | .addReaction cid mid emoji => s!"/channels/{cid}/messages/{mid}/reactions/{emoji}/@me"
  | .createThreadFromMessage cid mid => s!"/channels/{cid}/messages/{mid}/threads"
  | .getGuild gid => s!"/guilds/{gid}"
  | .getGuildMember gid uid => s!"/guilds/{gid}/members/{uid}"
  | .addMemberRole gid uid rid => s!"/guilds/{gid}/members/{uid}/roles/{rid}"
  | .removeMemberRole gid uid rid => s!"/guilds/{gid}/members/{uid}/roles/{rid}"
  | .createGlobalCommand aid => s!"/applications/{aid}/commands"
  | .createGuildCommand aid gid => s!"/applications/{aid}/guilds/{gid}/commands"
  | .interactionCallback iid tok => s!"/interactions/{iid}/{tok}/callback"
  | .editOriginalInteraction aid tok => s!"/webhooks/{aid}/{tok}/messages/@original"
  | .createFollowup aid tok => s!"/webhooks/{aid}/{tok}"

def RestRoute.bucketKey : RestRoute → String
  | .getCurrentUser => "GET /users/@me|global"
  | .getGatewayBot => "GET /gateway/bot|global"
  | .getChannel cid => s!"GET /channels/:id|channels/{cid}"
  | .createMessage cid => s!"POST /channels/:id/messages|channels/{cid}"
  | .editMessage cid _ => s!"PATCH /channels/:id/messages/:id|channels/{cid}"
  | .deleteMessage cid _ => s!"DELETE /channels/:id/messages/:id|channels/{cid}"
  | .addReaction cid _ _ => s!"PUT /channels/:id/messages/:id/reactions/:emoji/@me|channels/{cid}"
  | .createThreadFromMessage cid _ => s!"POST /channels/:id/messages/:id/threads|channels/{cid}"
  | .getGuild gid => s!"GET /guilds/:id|guilds/{gid}"
  | .getGuildMember gid _ => s!"GET /guilds/:id/members/:id|guilds/{gid}"
  | .addMemberRole gid _ _ => s!"PUT /guilds/:id/members/:id/roles/:id|guilds/{gid}"
  | .removeMemberRole gid _ _ => s!"DELETE /guilds/:id/members/:id/roles/:id|guilds/{gid}"
  | .createGlobalCommand aid => s!"POST /applications/:id/commands|apps/{aid}"
  | .createGuildCommand _ gid => s!"POST /applications/:id/guilds/:id/commands|guilds/{gid}"
  | .interactionCallback iid _ => s!"POST /interactions/:id/:token/callback|interactions/{iid}"
  | .editOriginalInteraction aid tok => s!"PATCH /webhooks/:id/:token/messages/@original|webhooks/{aid}/{tok}"
  | .createFollowup aid tok => s!"POST /webhooks/:id/:token|webhooks/{aid}/{tok}"

def RestRoute.isInteraction : RestRoute → Bool
  | .interactionCallback _ _ | .editOriginalInteraction _ _ | .createFollowup _ _ => true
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
