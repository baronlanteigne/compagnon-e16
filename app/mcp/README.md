# compagnon MCP server

Lets an AI agent (Claude Code, Claude Desktop, any MCP client) read, edit, check and send scenes on an OXI E16 running compagnon, as the web editor does. It runs on your computer and talks to the E16 over USB MIDI.

The editor's **Agent (MCP)** button writes these commands with your folder filled in.

1. Node.js 20 or newer (`node -v`).
2. In this folder: `npm ci`
3. Register it:
   - Claude Code: `claude mcp add -s user compagnon node "<this folder>/server.mjs"`
   - Claude Desktop: Settings → Developer → Edit Config, then add
     `"compagnon": { "command": "node", "args": ["<this folder>/server.mjs"] }` under `"mcpServers"`.
4. In a new session: "connect to the E16 with compagnon". `demo: true` gives a simulated E16.

Notes:
- Windows: an app holding the E16's MIDI port (the editor, TouchDesigner, a DAW) can block it, unless Windows MIDI Services shares the port.
- Don't read or send from the editor and the agent at once. After the agent sends, press **Read from E16** in the editor.
- Update: run the install again; it replaces these files.
- `compagnon-editor.html` here is the editor the server takes its scene codec from: keep it next to `server.mjs`.

GPL-3.0 (LICENSE). Source: https://github.com/baronlanteigne/compagnon-e16
