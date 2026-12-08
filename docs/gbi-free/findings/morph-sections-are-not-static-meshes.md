---
title: "Morph nodes (nParts >= 3) are not static meshes — the S1 VBO is stale AND built from a different part"
type: finding
status: active
created: 2026-11-29
updated: 2026-12-05
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, s1, s2, morph, portal]
---

# Morph nodes (nParts >= 3) are not static meshes — the S1 VBO is stale AND built from a different part

## Finding
`CGeometry__Decompress` builds a `TGfxMesh` per section once, at cart-load time
(`src/PR/tengine/geometry.c:2113-2124`). For a **morph node** that VBO can never be correct,
for two independent reasons:

1. **The vertices mutate in place, every frame.** `CGeometry__Morph`
   (`src/PR/tengine/geometry.c:2220`) blends this node's *frame* parts (indices `2 .. nParts-1`)
   into the **destination** part (`isParts[even_odd]`) and writes the result straight over that
   part's `Vtx` array (`pDestVert->n.ob[]` / `pDestVert->n.n[]`, ~`:2331-2348`).
2. **Which part is drawn alternates.** The callers submit the *destination* part index, not a
   fixed one — `CGameSimpleInstance__Draw` does
   `CGeometry__MorphInc(&pThis->m_Geometry, 0, ...); CGeometry__DrawPart(..., even_odd, ...)`
   (`src/PR/tengine/romstruc.c:1746-1749`), and the animated path uses
   `CGeometry__Morph(..., pThis->m_cFrame)` (`:1743`). So the drawn section is one of parts 0/1
   while the mesh that was built at decompress time belongs to whatever part index the build loop
   saw — a *different* section of the same node.

Both callers are `AI_IsWarp` / `AI_IsMorph` objects: warp portals and morphing props. So on the
native path a portal would render frozen geometry — and, worse, geometry that is not the part
being morphed.

`nParts >= 3` is the structural marker for "this node can morph": it is exactly the guard
`CGeometry__Morph` itself applies (`geometry.c:2268`).

## Evidence
- `src/PR/tengine/geometry.c:2220-2360` — `CGeometry__Morph`: `nParts >= 3` gate, frame parts
  `(((int)Frame) % (nParts - 2)) + 2`, in-place `Vtx` blend into `isDestPart`.
- `src/PR/tengine/romstruc.c:1743,1746-1749` — the two morph callers, then `CGeometry__DrawPart`
  with the alternating `even_odd` part.
- `src/PR/tengine/romstruc.c:10042` — the portal idle morph (`PORTAL_MORPH_FRAMES`).
- The interpreter path is always correct here: the section Gfx DL is a `G_VTX` pointing at the
  live `Vtx` array, so Fast3D re-reads the morphed vertices every frame (the DL is not a snapshot).
- Census at warp 0 (`TUROK_NATIVE=s1,s2 TUROK_NATIVE_MORPHLOG=1`, new counter): **32+ sections**
  (`[native] morph sections kept on the GBI path: 32`, printed every 32) belong to morph nodes and
  are now excluded from the native mesh build.
- A/B (`tools/golden_ab.sh --mask s1,s2 --only w0,w6000`, EGL 640x480, frame 120) is
  **parity-neutral**: w0 `mae 4.46 / max_delta 87 / diff_pct 84.59`, w6000 `mae 3.65 / 143 /
  67.07` — identical to the pre-change baseline. These two scenes simply have no morph geometry on
  screen, so the gate is inert for them (it is a correctness fix, not a parity win). A capture with
  a warp portal in frame is the missing verification.

## Applies to
- **S1/S2** (mesh build + capability decision) of this port and of any GBI-removal port that
  bakes a mesh from a load-time snapshot.
- The general rule is PD's: **the native-vs-GBI decision belongs at the emit site, by capability**
  (`../perfect_dark/docs/gbi_removal/44_kill_the_gbi_log.md` §43.26) — a section the native path
  cannot represent faithfully must keep its `gSPDisplayList`, not be drawn natively and hoped for.
  This is the same shape as PD's `pdgfxMeshUpdateColors/UV` dynamic-update problem, one level
  coarser: PD keeps the mesh and re-uploads the changed attribute.

## Implications
- **Sentinel for "can this section be a static mesh?"** — anything reachable by an in-place vertex
  rewrite must be excluded or made dynamic. In Turok the only in-place `Vtx` writer is
  `CGeometry__Morph`. The test is "is this section a `CGeometry__Morph` destination?" — **not**
  `nParts >= 3` alone, which also selects switchable-model parts (see Resolution); if another writer
  appears, extend the test rather than the comment.
- `tgfx_mesh_update_verts()` is now implemented (see Resolution): `CGeometry__Morph` re-uploads the
  destination section's live Vtx array and refreshes its object-space AABB. This replaces both the
  permanent GBI fallback and the earlier "skip every `nParts >= 3` node" over-correction.
- Related: `TGfxMesh` content-hash dedup means a stale mesh could also be *shared* with a
  correctly-built section; multi-part sections are therefore salted per section (see Resolution).

## Resolution (iter 35)

**The earlier fix was over-broad.** `nParts >= 3` is not only CGeometry__Morph's gate — it is also how
`AI_OBJECT_CHARACTER_HUMAN1` ("only human with switchable models") and the player select a PART
through `CGameObjectInstance__GetModelIndex`, and every such part is a complete static model. The
old "do not build a mesh for `nParts >= 3`" rule therefore left switchable-model limbs/hands and the
water mesh unmapped. The port never emits the section's Gfx DL in the `PLATFORM_PORT` build (it is
not merely gated by `TUROK_GBI_DL=0`), so there was no fallback and they drew nothing.

The fix:
- Build a native mesh for **every** part (`CGeometry__Decompress`), salting the dedup hash per
  section so a morph destination cannot alias a frame-source part's mesh.
- `CGeometry__Morph` calls `tgfx_mesh_update_verts()` on the destination section's mesh after each
  in-place blend. GL (`tgfx_gl.c`) does a `glBufferSubData`; C3D (`tgfx_c3d.c`) memcpy's into the
  retained linearAlloc vertex copy that the draw expands per vertex (the BufInfo is build-once and
  is not today's draw source; a revived BufInfo path would need `GSPGPU_FlushDataCache`). Both
  refresh the object-space AABB used by the near-clipper.

Evidence (EGL 640x480, `TUROK_GBI_DL=0`, A/B lever `TUROK_NATIVE_MORPHFIX=0` = old skip):
- `TUROK_NATIVE_MULTIPARTLOG=1` at warp 0: fix-off builds **0** multi-part sections / **0** morph
  updates; fix-on builds **34** sections and performs live morph updates every frame (mesh 194,
  36 verts).
- The scenes used for the earlier census (w0, w6000 frame 120) are pixel-identical between arms —
  their multi-part geometry is off-screen at spawn, exactly as this finding predicted.
- A warp×yaw sweep found the geometry on screen at warp 3000 / yaw 1.571: fix-on adds a 66-pixel
  thin object that fix-off omits, and changes **nothing** in every other sampled cell (no
  regression). Full-frame validation of a large portal is still limited by the fixed headless camera.

**Open before hw-soak:** building every part turns each `nParts >= 3` section into a retained C3D
`linearAlloc` mesh (~188 morph sections plus humanoid switchable parts). Measure the linear heap with
the `[tgfx3ds] seam live … total=KB` instrument before a hardware run; the build still compiles, but
the device budget is unmeasured. Full visual confirmation of the humanoid/hand/large-portal cases is
still blocked by the fixed headless camera.

Both changed TUs compile for PC (`tools/build_port.sh`) and 3DS (`make -f Makefile.3ds`); the C3D
vertex update has not been exercised on hardware.
