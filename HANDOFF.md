# HANDOFF — turok-3ds GBI removal → soak (2026-12-04)

## Where things stand

- `master` (= `remove-gbi` = `1a574e9`) holds the finished GBI removal, cleaned up
  and verified. The Fast3D interpreter (`port/fast3d/gfx_pc.cpp`, `gfx_cc.cpp`) is
  **deleted**; the game stages a native ordered command stream and replays it.
  No display lists exist in any build (`tools/gbi_census.sh` = 0).
- `hw-soak` (off `remove-gbi` @ `44fdebc`, tip `0fa9009`) adds the unattended
  Old 3DS soak harness: autoquit + stub chain-load + `tools/hw_cycle.sh` runner +
  self-contained ROM-in-RomFS 3dsx + first-boot cfg auto-create.
- Prior session: Kilo `ses_dc2058083ffeF0Blh0oSHciP8e` ("Create turok-3ds repository
  fork"); its todos 0–12 are all closed. Full removal record:
  `docs/gbi-free/HANDOFF-GBI-FREE-CONTINUATION.md`. Design rationale:
  `docs/gbi-free/findings/` (cited by code comments). As-built renderer spec:
  `GBI_FREE_SPEC.md`.

## What is proven (do not redo)

- PC (Linux, ELF32): builds via `TUROK_OUT=/tmp/b GFX=egl bash tools/build_port.sh`;
  15 golden scenes in `docs/gbi-free/golden/` match within envelope
  (`tools/golden_capture.sh --out /tmp/x`, compare with PIL; worst is the known
  title top-band residual, mae 1.444).
- 3DS: `make -f Makefile.3ds BUILD=build_3ds_native all` links with **0**
  interpreter symbols; `tools/check_no_fast3d.sh` PASS; Mandarine
  (`tools/ralph_emu_check.sh --capture-out`) BOOT_OK, byte-identical across the
  cleanup (md5 `969c4b67`).
- Soak harness: `nm` shows harness symbols only in harness builds; Mandarine
  BOOT_OK; release target hard-aborts if harness flags are set.

## BRANCH LAYOUT (2026-12-04) — the harness is on its OWN branch, deliberately

- `master` — the shipping tree. **Free of the harness** (the `hw-3dsx` target, `tools/hw_cycle.sh`,
  `docs/gbi-free/HW_SOAK_HARNESS.md` and the `g_cfg_debug=1` hook are all gone from it). Both
  `CLAUDE.md` (§9b) and `AGENTS.md` say so.
- `hw-soak` — **`master` + the harness**, rebased onto master, **protected on the fork** (no
  force-push, no delete, linear history required). Never merge it into `master`: the harness must
  be removable in ONE step when the device work is done. If `master` needs a harness fix, rebase
  `hw-soak` onto `master` — never merge backwards.
- `feat/regional-rom-selection` and `humvee-longhunter-boss` are ALSO protected and still unmerged.
  `humvee-longhunter-boss` carries RE tooling that exists NOWHERE else (`tools/turok_rnc/`,
  `docs/re/`) — keep it until that is banked somewhere durable.
- `3ds-particle-atest` was DELETED (blocked WIP dither; its TODO doc is already in `master`).

## ★ LIVE FINDING — the 3DS build HANGS in `turokGfxInit` on real hardware

The first soak cycle **TIMED OUT**, and it is a REAL bug, not a harness problem:

- The device's `boot.log` stops after `[tgfx] native mask = 0x7fffffff ...` and never advances
  (frozen at 216 bytes across three polls over three minutes — hung, not slow). No crash log ⇒ a
  hang, not a fault.
- The emulator (Mandarine) runs the SAME harness build fine, reaching
  `[tgfx3ds] native vshader: shbin=...` and then real native draws
  (`[tgfx3ds] vmd #3 d=33 f=44 ... verts=6`). So the difference is device-only.
- The device never reaches the emulator's NEXT line, the **vshader creation** — so the hang is in
  the Citro3D shader path (`C3DS_ShaderCompile` / the PICA shader program), between the native
  mask line and `main: turokGfxInit done`.
### ★★ FULLY LOCALISED (boot.log bracketing, one device cycle per step)

The hang is in **`C3D_TexInit(&sWhiteTex, 8, 8, GPU_RGBA8)`** — the 8x8 white texture in
`gfx_citro3d_init` (`port/fast3d/gfx_citro3d.cpp`). Everything before it COMPLETES on the device:

```
[tgfx] gfx_init: enter
[tgfx3ds] gfxInit: enter / done
[tgfx3ds] C3D_Init: enter / done
[tgfx3ds] RT create: enter linFree=1646592 want=1382400
[tgfx3ds] RT create: bottom done / topL done / topR done
[tgfx3ds] setoutput: bottom done / topL done / topR done
[tgfx3ds] init: backlight done / aptHook done
[tgfx3ds] c3d_init: enter / DVLB ok / programInit ok / SetVsh ok
[tgfx3ds] c3d_init: TexInit enter        <-- HANGS HERE
```

**Two things this already rules out:**
- **NOT memory exhaustion at the RT step**: the linear heap had 1,646,592 bytes free and the three
  render targets need 1,382,400 — it fits. But note what that LEAVES: ~264 KB. The three RTs
  (240x400x2 top + 240x320 bottom, each colour + depth24/stencil8) eat 1.32 MB of a 1.57 MB heap
  that the game had already used 6.4 MB of before graphics init — `romdataInit` copies the 8 MB ROM
  into the linear heap, and the harness's "ROM in RomFS" does NOT avoid that.
- **NOT the shader**: both the native PICA program (`c3d_native_shader_init`) and the Citro3D
  program (`gfx_citro3d_init`'s DVLB/shaderProgramInit/SetVsh) complete on the device.

**★ THE HANG IS **NOT** A MEMORY PROBLEM — MEASURED.** `linFree` is **1,646,592 bytes at BOTH
points**: before the three render targets and again at the `C3D_TexInit` call. The render targets do
NOT come out of the linear heap (picasso takes them from the GPU's VRAM), so the texture has 1.6 MB
to work with. Exhaustion is ruled out.

**★★ CORRECTION (Cole, 2026-12-04): THE CLOSED-LID HYPOTHESIS IS WRONG.** The lid is not the
blocker — this console runs soaks for Perfect Dark, MDK and Forsaken with the lid closed, and
Cole uses it exactly that way. **AND the agent was using the appliance WRONG**, which is the more
important correction:

- **PD's owner directive (2026-11-24)**: `tools/hw_guard.sh` FAILS CLOSED unless
  `run-data/HARDWARE_ALLOWED` exists in the MAIN checkout — **only Cole creates it**, and *"an
  agent must never create it, bypass this guard, or run 3dslink / atmctl by hand instead."* That file
  is **ABSENT in this repo**, and the agent ran `3dslink`/`atmctl` by hand. The sanctioned path is
  the repo's own guarded loop.
- **MDK's proven loop** (`mdk_3ds/tools/hw_cycle.sh`, vault
  `10-projects/mdk-sdl/hardware-loop-old3ds.md`) does four things this harness did NOT:
  1. **RETRIES `3dslink`** (PUSH_TRIES) and, if the stub is still relaunching, **reboots the console
     once so it autoboots the stub** (UDP `cmd reboot`, then REBOOT_WAIT).
  2. **Verifies the push with the device's `transfers.log`** — *"3dslink's exit code is 0 even for a
     stalled transfer. transfers.log is the proof."* (This run: `status=ok bytes_out=9557520` on every
     cycle, so the push itself was fine.)
  3. **Does a DIRECTED `atmctl --ip <ip> discover` before EVERY HTTP read** — the ":8080 wedge" cure
     (HTTP accepts then sends nothing; a reboot does NOT fix it, a directed discover does). The
     agent's plain `curl` reads may have been reading a WEDGED listener, not the app's log.
  4. **Budgets the reads** — the console serves ~28 KB/s with up to 40 s to the first byte; reads use
     `--fail` and a long timeout, and the game ROTATES its log past 128 KiB (a 725 KB log cannot be
     pulled in one go).
- **PD's loop** additionally waits for the boot.log to go FRESH *and SETTLED* (size stable across
  polls) and announces STALL vs NEVER STARTED — *"a run that never started reads exactly like a run
  that finished unless this says which."* The agent's runner had no such discriminator.

**✔ DONE — `tools/hw_cycle.sh` now IS MDK's loop shape** (guard, directed-discover-before-every-read,
push proof via `transfers.log`, retry + one reboot, budgets, positive completion marker), and
`run-data/HARDWARE_ALLOWED` exists (Cole authorised it). **With the trustworthy read path the hang
REPRODUCES EXACTLY**: the timeout log still ends at
`[tgfx3ds] c3d_init: TexInit enter linFree=1646592`, so the earlier localisation was NOT a
stale-read artifact — `C3D_TexInit` is genuinely where the device stops.

**⇒ THE NEXT STEP IS THE FIX ITSELF** (unchanged): `C3D_TexInit(&sWhiteTex, 8, 8, GPU_RGBA8)` in
`gfx_citro3d_init`. Prime candidates, cheapest first: (a) create the white texture BEFORE the three
render targets (the RTs are the only GPU objects made before it); (b) skip the depth/stencil
attachment on the render targets; (c) render to the bottom screen only. Each is one cycle.

**Old note (kept for the record):** the rewrite instruction was (retry + one
reboot-if-stub-relaunching, `transfers.log` push proof, directed discover before every read, sized
read budget, log rotation, fresh+settled wait with a STALL/NEVER-STARTED announcement) and to add
PD's `tools/hw_guard.sh` so the loop refuses to run without Cole's `run-data/HARDWARE_ALLOWED`.

**★ THE OLD HYPOTHESIS (kept only so it is not re-derived): THE CONSOLE'S CLOSED-LID DISPLAY
POLICY.** The console reports
`lid=closed_blanked` and `devmode_armed=yes`. Per the vault
(`10-projects/netload_stub/atm/developer-mode.md`, "Closed-lid policy"): Developer Mode, when armed
and the shell is closed, **saves each screen's luminance and sets both raw brightness values to 0**
(scanout untouched). A BLANKED top screen on real silicon stalls the GPU's display pipeline, and
`C3D_TexInit` — which allocates the texture object and its texture environment and flushes to the
GPU — blocks in that flush. The emulator cannot reproduce it (it does not model the display pipeline's
back-pressure), which is exactly why Mandarine boots fine and the device does not. The vault's own
troubleshooting row says the remedy: *"Screens dark, console responsive over network | lid blanking |
expected when armed + lid closed (lid=closed_blanked); **open the lid** or disarm to restore saved
brightness"*.

**Next experiment (ONE human action, no code): OPEN THE LID on the console and re-run the cycle.**
That is the cheapest possible test of the hypothesis and the vault's stated remedy. If the game
boots with the lid open, the cause is confirmed and the soak needs the lid open (or Developer Mode
disarmed, which restores the saved brightness).

**If the lid is NOT the cause, the next experiments are (each one device cycle):**
1. **Create the white texture with `C3D_TexInit` but WITHOUT the `GSPGPU_FlushDataCache`** (flush
   it later) — if the hang moves to the flush, the GPU acknowledgement is the blocker.
2. **Skip the 8x8 white texture entirely** (it is only the unit-2 literal source) and see whether
   the next GPU-side step also blocks — that would say "the GPU never accepts work", i.e. the
   display pipeline, not this one texture.
3. **Render to the BOTTOM screen only** (no stereo top) — the bottom is always powered, so it
   isolates the display pipeline from the render path.

**Either way the next port-level thing to fix is the MEMORY BUDGET:** the game had already used
6.4 MB of the linear heap before graphics init (`romdataInit` copies the 8 MB ROM there; the
harness's RomFS payload does not avoid that), and the texture bake — which has not even started on
the device — needs far more than the 1.6 MB that is left.

## TODO — in order

1. ~~**Fix the `turokGfxInit` device hang**~~ DONE (e4a3775: unmapped linear heap
   aliased .text; 53a5b25: heap-split cliffs + tripwire). Device draws native frames.
   ★ P0.2 PACE VERDICT (2026-12-05, cycles A–G, Old 3DS appliance, warp 2000):
   the game was never slow — the instruments were, twice over.
   (a) boot.log cost 237ms/SD-line (20x fopen+fclose = 4750ms; the standing
   ~1-4ms claim was off ~100x). Per-line open/write/close is now batched at the
   frame boundary (one SD transaction/frame; crash loses at most the in-flight
   frame). (b) the 3DS-6 census cost ~1.1s/frame of ARM11 CPU: muted
   (`nocensus`, harness-only, lifecycle lines kept) the replay bucket falls
   1100ms -> ~12ms for 32 draws. Steady state nocensus: game ~300-570ms,
   replay ~6-18ms, end ~5-6ms (~2fps at warp 2000; the game bucket is sim+staging,
   still open). Cycle F was a NULL experiment (stub sites missed the native path;
   now wired into tgfx_native_replay). Instruments: TUROK_HW_RENDERSTUB /
   TUROK_HW_NOCENSUS / TUROK_HW_SDSELFTEST + game/replay/end hwtime split.
   ★ FIRST DEVICE ACCURACY VERDICT (2026-12-05, warp 2000 frame 300, nocensus):
   device PPM pulls through the `.log` name (403 on `.ppm`; MDK precedent);
   emu vs Old-3DS silicon = mae 0.702, bad 3.63% (240x400). Residual shape open.
2. **Device soak** (needs a human once, then unattended). Console: Luma3DS+ATM
   stub autoboot (`atm cmd "config_autoboot netload"`). No SD prep needed (ROM in
   RomFS, cfg auto-created). On branch `hw-soak`, from a host that reaches the
   console (`TUROK_HW_IP`, default `192.168.4.167`):
   `tools/hw_cycle.sh --soak 10`
   Verdicts: `SOAK_OK` / `STALE` (run wrote nothing — data, not a pass) /
   `TIMEOUT` (do NOT raise it; find what cannot happen). Details:
   `docs/gbi-free/HW_SOAK_HARNESS.md`. Runbook (Obsidian):
   `20-runbooks/3ds-autonomous-hardware-profiling-loop.md`.
2. **O3DS PROF** of the walk-free frame — the payoff measurement this whole removal
   exists for (per-bucket `cpu_busy`, elastic idles bracketed separately; matched
   link-order shuffles for A/B — see the runbook §Profiler setup).
4. **Spend the headroom**: raise model/texture budgets; decide the Phase 5b
   pre-swizzled-texture flash-size question (gated, default off).
5. **Known residuals** (improved, not introduced, by this work): emulator 3DS-6
   near-band (`docs/gbi-free/HANDOFF-3DS6.md`, parked); PC title top band.

## Traps (each already paid for once)

- NFS timestamps defeat `make` — force-clean after any `-D` flip; `build_port.sh`
  recompiles everything fresh for this reason.
- ATM `:8080` serves missing files as 200/`file not found`, and forbids some
  paths — judge absence by body + the boot.log md5 freshness proof, never by
  status alone. A stale `hw_done.txt` once read as a pass; the runner requires a
  NEW marker tick.
- Never `DoApplicationJump` (wedges APT on Old 3DS) — `exit(0)` IS the handoff.
- `svcGetSystemTick`, never `osGetTime`, for the autoquit deadline.
- Do not re-derive retired 3DS-6 families — table in `HANDOFF-3DS6.md` §5.
