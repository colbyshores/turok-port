# Item 1 EARLY SECTION REJECT — SUPERSEDED, the item was taken

> **This refutation was wrong. See `p1-hoisted-cull.md` for the implementation and its gates.**
> Two errors, both found by adversarial review: (a) the cull test does not need the decoded texture or
> the built material, so it can — and now does — run before both; (b) the probe's "not capturing" split
> tracked only the WORLD-RETAIN capture, while `turokSectNote` runs on every slow-path stage, so the
> claim "a capture reads the material back" was proven only for the retain path. What survives below is
> the attribution (the fractions are right) and the observation that the retain capture must see a real
> material — which the implementation honours. The verdict "closed, no win" does not.

Measured 2026-12-11 on `perf/p1` @ `cffba1b`, host `GFX=egl` release build
(`TUROK_OUT=/tmp/kilo/out_probe GFX=egl bash tools/build_port.sh`). No appliance was touched: every
number below is host, and the one place a device-only effect matters is called out as inferred.
Style follows the item 50 / 53 / 55 no-win docs.

Knowledge base: Obsidian MCP was used; `10-projects/turok/findings/cull-census-frustum-not-fog.md`
supplies the section-cull / cull2 history this note builds on (culled records stay capturable;
the stereo x test must run at replay). Cognee `recall` returned HTTP 409 and was not available.

## 1. The claim being tested

The spec greenlit item 1 from a device experiment (E2): **1.9–4.1 ms of culled-record
`DrawSection` cycles at drawdist 2**, with the brief "reject a culled mesh section before its
material is built, its texture decoded and its material copied", hooked at
`CGeometry__DrawSection` / `CGeometry__DrawSectionSlow`.

The claim is **true as a cost and false as a saving**. The cost is real and reproducible; almost
none of it is removable, because a culled section's material and texture are needed by the
*capture* paths, not by the draw. What is removable is one 44-byte copy per culled record, which
is below the appliance's paired-A/B noise floor.

## 2. Method, and how the instrument was validated

A probe patch (appendix A) tags every staged mesh record with the site that staged it and with
whether a WORLD-RETAIN capture is in flight (`s_ret != NULL`). The tag is set immediately before
each `tgfx_native_stage_state` call and consumed inside `turok_native_stage_impl`
(`port/src/tgfx_common.c`) **after** the cull decision, so the verdict counted is the stage-time
verdict itself, not a second test. Buckets: slow path (`CGeometry__DrawSectionSlow` body),
SECTION-FAST replay (`turokSectReplay`), WORLD-RETAIN replay (`CGeometry__RetainReplay`),
other (`turokNativeStageShadow` — the only fourth caller of `tgfx_native_stage_state` in the
tree), each split by capturing / not capturing. Direct per-site entry counters are printed
alongside.

Three independent cross-checks, all passing:

1. **Site counts equal stage counts exactly.** 4002 / fake 7 / dd1, 497 frames:
   `DrawSectionSlow` entries 4647 vs 4647 slow-path stages; `turokSectReplay` 61930 vs 61930;
   retain-replayed sections 18615 vs 18615.
2. **The probe's culled total matches an independent instrument.** `TUROK_DRAWSTATS` counts
   `kind == TGFX_STAGE_CULLED` over the record array, a different code path. Per-frame difference
   is in {−1, 0} at all four warps (totals within 0.4 %); the −1 is the frame-boundary record.
3. **The check modes do not move the mix.** With `TUROK_SECT_CHECK=2 TUROK_RETAIN_CHECK=2`
   actually in effect (proved by the `[sectfast] calls=78986 hit=72140 (staged 72140) miss=6846
   cap=6846 mismatch=0` line), the attribution is identical to the same warp/input run with them
   unset — same 88640 mesh stages, same 48686 culled, same per-bucket split, same medians. The
   replay-path dominance is **not** a check-mode artifact.

Sizes measured in the probe build: `sizeof(TGfxMaterial) = 44`, `sizeof(TGfxNativeDraw) = 312`.

Two honesty notes about the instrument. (a) An earlier revision of the probe wrote a bucket index
out of bounds and corrupted `.bss`; it produced a table claiming the slow path staged ~348 culled
sections/frame. That table was wrong and is discarded; the numbers here are from the fixed probe,
validated as above. (b) The host cannot see the 3DS-only replay-time stereo x test
(`turok_native_stereo_x_culled`, `port/src/tgfx_common.c:1877`), which flips records from DRAW to
CULLED **at replay**, after they were staged with a full material and light snapshot. On the
appliance with stereo up that is extra culled work that no stage-time reject can reach (the shear
terms are not known at stage time — see vault `cull-census-frustum-not-fog`, "must be at REPLAY").

## 3. The attribution

Culled staged mesh records per frame, mean over frames 101–600 (first 100 dropped as level-load
settle), fake input 7 unless noted. `share` is that bucket's share of all culled records.

**drawdist 1 (host default, `g_cfg_drawdist = 1.0`)**

| warp / input | slow / not capturing | slow / capturing | SECTION-FAST replay | SECTION-FAST capturing | WORLD-RETAIN replay | shadow | all culled /f | replay share |
|---|---|---|---|---|---|---|---|---|
| 4002 f7 | 7.24 (7.4 %) | 0.05 | 77.51 (79.1 %) | 0.54 | 8.42 (8.6 %) | 4.20 | 98.0 | **88.2 %** |
| 8491 f7 | 1.22 (3.2 %) | 0.03 | 27.59 (73.6 %) | 0.62 | 6.23 (16.6 %) | 1.79 | 37.5 | **90.8 %** |
| 7999 f7 | 6.74 (14.4 %) | 0.27 | 1.66 (3.6 %) | 2.25 | 35.55 (76.1 %) | 0.25 | 46.7 | **84.5 %** |
| 8491 f0 | 8.76 (8.8 %) | 0.00 | 84.37 (84.5 %) | 0.00 | 3.00 (3.0 %) | 3.73 | 99.9 | **87.5 %** |
| 4002 f0 | 3.51 (4.3 %) | 0.24 | 68.08 (83.1 %) | 0.18 | 6.54 (8.0 %) | 3.39 | 81.9 | **91.5 %** |

**drawdist 2 (`TUROK_CFG` with `drawdist 2`) — E2's condition**

| warp / input | slow / not capturing | slow / capturing | SECTION-FAST replay | SECTION-FAST capturing | WORLD-RETAIN replay | shadow | all culled /f | replay share |
|---|---|---|---|---|---|---|---|---|
| 4002 f7 | 21.28 (14.5 %) | 0.12 | 102.28 (69.6 %) | 4.71 | 12.02 (8.2 %) | 6.58 | 147.0 | **81.0 %** |
| 8491 f7 | 13.88 (11.2 %) | 0.22 | 77.95 (62.7 %) | 3.81 | 23.85 (19.2 %) | 4.68 | 124.4 | **85.0 %** |
| 8491 f0 | 2.07 (2.8 %) | 0.00 | 66.17 (88.2 %) | 0.00 | 3.00 (4.0 %) | 3.75 | 75.0 | **92.2 %** |
| 4002 f0 | 0.00 | 0.00 | 62.06 (87.3 %) | 0.00 | 6.00 (8.4 %) | 3.04 | 71.1 | **95.7 %** |

Read off these:

- **81–96 % of culled records are replay records** (SECTION-FAST or WORLD-RETAIN), at every warp
  and both drawdists. A call-site early reject at `CGeometry__DrawSectionSlow` cannot reach them:
  the replay paths hold the captured material precisely so a later frame can draw the section, and
  both paths capture (`turokRetainSect` `src/PR/tengine/geometry.c:1318`, `turokSectNote`
  `src/PR/tengine/geometry.c:1457`, both via `tgfx_native_staged_get`). A material-less culled
  record captured into either slot draws the section wrong the frame it becomes visible.
- The slow path holds **0–14.5 %** of culled records, but it is where the expensive per-section
  work lives: at dd2, **56 % of slow-path entries are culled** (4002 f7: 21.4 culled vs 16.7
  drawn of 38.1 entries/f; 8491 f7: 14.1 vs 11.6 of 25.7).
- The capturing sub-buckets are small but not zero (SECTION-FAST replay while a WORLD-RETAIN
  capture is in flight: 0–4.7 culled/f). That is culled work inside a capture, where a
  material-less record is exactly what must not be stored.

## 4. Reconciling with E2's 1.9–4.1 ms

E2 measured cycles charged to `DrawSection` for sections that turn out culled. That number is
consistent with this tree: the audit puts `CGeometry__DrawSectionSlow` at 0.124 M Ir/frame =
7.1 % inclusive ≈ 2.7 ms modelled at 8491 / dd2 (`docs/perf/HOTPATH_AUDIT_2026-12.md` §2), and
§3 here says ~55 % of slow-path entries at dd2 are culled — ≈ 1.5 ms modelled, the same order as
E2's range. So E2 is not refuted; what is refuted is that the cycles are recoverable. They are
**capture and mirror work, not draw work**:

- The **material must be built** even for a culled section, because `turokSectNote`
  (`src/PR/tengine/geometry.c:1457`) reads it back out of the staged record to fill the
  SECTION-FAST slot, and `turokRetainSect` (`:1318`) does the same for WORLD-RETAIN and also
  tests `mat.key.flags & TGFX_MF_TEXGEN` on it. Skip the build and the slot either stores a wrong
  material (wrong pixels when the section becomes visible) or is not filled at all — and an
  uncaptured culled section re-runs the whole slow path every frame it stays off-screen, which
  costs more than the reject saves.
- The **texture must still be requested and loaded**: `mat.tex` is published by
  `CTextureLoader__LoadTexture` into `g_turok_native_tex`, and the slot stores the texture handle
  and `tgfx_tex_hash`. Deferring a first decode to the frame a section becomes visible is a hitch,
  not a saving.
- The **render-mode / geometry-mode decision tree** (the bulk of the slow body) is state mirroring:
  `current_render_mode`, `s_native_staged_rm` and the port's walks describe the stream position
  after this section, and the next section inherits them whether or not this one drew. The slot
  stores `rm = s_native_staged_rm` for exactly that reason.
- Inside staging, **cull2 (`7646f5d`) already removed the per-culled-record light snapshot**
  (~150 B) and the replay setters; `turok_native_stage_impl` takes the culled branch with
  `turok_native_fill_state` + `turok_native_publish_lights` and never calls
  `turok_native_capture_lights`. The record write, the MP capture (the cull test consumes it and
  the last record of a batch applies its state), `fill_state` (the HUD aspect and the 3DS
  letterbox bands read the state left by the last record of a batch) and `publish_lights` (the
  coefficient-cache timing) are all load-bearing.

**Residual avoidable work: the 44-byte `d->mat = *mat` copy per culled record.** At the measured
71–147 culled records/frame (dd2) that is 3.1–6.5 KB of copies per frame, ≈ 11 word copies per
record: ≈ 0.012–0.024 ms/frame at 2–4 cycles/word with L1 hits, ≈ 0.06 ms at a pessimistic
10 cycles/word. That is below the Old 3DS paired-A/B noise floor of 0.12–0.14 ms, so it is not
device-measurable, and reaching it requires either a "caller already tested" staging entry that
bypasses the stage-time backstop or moving both capture sites off `tgfx_native_staged_get` — risk
bought for nothing. Not built.

## 5. The E2 outlier (744 culled sections/frame = 32.3 ms at 8491 / fake 0)

**Not reproduced on host, at the exact condition.** 8491 / fake 0 / dd2 is the flattest run in the
matrix: median 195 culled/frame, p95 222, **max 238**, and **zero** frames above 2× the median.
At dd1 the same warp/input gives median 121, max 186, again zero burst frames. Nothing host-side
comes near 744 culled records in one frame.

Where the host does produce large culled frames, they are mixed-origin and partly capture work,
not a non-capturing burst:

| run | median culled/f | max culled/f | frames > 2× median | worst-frame mix (culled/drawn) |
|---|---|---|---|---|
| 4002 f7 dd1 | 137 | 371 | 17 (3.4 %) | slow 153/0, sectfast 41/29, retain 2/13, shadow 7/0 |
| 4002 f0 dd1 | 92 | 697 | 22 (4.4 %) | slow 83/56, **slow-capturing 110/12**, sectfast 156/38, **sectfast-capturing 76/16**, shadow 11/1 |
| 7999 f7 dd1 | 139 | 584 | 5 (1.0 %) | slow 106/6, slow-cap 6/0, sectfast 67/49, sectfast-cap 12/0, **retain 145/64** |
| 4002 f7 dd2 | 240 | 505 | 7 (1.4 %) | slow 72/5, sectfast 164/176, sectfast-cap 5/8, retain 32/102, shadow 21/17 |
| 8491 f7 dd2 | 232 | 523 | 3 (0.6 %) | slow 1/0, sectfast 166/20, sectfast-cap 10/4, retain 109/114, shadow 13/3 |
| 8491 f0 dd2 | 195 | 238 | 0 | flat |
| 4002 f0 dd2 | 87 | 112 | 0 | flat |

So the burst shape the host can produce is (i) a SECTION-FAST miss storm (a new region's sections
re-captured at once — the slow path then shows tens of culled and a comparable number of drawn,
e.g. 38/38 frames at 4002), or (ii) an off-screen instance being captured (the capturing buckets,
up to 110 culled in one frame). Both are capture work by construction.

**Open thread, not closed here.** The E2 burst is device-only or E2-harness-only, and two
device-side mechanisms could produce a culled burst that this host probe cannot see: the
replay-time stereo x test (host-invisible, §2b) and whatever the death/respawn camera window the
spec hypothesises does on the appliance. Closing it needs either the E2 harness's own per-frame
culled log or the same origin census on a harness build (`HWI_COUNT` carries it; the probe's
logic is portable). Until then this is the one item in the refutation that is asserted by absence
of host evidence rather than by device evidence.

## 6. Verdict

**Item 1 EARLY SECTION REJECT: closed, no win, on current master** (post section-cull `78145f5`,
cull2 `a7e4710`/`7646f5d`, SECTION-FAST item 41, WORLD-RETAIN item 38). Measured basis: 81–96 % of
culled records are replay records whose material is required by the capture; the slow path's
culled share is capture + mirror work; the only removable per-culled-record work is a 44-byte copy
worth ≈ 0.01–0.06 ms modelled, under the 0.12–0.14 ms appliance noise floor. No code change is
submitted.

Would reopen it:

1. A slot state that lets a culled section be **non-capturing** — a "culled, no material" marker
   that re-materialises only when the section becomes visible. That is the only design that makes
   the slow path's culled cost (≈ 55 % of `DrawSectionSlow` at dd2, ≈ 1.5 ms modelled at 8491)
   addressable, and it has to be argued against the SECTION-FAST hit rate (91.3 % at 4002 / dd1)
   and against visibility flicker, which would re-enter the slow path per frame.
2. Moving `turokRetainSect` / `turokSectNote` off `tgfx_native_staged_get` (they have the material
   in scope at both call sites). That removes the capture constraint on the record's material and
   is the precondition for any further culled-record slimming — worth doing only as part of (1).
3. A device measurement that attributes the E2 outlier (§5). If that burst is real and is
   non-capturing slow-path work, it is a different and larger item than item 1.

## Appendix A — the probe

Apply on `cffba1b`, build, and run with `TUROK_P1PROBE=1`. One `[p1f]` line per frame
(`culled/drawn` per bucket, in the order slow, slow-capturing, SECTION-FAST, SECTION-FAST-capturing,
WORLD-RETAIN, other) and one `[p1c]` line per frame with the direct site entry counts.

```diff
diff --git a/port/src/tgfx_common.c b/port/src/tgfx_common.c
index b0f9f2c..41c6977 100644
--- a/port/src/tgfx_common.c
+++ b/port/src/tgfx_common.c
@@ -1483,6 +1483,16 @@ int tgfx_native_staged_get(uint32_t idx1, TGfxMesh *m, TGfxMaterial *mat)
     return 1;
 }
 
+/* TEMP P1 PROBE (docs/merge-evidence/p1-early-reject.md): attribute every staged mesh record to the
+ * site that staged it and to whether a capture is reading records back. Buckets:
+ * 0 slow path, not capturing | 1 slow path, capturing | 2 SECTION-FAST replay, not capturing
+ * 4 WORLD-RETAIN replay, capturing (never happens) | 6/7 anything else that stages a mesh. */
+int g_p1_origin = 3;
+int g_p1_cap;
+unsigned long g_p1_calls[8];         /* TEMP: direct per-site call count (validates the buckets) */
+unsigned long g_p1_frame[8][2];      /* this frame: [bucket][culled] */
+unsigned long g_p1_total[8][2];      /* since start: [bucket][culled] */
+
 void tgfx_native_end_frame(void)
 {
     s_nat_pub_valid = 0;   /* the replay overwrote the backend's published lights */
@@ -1508,6 +1518,30 @@ void tgfx_native_end_frame(void)
                     s_frame_no, s_native_count - nculled, ndyn, s_dynn, nculled);
         }
     }
+    {   /* TEMP P1 PROBE: one line per frame, then the per-frame counters rewind. */
+        extern char *getenv(const char *);
+        static int s_p1 = -1;
+        if (s_p1 < 0) s_p1 = getenv("TUROK_P1PROBE") ? 1 : 0;
+        if (s_p1) {
+            static int s_sz = 0;
+            if (!s_sz) { s_sz = 1;
+                fprintf(stderr, "[p1probe] sizeof TGfxMaterial=%zu TGfxNativeDraw=%zu\n",
+                        sizeof(TGfxMaterial), sizeof(TGfxNativeDraw));
+            }
+            fprintf(stderr, "[p1f] f=%u %lu/%lu %lu/%lu %lu/%lu %lu/%lu %lu/%lu %lu/%lu\n",
+                    s_frame_no,
+                    g_p1_frame[0][1], g_p1_frame[0][0], g_p1_frame[1][1], g_p1_frame[1][0],
+                    g_p1_frame[2][1], g_p1_frame[2][0], g_p1_frame[3][1], g_p1_frame[3][0],
+                    g_p1_frame[4][1], g_p1_frame[4][0], g_p1_frame[6][1], g_p1_frame[6][0]);
+            fprintf(stderr, "[p1c] f=%u slow=%lu sectfast=%lu retain=%lu\n", s_frame_no,
+                    g_p1_calls[0], g_p1_calls[1], g_p1_calls[2]);
+            g_p1_calls[0] = g_p1_calls[1] = g_p1_calls[2] = 0;
+            if (g_p1_frame[5][0] + g_p1_frame[5][1])
+                fprintf(stderr, "[p1f] UNEXPECTED retain-capturing %lu/%lu\n",
+                        g_p1_frame[5][1], g_p1_frame[5][0]);
+            memset(g_p1_frame, 0, sizeof g_p1_frame);
+        }
+    }
 #endif
     s_frame_no++;
     s_native_count = 0;
@@ -1723,6 +1757,12 @@ static uint32_t turok_native_stage_impl(TGfxMesh m, const TGfxMaterial *mat, con
     } else {
         turok_native_capture_state(d, st);
     }
+    {   /* TEMP P1 PROBE */
+        int b = (g_p1_origin << 1) | (g_p1_cap ? 1 : 0);
+        int c = (d->kind == TGFX_STAGE_CULLED) ? 1 : 0;
+        g_p1_frame[b][c]++; g_p1_total[b][c]++;
+        g_p1_origin = 3;
+    }
     HWI_ZONE_END(capture);
     /* ★ THE TRANSFORM AND THE LIGHT STATE ARE CAPTURED AT STAGE (DL-BUILD) TIME, NOT AT REPLAY
      * TIME: the native modelview stack's top is this draw's modelview while the draw is being
diff --git a/src/PR/tengine/geometry.c b/src/PR/tengine/geometry.c
index 845c55f..676c08d 100644
--- a/src/PR/tengine/geometry.c
+++ b/src/PR/tengine/geometry.c
@@ -1235,8 +1235,11 @@ BOOL CGeometry__RetainReplay(CGameStaticInstance *pThis, Gfx **ppDLP, CCartCache
 		const RetSect	*r = &s->sect[i];
 		TGfxDrawState	ds = *tgfx_drawstate_get_frame();
 
+		{ extern unsigned long g_p1_calls[8]; g_p1_calls[2]++; }	/* TEMP P1 PROBE: retain replay sections */
+
 		tgfx_drawstate_apply_rendermode(&ds, r->rm);
 		ds.gf = r->gf;
+		{ extern int g_p1_origin, g_p1_cap; g_p1_origin = 2; g_p1_cap = 0; }	/* TEMP P1 PROBE */
 		if (tgfx_native_stage_state(r->mesh, &r->mat, &ds))
 			turokStageTally();
 	}
@@ -1482,6 +1485,8 @@ static int turokSectReplay(CGameSection *g, SecSlot *s)
 {
 	int		idx = 0;
 
+	{ extern unsigned long g_p1_calls[8]; g_p1_calls[1]++; }	/* TEMP P1 PROBE */
+
 	if (s->textured)
 	{
 		const CCacheEntry *e = s->ce;
@@ -1514,6 +1519,7 @@ static int turokSectReplay(CGameSection *g, SecSlot *s)
 		turok_native_walk_geometry_mode(RET_GEOM_MASK, s->geom);
 		tgfx_drawstate_apply_rendermode(&ds, s->rm);
 		ds.gf = s->gf;
+		{ extern int g_p1_origin, g_p1_cap; g_p1_origin = 1; g_p1_cap = (s_ret != NULL); }	/* TEMP P1 PROBE */
 		idx = (int) tgfx_native_stage_state(s->mesh, &s->mat, &ds);
 		if (idx)
 			turokStageTally();
@@ -2156,6 +2162,7 @@ void CGeometry__DrawSection(CGeometry *pThis, Gfx **ppDLP, CIndexedSet *pisSecti
 
 			tgfx_drawstate_apply_rendermode(&ds, s_native_staged_rm);
 			ds.gf = (geomMode & G_FOG) ? 1 : 0;
+			{ extern int g_p1_origin, g_p1_cap; g_p1_origin = 0; g_p1_cap = (s_ret != NULL); }	/* TEMP P1 PROBE */
 			uint32_t	idx = tgfx_native_stage_state((TGfxMesh) pGameSect->m_tgfxMesh, &mat, &ds);
 			if (idx != 0)
 			{
@@ -2294,6 +2301,7 @@ void CGeometry__DrawSection(CGeometry *pThis, Gfx **ppDLP, CIndexedSet *pisSecti
 slow:
 #endif
 	s_sec_note.kind = 0;
+	{ extern unsigned long g_p1_calls[8]; g_p1_calls[0]++; }	/* TEMP P1 PROBE: slow-path entries */
 	CGeometry__DrawSectionSlow(pThis, ppDLP, pisSection, pCache, Inter, Better, nFrame);
 #if !defined(PLATFORM_3DS)
 	if (checking)
```

Run shape used (dd2 adds `TUROK_CFG=/tmp/kilo/dd2.cfg`, containing `drawdist 2`):

```sh
env -u DISPLAY TUROK_CARTDATA=$PWD/src/PR/cartdata.dat TUROK_ROM=$PWD/baserom.us.v12.z64 \
    TUROK_WIN_W=640 TUROK_WIN_H=480 TUROK_FPS=0 TUROK_TICK_FPS=0 \
    TUROK_P1PROBE=1 TUROK_DRAWSTATS=1 TUROK_WARP=4002 TUROK_FAKEINPUT=7 \
    TUROK_MAX_FRAMES=600 /tmp/kilo/out_probe/turok 2>run.log
```

## Appendix B — what was measured vs inferred

Measured on host: the bucket attribution and its three cross-checks; the check-mode invariance;
the SECTION-FAST hit rate (91.3 %, 0 mismatches); `sizeof(TGfxMaterial)`; the per-warp culled
medians/maxima and burst counts; that the culled branch does not call
`turok_native_capture_lights` (read at `port/src/tgfx_common.c:1719-1725`).

Inferred, not measured: that the device origin mix matches the host mix (the mix is set by the
same capture/replay code and the same hit rates, but the appliance runs stereo, which adds the
replay-time cull category); the cycle cost of the 44-byte copy on ARM11 (bounded by instruction
count, not measured); the drawdist of the audit's 8491 profile (the audit's own header states
dd2); the unavoidability of the record write / MP capture / `fill_state` / `publish_lights`, which
rests on the in-tree contracts documented at `port/src/tgfx_common.c:1573-1585` and
`tgfx_native_replay`, not on an ablation build.
