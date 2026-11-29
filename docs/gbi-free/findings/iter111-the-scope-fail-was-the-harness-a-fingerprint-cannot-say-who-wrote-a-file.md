# The scope FAIL was the harness: a fingerprint cannot say *who* wrote a file

**Iteration 111. Symptom: `tools/ralph_review.sh` FAILed the previous iteration's commit for six
files outside the project scope. Root cause: not the agent writing them — the loop's checkpoint
commits every path whose *content fingerprint* moved during the turn, and this working tree is
shared by the human and the loop.**

## What the gate actually said, and what was true

`tools/ralph_review.sh:243` audits the newest `ralph(gbi-free): iter N` commit and FAILs any path
outside `ALLOW_RE`. On `d1cec70` (iter 110) it named six:

| path | what it is |
|---|---|
| `congratulations.txt` | Turok's ending/celebration game text |
| `docs/PUSH_TO_PRODUCTION_SPEC.md` | the archive.org release-pipeline spec |
| `docs/double_to_float_spec.md` | the `double`→`float` guardrail spec |
| `docs/reddit_r3dsqrcodes_post.md`, `docs/reddit_update_7-8.md`, `docs/reddit_update_7-9.md` | release posts |

None of them is ralph work, and none is *wrong* — they are the human's own notes written in the
same tree while a ~20-minute turn was in flight. The commit is the defect, not the files.

**Why the loop could not tell.** `tools/ralph_gbi_free.sh:209` takes a `git status --porcelain
-uall` snapshot and fingerprints each file's content; the delta between the before/after snapshots
is what gets staged and committed (`tools/ralph_gbi_free.sh:674`). That design is deliberate and
correct for its original bug — a porcelain *line* does not change when an already-dirty file is
edited again, so a line-diff silently dropped real agent work (proved by the `delta_selftest`).
But authorship is not in the fingerprint: a file the human creates at 09:14 mid-turn is
indistinguishable from a file the agent creates at 09:14 mid-turn. The loop therefore committed
the human's WIP and made the ralph's commit log a lie about what the ralph did.

**The second, quieter half of the defect was the reviewer's.** `ALLOW_RE` excluded
`Makefile.3ds`/`Makefile.port` — yet iter 110's *legitimate* work (the native PICA vertex shader)
cannot land without a `Makefile.3ds` rule, and this loop's own gates already treat the makefiles as
project files (`touches_build` matches `Makefile`, `touches_3ds` matches `Makefile\.3ds`). So the
gate would have failed even a perfectly scoped turn that needed to build a shader. A gate whose
allow-list contradicts the pipeline it guards fails the work it is meant to protect.

## The fix (both ends, one place each)

1. **Prevent — filter at commit time, not just at review time.** `tools/ralph_gbi_free.sh:264`
   defines `SCOPE_RE` (the single source of truth: `docs/gbi-free/`, `tools/`, `port/`,
   `src/PR/tengine/`, `GBI_FREE_SPEC.md`, `Makefile.3ds`, `Makefile.port`) and the checkpoint at
   `tools/ralph_gbi_free.sh:675` splits the delta with `in_scope_paths`/`out_scope_paths` **before**
   staging. An out-of-scope path is left exactly as it is on disk (the human's work keeps working,
   uncommitted), listed loudly on stderr, and counted in the ledger row as
   `[uncommitted-out-of-scope:N]` (`tools/ralph_gbi_free.sh:518`) so the audit trail shows that the
   filter *fired* — otherwise a reader cannot distinguish "the agent wrote nothing else" from "the
   agent's non-project write was thrown away". Filtering before the gates also stops a human
   `Makefile.3ds` edit from triggering a pointless 3DS emulator boot.
   Staging was extracted into `stage_paths` (`tools/ralph_gbi_free.sh:271`) so the self-test drives
   the *real* staging code rather than a copy of it.
2. **Audit — align the allow-list.** `tools/ralph_review.sh:38` now includes the two makefiles, with
   the parity requirement between `SCOPE_RE` and `ALLOW_RE` written down in both files.

## Verification

`tools/ralph_gbi_free.sh --selftest` now runs three independent tests, all green:
`delta_selftest` (unchanged), `scope_selftest` (`tools/ralph_gbi_free.sh:285`) which replays the six
iter-110 offenders and asserts 3/10 survivors (`Makefile.3ds`, `PROGRESS.md`, `tgfx_c3d.c`), and
`scope_commit_selftest` (`tools/ralph_gbi_free.sh:313`) which builds a throwaway repo, stages a
real in-scope/out-of-scope mix through the real `stage_paths`, and asserts the human's file is
absent from `git diff --cached` **and still present on disk**.

Also recorded in `port/fast3d/shaders/tgfx_native_shbin.h`'s build wiring: `Makefile.3ds:178`
(picasso → `bin2s` → header) and `Makefile.3ds:169` (the ordering dependency that stops a parallel
cold build from compiling `tgfx_c3d.c` before the generated header exists) — both now inside the
ralph's scope, which is the point.

## Not done, deliberately

The historical commit is **not** rewritten: the loop owns git, and rewriting published history to
turn a red gate green destroys the evidence. The reviewer audits the newest iteration commit, so
once this turn's commit lands the check re-audits a clean commit — and `d1cec70`'s six files remain
in history, correctly attributed here to the human rather than to the ralph.

## The reusable rule

> **A checkpoint that commits "everything that changed while the agent ran" is committing the
> human too.** When an autonomous loop shares a working tree with a person, the delta must be
> filtered by *scope* at commit time, not merely audited afterwards, and the filter must be loud:
> a silently dropped file is indistinguishable from a file the agent never wrote. Corollary: an
> allow-list that excludes the build files the loop's own gates treat as project files will fail
> correct work — derive the scope from the pipeline (`touches_build`/`touches_3ds`), not from the
> directories that happen to hold `.c` files.
