# AGENTS.md — `hw-soak`: the Turok hardware soak harness branch

**This branch exists for ONE purpose: proving the 3DS build on real hardware (an Old 3DS on the
netload appliance), unattended, for as many cycles as the evidence needs.**

It is `master` (the shipping tree: GBI removal, native renderer, pruned N64 SDK) plus the harness.
Nothing here is shipping code.

## THE RULE — keep it isolated

- **Never merge `hw-soak` into `master`, and never copy the harness's files into `master`.**
  The harness is a temporary instrument; it must be removable in ONE step when the device work is
  done. That is only possible because it lives on its own branch.
- `hw-soak` is **protected on the fork** (`colbyshores/turok-3ds`): no force-push, no delete.
  A harness change lands here. If `master` needs a harness fix, **rebase `hw-soak` onto `master`** —
  never merge backwards.
- The harness code is *also* gated (`TUROK_HW_HARNESS`), and `Makefile.3ds`'s `release` target
  **hard-errors** if `TUROK_HW_HARNESS=1` or `TUROK_AUTOQUIT` is set, so it can never ship inside a
  release artifact. The gate is a second line of defence; the branch is the isolation.

## What the harness adds

| file | what |
|---|---|
| `tools/hw_cycle.sh` | the unattended loop: build → push → boot → run → self-quit → pull log |
| `port/src/sys_3ds.c` | `plat3dsHarnessArm` / `plat3dsHarnessDone` (autoquit + the done-marker) |
| `port/src/turok_main.c` | the harness hook (chain-load the stub; `debug 1` so the log is fetchable) |
| `port/fast3d/gfx_3ds.c` | the chain-load registration |
| `Makefile.3ds` | the `hw-3dsx` target (ROM bundled in RomFS; cfg auto-created) |
| `docs/gbi-free/HW_SOAK_HARNESS.md` | the harness contract and the verdict meanings |

## Running it

```sh
git switch hw-soak
tools/hw_cycle.sh --soak 10          # 10 cycles, summary at the end
tools/hw_cycle.sh --secs 60 --cycles 3
tools/hw_cycle.sh --ip 192.168.4.167 --no-build
```

Console prep (once, by a human): the console must be in the netload-stub autoboot
(`atm cmd "config_autoboot netload"`). **No SD prep needed** — the ROM rides in the 3dsx's RomFS and
`turok.cfg` is auto-created on first boot.

## Verdicts — completion is a POSITIVE signal

| verdict | meaning | what to do |
|---|---|---|
| `SOAK_OK` | every cycle produced a FRESH log | done |
| `STALE` | the run wrote nothing (the log did not change) | **not a pass** — data, not success |
| `TIMEOUT` | the loop never closed | **do NOT raise the timeout** — find what cannot happen |
| `PUSH_FAIL` / `NO_LOG` | setup or fetch failed | fix the setup, not the timeout |

## Traps (each already paid for once)

- **NFS timestamps defeat `make`** — the runner force-cleans; `build_port.sh` recompiles fresh.
- **ATM `:8080` serves missing files as 200/`file not found`**, and forbids some paths. Judge
  absence by **body** + the boot.log md5 freshness proof, never by status alone. A stale
  `hw_done.txt` once read as a pass; the runner requires a NEW marker tick.
- **Never `DoApplicationJump`** (wedges APT on Old 3DS) — `exit(0)` *is* the handoff.
- **`svcGetSystemTick`, never `osGetTime`**, for the autoquit deadline.
- Do not re-derive the retired 3DS-6 emulator families — table in `docs/gbi-free/HANDOFF-3DS6.md` §5.

## Where the knowledge lives

Durable findings, patterns and runbooks live in the shared Obsidian vault (`port-docs` MCP). This
project's slug is `turok` → `10-projects/turok/findings/<topic>.md`. The harness's own runbook is
`20-runbooks/3ds-autonomous-hardware-profiling-loop.md`. Read the vault's `30-architecture/patterns/`
and `50-tooling/` before answering an architecture or tooling question.

The repo's long-form memory is `CLAUDE.md`.
