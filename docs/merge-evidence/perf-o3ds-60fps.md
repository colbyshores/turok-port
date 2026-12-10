# Merge evidence: perf/o3ds-60fps into master (d22efb3)

Final code tip: **34820b6**. The commits after it change only this file. Every claim below is about that tip
unless its heading names another build; older rounds of this document are kept verbatim in the
"Appendix: Superseded" at the end and are history, not current state.

Scope of "unchanged" / "identical" for the default build: identical on the PC default build; the 3DS has a
documented realstep deviation (owner decision 2026-12-09, section 4).

Owner decisions on 2026-12-09: realstep is kept (game time stays wall-clock under load; section 4); the
harness markers stay on master as compiled-out one-line markers, Option A, accepted by the owner with
"we can do that so long as it can be done in a very clean way" (section 7).

## 1. Status at the final tip

| area | evidence at 34820b6 | how |
|---|---|---|
| default build behaviour | host goldens 16/16 byte-identical to d22efb3; default audio 10/10 WAVs byte-identical to d22efb3 | executed on the host (sections 2, 5) |
| object-level change | `verify_identical d22efb3`: every differing object explained; marker-only isolation (eb61f35 vs 082727e) IDENTICAL on 3DS and host | executed (section 2; appendix) |
| ARM11 alignment | all 21 `turok_memcpy_unaligned` sites single `ldr`/`str` on the byte-parsed side; full-body triage of 112 accesses; the release artifacts run the gate | disassembly of a fresh build, `check_unaligned_stores` PASS (sections 2, 3) |
| realstep | `test_realstep` PASS at every `CALC_FRAMERATE` minimum, six mutations fail; host game/wall measurements; regeneration and respawn at the 3DS default pacing style | executed on the host (section 4) |
| voice pack and voice mode | `test_voicepack` PASS (malformed packs, real pack, decoder overflow, loop passes) | executed on the host (section 5) |
| libaudio heap | host 282928 / 299008 (headroom 16080); 3DS the same, computed statically | measured (host), computed (3DS) (section 5) |
| renderer latent fixes | matreg index bound, `tgfx_tex_create` NULL-texel miss, citro3d pin | source + release-gate check (section 6) |
| hardware | appliance soaks on earlier tips (v4 on dba4306; 486c6fe and 2e7e051, code = 2be6562 / 50d56d0) | Old 3DS appliance (section 8); the fps 30 / tick 0 soak of the final tip is in 8.0 |

## 2. Gate outputs at 34820b6

Fresh 3DS build `make -f Makefile.3ds BUILD=/tmp/kilo/b3ds_rc all` and host build `GFX=egl
TUROK_OUT=/tmp/kilo/out_rc tools/build_port.sh` of 34820b6; literal stdout.

### tools/test_realstep.sh

```
min2 uneven 2,2,6,2,8,2                      @60Hz  presents=6   wall=  22.00 game=   22 (game/wall 1.000)  max frame_increment 2.00
min2 uneven 2,2,6,2,8,2                      @50Hz  presents=6   wall=  22.00 game=   22 (game/wall 1.000)  max frame_increment 2.40
min2 sustained 6,6,6,6                       @60Hz  presents=8   wall=  48.00 game=   48 (game/wall 1.000)  max frame_increment 1.50
min2 sustained 6,6,6,6                       @50Hz  presents=8   wall=  48.00 game=   48 (game/wall 1.000)  max frame_increment 1.80
min2 12-field hitch 2,2,12,2,2               @60Hz  presents=5   wall=  20.00 game=   10 (game/wall 0.500)  max frame_increment 0.50
min2 12-field hitch 2,2,12,2,2               @50Hz  presents=5   wall=  20.00 game=   10 (game/wall 0.500)  max frame_increment 0.60
min2 1 s hitch (60 fields)                   @60Hz  presents=5   wall=  68.00 game=   10 (game/wall 0.147)  max frame_increment 0.50
min2 1 s hitch (60 fields)                   @50Hz  presents=5   wall=  68.00 game=   10 (game/wall 0.147)  max frame_increment 0.60
min2 cap edge 8,9,8                          @60Hz  presents=3   wall=  25.00 game=   18 (game/wall 0.720)  max frame_increment 2.00
min2 cap edge 8,9,8                          @50Hz  presents=3   wall=  25.00 game=   18 (game/wall 0.720)  max frame_increment 2.40
min2 jitter 2.0-7.5 x600                     @60Hz  presents=600 wall=2864.91 game= 2864 (game/wall 1.000)  max frame_increment 2.00
min2 jitter 2.0-7.5 x600                     @50Hz  presents=600 wall=2864.91 game= 2864 (game/wall 1.000)  max frame_increment 2.40
min2 alternating 1.98/2.02 x600              @60Hz  presents=600 wall=1200.00 game= 1200 (game/wall 1.000)  max frame_increment 0.50
min2 alternating 1.98/2.02 x600              @50Hz  presents=600 wall=1200.00 game= 1200 (game/wall 1.000)  max frame_increment 0.60
min2 alternating 1.5/3.0 x600                @60Hz  presents=600 wall=1350.00 game= 1350 (game/wall 1.000)  max frame_increment 0.75
min2 alternating 1.5/3.0 x600                @50Hz  presents=600 wall=1350.00 game= 1350 (game/wall 1.000)  max frame_increment 0.90
min2 vsync 30, timestamp jitter +-0.1 x600   @60Hz  presents=600 wall=1200.08 game= 1200 (game/wall 1.000)  max frame_increment 0.50
min2 vsync 30, timestamp jitter +-0.1 x600   @50Hz  presents=600 wall=1200.08 game= 1200 (game/wall 1.000)  max frame_increment 0.60
min2 bursts 0.5,0.5,5 x600                   @60Hz  presents=600 wall=1200.00 game= 1200 (game/wall 1.000)  max frame_increment 0.50
min2 bursts 0.5,0.5,5 x600                   @50Hz  presents=600 wall=1200.00 game= 1200 (game/wall 1.000)  max frame_increment 0.60
min2 1-field presents, logic each FLOOR      @60Hz  presents=6   wall=   6.00 game=   12 (game/wall 2.000)  max frame_increment 0.50
min2 1-field presents, logic each FLOOR      @50Hz  presents=6   wall=   6.00 game=   12 (game/wall 2.000)  max frame_increment 0.60
min2 fps60 tick30 1-field presents x600      @60Hz  presents=600 wall= 600.00 game=  600 (game/wall 1.000)  max frame_increment 0.50
min2 fps60 tick30 1-field presents x600      @50Hz  presents=600 wall= 600.00 game=  600 (game/wall 1.000)  max frame_increment 0.60
min2 fps60 tick30 timestamp jitter +-0.05    @60Hz  presents=600 wall= 599.96 game=  600 (game/wall 1.000)  max frame_increment 0.50
min2 fps60 tick30 timestamp jitter +-0.05    @50Hz  presents=600 wall= 599.96 game=  600 (game/wall 1.000)  max frame_increment 0.60
min1 front-end fps 60 x600                   @60Hz  presents=600 wall= 600.00 game=  600 (game/wall 1.000)  max frame_increment 0.25
min1 front-end fps 60 x600                   @50Hz  presents=600 wall= 600.00 game=  600 (game/wall 1.000)  max frame_increment 0.30
min1 front-end fps 30 x600                   @60Hz  presents=600 wall=1200.00 game= 1200 (game/wall 1.000)  max frame_increment 0.50
min1 front-end fps 30 x600                   @50Hz  presents=600 wall=1200.00 game= 1200 (game/wall 1.000)  max frame_increment 0.60
min1 alternating 0.98/1.02 x600              @60Hz  presents=600 wall= 600.00 game=  600 (game/wall 1.000)  max frame_increment 0.25
min1 alternating 0.98/1.02 x600              @50Hz  presents=600 wall= 600.00 game=  600 (game/wall 1.000)  max frame_increment 0.30
min1 jitter 1.0-5.0 x600                     @60Hz  presents=600 wall=1799.89 game= 1799 (game/wall 1.000)  max frame_increment 1.25
min1 jitter 1.0-5.0 x600                     @50Hz  presents=600 wall=1799.89 game= 1799 (game/wall 1.000)  max frame_increment 1.50
min1 12-field hitch 1,1,12,1,1               @60Hz  presents=5   wall=  16.00 game=    6 (game/wall 0.375)  max frame_increment 0.50
min1 12-field hitch 1,1,12,1,1               @50Hz  presents=5   wall=  16.00 game=    6 (game/wall 0.375)  max frame_increment 0.60
min1 half-field presents (fps 120) FLOOR     @60Hz  presents=6   wall=   3.00 game=    6 (game/wall 2.000)  max frame_increment 0.25
min1 half-field presents (fps 120) FLOOR     @50Hz  presents=6   wall=   3.00 game=    6 (game/wall 2.000)  max frame_increment 0.30
min3 jitter 3.0-7.5 x600                     @60Hz  presents=600 wall=3158.75 game= 3158 (game/wall 1.000)  max frame_increment 2.00
min3 jitter 3.0-7.5 x600                     @50Hz  presents=600 wall=3158.75 game= 3158 (game/wall 1.000)  max frame_increment 2.40
min3 sustained 3                             @60Hz  presents=6   wall=  18.00 game=   18 (game/wall 1.000)  max frame_increment 0.75
min3 sustained 3                             @50Hz  presents=6   wall=  18.00 game=   18 (game/wall 1.000)  max frame_increment 0.90
min3 2-field presents (fps 30) FLOOR         @60Hz  presents=6   wall=  12.00 game=   18 (game/wall 1.500)  max frame_increment 0.75
min3 2-field presents (fps 30) FLOOR         @50Hz  presents=6   wall=  12.00 game=   18 (game/wall 1.500)  max frame_increment 0.90
min4 jitter 4.0-7.5 x600                     @60Hz  presents=600 wall=3463.73 game= 3463 (game/wall 1.000)  max frame_increment 2.00
min4 jitter 4.0-7.5 x600                     @50Hz  presents=600 wall=3463.73 game= 3463 (game/wall 1.000)  max frame_increment 2.40
min4 uneven 4,5,6,4                          @60Hz  presents=4   wall=  19.00 game=   19 (game/wall 1.000)  max frame_increment 1.50
min4 uneven 4,5,6,4                          @50Hz  presents=4   wall=  19.00 game=   19 (game/wall 1.000)  max frame_increment 1.80
min4 2-field presents (fps 30) FLOOR         @60Hz  presents=6   wall=  12.00 game=   24 (game/wall 2.000)  max frame_increment 1.00
min4 2-field presents (fps 30) FLOOR         @50Hz  presents=6   wall=  12.00 game=   24 (game/wall 2.000)  max frame_increment 1.20
test_realstep: PASS
(exit 0)
```

Mutations of `turok_realstep_fields`, each must fail: offer floored at 2 (8 FAIL lines), no debt (2), clamp a
9+ field gap to 8 instead of a hitch (8), drop the carry (22), unclamped debt (6), ignore the consumed
fields (48).

### tools/test_voicepack.sh /tmp/kilo/ahw_vp/voices.pak

```
ok   well-formed synthetic pack                     rc=0 (want 0)
ok   wrap: count 0xFFFFFFF3, dataBytes 0            rc=-4 (want -4)
ok   wrap: part count 0xFFFFFFFF > nsamples         rc=-4 (want -4)
ok   part count disagrees with nsamples             rc=-4 (want -4)
ok   loop part count disagrees with loop            rc=-4 (want -4)
ok   nparts disagrees with loop                     rc=-4 (want -4)
ok   zero bytes: empty sample                       rc=-4 (want -4)
ok   zero bytes: 100 samples, dataBytes 0           rc=-4 (want -4)
ok   offset past end: at the end of the file        rc=-4 (want -4)
ok   offset past end: last sample overruns by 8     rc=-4 (want -4)
ok   offset past end: offset + bytes wraps uint32   rc=-4 (want -4)
ok   offset inside the index                        rc=-4 (want -4)
ok   overlapping: two samples share data            rc=-4 (want -4)
ok   overlapping: by one frame                      rc=-4 (want -4)
ok   truncated header (31 bytes)                    rc=-1 (want -1)
ok   truncated index                                rc=-2 (want -2)
ok   truncated data (one byte short)                rc=-4 (want -4)
ok   wrong version                                  rc=-1 (want -1)
ok   header dataOffset not after the index          rc=-2 (want -2)
ok   header totalSamples mismatch                   rc=-4 (want -4)
ok   index out of order                             rc=-3 (want -3)
ok   loopStart + 16 wraps: still a whole sample     rc=0 (want 0)
ok   frame predictor 8 (past coefs[16])             rc=-4 (want -4)
ok   last frame predictor 15                        rc=-4 (want -4)
ok   frame predictor 7 (valid)                      rc=0 (want 0)
ok   decode with int16-extreme coefficients and history: no overflow, clamped
ok   loop passes: n=100 loop [0,0) count 0 -> passes 1, 3DS buffers 1 (1 parts)
ok   loop passes: n=300 loop [0,200) count 4294967295 -> passes 0, 3DS buffers 1 (1 parts)
ok   loop passes: n=300 loop [0,200) count 1 -> passes 2, 3DS buffers 2 (2 parts)
ok   loop passes: n=300 loop [50,200) count 3 -> passes 4, 3DS buffers 4 (3 parts)
ok   loop passes: n=300 loop [0,200) count 100 -> passes 101, 3DS buffers 7 (2 parts)
ok   loop passes: n=300 loop [50,200) count 100 -> passes 101, 3DS buffers 6 (3 parts)
ok   loop passes: n=200 loop [0,200) count 4294967294 -> passes 4294967295, 3DS buffers 8 (1 parts)
ok   real pack /tmp/kilo/ahw_vp/voices.pak: 243 samples, 1421448 bytes, rc=0
ok   real pack decode: 2445194 samples, 0 differ from the 32-bit formula
ok   real pack minus its last byte                    rc=-4 (want -4)
test_voicepack: PASS
(exit 0)
```

### tools/check_unaligned_stores.sh /tmp/kilo/b3ds_rc

```
ok    src/PR/tengine/geometry.c:2837 (CGeometry__MorphInc, dest buffer): 2 insns, mem ops: 1 str 
ok    src/PR/tengine/geometry.c:2909 (CGeometry__Morph, dest buffer): 3 insns, mem ops: 1 str 
ok    body CGeometry__Morph: 0 non-sp accesses, all triaged (fingerprint da39a3ee5e)
ok    body CGeometry__MorphInc: 0 non-sp accesses, all triaged (fingerprint da39a3ee5e)
ok    src/PR/tengine/map.c:133 (DoRevealMap, dest named): 6 insns, mem ops: 4 ldr 1 stmia 
ok    src/PR/tengine/map.c:134 (DoRevealMap, dest named): 5 insns, mem ops: 4 ldr 1 stmia 
ok    src/PR/tengine/map.c:135 (DoRevealMap, dest named): 5 insns, mem ops: 4 ldr 1 stmia 
ok    src/PR/tengine/map.c:708 (DoDrawMap, dest named): 6 insns, mem ops: 4 ldr 1 stmia 
ok    src/PR/tengine/map.c:730 (DoDrawMap, dest named): 8 insns, mem ops: 4 ldr 1 stmia 2 vldr 
ok    src/PR/tengine/map.c:805 (DoDrawMap, dest named): 9 insns, mem ops: 4 ldr 1 stmia 3 vldr 
ok    src/PR/tengine/map.c:806 (DoDrawMap, dest named): 5 insns, mem ops: 3 ldr 1 stmia 
ok    body DoDrawMap.part.0.isra.0: 11 non-sp accesses, all triaged (fingerprint 18b4876dbe)
ok    body DoRevealMap: 1 non-sp accesses, all triaged (fingerprint 9e329ac751)
ok    src/PR/tengine/romstruc.c:663 (CGameRegion__GetGroundNormal, dest named): 6 insns, mem ops: 3 ldr 1 stmia 1 str 
ok    src/PR/tengine/romstruc.c:664 (CGameRegion__GetGroundNormal, dest named): 5 insns, mem ops: 3 ldr 1 stmia 
ok    src/PR/tengine/romstruc.c:665 (CGameRegion__GetGroundNormal, dest named): 6 insns, mem ops: 3 ldr 1 stmia 
ok    src/PR/tengine/romstruc.c:749 (CGameRegion__GetGroundHeight, dest named): 5 insns, mem ops: 3 ldr 1 stmia 
ok    src/PR/tengine/romstruc.c:894 (CGameRegion__GetGroundIntersection, dest named): 6 insns, mem ops: 4 ldrne 1 stmiane 
ok    src/PR/tengine/romstruc.c:3212 (CGameObjectInstance__CalculateOrientationMatrix, dest named): 9 insns, mem ops: 6 ldr 2 stmia 
ok    body CGameObjectInstance__CalculateOrientationMatrix: 33 non-sp accesses, all triaged (fingerprint 5cf59f6aae)
ok    body CGameRegion__GetGroundHeight: 0 non-sp accesses, all triaged (fingerprint da39a3ee5e)
ok    body CGameRegion__GetGroundIntersection: 2 non-sp accesses, all triaged (fingerprint aba2afa5c7)
ok    body CGameRegion__GetGroundNormal: 2 non-sp accesses, all triaged (fingerprint 31eca78eec)
ok    src/PR/tengine/scene.c:516 (CScene__WarpPointsReceived, dest buffer): 15 insns, mem ops: 5 ldr 5 str 
ok    body CScene__WarpPointsReceived: 4 non-sp accesses, all triaged (fingerprint adc8f8f4cd)
ok    src/PR/tengine/unicol.c:720 (CCollide__IntersectCylinder, dest named): 7 insns, mem ops: 3 ldr 1 stmia 2 vldr 
ok    body CCollide__IntersectCylinder: 11 non-sp accesses, all triaged (fingerprint d8cc1fa917)
ok    src/PR/tengine/wallcoll.c:30 (CLine__Construct, dest buffer): 3 insns, mem ops: 3 str 
ok    src/PR/tengine/wallcoll.c:31 (CLine__Construct, dest buffer): 6 insns, mem ops: 3 ldr 3 str 
ok    body CLine__Construct: 6 non-sp accesses, all triaged (fingerprint 0b8a1c6329)
ok    src/PR/tengine/wradcol.c:77 (CWallRadiusCollision2__Recurse, dest named): 5 insns, mem ops: 3 ldr 1 stmia 
ok    src/PR/tengine/wradcol.c:78 (CWallRadiusCollision2__Recurse, dest named): 4 insns, mem ops: 3 ldr 1 stmia 
ok    body CWallRadiusCollision2__Recurse: 42 non-sp accesses, all triaged (fingerprint 6ea065b87a)
check_unaligned_stores: PASS
(exit 0)
```

### tools/check_hwi_sites.sh

```
check_hwi_sites: PASS - 96 marker lines in 12 files (ceiling 96); TUROK_HW_HARNESS only in port/include/turok_hwinstr.h
(exit 0)
```

### tools/pristine_census.sh (last lines)

```
TOTAL                        618  215006  33784   967   156   63   190   296

WITHIN BUDGET
(exit 0)
```

### tools/gbi_census.sh, tools/check_no_fast3d.sh

```
$ tools/gbi_census.sh | tail -2
TUROK_GBI_DL=0: 0 file(s) still emit GBI commands; 0 command(s) total
CLEAN: no game TU emits a GBI command in the native build
(exit 0)
$ NM=.../arm-none-eabi-nm tools/check_no_fast3d.sh /tmp/kilo/b3ds_rc/turok.elf | tail -2
     ok   turok_gfx_viewport_rect
check_no_fast3d: PASS — no rasteriser linked; residue matches the 12-function contract
(exit 0)
```

### CONFIGS="3ds host" tools/verify_identical.sh d22efb3 (work tree = 34820b6)

`VERIFY_DIR=/tmp/kilo/verify_tip_d22` (both sides built with this tree's Makefile.3ds and build_port.sh, since
d22efb3 predates the `VERIFY_CFLAGS` hook):

```
DIFFERS    3ds  objects: ./port/fast3d/gfx_citro3d.cpp.o ./port/src/audio_3ds.c.o ./port/src/config.c.o ./port/src/os_shim.c.o ./port/src/tgfx_c3d.c.o ./port/src/tgfx_common.c.o ./port/src/turok_audiobank.c.o ./shaders/tgfx_native_shbin.o ./src/PR/tengine/ai.c.o ./src/PR/tengine/audio.c.o ./src/PR/tengine/audiomgr.c.o ./src/PR/tengine/cart.c.o ./src/PR/tengine/geometry.c.o ./src/PR/tengine/map.c.o ./src/PR/tengine/onscrn.c.o ./src/PR/tengine/romstruc.c.o ./src/PR/tengine/scene.c.o ./src/PR/tengine/tengine.c.o ./src/PR/tengine/textload.c.o ./src/PR/tengine/unicol.c.o ./src/PR/tengine/wallcoll.c.o ./src/PR/tengine/wradcol.c.o ./turoksnd/abi/auxbus.c.o ./turoksnd/abi/env.c.o ./turoksnd/abi/mainbus.c.o ./turoksnd/abi/synallocvoice.c.o ./turoksnd/abi/synfreevoice.c.o ./turoksnd/abi/synsetfxmix.c.o ./turoksnd/abi/synsetpan.c.o ./turoksnd/abi/synsetpitch.c.o ./turoksnd/abi/synsetvol.c.o ./turoksnd/abi/synstartvoice.c.o ./turoksnd/abi/synstartvoiceparam.c.o ./turoksnd/abi/synstopvoice.c.o ./turoksnd/abi/synthesizer.c.o  linked:DIFF
           only in work: ./port/src/turok_env.c.o ./port/src/turok_voice.c.o ./port/src/turok_voicestats.c.o ./port/src/turok_wavedump.c.o ./port/src/voice_3ds.c.o ./port/src/voice_soft.c.o 
NOTE      host: no longer a strong global symbol: gfx_opengl_dump_state _Z27gfx_opengl_copy_framebufferiiiibb _Z28gfx_opengl_select_texture_fbi _Z28gfx_opengl_set_mipmap_filter19MipmapFilteringMode _Z29gfx_opengl_get_texture_filterv _Z29gfx_opengl_set_texture_filter13FilteringMode _Z36gfx_opengl_resolve_msaa_color_bufferii _Z37gfx_opengl_get_framebuffer_texture_idi 
DIFFERS    host  objects: ./ai.o ./audiomgr.o ./audio.o ./cart.o ./f3d_gfx_opengl.o ./geometry.o ./map.o ./onscrn.o ./port_audio.o ./port_config.o ./port_os_shim.o ./port_tgfx_common.o ./port_tgfx_gl.o ./port_turok_amixer.o ./port_turok_audiobank.o ./port_turok_main.o ./romstruc.o ./scene.o ./tengine.o ./textload.o ./tsnd_auxbus.o ./tsnd_env.o ./tsnd_load.o ./tsnd_mainbus.o ./tsnd_synallocvoice.o ./tsnd_synfreevoice.o ./tsnd_synsetfxmix.o ./tsnd_synsetpan.o ./tsnd_synsetpitch.o ./tsnd_synsetvol.o ./tsnd_synstartvoice.o ./tsnd_synstartvoiceparam.o ./tsnd_synstopvoice.o ./tsnd_synthesizer.o ./unicol.o ./wallcoll.o ./wradcol.o  linked:DIFF
           only in work: ./port_turok_env.o ./port_turok_voice.o ./port_turok_voicestats.o ./port_turok_wavedump.o ./port_voice_3ds.o ./port_voice_soft.o 
(exit 1: objects differ, as expected for a feature range)
```

Every differing object, by cause (commits in d22efb3..34820b6 touching its source or a header it uses; for the
3DS objects of unchanged files the differing sections were listed with objdump):

| objects (3ds / host) | cause |
|---|---|
| map, unicol, wallcoll, wradcol (both) | no source change: `turok_align.h` constant-size `turok_memcpy_unaligned` is now an inline `__builtin_memcpy` (5f9d0b5) instead of the noinline byte loop; on the 3DS only the call-site functions and the dropped out-of-line copy differ (map: DoDrawMap, DoRevealMap; unicol: CCollide__IntersectCylinder; wallcoll: CLine__Construct; wradcol: CWallRadiusCollision2__Recurse) |
| scene (both) | the same (CScene__WarpPointsReceived); HWI markers compile to nothing |
| romstruc (both) | the same (the 4 call-site functions); host also the DETTICK state hash (43880e4, host only) |
| geometry (both) | the same (CGeometry__Morph, MorphInc) plus the divisor-1 texture-animation shortcut in CGeometry__DrawSection (07e8fc5) |
| tengine (both) | realstep step accounting in CEngineApp__PrepareFrame and UpdateGAME (0a466a2) |
| ai (both) | debug env switches through the env table (13815ef; 3DS: AI_Advance) |
| cart (both) | CCartCache__ResetAge head early-out (6c81990) |
| textload (both) | texture identity cache (6dcbf67, c75810a), residency class (eb16676), re-upload throttle (29d80f0) |
| onscrn (both) | HUD cache (407c80e), font cache (c8f31e9), HUD registry fixes (777bcd2, e118e67), env table (13815ef) |
| audio, audiomgr (both) | voice-mode setup (ca2cf70, 13c2b14, 0e65ea3, d3779f0); audio.c also the voice-slot static assert (e3dcc2e, no code) |
| turoksnd/abi env, auxbus, mainbus, synthesizer (both); load (host) | voice mode, gated `TUROK_VOICES` (13c2b14, 0e65ea3, acf8cf8); the maxPVoices clamp in alSynNew (e3dcc2e); load.c host-only voice statistics |
| turoksnd/abi synallocvoice, synfreevoice, synsetfxmix, synsetpan, synsetpitch, synsetvol, synstartvoice, synstartvoiceparam, synstopvoice (both) | no source change: `ALEnvMixer` grew by the voice-mode fields, so `PVoice` member offsets past `envmixer` moved |
| os_shim (both) | realstep (1594a35 ... 0a466a2), tick/render, voice-miss report (2f6ad01) |
| config (both) | cfg keys realstep, audio_voices, VBO retain (1594a35, 13c2b14, a94c08e, 3cb41dd) |
| 3ds: gfx_citro3d, tgfx_c3d, tgfx_common, shaders/tgfx_native_shbin | renderer items (VBO retain, right-eye replay, texture residency LRU, OWNER-O1, matreg bound 515ffeb, `tgfx_tex_create` NULL-texel miss c8392e2, per-eye clip delta in the shader 6ca93d4) |
| 3ds: audio_3ds, turok_audiobank | ndsp voice backend (0e65ea3), voice-miss report (2f6ad01) |
| host: f3d_gfx_opengl, port_tgfx_gl | GL split and entry-point trim (b0e5b05, ac46bc7, 478f85f); the 8 symbols in the NOTE are the trimmed entry points |
| host: port_audio, port_turok_amixer, port_turok_main, port_tgfx_common, port_turok_audiobank, port_config | audio A/B lockstep and env table (cd17e4f, 9cf35d5), voice mode (13c2b14), ownership ledger (c040bac) |
| only in work: turok_env, turok_voice, turok_voicestats, turok_wavedump, voice_3ds, voice_soft | new files: env table, voice interface and backends (validator 2f76e0e/1663b52/8ab8f85, miss report 2f6ad01, finite-loop passes 34820b6), host-only instruments |

The marker-only isolation (`tools/verify_identical.sh 082727e` run from a checkout of eb61f35, the commit that
made the harness call sites one-line markers) is IDENTICAL on both configurations (appendix, "Gate outputs
at 2be6562").

### Host goldens, d22efb3 vs 34820b6

16 scenes, `tools/golden_capture.sh --no-build` (`TUROK_TICK_FPS=0 TUROK_FPS=0`, so render-only frames and
realstep are not exercised; realstep is off on the PC by default), `cmp`; scene, sha1 (first 12) base, head:

```
fx6000.png     3e550a952d3b 3e550a952d3b IDENTICAL
fxglare.png    a6c30f7801e7 a6c30f7801e7 IDENTICAL
fxtocolor.png  34d970649240 34d970649240 IDENTICAL
fxtotrans.png  f310ba6e2624 f310ba6e2624 IDENTICAL
map.png        240f7efb14d8 240f7efb14d8 IDENTICAL
particles.png  c180797ca65c c180797ca65c IDENTICAL
pause.png      03d13c249d8c 03d13c249d8c IDENTICAL
pflame.png     78dcad7f41bf 78dcad7f41bf IDENTICAL
sun.png        443301a67cf4 443301a67cf4 IDENTICAL
tint.png       0a4266ee841c 0a4266ee841c IDENTICAL
title.png      62040f66ff7a 62040f66ff7a IDENTICAL
w0-nohud.png   ef07a2030de5 ef07a2030de5 IDENTICAL
w0.png         2bd21240b4b4 2bd21240b4b4 IDENTICAL
w2000.png      aaa4baf63136 aaa4baf63136 IDENTICAL
w6000.png      bcf8fcfa7bfb bcf8fcfa7bfb IDENTICAL
w8000.png      8716f863e295 8716f863e295 IDENTICAL
16/16 IDENTICAL
```

## 3. ARM11 alignment

The constant-size `turok_memcpy_unaligned` is an inline `__builtin_memcpy` (5f9d0b5); it is safe only
because GCC lowers it to single `ldr`/`str` on the byte-parsed side. `tools/check_unaligned_stores.sh`
proves that per build: every call site (found in the source, matched to its function through
`objdump --inlines`), plus a full-body scan of every call-site function (section 3.2). The release
artifacts depend on it (24bf66d: the CIA and the release 3dsx run it on the build they package and fail
on any unsafe or untriaged access; dev builds do not), together with the citro3d pin (section 6).
Checked: `release-3dsx` with the real bannertool and the voice pack prints `check_unaligned_stores: PASS`
and builds; with `CLine__Construct` reading `pvPt1->x` directly it stops with `[release] FAILED`.

### 3.1 All 21 sites, disassembled

Toolchain (the one every 3DS object and appliance build in this document used):

```
$ arm-none-eabi-gcc --version | head -1; arm-none-eabi-objdump --version | head -1
arm-none-eabi-gcc (devkitARM) 15.2.0
GNU objdump (GNU Binutils) 2.45.1
```

Each translation unit was rebuilt with the exact Makefile.3ds command plus `-g` (taken from
`make -f Makefile.3ds -n`, as `tools/check_unaligned_stores.sh` does), from a fresh `make -f Makefile.3ds
BUILD=/tmp/kilo/b3ds_final all` of 50d56d0 (code identical at these sites to 34820b6; `check_unaligned_stores` at 34820b6 passes with the same fingerprints, section 2), and disassembled with `arm-none-eabi-objdump -d -l --inlines`.
The command for map.c (the others differ only in the file name):

```
arm-none-eabi-gcc -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft -O2 -ffunction-sections -fdata-sections -mword-relocations -w -Wno-implicit-int -Wno-implicit-function-declaration -Wno-int-conversion -Wno-incompatible-pointer-types -Wno-builtin-declaration-mismatch -Wno-return-mismatch -Wno-declaration-missing-parameter-type -DPLATFORM_PORT=1 -DPLATFORM_3DS=1 -D__3DS__ -D_3DS -DPD_BAKE_THREAD=1 -D_LANGUAGE_C=1 -D_MIPS_SZLONG=32 -DF3DEX_GBI -DN_MICRO -D_FINALROM -DNDEBUG -DSHIP_IT -DTUROK_GBI_DL=0 -std=gnu11 -fcommon -fno-strict-aliasing -fwrapv -fno-short-enums -fno-math-errno -include port/include/turok_port.h -Isrc/PR/tengine -Ilib/ultralib/include -Ilib/ultralib/include/PR -Iport/include -I/opt/devkitpro/libctru/include -I/opt/devkitpro/portlibs/3ds/include -c src/PR/tengine/map.c -g -o map.o
```

Summary, per site: the instructions that touch the byte-parsed side and their base register, and the
other side of the copy.

| site (function) | byte-parsed side | other side |
|---|---|---|
| geometry.c:2837 (CGeometry__MorphInc) | store into the geometry-info block: `str r2, [r3, #4]` (r3 = pInfo) | value in s0, `vmov r2, s0` |
| geometry.c:2909 (CGeometry__Morph) | store: `str r2, [r3, #4]` (r3 = pInfo, reloaded from `[sp, #12]`) | value in s16 |
| map.c:133, :134, :135 (DoRevealMap) | 3 x `ldr rN, [r2, #0/4/8]` per corner (r2 = `pRegion->m_pCorners[k]`, `ldr r2, [r3, #4/8/12]`) | `stmia ip!` into the stack locals `_c0`-`_c2` (ip = `add ip, sp, #12`) |
| map.c:708 (DoDrawMap) | 4 x `ldr rN, [fp, #0..12]` (fp = `&pBlock->m_BoundsRect`: `add lr, r5, #8`; `mov fp, lr`, r5 = pBlock from `[sp, #84]`) | `stmia ip!` (ip = r5 = `add fp, sp, #368`; `mov r5, fp`) |
| map.c:730 (DoDrawMap) | 3 x `ldr rN, [r2, #0/4/8]` (r2 = corner pointer, `ldr r2, [ip, #4]!`) | `stmia r3!` (r3 = `add r3, sp, #108`); the following `vldr` read `[sp, #108]`, `[sp, #116]` |
| map.c:805, :806 (DoDrawMap) | 3 x `ldr` from r2 (`ldr r2, [fp, #-12]`) and 3 x `ldr` from lr (`ldr lr, [r3, #4]`) | `stmia ip!` (sp+108), `stmia r3!` (sp+120) |
| romstruc.c:663, :664, :665 (CGameRegion__GetGroundNormal) | 3 x `ldr` per corner pointer | `stmia` into sp+52, sp+64 (r6), sp+76 (r7 = r4 = `add r4, sp, #76`) |
| romstruc.c:749 (CGameRegion__GetGroundHeight) | 3 x `ldr` from the corner pointer | `stmia r3!` (sp+20) |
| romstruc.c:894 (CGameRegion__GetGroundIntersection) | 3 x `ldrne` from r2 (`ldrne r2, [r4, #4]`, r4 = pThis) | `stmiane r3!` (sp+32) |
| romstruc.c:3212 (CGameObjectInstance__CalculateOrientationMatrix) | 6 x `ldr` from pBounds (lr = r0 = pBounds) | 2 x `stmia ip!` (sp+80) |
| scene.c:516 (CScene__WarpPointsReceived) | 5 x `ldr` from `warpPoints[choice]` (r2 = r9 + 20*choice + 8) | 5 x `str` into `pThis->m_WarpPoint` (r3 = pThis + 0x17400) |
| unicol.c:720 (CCollide__IntersectCylinder) | 3 x `ldr` from pvCenter (r1, the argument; r4 = r1) | `stmia lr!` (sp+52) |
| wallcoll.c:30 (CLine__Construct) | loads merged into line 26: `ldr lr, [r1]`, `ldr ip, [r1, #4]`, `ldr r3, [r1, #8]` (pvPt1) | 3 x `str` into `pThis->m_vPt[0]` (r0) |
| wallcoll.c:31 (CLine__Construct) | 3 x `ldr` from pvPt2 (r2, the argument) | 3 x `str` into `pThis->m_vPt[1]` (r0) |
| wradcol.c:77, :78 (CWallRadiusCollision2__Recurse) | 3 x `ldr` from `p_wc->pvCornerA` (ip) and `->pvCornerB` (lr) | `stmia r3!` (sp+40, then sp+52) |

Every access to a byte-parsed address is a single `ldr`/`str` (`ldrne`/`stmiane` are the conditional
forms); every `stmia` writes a stack local through an sp-derived register; no site has
`ldm`/`ldrd`/`strd`/`vldr`/`vstr`/`vldm`/`vstm`/`vld1`/`vst1` on a byte-parsed base. The full-body triage
(3.2) covers the rest of each function.

ARM11 alignment configuration. On ARMv6 the control register (CP15 c1) decides how these behave: with
U=1 (ARMv6 unaligned support) a single `ldr`/`ldrh`/`str`/`strh` to any address works, while
`ldm`/`stm`/`ldrd`/`strd`/`vldr`/`vstr` still fault unless word-aligned; with A=1 every misaligned access
faults; with U=0 and A=0 (legacy) a misaligned word `ldr` returns a rotated word and `ldm` ignores the low
address bits. I could not retrieve a primary source for the 3DS kernel's runtime value from here (the ARM
DDI 0360F register page is script-only, 3dbrew returned 403; Luma3DS `arm11/source/start.s` writes
0x54078 as the pre-kernel "reset default", which has U=0 and A=0, so the kernel's own setting is what
matters). U=1, A=0 at runtime is established empirically by the existing hardware runs:
- the same misaligned corner reads abort on hardware as `vldr`/`ldm`/`ldrd` (394bc87: the teleporter
  fade-to-white hang, hardware only, fixed by routing those reads through `turok_rd_f32` /
  `turok_memcpy_unaligned`), which rules out U=0/A=0 (legacy `ldm` would not fault);
- after the fix the same addresses are read with single `ldr` on every appliance run (hours of soaks,
  warps, the 2252 combat run with 21 resets), with no abort, which rules out A=1, and with correct
  collision, which rules out U=0 (a rotated word would corrupt the corner floats).

Raw excerpts (address, instruction; then, for each base register, the nearest preceding write in
address order within the function, which is informative rather than a full data-flow proof):

#### geometry.c:2837  (CGeometry__MorphInc)  `turok_memcpy_unaligned(&pInfo->m_cMorph, &_cMorph, sizeof _cMorph);`
```
    80:  vmov     r2, s0
    88:  str      r2, [r3, #4]
```
base register r3: set at 58: mov r3, r0

#### geometry.c:2909  (CGeometry__Morph)  `turok_memcpy_unaligned(&pInfo->m_cMorph, &Frame, sizeof Frame);`
```
   16c:  vmov     r2, s16
   170:  vmov.f32 s17, s16
   174:  str      r2, [r3, #4]
```
base register r3: set at 138: ldr r3, [sp, #12]

#### map.c:133  (DoRevealMap)  `turok_memcpy_unaligned(&_c0, &pRegion->m_pCorners[0]->m_vCorner, sizeof _c0);`
```
    b8:  ldr      r2, [r3, #4]
    bc:  add      ip, sp, #12
    c0:  ldr      r0, [r2]
    c4:  ldr      r1, [r2, #4]
    c8:  ldr      r2, [r2, #8]
    d0:  stmia    ip!, {r0, r1, r2}
```
base register ip: set at bc: add ip, sp, #12
base register r2: set at b8: ldr r2, [r3, #4]
base register r3: set at 1c: subs r3, r0, #0

#### map.c:134  (DoRevealMap)  `turok_memcpy_unaligned(&_c1, &pRegion->m_pCorners[1]->m_vCorner, sizeof _c1);`
```
    d4:  ldr      r2, [r3, #8]
    dc:  ldr      r0, [r2]
    e0:  ldr      r1, [r2, #4]
    e4:  ldr      r2, [r2, #8]
    ec:  stmia    ip!, {r0, r1, r2}
```
base register ip: set at bc: add ip, sp, #12
base register r2: set at d4: ldr r2, [r3, #8]
base register r3: set at 1c: subs r3, r0, #0

#### map.c:135  (DoRevealMap)  `turok_memcpy_unaligned(&_c2, &pRegion->m_pCorners[2]->m_vCorner, sizeof _c2);`
```
    f0:  ldr      r2, [r3, #12]
    f4:  ldr      r0, [r2]
    f8:  ldr      r1, [r2, #4]
    fc:  ldr      r2, [r2, #8]
   100:  stmia    ip!, {r0, r1, r2}
```
base register ip: set at bc: add ip, sp, #12
base register r2: set at f0: ldr r2, [r3, #12]
base register r3: set at 1c: subs r3, r0, #0

#### map.c:708  (DoDrawMap.part.0.isra.0)  `turok_memcpy_unaligned(&_blockBounds, &pBlock->m_BoundsRect, sizeof _blockBounds);`
```
   2fc:  mov      ip, r5
   300:  ldr      r0, [fp]
   304:  ldr      r1, [fp, #4]
   308:  ldr      r2, [fp, #8]
   30c:  ldr      r3, [fp, #12]
   310:  stmia    ip!, {r0, r1, r2, r3}
```
base register fp: set at 2e0: mov fp, lr
base register ip: set at 2fc: mov ip, r5

#### map.c:730  (DoDrawMap.part.0.isra.0)  `turok_memcpy_unaligned(&_alignedCorner, pvCorner, sizeof _alignedCorner);`
```
   a98:  ldr      r2, [ip, #4]!
   a9c:  add      r3, sp, #108
   aa0:  ldr      r0, [r2]
   aa4:  ldr      r1, [r2, #4]
   aa8:  ldr      r2, [r2, #8]
   aac:  stmia    r3!, {r0, r1, r2}
   ab0:  vldr     s14, [sp, #108]
   abc:  vldr     s15, [sp, #116]
```
base register ip: set at a94: mov ip, r9
base register r2: set at a98: ldr r2, [ip, #4]!
base register r3: set at a9c: add r3, sp, #108

#### map.c:805  (DoDrawMap.part.0.isra.0)  `turok_memcpy_unaligned(&_alignedCorner, pvCorner, sizeof _alignedCorner);`
```
   c0c:  ldr      r2, [fp, #-12]
   c14:  ldr      r0, [r2]
   c18:  ldr      r1, [r2, #4]
   c1c:  ldr      r2, [r2, #8]
   c20:  add      ip, sp, #108
   c24:  stmia    ip!, {r0, r1, r2}
   c3c:  vldr     s4, [sp, #108]
   c58:  vldr     s6, [sp, #112]
   c5c:  vldr     s5, [sp, #116]
```
base register fp: set at be8: ldr fp, [sp, #24]
base register ip: set at c20: add ip, sp, #108
base register r2: set at c0c: ldr r2, [fp, #-12]

#### map.c:806  (DoDrawMap.part.0.isra.0)  `turok_memcpy_unaligned(&_alignedCorner2, pvCorner2, sizeof _alignedCorner2);`
```
   c2c:  add      r3, sp, #120
   c30:  ldr      r0, [lr]
   c34:  ldr      r1, [lr, #4]
   c38:  ldr      r2, [lr, #8]
   c40:  stmia    r3!, {r0, r1, r2}
```
base register lr: set at c28: ldr lr, [r3, #4]
base register r3: set at c2c: add r3, sp, #120

#### romstruc.c:663  (CGameRegion__GetGroundNormal)  `turok_memcpy_unaligned(&_c0, &pThis->m_pCorners[0]->m_vCorner, sizeof _c0);`
```
    f8:  ldr      r0, [r2]
    fc:  ldr      r1, [r2, #4]
   100:  ldr      r2, [r2, #8]
   104:  str      r3, [sp, #4]
   108:  add      r3, sp, #52
   10c:  stmia    r3!, {r0, r1, r2}
```
base register r2: set at 7c: ldr r2, [pc, #240]
base register r3: set at 108: add r3, sp, #52

#### romstruc.c:664  (CGameRegion__GetGroundNormal)  `turok_memcpy_unaligned(&_c1, &pThis->m_pCorners[1]->m_vCorner, sizeof _c1);`
```
   110:  ldr      r0, [ip]
   114:  ldr      r1, [ip, #4]
   118:  ldr      r2, [ip, #8]
   11c:  add      r6, sp, #64
   120:  stmia    r6!, {r0, r1, r2}
```
base register ip: set at 98: ldr ip, [r3, #8]
base register r6: set at 11c: add r6, sp, #64

#### romstruc.c:665  (CGameRegion__GetGroundNormal)  `turok_memcpy_unaligned(&_c2, &pThis->m_pCorners[2]->m_vCorner, sizeof _c2);`
```
    f0:  add      r4, sp, #76
    f4:  mov      r7, r4
   124:  ldr      r0, [lr]
   128:  ldr      r1, [lr, #4]
   12c:  ldr      r2, [lr, #8]
   130:  stmia    r7!, {r0, r1, r2}
```
base register lr: set at c4: ldr lr, [r3, #12]
base register r7: set at f4: mov r7, r4

#### romstruc.c:749  (CGameRegion__GetGroundHeight)  `turok_memcpy_unaligned(&vPoint, &pThis->m_pCorners[0]->m_vCorner, sizeof vPoint);`
```
   100:  ldr      r0, [r3]
   104:  ldr      r1, [r3, #4]
   108:  ldr      r2, [r3, #8]
   10c:  add      r3, sp, #20
   110:  stmia    r3!, {r0, r1, r2}
```
base register r3: set at e0: ldr r3, [r3, #4]

#### romstruc.c:894  (CGameRegion__GetGroundIntersection)  `turok_memcpy_unaligned(&vCorner, &pThis->m_pCorners[0]->m_vCorner, sizeof vCorner);`
```
    6c:  ldrne    r2, [r4, #4]
    70:  addne    r3, sp, #32
    74:  ldrne    r0, [r2]
    78:  ldrne    r1, [r2, #4]
    7c:  ldrne    r2, [r2, #8]
    84:  stmiane  r3!, {r0, r1, r2}
```
base register r2: set at 6c: ldrne r2, [r4, #4]
base register r3: set at 70: addne r3, sp, #32
base register r4: set at 14: mov r4, r0

#### romstruc.c:3212  (CGameObjectInstance__CalculateOrientationMatrix)  `CROMBounds _bnd; turok_memcpy_unaligned(&_bnd, pBounds, sizeof _bnd);`
```
    cc:  ldr      r0, [r0]
    d0:  ldr      r1, [lr, #4]
    d4:  ldr      r2, [lr, #8]
    d8:  ldr      r3, [lr, #12]
    dc:  add      ip, sp, #80
    e0:  stmia    ip!, {r0, r1, r2, r3}
    e4:  ldr      r0, [lr, #16]
    e8:  ldr      r1, [lr, #20]
    f0:  stmia    ip!, {r0, r1}
```
base register ip: set at dc: add ip, sp, #80
base register lr: set at c4: mov lr, r0
base register r0: set at bc: add r0, sp, #12

#### scene.c:516  (CScene__WarpPointsReceived)  `turok_memcpy_unaligned(&pThis->m_WarpPoint, &warpPoints[choice], sizeof(pThis->m_WarpPoint));`
```
   188:  add      r3, lr, lr, lsl #2
   18c:  lsl      r3, r3, #2
   190:  add      r3, r3, #8
   194:  add      r2, r9, r3
   198:  ldr      r1, [r9, r3]
   19c:  ldr      ip, [r2, #8]
   1a0:  ldr      lr, [r2, #4]
   1a4:  ldr      r0, [r2, #12]
   1a8:  add      r3, r5, #95232
   1ac:  str      r1, [r3, #760]
   1b0:  str      lr, [r3, #764]
   1b4:  str      ip, [r3, #768]
   1b8:  str      r0, [r3, #772]
   1bc:  ldr      r1, [r2, #16]
   1c0:  str      r1, [r3, #776]
```
base register r2: set at 194: add r2, r9, r3
base register r3: set at 1a8: add r3, r5, #95232
base register r9: set at 140: ldr r9, [sp, #68]

#### unicol.c:720  (CCollide__IntersectCylinder)  `turok_memcpy_unaligned(&_vc, pvCenter, sizeof _vc);`
```
    14:  ldr      r0, [r1]
    1c:  ldr      r1, [r1, #4]
    20:  ldr      r2, [r4, #8]
    24:  add      lr, sp, #52
    28:  stmia    lr!, {r0, r1, r2}
    30:  vldr     s10, [sp, #52]
    38:  vldr     s8, [sp, #60]
```
base register lr: set at 24: add lr, sp, #52
base register r1: function argument (not written before)
base register r4: set at 4: mov r4, r1

#### wallcoll.c:30  (CLine__Construct)  `turok_memcpy_unaligned(&pThis->m_vPt[0], pvPt1, sizeof pThis->m_vPt[0]) ;`
```
    40:  str      lr, [r0]
    44:  str      ip, [r0, #4]
    48:  str      r3, [r0, #8]
```
base register r0: function argument (not written before)

#### wallcoll.c:31  (CLine__Construct)  `turok_memcpy_unaligned(&pThis->m_vPt[1], pvPt2, sizeof pThis->m_vPt[1]) ;`
```
    4c:  ldr      ip, [r2]
    50:  ldr      r1, [r2, #4]
    54:  ldr      r3, [r2, #8]
    78:  str      ip, [r0, #12]
    7c:  str      r1, [r0, #16]
    80:  str      r3, [r0, #20]
```
base register r0: function argument (not written before)
base register r2: function argument (not written before)

#### wradcol.c:77  (CWallRadiusCollision2__Recurse)  `turok_memcpy_unaligned(&_vca, p_wc->pvCornerA, sizeof _vca);`
```
    f4:  add      r3, sp, #40
    fc:  ldr      r0, [ip]
   100:  ldr      r1, [ip, #4]
   104:  ldr      r2, [ip, #8]
   10c:  stmia    r3!, {r0, r1, r2}
```
base register ip: set at e4: ldr ip, [r7, #-12]
base register r3: set at f4: add r3, sp, #40

#### wradcol.c:78  (CWallRadiusCollision2__Recurse)  `turok_memcpy_unaligned(&_vcb, p_wc->pvCornerB, sizeof _vcb);`
```
   120:  ldr      r0, [lr]
   124:  ldr      r1, [lr, #4]
   128:  ldr      r2, [lr, #8]
   12c:  stmia    r3!, {r0, r1, r2}
```
base register lr: set at f0: ldr lr, [r2, #4]
base register r3: set at f4: add r3, sp, #40


### 3.2 Full-body triage

The second pass of `check_unaligned_stores.sh` lists every multi-word / dual / VFP / NEON access (ldm stm ldrd strd vldr vstr vldm vstm
vld1 vst1) in the 12 sections that hold a call site, outside the call-site lines, whose base register is
not sp, pc, or provably derived from sp or a literal-pool (global) address along straight-line code (the
tracker forgets everything at each branch target). 112 accesses, `LIST=1` prints them; triaged by hand,
none has a base derived from a byte-parsed source:

| section | n | bases (source expression) | class |
|---|---|---|---|
| DoDrawMap.part.0.isra.0 | 11 | `CTurokMovement` (global, map.c:615); `vTCorners[]` (local array, 653-654); `pInstance->m_RotY`, `->ah.ih.m_vPos` (object instance, 973-987) | A, B |
| DoRevealMap | 1 | `GetApp()->m_ZPos` (global app; address register crossed a branch merge, map.c:136) | A |
| CGameObjectInstance__CalculateOrientationMatrix | 33 | `pThis->m_vScale`, `->m_RotY`, `->m_cMelt`, `->ah.ih.m_vPos`, `->m_BoundsRect` (the instance, incl. inlined `CBoundsRect__EncloseVectors`); `V[]` = local `vTCorners`; `qRotY` (local); `pThis->ah.ih.m_pEA->m_CollisionHeight` (romstruc.c:3141) | A, B, C |
| CGameRegion__GetGroundIntersection | 2 | `*Out` (the caller's float) | A |
| CGameRegion__GetGroundNormal | 2 | `return vNormalCache` (static, copied to the caller's return slot) | A |
| CScene__WarpPointsReceived | 4 | `pThis->m_WarpPoint = GetApp()->m_CinemaWarp / m_ReturnWarp` (CScene, CEngineApp) | A |
| CCollide__IntersectCylinder | 11 | `pThis->vDelta`, `->clint.t`, the slide-cylinder fields (CCollide); `pThis->pInst->ih.m_vPos` | A |
| CLine__Construct | 6 | `pThis->m_vDelta`, `->m_vNormal` stores (the CLine: `CCollision::m_Line[]` or a caller local, coll.c 408/657/662/676) | A |
| CWallRadiusCollision2__Recurse | 42 | `p_wc->...` (`p_wc` = the caller's local `wallCollision`, wradcol.c:218); `p_wc->pCollide->vDelta`, `->vDesired`, slide fields (CCollide); `->pInst->ih.m_vPos` | A |
| CGeometry__Morph, CGeometry__MorphInc, CGameRegion__GetGroundHeight | 0 | - | - |

- A: engine objects through their own pointers (instances, CCollide, CLine, CScene, CEngineApp, the
  wall-collision state, statics, the caller's out-parameters). The compiler places these; none lives
  in a byte-parsed buffer, and the engine accesses the same objects with vldr/vstr in every other TU.
- B: locals reached through a register the straight-line tracker dropped at a branch merge.
- C: `m_pEA` = `&Variations[i]`, the `CEnemyAttributes` array of a cart unindexed set (scene.c:1679,
  `CUnindexedSet__GetBasePtr` = block + `US_HEADER_SIZE`). Not one of the byte-parsed buffers the align
  contract covers; the AI reads EA fields through `AI_GetEA` with vldr in every AI update, so a
  misaligned EA block would fault on the first enemy frame (none on any appliance run, including the
  300 s combat soak at 2252).
- In every one of these functions the copied value is afterwards read from its aligned local (`_vc`,
  `_alignedCorner`, `_alignedCorner2`, `_blockBounds`, `_bnd`, `_c0`-`_c2`, `vPoint`, `vCorner`, `_vca`/
  `_vcb`, CLine__Construct's `turok_rd_f32` locals), never from the source pointer: the CLine__Construct
  loads the per-line pass attributes to line 26 are `turok_rd_f32`'s single `ldr`s (excerpt below).

`TRIAGED` in the script pins the count and a fingerprint of (load/store, file, source text) per section:
line drift passes (checked: wradcol.c shifted by three lines), a new or changed access fails until
re-triaged (checked: `turok_rd_f32(&pvPt1->x)` -> `pvPt1->x` in CLine__Construct adds `vldr s13, [r1]`
and fails).


The counts and fingerprints are unchanged at 34820b6 (section 2: every section "all triaged").

## 4. Realstep (3DS default on, PC default off)

Owner decision 2026-12-09: keep realstep. Game time stays wall-clock under load and frames drop; there is no
N64-style slowdown; a gap over 8 fields is a discontinuity (step 2, time dropped). This is the documented
3DS deviation from the N64, whose scheduler slowed the game instead.

Design (0a466a2, `port/include/turok_realstep.h`, `port/src/os_shim.c` `osViSwapBuffer`): on every present,
`owed += wall time since the previous present`, `owed -= the fields the engine stepped in the frame just
presented` (counted where each step is applied: `CEngineApp__UpdateGAME` on a logic tick and
`CEngineApp__PrepareFrame`, `g_turok_step_fields`, two `PLATFORM_PORT` hooks), and the offer `f = whole fields
owed` (at least 1; above 8 a hitch: offer 2, time dropped) is written into all four field-history slots, so
`CALC_FRAMERATE(min)` steps `max(min, f)`. Game time tracks wall time at every call-site minimum (1 for the
front-end screens, 2 in game, 3/4 for intro cinematics and credits); a minimum's overshoot is a debt (clamped
to 2 fields) the next presents repay. A site whose minimum exceeds the present interval runs ahead by its
minimum, as before realstep (the N64 scheduler held such frames on screen for `m_nPredictFields` fields;
the port's present pacing does not).

`tools/test_realstep.sh` runs this exact header against the engine's own `CALC_FRAMERATE`,
`REFRESHES_TO_FRAME_INC`, `FRAME_FPS`, `max`, `MAX` (extracted from the source on every run): output and
mutations in section 2.

### 4.1 Host game/wall measurement

Host measurement of 0a466a2, `realstep 1`, `GFX=egl` headless, windows of 120 presents, game time from
`frame_increment` per present (a temporary instrument, not committed), game/wall:

| screen (engine mode) | fps / tick | acf8cf8 (before) | 0a466a2 (after) |
|---|---|---|---|
| LEGALSCREEN (min 1) | 60 / 0 | 1.95 | 0.99 |
| TITLE (min 1) | 60 / 0 | 1.99 | 1.00 |
| TITLE (min 1) | 60 / 30 | 1.99 | 1.00 |
| TITLE (min 1) | 30 / 0 | 1.00 | 1.00 |
| GAME warp 2000 (min 2) | 60 / 30 | 1.00 | 1.00 |
| GAME warp 2000 (min 2) | 30 / 0 | 1.00 | 1.00 |
| INTRO cinematic (UpdateGAME, min 3/4) | 30 / 0 | 1.40-1.50 | 1.40-1.50 |

The intro cinematic runs ahead in both arms: its minimum (3 or 4 fields) exceeds the 2-field present
interval, and the port does not hold a frame on screen for `m_nPredictFields` fields as the N64
scheduler did. That predates realstep (with `n_fields` 0, `CALC_FRAMERATE(3)` was 3 per present too) and
is not changed here; it is the FLOOR case documented in `turok_realstep.h`.

### 4.2 Regeneration and respawn at the 3DS default pacing style (host)

The 3DS default is `fps 30` / `tick 0` (logic every present, realstep on). To stress it with slow frames,
the host ran with `TUROK_FPS=20 TUROK_TICK_FPS=0` (every present is 3 fields, so each logic step is 3
fields with realstep on and the engine's fixed 2 with it off), `turok.cfg` `realstep 1` or `realstep 0`,
`TUROK_FAKEINPUT=5` (forward + fire), `TUROK_REGENLOG=1 TUROK_REGENSTATE=1 TUROK_MODELOG=1`, `GFX=egl`
headless, binary `/tmp/kilo/out_final/turok`. Frame numbers below are game frames (one per present here,
20 per wall second).

Enemy regeneration, warp 5000 (the scenario of the final-tip soak). Realstep on (6000 presents):

```
[REGEN] frame=530 type=1 regenLeft=0 pos=(-8374,6656,-3935) tf3=0x0 tf=0x6da0119 intAnim=0
[REGENST] f=540 type=1 agit=0 hp=50 vis=1 gone=2097152 sf=0xc000140 sf2=0x10 appear=6.6 itimer=2.75 t1=0.00
[REGENST] f=600 type=1 agit=299 hp=50 vis=1 gone=0 sf=0x8000140 sf2=0x12 appear=6.6 itimer=0.00 t1=1.25
[REGENST] f=645 type=1 agit=299 hp=50 vis=1 gone=0 sf=0x8002240 sf2=0x10 appear=0.0 itimer=0.00 t1=0.00
[REGENST] f=1050 type=1 agit=299 hp=0 vis=1 gone=0 sf=0x8000150 sf2=0x18 appear=0.0 itimer=0.00 t1=0.00
```

Realstep off (2400 presents):

```
[REGEN] frame=865 type=1 regenLeft=0 pos=(-8222,6656,-3869) tf3=0x0 tf=0x6da0119 intAnim=0
[REGENST] f=870 type=1 agit=0 hp=50 vis=1 gone=2097152 sf=0xc000140 sf2=0x10 appear=6.6 itimer=3.78 t1=0.00
[REGENST] f=960 type=1 agit=299 hp=50 vis=1 gone=0 sf=0x8000140 sf2=0x12 appear=6.6 itimer=0.00 t1=1.03
[REGENST] f=1020 type=1 agit=299 hp=50 vis=1 gone=0 sf=0x8002240 sf2=0x10 appear=0.0 itimer=0.00 t1=0.00
[REGENST] f=1335 type=1 agit=299 hp=10 vis=1 gone=0 sf=0x8000151 sf2=0x10 appear=0.0 itimer=0.00 t1=0.00
```

Both regenerate the same type-1 enemy once (`regenLeft=0`), and in both it re-engages (agitation 0 ->
299), the fade-in completes (appear 6.6 -> 0.0) and it takes damage from the scripted fire (realstep on:
killed again, hp 0 at frame 1050). With realstep on the regeneration happens at present 530 (26.5 s of
wall time) instead of 865 (43 s): game time runs at wall speed instead of 2/3 of it, the intended
deviation. Re-engagement takes 70 presents (3.5 s) on, 95 presents (4.75 s wall, 3.2 s of game time) off.
In a shorter realstep-on run (2400 presents) the player was killed 1.5 s after the regeneration, so the
level reset before the enemy re-engaged; that is the scripted input walking into fire, not a stall (the
run continued through 3 resets).

Death and respawn, warp 2252 (3600 presents, 3 minutes):

| realstep | level resets (`m_Mode` 4 -> 7 -> 6 -> 4) | back in MODE_GAME after each | game over | end of run |
|---|---|---|---|---|
| on | 15 (plus the level entry) | 16 of 16 | 0 | `[turok] exited cleanly after 3600 frame(s)`, last `[MODELOG] m_Mode=4 (was 6) warpID=2252 gameOver=0` |
| off | 11 (plus the level entry) | 12 of 12 | 0 | `[turok] exited cleanly after 3600 frame(s)`, last `[MODELOG] m_Mode=4 (was 6) warpID=2252 gameOver=0` |

Every death returns to the game at the level's warp (2252); more deaths with realstep on because three
minutes of wall time are three minutes of game time instead of two.

## 5. Audio and voice mode

Voice mode (`audio_voices 1`) is off by default on both targets; the default path is the original software
Acmd mixer (5.1 shows it unchanged). The voice-mode code is gated `TUROK_VOICES`, and its include is gated
`PLATFORM_PORT`, in `turoksnd/abi` (acf8cf8: all 105 libaudio TUs compile without `PLATFORM_PORT`).

- Pack validator (2f76e0e, 1663b52, 8ab8f85): 64-bit arithmetic throughout; part counts must equal what the
  loop gives; frames add up to `dataBytes`; data inside the file, in index order, without overlap, below
  4 GiB; `totalSamples` must match; every frame's predictor index 0-7; the 96-byte entry layout is
  `_Static_assert`ed in the header for every target. Malformed packs are rejected (-1..-4) and not used.
- Decoder (1663b52): the sum is formed in 64 bits (no overflow for any int16 coefficients/history); the real
  pack decodes identically to the 32-bit formula (2445194 samples).
- Finite loops (34820b6): the loop part plays 1 + loopCount passes on both backends (N64 semantics); the 3DS
  queues one buffer per pass within its 8 buffers (`turokVoiceLoopBuffers`). Latent: the real pack has 15
  endless loops and no finite loop.
- Pack misses are recorded on the audio thread and written from the main thread (2f6ad01).
- Physical voices are tied to the backend's slots (e3dcc2e): `_Static_assert(MAX_VOICES*2 <= TUROK_VOICE_MAX)`
  and a clamp in `alSynNew`.
- `tools/test_voicepack.sh` covers all of the above (section 2).

### 5.1 Default audio A/B and libaudio heap headroom (34820b6)

Default audio (`audio_voices 0`), d22efb3 vs the final code: d22efb3 has no lockstep capture mode, so a
scratch worktree of d22efb3 (`/tmp/kilo/wt_d22_lockstep`) got the lockstep commit cd17e4f cherry-picked
(`port/src/audio.c` `audioLockstepFrame`, `port/src/turok_main.c` hook, `tools/audio_ab.*`; no other
change) and was built with `GFX=egl tools/build_port.sh`. Both binaries captured the ten `tools/audio_ab.sh`
scenes (warps 0/2000/4000/6000/8000 x fakeinput 7 patrol and 5 forward + fire, 900 frames, `TUROK_FPS=0
TUROK_TICK_FPS=0 TUROK_AUDIO_LOCKSTEP=1`, `TUROK_AUDIO_WAV`, `turok.cfg` `audio_voices 0`), using the
capture command of `tools/audio_ab.sh`. Scene, sha1 (first 12) and size of each WAV:

```
0:7      base 7db9203ea436   2649644  tip 7db9203ea436   2649644  IDENTICAL
2000:7   base b41452137c17   2649644  tip b41452137c17   2649644  IDENTICAL
4000:7   base 4236f1adff25   2649644  tip 4236f1adff25   2649644  IDENTICAL
6000:7   base b797028d72cc   2649644  tip b797028d72cc   2649644  IDENTICAL
8000:7   base 338d343ba29e   2649644  tip 338d343ba29e   2649644  IDENTICAL
0:5      base a74feb48731f   2649644  tip a74feb48731f   2649644  IDENTICAL
2000:5   base 7f6295d502ef   2649644  tip 7f6295d502ef   2649644  IDENTICAL
4000:5   base 5d97080a376f   2649644  tip 5d97080a376f   2649644  IDENTICAL
6000:5   base 1e1c74417994   2649644  tip 1e1c74417994   2649644  IDENTICAL
8000:5   base f57fce67125f   2649644  tip f57fce67125f   2649644  IDENTICAL
```

10/10 byte-identical (22050 Hz stereo, 662400 sample frames each; not silent: e.g. warp 0 fakeinput 5 RMS
2993, 1311995 non-zero samples). The default audio path is unchanged by the range.

libaudio heap headroom (`AUDIO_HEAP_SIZE` 299008):
- Host, measured: a temporary `fprintf` in `alHeapDBAlloc` (scratch copy `/tmp/kilo/heapmeas`, not
  committed) traced all 218 allocations of `initAudio` with their return addresses (resolved with
  `addr2line`): used 282928, headroom 16080 bytes (as in the earlier measurement, with `audio_voices` 0
  and 1).
- 3DS, computed statically, not measured on a device: the allocation sequence is the same code on both
  targets (no `PLATFORM_3DS` branch allocates from the libaudio heap; `osAiSetFrequency` returns the
  requested rate on both, so the frame sizes match; the voice backend allocates nothing from it), and
  every size argument is either a constant or a `sizeof`. The `sizeof` of every allocated type was taken
  from objects compiled with the exact host and Makefile.3ds flags (a probe TU per flag set; AudioInfo
  through `#include "audiomgr.c"`):

| type | host -m32 | 3DS ARM | heap bytes (rounded to 16) |
|---|---|---|---|
| ALChanState, ALVoiceState, ALEventListItem | 20, 56, 28 | 20, 56, 28 | same |
| ALDelay, s16, ALLowPass, POLEF_STATE | 40, 2, 44, 8 | 40, 2, **48**, 8 | ALLowPass: 48 on both after rounding |
| ENVMIX_STATE, ADPCM_STATE, RESAMPLE_STATE | 80, 32, 32 | 80, 32, 32 | same |
| ALSoundState, ALSave, ALAuxBus, ALFilter *, ALMainBus | 48, 28, 72, 4, 32 | 48, 28, 72, 4, 32 | same |
| PVoice, ALParam, ALCSPlayer, ALCSeq, Acmd, AudioInfo | 256, 28, 124, 248, 8, 128 | 256, 28, 124, 248, 8, 128 | same |

  The only layout difference (ALLowPass, one allocation) rounds to the same 48 heap bytes, so the 3DS
  heap use is the host's: 282928 of 299008, headroom 16080 bytes.

## 6. Renderer (3DS)

- Material lookup table (515ffeb): `_Static_assert(MAX_NAT_MATS_HARD <= 0xFFFE)` and a scan fallback above
  that, so the table's 16-bit index cannot overflow. `tools/test_matreg.c` (built per its header) checks the
  table against the linear first-match scan: `draws=800000 mismatches=0 max_registry=1391`.
- `tgfx_tex_create(..., NULL texels, hash)`: a dedup miss returns `TGFX_NULL` and creates nothing on both
  backends (GL 2840147, C3D c8392e2), per `turok_gfx.h`. Latent: the only NULL-texel caller passes NULL
  only on a live hit.

### 6.1 citro3d version pin for the right-eye command-list replay

`eyeListOpen` / `eyeListClose` (port/fast3d/gfx_citro3d.cpp) call citro3d's internal `C3Di_UpdateContext`
to flush the render target, viewport, eye delta and pending program/transform state in front of and
inside the recorded left-eye list, then resubmit that list for the right eye. That relies on what
`C3Di_UpdateContext` emits, which is not public API.

citro3d is **not** vendored in this tree (`lib/` holds only `ultralib`): `-lcitro3d` links the devkitPro
package's `$(DEVKITPRO)/libctru/lib/libcitro3d.a`, and the headers come from `$(DEVKITPRO)/libctru/include`.
The installed package, from the devkitPro pacman database:

```
$ dkp-pacman -Q citro3d libctru
citro3d 1.7.1-2
libctru 2.7.0-1
$ sha1sum /opt/devkitpro/libctru/lib/libcitro3d.a
8125347cd16c171159bca14a7aa2bad61d4786cc  /opt/devkitpro/libctru/lib/libcitro3d.a
```

citro3d exposes no version macro (no `VERSION` in `citro3d.h` or `c3d/*.h`), so a compile-time check is not
possible. Instead the release artifacts check the installed package (Makefile.3ds, `CITRO3D_PIN ?= 1.7.1-2`,
read from `$(DEVKITPRO)/pacman/var/lib/pacman/local/citro3d-*/desc` in the same stamp as the alignment
gate): a CIA or release 3dsx built against any other citro3d fails with "[release] FAILED: citro3d <found>
installed, the eye replay was verified on 1.7.1-2", so the replay cannot change under us without a
deliberate bump of `CITRO3D_PIN` (which should come with a left/right capture A/B on hardware). Checked:
`release-3dsx` prints "[release] citro3d 1.7.1-2 (pinned 1.7.1-2)" and builds; with `CITRO3D_PIN=1.7.2-1`
it stops. Every appliance capture in this document was built against this installed citro3d 1.7.1-2.

The 3D-slider-down (mono) capture remains an owner look-test: the slider position is physical.

## 7. Harness markers on master (Option A)

Owner decision 2026-12-09: Option A, accepted with "we can do that so long as it can be done in a very
clean way". The text below is the cleanup that makes it so; `check_hwi_sites` (section 2) is the gate and
the marker-only `verify_identical` is IDENTICAL (appendix).


Kept on master as compiled-out profiling markers, cleaned up.
This is a documented exception to the CLAUDE.md rule that harness code stays on `hw-soak`: the tree
carries only the marker lines and the header; every hook definition stays in the harness overlay.

- `port/include/turok_hwinstr.h` is the only harness surface. Vocabulary: `HWI_ZONE_BEGIN(z)` /
  `HWI_ZONE_END(z)` (inclusive wall time, zones nest LIFO), `HWI_COUNT(c, n)`, `HWI_MARK(m, p)`. Outside a
  harness build (`PLATFORM_3DS && TUROK_HW_HARNESS`) each marker is `((void)<enum constant>)`: the zone
  name is still checked and no code is generated. Per-draw zones (`mat vbo apply dcall`) also need
  `TUROK_HW_FINE`, decided in the header so a coarse harness build makes no call for them.
- Removed from engine/port source: every `#if ... TUROK_HW_HARNESS` block (tengine.c sim/simB/simR/simT/
  simC/simG/simM and the `[campos]` snprintf, geometry.c drawp/draws/texr/texd, textload.c texdec,
  tgfx_common.c stage, os_shim.c, turok_gfx.c, audio_3ds.c `[hwphase]`, input.c) and the four
  wrapper-and-rename blocks (`CCartCache__BlockReceived`, `CTextureLoader__LoadTexture`,
  `COnScreen__Draw`, `CScene__DrawEnvironment`): the first two now open/close a zone in their own body
  (neither has an early return), the last two are bracketed at their single call site.
- Moved to the overlay as plain hunks (behaviour knobs, not markers): the harness `.ppm.log` capture
  path (turok_gfx.c), the per-poll fake-input re-read (input.c), and the `[gbitex]` texture-change
  census (textload.c; it needs a dozen locals, so it is not a marker).
- Line shifts: `tools/check_unaligned_stores.sh` sites moved (geometry.c 2863/2935 -> 2837/2909;
  PASS on the new build), and `turok_align.h` now names the files and points at that script for the
  line numbers, which also clears the pre-existing `pristine_census` fileline over-budget on that header.
- Gate: `tools/check_hwi_sites.sh` fails if `TUROK_HW_HARNESS` or a hook name (`plat3dsHw*`,
  `plat3dsTick`) appears in any tracked source file other than the header, if a line holds two markers,
  if a zone is opened but not closed in its file, or if the marker-line count exceeds its ceiling (96,
  the count at this change; lower it when sites go).

```
$ VERIFY_DIR=/tmp/kilo/verify_hwi tools/verify_identical.sh        (base 082727e, work = this change)
IDENTICAL  3ds (223 objects + linked binary)
IDENTICAL  host (223 objects + linked binary)
$ tools/check_hwi_sites.sh
check_hwi_sites: PASS - 96 marker lines in 12 files (ceiling 96); TUROK_HW_HARNESS only in port/include/turok_hwinstr.h
$ tools/gbi_census.sh | tail -1
CLEAN: no game TU emits a GBI command in the native build
$ NM=.../arm-none-eabi-nm tools/check_no_fast3d.sh /tmp/kilo/b3ds_hwi/turok.elf | tail -1
check_no_fast3d: PASS — no rasteriser linked; residue matches the 12-function contract
$ tools/pristine_census.sh | tail -1
WITHIN BUDGET
$ tools/check_unaligned_stores.sh /tmp/kilo/b3ds_hwi | tail -1
check_unaligned_stores: PASS
```

Harness overlay: `harness_overlay_v4.diff` (scratch, not in the tree) replaces v3. The hook definitions
are one new file, `port/src/hw_harness.c`, compiled as a game TU by one added Makefile.3ds rule (the
`[campos]` mark reads `CEngineApp`; the file therefore avoids `<3ds.h>` and takes ticks from
`plat3dsTick()` in sys_3ds.c). Zones keep the old semantics: each END adds its own inclusive interval,
so same-zone nesting counts as before; an unbalanced END logs `[hwzone]` once. `git apply` on this
commit plus `TUROK_HW_HARNESS=1 make -f Makefile.3ds ... hw-3dsx` builds with and without
`TUROK_HW_FINE`. Every format string the v3 harness and the removed in-tree blocks printed
(`[hwtime]` x2, `[campos]`, `[gbitex]`, `[hwphase]`, `[hwlog]`, `[hw]`, the `# hw_ring:` / `# hw_blk:`
dump headers and CSV column line, `done tick=`) is byte-identical in v4; `[hwphase]` stays muted as in v3
(`-DTUROK_HW_PHASELOG` prints it). Not run on hardware (device off limits in this pass).

## 8. Old 3DS hardware evidence (appliance, stereo on, harness builds)

### 8.0 Appliance soak of the final tip at the 3DS default pacing (coordinator)

**Old 3DS appliance soak of the final tip at the 3DS default pacing (2026-12-09).**

**Setup:**
- Build: `a0e5f62` (code identical to `34820b6`) with `harness_overlay_v4.diff`.
- Settings: `fps 30` / `tick 0`, realstep on (3DS default), stereo on.

**Intro→attract (warp -1, fakeinput 0), 900 s: `VERDICT: SOAK_OK`.**
- Resets: 24.
- WATCHDOG stalls: 0.
- `frame_increment` on sampled presents: `50` 1039, `75` 300, `100` 54, other 7.
- Every sampled present is a logic tick (`lt=1`, 1400 of 1400), as expected at tick 0.
- `[memw]` (first and last lines in the RAM log; the v4 harness log fills at about frame 10k):
  - `f=598 linFreeKB=19753 liveTex=200 texOOM=0 untex=0 liveMesh=282 regFail=0 mainBigKB=5715`
  - `f=9598 linFreeKB=11939 liveTex=1000 texOOM=0 untex=0 liveMesh=1664 regFail=0 mainBigKB=4277`

**Warp 2252, fakeinput 5 (forward + fire, deaths and respawns), 300 s: `VERDICT: SOAK_OK`.**
- Resets: 20.
- WATCHDOG stalls: 0.
- `frame_increment`: `50` 567, `75` 31, `100` 96, `125` 43, `150` 12, `175` 1, `200` 12.
- Logic ticks: `lt=1` on all 762 sampled presents.
- `[memw] f=4798 linFreeKB=17793 liveTex=343 texOOM=0 untex=0 liveMesh=592 regFail=0 mainBigKB=4230`

**Pre-existing defects found on later branches (outside this range):**
- **Session memory creep:** levels' resources were never released at the level reset. Fixed on perf/phase2 by T1 residency.
- **Frame-pacer elapsed time held in a 32-bit `long`:** it wraps at 2.147 s, which made reloads sleep up to about 4.3 s. Fixed on branch fix/reload-stall (f50f340), confirmed on the appliance (section 10).

Both predate this merge (the pacer wrap is on master already) and neither is introduced by it.

Captures and the first soak (2026-12-08/09, earlier builds as named):

- **Texture residency under stress** (`TEXPOOL_STRESS=1`: every evictable texture not used this frame is evicted every frame), perf/o3ds-60fps 9e7d840, standing camera, capture frame 600:
  - warp 2000: capture IDENTICAL to the normal build; `[memw] evicted=30581 untex=0 texOOM=0 regFail=0`.
  - warp 4008: capture IDENTICAL to the normal build; `[memw] evicted=23897 untex=0 texOOM=0 regFail=0`.
- **Right-eye command-list replay (item 33)**, standing captures (pre-cleanup build with the A/B arms, 2026-12-08): left eye base vs replay IDENTICAL; right eye replay vs per-draw path with the same math IDENTICAL; right eye old path vs replay mae 0.012, 0.004 % of pixels over threshold, max delta 16 (rounding).
- **15-min intro→attract soak** on 82cfbdd (audio_voices 1): every `[memw]` line texOOM=0, untex=0, regFail=0, mainBigKB ≥ 4255; paired timedemo vs a91f5fc: cpu +0.12 ms, standing capture IDENTICAL.
- **Shader binary**: `picasso tgfx_native.v.pica` + `bin2s -H` reproduces the committed `tgfx_native_shbin.h`; the Makefile assembles the shipped shader from the `.pica` source on every build.
- **Not covered**: mono (3D slider down) captures — slider position is physical; owed to the owner's look-test.

### 8.1 Appliance soak, harness v4, on dba4306 (2026-12-09)

perf/o3ds-60fps dba4306 plus the harness overlay `harness_overlay_v4.diff` (scratch:
`/tmp/claude-1000/s/811053539113/scratchpad/harness_overlay_v4.diff`, not in the tree), Old 3DS appliance,
`fps 60` / `tick 30`, realstep on (3DS default), stereo on. Logs: `/tmp/turok_hw_o3v4_<warp>/logs/`
(`boot_cycle1.log`, `hw_ring.csv.log`, `hw_blk.csv.log`). Harness verdict SOAK_OK for all three runs;
no `WATCHDOG` (stall) line in any log; every `[memw]` line has texOOM=0 evOOM=0 untex=0 regFail=0.

| warp | fakeinput | time | resets in the boot log | `[memw]` lines | min mainBigKB | min linFreeKB | presents over 50 ms (< 20 fps), of sampled |
|---|---|---|---|---|---|---|---|
| 2000 | 7 | 90 s | 1 (level entry) | 5 | 5747 | 19415 | 19 of 464 (4 %) |
| 2252 | 5 (forward + fire) | 300 s | 21 reset blocks, 13 of them RESETLEVEL reloads (player deaths) | 13 | 4217 | 17887 | 229 of 1208 (19 %) |
| 7999 | 5 | 300 s | 1 (level entry) | 17 | 5935 | 20813 | 15 of 1469 (1 %) |

The resets column counts `A: reset block done` lines (21) and `A: RESETLEVEL -> Construct` lines (13);
the "47 resets" in the operator's run log counted log lines (`RESETLEVEL|reset block done` matches both
RESETLEVEL lines of each reload plus the reset-block line: 26 + 21), not resets.

Last `[memw]` line of each run:

```
2000  [memw] f=2998 linFreeKB=19415 liveTex=208 gpuTex=208 texKB=1805 retKB=771 texOOM=0 evicted=0 evOOM=0 untex=0 liveMesh=396 regFail=0 mainUsedKB=2363 mainBigKB=5747
2252  [memw] f=7798 linFreeKB=17892 liveTex=340 gpuTex=340 texKB=2709 retKB=1323 texOOM=0 evicted=0 evOOM=0 untex=0 liveMesh=591 regFail=0 mainUsedKB=3402 mainBigKB=4217
7999  [memw] f=10198 linFreeKB=20813 liveTex=104 gpuTex=104 texKB=644 retKB=681 texOOM=0 evicted=0 evOOM=0 untex=0 liveMesh=170 regFail=0 mainUsedKB=2250 mainBigKB=5935
```

Covered: repeated death/respawn (RESETLEVEL reload) and warp/level entry under sustained sub-20 fps
load at 2252, with realstep on. Not covered: enemy regeneration was not specifically exercised (no run
targets a regenerating enemy). These runs are on dba4306, before the realstep accounting changes (27881d7,
0a466a2); the later soaks are 8.2 and 8.3, and the soak of the final tip is 8.0.

### 8.2 Appliance soak on 486c6fe (code identical to 2be6562; before the realstep accounting 0a466a2 and the latent fixes)

**Old 3DS appliance soak of the final tip (2026-12-09).**

**Setup:**
- Build: `486c6fe` (code identical to `2be6562`) with `harness_overlay_v4.diff`.
- Settings: fps 60 / tick 30, realstep on (3DS default), stereo on.
- Run: intro→attract (warp -1, fakeinput 0) for 900 s.

**Result:** `VERDICT: SOAK_OK`.
- The done marker was written at the deadline, so the run completed the full 900 s.
- The frame ring reached present 20820, p50 33.7 ms per present.
- Resets: 24.
- WATCHDOG stalls: 1. It is the known 4.3 s teleporter level reload (`RESETLEVEL Construct` precedes it), not a hang.
- natmat rejects: 0.

`[memw]` (first and last lines in the RAM log; the v4 harness logs every 7th present, so the 768 KB log filled at about frame 10k and dropped 2399 later lines):
```
[memw] f=598 linFreeKB=20668 liveTex=161 gpuTex=161 texKB=1090 retKB=458 texOOM=0 evicted=0 evOOM=0 untex=0 liveMesh=178 regFail=0 mainUsedKB=2317 mainBigKB=5835
[memw] f=9598 linFreeKB=11524 liveTex=926 gpuTex=926 texKB=7892 retKB=1801 texOOM=0 evicted=0 evOOM=0 untex=0 liveMesh=1624 regFail=0 mainUsedKB=3298 mainBigKB=4315
```

`frame_increment` on sampled presents: `finc=50` (one 30 Hz step) 972, `75` 293, `100` 47, other 5, `0` 88 (render-only).

**Related perf/phase2 soaks the same day** (they carry the round-1 gate fixes but not `0a466a2`): `a9b3921` (v5 harness) and `9f38ca4`/`f160170` (v6 harness) each passed 15-min intro→attract soaks (70 and 61 resets, texOOM 0, regFail 0). Each also passed a 300 s warp 2000 forward+fire run.
- The perf/phase2 runs still show main-heap creep over long sessions: mainBigKB 5.7 → 2.1 MB over 15 min. That is tracked as T1 residency work, not as a regression of this branch.


### 8.3 Gameplay soak on 2e7e051 (code identical to 50d56d0; realstep 0a466a2 included, before c8392e2 / 34820b6)

**Old 3DS appliance gameplay soak of the final tip (2026-12-09).**

**Setup:**
- Build: `2e7e051` (code identical to `50d56d0`) with `harness_overlay_v4.diff`.
- Settings: fps 60 / tick 30, realstep on (3DS default), stereo on, `audio_voices` 0 (branch default).

**Warp 2252, fakeinput 5 (forward + fire), 300 s: `VERDICT: SOAK_OK`.**
- Resets: 21 (`reset block done`), with 26 `RESETLEVEL` lines; these are player death/respawn reloads.
- WATCHDOG stalls: 1, a level reload.
- `[memw] f=7798 linFreeKB=17908 liveTex=338 gpuTex=338 texKB=2693 retKB=1323 texOOM=0 evicted=0 evOOM=0 untex=0 liveMesh=591 regFail=0 mainUsedKB=3402 mainBigKB=4222`
- `frame_increment` on sampled presents: `finc=50` 560, `75` 35, `100` 96, `125` 44, `150` 14, `175` 5, `200` 9, `0` 446 (render-only frames). The sub-20 fps stretches step 1.0–2.0, as the realstep design intends.

**Warp 5000, fakeinput 5, 180 s (the enemy-regeneration scenario): `VERDICT: SOAK_OK`.**
- Resets: 8, with 10 `RESETLEVEL` lines.
- WATCHDOG stalls: 1, a level reload.
- `[memw] f=2998 linFreeKB=19312 liveTex=192 texOOM=0 untex=0 liveMesh=579 regFail=0 mainBigKB=4387`
- Regeneration observed: **not directly**. On the host this scenario regenerates a type-1 enemy at about 41–46 s. Its log switches are env vars, which the 3DS lacks, and the appliance's scripted input diverges after the first death, so the event is not confirmed on hardware. What hardware does show: the run completed with no stall, no hang and no abort through 3 minutes of combat and 8 resets at sub-30 fps.

Logs are in `/tmp/turok_hw_o3p2252/logs/` and `/tmp/turok_hw_o3p5000/logs/` (operator machine).

Enemy-regeneration scenario, found on the host (`TUROK_REGENLOG=1 TUROK_REGENSTATE=1`, which are host-only
env switches, `TUROK_FPS=60 TUROK_TICK_FPS=30`, 50d56d0): of warps 1000 2000 2252 3000 4008 5000 6000 7999
8000 with fakeinput 5 for 10800 presents, only warp 5000 regenerates an enemy. A type-1 enemy at about
(-8400, 6656, -3900) dies and regenerates once (`m_Regenerate` 1 -> 0) at game frame 1229-1383 (about
41-46 s of logic time), re-engages within about 6 s (agitation 0 -> 299, appearance fades 6.6 -> 0) and
takes damage from the scripted fire:

```
[REGEN] frame=1229 type=1 regenLeft=0 pos=(-8346,6656,-3896) tf3=0x0 tf=0x6da0119 intAnim=0
[REGENST] f=1230 type=1 agit=0 hp=50 vis=1 gone=2097152 sf=0xc000140 sf2=0x10 appear=6.6 itimer=4.87 t1=0.00
[REGENST] f=1410 type=1 agit=299 hp=50 vis=1 gone=0 sf=0x8000148 sf2=0x12 appear=6.6 itimer=0.00 t1=0.10
[REGENST] f=1500 type=1 agit=299 hp=50 vis=1 gone=0 sf=0x8002240 sf2=0x10 appear=0.0 itimer=0.00 t1=0.00
[REGENST] f=2130 type=1 agit=299 hp=26 vis=1 gone=0 sf=0x8000150 sf2=0x10 appear=0.0 itimer=0.00 t1=0.00
```

## 9. Still open at 34820b6

- Enemy regeneration is verified on the host (4.2, warp 5000) but not observed on hardware: the log
  switches are host-only env vars and the scripted input diverges after the first death on the appliance.
- 3D-slider-down (mono) capture: an owner look-test (the slider is physical). The right-eye replay is pinned
  to citro3d 1.7.1-2 (6.1).
- ARM11 SCTLR.U=1 / A=0: established by the hardware runs (3.1), no primary source retrieved.
- 3DS libaudio heap headroom: computed statically (5.1), not measured on a device.
- Voice mode (`audio_voices 1`, off by default): not bit-identical to the software mixer by design; level
  agreement within 0.2 dB overall on the host A/B (cd17e4f).
- The min 3/4 intro cinematics run ahead of wall time (1.4-1.5x at fps 30), in both arms; predates realstep
  (4.1).
- Main-heap creep over long sessions (mainBigKB 5.7 -> 2.1 MB over 15 min on perf/phase2) is tracked as T1
  residency work, not as a regression of this branch. (T1 merged into perf/phase2; mainBigKB plateaus at 4.0 MB over a
  30-min, 93-level soak.)

## 10. After the merge (master e8f41f1, 2026-12-09)

The final gate returned UNCERTAIN with no defect found. Its open items, answered:

- **PC rendering after the tgfx_gl split:** `tools/golden_capture.sh` at d22efb3 and at e8f41f1 (GFX=egl,
  same ROM): all 16 scenes pixel-identical (ImageMagick `compare -metric AE` = 0 for each).
- **4.33 s reload stall** (fix/reload-stall f50f340, merged into perf/phase2 at 36b53b7): appliance A/B
  at fps 30 / tick 0, warp 2252, fake input 5, 300 s, about 22 reloads per build. Frames of 4 s or more:
  f160170 0, c145b2b 4, fix 0. Frames of 500 ms or more: 15 / 18 / 8, totalling 15.5 / 28.7 / 6.4 s.
- **`lrintf` in the reverb mixer** (voice_soft.c, R2/R6): being replaced with an integer Q15 mixer on
  fix/voice-soft-q15; the gains are Q15 at the source (turoksnd/abi/env.c `_voiceGains`).
- **Right-eye replay pixel equivalence at the final tip:** still owed (an appliance right-eye capture
  against a per-draw right eye, plus the owner's slider-down look test).

## Appendix: Superseded

Earlier rounds of this document, verbatim. They describe older tips (82cfbdd, 2be6562, 50d56d0) and are kept
as history; where they disagree with sections 1-9, sections 1-9 are current. Headings are demoted one level.

### Round 1 introduction (82cfbdd)

Closes the "Evidence missing" gaps of the merge-review gate
(`reverse-pr-merge-master-20261208-221517.log`). All output below was produced on 2026-12-08 on the
host (GCC host build, devkitARM 15.2.0 for the 3DS side). The 3DS device was not contacted. Output is
trimmed to the verdict lines. Two fix commits (tgfx_tex_create NULL texels, turok_align comment +
check script) sit on top of 82cfbdd; the head used for the golden/audio runs is noted per section.

### 1a. Host golden captures, d22efb3 vs 82cfbdd

Both built with `GFX=egl tools/build_port.sh` (unique `TUROK_OUT`, ROM and cartdata symlinked), captured with
`tools/golden_capture.sh --no-build --bin <turok> --out <dir>` (16 scenes), compared with `cmp`.

```
fx6000 fxglare fxtocolor fxtotrans map particles pause pflame sun tint title
w0-nohud w0 w2000 w6000 w8000   -> 16/16 IDENTICAL (cmp, byte for byte)
```

No scene differs, so no `ppm_ab` numbers are needed. The same 16/16 holds for the final head
(bc571eb, after the `tgfx_tex_create` fix), so that fix does not change host output.
Caveat: these goldens use `TUROK_TICK_FPS=0`, i.e. no render-only frames and no realstep; see 1f.

### 1b. `CONFIGS="3ds host" tools/verify_identical.sh` on the cleanup commits

Each commit X was checked out in a scratch worktree and compared with X^ (the script compares BASE_REF
with the working tree), using this branch's copy of the script so the flags are the same.

```
=== b0e5b05 (base b0e5b05^)  gl/NN_*.inc split
IDENTICAL  3ds (218 objects + linked binary)
IDENTICAL  host (218 objects + linked binary)
=== 1393dcf (base 1393dcf^)  comment pass part 1
IDENTICAL  3ds (218 objects + linked binary)
IDENTICAL  host (218 objects + linked binary)
=== 6c80bad (base 6c80bad^)  comment pass part 2
IDENTICAL  3ds (218 objects + linked binary)
IDENTICAL  host (218 objects + linked binary)
```

### 1c. Census gates (3DS ELF built with `make -f Makefile.3ds BUILD=/tmp/b3ds_ev all`)

```
tools/pristine_census.sh   -> TOTAL 617 files ... ; WITHIN BUDGET
tools/gbi_census.sh        -> CLEAN: no game TU emits a GBI command in the native build
NM=/opt/devkitpro/devkitARM/bin/arm-none-eabi-nm tools/check_no_fast3d.sh /tmp/b3ds_ev/turok.elf
                           -> check_no_fast3d: PASS - no rasteriser linked; residue matches the 12-function contract
```

### 1d. `tools/test_matreg.c`

Built per its header comment: `cc -O1 -I port/src tools/test_matreg.c -o /tmp/test_matreg`.

```
draws=800000 mismatches=0 max_registry=1391      (exit 0)
```

### 1e. Audio heap headroom (temporary instrumentation, not committed)

A one-line `dprintf` of `hp.cur - hp.base` against `AUDIO_HEAP_SIZE` after `turokVoiceSetup`, at the end of
`initAudio`, host `GFX=egl` build, 60 frames. `audio_voices 1` used a real voice pack built with
`tools/build_voicepack.sh` from the retail ROM (the pack loaded: "243 samples (1388 KB)").

| tree | audio_voices | used | AUDIO_HEAP_SIZE | headroom |
|---|---|---|---|---|
| d22efb3 | 0 | 281776 | 299008 | 17232 |
| d22efb3 | 1 (no such mode on base; same value) | 281776 | 299008 | 17232 |
| 82cfbdd | 0 | 282928 | 299008 | 16080 |
| 82cfbdd | 1 (pack loaded) | 282928 | 299008 | 16080 |

The range costs 1152 bytes of heap (the `ALEnvMixer` growth, matching the reviewer's ~1.1 KB estimate).
Headroom on 82cfbdd is 16080 bytes, above the ~8 KB threshold, so `AUDIO_HEAP_SIZE` is NOT changed.
The voice-mode setup allocates nothing from the libaudio heap. This is the host figure; the heap layout is
the same code on the 3DS, but the number was not measured there.
Not done: a base-versus-head audio WAV comparison (`tools/audio_ab.sh`), since `TUROK_AUDIO_LOCKSTEP` is
not on base.

### 1f. dettick / statehash determinism

`tools/dettick_ab.sh` exists only inside the range, so base vs head is impossible. Head-vs-head (the same
binary twice, as the tool documents) proves the mode is deterministic:

```
tools/dettick_ab.sh /tmp/ev_out_head2/turok /tmp/ev_out_head2/turok     (head = bc571eb)
dettick: warp 0: hash=SAME(300 lines) frame=SAME
dettick: warp 2000: hash=SAME(300 lines) frame=SAME
dettick: warp 6000: hash=SAME(300 lines) frame=SAME
dettick: IDENTICAL
```

Note the tool forces realstep off on the host (`DETTICK_ON()`), so it says nothing about realstep.

### 2. Small fixes (separate commits)

- `2840147` GL `tgfx_tex_create`: `if (!texels) return TGFX_NULL;` after the dedup block; contract documented
  at the prototype in `port/include/turok_gfx.h`. Host goldens re-captured: 16/16 identical to d22efb3.
- `bc571eb` `port/include/turok_align.h` comment corrected (scene.c:516, geometry.c:2863/2935,
  wallcoll.c:30-31 touch byte-parsed buffers) and `tools/check_unaligned_stores.sh` added. It recompiles
  those TUs with the exact Makefile.3ds command plus `-g`, disassembles with `--inlines`, and fails on
  ldm/stm/ldrd/strd/vldr/vstr/vldm/vstm/vld1/vst1 at those lines (or if a site yields no instructions).
  The matcher was checked to flag an `ldmia` sample line.

```
$ tools/check_unaligned_stores.sh /tmp/b3ds_ev
ok    src/PR/tengine/geometry.c:2863: 2 insns, mem ops: 1 str
ok    src/PR/tengine/geometry.c:2935: 3 insns, mem ops: 1 str
ok    src/PR/tengine/scene.c:516: 15 insns, mem ops: 5 ldr 5 str
ok    src/PR/tengine/wallcoll.c:30: 3 insns, mem ops: 3 str
ok    src/PR/tengine/wallcoll.c:31: 6 insns, mem ops: 3 ldr 3 str
check_unaligned_stores: PASS
```

This is objdump output (not hand-decoding) for one compiler configuration (GCC 15.2.0, `-O2`). The
script is not wired into another gate; run it after any toolchain bump.

### Gate fixes after reverse-pr-merge-master-20261209-112317 (FAIL), 2026-12-09

Four commits on dba4306, one per finding. Host GCC, devkitARM GCC 15.2.0; no device contact.

1. `2f76e0e` voicepack validator (the blocker). `turokVoiceFrames` computes in 64 bits; `turokVoicePackOpen`
   requires each part's count to be the one its loop gives (non-zero, <= nsamples), the parts' frames to
   add up to exactly `dataBytes` (64-bit sum), every sample's data to lie inside the file after the index,
   in index order, without overlap, ending below 4 GiB, and `totalSamples` to match. The loop test no
   longer wraps on `loopStart + 16`. Malformed packs are still rejected with the documented code (-4 for
   parts/data) and not used. `tools/test_voicepack.sh [voices.pak]` (ASan/UBSan when available) also
   checks that every part of an accepted pack lies inside the file. Against the dba4306 header, 8 rows
   fail, the reviewer's wrap case among them (`rc=0`).

```
$ tools/test_voicepack.sh /tmp/kilo/ahw_vp/voices.pak
ok   well-formed synthetic pack                     rc=0 (want 0)
ok   wrap: count 0xFFFFFFF3, dataBytes 0            rc=-4 (want -4)
ok   wrap: part count 0xFFFFFFFF > nsamples         rc=-4 (want -4)
ok   part count disagrees with nsamples             rc=-4 (want -4)
ok   loop part count disagrees with loop            rc=-4 (want -4)
ok   nparts disagrees with loop                     rc=-4 (want -4)
ok   zero bytes: empty sample                       rc=-4 (want -4)
ok   zero bytes: 100 samples, dataBytes 0           rc=-4 (want -4)
ok   offset past end: at the end of the file        rc=-4 (want -4)
ok   offset past end: last sample overruns by 8     rc=-4 (want -4)
ok   offset past end: offset + bytes wraps uint32   rc=-4 (want -4)
ok   offset inside the index                        rc=-4 (want -4)
ok   overlapping: two samples share data            rc=-4 (want -4)
ok   overlapping: by one frame                      rc=-4 (want -4)
ok   truncated header (31 bytes)                    rc=-1 (want -1)
ok   truncated index                                rc=-2 (want -2)
ok   truncated data (one byte short)                rc=-4 (want -4)
ok   wrong version                                  rc=-1 (want -1)
ok   header dataOffset not after the index          rc=-2 (want -2)
ok   header totalSamples mismatch                   rc=-4 (want -4)
ok   index out of order                             rc=-3 (want -3)
ok   loopStart + 16 wraps: still a whole sample     rc=0 (want 0)
ok   real pack /tmp/kilo/ahw_vp/voices.pak: 243 samples, 1421448 bytes, rc=0
ok   real pack minus its last byte                    rc=-4 (want -4)
test_voicepack: PASS
```

2. `27881d7` realstep floor (superseded by 0a466a2, which keeps its jitter fix and also serves the minimum-1 front-end sites; see "Gate outputs at 2be6562").

3. `53d0729` `tools/check_unaligned_stores.sh` now covers all 21 constant-size `turok_memcpy_unaligned`
   sites. Sites are found in the source by name and matched to their function through objdump's
   `inlined by <file>:<line> (<fn>)` markers, so line drift needs no edit; `SITES` lists `<file> <function>`
   per call and the gate fails if the source and the list disagree. A multi-word/dual/VFP/NEON load fails
   unless sp- or pc-based; such a store fails unless sp-based or into a named object (`&local`). Every
   site loads the byte-parsed side with single `ldr` and stores a buffer destination with single `str`;
   the `stmia` at the 16 named-destination sites writes the aligned stack local (e.g. map.c:133
   `add ip, sp, #12` ... `stmia ip!, {r0, r1, r2}`), and the `vldr`s are `[sp, #..]` reads of that local.
   No site is unsafe. Checked to fail on a scalarised struct copy at map.c:133 (`vldr s14, [r1, #8]`
   from the corner pointer), a dropped `SITES` row and synthetic `ldmia`/`ldrd`/`stmia`-to-buffer lines,
   and to pass with map.c shifted by two lines. Limit: a load the compiler merges into another line's
   code (CSE) is attributed to that line; the one such case (wallcoll.c:30, loads shared with line 26)
   reuses `turok_rd_f32`'s single `ldr`s.

```
$ tools/check_unaligned_stores.sh /tmp/kilo/b3ds_gatefix2        (fresh 3DS build of 515ffeb)
ok    src/PR/tengine/geometry.c:2837 (CGeometry__MorphInc, dest buffer): 2 insns, mem ops: 1 str 
ok    src/PR/tengine/geometry.c:2909 (CGeometry__Morph, dest buffer): 3 insns, mem ops: 1 str 
ok    src/PR/tengine/map.c:133 (DoRevealMap, dest named): 6 insns, mem ops: 4 ldr 1 stmia 
ok    src/PR/tengine/map.c:134 (DoRevealMap, dest named): 5 insns, mem ops: 4 ldr 1 stmia 
ok    src/PR/tengine/map.c:135 (DoRevealMap, dest named): 5 insns, mem ops: 4 ldr 1 stmia 
ok    src/PR/tengine/map.c:708 (DoDrawMap, dest named): 6 insns, mem ops: 4 ldr 1 stmia 
ok    src/PR/tengine/map.c:730 (DoDrawMap, dest named): 8 insns, mem ops: 4 ldr 1 stmia 2 vldr 
ok    src/PR/tengine/map.c:805 (DoDrawMap, dest named): 9 insns, mem ops: 4 ldr 1 stmia 3 vldr 
ok    src/PR/tengine/map.c:806 (DoDrawMap, dest named): 5 insns, mem ops: 3 ldr 1 stmia 
ok    src/PR/tengine/romstruc.c:663 (CGameRegion__GetGroundNormal, dest named): 6 insns, mem ops: 3 ldr 1 stmia 1 str 
ok    src/PR/tengine/romstruc.c:664 (CGameRegion__GetGroundNormal, dest named): 5 insns, mem ops: 3 ldr 1 stmia 
ok    src/PR/tengine/romstruc.c:665 (CGameRegion__GetGroundNormal, dest named): 6 insns, mem ops: 3 ldr 1 stmia 
ok    src/PR/tengine/romstruc.c:749 (CGameRegion__GetGroundHeight, dest named): 5 insns, mem ops: 3 ldr 1 stmia 
ok    src/PR/tengine/romstruc.c:894 (CGameRegion__GetGroundIntersection, dest named): 6 insns, mem ops: 4 ldrne 1 stmiane 
ok    src/PR/tengine/romstruc.c:3212 (CGameObjectInstance__CalculateOrientationMatrix, dest named): 9 insns, mem ops: 6 ldr 2 stmia 
ok    src/PR/tengine/scene.c:516 (CScene__WarpPointsReceived, dest buffer): 15 insns, mem ops: 5 ldr 5 str 
ok    src/PR/tengine/unicol.c:720 (CCollide__IntersectCylinder, dest named): 7 insns, mem ops: 3 ldr 1 stmia 2 vldr 
ok    src/PR/tengine/wallcoll.c:30 (CLine__Construct, dest buffer): 3 insns, mem ops: 3 str 
ok    src/PR/tengine/wallcoll.c:31 (CLine__Construct, dest buffer): 6 insns, mem ops: 3 ldr 3 str 
ok    src/PR/tengine/wradcol.c:77 (CWallRadiusCollision2__Recurse, dest named): 5 insns, mem ops: 3 ldr 1 stmia 
ok    src/PR/tengine/wradcol.c:78 (CWallRadiusCollision2__Recurse, dest named): 4 insns, mem ops: 3 ldr 1 stmia 
check_unaligned_stores: PASS
```

4. `515ffeb` material lookup table: a static assert ties `MAX_NAT_MATS_HARD` (4096) to the table's 0xFFFE
   index limit, and `c3d_matreg_rebuild` drops the table (linear-scan fallback) for any larger capacity.
   With the 4096 ceiling the check folds away (see verify_identical below).

`VERIFY_DIR=/tmp/kilo/verify_gatefix tools/verify_identical.sh dba4306` (work tree = 515ffeb):

```
DIFFERS    3ds  objects: ./port/src/os_shim.c.o ./port/src/tgfx_c3d.c.o ./port/src/turok_voice.c.o ./port/src/voice_3ds.c.o ./port/src/voice_soft.c.o  linked:DIFF
DIFFERS    host  objects: ./port_os_shim.o ./port_turok_voice.o ./port_voice_soft.o  linked:DIFF
```

Each difference is intended: `os_shim` (`osViSwapBuffer`, the inlined realstep step); `turok_voice`
(`turokVoiceSetup`, the inlined validator); `voice_soft` (`enterPart`, `softVoiceFrame`) and `voice_3ds`
(`turokVoiceFrame`): the 64-bit `turokVoiceFrames` and the non-wrapping loop test inlined through
`turokVoicePackPart`; `tgfx_c3d` (3DS only): one compare in `c3d_native_stage_mat` with its operands
swapped (`cmp r2, r1; bcc` -> `cmp r1, r2; bhi`, same condition), the new capacity check folded away.
Every other object is identical. The voice objects run only with `audio_voices 1` (default 0); the
PC default build runs realstep only with `realstep 1`.

Host goldens, `GFX=egl` builds of dba4306 and 515ffeb, `tools/golden_capture.sh --no-build`: 16/16 scenes
byte-identical (`cmp`). Gates on 515ffeb: `check_hwi_sites` PASS (96 marker lines, ceiling 96),
`gbi_census` CLEAN, `check_no_fast3d` PASS on the fresh 3DS ELF, `pristine_census` WITHIN BUDGET,
`test_realstep` PASS, `test_voicepack` PASS, `make -f Makefile.3ds` builds `turok.3dsx`.

### Still open (round 1, superseded by section 9)

- No Old-3DS hardware captures (texture residency, VBO retention, right-eye command-list replay, both
  eyes and the 3D slider); the device was off limits. The `.pica` vs `tgfx_native_shbin.h` match was not checked.
- No base-vs-head audio capture.
- No combined-branch frame check beyond the host goldens (which are 3DS-neutral by construction).

### Gate outputs at 2be6562 (2026-12-09; superseded by "Gate outputs at 50d56d0")

For reverse-pr-merge-master-20261209-115549 (UNCERTAIN: the reviewer could run only read-only git). 2be6562
is the final code commit of perf/o3ds-60fps; the commit that adds this section changes only this file.
Every output below was produced on the host on 2026-12-09 from 2be6562 with scratch build directories
(`TUROK_OUT=/tmp/kilo/out_tip`, 3DS `BUILD=/tmp/kilo/b3ds_tip`, a fresh `make -f Makefile.3ds all`), GCC
host, devkitARM GCC 15.2.0. Literal stdout unless marked as trimmed.

#### Fixes in this round (one commit each)

| commit | finding | change |
|---|---|---|
| 1663b52 | voicepack decode overflow | `turokVoiceDecode` sums in `int64_t`; `turokVoicePackOpen` rejects a frame whose predictor index is 8-15 (past `coefs[16]`); the decoder masks it to 3 bits. Coefficients are not bounded: with the 64-bit sum every int16 value decodes correctly. The real pack decodes identically to the 32-bit formula (2445194 samples). |
| 8ab8f85 | layout assert only in the host test | `_Static_assert` of `sizeof(TurokVoiceSample) == 96` and the coefs/nparts/part offsets in `turok_voicepack.h`, compiled by every TU that reads a pack, 3DS included. |
| 2f6ad01 | SD I/O on the audio thread | `turokVoiceResolve` only records the first 8 misses; `turokVoiceReport()` writes them on the main thread (`audioFlushReport` on the 3DS, `osViSwapBuffer` on the PC). Checked on the host with a pack missing every other sample. |
| acf8cf8 | ungated libaudio additions | `turoksnd/abi` is the original SGI libaudio source (IRIX smake Makefile still in the tree), built by the port with `-DPLATFORM_PORT=1`. The `turok_voice.h` include is now under `PLATFORM_PORT`, the seven `ALEnvMixer` fields and the `vidx` store under `TUROK_VOICES`. All 105 TUs compile without `PLATFORM_PORT` (before: `env.c` failed on `turok_voice.h`). `ALEnvMixer` 76 bytes off-port, 112 on the port. Host audio heap after `initAudio`: used 282928 of 299008, headroom 16080 bytes (audio_voices 0 and 1); d22efb3 used 281776 (+1152 = 32 voices x 36 bytes). |
| 0a466a2 | realstep vs minimum-1 sites | the wall-clock budget described in the realstep owner section; `test_realstep.c` rows for `CALC_FRAMERATE(1)`, `(2)`, `(3)`, `(4)`. |
| 2be6562 | merged loads outside the call-site lines | `check_unaligned_stores.sh` scans the full body of every call-site section; triage below. |

Host measurement of 0a466a2, `realstep 1`, `GFX=egl` headless, windows of 120 presents, game time from
`frame_increment` per present (a temporary instrument, not committed), game/wall:

| screen (engine mode) | fps / tick | acf8cf8 (before) | 0a466a2 (after) |
|---|---|---|---|
| LEGALSCREEN (min 1) | 60 / 0 | 1.95 | 0.99 |
| TITLE (min 1) | 60 / 0 | 1.99 | 1.00 |
| TITLE (min 1) | 60 / 30 | 1.99 | 1.00 |
| TITLE (min 1) | 30 / 0 | 1.00 | 1.00 |
| GAME warp 2000 (min 2) | 60 / 30 | 1.00 | 1.00 |
| GAME warp 2000 (min 2) | 30 / 0 | 1.00 | 1.00 |
| INTRO cinematic (UpdateGAME, min 3/4) | 30 / 0 | 1.40-1.50 | 1.40-1.50 |

The intro cinematic runs ahead in both arms: its minimum (3 or 4 fields) exceeds the 2-field present
interval, and the port does not hold a frame on screen for `m_nPredictFields` fields as the N64
scheduler did. That predates realstep (with `n_fields` 0, `CALC_FRAMERATE(3)` was 3 per present too) and
is not changed here; it is the FLOOR case documented in `turok_realstep.h`.

#### tools/test_realstep.sh

```
min2 uneven 2,2,6,2,8,2                      @60Hz  presents=6   wall=  22.00 game=   22 (game/wall 1.000)  max frame_increment 2.00
min2 uneven 2,2,6,2,8,2                      @50Hz  presents=6   wall=  22.00 game=   22 (game/wall 1.000)  max frame_increment 2.40
min2 sustained 6,6,6,6                       @60Hz  presents=8   wall=  48.00 game=   48 (game/wall 1.000)  max frame_increment 1.50
min2 sustained 6,6,6,6                       @50Hz  presents=8   wall=  48.00 game=   48 (game/wall 1.000)  max frame_increment 1.80
min2 12-field hitch 2,2,12,2,2               @60Hz  presents=5   wall=  20.00 game=   10 (game/wall 0.500)  max frame_increment 0.50
min2 12-field hitch 2,2,12,2,2               @50Hz  presents=5   wall=  20.00 game=   10 (game/wall 0.500)  max frame_increment 0.60
min2 1 s hitch (60 fields)                   @60Hz  presents=5   wall=  68.00 game=   10 (game/wall 0.147)  max frame_increment 0.50
min2 1 s hitch (60 fields)                   @50Hz  presents=5   wall=  68.00 game=   10 (game/wall 0.147)  max frame_increment 0.60
min2 cap edge 8,9,8                          @60Hz  presents=3   wall=  25.00 game=   18 (game/wall 0.720)  max frame_increment 2.00
min2 cap edge 8,9,8                          @50Hz  presents=3   wall=  25.00 game=   18 (game/wall 0.720)  max frame_increment 2.40
min2 jitter 2.0-7.5 x600                     @60Hz  presents=600 wall=2864.91 game= 2864 (game/wall 1.000)  max frame_increment 2.00
min2 jitter 2.0-7.5 x600                     @50Hz  presents=600 wall=2864.91 game= 2864 (game/wall 1.000)  max frame_increment 2.40
min2 alternating 1.98/2.02 x600              @60Hz  presents=600 wall=1200.00 game= 1200 (game/wall 1.000)  max frame_increment 0.50
min2 alternating 1.98/2.02 x600              @50Hz  presents=600 wall=1200.00 game= 1200 (game/wall 1.000)  max frame_increment 0.60
min2 alternating 1.5/3.0 x600                @60Hz  presents=600 wall=1350.00 game= 1350 (game/wall 1.000)  max frame_increment 0.75
min2 alternating 1.5/3.0 x600                @50Hz  presents=600 wall=1350.00 game= 1350 (game/wall 1.000)  max frame_increment 0.90
min2 vsync 30, timestamp jitter +-0.1 x600   @60Hz  presents=600 wall=1200.08 game= 1200 (game/wall 1.000)  max frame_increment 0.50
min2 vsync 30, timestamp jitter +-0.1 x600   @50Hz  presents=600 wall=1200.08 game= 1200 (game/wall 1.000)  max frame_increment 0.60
min2 bursts 0.5,0.5,5 x600                   @60Hz  presents=600 wall=1200.00 game= 1200 (game/wall 1.000)  max frame_increment 0.50
min2 bursts 0.5,0.5,5 x600                   @50Hz  presents=600 wall=1200.00 game= 1200 (game/wall 1.000)  max frame_increment 0.60
min2 1-field presents, logic each FLOOR      @60Hz  presents=6   wall=   6.00 game=   12 (game/wall 2.000)  max frame_increment 0.50
min2 1-field presents, logic each FLOOR      @50Hz  presents=6   wall=   6.00 game=   12 (game/wall 2.000)  max frame_increment 0.60
min2 fps60 tick30 1-field presents x600      @60Hz  presents=600 wall= 600.00 game=  600 (game/wall 1.000)  max frame_increment 0.50
min2 fps60 tick30 1-field presents x600      @50Hz  presents=600 wall= 600.00 game=  600 (game/wall 1.000)  max frame_increment 0.60
min2 fps60 tick30 timestamp jitter +-0.05    @60Hz  presents=600 wall= 599.96 game=  600 (game/wall 1.000)  max frame_increment 0.50
min2 fps60 tick30 timestamp jitter +-0.05    @50Hz  presents=600 wall= 599.96 game=  600 (game/wall 1.000)  max frame_increment 0.60
min1 front-end fps 60 x600                   @60Hz  presents=600 wall= 600.00 game=  600 (game/wall 1.000)  max frame_increment 0.25
min1 front-end fps 60 x600                   @50Hz  presents=600 wall= 600.00 game=  600 (game/wall 1.000)  max frame_increment 0.30
min1 front-end fps 30 x600                   @60Hz  presents=600 wall=1200.00 game= 1200 (game/wall 1.000)  max frame_increment 0.50
min1 front-end fps 30 x600                   @50Hz  presents=600 wall=1200.00 game= 1200 (game/wall 1.000)  max frame_increment 0.60
min1 alternating 0.98/1.02 x600              @60Hz  presents=600 wall= 600.00 game=  600 (game/wall 1.000)  max frame_increment 0.25
min1 alternating 0.98/1.02 x600              @50Hz  presents=600 wall= 600.00 game=  600 (game/wall 1.000)  max frame_increment 0.30
min1 jitter 1.0-5.0 x600                     @60Hz  presents=600 wall=1799.89 game= 1799 (game/wall 1.000)  max frame_increment 1.25
min1 jitter 1.0-5.0 x600                     @50Hz  presents=600 wall=1799.89 game= 1799 (game/wall 1.000)  max frame_increment 1.50
min1 12-field hitch 1,1,12,1,1               @60Hz  presents=5   wall=  16.00 game=    6 (game/wall 0.375)  max frame_increment 0.50
min1 12-field hitch 1,1,12,1,1               @50Hz  presents=5   wall=  16.00 game=    6 (game/wall 0.375)  max frame_increment 0.60
min1 half-field presents (fps 120) FLOOR     @60Hz  presents=6   wall=   3.00 game=    6 (game/wall 2.000)  max frame_increment 0.25
min1 half-field presents (fps 120) FLOOR     @50Hz  presents=6   wall=   3.00 game=    6 (game/wall 2.000)  max frame_increment 0.30
min3 jitter 3.0-7.5 x600                     @60Hz  presents=600 wall=3158.75 game= 3158 (game/wall 1.000)  max frame_increment 2.00
min3 jitter 3.0-7.5 x600                     @50Hz  presents=600 wall=3158.75 game= 3158 (game/wall 1.000)  max frame_increment 2.40
min3 sustained 3                             @60Hz  presents=6   wall=  18.00 game=   18 (game/wall 1.000)  max frame_increment 0.75
min3 sustained 3                             @50Hz  presents=6   wall=  18.00 game=   18 (game/wall 1.000)  max frame_increment 0.90
min3 2-field presents (fps 30) FLOOR         @60Hz  presents=6   wall=  12.00 game=   18 (game/wall 1.500)  max frame_increment 0.75
min3 2-field presents (fps 30) FLOOR         @50Hz  presents=6   wall=  12.00 game=   18 (game/wall 1.500)  max frame_increment 0.90
min4 jitter 4.0-7.5 x600                     @60Hz  presents=600 wall=3463.73 game= 3463 (game/wall 1.000)  max frame_increment 2.00
min4 jitter 4.0-7.5 x600                     @50Hz  presents=600 wall=3463.73 game= 3463 (game/wall 1.000)  max frame_increment 2.40
min4 uneven 4,5,6,4                          @60Hz  presents=4   wall=  19.00 game=   19 (game/wall 1.000)  max frame_increment 1.50
min4 uneven 4,5,6,4                          @50Hz  presents=4   wall=  19.00 game=   19 (game/wall 1.000)  max frame_increment 1.80
min4 2-field presents (fps 30) FLOOR         @60Hz  presents=6   wall=  12.00 game=   24 (game/wall 2.000)  max frame_increment 1.00
min4 2-field presents (fps 30) FLOOR         @50Hz  presents=6   wall=  12.00 game=   24 (game/wall 2.000)  max frame_increment 1.20
test_realstep: PASS
(exit 0)
```

Mutations of `turok_realstep_fields`, each must fail (FAIL lines): offer floored at 2, the 27881d7 rule
at every site (8); no debt (2); clamp a 9+ field gap to 8 instead of a hitch (8); drop the carry (22);
unclamped debt (6); ignore the consumed fields (48).

#### tools/test_voicepack.sh /tmp/kilo/ahw_vp/voices.pak

```
ok   well-formed synthetic pack                     rc=0 (want 0)
ok   wrap: count 0xFFFFFFF3, dataBytes 0            rc=-4 (want -4)
ok   wrap: part count 0xFFFFFFFF > nsamples         rc=-4 (want -4)
ok   part count disagrees with nsamples             rc=-4 (want -4)
ok   loop part count disagrees with loop            rc=-4 (want -4)
ok   nparts disagrees with loop                     rc=-4 (want -4)
ok   zero bytes: empty sample                       rc=-4 (want -4)
ok   zero bytes: 100 samples, dataBytes 0           rc=-4 (want -4)
ok   offset past end: at the end of the file        rc=-4 (want -4)
ok   offset past end: last sample overruns by 8     rc=-4 (want -4)
ok   offset past end: offset + bytes wraps uint32   rc=-4 (want -4)
ok   offset inside the index                        rc=-4 (want -4)
ok   overlapping: two samples share data            rc=-4 (want -4)
ok   overlapping: by one frame                      rc=-4 (want -4)
ok   truncated header (31 bytes)                    rc=-1 (want -1)
ok   truncated index                                rc=-2 (want -2)
ok   truncated data (one byte short)                rc=-4 (want -4)
ok   wrong version                                  rc=-1 (want -1)
ok   header dataOffset not after the index          rc=-2 (want -2)
ok   header totalSamples mismatch                   rc=-4 (want -4)
ok   index out of order                             rc=-3 (want -3)
ok   loopStart + 16 wraps: still a whole sample     rc=0 (want 0)
ok   frame predictor 8 (past coefs[16])             rc=-4 (want -4)
ok   last frame predictor 15                        rc=-4 (want -4)
ok   frame predictor 7 (valid)                      rc=0 (want 0)
ok   decode with int16-extreme coefficients and history: no overflow, clamped
ok   real pack /tmp/kilo/ahw_vp/voices.pak: 243 samples, 1421448 bytes, rc=0
ok   real pack decode: 2445194 samples, 0 differ from the 32-bit formula
ok   real pack minus its last byte                    rc=-4 (want -4)
test_voicepack: PASS
(exit 0)
```

#### tools/check_hwi_sites.sh

```
check_hwi_sites: PASS - 96 marker lines in 12 files (ceiling 96); TUROK_HW_HARNESS only in port/include/turok_hwinstr.h
(exit 0)
```

#### tools/pristine_census.sh (last lines)

```
TOTAL                        618  214980  33776   967   156   63   190   296

WITHIN BUDGET
(exit 0)
```

#### tools/check_unaligned_stores.sh /tmp/kilo/b3ds_tip (fresh 3DS build of 2be6562)

```
ok    src/PR/tengine/geometry.c:2837 (CGeometry__MorphInc, dest buffer): 2 insns, mem ops: 1 str 
ok    src/PR/tengine/geometry.c:2909 (CGeometry__Morph, dest buffer): 3 insns, mem ops: 1 str 
ok    body CGeometry__Morph: 0 non-sp accesses, all triaged (fingerprint da39a3ee5e)
ok    body CGeometry__MorphInc: 0 non-sp accesses, all triaged (fingerprint da39a3ee5e)
ok    src/PR/tengine/map.c:133 (DoRevealMap, dest named): 6 insns, mem ops: 4 ldr 1 stmia 
ok    src/PR/tengine/map.c:134 (DoRevealMap, dest named): 5 insns, mem ops: 4 ldr 1 stmia 
ok    src/PR/tengine/map.c:135 (DoRevealMap, dest named): 5 insns, mem ops: 4 ldr 1 stmia 
ok    src/PR/tengine/map.c:708 (DoDrawMap, dest named): 6 insns, mem ops: 4 ldr 1 stmia 
ok    src/PR/tengine/map.c:730 (DoDrawMap, dest named): 8 insns, mem ops: 4 ldr 1 stmia 2 vldr 
ok    src/PR/tengine/map.c:805 (DoDrawMap, dest named): 9 insns, mem ops: 4 ldr 1 stmia 3 vldr 
ok    src/PR/tengine/map.c:806 (DoDrawMap, dest named): 5 insns, mem ops: 3 ldr 1 stmia 
ok    body DoDrawMap.part.0.isra.0: 11 non-sp accesses, all triaged (fingerprint 18b4876dbe)
ok    body DoRevealMap: 1 non-sp accesses, all triaged (fingerprint 9e329ac751)
ok    src/PR/tengine/romstruc.c:663 (CGameRegion__GetGroundNormal, dest named): 6 insns, mem ops: 3 ldr 1 stmia 1 str 
ok    src/PR/tengine/romstruc.c:664 (CGameRegion__GetGroundNormal, dest named): 5 insns, mem ops: 3 ldr 1 stmia 
ok    src/PR/tengine/romstruc.c:665 (CGameRegion__GetGroundNormal, dest named): 6 insns, mem ops: 3 ldr 1 stmia 
ok    src/PR/tengine/romstruc.c:749 (CGameRegion__GetGroundHeight, dest named): 5 insns, mem ops: 3 ldr 1 stmia 
ok    src/PR/tengine/romstruc.c:894 (CGameRegion__GetGroundIntersection, dest named): 6 insns, mem ops: 4 ldrne 1 stmiane 
ok    src/PR/tengine/romstruc.c:3212 (CGameObjectInstance__CalculateOrientationMatrix, dest named): 9 insns, mem ops: 6 ldr 2 stmia 
ok    body CGameObjectInstance__CalculateOrientationMatrix: 33 non-sp accesses, all triaged (fingerprint 5cf59f6aae)
ok    body CGameRegion__GetGroundHeight: 0 non-sp accesses, all triaged (fingerprint da39a3ee5e)
ok    body CGameRegion__GetGroundIntersection: 2 non-sp accesses, all triaged (fingerprint aba2afa5c7)
ok    body CGameRegion__GetGroundNormal: 2 non-sp accesses, all triaged (fingerprint 31eca78eec)
ok    src/PR/tengine/scene.c:516 (CScene__WarpPointsReceived, dest buffer): 15 insns, mem ops: 5 ldr 5 str 
ok    body CScene__WarpPointsReceived: 4 non-sp accesses, all triaged (fingerprint adc8f8f4cd)
ok    src/PR/tengine/unicol.c:720 (CCollide__IntersectCylinder, dest named): 7 insns, mem ops: 3 ldr 1 stmia 2 vldr 
ok    body CCollide__IntersectCylinder: 11 non-sp accesses, all triaged (fingerprint d8cc1fa917)
ok    src/PR/tengine/wallcoll.c:30 (CLine__Construct, dest buffer): 3 insns, mem ops: 3 str 
ok    src/PR/tengine/wallcoll.c:31 (CLine__Construct, dest buffer): 6 insns, mem ops: 3 ldr 3 str 
ok    body CLine__Construct: 6 non-sp accesses, all triaged (fingerprint 0b8a1c6329)
ok    src/PR/tengine/wradcol.c:77 (CWallRadiusCollision2__Recurse, dest named): 5 insns, mem ops: 3 ldr 1 stmia 
ok    src/PR/tengine/wradcol.c:78 (CWallRadiusCollision2__Recurse, dest named): 4 insns, mem ops: 3 ldr 1 stmia 
ok    body CWallRadiusCollision2__Recurse: 42 non-sp accesses, all triaged (fingerprint 6ea065b87a)
check_unaligned_stores: PASS
(exit 0)
```

#### objdump -d -l --inlines excerpts (2be6562, Makefile.3ds flags plus -g)

scene.c:516 (store side `str` into CScene::m_WarpPoint, load side `ldr` from the byte-parsed
warpPoints[]), geometry.c:2837 and :2909 (the two `m_cMorph` stores into the byte-parsed geometry-info
block: one `str` each), and the whole of CLine__Construct (wallcoll.c:30-31: `str` into the CLine, `ldr`
from the caller's pointers; the line-30 loads were merged into line 26's `turok_rd_f32` `ldr`s):

```
#### scene.c:516
 17c:	ebfffffe 	bl	0 <__aeabi_idivmod>
 180:	e59d3010 	ldr	r3, [sp, #16]
 184:	e081e003 	add	lr, r1, r3
src/PR/tengine/scene.c:516
 188:	e08e310e 	add	r3, lr, lr, lsl #2
 18c:	e1a03103 	lsl	r3, r3, #2
 190:	e2833008 	add	r3, r3, #8
 194:	e0892003 	add	r2, r9, r3
turok_memcpy_unaligned():
port/include/turok_align.h:55
inlined by src/PR/tengine/scene.c:516 (CScene__WarpPointsReceived)
 198:	e7991003 	ldr	r1, [r9, r3]
inlined by src/PR/tengine/scene.c:516 (CScene__WarpPointsReceived)
 19c:	e592c008 	ldr	ip, [r2, #8]
inlined by src/PR/tengine/scene.c:516 (CScene__WarpPointsReceived)
 1a0:	e592e004 	ldr	lr, [r2, #4]
inlined by src/PR/tengine/scene.c:516 (CScene__WarpPointsReceived)
 1a4:	e592000c 	ldr	r0, [r2, #12]
inlined by src/PR/tengine/scene.c:516 (CScene__WarpPointsReceived)
 1a8:	e2853b5d 	add	r3, r5, #95232	@ 0x17400
inlined by src/PR/tengine/scene.c:516 (CScene__WarpPointsReceived)
 1ac:	e58312f8 	str	r1, [r3, #760]	@ 0x2f8
inlined by src/PR/tengine/scene.c:516 (CScene__WarpPointsReceived)
 1b0:	e583e2fc 	str	lr, [r3, #764]	@ 0x2fc
inlined by src/PR/tengine/scene.c:516 (CScene__WarpPointsReceived)
 1b4:	e583c300 	str	ip, [r3, #768]	@ 0x300
inlined by src/PR/tengine/scene.c:516 (CScene__WarpPointsReceived)
 1b8:	e5830304 	str	r0, [r3, #772]	@ 0x304
inlined by src/PR/tengine/scene.c:516 (CScene__WarpPointsReceived)
 1bc:	e5921010 	ldr	r1, [r2, #16]
inlined by src/PR/tengine/scene.c:516 (CScene__WarpPointsReceived)
 1c0:	e5831308 	str	r1, [r3, #776]	@ 0x308
CScene__WarpPointsReceived():
#### geometry.c:2837
  7c:	ee380a27 	vadd.f32	s0, s16, s15
turok_memcpy_unaligned():
port/include/turok_align.h:55
inlined by src/PR/tengine/geometry.c:2837 (CGeometry__MorphInc)
  80:	ee102a10 	vmov	r2, s0
CGeometry__MorphInc():
src/PR/tengine/geometry.c:2839
  84:	e1a00004 	mov	r0, r4
turok_memcpy_unaligned():
port/include/turok_align.h:55
inlined by src/PR/tengine/geometry.c:2837 (CGeometry__MorphInc)
  88:	e5832004 	str	r2, [r3, #4]
CGeometry__MorphInc():
#### geometry.c:2909
 168:	eefd7ac8 	vcvt.s32.f32	s15, s16
turok_memcpy_unaligned():
port/include/turok_align.h:55
inlined by src/PR/tengine/geometry.c:2909 (CGeometry__Morph)
 16c:	ee182a10 	vmov	r2, s16
inlined by src/PR/tengine/geometry.c:2909 (CGeometry__Morph)
 170:	eef08a48 	vmov.f32	s17, s16
inlined by src/PR/tengine/geometry.c:2909 (CGeometry__Morph)
 174:	e5832004 	str	r2, [r3, #4]
CGeometry__Morph():
#### wallcoll.c:30-31 (CLine__Construct, whole function)
Disassembly of section .text.CLine__Construct:

00000000 <CLine__Construct>:
CLine__Construct():
src/PR/tengine/wallcoll.c:22
   0:	e52de004 	push	{lr}		@ (str lr, [sp, #-4]!)
turok_rd_f32():
port/include/turok_align.h:76
inlined by src/PR/tengine/wallcoll.c:26 (CLine__Construct)
   4:	e591c004 	ldr	ip, [r1, #4]
inlined by src/PR/tengine/wallcoll.c:26 (CLine__Construct)
   8:	e5913008 	ldr	r3, [r1, #8]
inlined by src/PR/tengine/wallcoll.c:26 (CLine__Construct)
   c:	e591e000 	ldr	lr, [r1]
inlined by src/PR/tengine/wallcoll.c:26 (CLine__Construct)
  10:	e5921000 	ldr	r1, [r2]
inlined by src/PR/tengine/wallcoll.c:26 (CLine__Construct)
  14:	ee06ea90 	vmov	s13, lr
port/include/turok_align.h:78
inlined by src/PR/tengine/wallcoll.c:26 (CLine__Construct)
  18:	ee071a10 	vmov	s14, r1
inlined by src/PR/tengine/wallcoll.c:26 (CLine__Construct)
  1c:	e5921004 	ldr	r1, [r2, #4]
inlined by src/PR/tengine/wallcoll.c:26 (CLine__Construct)
  20:	ee07ca90 	vmov	s15, ip
CLine__Construct():
src/PR/tengine/wallcoll.c:34
  24:	ee377a66 	vsub.f32	s14, s14, s13
  28:	ee061a90 	vmov	s13, r1
  2c:	e5921008 	ldr	r1, [r2, #8]
src/PR/tengine/wallcoll.c:40
  30:	ed9f6a14 	vldr	s12, [pc, #80]	@ 88 <CLine__Construct+0x88>
  34:	ee053a90 	vmov	s11, r3
src/PR/tengine/wallcoll.c:35
  38:	ee766ae7 	vsub.f32	s13, s13, s15
  3c:	ee071a90 	vmov	s15, r1
turok_memcpy_unaligned():
port/include/turok_align.h:55
inlined by src/PR/tengine/wallcoll.c:30 (CLine__Construct)
  40:	e580e000 	str	lr, [r0]
inlined by src/PR/tengine/wallcoll.c:30 (CLine__Construct)
  44:	e580c004 	str	ip, [r0, #4]
inlined by src/PR/tengine/wallcoll.c:30 (CLine__Construct)
  48:	e5803008 	str	r3, [r0, #8]
inlined by src/PR/tengine/wallcoll.c:31 (CLine__Construct)
  4c:	e592c000 	ldr	ip, [r2]
inlined by src/PR/tengine/wallcoll.c:31 (CLine__Construct)
  50:	e5921004 	ldr	r1, [r2, #4]
inlined by src/PR/tengine/wallcoll.c:31 (CLine__Construct)
  54:	e5923008 	ldr	r3, [r2, #8]
CLine__Construct():
src/PR/tengine/wallcoll.c:36
  58:	ee777ae5 	vsub.f32	s15, s15, s11
src/PR/tengine/wallcoll.c:40
  5c:	ed806a0d 	vstr	s12, [r0, #52]	@ 0x34
src/PR/tengine/wallcoll.c:41
  60:	eeb16a47 	vneg.f32	s12, s14
src/PR/tengine/wallcoll.c:34
  64:	ed807a06 	vstr	s14, [r0, #24]
src/PR/tengine/wallcoll.c:35
  68:	edc06a07 	vstr	s13, [r0, #28]
src/PR/tengine/wallcoll.c:36
  6c:	edc07a08 	vstr	s15, [r0, #32]
src/PR/tengine/wallcoll.c:39
  70:	edc07a0c 	vstr	s15, [r0, #48]	@ 0x30
src/PR/tengine/wallcoll.c:41
  74:	ed806a0e 	vstr	s12, [r0, #56]	@ 0x38
turok_memcpy_unaligned():
port/include/turok_align.h:55
inlined by src/PR/tengine/wallcoll.c:31 (CLine__Construct)
  78:	e580c00c 	str	ip, [r0, #12]
inlined by src/PR/tengine/wallcoll.c:31 (CLine__Construct)
  7c:	e5801010 	str	r1, [r0, #16]
inlined by src/PR/tengine/wallcoll.c:31 (CLine__Construct)
  80:	e5803014 	str	r3, [r0, #20]
CLine__Construct():
src/PR/tengine/wallcoll.c:42
  84:	e49df004 	pop	{pc}		@ (ldr pc, [sp], #4)
  88:	00000000 	.word	0x00000000

```

#### tools/verify_identical.sh 082727e, run from a checkout of eb61f35 (marker-only isolation)

eb61f35 is the commit that turned the harness call sites into one-line `HWI_*` markers; 082727e is its
parent. A detached worktree of eb61f35 (`/tmp/kilo/wt_eb61f35`), `VERIFY_DIR=/tmp/kilo/verify_eb61`:

```
IDENTICAL  3ds (223 objects + linked binary)
IDENTICAL  host (223 objects + linked binary)
(exit 0)
```

#### tools/verify_identical.sh d22efb3 (work tree = 2be6562)

`VERIFY_DIR=/tmp/kilo/verify_tip_d22`; the base predates the `VERIFY_CFLAGS` hook, so both sides use this
tree's Makefile.3ds and build_port.sh (same flags, including `-fno-math-errno` on the 3DS):

```
NOTE base d22efb36278a predates the VERIFY_CFLAGS hook: using this tree's Makefile.3ds
NOTE base d22efb36278a predates the VERIFY_CFLAGS hook: using this tree's tools/build_port.sh
DIFFERS    3ds  objects: ./port/fast3d/gfx_citro3d.cpp.o ./port/src/audio_3ds.c.o ./port/src/config.c.o ./port/src/os_shim.c.o ./port/src/tgfx_c3d.c.o ./port/src/tgfx_common.c.o ./port/src/turok_audiobank.c.o ./shaders/tgfx_native_shbin.o ./src/PR/tengine/ai.c.o ./src/PR/tengine/audio.c.o ./src/PR/tengine/audiomgr.c.o ./src/PR/tengine/cart.c.o ./src/PR/tengine/geometry.c.o ./src/PR/tengine/map.c.o ./src/PR/tengine/onscrn.c.o ./src/PR/tengine/romstruc.c.o ./src/PR/tengine/scene.c.o ./src/PR/tengine/tengine.c.o ./src/PR/tengine/textload.c.o ./src/PR/tengine/unicol.c.o ./src/PR/tengine/wallcoll.c.o ./src/PR/tengine/wradcol.c.o ./turoksnd/abi/auxbus.c.o ./turoksnd/abi/env.c.o ./turoksnd/abi/mainbus.c.o ./turoksnd/abi/synallocvoice.c.o ./turoksnd/abi/synfreevoice.c.o ./turoksnd/abi/synsetfxmix.c.o ./turoksnd/abi/synsetpan.c.o ./turoksnd/abi/synsetpitch.c.o ./turoksnd/abi/synsetvol.c.o ./turoksnd/abi/synstartvoice.c.o ./turoksnd/abi/synstartvoiceparam.c.o ./turoksnd/abi/synstopvoice.c.o ./turoksnd/abi/synthesizer.c.o  linked:DIFF
           only in work: ./port/src/turok_env.c.o ./port/src/turok_voice.c.o ./port/src/turok_voicestats.c.o ./port/src/turok_wavedump.c.o ./port/src/voice_3ds.c.o ./port/src/voice_soft.c.o 
NOTE      host: no longer a strong global symbol: gfx_opengl_dump_state _Z27gfx_opengl_copy_framebufferiiiibb _Z28gfx_opengl_select_texture_fbi _Z28gfx_opengl_set_mipmap_filter19MipmapFilteringMode _Z29gfx_opengl_get_texture_filterv _Z29gfx_opengl_set_texture_filter13FilteringMode _Z36gfx_opengl_resolve_msaa_color_bufferii _Z37gfx_opengl_get_framebuffer_texture_idi 
DIFFERS    host  objects: ./ai.o ./audiomgr.o ./audio.o ./cart.o ./f3d_gfx_opengl.o ./geometry.o ./map.o ./onscrn.o ./port_audio.o ./port_config.o ./port_os_shim.o ./port_tgfx_common.o ./port_tgfx_gl.o ./port_turok_amixer.o ./port_turok_audiobank.o ./port_turok_main.o ./romstruc.o ./scene.o ./tengine.o ./textload.o ./tsnd_auxbus.o ./tsnd_env.o ./tsnd_load.o ./tsnd_mainbus.o ./tsnd_synallocvoice.o ./tsnd_synfreevoice.o ./tsnd_synsetfxmix.o ./tsnd_synsetpan.o ./tsnd_synsetpitch.o ./tsnd_synsetvol.o ./tsnd_synstartvoice.o ./tsnd_synstartvoiceparam.o ./tsnd_synstopvoice.o ./tsnd_synthesizer.o ./unicol.o ./wallcoll.o ./wradcol.o  linked:DIFF
           only in work: ./port_turok_env.o ./port_turok_voice.o ./port_turok_voicestats.o ./port_turok_wavedump.o ./port_voice_3ds.o ./port_voice_soft.o 
(exit 1: objects differ, as expected for a feature range)
```

Every differing object, by cause (commits in d22efb3..2be6562 touching its source or a header it uses;
for the 3DS objects of the unchanged files the differing sections were listed with objdump):

| objects (3ds / host) | cause |
|---|---|
| map, unicol, wallcoll, wradcol (both) | no source change: `turok_align.h` constant-size `turok_memcpy_unaligned` is now an inline `__builtin_memcpy` (5f9d0b5) instead of the noinline byte loop; on the 3DS only the call-site functions and the dropped out-of-line copy differ (map: DoDrawMap, DoRevealMap; unicol: CCollide__IntersectCylinder; wallcoll: CLine__Construct; wradcol: CWallRadiusCollision2__Recurse) |
| scene (both) | the same (CScene__WarpPointsReceived); HWI markers compile to nothing |
| romstruc (both) | the same (the 4 call-site functions); host also the DETTICK state hash (43880e4, host only) |
| geometry (both) | the same (CGeometry__Morph, MorphInc) plus the divisor-1 texture-animation shortcut in CGeometry__DrawSection (07e8fc5) |
| tengine (both) | realstep step accounting in CEngineApp__PrepareFrame and UpdateGAME (0a466a2) |
| ai (both) | debug env switches through the env table (13815ef; 3DS: AI_Advance) |
| cart (both) | CCartCache__ResetAge head early-out (6c81990) |
| textload (both) | texture identity cache (6dcbf67, c75810a), residency class (eb16676), re-upload throttle (29d80f0) |
| onscrn (both) | HUD cache (407c80e), font cache (c8f31e9), HUD registry fixes (777bcd2, e118e67), env table (13815ef) |
| audio, audiomgr (both) | voice-mode setup (ca2cf70, 13c2b14, 0e65ea3, d3779f0) |
| turoksnd/abi env, auxbus, mainbus, synthesizer (both); load (host) | voice mode, gated `TUROK_VOICES` (13c2b14, 0e65ea3, acf8cf8); load.c host-only voice statistics |
| turoksnd/abi synallocvoice, synfreevoice, synsetfxmix, synsetpan, synsetpitch, synsetvol, synstartvoice, synstartvoiceparam, synstopvoice (both) | no source change: `ALEnvMixer` grew by the voice-mode fields, so `PVoice` member offsets past `envmixer` moved |
| os_shim (both) | realstep (1594a35 ... 0a466a2), tick/render, voice-miss report (2f6ad01) |
| config (both) | cfg keys realstep, audio_voices, VBO retain (1594a35, 13c2b14, a94c08e, 3cb41dd) |
| 3ds: gfx_citro3d, tgfx_c3d, tgfx_common, shaders/tgfx_native_shbin | renderer items (VBO retain, right-eye replay, texture residency LRU, OWNER-O1, matreg, per-eye clip delta in the shader 6ca93d4) |
| 3ds: audio_3ds, turok_audiobank | ndsp voice backend (0e65ea3), voice-miss report (2f6ad01) |
| host: f3d_gfx_opengl, port_tgfx_gl | GL split and entry-point trim (b0e5b05, ac46bc7, 478f85f); the 8 symbols in the NOTE are the trimmed entry points |
| host: port_audio, port_turok_amixer, port_turok_main, port_tgfx_common, port_turok_audiobank, port_config | audio A/B lockstep and env table (cd17e4f, 9cf35d5), voice mode (13c2b14), ownership ledger (c040bac) |
| only in work: turok_env, turok_voice, turok_voicestats, turok_wavedump, voice_3ds, voice_soft | new files: env table, voice interface and backends, host-only instruments |

#### tools/gbi_census.sh, tools/check_no_fast3d.sh

```
$ tools/gbi_census.sh | tail -2
TUROK_GBI_DL=0: 0 file(s) still emit GBI commands; 0 command(s) total
CLEAN: no game TU emits a GBI command in the native build
(exit 0)
$ NM=.../arm-none-eabi-nm tools/check_no_fast3d.sh /tmp/kilo/b3ds_tip/turok.elf | tail -2
     ok   turok_gfx_viewport_rect
check_no_fast3d: PASS — no rasteriser linked; residue matches the 12-function contract
(exit 0)
```

#### Host goldens, d22efb3 vs 2be6562

`GFX=egl tools/build_port.sh` of each (`TUROK_OUT=/tmp/kilo/out_d22`, `/tmp/kilo/out_tip`), then
`tools/golden_capture.sh --no-build --bin <turok> --out <dir>` (16 scenes, `TUROK_TICK_FPS=0 TUROK_FPS=0`,
so realstep and render-only frames are not exercised; realstep is off on the PC by default) and `cmp`.
scene, sha1 (first 12) base, head:

```
fx6000.png     3e550a952d3b 3e550a952d3b IDENTICAL
fxglare.png    a6c30f7801e7 a6c30f7801e7 IDENTICAL
fxtocolor.png  34d970649240 34d970649240 IDENTICAL
fxtotrans.png  f310ba6e2624 f310ba6e2624 IDENTICAL
map.png        240f7efb14d8 240f7efb14d8 IDENTICAL
particles.png  c180797ca65c c180797ca65c IDENTICAL
pause.png      03d13c249d8c 03d13c249d8c IDENTICAL
pflame.png     78dcad7f41bf 78dcad7f41bf IDENTICAL
sun.png        443301a67cf4 443301a67cf4 IDENTICAL
tint.png       0a4266ee841c 0a4266ee841c IDENTICAL
title.png      62040f66ff7a 62040f66ff7a IDENTICAL
w0-nohud.png   ef07a2030de5 ef07a2030de5 IDENTICAL
w0.png         2bd21240b4b4 2bd21240b4b4 IDENTICAL
w2000.png      aaa4baf63136 aaa4baf63136 IDENTICAL
w6000.png      bcf8fcfa7bfb bcf8fcfa7bfb IDENTICAL
w8000.png      8716f863e295 8716f863e295 IDENTICAL
16/16 IDENTICAL
```

### Gate outputs at 50d56d0 (2026-12-09, final code tip)

For reverse-pr-merge-master-20261209-132640. 50d56d0 is the final code commit (the commits after it change
only this file); it supersedes the "Gate outputs at 2be6562" section above, whose code differs from
50d56d0 by e3dcc2e (voice-slot clamp/assert) and the release-only Makefile.3ds stamps 24bf66d and 50d56d0.
Fresh 3DS build `make -f Makefile.3ds BUILD=/tmp/kilo/b3ds_final all`, host `GFX=egl
TUROK_OUT=/tmp/kilo/out_final tools/build_port.sh`; literal stdout.

#### tools/test_realstep.sh

```
min2 uneven 2,2,6,2,8,2                      @60Hz  presents=6   wall=  22.00 game=   22 (game/wall 1.000)  max frame_increment 2.00
min2 uneven 2,2,6,2,8,2                      @50Hz  presents=6   wall=  22.00 game=   22 (game/wall 1.000)  max frame_increment 2.40
min2 sustained 6,6,6,6                       @60Hz  presents=8   wall=  48.00 game=   48 (game/wall 1.000)  max frame_increment 1.50
min2 sustained 6,6,6,6                       @50Hz  presents=8   wall=  48.00 game=   48 (game/wall 1.000)  max frame_increment 1.80
min2 12-field hitch 2,2,12,2,2               @60Hz  presents=5   wall=  20.00 game=   10 (game/wall 0.500)  max frame_increment 0.50
min2 12-field hitch 2,2,12,2,2               @50Hz  presents=5   wall=  20.00 game=   10 (game/wall 0.500)  max frame_increment 0.60
min2 1 s hitch (60 fields)                   @60Hz  presents=5   wall=  68.00 game=   10 (game/wall 0.147)  max frame_increment 0.50
min2 1 s hitch (60 fields)                   @50Hz  presents=5   wall=  68.00 game=   10 (game/wall 0.147)  max frame_increment 0.60
min2 cap edge 8,9,8                          @60Hz  presents=3   wall=  25.00 game=   18 (game/wall 0.720)  max frame_increment 2.00
min2 cap edge 8,9,8                          @50Hz  presents=3   wall=  25.00 game=   18 (game/wall 0.720)  max frame_increment 2.40
min2 jitter 2.0-7.5 x600                     @60Hz  presents=600 wall=2864.91 game= 2864 (game/wall 1.000)  max frame_increment 2.00
min2 jitter 2.0-7.5 x600                     @50Hz  presents=600 wall=2864.91 game= 2864 (game/wall 1.000)  max frame_increment 2.40
min2 alternating 1.98/2.02 x600              @60Hz  presents=600 wall=1200.00 game= 1200 (game/wall 1.000)  max frame_increment 0.50
min2 alternating 1.98/2.02 x600              @50Hz  presents=600 wall=1200.00 game= 1200 (game/wall 1.000)  max frame_increment 0.60
min2 alternating 1.5/3.0 x600                @60Hz  presents=600 wall=1350.00 game= 1350 (game/wall 1.000)  max frame_increment 0.75
min2 alternating 1.5/3.0 x600                @50Hz  presents=600 wall=1350.00 game= 1350 (game/wall 1.000)  max frame_increment 0.90
min2 vsync 30, timestamp jitter +-0.1 x600   @60Hz  presents=600 wall=1200.08 game= 1200 (game/wall 1.000)  max frame_increment 0.50
min2 vsync 30, timestamp jitter +-0.1 x600   @50Hz  presents=600 wall=1200.08 game= 1200 (game/wall 1.000)  max frame_increment 0.60
min2 bursts 0.5,0.5,5 x600                   @60Hz  presents=600 wall=1200.00 game= 1200 (game/wall 1.000)  max frame_increment 0.50
min2 bursts 0.5,0.5,5 x600                   @50Hz  presents=600 wall=1200.00 game= 1200 (game/wall 1.000)  max frame_increment 0.60
min2 1-field presents, logic each FLOOR      @60Hz  presents=6   wall=   6.00 game=   12 (game/wall 2.000)  max frame_increment 0.50
min2 1-field presents, logic each FLOOR      @50Hz  presents=6   wall=   6.00 game=   12 (game/wall 2.000)  max frame_increment 0.60
min2 fps60 tick30 1-field presents x600      @60Hz  presents=600 wall= 600.00 game=  600 (game/wall 1.000)  max frame_increment 0.50
min2 fps60 tick30 1-field presents x600      @50Hz  presents=600 wall= 600.00 game=  600 (game/wall 1.000)  max frame_increment 0.60
min2 fps60 tick30 timestamp jitter +-0.05    @60Hz  presents=600 wall= 599.96 game=  600 (game/wall 1.000)  max frame_increment 0.50
min2 fps60 tick30 timestamp jitter +-0.05    @50Hz  presents=600 wall= 599.96 game=  600 (game/wall 1.000)  max frame_increment 0.60
min1 front-end fps 60 x600                   @60Hz  presents=600 wall= 600.00 game=  600 (game/wall 1.000)  max frame_increment 0.25
min1 front-end fps 60 x600                   @50Hz  presents=600 wall= 600.00 game=  600 (game/wall 1.000)  max frame_increment 0.30
min1 front-end fps 30 x600                   @60Hz  presents=600 wall=1200.00 game= 1200 (game/wall 1.000)  max frame_increment 0.50
min1 front-end fps 30 x600                   @50Hz  presents=600 wall=1200.00 game= 1200 (game/wall 1.000)  max frame_increment 0.60
min1 alternating 0.98/1.02 x600              @60Hz  presents=600 wall= 600.00 game=  600 (game/wall 1.000)  max frame_increment 0.25
min1 alternating 0.98/1.02 x600              @50Hz  presents=600 wall= 600.00 game=  600 (game/wall 1.000)  max frame_increment 0.30
min1 jitter 1.0-5.0 x600                     @60Hz  presents=600 wall=1799.89 game= 1799 (game/wall 1.000)  max frame_increment 1.25
min1 jitter 1.0-5.0 x600                     @50Hz  presents=600 wall=1799.89 game= 1799 (game/wall 1.000)  max frame_increment 1.50
min1 12-field hitch 1,1,12,1,1               @60Hz  presents=5   wall=  16.00 game=    6 (game/wall 0.375)  max frame_increment 0.50
min1 12-field hitch 1,1,12,1,1               @50Hz  presents=5   wall=  16.00 game=    6 (game/wall 0.375)  max frame_increment 0.60
min1 half-field presents (fps 120) FLOOR     @60Hz  presents=6   wall=   3.00 game=    6 (game/wall 2.000)  max frame_increment 0.25
min1 half-field presents (fps 120) FLOOR     @50Hz  presents=6   wall=   3.00 game=    6 (game/wall 2.000)  max frame_increment 0.30
min3 jitter 3.0-7.5 x600                     @60Hz  presents=600 wall=3158.75 game= 3158 (game/wall 1.000)  max frame_increment 2.00
min3 jitter 3.0-7.5 x600                     @50Hz  presents=600 wall=3158.75 game= 3158 (game/wall 1.000)  max frame_increment 2.40
min3 sustained 3                             @60Hz  presents=6   wall=  18.00 game=   18 (game/wall 1.000)  max frame_increment 0.75
min3 sustained 3                             @50Hz  presents=6   wall=  18.00 game=   18 (game/wall 1.000)  max frame_increment 0.90
min3 2-field presents (fps 30) FLOOR         @60Hz  presents=6   wall=  12.00 game=   18 (game/wall 1.500)  max frame_increment 0.75
min3 2-field presents (fps 30) FLOOR         @50Hz  presents=6   wall=  12.00 game=   18 (game/wall 1.500)  max frame_increment 0.90
min4 jitter 4.0-7.5 x600                     @60Hz  presents=600 wall=3463.73 game= 3463 (game/wall 1.000)  max frame_increment 2.00
min4 jitter 4.0-7.5 x600                     @50Hz  presents=600 wall=3463.73 game= 3463 (game/wall 1.000)  max frame_increment 2.40
min4 uneven 4,5,6,4                          @60Hz  presents=4   wall=  19.00 game=   19 (game/wall 1.000)  max frame_increment 1.50
min4 uneven 4,5,6,4                          @50Hz  presents=4   wall=  19.00 game=   19 (game/wall 1.000)  max frame_increment 1.80
min4 2-field presents (fps 30) FLOOR         @60Hz  presents=6   wall=  12.00 game=   24 (game/wall 2.000)  max frame_increment 1.00
min4 2-field presents (fps 30) FLOOR         @50Hz  presents=6   wall=  12.00 game=   24 (game/wall 2.000)  max frame_increment 1.20
test_realstep: PASS
(exit 0)
```

#### tools/test_voicepack.sh /tmp/kilo/ahw_vp/voices.pak

```
ok   well-formed synthetic pack                     rc=0 (want 0)
ok   wrap: count 0xFFFFFFF3, dataBytes 0            rc=-4 (want -4)
ok   wrap: part count 0xFFFFFFFF > nsamples         rc=-4 (want -4)
ok   part count disagrees with nsamples             rc=-4 (want -4)
ok   loop part count disagrees with loop            rc=-4 (want -4)
ok   nparts disagrees with loop                     rc=-4 (want -4)
ok   zero bytes: empty sample                       rc=-4 (want -4)
ok   zero bytes: 100 samples, dataBytes 0           rc=-4 (want -4)
ok   offset past end: at the end of the file        rc=-4 (want -4)
ok   offset past end: last sample overruns by 8     rc=-4 (want -4)
ok   offset past end: offset + bytes wraps uint32   rc=-4 (want -4)
ok   offset inside the index                        rc=-4 (want -4)
ok   overlapping: two samples share data            rc=-4 (want -4)
ok   overlapping: by one frame                      rc=-4 (want -4)
ok   truncated header (31 bytes)                    rc=-1 (want -1)
ok   truncated index                                rc=-2 (want -2)
ok   truncated data (one byte short)                rc=-4 (want -4)
ok   wrong version                                  rc=-1 (want -1)
ok   header dataOffset not after the index          rc=-2 (want -2)
ok   header totalSamples mismatch                   rc=-4 (want -4)
ok   index out of order                             rc=-3 (want -3)
ok   loopStart + 16 wraps: still a whole sample     rc=0 (want 0)
ok   frame predictor 8 (past coefs[16])             rc=-4 (want -4)
ok   last frame predictor 15                        rc=-4 (want -4)
ok   frame predictor 7 (valid)                      rc=0 (want 0)
ok   decode with int16-extreme coefficients and history: no overflow, clamped
ok   real pack /tmp/kilo/ahw_vp/voices.pak: 243 samples, 1421448 bytes, rc=0
ok   real pack decode: 2445194 samples, 0 differ from the 32-bit formula
ok   real pack minus its last byte                    rc=-4 (want -4)
test_voicepack: PASS
(exit 0)
```

#### tools/check_hwi_sites.sh

```
check_hwi_sites: PASS - 96 marker lines in 12 files (ceiling 96); TUROK_HW_HARNESS only in port/include/turok_hwinstr.h
(exit 0)
```

#### tools/pristine_census.sh (last lines)

```
TOTAL                        618  214985  33777   967   156   63   190   296

WITHIN BUDGET
(exit 0)
```

#### tools/check_unaligned_stores.sh /tmp/kilo/b3ds_final (fresh 3DS build of 50d56d0)

```
ok    src/PR/tengine/geometry.c:2837 (CGeometry__MorphInc, dest buffer): 2 insns, mem ops: 1 str 
ok    src/PR/tengine/geometry.c:2909 (CGeometry__Morph, dest buffer): 3 insns, mem ops: 1 str 
ok    body CGeometry__Morph: 0 non-sp accesses, all triaged (fingerprint da39a3ee5e)
ok    body CGeometry__MorphInc: 0 non-sp accesses, all triaged (fingerprint da39a3ee5e)
ok    src/PR/tengine/map.c:133 (DoRevealMap, dest named): 6 insns, mem ops: 4 ldr 1 stmia 
ok    src/PR/tengine/map.c:134 (DoRevealMap, dest named): 5 insns, mem ops: 4 ldr 1 stmia 
ok    src/PR/tengine/map.c:135 (DoRevealMap, dest named): 5 insns, mem ops: 4 ldr 1 stmia 
ok    src/PR/tengine/map.c:708 (DoDrawMap, dest named): 6 insns, mem ops: 4 ldr 1 stmia 
ok    src/PR/tengine/map.c:730 (DoDrawMap, dest named): 8 insns, mem ops: 4 ldr 1 stmia 2 vldr 
ok    src/PR/tengine/map.c:805 (DoDrawMap, dest named): 9 insns, mem ops: 4 ldr 1 stmia 3 vldr 
ok    src/PR/tengine/map.c:806 (DoDrawMap, dest named): 5 insns, mem ops: 3 ldr 1 stmia 
ok    body DoDrawMap.part.0.isra.0: 11 non-sp accesses, all triaged (fingerprint 18b4876dbe)
ok    body DoRevealMap: 1 non-sp accesses, all triaged (fingerprint 9e329ac751)
ok    src/PR/tengine/romstruc.c:663 (CGameRegion__GetGroundNormal, dest named): 6 insns, mem ops: 3 ldr 1 stmia 1 str 
ok    src/PR/tengine/romstruc.c:664 (CGameRegion__GetGroundNormal, dest named): 5 insns, mem ops: 3 ldr 1 stmia 
ok    src/PR/tengine/romstruc.c:665 (CGameRegion__GetGroundNormal, dest named): 6 insns, mem ops: 3 ldr 1 stmia 
ok    src/PR/tengine/romstruc.c:749 (CGameRegion__GetGroundHeight, dest named): 5 insns, mem ops: 3 ldr 1 stmia 
ok    src/PR/tengine/romstruc.c:894 (CGameRegion__GetGroundIntersection, dest named): 6 insns, mem ops: 4 ldrne 1 stmiane 
ok    src/PR/tengine/romstruc.c:3212 (CGameObjectInstance__CalculateOrientationMatrix, dest named): 9 insns, mem ops: 6 ldr 2 stmia 
ok    body CGameObjectInstance__CalculateOrientationMatrix: 33 non-sp accesses, all triaged (fingerprint 5cf59f6aae)
ok    body CGameRegion__GetGroundHeight: 0 non-sp accesses, all triaged (fingerprint da39a3ee5e)
ok    body CGameRegion__GetGroundIntersection: 2 non-sp accesses, all triaged (fingerprint aba2afa5c7)
ok    body CGameRegion__GetGroundNormal: 2 non-sp accesses, all triaged (fingerprint 31eca78eec)
ok    src/PR/tengine/scene.c:516 (CScene__WarpPointsReceived, dest buffer): 15 insns, mem ops: 5 ldr 5 str 
ok    body CScene__WarpPointsReceived: 4 non-sp accesses, all triaged (fingerprint adc8f8f4cd)
ok    src/PR/tengine/unicol.c:720 (CCollide__IntersectCylinder, dest named): 7 insns, mem ops: 3 ldr 1 stmia 2 vldr 
ok    body CCollide__IntersectCylinder: 11 non-sp accesses, all triaged (fingerprint d8cc1fa917)
ok    src/PR/tengine/wallcoll.c:30 (CLine__Construct, dest buffer): 3 insns, mem ops: 3 str 
ok    src/PR/tengine/wallcoll.c:31 (CLine__Construct, dest buffer): 6 insns, mem ops: 3 ldr 3 str 
ok    body CLine__Construct: 6 non-sp accesses, all triaged (fingerprint 0b8a1c6329)
ok    src/PR/tengine/wradcol.c:77 (CWallRadiusCollision2__Recurse, dest named): 5 insns, mem ops: 3 ldr 1 stmia 
ok    src/PR/tengine/wradcol.c:78 (CWallRadiusCollision2__Recurse, dest named): 4 insns, mem ops: 3 ldr 1 stmia 
ok    body CWallRadiusCollision2__Recurse: 42 non-sp accesses, all triaged (fingerprint 6ea065b87a)
check_unaligned_stores: PASS
(exit 0)
```

The release targets now run this same check on the build they package (24bf66d) together with the
citro3d pin (50d56d0); `make -f Makefile.3ds release-3dsx` with the real bannertool and
`CIA_VOICEPACK=/tmp/kilo/ahw_vp/voices.pak` prints "[release] citro3d 1.7.1-2 (pinned 1.7.1-2)",
"check_unaligned_stores: PASS" and builds the self-contained 3dsx.

#### tools/gbi_census.sh, tools/check_no_fast3d.sh

```
$ tools/gbi_census.sh | tail -2
TUROK_GBI_DL=0: 0 file(s) still emit GBI commands; 0 command(s) total
CLEAN: no game TU emits a GBI command in the native build
(exit 0)
$ NM=.../arm-none-eabi-nm tools/check_no_fast3d.sh /tmp/kilo/b3ds_final/turok.elf | tail -2
     ok   turok_gfx_viewport_rect
check_no_fast3d: PASS — no rasteriser linked; residue matches the 12-function contract
(exit 0)
```

#### tools/verify_identical.sh d22efb3 (work tree = 50d56d0)

`VERIFY_DIR=/tmp/kilo/verify_tip_d22` (base built with this tree's Makefile.3ds and build_port.sh, since
d22efb3 predates the `VERIFY_CFLAGS` hook):

```
DIFFERS    3ds  objects: ./port/fast3d/gfx_citro3d.cpp.o ./port/src/audio_3ds.c.o ./port/src/config.c.o ./port/src/os_shim.c.o ./port/src/tgfx_c3d.c.o ./port/src/tgfx_common.c.o ./port/src/turok_audiobank.c.o ./shaders/tgfx_native_shbin.o ./src/PR/tengine/ai.c.o ./src/PR/tengine/audio.c.o ./src/PR/tengine/audiomgr.c.o ./src/PR/tengine/cart.c.o ./src/PR/tengine/geometry.c.o ./src/PR/tengine/map.c.o ./src/PR/tengine/onscrn.c.o ./src/PR/tengine/romstruc.c.o ./src/PR/tengine/scene.c.o ./src/PR/tengine/tengine.c.o ./src/PR/tengine/textload.c.o ./src/PR/tengine/unicol.c.o ./src/PR/tengine/wallcoll.c.o ./src/PR/tengine/wradcol.c.o ./turoksnd/abi/auxbus.c.o ./turoksnd/abi/env.c.o ./turoksnd/abi/mainbus.c.o ./turoksnd/abi/synallocvoice.c.o ./turoksnd/abi/synfreevoice.c.o ./turoksnd/abi/synsetfxmix.c.o ./turoksnd/abi/synsetpan.c.o ./turoksnd/abi/synsetpitch.c.o ./turoksnd/abi/synsetvol.c.o ./turoksnd/abi/synstartvoice.c.o ./turoksnd/abi/synstartvoiceparam.c.o ./turoksnd/abi/synstopvoice.c.o ./turoksnd/abi/synthesizer.c.o  linked:DIFF
           only in work: ./port/src/turok_env.c.o ./port/src/turok_voice.c.o ./port/src/turok_voicestats.c.o ./port/src/turok_wavedump.c.o ./port/src/voice_3ds.c.o ./port/src/voice_soft.c.o 
NOTE      host: no longer a strong global symbol: gfx_opengl_dump_state _Z27gfx_opengl_copy_framebufferiiiibb _Z28gfx_opengl_select_texture_fbi _Z28gfx_opengl_set_mipmap_filter19MipmapFilteringMode _Z29gfx_opengl_get_texture_filterv _Z29gfx_opengl_set_texture_filter13FilteringMode _Z36gfx_opengl_resolve_msaa_color_bufferii _Z37gfx_opengl_get_framebuffer_texture_idi 
DIFFERS    host  objects: ./ai.o ./audiomgr.o ./audio.o ./cart.o ./f3d_gfx_opengl.o ./geometry.o ./map.o ./onscrn.o ./port_audio.o ./port_config.o ./port_os_shim.o ./port_tgfx_common.o ./port_tgfx_gl.o ./port_turok_amixer.o ./port_turok_audiobank.o ./port_turok_main.o ./romstruc.o ./scene.o ./tengine.o ./textload.o ./tsnd_auxbus.o ./tsnd_env.o ./tsnd_load.o ./tsnd_mainbus.o ./tsnd_synallocvoice.o ./tsnd_synfreevoice.o ./tsnd_synsetfxmix.o ./tsnd_synsetpan.o ./tsnd_synsetpitch.o ./tsnd_synsetvol.o ./tsnd_synstartvoice.o ./tsnd_synstartvoiceparam.o ./tsnd_synstopvoice.o ./tsnd_synthesizer.o ./unicol.o ./wallcoll.o ./wradcol.o  linked:DIFF
           only in work: ./port_turok_env.o ./port_turok_voice.o ./port_turok_voicestats.o ./port_turok_wavedump.o ./port_voice_3ds.o ./port_voice_soft.o 
(exit 1: objects differ, as expected for a feature range)
```

The differing objects are the same set as at 2be6562; every one, by cause:

| objects (3ds / host) | cause |
|---|---|
| map, unicol, wallcoll, wradcol (both) | no source change: `turok_align.h` constant-size `turok_memcpy_unaligned` is now an inline `__builtin_memcpy` (5f9d0b5) instead of the noinline byte loop; on the 3DS only the call-site functions and the dropped out-of-line copy differ (map: DoDrawMap, DoRevealMap; unicol: CCollide__IntersectCylinder; wallcoll: CLine__Construct; wradcol: CWallRadiusCollision2__Recurse) |
| scene (both) | the same (CScene__WarpPointsReceived); HWI markers compile to nothing |
| romstruc (both) | the same (the 4 call-site functions); host also the DETTICK state hash (43880e4, host only) |
| geometry (both) | the same (CGeometry__Morph, MorphInc) plus the divisor-1 texture-animation shortcut in CGeometry__DrawSection (07e8fc5) |
| tengine (both) | realstep step accounting in CEngineApp__PrepareFrame and UpdateGAME (0a466a2) |
| ai (both) | debug env switches through the env table (13815ef; 3DS: AI_Advance) |
| cart (both) | CCartCache__ResetAge head early-out (6c81990) |
| textload (both) | texture identity cache (6dcbf67, c75810a), residency class (eb16676), re-upload throttle (29d80f0) |
| onscrn (both) | HUD cache (407c80e), font cache (c8f31e9), HUD registry fixes (777bcd2, e118e67), env table (13815ef) |
| audio, audiomgr (both) | voice-mode setup (ca2cf70, 13c2b14, 0e65ea3, d3779f0); audio.c also the voice-slot static assert (e3dcc2e, no code) |
| turoksnd/abi env, auxbus, mainbus, synthesizer (both); load (host) | voice mode, gated `TUROK_VOICES` (13c2b14, 0e65ea3, acf8cf8); the maxPVoices clamp in alSynNew (e3dcc2e); load.c host-only voice statistics |
| turoksnd/abi synallocvoice, synfreevoice, synsetfxmix, synsetpan, synsetpitch, synsetvol, synstartvoice, synstartvoiceparam, synstopvoice (both) | no source change: `ALEnvMixer` grew by the voice-mode fields, so `PVoice` member offsets past `envmixer` moved |
| os_shim (both) | realstep (1594a35 ... 0a466a2), tick/render, voice-miss report (2f6ad01) |
| config (both) | cfg keys realstep, audio_voices, VBO retain (1594a35, 13c2b14, a94c08e, 3cb41dd) |
| 3ds: gfx_citro3d, tgfx_c3d, tgfx_common, shaders/tgfx_native_shbin | renderer items (VBO retain, right-eye replay, texture residency LRU, OWNER-O1, matreg, per-eye clip delta in the shader 6ca93d4) |
| 3ds: audio_3ds, turok_audiobank | ndsp voice backend (0e65ea3), voice-miss report (2f6ad01) |
| host: f3d_gfx_opengl, port_tgfx_gl | GL split and entry-point trim (b0e5b05, ac46bc7, 478f85f); the 8 symbols in the NOTE are the trimmed entry points |
| host: port_audio, port_turok_amixer, port_turok_main, port_tgfx_common, port_turok_audiobank, port_config | audio A/B lockstep and env table (cd17e4f, 9cf35d5), voice mode (13c2b14), ownership ledger (c040bac) |
| only in work: turok_env, turok_voice, turok_voicestats, turok_wavedump, voice_3ds, voice_soft | new files: env table, voice interface and backends, host-only instruments |

#### Host goldens, d22efb3 vs 50d56d0

16 scenes, `tools/golden_capture.sh --no-build` (`TUROK_TICK_FPS=0 TUROK_FPS=0`), `cmp`; scene, sha1
(first 12) base, head:

```
fx6000.png     3e550a952d3b 3e550a952d3b IDENTICAL
fxglare.png    a6c30f7801e7 a6c30f7801e7 IDENTICAL
fxtocolor.png  34d970649240 34d970649240 IDENTICAL
fxtotrans.png  f310ba6e2624 f310ba6e2624 IDENTICAL
map.png        240f7efb14d8 240f7efb14d8 IDENTICAL
particles.png  c180797ca65c c180797ca65c IDENTICAL
pause.png      03d13c249d8c 03d13c249d8c IDENTICAL
pflame.png     78dcad7f41bf 78dcad7f41bf IDENTICAL
sun.png        443301a67cf4 443301a67cf4 IDENTICAL
tint.png       0a4266ee841c 0a4266ee841c IDENTICAL
title.png      62040f66ff7a 62040f66ff7a IDENTICAL
w0-nohud.png   ef07a2030de5 ef07a2030de5 IDENTICAL
w0.png         2bd21240b4b4 2bd21240b4b4 IDENTICAL
w2000.png      aaa4baf63136 aaa4baf63136 IDENTICAL
w6000.png      bcf8fcfa7bfb bcf8fcfa7bfb IDENTICAL
w8000.png      8716f863e295 8716f863e295 IDENTICAL
16/16 IDENTICAL
```

### Realstep owner-decision text (rounds 1-3)

#### Realstep (`port/src/os_shim.c`, `osViSwapBuffer`, commits 1594a35 f43c70f 3bbb27e)

Current (0a466a2, superseding the 27881d7 floor; see "Gate outputs at 2be6562"): on the 3DS realstep is
on by default; every present offers the whole fields of wall time not yet stepped (at least 1; above 8
treated as a hitch -> 2) in all four of `n_fields n_l_fields n_ll_fields n_lll_fields`, and the fields the
engine actually stepped (counted where each step is applied) are subtracted. Then `CALC_FRAMERATE`
(`tengine.c:3862`) = `max(min, (sum + 2 - max4) / 3)` returns max(min, f). Effect: game
time tracks wall time down to the cap (the commit measured 63 % game speed at ~12 fps with the original
smoothing), but an isolated 3-8 field frame gives a step of f (frame_increment up to 2.0, four times
normal) instead of being discarded, and every step is exact and uneven. That is where exact-equality and
one-shot timers (regeneration, respawn, warp) have broken before.

Reviewer's alternative: write only `n_fields = f` and shift the history first, as `sched.c:617-620` did on
the N64 (`n_lll=n_ll; n_ll=n_l; n_l=n_fields; n_fields=f`). Steady state at 2 fields: an isolated slow frame f
gives `(f+2+2+2+2-f)/3 = 2` (integer), so the outlier is dropped, the step stays normal, and the lost time
is not made up (game runs slow during isolated hitches). Sustained slowness converges after ~2 frames
(f,f,2,2 -> `(f+6)/3`; f=6 gives 4, not 6) and only fully tracks when slow for four frames in a row, so
it under-steps at a steady ~12 fps, which is the 63 % speed the current code was written to fix.
Options: keep (document as a deliberate deviation, ask for an Old-3DS soak < 20 fps covering respawn,
warp, enemy regeneration, plus a host test feeding a scripted field sequence such as 2,2,6,2,8,2), or
switch to history-shift (N64-faithful, slower under sustained load), or clamp per-step f (e.g. <= 4) as a
middle road.

Decision (owner, 2026-12-09): **keep**. Game time stays wall-clock under load and frames drop; no
N64-style slowdown; a gap over 8 fields is a discontinuity (step 2, time dropped). Deviation from the N64
documented here and in `port/include/turok_realstep.h`.

Host test: the per-step computation moved out of `osViSwapBuffer` into
`port/include/turok_realstep.h` (`turok_realstep_fields`, static inline; os_shim.c calls it), and
`tools/test_realstep.sh` builds `tools/test_realstep.c` against that header plus the engine's own
`CALC_FRAMERATE`, `REFRESHES_TO_FRAME_INC`, `FRAME_FPS`, `max` and `MAX`, extracted from tengine.c /
defs.h / gu.h on every run. It asserts per step that `nNextFields` equals the measured whole fields
floored at 2 (or 2 for a gap over 8), that total game fields equal total wall fields minus what hitches
drop (exact for integer gaps, within one field for 600 fractional gaps via the carry), and that
`frame_increment` never exceeds `REFRESHES_TO_FRAME_INC(8, hz)`. Both 60 and 50 Hz.

The current test (0a466a2) models one call per present with the call site's minimum and which presents
take a step, and covers `CALC_FRAMERATE(1)`, `(2)`, `(3)` and `(4)`; its output and mutation results are
in "Gate outputs at 2be6562". Reading the numbers: hitches lose their time by design (the 12-field and
1 s rows); every other row tracks wall time within one field (two when only every other present steps),
including gaps that straddle the minimum (1.98/2.02 at min 2, 0.98/1.02 at min 1), timestamp jitter around
vsync, and short presents between slow ones (the floor's overshoot is repaid as debt). The FLOOR rows
present faster than their minimum (logic above 30 Hz at min 2, fps 120 at min 1, min 3/4 at fps 30):
every step is the minimum and game time runs ahead of wall time, with the debt clamped to 2 fields.
The 3DS defaults (`fps 30`, `tick 0`) and the play setting (`fps 60`, `tick 30`) track wall time on the
front-end (min 1) and in game (min 2); only the min 3/4 intro cinematics run ahead, as before realstep.

verify_identical for the refactor (base eb61f35): `IDENTICAL 3ds (223 objects + linked binary)`;
`DIFFERS host objects: ./port_os_shim.o`, register allocation only (99 changed lines, all in the inlined
block, 4 bytes shorter; same operations, same stores to `s_carry` and the four field counts). It is a pure
refactor: the function body is the removed statements verbatim with `s_carry` passed by pointer, and the
host path runs only with `realstep 1` (off by default on the PC). The shipped 3DS binary is identical.
Old-3DS soak below 20 fps: see "Appliance soak, harness v4" under the hardware evidence (respawn and
warp covered; enemy regeneration not specifically exercised; the run predates the realstep floor fix).
