namespace FishyDsLib

/-- Formal specification of Discord API v10 rate-limit verdict matching `http/dc_ratelimit.h`. -/
inductive RlVerdict where
  | allow
  | waitGlobal
  | waitBucket
  | waitInvalidShield
  deriving DecidableEq, Repr, BEq

def RlVerdict.toUInt32 : RlVerdict → UInt32
  | .allow => 0
  | .waitGlobal => 1
  | .waitBucket => 2
  | .waitInvalidShield => 3

/-- Pure formal model of a single-route + global + Cloudflare invalid-request rate limiter. -/
structure RateLimitState where
  globalLimit        : Nat
  globalWindowMs     : Nat
  globalWindowStart  : Nat
  globalCount        : Nat
  globalBlockUntil   : Nat
  invalidLimit       : Nat
  invalidWindowMs    : Nat
  invalidWindowStart : Nat
  invalidCount       : Nat
  invalidBlockUntil  : Nat
  bucketLimit        : Nat
  bucketRemaining    : Nat
  bucketResetAt      : Nat
  hGlobalPos         : 0 < globalLimit
  hGlobalWinPos      : 0 < globalWindowMs
  hInvalidPos        : 0 < invalidLimit
  hInvalidWinPos     : 0 < invalidWindowMs

structure RlDecision where
  verdict : RlVerdict
  waitMs  : Nat
  deriving DecidableEq, Repr

/-- Pure specification of `dc_rl_engine_acquire` on a tracked bucket. -/
def RateLimitState.acquire (s : RateLimitState) (isInteraction : Bool) (nowMs : Nat) :
    RlDecision × RateLimitState :=
  if nowMs < s.invalidBlockUntil then
    ({ verdict := .waitInvalidShield, waitMs := s.invalidBlockUntil - nowMs }, s)
  else if !isInteraction && nowMs < s.globalBlockUntil then
    ({ verdict := .waitGlobal, waitMs := s.globalBlockUntil - nowMs }, s)
  else
    let (gStart, gCount) :=
      if isInteraction then
        (s.globalWindowStart, s.globalCount)
      else if s.globalCount == 0 || nowMs < s.globalWindowStart ||
              nowMs - s.globalWindowStart ≥ s.globalWindowMs then
        (nowMs, 0)
      else
        (s.globalWindowStart, s.globalCount)
    if !isInteraction && gCount ≥ s.globalLimit then
      let winEnd := gStart + s.globalWindowMs
      let wait := if nowMs < winEnd then winEnd - nowMs else 1
      ({ verdict := .waitGlobal, waitMs := wait },
       { s with globalWindowStart := gStart, globalCount := gCount })
    else if s.bucketRemaining == 0 && nowMs < s.bucketResetAt then
      ({ verdict := .waitBucket, waitMs := s.bucketResetAt - nowMs },
       { s with globalWindowStart := gStart, globalCount := gCount })
    else
      let remAfterReset :=
        if s.bucketRemaining == 0 then
          if s.bucketLimit > 0 then s.bucketLimit else 1
        else s.bucketRemaining
      let nextGCount := if isInteraction then gCount else gCount + 1
      ({ verdict := .allow, waitMs := 0 },
       { s with
           globalWindowStart := gStart
           globalCount := nextGCount
           bucketRemaining := remAfterReset - 1 })

/-- Pure specification of invalid-request accounting matching Discord API v10.
    Crucially, `shared` 429s do NOT count toward the 10,000/10-minute Cloudflare ban limit. -/
def countsAsInvalid (httpStatus : Nat) (isShared429 : Bool) : Bool :=
  httpStatus == 401 || httpStatus == 403 || (httpStatus == 429 && !isShared429)

def RateLimitState.recordInvalid (s : RateLimitState) (httpStatus : Nat)
    (isShared429 : Bool) (nowMs : Nat) : RateLimitState :=
  if !countsAsInvalid httpStatus isShared429 then
    s
  else
    let (iStart, iCount) :=
      if s.invalidCount == 0 || nowMs < s.invalidWindowStart ||
         nowMs - s.invalidWindowStart ≥ s.invalidWindowMs then
        (nowMs, 0)
      else
        (s.invalidWindowStart, s.invalidCount)
    let nextCount := iCount + 1
    let nextBlock :=
      if nextCount ≥ s.invalidLimit then
        max s.invalidBlockUntil (iStart + s.invalidWindowMs)
      else
        s.invalidBlockUntil
    { s with
        invalidWindowStart := iStart
        invalidCount := nextCount
        invalidBlockUntil := nextBlock }

/-- Safety theorem 1: Cloudflare invalid-request shield always blocks with positive wait time. -/
theorem acquire_respects_invalid_shield (s : RateLimitState) (isInt : Bool) (nowMs : Nat)
    (hBlocked : nowMs < s.invalidBlockUntil) :
    (s.acquire isInt nowMs).1 = { verdict := .waitInvalidShield, waitMs := s.invalidBlockUntil - nowMs } ∧
    0 < (s.acquire isInt nowMs).1.waitMs := by
  unfold RateLimitState.acquire
  simp [hBlocked]
  omega

/-- Safety theorem 2: Interaction callbacks are never blocked by the global rate limit. -/
theorem interaction_exempt_from_global (s : RateLimitState) (nowMs : Nat) :
    (s.acquire true nowMs).1.verdict ≠ .waitGlobal := by
  unfold RateLimitState.acquire
  split
  · simp
  · split
    · simp at *
    · dsimp
      split
      · simp at *
      · split <;> simp

/-- Safety theorem 3: Exhausted per-route bucket before reset always blocks with positive wait time. -/
theorem exhausted_bucket_blocks (s : RateLimitState) (nowMs : Nat)
    (hNoShield : ¬(nowMs < s.invalidBlockUntil))
    (hEmpty : s.bucketRemaining = 0)
    (hBeforeReset : nowMs < s.bucketResetAt) :
    (s.acquire true nowMs).1 = { verdict := .waitBucket, waitMs := s.bucketResetAt - nowMs } ∧
    0 < (s.acquire true nowMs).1.waitMs := by
  unfold RateLimitState.acquire
  simp [hNoShield, hEmpty, hBeforeReset]
  omega

/-- Safety theorem 4: Discord `shared` 429s never increment the invalid-request counter. -/
theorem shared_429_does_not_increment_invalid (s : RateLimitState) (nowMs : Nat) :
    (s.recordInvalid 429 true nowMs).invalidCount = s.invalidCount := by
  unfold RateLimitState.recordInvalid countsAsInvalid
  rfl

/-- Safety theorem 5: Non-shared 429, 401, and 403 always count as invalid requests. -/
theorem invalid_status_codes_counted :
    countsAsInvalid 401 false = true ∧
    countsAsInvalid 403 false = true ∧
    countsAsInvalid 429 false = true ∧
    countsAsInvalid 429 true = false ∧
    countsAsInvalid 200 false = false := by
  decide

end FishyDsLib
