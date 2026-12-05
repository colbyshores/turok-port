/* n3dlink v1 — UDP telemetry sink for a 3DS port (log text, binary blobs, host->device commands).
 *
 * ★★★ THE CONTRACT FOR THIS FILE LIVES IN THE OBSIDIAN VAULT:
 *     20-runbooks/3ds-network-telemetry-contract-udp-log-blob-command.md
 * It is SHARED with the netload_stub host daemon and with the sibling Turok port. Do NOT change the
 * wire format here without changing it there — a silently-diverged format is the exact failure this
 * contract exists to prevent.
 *
 * WHY THIS EXISTS: on a 3DS the only trace channel is the SD card, and four separate times in this
 * project the INSTRUMENT became the measurement (per-line boot.log at ~1-4ms/line read as a renderer
 * regression; a 288 KB screenshot write between capture arms MOVED THE CAMERA and invalidated two
 * published A/B comparisons). A UDP sink takes the SD off the hot path so a capture stops perturbing
 * the frame it describes.
 *
 * WHY UDP AND NOT `3dslink -s` + link3dsConnectToHost: that socket only exists when the app was
 * launched by 3dslink, so it dies at the hb:ldr chain-load that ENDS every autonomous loop — and it
 * is a blocking TCP write on the calling thread, i.e. an SD stall at a new address. UDP sendto on a
 * non-blocking socket cannot stall on a slow reader; worst case it drops, and drops are COUNTED.
 *
 * HARD RULES (each is a failure this project already paid for — see the runbook):
 *   - text/blob sends happen ONLY on the low-priority log drain thread, never the render thread;
 *   - non-blocking socket, counted drops, no retries, no blocking enqueue;
 *   - ABSENCE MUST NOT READ AS ZERO: every packet carries a per-stream seq, and STAT is re-sent
 *     periodically, so "silent instrument" is distinguishable from "measured nothing";
 *   - the daemon is NEVER required — if nothing listens, the SD path still works;
 *   - NOT usable before main(): socInit needs the heap and the soc:U service.
 */
#ifndef NET3DS_LOG_H
#define NET3DS_LOG_H

#ifdef __cplusplus
extern "C" {
#endif

/* Bring the sink up. Safe to call more than once (later calls are no-ops).
 *   projectId — "perfectdark" / "turok"; the daemon files runs per project.
 *   cfgPath   — sdmc path holding "<ip>" or "<ip>:<port>"; NULL/absent => broadcast.
 *   label     — free-form arm identity (build flags, pin) echoed in HELLO. May be NULL.
 * MUST be called after libctru init and after the C runtime is up. Returns 1 if the socket armed. */
int  net3dsNetInit(const char *projectId, const char *cfgPath, const char *label);

/* 1 once armed. Callers should keep their SD path as the fallback when this is 0. */
int  net3dsNetActive(void);

/* Send a chunk of log text. Splits into MTU-sized datagrams itself. DRAIN THREAD ONLY. */
void net3dsNetText(const char *buf, int len);

/* Send a named binary payload (framebuffer, state dump). DRAIN THREAD ONLY, and expect it to take
 * a few hundred ms for a 288 KB frame — which is still far better than the SD write it replaces. */
void net3dsNetBlob(const char *name, const void *data, int len);

/* Periodic housekeeping: re-send HELLO/STAT and pull any pending host commands into the queue.
 * DRAIN THREAD ONLY. Cheap; call it once per drain tick. */
void net3dsNetTick(void);

/* Pop one pending host command (NUL-terminated) into `out`. Returns 1 if one was dequeued.
 * ★ Call this at a FRAME BOUNDARY from the game thread — a command applied mid-frame produces an
 * A/B arm that straddles the change, which is unattributable. Returns 0 when the queue is empty. */
int  net3dsNetPollCommand(char *out, int outSize);

/* Acknowledge a command with the value ACTUALLY in force, so a run's log self-identifies its arm. */
void net3dsNetAck(const char *text);

/* Final STAT + socExit. Call from the same teardown path that joins the log thread. */
void net3dsNetShutdown(void);

#ifdef __cplusplus
}
#endif
#endif /* NET3DS_LOG_H */
