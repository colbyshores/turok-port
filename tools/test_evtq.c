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
	for (l = head->next; l && n <= 4 * MAX_EVENTS; l = l->next)
		if (type < 0 || ((ALEventListItem *)l)->evt.type == type) n++;
	return n;
}

/* One handler call; the queue is whole and holds the API event once. */
static ALMicroTime call(ALPlayer *node, ALEventQueue *q, int apiType, const char *when)
{
	ALMicroTime d;
	alarm(5);
	d = (*node->handler)(node->clientData);
	alarm(0);
	CHECK(count(&q->allocList, -1) + count(&q->freeList, -1) == MAX_EVENTS,
	      "%s: %d allocated + %d free items, want %d",
	      when, count(&q->allocList, -1), count(&q->freeList, -1), MAX_EVENTS);
	CHECK(count(&q->allocList, apiType) == 1, "%s: %d API events on the queue, want 1",
	      when, count(&q->allocList, apiType));
	return d;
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
static void post_sndp(void) { alSndpSetVol(&s_sndp, 1000); }
static void post_csp(void)  { alCSPSetVol(&s_csp, 1000); }
static void post_seqp(void) { alSeqpSetVol(&s_seqp, 1000); }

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
	alSndpSetSound(&s_sndp, alSndpAllocate(&s_sndp, &sound));
	run("sound player", &s_sndp.node, &s_sndp.evtq, AL_SNDP_API_EVT, post_sndp);

	memset(&qc, 0, sizeof qc);
	qc.maxVoices = 2; qc.maxEvents = MAX_EVENTS; qc.maxChannels = 16; qc.heap = &hp;
	alCSPNew(&s_csp, &qc);
	run("compact sequence player", &s_csp.node, &s_csp.evtq, AL_SEQP_API_EVT, post_csp);

	alSeqpNew(&s_seqp, &qc);
	run("sequence player", &s_seqp.node, &s_seqp.evtq, AL_SEQP_API_EVT, post_seqp);

	if (fails) { fprintf(stderr, "test_evtq: %d check(s) failed\n", fails); return 1; }
	printf("test_evtq: PASS (3 players, 200 rounds each, up to %d posts into a %d-item queue)\n",
	       3 * MAX_EVENTS, MAX_EVENTS);
	return 0;
}
