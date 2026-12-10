# Findings index

The shared Obsidian vault is the source of truth for findings. Every note below lives at
`10-projects/turok/findings/<name>.md` in the vault (`port-docs`); the vault path in each line
is the full path. Search with `tools/vault_search.sh <terms>` or the obsidian MCP.

The former in-repo copies under `docs/gbi-free/findings/` were deleted because they duplicated
the vault and drift. Five notes keep an in-repo copy only because the vault note is a condensed
stub that lacks content the repo copy carries; they are marked **(repo copy kept)** and the
directory README says when they can go. Code comments cite findings as
`findings/<name>` or `(vault: turok/findings/<name>)`; both resolve to the vault paths below.

The vault holds many more turok findings than this index (324 at time of writing). This index
lists only the notes that used to be mirrored in the repo.


## 3DS-6 device parity residual (mip, fog, shade, band investigation)

- `10-projects/turok/findings/3ds6-census-cadence-and-the-shade-lane.md`: 3DS-6 — the census never described the captured frame: two accumulation windows and a call-counter index
- `10-projects/turok/findings/3ds6-depth-remap-and-the-clip-census.md`: 3DS-6 — the native arm never got the PICA depth remap, and the census that proves the transform is now sane
- `10-projects/turok/findings/3ds6-native-world-emits-no-visible-fragments.md`: 3DS-6 — the native world arm emits no visible fragments (and it is not fog)
- `10-projects/turok/findings/3ds6-the-band-owner-const-lane-is-unused-and-the-difference-is-the-cycle-1-shade-operand.md`: 3DS-6 — the band-owner constant lane is unused and identical; the named difference is the cycle-1 SHADE operand (native PRIMARY vs reference PREV) and the cc=13 alpha PRIM vs shade
- `10-projects/turok/findings/3ds6-the-bands-owners-sample-at-most-one-texel-per-pixel.md` **(repo copy kept)**: 3DS-6 — the band's owners sample ≤1 texel per capture pixel, so no filter/mip mechanism can be operating there
- `10-projects/turok/findings/3ds6-the-behind-camera-fog-rule-is-real-and-the-band-is-not-fog.md`: 3DS-6 — the behind-camera fog rule is real, it is the wrong 1.3 %, and the bottom band is not a fog amount
- `10-projects/turok/findings/3ds6-the-covering-set-is-refuted-and-the-tex-column-was-reading-the-wrong-tile.md`: 3DS-6 — the covering-set/overdraw family is REFUTED (the residual is as strong with no second cover), the `ownmat tex=` column was reading the second tile, and the four largest residuals are exactly the four `cc=13` materials
- `10-projects/turok/findings/3ds6-the-fog-lane-populations-disagree-and-the-reference-is-the-approximating-arm.md`: 3DS-6 — the two fog-lane populations finally read side by side: they disagree on exactly the translucent cc=13 draws, and the REFERENCE is the approximating arm
- `10-projects/turok/findings/3ds6-the-frame-residual-is-a-per-material-ac-deficit-and-the-mip-lattice-does-not-own-it.md`: 3DS-6 — the frame residual is a per-material AC deficit; the mip lattice is deterministic and does not own it
- `10-projects/turok/findings/3ds6-the-half-texel-convention-is-at-its-optimum-and-a-position-shift-cannot-raise-variance.md`: 3DS-6 — the half-texel centre convention is at its optimum, and a sampling shift cannot raise variance
- `10-projects/turok/findings/3ds6-the-light-set-is-refuted-and-the-cc13-plan-is-correct.md`: 3DS-6 — the live light set is REFUTED as the residual (0 of 4 lit draws would have changed), the `cc=13` plan is correct stage-by-stage, and the lit materials now show up TWICE in the frame census with two different texture handles
- `10-projects/turok/findings/3ds6-the-mip-chain-is-not-the-bands-owner-and-the-residual-is-a-value-difference.md`: 3DS-6 — the mip chain is NOT the band's owner (one boot, 0.13 mae) and the residual is a per-pixel VALUE difference, not a displacement or a filter: two new ppm_ab.py switches
- `10-projects/turok/findings/3ds6-the-residual-is-a-coherent-lift-and-the-near-leg-is-now-consumed.md`: 3DS-6 — the residual is a coherent per-region lift (not geometry, not shift); and the C3D arm now consumes the near-plane leg it stored but never called
- `10-projects/turok/findings/3ds6-the-residual-is-a-contrast-loss-in-the-viewmodel-band.md`: 3DS-6 — the residual is a contrast loss localised to the bottom-of-screen band (the viewmodel), not a per-region photometric lift
- `10-projects/turok/findings/3ds6-the-scanline-refutes-the-displacement-and-the-error-mass-is-the-world.md`: 3DS-6 — the 1-px scanline refutes the '16 px displaced peak', and the residual is an alpha-tested-foliage band around a bit-identical interior
- `10-projects/turok/findings/3ds6-the-texedge-cutoff-is-not-the-stripe-and-its-population-is-three-draws.md` **(repo copy kept)**: 3DS-6 — the texedge alpha cutoff is now a number, and its population (3 of 32 draws, 72 px) refutes it as the stripe's residual
- `10-projects/turok/findings/3ds6-the-untouched-band-population-is-scatter-not-a-filter.md`: 3DS-6 — the band's untouched population is per-pixel SCATTER, not a filter (and the control that retires the filter reading)
- `10-projects/turok/findings/3ds6-the-uploaded-texel-bytes-and-the-pica-lane-are-identical.md`: 3DS-6 — the uploaded texel BYTES and the PICA lane are identical on both arms, so the residual is not the texture value
- `10-projects/turok/findings/3ds6-the-viewmodel-residual-is-a-mix-to-the-shade-constant.md`: 3DS-6 — the viewmodel band's residual is a MIX TO A CONSTANT whose value is the ambient shade (B = 0.23·A + 44), not a darkening, and not a displacement

## P1 to P4 parity seams (aspect, depth, fog, cull, map, alpha compare)

- `10-projects/turok/findings/p1-aspect-x-parity.md`: The interpreter's X aspect adjust is now mirrored on the native CPU projection — and it is measurably inert, so it is *not* the `map` residual
- `10-projects/turok/findings/p1-cull-back-is-published-and-never-consumed.md`: P1 `map`: the residual is the native *world* path and nothing else — and `TGFX_MF_CULL_BACK` was published by the mesh builder and consumed by no one
- `10-projects/turok/findings/p1-depth-parity-preprojection.md`: Depth parity: the native path now submits the interpreter's own clip floats (and the tie it was meant to remove is still there)
- `10-projects/turok/findings/p1-fog-term-matches-and-the-prop-parity-pixel-is-retracted.md`: `map`: the fog term is now measured on both arms and it MATCHES — which retracts the "prop parity pixel" and the fog explanation of the 15-LSB class
- `10-projects/turok/findings/p1-map-residual-is-a-depth-tie-not-a-shade-defect.md`: The `map` scene residual is a depth-tie winner flip, not a shade or material defect
- `10-projects/turok/findings/p1-map-residual-is-lit-cutout-foliage-not-an-affine-shift.md`: The `map` residual is a **mixture**, and its largest slice is the lit alpha-tested cutout class (`cc=13 rm=6`)
- `10-projects/turok/findings/p1-third-paint-binds-a-different-texture.md`: `map` residual: the third paint writes the same depth with a *different texture bound*
- `10-projects/turok/findings/p2-to-transparent-fails-on-the-alpha-compare-not-the-blend.md`: P2 — to-transparent was failing on the ALPHA COMPARE (section flag vs emitted OTHERMODE word), not on the blend or the covering triangle
- `10-projects/turok/findings/p4-the-residual-was-an-uninitialised-material-key-flags.md`: The P4 residual was an uninitialised `mat.key.flags` — iter 106 deleted the staged block's only initialiser while writing a refutation comment

## P5 GBI-free deletion (emit census, gates, acceptance)

- `10-projects/turok/findings/p5-acceptance-the-link-residue-is-12-functions-not-the-interpreter.md`: P5 acceptance: the native-only 3DS build's Fast3D residue is an exact 12-function closure (+30 KB of BSS), so the state-only walker has a nameable API
- `10-projects/turok/findings/p5-acceptance-the-walker-split-is-not-a-clean-cut-17-shared-statics.md`: P5 acceptance: the 'move the walker into its own TU' plan is a 17-object shared-state header, not a cut — measured, so the plan changes before any code moves
- `10-projects/turok/findings/p5-camera-c-frame-level-state-has-an-interpreter-side-reader.md`: P5 camera.c: a frame-level emit has a reader in the INTERPRETER's own draw path, so 'the native mirror is right beside it' is not the test
- `10-projects/turok/findings/p5-tengine-c-the-frame-clear-has-no-executor-and-three-emits-are-dead.md`: P5 tengine.c: three emits are dead by reader-enumeration, and the frame clear turns out to have no executor at all
- `10-projects/turok/findings/p5-the-bar-is-staged-and-the-gbi-2d-layer-is-complete.md`: P5: the health/boss/air bar is staged — the last 2-D GBI draw is gone, and its previous failure was a missing state half, not the fold
- `10-projects/turok/findings/p5-the-c3d-depth-reset-has-its-executor-and-the-band-clear-cannot-be-a-scissored-clear.md`: P5: the C3D half of the S4 z reset gets its executor (a one-line door into the record/replay backend), and the colour-band half is blocked by a measured fact — C3D_FrameBufClear is GX_MemoryFill and ignores the scissor
- `10-projects/turok/findings/p5-the-dead-state-words-have-two-emitter-classes.md` **(repo copy kept)**: P5: the ten dead RDP state words have TWO emitter classes — live C sites (12 left) and STATIC display-list data (not gateable by a compile-time flag)
- `10-projects/turok/findings/p5-the-gbi-delete-is-a-compile-time-gate-and-one-file-proves-the-method.md`: P5's GBI delete is a compile-time gate; one converted file (fx.c/S9) proves the deletion is pixel-neutral where the seam is visible
- `10-projects/turok/findings/pd-revision-3-native-near-clip.md`: PD-revision 3 — native near-clip: the clipper, the plane, and a measured straddle census

## Phase 5b bake (texture and mesh bake)

- `10-projects/turok/findings/phase5b-the-bake-key-cannot-be-the-content-hash-and-the-mesh-blob-bakes-runtime-light.md`: Phase 5b: the bake key cannot be the runtime content hash (it is post-decode), and the mesh blob bakes runtime light state — so the texture half ships first
- `10-projects/turok/findings/phase5b-the-levels-embed-their-own-texture-sets.md`: Phase 5b: the three 'bake misses' are LEVEL-embedded texture sets — a population the bake never walked, not a dropped block load
- `10-projects/turok/findings/phase5b-the-mesh-bake-reader-and-the-gate-that-could-not-see-a-dead-lookup.md`: Phase 5b mesh bake: the runtime reader + dump makes 'byte for byte' a comparison (504/504); the equality gate alone cannot prove the lookup is LIVE
- `10-projects/turok/findings/phase5b-the-mesh-blob-keeps-shade-at-load-time.md`: Phase 5b mesh half: bake the Vtx array UNLIT (pure function of the raw block), because the shade cannot leave the load
- `10-projects/turok/findings/phase5b-the-preswizzled-payload-costs-64-kib-and-the-16-bit-tier-halves-it.md`: Phase 5b: the pre-swizzled payload costs +64 KiB over the linear one, and the 16-bit tier halves it — the flash-size objection to shipping either bake is dead
- `10-projects/turok/findings/phase5b-the-texture-bake-matches-the-runtime-byte-for-byte-except-three-stale-decodes.md`: Phase 5b: the texture bake matches the runtime byte-for-byte on 292/295 decoded textures; the 3 residues are decodes of inputs the cartridge does not contain
- `10-projects/turok/findings/phase5b-the-texture-bake-ships-keyed-on-raw-inputs-34mb.md`: Phase 5b: the texture bake ships — key is the raw-input FNV, the population is 4745 pairs / 34.6 MiB, and the equality gate is still a named hook

## Per-seam findings S1 to S14 (sky, shadow, particles, HUD, map, clear)

- `10-projects/turok/findings/s10-glyph-residual-is-the-precombine-not-the-placement.md`: S10 — the staged-glyph residual is the precombine itself, not where the quad lands
- `10-projects/turok/findings/s10-hud-2d-seam-design.md`: S10 (HUD/2D) — the seam is a screen-space staged quad, and the 2-texture HUD combine collapses to a CPU precombine
- `10-projects/turok/findings/s10-solid-2d-fills-staged-and-the-text-parity-was-vacuous.md`: S10 — the solid 2-D fills are staged now, and that is how we found out the menu TEXT is still GBI
- `10-projects/turok/findings/s10-the-staged-glyph-is-measurably-worse-than-the-gbi-draw.md`: S10 — the staged glyph path is measurably worse than the GBI draw, so it ships opt-in
- `10-projects/turok/findings/s11-map-residual-is-missing-segments.md` **(repo copy kept)**: S11 map residual: the native arm is missing whole coloured SEGMENTS, not shading them wrong
- `10-projects/turok/findings/s14-the-front-end-never-reached-mode-title.md`: S14: the front-end never reached MODE_TITLE — a NULL-player camera guard plus a scheduler retrace the port never delivered
- `10-projects/turok/findings/s1s2-map-residual-is-the-mip-path.md`: The `map` residual was the MIP PATH — the native arm always sampled the mip chain while the reference honours a per-draw texture-LOD bit
- `10-projects/turok/findings/s2-fx-mode-prim-env-publication.md`: S2: the fx_mode prim/env colours must be captured at the EMIT sites, not re-derived from the section
- `10-projects/turok/findings/s4-frame-clear-intent.md`: S4 frame clears: record the intent at build time, execute only by the frame owner
- `10-projects/turok/findings/s6-sky-residual-is-not-fog.md`: The pitch-1.0 sky residual is NOT fog — both arms leave the sky unfogged; the fog factor ramp is a trap that matches the residual's shape exactly
- `10-projects/turok/findings/s6-sky-residual-is-the-tile-shift.md`: The pitch-1.0 sky residual was the RDP tile SHIFT — the reference doubles the sky's UVs and the native path did not
- `10-projects/turok/findings/s6-sky-texture-publish.md`: The S6 native sky was staged without a texture — the texture publish is gated on S2, so a non-S2 arm binds TGFX_NULL
- `10-projects/turok/findings/s7-shadow-decal-seam.md`: S7 — the native blob shadow (`CGeometry__DrawShadow`)
- `10-projects/turok/findings/s7-shadow-seam-breaks-under-native-world.md`: S7 shadows are only parity-correct with the world on the GBI path — under the native world a section record is replayed in the shadow's place
- `10-projects/turok/findings/s8-particle-oracle-was-vacuous.md` **(repo copy kept)**: P3/S8: the `particles` scene never exercised S8 — the owner of its pixels is the M101 torch mesh, the seam ABLATION is the ownership instrument, and `pflame` (warp6000 f64) is the first scene where a billboard owns pixels
- `10-projects/turok/findings/s9-fx-swoosh-native-seam.md`: S9 — the FX swoosh ribbon, native, and the one seam whose GBI form carries N matrices per draw

## Transport, capture, and cross-cutting protocol

- `10-projects/turok/findings/combat-frame-protocol.md`: Combat-frame protocol — first hardware capture (Old 3DS, stereo)
- `10-projects/turok/findings/dynamic-staged-draw-transport.md`: A per-frame dynamic draw needs the SAME marker/replay transport as a section mesh (stage copies, replay at the marker)
- `10-projects/turok/findings/game-fed-transform-seam.md`: Game-fed transform seam — feeding the native HAL the same MVP Fast3D uses
- `10-projects/turok/findings/golden-capture-determinism.md`: Deterministic golden captures need TICK_FPS=0 (real-time interpolation makes renders wall-clock nondeterministic)
- `10-projects/turok/findings/native-texture-seam.md`: Native texture seam (S2, texture half) + the frame-clear ordering blocker
- `10-projects/turok/findings/polystream-vertex-cache-slot-map.md`: Polystream facet vertex fields index RSP vertex-cache SLOTS, not absolute vertices
- `10-projects/turok/findings/section-polystream-census.md`: Turok section display lists are exactly VTX/CULLDL/TRI — census + reproducible tool
- `10-projects/turok/findings/texture-set-parity-and-residual-quantization.md`: The S2 residual is NOT a texture-content/LOD gap — both paths upload the same bitmaps; what is left is per-vertex 8-bit quantization + AA coverage
- `10-projects/turok/findings/the-golden-map-scene-does-not-contain-the-map.md`: The `map` golden/A/B scene contains no automap — every S11 parity number so far measured the world
- `10-projects/turok/findings/the-pause-golden-scene-was-a-world-frame.md`: The `pause` golden scene was a plain world frame — every pause A/B row measured the world, and the iter-292 'marker never replays' reading came from that vacuous frame
