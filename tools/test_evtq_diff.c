/* test_evtq_diff.c -- differential test of the sound player's full-queue coalescing (turoksnd/abi
 * sndplayer.c __sndpPostEvent / _sndpReclaim); run by tools/test_evtq.sh.
 *
 * Two ALSndPlayers get the same seeded random call sequence: one with a 2048-item queue, which the
 * sequence never fills, and one with 12-128 items, which it fills over and over, so its posts go through
 * the reclaim path. The calls are what the game makes, plus the rest of the API: play, play-at, stop,
 * volume, pan, pitch, fx mix, priority, allocate and deallocate, singly and as the game's per-tick block
 * (stop or play, then pitch, fx mix, pan, volume) for sounds that are playing, stopping or stopped, with
 * envelopes whose attack, decay and release are zero, timed or (decay) looped, so decays, timed stops and
 * ends fall among the posts. Nothing is flushed. The synthesizer is replaced by recording stubs.
 *
 * After every handler call the two players must agree on: the handler's return value; curTime,
 * nextDelta and nextEvent; every item on the event queue (order, delta, type, sound, value); every
 * ALSoundState field and the target; the alAllocVoice/Start/Stop/Free calls of the call, in order, each
 * with the setter values the voice had at that moment; and each voice's last pan, volume (and ramp),
 * pitch and fx mix. Pan/volume/pitch/fx calls themselves are not counted: on a full queue a superseded
 * one is not made at all. A trial ends early when a post is dropped (g_alEvtqDropped rises): a true
 * drop is a known loss and outside the claim that coalescing changes nothing.
 *
 * Deterministic: fixed seeds, no time or address dependence. Exit 0 = pass. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <libaudio.h>
#include "sndp.h"

extern unsigned long g_alEvtqDropped, g_alSndpCoalesced;

#define TRIALS      1000
#define STEPS       300
#define BIG_EVENTS  2048
#define MAX_SOUNDS  8
#define LOG_MAX     4096

/* ---- recording synthesizer ------------------------------------------------------------------------ */

enum { OP_ALLOC = 1, OP_START, OP_STOP, OP_FREE };

typedef struct {
	s32 vol, volTime, pan, fx, set;   /* set: bit 0 vol, 1 pan, 2 pitch, 3 fx */
	u32 pitch;                        /* bits */
} Setters;

typedef struct {
	int op, slot;
	long arg0, arg1, arg2;
	Setters snap;
} LogEntry;

static ALSndPlayer s_p[2];
static Setters     s_set[2][MAX_SOUNDS];
static LogEntry    s_log[2][LOG_MAX];
static int         s_nlog[2];
static ALWaveTable s_wave[MAX_SOUNDS];
static unsigned long s_starts, s_stops;

static int voiceOf(ALVoice *v, int *slot)
{
	int a;
	for (a = 0; a < 2; a++) {
		ALSoundState *b = (ALSoundState *)s_p[a].sndState;
		if (b && (ALSoundState *)v >= b && (ALSoundState *)v < b + s_p[a].maxSounds) {
			*slot = (int)((ALSoundState *)v - b);
			return a;
		}
	}
	fprintf(stderr, "test_evtq_diff: synthesizer call for an unknown voice\n");
	abort();
}

static void logOp(ALVoice *v, int op, long a0, long a1, long a2)
{
	int slot, a = voiceOf(v, &slot);
	LogEntry *e;
	if (s_nlog[a] >= LOG_MAX) { fprintf(stderr, "test_evtq_diff: voice log full\n"); abort(); }
	e = &s_log[a][s_nlog[a]++];
	e->op = op; e->slot = slot; e->arg0 = a0; e->arg1 = a1; e->arg2 = a2;
	e->snap = s_set[a][slot];
	if (a == 0 && op == OP_START) s_starts++;
	if (a == 0 && op == OP_STOP) s_stops++;
}

static Setters *setOf(ALVoice *v)
{
	int slot, a = voiceOf(v, &slot);
	return &s_set[a][slot];
}

void alSynNew(ALSynth *s, ALSynConfig *c)          { (void)s; (void)c; abort(); }   /* sl.c alInit */
void alSynDelete(ALSynth *s)                       { (void)s; abort(); }
void alSynAddPlayer(ALSynth *s, ALPlayer *client) { (void)s; (void)client; }
s32 alSynAllocVoice(ALSynth *s, ALVoice *v, ALVoiceConfig *vc)
{
	(void)s;
	v->priority = vc->priority; v->fxBus = vc->fxBus; v->unityPitch = vc->unityPitch;
	logOp(v, OP_ALLOC, vc->priority, vc->fxBus, vc->unityPitch);
	return 1;
}
void alSynFreeVoice(ALSynth *s, ALVoice *v)  { (void)s; logOp(v, OP_FREE, 0, 0, 0); }
void alSynStopVoice(ALSynth *s, ALVoice *v)  { (void)s; logOp(v, OP_STOP, 0, 0, 0); }
void alSynStartVoice(ALSynth *s, ALVoice *v, ALWaveTable *w)
{
	(void)s;
	logOp(v, OP_START, w ? (long)(w - s_wave) : -1, 0, 0);
}
void alSynSetVol(ALSynth *s, ALVoice *v, s16 vol, ALMicroTime t)
{
	Setters *p = setOf(v); (void)s;
	p->vol = vol; p->volTime = t; p->set |= 1;
}
void alSynSetPan(ALSynth *s, ALVoice *v, ALPan pan)   { Setters *p = setOf(v); (void)s; p->pan = pan; p->set |= 2; }
void alSynSetPitch(ALSynth *s, ALVoice *v, f32 ratio)
{
	Setters *p = setOf(v); (void)s;
	memcpy(&p->pitch, &ratio, sizeof p->pitch); p->set |= 4;
}
void alSynSetFXMix(ALSynth *s, ALVoice *v, u8 fx)     { Setters *p = setOf(v); (void)s; p->fx = fx; p->set |= 8; }
unsigned long osSetIntMask(unsigned long m) { return m; }

/* ---- comparison ------------------------------------------------------------------------------------- */

static char s_why[512];

/* An event as numbers that mean the same in both players: type, sound index, value. */
static void evKey(ALSndPlayer *p, ALSndpEvent *e, long k[3])
{
	k[0] = e->common.type;
	k[1] = -1;
	k[2] = 0;
	if (e->common.type == AL_SNDP_API_EVT)
		return;   /* its state is not a sound (alSndpNew leaves it unset on the first one) */
	if (e->common.state)
		k[1] = (long)(e->common.state - (ALSoundState *)p->sndState);
	switch (e->common.type) {
		case AL_SNDP_VOL_EVT:   k[2] = e->vol.vol; break;
		case AL_SNDP_PAN_EVT:   k[2] = e->pan.pan; break;
		case AL_SNDP_FX_EVT:    k[2] = e->fx.mix; break;
		case AL_SNDP_PITCH_EVT: { u32 b; memcpy(&b, &e->pitch.pitch, 4); k[2] = (long)b; } break;
		default: break;
	}
}

static int sameSet(const Setters *a, const Setters *b)
{
	return a->set == b->set && a->vol == b->vol && a->volTime == b->volTime && a->pan == b->pan &&
	       a->fx == b->fx && a->pitch == b->pitch;
}

static int compare(ALMicroTime r0, ALMicroTime r1)
{
	ALLink *l0, *l1;
	long k0[3], k1[3];
	int i, n;

	if (r0 != r1) { sprintf(s_why, "handler returned %ld vs %ld", (long)r0, (long)r1); return 1; }
	if (s_p[0].curTime != s_p[1].curTime || s_p[0].nextDelta != s_p[1].nextDelta) {
		sprintf(s_why, "curTime %ld/%ld nextDelta %ld/%ld", (long)s_p[0].curTime, (long)s_p[1].curTime,
		        (long)s_p[0].nextDelta, (long)s_p[1].nextDelta);
		return 1;
	}
	evKey(&s_p[0], (ALSndpEvent *)&s_p[0].nextEvent, k0);
	evKey(&s_p[1], (ALSndpEvent *)&s_p[1].nextEvent, k1);
	if (memcmp(k0, k1, sizeof k0)) {
		sprintf(s_why, "nextEvent type %ld sound %ld value %ld vs type %ld sound %ld value %ld",
		        k0[0], k0[1], k0[2], k1[0], k1[1], k1[2]);
		return 1;
	}
	for (n = 0, l0 = s_p[0].evtq.allocList.next, l1 = s_p[1].evtq.allocList.next; l0 || l1;
	     n++, l0 = l0->next, l1 = l1->next) {
		ALEventListItem *i0 = (ALEventListItem *)l0, *i1 = (ALEventListItem *)l1;
		if (!l0 || !l1) { sprintf(s_why, "queue item %d: only one queue has it", n); return 1; }
		evKey(&s_p[0], (ALSndpEvent *)&i0->evt, k0);
		evKey(&s_p[1], (ALSndpEvent *)&i1->evt, k1);
		if (i0->delta != i1->delta || memcmp(k0, k1, sizeof k0)) {
			sprintf(s_why, "queue item %d: delta %ld type %ld sound %ld value %ld vs delta %ld type %ld "
			        "sound %ld value %ld", n, (long)i0->delta, k0[0], k0[1], k0[2],
			        (long)i1->delta, k1[0], k1[1], k1[2]);
			return 1;
		}
	}
	if (s_p[0].target != s_p[1].target) { sprintf(s_why, "target"); return 1; }
	for (i = 0; i < s_p[0].maxSounds; i++) {
		ALSoundState *a = (ALSoundState *)s_p[0].sndState + i, *b = (ALSoundState *)s_p[1].sndState + i;
		if (a->sound != b->sound || a->priority != b->priority || memcmp(&a->pitch, &b->pitch, 4) ||
		    a->state != b->state || a->vol != b->vol || a->pan != b->pan || a->fxMix != b->fxMix ||
		    a->voice.priority != b->voice.priority || a->voice.fxBus != b->voice.fxBus ||
		    a->voice.unityPitch != b->voice.unityPitch) {
			sprintf(s_why, "sound %d state: state %ld/%ld vol %d/%d pan %d/%d pitch %g/%g fx %d/%d "
			        "priority %d/%d", i, (long)a->state, (long)b->state, a->vol, b->vol, a->pan, b->pan,
			        a->pitch, b->pitch, a->fxMix, b->fxMix, a->priority, b->priority);
			return 1;
		}
		if (!sameSet(&s_set[0][i], &s_set[1][i])) {
			sprintf(s_why, "voice %d last setters: vol %d/%d (ramp %d/%d) pan %d/%d fx %d/%d pitch %08x/%08x",
			        i, s_set[0][i].vol, s_set[1][i].vol, s_set[0][i].volTime, s_set[1][i].volTime,
			        s_set[0][i].pan, s_set[1][i].pan, s_set[0][i].fx, s_set[1][i].fx,
			        s_set[0][i].pitch, s_set[1][i].pitch);
			return 1;
		}
	}
	if (s_nlog[0] != s_nlog[1]) {
		sprintf(s_why, "%d vs %d voice alloc/start/stop/free calls", s_nlog[0], s_nlog[1]);
		return 1;
	}
	for (i = 0; i < s_nlog[0]; i++) {
		LogEntry *a = &s_log[0][i], *b = &s_log[1][i];
		if (a->op != b->op || a->slot != b->slot || a->arg0 != b->arg0 || a->arg1 != b->arg1 ||
		    a->arg2 != b->arg2 || !sameSet(&a->snap, &b->snap)) {
			sprintf(s_why, "voice call %d: op %d voice %d vs op %d voice %d (or its setter values)",
			        i, a->op, a->slot, b->op, b->slot);
			return 1;
		}
	}
	return 0;
}

/* ---- the call sequence --------------------------------------------------------------------------------- */

static u32 s_rng;
static u32 rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 17; s_rng ^= s_rng << 5; return s_rng; }
static u32 rn(u32 n) { return n ? rnd() % n : 0; }

static ALSound    s_snd[MAX_SOUNDS];
static ALEnvelope s_env[MAX_SOUNDS];

static ALMicroTime rtime(void)
{
	switch (rn(4)) {
		case 0:  return 0;
		case 1:  return 200 + (ALMicroTime)rn(4000);
		default: return 1000 + (ALMicroTime)rn(60000);
	}
}

/* One API call, made identically on both players. */
enum { C_SET, C_PLAY, C_PLAYAT, C_STOP, C_VOL, C_PAN, C_PITCH, C_FX, C_PRIO, C_ALLOC, C_DEALLOC };
typedef struct { int c, id; long v; f32 f; } Call;

static void apply(const Call *c)
{
	int a;
	for (a = 0; a < 2; a++) {
		ALSndPlayer *p = &s_p[a];
		switch (c->c) {
			case C_SET:     alSndpSetSound(p, (ALSndId)c->id); break;
			case C_PLAY:    alSndpPlay(p); break;
			case C_PLAYAT:  alSndpPlayAt(p, (ALMicroTime)c->v); break;
			case C_STOP:    alSndpStop(p); break;
			case C_VOL:     alSndpSetVol(p, (s16)c->v); break;
			case C_PAN:     alSndpSetPan(p, (ALPan)c->v); break;
			case C_PITCH:   alSndpSetPitch(p, c->f); break;
			case C_FX:      alSndpSetFXMix(p, (u8)c->v); break;
			case C_PRIO:    alSndpSetPriority(p, (ALSndId)c->id, (u8)c->v); break;
			case C_ALLOC:   alSndpAllocate(p, &s_snd[c->v]); break;
			case C_DEALLOC: alSndpDeallocate(p, (ALSndId)c->id); break;
		}
	}
}

static void call1(int c, int id, long v, f32 f)
{
	Call k;
	k.c = c; k.id = id; k.v = v; k.f = f;
	apply(&k);
}

static f32 rpitch(void)
{
	static const f32 tab[] = { 1.0f, 0.5f, 2.0f, 0.75f, 1.5f, 0.00001f, 0.0f, 3.9f };
	return rn(3) ? tab[rn(8)] : 0.25f + 0.001f * (f32)rn(3000);
}

/* What the game posts for one sound in one tick: a play every tick while it wants the sound started and
 * the sound is stopped (alSndpPlay posts nothing otherwise), or a stop every tick while it wants it
 * stopped; then the sound's parameters. What it wants changes now and then. */
static int s_want[MAX_SOUNDS];   /* 0 nothing, 1 playing, 2 stopped */

static void gameTick(int s)
{
	if (rn(40) == 0)
		s_want[s] = (int)rn(3);
	call1(C_SET, s, 0, 0);
	if (s_want[s] == 1)
		call1(C_PLAY, 0, 0, 0);
	else if (s_want[s] == 2)
		call1(C_STOP, 0, 0, 0);
	if (rn(4)) call1(C_PITCH, 0, 0, rpitch());
	if (rn(4)) call1(C_FX, 0, (long)rn(128), 0);
	if (rn(4)) call1(C_PAN, 0, (long)rn(128), 0);
	if (rn(4)) call1(C_VOL, 0, (long)rn(32768), 0);
}

/* One call: mostly game ticks; now and then any other API call. Plays and stops of one sound in turn
 * cannot be coalesced, so the rarer they are the longer a trial runs before a true drop ends it. */
static void randomCall(int nsnd)
{
	int s = (int)rn((u32)nsnd + 1);              /* the last slot has no sound until one is allocated */
	ALSoundState *st = (ALSoundState *)s_p[0].sndState + s;
	if (rn(16)) {
		gameTick(s);
		return;
	}
	switch (rn(10)) {
		case 0:  call1(C_SET, s, 0, 0); call1(C_PLAY, 0, 0, 0); break;
		case 1:  call1(C_SET, s, 0, 0); call1(C_STOP, 0, 0, 0); break;
		case 2:  call1(C_SET, s, 0, 0); call1(C_PLAYAT, 0, rn(2) ? 0 : (long)rtime(), 0); break;
		case 3:  call1(C_SET, s, 0, 0); call1(C_VOL, 0, (long)rn(32768), 0); break;
		case 4:  call1(C_SET, s, 0, 0); call1(C_PAN, 0, (long)rn(128), 0); break;
		case 5:  call1(C_SET, s, 0, 0); call1(C_PITCH, 0, 0, rpitch()); break;
		case 6:  call1(C_SET, s, 0, 0); call1(C_FX, 0, (long)rn(128), 0); break;
		case 7:  call1(C_PRIO, s, (long)rn(128), 0); break;
		default: /* a sound (re)allocated or freed; allocate fills the first empty slot */
			if (!st->sound) call1(C_ALLOC, 0, (long)rn(MAX_SOUNDS), 0);
			else if (st->state == AL_STOPPED && rn(4) == 0) call1(C_DEALLOC, s, 0, 0);
			break;
	}
}

/* ---- trials -------------------------------------------------------------------------------------------- */

static u8 s_heap[2][1 << 17];

static ALMicroTime handler(int a)
{
	return (*s_p[a].node.handler)(s_p[a].node.clientData);
}

int main(int argc, char **argv)
{
	static ALGlobals globals;
	int trials = argc > 1 ? atoi(argv[1]) : TRIALS;
	int t, fails = 0, endedByDrop = 0, handlerDrops = 0, fullTrials = 0;
	unsigned long calls = 0, coalesced = 0;

	alGlobals = &globals;
	for (t = 0; t < trials && fails < 3; t++) {
		ALHeap hp[2];
		ALSndpConfig sc;
		int a, step, nsnd, small, i;
		unsigned long d0, c0;

		s_rng = 0x9E3779B9u ^ (u32)(t * 2654435761u);
		if (!s_rng) s_rng = 1;
		rnd(); rnd();
		nsnd  = 2 + (int)rn(5);                       /* 2..6 sounds, the last slot left empty */
		small = 12 + (int)rn(117);                    /* 12..128 items */
		for (i = 0; i < MAX_SOUNDS; i++) {
			s_env[i].attackTime   = rtime();
			s_env[i].decayTime    = rn(3) == 0 ? -1 : rtime();
			s_env[i].releaseTime  = rtime();
			s_env[i].attackVolume = (u8)rn(128);
			s_env[i].decayVolume  = (u8)rn(128);
			s_snd[i].envelope     = &s_env[i];
			s_snd[i].wavetable    = &s_wave[i];
			s_snd[i].samplePan    = (ALPan)rn(128);
			s_snd[i].sampleVolume = (u8)rn(128);
		}
		memset(s_set, 0, sizeof s_set);
		for (a = 0; a < 2; a++) {
			memset(s_heap[a], 0, sizeof s_heap[a]);
			alHeapInit(&hp[a], s_heap[a], sizeof s_heap[a]);
			sc.maxSounds = nsnd + 1; sc.maxEvents = a ? small : BIG_EVENTS; sc.heap = &hp[a];
			memset(&s_p[a], 0, sizeof s_p[a]);
			alSndpNew(&s_p[a], &sc);
		}
		for (i = 0; i < MAX_SOUNDS; i++)
			s_want[i] = (int)rn(3);
		for (i = 0; i < nsnd; i++)
			call1(C_ALLOC, 0, (long)rn(MAX_SOUNDS), 0);
		d0 = g_alEvtqDropped; c0 = g_alSndpCoalesced;

		for (step = 0; step < STEPS; step++) {
			ALMicroTime r0, r1;
			int n, k;
			switch (rn(10)) {                         /* calls before the next handler call */
				case 0: case 1: case 2: case 3: n = (int)rn(4); break;
				case 4: case 5: case 6: n = (int)rn(16); break;
				case 7: case 8: n = (int)rn((u32)(2 * small)); break;
				default: n = (int)rn((u32)(6 * small)); break;
			}
			for (k = 0; k < n && g_alEvtqDropped == d0; k++)
				randomCall(nsnd);
			if (g_alEvtqDropped != d0)
				break;
			s_nlog[0] = s_nlog[1] = 0;
			r0 = handler(0);
			r1 = handler(1);
			calls++;
			if (g_alEvtqDropped != d0) {
				handlerDrops++;                       /* the handler's own post (an end, a decay's stop) */
				break;
			}
			if (compare(r0, r1)) {
				fprintf(stderr, "test_evtq_diff: FAIL trial %d (seed %d, %d sounds, %d-item queue) after "
				        "handler call %d: %s\n", t, t, nsnd, small, step, s_why);
				fails++;
				break;
			}
		}
		if (g_alEvtqDropped != d0) endedByDrop++;
		if (g_alSndpCoalesced != c0) fullTrials++;
		coalesced += g_alSndpCoalesced - c0;
	}
	if (fails) {
		fprintf(stderr, "test_evtq_diff: %d trial(s) failed\n", fails);
		return 1;
	}
	printf("test_evtq_diff: PASS (%d trials, %lu handler calls compared; %d trials filled the small queue, "
	       "%lu coalesced, %d ended at a true drop, %d of them a handler post; %lu voices started, %lu stopped)\n",
	       trials, calls, fullTrials, coalesced, endedByDrop, handlerDrops, s_starts, s_stops);
	return 0;
}
