# SLOOP + FM-1 Big Screen, version 2 with a panel

This branch (`bigscreen-v2-panel`) gives SLOOP 2.8.5 David Konsumer's Big Screen **version 2**
([bigscreen.h](https://github.com/konsumer/foma/tree/main/bigscreen), MIT) plus a **panel**: the FM-1's lights, key presses,
knob turns and the knobs' names and values, all in the same `F0 7D 'B' 'S'` stream. It still speaks version 1
(`'F' 'S'`) to older viewers. Tested on a real FM-1 with FM-1 Big Screen 1.3.60 (2026-12-18).

## How the screen goes out

| | Version 1 | Version 2 (this build) |
|---|---|---|
| What is sent | the parts of the screen redrawn, as they're drawn | each row redrawn, as a v2 `RECT` (h = 1), colour-cache packed |
| A whole picture | never marked: a viewer can show half of one | `SYNC` once the queue has drained: the viewer shows only whole frames |
| Lights, presses, knobs | `'F' 'S'` messages beside the screen | the same bytes as `'B' 'S'` messages, in one stream |
| Knob names | none | `08` label + value text, on change and every 2 s |
| A real knob turned | not told | `09` clicks (signed, 7 bits), `0A` MASTER (14 bits) |

SLOOP has no framebuffer to spare (RAM about 69 KB of 98 KB), so it sends each drawn row as it goes, rather than a
changed-rectangle diff.

## The messages (after `F0 7D 'B' 'S'`)

- Viewer → FM-1: `00 version flags` HELLO (flag bit 0: everything again; bit 1: the viewer has a panel), `04 enc clicks`,
  `06 v14` MASTER, `07 id down` a button or key (the same bytes as version 1's `'F' 'S'`).
- FM-1 → viewer: `01 02 w14 h14 format caps` INFO (caps bit 0 presses, bit 1 lights, bit 2 knob names, bit 3 real knobs:
  SLOOP sends 15), `02` RECT, `03` SYNC, `05` lights (version 1's layout), `08 knob len label len value` (knob 2..5 =
  KNOB 1..4), `09 knob clicks`, `0A v14`.
- The lights also go out as version 1 `'F'` messages always, and as `'B'` while a panel viewer has said hello in the
  last 3 s.

## Build

`sh build.sh` (identity FM-1_900); the build used for the test: `sloop-2.8.5-bigscreen-v2panel-twoway-b.fwsc`.
Code: `firmware/src/screen_mirror.c`, `fm1bs_mirror.c`, `fm1bs_panel.c`, `usb.c`, `hal/fm1_input.h` (`enc_phys`),
`felucca.c`, `ui.c` / `ui_draw.c` / `ui_studio.c` (`kn_set`).
