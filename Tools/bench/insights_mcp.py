"""Minimal client for Unreal Insights' built-in MCP server (UnrealInsights.exe -NoUI -Mcp)."""

from __future__ import annotations

import json
import os
import socket
import subprocess
import sys
import time
import urllib.error
import urllib.request

PORT = int(os.environ.get("FOLIO_INSIGHTS_PORT", "8010"))
URL = f"http://localhost:{PORT}/mcp"
_next_id = 0


def ensure_server() -> None:
    """Starts UnrealInsights -NoUI -Mcp from FOLIO_INSIGHTS_EXE if nothing listens on 8010. It quits now and
    then after a few dozen traces, so a long analysis restarts it."""
    with socket.socket() as probe:
        if probe.connect_ex(("127.0.0.1", PORT)) == 0:
            return
    exe = os.environ.get("FOLIO_INSIGHTS_EXE")
    if not exe:
        raise RuntimeError(f"Unreal Insights' MCP server is not running on port {PORT}; set FOLIO_INSIGHTS_EXE")
    subprocess.Popen([exe, "-NoUI", "-Mcp", f"-McpPort={PORT}"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    for _ in range(120):
        time.sleep(1)
        with socket.socket() as probe:
            if probe.connect_ex(("127.0.0.1", PORT)) == 0:
                return
    raise RuntimeError(f"Unreal Insights' MCP server did not come up on port {PORT}")


def call(tool: str, **arguments) -> str:
    """Calls one tool and returns its text content."""
    global _next_id
    _next_id += 1
    body = json.dumps({"jsonrpc": "2.0", "id": _next_id, "method": "tools/call",
                       "params": {"name": tool, "arguments": arguments}}).encode()
    for attempt in range(2):
        ensure_server()
        request = urllib.request.Request(URL, data=body, headers={
            "Content-Type": "application/json", "Accept": "application/json, text/event-stream"})
        try:
            with urllib.request.urlopen(request, timeout=900) as response:
                reply = json.loads(response.read().decode("utf-8", errors="replace"))
            break
        except (urllib.error.URLError, ConnectionError):
            if attempt == 1:
                raise
            # The server went away mid-analysis. A restarted one has no trace open, so the caller's open_trace
            # has to be repeated; only a call that opens the trace itself is retried here.
            if tool != "open_trace":
                raise
            time.sleep(2)
    if "error" in reply:
        raise RuntimeError(f"{tool}: {reply['error']}")
    return "".join(part.get("text", "") for part in reply["result"].get("content", []))


if __name__ == "__main__":
    print(call(sys.argv[1], **json.loads(sys.argv[2] if len(sys.argv) > 2 else "{}")))
