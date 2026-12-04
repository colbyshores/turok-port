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
- Next step: instrument the shader path (`port/src/tgfx_c3d.c`, `port/fast3d/gfx_citro3d.cpp`)
  with a log line before/after the shader compile, rebuild the harness, re-push and re-poll. The
  prime suspects are a shader that real hardware rejects (the plan says `combines=36`,
  `maxstages=2`) and a wait loop that never completes on rejection, or an unchecked allocation
  failure in the GPU-memory reservation.

## TODO — in order

1. **Fix the `turokGfxInit` device hang** (above) — the soak cannot pass until this does.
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
