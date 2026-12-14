import FishyDsLib

open FishyDsLib

private def verifyStatusDiff : IO Bool := do
  let mut ok := true
  for code in [100, 200, 201, 202, 204, 304, 400, 401, 403, 404, 405, 409, 418, 429, 500, 502, 503, 504, 599, 600] do
    let expected := (Status.fromHttp code).toUInt32
    let actual := FFI.statusFromHttp code.toUInt32
    if expected != actual then
      IO.eprintln s!"FAIL statusFromHttp({code}): expected={expected} actual={actual}"
      ok := false
  for st in [0, 1, 2, 7, 11, 12, 13, 14, 15, 22, 23, 25] do
    let expected := (Status.ofUInt32 st.toUInt32).isRecoverable
    let actual := FFI.statusIsRecoverable st.toUInt32
    if expected != actual then
      IO.eprintln s!"FAIL statusIsRecoverable({st}): expected={expected} actual={actual}"
      ok := false
  return ok

private def verifySnowflakeDiff : IO Bool := do
  let mut ok := true
  -- Deterministic pseudorandom sweep across 2,000 snowflakes
  let mut seed : UInt64 := 0x9E3779B97F4A7C15
  for i in [:2000] do
    seed := seed * 6364136223846793005 + 1442695040888963407
    let offset : UInt64 := seed &&& (((1 : UInt64) <<< 42) - 1)
    let ts : UInt64 := UInt64.ofNat discordEpoch + offset
    let w : UInt8 := ((seed >>> 42) &&& 0x1F).toUInt8
    let p : UInt8 := ((seed >>> 47) &&& 0x1F).toUInt8
    let inc : UInt16 := ((seed >>> 52) &&& 0xFFF).toUInt16

    let expected := composeSnowflakeU64 ts w p inc
    let (st, actual) := FFI.snowflakeCompose ts w p inc
    if st != 0 || actual != expected then
      IO.eprintln s!"FAIL snowflakeCompose[{i}]: st={st} expected={expected} actual={actual}"
      ok := false
      break

    if FFI.snowflakeTimestamp actual != ts ||
       FFI.snowflakeWorkerId actual != w ||
       FFI.snowflakeProcessId actual != p ||
       FFI.snowflakeIncrement actual != inc then
      IO.eprintln s!"FAIL snowflake extract roundtrip[{i}]"
      ok := false
      break

    let formatted := FFI.snowflakeToString actual
    let (pst, parsed) := FFI.snowflakeFromString formatted
    if pst != 0 || parsed != actual then
      IO.eprintln s!"FAIL snowflake string roundtrip[{i}]: s='{formatted}' pst={pst} parsed={parsed} expected={actual}"
      ok := false
      break

  -- Edge values: 0, UINT64_MAX, overflow, empty, non-digit
  for edge in [0, 1, 9, 10, 99, 100, 175928847299117063, 18446744073709551615] do
    let u := UInt64.ofNat edge
    let s := FFI.snowflakeToString u
    let (pst, parsed) := FFI.snowflakeFromString s
    if pst != 0 || parsed != u then
      IO.eprintln s!"FAIL edge snowflake {edge}: s='{s}' pst={pst} parsed={parsed}"
      ok := false

  for bad in ["", "123a", "-1", "18446744073709551616", "999999999999999999999"] do
    let (pst, _) := FFI.snowflakeFromString bad
    if pst == 0 then
      IO.eprintln s!"FAIL invalid snowflake accepted: '{bad}'"
      ok := false

  return ok

private def verifyCoreBuffers : IO Bool := do
  let mut ok := true
  for cap in [1, 7, 16, 63, 1024] do
    let rc := FFI.ringVerifyOps cap.toUInt32 500
    if rc != 0 then
      IO.eprintln s!"FAIL ringVerifyOps(cap={cap}) rc={rc}"
      ok := false
  for blk in [64, 256, 4096] do
    let rc := FFI.arenaVerifyOps blk.toUInt32 400
    if rc != 0 then
      IO.eprintln s!"FAIL arenaVerifyOps(blk={blk}) rc={rc}"
      ok := false
  return ok

private def verifyRateLimitAndGatewayDiff : IO Bool := do
  let mut ok := true
  let rlRc := FFI.rateLimitVerifySuite ()
  if rlRc != 0 then
    IO.eprintln s!"FAIL rateLimitVerifySuite rc={rlRc}"
    ok := false

  let gwRc := FFI.gwFsmVerifyLifecycle ()
  if gwRc != 0 then
    IO.eprintln s!"FAIL gwFsmVerifyLifecycle rc={gwRc}"
    ok := false

  -- Differential verification of ALL Discord Gateway v10 close codes (4000..4015) against GatewayFsm.lean
  for code in [1000, 1001, 4000, 4001, 4002, 4003, 4004, 4005, 4007, 4008, 4009, 4010, 4011, 4012, 4013, 4014] do
    for hasSession in [false, true] do
      for hasSeq in [false, true] do
        let st : GwFsmState :=
          { GwFsmState.init with hasSession := hasSession, hasSeq := hasSeq, lastSeq := 42 }
        let expected := (st.onClose code).1.toUInt32
        let actual := FFI.gwCloseAction code.toUInt32 hasSession hasSeq
        if expected != actual then
          IO.eprintln s!"FAIL gwCloseAction(code={code}, sess={hasSession}, seq={hasSeq}): expected={expected} actual={actual}"
          ok := false
  return ok

def main : IO UInt32 := do
  let sOk ← verifyStatusDiff
  let sfOk ← verifySnowflakeDiff
  let bufOk ← verifyCoreBuffers
  let protoOk ← verifyRateLimitAndGatewayDiff
  if sOk && sfOk && bufOk && protoOk then
    IO.println "PASS: Lean 4 formal proofs + C FFI differential verification (core, ratelimit, gateway_fsm)"
    pure 0
  else
    IO.eprintln "FAIL: Differential verification detected mismatches!"
    pure 1
