// Holds the web editor's codec (editor/compagnon-editor.html, <script id="e1-codec">)
// to the C core: blobs byte for byte, sanitizing, files, packing, the
// .oxie16 import against tools/oxie16_to_c.py's output, and the JS client
// talking to the C editor end (blobdump device) and to the JS simulator.
//
//   node editor_codec_test.mjs <blobdump.exe> <dir blobdump dump wrote>
import { readFileSync } from "node:fs";
import { spawn } from "node:child_process";
import { createInterface } from "node:readline";
import vm from "node:vm";
import path from "node:path";
import { fileURLToPath } from "node:url";

const here = path.dirname(fileURLToPath(import.meta.url));
const app = path.resolve(here, "..");
const [exe, dir] = process.argv.slice(2);
if (!exe || !dir) {
  console.error("usage: node editor_codec_test.mjs <blobdump.exe> <dump dir>");
  process.exit(2);
}

const html = readFileSync(path.join(app, "editor", "compagnon-editor.html"), "utf8");
const block = html.match(/<script id="e1-codec">([\s\S]*?)<\/script>/);
if (!block) throw new Error("no e1-codec block in editor/compagnon-editor.html");
const ctx = vm.createContext({ setTimeout, clearTimeout, console });
vm.runInContext(block[1], ctx, { filename: "e1-codec" });
const X = ctx.E1;

let checks = 0, fails = 0;
function check(ok, what) {
  checks++;
  if (!ok) { fails++; console.log("FAIL " + what); }
}
const firstDiff = (a, b) => {
  const n = Math.min(a.length, b.length);
  for (let i = 0; i < n; i++) if (a[i] !== b[i]) return i;
  return a.length === b.length ? -1 : n;
};
function same(a, b, what) {
  const d = firstDiff(a, b);
  check(d < 0, what + (d < 0 ? "" : ` (first difference at byte ${d}: ${a[d]} vs ${b[d]})`));
}
const rd = (n) => new Uint8Array(readFileSync(path.join(dir, n)));

// ---- formats ----
const ub = rd("uroboros.blob");
check(X.BLOB_SIZE === 16544 && X.CHUNKS === 130 && X.FMT === 6 && X.ABBR === 5 && X.V2_SIZE === 12512 && X.V5_SIZE === 15584, "sizes");
/* a format 6 blob as formats 3-5 had it: 80-byte controls (no Dest 2 short label) */
const toV5 = (b) => {
  const o = new Uint8Array(X.V5_SIZE);
  o.set(b.subarray(0, 224));
  for (let c = 0; c < X.CTLS; c++) o.set(b.subarray(224 + c * 85, 224 + c * 85 + 80), 224 + c * 80);
  return o;
};
same(X.encode(X.defaultScene()), rd("default.blob"), "default scene");
const u = X.decode(ub);
check(u.fixed === 0, "uroboros decodes clean");
same(X.encode(u.scene), ub, "uroboros decode -> encode");
const v1 = X.decode(rd("uroboros.v1.blob"), 1);
check(v1.fixed === 0, "format 1 decodes clean");
/* formats 1-2 have no looper bytes: they read as defaults (smoothing off); uroboros has 0.25 s */
const oldLoop = (r) => {
  const s = r.scene;
  check(s.loopLen === 16 && s.bpmX10 === 1200 && s.loopStime === 0 && s.loopMode === 0, "old format: looper defaults");
  s.loopStime = u.scene.loopStime;
  return s;
};
same(X.encode(oldLoop(v1)), ub, "format 1 -> format 6 == C's");
const v2 = X.decode(rd("uroboros.v2.blob"), 2);
check(v2.fixed === 0, "format 2 decodes clean");
same(X.encode(oldLoop(v2)), ub, "format 2 -> format 6 == C's");
const v2old = X.decode(rd("uroboros.v2old.blob"), 2);
same(X.encode(oldLoop(v2old)), ub, "format 2 as the old import made it: pairs + anchors fixed");
const k16 = u.scene.ctls[15].dest[0];
check(k16.type === X.T_CC14 && k16.number === 16 && k16.number2 === 48, `uroboros P1 K16 MSB 16 / LSB 48 (${k16.number}/${k16.number2})`);
check(u.scene.ctls.every((k) => k.dest.every((x) => !(x.dflags & X.DF_BIPOLAR) || x.anchor !== x.min)),
  "bipolar anchors off the bottom");
check(u.scene.ctls.some((k) => k.dest.some((x) => x.dflags & X.DF_BIPOLAR)), "uroboros has bipolar dests");
check((() => { try { X.decode(ub, 1); return false; } catch { return true; } })(), "format 6 blob as format 1 refused");
check((() => { try { X.decode(ub, 2); return false; } catch { return true; } })(), "format 6 blob as format 2 refused");

// ---- formats 4-5: phase 6 (spec/phase6.md), short labels ----
const p6 = X.clone(u.scene);
p6.ssaver = 25;
Object.assign(p6.pages[0], { rndAmt: 150, rndGlide: 12 });
Object.assign(p6.pages[11], { rndAmt: 1, rndGlide: X.RND_GLIDE_MAX });
Object.assign(p6.ctls[14], { special: X.SP_SNAP, push: X.PUSH_NONE });
Object.assign(p6.ctls[15], { special: X.SP_RAND, push: X.PUSH_NONE });
p6.ctls[2].flags = X.CF_NO_SNAP;
p6.ctls[3].flags = X.CF_NO_RANDOM | X.CF_NO_SNAP;
p6.ctls[191].flags = X.CF_NO_RANDOM;
p6.ctls[0].abbr = "cut";
p6.ctls[1].abbr = "ABCDE";
Object.assign(p6.ctls[4], { push: X.PUSH_CC_TOG, pushCc: 64, pushCh: 10, pushPorts: 5 });
Object.assign(p6.ctls[5], { push: X.PUSH_CC_MOM, pushCc: 127, pushCh: 16, pushPorts: 0 });
p6.pages[2].ancRamp = 7;
p6.pages[11].ancRamp = X.RAMP_MAX;
Object.assign(p6.ctls[6], { push: X.PUSH_ANCHOR, ancRamp: 1 });
Object.assign(p6.ctls[7], { push: X.PUSH_ANCHOR, ancRamp: X.RAMP_MAX + 1 });
Object.assign(p6.ctls[9], { push: X.PUSH_SWAP, label2: "second", abbr2: "Sec" });
p6.ctls[10].abbr2 = "VWXYZ";
check(X.sanitize(p6) === 0, "phase 6 scene clean");
const p6b = rd("phase6.blob");
same(X.encode(p6), p6b, "phase 6 fields == C's");
const p6d = X.decode(p6b);
check(p6d.fixed === 0, "phase 6 blob decodes clean");
same(X.encode(p6d.scene), p6b, "phase 6 decode -> encode");
check(p6d.scene.ctls[0].abbr === "cut" && p6d.scene.ctls[1].abbr === "ABCDE" && p6d.scene.ctls[2].abbr === "", "short labels");
check(p6d.scene.pages[2].ancRamp === 7 && p6d.scene.ctls[6].ancRamp === 1 && p6d.scene.ctls[7].ancRamp === X.RAMP_MAX + 1 &&
  p6d.scene.ctls[8].ancRamp === 0, "anchor ramps");
check(p6d.scene.ctls[9].abbr2 === "Sec" && p6d.scene.ctls[10].abbr2 === "VWXYZ" && p6d.scene.ctls[11].abbr2 === "", "Dest 2 short labels");
/* format 5: 80-byte controls, no Dest 2 short labels */
const v5 = X.decode(toV5(p6b), 5);
check(v5.fixed === 0 && v5.scene.ctls.every((k) => k.abbr2 === "") && v5.scene.ctls[0].abbr === "cut", "format 5: no Dest 2 short labels");
v5.scene.ctls[9].abbr2 = "Sec";
v5.scene.ctls[10].abbr2 = "VWXYZ";
same(X.encode(v5.scene), p6b, "format 5 -> format 6: the rest the same");
check((() => { try { X.decode(p6b, 5); return false; } catch { return true; } })(), "format 6 blob as format 5 refused");
/* format 4: the same bytes without short labels (75-79 were reserved) */
const v4 = X.decode(toV5(p6b), 4);
check(v4.fixed === 0 && v4.scene.ctls.every((k) => k.abbr === "" && k.abbr2 === ""), "format 4: no short labels");
v4.scene.ctls[0].abbr = "cut";
v4.scene.ctls[1].abbr = "ABCDE";
v4.scene.ctls[9].abbr2 = "Sec";
v4.scene.ctls[10].abbr2 = "VWXYZ";
same(X.encode(v4.scene), p6b, "format 4 -> format 6: the rest the same");
const ab = X.clone(u.scene);
ab.ctls[0].abbr = "aébcdefg"; /* a non-ASCII char, too long */
check(X.sanitize(ab) > 0 && ab.ctls[0].abbr === "a?bcd", `short label sanitized (${ab.ctls[0].abbr})`);
/* format 3: phase 6's bytes unused (0), its "in Random" flag bit never used: all in */
const OFF_PAGES = 32, OFF_CTLS = 224;
const v3b = toV5(ub);
v3b[27] = 0;
for (let p = 0; p < X.PAGES; p++) v3b[OFF_PAGES + p * 16 + 12] = v3b[OFF_PAGES + p * 16 + 13] = 0;
for (let c = 0; c < X.CTLS; c++) v3b[OFF_CTLS + c * 80 + 74] = 0;
v3b[OFF_CTLS + 5 * 80 + 63] = 1;
const v3 = X.decode(v3b, 3);
check(v3.fixed === 0 && v3.scene.ssaver === X.SSAVER_DEFAULT &&
  v3.scene.pages.every((pg) => pg.rndAmt === X.RND_AMT_DEFAULT && pg.rndGlide === 0) &&
  v3.scene.ctls.every((k) => k.flags === 0 && k.special === X.SP_NONE), "format 3: phase 6 defaults");
same(X.encode(v3.scene), ub, "format 3 -> format 6 == C's");
const swp = X.clone(u.scene);
Object.assign(swp.ctls[0], { special: X.SP_SNAP, push: X.PUSH_SWAP });
check(X.sanitize(swp) === 1 && swp.ctls[0].push === X.PUSH_NONE, "a special knob can't Swap");
Object.assign(swp.ctls[1], { special: X.SP_RAND, push: X.PUSH_NEXT });
check(X.sanitize(swp) === 1 && swp.ctls[1].push === X.PUSH_NONE, "a special knob can't step");
swp.accel = X.ACC_STEPS;
{ const n = X.sanitize(swp); check(n === 1 && swp.accel === 3 /* Acc0 */, `Steps isn't the scene's mode (${n}, ${swp.accel})`); }
swp.ctls[2].accel = X.ACC_STEPS + X.STEPS_MAX - 2;
check(X.sanitize(swp) === 0, "Steps 16 is a knob's mode");

const ox = JSON.parse(readFileSync(path.resolve(app, "..", "my-scenes", "uroboros.oxie16"), "utf8"));
const imp = X.fromOxie16(ox, "uroboros", 16);
check(X.sanitize(imp.scene) === 0, "oxie16 import needs no fixing");
same(X.encode(imp.scene), ub, "oxie16 import == oxie16_to_c.py + C");
check(imp.notes.some((n) => /Navigation/.test(n)), "import notes the dropped Navigation pushes");
const beep = X.fromOxie16(JSON.parse(readFileSync(path.resolve(app, "..", "my-scenes", "beep.oxie16"), "utf8")), "beep", 16).scene;
check(beep.ctls[0].label === "cutoff" && beep.ctls[0].abbr === "cut" && beep.ctls[1].abbr === "res" && beep.ctls[2].abbr === "",
  `oxie16 abbr -> short label when it differs (${beep.ctls.slice(0, 3).map((k) => k.label + "/" + k.abbr)})`);

const messy = X.decode(rd("messy.blob"));
check(messy.fixed > 0, "messy blob gets fixed");
const m18 = messy.scene.ctls[18], m19 = messy.scene.ctls[19];
check(m18.pushCc === 0 && m18.pushCh === 0 && m18.pushPorts === 0 && m19.push === X.PUSH_NONE && messy.scene.ctls[7].push === X.PUSH_NONE,
  "messy CC push fields fixed");
same(X.encode(messy.scene), rd("messy.fixed.blob"), "sanitize == C's");

const uf = rd("uroboros.e16scene");
same(X.seal(ub, 5), uf, "file seal");
const cf = X.checkFile(uf);
check(cf.seq === 5 && cf.fmt === X.FMT, "file header");
same(cf.blob, ub, "file blob");
const broken = uf.slice();
broken[700] ^= 4;
check((() => { try { X.checkFile(broken); return false; } catch (e) { return /CRC/.test(e.message); } })(), "damaged file refused");
check((() => { try { X.checkFile(uf.subarray(0, 9000)); return false; } catch { return true; } })(), "short file refused");
check((() => { try { X.decode(ub, 7); return false; } catch { return true; } })(), "unknown format refused");

check(X.crc32(new TextEncoder().encode("123456789")) === 0xCBF43926, "crc32 check value");
const raw = Uint8Array.from({ length: 256 }, (_, i) => i);
same(X.pack7(raw), rd("pack7.bin"), "pack7 == C");
same(X.unpack7(X.pack7(raw)), raw, "unpack7(pack7)");
for (let n = 0; n < 40; n++) {
  const r = Array.from({ length: n }, (_, i) => (i * 73 + n) & 255);
  const p = X.pack7(r);
  check(p.length === n + Math.ceil(n / 7) && p.every((v) => v < 128), `pack7 length ${n}`);
  same(X.unpack7(p), r, `round trip ${n}`);
}
check(X.unpack7([1]) === null && X.unpack7([0x80, 1]) === null, "unpack7 rejects junk");
const lab = X.defaultScene();
lab.title = "héllo\u0001 world, long";
X.sanitize(lab);
check(lab.title === "h?llo? wor", "label sanitize: " + lab.title);

// ---- value text, against e1_value_text() ----
let vbad = 0, vn = 0;
for (const line of readFileSync(path.join(dir, "values.txt"), "utf8").split(/\r?\n/)) {
  if (!line) continue;
  const [head, pos, want] = line.split("|");
  const f = head.split(" ");
  const [display, dflags, dispDec, dispLo, dispHi, min, max] = f.slice(0, 7).map(Number);
  const x = { type: X.T_CC14, display, dflags, dispDec, dispLo, dispHi, min, max, unit: f.slice(7).join(" ") };
  const got = X.valueText(x, Number(pos));
  vn++;
  if (got !== want && vbad++ < 5) console.log(`  value text ${line}: JS ${got}`);
}
check(vn > 300 && vbad === 0, `value text == C's (${vn} cases, ${vbad} differ)`);

// ---- Live dB, against e1_livedb() / e1_livedb_out() ----
{
  let n = 0, bad = 0;
  for (const line of readFileSync(path.join(dir, "livedb.txt"), "utf8").split(/\r?\n/)) {
    if (!line) continue;
    const [k, ...r] = line.split(" "), [type, a, want] = r.map(Number);
    const got = k === "d" ? X.liveDb(type, a) : X.liveDbOut(type, a);
    n++;
    if (got !== want && bad++ < 5) console.log(`  live dB ${line}: JS ${got}`);
  }
  check(n === 128 + 16384 + 2 * 801 && bad === 0, `Live dB == C's (${n} cases, ${bad} differ)`);
  check(X.liveDbText(X.T_CC14, 0) === "-inf" && X.liveDbText(X.T_CC14, 13926) === "0.0dB", "Live dB text");
  const p = X.liveDbParse;
  check(p("-36") === -360 && p(" -13.26 dB") === -133 && p("0") === 0 && p("+6dB") === 60 && p("99") === 60, "dB typed");
  check(p("-inf") === -700 && p("-INF dB") === -700 && p("\u2212inf") === -700 && p("\u221236") === -360 && p("-80") === -700, "-inf typed");
  check(p("") === null && p("abc") === null && p("inf") === null && p("-") === null, "not a dB value");
}

// ---- pasting knobs (editor only): copied positions + selection -> [to, which copied one] ----
{
  const spots = (from, to) => X.pasteSpots(from.map((n) => n - 1), to.map((n) => n - 1)).map(([e, i]) => `${from[i]}>${e + 1}`).join(" ");
  const eq = (from, to, want, what) => { const got = spots(from, to); check(got === want, `paste ${what}: ${got}`); };
  eq([3], [5], "3>5", "one onto one");
  eq([3], [1, 2, 9], "3>1 3>2 3>9", "one onto all selected");
  eq([1, 2, 3], [1, 2, 3], "1>1 2>2 3>3", "the same positions (another page)");
  eq([1, 5, 9, 13], [1, 2, 3, 4], "1>1 5>2 9>3 13>4", "a column onto a row, in reading order");
  eq([1, 2], [5, 6, 7, 8, 9], "1>5 2>6 1>7 2>8 1>9", "fewer copied than selected: repeats");
  eq([1, 2, 3, 4], [9, 10], "1>9 2>10", "only the selected ones change");
  eq([1, 2, 3, 4, 5, 6, 7, 8], [9], "1>9 2>10 3>11 4>12 5>13 6>14 7>15 8>16", "a run onto one: goes on from there");
  eq([3, 4, 5, 6], [7], "3>7 4>8 5>9 6>10", "a run wraps rows");
  eq([1, 2, 3, 4], [15], "1>15 2>16", "a run stops at knob 16");
  eq([1, 5, 9, 13], [2], "1>2 5>6 9>10 13>14", "a column onto one: the next column");
  eq([1, 2, 5, 6], [3], "1>3 2>4 5>7 6>8", "a block keeps its shape");
  eq([1, 2, 5, 6], [4], "1>4 5>8", "a block past the right edge is cut, not wrapped");
  eq([3, 6], [9], "3>9", "a shape past the left edge is cut");
  eq([1, 2, 5, 6], [13], "1>13 2>14", "a block past the bottom is cut");
}

// ---- colour schemes (editor only) ----
{
  const eq = (a, b) => JSON.stringify(a) === JSON.stringify(b);
  const near = (a, b) => a.every((v, i) => Math.abs(v - b[i]) <= 1);
  const all = Array.from({ length: 16 }, (_, i) => i);
  const base = { mode: 0, a: "#ff0000", b: "#0000ff", long: 0, base: "#ff0000", harmony: 0, lib: 0, blend: 1, spread: 0, reverse: 0, boost: 0 };
  const run = (o, es = all, rot = 0) => X.scheme({ ...base, ...o }, es, rot);
  const hue = (c) => Math.round(X.rgbHsv(c)[0]);

  check(eq(X.ledRgb([255, 0, 0]), [255, 0, 0]) && X.ledRgb([0, 0, 0]) === null, "ledRgb: red stays, black is off");
  check(eq(X.ledRgb([200, 100, 0]), X.ledRgb([250, 125, 0])), "ledRgb: brightness above 75 % doesn't count");
  check(Math.max(...X.ledRgb([46, 52, 64])) < 100 && Math.max(...X.ledRgb([96, 96, 96])) < 160 &&
        Math.max(...X.ledRgb([96, 96, 96])) > Math.max(...X.ledRgb([48, 48, 48])), "ledRgb: dark colours dim with their value");
  check(X.LED_PALETTE.every((p) => { const c = X.hexRgb(p); return near(X.hsvRgb(...X.rgbHsv(c)), c); }), "hsv round trip");

  let c = run({});
  check(eq(c[0], [255, 0, 0]) && eq(c[15], [0, 0, 255]), "gradient: the ends are From and To");
  check(eq(run({}, [0, 1, 2])[1], [255, 0, 255]), "gradient red -> blue, short way: magenta between");
  check(eq(run({ long: 1 }, [0, 1, 2])[1], [0, 255, 0]), "gradient red -> blue, long way: green between");
  check(eq(run({ long: 1 }, [0, 5, 10, 15]).map(hue), [0, 80, 160, 240]), "gradient over a partial selection: even steps");
  check(eq(run({ b: "#ff0000", long: 1 }, [0, 1, 2, 3, 4]).map(hue), [0, 90, 180, 270, 0]), "red -> red the long way: the wheel");
  check(run({ a: "#ffffff" }).every((x) => x[0] === x[1]), "gradient from white keeps blue's hue");
  check(eq(run({ reverse: 1 })[0], c[15]) && eq(run({ reverse: 1 })[15], c[0]), "reverse");

  c = run({ spread: 2 });
  check(all.every((e) => eq(c[e], c[e % 4])) && new Set(c.map(String)).size === 4, "across: one colour per column");
  c = run({ spread: 3 });
  check(all.every((e) => eq(c[e], c[(e >> 2) * 4])) && new Set(c.map(String)).size === 4, "down: one colour per row");
  check(new Set(run({ spread: 4 }).map(String)).size === 7, "diagonal: 7 colours");
  c = run({ spread: 1 });
  check(eq(c[0], [255, 0, 0]) && eq(c[15], [0, 0, 255]) && !eq(c[1], c[4]), "column by column: ends stay");
  check(hue(run({ spread: 1 }, [0, 4, 1])[1]) === hue(run({}, [0, 1, 2])[1]), "column by column: knob 5 comes second");

  c = run({ mode: 1, blend: 0 }, [0, 1, 2, 3]);
  check(eq(c, [[255, 0, 0], [0, 255, 255], [255, 0, 0], [0, 255, 255]]), "complementary: repeats");
  check(X.HARMONY.every(([, d], i) => new Set(run({ mode: 1, blend: 0, harmony: i }).map(String)).size === d.length), "harmony: colour counts");
  check(eq(run({ mode: 1, blend: 0 }, [0], 120)[0], [0, 255, 0]), "hue rotation");

  check(new Set(X.LIBRARY.map(([n]) => n)).size === X.LIBRARY.length &&
    X.LIBRARY.every(([, b, cs]) => (b === 0 || b === 1) && cs.split(" ").length >= 7 && cs.split(" ").every((x) => /^[0-9a-f]{6}$/.test(x))),
    "palettes: names unique, 7+ hex colours");
  check(X.LIBRARY.every((_, i) => run({ mode: 2, lib: i, boost: 1 }).every((x) => Math.min(...x) === 0 && Math.max(...x) === 255)),
    "boost 100 %: every colour full");
  check(X.LIBRARY.every((_, i) => run({ mode: 2, lib: i, blend: 0 }).every((x) => Math.max(...x) === 255)), "palettes: full brightness");
}

// ---- the protocol, against an E16 ----
async function session(name, transport) {
  const c = X.makeClient(transport.send);
  transport.onReply = (b) => c.handle(b);
  let hi = null;
  for (let t = 0; !hi; t++) { /* the process may still be starting */
    try { hi = await X.hello(c); } catch (e) { if (t >= 10) throw e; }
  }
  check(X.compatible(hi) && hi.name === "compagnon", `${name}: HELLO ${JSON.stringify(hi)}`);
  const blob = await X.readBlob(c);
  same(blob, ub, `${name}: read == uroboros`);

  const s = X.decode(blob).scene;
  s.ctls[17].label = "gravity";
  s.ctls[17].label2 = "anti grav";
  s.pcChannel = 9;
  s.pages[11].title = "end";
  s.ledLevel = 40;
  s.bgLevel = 0;
  s.stateAsk = 1; /* blob byte 28: the C side keeps it */
  s.accel = X.ACC_FINE1; /* Fine1 (12) the scene's, Fine3 (13) a knob's */
  s.ctls[18].accel = X.ACC_FINE3;
  s.ctls[19].accel = X.ACC_STEPS + 3; /* Steps 5, push Next */
  s.ctls[19].push = X.PUSH_NEXT;
  s.ctls[191].dest[1] = { type: X.T_CC14, channel: 3, ports: 5, number: 20, number2: 52, display: X.DISP_CUSTOM,
    dflags: X.DF_BIPOLAR, dispDec: 1, dispLo: -120, dispHi: 60, unit: "dB", min: 16000, max: 100, anchor: 8192 };
  check(X.sanitize(s) === 0, `${name}: edited scene is valid`);
  const nb = X.encode(s);
  let ticks = 0;
  const err = await X.writeBlob(c, nb, () => ticks++);
  check(err === X.ERR.OK && ticks === X.CHUNKS + 1, `${name}: send`);
  same(await X.readBlob(c), nb, `${name}: read back what was sent`);

  const fail = (p) => p.then(() => -1, (e) => e.code);
  check(await fail(c.request(X.CMD.COMMIT)) === X.ERR.NOT_STAGED, `${name}: COMMIT unstaged`);
  check(await fail(c.request(X.CMD.WRITE, [5, 0, ...new Array(128).fill(1)])) === X.ERR.BAD_ARG, `${name}: misaligned WRITE`);
  check(await fail(c.request(X.CMD.READ, [0x80, 0x40, 128])) === X.ERR.BAD_ARG, `${name}: READ past the end`);
  // a partial transfer is not committed
  await c.request(X.CMD.WRITE, [0, 0, ...X.encode(X.defaultScene()).subarray(0, 128)]);
  check(await fail(c.request(X.CMD.COMMIT)) === X.ERR.NOT_STAGED, `${name}: partial transfer refused`);
  same(await X.readBlob(c), nb, `${name}: scene untouched by the partial transfer`);
  // every message fits the launcher's SysEx limit
  check(Math.max(...transport.sizes) <= 160, `${name}: largest message ${Math.max(...transport.sizes)} B`);
  c.reset("done");
}

function simTransport() {
  const sim = X.simDevice(X.decode(ub).scene);
  const t = { sizes: [], onReply: null };
  t.send = (b) => { t.sizes.push(b.length); sim.receive(b).forEach((r) => setTimeout(() => t.onReply(r), 0)); };
  return t;
}

function cTransport() {
  const child = spawn(exe, ["device"], { stdio: ["pipe", "pipe", "inherit"] });
  const t = { sizes: [], onReply: null, child };
  createInterface({ input: child.stdout }).on("line", (line) => {
    line = line.trim();
    if (line && line !== "-") t.onReply(Uint8Array.from(line.match(/../g).map((x) => parseInt(x, 16))));
  });
  t.send = (b) => {
    t.sizes.push(b.length);
    child.stdin.write(Buffer.from(b).toString("hex") + "\n");
  };
  return t;
}

// The E16's Edit menu offers the editor's colour swatches: menu.c's table, byte for byte.
{
  const src = readFileSync(path.join(app, "src", "core", "menu.c"), "utf8");
  const body = src.slice(src.indexOf("e1_palette[E1_PALETTE_N][3] = {"), src.indexOf("};", src.indexOf("e1_palette[E1_PALETTE_N]")));
  const c = [...body.matchAll(/\{(\d+), (\d+), (\d+)\}/g)].map((m) => m.slice(1).map((v) => (+v).toString(16).padStart(2, "0")).join(""));
  check(c.length === X.LED_PALETTE.length && c.every((v, i) => v === X.LED_PALETTE[i]), "menu.c's palette == the editor's LED_PALETTE");
}

try {
  await session("sim", simTransport());
  const ct = cTransport();
  try { await session("C", ct); } finally { ct.child.stdin.end(); }
} catch (e) {
  fails++;
  console.log("FAIL session: " + (e.stack || e.message));
}
console.log(`codec: ${checks} checks, ${fails} failed`);
process.exit(fails ? 1 : 0);
