# compagnon MCP server

Lets an AI agent (Claude Code, Claude Desktop, any MCP client) edit the scene open in the compagnon editor: read it, change pages and knobs, check for CC clashes, and press the editor's **Read from E16** / **Send to E16**. It runs on your computer; the editor links to it.

The editor's **Agent (MCP)…** button writes these commands with your folder filled in.

1. Node.js 20 or newer (`node -v`).
2. In this folder: `npm ci`
3. Register it:
   - Claude Code: `claude mcp add -s user compagnon node "<this folder>/server.mjs"`
   - Claude Desktop: Settings → Developer → Edit Config, then add
     `"compagnon": { "command": "node", "args": ["<this folder>/server.mjs"] }` under `"mcpServers"`.
4. In the editor: **Agent (MCP)…** → tick *Let the agent use this editor*. Then in a new agent session: "with compagnon, check the scene for CC clashes".

Notes:
- The agent's edits show in the editor as it makes them (Ctrl+Z undoes them); yours reach the agent. Last change wins, so don't both edit the same knob at once. One editor tab at a time.
- The server listens on `ws://127.0.0.1:8717` (`COMPAGNON_LINK_PORT` to change it). It accepts the online editor, a local copy and `localhost` pages (`COMPAGNON_LINK_ORIGINS`: more, comma-separated). From the online editor, Chrome asks once to let the page reach apps on this computer.
- Update: run the install again; it replaces these files.
- `compagnon-editor.html` here is the editor the server takes its scene codec from: keep it next to `server.mjs`.

GPL-3.0 (LICENSE). Source: https://github.com/baronlanteigne/compagnon-e16
