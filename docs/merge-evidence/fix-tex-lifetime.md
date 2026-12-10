# Merge evidence: fix/tex-lifetime (texture image GPU lifetime, liveTex creep verdict)

Branch `fix/tex-lifetime` on master 35ef584. Commit 203c912 changes the 3DS backend only (`port/src/tgfx_c3d.c`,
`port/fast3d/gfx_citro3d.cpp`). The liveTex creep (item 2) turned out to be bounded caches, not a leak, so this
document is item 2's commit and there is no code change for it.
Vault: `turok/findings/texture-image-gpu-lifetime-frame-hold-is-the-guard`, and the 2026-12-10 section of
`turok/findings/level-reset-orphans-cart-owned-resources`.

## Item 1: every path that frees a texture image, and when it runs

3DS frame: build N+1 runs while the GPU executes frame N (`C3D_FrameEnd` to the next `C3D_FrameBegin(SYNCDRAW)`, which
waits for the GPU queue: `C3Di_WaitAndClearQueue(-1)`), then `gfx_citro3d_start_frame` (FrameBegin, retire drain,
`tgfx_c3d_native_frame_reset`), replay/stage, `gfx_end_frame` (`C3D_FrameEnd`), and then `tgfx_native_end_frame`, whose
`tgfx_owner_flush` runs the queued releases while the GPU is rendering that frame.

| path | when | before this branch |
|---|---|---|
| `tgfx_tex_release` from `tgfx_owner_flush` (cart-cache eviction, level reset `tgfx_owner_release_span`, HUD on16 ring recycle, frame-hold owner) | after `C3D_FrameEnd`, GPU busy | `C3D_TexDelete` at once; safe only because the frame hold (`C3D_FRAME_TEX_OWNER`) keeps refs > 0 on every texture a queued draw names until the flush after the next SYNCDRAW |
| `tgfx_tex_release` direct: onscrn.c `onfont_tex2_full` rollback, boot texselftest | build phase / boot | same, plus an unowned dedup hit takes no ref, so this rollback could consume another holder's ref |
| `c3d_texpool_admit` eviction (upload OOM) | build phase, GPU busy | safe: `C3D_TEXPOOL_MIN_AGE` 2 excludes the in-flight and the queued frame |
| `c3d_texpool_frame` budget trim / pressure eviction | frame reset, after SYNCDRAW | safe |
| TEXPOOL_STRESS touch (proof build) | build phase | already retired |
| mesh `verts`/`idx` `linearFree` | owner flush | CPU-only copies (the BufInfo built from them is not drawn); expansions already use the span retire list |

No shutdown or cache-clear path frees images. Verdict: no live use-after-free today. Nothing in the free itself
enforced the rule: one unbalanced decrement would delete an image the GPU is still sampling.

Fix: `c3d_tex_free_image` (release and eviction). If the image's slot is held in the current hold generation
(`held == s_tex_hold`, i.e. a draw of the frame that is queued or executing names it), the image is copied onto a
retire list freed by `tgfx_c3d_retire_drain` right after the next `C3D_FrameBegin(SYNCDRAW)`, together with the
retained spans (`tgfx_c3d_exp_retire` renamed). Any other image is deleted at once, as before. With balanced
refcounts the deferral never fires, so allocation order and command lists do not change. `[memw]` gains `texRet`,
the count of deferrals; nonzero on a normal build means a refcount imbalance. The STRESS proof uses the same list.
A last-use age rule was rejected: it also defers textures the build touched but no draw named, which shifts
allocations. Host GL is unchanged: its driver owns texture lifetime, and the host binary is byte-identical.

## Item 2: liveTex creep verdict (host)

Host attract, cold boot, `TUROK_FPS=0 TUROK_TICK_FPS=0`, no input, `TUROK_MEMW=600`, 40000 frames, 79 level
boundaries. Same-stage `[memlvl]` liveTex (boundary n = 2, 8, 14, ...): 102, 172, 183, 190, 191, 198, 198, 198, 208,
208, 208, 212, 212; last `[memw]` liveTex 223. The appliance figures (102 -> 221 / 171 -> 211) match this curve.

Scratch census (not committed). Every live texture is tagged with its `tgfx_tex_create` call site and dumped
right after each level-reset flush. 80000 frames, 153 boundaries:

| creator | boundary 1 | plateau | plateau reached |
|---|---|---|---|
| cart (textload.c `turokNativeDecodeTexture`) | 8 | repeats 8/28/44/12/x/18 every cycle (x = demo stage, 31..57) | never grows |
| HUD on16 ring (onscrn.c, 96 slots) | 0 | 64 | boundary 50 (f=26029, ~14 min at 30 fps) |
| two-tile glyph cache (onscrn.c `onfont_tex2_full`, pairs) | 30 pairs | 54 pairs = 108 textures | boundary 86 (f=43731, ~24 min) |
| shadow (geometry.c) | 1 | 1 | - |

From boundary 86 to 153 the post-reset total repeats exactly (191/181/201/217/185/x). Verdict: no leak. The creep
comes from two capped caches filling as each attract demo draws HUD blocks or glyphs it has not drawn before. It
stops after ~25 min of attract. In real play, text can add glyph pairs up to the font's count of distinct blocks.
The HUD ring cannot pass 96.

## Gates

- `gbi_census` CLEAN; `check_no_fast3d` PASS on the 3DS ELF; `check_hwi_sites` PASS (96/96); `check_unaligned_stores`
  PASS; `tools/test_evtq/realstep/resid/voicepack.sh` PASS (residency module untouched, so `test_resid` needs no
  new case). The 3DS release build and the TEXPOOL_STRESS build both compile.
- Host: binary byte-identical to master (`cmp`). Goldens (pinned capture.cfg) 16/16 byte-identical base vs tip.
  `dettick_ab` IDENTICAL (warps 0/2000/6000). Attract 40000 frames: all 79 `[memlvl]` liveTex values identical, and
  the last `[memw]` is identical except mallocKB (audio thread).
- CMDLIST-GATE (Mandarine, private instance, `CMDDUMP=1`, `gpuprobe 1`, `capture_frame 120`, fps/tick/realstep 0,
  audio off, base = master + 6b1c4ca capture fix, tip = branch + 6b1c4ca, the fix not on this branch): warps
  2000/6000/7999/4008/8491, mono and stereo, 10/10 command lists byte-identical, `data` IDENTICAL, captures identical.
  No-warp intro run at `capture_frame 1500`: byte-identical command list and capture, `[memw] texRet=0` at f=598 and
  f=1198. 20/20 + 7/7 launches BOOT_OK.
- Positive controls for the retire path (same harness):
  - TEXPOOL_STRESS (every evictable image retired and re-uploaded each frame): captures identical to base at
    w2000/w7999 (texRet 1400 / 4430, evicted 1421 / 4451). Command lists differ, as expected (allocation addresses).
  - Scratch "force" build (every image free goes through the retire list): captures identical at w2000/w7999 and
    over the intro run (texRet 61 at f=598, 129 at f=1198, across 3 and 5 level boundaries). linFreeKB at the memw
    samples equals base (51073 / 51057).

## Appliance (coordinator)

1. 15-30 min intro -> attract soak, `debug 1`: `texRet` must stay 0 on every `[memw]` line. A nonzero value means a
   refcount imbalance; the image was deferred, not freed under the GPU. liveTex should rise and plateau at ~210-225
   (same-stage values flat after ~25 min); linFreeKB flat; no `texOOM`, `regFail`, or visual corruption (HUD text,
   world textures after level resets).
2. Optional: standing `capture_frame 600` AE 0 vs base at 2000/6000/7999. The CMDLIST is byte-identical, so no
   change is expected.

## Old 3DS appliance (coordinator, 2026-12-10)

Harness build of fix/tex-lifetime, boot -> intro -> attract, no input, 1500 s: SOAK_OK, 82 level resets,
0 stalls, `texOOM` and `regFail` 0 on every `[memw]` line, `texRet=0` on all 84 `[memw]` lines.
Trend (f, linFreeKB, liveTex): 598 26018 100 | 5398 25749 177 | 10198 25832 193 | 19798 25786 198 |
24598 25766 198 | 29398 25774 206 | 34198 25743 221 | 43798 25728 212 | 48598 25728 210 (heavy attract
levels spike to 329-400 and return). liveTex levels off at ~210 by ~25 min with linFree flat, as the
host census predicted (HUD ring 64 + glyph cache 108 plateaus).
