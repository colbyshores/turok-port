# AGENTS.md — Turok (N64) → PC + 3DS native port

This repo's long-form project memory is `CLAUDE.md` (read it before architectural work). This file
is the short, cross-tool version.

## Branches — the one rule that matters

| branch | what it is | rule |
|---|---|---|
| `master` | the shipping tree: GBI removal, native renderer, pruned N64 SDK | **keep it free of the soak harness** |
| `hw-soak` | `master` + the hardware soak harness (autoquit + ATM chain-load + the unattended device loop) | **protected on the fork; never merge into `master`** |

The harness is a temporary instrument for proving the 3DS build on real hardware. It must be
removable in one step when the device work is done — which is only possible because it lives on its
own branch. Do not merge `hw-soak` into `master` and do not copy the harness's files into `master`.

The harness code is additionally gated (`TUROK_HW_HARNESS`), and `Makefile.3ds`'s `release` target
hard-errors if `TUROK_HW_HARNESS=1` or `TUROK_AUTOQUIT` is set, so it can never ship inside a
release artifact. The gate is a second line of defence; the branch is the isolation.

To run the soak: `git switch hw-soak && tools/hw_cycle.sh --soak 10`.
If `master` needs a harness fix, rebase `hw-soak` onto `master` — never merge backwards.

## Build & verify (the two gates that must pass)

```sh
# PC (Linux, ELF32)
TUROK_OUT=/tmp/b GFX=egl bash tools/build_port.sh
# 3DS native — links with ZERO interpreter symbols
make -f Makefile.3ds BUILD=build_3ds_native all
PATH=/opt/devkitpro/devkitARM/bin:$PATH tools/check_no_fast3d.sh build_3ds_native/turok.elf
# no GBI command may be emitted by any game TU
tools/gbi_census.sh 0          # must print "0 file(s) ... CLEAN"
```

`make` is unreliable here (NFS timestamps) — **clean-build after any `-D` flag change**;
`build_port.sh` recompiles everything fresh for this reason.

## Where the knowledge lives

Durable findings, patterns and runbooks live in the shared Obsidian vault (`port-docs` MCP), not
only here. This project's slug is `turok` → `10-projects/turok/findings/<topic>.md`. Before
answering an architecture or tooling question, check the vault's `30-architecture/patterns/` and
`50-tooling/` — they are cross-project by design.

Never write secrets, tokens, or copyrighted ROM/asset binaries into the vault — reference paths and
offsets, not binary data.
