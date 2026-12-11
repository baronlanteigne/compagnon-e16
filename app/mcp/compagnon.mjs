/* compagnon MCP: the editor's work without the page. A Session holds the
 * scene being edited (like the editor's), talks to the E16 over MIDI (or a
 * simulated E16) with the editor's own client, and reads / writes scene
 * files. The codec, client and simulated device are the editor's E1 block,
 * loaded from compagnon-editor.html, so the two never drift. Pages and
 * knobs are 1-based here, as on the E16. */
import { readFileSync, writeFileSync, existsSync } from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { createRequire } from "node:module";

const here = path.dirname(fileURLToPath(import.meta.url));
/* The editor page whose codec block this uses: $COMPAGNON_EDITOR, else the
 * copy next to this file (the compagnon-mcp.zip install), else the repo's. */
const EDITORS = [process.env.COMPAGNON_EDITOR, path.join(here, "compagnon-editor.html"),
  path.join(here, "..", "editor", "compagnon-editor.html")].filter(Boolean);
export const EDITOR = EDITORS.find((f) => existsSync(f)) || EDITORS[EDITORS.length - 1];

export function loadE1(file = EDITOR) {
  const html = readFileSync(file, "utf8");
  const m = html.match(/<script id="e1-codec">([\s\S]*?)<\/script>/);
  if (!m) throw new Error(`no e1-codec block in ${file}`);
  const g = {};
  new Function("globalThis", m[1])(g);
  if (!g.E1) throw new Error("the e1-codec block didn't define E1");
  return g.E1;
}

/* The MIDI package is optional: files and the simulated E16 work without it. */
let midiLib, midiErr;
function midi() {
  if (midiLib || midiErr) return midiLib;
  try { midiLib = createRequire(import.meta.url)("@julusian/midi"); }
  catch (e) { midiErr = e; }
  return midiLib;
}

/* ---- names <-> numbers ---- */

const TYPES = ["off", "cc7", "cc14"];
const PUSHES = ["none", "swap", "anchor", "next"];
const SPECIALS = ["none", "snapshot", "random"];
const DISPLAYS = ["0-127", "0-100", "0-1000", "0-9999", "custom", "onoff", "raw"];
const ACCELS = ["div8", "div4", "div2", "acc0", "acc1", "acc2", "acc3", "lsp2", "lsp4", "lsp6", "scene", "fine2", "fine1", "fine3",
  ...Array.from({ length: 15 }, (_, i) => `steps${i + 2}`)];
export const ENUMS = { type: TYPES, push: PUSHES, special: SPECIALS, display: DISPLAYS, accel: ACCELS };

function enumIn(list, v, what) {
  if (Number.isInteger(v) && v >= 0 && v < list.length) return v;
  const i = list.indexOf(String(v).toLowerCase());
  if (i < 0) throw new Error(`${what}: "${v}" isn't one of ${list.join(", ")}`);
  return i;
}
/* Port masks: TRS 1 = 1, TRS 2 = 2, USB = 4. */
function portsOut(m) {
  if (!m) return [];
  return [m & 4 && "usb", m & 1 && "trs1", m & 2 && "trs2"].filter(Boolean);
}
function portsIn(v, what) {
  if (Number.isInteger(v) && v >= 0 && v <= 7) return v;
  const list = Array.isArray(v) ? v : String(v).split(/[+, ]+/).filter(Boolean);
  let m = 0;
  for (const p of list) {
    const b = { usb: 4, trs1: 1, trs2: 2, all: 7 }[String(p).toLowerCase()];
    if (b === undefined) throw new Error(`${what}: "${p}" isn't usb, trs1, trs2 or all`);
    m |= b;
  }
  return m;
}
const hex = (rgb) => "#" + rgb.map((c) => c.toString(16).padStart(2, "0")).join("");
function rgbIn(v) {
  if (Array.isArray(v) && v.length === 3 && v.every((c) => Number.isInteger(c) && c >= 0 && c <= 255)) return v.slice();
  const s = String(v).trim().replace(/^#/, "");
  if (!/^[0-9a-f]{6}$/i.test(s)) throw new Error(`colour: "${v}" isn't #rrggbb or [r, g, b]`);
  return [0, 2, 4].map((i) => parseInt(s.slice(i, i + 2), 16));
}
function ascii(v, max, what) {
  const s = String(v);
  if (!/^[\x20-\x7e]*$/.test(s)) throw new Error(`${what}: printable ASCII only`);
  if (s.length > max) throw new Error(`${what}: "${s}" is longer than ${max} characters`);
  return s;
}
function int(v, lo, hi, what) {
  if (!Number.isInteger(v) || v < lo || v > hi) throw new Error(`${what}: ${v} isn't a whole number ${lo}-${hi}`);
  return v;
}

/* ---- the scene, readable ---- */

export function destView(X, x) {
  const v = { type: TYPES[x.type] };
  if (x.type === X.T_OFF) return v;
  Object.assign(v, {
    channel: x.channel || "page", ports: x.ports ? portsOut(x.ports) : "page",
    cc: x.number, ...(x.type === X.T_CC14 ? { cc2: x.number2 } : {}),
    min: x.min, max: x.max, anchor: x.anchor, display: DISPLAYS[x.display], bipolar: !!(x.dflags & X.DF_BIPOLAR),
  });
  if (x.display === X.DISP_CUSTOM) {
    const f = 10 ** x.dispDec;
    v.custom = { from: x.dispLo / f, to: x.dispHi / f, decimals: x.dispDec, unit: x.unit };
  }
  return v;
}

export function controlView(X, s, c) {
  const k = s.ctls[c];
  const v = { page: Math.floor(c / X.ENC) + 1, knob: (c % X.ENC) + 1, label: k.label };
  if (k.abbr) v.abbr = k.abbr;
  if (k.label2) v.label2 = k.label2;
  Object.assign(v, { colour: hex(k.rgb), special: SPECIALS[k.special], push: PUSHES[k.push], accel: ACCELS[k.accel] });
  if (k.special === X.SP_NONE) {
    v.random = !(k.flags & X.CF_NO_RANDOM);
    v.snapshot = !(k.flags & X.CF_NO_SNAP);
  }
  v.dest1 = destView(X, k.dest[0]);
  v.dest2 = destView(X, k.dest[1]);
  return v;
}

/* One line a knob, for overviews. */
export function controlLine(X, s, c) {
  const k = s.ctls[c], pg = s.pages[Math.floor(c / X.ENC)];
  const d = k.dest.map((x) => {
    if (x.type === X.T_OFF) return null;
    const ch = x.channel || pg.channel;
    return x.type === X.T_CC14 ? `ch${ch} CC${x.number}/${x.number2}` : `ch${ch} CC${x.number}`;
  });
  const sp = k.special ? ` [${SPECIALS[k.special]}]` : "";
  const dests = d[0] || d[1] ? (d[0] || "off") + (d[1] ? " + " + d[1] : "") : "off";
  return `k${(c % X.ENC) + 1} ${k.label}${sp} · ${dests} · ${hex(k.rgb)}`;
}

const SCENE_KEYS = {
  title: "scene title (10 chars)",
  pcChannel: "control channel 1-16 (Program Change = page, CC 102-117 remote), 0 = off",
  txEntry: "auto transmit on entry 0/1", txPage: "auto transmit on page switch 0/1", txPreset: "auto transmit on preset load 0/1",
  accel: "scene encoder mode: div8, div4, div2, acc0, acc1, acc2, acc3, lsp2, lsp4, lsp6, fine1, fine2, fine3 (slow = one value a step, full 14-bit; spun = up to 1/51, 1/25, 1/16 of the range a step), or its number 0-9 / 11-13",
  bcastPorts: "page SysEx F0 7D 01 <page> F7 on page changes: port mask 0-7 (USB 4, TRS1 1, TRS2 2), 0 = off",
  ledLevel: "LED level % 1-100", bgLevel: "unlit LED level % 0-100", ssaver: "screensaver minutes 0-60, 0 = off",
  loopMode: "looper 0 no sync, 1 free sync, 2 fixed sync", loopQuant: "0 bar, 1 beat, 2 phrase",
  loopLen: "loop length in beats 1-64", loopOdub: "overdub 0/1", loopStime: "smoothing 0-100 (x 0.01 s)",
  loopSmode: "seam 0 wrap, 1 tail", bpmX10: "tempo x10, 400-3000",
  stateAsk: "status SysEx (60): 0 on every change, 1 only when a host asks (7E)",
};
export const SCENE_DOC = SCENE_KEYS;

export function settingsView(s) {
  const v = {};
  for (const k of Object.keys(SCENE_KEYS)) v[k] = s[k];
  return v;
}
export const pageView = (X, s, p) => {
  const pg = s.pages[p];
  return { page: p + 1, title: pg.title, channel: pg.channel, ports: portsOut(pg.ports), randomAmount: pg.rndAmt,
    randomGlide: pg.rndGlide / 10 };
};

/* ---- edits ---- */

function setType(X, x, v, e) { /* the editor's setType */
  const old = x.type;
  if (v === old) return;
  const from = X.typeMax(old), to = X.typeMax(v);
  if (old && v && from !== to) {
    for (const k of ["min", "max", "anchor"]) x[k] = Math.round((x[k] * to) / from);
  } else if (!old) {
    x.min = 0; x.max = to; x.anchor = 0; x.display = 0;
    if (!x.number) x.number = e + 1;
  }
  if (!v) for (const k of ["min", "max", "anchor"]) x[k] = Math.min(x[k], 127);
  if (v === X.T_CC14 && old !== X.T_CC14 && x.number + 32 <= 127) x.number2 = x.number + 32;
  if ((x.dflags & X.DF_BIPOLAR) && old !== v) x.anchor = Math.floor((x.min + x.max + 1) / 2);
  x.type = v;
}

function editDest(X, x, f, e, what) {
  if (f.type !== undefined) setType(X, x, enumIn(TYPES, f.type, what + ".type"), e);
  if (f.channel !== undefined) x.channel = f.channel === "page" ? 0 : int(f.channel, 0, 16, what + ".channel");
  if (f.ports !== undefined) x.ports = f.ports === "page" ? 0 : portsIn(f.ports, what + ".ports");
  if (f.cc !== undefined) {
    const paired = x.type === X.T_CC14 && x.number2 === x.number + 32;
    x.number = int(f.cc, 0, 127, what + ".cc");
    if (paired && f.cc2 === undefined && x.number + 32 <= 127) x.number2 = x.number + 32;
  }
  if (f.cc2 !== undefined) x.number2 = int(f.cc2, 0, 127, what + ".cc2");
  const top = X.typeMax(x.type);
  for (const k of ["min", "max", "anchor"]) if (f[k] !== undefined) x[k] = int(f[k], 0, top, `${what}.${k}`);
  if (f.display !== undefined) x.display = enumIn(DISPLAYS, f.display, what + ".display");
  if (f.custom !== undefined) {
    const c = f.custom, dec = c.decimals === undefined ? x.dispDec : int(c.decimals, 0, 3, what + ".custom.decimals");
    const scale = (n, k) => {
      const r = Math.round(Number(n) * 10 ** dec);
      if (!Number.isFinite(r) || r < -32768 || r > 32767) throw new Error(`${what}.custom.${k}: ${n} doesn't fit with ${dec} decimals`);
      return r;
    };
    const lo = c.from !== undefined ? scale(c.from, "from") : x.dispLo, hi = c.to !== undefined ? scale(c.to, "to") : x.dispHi;
    x.dispDec = dec; x.dispLo = lo; x.dispHi = hi;
    if (c.unit !== undefined) x.unit = ascii(c.unit, X.UNIT_LEN, what + ".custom.unit");
    x.display = X.DISP_CUSTOM;
  }
  if (f.bipolar !== undefined) {
    x.dflags = f.bipolar ? x.dflags | X.DF_BIPOLAR : x.dflags & ~X.DF_BIPOLAR;
    if (f.bipolar && f.anchor === undefined) x.anchor = Math.floor((x.min + x.max + 1) / 2);
  }
  if (x.type === X.T_CC14 && x.number === x.number2)
    throw new Error(`${what}: a 14-bit CC needs two different CCs (cc ${x.number}, cc2 ${x.number2})`);
}

export function editControl(X, s, c, f) {
  const k = s.ctls[c], e = c % X.ENC, what = `p${Math.floor(c / X.ENC) + 1} k${e + 1}`;
  if (f.label !== undefined) k.label = ascii(f.label, X.LABEL, what + ".label");
  if (f.abbr !== undefined) k.abbr = ascii(f.abbr, X.ABBR, what + ".abbr");
  if (f.label2 !== undefined) k.label2 = ascii(f.label2, X.LABEL, what + ".label2");
  if (f.colour !== undefined) k.rgb = rgbIn(f.colour);
  if (f.special !== undefined) k.special = enumIn(SPECIALS, f.special, what + ".special");
  if (f.push !== undefined) k.push = enumIn(PUSHES, f.push, what + ".push");
  if (k.special !== X.SP_NONE && (k.push === X.PUSH_SWAP || k.push === X.PUSH_NEXT)) {
    if (f.push !== undefined) throw new Error(`${what}: a special knob can't ${k.push === X.PUSH_SWAP ? "swap dests" : "step"}`);
    k.push = X.PUSH_NONE;
  }
  if (f.accel !== undefined) k.accel = enumIn(ACCELS, f.accel, what + ".accel");
  if (k.special !== X.SP_NONE && k.accel >= X.ACC_STEPS) {
    if (f.accel !== undefined) throw new Error(`${what}: a special knob can't have steps`);
    k.accel = X.ACC_SCENE;
  }
  if (f.random !== undefined) k.flags = f.random ? k.flags & ~X.CF_NO_RANDOM : k.flags | X.CF_NO_RANDOM;
  if (f.snapshot !== undefined) k.flags = f.snapshot ? k.flags & ~X.CF_NO_SNAP : k.flags | X.CF_NO_SNAP;
  if (f.dest1) editDest(X, k.dest[0], f.dest1, e, what + ".dest1");
  if (f.dest2) editDest(X, k.dest[1], f.dest2, e, what + ".dest2");
}

export function editPage(X, s, p, f) {
  const pg = s.pages[p], what = `p${p + 1}`;
  if (f.title !== undefined) pg.title = ascii(f.title, X.LABEL, what + ".title");
  if (f.channel !== undefined) pg.channel = int(f.channel, 1, 16, what + ".channel");
  if (f.ports !== undefined) pg.ports = portsIn(f.ports, what + ".ports");
  if (f.randomAmount !== undefined) pg.rndAmt = int(f.randomAmount, 1, X.RND_AMT_MAX, what + ".randomAmount");
  if (f.randomGlide !== undefined) {
    const t = Math.round(Number(f.randomGlide) * 10);
    pg.rndGlide = int(t, 0, X.RND_GLIDE_MAX, what + ".randomGlide (s x 10)");
  }
}

const SCENE_RANGES = { pcChannel: [0, 16], txEntry: [0, 1], txPage: [0, 1], txPreset: [0, 1], bcastPorts: [0, 7],
  ledLevel: [1, 100], bgLevel: [0, 100], ssaver: [0, 60], loopMode: [0, 2], loopQuant: [0, 2], loopLen: [1, 64],
  loopOdub: [0, 1], loopStime: [0, 100], loopSmode: [0, 1], bpmX10: [400, 3000], stateAsk: [0, 1] };
export function editScene(X, s, f) {
  for (const [k, v] of Object.entries(f)) {
    if (v === undefined) continue;
    if (k === "title") s.title = ascii(v, X.LABEL, "title");
    else if (k === "accel") {
      const i = enumIn(ACCELS, typeof v === "string" && /^\d+$/.test(v) ? Number(v) : v, "accel");
      if (i === X.ACC_SCENE) throw new Error("accel: the scene's mode can't be scene");
      if (i >= X.ACC_STEPS) throw new Error("accel: steps is a knob's mode, not the scene's");
      s.accel = i;
    }
    else if (SCENE_RANGES[k]) s[k] = int(v, ...SCENE_RANGES[k], k);
    else throw new Error(`scene: no setting "${k}" (${Object.keys(SCENE_KEYS).join(", ")})`);
  }
}

/* ---- checks: what clashes on the wire ---- */

/* fourteen: the receiver pairs 14-bit CCs itself (TouchDesigner MIDI In,
 * Controller Format 14-bit), so 7-bit CCs 0-63 and odd pairs get lost. */
export function check(X, s, { fourteen = false } = {}) {
  const uses = new Map(), conflicts = [], links = [], notes = [];
  const lowCC7 = new Map(); /* page -> knobs with a 7-bit CC in 0-63 */
  for (let c = 0; c < X.CTLS; c++) {
    const k = s.ctls[c], p = Math.floor(c / X.ENC), pg = s.pages[p];
    if (k.special !== X.SP_NONE) continue; /* sends nothing */
    k.dest.forEach((x, d) => {
      const ports = x.ports || pg.ports;
      if (x.type === X.T_OFF || !ports) return;
      const ch = x.channel || pg.channel, who = `p${p + 1} k${(c % X.ENC) + 1}` + (k.label.trim() ? ` "${k.label}"` : "") + (d ? " (dest 2)" : "");
      const id = `${x.type}:${ch}:${x.number}:${x.type === X.T_CC14 ? x.number2 : -1}`;
      const add = (cc, role) => {
        const key = `${ch}:${cc}`;
        if (!uses.has(key)) uses.set(key, []);
        uses.get(key).push({ who, id, role, ch, cc, ports });
      };
      if (x.type === X.T_CC14) {
        add(x.number, "MSB"); add(x.number2, "LSB");
        if (fourteen && (x.number > 31 || x.number2 !== x.number + 32))
          notes.push(`${who}: 14-bit CC ${x.number}/${x.number2} isn't a standard pair (MSB 0-31, LSB = MSB + 32): hosts that pair 14-bit CCs themselves (TouchDesigner MIDI In 14-bit) won't read it`);
      } else {
        add(x.number, "7-bit");
        if (fourteen && x.number <= 63) { if (!lowCC7.has(p)) lowCC7.set(p, []); lowCC7.get(p).push(`k${(c % X.ENC) + 1}`); }
      }
      if (s.pcChannel && ch === s.pcChannel) {
        const nums = x.type === X.T_CC14 ? [x.number, x.number2] : [x.number];
        const bad = nums.filter((n) => n === 0 || (n >= 102 && n <= 117));
        if (bad.length)
          conflicts.push(`${who}: CC ${bad.join("/")} on the control channel (${ch}): the E16 reads it as a remote command (CC 0 bank, 102-117), so feedback to this knob is lost`);
      }
    });
  }
  for (const list of uses.values()) {
    if (list.length < 2) continue;
    const ids = new Set(list.map((u) => u.id));
    const at = `ch${list[0].ch} CC${list[0].cc}`;
    const clash = list.some((u) => list.some((w) => w.id !== u.id && (w.ports & u.ports)));
    for (const id of ids) {
      const group = list.filter((u) => u.id === id);
      if (group.length > 1 && group[0].role !== "LSB")
        links.push(`${at}: ${group.map((u) => u.who).join(" = ")} (linked: same message, move together)`);
    }
    if (ids.size > 1 && clash) {
      conflicts.push(`${at}: ${list.map((u) => `${u.who} [${u.role}]`).join(", ")}: different messages on one CC, not linked: each overwrites the other's value at the receiver`);
    }
  }
  for (const [p, ks] of lowCC7)
    notes.push(`p${p + 1}: 7-bit CC 0-63 on ${ks.join(" ")}: a host in 14-bit mode (TouchDesigner MIDI In 14-bit) reads 0-31/32-63 as MSB/LSB pairs and drops a lone one`);
  return { conflicts, links, notes };
}

/* ---- diff: the scene being edited against the E16's (or the file's) ---- */

function flat(o, pre = "", out = {}) {
  if (o && typeof o === "object" && !Array.isArray(o)) {
    for (const [k, v] of Object.entries(o)) flat(v, pre ? `${pre}.${k}` : k, out);
  } else out[pre] = Array.isArray(o) ? JSON.stringify(o) : o;
  return out;
}
export function fullView(X, s) {
  const v = { settings: settingsView(s), pages: {} };
  for (let p = 0; p < X.PAGES; p++) {
    const pv = pageView(X, s, p);
    delete pv.page;
    v.pages[`p${p + 1}`] = pv;
    for (let e = 0; e < X.ENC; e++) {
      const cv = controlView(X, s, p * X.ENC + e);
      delete cv.page; delete cv.knob;
      v.pages[`p${p + 1}`][`k${e + 1}`] = cv;
    }
  }
  return v;
}
export function diff(X, a, b) {
  const fa = flat(fullView(X, a)), fb = flat(fullView(X, b)), out = [];
  for (const k of new Set([...Object.keys(fa), ...Object.keys(fb)]))
    if (fa[k] !== fb[k]) out.push(`${k.replace(/^pages\./, "")}: ${fa[k] === undefined ? "-" : fa[k]} -> ${fb[k] === undefined ? "-" : fb[k]}`);
  return out;
}

/* ---- the session ---- */

const isE16 = (n) => /E16/i.test(n) && !/FW Update/i.test(n);

export class Session {
  constructor(X = loadE1()) {
    this.X = X;
    this.scene = X.defaultScene();
    this.base = null;      /* the E16's scene (blob), as last read or sent */
    this.source = "default scene (nothing read yet)";
    this.client = null;
    this.dev = null;       /* { kind: "midi" | "demo", input, output, close } */
    this.hello = null;
    this.state = null;     /* the E16's last STATE */
    this.undo = [];
    this.link = null;      /* the editor, linked (link.mjs): its scene is this one, and it has the E16 */
    this.linkBlob = null;  /* the scene as the editor last had it */
    this.linkInfo = null;  /* () => the link's state, when the server listens */
    this.lastWhat = "";
  }

  /* -- helpers -- */
  ctl(page, knob) {
    int(page, 1, this.X.PAGES, "page");
    int(knob, 1, this.X.ENC, "knob");
    return (page - 1) * this.X.ENC + (knob - 1);
  }
  edit(what, f) { /* one undo step a call; rolls back if f throws */
    const before = this.X.encode(this.scene);
    try { f(); } catch (e) { this.scene = this.X.decode(before).scene; throw e; }
    if (!same(before, this.X.encode(this.scene))) {
      this.lastWhat = what;
      this.undo.push({ blob: before, what });
      if (this.undo.length > 50) this.undo.shift();
    }
  }
  dirty() { return !this.base || !same(this.X.encode(this.scene), this.base); }
  status() {
    const L = this.link, st = (L && L.status) || {};
    const editor = L ? { linked: L.origin || true, page: st.page, knob: st.knob }
      : this.linkInfo ? `not linked (${this.linkInfo()}): in the editor, Agent (MCP)… → Link this editor` : undefined;
    return {
      editor,
      connected: L ? (st.connected ? `through the editor: ${st.ports}` : "the editor isn't connected to the E16")
        : this.dev ? (this.dev.kind === "demo" ? "simulated E16" : `${this.dev.input} / ${this.dev.output}`) : false,
      device: L ? st.device || null : this.hello ? `${this.hello.name}, protocol ${this.hello.proto}, format ${this.hello.fmt}` : null,
      e16State: L ? st.e16State || null : this.state, scene: this.scene.title, source: this.source,
      unsent: this.base ? this.dirty() : "no E16 scene read yet", undoSteps: this.undo.length,
    };
  }

  /* -- the editor link (link.mjs) -- */
  linked(link) {
    if (this.client) this.disconnect(); /* the editor has the E16 */
    this.link = link;
    this.linkBlob = null;
  }
  editorScene(blob, base) { /* the editor's scene, on linking and on every change there */
    const X = this.X;
    if (blob.length !== X.BLOB_SIZE) throw new Error(`${blob.length} bytes, not ${X.BLOB_SIZE}`);
    const first = !this.linkBlob;
    this.linkBlob = blob;
    if (!same(blob, X.encode(this.scene))) {
      const { scene } = X.decode(blob);
      this.edit(first ? "linked: the editor's scene" : "changed in the editor", () => { this.scene = scene; });
    }
    this.base = base && base.length === X.BLOB_SIZE ? base : null;
    this.source = "the editor";
  }
  syncEditor() { /* after each tool: the agent's edit to the editor */
    if (!this.link) return;
    const blob = this.X.encode(this.scene);
    if (this.linkBlob && same(blob, this.linkBlob)) return;
    this.linkBlob = blob;
    this.link.send({ t: "scene", blob: Buffer.from(blob).toString("base64"), what: this.lastWhat || "edit" });
  }
  need() {
    if (!this.client) throw new Error("not connected: call e16_connect first (demo: true for a simulated E16)");
    return this.client;
  }

  /* -- MIDI -- */
  ports() {
    const m = midi();
    if (!m) return { error: `MIDI unavailable: ${midiErr && midiErr.message}. Run npm install in app/mcp.` };
    const names = (p) => { const n = Array.from({ length: p.getPortCount() }, (_, i) => p.getPortName(i)); p.closePort(); return n; };
    return { inputs: names(new m.Input()), outputs: names(new m.Output()) };
  }

  async connect({ demo = false, input, output } = {}) {
    if (this.link) throw new Error("the editor is linked and has the E16: scene_read, scene_send and e16_* go through it. To connect directly, turn the editor's link off (or close it).");
    this.disconnect();
    const X = this.X, onState = (st) => { this.state = st; };
    if (demo) {
      const sim = X.simDevice(this.base ? X.decode(this.base).scene : X.defaultScene());
      const client = X.makeClient((bytes) => sim.receive(bytes).forEach((r) => setTimeout(() => client.handle(r), 1)), { onState });
      this.client = client;
      this.dev = { kind: "demo", sim, close() {} };
    } else {
      const m = midi();
      if (!m) throw new Error(`MIDI unavailable: ${midiErr && midiErr.message}`);
      const inp = new m.Input(), out = new m.Output();
      const pick = (p, want, kind) => {
        const names = Array.from({ length: p.getPortCount() }, (_, i) => p.getPortName(i));
        let i = -1;
        if (want) i = names.findIndex((n) => n === want);
        if (want && i < 0) i = names.findIndex((n) => n.toLowerCase().includes(String(want).toLowerCase()));
        if (!want) i = names.findIndex((n) => isE16(n) && /Launcher/i.test(n));
        if (!want && i < 0) i = names.findIndex(isE16);
        if (i < 0) throw new Error(`no ${kind} port ${want ? `matching "${want}"` : "with E16 in its name"} (${kind}s: ${names.join(", ") || "none"}). Is the E16 plugged in, with compagnon running?`);
        return { i, name: names[i] };
      };
      let a, b;
      try {
        a = pick(inp, input, "input");
        b = pick(out, output, "output");
        inp.ignoreTypes(false, true, true); /* SysEx in; no clock, no active sensing */
        try { inp.openPort(a.i); } catch (e) { throw busy(a.name, e); }
        try { out.openPort(b.i); } catch (e) { inp.closePort(); throw busy(b.name, e); }
      } catch (e) {
        inp.closePort(); out.closePort();
        throw e;
      }
      const client = X.makeClient((bytes) => out.sendMessage(Array.from(bytes)), { onState });
      inp.on("message", (_dt, msg) => { if (msg[0] === 0xF0) client.handle(Uint8Array.from(msg)); });
      this.client = client;
      this.dev = { kind: "midi", input: a.name, output: b.name, close() { inp.removeAllListeners(); inp.closePort(); out.closePort(); } };
    }
    let hi;
    try { hi = await X.hello(this.client); }
    catch (e) {
      const why = e.code === X.ERR.BAD_CMD ? "compagnon on the E16 is too old for the editor commands: update compagnon.e16app"
        : "no answer: is compagnon running on the E16 (launcher menu)?";
      this.disconnect();
      throw new Error(`HELLO failed (${e.message}): ${why}`);
    }
    if (!X.compatible(hi)) {
      this.disconnect();
      throw new Error(`the E16 runs ${hi.name} protocol ${hi.proto}, scene format ${hi.fmt}; this server knows protocol ${X.PROTO}, format ${X.FMT}: use the editor and app from the same release`);
    }
    this.hello = hi;
    const keep = !!this.base && this.dirty(); /* as the editor: edits not sent yet stay */
    const r = await this.read({ adopt: !keep });
    await X.stateReq(this.client).catch(() => {});
    return { ...r, kept: keep ? "the scene being edited has changes: kept (scene_send puts them on the E16, scene_read discard: true takes the E16's)" : undefined };
  }

  disconnect() {
    if (this.client) this.client.reset("disconnected");
    if (this.dev) this.dev.close();
    this.client = null; this.dev = null; this.hello = null; this.state = null;
  }

  async read({ adopt = true } = {}) {
    if (this.link) { /* the editor reads, adopts, and sends its scene before answering */
      await this.link.request("read");
      return { read: this.scene.title, via: "the editor" };
    }
    const X = this.X, blob = await X.readBlob(this.need());
    const { scene, fixed } = X.decode(blob);
    this.base = X.encode(scene);
    if (adopt) {
      this.edit("read from the E16", () => { this.scene = scene; });
      this.source = "read from the E16";
    }
    return { read: scene.title, adopted: adopt, fixedFields: fixed || undefined };
  }

  async send() {
    if (this.link) {
      this.syncEditor();
      const r = await this.link.request("send");
      return { sent: this.scene.title, result: r.result, via: "the editor" };
    }
    const X = this.X, client = this.need();
    const fixed = X.sanitize(this.scene);
    const blob = X.encode(this.scene);
    const err = await X.writeBlob(client, blob);
    this.base = blob;
    this.source = "sent to the E16";
    const text = err === X.ERR.OK ? "live and saved on the E16"
      : err === X.ERR.BUSY ? "live; the E16 saves it in a moment (flash busy)"
      : "live, but the E16 couldn't save it: lost when you leave compagnon. Send again.";
    return { sent: this.scene.title, result: text, fixedFields: fixed || undefined };
  }

  /* -- plain commands (proto.h): ACK'd, one at a time -- */
  async command(cmd, raw = []) {
    if (this.link) return (await this.link.request("cmd", { cmd, raw })).err;
    const r = await this.need().request(cmd, raw, { packed: false });
    return r.err;
  }
  async page(p) { await this.command(this.X.CMD.PAGE, [int(p, 1, this.X.PAGES, "page") - 1]); return { page: p }; }
  async save() { await this.command(this.X.CMD.SAVE); return { saved: true }; }
  async presetName(slot, name) {
    int(slot, 1, 16, "slot");
    const n = ascii(name, 5, "preset name");
    await this.command(this.X.CMD.PRESET_NAME, [slot - 1, ...[...n].map((ch) => ch.charCodeAt(0))]);
    return { slot, name: n || `P${slot}` };
  }
  async refreshState() {
    if (this.link) {
      const st = await this.link.request("status");
      if (this.link) this.link.status = st;
      return st.e16State;
    }
    await this.X.stateReq(this.need());
    return this.state;
  }

  /* -- files -- */
  open(file) {
    const X = this.X, f = path.resolve(file);
    const bytes = readFileSync(f);
    let scene, info;
    if (/\.oxie16$/i.test(f)) {
      const r = X.fromOxie16(JSON.parse(bytes.toString("utf8")), path.basename(f).replace(/\.[^.]*$/, ""), this.scene.pcChannel);
      scene = r.scene;
      info = { imported: "OXI App scene", notes: r.notes.length ? r.notes : undefined };
    } else {
      const u8 = new Uint8Array(bytes);
      let blob = u8, fmt = X.FMT;
      if (u8.length !== X.BLOB_SIZE) ({ blob, fmt } = X.checkFile(u8));
      const r = X.decode(blob, fmt);
      scene = r.scene;
      info = { format: fmt, fixedFields: r.fixed || undefined };
    }
    this.edit(`open ${path.basename(f)}`, () => { this.scene = scene; });
    this.source = `file ${f}`;
    return { opened: f, scene: scene.title, ...info };
  }
  saveFile(file, overwrite = false) {
    const X = this.X;
    let f = path.resolve(file);
    if (!path.extname(f)) f += ".e16scene";
    if (existsSync(f) && !overwrite) throw new Error(`${f} exists: pass overwrite: true to replace it`);
    X.sanitize(this.scene);
    writeFileSync(f, X.seal(X.encode(this.scene), 0));
    return { saved: f };
  }

  undoLast() {
    const u = this.undo.pop();
    if (!u) throw new Error("nothing to undo");
    this.scene = this.X.decode(u.blob).scene;
    this.lastWhat = "undo: " + u.what;
    return { undone: u.what, left: this.undo.length };
  }
}

function busy(name, e) {
  return new Error(`can't open "${name}" (${e.message}). Another app probably holds it: TouchDesigner, the web editor or a DAW. On Windows a MIDI port has one user at a time unless Windows MIDI Services runs multi-client.`);
}
function same(a, b) {
  if (!a || !b || a.length !== b.length) return false;
  for (let i = 0; i < a.length; i++) if (a[i] !== b[i]) return false;
  return true;
}
