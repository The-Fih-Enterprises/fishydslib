import FishyDsLib.Status
import FishyDsLib.Discord

namespace FishyDsLib.Discord

/-- Discord API v10 User model (replaces legacy C `dc_user_t`). -/
structure User where
  id : Snowflake
  username : String
  globalName : Option String := none
  bot : Bool := false
  system : Bool := false
  deriving Repr, BEq

/-- Discord API v10 Channel types. -/
inductive ChannelType where
  | guildText
  | dm
  | guildVoice
  | groupDm
  | guildCategory
  | guildAnnouncement
  | announcementThread
  | publicThread
  | privateThread
  | guildStageVoice
  | guildForum
  | guildMedia
  deriving DecidableEq, BEq, Repr

/-- Discord API v10 Message flags bitset. -/
def msgFlagIsComponentsV2 : UInt32 := (1 : UInt32) <<< 15
def msgFlagEphemeral : UInt32 := (1 : UInt32) <<< 6
def msgFlagSuppressEmbeds : UInt32 := (1 : UInt32) <<< 2

/-- Discord API v10 Components V2 typed constructors (replaces C `dc_components_v2.h`). -/
inductive ComponentV2 where
  | textDisplay (content : String)
  | separator (divider : Bool := true) (spacing : UInt8 := 1)
  | button (label : String) (customId : String) (style : UInt8 := 1) (disabled : Bool := false)
  | container (accentColor : Option UInt32) (children : List ComponentV2)
  deriving Repr, BEq

/-- Discord API v10 Message creation payload with formally verified validation rules. -/
structure MessagePayload where
  content : Option String := none
  componentsV2 : List ComponentV2 := []
  flags : UInt32 := 0
  tts : Bool := false
  deriving Repr, BEq

def MessagePayload.usesComponentsV2 (p : MessagePayload) : Bool :=
  !p.componentsV2.isEmpty || ((p.flags &&& msgFlagIsComponentsV2) != 0)

def MessagePayload.effectiveFlags (p : MessagePayload) : UInt32 :=
  if p.usesComponentsV2 then p.flags ||| msgFlagIsComponentsV2 else p.flags

/-- Discord API v10 payload validator:
    - Components V2 messages cannot include legacy `content`
    - Legacy `content` must not exceed 2,000 Unicode characters
    - Payload cannot be completely empty -/
def MessagePayload.validate (p : MessagePayload) : Except Status MessagePayload :=
  if p.usesComponentsV2 then
    match p.content with
    | some c => if c.isEmpty then .ok { p with flags := p.effectiveFlags } else .error .invalidParam
    | none => if p.componentsV2.isEmpty then .error .invalidParam else .ok { p with flags := p.effectiveFlags }
  else
    match p.content with
    | none => .error .invalidParam
    | some c =>
      if c.isEmpty || c.length > 2000 then .error .invalidParam
      else .ok p

/-- Formal guarantee: Components V2 payloads with non-empty legacy `content` are ALWAYS rejected. -/
theorem componentsV2_forbids_legacy_content (p : MessagePayload) (c : String)
    (hv2 : p.usesComponentsV2 = true)
    (hcontent : p.content = some c)
    (hnonempty : c.isEmpty = false) :
    p.validate = .error .invalidParam := by
  unfold MessagePayload.validate
  simp [hv2, hcontent, hnonempty]

/-- Formal guarantee: Legacy messages exceeding Discord's 2,000-char limit are ALWAYS rejected. -/
theorem content_exceeding_2000_rejected (p : MessagePayload) (c : String)
    (hnotv2 : p.usesComponentsV2 = false)
    (hcontent : p.content = some c)
    (htoolong : 2000 < c.length) :
    p.validate = .error .invalidParam := by
  unfold MessagePayload.validate
  have hgt : c.length > 2000 := htoolong
  simp [hnotv2, hcontent, hgt]

end FishyDsLib.Discord
