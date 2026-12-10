# Turok: Dinosaur Hunter — PC / Nintendo 3DS Port

A playable port of *Turok: Dinosaur Hunter* (Nintendo 64, 1997) to PC and
Nintendo 3DS, built from the original Iguana/Acclaim engine source rather than a
decompilation or ROM hack. The full game is playable; updates and fixes
continue to land.

The current renderer is a **state-driven native renderer**. The game builds an
ordered native draw stream, which is replayed by an OpenGL backend on PC and a
Citro3D/PICA200 backend on 3DS. The old F3DEX display-list interpreter is not
used by current builds.

> **Source only — no game data is included.** You must supply your own legally
> obtained game data. See **Required files** below.

## Status

- Playable from the legal screen through the campaign on PC and Nintendo 3DS.
- Stereoscopic 3D on 3DS, controlled by the physical 3D slider; New 3DS CPU
  speedup is requested at startup.
- Original game logic, animation, AI, collision, music, sound effects, options,
  and save systems run from the original engine code.
- PC is the faster development and visual-parity target; the 3DS receives the
  same game and native draw stream through its Citro3D backend.
- Normal areas generally run at the 3DS build's 30 fps present cap. Dense
  scenes — especially the opening temple cinematic and enemy-heavy areas — can
  still drop below that. Performance tuning continues.
- External HD texture packs are **not supported yet**. Texture residency and
  level-load warming are the next planned work; see **Roadmap**.

## Repository map

This code is the current master of both project repositories:

| Repository / branch | Purpose |
|---|---|
| `colbyshores/turok-3ds` — `master` | Main development tree for the native-renderer port |
| `colbyshores/turok-port` — `master` | Mirror of the same current code |
| `colbyshores/turok-port` — `legacy-port` | Preserved snapshot of the former GBI/Fast3D-based port |
| `colbyshores/turok-3ds` — `hw-soak` | Protected hardware-test harness branch; intentionally not part of `master` |

For the renderer design and removal record, see
[`GBI_FREE_SPEC.md`](docs/GBI_FREE_SPEC.md) and the notes under
[`docs/gbi-free/`](docs/gbi-free/).

## Required files

Place your own legally obtained files in the checkout before building:

| File | Location | Purpose |
|---|---|---|
| `baserom.us.v12.z64` | repository root | Retail US v1.2 ROM; asset source and the ROM bundled into release packages |
| `src/PR/cartdata.dat` | `src/PR/` | Cartridge asset blob used by the source build |

Additional local packaging inputs are used for the CIA banner/icon when present:
`turok.jpg`, `turok.ico`, and `turok.wav`. They are not game assets.

Do not commit the ROM or other copyrighted game data.

## Build on PC

Requirements: a 32-bit-capable GCC toolchain and, depending on the backend,
SDL2/OpenGL or EGL/GBM development libraries.

Build the headless/EGL version:

```sh
GFX=egl TUROK_OUT=/tmp/turok_build tools/build_port.sh release
```

Run the windowed SDL/OpenGL version into the first level:

```sh
./play_level.sh
```

Boot to the normal legal/title/attract flow instead of warping into a level:

```sh
WARP=menu ./play_level.sh
```

Other entry points use `WARP=0`, `1000`, `2000`, …, `8000`. The PC build is
the quickest way to inspect rendering changes before testing on a 3DS.

## Build for Nintendo 3DS

Requirements: devkitPro with devkitARM, libctru, Citro3D, and Picasso. The CIA
packaging helpers live under `tools/3ds-cia/`.

Set up the toolchain path used by this checkout, then build the development
`.3dsx`:

```sh
export PATH=/opt/devkitpro/devkitARM/bin:$PATH
make -f Makefile.3ds -j"$(nproc)"
```

Output: `build_3ds/turok.3dsx`.

Run the native-renderer acceptance build, including the check that no Fast3D
interpreter symbols remain:

```sh
make -f Makefile.3ds native-only
```

Build the self-contained release packages:

```sh
make -f Makefile.3ds release
```

Release outputs are `build_3ds/turok.cia` and `build_3ds/turok.3dsx`. The
release build bundles the locally supplied ROM in RomFS, so a release package
does not require a separate ROM file on the SD card.

## Install and run on 3DS

### CIA

Install `build_3ds/turok.cia` with FBI, then launch **Turok** from the HOME
Menu.

### Homebrew Launcher (.3dsx)

Copy the release `turok.3dsx` to:

```text
sdmc:/3ds/turok/turok.3dsx
```

Launch it from the Homebrew Launcher.

A plain development `.3dsx` (the `all` target, without the release RomFS
bundle) expects the ROM here instead:

```text
sdmc:/3ds/turok/baserom.us.v12.z64
```

Settings are stored in `sdmc:/3ds/turok/turok.cfg`; the game creates the
folder and a default configuration when needed. Stereo depth is controlled by
the console's 3D slider and the in-game 3D-depth option.

## How it works

```text
Original Turok engine (src/PR/tengine)
        │  staged native sections, instances, particles and HUD
        ▼
Platform-neutral native staging (port/src/tgfx_common.c)
        ├── PC: native OpenGL backend
        └── 3DS: Citro3D record/replay backend (one pass per eye in stereo)
```

The game still runs its original simulation at the original logic rate. The
native vertex shader performs transform, lighting, and fog work on the GPU;
materials and textures are retained by content identity rather than being
interpreted as N64 display lists every frame.

Audio uses the original Turok sequence/sound-bank data through the project's
classic-ABI audio synthesis path. 3DS audio runs on the application/system
core pair available to homebrew rather than on the main simulation core.

## Performance notes

The 3DS present rate is capped at 30 fps by default. Measured on the project's
Old 3DS test appliance, ordinary gameplay commonly sits at that cap; the
opening temple cinematic and enemy-heavy scenes are the current worst cases.
New 3DS hardware runs the same code at the higher ARM11 clock and with the
speedup flag engaged.

Known remaining costs include game simulation in dense scenes and one-time
texture/music preparation when new content is first used. Those costs are
tracked in vault note `10-projects/turok/findings/combat-frame-protocol.md` (see [`docs/gbi-free/FINDINGS_INDEX.md`](docs/gbi-free/FINDINGS_INDEX.md)).

## Roadmap

Planned work, not currently shipped:

1. **Texture residency and warming** — build a level's working texture set
   during loading and keep it resident for that level, removing first-use
   decode/upload hitches.
2. **Replacement-texture support** — an identity-keyed override point designed
   for a RomFS-bundled HD texture pack, including 512×512 textures, while
   retaining the original ROM textures as the fallback for every missing entry.
3. **Optional presentation models** — evaluate lighting, shadow, and reflection
   approaches proven in the sibling MDK port behind explicit options/flags;
   vanilla rendering remains the default.
4. **Simulation profiling** — continue reducing dense-scene and enemy-present
   frame costs without changing game behaviour.

## Development and verification

Useful entry points:

| Task | Command / location |
|---|---|
| PC reproducible build | `tools/build_port.sh` |
| 3DS acceptance build | `make -f Makefile.3ds native-only` |
| No-interpreter gate | `tools/check_no_fast3d.sh` |
| Emulator boot/capture check | `tools/ralph_emu_check.sh` |
| Renderer specification | [`GBI_FREE_SPEC.md`](docs/GBI_FREE_SPEC.md) |
| Engineering findings | [`docs/gbi-free/FINDINGS_INDEX.md`](docs/gbi-free/FINDINGS_INDEX.md) (notes live in the vault) |

Changes to the renderer should be checked against the PC build and, for
3DS-specific behaviour, in Mandarine and on real hardware when available.
Performance claims should include the scene, hardware model, stereo state,
and frame-time data used to support them.

## Credits and legal note

*Turok: Dinosaur Hunter* and its game data remain the property of their
respective rights holders. This is an unofficial, non-commercial homebrew
port based on the original engine source; it is not affiliated with or
endorsed by Acclaim, Iguana Entertainment, Nintendo, or the current rights
holders.

Port and renderer work © 2026 Colby Shores, licensed under the [MIT License](LICENSE).
