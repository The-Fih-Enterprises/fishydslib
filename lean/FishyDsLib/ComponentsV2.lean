import FishyDsLib.Status
import FishyDsLib.Discord
import FishyDsLib.Models

/-!
Declarative, type-safe, formally verified Discord Components V2 & Modals V2 DSL.

Structural invariants enforced **at compile time** by the Lean 4 type system:
- `ActionRow` cannot mix buttons and select menus.
- `Section` accessories can ONLY be a `Button` or a `Thumbnail`.
- `Container` cannot nest another `Container` (`ContainerChild` excludes `container`).
- `ModalV2` wraps interactive inputs inside `Label` (`type: 18`) or static `TextDisplay` (`type: 10`).

Dynamic Discord API v10 limits enforced and **formally proved (zero `sorry`s)**:
- Max 40 total components per message (`maxComponentsV2 = 40`)
- Max 4,000 aggregate `TextDisplay` characters (`maxTextDisplayChars = 4000`)
- `IS_COMPONENTS_V2` (`1 <<< 15`) flag always set on validated `MessageV2`
- Max 5 top-level entries per `ModalV2` (`maxModalEntries = 5`)
-/
namespace FishyDsLib.Discord

/-- Escape a string as a compact JSON string literal (RFC 8259). -/
def jsonEscape (s : String) : String :=
  let rec go (cs : List Char) (acc : List Char) : List Char :=
    match cs with
    | [] => ('"' :: acc).reverse
    | c :: rest =>
      match c with
      | '"'  => go rest ('"' :: '\\' :: acc)
      | '\\' => go rest ('\\' :: '\\' :: acc)
      | '\n' => go rest ('n' :: '\\' :: acc)
      | '\r' => go rest ('r' :: '\\' :: acc)
      | '\t' => go rest ('t' :: '\\' :: acc)
      | _    => go rest (c :: acc)
  String.ofList (go s.toList ['"'])

private def joinComma (parts : List String) : String :=
  String.intercalate "," parts

def maxComponentsV2 : Nat := 40
def maxTextDisplayChars : Nat := 4000
def maxModalEntries : Nat := 5

inductive ButtonStyle where
  | primary | secondary | success | danger
  deriving DecidableEq, BEq, Repr

def ButtonStyle.toNat : ButtonStyle → Nat
  | .primary => 1
  | .secondary => 2
  | .success => 3
  | .danger => 4

/-- Type-safe Discord Button (Type 2). Interactive, Link, and Premium styles are distinct constructors. -/
inductive Button where
  | interactive (style : ButtonStyle) (label : String) (customId : String) (disabled : Bool := false)
  | link (label : String) (url : String) (disabled : Bool := false)
  | premium (skuId : Snowflake) (disabled : Bool := false)
  deriving Repr, BEq

def Button.primary (label customId : String) (disabled : Bool := false) : Button :=
  .interactive .primary label customId disabled

def Button.secondary (label customId : String) (disabled : Bool := false) : Button :=
  .interactive .secondary label customId disabled

def Button.success (label customId : String) (disabled : Bool := false) : Button :=
  .interactive .success label customId disabled

def Button.danger (label customId : String) (disabled : Bool := false) : Button :=
  .interactive .danger label customId disabled

def Button.toJson : Button → String
  | .interactive style label customId disabled =>
    let base := [
      "\"type\":2",
      s!"\"style\":{style.toNat}",
      s!"\"label\":{jsonEscape label}",
      s!"\"custom_id\":{jsonEscape customId}"
    ]
    let fields := if disabled then base ++ ["\"disabled\":true"] else base
    "{" ++ joinComma fields ++ "}"
  | .link label url disabled =>
    let base := [
      "\"type\":2",
      "\"style\":5",
      s!"\"label\":{jsonEscape label}",
      s!"\"url\":{jsonEscape url}"
    ]
    let fields := if disabled then base ++ ["\"disabled\":true"] else base
    "{" ++ joinComma fields ++ "}"
  | .premium skuId disabled =>
    let base := [
      "\"type\":2",
      "\"style\":6",
      s!"\"sku_id\":{jsonEscape skuId.toString}"
    ]
    let fields := if disabled then base ++ ["\"disabled\":true"] else base
    "{" ++ joinComma fields ++ "}"

structure SelectOption where
  label : String
  value : String
  description : Option String := none
  isDefault : Bool := false
  deriving Repr, BEq

def SelectOption.toJson (o : SelectOption) : String :=
  let base := [s!"\"label\":{jsonEscape o.label}", s!"\"value\":{jsonEscape o.value}"]
  let withDesc := match o.description with
    | some d => base ++ [s!"\"description\":{jsonEscape d}"]
    | none => base
  let fields := if o.isDefault then withDesc ++ ["\"default\":true"] else withDesc
  "{" ++ joinComma fields ++ "}"

inductive AutoSelectKind where
  | user | role | mentionable | channel
  deriving DecidableEq, BEq, Repr

def AutoSelectKind.typeId : AutoSelectKind → Nat
  | .user => 5
  | .role => 6
  | .mentionable => 7
  | .channel => 8

inductive SelectMenu where
  | string (customId : String) (options : List SelectOption)
      (placeholder : Option String := none) (minValues : Nat := 1) (maxValues : Nat := 1)
      (disabled : Bool := false)
  | auto (kind : AutoSelectKind) (customId : String)
      (placeholder : Option String := none) (minValues : Nat := 1) (maxValues : Nat := 1)
      (disabled : Bool := false)
  deriving Repr, BEq

def SelectMenu.toJson : SelectMenu → String
  | .string cid opts ph minV maxV dis =>
    let base := [
      "\"type\":3",
      s!"\"custom_id\":{jsonEscape cid}",
      s!"\"min_values\":{minV}",
      s!"\"max_values\":{maxV}",
      "\"options\":[" ++ joinComma (opts.map SelectOption.toJson) ++ "]"
    ]
    let withPh := match ph with | some p => base ++ [s!"\"placeholder\":{jsonEscape p}"] | none => base
    let fields := if dis then withPh ++ ["\"disabled\":true"] else withPh
    "{" ++ joinComma fields ++ "}"
  | .auto kind cid ph minV maxV dis =>
    let base := [
      s!"\"type\":{kind.typeId}",
      s!"\"custom_id\":{jsonEscape cid}",
      s!"\"min_values\":{minV}",
      s!"\"max_values\":{maxV}"
    ]
    let withPh := match ph with | some p => base ++ [s!"\"placeholder\":{jsonEscape p}"] | none => base
    let fields := if dis then withPh ++ ["\"disabled\":true"] else withPh
    "{" ++ joinComma fields ++ "}"

/-- Compile-time safe Action Row (Type 1): either 1..5 Buttons OR 1 Select Menu, never mixed. -/
inductive ActionRow where
  | buttons (items : List Button)
  | select (menu : SelectMenu)
  deriving Repr, BEq

def ActionRow.componentCount : ActionRow → Nat
  | .buttons bs => 1 + bs.length
  | .select _ => 2

def ActionRow.toJson : ActionRow → String
  | .buttons bs =>
    "{\"type\":1,\"components\":[" ++ joinComma (bs.map Button.toJson) ++ "]}"
  | .select m =>
    "{\"type\":1,\"components\":[" ++ m.toJson ++ "]}"

structure Thumbnail where
  mediaUrl : String
  description : Option String := none
  spoiler : Bool := false
  deriving Repr, BEq

def Thumbnail.toJson (t : Thumbnail) : String :=
  let base := ["\"type\":11", "{\"url\":" ++ jsonEscape t.mediaUrl ++ "}" |> fun m => "\"media\":" ++ m]
  let withDesc := match t.description with
    | some d => base ++ [s!"\"description\":{jsonEscape d}"]
    | none => base
  let fields := if t.spoiler then withDesc ++ ["\"spoiler\":true"] else withDesc
  "{" ++ joinComma fields ++ "}"

/-- Compile-time safe Section accessory: ONLY a Button (2) or Thumbnail (11). -/
inductive SectionAccessory where
  | button (b : Button)
  | thumbnail (t : Thumbnail)
  deriving Repr, BEq

def SectionAccessory.toJson : SectionAccessory → String
  | .button b => b.toJson
  | .thumbnail t => t.toJson

structure MediaGalleryItem where
  mediaUrl : String
  description : Option String := none
  spoiler : Bool := false
  deriving Repr, BEq

def MediaGalleryItem.toJson (i : MediaGalleryItem) : String :=
  let base := ["\"media\":{\"url\":" ++ jsonEscape i.mediaUrl ++ "}"]
  let withDesc := match i.description with
    | some d => base ++ [s!"\"description\":{jsonEscape d}"]
    | none => base
  let fields := if i.spoiler then withDesc ++ ["\"spoiler\":true"] else withDesc
  "{" ++ joinComma fields ++ "}"

inductive SeparatorSpacing where
  | small | large
  deriving DecidableEq, BEq, Repr

def SeparatorSpacing.toNat : SeparatorSpacing → Nat
  | .small => 1
  | .large => 2

/-- Children permitted inside a Components V2 `Container` (Type 17).
    Nesting a `Container` inside a `Container` is **impossible at compile time**. -/
inductive ContainerChild where
  | textDisplay (content : String)
  | section (texts : List String) (accessory : SectionAccessory)
  | actionRow (row : ActionRow)
  | mediaGallery (items : List MediaGalleryItem)
  | file (attachmentUrl : String) (spoiler : Bool := false)
  | separator (divider : Bool := true) (spacing : SeparatorSpacing := .small)
  deriving Repr, BEq

def ContainerChild.componentCount : ContainerChild → Nat
  | .textDisplay _ => 1
  | .section texts _ => 1 + texts.length + 1
  | .actionRow row => row.componentCount
  | .mediaGallery _ => 1
  | .file _ _ => 1
  | .separator _ _ => 1

def ContainerChild.textChars : ContainerChild → Nat
  | .textDisplay s => s.length
  | .section texts _ => texts.foldl (fun acc t => acc + t.length) 0
  | _ => 0

def ContainerChild.toJson : ContainerChild → String
  | .textDisplay s =>
    "{\"type\":10,\"content\":" ++ jsonEscape s ++ "}"
  | .section texts acc =>
    let comps := texts.map fun t => "{\"type\":10,\"content\":" ++ jsonEscape t ++ "}"
    "{\"type\":9,\"components\":[" ++ joinComma comps ++ "],\"accessory\":" ++ acc.toJson ++ "}"
  | .actionRow row => row.toJson
  | .mediaGallery items =>
    "{\"type\":12,\"items\":[" ++ joinComma (items.map MediaGalleryItem.toJson) ++ "]}"
  | .file url spoiler =>
    let base := ["\"type\":13", "\"file\":{\"url\":" ++ jsonEscape url ++ "}"]
    let fields := if spoiler then base ++ ["\"spoiler\":true"] else base
    "{" ++ joinComma fields ++ "}"
  | .separator div sp =>
    "{\"type\":14,\"divider\":" ++ (if div then "true" else "false") ++ s!",\"spacing\":{sp.toNat}" ++ "}"

/-- Top-level Components V2 message nodes. -/
inductive MessageV2Node where
  | child (c : ContainerChild)
  | container (accentColor : Option UInt32 := none) (spoiler : Bool := false) (children : List ContainerChild)
  deriving Repr, BEq

-- Ergonomic smart constructors matching Discord's mental model
def MessageV2Node.text (content : String) : MessageV2Node := .child (.textDisplay content)
def MessageV2Node.section (texts : List String) (acc : SectionAccessory) : MessageV2Node :=
  .child (.section texts acc)
def MessageV2Node.actionRow (row : ActionRow) : MessageV2Node := .child (.actionRow row)
def MessageV2Node.buttons (bs : List Button) : MessageV2Node := .child (.actionRow (.buttons bs))
def MessageV2Node.select (m : SelectMenu) : MessageV2Node := .child (.actionRow (.select m))
def MessageV2Node.mediaGallery (items : List MediaGalleryItem) : MessageV2Node := .child (.mediaGallery items)
def MessageV2Node.file (url : String) (spoiler : Bool := false) : MessageV2Node := .child (.file url spoiler)
def MessageV2Node.separator (divider : Bool := true) (spacing : SeparatorSpacing := .small) : MessageV2Node :=
  .child (.separator divider spacing)

def MessageV2Node.componentCount : MessageV2Node → Nat
  | .child c => c.componentCount
  | .container _ _ cs => 1 + cs.foldl (fun acc c => acc + c.componentCount) 0

def MessageV2Node.textChars : MessageV2Node → Nat
  | .child c => c.textChars
  | .container _ _ cs => cs.foldl (fun acc c => acc + c.textChars) 0

def MessageV2Node.toJson : MessageV2Node → String
  | .child c => c.toJson
  | .container accent spoiler cs =>
    let base := ["\"type\":17"]
    let withAccent := match accent with
      | some rgb => base ++ [s!"\"accent_color\":{rgb.toNat}"]
      | none => base
    let withSpoiler := if spoiler then withAccent ++ ["\"spoiler\":true"] else withAccent
    let fields := withSpoiler ++ ["\"components\":[" ++ joinComma (cs.map ContainerChild.toJson) ++ "]"]
    "{" ++ joinComma fields ++ "}"

/-- Complete Discord Components V2 message payload (statically excludes legacy `content`/`embeds`). -/
structure MessageV2 where
  nodes : List MessageV2Node
  extraFlags : UInt32 := 0
  mentionSafe : Bool := true
  deriving Repr, BEq

def MessageV2.totalComponents (m : MessageV2) : Nat :=
  m.nodes.foldl (fun acc n => acc + n.componentCount) 0

def MessageV2.totalTextChars (m : MessageV2) : Nat :=
  m.nodes.foldl (fun acc n => acc + n.textChars) 0

def MessageV2.effectiveFlags (m : MessageV2) : UInt32 :=
  m.extraFlags ||| msgFlagIsComponentsV2

def ContainerChild.isValid : ContainerChild → Bool
  | .textDisplay s => !s.isEmpty
  | .section texts _ => !texts.isEmpty && texts.length ≤ 3 && texts.all (fun t => !t.isEmpty)
  | .actionRow (.buttons bs) => !bs.isEmpty && bs.length ≤ 5
  | .actionRow (.select (.string _ opts _ minV maxV _)) =>
    !opts.isEmpty && opts.length ≤ 25 && minV ≤ maxV && maxV ≥ 1 && maxV ≤ opts.length
  | .actionRow (.select (.auto _ _ _ minV maxV _)) =>
    minV ≤ maxV && maxV ≥ 1 && maxV ≤ 25
  | .mediaGallery items => !items.isEmpty && items.length ≤ 10
  | .file url _ => url.startsWith "attachment://" && url.length > 13
  | .separator _ _ => true

def MessageV2Node.isValid : MessageV2Node → Bool
  | .child c => c.isValid
  | .container accent _ cs =>
    let accentOk := match accent with | some rgb => rgb.toNat ≤ 0xFFFFFF | none => true
    accentOk && !cs.isEmpty && cs.all ContainerChild.isValid

def MessageV2.validate (m : MessageV2) : Except Status MessageV2 :=
  if m.nodes.isEmpty then .error .invalidParam
  else if m.totalComponents > maxComponentsV2 then .error .invalidParam
  else if m.totalTextChars > maxTextDisplayChars then .error .invalidParam
  else if !(m.nodes.all MessageV2Node.isValid) then .error .invalidParam
  else .ok m

def MessageV2.toJson (m : MessageV2) : String :=
  let base := [s!"\"flags\":{m.effectiveFlags.toNat}"]
  let withMentions := if m.mentionSafe then base ++ ["\"allowed_mentions\":{\"parse\":[]}"] else base
  let fields := withMentions ++ ["\"components\":[" ++ joinComma (m.nodes.map MessageV2Node.toJson) ++ "]"]
  "{" ++ joinComma fields ++ "}"

/-! ### Formal Proofs for Components V2 Invariants (Zero `sorry`s) -/

theorem messageV2_rejects_over_40_components (m : MessageV2)
    (h : m.totalComponents > maxComponentsV2) :
    m.validate = .error .invalidParam := by
  unfold MessageV2.validate
  split
  · rfl
  · simp_all

theorem messageV2_rejects_over_4000_text_chars (m : MessageV2)
    (h : m.totalTextChars > maxTextDisplayChars) :
    m.validate = .error .invalidParam := by
  unfold MessageV2.validate
  split
  · rfl
  · split
    · rfl
    · simp_all

theorem messageV2_always_sets_v2_flag (m : MessageV2) :
    (m.effectiveFlags &&& msgFlagIsComponentsV2) = msgFlagIsComponentsV2 := by
  unfold MessageV2.effectiveFlags msgFlagIsComponentsV2
  bv_decide

/-! ### Modals V2 (Types 18 Label, 4 TextInput, 19 FileUpload, 21 RadioGroup, 22 CheckboxGroup, 23 Checkbox) -/

inductive TextInputStyle where
  | short | paragraph
  deriving DecidableEq, BEq, Repr

def TextInputStyle.toNat : TextInputStyle → Nat
  | .short => 1
  | .paragraph => 2

inductive ModalField where
  | textInput (customId : String) (style : TextInputStyle := .short)
      (placeholder : Option String := none) (value : Option String := none)
      (minLength : Option Nat := none) (maxLength : Option Nat := none) (required : Bool := true)
  | select (menu : SelectMenu)
  | fileUpload (customId : String) (minValues : Nat := 1) (maxValues : Nat := 1) (required : Bool := true)
  | radioGroup (customId : String) (options : List SelectOption) (required : Bool := true)
  | checkboxGroup (customId : String) (options : List SelectOption)
      (minValues : Nat := 0) (maxValues : Nat := 1) (required : Bool := true)
  | checkbox (customId : String) (defaultChecked : Bool := false)
  deriving Repr, BEq

def ModalField.toJson : ModalField → String
  | .textInput cid style ph val minL maxL req =>
    let base := [
      "\"type\":4",
      s!"\"custom_id\":{jsonEscape cid}",
      s!"\"style\":{style.toNat}",
      "\"required\":" ++ (if req then "true" else "false")
    ]
    let f1 := match ph with | some s => base ++ [s!"\"placeholder\":{jsonEscape s}"] | none => base
    let f2 := match val with | some s => f1 ++ [s!"\"value\":{jsonEscape s}"] | none => f1
    let f3 := match minL with | some n => f2 ++ [s!"\"min_length\":{n}"] | none => f2
    let f4 := match maxL with | some n => f3 ++ [s!"\"max_length\":{n}"] | none => f3
    "{" ++ joinComma f4 ++ "}"
  | .select m => m.toJson
  | .fileUpload cid minV maxV req =>
    "{" ++ joinComma [
      "\"type\":19",
      s!"\"custom_id\":{jsonEscape cid}",
      s!"\"min_values\":{minV}",
      s!"\"max_values\":{maxV}",
      "\"required\":" ++ (if req then "true" else "false")
    ] ++ "}"
  | .radioGroup cid opts req =>
    "{" ++ joinComma [
      "\"type\":21",
      s!"\"custom_id\":{jsonEscape cid}",
      "\"required\":" ++ (if req then "true" else "false"),
      "\"options\":[" ++ joinComma (opts.map SelectOption.toJson) ++ "]"
    ] ++ "}"
  | .checkboxGroup cid opts minV maxV req =>
    "{" ++ joinComma [
      "\"type\":22",
      s!"\"custom_id\":{jsonEscape cid}",
      s!"\"min_values\":{minV}",
      s!"\"max_values\":{maxV}",
      "\"required\":" ++ (if req then "true" else "false"),
      "\"options\":[" ++ joinComma (opts.map SelectOption.toJson) ++ "]"
    ] ++ "}"
  | .checkbox cid defChecked =>
    "{" ++ joinComma [
      "\"type\":23",
      s!"\"custom_id\":{jsonEscape cid}",
      "\"default\":" ++ (if defChecked then "true" else "false")
    ] ++ "}"

inductive ModalEntry where
  | label (label : String) (description : Option String := none) (field : ModalField)
  | textDisplay (content : String)
  deriving Repr, BEq

def ModalEntry.toJson : ModalEntry → String
  | .label lbl desc field =>
    let base := ["\"type\":18", s!"\"label\":{jsonEscape lbl}"]
    let withDesc := match desc with | some d => base ++ [s!"\"description\":{jsonEscape d}"] | none => base
    let fields := withDesc ++ ["\"component\":" ++ field.toJson]
    "{" ++ joinComma fields ++ "}"
  | .textDisplay content =>
    "{\"type\":10,\"content\":" ++ jsonEscape content ++ "}"

structure ModalV2 where
  customId : String
  title : String
  entries : List ModalEntry
  deriving Repr, BEq

def ModalV2.validate (m : ModalV2) : Except Status ModalV2 :=
  if m.customId.isEmpty || m.customId.length > 100 then .error .invalidParam
  else if m.title.isEmpty || m.title.length > 45 then .error .invalidParam
  else if m.entries.isEmpty || m.entries.length > maxModalEntries then .error .invalidParam
  else .ok m

def ModalV2.toInteractionJson (m : ModalV2) : String :=
  "{\"type\":9,\"data\":{" ++ joinComma [
    s!"\"custom_id\":{jsonEscape m.customId}",
    s!"\"title\":{jsonEscape m.title}",
    "\"components\":[" ++ joinComma (m.entries.map ModalEntry.toJson) ++ "]"
  ] ++ "}}"

theorem modalV2_rejects_over_5_entries (m : ModalV2)
    (h : m.entries.length > maxModalEntries) :
    m.validate = .error .invalidParam := by
  unfold ModalV2.validate
  split
  · rfl
  · split
    · rfl
    · simp [h]

end FishyDsLib.Discord
