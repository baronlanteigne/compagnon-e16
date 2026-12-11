/* compagnon MCP: the session against the simulated E16, then the server
 * over stdio as a client sees it. node test.mjs (run_tests.ps1 runs it). */
import { mkdtempSync, rmSync, existsSync } from "node:fs";
import { tmpdir } from "node:os";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { Client } from "@modelcontextprotocol/sdk/client/index.js";
import { StdioClientTransport } from "@modelcontextprotocol/sdk/client/stdio.js";
import { Session, controlView, editControl, check, diff } from "./compagnon.mjs";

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
await client.connect(new StdioClientTransport({ command: process.execPath, args: [path.join(here, "server.mjs")], stderr: "ignore" }));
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

console.log(`mcp: ${checks} checks, ${fails} failed`);
process.exit(fails ? 1 : 0);
