/* turok_audiojob.h — one synthesized audio frame between its BUILD and MIX halves
 * (src/PR/tengine/audiomgr.c). exp/synth-core1: the 3DS audio thread holds the synth lock
 * only for BUILD and runs MIX unlocked, the way the N64 ran the RSP task beside game code. */
#ifndef TUROK_AUDIOJOB_H
#define TUROK_AUDIOJOB_H
#include <stdint.h>

typedef struct {
	void    *list;		/* the finished Acmd list (owned by the job until MIX returns) */
	int16_t *out;		/* host output buffer the final A_SAVEBUFF writes */
	int32_t  nCmds;		/* commands in the list */
	int32_t  nSamples;	/* stereo samples in the frame */
} TurokAudioJob;

void turokAudioManagerBuild(TurokAudioJob *job);		/* CPU half: under the synth lock */
void turokAudioManagerMix(const TurokAudioJob *job);	/* RSP half: lock-free */
void turokAudioManagerFrame(void);						/* both, in order (PC path) */

#endif
