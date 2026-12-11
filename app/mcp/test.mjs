/* compagnon MCP: the session against the simulated E16, then the server
 * over stdio as a client sees it. node test.mjs (run_tests.ps1 runs it). */
import { mkdtempSync, rmSync, existsSync } from "node:fs";
import { tmpdir } from "node:os";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { Client } from "@modelcontextprotocol/sdk/client/index.js";
import { StdioClientTransport } from "@modelcontextprotocol/sdk/client/stdio.js";
import { Session, controlView, editControl, check, diff } from "./compagnon.mjs";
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

/* ---- the session ---- */
const S = new Session(), X = S.X;
const r = await S.connect({ demo: true });
ok(S.hello && S.hello.name === "compagnon", "demo HELLO");
ok(r.adopted && S.status().connected === "simulated E16", "demo connect reads the scene");
ok(S.dirty() === false, "nothing to send after a read");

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

/* diff, send */
ok(diff(X, X.decode(S.base).scene, S.scene).some((t) => t.startsWith("p1.k1.label: CC1 -> pos")), "diff names the change");
const sent = await S.send();
ok(/saved/.test(sent.result), "send: live and saved");
ok(same(S.dev.sim.blob(), X.encode(S.scene)), "the E16 has the scene");
ok(!S.dirty() && diff(X, X.decode(S.base).scene, S.scene).length === 0, "nothing left to send");

/* plain commands */
ok((await S.page(3)).page === 3, "page");
await new Promise((res) => setTimeout(res, 20)); /* STATE follows the ACK */
ok(S.state && S.state.page === 2, "STATE after a page change");
ok((await S.presetName(5, "Verse")).name === "Verse", "preset name");
ok((await S.save()).saved, "save");
await throws(() => S.presetName(5, "toolong"), /longer/, "preset name length");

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
S.disconnect();
await throws(() => S.send(), /not connected/, "send needs a connection");

/* ---- the server over stdio ---- */
const client = new Client({ name: "test", version: "0" });
await client.connect(new StdioClientTransport({ command: process.execPath, args: [path.join(here, "server.mjs")], stderr: "ignore",
  env: { ...process.env, COMPAGNON_LINK_PORT: "0" } }));
const call = async (name, args = {}) => {
  const res = await client.callTool({ name, arguments: args });
  const text = res.content[0].text;
  return res.isError ? { error: text } : JSON.parse(text);
};
const tools = (await client.listTools()).tools.map((t) => t.name);
ok(tools.length === 19 && ["e16_connect", "controls_set", "scene_send", "scene_check"].every((t) => tools.includes(t)), `tools (${tools.length})`);
ok((await call("e16_connect", { demo: true })).status.connected === "simulated E16", "server: demo connect");
ok((await call("scene_get", { page: 1, knob: 1 })).label === "CC1", "server: one knob");
const set = await call("controls_set", { items: [{ page: 1, knob: [1, 2], label: "grain", dest1: { type: "cc14" } }] });
ok(set.changed && set.changed.length === 2 && set.unsent === true, "server: two knobs in one item");
ok((await call("controls_set", { items: [{ page: 13, knob: 1, label: "x" }] })).error, "server: schema rejects page 13");
ok(/discard/.test((await call("scene_read")).error || ""), "server: read guards unsent edits");
ok((await call("scene_diff")).changes > 0, "server: diff");
ok(/saved/.test((await call("scene_send")).result), "server: send");
ok((await call("scene_diff")).changes === 0, "server: nothing left to send");
const all = await call("scene_get");
ok(all.pages.length === 12 && all.pages[0].knobs[0].startsWith("k1 grain"), "server: overview");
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
await client.close();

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
    else if (m.op === "cmd") result = { err: 0 };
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
ok(/not linked .*listening on ws:\/\/127\.0\.0\.1:\d+/.test(L2.status().editor), "link: status before an editor links");
const E = fakeEditor(lk.port(), X);
await until(() => L2.link && L2.scene.title === "editor's", "link: the editor's scene");
ok(L2.link.origin === undefined && L2.status().editor.linked === true, "link: linked");
ok(L2.dirty() === true && L2.status().unsent === "no E16 scene read yet", "link: the editor hasn't read the E16 yet");
await until(() => L2.link.status, "link: the editor's status");
ok(L2.status().editor.page === 2 && L2.status().editor.knob === 5 && /through the editor: sim/.test(L2.status().connected), "link: page, knob, E16 via the editor");
await throws(() => L2.connect({ demo: true }), /editor is linked/, "link: no direct connect while linked");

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
ok(rd.via === "the editor" && L2.scene.title === "on the E16" && L2.dirty() === false, "link: read through the editor");
L2.edit("title", () => { L2.scene.title = "agentT"; });
const sd = await L2.send();
ok(sd.via === "the editor" && /saved/.test(sd.result) && E.e16.title === "agentT" && L2.dirty() === false, "link: send through the editor");
ok(E.got.includes("title"), "link: the edit is synced before the send");
await L2.page(4);
const pr = E.reqs.find((m) => m.op === "cmd");
ok(pr && pr.args.cmd === X.CMD.PAGE && pr.args.raw[0] === 3, "link: page command through the editor");
ok((await L2.refreshState()).page === 3, "link: E16 state through the editor");

const E2 = fakeEditor(lk.port(), X, { title: "second" });
await until(() => E2.closed !== null, "link: a second editor is turned away");
ok(E2.closed === 4001 && L2.scene.title === "agentT", "link: one editor at a time");
const Ebad = fakeEditor(lk.port(), X, { origin: "https://evil.example" });
await until(() => Ebad.closed !== null, "link: a foreign page is refused");
ok(L2.link && L2.link.origin === undefined, "link: the first editor stays");

E.ws.close();
await until(() => !L2.link, "link: the editor leaves");
ok(/not linked/.test(L2.status().editor) && L2.scene.title === "agentT", "link: the scene stays after the editor leaves");
await throws(() => L2.send(), /not connected/, "link: no editor, no E16: send refused");
const E3 = fakeEditor(lk.port(), X, { title: "third" });
await until(() => L2.link && L2.scene.title === "third", "link: the next editor links");
E3.ws.close();
await until(() => !L2.link, "link: third leaves");
lk.close();

/* the server process: tools reach a linked editor */
const lp = 20000 + Math.floor(Math.random() * 20000);
const c2 = new Client({ name: "test", version: "0" });
await c2.connect(new StdioClientTransport({ command: process.execPath, args: [path.join(here, "server.mjs")], stderr: "ignore",
  env: { ...process.env, COMPAGNON_LINK_PORT: String(lp) } }));
const call2 = async (name, args = {}) => {
  const res = await c2.callTool({ name, arguments: args });
  return res.isError ? { error: res.content[0].text } : JSON.parse(res.content[0].text);
};
ok(/not linked/.test((await call2("e16_status")).editor), "server link: not linked yet");
let E4 = null;
for (let i = 0; i < 50 && !(E4 && E4.ws.readyState === 1); i++) { E4 = fakeEditor(lp, X, { title: "srv" }); await wait(50); }
let st4 = null;
for (let i = 0; i < 50; i++) { st4 = await call2("e16_status"); if (st4.editor && st4.editor.linked) break; await wait(20); }
ok(st4.editor.linked === true && st4.editor.page === 2 && st4.scene === "srv", "server link: linked, the editor's scene and page");
await call2("controls_set", { items: [{ page: 1, knob: 1, label: "via mcp" }] });
await until(() => E4.got.includes("knobs"), "server link: a tool's edit reaches the editor");
ok(E4.scene.ctls[0].label === "via mcp", "server link: the editor has it");
const s4 = await call2("scene_send");
ok(s4.via === "the editor" && E4.reqs.some((m) => m.op === "send") && E4.e16.ctls[0].label === "via mcp", "server link: send through the editor");
ok(/editor is linked/.test((await call2("e16_connect", { demo: true })).error || ""), "server link: e16_connect refused while linked");
E4.ws.close();
await until(() => E4.closed !== null, "server link: editor closed");
await c2.close();

console.log(`mcp: ${checks} checks, ${fails} failed`);
process.exitCode = fails ? 1 : 0; /* no process.exit: closing WebSockets would assert in libuv on Windows */
