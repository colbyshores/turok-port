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

## TODO — in order

1. **Device soak** (needs a human once, then unattended). Console: Luma3DS+ATM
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
3. **Spend the headroom**: raise model/texture budgets; decide the Phase 5b
   pre-swizzled-texture flash-size question (gated, default off).
4. **Known residuals** (improved, not introduced, by this work): emulator 3DS-6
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
