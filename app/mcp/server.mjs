#!/usr/bin/env node
/* compagnon MCP server (stdio): an agent edits the scene open in the
 * compagnon editor, linked over a local WebSocket (link.mjs). Every tool
 * but editor_status needs the editor linked. Logic: compagnon.mjs. */
import { McpServer } from "@modelcontextprotocol/sdk/server/mcp.js";
import { StdioServerTransport } from "@modelcontextprotocol/sdk/server/stdio.js";
import { z } from "zod";
import {
  Session, ENUMS, SCENE_DOC, settingsView, pageView, controlView, controlLine, editControl, editPage, editScene, check, diff,
} from "./compagnon.mjs";
import { startLink, LINK_PORT } from "./link.mjs";

const S = new Session();
const X = S.X;
const server = new McpServer({ name: "compagnon", version: "0.3.0" }, {
  instructions: "These tools edit the scene open in the compagnon editor (a web page). The user turns the link on in the editor: " +
    "Agent (MCP)… → Link this editor. Edits show there as they happen (the user can undo them with Ctrl+Z), and the user's " +
    "edits there show here. scene_read / scene_send are the editor's Read from E16 / Send to E16 buttons. editor_status says whether " +
    "the editor is linked and which page and knob it shows; if it isn't linked, ask the user to turn the link on.",
});
const port = process.env.COMPAGNON_LINK_PORT === undefined ? LINK_PORT : Number(process.env.COMPAGNON_LINK_PORT);
const link = port > 0 ? startLink(S, {
  port, origins: (process.env.COMPAGNON_LINK_ORIGINS || "").split(",").map((o) => o.trim()).filter(Boolean),
  log: (m) => console.error("compagnon MCP: " + m),
}) : null;

const out = (v) => ({ content: [{ type: "text", text: JSON.stringify(v, null, 1) }] });
function tool(name, description, inputSchema, fn, annotations = {}, { unlinked = false } = {}) {
  server.registerTool(name, { description, inputSchema, annotations }, async (args) => {
    try {
      if (!unlinked) S.needLink();
      return out(await fn(args || {}));
    }
    catch (e) { return { isError: true, content: [{ type: "text", text: e.message || String(e) }] }; }
    finally { S.syncEditor(); } /* linked: the agent's edit shows in the editor */
  });
}

/* ---- schemas ---- */
const page = z.number().int().min(1).max(12).describe("page 1-12");
const knob = z.number().int().min(1).max(16).describe("knob 1-16");
const ports = z.union([z.literal("page"), z.array(z.enum(["usb", "trs1", "trs2", "all"])), z.number().int().min(0).max(7)]);
const liveDbValue = z.union([z.number().min(-70).max(6), z.literal("-inf")]).optional();
const dest = z.object({
  type: z.enum(ENUMS.type).optional().describe("off, cc7 (0-127) or cc14 (0-16383, two CCs)"),
  channel: z.union([z.literal("page"), z.number().int().min(1).max(16)]).optional().describe("MIDI channel, or 'page' for the page's"),
  ports: ports.optional().describe("'page' for the page's, or a list of usb / trs1 / trs2"),
  cc: z.number().int().min(0).max(127).optional().describe("CC number (cc14: the MSB)"),
  cc2: z.number().int().min(0).max(127).optional().describe("cc14: the LSB's CC (standard: cc + 32, set by itself while paired)"),
  min: z.number().int().min(0).max(16383).optional().describe("output at the bottom (min > max inverts)"),
  max: z.number().int().min(0).max(16383).optional(),
  anchor: z.number().int().min(0).max(16383).optional().describe("the value push = anchor goes to; the scene's start value"),
  display: z.enum(ENUMS.display).optional(),
  bipolar: z.boolean().optional().describe("ring and value centred (anchor goes to the middle)"),
  custom: z.object({
    from: z.number().optional().describe("shown at the bottom"), to: z.number().optional().describe("shown at the top"),
    decimals: z.number().int().min(0).max(3).optional(), unit: z.string().max(3).optional(),
  }).optional().describe("custom display (sets display = custom)"),
  liveDb: z.object({ min: liveDbValue, max: liveDbValue, anchor: liveDbValue }).optional()
    .describe("for a knob mapped to an Ableton Live volume fader: min / max / anchor in Live's dB, stored as CC values; " +
      "the E16 shows Live's dB (sets display = livedb). Use cc14, and leave the mapping's range in Live at full"),
}).describe("a destination: what the knob sends");
const label = (n) => z.string().max(n).regex(/^[\x20-\x7e]*$/, "printable ASCII");
const controlEdit = {
  label: label(10).optional().describe("name, up to 10 chars"),
  abbr: label(5).optional().describe("the OLED grid's short name, up to 5 (empty: the label's start)"),
  label2: label(10).optional().describe("shown while a swap knob is on dest 2"),
  abbr2: label(5).optional().describe("the OLED grid's short name while a swap knob is on dest 2 (empty: label2's start)"),
  colour: z.union([z.string(), z.array(z.number().int().min(0).max(255)).length(3)]).optional()
    .describe("#rrggbb or [r,g,b]; on the LEDs only hue + saturation count above 75 % value, darker dims, black = off"),
  special: z.enum(ENUMS.special).optional().describe("none, snapshot (morph A-B knob) or random (Random knob); a special knob sends nothing"),
  push: z.enum(ENUMS.push).optional().describe("none, swap (dest 1 <-> dest 2), anchor (back to the anchor, ramped: see anchorRamp), next (a steps knob's next state, wrapping; else min <-> max), " +
    "cc_momentary (the push sends its own CC: 127 at press, 0 at release) or cc_toggle (127 / 0 in turn at each press); not on special knobs"),
  pushCc: z.object({
    cc: z.number().int().min(0).max(127).optional(),
    channel: z.union([z.literal("page"), z.number().int().min(1).max(16)]).optional().describe("'page' for the page's"),
    ports: ports.optional().describe("'page' for the page's, or a list of usb / trs1 / trs2"),
  }).optional().describe("the CC push's own message (push cc_momentary / cc_toggle); separate from the dests"),
  anchorRamp: z.union([z.literal("page"), z.number().min(0).max(5)]).optional()
    .describe("push anchor: seconds back to the anchor (0 = jump), or 'page' for the page's anchorRamp"),
  accel: z.enum(ENUMS.accel).optional().describe("encoder mode; scene = the scene's; fine1/2/3 = one value a step turned slowly (full 14-bit), spun up to 1/51, 1/25, 1/16 of the range a step; steps2-steps16 = snaps to that many states spread over min-max (steps2 = on/off), the ring and screen bar split to match; display onoff or custom 1-N shows the state"),
  random: z.boolean().optional().describe("takes part in Random"),
  snapshot: z.boolean().optional().describe("takes part in snapshots / morph"),
  dest1: dest.optional(), dest2: dest.optional(),
};

/* ---- the editor ---- */
tool("editor_status", "Whether the editor is linked; then the page and knob it shows, its connection to the E16, the E16's state " +
  "(page, preset, looper, unsaved) and whether the scene has changes not sent to the E16.", {},
  async () => (S.link ? S.refreshStatus().catch(() => S.status()) : S.status()), { readOnlyHint: true }, { unlinked: true });

/* ---- the scene ---- */
tool("scene_get",
  "Read the editor's scene. No args: the link status, settings, then each page with one line a knob. page: that page's knobs in full. page + knob: one knob.",
  { page: page.optional(), knob: knob.optional() },
  (a) => {
    const s = S.scene;
    if (a.knob && !a.page) throw new Error("knob needs page");
    if (a.page && a.knob) return controlView(X, s, S.ctl(a.page, a.knob));
    if (a.page) {
      const p = a.page - 1;
      return { ...pageView(X, s, p), knobs: Array.from({ length: X.ENC }, (_, e) => controlView(X, s, p * X.ENC + e)) };
    }
    return {
      editor: S.status(), settings: settingsView(s),
      pages: Array.from({ length: X.PAGES }, (_, p) => ({
        ...pageView(X, s, p), knobs: Array.from({ length: X.ENC }, (_, e) => controlLine(X, s, p * X.ENC + e)),
      })),
    };
  }, { readOnlyHint: true });

tool("scene_set", "Change scene settings. Keys: " + Object.entries(SCENE_DOC).map(([k, v]) => `${k}: ${v}`).join("; ") + ".",
  { settings: z.record(z.string(), z.union([z.string(), z.number()])) },
  (a) => { S.edit("scene settings", () => editScene(X, S.scene, a.settings)); return settingsView(S.scene); });

tool("page_set", "Change a page: title (10 chars), MIDI channel, ports, Random amount % (1-200), Random glide in seconds (0-5), " +
  "anchor ramp in seconds (0-5: push anchor's default ramp back; knobs can have their own).",
  { page, title: label(10).optional(), channel: z.number().int().min(1).max(16).optional(), ports: ports.optional(),
    randomAmount: z.number().int().min(1).max(200).optional(), randomGlide: z.number().min(0).max(5).optional(),
    anchorRamp: z.number().min(0).max(5).optional() },
  (a) => { S.edit(`page ${a.page}`, () => editPage(X, S.scene, a.page - 1, a)); return pageView(X, S.scene, a.page - 1); });

tool("controls_set",
  "Edit knobs. Each item: page, knob (or a list of knobs for the same change), then only the fields to change. " +
  "Same type + channel + CC on two knobs links them (they move together). All items apply, or none.",
  { items: z.array(z.object({ page, knob: z.union([knob, z.array(knob).min(1)]), ...controlEdit })).min(1) },
  (a) => {
    const done = [];
    S.edit("knobs", () => {
      for (const it of a.items) {
        const { page: p, knob: k, ...f } = it;
        for (const e of Array.isArray(k) ? k : [k]) {
          const c = S.ctl(p, e);
          editControl(X, S.scene, c, f);
          done.push(c);
        }
      }
    });
    return { changed: done.map((c) => controlLine(X, S.scene, c)), unsent: S.base ? S.dirty() : undefined };
  });

tool("scene_check",
  "What clashes on the wire: different messages on the same channel + CC (each overwrites the other at the receiver), " +
  "CCs the E16 reads as remote commands on the control channel, and links (same message on two knobs). " +
  "fourteen_bit_host: the receiver pairs 14-bit CCs itself (TouchDesigner MIDI In, Controller Format 14-bit): also flags 7-bit CCs 0-63 and non-standard pairs.",
  { fourteen_bit_host: z.boolean().optional() },
  (a) => check(X, S.scene, { fourteen: !!a.fourteen_bit_host }), { readOnlyHint: true });

tool("scene_diff", "What changed in the editor's scene since it was last read from or sent to the E16.", {},
  () => {
    if (!S.base) return { note: "the editor hasn't read the E16's scene yet: nothing to compare with" };
    const d = diff(X, X.decode(S.base).scene, S.scene);
    return { changes: d.length, diff: d.slice(0, 300), more: d.length > 300 ? d.length - 300 : undefined };
  }, { readOnlyHint: true });

tool("scene_undo", "Undo the last change to the editor's scene (one tool call, or one change by the user in the editor, = one step).", {},
  () => S.undoLast());

tool("scene_new", "Put the default scene in the editor, like its New button (undo brings the old one back).", {},
  () => { S.edit("new scene", () => { S.scene = X.defaultScene(); }); return S.status(); });

tool("scene_read", "The editor's Read from E16: the E16's scene replaces the editor's. With unsent changes, discard: true is needed (undo brings them back).",
  { discard: z.boolean().optional() },
  async (a) => {
    if (S.base && S.dirty() && !a.discard) throw new Error("the scene has unsent edits: scene_send them, or pass discard: true");
    return S.read();
  });

tool("scene_send",
  "The editor's Send to E16: the editor's scene replaces the E16's whole scene, live, and the E16 saves it. Check scene_diff first.",
  {}, () => S.send(), { destructiveHint: true });

tool("scene_open", "Open a scene file into the editor: .e16scene, scene00a.bin / scene00b.bin from the E16's drive, or an OXI App .oxie16 (imported).",
  { path: z.string().describe("absolute path") }, (a) => S.open(a.path));

tool("scene_save_file", "Save the editor's scene as a .e16scene file (the editor opens it).",
  { path: z.string().describe("absolute path; .e16scene added if no extension"), overwrite: z.boolean().optional() },
  (a) => S.saveFile(a.path, !!a.overwrite));

const close = () => { try { if (link) link.close(); } catch { /* closing anyway */ } };
process.on("exit", close);
process.stdin.on("close", () => { close(); process.exit(0); });
await server.connect(new StdioServerTransport());
console.error("compagnon MCP: ready (stdio)");
