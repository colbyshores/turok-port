# Code conventions

The standard for code, comments, configuration and proof in this tree. It is the one used by the
sibling ports (forsaken, mdk-sdl, t2k). Existing code that does not meet it is debt; the census
(`tools/pristine_census.sh`) counts that debt and its budget only goes down. New and edited code meets
the standard from the first commit.

## 1. Source layout

- A large backend is **one translation unit assembled from `NN_concern.inc` slices**. Slices have no
  include guards and no includes of their own; the include order is load-bearing. The Makefiles compile
  `*.c` and `*.cpp` only, so slice files must keep the `.inc` extension and live in a subdirectory
  (`port/src/c3d/`, `gl/`, `common/`, `present/`), which the `$(wildcard port/src/*.c)` rule does not see.
- The host file of such a unit is short (target 130 lines or fewer): a design header, the system
  includes, then one `#include "dir/NN_name.inc"` line per slice with a one-line description.
- Every slice opens with the same header:
  ```c
  /* === NN_name.inc -- part of tgfx_c3d.c (SINGLE TRANSLATION UNIT). ===
   * One paragraph: what this slice owns.
   * Not a header; the include order in the host file is load-bearing. */
  ```
- Slice size target 800 lines or fewer; 1,000 is the point at which a reviewer asks for a split. This is a
  guide, not a gate.
- Basenames are unique across directories that are compiled together. A slice and a source file never
  share a basename.
- The tree stays `src/PR/tengine/` (original engine, edits behind `PLATFORM_PORT` / `PLATFORM_3DS`) plus
  `port/`. It is not re-rooted.

## 2. Comments

A comment says what the code does and why, in the present tense. The full standard for what stays and
what goes is section 5; the rules in short:

- No iteration numbers, phase or brief tags, stars, dates (outside a structured pin), "was", "used to",
  "fixed", "the old code".
- Dates only inside structured pins:
  `/* @vfp-exempt R<id> -- <reason>. measured <cost>. Verified YYYY-MM-DD. */` or a single line
  `MEASURED 2026-12-08, Old 3DS: <number>`.
- Name the symbol or the constant. Never `file.c:1234`, never a value the code already states.
- Never cite a deleted file (`gfx_pc`, `gfx_cc.cpp`) or a sibling project.
- History lives in the vault. If a reader needs it, end the comment with
  `(vault: turok/findings/<note-name>)`.
- Style: `/* */` in C, `//` allowed in `.cpp`. Lines are 110 columns or fewer.
- Pins (`@vfp-exempt`) are never removed or reworded. Harness markers (`HWI_ZONE_BEGIN/END`,
  `HWI_COUNT`, `HWI_MARK`) stand one per line with no other harness code (`tools/check_hwi_sites.sh`).

## 3. Configuration and switches

- `turok.cfg` holds the player's settings and nothing else. Developer and diagnostic keys live in
  `turok.dev.cfg`, which the game reads and never writes.
- `getenv` is PC-only and rare: one table read once at start (`port/src/turok_env.c`). No `getenv` in
  `src/PR/tengine/`, none on 3DS.
- Harness and profiling hooks do not live in the main code path. The `turok_hwinstr.h` markers are the
  one exception: they generate no code outside a harness build, and `TUROK_HW_HARNESS` appears in no
  source file but that header (`tools/check_hwi_sites.sh`). Any other diagnostic is
  compiled out or gated by a developer key and sits in a `*_diag.inc` or `90_selftest.inc` slice.
- A build flag that can change codegen for verification only (`VERIFY_CFLAGS`) is refused by every
  release path, like `TUROK_HW_HARNESS`.

## 4. Gates and proof

- "No behaviour change" means **object-identical**, not "looks the same":
  `tools/verify_identical.sh [BASE_REF]` builds the base and the working tree (3DS and host `GFX=egl`
  release) with `__LINE__`, `__FILE__` and `__DATE__` pinned, then compares each object's instructions,
  relocations and non-debug data and the linked binaries. Comment-only, rename-free and split commits must
  report `IDENTICAL`.
- `tools/pristine_census.sh` counts comment debt (history markers, `getenv` sites, saved cfg keys, deleted
  file references, `file.c:NNN` references) per file and fails when any number exceeds
  `tools/pristine_budget.txt`. `--update` lowers the budget and never raises it.
- Every gate has a control that proves it can fail. State the control in the commit that adds the gate.
- One change per commit; the proof (gate output) goes in the commit message.

## 5. The comment standard

1. Present tense. What the code does and why it must be this way.
2. One fact per comment; the comment sits on the line or block it explains.
3. No history: no iteration numbers, phase tags, stars, dates, "was", "used to", "fixed", "the old
   code", measurement narratives, or names of people or sibling projects.
4. No `file:line`. Name the function or constant.
5. Units and conventions stay (matrix order, clip-space range, register bank ownership, thread
   ownership). Those are the comments a reader cannot reconstruct.
6. Hardware facts stay, stated as facts, with one structured evidence line when a number is involved:
   `MEASURED 2026-12-08, Old 3DS: 32 native draws send 520 bytes lazy vs 16,640 eager.`
7. If the history is what stops someone from repeating a mistake, end with
   `(vault: turok/findings/<note>)`.
8. `@vfp-exempt` pins are never removed or reworded.
9. A function-header comment is 12 lines or fewer. Longer explanations belong in the vault note it
   links.

The marker regex the census uses is `iter [0-9]+|3DS-[0-9]|★|PD failure|GBI-free`.

### 5.1 Comment-pass procedure (keeps unique knowledge)

For each file or slice, in one commit:

1. List the journal blocks: `grep -nE 'iter [0-9]+|3DS-[0-9]|★|PD failure|GBI-free|PD-revision|§[0-9]' <file>`,
   plus `file.c:NNN` references and names of deleted files.
2. Write down the claims each block makes, one line each.
3. Search the vault for each claim (`10-projects/turok/`, `30-architecture/patterns/`, and the tracked
   copies in `docs/gbi-free/findings/`), by the block's tag or its key noun.
4. Then, per claim:
   - **In the vault**: rewrite the comment to the standard and link the note.
   - **Not in the vault, durable** (a hardware behaviour, a measured number, a rule that prevents a
     regression): append it to `docs/PRISTINE_VAULT_QUEUE.md` as
     `file / symbol / the claim, verbatim / suggested note name`. The comment keeps the fact, in the
     standard's form, until the coordinator banks the entry.
   - **Not in the vault, narrative** (what was tried, in which order): delete it.
5. `tools/verify_identical.sh <base>` must report IDENTICAL for host and 3DS. A comment commit that changes
   an object is rejected.
6. `tools/pristine_census.sh --update`: the file's numbers fall and the budget is lowered.

Never write ROM bytes, asset data or secrets to the vault or to the queue.

## 6. Docs and repo

- The repo root holds `README.md`, `AGENTS.md` (pointing at `CLAUDE.md`), `LICENSE` and the Makefiles.
  Everything else lives under `docs/`, with UPPER_SNAKE file names.
- `.gitignore` covers every out-of-tree build directory (`/build*/`, anchored so
  `turoksnd/abi/buildss/` stays tracked).
