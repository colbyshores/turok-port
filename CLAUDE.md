# CLAUDE.md — Turok: Dinosaur Hunter (N64) → PC + 3DS Port

## Documentation Vault (Obsidian, via `port-docs` MCP)

Durable reverse-engineering findings, architecture decisions, and reusable
porting patterns for this project live in a shared Obsidian vault, not only
in this repo — the same vault backs Wave Race 64, Perfect Dark, Turok,
Forsaken, and Banjo-Kazooie, so knowledge earned on one port doesn't have to
be re-earned on the next. Reach it through the `port-docs` MCP server
(already configured globally — no per-repo setup needed).

- This project's slug in the vault: `turok` — write findings to
  `10-projects/turok/findings/<topic>.md`.
- **Before** answering an architecture, tooling, or troubleshooting question,
  check `30-architecture/patterns/` and `50-tooling/` in the vault first —
  those are cross-project by design and may already have the answer
  (searchable via the MCP's `search_notes`/`list_directory` tools).
- Read the vault's own root `CLAUDE.md` for the full operating rules,
  required note types (Finding / Pattern / Runbook / ADR / Tooling /
  Incident), and the "documentation flywheel" checklist to run after
  meaningful technical work.
- Never write secrets, tokens, or copyrighted ROM/ISO/asset binaries into
  the vault — reference paths and offsets, not the binary data.

---

> ## ⚠️ WORKING DIRECTIVE (from the user, standing): KEEP GOING. DO NOT STOP TO ASK.
> This is an autonomous, long-running port effort. When a crash is fixed, immediately diagnose and fix the
> next one. Do NOT pause to ask "should I continue?", "want me to keep going?", or to summarize-and-wait —
> just make good engineering decisions and keep working until genuinely blocked on something only the user
> can answer (a real product decision), or the milestone is actually done. Bank progress in this file + memory
> as you go (so context compaction loses nothing), but banking is not a reason to stop. Default = continue.

> ## ⚠️ MODEL ORCHESTRATION DIRECTIVE (from the user, standing, 2026-07-05):
> **"Use Fable to plan and orchestrate, do not use Fable to execute. Execution should be done with Opus
> subagents; upon completion Fable should do an adversary review and then either return to user or instruct
> subagents further."**
> Operationally: when the session model is Fable, Fable's own tool use is limited to planning, reading what's
> needed to orchestrate, launching Agent/Workflow subagents with `model: "opus"` for ALL execution (code edits,
> builds, test loops, long investigations), adversarially reviewing the subagents' diffs/results, and
> committing/reporting. Rationale: don't burn Fable-tier tokens on execution loops. Give each concurrent
> subagent its OWN build dir (`TUROK_OUT=/tmp/<unique>`), never let two agents edit the same file in parallel,
> and pass them the documented harness gotchas (§11: `pkill -x turok` never `-f`, `|| true` under `set -e`,
> software-GL for headless when the desktop GPU is wedged, build via `tools/build_port.sh`).

> Engineering rosetta stone for porting *Turok: Dinosaur Hunter* to PC (ground-truth)
> and the Nintendo 3DS, following the proven pattern established by the sibling
> **Banjo-Kazooie**, **Perfect Dark**, and **Forsaken** ports in `/mnt/nas/Development/`.
>
> Read this first. Every non-obvious decision here was paid for by a real session in a
> sibling project — reuse the lessons verbatim instead of re-discovering them.

---

## 0. TL;DR — What makes Turok different (and easier)

Banjo-Kazooie and Perfect Dark are **decompilations**: their teams reverse-engineered MIPS
assembly back into matching C. **Turok is not.** The 2018 leak gives us the **actual original
C source** of the shipping game engine. We do **not** need to decompile or byte-match anything.

That changes the whole job. Our work is:

1. **Make the original source build off-IRIX** (modern GCC/Clang, 64-bit host, little-endian).
2. **Shim libultra** (`os*`, threads, PI/DMA, VI/AI) — same shims Banjo/PD already wrote.
3. **Interpret Turok's F3DEX display lists** on the host via the shared **Fast3D** interpreter
   (`gfx_pc.cpp`) → pluggable backends (OpenGL on PC, Citro3D on 3DS).
4. **Load assets from the retail ROM** (`baserom.us.v12.z64`) via a single DMA seam, RNC-decompressing
   on demand. The source provides the *code*; the ROM provides the *assets*.
5. **Fix endianness** (N64 assets are big-endian; PC/3DS are little-endian) and **ARM alignment**.

**PC target is the ground truth.** It iterates ~100× faster than 3DS and every bug found on PC
reproduces identically on 3DS (same code, same Fast3D seam). Stand up PC first; the 3DS target is
then only backend-specific (TEV mapping, heap tuning, ARM alignment).

---

## 1. What the leak actually contains (inventory)

The leak is the **SGI/IRIX development tree** Acclaim/Iguana used, not just a game folder. Map:

| Path | What it is | Relevance |
|------|-----------|-----------|
| **`src/PR/tengine/`** | ★ **THE TUROK GAME ENGINE** — 78 `.c`, 85 `.h`, ~137K LOC | **The crown jewel.** This is the whole game. |
| `turoksnd/` | Turok's audio toolchain + the custom sequence player (`csp*`), sound banks, sequences | Audio asset build + the `n_audio`-style synth |
| `seqtest/` | `.Z`-compressed audio/engine test harness (`audio.c`, `gfx.c`, `controller.c`, `gfxdlists.c`) | Early engine scaffolding; reference only |
| `src/PR/` (rest) | The N64 SDK: `libultra/`, NuSystem demos, `gng/` (N64 CPU/RDP simulator), microcode | libultra source to shim against |
| `src/gnu/acpp`, `src/slatec`, `src/X11/motif` | IRIX host toolchain bits (preprocessor, math lib, Motif) | Ignore — host build infra |
| `baserom.us.v12.z64` | Retail US v1.2 ROM, 8 MB, big-endian `.z64` | **Asset source** (levels, textures, models, banks) |

### `src/PR/tengine/` — the engine, by subsystem

- **Boot / core**: `boot.c` (RNC bootstrap loader by "Biscuit"), `tengine.c` (`main`→`boot()`→`mainproc`, libultra threads), `sched.c`, `stacks.c`, `memory.c`, `mempool.c`, `simppool.c`
- **Rendering**: `gdl.c` (graphics display-list segment), `dlists.c`, `gfx16bit.c`, `gfxyield.c`, `graphu64.c`, `geometry.c`, `zbuffer.c`, `cfb.c` (color frame buffers), `scene.c`, `sun.c`, `particle.c`, `fx.c`
- **Game / AI**: `ai.c`, `aistand.c`, `aistruc.c`, `aiweap.c`, `aidoor.c`, `boss.c`, `trex.c`, `mantis.c`, `humvee.c`, `turret.c`, `train.c`, `pickup.c`, `longhunt.c`, `campaign.c`, `warp.c`
- **Player / camera / control**: `camera.c`, `cinecam.c`, `introcam.c`, `crdcam.c`, `galrecam.c`, `hedtrack.c`, `control.c`, `tcontrol.c`, `tmove.c`, `cammodes` (`.h`)
- **Collision**: `coll.c`, `collinfo.c`, `wallcoll.c`, `unicol.c`, `instcol.c`, `wradcol.c`, `regicol.c`, `hash.c` (spatial hash)
- **Assets / IO / compression**: `cart.c` (cart cache heap / streaming), `romstruc.c`, `unpack.c` + `pp.h` + `huffman.c` (**RNC ProPack decompressor**), `textload.c`, `loadsave.c`, `persist.c`, `anim.c`, `mattable.c`
- **Audio**: `audio.c`, `audiomgr.c`, `audheap.c`, `audiocfx.c`, `volume.c`
- **Frontend / UI**: `frontend.c`, `onscrn.c`, `pause.c`, `options.c`, `attract.c`, `cheats.c`, `hsb.c`
- **Misc**: `qsort.c`, `lists.c`, `defs.c`, `prfault.c` (fault handler), `fifo.c`, `unpack.c`

### Hard facts pulled from the source / ROM

- **Microcode**: `gspF3DEX_NoN` (main), `gspF3DLX_NoN`, `gspL3DEX` (lines). This is **F3DEX 1.x, No-Nearclipping** — *not* F3DEX2. (Mario 64 uses plain **F3D**; Turok's is the superset with 32-vtx loads + `G_TRI2`/`G_QUAD`.) → **Banjo's `gfx_pc.cpp` (already F3DEX-1.x) is the closest drop-in interpreter.**
- **Compression**: **RNC** (Rob Northen ProPack, methods 1 & 2). The decompressor source is *in-tree*: `unpack.c`/`pp.h`/`huffman.c`. The ROM holds many small RNC blocks (signature `RNC\x01`/`RNC\x02`); the cart cache heap (`cart.c`) streams + decompresses them.
- **ROM header**: byte order `0x80371240` (native big-endian `.z64`), entry `0x80000400`, game code **`NTUE`** (US), version `0x02`, title `TUROK_DINOSAUR_HUNTE`. IPL3 at `0x40`, game code at ROM `0x1000` (starts `3c0a8000` = `lui $t2,0x8000`).
- **N64 memory map** (from `tengine/spec`): code 1363K @ `0x80000400`; audio heap 292K; display lists 256K @ `0x801b0000`; FIFO 128K; 3× color frame buffers 450K @ `0x80200000`; cart cache heap 1448K; z-buffer 150K. Total 4 MB (assumes base RAM; Expansion Pak gives us headroom on real HW, and PC/3DS dwarf it).
- **Internal version**: `VERSION_NUMBER 49`. Source has JP **kanji overlays** (`overlay/kanji/*`) → multi-region.

> ✅ **Source-vs-ROM "drift" — investigated and largely resolved (2026-06-12, byte-verified).**
> The original worry (that v49 asset offsets wouldn't match retail v1.2) is **not a blocker**, because Turok
> **never compiles in per-asset ROM offsets.** Assets are located by a *runtime self-describing directory*:
> a tree of `CIndexedSet` blocks (a `blockCount` header + an array of big-endian DWORD offsets, each relative
> to the block's own base). The whole tree hangs off **one** linker symbol, `_staticSegmentRomStart`
> ([scene.c:101](src/PR/tengine/scene.c#L101) → [tengine.c:3614](src/PR/tengine/tengine.c#L3614)); the code
> reads `offsets[index]` straight out of the loaded block ([cart.c:74](src/PR/tengine/cart.c#L74)) and returns
> `base + offset` ([cart.c:142](src/PR/tengine/cart.c#L142)). `cartdir.h` holds only *logical indices*
> (`CART_ROOT_isLevels = 6`), never byte offsets. So the engine reads whatever directory sits in front of it.
>
> Two consequences, both verified against bytes:
> - **The source tree already ships the complete asset payload.** `src/PR/cartdata.dat` = **6.49 MB**
>   (root word `0x0000000b` = 11 items; 50 levels, 1035 texture sets, ~2.27 MB models). The spec currently
>   `include`s a 7,576-byte **stub** `src/PR/tengine/cartdata.dat` — swap in the real one + re-enable the
>   commented-out `makerom` rule and **v49 code+data are a matched, drift-free pair** (**Path A**).
> - **The retail ROM is self-describing too.** Its root `CIndexedSet` sits at ROM **`0x1F00`**
>   (`blockCount=11`, `offs[0]=0x38=IS_INDEX_SIZE(11)`, 11 monotonic in-bounds offsets — confirmed by `xxd`),
>   and child block counts match `cartdir.h` (persist=3, warp=2). So we can also point `m_pStaticSegment` at
>   the loaded retail blob and walk it unchanged (**Path B**). The port seam already exists: `cart.c`'s
>   `#ifdef WIN32` branches fetch blocks via `memcpy` instead of `osPiStartDma`.
>
> **The only residual risk is the *leaf-decode* layer**: if a `romstruc.h` `CROM*` struct gained/reordered a
> field between build 49 and v1.2-final, an individual asset's *bytes* could mis-parse even though location
> succeeds. Close it at M5 by extracting a few leaves (a model, a texture set, a level) and parsing them with
> the v49 structs. Also keep `ORDERBYTES` (big-endian) live on LE hosts and retain the RNC decode path.
> **"v49" itself is cosmetic** — an internal build counter compiled out under `SHIP_IT`; the tree is the
> US/English `SHIP_IT` SKU matching the `NTUE`/`0x02` header. See the vault note
> `10-projects/turok/reference-projects.md` and the workflow report.

---

## 2. Strategy — one codebase, two first-class targets

```
        ┌─────────────────────────────────────────────┐
        │   src/PR/tengine/**   (original game C, ~137K LOC, UNTOUCHED logic) │
        └───────────────┬─────────────────────────────┘
                        │  compiled identically for both targets
        ┌───────────────┴─────────────────────────────┐
        │   port/   (the only platform-specific layer)  │
        │  ┌────────────┬───────────────┬────────────┐ │
        │  │ libultra   │  Fast3D seam  │  asset/ROM │ │
        │  │ shims      │  (gfx_pc)     │  + endian  │ │
        │  └────────────┴───────┬───────┴────────────┘ │
        └──────────────────────┬───────────────────────┘
            PC backend ◄───────┴────────► 3DS backend
        gfx_opengl + SDL2          gfx_citro3d + libctru
        audio: SDL queue           audio: ndsp ring
        (GROUND TRUTH)             (target)
```

**Golden rules (inherited from Banjo/PD/Forsaken — honor from day one):**

- Keep `src/PR/tengine/**` game logic **unmodified** wherever possible. Platform divergence goes behind
  `#ifdef PLATFORM_PORT` / `#ifdef PLATFORM_3DS`, and ideally lives entirely in `port/`.
- **Build the PC OpenGL ground truth FIRST.** Headless capture (`glReadPixels`→PNG) before any 3DS work.
- **One depth space**: clear depth to FAR, set up a single `[0,1]` depth convention; PICA NDC is `[-1,0]`,
  GL is `[-1,1]` — normalize in the Fast3D seam, not per-backend ad hoc.
- **Endianness is the dominant bug class.** Centralize all asset byte-swaps in one file
  (`port/src/turok_swap.c`), swap *structure* (offsets/counts/headers) at the typed consumer; leave
  pixel/audio payloads big-endian and convert at upload/render time.
- **ARM11 (ARMv6K) faults on misaligned loads x86 tolerates.** Run a UBSan alignment smoke test on the PC
  build before every 3DS push. `-mno-unaligned-access` does **not** save you; use `memcpy`-style accessors.
- **3DS specifics that bit every sibling**: `__stacksize__ = 2 MB` (default 32 KB is too small);
  `svcGetSystemTick()` not `gettimeofday()`; name your VFS init to avoid colliding with libctru `fsInit`;
  GPU-visible buffers from `linearAlloc`, not `malloc`; always full power-cycle between HW tests.

---

## 3. Target directory layout (mirrors Banjo / Perfect Dark)

```
turok/
├── CLAUDE.md                 ← this file
├── baserom.us.v12.z64        ← retail ROM (asset source)
├── src/PR/tengine/**         ← original game engine (compiled as-is)
├── docs/
│   ├── REFERENCES.md         ← distilled notes on sibling ports + SM64 lineage
│   └── (per-subsystem deep dives as they're written)
├── tools/
│   ├── turok_rom.py          ← ROM header / cart-directory / RNC inspector (START HERE)
│   ├── rnc_unpack.*          ← RNC1/RNC2 decompressor (port of in-tree unpack.c)
│   └── (asset extract/pack tools, mirror banjo-kazooie/tools)
├── port/
│   ├── include/              ← platform.h, video.h, audio.h, input.h, system.h, romdata.h, turok_swap.h
│   ├── src/
│   │   ├── turok_main.c       ← host boot driver (replaces idle/main thread bring-up)
│   │   ├── os_shim.c          ← libultra shims (osCreateThread, osSpTaskLoad, osViSwapBuffer, osAiSetNextBuffer…)
│   │   ├── turok_rcp.c        ← RCP/task seam: gfx tasks → gfx_pc; audio tasks → mixer
│   │   ├── romdata.c          ← single DMA seam: piRead(dst, romAddr, n) → memcpy from ROM image (+RNC)
│   │   ├── turok_swap.c       ← endian byte-swap registry (all asset types in one place)
│   │   ├── mixer.c            ← RSP audio microcode → C (shared w/ Banjo/PD)
│   │   ├── audio.c / audio_3ds.c, input.c / input_3ds.c, sys_3ds.c, fs.c
│   │   └── backend_headless.c ← null renderer for M1 boot test
│   └── fast3d/               ← copied from banjo-kazooie/port/fast3d, adapted for F3DEX-NoN
│       ├── gfx_pc.cpp         ← F3DEX-1.x interpreter (the reference; fix bugs HERE once)
│       ├── gfx_cc.cpp/.h      ← color-combiner → TEV decoder (portable)
│       ├── gfx_opengl.cpp     ← PC backend (ground truth)
│       ├── gfx_osmesa.cpp     ← PC headless GL (frame capture, no X11)
│       ├── gfx_sdl2.cpp       ← PC window manager
│       ├── gfx_citro3d.cpp    ← 3DS backend (PICA200 TEV)
│       ├── gfx_3ds.c          ← 3DS window manager (libctru)
│       └── shaders/gfx_citro3d.v.pica
├── Makefile.port             ← PC build (gcc, -DPLATFORM_PORT, RENDER=null|gl)
└── Makefile.3ds              ← 3DS build (arm-none-eabi-gcc, -DPLATFORM_3DS)
```

**Copy, don't reinvent.** Banjo's `port/fast3d/` already handles F3DEX-1.x `G_TRI2`/`G_QUAD`/`G_MOVEWORD`;
PD's `gfx_citro3d.cpp` (record-replay, stereo, 90° rotation, texture baking) is the most mature 3DS backend.
Start from those files and adapt to Turok's exact combiner/segment usage.

---

## 4. The seams (where original N64 code meets the host)

| N64 mechanism | Original site (in `tengine/`) | Host replacement |
|---------------|-------------------------------|------------------|
| **PI/DMA cart read** | `cart.c`, `romstruc.c`, `BootTransfer` in `boot.c` | `romdata.c::piRead()` → `memcpy` from in-RAM ROM image; RNC-decompress via ported `unpack.c` |
| **RNC decompression** | `unpack.c` / `pp.h` / `huffman.c` | Compile the in-tree source natively (it's portable C) — reuse, don't rewrite |
| **RSP gfx task** (`gspF3DEX_NoN`) | `gdl.c`, `dlists.c`, `gfxyield.c`, `osSpTaskLoad` | `turok_rcp.c` dispatches the `Gfx` list synchronously through `gfx_pc.cpp` |
| **RSP audio task** | `audiomgr.c`, `audheap.c` | `mixer.c` (ADPCM decode + resample + envelope) — shared with Banjo/PD |
| **VI (frame present)** | `osViSwapBuffer`, `cfb.c` | `videoEndFrame()` once per host frame |
| **AI (audio out)** | `osAiSetNextBuffer` | SDL2 queue (PC) / ndsp ring (3DS) |
| **Threads / scheduler** | `tengine.c`, `sched.c`, `osCreateThread` | `os_shim.c` cooperative shims; main loop drives one frame per iteration |
| **Controller** | `control.c`, `tcontrol.c`, `osContRead` | SDL gamepad (PC) / libctru hid (3DS) |

---

## 5. Milestone roadmap (lockstep with sibling-project numbering)

- **M0 — Compiles. ✅ DONE (2026-06-12): 77/78 TUs compile clean.** `make -f Makefile.port` against the
  vendored portable libultra (`lib/ultralib`, from banjo-kazooie). 2,261 functions compiled; `boot`/`mainproc`
  present. It was far easier than expected — the N64 path is plain C, the only real dependency is
  `<ultra64.h>` (everything else is host stdlib or behind `WIN32`/PSX `#ifdef`s). Build `-m32` (N64 pointer
  width). The one deferred file is **`coll.c`** (stale vs the current `CCollisionInfo2` layout — old monolithic
  collision; not on the M0→M2 path, fix at M5). See "Port edits to game source" below.
- **M1 — Boots headless. ✅ DONE (2026-06-13).** `tools/build_port.sh` → `/tmp/turok_build/turok` runs
  **600 frames clean, rc=0, zero crashes** (release AND debug). The boot chain now runs stably: OS init →
  audio deferred → full cartridge asset load (endianness-correct) → legal-screen transitional state →
  steady frame loop → clean exit via the frame-limit longjmp. Each crash along the way was a distinct,
  fixable issue:
  - ✅ links (all 120 externs); ✅ cooperative driver (`boot()`→`mainproc()`, idle bypassed, frame pump
    synthesizes `OS_SC_RETRACE_MSG`); ✅ loads `cartdata.dat` + **validates 11-item cart root at runtime (Path A)**.
  - ✅ **ENDIANNESS — cart directory.** `ORDERBYTES` (cart.h) was a no-op off-N64; now a **type-generic swap**
    (size-based `__builtin_choose_expr` → union swap for 4/2-byte scalars, aggregates like `CVector3` pass
    through — layering-free, no `CVector3` type needed in cart.h). Cart directory DMAs now correct (56-byte
    root index, real asset blocks).
  - ✅ **Audio deferred (M4).** `initAudio` computed DMA sizes from dummy audio-segment symbols (multi-GB →
    crash); now the `_seqctl/_sfxctl` Start/End symbols are **zero-span aliases** (`turok_runtime.c`), and
    `audio.c` early-returns before `amCreateAudioMgr` under `PLATFORM_PORT` (keeps the harmless AW-globals init).
  - ✅ **ENDIANNESS — asset data.** `scene.c CScene__PersistantCountsReceived`: `pickupCounts[i]`/`animCounts[i]`/
    `*pMaxRegionCount` were read RAW (big-endian) → wrapped in `ORDERBYTES`. Full cart/scene asset load now
    completes (11 DMAs: persistant counts, levels, …).
  - ✅ **N64 null-tolerance guards.** The legal/title screens load no level, so there's no player — but the game
    runs its per-frame update (player/weapon/camera) which derefs the NULL player. On N64 (no MMU) this reads
    low RDRAM harmlessly; a protected host faults (and we **can't** map page 0 — `vm.mmap_min_addr=65536`).
    Guarded under `PLATFORM_PORT`: `CTMove__NewLifeSetup` (skip `SetHealth` if no player), `AI_Update_Turok_Weapon`
    (early-return if `pMe==NULL`), `CCamera__Update` (skip whole camera update if no player). Expect a few more
    such guards in the title/attract phase; gate at the subsystem-update level, not per-deref.

- **M2 — PC-GL renders (first pixels). 🔶 IN PROGRESS (2026-06-13): pipeline wired + interpreter validated;
  geometry not yet visible.** What works:
  - ✅ **Full render pipeline wired end-to-end.** Copied `banjo-kazooie/port/fast3d/` → `port/fast3d/`; bridge
    `port/src/turok_gfx.c` drives `gfx_init`/`gfx_run`/`gfx_start_frame`/`gfx_end_frame` over **OSMesa** (headless)
    + the **OpenGL** rendering API. Built via `tools/build_port.sh` (g++ `-std=gnu++20`, `-DGFX_USE_OSMESA`,
    links `-l:libOSMesa.so.8 -l:libGL.so.1`). `TUROK_CAPTURE_FRAME=N TUROK_CAPTURE_PATH=x.png` → PNG.
  - ✅ **The cooperative scheduler seam.** The game submits frames via `scSendCommand` → the scheduler thread
    (which never runs cooperatively). Patched `sched.c scSendCommand` (`PLATFORM_PORT`) to dispatch the gfx task
    directly: `osSpTaskStartGo` → `os_shim` → `turokGfxRun` → `gfx_run`. `osViSwapBuffer` →
    `turokGfxEndFrame`(present)+capture+`turokGfxStartFrame`.
  - ✅ **The F3DEX-NoN interpreter WORKS for Turok.** `TUROK_GFX_DUMP=1` shows gfx_pc walking a valid command
    stream: `G_DL`, `G_MOVEMEM`, `G_SETOTHERMODE_H/L`, `G_SETSCISSOR`, `G_SETCIMAGE`, `G_FILLRECT`, `G_VTX`
    (vertices), `G_TEXRECT`/`G_LOADBLOCK`/`G_SETTILE`/`G_SETTIMG`, `G_ENDDL` — all valid opcodes, valid host-pointer
    addresses, segment pass-through correct. (Display-list addresses are host pointers; `seg_addr` passes them
    through since only segment 0 is set.)
  - ✅ **Symbol-collision fix:** the game's own 5-arg `qsort` interposed on libc's (Mesa calls libc qsort →
    crash); renamed via `#define qsort turok_qsort` (game-only, in `turok_port.h`).
  - ✅ **Capture-path bug fixed (key insight).** `osViSwapBuffer` (real present) AND the `osRecvMesg` frame-pump
    BOTH called `turokVideoSwap`, so `TUROK_CAPTURE_FRAME=N` (keyed to the inflated `g_frame`) captured a
    frame-pump tick (blank), not a rendered frame. **Capture now keys off REAL render frames** (`s_frame_no` in
    `turokGfxEndFrame`, after `gfx_end_frame`), and exits right after. So `TUROK_CAPTURE_FRAME=N` = the Nth real
    present. **Render frame 0 = a clear/empty present (0 tri1 calls).** The content (legal screen) is render
    frame 1+.
  - 🔶 **FRONTIER: software OSMesa is too slow (~minutes/content-frame) to visually confirm pixels.** Command
    *interpretation* is fast (churns 200k cmds in ~20s); the bottleneck is software-GL *rasterization* of the
    legal screen's many textured draws (the logo also fades in over dozens of frames, so early content frames are
    near-blank anyway). Reaching even render frame 1 took >5 min. The pipeline is validated; this is purely a
    rendering-speed wall.
  - **EGL hardware-GL backend — WRITTEN, compiles, but 🔶 HANGS AT STARTUP (WIP).** Built it all:
    `port/fast3d/gfx_egl.cpp` + `gfx_egl.h` (surfaceless EGL `EGL_PLATFORM_SURFACELESS_MESA` + an FBO render
    target + `glReadPixels`→PNG), a `GFX_USE_EGL` branch in `gfx_opengl.cpp` (glad via `eglGetProcAddress`; SDL-skip
    widened to EGL), `turok_gfx.c` switchable (`TUROK_WM`/`TUROK_SAVEPNG`), and `tools/build_port.sh` takes
    `GFX=egl|osmesa` (compiles `gfx_egl`, links `-l:libEGL.so.1`). It **compiles clean** but the EGL binary
    **hangs before `main`'s first print** (zero output, process never exits) — i.e. in EGL/GPU library init at
    load/`eglInitialize`/surfaceless-context time, NOT in our code. **`GFX=osmesa` is the working default.**
    Next on EGL: try a **GBM device** path (`gbm_create_device(open("/dev/dri/renderD128"))` + `eglGetPlatformDisplay
    (EGL_PLATFORM_GBM_KHR, ...)`) instead of surfaceless; or run under `strace`/a pre-main breakpoint to find the
    hang; confirm 32-bit GL drivers exist for the render node (the hang may be a missing/mismatched 32-bit GPU
    driver — a 64-bit build might "just work"). NFS caveat: switching `GFX` needs a fresh `TUROK_OUT` dir
    (`export TUROK_OUT=/tmp/tb_x`) — stale `.o`s in the default obj dir don't get cleaned on NFS.
  - **ALTERNATIVE to chasing render speed: force warp-to-level** (set `m_WarpID` to a real level in
    `MODE_RESETGAME` instead of `LEGALSCREEN_WARP_ID`) for real 3D geometry — opens the level-data endianness
    work (M5) but gets actual gameplay rendering. Even under software OSMesa a 3D level may be fewer draws than
    the texrect-heavy legal screen.
  - Debug aids in place: `TUROK_GFX_DUMP=1` (per-render-frame tri counts: `g_turok_tris`/`g_turok_tri_calls`/
    `g_turok_tri_cliprej`, + first-90 opcode dump). Capture (now correct): `TUROK_CAPTURE_FRAME=N` = Nth real
    render present, written by `turokGfxEndFrame`, exits after.
  - **Remaining systematic work for levels (M5):** the big-endian **asset-data** layer — count/offset/pointer
    values inside every asset block (objects/textures/levels/collision/instances) are big-endian, read raw, and
    each needs `ORDERBYTES` (as done for persistant counts). Do it parser-by-parser. Once a real level loads,
    the player exists and the null-tolerance guards above become inert.
- **M2 — PC-GL renders the title screen.** Fast3D interprets the first display lists; `gfx_opengl.cpp`
  draws; `TUROK_CAPTURE_FRAME=0 → PNG`. **This is the ground-truth checkpoint** — nothing 3DS until green.
- **M3 — 3DS renders the title.** `gfx_citro3d.cpp` on hardware / in Mandarine. Heap split, stack size,
  rotation, depth remap all wired.
- **M4 — Audio.** `mixer.c` + the n_audio-style synth: music + SFX on both targets.
- **M5 — First level loads + is walkable.** Wire the cart cache (`CCartCache`/`CIndexedSet`) over the host
  ROM seam (extend the existing `#ifdef WIN32` memcpy path in `cart.c`), keep `ORDERBYTES` + RNC decode, and
  **close the leaf-decode risk**: extract a model / texture set / level and parse with v49 `romstruc.h` structs.
  Prefer **Path A** (rebuild from the tree's own `src/PR/cartdata.dat`, a drift-free matched pair) for the
  first playable; **Path B** (walk the retail ROM's directory at `0x1F00`) when v1.2-exact content is wanted.
- **M6 — Combiner fidelity.** Fog, particles (`particle.c`, `fx.c`), framebuffer effects, sun, HUD.
- **M7 — 3DS memory tuning + production flags.** Old-3DS budget, texture format choices, ETC1 where it helps.

Track milestone state in memory (`darkengine_3ds_port`-style note) so it survives context resets.

---

## 6. ROM & asset tooling plan

Mirror `banjo-kazooie/tools/`. Turok's compression is **RNC**, and we already have the reference
decompressor in `src/PR/tengine/unpack.c`. First tools:

1. **`tools/turok_rom.py`** (start here): parse the ROM header, walk the cart directory, locate + list
   RNC blocks, dump a manifest. (Initial version written this session.)
2. **`rnc_unpack`**: standalone RNC1/RNC2 decoder — port `unpack.c`/`huffman.c` to host C or Python.
3. **Asset extractor**: ROM → typed asset bins (textures, models, levels, banks), keyed off the structures
   in `romstruc.c` / `cart.c` / `mattable.c`.
4. **Endian/swap generator**: enumerate asset structs to drive `turok_swap.c` (PD/Banjo do this by hand;
   consider generating from the headers).

Keep a decompressed working ROM image cached on disk; the runtime `romdata.c` reads from it (SD card on 3DS:
`sdmc:/3ds/turok/baserom.us.v12.z64`, like Banjo/PD).

---

## 7. Reference projects (the rosetta stones) — see the vault note `10-projects/turok/reference-projects.md` for detail

> 📘 **Starting a NEW N64→PC/3DS port?** Read the vault note `30-architecture/n64-to-3ds-porting-playbook.md`
> first — the generalizable, cross-cutting findings distilled from this port (endianness traps incl. the
> lookup-table/key-table/aggregate gotchas, N64 null-tolerance, streaming re-acquire-by-position, the
> present-pipeline blocker, frame-pacing/tick-decouple/interpolation, the `fmodf` implicit-decl ABI trap, the
> memcpy-guard + state-trace debug methodology, headless EGL/GBM, and the shared `port/` layout & milestones).

| Project | Path | Borrow this |
|---------|------|-------------|
| **Banjo-Kazooie** | `/mnt/nas/Development/banjo-kazooie` | **Closest match.** F3DEX-1.x `gfx_pc.cpp`; entire `port/` skeleton; `Makefile.port`/`Makefile.3ds`; byteswap registry; mixer; milestone discipline. |
| **Perfect Dark** | `/mnt/nas/Development/perfect_dark` | Most mature **3DS Citro3D backend**: record-replay, single-pass stereo, 90° rotation, viewport-as-clip-rect gotcha, texture baking for aniso-less PICA. `Makefile.3ds`. |
| **Forsaken** | `/mnt/nas/Development/forsaken` | The "keep N backends side-by-side" discipline; ARM unaligned-access catalogue (34+ sites); linear-vs-BSS heap strategy; ETC1 texture budgeting; shipped-on-3DS lessons. |
| **N64Recomp** | `/mnt/nas/Development/N64Recomp` | Static-recomp **alternative** (fast PC port, citro3d at `3ds_project/source/renderer/renderer_3ds.c`). Useful as a cross-check oracle, *not* our main path — we have real source. |
| **SM64 ports** (GitHub) | *not local* — `sm64-port`, `sm64ex`, `sm64_3ds` (masterfeizz) | **Ancestral origin** of the entire Fast3D→GL and Fast3D→Citro3D mapping that Banjo & PD descend from. SM64 uses plain **F3D**; clone when we need the canonical citro3d combiner mapping or to diff opcode coverage. |

**Why we have it easy vs the siblings**: they reverse-engineered C from a binary; we start from the
original source. The risk shifts from "does it match the ROM byte-for-byte" to "does the source build
clean off-IRIX and do its asset offsets line up with the retail ROM" (the M5 drift question).

---

## 8. Build & run quick reference (to be filled in as Makefiles land)

```bash
# PC — logic only (fast, no GL):    make -f Makefile.port RENDER=null -j$(nproc)
# PC — with OpenGL:                 make -f Makefile.port RENDER=gl  -j$(nproc)
# PC — bounded deterministic run:   TUROK_MAX_FRAMES=600 ./build_port/turok
# PC — frame capture (ground truth):TUROK_CAPTURE_FRAME=0 TUROK_CAPTURE_PATH=t.png ./build_port/turok
# 3DS:                              make -f Makefile.3ds -j$(nproc)   →  build_3ds/turok.3dsx
# 3DS emulator:                     mandarine build_3ds/turok.3dsx
```

devkitPro is installed at `/opt/devkitpro` (devkitARM + libctru + citro3d + picasso). Toolchain matches
what the sibling 3DS builds already use.

### ★ "PUSH TO PRODUCTION" = build + upload the 3DS CIA to archive.org (STANDING DIRECTIVE)

When the user says **"push to production"** (or "ship it" / "release" / "push the CIA to archive.org"), that
means run the archive.org release pipeline — the same flow as the sibling `../forsaken` port. It builds a
**self-contained CIA with the retail ROM bundled** and uploads it to **`archive.org/details/turok3ds-port`**:

```bash
make -f Makefile.3ds release          # force-clean build -> build_3ds/turok.cia (+ ROM-bundled .3dsx),
                                       #   prints the artifacts + SHA1. Verify these before uploading.
make -f Makefile.3ds archive-upload    # push turok.cia + turok.3dsx to archive.org/details/turok3ds-port
make -f Makefile.3ds archive           # release + archive-upload in one shot
```

- ★★ **Item id = `turok3ds-port`** (`IA_ITEM` var, the Makefile default as of 2026-07-07). **The old `turok3ds`
  item is DEPRECATED — the user does NOT use it; the public reddit release links `turok3ds-port`.** Only publish
  to `turok3ds-port`. (`turok3ds` still exists but is dead; don't upload to it.)
- Metadata mirrors the `forsaken3ds` item (mediatype=software,
  collection=open_source_software, creator "Colby Shores (3DS Port)", subject tags, description). Re-running
  replaces the files in place at the same URL and keeps prior versions in the item history.
- Upload uses the **`ia` CLI** (internetarchive module) with the S3 keys in `~/.config/internetarchive/ia.ini`.
  ★ The working binary is **`~/miniconda3/bin/ia`** (v3.4.0) — the `~/.local/bin/ia` shebang points at a
  python that lacks the module, and `python3 -m internetarchive` fails (no `__main__`). The Makefile defaults
  `IA` to the conda one; override `IA=<path>` if it moves.
- **The retail ROM is DELIBERATELY bundled in the CIA** (user's explicit call — self-contained install, no SD
  ROM needed). This differs from Forsaken, which excludes the Nintendo firmware blob. Do NOT strip the ROM.
- **CIA Title ID = `000400000F705300`** (UniqueId `0xf7053`, Makefile `APP_UNIQUE_ID`) — distinct from
  Forsaken's `0xff4ba/bb/be/bf` and off the `0xff3ff` devkitPro-template default, so no HOME-menu slot
  collision. Never change it without checking for collisions (see the §10 CIA-packaging note).
- Prereqs (all gitignored, user-supplied, already in place): `baserom.us.v12.z64`, `turok.jpg`, `turok.ico`,
  `turok.wav`, and the `makerom`/`bannertool` binaries in `tools/3ds-cia/`.
- First release live: **2026-07-06** — `turok.cia` + `turok.3dsx` (9.1 MB each) at
  https://archive.org/details/turok3ds-port (the public item; the old `turok3ds` is deprecated).

---

## 9. Conventions

- Platform gates: `PLATFORM_PORT` (any host), `PLATFORM_3DS` (adds 3DS-only). Never `#ifdef`-fork game logic
  when an endian/alignment accessor in `port/` will do.
- All endian swaps in `port/src/turok_swap.c`; one `turokSwap<Type>()` per asset type.
- The single ROM read seam is `piRead()` in `romdata.c` — platform-agnostic signature.
- Fix Fast3D decode/state bugs **once** in `gfx_pc.cpp`; backends only differ in how they realize state.
- After any `-D` flag change, clean-build (objects are keyed by defines).
- Update this file and `docs/` as findings land — it is the project's memory across sessions.

---

## 9b. BRANCH LAYOUT — THIS BRANCH IS THE HARDWARE SOAK HARNESS (2026-12-04)

**This branch (`hw-soak`) exists for ONE purpose: proving the 3DS build on real hardware (an Old
3DS on the netload appliance), unattended, for as many cycles as the evidence needs.** It is
`master` (the shipping tree: GBI removal, native renderer, pruned N64 SDK) plus the harness.
Nothing here is shipping code.

- **Never merge `hw-soak` into `master`, and never copy the harness's files into `master`.** The
  harness is a temporary instrument; it must be removable in ONE step when the device work is done —
  which is only possible because it lives on its own branch.
- `hw-soak` is **protected on the fork** (no force-push, no delete). A harness change lands here.
  If `master` needs a harness fix, **rebase `hw-soak` onto `master`** — never merge backwards.
- The harness code is *also* gated (`TUROK_HW_HARNESS`), and `Makefile.3ds`'s `release` target
  **hard-errors** if `TUROK_HW_HARNESS=1` or `TUROK_AUTOQUIT` is set, so it can never ship inside a
  release artifact. The gate is a second line of defence; the branch is the isolation.
- `AGENTS.md` is a symlink to this file; cross-tool agents read the same document.

### What the harness adds

| file | what |
|---|---|
| `tools/hw_cycle.sh` | the unattended loop: build → push → boot → run → self-quit → pull log |
| `port/src/sys_3ds.c` | `plat3dsHarnessArm` / `plat3dsHarnessDone` (autoquit + the done-marker) |
| `port/src/turok_main.c` | the harness hook (chain-load the stub; `debug 1` so the log is fetchable) |
| `port/fast3d/gfx_3ds.c` | the chain-load registration |
| `Makefile.3ds` | the `hw-3dsx` target (ROM bundled in RomFS; cfg auto-created) |
| vault `20-runbooks/3ds-autonomous-hardware-profiling-loop.md` | the harness runbook and verdict meanings |

### Running it

```sh
git switch hw-soak
tools/hw_cycle.sh --soak 10          # 10 cycles, summary at the end
tools/hw_cycle.sh --secs 60 --cycles 3
tools/hw_cycle.sh --ip 192.168.4.167 --no-build
```

Console prep (once, by a human): the console must be in the netload-stub autoboot
(`atm cmd "config_autoboot netload"`). **No SD prep needed** — the ROM rides in the 3dsx's RomFS and
`turok.cfg` is auto-created on first boot.

### Verdicts — completion is a POSITIVE signal

| verdict | meaning | what to do |
|---|---|---|
| `SOAK_OK` | every cycle produced a FRESH log | done |
| `STALE` | the run wrote nothing (the log did not change) | **not a pass** — data, not success |
| `TIMEOUT` | the loop never closed | **do NOT raise the timeout** — find what cannot happen |
| `PUSH_FAIL` / `NO_LOG` | setup or fetch failed | fix the setup, not the timeout |

### Traps (each already paid for once)

- **NFS timestamps defeat `make`** — the runner force-cleans; `build_port.sh` recompiles fresh.
- **ATM `:8080` serves missing files as 200/`file not found`**, and forbids some paths. Judge
  absence by **body** + the boot.log md5 freshness proof, never by status alone. A stale
  `hw_done.txt` once read as a pass; the runner requires a NEW marker tick.
- **Never `DoApplicationJump`** (wedges APT on Old 3DS) — `exit(0)` *is* the handoff.
- **`svcGetSystemTick`, never `osGetTime`**, for the autoquit deadline.
- Do not re-derive the retired 3DS-6 emulator families — table in the vault note
  `10-projects/turok/gbi-free-3ds6-handoff-2026-12-05-verbatim.md` §5.

### Where the knowledge lives

Durable findings, patterns and runbooks live in the shared Obsidian vault (`port-docs` MCP). This
project's slug is `turok` → `10-projects/turok/findings/<topic>.md`. The harness's own runbook is
`20-runbooks/3ds-autonomous-hardware-profiling-loop.md`. Read the vault's
`30-architecture/patterns/` and `50-tooling/` before answering an architecture or tooling question.

---

## 11. Build & debug recipe (READ THIS — `make` is unreliable here)

The repo is on an **NFS mount with unreliable timestamps**, so `make` skips rebuilds of changed files and
links **stale objects** (a `cart.h` edit silently won't take). Always build with the script, which compiles
every TU fresh to a **local** dir:

```bash
tools/build_port.sh            # -> /tmp/turok_build/turok   (release, -O1)
tools/build_port.sh debug      # -O0 + memcpy/SIGSEGV guard linked in (for crash diagnosis)
TUROK_MAX_FRAMES=8 /tmp/turok_build/turok      # run headless, bounded
```

**Debugging methodology that WORKS here** (gdb can't unwind through the asm `memcpy`; 32-bit ASan aborts in
its own init and prints nothing):
- `port/src/romdata.c` logs every DMA `(dst, devAddr, nbytes)` and bounds-checks vs the cartdata buffer —
  catches bad cart reads (wrong size/offset = an endianness or parse bug).
- `port/tools/memcpy_guard.c` (linked in `debug`/`asan` builds via `-Wl,--wrap`) records the last
  memcpy/bcopy and installs a **SIGSEGV handler** that prints the fault address + last copy + a short
  backtrace. Then map frames with `addr2line -f -e /tmp/turok_build/turok 0x<addr>`.
- Pattern: run → read the SIGSEGV fault addr + backtrace → `addr2line` the game frame → inspect that source →
  fix (usually a missing `ORDERBYTES` on a big-endian asset value) → rebuild → repeat. Each cycle advances the
  boot one crash further.

### 11.1 ★ THE RALPH WIGGUM LOOP — autonomous 3DS boot bring-up (launch → trace → fix → repeat)

> *"I'm helping!"* — a deliberately dumb, persistent loop: keep launching, read where it died, fix that one
> thing, launch again. Each turn advances the boot exactly one hang/crash further. Run it AUTONOMOUSLY until
> the game reaches its loop / renders a frame / plays audio — don't stop to ask between iterations.

**The loop (one iteration):**
1. **Build** the change: `make -f Makefile.3ds` → `build_3ds/turok.3dsx` (the 3DS make is NOT NFS-stale like the
   PC one; it's fine. After a PC-shared file also `tools/build_port.sh` to confirm PC still builds.)
2. **Health-check Mandarine** (it WEDGES after ~5-10 rapid launches — the #1 time-sink): `pkill -9 -f
   'AppRun.wrapped'; pkill -9 -f '\.mount_mandar'` (the AppImage child is `AppRun.wrapped`, NOT matched by
   `pkill mandarine`), then a **~40 s cooldown** before relaunch. NEVER `rm -rf /tmp/.mount_mandar*` while one is
   live — it corrupts the AppImage mount and Mandarine then exits-on-launch (empty log) until a long recovery.
3. **Launch + trace.** Two channels, pick per need:
   - **boot.log (FAST, default):** gdbstub OFF (`~/.config/mandarine-emu/qt-config.ini use_gdbstub=false`),
     `DISPLAY=:1 ~/Desktop/citra/mandarine.AppImage build_3ds/turok.3dsx`, wait ~30 s, read
     `~/.local/share/mandarine-emu/sdmc/3ds/turok/boot.log`. **The LAST line = where it hung/crashed** (written by
     `plat3dsBootLog`, aka the `BL("…")` macro in turok_main.c, per-line fflush). To narrow, add more `BL("…")`
     trace points around the suspect span and rebuild. (Stage the ROM at `…/sdmc/3ds/turok/baserom.us.v12.z64`.)
   - **gdb (RELIABLE pin, slower):** gdbstub ON; harness `/tmp/boot_probe.sh <gdb-cmds> <elf> <3dsx>` (polls
     `:24689`, runs `gdb-multiarch -batch` timeout-bounded — a hung `continue` ⇒ rc 124, last printed breakpoint
     = the hang boundary; `[New Thread N]` = a thread was created). Use when boot.log is too coarse or Mandarine's
     no-gdb path is being flaky. ★ GOTCHA: needs `use_gdbstub=true` AND `use_gdbstub\default=false` (a reboot
     resets `\default=true`, which makes Mandarine IGNORE the value → port never opens). NB gdb's `continue` runs
     ASYNC on Mandarine's stub and a guest data-abort is NOT forwarded as a signal — so gdb is good for HANGS, bad
     for CRASHES (use the log file below for crashes).
   - **★ THE MANDARINE LOG FILE (BEST for a CRASH — gives the faulting PC, no gdb):** with `log_filter=*:Trace`
     (qt-config.ini), Mandarine writes `~/.local/share/mandarine-emu/log/mandarine_log.txt`. A guest wild/NULL
     deref logs `HW.Memory <Error> ... unmapped ReadNN @ 0x<addr> at PC 0x<pc>` — `addr2line -e build_3ds/turok.elf
     0x<pc>` gives the function. Tells you the bad address class too: `@ 0xEA00xxxx`/garbage = a wild pointer
     (endianness/relocation); `@ 0x0000000C/0xE` = a NULL+offset struct-field deref (N64 null-tolerance — Mandarine
     RETURNS 0 and continues, so a one-shot is "tolerated", but on real HW it data-aborts → guard it). A repeated
     same-PC read = a SPIN. `: > mandarine_log.txt` before each run so the trace is fresh.
4. **Diagnose + fix the ONE thing**, then go to 1. The recurring 3DS hang/crash classes (fix-and-advance):
   - **hosted-libc shadow** — the game ships its own `memset`/`memcpy`/etc. (memory.c) that statically SHADOWS
     newlib's, and libctru calls it pre-`main` → hang. Gate the override out on `PLATFORM_3DS`. (THE pre-main fix,
     commit `e1a6b47`. Detect by intersecting game symbols vs BOTH `libctru.a` AND `libc.a`.)
   - **emulator-unsupported blocking call** — e.g. `ndspInit()` BLOCKS in Mandarine without `dspfirm.cdc` instead
     of returning an error → gate it behind a flag / skip (commit `27f2932`, `audio_3ds` cfg).
   - **ARM byte-alignment fault** (ARMv6K) — a `vldr`/`ldrd`/`ldm` on a misaligned byte-parsed buffer → the
     `turok_align.h` accessors (see the alignment sweep). A data-abort shows in the Luma crash dump / a gdb SIGSEGV.
   - **N64 null-tolerance / endianness** — same classes the PC boot hit; fix the same way (guards / `ORDERBYTES`).
5. **Audio verification (the "pipe the audio" tooling).** The classic-ABI synth+mixer is PC-validated; to hear/
   measure SFX+music, capture the game's synthesized PCM to a WAV and analyze it (no speakers needed):
   `TUROK_FPS=30 TUROK_FAKEINPUT=5 TUROK_AUDIO_WAV=/tmp/a.wav TUROK_MUSIC=1 <pc-build>` + frames = seconds×30
   (the headless audio recipe), then inspect peak / %-active / dominant frequency. On the **3DS** path, audio is
   gated off until `ndspInit` works (the DSP-firmware item); once on, capture Mandarine's PulseAudio out
   (`parec`/`pacat`) to a WAV and analyze the same way. Use audio as a liveness signal too (silence vs. a tone vs.
   real SFX tells you how far the synth got).

**Stop conditions:** the game reaches `mainproc`/its frame loop, renders a non-black frame (capture the
Mandarine top-FB via `plat3dsCaptureTopFB` / a screenshot), or a genuine product decision / a wedged emulator
that needs a human (e.g. dumping `dspfirm.cdc`, a Mandarine restart). Otherwise: keep looping.

### 11.2 ★ TURN 3DS DEBUGGING ON / OFF (the checklist for "turn on debugging")

A shipped/play build has ALL diagnostics OFF (commit `6d480f2`). When the user says **"turn on debugging"**, flip
these ON (do all that fit the task; the boot traces + the crash log + gdbstub are the usual trio); **"turn off
debugging" / "clean build"** = revert them. Most are runtime flags (NO rebuild) — only #4 needs a rebuild.

1. **Boot/trace logging (`plat3dsBootLog` / the `BL("…")` lines + `svcOutputDebugString`).** Runtime, no rebuild.
   - ON: add a line `debug 1` to `sdmc:/3ds/turok/turok.cfg` (host: `~/.local/share/mandarine-emu/sdmc/3ds/turok/turok.cfg`).
     Gates `g_cfg_debug` (config.c) → `plat3dsBootLog` (sys_3ds.c). OFF: drop the line (or `debug 0`).
   - Read the trace at `sdmc:/3ds/turok/boot.log` (host: same path under `…/sdmc/…`). **Last line = where it hung/crashed.**
     `: > boot.log` (or `rm`) before a run for a fresh trace. Add more `BL("…")` points + rebuild to narrow.
2. **gdbstub (the gdb debugger — for HANGS).** Emulator setting in `~/.config/mandarine-emu/qt-config.ini`.
   - ON: `use_gdbstub=true` **AND** `use_gdbstub\default=false` (★ `\default=true` makes Mandarine IGNORE the value;
     a machine reboot resets it to `true`, so always set both). Port `24689`. OFF: `use_gdbstub=false`.
   - Harness: `/tmp/boot_probe.sh <gdb-cmds> <elf> <3dsx>` (kills `AppRun.wrapped`/`.mount_mandar`, polls `:24689`,
     runs `gdb-multiarch -batch`). gdb's `continue` is ASYNC on Mandarine + a guest fault is NOT forwarded as a
     signal → gdb is good for HANGS (breakpoints + the last-reached one), useless for CRASHES (use #3).
3. **The Mandarine crash LOG (the faulting PC, no gdb — BEST for a crash).** `log_filter=*:Trace` (qt-config.ini, on)
   → `~/.local/share/mandarine-emu/log/mandarine_log.txt`. `: > <log>` before a run; a guest wild/NULL deref logs
   `HW.Memory <Error> … unmapped ReadNN @ 0x<addr> at PC 0x<pc>` → `arm-none-eabi-addr2line -f -e build_3ds/turok.elf
   0x<pc>`. `@ 0xEA00…`/garbage = wild ptr; `@ 0x0000000C/E` = NULL+offset field (Mandarine returns 0/continues =
   "tolerated", but a real-HW abort); same-PC repeated = a spin.
4. **Diagnostic `__appInit` (pre-`main` thread/service probe — ONLY for a pre-main hang).** Needs a rebuild.
   - ON: add `-DTUROK_DIAG_APPINIT` to `Makefile.3ds` `DEFINES` + `make -f Makefile.3ds`. Strong `__appInit` mirroring
     libctru's order with clean gdb-breakpoint boundaries + a test-thread probe + `svcOutputDebugString` traces.
     OFF: drop the define (libctru's weak `__appInit` is the default).
5. **Audio / ndsp (ONLY to test audio — currently crashes).** Runtime: `audio_3ds 1` in `turok.cfg` → calls
   `ndspInit` + un-gates music (`LoadSeq`) + SFX (`CScene__DoSoundEffect`). Needs `dspfirm.cdc`; the CSP/SFX ARM-parse
   bugs are OPEN, so this currently crashes the level (that's why it's off). Default `0` = silent + stable.
6. **PC-side debugging (the ground-truth target — fastest iteration).** `tools/build_port.sh debug` (-O0 +
   memcpy/SIGSEGV guard), `tools/build_port.sh ubsan` (-fsanitize=alignment, the ARM-alignment pre-flight),
   `TUROK_WATCHDOG=1` (backtrace a freeze), `romdata.c` DMA logging. Headless audio: `TUROK_AUDIO_WAV=x.wav`.

**Screenshot the running 3DS game (★ CORRECTED 2026-06-22 — the old "window is titled `turok`" was wrong for the
current build):** the current Mandarine titles its window **`Mandarine <hash>`** (e.g. `Mandarine 418c25c`), NOT
`turok` and NOT lowercase `mandarine`. Search `--name 'Mandarine'` and pick the LARGEST match: `for w in
$(DISPLAY=:1 xdotool search --name Mandarine); do eval "$(DISPLAY=:1 xdotool getwindowgeometry --shell $w)"; keep
max WIDTH*HEIGHT; done`, then `DISPLAY=:1 import -window <id> out.png`. The game render fills the TOP band; the rest
is black. Launch via a background run (`DISPLAY=:1 ~/Desktop/citra/mandarine.AppImage <ABS>/turok.3dsx`) — the
AppImage LAUNCHER process may report exit 1 while the REAL emulator (`AppRun.wrapped`) keeps running, so don't
trust the launcher's exit code; confirm with `ps aux | grep AppRun.wrapped` + the SD `boot.log`. Set the level via
`turok.cfg` `warp <id>` (verified: 0=fire pit, 2000=foggy temple outdoor, 6000=Campaigner boss arena). The A-trace
`boot.log` lines (`A: CScene__Construct …`/`A: reset block done`) confirm the game booted + the warp loaded.

**★★ TWO shell gotchas that SILENTLY EAT these commands (each cost real time this session — "exit 1, no output"):
(1) the harness shell runs with `set -e`, so ANY non-zero step — a `pkill`/`grep`/`ls`/`xdotool search` that finds
NO match returns 1 and ABORTS the whole multi-line script before the later commands run. Guard every such command
with `|| true`. (2) `pkill -9 -f 'AppRun.wrapped'` is SUICIDAL: `-f` matches the FULL command line, and the bash
command you are typing CONTAINS the literal "AppRun.wrapped", so pkill kills your OWN shell → again "exit 1, no
output". Kill Mandarine with `pkill -9 AppRun` (process-NAME/comm match, NO `-f` — never matches your bash) or by
PID. (Same family as the documented `pkill -x turok` rule.) Foreground `sleep` works inside a bounded `for` loop
with `|| true`, but the harness may block/auto-background a bare long `sleep`.**

**Mandarine hygiene (applies whenever launching):** it WEDGES every ~5-10 rapid launches (a stuck D-state
`kworker/…events_unbound`); kill with `pkill -9 AppRun` (NOT `-f` — see the suicide gotcha) + a ~40-60 s cooldown,
or a reboot for a hard wedge. Never `rm -rf /tmp/.mount_mandar*` while one is live.


## 9c. ARM11 / Old 3DS platform rules (adopted from T2K)

Rule IDs (R1–R11, T1/T2, P1–P6) are T2K's, from `/mnt/nas/Development/t2k/AGENTS.md`
(rev 2026-10-14, amended 2026-10-19), so they can be cross-referenced; `mdk-sdl` and
`forsaken` carry the same contract in their own `AGENTS.md`. The C++ "C with classes" half of T2K
is deliberately NOT adopted: Turok is C (`src/PR/tengine/` + `port/`). T2K's gate scripts
(`tools/runner/gates_vfp.py`, `audit_*.py`) are not ported here, so everything below is **review +
hardware validation** until a gate exists; do not claim a rule "passed" from a build alone.

**Turok context.** The game logic is original N64 C full of float math that must stay behaviorally
identical; the 3DS build is devkitARM `-march=armv6k -mtune=mpcore -mfloat-abi=hard -O2`
(`Makefile.3ds`), and the audio thread runs on core 1 (`port/src/audio_3ds.c`). The Old 3DS
(ARM11 MPCore, VFP11/VFPv2, 16 KB L1I + 16 KB L1D, no hardware integer divider) is the target.
**Policy and hardware fact are different:** these rules are conservative regression rules for this
engine, not proof that every prohibited construct is slow. Record console, clock, cache settings and
stereoscopic mode for every measurement; a New-3DS-boosted run is not an Old-3DS pass.

### Hot path (T2K §2)

A function/loop body is HOT if it runs per frame AND is in the top 15 of a captured profile, OR runs
>= 256 times per frame, OR is annotated `/* @hotpath */`. **The hot set comes from a current profile,
never from memory**; a function that entered the top 15 since the last capture is newly in scope.
Init, level load, menus, asset decode/swap, parsing and teardown are COLD: do not "clean them up" to
satisfy hot-only rules. R2-R9 and R11 are hot-only; R1, R10, T1/T2 and P1-P6 are not.

### MUST (build-blocking)

- **R1 — FPSCR FZ (bit 24) + DN (bit 25) on every float thread.** Applies hot or cold. libctru's
  `initThreadVars()` sets both on supported entry paths; verify the linked version and the actual
  thread entry, never assume (main-thread state is no evidence for a worker). Establish/read back at
  entry of every new float-touching thread and keep a rationale comment (decay can reach subnormals;
  FZ/DN are the chosen numerical mode; FPSCR is per-thread). Unexplained FPSCR asm is a finding. FZ/DN
  change numerics: never toggle mid-gameplay. Today the audio thread reads FPSCR back at entry
  (`audioThreadMain`, `audio_3ds.c`; libaudio's env/pitch BUILD math uses floats there); a new worker
  or a main-thread check must follow the same pattern.
- **R2 — No float->int conversion in a hot loop body** (casts, `lroundf`, float-derived array index).
  Hoist invariant conversions, keep integer domains integer. Not every `vcvt` is float->int; inspect
  generated code; never integerize a continuous quantity just to satisfy a scan.
- **R3 — No float comparison driving control flow in a hot loop** (`vcmp` + `vmrs`). New occurrences
  are restricted pending profiling and a fidelity review. Ported gameplay predicates (collision/hit
  windows, AI thresholds) are the protected set: pin them (`@vfp-exempt R3`), do not "fix" them.
- **R4 — No `double` anywhere in the 3DS build** (owner ruling 2026-12-10). Use `float` and
  `f`-suffixed literals; `(float)M_PI * k` not `(float)(M_PI * k)`. Beware macros that hide promotion
  (headers, Citro3D angle macros, `M_TAU`): recheck headers and generated code, a text scan clears
  nothing. The former "mechanics-gated `double`" exemption is withdrawn: bit-exact gameplay is not
  required and attract-demo desync is acceptable.
- **R5 — Loop counters and indices MUST be integer.**
- **R6 — No libm transcendentals in hot paths.** Trig goes through one LUT path shared by every
  target; no `#ifdef __3DS__` LUT/libm fork (a host harness must prove the 3DS arithmetic). Do not use
  `__builtin_floorf` for range reduction (VFPv2 has no float floor; it lowers to `bl floorf`; inspect
  on a new toolchain). Init the table from every entry point before first use or every call returns 0.
- **R10 — Build flags follow the devkitPro baseline and are verified.** `ARCH := -march=armv6k
  -mtune=mpcore -mfloat-abi=hard -mtp=soft` MUST reach compile AND link (check effective commands, not
  just the `ARCH` line). Keep `-mtp=soft` (thread-pointer helper, unrelated to the float ABI). Do not
  add `-ffast-math`/`-Ofast`, and do not add `-fsingle-precision-constant` globally: the tree was
  written against default double literals, so it silently changes ported float math. T2K keeps
  `-fno-math-errno` (lets `sqrtf` lower to `vsqrt.f32`); `Makefile.3ds` does not set it today, so
  adding it is a measured change, and code must not depend on `errno` from math functions. Optimization
  level or flag changes need a clean build, disassembly of an affected function, and a hardware capture.

### Temperature-independent (apply in COLD paths too)

- **T1 — Solve, don't search.** Do not iterate toward a value with a closed form (linear/invertible in
  the unknown); iterative search hides its termination in a step size.
- **T2 — No float comparison in a LOOP CONDITION**, at any temperature. `while (x > lim) x -= step;`
  is a termination hazard; use an integer iteration count or solve it (T1). Narrower than R3.
- **Standing exemption — bounded normalisation.** Angle/hue wraps like `while (a > 180.0f) a -= 360.0f;`
  read as T1/T2 violations but run one or two iterations on near-range input, and a closed form
  (`fmod`) is not bit-identical to repeated subtraction. Pin `@vfp-exempt T1`/`T2`, do not rewrite.
  The rules are for code being WRITTEN, not a licence to rewrite ported math that already works.

### SHOULD

- **R7** — Hardware `vdiv`/`vsqrt` exist; hoist a reciprocal out of the loop rather than dividing per
  element. Do not table them; a Quake-style fast invsqrt is slower on VFPv2 (T2K cites Forsaken).
- **R8** — Fixed-point domains must not implicitly promote back to float mid-loop.
- **R9** — Stay inside the 32 single-precision VFP registers; doubles and long live ranges spill.
  Count generated loads/stores, not source variables.
- **R11 — No integer divide/modulo by a RUNTIME value in a hot loop.** The ARM11 has no integer divide
  instruction; runtime `/` and `%` call `__aeabi_idiv`/`__aeabi_idivmod` (plus spills). A
  compile-time-constant divisor is not automatically a finding. `((x % n) + n) % n` is two helper
  calls; where the value is proven within `-n <= v < 2n`, `if (v < 0) v += n; else if (v >= n) v -= n;`
  is an exact identity — prove the bound per site. RNG range reduction is the usual hot offender.
  T2K's `audit_r11_idiv.py` is a screen, not a proof; a hit is a candidate to confirm in a profile.

### Exemptions (T2K §5)

Inline only, this grammar, no paraphrases (a pin records a reviewed reason — pixels, hit tests,
rounding, asset bytes, measured trade-off — it is not a TODO; do not strip pins to "clean up"; do not
add hot-only pins to cold code):

```
/* @vfp-exempt R<id>[,R<id>...] — <reason>. measured <cost-or-n/a>. Verified <YYYY-MM-DD>. */
```

Do not rewrite an exempted gameplay predicate without a new measured Old-3DS capture showing a win
AND a fidelity verdict that the hit set is unchanged.

### Explicit non-rules (T2K §7)

Do not report: an integer loop counter driving float math in the body; mixed int/float in one
function when the hot loop stays in one domain; ordinary float math in COLD code as a hot-path finding;
float comparisons outside loops as R3/T2; hot-only findings in code meeting none of the three hot
criteria. Do not: measure New-clocked and call it Old; treat a green `.3dsx` as a perf pass (Old 3DS,
looked-at frame).

### Scope (adapted from T2K §8)

In scope: C compiled into the 3DS build — `src/PR/tengine/` game code and the 3DS/port TUs under
`port/` (what `Makefile.3ds` builds). Out of scope: PC-only backends and host tooling, `tools/`,
vendored third-party code.

### P1–P6 — 3DS platform requirements (T2K §11; correctness, applies cold too)

- **P1 Lifecycle.** Service `aptMainLoop()` regularly and exit when it returns false; never block it
  on a worker or replace it with an unconditional loop. Use `aptHook` for app-specific suspend/resume;
  do not advance gameplay by wall-clock time spent suspended (rebase the frame timer on resume).
  Release only successfully acquired resources, in dependency order; stop producers before destroying
  what they use. A startup failure must not jump into cleanup of uninitialized state.
- **P2 Citro3D ownership.** One documented owner of Citro3D state; workers prepare data but never
  mutate shared GPU state concurrently, and GPU calls do not move between threads casually. Draw only
  after a successful `C3D_FrameBegin`, pair each with one `C3D_FrameEnd`, select the intended target
  before issuing commands. Preserve both-eye targets/slider; gameplay advances once per simulation
  step, never once per eye.
- **P3 GPU completion / cache / pacing.** Keep submitted buffers and textures valid until the GPU is
  done; the completion boundary goes BEFORE CPU reuse (waiting later cannot repair an earlier
  overwrite). CPU-thread ownership, cache visibility and GPU completion are three separate
  obligations; a lock or flush is not a GPU fence. Citro3D waits in `C3D_FrameBegin` and
  `C3D_FrameEnd(0)` flushes linear memory — preserve unless an alternative is measured. No redundant
  VBlank waits, manual swaps, per-draw waits or cache flushes; measure CPU prep, GPU work and wait
  time separately (wait is not CPU math).
- **P4 Workers and shutdown.** Document ownership/lifetime of data shared between simulation,
  rendering, audio and I/O; use supported locks/events/atomics with an explicit handoff (`volatile` is
  not synchronization). Do not busy-spin for routine work or hold a shared lock across slow I/O or a GPU
  wait that the other side needs to make progress; keep queues within a stated memory budget. On
  shutdown signal workers, unblock their waits, and confirm completion (join joinable libctru threads)
  before freeing shared data. New float workers get R1. **Do not raise thread count, priority,
  affinity or stack size as an unmeasured performance fix.** Respect the stack you were given: no
  recursion or large locals on a worker without sizing against its actual `threadCreate` stack (audio
  thread: 256 KB, `audio_3ds.c`).
- **P5 RomFS/SD/streaming.** Check open/read/write/close results; tell a complete asset from a short
  read and a successful save from a failed write/close; missing assets, failed mounts and full storage
  need a defined error path, not an unbounded retry in the frame loop. Keep unpredictable blocking
  I/O, asset decode, directory scans and verbose logging out of frame-critical work unless a measured
  exception is documented. Preload small assets; stream large data with a bounded buffer. Loading
  changes must preserve asset bytes and current audio/gameplay behavior.
- **P6 Evidence.** Build/math change: clean build commands, tool versions, relevant disassembly, fidelity
  check, comparable hardware capture. Rendering/sync: busy-scene pacing, both-eye/slider, buffer reuse
  under load, clean teardown. Lifecycle/workers: HOME return, lid sleep/wake, repeated pause/resume,
  clean exit, no stuck waits or duplicate workers. Filesystem/streaming: missing/read-error handling,
  save failures, streaming under load. Record hardware, scene, clock/cache, build revision and stereo
  mode; if Old-3DS hardware was unavailable say so. A documentation-only change is not a perf pass.

---

## 10. Port edits to game source (keep this log honest)

The full append-only edit log (2026-07 through 2026-08) is archived in the Obsidian vault at
`10-projects/turok/claude-project-memory.md`. It is omitted here so this file fits in a single
context window; record new port edits in the vault copy.

---

## ★★★ NETWORK TELEMETRY (`n3dlink`) — the diagnostic channel moves OFF the SD card (2026-08-05) ★★★

> **THE WIRE FORMAT IS A CONTRACT SHARED BY THREE REPOS** — this port, `../perfect_dark`, and the
> `netload_stub` host daemon. It is written down ONCE, in the Obsidian vault:
> **`20-runbooks/3ds-network-telemetry-contract-udp-log-blob-command.md`**. Do NOT change the packet
> layout, type ids or ports here alone; `port/src/net3ds_log.{c,h}` is intentionally byte-identical
> to Perfect Dark's copy, so a fix in one must be ported to the other. Two divergent copies of a wire
> implementation is precisely the drift the contract exists to prevent.

**WHY IT MATTERS HERE SPECIFICALLY.** `plat3dsBootLog` does `fopen`/`fputs`/`fflush`/`fclose` **per
line**, deliberately, so a data abort cannot lose the trail. On real hardware that is ~1-4 ms per
line. The sibling Perfect Dark port hit the consequences four separate times — a diagnostic build
running at ~6 fps and read as a *renderer* regression, a failed `fopen` costing 6.7 ms/frame and
blamed on a camera clamp, and (worst) a 288 KB screenshot write **between A/B capture arms that moved
the camera and invalidated two published comparisons**. That last one is not a performance problem;
it is the instrument changing what it measures.

**AS BUILT (`TUROK_NETLOG`, default 0):** `port/src/net3ds_log.{c,h}`, armed by `plat3dsNetLogInit()`
from `main()` **after** `turokConfigLoad` (so the `debug 1` gate is known) and after libctru init.
When armed, `plat3dsBootLog` sends the line as a UDP datagram and skips the SD; otherwise the old path
runs unchanged. Host from `sdmc:/3ds/turok/netlog.txt` (`ip` or `ip:port`), else broadcast.
★ It PRESERVES the property the per-line `fopen` exists for — the line has left the process before the
call returns — while removing the stall.

**★ THE RULES (each is a failure the sibling port already paid for):**
1. **Non-blocking socket, counted drops, no retries.** A blocking send is the SD stall relocated.
2. **★★★ ABSENCE MUST NOT READ AS ZERO.** Per-stream sequence numbers + a periodic `STAT` packet, so
   "the instrument is silent" and "the instrument measured nothing" stay distinguishable. Confusing
   those two is the most repeated diagnostic failure across both ports.
3. **The daemon is NEVER required** — nothing listening means datagrams drop and the game is fine.
4. **Cannot be armed before `main()`.** `socInit` needs the heap and `soc:U`; creating anything before
   the C runtime is up is a documented crash class on this platform (PD saw a prefetch abort with the
   loader's path string in `pc`). Early-boot traces stay on `svcOutputDebugString`.
5. **Keep it switchable off**, and after enabling it re-check that a known-good arm still reproduces —
   a network path is new run-to-run variance in a harness whose value is that arms are comparable.

**★ HONEST LIMITATION, and the upgrade path if this port ever needs it:** the send happens on the
CALLING thread (this port has no async log drain). A non-blocking `sendto` is microseconds, so it is a
large improvement — but if Turok ever logs per-draw the way PD does, adopt PD's staging-buffer +
low-priority drain thread as well. Batching is what makes that cheap; per-line datagrams are merely
cheaper.

**☒ `3dslink -s` / `link3dsConnectToHost` is NOT the transport** (fallback only): that socket exists
only when launched by `3dslink`, dies at any chain-load, and is a blocking TCP write on the calling
thread.

**★ FREE AND UNUSED: the Luma3DS Rosalina GDB stub** — Rosalina → Debugger Options → enable, then
`arm-none-eabi-gdb build_3ds/turok.elf -ex 'target remote <3ds-ip>:4003'`. Real breakpoints and
backtraces on hardware with no code change; far better than hand-decoding Luma dumps. Breakpoints, not
Ctrl-C (the stub cannot cleanly interrupt a running target).

**⚠ STATUS: BUILT AND LINK-VERIFIED (`TUROK_NETLOG=0` and `=1`) BUT NOT RUNTIME-VERIFIED** — the host
daemon does not exist yet, so no packet has ever been sent. Do not report it as working until a run
shows HELLO + STAT arriving.
