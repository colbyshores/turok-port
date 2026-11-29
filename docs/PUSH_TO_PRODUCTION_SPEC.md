# Spec: 3DS "push to production" — build → archive.org → device deploy

Portable write-up of the release pipeline built for the Turok 3DS port, for reuse on the
Perfect Dark 3DS port (or any 3DS homebrew CIA). Turok is the worked example; substitute your
own identifiers where noted. The whole thing mirrors the `../forsaken` pattern.

---

## 0. The convention

Add a standing directive to the project's `CLAUDE.md`: when the user says **"push to production"**
(or "ship it" / "release"), it means run the archive.org release pipeline — `make -f Makefile.3ds
archive` — which builds the CIA and uploads it. Bank the exact commands + gotchas there so it's
reproducible from a cold session. This is the single source of truth for what "production" means.

---

## 1. Makefile release targets (add to Makefile.3ds)

Three `.PHONY` targets on top of the existing `cia` build. Recipe lines are TAB-indented.

```makefile
# Overridable so a different item / python is one flag away.
IA          ?= $(HOME)/miniconda3/bin/ia      # << the WORKING ia CLI — see §2
IA_ITEM     ?= turok3ds                        # << your archive.org identifier
RELEASE_3DSX := $(OUTPUT).3dsx

.PHONY: release release-3dsx archive-upload archive

# Self-contained HBL binary: ELF + SMDH icon + the ROM bundled as RomFS via --romfs, so the
# .3dsx needs no SD-card ROM either. Overwrites the plain dev .3dsx.
release-3dsx: $(OUTPUT).elf $(CIA_DIR)/icon.smdh $(CIA_ROMFS)/<rom-file>
	@rm -f $(RELEASE_3DSX)
	$(TDSXTOOL) $(OUTPUT).elf $(RELEASE_3DSX) --smdh=$(CIA_DIR)/icon.smdh --romfs=$(CIA_ROMFS)

# Force a CLEAN build first so no stale diagnostic .o files survive into a shipped artifact
# (this is the #1 release footgun — a debug build's objects getting reused). Then build the CIA.
release:
	@$(MAKE) -f Makefile.3ds clean
	@$(MAKE) -f Makefile.3ds $(OUTPUT).cia release-3dsx
	@echo "[release] artifacts ready for archive.org/details/$(IA_ITEM):"
	@ls -lh $(OUTPUT).cia $(RELEASE_3DSX)
	@sha1sum $(OUTPUT).cia $(RELEASE_3DSX)      # print SHA1 so you can verify what shipped

# Upload to archive.org. Re-running REPLACES files in place at the same URL and keeps prior
# versions in the item history (s3_keep_old_version). Metadata mirrors the sibling item.
archive-upload: $(OUTPUT).cia $(RELEASE_3DSX)
	@test -x "$(IA)" || { echo "ia CLI not at $(IA) (override IA=<path>)"; exit 1; }
	$(IA) upload $(IA_ITEM) $(OUTPUT).cia $(RELEASE_3DSX) --retries 5 \
		--metadata="mediatype:software" \
		--metadata="collection:open_source_software" \
		--metadata="title:<Game> (3DS Port)" \
		--metadata="creator:<Your Name> (3DS Port)" \
		--metadata="language:eng" \
		--metadata="subject:3DS" --metadata="subject:Homebrew" --metadata="subject:<Game>" \
		--metadata="subject:Port" --metadata="subject:Pica200" --metadata="subject:Citro3D" \
		--metadata="description:<HTML description>"

archive: release archive-upload
```

Notes:
- `--metadata` can be repeated for multi-valued fields (each `subject:` becomes one tag).
- Only pass metadata on the FIRST upload (it sets the item); on later re-uploads it's harmless
  (idempotent) but the files are what matter.
- Get the exact metadata shape to mirror from an existing sibling item:
  `python3 -c "from internetarchive import get_item; import json; print(json.dumps(get_item('forsaken3ds').metadata, indent=2))"`.

---

## 2. The `ia` CLI — the ONE gotcha that will waste your time

The machine has the `internetarchive` python module (v3.4.0) installed in the **conda** python,
authenticated via S3 keys in `~/.config/internetarchive/ia.ini`. But:

- `~/.local/bin/ia` — **BROKEN**: its shebang is `#!/usr/bin/python3` (system python), which does
  NOT have the module. Running it errors on import.
- `python3 -m internetarchive ...` — **FAILS**: the package has no `__main__`, so `-m` won't run
  the CLI.
- **`~/miniconda3/bin/ia`** — **WORKS** (this is the one on the conda python that has the module).

So default `IA ?= $(HOME)/miniconda3/bin/ia` in the Makefile. `ia whoami` isn't a valid subcommand
in 3.4.0; verify auth by reading an item instead:
`python3 -c "from internetarchive import get_item; print(bool(get_item('<item>').metadata))"`.

Item-id availability check before you pick a name:
`python3 -c "from internetarchive import get_item; print(len(get_item('<candidate>').files))"` (0 = free).

---

## 3. Self-contained CIA (retail ROM bundled) + unique Title ID

The CIA embeds the game ROM in its RomFS so it installs and runs with zero SD-card setup:
- RSF has a `RomFs: RootPath: $(APP_ROMFS_DIR)` section; `makerom -DAPP_ROMFS_DIR=<dir>` stages it.
- Runtime mounts it with libctru `romfsMountSelf("romfs")` and reads `romfs:/<rom>`; fall back to
  an SD path (`sdmc:/3ds/<game>/<rom>`) when RomFS is absent (the plain dev .3dsx has none).
  ★ `romfsInit()` is a static-inline header wrapper — you can't link it; call `romfsMountSelf`
  directly and DON'T `#include <3ds.h>` in the ROM-loader TU (its u8/u32 typedefs clash).

**Title ID / UniqueId — pick a collision-free one:**
- `APP_UNIQUE_ID` in the Makefile → Title ID `000400000<UNIQUEID>00`.
- Turok uses `0xf7053`; Forsaken uses `0xff4ba`/`bb`/`be`/`bf`. **Pick something distinct from every
  sibling AND from the devkitPro homebrew template default `0xff3ff`** (that default collides with
  sm64-3ds and tons of homebrew — a title that "installs but doesn't appear" on HOME is almost
  always a UniqueId collision, or a missing SMDH `visible` flag).
- SMDH must be built with `-f visible,allow3d,recordusage -r regionfree` or HOME hides the installed
  title even though it installed fine.

---

## 4. Deploy straight to the console over ftpd-pro (skip the SD-card shuffle)

The 3DS runs **ftpd-pro** (anonymous FTP, port **5000**). Push the CIA right onto the SD:

```bash
# find the device: it's the host on your subnet with port 5000 open that ISN'T a NAS —
# confirm by the FTP banner + SD-card contents (boot.firm / luma / fbi / "Nintendo 3DS").
nmap -p 5000 --open 192.168.4.0/24            # or a parallel /dev/tcp scan
curl -s --list-only ftp://<3ds-ip>:5000/       # should list boot.firm, luma, fbi, cia, 3ds, ...

# upload to the FBI-installable spot (and/or your app folder):
curl --ftp-create-dirs -T build_3ds/turok.cia ftp://<3ds-ip>:5000/cia/turok.cia
# verify size matches the local build:
curl -s ftp://<3ds-ip>:5000/cia/ | grep -i turok
```
Then on the console: **FBI → SD → /cia/turok.cia → Install** (overwrites in place — same Title ID).
DHCP moves the IP; re-scan for :5000 if the old address gives "No route to host".

---

## 5. FBI "Remote Install" QR code

FBI can install a CIA straight off a URL via a scanned QR. Encode the **direct archive.org download
URL** of the .cia:

```bash
pip install --quiet qrcode pillow
python3 - <<'PY'
import qrcode
url = "https://archive.org/download/turok3ds/turok.cia"   # << archive.org direct-file URL
qr = qrcode.QRCode(box_size=8, border=3, error_correction=qrcode.constants.ERROR_CORRECT_M)
qr.add_data(url); qr.make(fit=True)
qr.make_image(fill_color="black", back_color="white").save("fbi_qr.png")
PY
```
User points **FBI → Remote Install → Scan QR Code** at the image; it downloads + installs.
The direct-file URL pattern is always `https://archive.org/download/<item>/<file>`.

---

## 6. archive.org quirks that look like failures but aren't

- **Derive/registration lag:** an upload reports 100% / rc 0, but the file doesn't appear in the
  item's file list or at its download URL for ~30 s to a few minutes — archive.org runs async
  `catalog` + `derive` tasks. Poll `get_item(id).files` or the download URL; don't assume failure.
- **Serial task backlog:** each upload spawns queued tasks at low priority, processed roughly in
  order. **Don't rapid-fire re-upload big files** — a stack of 9 MB CIA re-uploads will delay a
  tiny PNG behind them for a long time. Check the queue with `ia tasks <item>` (`"status":"queued"`).
- **Direct download URL:** `https://archive.org/download/<item>/<file>` (302-redirects to the
  storage node). Embed images with that URL once the derive completes.

---

## 7. Legal note (decide per project)

Turok deliberately bundles the retail ROM in the CIA (the maintainer's call — it's a leaked
commercial title). Forsaken is GPL and deliberately EXCLUDES the Nintendo `dspfirm.cdc` firmware
blob from its archive.org artifacts. For Perfect Dark, decide the same up front: bundle only what
you're comfortable distributing publicly; the SD-fallback path lets you ship a BYO-asset build if
you'd rather not embed copyrighted data. archive.org caches/indexes uploads even after deletion.
