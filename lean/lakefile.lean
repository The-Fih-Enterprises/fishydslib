import Lake
open Lake DSL System

package FishyDsLib where
  version := v!"0.2.0"

def cCoreSources : Array FilePath := #[
  FilePath.mk "c" / "fishyds_lean_ffi.c",
  FilePath.mk ".." / "core" / "dc_status.c",
  FilePath.mk ".." / "core" / "dc_alloc.c",
  FilePath.mk ".." / "core" / "dc_arena.c",
  FilePath.mk ".." / "core" / "dc_ring.c",
  FilePath.mk ".." / "core" / "dc_slab.c",
  FilePath.mk ".." / "core" / "dc_spsc.c",
  FilePath.mk ".." / "core" / "dc_runtime.c",
  FilePath.mk ".." / "core" / "dc_snowflake.c",
  FilePath.mk ".." / "core" / "dc_string.c",
  FilePath.mk ".." / "core" / "dc_platform.c",
  FilePath.mk ".." / "http" / "dc_ratelimit.c",
  FilePath.mk ".." / "gw" / "dc_gateway_fsm.c"
]

extern_lib libfishyds_lean_core pkg := do
  let mut oJobs : Array (Job FilePath) := #[]
  let leanInc := (← getLeanIncludeDir).toString
  let rootInc := (pkg.dir / "..").toString
  let coreInc := (pkg.dir / ".." / "core").toString
  -- Allow overriding compiler via FISHYDS_CC / CC (useful on Windows where Lake prepends its minimal clang to PATH)
  let cc := (← IO.getEnv "FISHYDS_CC").getD ((← IO.getEnv "CC").getD "clang")
  let flags := #["-std=c17", "-O2", "-I", leanInc, "-I", rootInc, "-I", coreInc]
  for idx in [:cCoreSources.size] do
    let rel := cCoreSources[idx]!
    let srcJob ← inputBinFile (pkg.dir / rel)
    let oFile := pkg.buildDir / "c" / s!"obj_{idx}.o"
    let job ← buildO oFile srcJob flags #[] cc getLeanTrace
    oJobs := oJobs.push job
  let libFile := pkg.staticLibDir / nameToStaticLib "fishyds_lean_core"
  buildStaticLib libFile oJobs

lean_lib FishyDsLib where
  moreLinkObjs := #[libfishyds_lean_core]

@[default_target]
lean_exe fishyds_verify where
  root := `VerifyMain
  moreLinkObjs := #[libfishyds_lean_core]
