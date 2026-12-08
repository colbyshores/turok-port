/* turok_amixer_selftest.c — the optimized classic-ABI mixer must be BIT-IDENTICAL to the original.
 *
 * exp/synth-core1. turok_amixer_ref.inc is turok_amixer.c exactly as it stood before the ARM11
 * optimizations (commit c0d3381), compiled here under renamed entry points. Both mixers run the
 * same randomized command lists — the shape alAudioFrame emits per voice (LOADBUFF, LOADADPCM,
 * SETLOOP, ADPCM, DMEMMOVE, RESAMPLE, 5x SETVOL, ENVMIXER), then MIXER, INTERLEAVE, SAVEBUFF —
 * each against its OWN copy of every DRAM buffer the list points at (decoder/resampler/envelope
 * state, output). After every frame the two worlds must be byte-identical.
 *
 * Run it where the code runs: host (TUROK_AMIX_SELFTEST=<frames>) proves the C paths; the 3DS
 * (`amix_selftest 1` in turok.cfg) proves the ARM paths (SSAT etc.), which this host cannot
 * execute. Returns the number of mismatching frames (0 = PASS).
 */
#include <stdint.h>
#include <string.h>
#include <stdio.h>

#define turokAudioMixer            turokAudioMixerRef
#define turokAudioMixerProfile     turokAudioMixerRefProfile
#define turokAudioMixerProfileTake turokAudioMixerRefProfileTake
#include "turok_amixer_ref.inc"
#undef turokAudioMixer
#undef turokAudioMixerProfile
#undef turokAudioMixerProfileTake

extern void turokAudioMixer(Acmd *list, s32 len, s16 *out, s32 nSamples);

#define ST_VOICES 6
#define ST_CMDS   (ST_VOICES * 20 + 32)

typedef struct {
	int16_t book[8 * 2 * 8];
	int16_t loopstate[16];
	int16_t adpcm[ST_VOICES][16];
	int16_t res[ST_VOICES][16];
	int32_t env[ST_VOICES][8];		/* the envmixer casts this to {int32 t[2], rate[2]; int16 ...} */
	uint8_t samples[ST_VOICES][1024];
	int16_t out[2 * 192 + 64];
} __attribute__((aligned(16))) StWorld;

static StWorld s_wa, s_wb;
static Acmd s_la[ST_CMDS], s_lb[ST_CMDS];

static uint32_t st_rng;
static uint32_t st_rand(void) { st_rng ^= st_rng << 13; st_rng ^= st_rng >> 17; st_rng ^= st_rng << 5; return st_rng; }

#define W(op, a) (((uint32_t)(op) << 24) | ((uint32_t)(a) & 0xffffffu))
static int st_put(Acmd *l, int n, uint32_t w0, uint32_t w1) { l[n].words.w0 = w0; l[n].words.w1 = w1; return n + 1; }
#define P(ptr) ((uint32_t)(uintptr_t)(ptr))

/* Per-voice parameters drawn once per frame so both lists carry the same values. */
typedef struct { uint8_t aflags, rflags, eflags; uint16_t pitch; int16_t vl, vr, tl, tr, dry, wet; int32_t rl, rr; } StVoice;

static int st_build(Acmd *l, StWorld *w, const StVoice *v, int16_t g1, int16_t g2)
{
	int n = 0, i;
	n = st_put(l, n, W(A_CLEARBUFF, 0x800), 0x170);
	n = st_put(l, n, W(A_CLEARBUFF, 0x980), 0x170);
	n = st_put(l, n, W(A_CLEARBUFF, 0xB00), 0x170);
	n = st_put(l, n, W(A_CLEARBUFF, 0xC80), 0x170);
	for (i = 0; i < ST_VOICES; i++) {
		n = st_put(l, n, W(A_SETBUFF, 0x000), (0x100u << 16) | 0x170);
		n = st_put(l, n, W(A_LOADBUFF, 0), P(w->samples[i]));
		n = st_put(l, n, W(A_LOADADPCM, sizeof w->book), P(w->book));
		n = st_put(l, n, W(A_SETLOOP, 0), P(w->loopstate));
		n = st_put(l, n, W(A_ADPCM, (uint32_t)v[i].aflags << 16), P(w->adpcm[i]));
		n = st_put(l, n, W(A_DMEMMOVE, 0x120), (0x2A0u << 16) | 0x170);
		n = st_put(l, n, W(A_SETBUFF, 0x2A0), (0x600u << 16) | 0x170);
		n = st_put(l, n, W(A_RESAMPLE, ((uint32_t)v[i].rflags << 16) | v[i].pitch), P(w->res[i]));
		n = st_put(l, n, W(A_SETVOL, ((uint32_t)(A_VOL | A_LEFT) << 16) | (uint16_t)v[i].vl), 0);
		n = st_put(l, n, W(A_SETVOL, ((uint32_t)A_VOL << 16) | (uint16_t)v[i].vr), 0);
		n = st_put(l, n, W(A_SETVOL, ((uint32_t)(A_RATE | A_LEFT) << 16) | (uint16_t)v[i].tl), (uint32_t)v[i].rl);
		n = st_put(l, n, W(A_SETVOL, ((uint32_t)A_RATE << 16) | (uint16_t)v[i].tr), (uint32_t)v[i].rr);
		n = st_put(l, n, W(A_SETVOL, ((uint32_t)A_AUX << 16) | (uint16_t)v[i].dry), (uint16_t)v[i].wet);
		n = st_put(l, n, W(A_SETBUFF, 0x600), (0x800u << 16) | 0x170);
		n = st_put(l, n, W(A_SETBUFF, ((uint32_t)A_AUX << 16) | 0x980), (0xB00u << 16) | 0xC80);
		n = st_put(l, n, W(A_ENVMIXER, (uint32_t)v[i].eflags << 16), P(w->env[i]));
	}
	n = st_put(l, n, W(A_MIXER, (uint16_t)g1), (0xB00u << 16) | 0x800);
	n = st_put(l, n, W(A_MIXER, (uint16_t)g2), (0xC80u << 16) | 0x980);
	n = st_put(l, n, W(A_SETBUFF, 0x000), (0x000u << 16) | 0x170);
	n = st_put(l, n, W(A_INTERLEAVE, 0), (0x800u << 16) | 0x980);
	n = st_put(l, n, W(A_SETBUFF, 0x000), (0x000u << 16) | 0x2E0);
	n = st_put(l, n, W(A_SAVEBUFF, 0), P(w->out));
	return n;
}

static int16_t st_s16(void) { return (int16_t)(st_rand() & 0xffff); }

int turokAudioMixerSelftest(int frames, uint32_t seed)
{
	StVoice v[ST_VOICES];
	int f, i, bad = 0;
	st_rng = seed ? seed : 0x2545F491u;
	for (i = 0; i < (int)sizeof s_wa; i++) ((uint8_t *)&s_wa)[i] = (uint8_t)st_rand();
	memset(s_wa.adpcm, 0, sizeof s_wa.adpcm); memset(s_wa.res, 0, sizeof s_wa.res); memset(s_wa.env, 0, sizeof s_wa.env);
	for (i = 0; i < 8 * 2 * 8; i++) s_wa.book[i] = (int16_t)((int32_t)st_s16() / 4);	/* codebook-sized taps */
	/* VALID VADPCM framing: every 9-byte frame starts with a header whose low nibble is the
	 * predictor index (< the book's 8) and high nibble the shift (<= 12). Random headers made BOTH
	 * mixers index s_adpcm_table[12] - past the table, into each TU's own neighbouring statics
	 * (ASan: global-buffer-overflow in k_adpcm) - so identical code disagreed. Real banks never
	 * carry such a header. */
	for (i = 0; i < ST_VOICES; i++) {
		int k;
		for (k = 0; k + 9 <= (int)sizeof s_wa.samples[i]; k += 9)
			s_wa.samples[i][k] = (uint8_t)(((st_rand() % 13) << 4) | (st_rand() & 7));
	}
	s_wb = s_wa;
	for (f = 0; f < frames; f++) {
		int16_t g1 = (st_rand() & 3) ? st_s16() : (int16_t)-0x8000, g2 = st_s16();
		for (i = 0; i < ST_VOICES; i++) {
			int32_t span;
			int len = 1 + (int)(st_rand() % 3000);
			v[i].aflags = (f == 0) ? A_INIT : ((st_rand() & 7) == 0 ? A_LOOP : 0);
			v[i].rflags = (f == 0) ? A_INIT : ((st_rand() & 3) == 0 ? 2 : 0);
			v[i].eflags = (f == 0 || (st_rand() & 7) == 0) ? A_INIT : 0;
			v[i].pitch  = (uint16_t)(0x1000 + st_rand() % 0xF000);
			v[i].vl = st_s16(); v[i].vr = st_s16(); v[i].tl = st_s16(); v[i].tr = st_s16();
			if (st_rand() & 1) { v[i].vl &= 0x7fff; v[i].vr &= 0x7fff; v[i].tl &= 0x7fff; v[i].tr &= 0x7fff; }
			switch (st_rand() & 7) {	/* hard pans: one channel silent (and its gains 0) */
			case 0: v[i].vl = v[i].tl = 0; break;
			case 1: v[i].vr = v[i].tr = 0; break;
			default: break;
			}
			v[i].dry = st_s16();
			v[i].wet = (st_rand() & 1) ? 0 : st_s16();		/* half the voices: no aux send */
			/* rate = (target - vol) spread over len samples, <<16, as a bounded ramp (the >>3 the
			 * envmixer applies keeps t += rate in range); sometimes exactly 0 (steady voice) */
			span = (int32_t)((((int64_t)v[i].tl - v[i].vl) * 65536) / len);
			v[i].rl = (st_rand() & 3) ? span : 0;
			span = (int32_t)((((int64_t)v[i].tr - v[i].vr) * 65536) / len);
			v[i].rr = (st_rand() & 3) ? span : 0;
			if ((st_rand() & 15) == 0) { v[i].tl = v[i].vl; v[i].rl = 0; }	/* already at target */
		}
		{
			int na = st_build(s_la, &s_wa, v, g1, g2), nb = st_build(s_lb, &s_wb, v, g1, g2);
			turokAudioMixerRef(s_la, na, s_wa.out, 184);
			turokAudioMixer(s_lb, nb, s_wb.out, 184);
		}
		if (memcmp(&s_wa, &s_wb, sizeof s_wa) != 0) {
			if (bad < 4) {
				size_t k;
				for (k = 0; k < sizeof s_wa && ((uint8_t *)&s_wa)[k] == ((uint8_t *)&s_wb)[k]; k++) ;
				fprintf(stderr, "[amixtest] frame %d differs at world byte %u\n", f, (unsigned)k);
			}
			bad++;
			s_wb = s_wa;	/* resync so one divergence does not cascade */
		}
	}
	return bad;
}
