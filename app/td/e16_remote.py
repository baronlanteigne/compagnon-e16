# Compagnon remote control for TouchDesigner (spec/midi-control.md, spec/phase6.md).
#
# Setup: paste into a Text DAT named "e16", in the same network as a MIDI Out
# CHOP named "midiout1" whose device is the E16 ("E16 Launcher" port).
# Call:  op('e16').module.capture()   or   mod.e16.morph(64)
#
# Everything goes out as raw bytes (midioutCHOP.send / sendExclusive), so the
# CHOP's Normalize and One Based Index settings don't matter.
# CH must match the scene's Control channel (editor, Scene panel).
# Snapshots, Random and morph act on the page the E16 is showing.

CH = 16              # control channel 1-16
OUT = 'midiout1'     # MIDI Out CHOP

ERR = ['ok', 'malformed', 'unknown command', 'bad argument', 'not in this version',
       'transfer incomplete', 'scene rejected', 'busy (retried)', 'file error']


def _out():
    return op(OUT)


# ---- raw ----

def cc(n, v):
    """CC n = v on the control channel."""
    _out().send(0xB0 | (CH - 1), n & 0x7F, v & 0x7F)


def pc(n):
    """Program Change n (0-127) on the control channel."""
    _out().send(0xC0 | (CH - 1), n & 0x7F)


def sx(cmd, *data):
    """SysEx F0 7D 45 31 cmd data F7 (sendExclusive adds F0 / F7).
    Send one, wait for its ACK (70) or ~50 ms, then the next."""
    _out().sendExclusive(0x7D, 0x45, 0x31, cmd, *[d & 0x7F for d in data])


def _rel(steps):
    """Relative CC value: +1..+63 -> 1..63, -1..-63 -> 127..65."""
    steps = max(-63, min(63, int(steps)))
    return steps & 0x7F


# ---- CC: pages ----

def page(n):
    """Page 1-12 (Program Change 0-11)."""
    pc(n - 1)


# ---- CC: looper (toggles; any value 1-127 fires, 0 is ignored) ----

def capture():
    cc(109, 127)


def play():
    cc(110, 127)


def clear_loops():
    cc(111, 127)


# ---- CC: snapshots / Random / morph (current page) ----

def snap_a():
    """Store the members' current values as snapshot A."""
    cc(102, 127)


def snap_b():
    cc(103, 127)


def random(down=None):
    """Random (CC 108). random() fires it. As a gate: random(True) fires it
    and holds the Random knob (tap E16 knobs in / out of Random), then
    random(False) lets go without firing again."""
    if down is None:
        cc(108, 127)
        cc(108, 0)
    else:
        cc(108, 127 if down else 0)


def snap_hold(down=True):
    """The Snapshot knob held from TD (CC 116): while down, tap E16 knobs
    in / out of the snapshot, hold one 1 s for the whole page. Send
    down=True on press, down=False on release; snap_a() / snap_b() store
    as usual meanwhile."""
    cc(116, 127 if down else 0)


def random_hold(down=True):
    """The Random knob held from TD (CC 117): while down, tap E16 knobs in /
    out of Random, hold one 1 s for the whole page. A quick press and
    release with nothing toggled fires Random, like the knob's tap."""
    cc(117, 127 if down else 0)


def amount(steps=1):
    """Random amount, +-1 % a step (1-200 %)."""
    cc(112, _rel(steps))


def morph(v):
    """Morph position, absolute: 0 = A ... 127 = B (CC 115)."""
    cc(115, int(v))


def morph_step(steps=1):
    """Morph position, +-1/128 a step (CC 114)."""
    cc(114, _rel(steps))


# ---- CC: the preset list (open it with presets() first) ----

def presets(steps=0):
    """CC 113: the first call opens the list (highlight = last loaded, else P1),
    the next ones scroll it (+-steps). Closes 4 s after the last one."""
    cc(113, _rel(steps) if steps else 64)  # 64 = 0 steps: opens / shows without moving


def preset_load():
    """Load the highlighted preset (list open)."""
    cc(104, 127)


def preset_as_a():
    cc(105, 127)


def preset_as_b():
    cc(106, 127)


def preset_store():
    """Store the current values to the highlighted preset (overwrites; writes flash)."""
    cc(107, 127)


# ---- SysEx equivalents (address slots directly, no list needed) ----

def sx_preset_load(slot, target=0):
    """slot 1-16; target 0 values, 1 as snapshot A, 2 as B."""
    sx(0x01, slot - 1, target)


def sx_preset_store(slot):
    sx(0x02, slot - 1)


def save():
    """Save the scene (and snapshots A / B, preset names) to the E16's flash."""
    sx(0x03)


def preset_name(slot, text=''):
    """Name preset slot 1-16: up to 5 ASCII characters ('' = back to P1..P16).
    Shown in the presets view and its flashes; kept by save() (or on leaving)."""
    sx(0x32, slot - 1, *[ord(c) for c in str(text) if 32 <= ord(c) <= 126][:5])


def preset_names(names, gap_ms=60):
    """Name slots 1.. from a list, e.g. ['Intro', 'Verse', None, 'Drop'] (None = leave as is,
    '' = clear), then save(). One SysEx every gap_ms: the E16 takes them one at a time."""
    n = 0
    for i, t in enumerate(list(names)[:16]):
        if t is None:
            continue
        run("op(args[0]).module.preset_name(args[1], args[2])", me.path, i + 1, str(t), delayMilliSeconds=n * gap_ms)
        n += 1
    run("op(args[0]).module.save()", me.path, delayMilliSeconds=n * gap_ms)


def sx_capture(on=2):
    """0 off, 1 on, 2 toggle."""
    sx(0x10, on)


def sx_play(on=2):
    sx(0x11, on)


def sx_clear(knob=None):
    """knob 1-16 on the current page, None = every loop."""
    sx(0x12, 0x7F if knob is None else knob - 1)


def sx_snap(which):
    """0 = A, 1 = B."""
    sx(0x13, which)


def sx_random():
    sx(0x14)


def sx_amount(pct):
    """Random amount 1-200 %."""
    pct = max(1, min(200, int(pct)))
    sx(0x15, pct & 0x7F, pct >> 7)


def sx_morph(v):
    """0 = A ... 127 = B."""
    sx(0x16, int(v))


def sx_page(n):
    """Page 1-12."""
    sx(0x21, n - 1)


def label(knob, text):
    """Knob 1-16 on the current page, up to 10 ASCII characters (unsaved until save())."""
    sx(0x30, knob - 1, *[ord(c) for c in str(text)[:10] if 32 <= ord(c) <= 126])


def colour(knob, r, g, b):
    """Knob 1-16 on the current page, r g b 0-255."""
    sx(0x31, knob - 1, r >> 1, g >> 1, b >> 1)


def state_request():
    """Ask for STATE (60)."""
    sx(0x7E)


# ---- from the E16 ----

def parse(msg):
    """A received SysEx (list of ints, with or without F0 / F7) -> dict, or None.
    STATE comes on every change (page, preset, capture, play, unsaved),
    unless the scene's Status SysEx is off (editor, MIDI out): then only after state_request()."""
    b = [x for x in msg if x not in (0xF0, 0xF7)]
    if len(b) >= 3 and b[0] == 0x7D and b[1] == 0x01:
        return {'type': 'page', 'page': b[2]}                  # legacy page message, 1-12
    if len(b) < 4 or b[:3] != [0x7D, 0x45, 0x31]:
        return None
    cmd, d = b[3], b[4:]
    if cmd == 0x60 and len(d) >= 6:
        return {'type': 'state', 'scene': d[0], 'page': d[1] + 1,
                'preset': None if d[2] == 0x7F else d[2] + 1,
                'capture': d[3], 'playing': d[4], 'unsaved': d[5],
                'edits': d[6] if len(d) >= 7 else None}  # counts edits made on the E16
    if cmd == 0x70 and len(d) >= 2:
        return {'type': 'ack', 'cmd': d[0], 'err': d[1],
                'error': ERR[d[1]] if d[1] < len(ERR) else str(d[1])}
    return {'type': hex(cmd), 'data': d}
