# HW soak harness — real Old 3DS, unattended (branch `hw-soak`)

Implements the Obsidian runbook **20-runbooks/3ds-autonomous-hardware-profiling-loop.md**
(netload_stub + AUTOQUIT + hb:ldr chain-load) for Turok, in the shape of Perfect
Dark's loop and MDK's `hw_cycle.sh` (`10-projects/mdk-sdl/hardware-loop-old3ds.md`).
Goal: a hands-off soak of the GBI-free native build on real PICA200/ARM11 —
the hardware leg (H-class) that Mandarine cannot settle, and the PROF profile
that tells us how much CPU the DL-walk removal actually freed.

## Pieces

| piece | where | what |
|---|---|---|
| autoquit | `port/fast3d/gfx_3ds.c` (`gfx_3ds_handle_events`) | `TUROK_AUTOQUIT=<s>`: deadline armed on first frame via `svcGetSystemTick` + `SYSCLOCK_ARM11`, then the normal clean-exit path |
| done marker + chain-load | `port/src/sys_3ds.c` (`plat3dsHarnessArm/Done`, `TUROK_HW_HARNESS` only) | at `atexit`: write `sdmc:/3ds/turok/hw_done.txt` (fresh svc tick), then hb:ldr SetTarget + full SetArgv for `/3ds/netload_stub.3dsx`, then `exit(0)`. **Never** `DoApplicationJump` (wedged APT on Old 3DS — runbook) |
| host runner | `tools/hw_cycle.sh` | build (clean, flags pinned) → `3dslink` push → poll marker (positive loop-closure, new tick only) → pull `boot.log` → md5 freshness verdict; `--soak N` repeats |
| stub | `/mnt/nas/Development/Luma3DS/netload_stub` | already on the appliance SD as `/3ds/netload_stub.3dsx`; ATM sysmodule owns `:8080` (GET from `sdmc:/<path>`, missing file = **200 with body `file not found`** — judge absence by body, never status) |

## Device prep (once, human)

1. Console autoboot into the stub: `atm cmd "config_autoboot netload"` (+ reboot).
   After a START-exit the stub relaunches itself — never reboot after it
   (runbook: a manual reboot obeys `config_autoboot` instead).
2. Nothing on the SD: the `hw-3dsx` payload bundles the ROM in RomFS (proven in
   Mandarine with the SD ROM hidden — `BOOT_OK`), and the game auto-creates
   `sdmc:/3ds/turok/turok.cfg` on first boot (`turok_main.c`, debug 1 on for
   harness builds). No PREP_MISSING preflight — the per-cycle boot.log
   freshness proof is the backstop (a run that wrote nothing reads STALE).
3. Runner host needs `3dslink` + `curl` and route to the console
   (default `TUROK_HW_IP=192.168.4.167`, MDK's `old3ds-lan167`; PD's loop
   used `192.168.4.30` — set per console).

## Run

```bash
tools/hw_cycle.sh                  # clean harness build (AUTOQUIT=90) + 1 cycle
tools/hw_cycle.sh --soak 10        # 10 cycles, per-cycle FRESH/STALE/TIMEOUT
tools/hw_cycle.sh --secs 60 --cycles 3 --no-build
```

Verdicts: `SOAK_OK` (every cycle FRESH), `STALE` (log md5 unchanged — the run
wrote nothing; stale data is not data), `TIMEOUT` (no loop closure within
run+240 s — per runbook, do **not** raise the timeout; find what cannot
happen), `PREP_MISSING`, `UNREACHABLE`. Logs land in `/tmp/turok_hw/logs/`.

Traps honoured (each cost a cycle somewhere): clean build on any `-D` flip;
verify emitted code (`arm-none-eabi-nm -u` shows `U svcGetSystemTick`);
kill periodic SD diagnostic writes in the soak cfg (`memlog`-style writes
contend with the frames being measured); one-shot arming files are consumed
(re-push per cycle or accept the spawn view); the harness is observability +
loop tooling only.

## Never-ship guard

`make -f Makefile.3ds release` hard-aborts if `TUROK_HW_HARNESS` or
`TUROK_AUTOQUIT` is set, and normal builds contain zero harness symbols
(verified: `arm-none-eabi-nm` on the release ELF).

## Verification status (2026-12-04, pre-soak)

- Harness build links; objects show `U svcGetSystemTick` + `atexit`; harness
  symbols present only in harness builds.
- Mandarine: harness build `BOOT_OK`.
- Live appliance probe: console at 192.168.4.167 answers (ATM stub trace,
  `main enter`); it currently has **no Turok SD prep** (no ROM/cfg), and the
  runner correctly reports `PREP_MISSING`. A first (unguarded) runner pass
  also proved why the freshness rules exist: a stale `hw_done.txt` on that SD
  plus the `file not found` body briefly read as a pass — both are now gated.
- First real soak: pending device prep (above), then `--soak` from a host
  shell that can reach the console.
