# Merge evidence: fix/rnc-overrun (RNC output guard on PC and 3DS)

One change, in `src/PR/tengine/unpack.c`: `RNC_OUT_GUARD` is enabled for every `PLATFORM_PORT` build
(it was `PLATFORM_PORT && !PLATFORM_3DS`). The N64 build is unchanged. The PC binary is unchanged in code
(the macro already applied there). On the 3DS a corrupt RNC stream now stops at the end of its output
allocation instead of writing over the heap.

## Why no spare margin

The output buffer is allocated in `CCacheEntry__DoDecompress` with `CMP_GetDecompressedSize`, the RNC header's
`UncompressedSize`. `InitUnpack` sets `OutputEnd` from the same header field, so `OutputEnd` is the real end
of the allocation on both platforms (32-bit `ULONG` on ARM and on the `-m32` host). `CMP_DecompressData` has no
other caller in the port (`boot.c` is N64-only). The measurement below found no block that decodes past its
declared size, so the measured maximum overrun is 0 and no margin is needed.

## Measurement (host, uncommitted instrumentation)

`UnpackRNC` decoded every block into a scratch buffer of declared size + 1 MiB, with the guard moved to the
scratch end, then logged method, declared size, bytes written, bytes past the declared end, the RNC unpacked
CRC (CRC-16 0xA001 over the declared bytes vs header bytes 12-13) and the cart-cache description
(binary blocks tagged with their type id; music tunes are binary blocks keyed by `MusicID`). The declared
bytes were then copied to the real buffer.

| source | decodes | method 1 / 2 | bytes past declared end | CRC failures |
|---|---|---|---|---|
| runtime: attract + new game (fake input 11, 4000 frames) | 811 | | 0 | 0 |
| runtime: warps 0, 2000, 4002, 8491, 8997, 6000 (fake input 7, 900 frames) | 1091 | | 0 | 0 |
| runtime total | 1902 | 295 / 1607 | 0 (max 0) | 0 |
| offline sweep: every `RNC\x01`/`RNC\x02` block in `baserom.us.v12.z64` (packed CRC valid) | 6670 | 4239 / 2431 | 0 (max 0) | 0 |
| offline sweep: same over `src/PR/cartdata.dat` | 6664 | | 0 (max 0) | 0 |

The offline sweep linked the instrumented `unpack.c`/`huffman.c` (same `-m32` flags as `build_port.sh`) into a
small scanner. Music tunes reached at runtime: binary blocks 0, 1, 2, 4, 5, 6, 8, 9, 13 and 100 (underwater),
plus 1001 (non-music). The tune count in the ROM was not enumerated; the ROM sweep decodes every RNC block,
which includes every compressed binary block.

Runtime kinds: Geometry Texture 785, Object Geometry 403, Animation (Initial) 239, Animation 114,
Grid Section 104, Particle Texture Set 66, Binary Block 31, and the per-level blocks (Sound Effects, Particle
Effects, Objects Attributes, Instances, Grid Bounds, Collision, Sky Texture Set).

## Does anything read past the declared size?

No block has bytes past the declared size, so no consumer can depend on them. The music path could not have
seen them on the N64 either: `SeqReceived` and `SeqPreReceived` copy exactly `m_DataLength` (the declared
size) into `SeqBuffer` / the preload slot, and the sequence player reads `SeqBuffer`, not the decode buffer.

## Was PC music clipped?

No. PC audio with the guard at the declared end (master) and with a 1 MiB margin and no truncation
(measurement build) is byte-identical: `TUROK_AUDIO_LOCKSTEP=1`, mixer, fake input 7, 1800 frames (60.1 s),
warps 0 / 2000 / 4002 / 6000 / 8491, music audible (RMS 1013 to 2820). `tools/audio_ab.py` on 6000:
diff +0.00 dB overall, per window and per band. The candidate build is byte-identical to both.

## The 3DS "music regression" (789bd4c)

The guard cannot have truncated music: no block reaches the guard before its natural end, `OutputEnd` and the
allocation come from the same header field on both platforms, and the decoder runs only on the game thread
(no concurrent user of the shared `OutputPtr`/`OutputEnd` globals). 789bd4c was committed within an hour of
44d942e (3DS music default off because of a CSP-player crash) and b825a15 (music default back on); the
reported regression most likely came from that music on/off churn or the CSP-player state of that build, not
from the guard. The claim in its comment was never measured and is removed.

## Gates

| gate | result |
|---|---|
| `tools/build_port.sh` (sdl2 and egl) | OK |
| `tools/golden_capture.sh` A/B vs base (master 2c06c0f), 16 scenes | 16/16 PNG byte-identical |
| `tools/stagehash_ab.sh` warps 8491 / 4002 / 7999 / 2252 | IDENTICAL (297 / 297 / 293 / 293 frames) |
| audio A/B (above) | byte-identical WAVs, 5 warps x 3 arms |
| `make -f Makefile.3ds BUILD=build_3ds_rnc` | OK |
| `tools/gbi_census.sh \| tail -1` | CLEAN |
| `tools/check_no_fast3d.sh build_3ds_rnc/turok.elf` | PASS |

## For the appliance

The 3DS is the only platform whose code changes: one compare per output byte in the decoder. Check a
music-heavy soak (attract plus warps that switch tunes, e.g. 0, 4002, 6000, 8491) for continuous music, and the
HWI `unpack` zone time against master.

## Old 3DS appliance soak (2026-12-10)

Harness build of `bb44961` (guard on for 3DS), voices on: attract 7 min (30 resets), warps 4002, 6000 and 8491
with fake input 7 (2 min each). 0 stalls, 0 crashes, no frame >= 4 s. Audio: `evtq peak=56 merged=0 dropped=0`,
`voices ... steals=0 dropped=0 full=0`. The `unpack` zone shows the usual per-level load spikes (160-187 ms on a
level change) and 0.0 ms in steady play, as before.
