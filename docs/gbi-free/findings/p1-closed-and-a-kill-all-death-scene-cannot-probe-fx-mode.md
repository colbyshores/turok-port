# P1 acceptance closes on the PC leg — and a "kill-all" death scene cannot probe `fx_mode`

Iteration 94. Two results, one positive (a checklist item finally has its measurement) and one
negative (an obvious idea for P2's remaining half is provably a vacuous arm, recorded so no later
iteration spends a turn on it).

## 1. P1 acceptance: the PC leg is met, measured

`docs/gbi-free/ab/AB-REPORT.md` (regenerated at the end of iter 93, mask=all, same binary, same
frame per scene) is **11/11 PASS with `bad_pct = 0.0000 %` on every scene**:

| scene | mae | bad_pct | scene | mae | bad_pct |
|---|---|---|---|---|---|
| w0 | 0.91 | 0.0000 % | sun | 0.32 | 0.0000 % |
| w0-nohud | 0.93 | 0.0000 % | tint | 0.33 | 0.0000 % |
| w2000 | 0.95 | 0.0000 % | fx6000 | 0.04 | 0.0000 % |
| w6000 | 0.05 | 0.0000 % | particles | 1.13 | 0.0000 % |
| w8000 | 1.14 | 0.0000 % | map | 0.32 | 0.0000 % |
| pause | 0.73 | 0.0000 % | | | |

P1 acceptance names two legs: *world-only parity vs the GBI path* (gate `mae <= 2`, visible-coverage
`bad_pct <= 0.5 %`) and *3DS world interp time drops in PROF*. The first is met with margin — no scene
is above `mae 1.14`, i.e. every scene is inside the "correct within rounding" band, and *no* scene has a
visible-difference pixel at all. The second needs a real 3DS and a PROF capture, which this machine does
not have, so the box is ticked with that leg recorded as BLOCKED (the same treatment P0.2 already has).

## 2. The negative result: `TUROK_KILLALL` cannot reach `fx_mode`

P2 acceptance's second half reads *"`fx_mode` effects (glare/to-color/to-transparent) verified on scripted
enemy-death capture."* The cheapest scripted death on hand is `TUROK_KILLALL`
(`src/PR/tengine/ai.c:1872-1881`: from `game_frame_number` 130 to 160, every active enemy with
`m_Health > 0` gets `m_Health = 0`). Being able to *kill* enemies is not the same as being able to *see*
the dying state, and the difference cost four measurements:

1. **The death does draw — on the GBI and on the native path.** `TUROK_NATIVE_FXLOG=1` (the S9 census,
   `src/PR/tengine/fx.c:978-1013`) at warp 0 shows the swoosh count climbing from 0 to **28 swooshes /
   984 verts per frame** by frame 375. With `TUROK_NATIVE=all` those same frames read
   **`native=28 gbi=0 verts=984`**, i.e. S9's native path really takes them.
2. **…and it lands on zero pixels.** Same scene, frame 380, `TUROK_KILLALL` on vs off, static camera:
   `compare -metric MAE` = **0 (0)** — byte-identical frames. Same at `TUROK_QA_YAW` 1.57 / 3.14 / 4.71
   (**0** each) and at warp 6000 (**1** fx draw per frame, still identical). The mechanism is the known
   harness limit: `TUROK_QA_YAW` adds to the render camera's `RotYOffset`
   (`src/PR/tengine/camera.c:780-796`) *after* the frame's cull frustum was built from the player's real
   `RotY`, so geometry the real frustum rejected stays rejected — and the warp-0 spawn creatures are
   side-culled from the spawn view. The pixels cannot differ because the dead creatures were never on
   screen to begin with.
3. **`TUROK_FAKEINPUT=7` (patrol) does differ — for the wrong reason.** MAE **17.37** between kill and
   no-kill. But the AI change alters the patrol path itself, so the whole camera view diverges; that is
   camera-path divergence, not an fx residual, and it makes the frame useless as a single-seam probe
   (the arms differ everywhere, so they localise nothing).
4. **`fx_mode` never turns on at all.** The census at `src/PR/tengine/geometry.c:756-799` prints
   `[fx] frame=… mode=N sections=… maxdelta=…` whenever a section is built with a non-`FXMODE_NONE`
   effect. It reports **zero sections** at warps **0, 1000, 2000, 3000, 4000, 5000, 6000, 7000, 8000**
   (mask=all, with and without `TUROK_KILLALL`). So a health→0 kill does not enter ANY of the effects:
   `m_cMelt` is set only by the freeze-explosion path (`ai.c:1975`), by `AI_TYPE2_INSTANTDEATH`
   (`ai.c:2382`) and by fire damage (`ai.c:5995`) — not by an ordinary health-zero death — and the
   always-on `AI_OBJECT_DEVICE_PORTAL` case (`romstruc.c:9240`, `FXMODE_TOTRANSPARENT` every frame) needs
   a hub portal instance in frame, which no spawn view has.

**Conclusion.** P2's `fx_mode` half needs a death of a *specific kind* (fire, or an instant-death /
freeze-exploding enemy) or a scene that frames a portal device — not a generic kill — and the capture has
to be taken from a camera whose REAL frustum contains the subject. Until one of those exists, the
`fx_mode` realization stays verified by the substitute instrument already recorded for it (the emit sites
publish prim/env through `s_turokSecPrim`/`s_turokSecEnv`, and the builder is A/B-able), and no `death`
golden scene should be added: its two arms are measurably identical.

Exact commands (repo root, retail ROM, EGL build `/tmp/turok_ralph/turok`):

```sh
# 1) the census that shows a kill-all death never enters fx_mode (add TUROK_NATIVE=all for the native arm)
env -u DISPLAY TUROK_CARTDATA=$PWD/src/PR/cartdata.dat TUROK_ROM=$PWD/baserom.us.v12.z64 \
    TUROK_WIN_W=640 TUROK_WIN_H=480 TUROK_FPS=0 TUROK_TICK_FPS=0 TUROK_MAX_FRAMES=300 \
    TUROK_WARP=0 TUROK_KILLALL=1 TUROK_NATIVE_FXLOG=1 TUROK_NATIVE=all ./turok 2>&1 | grep 'mode='
# 2) the arm test that shows the death is off-screen (expect "0 (0)")
… TUROK_CAPTURE_FRAME=380 TUROK_CAPTURE_PATH=/tmp/a.png ./turok
… TUROK_KILLALL=1 TUROK_CAPTURE_FRAME=380 TUROK_CAPTURE_PATH=/tmp/b.png ./turok
compare -metric MAE /tmp/a.png /tmp/b.png null:
```

## 3. Small wiring note carried with it

The material-key audit (`TGFX_MF_*` setters vs consumers) that fell out of this runs clean for the GL
backend — 11 of 13 bits consumed — but shows the C3D backend consumes **none** of them, and that
`TGFX_MF_DEPTH_TEST`/`TGFX_MF_DEPTH_WRITE` have **no setter anywhere** (`depth` travels through
`tgfx_set_depth_state`). Both facts are now recorded where the next implementer will actually read them:
a RESERVED note on the bits in `port/include/turok_gfx.h:200-205` and a material-key audit block at the
top of `port/src/tgfx_c3d.c`.
