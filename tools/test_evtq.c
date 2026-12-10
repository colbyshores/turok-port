/* test_evtq.c -- host test of the libaudio players' event queues (turoksnd/abi sndplayer.c, csplayer.c,
 * seqplayer.c); run by tools/test_evtq.sh.
 *
 * A player's voice handler loops until it reads an event with a delta, and the one event that always has
 * one is its own API event, which comes back every frameTime. The application posts into the same queue
 * (alSndpSetVol, alCSPSetVol, ...) and a full queue drops what is posted. The test fills each player's
 * queue past its size between handler calls, the way a game thread does when it runs many ticks per
 * synth frame, and checks:
 *   1. the handler returns (an alarm fails the test if it spins on an empty queue);
 *   2. it comes back every frameTime before, during and after the overflow;
 *   3. the queue holds exactly one API event after every call, and no item is lost: allocated + free
 *      equals the queue size.
 * The sound player is filled twice: with alternating plays and stops of a sound slot that has no sound
 * (the handler returns on both), which nothing replaces, so the queue overflows and drops (counted in
 * g_alEvtqDropped); and with volume posts, which a full queue coalesces instead.
 *
 * Then the sound player's coalescing on a full queue (sndplayer.c __sndpPostEvent):
 *   4. with a free item a post is queued as before (nothing coalesced);
 *   5. parameter posts for several sounds, many times the queue size between handler calls, leave each
 *      sound with the last value posted and drop nothing;
 *   6. a parameter posted before another event for the same sound (here a stop) is never replaced by one
 *      posted after it, and the API event is never taken;
 *   7, 8. a stop (a play) and the parameters posted every tick, as the game does for a sound it is
 *      stopping (starting), drop nothing and leave the last values;
 *   9. plays and stops in turn, which coalesce only a play after a play, still overflow: the drops are
 *      counted;
 *   10. the end a stop posts from inside the handler is not dropped when the game has filled the queue.
 * The synthesizer is not linked (test_evtq.sh supplies stubs): the events posted here never reach a voice.
 * Exit 0 = pass. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>

#include <libaudio.h>
#include "sndp.h"

#define MAX_EVENTS 8
#define MAX_EVENTS2 16

extern unsigned long g_alEvtqDropped, g_alSndpCoalesced;
#define FRAME_TIME AL_USEC_PER_FRAME

static const char *s_player = "?";
static int fails;

#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "test_evtq: FAIL %s: ", s_player); \
                                       fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); \
                                       fails++; } } while (0)

static void on_alarm(int sig)
{
	static const char a[] = "test_evtq: FAIL ";
	static const char b[] = ": the voice handler did not return (empty event queue)\n";
	(void)sig;
	if (write(2, a, sizeof a - 1) < 0 || write(2, s_player, strlen(s_player)) < 0) _exit(1);
	if (write(2, b, sizeof b - 1) < 0) _exit(1);
	_exit(1);
}

static int count(ALLink *head, int type)
{
	int n = 0;
	ALLink *l;
	for (l = head->next; l && n <= 4 * MAX_EVENTS2; l = l->next)
		if (type < 0 || ((ALEventListItem *)l)->evt.type == type) n++;
	return n;
}

/* One handler call; the queue is whole and holds the API event once. */
static ALMicroTime callN(ALPlayer *node, ALEventQueue *q, int apiType, const char *when, int size)
{
	ALMicroTime d;
	alarm(5);
	d = (*node->handler)(node->clientData);
	alarm(0);
	CHECK(count(&q->allocList, -1) + count(&q->freeList, -1) == size,
	      "%s: %d allocated + %d free items, want %d",
	      when, count(&q->allocList, -1), count(&q->freeList, -1), size);
	CHECK(count(&q->allocList, apiType) == 1, "%s: %d API events on the queue, want 1",
	      when, count(&q->allocList, apiType));
	return d;
}

static ALMicroTime call(ALPlayer *node, ALEventQueue *q, int apiType, const char *when)
{
	return callN(node, q, apiType, when, MAX_EVENTS);
}

static void run(const char *name, ALPlayer *node, ALEventQueue *q, int apiType, void (*post)(void))
{
	int round, i, k;
	s_player = name;
	for (i = 0; i < 4; i++)
		CHECK(call(node, q, apiType, "idle") == FRAME_TIME,
		      "idle call %d: the handler is not back in one frameTime", i);
	for (round = 0; round < 200; round++) {
		int posts = (round % 7) * MAX_EVENTS / 2;            /* 0 .. 3 queues' worth */
		for (k = 0; k < posts; k++) (*post)();
		CHECK(call(node, q, apiType, "after posts") == FRAME_TIME,
		      "round %d (%d posts): the handler is not back in one frameTime", round, posts);
		CHECK(count(&q->allocList, -1) == 1,
		      "round %d: %d events left after the handler, want only the API event",
		      round, count(&q->allocList, -1));
	}
}

static ALSndPlayer s_sndp;
static ALCSPlayer  s_csp;
static ALSeqPlayer s_seqp;
static void post_sndp(void) { alSndpSetSound(&s_sndp, 0); alSndpSetVol(&s_sndp, 1000); }
static void post_sndp_ctl(void)   /* slot 1 has no sound: a play and a stop both return in the handler */
{
	static int n;
	alSndpSetSound(&s_sndp, 1);
	if (n++ & 1) alSndpStop(&s_sndp); else alSndpPlay(&s_sndp);
}
static void post_csp(void)  { alCSPSetVol(&s_csp, 1000); }
static void post_seqp(void) { alSeqpSetVol(&s_seqp, 1000); }

/* 4-6: the sound player's coalescing, on a 2-sound player with a MAX_EVENTS2-item queue. */
static ALSndPlayer s_sndp2;
static void post_params(int s, int k)
{
	alSndpSetSound(&s_sndp2, s);
	alSndpSetVol(&s_sndp2, (s16)(100 + 10 * k + s));
	alSndpSetPan(&s_sndp2, (ALPan)((k + 7 * s) % 128));
	alSndpSetPitch(&s_sndp2, 1.0f + 0.01f * (f32)k + 0.5f * (f32)s);
	alSndpSetFXMix(&s_sndp2, (u8)((k + 3 * s) % 127));
}

static void coalesce(ALHeap *hp)
{
	static ALSound sound;
	ALSndpConfig sc;
	ALSoundState *st;
	ALLink *l;
	unsigned long d0, c0;
	int s, k, n, sawStop, before, after, lastAfter;

	s_player = "sound player coalescing";
	sc.maxSounds = 2; sc.maxEvents = MAX_EVENTS2; sc.heap = hp;
	alSndpNew(&s_sndp2, &sc);
	CHECK(alSndpAllocate(&s_sndp2, &sound) == 0 && alSndpAllocate(&s_sndp2, &sound) == 1, "allocate");
	st = (ALSoundState *)s_sndp2.sndState;
	callN(&s_sndp2.node, &s_sndp2.evtq, AL_SNDP_API_EVT, "idle", MAX_EVENTS2);

	/* 4. room on the queue: every post is queued, nothing is coalesced */
	c0 = g_alSndpCoalesced; d0 = g_alEvtqDropped;
	alSndpSetSound(&s_sndp2, 0);
	for (k = 0; k < 5; k++) alSndpSetVol(&s_sndp2, (s16)k);
	CHECK(count(&s_sndp2.evtq.allocList, AL_SNDP_VOL_EVT) == 5 && g_alSndpCoalesced == c0,
	      "4: %d volume events queued, %lu coalesced; want 5, 0",
	      count(&s_sndp2.evtq.allocList, AL_SNDP_VOL_EVT), g_alSndpCoalesced - c0);
	callN(&s_sndp2.node, &s_sndp2.evtq, AL_SNDP_API_EVT, "4", MAX_EVENTS2);
	CHECK(st[0].vol == 4, "4: volume %d, want 4", st[0].vol);

	/* 5. far more parameter posts than the queue holds: the last values win, nothing is dropped */
	for (n = 0; n < 3; n++) {
		c0 = g_alSndpCoalesced; d0 = g_alEvtqDropped;
		for (k = 0; k < 50 * (n + 1); k++)
			for (s = 0; s < 2; s++) post_params(s, k);
		callN(&s_sndp2.node, &s_sndp2.evtq, AL_SNDP_API_EVT, "5", MAX_EVENTS2);
		k--;
		for (s = 0; s < 2; s++) {
			CHECK(st[s].vol == (s16)(100 + 10 * k + s), "5.%d sound %d: volume %d, want %d", n, s, st[s].vol, 100 + 10 * k + s);
			CHECK(st[s].pan == (ALPan)((k + 7 * s) % 128), "5.%d sound %d: pan %d", n, s, st[s].pan);
			{ volatile f32 want = 1.0f + 0.01f * (f32)k + 0.5f * (f32)s;   /* stored: no x87 excess precision */
			  CHECK(st[s].pitch == want, "5.%d sound %d: pitch %f, want %f", n, s, st[s].pitch, want); }
			CHECK(st[s].fxMix == (u8)((k + 3 * s) % 127), "5.%d sound %d: fx mix %d", n, s, st[s].fxMix);
		}
		CHECK(g_alEvtqDropped == d0, "5.%d: %lu posts dropped, want 0", n, g_alEvtqDropped - d0);
		CHECK(g_alSndpCoalesced > c0, "5.%d: nothing coalesced", n);
		CHECK(count(&s_sndp2.evtq.allocList, -1) == 1, "5.%d: %d events left, want the API event",
		      n, count(&s_sndp2.evtq.allocList, -1));
	}

	/* 6. a volume posted before a stop stays; the ones after it coalesce among themselves */
	d0 = g_alEvtqDropped;
	alSndpSetSound(&s_sndp2, 0);
	alSndpSetVol(&s_sndp2, 1);
	alSndpStop(&s_sndp2);
	for (k = 2; k <= 60; k++) alSndpSetVol(&s_sndp2, (s16)k);
	sawStop = 0; before = after = 0; lastAfter = -1;
	for (l = s_sndp2.evtq.allocList.next; l; l = l->next) {
		ALSndpEvent *e = (ALSndpEvent *)&((ALEventListItem *)l)->evt;
		if (e->common.type == AL_SNDP_STOP_EVT) sawStop = 1;
		else if (e->common.type == AL_SNDP_VOL_EVT) {
			if (!sawStop) { before++; CHECK(e->vol.vol == 1, "6: the volume before the stop is %d, want 1", e->vol.vol); }
			else { after++; lastAfter = e->vol.vol; }
		}
	}
	CHECK(sawStop && before == 1 && after == MAX_EVENTS2 - 3 && lastAfter == 60,
	      "6: stop %d, %d volume(s) before it, %d after it ending %d; want 1, 1, %d ending 60",
	      sawStop, before, after, lastAfter, MAX_EVENTS2 - 3);
	CHECK(count(&s_sndp2.evtq.allocList, AL_SNDP_API_EVT) == 1, "6: the API event is not on the queue");
	CHECK(g_alEvtqDropped == d0, "6: %lu posts dropped, want 0", g_alEvtqDropped - d0);
	callN(&s_sndp2.node, &s_sndp2.evtq, AL_SNDP_API_EVT, "6", MAX_EVENTS2);
	CHECK(st[0].vol == 60, "6: volume %d, want 60", st[0].vol);

	/* 7. a stop and the parameters, every tick (what the game posts for a sound it is stopping): the
	 *    queue stays full, the volume before the first stop stays first, nothing is dropped, and the
	 *    handler leaves the last values */
	d0 = g_alEvtqDropped;
	alSndpSetSound(&s_sndp2, 1);
	alSndpSetVol(&s_sndp2, 7);
	for (k = 0; k < 100; k++) {
		alSndpStop(&s_sndp2);
		post_params(1, k);
	}
	CHECK(count(&s_sndp2.evtq.allocList, AL_SNDP_STOP_EVT) >= 1, "7: no stop on the queue");
	CHECK(((ALSndpEvent *)&((ALEventListItem *)s_sndp2.evtq.allocList.next)->evt)->vol.vol == 7,
	      "7: the volume before the first stop is not first on the queue");
	CHECK(g_alEvtqDropped == d0, "7: %lu posts dropped, want 0", g_alEvtqDropped - d0);
	callN(&s_sndp2.node, &s_sndp2.evtq, AL_SNDP_API_EVT, "7", MAX_EVENTS2);
	CHECK(st[1].vol == (s16)(100 + 10 * 99 + 1), "7: volume %d, want %d", st[1].vol, 100 + 10 * 99 + 1);

	/* 8. the same with a play every tick */
	d0 = g_alEvtqDropped;
	alSndpSetSound(&s_sndp2, 1);
	for (k = 0; k < 100; k++) {
		alSndpSetSound(&s_sndp2, 1);
		alSndpPlay(&s_sndp2);
		post_params(1, k);
	}
	CHECK(count(&s_sndp2.evtq.allocList, AL_SNDP_PLAY_EVT) >= 1, "8: no play on the queue");
	CHECK(g_alEvtqDropped == d0, "8: %lu posts dropped, want 0", g_alEvtqDropped - d0);
	alEvtqFlushType(&s_sndp2.evtq, AL_SNDP_PLAY_EVT);   /* the synthesizer is not linked */
	callN(&s_sndp2.node, &s_sndp2.evtq, AL_SNDP_API_EVT, "8", MAX_EVENTS2);
	CHECK(st[1].vol == (s16)(100 + 10 * 99 + 1), "8: volume %d, want %d", st[1].vol, 100 + 10 * 99 + 1);

	/* 10. the handler's own post on a full queue: a stop the handler took off the queue at the end of
	 *     one call (here a timed stop, as a decay posts) is handled at the start of the next, after the
	 *     game has filled the queue; the end it posts must not be dropped */
	{
		static ALEnvelope env;
		ALSndpEvent ev;
		env.releaseTime = 10 * 1000 * 1000;   /* the end must not fire during the test */
		sound.envelope = &env;
		st[0].state = AL_PLAYING;
		ev.common.type = AL_SNDP_STOP_EVT;
		ev.common.state = &st[0];
		alEvtqPostEvent(&s_sndp2.evtq, (ALEvent *)&ev, FRAME_TIME / 2);
		callN(&s_sndp2.node, &s_sndp2.evtq, AL_SNDP_API_EVT, "10 idle", MAX_EVENTS2);   /* -> nextEvent: the stop */
		CHECK(s_sndp2.nextEvent.type == AL_SNDP_STOP_EVT, "10: the handler does not hold the stop");
		d0 = g_alEvtqDropped;
		for (k = 0; k < 3 * MAX_EVENTS2; k++) post_params(1, k);
		callN(&s_sndp2.node, &s_sndp2.evtq, AL_SNDP_API_EVT, "10", MAX_EVENTS2);
		CHECK(st[0].state == AL_STOPPING && count(&s_sndp2.evtq.allocList, AL_SNDP_END_EVT) == 1,
		      "10: state %d, %d end events; want AL_STOPPING, 1 (the end was dropped)",
		      (int)st[0].state, count(&s_sndp2.evtq.allocList, AL_SNDP_END_EVT));
		CHECK(g_alEvtqDropped == d0, "10: %lu posts dropped, want 0", g_alEvtqDropped - d0);
		alEvtqFlushType(&s_sndp2.evtq, AL_SNDP_END_EVT);
		st[0].state = AL_STOPPED;
		while (count(&s_sndp2.evtq.allocList, -1) > 1)
			callN(&s_sndp2.node, &s_sndp2.evtq, AL_SNDP_API_EVT, "10 drain", MAX_EVENTS2);
	}

	/* 9. plays and stops in turn: none replaces another, so once the queue is full (8 plays, 7 stops) each
	 *    stop is dropped and counted, and each play, which comes after a play, is not posted */
	d0 = g_alEvtqDropped; c0 = g_alSndpCoalesced;
	alSndpSetSound(&s_sndp2, 1);
	for (k = 0; k < 2 * MAX_EVENTS2; k++)
		if (k & 1) alSndpStop(&s_sndp2); else alSndpPlay(&s_sndp2);
	CHECK(g_alEvtqDropped - d0 == 9 && g_alSndpCoalesced - c0 == 8,
	      "9: %lu dropped, %lu not posted; want 9, 8", g_alEvtqDropped - d0, g_alSndpCoalesced - c0);
	alEvtqFlushType(&s_sndp2.evtq, AL_SNDP_PLAY_EVT);
	callN(&s_sndp2.node, &s_sndp2.evtq, AL_SNDP_API_EVT, "9", MAX_EVENTS2);
}

int main(void)
{
	static u8 heapBuf[1 << 16];
	static ALGlobals globals;
	static ALSound sound;
	ALHeap hp;
	ALSndpConfig sc;
	ALSeqpConfig qc;

	signal(SIGALRM, on_alarm);
	alGlobals = &globals;
	alHeapInit(&hp, heapBuf, sizeof heapBuf);

	sc.maxSounds = 2; sc.maxEvents = MAX_EVENTS; sc.heap = &hp;
	alSndpNew(&s_sndp, &sc);
	alSndpAllocate(&s_sndp, &sound);
	alSndpDeallocate(&s_sndp, alSndpAllocate(&s_sndp, &sound));
	{ unsigned long d0 = g_alEvtqDropped;
	  run("sound player, plays and stops", &s_sndp.node, &s_sndp.evtq, AL_SNDP_API_EVT, post_sndp_ctl);
	  CHECK(g_alEvtqDropped > d0, "a full queue dropped nothing (the overflow was not reached)"); }
	run("sound player, volume", &s_sndp.node, &s_sndp.evtq, AL_SNDP_API_EVT, post_sndp);

	memset(&qc, 0, sizeof qc);
	qc.maxVoices = 2; qc.maxEvents = MAX_EVENTS; qc.maxChannels = 16; qc.heap = &hp;
	alCSPNew(&s_csp, &qc);
	run("compact sequence player", &s_csp.node, &s_csp.evtq, AL_SEQP_API_EVT, post_csp);

	alSeqpNew(&s_seqp, &qc);
	run("sequence player", &s_seqp.node, &s_seqp.evtq, AL_SEQP_API_EVT, post_seqp);

	coalesce(&hp);

	if (fails) { fprintf(stderr, "test_evtq: %d check(s) failed\n", fails); return 1; }
	printf("test_evtq: PASS (3 players, 200 rounds each, up to %d posts into a %d-item queue; "
	       "sound player coalescing: %lu coalesced, %lu dropped)\n",
	       3 * MAX_EVENTS, MAX_EVENTS, g_alSndpCoalesced, g_alEvtqDropped);
	return 0;
}
