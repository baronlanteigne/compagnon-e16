# Compagnon — developer notes

Layout, build and on-device gestures. Remote control: the [README](../README.md). Firmware build needs [e16-sdk-examples](https://github.com/charlesvestal/e16-sdk-examples) cloned with `--recursive` into `reference/e16-sdk-examples` (or set `E16_LAUNCHER_DIR`). The design notes (`spec/`) aren't published.

Native launcher app per `spec/E16 custom firmware - spec v0.md`; corrections in `spec/review-2026-12-07.md`.

## Layout

| Path | What |
| --- | --- |
| `src/core/model.*` | scene → 12 pages → 16 controls; 2 dests (CC7 / CC14, MSB + LSB CC stored separately), push, RGB, 10-char label; mapping + value text (0–127/100/1000/9999, Custom lo–hi + decimals + 3-char unit, On/Off, Raw, Live dB; Bipolar flag) |
| `src/core/accel.*` | stock encoder modes Div8/4/2, Acc0–3, LSp2/4/6, plus **Fine1/2/3** (values 12 / 11 / 13, after Scene; 11 = the first Fine: slow = one output value of the finest dest a step, full 14-bit; spun = up to 1/51, 1/25, 1/16 of the range a step; `ctl.c` snaps to that dest's grid); accel + Fine curves = first guess, tune on the device; **Steps 2–16** (values 14–28, knobs only, not special knobs): `model.c` `e1_ctl_steps` / `e1_step_of` / `e1_step_pos` — n equal zones of the position, state i sends i/(n−1) of min..max; `out.c` / links send the snapped value (`e1_ctl_snap`), so morph / Random / looper / remote land on states; turning = `E1_STEP_TURN` (4) encoder steps a state; ring = the state's 16/n segment, OLED bar split in n |
| `src/core/ctl.*` | positions, turn, push (swap / anchor), linked dests (same type + ch + CC, any page), MIDI feedback (never echoed), PC page select, Auto Transmit |
| `src/core/out.*` | MIDI out after Swell: latest value only, dedupe, TRS 2000 / USB 20000 B/s, round-robin, CC14 byte order |
| `src/core/proto.*` | SysEx `F0 7D 45 31 …` + ACK `70` + STATE `60`; legacy `F0 7D 01 <page 1-12> F7` |
| `src/core/router.*` | one entry point for SysEx commands (gestures call the same ctl functions) |
| `src/core/clock.*` | MIDI clock after Swell: 480 ppqn, internal BPM `40–300` phase-continuous, external F8 (last 500 ms) wins, FA/FB/FC/F2 |
| `src/core/loop.*` | looper: 32 tracks (one per control + dest), 18 KB own pool + the file buffer lent (272 × 64 samples, ~348 s), No Sync / Free / Fixed, smoothing; design in `spec/looper.md` |
| `src/core/store.*` | scene blob (16544 B, format 6; formats 1–5 converted on load: CC14 pairs made standard, bipolar anchors to the middle, phase 6 defaults, no short labels) + file (`E1SC` header, seq, CRC-32); safe-save pair |
| `src/core/perf.*` | phase 6: snapshot A/B + morph per page, Random (amount, glide), anchor ramps (8 at once), members, preset image, `snaps.bin` / `presetNN.bin` files; design in `spec/phase6.md` |
| `src/core/sxq.*` | outgoing SysEx queue: one 384 B ring of whole messages (port, length, bytes), never split; full = dropped + counted |
| `src/core/menu.*` | editing on the E16 (stock's Edit menu): lists for the knob / a dest / the page / the scene + a text screen; edits by the editor's rules (type change rescales, LSB follows MSB, one special a page, free CC for a new CC push, Clear = `e1_control_default`), scene always valid (fuzzed in `core_test`); `e1_palette` = the editor's `LED_PALETTE` (69, checked by the codec test) |
| `src/core/editor.*` | editor protocol: HELLO `40` / READ `41` / WRITE `42` / COMMIT `43`, 128-B chunks, 7-in-8 packed |
| `tools/midiprobe.c` | Windows check below the browser: sends HELLO + STATE_REQ to the `E16 Launcher` port, prints replies (`clang midiprobe.c -o midiprobe.exe -lwinmm`) |
| `editor/compagnon-editor.html` | web editor: one file, Web MIDI (Chrome/Edge), `?demo` = simulated E16 |
| `src/scene_uroboros.c` | generated: `python -I tools/oxie16_to_c.py ../my-scenes/uroboros.oxie16 uroboros > src/scene_uroboros.c` |
| `src/app.c`, `src/ui.c` | front end on `e16_api_t`: loop, gestures, rings, OLED |
| `test/core_test.c` | host tests, `test/run_tests.ps1` (clang, ASan + UBSan) |
| `test/editor_codec_test.mjs` | editor's JS codec vs the C core (`test/blobdump.c`), run by `run_tests.ps1` if Node is on PATH |
| `td/e16_remote.py` | TouchDesigner remote: every control-channel CC, PC and SysEx as functions, STATE / ACK parser |
| `test/uirender.c` + `.py` | `ui.c` on the host → `build-host/uirender.png` (OLED frames + rings), run by `run_tests.ps1` |

## Build

- Host tests: `pwsh app/test/run_tests.ps1`
- Device: `pwsh app/build.ps1` → `app/build/compagnon.e16app` (~64 KB, code limit ~88 KB; data + bss 64680 of 65280 B CCM, 600 B left; a `const char *const` name table is relocated data = RAM: use `char [][N]`) → copy to `/apps/` in Disk mode. Needs `winget install Arm.ArmGnuToolchain Ninja-build.Ninja` (12.2.MPACBTI-Rel1, 1.13.2 used)
- Renamed from e16ctl (Dec 8): once, in Disk mode, rename the folder `/apps/e16ctl` to `/apps/compagnon` (scenes, presets, A / B, preset names) and delete `/apps/e16ctl.e16app`. Otherwise Compagnon starts on the built-in scene; nothing is lost, the old folder stays.

## Gestures

| Gesture | Does |
| --- | --- |
| turn | control on current page |
| tap knob | push action (swap Dest 1/2, anchor — ramped back if the knob's Ramp or the page's Anchor ramp `0–5 s` is set, a turn stops it —, or Next state: a Steps knob's next, wrapping; else min ↔ max), on release |
| press knob | **CC momentary** / **CC toggle** push: the push's own CC (own channel + ports; stored in Dest 1's 3 reserved blob bytes, packed `push_route` in RAM), 127 at press and 0 at release / 127 and 0 in turn, at press; OLED flashes `CC n on/off`; not with Shift, a special knob held or another view; the looper doesn't take its tap (turn to record it); toggle state in `active[]` (unused: Swap only) |
| tap Shift | pages view: knobs 1–12 = page, 16 = back |
| hold a knob + tap Shift | **Edit menu** for that knob (control view): knob 1 turn = cursor / value (Shift held: 1/16 of the range a step), tap = open `>` / run (Copy, Paste, Clear, Learn) / start-end a change; Shift tap = back, from the top = leave + save if changed. Label / unit / titles: knob n = character n (label: 11–15 = the grid's short label). Learn = next CC in sets channel + CC. Rings: knob 1 white, the knob edited in its colour. STATE's `edits` counts these → the editor offers Read |
| Shift held + knobs | Hold menu (looper, below) |
| pages view: tap 13 Capt / 14 Play | capture / play toggle, back to the controls |
| pages view: hold 13 Capt 1 s | "clear all loops?" → tap 3 = yes |
| tap knob while armed | start / stop that knob's recording (not the push action) |
| turn a looped knob, not armed | erases its loop |
| Shift + hold knob 16 (1 s) | save if needed → leave to the launcher menu (on compagnon; Disk mode is further down, encoder 1). Also: hold 16 in the pages view (its "Exit") |
| Shift alone 5 s | launcher leave prompt |
| pages view: tap 15 Prst | presets view: tap = load · hold 1 s = store · Shift tap = back |
| turn the Snapshot knob | morph A ↔ B (page members), each from where it is toward A or B: a knob turned (or Random, a preset, a host value) since the last step doesn't jump, it is back in step at the end (`perf.c` `morph_apply`; our own CCs sent back by a host are not a move) |
| hold Snapshot + turn left / right, release | store A / B |
| tap the Random knob · turn it · hold + turn | random · amount `1–200 %` · glide `0–5 s` |
| hold a special knob + tap a knob · + hold a knob 1 s | that knob in / out · whole page in / out |
| CC 116 / 117 held (control channel) + tap a knob · + hold a knob 1 s | the same for Snapshot / Random, from TD; quick 117 tap = Random; Shift lets go |

## Scene file + editor

- Scene lives in `/apps/compagnon/scene00a.bin` + `scene00b.bin`: load = newest valid (seq + CRC), save = writes the other one. Neither valid → built-in uroboros.
- Editor: open `editor/compagnon-editor.html` in Chrome/Edge, allow MIDI + SysEx, start Compagnon on the E16. Read → edit → **Send** (= WRITE ×122 + COMMIT: live at once, saved on the E16).
- COMMIT ACK: `0` saved · `7` busy, app retries every 2 s · `8` save failed (live until you leave).
- Unsaved changes (TD labels/colours): saved on leave, or SysEx `SAVE` `F0 7D 45 31 03 F7`. OLED header shows a dot while unsaved.
- Files: **Save scene file** = `.e16scene` (same format as `scene00a.bin`); Open takes either. **Import .oxie16** = stock scene, same mapping as `tools/oxie16_to_c.py`.
- Scene: **LED brightness** `1–100` (lit = 85·(p/100)², def `75`) · **Background** `0–100` (% of lit, perceptual, def `29`; `0` = unlit LEDs off).
- Rings: all 16 LEDs; none lit only at the range's bottom (in output units), all 16 only at its top, 1–15 between. Dest: **Bipolar** = ring + bar fill from the centre (ring dark exactly at `(min+max+1)/2`: 64 / 8192, a half lit only at the ends), scaled displays count from the middle (`−64…+63`, `−50…+50`). **Custom…** = shows From→To (`−32768…32767` ÷ 10^decimals), `0–3` decimals, 3-char unit.
- **Live dB** (display 7, no format change; older firmware reads it as 0–127): for a knob mapped to an Ableton Live volume fader. Shows the CC value sent as Live shows it: `value / max` = the fader, from `0.4` up `dB = 40 × fader − 34` (`0.85` = 0 dB, `1` = +6), below it 19 points within 0.05 dB of Live's own `M4L.api.dB2Value` patch, CC 0 = `-inf`. `e1_livedb()` / `e1_livedb_out()` (tenths of a dB), the same in the editor's codec (`liveDb`, `liveDbOut`; every value compared by the codec test). Min / Max / Anchor stay CC values, typed in dB in the editor, `liveDb: {min, max, anchor}` over MCP, and turned in dB in the Edit menu (0.1 dB a step, Shift 1 dB, at least one CC value). In Live the mapping keeps its full range. Sends have another range: not covered.
- 14-bit CC: MIDI standard, MSB on CC n, LSB on n + 32, always MSB first (the byte-order setting is gone).
- Dest 2 has its own label (shown while a swap knob is on Dest 2). Bipolar on → anchor to the middle.
- Knob **Short (grid)**: optional 5-char OLED grid label (format 5, blob bytes 75–79); empty = the label's first 5. The full label still shows big while turning. .oxie16 import fills it from stock's `abbr` when that differs (`cutoff` → `cut`).
- Bulk edit: Ctrl/Shift+click or Ctrl+A on knobs → the right panel edits them all and has **Renumber CCs** (knobOx Distribute CCs: start/step, row/column order, Dest 1/2, page range, skip used). Ctrl+Z undoes.
- Copy / paste knobs (buttons under the grid, Ctrl+C / Ctrl+V): the whole selection. Onto several selected knobs: one each in order, repeating; onto one: the copied layout from there on (a run continues over the rows, another shape is cut at the grid's edges; `pasteSpots`). A pasted Snapshot / Random knob replaces the page's. Copy / Paste page (settings + 16 knobs): left panel → Page.
- **Colour scheme** (bulk edit): Gradient (From → To, hue short / long way) · Harmony (base + complementary / split / triadic / square / analogous) · Palette (14 open sets: ColorBrewer, Turbo, Viridis, Plasma, Tailwind, Material, Flat UI, Solarized, Nord, Dracula, Gruvbox, Catppuccin). Fill repeat / blend · Spread row by row, column by column, per column, per row, diagonal · Reverse · Saturation boost `0–100 %` · Pages: this one / all 12 / all 12 with hue `+30°` a page. Preview → **Apply**; writes full-brightness RGB.
- Rings in the grid, swatches and previews show colours as the LEDs do: hue + saturation, and brightness only below 75 % value (the E16 squares each channel and scales the brightest to the level; darker colours dim with their value, black is off). Every stock palette colour is above 75 %.
- Left panel folds: Scene · MIDI out · LEDs & screen · Looper · Page (each remembers open / closed; `+ all` / `− all`).
- MIDI out: **Page SysEx** `F0 7D 01 <page> F7` ports (`bcast_ports`, Off = none) · **Status SysEx** STATE `60` on every change, or only as the reply to `7E` (`state_ask`, blob byte 28, Dec 10; old firmware ignores it). STATE byte 7 `edits` (Dec 11): counts scene changes made on the E16 (Edit menu, LABEL / COLOUR); the editor shows "Edited on the E16" → Read, and its MCP status says `editedOnE16`.
- Preview without the device: `python -m http.server 8716 --directory app/editor` → `http://localhost:8716/?demo`.
- MCP server (`app/mcp`, Node ≥ 20, `npm install` there; users: the editor's **Agent (MCP)…** dialog gives one command per OS that installs it in `~/compagnon-mcp`, registers it with `claude mcp add -s user` when `claude` is on PATH, and prints Claude Desktop's config line; no port field (`e16ctl.mcp.port` in localStorage overrides 8717, for tests); the Pages build zips `app/mcp` + this editor + LICENSE as `compagnon-mcp.zip`, and the server reads the codec from the `compagnon-editor.html` next to it, else `../editor/`): edits **only the editor's scene**, never the E16 directly. Loads the editor's `e1-codec` block (no copy of the codec). Link (`link.mjs`, `ws` package): the server listens on `ws://127.0.0.1:8717` (`COMPAGNON_LINK_PORT`, 0 = off; Origin allowlist: the Pages editor, `null` = file://, localhost, + `COMPAGNON_LINK_ORIGINS`); the editor's *Link this editor* connects (retries 2 s … 30 s; says when Chrome's Local Network Access permission blocks it); the session's scene is the editor's (`{t:"scene"}` both ways, after every tool / every editor change), and `{t:"req"}` status / read / send run the editor's own Read / Send; one editor at a time (4001). Every tool but `editor_status` needs the link. Tools: `editor_status`, `scene_get` / `scene_set` / `page_set` / `controls_set` (pages, knobs 1-based; enums by name) / `scene_check` (same channel + CC on unlinked knobs, remote CCs on the control channel; `fourteen_bit_host` for TD's 14-bit mode) / `scene_diff` / `scene_undo` / `scene_new` / `scene_read` / `scene_send` / `scene_open` (.e16scene, scene00a.bin, .oxie16) / `scene_save_file`. Tests: `app/mcp/test.mjs` (edits + a fake editor over a real WebSocket, at the session and through the stdio server), in `run_tests.ps1`.

## Looper (phase 3)

- Settings per scene (Hold menu or editor **Looper** section): rec mode, quantize, length `1–64` beats, overdub, smoothing `0–1 s` Wrap/Tail, tempo `40–300` BPM. Blob bytes 19–26.
- Hold menu (Shift held): `1` Capt · `2` Mode · `3` SMod · `4` STme · `5` Play · `6` BPM (push = 0.1) · `8` Clr (hold 1 s) · `9` Qntz · `10` Len · `11` Odub. OLED: half last touched; header = seconds free, loops used.
- Control channel (= PC channel): CC `109` capture · `110` play · `111` clear all (value ≥ 1, toggles). CC 102–117 there are never feedback.
- Loops: RAM only, lost on editor Send and on leaving. The file buffer is loop memory except during a save / Send: a TD `SAVE` waits (ACK `7`, retried) while the loops need it.
- Limits flashed: `loop memory full`, `loop over 60 s`, `32 loops at most`, `loop ended at 60 s`.

## Phase 6: presets, snapshots, Random

- Special knobs (editor **Special**, one of each per page, no MIDI): Snapshot = morph position (ring, looper-recordable) · Random = amount. Members: editor **Takes part in** or on the device (gestures above).
- Presets: 16 slots, whole scene, `/apps/compagnon/preset01.bin`…`preset16.bin` (788 B each). A / B and preset names: `snaps.bin`, written on SysEx `SAVE` and on leaving.
- Preset names: 5 chars a slot, from TD (SysEx `32`, `preset_name(3, 'Verse')`, `preset_names([...])`); presets view + flashes show them.
- Control channel: CC `102`/`103` store A/B · `104`–`107` preset list (load / as A / as B / store) · `108` random (held: members, 0 = let go) · `112` amount ± · `113` list open/scroll · `114` morph ± · `115` morph `0–127`. SysEx `01` `02` `13`–`16` `32`. Map: `spec/midi-control.md`.
- Screensaver: scene setting `0–60` min (def `10`): an ouroboros larger than the screen, drawn as an engraving (lit outline and shingled scales on dark, a head with brow, eye, fang and open jaws round its tail) sliding round a wavy loop that drifts and slowly changes shape, so the screen shows a part of it at a time; the encoder rings go dark too. Any knob, Shift or remote command (PC, CC 0 / 102–117 on the control channel, SysEx but `7E`) wakes it.

## OLED

- Grid: 4×4 labels, centred, dotted lines between columns: the knob's **Short** label if set, else the label's first 5 chars (Dest 2's label while a Swap knob is on Dest 2).
- Turn / push a knob: full screen for `0.7 s`: label (2×), value (3×, 2× if wide), position bar (from the centre if bipolar), transport icon top-right. SWAP knobs: dest `1`/`2` tag top-right.
- Random amount / glide and morph (their knob turned, or CC `112` / `114` / `115`, SysEx `15` / `16`) → the header only, lowercase (`random 120%`, `morph 37%` + a slider), `1.2 s` after the last remote message; while morphing, member cells show their values. CC `102`/`103`/`108`–`111` → flash (`snapshot A stored`, `random`, `capture on`, …).

## SysEx from TouchDesigner

`sendExclusive` adds F0/F7: `op('midiout1').sendExclusive(0x7D, 0x45, 0x31, 0x21, 3)` → page 4. Wait for the `70` ACK before the next command (launcher drops a 2nd SysEx that arrives before the app reads the 1st).

Looper with no SysEx: `op('midiout1').sendControl(16, 109, 127)` → capture toggle (channel = the scene's control channel; `110` play, `111` clear).

Everything (CC 102–117, PC pages, SysEx, STATE / ACK parsing) as a TD module: `td/e16_remote.py` (Text DAT `e16` + MIDI Out CHOP `midiout1`).

## Not yet

Clock out, TD component (3, on hardware), phase 6 on the device, value text tables (7). On-device control editing dropped (editor-first, `spec/decisions.md`).
