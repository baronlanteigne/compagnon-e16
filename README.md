# compagnon

[![compagnon: a sidekick for the E16. Watch the intro video](media/compagnon-thumbnail.png)](https://youtu.be/AlvLZmCna_U)

An unofficial app for the OXI E16, running on Charles Vestal's [e16-launcher](https://github.com/charlesvestal/e16-sdk-examples). Close to the stock firmware, made to be remote-controlled: snapshot morph, Random, presets and the looper all answer MIDI CC, and the E16 shows what you trigger.

**[Intro video](https://youtu.be/AlvLZmCna_U)** · **[Online editor](https://baronlanteigne.github.io/compagnon-e16/)** · **[Download](https://github.com/baronlanteigne/compagnon-e16/releases/latest)** · GPL-3.0

## Over the stock firmware

- **Any colour per knob**: full RGB, so orange works (stock's palette has none), plus greys and dim shades; black = off.
- **Fine 1 / 2 / 3** encoder modes: turned slowly, one value per step at full 14-bit resolution; spun, fast.
- **Steps 2–16**: a knob snaps to 2–16 states (2 = an on / off switch); push = next state.
- **Live dB** display: map a knob to an Ableton Live volume fader, set its range in dB, and the E16 shows the dB Live shows.
- **Push sends a CC**: momentary or toggle, with its own CC, channel and ports.
- **Everything by MIDI CC**: snapshots, morph (relative or absolute), Random, presets, looper. The E16 shows what you trigger. Hold Snapshot / Random from outside to pick their knobs.
- **Preset names** from TouchDesigner or SysEx.
- **Web editor** instead of the OXI App: bulk edit, Renumber CCs, colour schemes, imports stock `.oxie16` scenes.
- **AI agent** (MCP) edits the scene in the editor.
- Page / status SysEx can be turned off; ouroboros screensaver.

## Install

1. Install the launcher: [E16 Launcher Installer](https://charlesvestal.github.io/e16-sdk-examples/).
2. Launcher menu → Disk mode, copy `compagnon.e16app` to `/apps/`.
3. Start Compagnon. Edit the scene in the online editor (Chrome / Edge, allow MIDI + SysEx), or on the E16: hold a knob + tap Shift (knob 1 = move / change, Shift = back; saved on leaving).

## Remote control (MIDI CC)

All on the **control channel** (editor → Scene → Control channel; 16 in the built-in scene). They act on the page the E16 shows.

| Message | Does | Value |
| --- | --- | --- |
| Program Change | Page 1–12 | 0–11 |
| CC 102 / 103 | Store snapshot A / B | 1–127 |
| CC 108 | Random; held: tap E16 knobs in / out of Random | 127 = fire + hold, 0 = let go |
| CC 112 | Random amount, ±1 % | relative |
| CC 114 | Morph A ↔ B, ±1/128 | relative |
| CC 115 | Morph position | 0 = A … 127 = B |
| CC 116 | Hold Snapshot: tap E16 knobs in / out (hold one 1 s = whole page) | 127 down, 0 up |
| CC 117 | Hold Random: the same; a quick tap fires Random | 127 down, 0 up |
| CC 113 | Preset list: open / scroll | relative |
| CC 104 / 105 / 106 | Load the highlighted preset: now / as A / as B | 1–127, list open |
| CC 107 | Store to the highlighted preset | 1–127, list open |
| CC 109 / 110 / 111 | Looper: capture on/off · play/stop · clear all | 1–127 |

Relative: 1–63 up, 65–127 down (1 = +1, 127 = −1). One-shots ignore 0. A hold with no 0 lets go after 15 s idle, or on Shift.

A page change also sends SysEx `F0 7D 01 <page> F7` and a status message `F0 7D 45 31 60 … F7`: both can be turned off (editor → MIDI out).

SysEx `F0 7D 45 31 …`: preset name `32 <slot 0–15> <up to 5 ASCII> F7` · save `03 F7`. All commands: [`proto.h`](app/src/core/proto.h).

## TouchDesigner

[`app/td/e16_remote.py`](app/td/e16_remote.py): every command as a function (`random_hold(True)`, `morph(64)`, `preset_name(5, 'Verse')`). Example patch: [`TouchDesigner/BNK16_to_E16.toe`](TouchDesigner/BNK16_to_E16.toe).

## Agent control (MCP)

[`app/mcp`](app/mcp): an MCP server, so an agent (Claude Code, Claude Desktop…) edits the scene open in the editor, live: pages, knobs, CC clash checks, and the editor's Read / Send. Turn it on in the editor: **Agent (MCP)…** → *Link this editor*.

Setup: install Node.js, then run the one command the editor's **Agent (MCP)…** dialog gives for your system (it downloads [`compagnon-mcp.zip`](https://baronlanteigne.github.io/compagnon-e16/compagnon-mcp.zip) to `~/compagnon-mcp` and adds it to Claude Code).

## Build

[`app/DEVELOPER.md`](app/DEVELOPER.md).

Built on e16-launcher and [Swell](https://github.com/charlesvestal/e16-swell) by Charles Vestal (MIT, see [NOTICE](NOTICE)). Not affiliated with OXI Instruments.
