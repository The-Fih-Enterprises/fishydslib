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
  for cap in [1, 16, 64, 129] do
    let rc := FFI.slabVerifyOps 48 cap.toUInt32
    if rc != 0 then
      IO.eprintln s!"FAIL slabVerifyOps(cap={cap}) rc={rc}"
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

private def verifyUpperLevelLeanApi : IO Bool := do
  let mut ok := true

  match Discord.Snowflake.parse? "175928847299117063" with
  | some sf =>
    if sf.toString != "175928847299117063" then
      IO.eprintln "FAIL Discord.Snowflake roundtrip"
      ok := false
  | none =>
    IO.eprintln "FAIL Discord.Snowflake.parse?"
    ok := false

  -- Components V2 validation checks
  let badV2 : Discord.MessagePayload :=
    { content := some "legacy text", componentsV2 := [.textDisplay "hello"] }
  match badV2.validate with
  | .error .invalidParam => pure ()
  | _ =>
    IO.eprintln "FAIL Components V2 should reject non-empty legacy content"
    ok := false

  let goodV2 : Discord.MessagePayload :=
    { componentsV2 := [.container none [.textDisplay "FishyDsLib Lean 4"]] }
  match goodV2.validate with
  | .ok validated =>
    if (validated.flags &&& Discord.msgFlagIsComponentsV2) == 0 then
      IO.eprintln "FAIL Components V2 did not set IS_COMPONENTS_V2 flag"
      ok := false
  | .error _ =>
    IO.eprintln "FAIL valid Components V2 rejected"
    ok := false

  -- Live GC-finalized C FFI handles: RestRateLimiter & GatewaySession
  let rl ← Discord.RestRateLimiter.create (globalLimit := 2) (globalWinMs := 1000)
  let msgRoute := Discord.RestRoute.createMessage ⟨987654321098765432⟩
  let (v1, _) ← rl.acquire msgRoute 5000
  let (v2, _) ← rl.acquire msgRoute 5000
  let (v3, w3) ← rl.acquire msgRoute 5000
  if v1 != .allow || v2 != .allow || v3 != .waitGlobal || w3 != 1000 then
    IO.eprintln s!"FAIL RestRateLimiter live handle: v1={repr v1} v2={repr v2} v3={repr v3} w3={w3}"
    ok := false
  let interRoute := Discord.RestRoute.interactionCallback ⟨12345⟩ "tok"
  let (vi, _) ← rl.acquire interRoute 5000
  if vi != .allow then
    IO.eprintln "FAIL RestRateLimiter interaction exemption"
    ok := false

  let gw ← Discord.GatewaySession.create
  let a1 ← gw.onHello 41250
  let d1 ← gw.onDispatch 1 true false
  let dDup ← gw.onDispatch 1 false false
  let a2 ← gw.onHeartbeatTick
  let aZombie ← gw.onHeartbeatTick
  let aFatal ← gw.onClose 4004
  if a1 != .sendIdentify || !d1 || dDup || a2 != .sendHeartbeat ||
     aZombie != .reconnectResume || aFatal != .fatalStop then
    IO.eprintln "FAIL GatewaySession live handle lifecycle"
    ok := false

  return ok

private def verifyAsyncMultiCoreAndBot : IO Bool := do
  let mut ok := true

  -- 1. Differential verification: SplitMix64 affinity mapping (Lean spec vs C FFI)
  let hwCores := Async.WorkerRuntime.hardwareCores
  if hwCores == 0 then
    IO.eprintln "FAIL runtimeHardwareCores returned 0"
    ok := false
  for key in [0, 1, 42, 175928847299117063, 987654321098765432, 18446744073709551615] do
    for wc in [1, 4, 8, 16, 20] do
      let expected := workerForKeySpec (UInt64.ofNat key) wc.toUInt32
      let actual := FFI.runtimeWorkerForKey (UInt64.ofNat key) wc.toUInt32
      if expected != actual then
        IO.eprintln s!"FAIL workerForKey diff (key={key}, wc={wc}): expected={expected} actual={actual}"
        ok := false

  -- 2. Live lock-free SPSC channel handle
  let spsc ← Async.SpscChannel.create 64
  let cap ← spsc.capacity
  if cap < 64 then
    IO.eprintln s!"FAIL SpscChannel capacity={cap}"
    ok := false
  for i in [:64] do
    let pushed ← spsc.tryPush (UInt64.ofNat (1000 + i))
    if !pushed then
      IO.eprintln s!"FAIL SpscChannel push {i}"
      ok := false
  let fullPush ← spsc.tryPush 9999
  if fullPush then
    IO.eprintln "FAIL SpscChannel should reject push when full"
    ok := false
  for i in [:64] do
    let popped ← spsc.tryPop
    if popped != some (UInt64.ofNat (1000 + i)) then
      IO.eprintln s!"FAIL SpscChannel FIFO pop {i}: got {repr popped}"
      ok := false

  -- 3. Live C multi-core runtime executing parallel sharded tasks across cores
  let rt ← Async.WorkerRuntime.create (workerCount := 0)
  let wc ← rt.workerCount
  let (completed, workerMask) ← rt.parallelDispatch 4096
  if completed != 4096 then
    IO.eprintln s!"FAIL WorkerRuntime parallelDispatch: completed={completed}"
    ok := false
  if wc > 1 && workerMask == 0 then
    IO.eprintln "FAIL WorkerRuntime workerMask was 0"
    ok := false

  -- 4. Ergonomic multi-core Lean 4 Bot API (parallel affinity-sharded event dispatch + validated REST)
  let counter ← IO.mkRef (0 : Nat)
  let baseBot ← Discord.Bot.create { token := "test-token", shardCount := 4, workerCount := 0 }
  let bot := baseBot.onMessage fun _msg => do
    counter.modify (· + 1)

  let mut events : Array Discord.GatewayEvent := Array.mkEmpty 200
  for i in [:200] do
    let guildId : Discord.Snowflake := ⟨UInt64.ofNat (1000000 + (i % 32))⟩
    let chanId : Discord.Snowflake := ⟨UInt64.ofNat (2000000 + i)⟩
    let msg : Discord.MessageEvent := {
      id := ⟨UInt64.ofNat (3000000 + i)⟩
      channelId := chanId
      guildId := some guildId
      author := { id := ⟨42⟩, username := "fishy" }
      content := s!"ping #{i}"
    }
    events := events.push (.messageCreate msg)

  let processed ← bot.dispatchBatchParallel events
  let handledCount ← counter.get
  if processed != 200 || handledCount != 200 then
    IO.eprintln s!"FAIL Bot.dispatchBatchParallel: processed={processed} handled={handledCount}"
    ok := false

  -- Validated Components V2 send through Bot
  let outcome ← bot.prepareSendMessage ⟨2000000⟩ { componentsV2 := [.textDisplay "Multi-core Lean Bot!"] } 10000
  match outcome with
  | .readyToDispatch _ validated =>
    if (validated.flags &&& Discord.msgFlagIsComponentsV2) == 0 then
      IO.eprintln "FAIL Bot.prepareSendMessage missing Components V2 flag"
      ok := false
  | other =>
    IO.eprintln s!"FAIL Bot.prepareSendMessage unexpected outcome: {repr other}"
    ok := false

  IO.println s!"INFO: Multi-core runtime verified on {wc} hardware cores (C worker bitmask=0x{String.ofList (Nat.toDigits 16 workerMask.toNat)})"
  return ok

def main : IO UInt32 := do
  let sOk ← verifyStatusDiff
  let sfOk ← verifySnowflakeDiff
  let bufOk ← verifyCoreBuffers
  let protoOk ← verifyRateLimitAndGatewayDiff
  let upperOk ← verifyUpperLevelLeanApi
  let asyncOk ← verifyAsyncMultiCoreAndBot
  if sOk && sfOk && bufOk && protoOk && upperOk && asyncOk then
    IO.println "PASS: Lean 4 formal proofs + C FFI differential + multi-core async Bot runtime verified"
    pure 0
  else
    IO.eprintln "FAIL: Verification detected mismatches!"
    pure 1
