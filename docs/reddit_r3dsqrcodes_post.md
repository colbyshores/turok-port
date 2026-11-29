# [Release] Turok: Dinosaur Hunter — native 3DS port (CIA + 3DSX, ROM bundled, install & play)

**Download / details:** https://archive.org/details/turok3ds
**Direct CIA (for FBI QR remote install):** https://archive.org/download/turok3ds/turok.cia

*(QR code image attached — point FBI's "Remote Install → Scan QR Code" at it.)*

---

Been grinding on this for a while and it's finally in good enough shape to share: a native
Nintendo 3DS port of **Turok: Dinosaur Hunter** (N64).

The cool part — this **isn't a decompilation or an emulator wrapper**. It's built from the
**original Iguana/Acclaim engine C source** (from the 2018 leak), recompiled for ARM and wired
to a real 3DS renderer. So it runs as an actual native 3DS app, not N64 emulation.

## Features

- **Native stereoscopic 3D** (the slider works — real depth, not a gimmick)
- **Widescreen** (Hor+, so you see *more* on the sides, not a stretched image)
- **Full audio** — SFX **and** music, on by default (software synth using the retail sound banks)
- **Runs at a locked 30 FPS** on original hardware (beat-free, no judder)
- **In-game save** using the original save system, written to your SD card
- **Options menu**: draw-distance slider, controls, etc.
- **Distance fog, foliage, particles** all rendering correctly on the PICA200
- **OG 3DS *and* New 3DS** supported (OG gets a 16-bit texture tier so it fits in memory)

## Install — dead simple, no ROM setup

The **retail US v1.2 ROM is bundled inside the CIA**, so there's nothing to dump, drag, or
configure. Install it and play.

**Option A — FBI QR (easiest):**
1. Open **FBI** → **Remote Install** → **Scan QR Code**
2. Scan the attached QR
3. It downloads + installs straight from archive.org

**Option B — manual:**
1. Grab `turok.cia` from https://archive.org/details/turok3ds
2. Drop it on your SD card
3. **FBI → SD → turok.cia → Install**

**Homebrew Launcher users:** there's also a `turok.3dsx` on the same page (ROM bundled too, runs
from the HBL — no install needed).

## Requirements

- A 3DS with CFW (Luma/boot9strap) + **FBI**
- ~10 MB free (the CIA is ~9 MB — the game ROM is inside it)
- Unique Title ID (`000400000F705300`) — won't collide with any other homebrew's HOME slot

## Notes / honesty

- It's a **work in progress** — most of the game plays great, but on the original (non-New) 3DS
  some of the denser levels can dip in busy fights. New 3DS is smoother.
- US v1.2 only for now.
- Controls: standard FPS layout; circle pad to move/look, buttons to fire/jump/cycle weapons,
  map on the touch screen. Tweakable in Options.
- If you ever hit an audio issue on a specific unit, you can drop `audio_3ds 0` (or `music 0`)
  into `sdmc:/3ds/turok/turok.cfg` to toggle it — but it should just work out of the box.

Feedback and bug reports welcome. Enjoy the dinosaur murder. 🦖🔫
