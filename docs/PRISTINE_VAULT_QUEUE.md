# Pristine vault queue

Durable facts that a comment pass (`docs/CODE_CONVENTIONS.md` §5.1) found in a comment and not in the
vault. The coordinator banks each entry as a note under `10-projects/turok/findings/` (or a pattern under
`30-architecture/patterns/`), then moves it to "Banked" with the note name. Until then the comment keeps
the fact.

Format: `file` / symbol / the claim, verbatim (or condensed, marked so) / suggested note name.
No ROM bytes, asset data or secrets.

## Pending

(none)

## Sweep leftovers (LOW PRIORITY: last item on the to-do list, owner 2026-12-10)

Two vault sweeps on 2026-12-10 banked the history (June-November: 20 notes created, 2 updated;
December: 4 created, 30 updated) and stopped early to save credits. These are what they did not get
to. Work them after every perf and pristine item, in small batches; search the vault before each
write and update the existing note instead of duplicating it.

### June-November history (sources are commits and the pre-compaction journal, `git show 79898ac:CLAUDE.md`)

- PATCH 20-runbooks/3ds-cia-release-build-and-publish.md with a Turok section: SMDH visible flag (bannertool -f visible), uniqueid 0xff3ff collision w/ sm64-3ds -> 0xf7053, romfsMountSelf (romfsInit is inline), CIA Application slice vs HBL extended mem -> SystemModeExt 124MB, OG 16-bit lomem tier (Morton in-place repack), fresh install has no sdmc:/3ds/turok -> mkdir (948efcb), RSF gotchas. Sources: journal §10 "3DS CIA PACKAGING", "CIA MEMORY MODE" entries; commits in 2026-06-27 3ds-cia-* merges, 948efcb.
- PATCH 30-architecture/patterns/3ds-teardown-every-thread-and-service-on-every-exit.md with Turok evidence: c1513e6 (ndspExit), 2a2740c (quit via g_turok_quit_requested -> HOME-close teardown), b0a98e9/779be40 (backlight re-light in gfx_3ds_close).
- PATCH 10-projects/turok/findings/libaudio-player-spins-when-a-full-queue-drops-its-api-event.md: July history (2e95fd3 MAX_EVENTS 128->512, DoSeqFades moved off audio thread); now covered in the new audio-lock pattern, so a link line suffices.
- PATCH 10-projects/turok/findings/streaming-relocation-reacquire-by-position.md: valid-but-wrong region lesson (PORT_REGION_BAD checks pointer only), 30-frame cinema window; link to turok-june-2026-respawn-... note.
- PATCH 30-architecture/patterns/leaked-dev-tree-placeholder-assets.md: subsystems stubbed OFF in the leak (music LoadSeq return FALSE), debug-valued constants (PARTICLES_MAX_COUNT=2, 326eabe), v49-vs-retail "missing platform" (play_level Path B default, 2026-06-16).
- PATCH 30-architecture/patterns/n64-buildability-dual-target-ci-gate.md: Turok second confirmation — ungated use of force-include-only symbols (turok_align.h accessors, TUROK_TRACE, audiocfx synthLock) broke N64 build; three-target rule (2026-06-24).
- PATCH 30-architecture/patterns/citro3d-redundant-per-draw-state-writes.md: Turok Lost City hard freeze = GSP command pressure; TEV combiner dedup + fogclamp (state-dedup merge 2026-06-30); PICA has 6 TEV stages.
- NEW (lower priority): N64 null-tolerance guards at subsystem chokepoints (playbook §4); reuse game DL font on 3DS bottom screen via G_NOOP marker + flush (bc47f68,e6a3f1d); options submenu file-scope statics, not struct fields; PICA lacks anisotropic filtering ("mipmap vertical distortion" verdict); torch yellow squares = valid-but-stale texture slot (2026-06-22); orchestration: parallel agents with disjoint file ownership.
- Update 10-projects/turok/README.md to link the new finding + new patterns.

### December

- Turok README: link the Dec ledger + new notes; README "Local repository" path says /mnt/nas/Development/turok_tmp/turok-port (CLAUDE.md uses /mnt/nas/Development/turok) -> 10-projects/turok/README.md
- Cleanup-track pattern: comment pass with a vault queue + object-identity proof (verify_identical) + ratcheting census; "41 GfxRenderingAPI slots, 9 called" dead-backend finding; turokConfigSave persisted diagnostic keys into the player cfg. Sources: docs/PRISTINE_PLAN.md s0/s5/s10, docs/CODE_CONVENTIONS.md s5.1, merge-evidence/cleanup-c1.md, cleanup-q2b.md
- Harness markers as named no-op macros + check_hwi_sites.sh (eb61f35) -> possible pattern
- item 51 envcull HW A/B result (env.sh, not yet run at sweep time) -> append to p4-51 note
- item 42 GPU split -> only in ledger + p2-47; no standalone note (probably fine)
- realstep redesign 0a466a2 + jitter fix 27881d7 (finc=75 in ~15% fast frames @7999) -> check vs memory turok_realstep_decision / calc-framerate note. Source: merge-evidence/perf-o3ds-60fps.md s4, night_log l.48/54
- hand speckle "3DS-only layout dependent" (docs/phase2-followups f92443e) is superseded by the capture fix; docs may need a correction note
- Unmerged branch perf/p4-50-mpcache: covered in ledger only

### Vault hygiene (owner 2026-12-10: merge each pair into the better-named note, turn the other into a one-line pointer, never delete)

- About 20 duplicate pairs in `10-projects/turok/findings/`: `gbi-free-3ds6-*` vs `3ds6-*`, `gbi-free-p1/p2/p3-*`
  vs `p1/p2/p3-*`, `gbi-free-native-fog-and-uv-units` vs `native-fog-and-uv-units`, `gbi-free-hal-skeleton` vs
  `progress-hal-skeleton-*`, plus same-topic twins with longer names (`3ds6-no-single-stage-owns-the-band-*`,
  `3ds6-the-twin-bands-*`, `p1-map-worst-pixel-*`, `3ds6-band-owner-const-lane-*`,
  `3ds-frame-locked-capture-holds-frame-n-or-n-minus-1` (symptom) vs `3ds-frame-capture-read-the-swapped-back-buffer` (cause)).
- DONE 2026-12-10: the "contradicting" pair was one finding (iter 165) written twice; the rule is real, the
  prediction was refuted. Canonical: `3ds6-the-behind-camera-fog-rule-is-real-and-the-band-is-not-fog`; the
  `gbi-free-…-refuted` note is now a pointer.
- DONE 2026-12-10: `10-projects/turok/README.md` repo path corrected and the December notes linked.

### Owner calls raised by the sweep (not vault work; listed so they are not lost)

- RNC output guard (`unpack.c:142`) truncates a block that decodes past its declared size; on 3DS it cut the
  music. Check whether PC music is clipped too; a sturdier fix is a measured spare margin on the output buffer
  with the guard on the real buffer end.

## Banked

- 2026-12-10: `port/src/os_shim.c` `port_elapsed_ns` (32-bit ns wrap, 4.33 s reload; f50f340) ->
  `10-projects/turok/findings/32-bit-long-nanoseconds-wrap-at-2s-and-a-reload-took-4-33-s`
- 2026-12-10: `port/src/os_shim.c` `osContStartReadData` (SIMGATE controller-read jam; 7bee51a) ->
  `10-projects/turok/findings/simgate-controller-read-must-jam-the-si-message`
- 2026-12-10: `port/src/os_shim.c` realstep (CALC_FRAMERATE drop-the-largest, 63 % game speed at ~12 fps;
  f43c70f) -> `10-projects/turok/findings/calc-framerate-drop-the-largest-loses-time-under-uneven-frames`
- 2026-12-10: `port/src/os_shim.c` diagperf (logger manufactured the spike it reported, 28K comparisons;
  9666e8f) -> `30-architecture/patterns/a-reporter-whose-cost-lands-in-the-measured-interval-reports-itself`
