# Reddit update — 7/8 (r/3dsqrcodes, turok3ds-port release)

**UPDATE (7/8): Stereoscopic 3D fixed + new display options.**

The big one for a stereo-3D port: **the 3D was inverted.** Depth was pseudoscopic — distant things read as
*close* and close things read as *far*. That's fixed, and it now ships **correct by default, at max depth.**
Grab the latest `turok.cia` from the archive.org link and reinstall via FBI. Huge thanks to everyone who caught it.

Also new/fixed since 7/7:

- **Menu selection highlighter no longer splits in 3D** — the pause/options selector was getting pulled apart
  with the slider up. Now flat and readable.
- **New "Display" options menu** — toggle **invert 3D**, set the **3D depth** (low / medium / high / max), and
  control the **bottom-screen backlight**.
- **Battery win: the unused bottom screen's backlight is off by default** — it comes back on automatically at the
  HOME menu, on sleep, and when you quit.
- **Quit to HOME** — there's now a **"quit game"** item in the pause menu (clean exit, no crash).
- **New 3DS C-Stick now works while climbing and swimming** — the nub was dead in those states; it now drives
  movement everywhere and reaches full speed so you can actually climb.
- **D-pad navigates menus** — up/down to move, **A** to select, **B** to back, fully independent of in-game
  controls.

*(On the "texture distortion at distance" report — that's the PICA200 lacking anisotropic filtering, a hardware
limit, not a bug; it's already mitigated with mipmaps + the facade bake.)*

Still New-3DS-tested; OG 3DS welcome for testing. Feedback appreciated.

---
*Release: https://archive.org/details/turok3ds-port · build commit `a375b2a` (CIA sha1 065eede4).*
