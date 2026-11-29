---
title: "S14: the front-end never reached MODE_TITLE — a NULL-player camera guard plus a scheduler retrace the port never delivered"
type: finding
status: active
created: 2026-12-01
updated: 2026-12-01
source: ralph
confidence: high
project: turok
tags: [finding, gbi-free, s14, s4, s10, front-end, scheduler-seam, retrace, vacuous-oracle, camera]
---
# S14: the front-end never reached `MODE_TITLE`

## 0. Summary

`PROGRESS.md` predicted S14 would be free: "Title/attract (`CEngineApp__DrawTITLE`, `DrawGAME`,
attract.c, frontend.c): falls out of S4+S10". That prediction was **right about the renderer** and
**wrong about the game**: not one line of S14-specific transport was needed (`DrawTITLE` is a
legal-screen-style 2-D composite plus a `CPause__Draw` overlay — S4 tiles, S10 sprites and font), but
the front-end could not be *reached*, let alone drawn, because of two bugs in shared game code:

1. **`CCamera__Update` early-returned whenever there was no player** (`src/PR/tengine/camera.c:675`).
   The intro camera codes are exactly what *ends* each front-end stage — `introcam.c:686`
   (`CCamera__Code_INTRO_ZOOM_TO_LOGO`) does `GetApp()->m_Mode = MODE_TITLE` when its timer expires —
   so the boot froze at warp `32003` (`LEGALSCREEN_WARP_ID` = 32004 → Acclaim 32000 → Iggy 32001 →
   bow 32002 → zoom 32003, `src/PR/tengine/tengine.h:131-138`) and `MODE_TITLE` was never entered.
2. **`OS_SC_RETRACE_MSG` was never delivered in the port.** The game's retrace handler
   (`src/PR/tengine/tengine.c:3829`) ran **once per process** (measured: 1 retrace in 1700 rendered
   frames), because `scSendCommand` bypasses the scheduler thread that posts it
   (in-tree `src/PR/tengine/sched.c:482`, in `__scHandleRetrace`). That handler owns `m_ModeTime += frame_increment`
   (`tengine.c:3848`) and every mode's **one-shot setup**, including `CPause__Construct` for
   `MODE_TITLE` (`tengine.c:4058-4062`). So even once `MODE_TITLE` was entered, the pause menu was
   never constructed (`m_Pause.m_Mode` stayed `PAUSE_NULL`) and `CPause__Draw` had nothing to draw.

Both fixes are in game/shared code, so they change the Fast3D arm identically: this is a scene-validity
fix, not a renderer-parity fix. S14's acceptance is therefore **the same A/B as every other seam** —
`title` scene `mae 0.27`, `bad_pct 0.0000 %` — with the additional, separate proof that the scene is
**falsifiable** rather than vacuous (below).

## 1. Bug 1 — the camera guard froze the intro

The guard exists for a real host reason: on the legal/title screens there is no player, and the
per-frame player/weapon/camera update derefs it (a protected host faults where the N64's MMU-less RDRAM
absorbs the read — `CLAUDE.md` §"N64 null-tolerance"). But `CCamera__Update` is not only the
follow-the-player camera: it also dispatches the cinematic/intro camera *codes*, and those are the
front-end's state machine.

Fix (`src/PR/tengine/camera.c:675`), guard narrowed to the case it was written for:

```c
if ((!CEngineApp__GetPlayer(GetApp())) && (!pThis->m_CinemaMode)) return;
```

plus a `PORT` NULL-player early return in `CCamera__KeepBelowCeiling` (`camera.c:1640`), after the
`CAMERA_CINEMA_TUROK_KILL_TREX_MODE` object substitution that runs before it.

Evidence after the fix (`TUROK_FRONTENDLOG=1`, one line per front-end frame from the zoom stage,
`src/PR/tengine/introcam.c:665-676`): the zoom stage's `m_Time` advances, `GetApp()->m_Mode` becomes
`3` (`MODE_TITLE`, `src/PR/tengine/tengine.h` `MainModes`) from ~render frame 1045 and stays there.

## 2. Bug 2 — the retrace handler ran once, so `MODE_TITLE`'s setup never ran

`CPause__Draw` skipping is only visible as "the title logo draws but the menu box does not". Probing
`CEngineApp__DrawTITLE` showed `pauseMode=0 alpha=0.00 bPause=0 appMode=3` — i.e. `MODE_TITLE` was
current (`appMode=3`) but `m_bPause` was still `FALSE`, so `CPause__Construct` had never run and
`m_Pause.m_Mode` was still `PAUSE_NULL`. `CPause__Draw` early-outs on that (`src/PR/tengine/pause.c`,
alpha `<= 0.0` case at `:1903`; construct at `:925` sets `PAUSE_FADEUP` with `m_Alpha = 0` and the
draw case ramps it).

Why the setup never ran: `tengine.c` has **two** per-mode switches — one in the `OS_SC_RETRACE_MSG`
case (`:3829`) and one in the `OS_SC_DONE_MSG` case (`:4463`). Only the retrace one carries the
one-shot setup and `m_ModeTime`. A counter printed at the top of the retrace case reported
**`n=0`** at frame 1700: the branch had been entered once, at startup. The port's frame queue is never
empty at a blocking `osRecvMesg` (each frame's `OS_SC_LAST_TASK` posts a `DONE`, `sched.c:264-265`), so
`os_shim.c`'s empty-queue retrace synthesis (`port/src/os_shim.c:126-154`) never fires; and the native
producer of the message is the scheduler's vblank handler, which the port bypasses.

Fix (`src/PR/tengine/sched.c`, in `scSendCommand`'s `OS_SC_LAST_TASK` block): post the retrace to every
scheduler client after the done — the same thing `__scHandleRetrace` does on hardware
(`sched.c:482`, in-tree):

```c
if (pTask->flags & OS_SC_LAST_TASK)
{
    OSScClient *client;
    for (client = sc->clientList; client != 0; client = client->next)
        osSendMesg(client->msgQ, (OSMesg) &sc->retraceMsg, OS_MESG_NOBLOCK);
}
```

After the fix the same counter reports one retrace per rendered frame (1200+ by frame 1200), and the
probe walks `pauseMode=0 → 1 (PAUSE_FADEUP)`, `alpha 0.00 → 0.05 → 0.10 …`, `bPause=1`.

### Why this was worth chasing instead of special-casing `MODE_TITLE`

`m_ModeTime` is the front-end's clock: `MODE_TITLE` hands off to the attract demo on
`m_ModeTime >= SECONDS_TO_FRAMES(20)` (`src/PR/tengine/tengine.c:4740`, inside `CEngineApp__UpdateTITLE`
   at `:4701`).
With `m_ModeTime` frozen at 0 the attract leg was **unreachable by construction**, and any future
`attract` scene would have been vacuous in a way no A/B could see. The same is true for every other mode
whose setup lives in that switch (`MODE_LEGALSCREEN`'s `PAUSE_FADEUP` fade-up at `tengine.c:4055-4073`,
`MODE_RESETLEVEL`, `MODE_CREDITS`).

## 3. The diagnostic trap: the trace lived inside the branch that never ran

Earlier probes concluded "`CEngineApp__UpdateTITLE` clearly runs, the `TUROK_INTROLOG` camera code runs"
and noted an anomaly: **`TUROK_MODELOG` never printed `m_Mode=3`** even when `appMode=3` was provable.
The explanation is the bug itself: `TUROK_MODELOG`'s print sits *inside* the retrace handler
(`tengine.c:3851-3855`), so it could never report a mode that was entered while that handler was dead. A
diagnostic placed in the suspect branch inherits the suspect branch's liveness: the call site exists,
the call is never emitted — `vault: 30-architecture/patterns/a-call-site-existing-is-not-a-call-being-emitted.md`.

`TUROK_FRONTENDLOG` (in `introcam.c`, the front-end stage trace) and `TUROK_MODELOG` are now both kept
as **permanent** QA hooks: between them they show *which stage* the front-end is in and *whether the
retrace handler is being serviced*.

## 4. The scene had to be shown falsifiable, not assumed

The first `title` capture PASSed the A/B (`mae 0.51`) while drawing **no menu at all**: its crop was
byte-identical to the zoom-intro frame (`mean 0.178944` vs `0.178943`), and a font-colour probe
(`rgb(180,180,124)`, the paused-menu font tint from `src/PR/tengine/pause.c`) returned **0 px in both
arms**. That is the documented vacuity pattern: an arm that draws nothing is also byte-identical to the
other arm (`vault: 30-architecture/patterns/a-byte-identical-pair-falsifies-nothing-unless-the-arms-render-differently.md`).

The probe is now the scene's validity gate: font-colour pixels in the menu region went **0 → 287**
(golden, frame 1500) and **0 → 296** (native arm, same frame), and the title menu box with its items is
visible over the logo. A scene for the front-end that reports 0 font pixels is not capturing S14.

## 5. Verification

Same binary, `tools/golden_ab.sh --mask all` (16 scenes, `--bin /tmp/turok_ralph/turok`):

- `title`: **`mae 0.27`, `bad_pct 0.0000 %`, `max_delta 15.00`, `diff_pct 34.08 %` → PASS**
- Full sweep: **16/16 PASS**, worst `mae 1.14` (`w8000`), `bad_pct ≤ 0.0010 %` — i.e. delivering a
  retrace every frame did **not** perturb any gameplay scene. That is the regression test that
  mattered: the retrace handler's world-update leg is gated on `nDisplayLists`, which is refilled to
  `MAX_DISPLAY_LISTS` only in `MODE_WAITFORDISPLAY` (`tengine.c:4549`), so during steady play it stays
  0 and the `DONE` leg remains the driver (exactly the hardware pacing).
- Determinism unaffected: the golden scene table still captures bit-identically at a fixed frame
  (`TUROK_FPS=0 TUROK_TICK_FPS=0`).
- Golden re-captured for `title` only (`tools/golden_capture.sh --no-build --only title`), because the
  fix changes the **game**, hence both arms and the reference.

## 6. Reusable rules

1. **S14-class work is scene-validity work.** A front-end seam "falls out of S4+S10" only after the
   front-end actually renders; budget the turn for the game-side path, and treat the A/B as the *last*
   step, not the evidence that the path exists.
2. **Check the message seam, not just the present seam.** A port that fakes an N64 scheduler usually gets
   `osViSwapBuffer` right (the visible symptom is a black screen) and forgets the **notify** messages,
   whose absence is invisible until a *state machine* depends on them. `OS_SC_RETRACE_MSG` carries mode
   time and one-shot setup; `OS_SC_DONE_MSG` carries the frame work. Enumerate both before declaring a
   scheduler seam done (`CLAUDE.md` §10, the map-flicker trilogy, is the previous instance of this).
   The port rebuilt the main loop from its surviving entry points but only from the *done* path — the
   sibling pattern is
   `vault: 30-architecture/patterns/missing-mainloop-reconstruction-from-entrypoints.md`, which warns to
   read the recovered scheduler TU as the authoritative contract for *which* events the loop serviced.
3. **Count deliveries of a seam before trusting its contents.** One counter at the entry of the
   suspect branch (`1 retrace in 1700 frames`) replaced hours of reading the branch's code.
4. **Never place a diagnostic inside the branch you are trying to prove is alive.** Its silence is
   ambiguous by construction.
5. **A front-end scene needs a content probe.** For Turok's title: font-colour pixel count in the menu
   rect > 0. Without that, the logo alone PASSes.

## 7. Files touched

- `src/PR/tengine/camera.c` — narrowed no-player guard (`:675`), NULL-player `KeepBelowCeiling` guard
  (`:1640`).
- `src/PR/tengine/sched.c` — retrace delivery on `OS_SC_LAST_TASK` (in `scSendCommand`, next to the
  existing present/done gates).
- `src/PR/tengine/introcam.c` — `TUROK_FRONTENDLOG` permanent QA hook (`:665-676`).
- `tools/golden_capture.sh` — `title` scene (the only row with an empty env field: no `TUROK_WARP`, so
  the engine takes its normal `MODE_RESETGAME` boot path), QA-hook list updated.
- `docs/gbi-free/golden/title.png` — re-captured with the menu present.
