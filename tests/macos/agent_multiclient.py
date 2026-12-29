#!/usr/bin/env python3
"""End-to-end verification of Koma's multi-client Agent & MCP upgrades:
1. --mcp-config across all 5 ecosystems: Claude/Cursor, Codex (TOML), WorkBuddy, Doubao HTTP, and all-bundle.
2. --toolset grouping (all 9/28, essential 6/10, catalog 5/12) + MCP tool annotations (readOnlyHint/destructiveHint).
3. MCP stdio protocol upgrades: prompts/list, prompts/get, resources/list, and lenient post-initialize calls.
4. Native loopback Streamable HTTP MCP server (--mcp-http):
   - GET /health
   - 401 Unauthorized on missing/wrong Bearer token
   - 403 Forbidden on cross-site Origin (DNS rebinding / CSRF guard)
   - 405 Method Not Allowed on GET /mcp
   - POST /mcp initialize -> Mcp-Session-Id + capabilities.prompts/tools
   - POST /mcp notifications/initialized -> 202 Accepted
   - POST /mcp tools/list, prompts/list, prompts/get, tools/call (koma_describe, koma_preview JPEG, koma_export TIFF)
   - DELETE /mcp -> 204 No Content
5. Zero-dependency multi-client installer (scripts/install_agent_integration.py) in isolated temp $HOME:
   - Non-destructive merge preserving existing servers in Claude, Codex TOML, Cursor, WorkBuddy
   - Doubao Streamable HTTP config + executable launcher + Skill install + clean --uninstall
"""
import base64
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import urllib.error
import urllib.request

from PIL import Image, ImageStat

ROOT = Path(__file__).resolve().parents[2]


def http_req(url: str, method: str = "GET", headers: dict | None = None, body: bytes | None = None):
    req = urllib.request.Request(url, data=body, headers=headers or {}, method=method)
    try:
        with urllib.request.urlopen(req, timeout=15) as resp:
            return resp.status, dict(resp.headers.items()), resp.read()
    except urllib.error.HTTPError as exc:
        return exc.code, dict(exc.headers.items()), exc.read()


def verify_mcp_config_and_stdio(app: Path, src: Path, dst: Path):
    exe = app / "Contents/MacOS/Koma"
    env = dict(os.environ, CHROMAFILM_LIBRARY_DIR=str(dst / "no-lib"))

    # 1. Default --mcp-config remains 100% backward compatible
    cfg_default = json.loads(subprocess.check_output([exe, "--mcp-config", src, dst], env=env))
    assert cfg_default["mcpServers"]["koma"]["args"][0] == "--mcp"
    assert len(cfg_default["mcpServers"]["koma"]["args"]) == 3

    # 2. Codex TOML config
    cfg_codex = subprocess.check_output([exe, "--mcp-config", src, dst, "--include-images", "--editor", "--client", "codex"], text=True, env=env)
    assert "[mcp_servers.koma]" in cfg_codex and "--editor" in cfg_codex and "--include-images" in cfg_codex

    # 3. WorkBuddy stdio JSON config
    cfg_wb = json.loads(subprocess.check_output([exe, "--mcp-config", src, dst, "--include-images", "--client", "workbuddy"], env=env))
    wb_srv = cfg_wb["mcpServers"]["koma"]
    assert wb_srv["type"] == "stdio" and "--include-images" in wb_srv["args"]

    # 4. Doubao Streamable HTTP config (defaults to essential toolset)
    cfg_db = json.loads(subprocess.check_output([exe, "--mcp-config", src, dst, "--editor", "--client", "doubao", "--port", "47299", "--token", "tok123"], env=env))
    assert cfg_db["transport"] == "streamable-http"
    assert cfg_db["connector"]["url"] == "http://127.0.0.1:47299/mcp"
    assert cfg_db["connector"]["headers"]["Authorization"] == "Bearer tok123"
    assert "--toolset" in cfg_db["localServerCommand"]["args"] and "essential" in cfg_db["localServerCommand"]["args"]

    # 4b. DeepSeek Harness (@deepseek-ai/dsh) Cordis YAML config (both deepseek & dsh aliases)
    cfg_dsh = subprocess.check_output([exe, "--mcp-config", src, dst, "--editor", "--client", "deepseek"], text=True, env=env)
    cfg_dsh_alias = subprocess.check_output([exe, "--mcp-config", src, dst, "--editor", "--client", "dsh"], text=True, env=env)
    assert cfg_dsh == cfg_dsh_alias
    assert "@deepseek-ai/dsh-mcp-client" in cfg_dsh and "serverName: koma" in cfg_dsh and "transport: stdio" in cfg_dsh
    assert "Data-Only Fallback" in cfg_dsh and "profiles/desktop/cordis.patch.yml" in cfg_dsh

    # 5. All-in-one bundle
    cfg_all = json.loads(subprocess.check_output([exe, "--mcp-config", src, dst, "--client", "all"], env=env))
    assert {"claude_and_cursor", "workbuddy", "codex_toml", "deepseek_harness_yaml", "doubao_http"} <= set(cfg_all.keys())

    # 6. Stdio MCP: prompts/list, prompts/get, resources/list, tool annotations, text-only instructions, null-field interop & --toolset
    for toolset, editor, expected_count in (
        ("essential", False, 6),
        ("essential", True, 10),
        ("catalog", False, 5),
        ("catalog", True, 12),
    ):
        cmd = [exe, "--mcp", src, dst, "--toolset", toolset] + (["--editor"] if editor else [])
        reqs = [
            {"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"protocolVersion": "2025-11-25"}},
            {"jsonrpc": "2.0", "method": "notifications/initialized"},
            {"jsonrpc": "2.0", "id": 2, "method": "tools/list", "params": None},
            {"jsonrpc": "2.0", "id": 3, "method": "prompts/list", "params": None},
            {"jsonrpc": "2.0", "id": 4, "method": "prompts/get", "params": {"name": "darkroom_grade", "arguments": {"style": "Portra 400"}}},
            {"jsonrpc": "2.0", "id": 5, "method": "resources/list"},
            {"jsonrpc": "2.0", "id": 6, "method": "tools/call", "params": {"name": "koma_describe", "arguments": None}},
        ]
        if toolset == "essential" and not editor:
            reqs.append({
                "jsonrpc": "2.0", "id": 7, "method": "tools/call",
                "params": {"name": "koma_analyze", "arguments": {"input": "sample.png", "reference": None, "edit": None}}
            })
        res = subprocess.run(cmd, input="\n".join(json.dumps(r) for r in reqs) + "\n",
                             text=True, capture_output=True, check=True, env=env, timeout=30)
        lines = [json.loads(l) for l in res.stdout.splitlines() if l.strip()]
        assert len(lines) == (7 if (toolset == "essential" and not editor) else 6), lines
        init_res = lines[0]["result"]
        assert "prompts" in init_res["capabilities"] and "tools" in init_res["capabilities"]
        assert "Data-Only Fallback Mode" in init_res["instructions"]
        tools = lines[1]["result"]["tools"]
        assert len(tools) == expected_count, (toolset, editor, len(tools))
        for t in tools:
            ann = t["annotations"]
            assert ann["destructiveHint"] is False and ann["openWorldHint"] is False
            if t["name"] in ("koma_describe", "koma_analyze", "koma_preview", "koma_editor_state", "koma_editor_preview"):
                assert ann["readOnlyHint"] is True, t["name"]
        prompts = lines[2]["result"]["prompts"]
        assert len(prompts) == (5 if editor else 3)
        prompt_msg = lines[3]["result"]["messages"][0]["content"]["text"]
        assert "Portra 400" in prompt_msg
        assert lines[4]["result"]["resources"] == []
        assert not lines[5]["result"]["isError"]
        desc_text_only = json.loads(lines[5]["result"]["content"][0]["text"])
        assert desc_text_only["agentMode"] == "data_only_degraded"
        assert desc_text_only["capabilities"]["dataTrack"] is True and desc_text_only["capabilities"]["visualTrack"] is False
        assert "vision-capable" in desc_text_only["visionGuidance"]
        if toolset == "essential" and not editor:
            assert not lines[6]["result"]["isError"]
            an = json.loads(lines[6]["result"]["content"][0]["text"])
            assert an["ok"] and "diagnostics" in an

    print("PASS Multi-Client --mcp-config (Claude/Cursor/Codex/WorkBuddy/DeepSeek/Doubao), --toolset, prompts, null-interop & annotations")


def verify_streamable_http(app: Path, src: Path, dst: Path):
    exe = app / "Contents/MacOS/Koma"
    env = dict(os.environ, CHROMAFILM_LIBRARY_DIR=str(dst / "no-lib"))
    cmd = [exe, "--mcp-http", src, dst, "--include-images", "--toolset", "essential", "--port", "0"]
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=env)
    try:
        ready_line = proc.stdout.readline()
        assert ready_line, f"HTTP MCP server failed to emit readiness JSON: {proc.stderr.read()}"
        ready = json.loads(ready_line)
        assert ready["ok"] and ready["transport"] == "streamable-http" and ready["tools"] == 6
        url = ready["url"]
        health_url = ready["healthUrl"]
        token = ready["token"]
        assert url.startswith("http://127.0.0.1:") and len(token) >= 32

        # 1. GET /health
        st, _, body = http_req(health_url, "GET")
        assert st == 200 and json.loads(body)["server"] == "koma"

        # 2. Missing / wrong Bearer token -> 401
        st, _, _ = http_req(url, "POST", {"Content-Type": "application/json"}, b'{"jsonrpc":"2.0","id":1,"method":"ping"}')
        assert st == 401, st
        st, _, _ = http_req(url, "POST", {"Content-Type": "application/json", "Authorization": "Bearer wrong"}, b'{"jsonrpc":"2.0","id":1,"method":"ping"}')
        assert st == 401, st

        auth_hdrs = {"Content-Type": "application/json", "Authorization": f"Bearer {token}"}

        # 3. Cross-site Origin & localhost prefix-spoofing -> 403 (DNS rebinding / CSRF guard)
        for bad_origin in ("https://evil.example", "http://localhost.evil.com", "http://127.0.0.1.evil.com", "http://localhost:badport"):
            st, _, _ = http_req(url, "POST", dict(auth_hdrs, Origin=bad_origin), b'{"jsonrpc":"2.0","id":1,"method":"ping"}')
            assert st == 403, (bad_origin, st)

        # 4. GET /mcp -> 405 Method Not Allowed (per MCP Streamable HTTP spec)
        st, _, _ = http_req(url, "GET", {"Authorization": f"Bearer {token}"})
        assert st == 405, st

        # 5. POST /mcp initialize -> 200 + Mcp-Session-Id
        init_payload = json.dumps({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"protocolVersion": "2025-11-25"}}).encode()
        st, hdrs, body = http_req(url, "POST", auth_hdrs, init_payload)
        assert st == 200, (st, body)
        hdrs_lower = {k.lower(): v for k, v in hdrs.items()}
        sid = hdrs_lower.get("mcp-session-id")
        assert sid and len(sid) >= 16, hdrs
        init_resp = json.loads(body)["result"]
        assert init_resp["serverInfo"]["name"] == "koma" and "prompts" in init_resp["capabilities"]

        sess_hdrs = dict(auth_hdrs, **{"Mcp-Session-Id": sid})

        # 6. notifications/initialized -> 202 Accepted
        notif_payload = json.dumps({"jsonrpc": "2.0", "method": "notifications/initialized"}).encode()
        st, _, _ = http_req(url, "POST", sess_hdrs, notif_payload)
        assert st == 202, st

        # 7. tools/list -> 6 essential tools (both with Mcp-Session-Id AND stateless without Mcp-Session-Id + IPv6 Host header)
        st, _, body = http_req(url, "POST", sess_hdrs, json.dumps({"jsonrpc": "2.0", "id": 2, "method": "tools/list"}).encode())
        assert st == 200
        tools = json.loads(body)["result"]["tools"]
        assert len(tools) == 6 and {t["name"] for t in tools} == {
            "koma_describe", "koma_list_photos", "koma_analyze", "koma_auto_grade", "koma_preview", "koma_export"
        }
        st_stateless, _, body_stateless = http_req(
            url, "POST", dict(auth_hdrs, Host=f"[::1]:{ready['port']}"),
            json.dumps({"jsonrpc": "2.0", "id": 22, "method": "tools/list", "params": None}).encode()
        )
        assert st_stateless == 200 and len(json.loads(body_stateless)["result"]["tools"]) == 6, (st_stateless, body_stateless)

        # 8. prompts/list & prompts/get
        st, _, body = http_req(url, "POST", sess_hdrs, json.dumps({"jsonrpc": "2.0", "id": 3, "method": "prompts/list"}).encode())
        assert st == 200 and len(json.loads(body)["result"]["prompts"]) == 3

        # 9. tools/call koma_describe & koma_preview (with inline JPEG!) & koma_export (TIFF)
        st, _, body = http_req(url, "POST", sess_hdrs, json.dumps({
            "jsonrpc": "2.0", "id": 4, "method": "tools/call",
            "params": {"name": "koma_describe", "arguments": {}}
        }).encode())
        assert st == 200
        desc = json.loads(json.loads(body)["result"]["content"][0]["text"])
        assert desc["transport"] == "streamable-http" and desc["toolset"] == "essential" and desc["capabilities"]["httpTransport"]
        assert desc["agentMode"] == "dual_track_vision"
        assert desc["capabilities"]["dataTrack"] is True and desc["capabilities"]["visualTrack"] is True

        st, _, body = http_req(url, "POST", sess_hdrs, json.dumps({
            "jsonrpc": "2.0", "id": 5, "method": "tools/call",
            "params": {"name": "koma_preview", "arguments": {
                "input": "sample.png",
                "edit": {"recipeId": "portra400_documentary", "outputMode": 1},
                "maxEdge": 640
            }}
        }).encode())
        assert st == 200
        prev_res = json.loads(body)["result"]
        assert not prev_res["isError"] and len(prev_res["content"]) == 2
        assert prev_res["content"][1]["type"] == "image" and prev_res["content"][1]["mimeType"] == "image/jpeg"
        assert base64.b64decode(prev_res["content"][1]["data"]).startswith(b"\xff\xd8")

        st, _, body = http_req(url, "POST", sess_hdrs, json.dumps({
            "jsonrpc": "2.0", "id": 6, "method": "tools/call",
            "params": {"name": "koma_export", "arguments": {
                "input": "sample.png", "output": "http_out.tiff",
                "edit": {"recipeId": "gold200_vintage"}
            }}
        }).encode())
        assert st == 200
        exp = json.loads(json.loads(body)["result"]["content"][0]["text"])
        assert exp["ok"] and (dst / exp["output"]).stat().st_size > 1000
        assert exp["appliedRecipe"] == "gold200_vintage" and exp["usedDefaultEdit"] is False
        assert exp.get("outputPath") and Path(exp["outputPath"]).is_file()
        assert "warning" not in exp

        # 9b. Stateless koma_export guard: omitting edit still works (backward-compat)
        #     but MUST explicitly report usedDefaultEdit=True, appliedRecipe='none' & warning!
        st, _, body = http_req(url, "POST", sess_hdrs, json.dumps({
            "jsonrpc": "2.0", "id": 7, "method": "tools/call",
            "params": {"name": "koma_export", "arguments": {
                "input": "sample.png", "output": "http_ungraded.jpg"
            }}
        }).encode())
        assert st == 200
        exp_warn = json.loads(json.loads(body)["result"]["content"][0]["text"])
        assert exp_warn["ok"] and exp_warn["usedDefaultEdit"] is True and exp_warn["appliedRecipe"] == "none"
        assert "UNGRADED" in exp_warn.get("warning", "") and Path(exp_warn["outputPath"]).is_file()

        # 10. DELETE /mcp -> 204 No Content
        st, _, _ = http_req(url, "DELETE", {"Authorization": f"Bearer {token}", "Mcp-Session-Id": sid})
        assert st == 204, st

        print("PASS Loopback Streamable HTTP MCP (auth, Origin guard, session, prompts, inline JPEG & TIFF export)")
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()


def verify_installer(app: Path):
    # Verify Koma.app is self-contained with bundled installer + SKILL.md inside Contents/Resources/agent/
    bundled_installer = app / "Contents/Resources/agent/install_agent_integration.py"
    bundled_skill = app / "Contents/Resources/agent/SKILL.md"
    assert bundled_installer.is_file() and bundled_skill.is_file(), "Missing bundled agent assets in Koma.app"

    with tempfile.TemporaryDirectory(prefix="koma-installer-") as td:
        fake_home = Path(td) / "home"
        fake_home.mkdir()
        src = Path(td) / "in"
        dst = Path(td) / "out"

        # Pre-seed existing configs to verify non-destructive merge & .bak-koma backups!
        (fake_home / ".claude.json").write_text(json.dumps({"mcpServers": {"other": {"command": "echo"}}}), encoding="utf-8")
        (fake_home / "Library/Application Support/Claude").mkdir(parents=True)
        (fake_home / "Library/Application Support/Claude/claude_desktop_config.json").write_text(
            json.dumps({"preferences": {"theme": "dark"}}), encoding="utf-8"
        )
        (fake_home / ".codex").mkdir()
        (fake_home / ".codex/config.toml").write_text('[mcp_servers.keepme]\ncommand = "foo"\n', encoding="utf-8")
        (fake_home / ".workbuddy").mkdir()
        (fake_home / ".workbuddy/mcp.json").write_text(json.dumps({"mcpServers": {"tencent-map": {"command": "node"}}}), encoding="utf-8")
        (fake_home / ".dsh/profiles/desktop").mkdir(parents=True)
        (fake_home / ".dsh/profiles/desktop/cordis.patch.yml").write_text("- insert:\n    - id: mcp-desktop-other\n      name: '@deepseek-ai/dsh-mcp-client'\n", encoding="utf-8")
        (fake_home / ".dsh/profiles/web").mkdir(parents=True)
        (fake_home / ".dsh/profiles/web/cordis.patch.yml").write_text("- insert:\n    - id: mcp-web-other\n      name: '@deepseek-ai/dsh-mcp-client'\n", encoding="utf-8")
        (fake_home / ".gemini").mkdir()
        (fake_home / ".gemini/settings.json").write_text(json.dumps({"mcpServers": {"keep-gemini": {"command": "echo"}}}), encoding="utf-8")
        (fake_home / ".config/opencode").mkdir(parents=True)
        (fake_home / ".config/opencode/opencode.json").write_text(json.dumps({"mcp": {"keep-oc": {"type": "local", "command": ["echo"]}}}), encoding="utf-8")

        # Verify --list-detected works cleanly in isolated home
        det = json.loads(subprocess.check_output([
            sys.executable, "-B", str(bundled_installer),
            "--list-detected", "--home", str(fake_home)
        ], text=True))
        assert det["ok"] and set(det["detected"]) == {"claude", "codex", "workbuddy", "deepseek", "gemini", "opencode"}

        # Run bundled installer WITHOUT --app (must auto-resolve its enclosing Koma.app!)
        res = subprocess.run([
            sys.executable, "-B", str(bundled_installer),
            "--input", str(src), "--output", str(dst),
            "--client", "all", "--home", str(fake_home)
        ], capture_output=True, text=True, check=True)
        out = json.loads(res.stdout)
        assert out["ok"] and out["visionMode"] == "dual_track_vision" and out["modeGuidance"]["recommended"] is True
        assert set(out["clients"].keys()) == {"claude", "codex", "cursor", "workbuddy", "deepseek", "doubao", "gemini", "opencode"}

        # Backups created before modifying existing configs
        assert (fake_home / ".workbuddy/mcp.json.bak-koma").is_file()
        assert (fake_home / ".dsh/profiles/desktop/cordis.patch.yml.bak-koma").is_file()
        assert (fake_home / ".claude.json.bak-koma").is_file()
        assert (fake_home / "Library/Application Support/Claude/claude_desktop_config.json.bak-koma").is_file()
        assert (fake_home / ".codex/config.toml.bak-koma").is_file()
        assert (fake_home / ".gemini/settings.json.bak-koma").is_file()
        assert (fake_home / ".config/opencode/opencode.json.bak-koma").is_file()

        # Existing entries preserved + Koma merged (including Claude Desktop, Codex timeouts, Gemini CLI, OpenCode!)
        claude_cfg = json.loads((fake_home / ".claude.json").read_text(encoding="utf-8"))
        assert "other" in claude_cfg["mcpServers"] and "koma" in claude_cfg["mcpServers"]
        assert claude_cfg["mcpServers"]["koma"]["command"] == str(app / "Contents/MacOS/Koma")
        claude_desk = json.loads((fake_home / "Library/Application Support/Claude/claude_desktop_config.json").read_text(encoding="utf-8"))
        assert claude_desk["preferences"]["theme"] == "dark" and "koma" in claude_desk["mcpServers"]
        codex_toml = (fake_home / ".codex/config.toml").read_text(encoding="utf-8")
        assert "[mcp_servers.keepme]" in codex_toml and "[mcp_servers.koma]" in codex_toml and "tool_timeout_sec = 180" in codex_toml
        wb_cfg = json.loads((fake_home / ".workbuddy/mcp.json").read_text(encoding="utf-8"))
        assert "tencent-map" in wb_cfg["mcpServers"] and wb_cfg["mcpServers"]["koma"]["type"] == "stdio"
        gem_cfg = json.loads((fake_home / ".gemini/settings.json").read_text(encoding="utf-8"))
        assert "keep-gemini" in gem_cfg["mcpServers"] and "koma" in gem_cfg["mcpServers"]
        oc_cfg = json.loads((fake_home / ".config/opencode/opencode.json").read_text(encoding="utf-8"))
        assert "keep-oc" in oc_cfg["mcp"] and oc_cfg["mcp"]["koma"]["type"] == "local"
        assert oc_cfg["mcp"]["koma"]["command"][0] == str(app / "Contents/MacOS/Koma")
        dsh_desk = (fake_home / ".dsh/profiles/desktop/cordis.patch.yml").read_text(encoding="utf-8")
        dsh_web = (fake_home / ".dsh/profiles/web/cordis.patch.yml").read_text(encoding="utf-8")
        assert "id: mcp-desktop-other" in dsh_desk and "id: mcp-koma" in dsh_desk and "@deepseek-ai/dsh-mcp-client" in dsh_desk
        assert "id: mcp-web-other" in dsh_web and "id: mcp-koma" in dsh_web
        assert (fake_home / ".dsh/skills/koma-darkroom/SKILL.md").is_file()
        assert (fake_home / ".workbuddy/skills/koma-darkroom/SKILL.md").is_file()
        assert (fake_home / ".cursor/rules/koma-darkroom.mdc").is_file()
        assert (fake_home / ".codex/skills/koma-darkroom/SKILL.md").is_file()
        assert (fake_home / ".claude/skills/koma-darkroom/SKILL.md").is_file()
        db_cfg = json.loads((fake_home / ".koma/doubao-http-mcp.json").read_text(encoding="utf-8"))
        assert db_cfg["toolset"] == "essential" and db_cfg["url"].startswith("http://127.0.0.1:")
        assert (fake_home / ".koma/Start-Koma-Doubao-MCP.command").is_file()

        # Verify clean --uninstall preserves non-Koma servers
        subprocess.run([
            sys.executable, "-B", str(bundled_installer),
            "--client", "all", "--home", str(fake_home), "--uninstall"
        ], capture_output=True, text=True, check=True)
        assert "other" in json.loads((fake_home / ".claude.json").read_text(encoding="utf-8"))["mcpServers"]
        assert "koma" not in json.loads((fake_home / ".claude.json").read_text(encoding="utf-8"))["mcpServers"]
        assert "[mcp_servers.keepme]" in (fake_home / ".codex/config.toml").read_text(encoding="utf-8")
        assert "[mcp_servers.koma]" not in (fake_home / ".codex/config.toml").read_text(encoding="utf-8")
        assert "tencent-map" in json.loads((fake_home / ".workbuddy/mcp.json").read_text(encoding="utf-8"))["mcpServers"]
        assert "koma" not in json.loads((fake_home / ".workbuddy/mcp.json").read_text(encoding="utf-8"))["mcpServers"]
        dsh_desk_after = (fake_home / ".dsh/profiles/desktop/cordis.patch.yml").read_text(encoding="utf-8")
        dsh_web_after = (fake_home / ".dsh/profiles/web/cordis.patch.yml").read_text(encoding="utf-8")
        assert "id: mcp-desktop-other" in dsh_desk_after and "id: mcp-koma" not in dsh_desk_after
        assert "id: mcp-web-other" in dsh_web_after and "id: mcp-koma" not in dsh_web_after
        assert "keep-gemini" in json.loads((fake_home / ".gemini/settings.json").read_text(encoding="utf-8"))["mcpServers"]
        assert "koma" not in json.loads((fake_home / ".gemini/settings.json").read_text(encoding="utf-8"))["mcpServers"]
        assert "keep-oc" in json.loads((fake_home / ".config/opencode/opencode.json").read_text(encoding="utf-8"))["mcp"]
        assert "koma" not in json.loads((fake_home / ".config/opencode/opencode.json").read_text(encoding="utf-8"))["mcp"]
        assert "koma" not in json.loads((fake_home / "Library/Application Support/Claude/claude_desktop_config.json").read_text(encoding="utf-8"))["mcpServers"]
        assert not (fake_home / ".dsh/skills/koma-darkroom/SKILL.md").exists()
        assert not (fake_home / ".koma/doubao-http-mcp.json").exists()

    print("PASS Multi-Client Installer (8 Desktop+CLI ecosystems: Claude/Codex/Cursor/WorkBuddy/DeepSeek/Doubao/Gemini/OpenCode)")


def verify_koma_cli(app: Path):
    """End-to-end test of bundled `koma` CLI and `Koma --cli` entry with real pixel-delta verification."""
    exe = app / "Contents/MacOS/Koma"
    bundled_cli = app / "Contents/Resources/cli/koma"
    assert bundled_cli.is_file(), "Missing bundled CLI inside Koma.app/Contents/Resources/cli/koma"

    # 1. `Koma --cli stocks --json` (native binary CLI dispatch!)
    stocks = json.loads(subprocess.check_output([str(exe), "--cli", "--json", "stocks"], text=True))
    assert stocks["ok"] and stocks["count"] == 35

    # 2. `koma doctor --json` (verifies signature, 35 stocks, Metal GPU pixel delta!)
    doc = json.loads(subprocess.check_output([sys.executable, "-B", str(bundled_cli), "--json", "doctor"], text=True))
    assert doc["ok"] and doc["signed"] and doc["stockCount"] == 35 and doc["metalGradingSmoke"]["effective"]

    with tempfile.TemporaryDirectory(prefix="koma-cli-e2e-") as td:
        root = Path(td)
        in_dir = root / "in"
        out_dir = root / "out"
        in_dir.mkdir(); out_dir.mkdir()
        src_img = in_dir / "scene.png"
        # Create a non-uniform gradient photo so grading/contrast/film have strong measurable pixel effect
        im = Image.new("RGB", (320, 240))
        px = im.load()
        for y in range(240):
            for x in range(320):
                px[x, y] = (min(255, int(60 + x * 0.55)), min(255, int(75 + y * 0.6)), min(255, int(55 + (x + y) * 0.3)))
        im.save(src_img)
        orig_mean = ImageStat.Stat(im).mean

        # 3. `koma grade` with film stock + EV + paper + grading -> verify real pixel change!
        graded_out = out_dir / "graded_portra.jpg"
        g_res = json.loads(subprocess.check_output([
            sys.executable, "-B", str(bundled_cli), "--json",
            "grade", str(src_img), "-o", str(graded_out),
            "--recipe", "portra400_documentary", "--ev", "0.5", "--paper", "glossy",
            "--contrast", "0.2", "--temp", "0.15", "--quality", "92"
        ], text=True))
        assert g_res["ok"] and g_res["appliedRecipe"] == "portra400_documentary" and g_res["usedDefaultEdit"] is False
        assert Path(g_res["outputPath"]).is_file()
        graded_mean = ImageStat.Stat(Image.open(g_res["outputPath"])).mean
        assert sum(abs(a - b) for a, b in zip(orig_mean, graded_mean)) > 15.0, (orig_mean, graded_mean)

        # 4. `koma auto-grade` with direct full-res export & compare proof
        ag_out = out_dir / "auto_graded.jpg"
        ag_proof = out_dir / "auto_compare.jpg"
        ag_res = json.loads(subprocess.check_output([
            sys.executable, "-B", str(bundled_cli), "--json",
            "auto-grade", str(src_img), "--intent", "editorial_film",
            "-o", str(ag_out), "--proof", str(ag_proof)
        ], text=True))
        assert ag_res["ok"] and ag_res["export"]["usedDefaultEdit"] is False
        assert Path(ag_res["outputPath"]).is_file() and Path(ag_res["proofPath"]).is_file()

        # 5. `koma preview --mode scopes`, `koma lut`, `koma batch`, `koma cull`, `koma install-cli`
        scopes_out = out_dir / "scopes.jpg"
        pr_res = json.loads(subprocess.check_output([
            sys.executable, "-B", str(bundled_cli), "--json",
            "preview", str(src_img), "-o", str(scopes_out), "--mode", "scopes", "--recipe", "gold200_vintage"
        ], text=True))
        assert pr_res["ok"] and Path(pr_res["outputPath"]).is_file()

        lut_out = out_dir / "look.cube"
        lut_res = json.loads(subprocess.check_output([
            sys.executable, "-B", str(bundled_cli), "--json",
            "lut", "-o", str(lut_out), "--recipe", "portra400_documentary", "--size", "17"
        ], text=True))
        assert lut_res["ok"] and Path(lut_res["outputPath"]).is_file()

        batch_dir = root / "batch_out"
        b_res = json.loads(subprocess.check_output([
            sys.executable, "-B", str(bundled_cli), "--json",
            "batch", str(in_dir), "-o", str(batch_dir), "--recipe", "acros100ii_bw", "--format", "jpg"
        ], text=True))
        assert b_res["ok"] and b_res["exportedCount"] == 1
        # Verify Acros B&W actually desaturated the output!
        bw_img = Image.open(b_res["items"][0]["outputPath"])
        bw_means = ImageStat.Stat(bw_img).mean
        assert max(bw_means) - min(bw_means) < 6.0, bw_means

        cull_res = json.loads(subprocess.check_output([
            sys.executable, "-B", str(bundled_cli), "--json", "cull", str(in_dir)
        ], text=True))
        assert cull_res["ok"] and cull_res["evaluatedCount"] == 1

        fake_bin = root / "bin"
        ic_res = json.loads(subprocess.check_output([
            sys.executable, "-B", str(bundled_cli), "--json", "install-cli", "--bin-dir", str(fake_bin)
        ], text=True))
        assert ic_res["ok"] and (fake_bin / "koma").is_symlink()
        # Run installed symlink directly!
        via_link = json.loads(subprocess.check_output([str(fake_bin / "koma"), "--json", "describe"], text=True))
        assert via_link["ok"] and via_link["renderVersion"] == 9

    print("PASS Koma CLI (`koma` + `Koma --cli`: stocks, doctor, grade, auto-grade, preview, lut, batch B&W delta, cull, install-cli)")


def main():
    app = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="koma-multiclient-") as td:
        src = Path(td) / "in"
        dst = Path(td) / "out"
        src.mkdir()
        dst.mkdir()
        Image.new("RGB", (320, 240), (135, 110, 92)).save(src / "sample.png")
        verify_mcp_config_and_stdio(app, src, dst)
        verify_streamable_http(app, src, dst)
    verify_installer(app)
    verify_koma_cli(app)
    print("ALL MULTI-CLIENT AGENT & CLI TESTS PASSED!")


if __name__ == "__main__":
    main()
