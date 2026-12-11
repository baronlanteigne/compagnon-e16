# compagnon MCP server

Lets an AI agent (Claude Code, Claude Desktop) edit the scene open in the compagnon editor.

Setup, once per computer:
1. Install [Node.js](https://nodejs.org).
2. In the editor, **Agent (MCP)…** → copy the command for your system and run it. It installs this server in `~/compagnon-mcp` and adds it to Claude Code; for Claude Desktop, paste the last line it prints into Settings → Developer → Edit Config, inside `"mcpServers"`. Run it again to update.
3. Start a new agent session, tick **Link this editor**, and ask, e.g. "with compagnon, check the scene for CC clashes".

Ctrl+Z in the editor undoes the agent's changes. Keep `compagnon-editor.html` next to `server.mjs`: the server reads the scene format from it.

GPL-3.0 (LICENSE). Source: https://github.com/baronlanteigne/compagnon-e16
