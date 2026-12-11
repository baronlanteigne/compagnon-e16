/* compagnon MCP: the editor link. The server listens on ws://127.0.0.1:<port>;
 * the editor (Agent (MCP)… → Link) connects. Then the session's scene is
 * the editor's: the editor sends it on every change, the session sends its
 * edits back, and reads / sends / commands go through the editor's own
 * connection to the E16 (which keeps the E16's port).
 *
 * Messages (JSON text):
 *   editor -> server  {t:"hello", app, fmt, proto}
 *                     {t:"scene", blob, base}   base64 blobs; base = the E16's scene as last read / sent, or null
 *                     {t:"status", status}      the editor's E16 connection, page, selected knob
 *                     {t:"res", id, ok, result | error}
 *   server -> editor  {t:"scene", blob, what}   the agent's edit
 *                     {t:"req", id, op, args}   op: status, read, send, cmd {cmd, raw}
 * One editor at a time: a second one is closed (4001) until the first leaves. */
import { WebSocketServer } from "ws";

export const LINK_PORT = 8717;
/* pages allowed to link: the online editor, a local copy (file:// sends
 * Origin "null"), a local web server; more in COMPAGNON_LINK_ORIGINS (comma list) */
const ORIGINS = ["https://baronlanteigne.github.io", "null"];
const LOCAL = /^https?:\/\/(localhost|127\.0\.0\.1|\[::1\])(:\d+)?$/;

export function originOk(origin, extra = []) {
  if (origin === undefined) return true; /* not a browser (tests, tools) */
  return ORIGINS.includes(origin) || LOCAL.test(origin) || extra.includes(origin);
}

const b64e = (u8) => Buffer.from(u8).toString("base64");
const b64d = (s) => new Uint8Array(Buffer.from(String(s), "base64"));

export function startLink(S, { port = LINK_PORT, origins = [], log = () => {}, retryMs = 5000, timeoutMs = 60000 } = {}) {
  const L = { port, wss: null, ws: null, info: "starting", closed: false, timer: 0 };
  let seq = 0;
  const bound = () => { const a = L.wss && L.wss.address(); return a && typeof a === "object" ? a.port : null; };
  const listening = () => `listening on ws://127.0.0.1:${bound() || port}`;
  const pending = new Map();

  const send = (m) => { if (L.ws && L.ws.readyState === 1) L.ws.send(JSON.stringify(m)); };
  const drop = (why) => {
    for (const [, p] of pending) { clearTimeout(p.t); p.reject(new Error(why)); }
    pending.clear();
  };

  S.link = null;
  S.linkInfo = () => L.info;

  function attach(ws, origin) {
    L.ws = ws;
    L.info = "linked";
    const link = {
      origin, status: null, hello: null,
      send,
      request(op, args = {}) {
        if (L.ws !== ws || ws.readyState !== 1) return Promise.reject(new Error("the editor link closed"));
        const id = ++seq;
        return new Promise((resolve, reject) => {
          const t = setTimeout(() => { pending.delete(id); reject(new Error(`the editor didn't answer "${op}" in ${timeoutMs / 1000} s`)); }, timeoutMs);
          pending.set(id, { resolve, reject, t });
          send({ t: "req", id, op, args });
        });
      },
    };
    ws.on("message", (data) => {
      let m;
      try { m = JSON.parse(String(data)); } catch { return; }
      if (m.t === "hello") {
        link.hello = m;
        if (m.fmt !== S.X.FMT) log(`editor link: the editor writes scene format ${m.fmt}, this server ${S.X.FMT}: use the editor and server from the same release`);
      } else if (m.t === "scene") {
        try { S.editorScene(b64d(m.blob), m.base ? b64d(m.base) : null); }
        catch (e) { log(`editor link: bad scene (${e.message})`); }
      } else if (m.t === "status") {
        link.status = m.status || null;
      } else if (m.t === "res") {
        const p = pending.get(m.id);
        if (!p) return;
        pending.delete(m.id);
        clearTimeout(p.t);
        if (m.ok) p.resolve(m.result);
        else p.reject(new Error(m.error || "the editor refused"));
      }
    });
    ws.on("error", () => {}); /* "close" follows */
    ws.on("close", () => {
      if (L.ws !== ws) return;
      L.ws = null;
      S.link = null;
      L.info = listening();
      drop("the editor link closed");
      log("editor link: closed");
    });
    S.linked(link);
    log(`editor link: ${origin || "a client"} linked`);
  }

  function listen() {
    if (L.closed) return;
    const wss = new WebSocketServer({
      host: "127.0.0.1", port, maxPayload: 1 << 20,
      verifyClient: ({ origin }) => originOk(origin, origins),
    });
    wss.on("listening", () => { L.wss = wss; L.info = listening(); log(`editor link: ${L.info}`); });
    wss.on("error", (e) => {
      L.info = e.code === "EADDRINUSE"
        ? `port ${port} is taken (another compagnon MCP server, from another agent app?); retrying`
        : `can't listen on ${port}: ${e.message}; retrying`;
      wss.close();
      if (!L.closed) L.timer = setTimeout(listen, retryMs);
    });
    wss.on("connection", (ws, req) => {
      if (L.ws && L.ws.readyState === 1) { ws.close(4001, "another editor is linked"); return; }
      attach(ws, req.headers.origin);
    });
  }
  listen();

  return {
    info: () => L.info,
    port: bound,
    close() {
      L.closed = true;
      clearTimeout(L.timer);
      drop("server closing");
      if (L.ws) L.ws.terminate();
      if (L.wss) L.wss.close();
      L.wss = null;
    },
  };
}

export { b64e, b64d };
