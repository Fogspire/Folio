"""Minimal client for Unreal Insights' built-in MCP server (UnrealInsights.exe -NoUI -Mcp)."""

from __future__ import annotations

import json
import sys
import urllib.request

URL = "http://localhost:8010/mcp"
_next_id = 0


def call(tool: str, **arguments) -> str:
    """Calls one tool and returns its text content."""
    global _next_id
    _next_id += 1
    body = json.dumps({"jsonrpc": "2.0", "id": _next_id, "method": "tools/call",
                       "params": {"name": tool, "arguments": arguments}}).encode()
    request = urllib.request.Request(URL, data=body, headers={
        "Content-Type": "application/json", "Accept": "application/json, text/event-stream"})
    with urllib.request.urlopen(request, timeout=900) as response:
        reply = json.loads(response.read().decode("utf-8", errors="replace"))
    if "error" in reply:
        raise RuntimeError(f"{tool}: {reply['error']}")
    return "".join(part.get("text", "") for part in reply["result"].get("content", []))


if __name__ == "__main__":
    print(call(sys.argv[1], **json.loads(sys.argv[2] if len(sys.argv) > 2 else "{}")))
