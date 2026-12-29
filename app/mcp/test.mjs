/* compagnon MCP: the session's edits and checks, then the editor link
 * with a fake editor over a real WebSocket (at the session, then through
 * the server over stdio as a client sees it). node test.mjs (run_tests.ps1
 * runs it). */
import { mkdtempSync, rmSync, existsSync } from "node:fs";
import { tmpdir } from "node:os";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { Client } from "@modelcontextprotocol/sdk/client/index.js";
import { StdioClientTransport } from "@modelcontextprotocol/sdk/client/stdio.js";
import { Session, controlView, editControl, editPage, pageView, check, diff } from "./compagnon.mjs";
import { startLink, originOk } from "./link.mjs";

const here = path.dirname(fileURLToPath(import.meta.url));
let checks = 0, fails = 0;
function ok(cond, what) {
  checks++;
  if (!cond) { fails++; console.error("FAIL: " + what); }
}
async function throws(f, re, what) {
  try { await f(); ok(false, what + " (didn't throw)"); }
  catch (e) { ok(re.test(e.message), `${what} (${e.message})`); }
}
const same = (a, b) => a.length === b.length && a.every((v, i) => v === b[i]);

/* ---- the session (no editor: edits, checks, files) ---- */
const S = new Session(), X = S.X;
S.base = X.encode(S.scene); /* as if the editor had read it */
ok(S.dirty() === false && S.status().linked === false, "a session, not linked");

S.edit("t", () => {
  editControl(X, S.scene, S.ctl(1, 1), { label: "pos", colour: "#ff0000", dest1: { type: "cc14", channel: 1, cc: 1 } });
});
let v = controlView(X, S.scene, S.ctl(1, 1));
ok(v.label === "pos" && v.colour === "#ff0000", "label + colour");
ok(v.dest1.type === "cc14" && v.dest1.cc === 1 && v.dest1.cc2 === 33 && v.dest1.max === 16383, "cc14: LSB + 32, range rescaled");
S.edit("t", () => editControl(X, S.scene, S.ctl(1, 1), { dest1: { cc: 5 } }));
ok(controlView(X, S.scene, S.ctl(1, 1)).dest1.cc2 === 37, "a paired LSB follows the MSB");
S.edit("t", () => editControl(X, S.scene, S.ctl(1, 2), { dest1: { display: "custom", custom: { from: -12, to: 12, decimals: 1, unit: "dB" }, bipolar: true } }));
const x2 = S.scene.ctls[1].dest[0];
ok(x2.dispLo === -120 && x2.dispHi === 120 && x2.dispDec === 1 && x2.unit === "dB" && x2.display === X.DISP_CUSTOM, "custom display");
ok((x2.dflags & X.DF_BIPOLAR) && x2.anchor === 64, "bipolar: anchor to the middle");
/* Live dB: the range in dB, kept as CC values */
S.edit("t", () => editControl(X, S.scene, S.ctl(12, 1), { dest1: { type: "cc14", cc: 20, liveDb: { min: -36, max: 0, anchor: -12 } } }));
let v12 = controlView(X, S.scene, S.ctl(12, 1)).dest1;
ok(v12.display === "livedb" && Math.abs(v12.min - 3067) <= 5 && v12.max === 13926 && v12.anchor === 9011, `liveDb -> CC values (${v12.min} ${v12.max} ${v12.anchor})`);
ok(v12.liveDb.min === -36 && v12.liveDb.max === 0 && v12.liveDb.anchor === -12, "liveDb read back");
S.edit("t", () => editControl(X, S.scene, S.ctl(12, 1), { dest1: { liveDb: { min: "-inf" } } }));
v12 = controlView(X, S.scene, S.ctl(12, 1)).dest1;
ok(v12.min === 0 && v12.liveDb.min === "-inf" && v12.max === 13926, "liveDb -inf, the rest kept");
S.edit("t", () => editControl(X, S.scene, S.ctl(12, 1), { dest1: { display: "livedb", min: 6553 } }));
ok(controlView(X, S.scene, S.ctl(12, 1)).dest1.liveDb.min === -18, "min stays a CC value");
for (const bad of [{ max: 7 }, { min: -71 }, { anchor: "loud" }])
  await throws(() => S.edit("bad", () => editControl(X, S.scene, S.ctl(12, 1), { dest1: { liveDb: bad } })), /-70 to 6 dB, or "-inf"/, "liveDb range");
await throws(() => S.edit("bad", () => editControl(X, S.scene, S.ctl(12, 1), { dest1: { liveDb: { min: -10 }, min: 5 } })), /min: once/, "liveDb.min and min");
await throws(() => S.edit("bad", () => editControl(X, S.scene, S.ctl(12, 1), { dest1: { liveDb: {}, custom: { to: 1 } } })), /custom or liveDb/, "liveDb and custom");
await throws(() => S.edit("bad", () => editControl(X, S.scene, S.ctl(12, 1), { dest1: { liveDb: { min: -10 }, display: "raw" } })), /display/, "liveDb and another display");
S.edit("t", () => editControl(X, S.scene, S.ctl(12, 1), { dest1: { type: "cc7", display: "0-127", min: 0, max: 127, anchor: 0 } }));
S.edit("t", () => editControl(X, S.scene, S.ctl(1, 3), { special: "random" }));
ok(controlView(X, S.scene, S.ctl(1, 3)).special === "random" && controlView(X, S.scene, S.ctl(1, 3)).random === undefined, "special knob");
S.edit("t", () => editControl(X, S.scene, S.ctl(1, 4), { random: false, snapshot: true }));
ok(S.scene.ctls[3].flags === X.CF_NO_RANDOM, "members");

/* a bad edit changes nothing */
const before = X.encode(S.scene);
await throws(() => S.edit("bad", () => {
  editControl(X, S.scene, S.ctl(1, 5), { label: "fine" });
  editControl(X, S.scene, S.ctl(1, 6), { colour: "red" });
}), /colour/, "bad colour rejected");
ok(same(before, X.encode(S.scene)), "a failed call rolls back");
await throws(() => S.edit("bad", () => editControl(X, S.scene, S.ctl(1, 5), { label: "much too long" })), /longer/, "label length");
await throws(() => S.edit("bad", () => editControl(X, S.scene, S.ctl(1, 5), { dest1: { type: "cc14", cc: 10, cc2: 10 } })), /two different/, "cc14 same CCs");
await throws(async () => S.ctl(13, 1), /page/, "page range");

/* checks */
S.edit("t", () => {
  editControl(X, S.scene, S.ctl(2, 1), { dest1: { type: "cc7", channel: 1, cc: 5 } });   /* p1 k1's MSB, 7-bit */
  editControl(X, S.scene, S.ctl(5, 13), { dest1: { type: "cc14", channel: 1, cc: 5 } }); /* = p1 k1: linked */
});
let c = check(X, S.scene);
ok(c.conflicts.some((t) => t.startsWith("ch1 CC5:") && t.includes("p2 k1")), "clash: 7-bit on a 14-bit MSB");
ok(c.links.some((t) => t.includes("p1 k1") && t.includes("p5 k13")), "link: same message");
ok(!c.links.some((t) => t.startsWith("ch1 CC37")), "a link is listed once (MSB)");
ok(c.notes.length === 0, "no 14-bit notes unless asked");
S.edit("t", () => {
  S.scene.pcChannel = 16;
  editControl(X, S.scene, S.ctl(3, 2), { dest1: { channel: 16, cc: 108 } });
  editControl(X, S.scene, S.ctl(4, 1), { dest1: { ports: [] } }); /* sends nowhere: never clashes */
  editControl(X, S.scene, S.ctl(4, 2), { dest1: { type: "cc7", channel: 4, cc: 1 } });
});
c = check(X, S.scene, { fourteen: true });
ok(c.conflicts.some((t) => t.includes("p3 k2") && t.includes("remote")), "control-channel clash");
ok(!c.conflicts.some((t) => t.includes("p4 k1 ")), "a dest with no ports sends nothing");
ok(c.notes.some((t) => t.startsWith("p6:")), "14-bit host: 7-bit CCs 0-63 noted");

/* CC push: its own message */
S.edit("t", () => editControl(X, S.scene, S.ctl(7, 1), { push: "cc_toggle" }));
const pk = S.scene.ctls[96];
ok(pk.push === X.PUSH_CC_TOG && pk.pushCc === 20, "cc push: a free CC picked (20 up)");
S.edit("t", () => editControl(X, S.scene, S.ctl(7, 2), { push: "cc_momentary" }));
ok(S.scene.ctls[97].pushCc === 21, "cc push: the next one skips the used CC");
S.edit("t", () => editControl(X, S.scene, S.ctl(7, 1), { pushCc: { cc: 3, channel: 7, ports: ["usb", "trs1"] } }));
const pv = controlView(X, S.scene, S.ctl(7, 1));
ok(pv.push === "cc_toggle" && pv.pushCc.cc === 3 && pv.pushCc.channel === 7 && pv.pushCc.ports.includes("trs1"), "cc push: view");
ok(controlView(X, S.scene, S.ctl(7, 3)).pushCc === undefined, "no pushCc unless the push sends one");
const rt = X.decode(X.encode(S.scene)).scene.ctls[96];
ok(rt.pushCc === 3 && rt.pushCh === 7 && rt.pushPorts === 5 && rt.push === X.PUSH_CC_TOG, "cc push: through the codec");
ok(check(X, S.scene).conflicts.some((t) => t.startsWith("ch7 CC3:") && t.includes("p7 k1") && t.includes("(push)") && t.includes("p7 k3")),
  "cc push: clash with a dest on its CC");
await throws(() => S.edit("bad", () => editControl(X, S.scene, S.ctl(1, 3), { push: "cc_momentary" })), /push CC/, "cc push: not on a special knob");

/* Dest 2's short label */
S.edit("t", () => editControl(X, S.scene, S.ctl(8, 5), { push: "swap", label2: "Second", abbr2: "Sec" }));
ok(controlView(X, S.scene, S.ctl(8, 5)).abbr2 === "Sec" && X.decode(X.encode(S.scene)).scene.ctls[116].abbr2 === "Sec", "abbr2");

/* anchor ramp: the page's, a knob's own */
S.edit("t", () => editPage(X, S.scene, 7, { anchorRamp: 1.5 }));
ok(S.scene.pages[7].ancRamp === 15 && pageView(X, S.scene, 7).anchorRamp === 1.5, "anchor ramp: page");
S.edit("t", () => editControl(X, S.scene, S.ctl(8, 4), { push: "anchor", anchorRamp: 0 }));
ok(S.scene.ctls[115].ancRamp === 1 && controlView(X, S.scene, S.ctl(8, 4)).anchorRamp === 0, "anchor ramp: knob 0 s");
S.edit("t", () => editControl(X, S.scene, S.ctl(8, 4), { anchorRamp: "page" }));
ok(S.scene.ctls[115].ancRamp === 0 && controlView(X, S.scene, S.ctl(8, 4)).anchorRamp === "page", "anchor ramp: knob -> page's");
S.edit("t", () => editControl(X, S.scene, S.ctl(8, 4), { anchorRamp: 2.3 }));
ok(X.decode(X.encode(S.scene)).scene.ctls[115].ancRamp === 24, "anchor ramp: through the codec");
await throws(() => S.edit("bad", () => editControl(X, S.scene, S.ctl(8, 4), { anchorRamp: 9 })), /anchorRamp/, "anchor ramp: 0-5 s");

/* diff, send */
ok(diff(X, X.decode(S.base).scene, S.scene).some((t) => t.startsWith("p1.k1.label: CC1 -> pos")), "diff names the change");
await throws(() => S.send(), /isn't linked/, "send needs the editor");
await throws(() => S.read(), /isn't linked/, "read needs the editor");

/* undo */
const n = S.undo.length, t0 = S.scene.title;
S.edit("title", () => { S.scene.title = "other"; });
ok(S.undo.length === n + 1, "an edit is one undo step");
S.undoLast();
ok(S.scene.title === t0, "undo");
S.edit("nothing", () => {});
ok(S.undo.length === n, "no change, no undo step");

/* files */
const dir = mkdtempSync(path.join(tmpdir(), "compagnon-mcp-"));
try {
  const f = S.saveFile(path.join(dir, "a")).saved;
  ok(f.endsWith(".e16scene") && existsSync(f), "save file (.e16scene added)");
  await throws(async () => S.saveFile(f), /exists/, "no overwrite unless asked");
  const blob = X.encode(S.scene);
  S.edit("t", () => { S.scene = X.defaultScene(); });
  S.open(f);
  ok(same(blob, X.encode(S.scene)), "file round trip");
  const ox = path.resolve(here, "..", "..", "my-scenes", "uroboros.oxie16");
  if (existsSync(ox)) {
    const o = S.open(ox);
    ok(o.imported && S.scene.ctls[0].dest[0].type === X.T_CC14, ".oxie16 import");
  }
} finally { rmSync(dir, { recursive: true, force: true }); }

/* ---- the editor link: a fake editor over a real WebSocket ---- */
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
const until = async (f, what, ms = 3000) => {
  for (let t = 0; t < ms; t += 10) { if (f()) return true; await wait(10); }
  ok(false, what + " (timed out)");
  return false;
};
const b64 = (u8) => Buffer.from(u8).toString("base64"), unb64 = (s) => new Uint8Array(Buffer.from(s, "base64"));
/* what the editor does: sends its scene on link and on change, applies the
 * agent's, and runs read / send / cmd / status on its own (here simulated) E16 */
function fakeEditor(port, X, { title = "editor's", origin } = {}) {
  const E = { scene: X.defaultScene(), base: null, got: [], reqs: [], e16: X.defaultScene(), closed: null };
  E.scene.title = title;
  E.e16.title = "on the E16";
  const ws = new WebSocket(`ws://127.0.0.1:${port}`, origin ? { headers: { Origin: origin } } : undefined);
  E.ws = ws;
  const push = () => ws.send(JSON.stringify({ t: "scene", blob: b64(X.encode(E.scene)), base: E.base ? b64(E.base) : null }));
  E.push = push;
  ws.onopen = () => {
    ws.send(JSON.stringify({ t: "hello", app: "compagnon-editor", fmt: X.FMT, proto: X.PROTO }));
    push();
    ws.send(JSON.stringify({ t: "status", status: { connected: true, ports: "sim", page: 2, knob: 5, e16State: { page: 1 } } }));
  };
  ws.onclose = (ev) => { E.closed = ev.code; };
  ws.onmessage = (ev) => {
    const m = JSON.parse(ev.data);
    if (m.t === "scene") { E.got.push(m.what); E.scene = X.decode(unb64(m.blob)).scene; return; }
    if (m.t !== "req") return;
    E.reqs.push(m);
    let result;
    if (m.op === "read") { E.scene = X.clone(E.e16); E.base = X.encode(E.scene); push(); result = { read: E.scene.title }; }
    else if (m.op === "send") { E.e16 = X.clone(E.scene); E.base = X.encode(E.scene); push(); result = { result: "live and saved on the E16" }; }
    else if (m.op === "status") result = { connected: true, ports: "sim", page: 2, knob: 5, e16State: { page: 3 } };
    ws.send(JSON.stringify(result ? { t: "res", id: m.id, ok: true, result } : { t: "res", id: m.id, ok: false, error: "no " + m.op }));
  };
  return E;
}

ok(originOk("https://baronlanteigne.github.io") && originOk("null") && originOk("http://localhost:8716") &&
  originOk("http://127.0.0.1:5500") && originOk(undefined), "link: the editor's origins");
ok(!originOk("https://evil.example") && !originOk("https://baronlanteigne.github.io.evil.example") &&
  !originOk("http://localhost.evil.example") && originOk("https://fork.github.io", ["https://fork.github.io"]), "link: other sites refused");

const L2 = new Session();
const lk = startLink(L2, { port: 0, timeoutMs: 2000 });
await until(() => lk.port(), "link: listening");
ok(L2.status().linked === false && /listening on ws:\/\/127\.0\.0\.1:\d+/.test(L2.status().server), "link: status before an editor links");
const E = fakeEditor(lk.port(), X);
await until(() => L2.link && L2.scene.title === "editor's", "link: the editor's scene");
ok(L2.link.origin === undefined && L2.status().linked === true && L2.undo.length === 0, "link: linked (the editor's scene is no undo step)");
ok(L2.dirty() === true && /hasn't read/.test(L2.status().unsent), "link: the editor hasn't read the E16 yet");
await until(() => L2.link.status, "link: the editor's status");
ok(L2.status().page === 2 && L2.status().knob === 5 && /connected: sim/.test(L2.status().e16), "link: page, knob, the editor's E16");

L2.edit("knobs", () => editControl(X, L2.scene, L2.ctl(1, 1), { label: "agent" }));
L2.syncEditor();
await until(() => E.got.length === 1, "link: the agent's edit reaches the editor");
ok(E.got[0] === "knobs" && E.scene.ctls[0].label === "agent", "link: the editor gets the edit, labelled");
L2.syncEditor();
await wait(30);
ok(E.got.length === 1, "link: no change, nothing sent");

E.scene.ctls[1].label = "user";
E.push();
await until(() => L2.scene.ctls[1].label === "user", "link: the user's edit reaches the agent");
ok(L2.undo[L2.undo.length - 1].what === "changed in the editor", "link: the user's edit is an undo step");
L2.syncEditor();
await wait(30);
ok(E.got.length === 1, "link: the editor's own change isn't echoed");

const rd = await L2.read();
ok(rd.read === "on the E16" && L2.scene.title === "on the E16" && L2.dirty() === false, "link: read through the editor");
L2.edit("title", () => { L2.scene.title = "agentT"; });
const sd = await L2.send();
ok(/saved/.test(sd.result) && E.e16.title === "agentT" && L2.dirty() === false, "link: send through the editor");
ok(E.got.includes("title"), "link: the edit is synced before the send");
ok((await L2.refreshStatus()).e16State.page === 3, "link: E16 state through the editor");

const E2 = fakeEditor(lk.port(), X, { title: "second" });
await until(() => E2.closed !== null, "link: a second editor is turned away");
ok(E2.closed === 4001 && L2.scene.title === "agentT", "link: one editor at a time");
const Ebad = fakeEditor(lk.port(), X, { origin: "https://evil.example" });
await until(() => Ebad.closed !== null, "link: a foreign page is refused");
ok(L2.link && L2.link.origin === undefined, "link: the first editor stays");

E.ws.close();
await until(() => !L2.link, "link: the editor leaves");
ok(L2.status().linked === false, "link: the editor left");
await throws(() => L2.send(), /isn't linked/, "link: no editor: send refused");
const E3 = fakeEditor(lk.port(), X, { title: "third" });
await until(() => L2.link && L2.scene.title === "third", "link: the next editor links");
ok(L2.undo.length === 0, "link: a new editor starts a new undo history");
E3.ws.close();
await until(() => !L2.link, "link: third leaves");
lk.close();

/* ---- the server over stdio, with the fake editor ---- */
const lp = 20000 + Math.floor(Math.random() * 20000);
const client = new Client({ name: "test", version: "0" });
await client.connect(new StdioClientTransport({ command: process.execPath, args: [path.join(here, "server.mjs")], stderr: "ignore",
  env: { ...process.env, COMPAGNON_LINK_PORT: String(lp) } }));
const call = async (name, args = {}) => {
  const res = await client.callTool({ name, arguments: args });
  return res.isError ? { error: res.content[0].text } : JSON.parse(res.content[0].text);
};
const tools = (await client.listTools()).tools.map((t) => t.name);
ok(tools.length === 13 && ["editor_status", "controls_set", "scene_send", "scene_check"].every((t) => tools.includes(t)) &&
  !tools.some((t) => t.startsWith("e16_")), `tools (${tools.length}): the editor's only`);
const st0 = await call("editor_status");
ok(st0.linked === false && /Link this editor/.test(st0.how), "server: not linked, says how");
ok(/isn't linked/.test((await call("controls_set", { items: [{ page: 1, knob: 1, label: "x" }] })).error || ""), "server: edits need the editor");
ok(/isn't linked/.test((await call("scene_get")).error || ""), "server: reads need the editor");
let E4 = null;
for (let i = 0; i < 50 && !(E4 && E4.ws.readyState === 1); i++) { E4 = fakeEditor(lp, X, { title: "srv" }); await wait(50); }
let st4 = null;
for (let i = 0; i < 50; i++) { st4 = await call("editor_status"); if (st4.linked) break; await wait(20); }
ok(st4.linked === true && st4.page === 2 && st4.scene === "srv", "server: linked, the editor's scene and page");
ok((await call("scene_read")).read === "on the E16", "server: Read from E16, through the editor");
ok((await call("scene_get", { page: 1, knob: 1 })).label === "CC1", "server: one knob");
const set = await call("controls_set", { items: [{ page: 1, knob: [1, 2], label: "grain", dest1: { type: "cc14" } }] });
ok(set.changed && set.changed.length === 2 && set.unsent === true, "server: two knobs in one item");
await until(() => E4.got.includes("knobs") && E4.scene.ctls[1].label === "grain", "server: the edit reaches the editor");
ok((await call("controls_set", { items: [{ page: 13, knob: 1, label: "x" }] })).error, "server: schema rejects page 13");
ok(/discard/.test((await call("scene_read")).error || ""), "server: read guards unsent edits");
ok((await call("scene_diff")).changes > 0, "server: diff");
const s4 = await call("scene_send");
ok(/saved/.test(s4.result) && E4.e16.ctls[0].label === "grain", "server: Send to E16, through the editor");
ok((await call("scene_diff")).changes === 0, "server: nothing left to send");
const all = await call("scene_get");
ok(all.pages.length === 12 && all.pages[0].knobs[0].startsWith("k1 grain") && all.editor.linked === true, "server: overview");
ok((await call("scene_set", { settings: { pcChannel: 17 } })).error, "server: setting range");
ok((await call("scene_set", { settings: { txPage: 0 } })).txPage === 0, "server: setting");
ok((await call("scene_set", { settings: { accel: "fine1" } })).accel === 12, "server: scene mode fine1");
ok((await call("scene_set", { settings: { accel: "scene" } })).error, "server: scene mode can't be scene");
const fk = await call("controls_set", { items: [{ page: 1, knob: 3, accel: "fine3" }] });
ok(!fk.error && (await call("scene_get", { page: 1, knob: 3 })).accel === "fine3", "server: knob mode fine3");
ok((await call("scene_set", { settings: { accel: "steps5" } })).error, "server: steps isn't the scene's mode");
const sk = await call("controls_set", { items: [{ page: 1, knob: 3, accel: "steps5", push: "next" }] });
const sk3 = await call("scene_get", { page: 1, knob: 3 });
ok(!sk.error && sk3.accel === "steps5" && sk3.push === "next", "server: knob steps5, push next");
const pc = await call("controls_set", { items: [{ page: 1, knob: 5, push: "cc_momentary", pushCc: { cc: 64, channel: 10, ports: ["usb"] } }] });
const pc5 = await call("scene_get", { page: 1, knob: 5 });
ok(!pc.error && pc5.push === "cc_momentary" && pc5.pushCc.cc === 64 && pc5.pushCc.channel === 10, "server: cc push");
await until(() => E4.scene.ctls[4].push === X.PUSH_CC_MOM && E4.scene.ctls[4].pushCc === 64 && E4.scene.ctls[4].pushCh === 10, "server: cc push in the editor");
await until(() => E4.scene.ctls[2].accel === X.ACC_STEPS + 3, "server: steps5 in the editor");
E4.scene.ctls[3].label = "byuser";
E4.push();
await wait(100);
ok((await call("scene_get", { page: 1, knob: 4 })).label === "byuser", "server: the user's edit in the editor");
const un = await call("scene_undo");
ok(un.undone === "changed in the editor", "server: undo the user's edit");
await until(() => E4.scene.ctls[3].label !== "byuser", "server: the undo reaches the editor");
E4.ws.close();
await until(() => E4.closed !== null, "server: editor closed");
for (let i = 0; i < 50 && (await call("editor_status")).linked; i++) await wait(20);
ok(/isn't linked/.test((await call("scene_diff")).error || ""), "server: the editor left: tools say so");
await client.close();

console.log(`mcp: ${checks} checks, ${fails} failed`);
process.exitCode = fails ? 1 : 0; /* no process.exit: closing WebSockets would assert in libuv on Windows */
