/*
 * turok_audiodiag.h - the sound-bank registry (which wave is which, by bank and table offset; used by the
 * voice pack on every platform) and the host-only diagnostics: the synth's voice/wave statistics
 * (TUROK_VOICESTATS) and the wave dump that feeds the voice pack (TUROK_WAVEDUMP).
 *
 * The diagnostics are dormant unless their environment variable is set, so a default run is unchanged,
 * and are not compiled on the 3DS (no getenv, no host tooling).
 */
#ifndef TUROK_AUDIODIAG_H
#define TUROK_AUDIODIAG_H

#include <stdint.h>

struct ALWaveTable_s;

/* The two sound banks the game loads. Their ids are part of the voice-pack key (turok_voicepack.h). */
enum {
    TUROK_BANK_SEQ = 0,     /* music instruments (seqctl/seqtbl) */
    TUROK_BANK_SFX = 1,     /* sound effects     (sfxctl/sfxtbl) */
    TUROK_BANK_COUNT
};

/* Everything that identifies a wave independently of where the host loaded it. */
typedef struct {
    int      bank;          /* TUROK_BANK_* */
    uint32_t tblOffset;     /* byte offset of the wave's data inside the bank's sample table */
    uint32_t byteLen;       /* wave length in bytes as stored (9 bytes per 16 VADPCM samples) */
    int      isAdpcm;       /* 1 = VADPCM, 0 = raw big-endian PCM16 */
    uint32_t nsamples;      /* decoded sample count */
    uint32_t loopStart, loopEnd, loopCount;   /* all zero when the wave does not loop */
} TurokWaveInfo;

/* Called by the bank loader once a bank has been relocated (turokBnkfNew). */
void turokAudioBankRegister(int bank, void *bankFile, const uint8_t *tbl);

/* The relocated ALBankFile registered for `bank`, or NULL. */
void *turokAudioBankFile(int bank);

/* Describe a wave of a registered bank; returns 0 when `w` lies in none of them. */
int turokAudioWaveInfo(const struct ALWaveTable_s *w, TurokWaveInfo *out);

/* TUROK_VOICESTATS=1: per-frame physical voice census and the set of waves started (see turok_voicestats.c). */
int  turokVoiceStatsEnabled(void);
void turokVoiceStatsFrame(int allocated, int playing);   /* once per synth frame, after the command list is built */
void turokVoiceStatsWave(const struct ALWaveTable_s *w);

/* TUROK_WAVEDUMP=<dir>: write every wave of both banks to <dir> and exit (see turok_wavedump.c). */
void turokWaveDumpIfRequested(void);

#endif
