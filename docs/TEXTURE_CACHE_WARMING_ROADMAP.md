# Roadmap: texture cache + warming, HD-pack readiness (native renderer)

Branch: `feat/texture-cache-warming` (off `master` 9729115). This spec is the
handoff document for the texture-residency series. Work proceeds one tested
milestone per commit; every milestone lists its own appliance test so a
successor can pick up at any boundary. Later series (MDK-style lighting /
shadow / reflection flags, streaming) are out of scope here except where the
identity model must not block them.

## 0. Problem statement (measured, not assumed)

The GBI build does not exhibit first-use texture hitches on a New 3DS; the
native Citro3D build does (first sight of a new surface/enemy effect stalls
while the texture is decoded and uploaded mid-frame). Level loads already
stream the cart blocks; what is missing is **GPU residency**: decoded/uploaded
textures are tied to the lifetime of the cart-cache block that produced them,
so a block eviction deletes the GPU image and the next use pays
decode+tile+`C3D_TexInit` again inside gameplay.

## 1. Current architecture (verified in-tree, 2026-12)

* Identity decode ring: `src/PR/tengine/textload.c`
  `turokNativeDecodeTexture()` decodes a `(texture set, bitmap, palette)`
  triple to RGBA8. Decoded bytes are cached in a 256-entry identity ring
  (`TUROK_TXIDC_N`, `TurokTxidcEntry{set,bmp,pal,w,h,fmt,rgba,hash}`), keyed
  by the texture-set ROM pointer + bitmap/palette indices. A ring hit still
  calls `tgfx_tex_create()` (GPU upload) every time the GPU object is gone.
  Counters: `s_txidc_hit/miss`, `s_texCalls`, periodic `[txidc]` boot.log
  line on 3DS.
* Backend registry: `port/src/tgfx_c3d.c` `tgfx_tex_create()` dedups by
  decoded-content FNV hash (`tgfx_tex_lookup`), refcounts, uploads via
  `c3d_tex_upload()` (POT padding, optional mip chain `nativemip`), deletes
  with `C3D_TexDelete` at refcount zero. Textures live in the linear heap
  (FCRAM) — the budget that matters on Old 3DS.
* Ownership: `port/src/tgfx_common.c` PD-rev4 ledger. Decode is wrapped in
  `tgfx_owner_begin(pThis->m_pceTextureSet)` / `tgfx_owner_end()` in
  `CTextureLoader__LoadTexture()`, so a GPU texture is released (deferred to
  end-of-frame via `tgfx_owner_flush`) when its cart-cache entry is evicted.
  This is correct for correctness (no stale handles — see the
  `tgfx_tex_alive()` guard in `LoadTexture`) but is exactly the eviction
  that reintroduces first-use cost. `tgfx_owner_adopt_as(owner, kind, handle)`
  already allows a second, independent owner — the pin mechanism below needs
  no new ledger machinery.
* Texture sets are global: `CART_ROOT_isTextureSets` (cartdir.h). Each set =
  one `CROMTextureFormat` (format + `m_WidthShift/m_HeightShift`, both sets
  share dims across bitmaps) + indexed bitmaps + indexed palettes
  (`CART_TEXTURESET_format/isBitmaps/isPalettes`). The theoretical warm
  population of a set is `nBitmaps × max(1,nPalettes)`.
* Call sites that resolve set indices:
  - geometry sections: `CGameSection` (`romstruc.c:5136` takes
    `m_nTextureSet` → `ConstructFromAddressSize`), requested lazily by
    `CGeometry__DrawSection` via `CTextureLoader__RequestTextureSet`
    (geometry.c:1215-1221), then one bitmap/palette chosen by animation
    frame (`nBitmap = frame % nBitmaps`, palette likewise).
  - graphic objects: same loader path through
    `CGameObjectInstance__Draw` (romstruc.c:5108ff).
  - particles: `CParticle__...` `ConstructFromIndex` (particle.c:1554) from
    the effect's `m_nTextureSet`; draw requests the set (particle.c:2658)
    and always uses palette 0 (particle.c:2755).
  - sky: per-level `CART_LEVEL_isSkyTextureSet`, loader constructed in
    `CScene__LevelIndexReceived` (scene.c:1205), requested at draw
    (scene.c:3973), decoded at scene.c:4006.
* Level load flow (async cart-cache callback chain):
  `CScene__Construct(warp)` → cartridge index → warp points (sets
  `m_nLevel`) → objects/texture-sets/levels headers+indices
  (`TextureSetsIndexReceived` scene.c:1063 — **all-set census point**) →
  `RequestLevel` → level index → collision + level info
  (`LevelInfoReceived` scene.c:1243) → grid bounds → grid sections index.
  Rendering starts when the `CScene__Draw` gate (scene.c:2661) sees all
  index entries; grid sections (and therefore their texture sets) still
  stream in lazily around the camera. There is no single "level fully
  loaded" callback; the warm boundary must be created.
* Bake (Phase 5b, already in-tree): `tools/bake_3ds.py` + `tgfx_bake_*`
  (`bake_textures`, `bake_swz` cfg) keyed by an **input-identity** FNV
  (`turokNativeTexKey`: format word + raw bitmap bytes + palette bytes).
  This is the pack-ready identity: a replacement texture is found by the
  vanilla input it replaces, never by pointer or index alone.

## 2. Design principles

1. Vanilla ROM is always the fallback; every layer degrades to today's
   behaviour on a miss (matches MDK's HD-toggle compatibility rule).
2. Identity is content, not address: input-identity FNV for pack lookup,
   decoded-content hash for GPU dedup, `(set ROM addr, bitmap, palette)`
   for the decode ring. Cart-cache relocation must never invalidate a key.
3. Warming moves cost to load; pinning prevents re-paying it. Do warming
   only against a measured byte budget (§4) — never warm blind.
4. No per-level/per-scene tuning tables in code. Budgets and the enable
   flag are `turok.cfg` knobs; defaults must be safe on Old 3DS.
5. Every milestone is independently revertible and ships with its profile
   data in the commit message.

## 3. Milestones

### M0 — census (instrumentation only, no behaviour change)
At `CScene__TextureSetsIndexReceived`, walk the already-resident texture
sets index and log per-warp-level totals available later from a runtime
capture: number of sets; per-set `nBitmaps/nPalettes`; **not** decoded
sizes (sets are not resident yet). Runtime side: extend the `[txidc]`
line with GPU-residency counters from `tgfx_resource_stats()` plus a new
`tgfx_tex_bytes_live()` (sum of POT-padded RGBA8 (+mip chain when
`nativemip 1`) over `s_textures`) so load-time log lines can price the
live set in FCRAM bytes. Acceptance: PC build clean; appliance cycle at
warp 0 shows census lines; frame timings unchanged within noise.

### M1 — pin (level-lifetime residency)  ← first implementation milestone
`texwarm 1` (cfg, default 0 until appliance-proven, then reconsider):
after each native decode in `CTextureLoader__LoadTexture`, additionally
adopt the published handle under a static warm token
(`tgfx_owner_adopt_as`). Release the token in `CScene__Destruct` and at
the top of `CScene__RequestLevel` (level change), logging
`[texwarm] pin released; live tex=<n> bytes=<b>` when `debug 1`.
Effect: cart-block eviction no longer deletes GPU textures mid-level;
first-use cost is paid once per level per texture. Risk: linear-heap
growth = whole level's working set (bounded by M0 census/M2 budget).
Acceptance: appliance A/B warp 0 + warp 2000, 90 s cycles, `texwarm 0`
vs `1`: `[txidc]` misses and repeated-create count must not recur for
already-seen textures under `1`; no `C3D_TexInit FAILED` lines; present
p50 not worse; golden PC capture unchanged (pin is lifetime-only).

### M2 — load-time warm (as implemented; enumeration source revised)
Warm boundary: the first `CScene__Draw` frames after the scene's index
gate opens, stepped one set per frame by `CScene__WarmStep` (so a set
whose cart block is still streaming in retries next frame instead of
blocking the load). Enumeration walks the **global texture-sets index**
(`CScene::m_pceTextureSetsIndex`), not a level-filtered subset: a
level-used filter would need a geometry-block parse (grid section →
static instance → object → `CGameSection.m_nTextureSet`) that no
existing code performs, and building it was judged higher-risk than the
budget cap that makes global enumeration safe. The pass therefore
decodes+creates every `(bitmap, palette)` of each set in index order
under the warm token and **stops at the FCRAM budget**
(`texwarm_budget_kb`, default 8192, metered by `tgfx_tex_bytes_live()`:
POT-padded RGBA8 + mip chain). Sets past the budget are left to M1's
first-use pin. Counted in `[texcensus]` (global set count at header
receipt) and a closing `[texwarm] warm pass done/budget stop` line with
live GPU bytes. A level-used enumeration remains future work (M2b) if
the budget stop is observed to starve in-level sets.
Acceptance: appliance warp 0/2000 `[texwarm]` lines show the pass
completing or budget-stopping with live bytes at/under budget; zero
`C3D_TexInit FAILED`; `[txidc]` misses concentrated in the warm window
rather than spread through gameplay; no present regression once warm.

**Measured outcome (2026-12, appliance, 90 s cycles, judged by log
body):** census = 1033 sets globally. At warp 0 the pass budget-stops
at set 366 with 8,400,896 live bytes (at the 8192 KB cap, overshoot =
one texture past the pre-create check), front-loading 1523 decodes
that then stay flat — safe, zero TexInit failures. BUT at warp 2000
the warm arm is *worse* than baseline (misses 2003 and still rising vs
33; presents ~133–150 ms vs ~67 ms): global index order spends the
budget and the opening seconds on sets this level never uses, and the
pass is still walking when gameplay starts. Conclusion: the budget
mechanism and census do their job, and global warm is **not** a
benefit at the default budget — `texwarm` stays default-off, and
M2b (level-used enumeration via a geometry-block parse) is REQUIRED
before any warm-by-default discussion. The two ~3 s watchdog stall
flags per warm run also say the per-frame step must be time-boxed,
not one whole set, when M2b lands.

### M2b — level-used warm (DONE; measured verdict: no gameplay benefit)
Commits `ec2f9ff`, `3760ad3`, `25d20a4`, `26560a7`, `17ebc9d`, `3118def`
on this branch; each message carries its own data. In order:

* **Pin fix (`ec2f9ff`).** M1's pin recorded the reference without
  counting it, so cart eviction still freed "pinned" images and the level
  release decremented reused slots. `tgfx_tex_retain_as` + ownertest
  clause 4 (FAIL before, PASS after).
* **Model first (`3760ad3`).** `tools/texwarm_census.py` walks level →
  instances → objects → sections → `m_nTextureSet` offline. It covers
  every texture a 3000-frame patrol decodes except the held weapon
  (loaded by type) and particles (runtime-spawned, 10 MB globally).
  Level populations are 8–12.6 MB, above the default budget, so order
  matters. Footprint-distance order covered 90% of a patrol's in-level
  textures in ~1.1 MB; index order needed 3.3–4.7 MB.
* **Two costs any large warm pays (`25d20a4`, `26560a7`).** The registry
  lookup was a linear scan on every texture switch (~8,500 slot
  visits/frame in traversal with a warm), so it now uses an O(1) hash
  index. Pinned textures that overflowed the 256-entry ring re-decoded on
  first use (`res=134`), so an identity → resident index now answers
  before the ring.
* **The warm (`17ebc9d`).** `src/PR/tengine/texwarm.c` walks the level
  from the in-RAM cart (private RNC, never the cart cache), orders by
  footprint distance from the player, and warms one texture per sub-step
  inside a `texwarm_step_us` box (default 3000). `tools/texwarm_gate.sh`
  gates the C order against the Python model: 8/8 levels, identical
  digests, also on hardware.
* **Old 3DS heap (`3118def`).** The main heap is 10 MB on the appliance.
  Ring stores of every warm decode, plus per-block malloc/free, grew the
  arena from 3.4 to 8.4 MB (3.85 MB fragmented), and 55 decodes failed
  (`nomem=`). Fix: no ring store under `texwarm 1` (the identity index
  supersedes it), and grow-only scratch slots. After the fix: 0 failures,
  arena 4.2 MB, warm result identical to host.

**Measured outcome (appliance, Old 3DS, fakeinput-7 patrol, 90 s, all
SOAK_OK/FRESH).**

| | warp 0 off | warp 0 on | warp 2000 off | warp 2000 on |
|---|---|---|---|---|
| present p50 / p90 / p95 (ms) | 47 / 150 / 267 | 49 / 117 / 268 | 67 / 151 / 166 | 50 / 150 / 166 |
| gameplay first-use decodes (90 s) | 27 | 0 | 6 | 0 |
| worst sampled `texd` per frame (ms) | 8–9 | 2 | 9 | 1 |

The warm itself costs ~3.4 ms per texture on an Old 3DS: about 3.6 s of
CPU over ~700 frames, plus 8.4 MB of FCRAM. First-use texture cost in
these scenes is single-digit ms against 33–300 ms frames, and present
distributions do not move beyond noise. **`texwarm` stays default-off**,
and **the 3DS slowdown is not texture-bound**: the ≥500 ms frames sit in
`upd`/`replay`, the simulation series' territory (handoff §4).

Not covered: an in-session level transition (no scripted trigger
exists), and a longer, eviction-heavy route. 90 s patrols showed few
misses in both arms. If a future scene shows texture stalls, this
machinery is ready and gated. Until then, don't extend warming (no
streaming worker).

### M3 — pack-ready lookup seam
Insert replacement lookup at exactly one point: in
`turokNativeDecodeTexture`, before the C decode, query the pack provider
by input-identity FNV (same key as `TUROK_BAKE_DUMP`). Provider order:
RomFS-baked pack (future) → SD pack dir → vanilla decode. Provider
interface is a single function returning decoded RGBA8 + dims; the bake
(`tgfx_texbake`) is the reference implementation of the file format.
No behaviour change without a pack present. Acceptance: host equality
gate `tools/bake_check.py` still 0 mismatches; a synthetic 1-texture
pack on SD overrides exactly that texture on appliance screenshot A/B.

### M4 — 512×512 replacement support
Today every consumer assumes set dims come from `CROMTextureFormat`
(assert `<= 64×64` in the non-native tail of LoadTexture; native path
uses `1<<shift`). A replacement may be larger than its vanilla source:
the pack entry carries its own dims, `tgfx_tex_create` already takes
explicit `w/h`, and UVs are normalised [0,1] texel-space in the native
material, so a 512² override needs: (a) dims threaded from provider
instead of `pFormat`, (b) POT-pad/upload already generic in
`c3d_tex_upload`, (c) mip chain decision per texture (`nativemip`),
(d) budget accounting at GPU bytes (512² RGBA8 = 1 MiB, +33% mips).
Acceptance: 512² test pack on one temple texture; appliance screenshot
shows the override at full res; heap headroom logged; vanilla boot
unaffected.

### M5 (later series, flag-gated, not this branch's commits)
MDK-style lighting/shadow/reflection model as `turok.cfg` flags with
vanilla defaults; texture streaming worker (MDK `c95310c9` analogue)
only if M2's synchronous warm measurably misses budget.

## 4. Budget model

GPU bytes per texture = `pad2(w) * pad2(h) * 4` (RGBA8), ×~1.333 when
the mip chain is built. Level budget default: refuse further warming
once live texture bytes exceed `texwarm_budget_kb` (default 8192);
log every refusal. Decode-ring bytes (`w*h*4` each, 256 ring) are heap
(main RAM), not FCRAM; the ring is not the constraint and is untouched.

## 5. Verification protocol (every milestone)

1. `make -f Makefile.port` (host) builds clean; `TUROK_NATIVE_OWNERTEST=1`
   host run prints PASS (ownership changes only).
2. Appliance: build on a scratch worktree = `hw-soak` + this branch merged
   locally (never pushed; `hw-soak` rules in AGENTS.md unchanged), then
   `tools/hw_cycle.sh --secs 90 --cycles 1` at warp 0 and warp 2000.
   Verdict must be `SOAK_OK` with a FRESH boot.log; judge `[txidc]`,
   `[texwarm]`, `C3D_TexInit FAILED`, and present-interval data, not the
   exit code alone.
3. No build is pushed to the user's console in this series.

## 6. Open questions / risks

* Which sets a level actually uses is only fully known after grid
  sections stream in; M2's static enumeration may over-warm (budget caps
  the damage) or miss late-streamed sets (M1 pin still covers them).
* Handle generations and the owner ledger's adopt-on-alloc-failure
  policy are deliberately untouched (no proven in-tree failure).
* The decode ring keys on the set **pointer**; it survives because ROM
  addresses are stable per set. A future SD pack must key on the input
  FNV, not the pointer (M3).
