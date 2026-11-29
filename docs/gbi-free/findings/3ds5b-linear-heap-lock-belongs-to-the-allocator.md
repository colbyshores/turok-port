---
title: 3DS-5(b) — the linear-heap lock belongs to the allocator, not to its callers
type: finding
status: active
created: 2026-11-29
updated: 2026-11-30
source: claude
confidence: high
platforms:
  - 3ds
tags:
  - finding
  - turok
  - gbi-free
  - 3ds
  - libctru
  - memory
  - threading
related:
  - 30-architecture/patterns/3ds-linearalloc-has-no-lock-every-caller-must-take-the-same-one.md
  - 10-projects/turok/findings/3ds5a-native-mvp-is-tf-times-mp-not-a-copy.md
  - 30-architecture/patterns/3ds-emulator-masks-real-hardware-bugs.md
---

# 3DS-5(b) — the linear-heap lock belongs to the allocator, not to its callers

**Iteration:** 118 · **Seam:** 3DS-5(b) — linear memory discipline · **Verdict:** closed. The lock is taken at
**link time** by the allocator itself, so `C3D_TexInit`'s *internal* allocation inside `libcitro3d.a` is covered
without a call-site edit; a two-arm on-device churn test shows the same code **CLEAN with the lock** and **tree
corruption within one second without it**.

## The result, in one line

`Makefile.3ds:111` redirects every reference to `linearAlloc` / `linearMemAlign` / `linearFree` — including the
ones *inside* `libcitro3d.a` — to wrappers in `port/src/linheap_3ds.c:100-127` that take one recursive lock
around the call. Measured, not assumed: `objdump --disassemble=C3D_TexInitWithParams` on the linked ELF shows its
calls resolving to `__wrap_linearAlloc` (2 sites) and `__wrap_linearFree`, i.e. library code the port never
touches is protected.

## Why the allocator, not the callers

Vault `30-architecture/patterns/3ds-linearalloc-has-no-lock-every-caller-must-take-the-same-one.md`: libctru's linear (GPU/FCRAM) heap keeps
its free list in a red-black tree and takes no lock. The port's own audit found the concurrency already present —
the vendored Fast3D backend's **facade-bake worker** (`port/fast3d/gfx_citro3d.cpp:1216-1220`) calls
`bakeBuildSlot` (which does `C3D_TexDelete`/`C3D_TexInit`/`C3D_TexInitMipmap` at `:1129`, `:1134`, `:1148`) and
then `linearFree(job.src)`, while the main thread does the same for a different pool slot. That is Perfect Dark's
§44.88 dump (`../perfect_dark/docs/gbi_removal/44_kill_the_gbi_log.md`, its `:3153` entry —
`dfsr=5 far=0x4`, PC in `rbtree_rotate <- linearFree`) reproduced by construction — Turok inherited
the worker when it vendored the backend and never inherited its lock. The native arm adds more of the same
(`port/src/tgfx_c3d.c:762`, `:767`, `:551`) and the audio ring allocates at `port/src/audio_3ds.c:81`.

A per-call-site lock is the fix that decays: it protects the caller you knew about. So this port took the
pattern's **strong form** for new ports — wrap the symbol — and the escape hatch is priced in: the wrappers are a
pure pass-through when `turok.cfg linlock 0` (`port/src/config.c:54`, default 1).

**No init call, deliberately.** `_LOCK_RECURSIVE_T`'s initializer is all-zero
(`/opt/devkitpro/devkitARM/arm-none-eabi/include/sys/lock.h:7-20`, i.e. `$DEVKITARM/arm-none-eabi/include/sys/lock.h`
on this machine — `typedef int32_t _LOCK_T` at line 7 and
`__LOCK_INITIALIZER_RECURSIVE ((_LOCK_RECURSIVE_T){__LOCK_INITIALIZER,0,0})` at line 20),
so the static lock at `port/src/linheap_3ds.c:80` is live
the moment the image loads — including for an allocation before `main`. PD's *second* instance of this bug was an
init that ran too late (the lock was only initialised inside renderer init); there is no init step here to order
wrong.

## The two-arm measurement (this is the part that makes it a fix and not a hope)

`turok.cfg linstress <seconds>` runs the harness the pattern asks for (`port/src/linheap_3ds.c:187`): the main
thread and one side thread (New 3DS app core 2 / OG syscore 1) both churn `linearAlloc`/`linearFree` of two live
256 B–16 KB blocks per iteration, tag each block's first and last word and verify before the free, and call
`linearSpaceFree()` between them. Called from `port/src/turok_main.c:300-301` **before** `romdataInit` and before
the audio thread claims the syscore on an Old 3DS.

| arm | `turok.cfg` | result |
|-----|-------------|--------|
| lock | `linlock 1 linstress 6` | **CLEAN** — main 37 025 / side 36 890 ops, both advancing every second, `free = 49225728/49225728` (restored to the byte), `corrupt=0x0`; boot continued to `BOOT_OK` |
| control | `linlock 0 linstress 6` | **CRASH** after <1 s — `unmapped Read32 @ 0x00000000 at PC 0x001AA470` → `arm-none-eabi-addr2line -e build_3ds/turok.elf 0x001AA470` = **`get_parent`**, and the build's DWARF names its source as libctru's red-black-tree helper (`libctru/source/util/rbtree/rbtree_internal.h`, line 51 — that upstream path is baked into `libctru.a`'s debug info, not present on this machine, so the assertion is the SYMBOL, not a file we can open); the t=1 s progress line already showed free space 6 MB low (`42 925 440` vs `49 225 728`) |

Only the lock differs between the arms. The control arm's fault is in libctru's *red-black tree helper*, which is
the free list — the same NULL-child abort the pattern names, one inlined frame away.

## Two accounting traps this harness fell into on its first run (worth reusing)

The first `linlock 1` run reported `CORRUPT corrupt=0x1` (free space not restored) **while every churn line said
`corrupt=0`** — the churn was clean and the *measurement* was wrong, twice over:

1. **The first `linearSpaceFree()` of the process returns 0.** libctru's allocator reports nothing until a real
   allocation has initialised it, so a baseline taken at `main` reads `free0=0B` and every later sample looks like
   a 49 MB leak. Force one `linearAlloc(64)`/`linearFree` before taking the baseline
   (`port/src/linheap_3ds.c:211`).
2. **`threadCreate` puts the new thread's stack on the LINEAR heap.** A baseline taken before the side thread
   exists is ~16 KB short of a sample taken after `threadFree` — a 14 KB "leak" that is the harness's own thread.
   Take the baseline *after* creation and the final sample after `threadJoin` but *before* `threadFree`
   (`port/src/linheap_3ds.c:246`).

Also: the per-second progress line must read the side thread's counter *inside* its loop, or it prints `side=0`
for the whole run and the final line looks like "no contention" (the first run did exactly this and still had
`side=37272` at the end).

## What this does not cover (measured, deliberate)

* **`vramAlloc`/`vramFree`** (libctru's VRAM heap, `C3D_TexInitVRAM` render targets) is the same unlocked
  allocator. Every current caller is the main thread at init, so there is no concurrent caller to protect; wrap it
  the same way the day a worker touches it.
* **Lifetime, not locking.** The lock says nothing about *how much* is held; `port/src/tgfx_c3d.c`'s mesh table is
  still allocated at record time with no consumer, and the `[tgfx3ds] seam live: … linear=…KB total=…KB`
  instrument (cumulative, not peak) is what 3DS-5's budget rule is judged against.
* **The emulator is not the verdict.** That the control arm reproduces here is a bonus, not the method —
  `30-architecture/patterns/3ds-emulator-masks-real-hardware-bugs.md` is explicit that this race is *rarer* in an
  emulator (different scheduling, more frees under a slower clock). A CLEAN arm on Mandarine cannot certify real silicon; it can only fail it. The hardware re-run
  (`linstress` on a real 3DS, ideally OG where the side thread shares the syscore with audio) remains the
  confirming test.

## Files

* `port/src/linheap_3ds.c` (new) — lock, the three `__wrap_*` symbols, the stress harness.
* `Makefile.3ds:111` — the `--wrap` triple.
* `port/src/config.c:54`, `:58`, `:403-404`, `:475-476` — `linlock` (default 1) / `linstress` (default 0), loader
  and saver in parity so a save can't drop a hand-edited key.
* `port/src/turok_main.c:300-301` — the boot hook, before `romdataInit`.

## Amendment — 2026-11-30 (iter 119): the citations now resolve; no claim changed

The adversarial review rejected this note on three *mechanical* grounds — every one of them a pointer a reader
could not follow, none of them a dispute about the result. Recorded here rather than silently rewritten, so the
next port can see what "checked" looks like:

1. The lock-initializer citation named the toolchain header through `$DEVKITARM`, an env var that exists only
   inside a build shell. It now gives the path this machine actually has,
   `/opt/devkitpro/devkitARM/arm-none-eabi/include/sys/lock.h:7-20` — and the lines moved from the guessed
   `13-23` to the real ones (`typedef int32_t _LOCK_T` at 7, `__LOCK_INITIALIZER_RECURSIVE` at 20). A citation
   that had to be *corrected* is worth flagging: an unresolvable path is a visible defect, a resolvable path
   with the wrong line looks verified.
2. The control arm's fault was cited as `libctru/source/util/rbtree/rbtree_internal.h` line 51, which nothing on
   this machine can open — that source tree is not extracted; the path is only a string inside `libctru.a`'s DWARF.
   The evidence for that row is the SYMBOL: `arm-none-eabi-addr2line -e build_3ds/turok.elf 0x001AA470` →
   `get_parent`. The note now says exactly that, and says the upstream path cannot be opened here.
3. The note referenced the vault pattern and Perfect Dark's §44.88 by slug only. Both now carry paths —
   `30-architecture/patterns/3ds-linearalloc-has-no-lock-every-caller-must-take-the-same-one.md`,
   `30-architecture/patterns/3ds-emulator-masks-real-hardware-bugs.md`, and
   `../perfect_dark/docs/gbi_removal/44_kill_the_gbi_log.md` (its `:3153` entry).

Nothing above re-opens the finding: the wrap is still proved by the disassembly, the two arms still differ only
by the lock, and the CLEAN arm still cannot certify real silicon.
