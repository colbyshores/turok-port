# GBI-Free Ralph Loop — run guide

`tools/ralph_gbi_free.sh` is a self-healing, autonomous loop that implements
`GBI_FREE_SPEC.md` on the `experimental/gbi-free` branch. It runs the `pi` coding agent
once per iteration with a fresh context, lets it do **one** verifiable slice of the spec,
then re-verifies, checkpoints, and repeats until the spec is done or it gets stuck.

## Quick start
```bash
git checkout experimental/gbi-free
tools/ralph_gbi_free.sh --dry-run     # preview the first prompt, change nothing
tools/ralph_gbi_free.sh --once        # one real iteration, then stop
tools/ralph_gbi_free.sh               # run to completion (or --max N)
tools/ralph_gbi_free.sh --status      # where is it?
tools/ralph_gbi_free.sh --reset       # clear runtime state (keeps PROGRESS + findings)
```
Run it from a shell that can reach the LiteLLM proxy (`192.168.4.238:4000`) and
`obsidian.lab.home`. It refuses to run twice at once (lock file).

## What one iteration does
1. Builds a prompt = `tools/ralph/PROMPT.md` (the standing "brain") + injected runtime
   state (branch, model, obsidian availability, last build status, stall/fix directives) +
   the current `docs/gbi-free/PROGRESS.md`.
2. Runs `pi-host --model <model> --approve --thinking high --no-session -p "<prompt>"`
   (fresh session each turn — state lives in files, not context).
3. If the agent touched build-affecting files, runs the PC build gate
   (`tools/build_port.sh`). A broken build forces the next turn into fix-first mode.
4. If the delta touches the 3DS target (`port/`, `src/PR/tengine/`, `Makefile.3ds`) and the PC
   build is green, runs the **3DS emulation gate** (`tools/ralph_emu_check.sh`): builds the 3DS
   target and boots it in Mandarine on an isolated offscreen Xvfb display (audio muted, software
   GL, private config so co-tenants are untouched), printing a verdict `BOOT_OK`/`CRASH`/`HANG`/
   `NO_LOG`. Best-effort and cooldown-limited (`RALPH_EMU_COOLDOWN`) because Mandarine is a shared,
   wedge-prone install — a wedged emulator never stops the loop. Set `RALPH_EMU=0` to disable.
5. Commits **only** the files the agent changed (never `git add -A`), so unrelated working-tree
   WIP and the large untracked asset dirs are never swept in.
6. Appends one row to `docs/gbi-free/LEDGER.md` — the durable audit trail (time, iter, model,
   outcome, build status, commit, files, step, emu verdict).
7. Mirrors `docs/gbi-free/findings/*.md` into the vault (no-clobber) as the fallback copy.
8. Updates stall accounting; pushes to `origin/experimental/gbi-free` every `PUSH_EVERY` iters.

## Self-healing
- **Build gate + fix-first:** broken build ⇒ next turn may only fix the build.
- **Retries + model fallback:** transient agent/API failures retry with backoff; if the
  primary model endpoint is unreachable at startup it falls back to the secondary model.
- **Stall detection:** `STALL_LIMIT` iterations with no measurable progress escalates the
  prompt (change seam / shrink the step / write a precise BLOCKED note); `2×` stops with a
  `loop/BLOCKED.txt` note instead of thrashing.
- **Resumable:** every green step is committed; ctrl-C or a crash loses at most the current
  turn. Re-run to continue.

## Knowledge base (documentation duty)
Each turn the agent writes durable findings to `docs/gbi-free/findings/` and publishes them
to Obsidian via the **obsidian MCP** `write_note` tool (path `10-projects/turok/findings/`).
If the MCP is unreachable it writes the same note directly to the vault on disk
(`/mnt/nas/Vaults/port-docs/10-projects/turok/findings/`). The loop also safety-mirrors the
repo findings into the vault. The running narrative lives in
`docs/gbi-free/GBI_REMOVAL_PLAYBOOK.md`.

## Why `pi-host` and not `pi`
`pi` is a wrapper that runs the agent as the sandboxed `piagent` user with **no egress except
the LiteLLM proxy** — it cannot reach `obsidian.lab.home` (ECONNREFUSED) or write the vault.
`pi-host` runs the agent as you, with full egress and file access, which the autonomous loop
needs (obsidian MCP, vault writes, git, builds). Override with `RALPH_LAUNCHER=pi` only if you
have a sandbox that allows the needed egress.

## obsidian MCP wiring
At startup the loop reads the obsidian URL + Basic token from `~/.config/kilo/kilo.jsonc`
(never printed) and registers the server in the launcher's **global** MCP config
(`pi-host mcp add obsidian ...`), because project-local `.pi/mcp.json` requires interactive
project trust that a headless loop can't grant. It then checks `pi-host mcp list` for
`obsidian: connected`; if that fails it flips to the on-disk vault fallback automatically.

## Configuration (env overrides)
| var | default | meaning |
|---|---|---|
| `RALPH_MODEL` | `litellm/deepseek-v4.1-flash-th` | primary model |
| `RALPH_MODEL_FALLBACK` | `litellm/deepseek-v4.1-flash` | used if primary unreachable |
| `RALPH_LAUNCHER` | `pi-host` | agent launcher |
| `RALPH_THINKING` | `high` | `--thinking` level |
| `RALPH_MAX_ITERS` | `300` | iteration cap per run |
| `RALPH_ITER_TIMEOUT` | `1200` | seconds per agent turn |
| `RALPH_COOLDOWN` | `5` | seconds between iterations |
| `RALPH_STALL_LIMIT` | `4` | no-progress iters before escalate |
| `RALPH_RETRIES` | `2` | agent-turn retries on transient failure |
| `RALPH_PUSH_EVERY` | `5` | push cadence (iterations) |
| `RALPH_BUILD` | `1` | run PC build gate each code-changing iter |
| `RALPH_AUTOREVERT` | `0` | `1` = revert checkpoint if build breaks |
| `RALPH_BUILD_DIR` | `/tmp/turok_ralph` | local (non-NFS) build dir |
| `RALPH_EMU` | `1` | run 3DS Mandarine boot gate on 3DS-touching iters (`0` = off) |
| `RALPH_EMU_SECS` | `40` | seconds to let Mandarine boot before the verdict |
| `RALPH_EMU_COOLDOWN` | `90` | min seconds between Mandarine launches (shared emulator) |
| `RALPH_VAULT` | `/mnt/nas/Vaults/port-docs` | vault fallback root |
| `RALPH_KILO_CONFIG` | `~/.config/kilo/kilo.jsonc` | source of obsidian creds |

## Completion
The loop stops when `docs/gbi-free/DONE` exists (the agent creates it when the spec is fully
implemented), when it hits `--max`, or when it stalls. Progress is the checkbox state in
`docs/gbi-free/PROGRESS.md`; per-turn transcripts are in `docs/gbi-free/loop/iter_NNN.log`.
