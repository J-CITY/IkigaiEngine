"""Start an interactive Ikigai editor and a project-local Codex CLI session."""
import argparse
import http.client
import json
import os
from pathlib import Path
import secrets
import shutil
import socket
import subprocess
import time

ROOT = Path(__file__).resolve().parents[2]
CONFIG_DIR = ROOT / "src/engine/editorModule/mcp"
DEFAULT_EDITOR = ROOT / "out/windows/Debug/IkigaiEngine.exe"
LEGACY_EDITOR = ROOT / "out/editor-mcp/Debug/IkigaiEngine.exe"


def ready(port, token, access, wait_for_scene, permissions):
    connection = http.client.HTTPConnection("127.0.0.1", port, timeout=6)
    try:
        connection.request("POST", "/mcp", json.dumps({
            "jsonrpc": "2.0", "id": 1, "method": "tools/call",
            "params": {"name": "editor_get_status", "arguments": {}},
        }), {
            "Authorization": "Bearer " + token,
            "Accept": "application/json, text/event-stream",
            "Content-Type": "application/json",
            "MCP-Protocol-Version": "2025-11-25",
        })
        response = connection.getresponse()
        if response.status in (429, 504):
            return False
        if response.status != 200:
            raise SystemExit(f"MCP returned HTTP {response.status}. Check the port and token.")
        status = json.loads(response.read())["result"]["structuredContent"]
        if "error" in status:
            return False
        if status.get("capabilities") != [access]:
            raise SystemExit(f"Running editor does not have the requested {access} profile.")
        if sorted(status.get("permissions", [])) != sorted(permissions):
            raise SystemExit("Running editor permissions do not match the selected profile or configuration.")
        if wait_for_scene and status["mode"] == "loading":
            return False
        print(f"Ikigai MCP on port {port}, {access}, {status['mode']}, {status['scenePath'] or 'no scene'}", flush=True)
        return True
    except (ConnectionError, TimeoutError):
        return False
    finally:
        connection.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    default_editor = next((path for path in (DEFAULT_EDITOR, LEGACY_EDITOR) if path.is_file()), DEFAULT_EDITOR)
    parser.add_argument("--editor", type=Path, default=default_editor)
    parser.add_argument("--scene", default="scenes/multi-light-demo.json")
    parser.add_argument("--config", type=Path)
    parser.add_argument("--profile", choices=("readOnly", "editScene", "extended"), help="Match a built-in MCP access profile from the editor")
    parser.add_argument("--edit-scene", action="store_true", help="Allow PointLight.Intensity edits, batches and Undo/Redo of this access token's entries")
    parser.add_argument("--connect-only", action="store_true", help="Use a running editor and its existing token")
    options = parser.parse_args()
    codex = shutil.which("codex")
    if not codex:
        parser.error("Install Codex CLI or add it to PATH.")
    if options.profile and (options.edit_scene or options.config):
        parser.error("Use --profile alone or the existing --config and --edit-scene options.")
    profile = options.profile or ("editScene" if options.edit_scene else "readOnly")
    access = "readOnly" if profile == "readOnly" else "editScene"
    config = (options.config or CONFIG_DIR / f"{profile}.json").resolve()
    settings = json.loads(config.read_text(encoding="utf-8-sig"))
    port = settings["port"]
    variable = settings["tokenEnv"]
    if not settings["enabled"] or settings["access"] != access:
        parser.error(f"Specify an enabled {access} configuration. For a custom editScene config, include --edit-scene.")
    if type(port) is not int or not 1 <= port <= 65535 or not variable.isascii() or not variable.isidentifier():
        parser.error("Invalid port or tokenEnv.")
    token = os.environ.get(variable)
    if options.connect_only and not token:
        parser.error(f"Set {variable} to the running editor's token.")
    environment = dict(os.environ)
    environment[variable] = token or secrets.token_urlsafe(32)
    editor = None
    if not options.connect_only:
        binary = options.editor.resolve()
        if not binary.is_file():
            parser.error(f"Build the editor first or pass --editor. Missing {binary}")
        with socket.socket() as check:
            try:
                check.bind(("127.0.0.1", port))
            except OSError:
                parser.error(f"Port {port} is busy. Use --connect-only or a different --config.")
        editor = subprocess.Popen(
            [str(binary), f"--assets={(ROOT / 'assets').as_posix()}", f"--scene={options.scene}"],
            env=dict(environment, IKIGAI_EDITOR_MCP_CONFIG=str(config)), cwd=ROOT,
        )
    deadline = time.monotonic() + (15 if options.connect_only else 90)
    while not ready(port, environment[variable], access, wait_for_scene=editor is not None, permissions=settings.get("permissions", [])):
        if editor is not None and editor.poll() is not None:
            raise SystemExit(f"Editor exited with code {editor.returncode}.")
        if time.monotonic() >= deadline:
            raise SystemExit("MCP unavailable. Check the desktop editor build (USE_EDITOR=ON), Start MCP and the editor log.")
        time.sleep(0.25)
    # Launch only this CLI session with the server. Keep the token out of argv and config files.
    return subprocess.call([
        codex, "-c", f"mcp_servers.ikigai.url='http://127.0.0.1:{port}/mcp'",
        "-c", f"mcp_servers.ikigai.bearer_token_env_var='{variable}'",
        "-c", "mcp_servers.ikigai.enabled=true", "-c", "mcp_servers.ikigai.required=true",
    ], env=environment, cwd=ROOT)


if __name__ == "__main__":
    raise SystemExit(main())
