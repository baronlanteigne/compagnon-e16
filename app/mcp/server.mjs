#!/usr/bin/env node
/* compagnon MCP server (stdio): an agent reads, edits and sends compagnon
 * scenes on the OXI E16. With the editor linked (link.mjs) it works on the
 * editor's scene, live, through the editor; else on its own copy, with the
 * E16 over MIDI. Logic: compagnon.mjs. */
import { McpServer } from "@modelcontextprotocol/sdk/server/mcp.js";
import { StdioServerTransport } from "@modelcontextprotocol/sdk/server/stdio.js";
import { z } from "zod";
import {
  Session, ENUMS, SCENE_DOC, settingsView, pageView, controlView, controlLine, editControl, editPage, editScene, check, diff,
} from "./compagnon.mjs";
import { startLink, LINK_PORT } from "./link.mjs";

const S = new Session();
const X = S.X;
const server = new McpServer({ name: "compagnon", version: "0.2.0" }, {
  instructions: "If the compagnon editor is open with Agent (MCP)… → Link this editor on, every tool works on the editor's scene: " +
    "edits show there as they happen (the user can undo them with Ctrl+Z), and scene_read / scene_send / e16_* go through the editor's " +
    "connection to the E16. e16_status says whether the editor is linked, and which page and knob it shows. " +
    "Without the link, the tools work on this server's own copy and e16_connect talks to the E16 directly.",
});
const port = process.env.COMPAGNON_LINK_PORT === undefined ? LINK_PORT : Number(process.env.COMPAGNON_LINK_PORT);
const link = port > 0 ? startLink(S, {
  port, origins: (process.env.COMPAGNON_LINK_ORIGINS || "").split(",").map((o) => o.trim()).filter(Boolean),
  log: (m) => console.error("compagnon MCP: " + m),
}) : null;

const out = (v) => ({ content: [{ type: "text", text: JSON.stringify(v, null, 1) }] });
function tool(name, description, inputSchema, fn, annotations = {}) {
  server.registerTool(name, { description, inputSchema, annotations }, async (args) => {
    try { return out(await fn(args || {})); }
    catch (e) { return { isError: true, content: [{ type: "text", text: e.message || String(e) }] }; }
    finally { S.syncEditor(); } /* linked: the agent's edit shows in the editor */
  });
}

/* ---- schemas ---- */
const page = z.number().int().min(1).max(12).describe("page 1-12");
const knob = z.number().int().min(1).max(16).describe("knob 1-16");
const ports = z.union([z.literal("page"), z.array(z.enum(["usb", "trs1", "trs2", "all"])), z.number().int().min(0).max(7)]);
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
}).describe("a destination: what the knob sends");
const label = (n) => z.string().max(n).regex(/^[\x20-\x7e]*$/, "printable ASCII");
const controlEdit = {
  label: label(10).optional().describe("name, up to 10 chars"),
  abbr: label(5).optional().describe("the OLED grid's short name, up to 5 (empty: the label's start)"),
  label2: label(10).optional().describe("shown while a swap knob is on dest 2"),
  colour: z.union([z.string(), z.array(z.number().int().min(0).max(255)).length(3)]).optional()
    .describe("#rrggbb or [r,g,b]; on the LEDs only hue + saturation count above 75 % value, darker dims, black = off"),
  special: z.enum(ENUMS.special).optional().describe("none, snapshot (morph A-B knob) or random (Random knob); a special knob sends nothing"),
  push: z.enum(ENUMS.push).optional().describe("none, swap (dest 1 <-> dest 2), anchor (jump to the anchor) or next (a steps knob's next state, wrapping; else min <-> max)"),
  accel: z.enum(ENUMS.accel).optional().describe("encoder mode; scene = the scene's; fine1/2/3 = one value a step turned slowly (full 14-bit), spun up to 1/51, 1/25, 1/16 of the range a step; steps2-steps16 = snaps to that many states spread over min-max (steps2 = on/off), the ring and screen bar split to match; display onoff or custom 1-N shows the state"),
  random: z.boolean().optional().describe("takes part in Random"),
  snapshot: z.boolean().optional().describe("takes part in snapshots / morph"),
  dest1: dest.optional(), dest2: dest.optional(),
};

/* ---- connection ---- */
tool("e16_ports", "List MIDI input and output ports.", {}, () => S.ports(), { readOnlyHint: true });

tool("e16_connect",
  "Not needed when the editor is linked (it has the E16). " +
  "Connect to the E16 running compagnon (USB MIDI; picks ports with E16 in the name, the Launcher one first) and read its scene, " +
  "or demo: true for a simulated E16. Edits not sent yet are kept; otherwise the E16's scene becomes the one being edited. " +
  "On Windows a port has one user at a time: TouchDesigner, the web editor or a DAW holding the E16 blocks this.",
  { demo: z.boolean().optional(), input: z.string().optional().describe("input port name (or part of it)"),
    output: z.string().optional().describe("output port name (or part of it)") },
  async (a) => ({ ...(await S.connect(a)), status: S.status() }));

tool("e16_disconnect", "Close the E16's MIDI ports (frees them for other apps).", {}, () => { S.disconnect(); return S.status(); });

tool("e16_status", "The editor link (and the page and knob the editor shows), the E16 connection, the E16's state (page, preset, looper, unsaved) " +
  "and whether the scene has unsent edits.", {},
  async () => { if (S.client || S.link) await S.refreshState().catch(() => {}); return S.status(); }, { readOnlyHint: true });

tool("e16_page", "Show a page on the E16 (1-12).", { page }, (a) => S.page(a.page));
tool("e16_save", "Make the E16 save its scene and preset names to its flash now.", {}, () => S.save());
tool("e16_preset_name", "Name a preset slot on the E16 (up to 5 chars; empty = back to P<n>). Saved by e16_save or on leaving compagnon.",
  { slot: z.number().int().min(1).max(16), name: label(5) }, (a) => S.presetName(a.slot, a.name));

/* ---- the scene ---- */
tool("scene_get",
  "Read the scene being edited. No args: settings, then each page with one line a knob. page: that page's knobs in full. page + knob: one knob.",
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
      status: S.status(), settings: settingsView(s),
      pages: Array.from({ length: X.PAGES }, (_, p) => ({
        ...pageView(X, s, p), knobs: Array.from({ length: X.ENC }, (_, e) => controlLine(X, s, p * X.ENC + e)),
      })),
    };
  }, { readOnlyHint: true });

tool("scene_set", "Change scene settings. Keys: " + Object.entries(SCENE_DOC).map(([k, v]) => `${k}: ${v}`).join("; ") + ".",
  { settings: z.record(z.string(), z.union([z.string(), z.number()])) },
  (a) => { S.edit("scene settings", () => editScene(X, S.scene, a.settings)); return settingsView(S.scene); });

tool("page_set", "Change a page: title (10 chars), MIDI channel, ports, Random amount % (1-200), Random glide in seconds (0-5).",
  { page, title: label(10).optional(), channel: z.number().int().min(1).max(16).optional(), ports: ports.optional(),
    randomAmount: z.number().int().min(1).max(200).optional(), randomGlide: z.number().min(0).max(5).optional() },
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

tool("scene_diff", "What changed in the scene being edited since it was last read from or sent to the E16.", {},
  () => {
    if (!S.base) return { note: "no E16 scene read yet: nothing to compare with" };
    const d = diff(X, X.decode(S.base).scene, S.scene);
    return { changes: d.length, diff: d.slice(0, 300), more: d.length > 300 ? d.length - 300 : undefined };
  }, { readOnlyHint: true });

tool("scene_undo", "Undo the last change to the scene being edited (one tool call = one step).", {}, () => S.undoLast());

tool("scene_new", "Start from the default scene (undo brings the old one back).", {},
  () => { S.edit("new scene", () => { S.scene = X.defaultScene(); }); S.source = "default scene"; return S.status(); });

tool("scene_read", "Read the E16's scene again. With unsent edits, discard: true is needed (undo brings them back).",
  { discard: z.boolean().optional() },
  async (a) => {
    if (S.base && S.dirty() && !a.discard) throw new Error("the scene has unsent edits: scene_send them, or pass discard: true");
    return S.read({ adopt: true });
  });

tool("scene_send",
  "Send the scene being edited to the E16: it replaces the E16's whole scene, live, and the E16 saves it. Check scene_diff first.",
  {}, () => S.send(), { destructiveHint: true });

tool("scene_open", "Open a scene file: .e16scene, scene00a.bin / scene00b.bin from the E16's drive, or an OXI App .oxie16 (imported).",
  { path: z.string().describe("absolute path") }, (a) => S.open(a.path));

tool("scene_save_file", "Save the scene being edited as a .e16scene file (the editor opens it).",
  { path: z.string().describe("absolute path; .e16scene added if no extension"), overwrite: z.boolean().optional() },
  (a) => S.saveFile(a.path, !!a.overwrite));

const close = () => { try { S.disconnect(); if (link) link.close(); } catch { /* closing anyway */ } };
process.on("exit", close);
process.stdin.on("close", () => { close(); process.exit(0); });
await server.connect(new StdioServerTransport());
console.error("compagnon MCP: ready (stdio)");
