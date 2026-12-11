# compagnon MCP server

Lets an AI agent (Claude Code, Claude Desktop, any MCP client) read, edit, check and send scenes for an OXI E16 running compagnon. It runs on your computer.

- **Linked to the editor** (editor: **Agent (MCP)…** → *Let the agent use this editor*): the agent works on the scene open in the editor. Its edits show there live (Ctrl+Z undoes them), and it reads / sends through the editor's connection to the E16. The server listens on `ws://127.0.0.1:8717` (`COMPAGNON_LINK_PORT` to change it, `0` = off); it accepts the online editor, a local copy and `localhost` pages (`COMPAGNON_LINK_ORIGINS`: more, comma-separated).
- **Not linked**: the agent keeps its own copy and talks to the E16 over USB MIDI itself.

The editor's **Agent (MCP)** button writes these commands with your folder filled in.

1. Node.js 20 or newer (`node -v`).
2. In this folder: `npm ci`
3. Register it:
   - Claude Code: `claude mcp add -s user compagnon node "<this folder>/server.mjs"`
   - Claude Desktop: Settings → Developer → Edit Config, then add
     `"compagnon": { "command": "node", "args": ["<this folder>/server.mjs"] }` under `"mcpServers"`.
4. Turn the link on in the editor, then in a new session: "with compagnon, check the scene for CC clashes". Without the editor: "connect to the E16 with compagnon" (`demo: true` gives a simulated E16).

Notes:
- Windows: an app holding the E16's MIDI port (the editor, TouchDesigner, a DAW) can block it, unless Windows MIDI Services shares the port.
- Not linked: don't read or send from the editor and the agent at once; after the agent sends, press **Read from E16** in the editor.
- Linked: one editor tab at a time; you and the agent edit the same scene (last change wins).
- Update: run the install again; it replaces these files.
- `compagnon-editor.html` here is the editor the server takes its scene codec from: keep it next to `server.mjs`.

GPL-3.0 (LICENSE). Source: https://github.com/baronlanteigne/compagnon-e16
