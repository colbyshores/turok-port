#!/bin/sh
# check_no_fast3d.sh — P5 acceptance conjunct 2, as a MECHANICAL gate instead of a claim.
#
# P5 acceptance's second conjunct is "Fast3D not linked into the 3DS release build". Repeated turns
# have re-measured it by hand (`arm-none-eabi-nm | grep`), which means the gate lived in prose. This
# script is that census: give it a native-only ELF (`make -f Makefile.3ds BUILD=build_3ds_native
# all`, with the native-only TUROK_GBI_DL default) and it asserts
#   (1) NO rasteriser symbol is linked   — the RSP/RDP emulation is what "Fast3D" names, and
#   (2) the residue stays within the declared 5-function interface contract (the frame lifecycle
#       tgfx_frame.c provides), so a NEW Fast3D dependency cannot be introduced silently.
#       Report-only symbols are printed either way.
# Control (run it after changing this file): add one undeclared symbol to a copy of a passing ELF and
# the gate must FAIL, e.g.
#   arm-none-eabi-objcopy --add-symbol gfx_foo=.text:0,global,function turok.elf /tmp/ctl.elf
#   tools/check_no_fast3d.sh /tmp/ctl.elf        # -> "UNDECLARED gfx_* symbols ... gfx_foo", exit 1
#
# Exit 0 = conjunct as defined by this gate holds; 1 = a violation (prints what);
# 2 = the ELF is missing or the toolchain is not on PATH.
#
# Usage: tools/check_no_fast3d.sh [build_3ds_native/turok.elf]
# Docs:  docs/gbi-free/findings/p5-acceptance-the-link-residue-is-12-functions-not-the-interpreter.md
#        docs/gbi-free/findings/p5-acceptance-the-walker-split-is-not-a-clean-cut-17-shared-statics.md
set -u

ELF=${1:-build_3ds_native/turok.elf}
NM=${NM:-arm-none-eabi-nm}

[ -f "$ELF" ] || { echo "check_no_fast3d: no ELF at $ELF (build it: make -f Makefile.3ds BUILD=build_3ds_native all)" >&2; exit 2; }
command -v "$NM" >/dev/null 2>&1 || { echo "check_no_fast3d: $NM not on PATH (devkitARM?)" >&2; exit 2; }
command -v "$(dirname "$NM")/arm-none-eabi-size" >/dev/null 2>&1 || true

syms=$("$NM" --defined-only "$ELF" 2>/dev/null | awk '$2 ~ /^[TtWwBbDdRr]$/ {print $3}')

# (1) The rasteriser family. Any hit is a FAIL: these are the RSP/RDP emulation bodies.
# NB: gfx_pc.cpp's statics are C++-mangled (`_ZL13gfx_sp_vertexjjPK3VtxE`), so this matches the
# BASE NAME anywhere in the symbol rather than anchoring — anchoring silently found 0 hits on the
# `=1` control ELF, which is exactly the failure mode a gate must not have.
# Deliberately NOT in this list, though their names sound raster-y, because they are state-half and
# the marker tee genuinely calls them: `gfx_run_dl` (the tee's own body, reached from `gfx_run`),
# `gfx_sp_matrix` (publishes the rotation-invariant 2-D classification), `gfx_flush` (upload
# flush), `gfx_dead_state_word` (the census instrument). A gate that flags the tee's own functions
# would be unfalsifiable-by-construction, which is the same defect as one that flags nothing.
raster_pattern='gfx_sp_(vertex|modify_vertex|tri1|tri4|line3d|pop_matrix|movemem|moveword|texture|geometry_mode|extra_geometry_mode)|gfx_dp_|gfx_import_texture|gfx_texture_cache_lookup|gfx_generate_cc|gfx_lookup_or_create_shader|gb_material_snapshot|gfx_lerp_vtx|gfx_compute_depth_state'
bad=$(printf '%s\n' "$syms" | grep -E "$raster_pattern" || true)

# (2) The declared interface contract: the frame lifecycle and the viewport/scissor conversion that
# tgfx_frame.c provides. Then the two things that are NOT Fast3D and never will be: the 3DS
# window manager (gfx_3ds_*) and the Citro3D backend (gfx_citro3d_*, including its shader blob), plus
# the frame dimensions tgfx_frame.c keeps (gfx_current_*). Anything else gfx_* is a new dependency.
contract='gfx_init|gfx_start_frame|gfx_end_frame|turok_gfx_scissor_rect|turok_gfx_viewport_rect'
allowed="^($contract)$|^gfx_3ds$|^gfx_3ds_|^gfx_citro3d_|^gfx_current_|^gfx_yield_buf$"
residue=$(printf '%s\n' "$syms" | grep -E "^($contract)$" || true)
nres=$(printf '%s\n' "$residue" | grep -c . || true)
outside=$(printf '%s\n' "$syms" | grep -E '^gfx_' | grep -vE "$allowed" || true)

echo "== $ELF"
"$NM" --print-size --size-sort "$ELF" 2>/dev/null | tail -0
echo "-- rasteriser symbols (must be none): $(printf '%s\n' "$bad" | grep -c . || true)"
[ -n "$bad" ] && printf '%s\n' "$bad" | sed 's/^/     FAIL /'
echo "-- residue inside the declared contract: $nres"
[ -n "$residue" ] && printf '%s\n' "$residue" | sed 's/^/     ok   /'
if [ -n "$outside" ]; then
	echo "-- UNDECLARED gfx_* symbols (a new Fast3D dependency, or a contract line to add):"
	printf '%s\n' "$outside" | sed 's/^/     ?    /'
fi

if [ -n "$bad" ] || [ -n "$outside" ]; then
	echo "check_no_fast3d: FAIL"
	exit 1
fi
echo "check_no_fast3d: PASS — no rasteriser linked; residue matches the 5-function contract"
exit 0
