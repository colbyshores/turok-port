/*
 * config.c — host settings persistence (the SHARED-layer role, plain name -> port_config.o).
 *
 * Loads/saves a plain `key value` text file (turok.cfg) so the player's control tuning — mouse sensitivity,
 * invert-Y, run/walk default, window size — survives across runs without environment variables. This is the
 * data layer the in-game options menu reads and writes; for now it's also editable by hand. Environment
 * variables still WIN at read time (so headless tests can override a saved config).
 *
 * Path: PC = $TUROK_CFG or ./turok.cfg ; 3DS = sdmc:/3ds/turok/turok.cfg.
 */
#include <stdio.h>
#include <string.h>

#include "turok_binds.h"             /* PC-only key/mouse bind table + capture seam (empty on 3DS/N64) */
#include "turok_padbinds.h"          /* shared 3DS+PC gamepad button-remap table + capture seam (empty on N64) */

extern char *getenv(const char *);
extern int   atoi(const char *);
extern int   g_turok_walk_mode;      /* input.c — seeded from walk_default at load */

/* Live settings (defaults match the SDL2 backend's prior hard-coded env defaults). */
float g_cfg_mouse_sens   = 6.0f;     /* TUROK_MOUSE_SENS  */
int   g_cfg_mouse_invert = 0;        /* TUROK_MOUSE_INVERT */
int   g_cfg_walk_default = 0;        /* 0 = run, 1 = walk  */
int   g_cfg_win_w        = 1600;     /* TUROK_WIN_W (16:9 default for widescreen) */
int   g_cfg_win_h        = 900;      /* TUROK_WIN_H */
int   g_cfg_audio_3ds    = 1;        /* 3DS: 1 (DEFAULT) = call ndspInit + play audio; real HW always has dspfirm.cdc.
                                       * Set `audio_3ds 0` in turok.cfg ONLY for a firmware-less emulator where
                                       * ndspInit would hang. PC unaffected (uses the SDL sink, not this flag). */
int   g_cfg_music        = 1;        /* music (CSP sequence player) ON by default. USER-CONFIRMED working on
                                       * real 3DS hardware (2026-07-06) — an older "__CSPHandleMIDIMsg wild
                                       * pointer crashes real HW" note was stale (fixed by the ARM-alignment
                                       * sweep / ALCMidiHdr header swap). 0 = off (turok.cfg `music` / PC TUROK_MUSIC=0). */
int   g_cfg_warp         = -1;       /* 3DS bring-up: warp-to-level id (0,1000..8000); -1 = normal legal-screen boot */
int   g_cfg_debug        = 0;        /* 1 = enable the 3DS boot.log / svcOutputDebugString trace logging (off = clean play) */
int   g_cfg_capture_frame = -1;      /* 3DS GBI-free 3DS-6: render frame index at which to write a frame-locked
                                        top-screen PPM to sdmc:/3ds/turok/frame_capture.ppm. -1 = off (default).
                                        Unlike a wall-clock emulator screenshot, this pins BOTH A/B arms to the
                                        same game state, so mae/bad_pct have the same meaning they do on PC.
                                        turok.cfg `capture_frame <n>`. */
int   g_cfg_fakeinput    = 0;        /* QA instrument: synthetic controller input on 3DS, the cfg twin of
                                        PC's TUROK_FAKEINPUT (input.c). Modes mirror input.c exactly
                                        (1 = drift forward, 2 = forward+turn, 3 = C-up forward,
                                        5 = forward+fire, 6 = fire, 7 = patrol, 8/10 = map walk,
                                        9 = pause). Default 0 = real HID, inert in play. */
int   g_cfg_forcemap     = 0;        /* GBI-free A/B instrument: 1 = hold the automap open (MapToggle) so an S11
                                        parity capture has the map on screen. The 3DS harness injects no HID, so
                                        without this the device arm cannot produce the `map` A/B row at all --
                                        it forces only the OVERLAY, never any rendering detail, so both arms see
                                        the identical scene. turok.cfg `forcemap <0|1>` (default 0 = inert). */
int   g_cfg_forcetint    = 0;        /* GBI-free A/B instrument (3DS-7e / S13): force a full-screen tint every frame
                                        through CEngineApp__RenderTint, i.e. the SAME DL position a damage flash /
                                        underwater / warp fade uses. The 3DS harness injects no HID and getenv() is
                                        NULL on 3DS, so the PC golden's TUROK_QA_TINT hook cannot reach the device arm;
                                        this is its cfg twin. Value is "r,g,b,a" (0..255; a==0 = inert).
                                        turok.cfg `forcetint 255,0,0,128` (default 0 = nothing forced). */
unsigned char g_cfg_forcetint_rgba[4] = { 0, 0, 0, 0 };
int   g_cfg_fps          = -1;       /* present-rate cap (3DS); -1 = platform default (30 on 3DS = locked, beat-free), 0 = uncapped/vsync */
int   g_cfg_realstep     = -1;       /* N64 field accounting: 1 = feed the REAL elapsed vblank count of each logic step into
                                    * n_fields (what the N64 scheduler did, sched.c:617-620), so frame_increment grows when a
                                    * frame runs long and the game keeps real speed below 30 fps instead of running in slow
                                    * motion. 0 = fixed 2-field (1/30 s) step per logic tick (the port's behaviour before
                                    * perf/o3ds-60fps). -1 = platform default (1 on 3DS, 0 on PC: host goldens stay
                                    * frame-deterministic). turok.cfg `realstep`. */
int   g_cfg_tick         = -1;       /* logic tick rate (3DS); -1 = platform default (0 on 3DS = logic every present), 30 = 30Hz logic + interp */
int   g_cfg_renderstub   = 0;        /* 3DS RENDER STUB: 1 = suppress all GPU rendering (no vertex
                                         upload, no C3D_DrawArrays, no texture upload) while the
                                         GAME LOGIC keeps running. This is the PROF instrument for
                                         spec P0.2: capture PROF once normally and once with the
                                         renderer stubbed out, and the difference is the cost of the
                                         GBI/Fast3D world walk — i.e. the game-sim floor that the
                                         Old 3DS feasibility verdict is judged against. 0 = OFF
                                         (default). turok.cfg key: `renderstub 1`. */
int   g_cfg_diagperf     = 0;        /* diagnostic: 1 = log present-interval summaries to boot.log (off by default; set on a test console only). turok.cfg `diagperf`. */
int   g_cfg_synth_unlock_mix = 1;  /* exp/synth-core1: 1 (default) = the 3DS audio thread releases the synth lock for the MIX half (turokAudioMixer), holding it only for BUILD (alAudioFrame): Old 3DS warps 0/2000 went p50 49 -> 33 ms, p95 66-68 -> 34 ms, game-thread lock wait up to 2.25 s per 5 s -> ~0. 0 = the lock spans the whole frame (the pre-PoC behaviour, kept for A/B). turok.cfg `synth_unlock_mix`. */
int   g_cfg_audio_voices = 0;        /* AUDIO-HW: 1 = the synthesizer drives voices from the DSP-ADPCM voice pack (software backend on PC) instead of the Acmd mixer; needs the pack (TUROK_VOICEPACK / voices.pak). turok.cfg `audio_voices`. */
int   g_cfg_audio_prof   = 0;        /* exp/synth-core1 instrument: 1 = per-opcode mix timing in the 3DS [audio] line. turok.cfg `audio_prof`. */
int   g_cfg_audio_core1_pct = 30;    /* exp/synth-core1: Old-3DS syscore share for the audio thread (APT_SetAppCpuTimeLimit, clamped 5..80; 30 = shipped). turok.cfg `audio_core1_pct`. */
int   g_cfg_amix_selftest = 0;       /* exp/synth-core1: 1 = run the optimized-vs-original mixer bit-exactness test at audio start (3DS) and log [amixtest]. turok.cfg `amix_selftest`. */
int   g_cfg_nocensus     = 0;        /* 3DS census mute: 1 = skip the 3DS-6 per-draw census compute+logs
                                         (bbox/owner/shade walks, binding census) while keeping the
                                         lifecycle boot.log. The census already banked its findings;
                                         this is the pace instrument for the soak (the census costs
                                         ~1s/frame of ARM11 CPU on Old 3DS). 0 = OFF (default).
                                         turok.cfg key: `nocensus 1`. */
#ifdef PLATFORM_3DS
int   g_cfg_c3ddiet = 7;            /* DEBUG-ONLY, never saved. The mode word of the vendored citro3d's submission diet
                                        (lib/citro3d/gdx/c3d_gdx.h). 7 = the diet (the default: same command words as stock,
                                        less CPU per draw); 0 = the stock citro3d draw path; +256 runs stock and diet for every draw and compares words
                                        and state (263), +2048 adds the comparer's self-test (2311); 512 = per-section profile
                                        of the stock path; 1024 = whole-call profile of stock, 1031 of the diet.
                                        turok.cfg `c3ddiet`. */
#endif
#ifdef TUROK_CMDDUMP
int   g_cfg_gpuprobe = 0;           /* DEBUG-ONLY, never saved (cfg_save does not write it). CMDLIST-GATE: 1 = write the left-eye
                                        GPU command list of render frame `capture_frame` to sdmc:/3ds/turok/cmdlist_<n>.log.
                                        Exists only in a build with Makefile.3ds CMDDUMP=1. turok.cfg `gpuprobe`. */
#endif
int   g_cfg_nativedrawprobe = 0;     /* 3DS GBI-free device probe: 1 = draw ONE known magenta triangle through the
                                        native Citro3D program/BufInfo/AttrInfo path at the end of every frame;
                                        2 = draw a full-screen TEXTURED quad instead (REPLACE(TEXTURE0) over an
                                        8x8 quadrant image), which is the only observation that can confirm the
                                        N64->PICA texture decode/tile/channel order on the GPU (3DS-4). This is
                                        the only way to observe the native draw machinery on device before the
                                        world path is wired into gfx_citro3d's command stream (3DS-3b). 0 = OFF
                                        (default) — a normal frame is byte-identical. turok.cfg `nativedrawprobe`. */
int   g_cfg_bake         = 0;        /* 3DS facade texture baking: 0 = OFF (default — Turok's organic art rarely needs the PICA tiled-UV bake, cf. sm64-port; no worker, no hitch), 1 = on (async worker) */
int   g_cfg_bake_textures = 0;       /* Phase 5b: 1 = look decoded textures up in the offline bake (tools/bake_3ds.py --emit) instead of decoding them. Default 0: the 34.6 MiB RGBA8 population is an open flash-size decision, so this is a dev/host lever. turok.cfg `bake_textures`; $TUROK_BAKE_TEXTURES overrides, $TUROK_BAKE_TEXTEX names the file prefix. */
int   g_cfg_bake_mesh     = 0;       /* Phase 5b: 1 = look section meshes up in the offline bake (tools/bake_3ds.py --emit-mesh) instead of transposing/swapping/indexing them. Default 0: the ~1.95 MiB deduped payload is the same open flash-size decision. turok.cfg `bake_mesh`; $TUROK_BAKE_MESH overrides, $TUROK_BAKE_MESHPFX names the file prefix. */
int   g_cfg_bake_swz      = 0;       /* Phase 5b (wiring step 3): 1 = consume the PRE-SWIZZLED texture bake (tools/bake_3ds.py --emit-swz) — a hit is C3D_TexInit(fmt) + memcpy instead of decode->tile. Default 0: the 39 MiB RGBA8 / 17 MiB 16-bit payloads are the same open flash-size decision as the linear bake. turok.cfg `bake_swz`; $TUROK_BAKE_SWZ overrides, $TUROK_BAKE_SWZPFX names the file prefix. */
int   g_cfg_linlock      = 1;        /* 3DS GBI-free 3DS-5b: 1 (DEFAULT) = the link-time linearAlloc/linearMemAlign/
                                        linearFree wrappers take the ONE heap lock (port/src/linheap_3ds.c). 0 = the control
                                        arm for the linstress A/B: wrappers present, lock skipped (PD's PD_GPUHEAP_WRAP=0).
                                        Locking is a no-op for a single thread, so 0 must still boot to the game loop. */
int   g_cfg_linstress    = 0;        /* 3DS: >0 = run the two-thread linear-heap churn test for N seconds at boot
                                        (port/src/linheap_3ds.c) and log a CLEAN/CORRUPT verdict. 0 = OFF (default). */
float g_cfg_stereo_z     = -1.0f;    /* 3DS stereo shear depth term (compiled default 0.10); -1 = use compiled default. On-device tuning, real-HW only. */
float g_cfg_stereo_w     = -1.0f;    /* 3DS stereo shear convergence term (compiled default 0.006); -1 = use compiled default. Raise = screen plane nearer. */
float g_cfg_stereo_strength = 3.0f;  /* 3DS stereo POP multiplier: scales BOTH shear terms together (keeps the convergence plane fixed, just more/less depth). 3.0 (DEFAULT = the options-menu "3d depth max"); 1.0 = the compiled look. Lower it in the options menu if the 3D is too strong; real-HW only. turok.cfg `stereo_strength`. */
int   g_cfg_stereo_swap  = 0;        /* 3DS stereo eye-sign: 0 (DEFAULT) = CORRECTED depth (HW-confirmed 2026-07-07 — the original convention was pseudoscopic "far looks near"); 1 = the old INVERTED sign. Real-HW only (Mandarine is mono). turok.cfg `stereo_swap`. */
int   g_cfg_bottom_backlight = 0;    /* 3DS: 0 (DEFAULT) = power OFF the unused bottom-screen backlight to save battery; 1 = keep it lit. turok.cfg `bottom_backlight`. */
int   g_cfg_gamepad      = 1;        /* PC: 1 = use a connected game controller; 0 = ignore it entirely (escape hatch for a drifting pad that auto-strafes/spins). Env TUROK_GAMEPAD overrides. */
int   g_cfg_fullscreen   = 0;        /* PC: 1 = create/toggle the SDL2 window to borderless desktop fullscreen; 0 = windowed. Set from the options menu; turok.cfg `fullscreen`. */
int   g_cfg_swap_sticks  = 0;        /* New 3DS: 0 (DEFAULT) = C-stick NUB is the analog MOVE stick (up=fwd, down=back, left/right=strafe), Circle Pad UNTOUCHED (classic move+turn); 1 = swapped (nub = classic move+turn, Circle Pad = analog move+strafe). Options-menu toggle; turok.cfg `swap_sticks`. OG 3DS (no nub) ignores it. */
int   g_cfg_recenter_look = 1;       /* 3DS vertical-look: 1 (DEFAULT = shipped behavior) = auto-recenter (releasing the look stick eases the view back to the horizon); 0 = HOLD (the pitch stays where you left it). Options-menu toggle; turok.cfg `recenter_look`. */
int   g_cfg_invert_look  = 1;        /* 3DS vertical-look invert: 1 (DEFAULT) = inverted (push the look stick UP = look DOWN); 0 = normal (push up = look up). Options-menu toggle; turok.cfg `invert_look`. */

/* PC live-window request seam. The options menu (options.c) sets these when the player changes the resolution
 * or fullscreen row; the SDL2 backend (gfx_sdl2.cpp) consumes them once per frame at the top of its event loop
 * (the Alt-Enter-safe game-thread/frame boundary) and applies SDL_SetWindowSize / SDL_SetWindowFullscreen.
 * Defined HERE (an always-compiled TU) so the reference from options.c links on every PC gfx backend, not just
 * SDL2 — on the headless EGL/OSMesa builds nothing consumes them (menu resize/fullscreen are inert there). */
int   g_turok_req_win_w      = 0;    /* >0 = set the windowed size to exactly this; -1 = DESKTOP (native mode). */
int   g_turok_req_win_h      = 0;
int   g_turok_req_fullscreen = -1;   /* -1 = no change; 0 = windowed; 1 = fullscreen. */
int   g_turok_req_dirty      = 0;    /* set by options.c; the backend clears it after applying. */
/* INTERNAL render resolution while fullscreen. Fullscreen is ALWAYS borderless SDL_WINDOW_FULLSCREEN_DESKTOP
 * (matches the desktop's native mode 1:1 — no real monitor mode-switch, so no XRandR/Wayland flakiness and no
 * risk of a crash/kill stranding the display at a switched resolution). So a resolution PRESET picked while
 * fullscreen can't resize the actual window/output; instead gfx_sdl2.cpp mirrors it here, and gfx_pc.cpp
 * (gfx_start_frame/gfx_end_frame) renders the whole scene into an offscreen framebuffer at exactly this size,
 * then scales+letterboxes (preserves aspect — no stretch/distortion) it up onto the real, native-resolution
 * backbuffer at present time. 0 = disabled (render 1:1 at the real window/output size — windowed mode, or
 * fullscreen at the native/DESKTOP preset, both leave this at 0 so there's no extra blit overhead). */
int   g_turok_internal_w     = 0;
int   g_turok_internal_h     = 0;
/* In-game DRAW-DISTANCE slider (single slider; the fog recedes with it because the engine's fog is normalized to
 * the projection far plane). Defaults = ORIGINAL Turok. Backed by turok.cfg `drawdist` / `fog`. */
float g_cfg_drawdist     = 1.0f;     /* DRAW DISTANCE multiplier (options slider). 1 = stock far clip; up to turok_drawdist_max() pushes the projection far plane out so the fog recedes/thins and reveals the vista it hid. */
int   g_cfg_fog          = 1;        /* fog master. 1 = on (stock haze); 0 = off (turok.cfg `fog`). */

/* Widescreen (Hor+). g_turok_aspect is published each frame by gfx_pc = the real output aspect ratio (PC window /
 * 3DS 400x240); camera.c projects the 3D world at it so the horizontal FOV widens with no stretch. g_cfg_widescreen
 * gates it (1 = on; 0 = stock 4:3). The HUD is kept 4:3-centered in the Fast3D seam. */
float g_turok_aspect     = 1.3333f;  /* published by gfx_pc each frame; default 4:3 until the first frame. */
int   g_cfg_widescreen   = 1;        /* 1 = Hor+ widescreen (project at the output aspect); 0 = stock 4:3. turok.cfg `widescreen`. */

/* NEAR CLIP distance. Stock Turok uses SCALING_NEAR_CLIP = far/64 = 16 units — a big near plane chosen for the
 * N64's 16-bit z-buffer. On the port's 24-bit depth that's wastefully far, and it's the root of the "camera
 * clips into the wall / see through geometry" bug: when the eye gets within 16 units of a wall the wall is
 * entirely behind the near plane and can't render correctly (esp. on the 3DS, where the §29 emulation can only
 * clamp such verts' depth, not fix their projection). 4 units keeps the eye from ever clipping a wall in normal
 * play while leaving far-plane depth precision far better than the N64 had (24-bit, near/far=4/1024). Tune on
 * 3DS HW via turok.cfg `nearclip`: lower (2) if a wall still clips, higher (8) if distant z-fighting appears. */
float g_cfg_nearclip     = 4.0f;
int   g_cfg_memlog       = 0;        /* 3DS: 1 = emit the per-second MEM heartbeat (linFreeKB/linMinKB/texOOM) to boot.log (needs `debug 1`). Diagnostic for the FCRAM/linear-heap pressure that drops alpha textures then wedges the GPU. */
int   g_cfg_fogclamp     = 6;        /* 3DS: max combiner stages that still get the appended TEV fog stage. 6 = stock (fog on any draw with a free stage, can hit the 6-stage PICA ceiling). Lower (e.g. 4) clamps busy combiners back to the hardware FogLut so dense fogged levels (Lost City) can't run the GPU to the stage limit. turok.cfg `fogclamp`. */
int   g_cfg_natfog       = 0;        /* 3DS fog GATE selector (on-device A/B, turok.cfg `natfog`): 0 = G_FOG bit only (stable per-draw enable; what the old GBI route keyed fog on) — default; 1 = geom||draw (legacy native: fogs unfogged-blend draws -> blue over-tint); 2 = geom&&draw (the GL expression; on 3DS the blend-derived draw bit is unstable for terrain and 0 for the shadow decal). */
int   g_cfg_mpflip       = 0;        /* TEMPORARY gray-world A/B: 1 = compose MP as proj*modelview instead of modelview*proj. turok.cfg `mpflip`. */
/* GBI-free native-path mask, as the raw TOKEN STRING the TUROK_NATIVE env var also accepts
 * (`s1,s2` / `all` / `0x...`). config.c stores it verbatim; port/src/tgfx_common.c is the only parser.
 * ★ Why a cfg key and not just the env var: the 3DS has NO environment variables (CLAUDE.md §10, the
 * audio-bank `getenv("TUROK_ROM")` lesson), so a getenv-only transport makes the whole native path
 * unreachable on hardware — that was the actual 3DS-0 blocker (the seam itself compiles on 3DS because
 * PLATFORM_PORT is defined for both targets; the gate is `tgfx_native_draw_supported()`). */
char  g_cfg_native[64]   = "0";      /* turok.cfg `native <mask>`; "0" = Fast3D everywhere */
int   g_cfg_natcull      = 0;        /* turok.cfg `natcull <0|1|2>` — 3DS-6 A/B for the ONE divergence the
                                        native world arm still admits: Fast3D back-face culls in CLIP SPACE on the
                                        CPU (`gfx_pc.cpp:1911-1945`) and the native arm tells PICA CULL_NONE, so
                                        every back face the GBI drops is a real pixel here. The GPU equivalent is a
                                        winding question this port measured wrong ONCE already (while the depth
                                        compare was inverted, iter 127), so both windings are arms rather than a
                                        guess: 0 = NONE (shipped default, unchanged), 1 = BACK/CCW, 2 = BACK/CW. */
int   g_cfg_nativemip    = 0;        /* turok.cfg `nativemip <0|1>` — 3DS-6 A/B for the ONE sampling lever the
                                        native 3DS arm never modelled: `TGFX_MF_NO_MIP` is the material's mirror of
                                        the reference's per-draw `rdp.tex_lod` (mip chain for MM16RGBA sections,
                                        level 0 for everything else, gfx_pc.cpp:3200), but `c3d_tex_upload` allocates
                                        with `C3D_TexInit` (one level) so both classes already sampled level 0. 0 =
                                        the shipped single-level upload; 1 = `C3D_TexInitMipmap` + a box-filtered chain
                                        and a per-draw LOD range (plan.mip ? full chain : level 0 only). Costs ~33 % of
                                        the linear heap per world texture, which is why it is a knob and why the
                                        upload census prints linFreeKB beside the chain count. */
int   g_cfg_nativefogpre = 0;       /* turok.cfg `nativefogpre <0|1>` — 3DS-6 (iter 140) A/B for WHERE the
                                        native arm's fog stage sits in the TEV chain. 0 = shipped (appended after
                                        the combiner stages); 1 = stage 0, mixing the fog into the sampled TEXEL
                                        before every combiner stage, with the later stages' TEXEL0 sources reading
                                        PREVIOUS — which is where the reference puts it: Fast3D does
                                        `texel = mix(texel, vFog, vFog.a)` and then feeds that to the combiner
                                        (port/fast3d/gfx_opengl.cpp:533-537). The two differ by f*C*(1-shade) on
                                        every combiner that post-multiplies the texel, i.e. exactly the
                                        contrast-loss shape measured in
                                        findings/3ds6-the-residual-is-a-contrast-loss-in-the-viewmodel-band.md. */
int   g_cfg_nativefogscale = 100;    /* turok.cfg `nativefogscale <percent>` — 3DS-6 (iter 153) FOG-FACTOR SCALE.
                                        The frame residual's shape, measured on the captured frame with
                                        `tools/ppm_ab.py --by-luma`, is monotone DECREASING in the reference's
                                        own luma (A 43 -> +8.2, A 65 -> +0.6, A 79 -> -3.8, A 107 -> -24.9,
                                        A 137 -> -44.2): the native arm is too bright on dark content and too
                                        dark on bright content, with the mid tone (56.5k of 95k pixels) already
                                        right. That is the signature of mixing toward a mid-luma constant --
                                        too much fog -- and NOT of a per-stage or shade error (both were
                                        ablated in iters 143/152 and every arm was worse). This knob scales
                                        the fog FACTOR the vertex shader computes, s = percent/100:
                                          f = s * (fog_mul*(z/w) + fog_off), clamped to [0,255] as before.
                                        It is a pure scale on the existing uniform (tgfx_c3d.c
                                        c3d_native_upload writes (2*fm, fm+fo), so both terms times s), which
                                        is why the shader does not change. 100 = shipped, byte-identical
                                        (the arithmetic is exact in f32 for a 1.0 scale); 90 predicted to move
                                        the tails toward zero IF the factor is over-applied.
                                        ★ Contradicted-by-not-yet-run: iters 139/140 retired the fog's
                                        PLACEMENT and CHANNEL, never its MAGNITUDE. */
int   g_cfg_nativefogwinv = 0;       /* turok.cfg `nativefogwinv <0|1>` — 3DS-6 (iter 165) BEHIND-CAMERA
                                        RECIPROCAL RULE. The Fast3D reference does NOT divide by the clip w:
                                        it takes `winv = 1/w` and substitutes INT16_MAX when that is
                                        negative (port/fast3d/gfx_pc.cpp:1754-1757), so a vertex BEHIND the
                                        eye rails the fog factor instead of mirroring it into range. The
                                        native shader computed z/w on both sides of w=0, which discards the
                                        flip. 1 = reproduce the reference rule (raw clip z recovered from
                                        the depth-remapped r0.z, then `z_clip*winv*fm + fo`); 0 = shipped
                                        (byte-identical to every pre-iter-165 arm).
                                        ★ MEASURED AND DEFEATED — iterate 164's "the bottom band is a 1.54x
                                        fog-AMOUNT deficit" predicted this arm would fix the band. It fired
                                        on 1.3 % of vertices / 3 of 32 straddling draws and biased 37 % of
                                        the frame +14 luma too bright: whole-frame mae 6.0475 -> 8.4878,
                                        every one of the four named regions worse. Kept as a lever, OFF.
                                        findings/3ds6-the-behind-camera-fog-rule-is-real-and-the-band-is-not-fog.md */
int   g_cfg_nativeuvbias = 0;        /* turok.cfg `nativeuvbias <tenths>` — 3DS-6 (iter 167) THE HALF-TEXEL
                                        CENTRE CONVENTION, measured instead of assumed. The native vertex shader
                                        samples at `tc*scale + bias` with `bias = 0.5/pw` (tgfx_c3d.c, the
                                        padded-normalised half-texel centre, transcribed from tgfx_gl.c:1362-1395
                                        where it is provably correct because the PC native arm PASSES all 11
                                        scenes at mae<=1.14). But the two backends apply it at different points
                                        in the pipeline — a per-draw f32 uniform feeding an `s16` attribute vs a
                                        GL uniform feeding a float fetch — so a systematic half-texel difference
                                        between them is possible and invisible to every instrument used so far
                                        (findings/3ds6-the-untouched-band-population-is-scatter-not-a-filter.md §7).
                                        Value is TENTHS of a texel added to the bias lane on BOTH axes (clamped
                                        -100..100); 0 = shipped, byte-identical (the addend is skipped entirely,
                                        not added as 0.0f, so no arm that does not ask for it can move a bit). */
/* ★ 3DS-6 (iter 169) — TWO REGISTER-SOURCE LEVERS, named by the offline constant-lane comparison
   (findings/3ds6-the-band-owner-const-lane-is-unused-and-the-difference-is-the-cycle-1-shade-operand.md
   §5). That note closed the "the constant word differs" dichotomy: neither band owner reads a folded
   constant in the arm the reference actually runs, so the live candidates are the OPERAND SOURCES, which
   the two rules name differently:

     nativeshadeprev    — cc=12 cycle 1 is `COMBINED,0,SHADE,0`. The native planner maps G_CCMUX_SHADE to
                          C3D_S_PRIMARY -> GPU_PRIMARY_COLOR (the interpolated shade); the reference's env
                          chain numbers SHADE as INPUT_2 and in cycle 1, with one interpolant, tevSrc()
                          returns GPU_PREVIOUS (the cycle-0 result) — the documented `COMBINED*COMBINED`
                          approximation. 1 = mirror the reference (PREV). Predicted to move the BOTTOM
                          band, where the shade GRADIENT is steep (flat-lit interior is identical either
                          way).
     nativeaprimshade   — cc=13 cycle-0 alpha is `TEXEL0,0,PRIMITIVE,0`. PRIMITIVE is the first
                          input-numbered token of the ALPHA pass, so the reference makes it INPUT_1 =
                          GPU_PRIMARY_COLOR (the shade alpha, because tevSrc() is pipe-agnostic); the
                          native folds the actual PRIM constant (the faithful N64 `TEXEL0.a * PRIM.a`).
                          1 = mirror the reference (shade alpha). Predicted to move the TRANSLUCENT cc=13
                          draws only — opaque draws have prim.a == shade.a == 255.
   Both are read at PLAN time (replay stays pure playback) and both skip their substitution entirely when
   0, so an arm that does not ask for them cannot move a bit.

   ★★ BOTH WERE MEASURED (iter 169) AND BOTH ARE REFUTED — they ship OFF and stay as record.
     nativeshadeprev=1 : whole-frame mae 6.0475 -> 13.5811, and every one of the four named regions worse
                         (stripe 8.06 -> 22.81, interior 1.32 -> 2.24, top band 9.04 -> 17.82, bottom band
                         9.11 -> 18.39; means DROP, e.g. stripe 52.5/58.9/34.9 -> 28.0/30.7/20.2). Multiplying
                         cycle 0 by its own result is a global darkening, so the reference is NOT reading
                         GPU_PREVIOUS for these draws — the surviving branch of its own rule is
                         `sBuildI2Const == true`, i.e. INPUT_2 folded to the per-draw CONSTANT
                         (port/fast3d/gfx_citro3d.cpp:670-676), not the finding's §3.1 reading.
     nativeaprimshade=1: whole-frame mae 6.0475 -> 6.0452, interior 1.32 -> 1.31, stripe/top/bottom
                         unchanged to 0.01 — i.e. inert. The cc=13 alpha PRIM register is not the residual's
                         lane either; the band owners' translucent population is too small to matter.
   ⇒ per the finding's §5 the third branch holds: the residual is the TEXEL VALUE, and the next unit is the
   native texture-byte census keyed by content hash (the 3DS twin of the PC `[texcensus]`). */
int   g_cfg_nativeshadeprev  = 0;    /* turok.cfg `nativeshadeprev <0|1>` — 0 shipped, 1 reference-shaped */
int   g_cfg_nativeaprimshade = 0;    /* turok.cfg `nativeaprimshade <0|1>` — 0 shipped, 1 reference-shaped */
/* ★ 3DS-6 (iter 173) — THE REFERENCE-SHAPED FOG LANE. `natdraw`/`natfogc` show the native planner taking the
   per-VERTEX fog branch on every one of the frame's 32 draws, while `natfogref`/`[gbreffog]` show the reference
   taking the per-DRAW branch on 3 of its 15 world draws — and 0 times on the opaque ones (iter 172). The cause is
   a naming mismatch, not a modelling one: gfx_pc.cpp:717-818 numbers each pipe's shared inputs from the SAME
   starting id, so `SHADER_INPUT_1` is "the first of {PRIMITIVE, SHADE, ENVIRONMENT} this PIPE mentions" — in an
   alpha pipe of `TEXEL0,0,PRIMITIVE,0` that is the PRIMITIVE. gfx_citro3d.cpp:2266-2274 tests for exactly that id
   and calls the answer `alphaUsesShade`, so the reference drops to a flat factor on draws whose alpha is
   `texel.a*prim.a` — where no shade is involved at all (finding §4 of
   docs/gbi-free/findings/3ds6-the-fog-lane-populations-disagree-and-the-reference-is-the-approximating-arm.md).
   `nativefogref 1` applies that rule verbatim (tgfx_c3d.c `c3d_sel_alpha_uses_pipe_input`): per-draw when the
   draw's alpha is consumed AND its alpha pipe names any of the three shared inputs, per-vertex otherwise. It is
   a PARITY-MAXIMISING lever, not a fidelity one — the native arm's per-vertex gradient and its `TEXEL0.a*PRIM.a`
   are the faithful side of both substitutions (the same finding's direction call), so an arm that asks for it is
   choosing the reference's approximation. `nativeaprimshade 1` is its other half; both are measured together
   because each one alone was measured inert to within 0.003 mae. 0 = shipped. */
int   g_cfg_nativefogref = 0;        /* turok.cfg `nativefogref <0|1>` — 0 = the native lane, 1 = the reference's */
int   g_cfg_nativefog   = -1;        /* turok.cfg `nativefog <-1|0|1|2>` — 3DS-6 A/B for the native arm's fog
                                        CHANNEL. The native plan appends a TEV fog stage whose factor rides either
                                        PRIMARY.a (per-vertex, free) or the stage constant's alpha (per-DRAW, one
                                        average per section) when the material's alpha pipe already uses the
                                        shade (`c3d_plan_fog`, tgfx_c3d.c). A per-draw factor is FLAT across a
                                        draw, so it removes the fog gradient the reference keeps — the shape of
                                        a contrast loss that vanishes on flat content. This knob makes "the fog
                                        stage is the residual" falsifiable in one boot instead of a hypothesis:
                                        -1 = the plan decides (shipped default, unchanged), 0 = no fog stage at
                                        all, 1 = ask for the per-vertex factor (still upgraded to per-draw by
                                        the shade-alpha rule), 2 = force the per-DRAW factor on every fogged
                                        plan (the control arm for "per-draw is wrong"). */
int   g_cfg_nativepoint = 0;         /* turok.cfg `nativepoint <0|1>` — 3DS-6 (iter 181) THE PER-DRAW SAMPLER
                                        FILTER, the one SAMPLING property the native arm is known not to mirror.
                                        At create the native path stamps `C3D_TexSetFilter(GPU_LINEAR, GPU_LINEAR)`
                                        on every texture (tgfx_c3d.c c3d_tex_upload) while the reference honours the
                                        material's own `G_TF_POINT` bit per draw (gfx_citro3d.cpp:1809-1814,
                                        `other_mode_h & (3<<G_MDSFT_TEXTFILT) != G_TF_POINT`). The lever
                                        re-asserts the filter at the SAME per-draw bind site as the wrap pair and
                                        the LOD ceiling — all three are properties of the shared (content-hash
                                        keyed) C3D_Tex object, so a per-material value has to be re-applied before
                                        every bind or it belongs to whichever draw ran last. Direction it tests
                                        (iter 180 §4-5): native bilinear vs reference nearest makes the native arm
                                        the SMOOTHER one, i.e. it ATTENUATES detail at the measured hp ratio 0.611
                                        without moving the mean. 0 = shipped (create-time bilinear for every draw,
                                        frame byte-identical); 1 = per-draw. */
int   g_cfg_nativestagepass = 0;     /* turok.cfg `nativestagepass <0..6>` — 3DS-6 (iter 143) STAGE ABLATION.
                                        Neutralises the (n-1)-th TEV stage of every native plan to a pass-through
                                        (REPLACE(PREVIOUS) on both pipes — the same neutralisation the chain's tail
                                        already uses, tgfx_c3d.c c3d_mat_apply), so one boot isolates which stage
                                        OWNS a pixel residual instead of arguing from combiner algebra. 0 = off
                                        (shipped default, byte-identical frame); 1..6 = that stage's output is
                                        its own input, everything else unchanged. Compare the frame against the
                                        reference arm with tools/ppm_ab.py: a stage that owns the residual moves
                                        `mae` / `bad_pct` when neutralised, a stage that does not leaves them put. */
int   g_cfg_nativeshade = 0;         /* turok.cfg `nativeshade <0|1>` — 3DS-6 (iter 152) SHADE ABLATION.
                                        The frame residual measured on the device is an AC (contrast) deficit with
                                        the MEAN preserved (findings/3ds6-the-frame-residual-is-a-per-material-
                                        ac-deficit-and-the-mip-lattice-does-not-own-it.md), owned by the `cc=12`
                                        world class and, per-pixel worst, by the `cc=13` weapon draws. Every
                                        other multiplicative term in those draws was retired by measurement
                                        (texture bytes, texel scale, fog, depth ordering, filtering, mip), which
                                        leaves the shade lane as the one factor common to both owner classes.
                                        0 = shipped (the shader's computed shade; byte-identical frame); 1 = the
                                        vertex shader forces outclr.rgb to 1.0 AFTER lighting and keeps the
                                        alpha, so a `TEXEL0*SHADE` combiner samples the texel alone. Read it
                                        beside `natshade`: if the band's sd ratio moves toward 1.0 the owner is
                                        the lighting/shade computation; if it stays ~0.85 at an unchanged
                                        `mae` profile the owner sits downstream of the shade (combiner
                                        constant or fetch), and the next lever is `nativestagepass`. */
#if defined(PLATFORM_PORT) && !defined(PLATFORM_3DS)
/* ── User-remappable input bindings (PC only) ───────────────────────────────────────────────────────────────
 * Storage of the raw TOKENS (the source of truth, persisted in turok.cfg). config.c is SDL-free, so it only
 * stores/serializes tokens; gfx_sdl2.cpp resolves them to SDL scancodes/buttons. See turok_binds.h. */
char g_cfg_bind[BIND_MAX][TUROK_BIND_SLOTS][TUROK_BIND_TOKLEN];
int  g_cfg_bind_dirty      = 0;

/* Capture seam (the options menu arms; gfx_sdl2 fills). */
int  g_bind_capture_action = -1;
int  g_bind_capture_done   = 0;
int  g_bind_capture_cancel = 0;
char g_bind_capture_result[TUROK_BIND_TOKLEN];

/* cfg key stem <-> action id (the file keys are `bind_<name>` primary, `bind_<name>2` alt). */
static const struct { const char *name; int action; } s_bind_keys[] = {
    {"forward",     BIND_FORWARD},  {"back",        BIND_BACK},
    {"strafe_left", BIND_STRAFE_L}, {"strafe_right",BIND_STRAFE_R},
    {"fire",        BIND_FIRE},     {"jump",        BIND_JUMP},
    {"map",         BIND_MAP},      {"pause",       BIND_PAUSE},
    {"weapon_next", BIND_WEAP_NEXT},{"weapon_prev", BIND_WEAP_PREV},
    {"walk",        BIND_WALK},     {"quicksave",   BIND_QUICKSAVE},
    {"quickload",   BIND_QUICKLOAD},
};
#define N_BIND_KEYS ((int)(sizeof s_bind_keys / sizeof s_bind_keys[0]))

/* Reset the whole table to the stock PC scheme (== the port's prior hard-coded gfx_sdl2 mapping). */
void turokBindsSetDefaults(void)
{
    static const char *def[BIND_MAX][2] = {
        {"key:w","none"},   {"key:s","none"},   {"key:a","none"},   {"key:d","none"},
        {"mouse1","key:left_ctrl"}, {"mouse3","key:space"}, {"key:tab","key:m"}, {"key:return","none"},
        {"wheelup","none"}, {"wheeldown","none"},
        {"key:e","none"},   {"key:f5","none"},  {"key:f9","none"},
    };
    int a, s;
    for (a = 0; a < BIND_MAX; a++)
        for (s = 0; s < TUROK_BIND_SLOTS; s++) {
            strncpy(g_cfg_bind[a][s], def[a][s], TUROK_BIND_TOKLEN - 1);
            g_cfg_bind[a][s][TUROK_BIND_TOKLEN - 1] = 0;
        }
}

const char *turokBindActionLabel(int action)
{
    switch (action) {
        case BIND_FORWARD:   return "forward";
        case BIND_BACK:      return "back";
        case BIND_STRAFE_L:  return "strafe l";
        case BIND_STRAFE_R:  return "strafe r";
        case BIND_FIRE:      return "fire";
        case BIND_JUMP:      return "jump";
        case BIND_MAP:       return "map";
        case BIND_PAUSE:     return "pause";
        case BIND_WEAP_NEXT: return "weap next";
        case BIND_WEAP_PREV: return "weap prev";
        case BIND_WALK:      return "walk";
        case BIND_QUICKSAVE: return "quicksave";
        case BIND_QUICKLOAD: return "quickload";
    }
    return "?";
}

/* Token -> menu display name (LARGE_FONT-safe: lowercase letters + digits + space; anything else -> space,
 * so ':' / '-' / '#' can't alias to the Z/M glyphs). Drops the "key:" prefix, underscores become spaces. */
void turokBindDisplayName(const char *token, char *out, int outsz)
{
    int o = 0, i;
    if (outsz <= 0) return;
    if (!token || !token[0] || !strcmp(token, "none")) { strncpy(out, "none", outsz - 1); out[outsz - 1] = 0; return; }
    if (!strncmp(token, "key:", 4)) token += 4;
    for (i = 0; token[i] && o < outsz - 1; i++) {
        char c = token[i];
        if (c == '_') c = ' ';
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ' ')) c = ' ';
        out[o++] = c;
    }
    out[o] = 0;
    if (o == 0) { strncpy(out, "none", outsz - 1); out[outsz - 1] = 0; }
}

/* Parse a `bind_<name>[2] <token>` line into g_cfg_bind. */
static void turokConfigParseBind(const char *bkey, const char *bval)
{
    char name[48];
    int  i, L;
    strncpy(name, bkey + 5, sizeof name - 1);   /* skip "bind_" */
    name[sizeof name - 1] = 0;
    for (i = 0; i < N_BIND_KEYS; i++)
        if (!strcmp(name, s_bind_keys[i].name)) {
            strncpy(g_cfg_bind[s_bind_keys[i].action][0], bval, TUROK_BIND_TOKLEN - 1);
            g_cfg_bind[s_bind_keys[i].action][0][TUROK_BIND_TOKLEN - 1] = 0;
            return;
        }
    L = (int)strlen(name);
    if (L > 1 && name[L - 1] == '2') {          /* alt slot: `bind_<name>2` */
        name[L - 1] = 0;
        for (i = 0; i < N_BIND_KEYS; i++)
            if (!strcmp(name, s_bind_keys[i].name)) {
                strncpy(g_cfg_bind[s_bind_keys[i].action][1], bval, TUROK_BIND_TOKLEN - 1);
                g_cfg_bind[s_bind_keys[i].action][1][TUROK_BIND_TOKLEN - 1] = 0;
                return;
            }
    }
}
#endif  /* PLATFORM_PORT && !PLATFORM_3DS */

#ifdef PLATFORM_PORT
/* ── Gamepad button remap (3DS + PC controller) ─────────────────────────────────────────────────────────────
 * Shared by both ports (see turok_padbinds.h). config.c stores the action->button table + serializes it; the
 * backends (input_3ds.c / gfx_sdl2.cpp) map PADBTN_* to their native buttons and apply the bound actions. */
int g_cfg_padbind[PADACT_MAX];
int g_cfg_padbind_dirty      = 0;

/* Capture seam (the options pad submenu arms; the active backend fills). */
int g_padbind_capture_action = -1;
int g_padbind_capture_done   = 0;
int g_padbind_capture_cancel = 0;
int g_padbind_capture_result = 0;

/* PADBTN_* <-> cfg/display strings (indexed by the PADBTN enum). Tokens are the whitespace-free words written
 * to turok.cfg; names are the friendlier menu labels (LARGE_FONT-safe: lowercase letters/digits/space only). */
static const char *s_padbtn_token[PADBTN_MAX] = {
    "none", "a", "b", "x", "y", "l", "r", "zl", "zr", "start", "select",
    "dup", "ddown", "dleft", "dright"
};
static const char *s_padbtn_name[PADBTN_MAX] = {
    "none", "a", "b", "x", "y", "l", "r", "zl", "zr", "start", "select",
    "dpad up", "dpad down", "dpad left", "dpad right"
};

/* PADACT_* -> cfg key stem (`pad_<key>`) + short menu label. Indexed by the PADACT enum. */
static const struct { const char *key; const char *label; } s_padact[PADACT_MAX] = {
    {"forward",     "forward"},   {"back",        "back"},
    {"strafe_left", "strafe l"},  {"strafe_right","strafe r"},
    {"fire",        "fire"},      {"jump",        "jump"},
    {"map",         "map"},       {"walk",        "walk"},
    {"weapon_next", "weap next"}, {"weapon_prev", "weap prev"},
};

/* Reset the pad table to the per-platform stock scheme (== each backend's prior hard-coded mapping). 3DS puts
 * digital movement on the face buttons (Circle Pad = look); the PC controller puts it on the D-pad (left stick
 * = analog move). */
void turokPadSetDefaults(void)
{
#ifdef PLATFORM_3DS
    g_cfg_padbind[PADACT_FORWARD]   = PADBTN_X;      /* face-button diamond: X=fwd B=back Y=strafeL A=strafeR */
    g_cfg_padbind[PADACT_BACK]      = PADBTN_B;
    g_cfg_padbind[PADACT_STRAFE_L]  = PADBTN_Y;
    g_cfg_padbind[PADACT_STRAFE_R]  = PADBTN_A;
    g_cfg_padbind[PADACT_FIRE]      = PADBTN_R;
    g_cfg_padbind[PADACT_JUMP]      = PADBTN_L;
    g_cfg_padbind[PADACT_MAP]       = PADBTN_NONE;   /* 3DS has no dedicated map button by default (bind ZL/ZR) */
    g_cfg_padbind[PADACT_WALK]      = PADBTN_SELECT;
    g_cfg_padbind[PADACT_WEAP_NEXT] = PADBTN_DUP;
    g_cfg_padbind[PADACT_WEAP_PREV] = PADBTN_DDOWN;
#else /* PC controller */
    g_cfg_padbind[PADACT_FORWARD]   = PADBTN_DUP;    /* D-pad movement; left stick is the analog move stick */
    g_cfg_padbind[PADACT_BACK]      = PADBTN_DDOWN;
    g_cfg_padbind[PADACT_STRAFE_L]  = PADBTN_DLEFT;
    g_cfg_padbind[PADACT_STRAFE_R]  = PADBTN_DRIGHT;
    g_cfg_padbind[PADACT_FIRE]      = PADBTN_ZR;     /* right trigger */
    g_cfg_padbind[PADACT_JUMP]      = PADBTN_A;
    g_cfg_padbind[PADACT_MAP]       = PADBTN_SELECT; /* Back/Select */
    g_cfg_padbind[PADACT_WALK]      = PADBTN_X;
    g_cfg_padbind[PADACT_WEAP_NEXT] = PADBTN_R;      /* shoulders cycle weapons */
    g_cfg_padbind[PADACT_WEAP_PREV] = PADBTN_L;
#endif
}

const char *turokPadActionLabel(int action)
{
    return (action >= 0 && action < PADACT_MAX) ? s_padact[action].label : "";
}
const char *turokPadButtonName(int padbtn)
{
    return (padbtn >= 0 && padbtn < PADBTN_MAX) ? s_padbtn_name[padbtn] : "none";
}

/* Parse a `pad_<action> <buttontoken>` line into g_cfg_padbind. Unknown token -> unbound. */
static void turokConfigParsePad(const char *pkey, const char *pval)
{
    int a, b;
    const char *name = pkey + 4;                    /* skip "pad_" */
    for (a = 0; a < PADACT_MAX; a++)
        if (!strcmp(name, s_padact[a].key)) {
            for (b = 0; b < PADBTN_MAX; b++)
                if (!strcmp(pval, s_padbtn_token[b])) { g_cfg_padbind[a] = b; return; }
            g_cfg_padbind[a] = PADBTN_NONE;
            return;
        }
}
#endif  /* PLATFORM_PORT */

/* Draw-distance ceiling. PC = up to 3x (the slider is a PC feature). 3DS is locked at stock 1x (draw distance is
 * framerate-gated there); the options menu hides the slider row when the max is 1x. */
float turok_drawdist_max(void)
{
#ifdef PLATFORM_3DS
    return 1.0f;                              /* 3DS: locked at stock (slider row hidden) */
#else
    return 3.0f;                              /* PC = up to 3x */
#endif
}

/* The native-path mask token string (turok.cfg `native`) for the ONE parser in tgfx_common.c.
 * Deliberately an accessor, not an extern of the buffer: the single-writer/single-reader split keeps
 * the grammar in one place (tgfx_common.c owns it for both the env var and this key). */
const char *turokCfgNativeMask(void) { return g_cfg_native; }

static const char *cfg_path(void)
{
#ifdef PLATFORM_3DS
    return "sdmc:/3ds/turok/turok.cfg";
#else
    const char *e = getenv("TUROK_CFG");
    return (e && *e) ? e : "turok.cfg";
#endif
}

/* Load settings from disk (silent no-op if the file is absent). Call once at startup, before gfx/input init. */
void turokConfigLoad(void)
{
    FILE  *f;
    char   line[160], key[64];
    double val;

#if defined(PLATFORM_PORT) && !defined(PLATFORM_3DS)
    turokBindsSetDefaults();          /* stock scheme first, so cfg `bind_*` lines override + an absent file = defaults */
#endif
#ifdef PLATFORM_PORT
    turokPadSetDefaults();            /* gamepad remap: stock scheme first, so cfg `pad_*` override + absent = defaults */
#endif

    f = fopen(cfg_path(), "r");
    if (!f)
        return;
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r')
            continue;
#if defined(PLATFORM_PORT) && !defined(PLATFORM_3DS)
        /* input binds have STRING values (`bind_fire mouse1`), so handle them before the numeric parse
         * (which would reject the token and skip the line). */
        {   char bkey[64], bval[TUROK_BIND_TOKLEN];
            if (sscanf(line, "%63s %23s", bkey, bval) == 2 && !strncmp(bkey, "bind_", 5)) {
                turokConfigParseBind(bkey, bval);
                continue;
            }
        }
#endif
#ifdef PLATFORM_PORT
        /* gamepad button binds also have STRING values (`pad_fire zr`) — parse before the numeric parse. */
        {   char pkey[64], pval[24];
            if (sscanf(line, "%63s %23s", pkey, pval) == 2 && !strncmp(pkey, "pad_", 4)) {
                turokConfigParsePad(pkey, pval);
                continue;
            }
        }
#endif
        /* GBI-free native mask (`native s1,s2` / `native all`) — a STRING value, so it must be
         * consumed BEFORE the numeric parse below (which would reject it) — same reason as bind_/pad_. */
        {   char nkey[64], nval[64];
            if (sscanf(line, "%63s %63s", nkey, nval) == 2 && !strcmp(nkey, "native")) {
                strncpy(g_cfg_native, nval, sizeof g_cfg_native - 1);
                g_cfg_native[sizeof g_cfg_native - 1] = 0;
                continue;
            }
            /* 3DS-7e (S13) — the tint A/B lever also has a STRING value ("r,g,b,a"), so it is consumed
             * here for the same reason as `native`: the numeric parse below would reject the line. */
            if (!strcmp(nkey, "forcetint")) {
                int i, v[4] = { 0, 0, 0, 0 };
                const char *q = nval;
                for (i = 0; i < 4 && *q; i++) {
                    v[i] = atoi(q);
                    while (*q && *q != ',') q++;
                    if (*q == ',') q++;
                }
                g_cfg_forcetint_rgba[0] = (unsigned char) v[0];
                g_cfg_forcetint_rgba[1] = (unsigned char) v[1];
                g_cfg_forcetint_rgba[2] = (unsigned char) v[2];
                g_cfg_forcetint_rgba[3] = (unsigned char) v[3];
                g_cfg_forcetint = g_cfg_forcetint_rgba[3] ? 1 : 0;
                continue;
            }
        }
        if (sscanf(line, "%63s %lf", key, &val) != 2)
            continue;
        if      (!strcmp(key, "mouse_sensitivity")) g_cfg_mouse_sens   = (float)val;
        else if (!strcmp(key, "mouse_invert"))      g_cfg_mouse_invert = (int)val ? 1 : 0;
        else if (!strcmp(key, "walk_default"))      g_cfg_walk_default = (int)val ? 1 : 0;
        else if (!strcmp(key, "window_width"))      g_cfg_win_w        = (int)val;
        else if (!strcmp(key, "window_height"))     g_cfg_win_h        = (int)val;
        else if (!strcmp(key, "audio_3ds"))         g_cfg_audio_3ds    = (int)val ? 1 : 0;
        else if (!strcmp(key, "music"))             g_cfg_music        = (int)val ? 1 : 0;
        else if (!strcmp(key, "warp"))              g_cfg_warp         = (int)val;
        else if (!strcmp(key, "debug"))             g_cfg_debug        = (int)val ? 1 : 0;
        else if (!strcmp(key, "capture_frame"))     g_cfg_capture_frame = (int)val;
        else if (!strcmp(key, "fakeinput"))        g_cfg_fakeinput    = (int)val;
        else if (!strcmp(key, "forcemap"))         g_cfg_forcemap     = (int)val ? 1 : 0;
        else if (!strcmp(key, "fps"))               g_cfg_fps          = (int)val;
        else if (!strcmp(key, "tick"))              g_cfg_tick         = (int)val;
        else if (!strcmp(key, "realstep"))          g_cfg_realstep     = (int)val;
        else if (!strcmp(key, "bake"))              g_cfg_bake         = (int)val ? 1 : 0;
        else if (!strcmp(key, "bake_textures"))     g_cfg_bake_textures = (int)val ? 1 : 0;
        else if (!strcmp(key, "bake_mesh"))         g_cfg_bake_mesh    = (int)val ? 1 : 0;
        else if (!strcmp(key, "bake_swz"))          g_cfg_bake_swz     = (int)val ? 1 : 0;
        else if (!strcmp(key, "renderstub"))        g_cfg_renderstub   = (int)val ? 1 : 0;
        else if (!strcmp(key, "diagperf"))          g_cfg_diagperf     = (int)val ? 1 : 0;
        else if (!strcmp(key, "synth_unlock_mix")) g_cfg_synth_unlock_mix = (int)val ? 1 : 0;
        else if (!strcmp(key, "audio_voices"))     g_cfg_audio_voices = (int)val ? 1 : 0;
        else if (!strcmp(key, "audio_prof"))       g_cfg_audio_prof   = (int)val ? 1 : 0;
        else if (!strcmp(key, "audio_core1_pct"))  g_cfg_audio_core1_pct = (int)val;
        else if (!strcmp(key, "amix_selftest"))    g_cfg_amix_selftest = (int)val ? 1 : 0;
        else if (!strcmp(key, "nocensus"))          g_cfg_nocensus     = (int)val ? 1 : 0;
#ifdef PLATFORM_3DS
        else if (!strcmp(key, "c3ddiet"))           g_cfg_c3ddiet      = (int)val;   /* parse only: never written back */
#endif
#ifdef TUROK_CMDDUMP
        else if (!strcmp(key, "gpuprobe"))         g_cfg_gpuprobe     = (int)val ? 1 : 0;   /* parse only: never written back */
#endif
        else if (!strcmp(key, "nativedrawprobe"))  g_cfg_nativedrawprobe = (int)val;   /* 0 off / 1 flat / 2 textured */
        else if (!strcmp(key, "natcull"))          g_cfg_natcull      = (int)val;   /* 0 none / 1 back-ccw / 2 back-cw */
        else if (!strcmp(key, "nativemip"))        g_cfg_nativemip    = (int)val ? 1 : 0;  /* 0 single level / 1 chain */
        else if (!strcmp(key, "nativefog"))        g_cfg_nativefog    = (int)val;           /* -1 plan / 0 off / 1 per-vertex / 2 per-draw */
        else if (!strcmp(key, "nativefogpre"))     g_cfg_nativefogpre = (int)val ? 1 : 0;   /* 0 ship / 1 fog on the TEXEL */
        else if (!strcmp(key, "nativefogscale"))   { int s = (int)val; g_cfg_nativefogscale = (s < 0) ? 0 : ((s > 200) ? 200 : s); }
        else if (!strcmp(key, "nativefogwinv"))    g_cfg_nativefogwinv = (int)val ? 1 : 0;  /* 0 ship / 1 reference behind-camera rule */
        else if (!strcmp(key, "nativeuvbias"))     { int s = (int)val; g_cfg_nativeuvbias = (s < -100) ? -100 : ((s > 100) ? 100 : s); }
        else if (!strcmp(key, "nativestagepass"))  g_cfg_nativestagepass = (int)val;         /* 0 off / 1..6 neutralise that TEV stage */
        else if (!strcmp(key, "nativepoint"))     g_cfg_nativepoint    = (int)val ? 1 : 0;  /* iter 181: per-draw sampler filter */
        else if (!strcmp(key, "nativeshade"))      g_cfg_nativeshade  = (int)val ? 1 : 0;   /* 0 computed shade / 1 force shade.rgb = 1 */
        else if (!strcmp(key, "nativeshadeprev"))  g_cfg_nativeshadeprev  = (int)val ? 1 : 0; /* iter 169 */
        else if (!strcmp(key, "nativeaprimshade")) g_cfg_nativeaprimshade = (int)val ? 1 : 0; /* iter 169 */
        else if (!strcmp(key, "nativefogref"))    g_cfg_nativefogref    = (int)val ? 1 : 0; /* iter 173 */
        else if (!strcmp(key, "linlock"))          g_cfg_linlock      = (int)val ? 1 : 0;
        else if (!strcmp(key, "linstress"))        g_cfg_linstress    = (int)val;
        else if (!strcmp(key, "stereo_z"))          g_cfg_stereo_z     = (float)val;
        else if (!strcmp(key, "stereo_w"))          g_cfg_stereo_w     = (float)val;
        else if (!strcmp(key, "stereo_strength"))   g_cfg_stereo_strength = (float)val;
        else if (!strcmp(key, "stereo_swap"))       g_cfg_stereo_swap  = (int)val ? 1 : 0;
        else if (!strcmp(key, "bottom_backlight"))  g_cfg_bottom_backlight = (int)val ? 1 : 0;
        else if (!strcmp(key, "gamepad"))           g_cfg_gamepad      = (int)val ? 1 : 0;
        else if (!strcmp(key, "fullscreen"))        g_cfg_fullscreen   = (int)val ? 1 : 0;
        else if (!strcmp(key, "swap_sticks"))       g_cfg_swap_sticks  = (int)val ? 1 : 0;
        else if (!strcmp(key, "recenter_look"))     g_cfg_recenter_look = (int)val ? 1 : 0;
        else if (!strcmp(key, "invert_look"))       g_cfg_invert_look  = (int)val ? 1 : 0;
        else if (!strcmp(key, "fog"))               g_cfg_fog          = (int)val ? 1 : 0;
        else if (!strcmp(key, "drawdist"))          g_cfg_drawdist     = (float)val;
        else if (!strcmp(key, "widescreen"))        g_cfg_widescreen   = (int)val ? 1 : 0;
        else if (!strcmp(key, "nearclip"))          g_cfg_nearclip     = (float)val;
        else if (!strcmp(key, "memlog"))            g_cfg_memlog       = (int)val ? 1 : 0;
        else if (!strcmp(key, "fogclamp"))          g_cfg_fogclamp     = (int)val;
        else if (!strcmp(key, "natfog"))            g_cfg_natfog       = (int)val;
        else if (!strcmp(key, "mpflip"))            g_cfg_mpflip       = (int)val ? 1 : 0;
    }
    fclose(f);

    /* Clamp the draw distance to the platform ceiling (PC 3x; 3DS 1x). */
    { float mx = turok_drawdist_max();
      if (g_cfg_drawdist > mx)   g_cfg_drawdist = mx;
      if (g_cfg_drawdist < 1.0f) g_cfg_drawdist = 1.0f; }

    /* Clamp the near clip to a sane range (0.5..16). 16 = stock; below ~0.5 risks close-up z precision. */
    if (g_cfg_nearclip > 16.0f) g_cfg_nearclip = 16.0f;
    if (g_cfg_nearclip < 0.5f)  g_cfg_nearclip = 0.5f;

    /* Clamp the fog stage cap to 0..6. 0 = no TEV fog at all (all FogLut); 6 = stock. */
    if (g_cfg_fogclamp > 6) g_cfg_fogclamp = 6;
    if (g_cfg_fogclamp < 0) g_cfg_fogclamp = 0;
    if (g_cfg_natfog < 0) g_cfg_natfog = 0;
    if (g_cfg_natfog > 2) g_cfg_natfog = 2;

    g_turok_walk_mode = g_cfg_walk_default;   /* seed the run/walk toggle from the saved default */
    fprintf(stderr, "[config] loaded '%s' (sens=%.2f invert=%d walk=%d win=%dx%d)\n",
            cfg_path(), g_cfg_mouse_sens, g_cfg_mouse_invert, g_cfg_walk_default, g_cfg_win_w, g_cfg_win_h);
#if defined(PLATFORM_PORT) && !defined(PLATFORM_3DS)
    fprintf(stderr, "[input] %d binds active, fire=%s forward=%s jump=%s\n",
            (int)BIND_MAX, g_cfg_bind[BIND_FIRE][0], g_cfg_bind[BIND_FORWARD][0], g_cfg_bind[BIND_JUMP][0]);
#endif

}

/* Write the current settings back to disk (called by the options menu when a setting changes).
 * ★ Emits EVERY supported key — a partial rewrite (the old 5-key version) would DELETE the user's hand-edited
 * drawdist/widescreen/nearclip/fullscreen/etc. lines, since fopen("w") truncates the whole file. */
void turokConfigSave(void)
{
    FILE *f = fopen(cfg_path(), "w");
    if (!f) {
        fprintf(stderr, "[config] could not write '%s'\n", cfg_path());
        return;
    }
    fprintf(f, "# Turok PC settings — edit by hand or via the in-game options menu\n");
    fprintf(f, "mouse_sensitivity %.2f\n", g_cfg_mouse_sens);
    fprintf(f, "mouse_invert %d\n",        g_cfg_mouse_invert);
    fprintf(f, "walk_default %d\n",        g_cfg_walk_default);
    fprintf(f, "window_width %d\n",        g_cfg_win_w);
    fprintf(f, "window_height %d\n",       g_cfg_win_h);
    fprintf(f, "fullscreen %d\n",          g_cfg_fullscreen);
    fprintf(f, "swap_sticks %d\n",         g_cfg_swap_sticks);
    fprintf(f, "recenter_look %d\n",       g_cfg_recenter_look);
    fprintf(f, "invert_look %d\n",         g_cfg_invert_look);
    fprintf(f, "audio_3ds %d\n",           g_cfg_audio_3ds);
    fprintf(f, "music %d\n",               g_cfg_music);
    fprintf(f, "warp %d\n",                g_cfg_warp);
    fprintf(f, "debug %d\n",               g_cfg_debug);
    fprintf(f, "capture_frame %d\n",      g_cfg_capture_frame);
    fprintf(f, "fakeinput %d\n",          g_cfg_fakeinput);
    fprintf(f, "forcemap %d\n",           g_cfg_forcemap);
    fprintf(f, "fps %d\n",                 g_cfg_fps);
    fprintf(f, "tick %d\n",                g_cfg_tick);
    fprintf(f, "bake %d\n",                g_cfg_bake);
    fprintf(f, "bake_textures %d\n",       g_cfg_bake_textures);
    fprintf(f, "bake_mesh %d\n",           g_cfg_bake_mesh);
    fprintf(f, "bake_swz %d\n",            g_cfg_bake_swz);
    fprintf(f, "renderstub %d\n",          g_cfg_renderstub);
    fprintf(f, "diagperf %d\n",            g_cfg_diagperf);
    fprintf(f, "synth_unlock_mix %d\n",  g_cfg_synth_unlock_mix);
    fprintf(f, "audio_voices %d\n",      g_cfg_audio_voices);
    fprintf(f, "audio_prof %d\n",        g_cfg_audio_prof);
    fprintf(f, "audio_core1_pct %d\n",   g_cfg_audio_core1_pct);
    fprintf(f, "nocensus %d\n",            g_cfg_nocensus);
    fprintf(f, "nativedrawprobe %d\n",     g_cfg_nativedrawprobe);
    fprintf(f, "natcull %d\n",             g_cfg_natcull);
    fprintf(f, "nativemip %d\n",           g_cfg_nativemip);
    fprintf(f, "nativefog %d\n",           g_cfg_nativefog);
    fprintf(f, "nativefogpre %d\n",        g_cfg_nativefogpre);
    fprintf(f, "nativefogscale %d\n",      g_cfg_nativefogscale);
    fprintf(f, "nativefogwinv %d\n",       g_cfg_nativefogwinv);
    fprintf(f, "nativeuvbias %d\n",        g_cfg_nativeuvbias);
    fprintf(f, "nativestagepass %d\n",     g_cfg_nativestagepass);
    fprintf(f, "nativepoint %d\n",         g_cfg_nativepoint);
    fprintf(f, "nativeshade %d\n",        g_cfg_nativeshade);
    fprintf(f, "nativeshadeprev %d\n",    g_cfg_nativeshadeprev);
    fprintf(f, "nativeaprimshade %d\n",   g_cfg_nativeaprimshade);
    fprintf(f, "nativefogref %d\n",       g_cfg_nativefogref);
    fprintf(f, "linlock %d\n",           g_cfg_linlock);
    fprintf(f, "linstress %d\n",         g_cfg_linstress);
    fprintf(f, "stereo_z %.4f\n",          g_cfg_stereo_z);
    fprintf(f, "stereo_w %.4f\n",          g_cfg_stereo_w);
    fprintf(f, "stereo_strength %.4f\n",   g_cfg_stereo_strength);
    fprintf(f, "stereo_swap %d\n",         g_cfg_stereo_swap);
    fprintf(f, "bottom_backlight %d\n",    g_cfg_bottom_backlight);
    fprintf(f, "gamepad %d\n",             g_cfg_gamepad);
    fprintf(f, "fog %d\n",                 g_cfg_fog);
    fprintf(f, "drawdist %.4f\n",          g_cfg_drawdist);
    fprintf(f, "widescreen %d\n",          g_cfg_widescreen);
    fprintf(f, "nearclip %.4f\n",          g_cfg_nearclip);
    fprintf(f, "memlog %d\n",              g_cfg_memlog);
    fprintf(f, "fogclamp %d\n",            g_cfg_fogclamp);
    fprintf(f, "natfog %d\n",              g_cfg_natfog);
    fprintf(f, "mpflip %d\n",                g_cfg_mpflip);
    fprintf(f, "native %s\n",              g_cfg_native);
#if defined(PLATFORM_PORT) && !defined(PLATFORM_3DS)
    {   int i;
        fprintf(f, "# input bindings — key:<sdl name>, mouse1..5, wheelup/wheeldown, none\n");
        for (i = 0; i < N_BIND_KEYS; i++) {
            fprintf(f, "bind_%s %s\n",  s_bind_keys[i].name, g_cfg_bind[s_bind_keys[i].action][0]);
            fprintf(f, "bind_%s2 %s\n", s_bind_keys[i].name, g_cfg_bind[s_bind_keys[i].action][1]);
        }
    }
#endif
#ifdef PLATFORM_PORT
    {   int i;
        fprintf(f, "# gamepad button binds — a b x y l r zl zr start select dup ddown dleft dright none\n");
        for (i = 0; i < PADACT_MAX; i++) {
            int b = g_cfg_padbind[i];
            if (b < 0 || b >= PADBTN_MAX) b = PADBTN_NONE;
            fprintf(f, "pad_%s %s\n", s_padact[i].key, s_padbtn_token[b]);
        }
    }
#endif
    fclose(f);
    fprintf(stderr, "[config] saved '%s' (win=%dx%d fullscreen=%d drawdist=%.2f)\n",
            cfg_path(), g_cfg_win_w, g_cfg_win_h, g_cfg_fullscreen, g_cfg_drawdist);
}
