import Std.Tactic.BVDecide

namespace FishyDsLib

/-- Discord Permission bit constants matching `model/dc_permissions.h`. -/
def permNone : UInt64 := 0
def permAll : UInt64 := UInt64.ofNat (2 ^ 64 - 1)
def permAdministrator : UInt64 := (1 : UInt64) <<< 3
def permViewChannel : UInt64 := (1 : UInt64) <<< 10
def permSendMessages : UInt64 := (1 : UInt64) <<< 11
def permSendTtsMessages : UInt64 := (1 : UInt64) <<< 12
def permEmbedLinks : UInt64 := (1 : UInt64) <<< 14
def permAttachFiles : UInt64 := (1 : UInt64) <<< 15
def permReadMessageHistory : UInt64 := (1 : UInt64) <<< 16
def permMentionEveryone : UInt64 := (1 : UInt64) <<< 17

/-- Apply a single Discord permission overwrite pair `(deny, allow)`. -/
def applyOverwrite (perms deny allow : UInt64) : UInt64 :=
  (perms &&& (~~~deny)) ||| allow

/-- Discord implicit text-channel permission rules matching `dc_permissions_apply_implicit_text`. -/
def applyImplicitText (perms : UInt64) : UInt64 :=
  if (perms &&& permViewChannel) != permViewChannel then
    permNone
  else if (perms &&& permSendMessages) != permSendMessages then
    perms &&& (~~~(permMentionEveryone ||| permSendTtsMessages ||| permAttachFiles ||| permEmbedLinks))
  else
    perms

/-- Discord timed-out member permission mask matching `dc_permissions_apply_timed_out_mask`. -/
def applyTimedOutMask (perms : UInt64) : UInt64 :=
  perms &&& (permViewChannel ||| permReadMessageHistory)

/-- In Discord overwrite resolution, `allow` always dominates `deny` on overlapping bits. -/
theorem overwrite_allow_dominates (perms deny allow : UInt64) :
    (applyOverwrite perms deny allow &&& allow) = allow := by
  unfold applyOverwrite
  bv_decide

/-- Denied bits that are not re-allowed are cleared. -/
theorem overwrite_deny_clears_disjoint (perms deny allow : UInt64)
    (hdisj : (deny &&& allow) = 0) :
    (applyOverwrite perms deny allow &&& deny) = 0 := by
  unfold applyOverwrite
  bv_decide

/-- Implicit text permissions are zero whenever `VIEW_CHANNEL` is absent. -/
theorem implicit_text_requires_view (perms : UInt64)
    (h : (perms &&& permViewChannel) != permViewChannel) :
    applyImplicitText perms = permNone := by
  unfold applyImplicitText
  simp [h]

/-- Timed-out permission mask is idempotent. -/
theorem timed_out_mask_idempotent (perms : UInt64) :
    applyTimedOutMask (applyTimedOutMask perms) = applyTimedOutMask perms := by
  unfold applyTimedOutMask permViewChannel permReadMessageHistory
  bv_decide

/-- Timed-out members never retain `ADMINISTRATOR` or `SEND_MESSAGES`. -/
theorem timed_out_strips_admin_and_send (perms : UInt64) :
    (applyTimedOutMask perms &&& (permAdministrator ||| permSendMessages)) = 0 := by
  unfold applyTimedOutMask permViewChannel permReadMessageHistory permAdministrator permSendMessages
  bv_decide

end FishyDsLib
