#!/usr/bin/env bash
# verify_identical.sh -- prove a source change is functionally identical.
#
#   tools/verify_identical.sh [BASE_REF]      (default BASE_REF=HEAD)
#
# Builds BASE_REF (in a cached git worktree) and the WORKING TREE in every
# shipped configuration, then compares every object file's instructions,
# relocations and non-debug data, and the linked binaries' loadable sections.
# A cleanup (dead code, comment work, a file split) must come out IDENTICAL;
# anything that differs is listed by object so it can be explained or reverted.
# This is the proof standard for "no behaviour change" short of a hardware A/B.
# Adapted from forsaken/tools/verify_identical.sh.
#
# Two build-only normalisations make the comparison about code, not text:
#   -D__LINE__=0               line shifts (removed code, moved comments) do
#                              not change __LINE__ immediates
#   -fmacro-prefix-map=ROOT/=  __FILE__ does not embed the checkout path
#   SOURCE_DATE_EPOCH=0        __DATE__/__TIME__ (sys_3ds.c stamps the net
#                              log) are the same in both builds
# They enter through VERIFY_CFLAGS, which only this script sets. Makefile.3ds
# `release` and tools/build_port.sh (without TUROK_VERIFY_BUILD=1) refuse it,
# so it can never ship.
#
# Configurations:
#   3ds    make -f Makefile.3ds           (-O2 ARM, the shipped binary)
#   host   GFX=egl tools/build_port.sh release   (-m32 x86, the PC ground truth)
# Env: JOBS (3DS make parallelism, default nproc), VERIFY_DIR (default
# /tmp/turok-verify; base builds are cached per commit there), CONFIGS (subset,
# e.g. CONFIGS=host), INCREMENTAL=1 (3DS only: reuse work objects).
#
# A BASE_REF older than the VERIFY_CFLAGS hook gets this tree's Makefile.3ds /
# build_port.sh copied into its scratch worktree so both sides see the same flags.
set -u
cd "$(dirname "$0")/.."
ROOT=$PWD
BASE_REF=${1:-HEAD}
JOBS=${JOBS:-$(nproc)}
VERIFY_DIR=${VERIFY_DIR:-/tmp/turok-verify}
CONFIGS=${CONFIGS:-"3ds host"}
export SOURCE_DATE_EPOCH=0
export DEVKITPRO=${DEVKITPRO:-/opt/devkitpro} DEVKITARM=${DEVKITARM:-/opt/devkitpro/devkitARM}
OD3DS=$DEVKITARM/bin/arm-none-eabi-objdump
NM3DS=$DEVKITARM/bin/arm-none-eabi-nm

base_hash=$(git rev-parse --short=12 "$BASE_REF") || exit 2
BASE_TREE=$VERIFY_DIR/tree-$base_hash
# Bump FLAGS_REV whenever the verification flags below change: base builds are
# cached per (commit, flag revision), never compared across flag sets.
FLAGS_REV=2
BASE_OUT=$VERIFY_DIR/out-$base_hash-f$FLAGS_REV
WORK_OUT=$VERIFY_DIR/work
mkdir -p "$VERIFY_DIR"

if [ ! -d "$BASE_TREE" ]; then
	git worktree add -q --detach "$BASE_TREE" "$base_hash" || exit 2
fi
# The scratch tree needs the same untracked inputs the build reads.
for f in baserom.us.v12.z64 turok.ico turok.jpg; do
	[ -e "$BASE_TREE/$f" ] || { [ -e "$ROOT/$f" ] && ln -s "$(readlink -f "$ROOT/$f")" "$BASE_TREE/$f"; }
done
[ -e "$BASE_TREE/src/PR/cartdata.dat" ] || { [ -e "$ROOT/src/PR/cartdata.dat" ] &&
	ln -s "$(readlink -f "$ROOT/src/PR/cartdata.dat")" "$BASE_TREE/src/PR/cartdata.dat"; }
for f in Makefile.3ds tools/build_port.sh; do
	grep -q VERIFY_CFLAGS "$BASE_TREE/$f" || {
		echo "NOTE base $base_hash predates the VERIFY_CFLAGS hook: using this tree's $f"
		cp "$ROOT/$f" "$BASE_TREE/$f"
	}
done

# build TREE OUTDIR CONFIG  -> 0 on success; objects + linked binary in OUTDIR/CONFIG
build() {
	local tree=$1 out=$2 cfg=$3 log
	log=$out/$cfg.log
	local vf="-D__LINE__=0 -fmacro-prefix-map=$tree/="
	# Work builds start clean unless INCREMENTAL=1: a stale object compares
	# equal to the base and hides exactly the change being checked.
	if [ "$out" = "$WORK_OUT" ] && [ "${INCREMENTAL:-0}" != 1 ]; then
		rm -rf "${out:?}/${cfg:?}"
	fi
	mkdir -p "$out/$cfg"
	case $cfg in
	3ds)
		# BUILD must be absolute-safe: Makefile.3ds runs from the tree root.
		(cd "$tree" && make -f Makefile.3ds BUILD="$out/$cfg" VERIFY_CFLAGS="$vf" \
			"$out/$cfg/turok.elf" -j"$JOBS") > "$log" 2>&1 &&
			cp "$out/$cfg/turok.elf" "$out/$cfg/linked.elf"
		;;
	host)
		# build_port.sh compiles every TU fresh into $TUROK_OUT/obj.
		(cd "$tree" && TUROK_OUT="$out/$cfg" TUROK_VERIFY_BUILD=1 VERIFY_CFLAGS="$vf" GFX=egl \
			tools/build_port.sh release) > "$log" 2>&1 &&
			cp "$out/$cfg/turok" "$out/$cfg/linked.elf"
		;;
	esac
}

# objects OUTDIR/CONFIG -> relative paths of every object, one per line.
objects() {
	local d=$1/obj
	(cd "$d" && find . -name '*.o' | sort)
}

# disasm OBJDUMP FILE -> instructions + relocations, one line each.
disasm() { "$1" -d -r "$2" | tail -n +4; }

# data OBJDUMP FILE -> hex dump of every loadable non-code section, in order.
# Code (.text*) is covered by disasm, which prints its bytes too.
data() {
	local secs
	secs=$("$1" -h "$2" | awk '$2 ~ /^\./ && $2 !~ /^\.text|debug|comment|ARM.attributes|note|gnu_debug/ {print "-j " $2}')
	[ -z "$secs" ] && return 0
	"$1" -s $secs "$2" 2>/dev/null | tail -n +4
}

# cmp_obj OBJDUMP A B -> 0 if code+relocs+non-debug data match
cmp_obj() {
	cmp -s <(disasm "$1" "$2") <(disasm "$1" "$3") && cmp -s <(data "$1" "$2") <(data "$1" "$3")
}

fail=0
for cfg in $CONFIGS; do
	od=$OD3DS; nm=$NM3DS
	[ "$cfg" = host ] && { od=objdump; nm=nm; }
	if [ ! -f "$BASE_OUT/$cfg/linked.elf" ]; then
		rm -rf "${BASE_OUT:?}/$cfg"
		build "$BASE_TREE" "$BASE_OUT" "$cfg" || { echo "BASE BUILD FAILED $cfg ($BASE_OUT/$cfg.log)"; fail=1; continue; }
	fi
	build "$ROOT" "$WORK_OUT" "$cfg" || { echo "WORK BUILD FAILED $cfg ($WORK_OUT/$cfg.log)"; fail=1; continue; }
	a=$BASE_OUT/$cfg b=$WORK_OUT/$cfg
	la=$(objects "$a"); lb=$(objects "$b")
	only_a=$(comm -23 <(echo "$la") <(echo "$lb") | tr '\n' ' ')
	only_b=$(comm -13 <(echo "$la") <(echo "$lb") | tr '\n' ' ')
	diffs=
	for o in $(comm -12 <(echo "$la") <(echo "$lb")); do
		cmp_obj "$od" "$a/obj/$o" "$b/obj/$o" || diffs="$diffs $o"
	done
	linked=same
	cmp_obj "$od" "$a/linked.elf" "$b/linked.elf" || linked=DIFF
	# A symbol strongly defined in the base but weak or gone in the work binary
	# means a library default replaced ours.
	lost=$(comm -23 <("$nm" --defined-only "$a/linked.elf" | awk '$2 ~ /^[TDBR]$/ {print $3}' | sort -u) \
		<("$nm" --defined-only "$b/linked.elf" | awk '$2 ~ /^[TDBR]$/ {print $3}' | sort -u) | tr '\n' ' ')
	[ -n "$lost" ] && echo "NOTE      $cfg: no longer a strong global symbol: $lost"
	if [ -z "$only_a$only_b$diffs" ] && [ $linked = same ]; then
		echo "IDENTICAL  $cfg ($(echo "$lb" | wc -l) objects + linked binary)"
	else
		echo "DIFFERS    $cfg  objects:${diffs:- none}  linked:$linked"
		[ -n "$only_a" ] && echo "           only in base: $only_a"
		[ -n "$only_b" ] && echo "           only in work: $only_b"
		fail=1
	fi
done
exit $fail
