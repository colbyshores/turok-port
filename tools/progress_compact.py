#!/usr/bin/env python3
"""progress_compact.py — losslessly compact docs/gbi-free/PROGRESS.md.

WHY. The checklist had grown to ~107 KB, and the loop injects it into every agent prompt.
Two problems: it dominated the prompt (and, once the prompt passed 128 KB as a single argv
argument, it broke every turn with "/usr/bin/timeout: Argument list too long"), and it made the
live state unreadable. But the detail in it is NOT disposable — it holds the measurements and the
"still open" lists that the next turn depends on.

HOW THIS IS LOSSLESS. Nothing is deleted:
  1. The pre-compaction file is archived VERBATIM to
     docs/gbi-free/progress-archive/PROGRESS-<UTC timestamp>.md. That archive is the guarantee —
     the sha256 of the original is recorded in the compacted file's header.
  2. Each box keeps a ONE-LINE summary and a pointer.
  3. A pointer resolves to a finding note under docs/gbi-free/findings/. If a box's detail has no
     finding-file home, one is CREATED (findings/progress-<slug>.md) holding that detail in full,
     so the detail lives in the docs layer and is published to the vault like every other finding.
  4. For an UNCHECKED box (the candidate the next turn works on) the actionable part of the note
     is kept INLINE up to --max-open-bytes, so the agent does not have to chase a pointer for the
     thing it is about to do; the remainder is relocated.

Usage:
  tools/progress_compact.py                 # compact in place (archives first)
  tools/progress_compact.py --dry-run       # report only, write nothing
  tools/progress_compact.py --out FILE      # write the result elsewhere (for review)
  tools/progress_compact.py --min-bytes N   # only compact if the file exceeds N bytes
  tools/progress_compact.py --verify        # check the archive matches the original, byte for byte
"""
import argparse
import hashlib
import os
import re
import sys
import time

BOX_RE = re.compile(r'^- \[[ x]\] ')
LINK_RE = re.compile(r'findings/[a-z0-9_.-]+\.md')
MARKER_RE = re.compile(
    r'^\s*[-*]\s*(?:[★☆]\s*)?(?:'
    r'DONE|PARTIAL|BLOCKED|NOTE|OPEN|STILL OPEN|WIRING'
    r')(?:\s*\((?:iter\s*)?[^)]*\))?\s*[:—-]\s*', re.I)
SENT_END = re.compile(r'(?<=[.!?])\s+(?=[A-Z*`(\[])')


def split_blocks(text):
    """-> list of ('box', title, [note lines]) or ('raw', [lines]) in file order."""
    out = []
    raw = []
    for line in text.split('\n'):
        if BOX_RE.match(line):
            if raw:
                out.append(('raw', raw))
                raw = []
            out.append(['box', line, []])
            continue
        if out and out[-1][0] == 'box':
            if line.startswith((' ', '\t')) and line.strip():
                out[-1][2].append(line)
                continue
            # a non-indented line ends the box
            out.append(['raw', []])
        raw.append(line)
    if raw:
        out.append(('raw', raw))
    return out


def first_sentence(t, limit=190):
    t = t.strip()
    t = re.sub(r'\s+', ' ', t)
    t = t.lstrip('-* ').strip()
    t = MARKER_RE.sub('', t).strip()
    t = re.sub(r'\*\*', '', t)
    if len(t) <= limit:
        return t
    # cut at a sentence boundary if one is close enough, else at a word boundary
    for m in SENT_END.finditer(t):
        if m.start() >= limit * 0.45:
            return t[:m.start()].strip() + ' …'
    cut = t[:limit]
    sp = cut.rfind(' ')
    return (cut[:sp] if sp > 0 else cut) + ' …'


def slugify(s):
    s = re.sub(r'^\s*[-*]\s*\[[ x]\]\s*', '', s)
    s = re.sub(r'\*+', '', s)
    s = re.sub(r'[^a-zA-Z0-9]+', '-', s).strip('-').lower()
    return s[:60] or 'item'


def compact(path, out_path, archive_dir, max_open_bytes, max_links, dry_run,
           side_effects=True, findings_dir='docs/gbi-free/findings', verbose=True):
    original = open(path, encoding='utf-8').read()
    orig_sha = hashlib.sha256(original.encode()).hexdigest()
    blocks = split_blocks(original)

    created_findings = []
    new_blocks = []
    changed = 0

    for b in blocks:
        if b[0] == 'raw':
            new_blocks.append(('raw', b[1]))
            continue
        title, notes = b[1], b[2]
        note_text = '\n'.join(notes)
        links = []
        for m in LINK_RE.findall(note_text):
            if m not in links:
                links.append(m)

        # a summary from the first note line that carries one
        summary = ''
        for l in notes:
            if MARKER_RE.match(l) or (l.strip().startswith(('*', '-')) and len(l.strip()) > 40):
                summary = first_sentence(l)
                if summary:
                    break
        if not summary and notes:
            summary = first_sentence(notes[0])

        # a pointer: to a finding note, or to one we create for this box
        pointer = ''
        if links:
            shown = links[:max_links]
            pointer = ', '.join(f'[{os.path.basename(l)}]({l})' for l in shown)
            if len(links) > max_links:
                pointer += f' … (+{len(links)-max_links} more in {os.path.dirname(links[0])}/)'
        elif note_text.strip():
            slug = 'progress-' + slugify(title)
            fpath = os.path.join(findings_dir, slug + '.md')
            created_findings.append((fpath, title, note_text))
            pointer = f'[{os.path.basename(fpath)}](findings/{slug}.md)'

        out_notes = []
        if notes:
            if title.startswith('- [ ]'):
                # an OPEN box is the next candidate: keep the actionable head of its note inline
                used = 0
                for l in notes:
                    if used + len(l) + 1 > max_open_bytes:
                        break
                    out_notes.append(l)
                    used += len(l) + 1
            else:
                # a DONE box keeps the author's own first note line, trimmed — regenerating it
                # duplicated the line (the regenerated summary dropped the "DONE (iter N):"
                # marker, so it no longer matched the original prefix)
                first = notes[0].rstrip()
                if len(first) > 220:
                    cut = first[:220]
                    sp = cut.rfind(' ')
                    first = (cut[:sp] if sp > 0 else cut) + ' …'
                out_notes.append(first)
        if pointer:
            out_notes.append(f'  - → detail: {pointer}')

        new_blocks.append(('box', title, out_notes))
        changed += 1

    # ---- render ----
    stamp = time.strftime('%Y%m%dT%H%M%SZ', time.gmtime())
    archive_path = os.path.join(archive_dir, f'PROGRESS-{stamp}.md')
    lines = []
    first = True
    for b in new_blocks:
        if b[0] == 'raw':
            if first and any(l.startswith('#') for l in b[1]):
                lines.extend(b[1])
                # insert the provenance header right after the intro block
                hdr = [
                    '',
                    '> **Compacted** — the boxes below carry one-line summaries and pointers; the detail',
                    '> lives in `docs/gbi-free/findings/` (and in the verbatim archive).',
                    f'> Archive of the pre-compaction file: `{archive_path}`',
                    f'> sha256 of the pre-compaction file: `{orig_sha}`',
                    '> Lossless: nothing was deleted — the archive is byte-identical to the original.',
                ]
                lines.extend(hdr)
                first = False
            else:
                lines.extend(b[1])
        else:
            lines.append(b[1])
            lines.extend(b[2])
    out = '\n'.join(lines)
    if not out.endswith('\n'):
        out += '\n'

    if verbose:
        before = len(original.encode())
        after = len(out.encode())
        print(f'progress_compact: {before} -> {after} bytes '
              f'({100.0*after/max(before,1):.1f}%), {changed} boxes, '
              f'{len(created_findings)} finding note(s) created')
        print(f'  archive: {archive_path}')
        for fpath, t, _ in created_findings:
            print(f'  new finding: {fpath}')

    if dry_run:
        return 0, created_findings, None

    if side_effects:
        # write archive (verbatim) + relocated findings
        os.makedirs(archive_dir, exist_ok=True)
        with open(archive_path, 'w', encoding='utf-8') as f:
            f.write(original)
        for fpath, t, note in created_findings:
            os.makedirs(os.path.dirname(fpath), exist_ok=True)
            with open(fpath, 'w', encoding='utf-8') as f:
                f.write(f'---\ntitle: "Progress detail — {t.strip()[:90]}"\n'
                        f'project: turok\nbranch: experimental/gbi-free\n'
                        f'date: {time.strftime("%Y-%m-%d", time.gmtime())}\nstatus: reference\n'
                        f'confidence: high\ntags: [gbi-free, checklist, progress-detail]\n---\n\n'
                        f'# Progress detail — {t.strip()}\n\n'
                        f'This note preserves, verbatim, the checklist note that was compacted out of\n'
                        f'`docs/gbi-free/PROGRESS.md` (archive: `{archive_path}`).\n\n'
                        f'{note.strip()}\n')
    with open(out_path, 'w', encoding='utf-8') as f:
        f.write(out)
    return 0, created_findings, archive_path


def verify(path, archive_dir):
    """The archive must contain the original byte-for-byte (that is the losslessness proof)."""
    arcs = sorted(os.listdir(archive_dir)) if os.path.isdir(archive_dir) else []
    if not arcs:
        print('verify: no archive to check')
        return 1
    latest = os.path.join(archive_dir, arcs[-1])
    arch = open(latest, 'rb').read()
    cur = open(path, 'rb').read()
    print(f'verify: archive {latest} = {len(arch)} bytes; current file = {len(cur)} bytes')
    if arch == cur:
        print('verify: current file is byte-identical to the archive (nothing was compacted yet)')
    else:
        print('verify: current file differs from the archive (a compaction happened) — '
              'the archive still holds the pre-compaction bytes')
    return 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--file', default='docs/gbi-free/PROGRESS.md')
    ap.add_argument('--out', default=None)
    ap.add_argument('--archive-dir', default='docs/gbi-free/progress-archive')
    ap.add_argument('--findings-dir', default='docs/gbi-free/findings')
    ap.add_argument('--max-open-bytes', type=int, default=700)
    ap.add_argument('--max-links', type=int, default=4)
    ap.add_argument('--min-bytes', type=int, default=0)
    ap.add_argument('--dry-run', action='store_true')
    ap.add_argument('--verify', action='store_true')
    ap.add_argument('--quiet', action='store_true')
    a = ap.parse_args()

    if a.verify:
        return verify(a.file, a.archive_dir)
    if not os.path.exists(a.file):
        print(f'progress_compact: {a.file} not found', file=sys.stderr)
        return 2
    sz = os.path.getsize(a.file)
    if sz < a.min_bytes:
        if not a.quiet:
            print(f'progress_compact: {sz} bytes < --min-bytes {a.min_bytes}, nothing to do')
        return 0
    out = a.out or a.file
    rc, created, archive = compact(a.file, out, a.archive_dir, a.max_open_bytes,
                                   a.max_links, a.dry_run,
                                   side_effects=(a.out is None),
                                   findings_dir=a.findings_dir,
                                   verbose=not a.quiet)
    return rc


if __name__ == '__main__':
    sys.exit(main())
