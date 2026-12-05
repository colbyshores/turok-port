/* n3dlink v1 device sink — see net3ds_log.h for the rationale and the hard rules, and
 * vault 20-runbooks/3ds-network-telemetry-contract-udp-log-blob-command.md for the WIRE CONTRACT
 * shared with the netload_stub host daemon and the Turok port.
 *
 * This file is intentionally IDENTICAL (bar the default project id) in both ports. If you fix a bug
 * here, port it — two divergent copies of a wire implementation is the same drift the contract
 * exists to prevent. */

#include "net3ds_log.h"

/* Compiled out entirely unless PD_NETLOG=1 (or TUROK_NETLOG=1 in the sibling port). The stubs below
 * keep every call site gate-free, which is deliberate: a definition and its call sites drifting apart
 * behind different #ifs is the single most repeated build break on these ports (12 instances logged),
 * and it always shows up in the ONE configuration nobody builds. */
#if (defined(PD_NETLOG) && PD_NETLOG) || (defined(TUROK_NETLOG) && TUROK_NETLOG)

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <3ds.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>

#define N3DL_MAGIC    0x4C44334EU  /* 'N','3','D','L' LE */
#define N3DL_VERSION  1
#define N3DL_MTU      1400         /* keep every datagram inside a standard MTU: no IP fragmentation,
                                    * because a fragment loss would drop the WHOLE datagram and make
                                    * blob loss look like corruption rather than loss. */
#define N3DL_HDR      24
#define N3DL_PAYLOAD  (N3DL_MTU - N3DL_HDR)

#define N3DL_T_TEXT       1
#define N3DL_T_BLOB_BEGIN 2
#define N3DL_T_BLOB_CHUNK 3
#define N3DL_T_BLOB_END   4
#define N3DL_T_HELLO      5
#define N3DL_T_STAT       6
#define N3DL_T_CMD        0x8001   /* host -> device */
#define N3DL_T_CMDACK     0x8002

#define N3DL_PORT_TX  8081         /* daemon listens here (8080 stays the netload_stub HTTP pull) */
#define N3DL_PORT_RX  8082         /* we listen here for commands */

/* socInit's buffer must be 0x1000-aligned; 128 KB is ample for a handful of UDP sockets. */
#define N3DL_SOC_ALIGN 0x1000
#define N3DL_SOC_SIZE  (128 * 1024)

static u32 *sSocBuf   = NULL;
static int  sTxSock   = -1;
static int  sRxSock   = -1;
static int  sActive   = 0;
static struct sockaddr_in sDst;

static u32  sSession  = 0;
static u32  sSeqText  = 0;
static u32  sSeqCtl   = 0;         /* HELLO/STAT/CMDACK share a control stream so their seq is sane */
static u32  sNextBlob = 1;

static u32  sDropPkt  = 0;         /* sendto failures — NEVER retried, always counted */
static u32  sBytesTx  = 0;
static u64  sLastHello = 0;

static char sProject[32] = "unknown";
static char sLabel[96]   = "";

/* Command queue. Small and lossy on purpose: a flood of commands is operator error, and dropping
 * the excess is preferable to blocking the drain thread. */
#define N3DL_CMD_MAX  8
#define N3DL_CMD_LEN  128
static char sCmdQ[N3DL_CMD_MAX][N3DL_CMD_LEN];
static volatile int sCmdHead = 0, sCmdTail = 0;
static LightLock sCmdLock;
static int sCmdLockReady = 0;

/* ---------------------------------------------------------------------------------------------- */

static void n3dlPut32(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }
static void n3dlPut16(u8 *p, u16 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }

/* Build a header + send one datagram. Returns 1 on success. Never blocks, never retries. */
static int n3dlSend(u16 type, u32 stream, u32 seq, const void *payload, int len)
{
    static u8 pkt[N3DL_MTU];
    if (!sActive || len < 0 || len > N3DL_PAYLOAD) return 0;

    n3dlPut32(pkt +  0, N3DL_MAGIC);
    n3dlPut16(pkt +  4, N3DL_VERSION);
    n3dlPut16(pkt +  6, type);
    n3dlPut32(pkt +  8, sSession);
    n3dlPut32(pkt + 12, stream);
    n3dlPut32(pkt + 16, seq);
    n3dlPut32(pkt + 20, (u32)len);
    if (len > 0 && payload) memcpy(pkt + N3DL_HDR, payload, (size_t)len);

    int n = sendto(sTxSock, pkt, N3DL_HDR + len, 0, (struct sockaddr *)&sDst, sizeof(sDst));
    if (n < 0) { sDropPkt++; return 0; }
    sBytesTx += (u32)n;
    return 1;
}

static void n3dlSendHello(void)
{
    char p[160];
    int  n = 0, a = (int)strlen(sProject), b = (int)strlen(sLabel);
    if (a > 30) a = 30;
    if (b > 90) b = 90;
    memcpy(p + n, sProject, (size_t)a); n += a; p[n++] = 0;
    memcpy(p + n, sLabel,   (size_t)b); n += b; p[n++] = 0;
    n3dlSend(N3DL_T_HELLO, 0, sSeqCtl++, p, n);
}

/* ★ STAT is what makes ABSENCE distinguishable from ZERO. A daemon that sees no STAT knows the
 * instrument is silent; one that sees STAT with dropped=0 knows it measured nothing. Those are
 * different facts and this project has repeatedly confused them. */
static void n3dlSendStat(u32 droppedLines)
{
    u8 p[12];
    n3dlPut32(p + 0, droppedLines);
    n3dlPut32(p + 4, sDropPkt);
    n3dlPut32(p + 8, sBytesTx);
    n3dlSend(N3DL_T_STAT, 0, sSeqCtl++, p, sizeof(p));
}

/* Read "a.b.c.d" or "a.b.c.d:port" from an sdmc file. Returns 1 if a host was resolved. */
static int n3dlReadHostFile(const char *path, struct sockaddr_in *out)
{
    char buf[64] = {0}, *colon;
    FILE *f;
    if (!path) return 0;
    f = fopen(path, "r");
    if (!f) return 0;
    if (!fgets(buf, sizeof(buf), f)) { fclose(f); return 0; }
    fclose(f);
    /* strip trailing whitespace/newline */
    for (int i = (int)strlen(buf) - 1; i >= 0 && (unsigned char)buf[i] <= ' '; i--) buf[i] = 0;
    if (!buf[0]) return 0;

    out->sin_port = htons(N3DL_PORT_TX);
    colon = strchr(buf, ':');
    if (colon) { *colon = 0; int p = atoi(colon + 1); if (p > 0 && p < 65536) out->sin_port = htons((u16)p); }
    out->sin_addr.s_addr = inet_addr(buf);
    return out->sin_addr.s_addr != INADDR_NONE ? 1 : 0;
}

int net3dsNetInit(const char *projectId, const char *cfgPath, const char *label)
{
    if (sActive) return 1;

    if (projectId) { strncpy(sProject, projectId, sizeof(sProject) - 1); sProject[sizeof(sProject) - 1] = 0; }
    if (label)     { strncpy(sLabel,   label,     sizeof(sLabel)   - 1); sLabel[sizeof(sLabel)   - 1] = 0; }

    /* ★ Nothing here may run before main(): socInit needs the heap AND the soc:U service. Creating
     * anything (a thread, a socket) before __system_allocateHeaps has finished is a documented crash
     * class on this platform — a Thread struct carved out of not-yet-a-heap held the loader's path
     * string and was called as a function pointer. */
    sSocBuf = (u32 *)memalign(N3DL_SOC_ALIGN, N3DL_SOC_SIZE);
    if (!sSocBuf) return 0;
    if (R_FAILED(socInit(sSocBuf, N3DL_SOC_SIZE))) { free(sSocBuf); sSocBuf = NULL; return 0; }

    sTxSock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sTxSock < 0) { socExit(); free(sSocBuf); sSocBuf = NULL; return 0; }

    memset(&sDst, 0, sizeof(sDst));
    sDst.sin_family = AF_INET;
    if (!n3dlReadHostFile(cfgPath, &sDst)) {
        /* No host file -> broadcast, so the zero-config case works. Some APs filter broadcast, which
         * is exactly why the file override is tried FIRST rather than as a fallback. */
        int on = 1;
        setsockopt(sTxSock, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on));
        sDst.sin_addr.s_addr = INADDR_BROADCAST;
        sDst.sin_port = htons(N3DL_PORT_TX);
    }

    /* NON-BLOCKING is the whole point: a stalled or absent reader must cost us a dropped packet,
     * never a blocked drain thread. */
    fcntl(sTxSock, F_SETFL, fcntl(sTxSock, F_GETFL, 0) | O_NONBLOCK);

    /* Command receiver. Best-effort: if it fails we still send, we just cannot be driven. */
    sRxSock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sRxSock >= 0) {
        struct sockaddr_in me;
        memset(&me, 0, sizeof(me));
        me.sin_family      = AF_INET;
        me.sin_addr.s_addr = INADDR_ANY;
        me.sin_port        = htons(N3DL_PORT_RX);
        if (bind(sRxSock, (struct sockaddr *)&me, sizeof(me)) < 0) { closesocket(sRxSock); sRxSock = -1; }
        else fcntl(sRxSock, F_SETFL, fcntl(sRxSock, F_GETFL, 0) | O_NONBLOCK);
    }

    if (!sCmdLockReady) { LightLock_Init(&sCmdLock); sCmdLockReady = 1; }

    /* Session id: distinguishes one RUN of one project, so the daemon never merges two runs into one
     * file. osGetTime is plenty of entropy for that (we are not defending against anything). */
    sSession = (u32)(osGetTime() & 0xffffffffu) ^ (u32)(svcGetSystemTick() & 0xffffffffu);
    if (!sSession) sSession = 1;

    sActive = 1;
    n3dlSendHello();
    sLastHello = osGetTime();
    return 1;
}

int net3dsNetActive(void) { return sActive; }

void net3dsNetText(const char *buf, int len)
{
    if (!sActive || !buf || len <= 0) return;
    /* One MTU-sized datagram per pass, not one per line — a per-line send is the SD-per-line mistake
     * with a different bottleneck. A line may split across datagrams; the daemon reassembles by
     * concatenating the stream in seq order, so it must NOT assume a datagram is a whole line. */
    while (len > 0) {
        int chunk = len > N3DL_PAYLOAD ? N3DL_PAYLOAD : len;
        n3dlSend(N3DL_T_TEXT, 0, sSeqText++, buf, chunk);
        buf += chunk;
        len -= chunk;
    }
}

void net3dsNetBlob(const char *name, const void *data, int len)
{
    u8  hdr[128];
    u32 stream, seq = 0, hash = 2166136261u;
    int n = 0, nameLen, chunks;
    const u8 *p = (const u8 *)data;

    if (!sActive || !data || len <= 0) return;

    stream  = sNextBlob++;
    chunks  = (len + (N3DL_PAYLOAD - 8) - 1) / (N3DL_PAYLOAD - 8);
    nameLen = name ? (int)strlen(name) : 0;
    if (nameLen > 90) nameLen = 90;

    n3dlPut32(hdr + n, (u32)len);    n += 4;
    n3dlPut32(hdr + n, (u32)chunks); n += 4;
    if (nameLen) { memcpy(hdr + n, name, (size_t)nameLen); n += nameLen; }
    hdr[n++] = 0;
    n3dlSend(N3DL_T_BLOB_BEGIN, stream, seq++, hdr, n);

    for (int i = 0, off = 0; i < chunks; i++) {
        static u8 cbuf[N3DL_PAYLOAD];
        int c = len - off;
        if (c > N3DL_PAYLOAD - 8) c = N3DL_PAYLOAD - 8;
        n3dlPut32(cbuf, (u32)i);
        memcpy(cbuf + 4, p + off, (size_t)c);
        n3dlSend(N3DL_T_BLOB_CHUNK, stream, seq++, cbuf, c + 4);
        off += c;
    }

    /* FNV-1a over the whole blob so the daemon can tell a LOST chunk from a CORRUPT one. Without it,
     * a short reassembly is indistinguishable from a truncated source — and this project has twice
     * mistaken a truncated instrument for a real measurement. */
    for (int i = 0; i < len; i++) { hash ^= p[i]; hash *= 16777619u; }
    { u8 e[4]; n3dlPut32(e, hash); n3dlSend(N3DL_T_BLOB_END, stream, seq++, e, 4); }
}

/* Drain any queued host commands off the socket. Non-blocking; returns immediately when empty. */
static void n3dlPumpRx(void)
{
    u8 pkt[N3DL_MTU];
    if (sRxSock < 0) return;
    for (;;) {
        int n = recv(sRxSock, pkt, sizeof(pkt), 0);
        if (n < N3DL_HDR) return;                                   /* EWOULDBLOCK or a runt */
        if (pkt[0] != (u8)N3DL_MAGIC || pkt[1] != (u8)(N3DL_MAGIC >> 8) ||
            pkt[2] != (u8)(N3DL_MAGIC >> 16) || pkt[3] != (u8)(N3DL_MAGIC >> 24))
            continue;                                               /* not ours: drop SILENTLY */
        if (!(pkt[6] == (u8)N3DL_T_CMD && pkt[7] == (u8)(N3DL_T_CMD >> 8))) continue;

        int len = n - N3DL_HDR;
        if (len <= 0) continue;
        if (len > N3DL_CMD_LEN - 1) len = N3DL_CMD_LEN - 1;

        LightLock_Lock(&sCmdLock);
        int nextHead = (sCmdHead + 1) % N3DL_CMD_MAX;
        if (nextHead != sCmdTail) {                                 /* full -> DROP, never block */
            memcpy(sCmdQ[sCmdHead], pkt + N3DL_HDR, (size_t)len);
            sCmdQ[sCmdHead][len] = 0;
            sCmdHead = nextHead;
        }
        LightLock_Unlock(&sCmdLock);
    }
}

void net3dsNetTick(void)
{
    if (!sActive) return;
    n3dlPumpRx();
    /* Re-send HELLO periodically so a daemon started AFTER the console can still identify the run,
     * and a STAT alongside it so silence is always distinguishable from zero. */
    u64 now = osGetTime();
    if (now - sLastHello >= 2000) {
        sLastHello = now;
        n3dlSendHello();
        n3dlSendStat(0);
    }
}

int net3dsNetPollCommand(char *out, int outSize)
{
    int got = 0;
    if (!sActive || !out || outSize <= 0 || !sCmdLockReady) return 0;
    LightLock_Lock(&sCmdLock);
    if (sCmdTail != sCmdHead) {
        strncpy(out, sCmdQ[sCmdTail], (size_t)outSize - 1);
        out[outSize - 1] = 0;
        sCmdTail = (sCmdTail + 1) % N3DL_CMD_MAX;
        got = 1;
    }
    LightLock_Unlock(&sCmdLock);
    return got;
}

void net3dsNetAck(const char *text)
{
    if (!sActive || !text) return;
    int len = (int)strlen(text);
    if (len > N3DL_PAYLOAD - 1) len = N3DL_PAYLOAD - 1;
    { static char b[N3DL_PAYLOAD]; memcpy(b, text, (size_t)len); b[len] = 0;
      n3dlSend(N3DL_T_CMDACK, 0, sSeqCtl++, b, len + 1); }
}

void net3dsNetShutdown(void)
{
    if (!sActive) return;
    n3dlSendStat(0);
    sActive = 0;
    if (sRxSock >= 0) { closesocket(sRxSock); sRxSock = -1; }
    if (sTxSock >= 0) { closesocket(sTxSock); sTxSock = -1; }
    socExit();
    if (sSocBuf) { free(sSocBuf); sSocBuf = NULL; }
}

#else /* net sink compiled out — stubs so no call site needs a gate */

int  net3dsNetInit(const char *p, const char *c, const char *l) { (void)p; (void)c; (void)l; return 0; }
int  net3dsNetActive(void) { return 0; }
void net3dsNetText(const char *b, int n) { (void)b; (void)n; }
void net3dsNetBlob(const char *n, const void *d, int l) { (void)n; (void)d; (void)l; }
void net3dsNetTick(void) { }
int  net3dsNetPollCommand(char *o, int n) { (void)o; (void)n; return 0; }
void net3dsNetAck(const char *t) { (void)t; }
void net3dsNetShutdown(void) { }

#endif
