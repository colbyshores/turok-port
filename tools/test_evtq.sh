#!/bin/sh
# test_evtq.sh -- build and run tools/test_evtq.c against the libaudio players in turoksnd/abi
# (host; exit 0 = pass). The flags are the ones tools/build_port.sh compiles turoksnd/abi with.
set -eu
cd "$(dirname "$0")/.."
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
A=turoksnd/abi
# The synthesizer entry points the players reference. Nothing the test posts reaches one of them.
{
	for f in alSynNew alSynDelete alSynAllocVoice alSynFreeVoice alSynStartVoice alSynStartVoiceParams \
	         alSynStopVoice alSynSetVol alSynSetPan alSynSetPitch alSynSetFXMix alSynSetPriority; do
		echo "void $f(void) { __builtin_trap(); }"
	done
	echo "void alSynAddPlayer(void) {}"
	echo "unsigned long osSetIntMask(unsigned long m) { return m; }"
} > "$T/stubs.c"
${CC:-gcc -m32} -O1 -w -fcommon -fno-builtin -fno-strict-aliasing \
	-DPLATFORM_PORT=1 -D_LANGUAGE_C=1 -D_MIPS_SZLONG=32 -DF3DEX_GBI -DNDEBUG \
	-I$A -Ilib/ultralib/include/PR -Ilib/ultralib/include -I$A/buildss -Iport/include \
	tools/test_evtq.c "$T/stubs.c" $A/event.c $A/sl.c $A/copy.c $A/heapinit.c $A/heapalloc.c $A/cents2ratio.c \
	$A/sndplayer.c $A/sndpallocate.c $A/sndpsetsound.c $A/sndpsetvol.c \
	$A/csplayer.c $A/cspsetvol.c $A/cseq.c $A/seqplayer.c $A/seqpsetvol.c $A/seq.c \
	-lm -o "$T/test_evtq"
"$T/test_evtq"
