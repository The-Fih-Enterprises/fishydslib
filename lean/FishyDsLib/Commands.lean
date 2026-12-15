import FishyDsLib.Status
import FishyDsLib.Discord
import FishyDsLib.ComponentsV2

/-!
Declarative, formally verified Discord API v10 Slash Commands & Interaction Responses DSL.
-/
namespace FishyDsLib.Discord

inductive CommandOptionType where
  | subCommand | subCommandGroup | string | integer | boolean
  | user | channel | role | mentionable | number | attachment
  deriving DecidableEq, BEq, Repr

def CommandOptionType.toNat : CommandOptionType → Nat
  | .subCommand => 1
  | .subCommandGroup => 2
  | .string => 3
  | .integer => 4
  | .boolean => 5
  | .user => 6
  | .channel => 7
  | .role => 8
  | .mentionable => 9
  | .number => 10
  | .attachment => 11

structure CommandChoice where
  name : String
  value : String
  deriving Repr, BEq

def CommandChoice.toJson (c : CommandChoice) : String :=
  "{\"name\":" ++ jsonEscape c.name ++ ",\"value\":" ++ jsonEscape c.value ++ "}"

structure CommandOption where
  type : CommandOptionType
  name : String
  description : String
  required : Bool := false
  autocomplete : Bool := false
  choices : List CommandChoice := []
  deriving Repr, BEq

-- Ergonomic constructors
def CommandOption.string (name description : String) (required : Bool := false)
    (autocomplete : Bool := false) (choices : List CommandChoice := []) : CommandOption :=
  { type := .string, name, description, required, autocomplete, choices }

def CommandOption.integer (name description : String) (required : Bool := false) : CommandOption :=
  { type := .integer, name, description, required }

def CommandOption.boolean (name description : String) (required : Bool := false) : CommandOption :=
  { type := .boolean, name, description, required }

def CommandOption.user (name description : String) (required : Bool := false) : CommandOption :=
  { type := .user, name, description, required }

def CommandOption.channel (name description : String) (required : Bool := false) : CommandOption :=
  { type := .channel, name, description, required }

def CommandOption.role (name description : String) (required : Bool := false) : CommandOption :=
  { type := .role, name, description, required }

def CommandOption.attachment (name description : String) (required : Bool := false) : CommandOption :=
  { type := .attachment, name, description, required }

def CommandOption.toJson (o : CommandOption) : String :=
  let base := [
    s!"\"type\":{o.type.toNat}",
    s!"\"name\":{jsonEscape o.name}",
    s!"\"description\":{jsonEscape o.description}"
  ]
  let f1 := if o.required then base ++ ["\"required\":true"] else base
  let f2 := if o.autocomplete then f1 ++ ["\"autocomplete\":true"] else f1
  let f3 := if !o.choices.isEmpty then
      f2 ++ ["\"choices\":[" ++ String.intercalate "," (o.choices.map CommandChoice.toJson) ++ "]"]
    else f2
  "{" ++ String.intercalate "," f3 ++ "}"

def maxCommandOptions : Nat := 25

structure SlashCommand where
  name : String
  description : String
  options : List CommandOption := []
  defaultMemberPermissions : Option UInt64 := none
  nsfw : Bool := false
  deriving Repr, BEq

def SlashCommand.validate (cmd : SlashCommand) : Except Status SlashCommand :=
  if cmd.name.isEmpty || cmd.name.length > 32 then .error .invalidParam
  else if cmd.description.isEmpty || cmd.description.length > 100 then .error .invalidParam
  else if cmd.options.length > maxCommandOptions then .error .invalidParam
  else .ok cmd

def SlashCommand.toJson (cmd : SlashCommand) : String :=
  let base := [
    "\"type\":1",
    s!"\"name\":{jsonEscape cmd.name}",
    s!"\"description\":{jsonEscape cmd.description}"
  ]
  let f1 := if !cmd.options.isEmpty then
      base ++ ["\"options\":[" ++ String.intercalate "," (cmd.options.map CommandOption.toJson) ++ "]"]
    else base
  let f2 := match cmd.defaultMemberPermissions with
    | some p => f1 ++ [s!"\"default_member_permissions\":{jsonEscape (toString p)}"]
    | none => f1
  let f3 := if cmd.nsfw then f2 ++ ["\"nsfw\":true"] else f2
  "{" ++ String.intercalate "," f3 ++ "}"

theorem slashCommand_rejects_empty_name (cmd : SlashCommand) (h : cmd.name.isEmpty = true) :
    cmd.validate = .error .invalidParam := by
  unfold SlashCommand.validate
  simp [h]

theorem slashCommand_rejects_over_25_options (cmd : SlashCommand)
    (h : cmd.options.length > maxCommandOptions) :
    cmd.validate = .error .invalidParam := by
  unfold SlashCommand.validate
  split
  · rfl
  · split
    · rfl
    · simp_all

/-- Typed Discord API v10 Interaction Callback responses. -/
inductive InteractionResponse where
  | pong
  | replyText (content : String) (ephemeral : Bool := false)
  | replyV2 (msg : MessageV2) (ephemeral : Bool := false)
  | defer (ephemeral : Bool := false)
  | deferUpdate
  | updateMessageV2 (msg : MessageV2)
  | autocomplete (choices : List CommandChoice)
  | modal (m : ModalV2)
  deriving Repr, BEq

def InteractionResponse.toJson : InteractionResponse → String
  | .pong => "{\"type\":1}"
  | .replyText content ephemeral =>
    let flagsField := if ephemeral then [s!"\"flags\":{msgFlagEphemeral.toNat}"] else []
    let fields := [s!"\"content\":{jsonEscape content}", "\"allowed_mentions\":{\"parse\":[]}"] ++ flagsField
    "{\"type\":4,\"data\":{" ++ String.intercalate "," fields ++ "}}"
  | .replyV2 msg ephemeral =>
    let effMsg := if ephemeral then { msg with extraFlags := msg.extraFlags ||| msgFlagEphemeral } else msg
    "{\"type\":4,\"data\":" ++ effMsg.toJson ++ "}"
  | .defer ephemeral =>
    if ephemeral then
      "{\"type\":5,\"data\":{\"flags\":" ++ toString msgFlagEphemeral.toNat ++ "}}"
    else
      "{\"type\":5}"
  | .deferUpdate => "{\"type\":6}"
  | .updateMessageV2 msg =>
    "{\"type\":7,\"data\":" ++ msg.toJson ++ "}"
  | .autocomplete choices =>
    "{\"type\":8,\"data\":{\"choices\":[" ++
    String.intercalate "," (choices.map CommandChoice.toJson) ++ "]}}"
  | .modal m => m.toInteractionJson

end FishyDsLib.Discord
