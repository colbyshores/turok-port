# Reddit update — 7/9 (r/3dsqrcodes, turok3ds-port release)

**UPDATE (7/9): Full button remapping + analog sensitivity sliders.**

You can now **remap every control** — fire, jump, weapon next/prev, movement, map, walk — to whatever
button you want, from a new **Options → Gamepad** menu. Pick an action, press the button you want on it,
done. (Works on the PC build too.)

The 3DS gets a nice touch here: while you're rebinding, the **bottom screen lights up with two touch
buttons — CANCEL and CLEAR**, so you can back out of a rebind or wipe a binding without hunting for a hidden
key. Setting a button to **"none"** frees it up to use somewhere else. The bottom-screen backlight only wakes
up for the rebind and shuts back off after, so it's not costing you battery the rest of the time.

Also new/fixed since 7/8:

- **Analog sensitivity sliders** — separate **look sensitivity** and **move sensitivity** in Options, so you
  can dial in how fast you turn vs. how fast you move on the Circle Pad / New-3DS C-stick nub.
- **PC controllers get sensitivity too** — the look-sensitivity slider now scales a controller's right stick
  (previously only the mouse had a feel knob).
- **Every physical button is bindable now**, including SELECT (it was reserved before).
- **Quit crash fixed** — quitting back to the HOME menu was throwing a crash dump on the way out (the audio
  DSP thread wasn't being shut down cleanly on exit). Clean exit now.

Grab the latest `turok.cia` from the archive.org link and reinstall via FBI (open the .cia → Install).

Still New-3DS-tested; OG 3DS welcome for testing. Feedback appreciated.

---
*Release: https://archive.org/details/turok3ds-port · build commit `71ecd40` (CIA sha1 `33e0f502`).*
