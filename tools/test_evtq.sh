#!/bin/sh
# test_evtq.sh -- build and run tools/test_evtq.c against the libaudio players in turoksnd/abi, then the
# sound player's differential test tools/test_evtq_diff.c (host; exit 0 = pass). The flags are the ones
# tools/build_port.sh compiles turoksnd/abi with.
set -eu
cd "$(dirname "$0")/.."
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
A=turoksnd/abi
# The synthesizer entry points the players reference. Nothing the test posts reaches one of them, except
# the volume ramp of the one stop test 10 hands a playing sound.
{
	for f in alSynNew alSynDelete alSynAllocVoice alSynFreeVoice alSynStartVoice alSynStartVoiceParams \
	         alSynStopVoice alSynSetPan alSynSetPitch alSynSetFXMix alSynSetPriority; do
		echo "void $f(void) { __builtin_trap(); }"
	done
	echo "void alSynAddPlayer(void) {}"
	echo "void alSynSetVol(void) {}"     # a stop's release ramp (test 10)
	echo "unsigned long osSetIntMask(unsigned long m) { return m; }"
} > "$T/stubs.c"
CFLAGS="-O1 -w -fcommon -fno-builtin -fno-strict-aliasing
	-DPLATFORM_PORT=1 -D_LANGUAGE_C=1 -D_MIPS_SZLONG=32 -DF3DEX_GBI -DNDEBUG
	-I$A -Ilib/ultralib/include/PR -Ilib/ultralib/include -I$A/buildss -Iport/include"
${CC:-gcc -m32} $CFLAGS \
	tools/test_evtq.c "$T/stubs.c" $A/event.c $A/sl.c $A/copy.c $A/heapinit.c $A/heapalloc.c $A/cents2ratio.c \
	$A/sndplayer.c $A/sndpallocate.c $A/sndpsetsound.c $A/sndpsetvol.c \
	$A/sndpsetpan.c $A/sndpsetpitch.c $A/sndpsetfxmix.c $A/sndpstop.c $A/sndpplay.c $A/sndpdeallocate.c \
	$A/csplayer.c $A/cspsetvol.c $A/cseq.c $A/seqplayer.c $A/seqpsetvol.c $A/seq.c \
	-lm -o "$T/test_evtq"
"$T/test_evtq"
# The differential test records the synthesizer calls itself (no stubs file).
${CC:-gcc -m32} $CFLAGS \
	tools/test_evtq_diff.c $A/event.c $A/sl.c $A/copy.c $A/heapinit.c $A/heapalloc.c \
	$A/sndplayer.c $A/sndpallocate.c $A/sndpdeallocate.c $A/sndpsetsound.c $A/sndpsetvol.c $A/sndpsetpan.c \
	$A/sndpsetpitch.c $A/sndpsetfxmix.c $A/sndpsetpriority.c $A/sndpstop.c $A/sndpplay.c $A/sndpplayat.c \
	-lm -o "$T/test_evtq_diff"
"$T/test_evtq_diff"
