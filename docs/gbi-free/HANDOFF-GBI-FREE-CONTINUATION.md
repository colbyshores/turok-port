# HANDOFF — GBI-free continuation (from Kilo session ses_dc2058083ffeF0Blh0oSHciP8e)

**Status:** ACTIVE. This is the handoff spec the Kilo session was writing when it timed out
(last assistant text in `~/.local/share/kilo/kilo.db`: *"Now I have everything. Let me write
the handoff spec."*). It supersedes no finding; it indexes them.
**Source session:** Kilo `7.8.40`, agent `code`, model `minimax-m3.1-flash-nvidia` (litellm),
2026-12-03 15:15 → 2026-12-04 10:09, 850 messages / 3,522 parts, branch `remove-gbi` on
fork `origin = git@github.com:colbyshores/turok-3ds.git` (`upstream = colbyshores/turok-port`).
**Objective (owner, verbatim intent):** completely remove the GBI; matrix transformations
occur completely on the GPU / Pica200; free the game from the N64-isms so it performs better
on the **Original 3DS** and allows better models and textures.

---

## 0. One-paragraph state

Native-only is the **default** for PC + 3DS (`TUROK_GBI_DL=1` is now an explicit opt-in
reference arm). The native renderer **owns its modelview stack, lights and lookat** — it no
longer reads the interpreter's live `rsp.MP_matrix` at draw time for those — and the PICA
vertex shader already does the transform: `tgfx_draw_mesh_mvp` composes
`mvp = tf * mp` (`port/src/tgfx_c3d.c:2528 c3d_native_mvp`) and uploads it as a float
uniform (`C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, s_nat_u.mvp, mvp)`, `tgfx_c3d.c:2599`), where
the `.v.pica` shader does `dp4 mvp[i], inpos`. **What still costs CPU on O3DS is not the
MVP — it is the per-frame state-only display-list walk that feeds the native path its
per-draw `mp`:** the game still *emits* GBI, and `gfx_pc.cpp`'s walker (the "marker tee",
`G_NOOP` handler at `port/fast3d/gfx_pc.cpp:3633`, replay call at `:3827`) walks it to call
`turok_native_walk_matrix/pop` (`port/include/turok_gfx.h:389-391`) and
`tgfx_native_replay(idx, rsp.MP_matrix)` (`tgfx_common.c:1316`). Killing that walk — not
moving the MVP — is the remaining perf win, and it is also the definition of "GBI removed".

## 1. What is already landed (do not redo)

Kilo todos 0–7 are `completed` in the session DB; HEAD `7899d74` carries them:

| commit | what |
|---|---|
| `d62a7ca` | native-only default (PC+3DS); Fast3D only via `TUROK_GBI_DL=1`; P5 census tools |
| `69079f7` | per-draw GPU state oracle (field-level diff a pixel diff cannot give) |
| `1ff9d6a` | native path owns its own modelview, lights and lookat, fed by the walk |
| `b1d7575` | finding + correction of an earlier wrong finding |
| `5c26008` `b1d22ba` `7899d74` | review fixes (light-coefficient cache invalidation; dead per-draw light publication removed) |

Verified at that HEAD (session report, 2026-12-04 08:40): pixel A/B **16/16 PASS**;
per-draw oracle **PASS on every aligned draw (45,107)**; clean 3DS native build passes
`tools/check_no_fast3d.sh`; native-only capture matches golden.

Dead end already proven — **do not retry a build-time/call-site mirror:** `gSPMatrix` is a
MOVEWORD carrying the matrix *address*; the bytes are read by the RSP at walk time, and the
matrix ops live in **nested** display lists pulled in by
`CGeometry__DrawSection` via `gSPDisplayList((*ppDLP)++, RSP_ADDRESS((BYTE*)pbDispList + 8))`.
A mirror at the emit site reads stale/not-yet-built matrices. Any replacement must capture
state at the same moment the walk does, or stop emitting the DL altogether (§3).

## 2. The remaining work (Kilo todos 8–12, still `pending`)

| # | todo (verbatim) | finish line |
|---|---|---|
| 8 | Publish fog/combiner/depth/aspect state natively (needs the walk's own constants) | **DONE 2026-12-04 — SUPERSEDED T6/T7 2026-12-06**: the walk-copy publish layer was removed by the explicit-draw-state migration (`exp/native-drawstate` ca3b6bc/b75fe01). Every staged draw now carries its own `TGfxDrawState` (per-site derivation; frame-owned base + funnel mirrors `tgfx_drawstate_last_rendermode/geomfog/zbuf`), `turok_native_publish_state()` and the `s_nat_*` state copies are GONE, and replay applies `rd->st_*` from the record. The walk *functions* that survive (`walk_render_mode`/`walk_geometry_mode`/matrix/lights/lookat) are funnels for the mirrors and the transform path, not state records |
| 9 | Move the state-only display-list walker into the port | **DONE (by elimination)** — the census reached 0 and `turokGfxRun` replays the staged stream (`tgfx_native_replay_all`); the walker is never called with a game DL in native builds |
| 10 | Unlink Fast3D entirely from native PC/3DS builds | **DONE PC** (`68111fc`): DL=0 PC link has 0 `gfx_sp_*`/`gfx_run_dl` symbols, `tgfx_frame.c` owns the frame lifecycle. **3DS:** rasteriser unlinked (`check_no_fast3d` PASS); `gfx_pc` remains as C3D frame/backend glue only, walker uncalled |
| 11 | Replace remaining libultra `os*/gu*` shims with PC/3DS native seams | **DONE** (`60347e2`): the 5 gu units live in `port/src/gu/` and both builds compile them from there; `os*` were already `port/src/os_shim.c` |
| 12 | Delete or isolate N64-only source/SDK paths (`lib/ultralib`, `u64inc`) | **ISOLATED**: native builds compile zero libultra `.c`; the trees remain as headers (Mtx/gbi type surface) and for DL=1/N64 reference builds. Full header deletion would require rewriting every game include — out of scope of the perf objective |

### The finish-line metric (already in tree)

```bash
bash tools/gbi_census.sh 0        # native build: MUST reach "0 file(s), 0 command(s)"
bash tools/gbi_census.sh 0 --verbose
bash tools/check_no_fast3d.sh build_3ds_native/turok.elf
bash tools/golden_capture.sh --out /tmp/x   # captures; diff vs docs/gbi-free/golden/
```

Measured 2026-12-04 at HEAD `7899d74`: **242 GBI commands still emitted at
`TUROK_GBI_DL=0`, across 12 game TUs** — `geometry 80, tengine 55, onscrn 17, scene 30,
dlists 34 (all static), romstruc 10, map 4, camera 4, pause 3, fx 2, particle 2, mantis 1`.
That count, driven to zero file-by-file, is the P5 delete's finish line
(`tools/gbi_census.sh` header; vault pattern: a file is done when its flag-OFF
preprocessed count is ZERO).

## 3. The architecture that finishes it — native ordered command stream

The insight the Kilo session looped on, stated once, cleanly: **the game's build phase IS
the ordered command stream.** Today each draw does build → emit Gfx → walk Gfx → stage
native draw → replay with live `mp`. The finish is build → stage native draw directly:

1. At each site that today emits `gSPMatrix/gSPPopMatrix/gDP*` state or a `G_NOOP` marker,
   call the port seam instead, in the same order: `turok_native_walk_matrix(flags, m)`,
   `turok_native_walk_pop()`, and `tgfx_native_stage*()` with the material computed from
   the same decision tree `CGeometry__DrawSection/SetCombineMode/SetRenderMode` already use.
   The staged record already carries everything by value (`tgfx_common.c` staging list);
   `tgfx_native_replay` then needs no interpreter matrix — `mp` comes from the native
   modelview stack top at stage time.
2. Do it **one TU at a time in census order** (geometry → tengine → scene → romstruc →
   onscrn → the rest), keeping the `TUROK_GBI_DL=1` reference arm compiling at every step.
   A TU is done when its census count at `=0` is 0 *and* the oracle + golden A/B still pass.
3. When the last TU is clean, the walker has no input: delete the tee (todo 9/10 become a
   deletion, not a move), then the libultra shims and SDK paths (todos 11/12).

GPU-side, nothing about the transform changes: vertices stay in the native
`TGfxVtxN64` layout, `mp` (modelview) × projection is composed once per draw into the
`mvp` uniform, and the Pica200 vertex shader transforms every vertex. That is what frees
O3DS CPU for better models/textures: per-vertex CPU transform and the DL walk both go to
zero; remaining CPU is game sim + draw submission. Fog/combiner/depth/aspect (todo 8) are
the last interpreter-published state and must be published natively *before* the walk is
deleted, or the native path loses its constants with the walker.

## 4. Rules of use

- PC is the correctness oracle; O3DS hardware (netload harness) is the perf judge.
  Emulator is not a hardware oracle (finding `3ds5c`).
- Adversarial review, when wanted: `litellm/deepseek-v4.1-flash` in an **advisory** role
  only — never drafter, never source of truth; flag → verify against KB/code first.
  Drafting model in the source session was `litellm/minimax-m3.1-flash-nvidia`.
- Design rationale lives in the vault (`10-projects/turok/findings/`; index in `docs/gbi-free/FINDINGS_INDEX.md`) (cited by code comments);
  the migration process docs (playbook, ledger, reviews) were retired with it.
- Update this file in the same turn as any todo 8–12 state change.

## 5. Exact continuation point

**All Kilo todos 0–12 are now closed** (commits `a21e709` todo 8, `0ea59d6`/`307b229`/
`b413829`/`f67aa7e`/`c495e39`/`aadd59b` census 242→28, `cf9ed85` census CLEAN + replay-all,
`68111fc` PC unlink, `60347e2` gu seam). Follow-up items 1–4 (owner-directed 2026-12-04):

1. **3DS runtime proof (emulator leg): DONE.** Mandarine: native build `BOOT_OK`;
   DL=1-vs-native A/B `AB_OK` at mae 6.97 (the standing 3DS-6 residual, unchanged).
   Post-unlink and post-deletion captures are byte-identical (md5 `969c4b67`).
   **Hardware (H-class) leg: NOT done** — no device route exists on this machine
   (no 3dslink target configured); O3DS PROF likewise needs the device. Human-in-loop.
2. **fx residual: FIXED** (`c71807c`). Root cause: replay published light coefficients
   from the final modelview stack; per-object (glare) lights now snapshot at stage
   time. fxglare 3.548→0.320, fx6000 5.863→0.422, w6000 0.919→0.353 mae. Title keeps
   a small top-band residual (mae 1.444).
3. **3DS unlink: DONE** (`63cccb5`). `gfx_pc`/`gfx_cc` link only ever for the (now
   deleted) reference arm; `g_turok_proj_is_2d` is fed by the native walk.
4. **Reference arm retired: DONE** (`e5eb05f`). `gfx_pc.cpp` + `gfx_cc.cpp` deleted;
   port builds pin `TUROK_GBI_DL=0`; committed goldens (map refreshed from the
   reference binary — the old golden was stale) are the parity oracle. Verified
   post-deletion on PC (15 scenes in envelope) + Mandarine + `check_no_fast3d`.

Open, human-in-loop: O3DS device run + PROF (the perf payoff measurement), then
spending the freed CPU on model/texture budgets (item 5) and (decided: retired) the Phase 5b bake
flash-size question.

