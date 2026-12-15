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
def msgFlagSuppressNotifications : UInt32 := (1 : UInt32) <<< 12

end FishyDsLib.Discord
