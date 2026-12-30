#!/usr/bin/env python3
"""Zero-dependency multi-client installer for Koma MCP & Darkroom Skill.

Supports:
  - Claude Desktop & Claude Code CLI (~/Library/Application Support/Claude/claude_desktop_config.json + ~/.claude.json + ~/.claude/skills/koma-darkroom/SKILL.md)
  - Codex Desktop & CLI (~/.codex/config.toml with safe startup/tool timeouts + ~/.codex/skills/koma-darkroom/SKILL.md)
  - Cursor Desktop & CLI (~/.cursor/mcp.json + ~/.cursor/rules/koma-darkroom.mdc + ~/.cursor/skills/koma-darkroom/SKILL.md)
  - WorkBuddy / CodeBuddy (Tencent) (~/.workbuddy/mcp.json + ~/.codebuddy/mcp.json + skills)
  - DeepSeek Harness Desktop (DSH NEXT) & CLI (@deepseek-ai/dsh) (~/.dsh/profiles/{desktop,web}/cordis.patch.yml + ~/.dsh/skills/koma-darkroom/SKILL.md)
  - Doubao Workbench / Desktop (豆包工作台) (Streamable HTTP launcher + ~/.koma/doubao-http-mcp.json + Skill)
  - Gemini CLI (~/.gemini/settings.json + ~/.gemini/skills/koma-darkroom/SKILL.md)
  - OpenCode CLI (~/.config/opencode/opencode.json + ~/.config/opencode/skills/koma-darkroom/SKILL.md)

Always merges non-destructively and creates a one-time *.bak-koma backup before touching any existing config.
"""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import re
import secrets
import shutil
import stat
import sys

ALL_CLIENTS = ("claude", "codex", "cursor", "workbuddy", "deepseek", "doubao", "gemini", "opencode")
CLIENT_ALIASES = {
    "dsh": "deepseek",
    "deepseek-harness": "deepseek",
    "claude-desktop": "claude",
    "claude-code": "claude",
    "codebuddy": "workbuddy",
    "gemini-cli": "gemini",
}


def find_skill_source(script_path: Path) -> Path:
    candidates = [
        script_path.resolve().parent / "SKILL.md",
        script_path.resolve().parents[1] / "sdk/skills/koma-darkroom/SKILL.md",
        Path.cwd() / "sdk/skills/koma-darkroom/SKILL.md",
        Path.cwd() / "SKILL.md",
    ]
    for p in candidates:
        if p.is_file():
            return p
    raise FileNotFoundError("Could not locate koma-darkroom SKILL.md")


def find_app_bundle(explicit: str | None, script_path: Path | None = None) -> Path:
    if os.name == "nt":
        root = Path(explicit).expanduser().resolve() if explicit else Path(script_path or __file__).resolve().parents[1]
        if root.name.lower() == "koma.exe":
            root = root.parent
        if (root / "Koma.exe").is_file():
            return root
        raise FileNotFoundError("Pass --app with the Koma installation directory.")
    if explicit:
        p = Path(explicit).expanduser().resolve()
        if (p / "Contents/MacOS/Koma").is_file():
            return p
        raise FileNotFoundError(f"Koma binary not found inside: {p}")
    candidates: list[Path] = []
    if script_path is not None:
        resolved = script_path.resolve()
        # Self-contained invocation from Koma.app/Contents/Resources/agent/install_agent_integration.py
        if len(resolved.parents) >= 4 and resolved.parents[3].suffix == ".app":
            candidates.append(resolved.parents[3])
        if (resolved.parent / "Koma.app").is_dir():
            candidates.append(resolved.parent / "Koma.app")
    candidates.extend([
        Path("/Applications/Koma.app"),
        Path.cwd() / "Koma.app",
        Path.cwd() / "build/release/Koma.app",
        Path.cwd() / "build/Koma.app",
    ])
    for candidate in candidates:
        if (candidate / "Contents/MacOS/Koma").is_file():
            return candidate.resolve()
    raise FileNotFoundError("Could not locate Koma.app. Pass --app /path/to/Koma.app.")


def backup_once(path: Path, dry_run: bool) -> None:
    if dry_run or not path.is_file():
        return
    bak = path.with_name(path.name + ".bak-koma")
    if not bak.exists():
        if os.name == "nt":
            with path.open("rb") as src, bak.open("xb") as dest:
                shutil.copyfileobj(src, dest)
        else:
            shutil.copy2(path, bak)


def stdio_args(input_dir: Path, output_dir: Path, include_images: bool, editor: bool, toolset: str) -> list[str]:
    args = ["--mcp", str(input_dir), str(output_dir)]
    if include_images:
        args.append("--include-images")
    if editor:
        args.append("--editor")
    if toolset and toolset != "all":
        args.extend(["--toolset", toolset])
    return args


def merge_json_mcp(cfg_path: Path, entry: dict | None, dry_run: bool, root_key: str = "mcpServers") -> str:
    data: dict = {}
    if cfg_path.is_file():
        try:
            loaded = json.loads(cfg_path.read_text(encoding="utf-8"))
            if not isinstance(loaded, dict):
                raise ValueError("Expected a JSON object")
            data = loaded
        except Exception as exc:
            raise RuntimeError(f"Refusing to overwrite invalid JSON in {cfg_path}: {exc}") from exc

    servers = data.get(root_key)
    if root_key in data and not isinstance(servers, dict):
        raise ValueError(f"Expected an object in {cfg_path} under {root_key}")
    if not isinstance(servers, dict):
        servers = {}
        data[root_key] = servers

    if entry is None:
        if "koma" not in servers:
            return f"unchanged (not present): {cfg_path}"
        del servers["koma"]
        action = f"removed koma from {cfg_path}"
    else:
        servers["koma"] = entry
        action = f"merged {root_key}.koma into {cfg_path}"

    if not dry_run:
        backup_once(cfg_path, dry_run)
        cfg_path.parent.mkdir(parents=True, exist_ok=True)
        cfg_path.write_text(json.dumps(data, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    return action


def toml_escape(s: str) -> str:
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def merge_codex_toml(toml_path: Path, exe: str | None, args: list[str] | None, dry_run: bool) -> str:
    existing = toml_path.read_text(encoding="utf-8") if toml_path.is_file() else ""
    section_re = re.compile(r"(?ms)^\[mcp_servers\.koma\]\s*\n.*?(?=^\[|\Z)")

    if exe is None:
        if not section_re.search(existing):
            return f"unchanged (not present): {toml_path}"
        updated = section_re.sub("", existing).rstrip() + ("\n" if existing.strip() else "")
        action = f"removed [mcp_servers.koma] from {toml_path}"
    else:
        quoted_args = ", ".join(toml_escape(a) for a in (args or []))
        block = (
            f"[mcp_servers.koma]\n"
            f"command = {toml_escape(exe)}\n"
            f"args = [{quoted_args}]\n"
            f"startup_timeout_sec = 30\n"
            f"tool_timeout_sec = 180\n"
        )
        if section_re.search(existing):
            updated = section_re.sub(lambda _: block + "\n", existing, count=1)
        else:
            sep = "" if (not existing or existing.endswith("\n\n")) else ("\n" if existing.endswith("\n") else "\n\n")
            updated = existing + sep + block
        action = f"merged [mcp_servers.koma] into {toml_path}"

    if not dry_run:
        backup_once(toml_path, dry_run)
        toml_path.parent.mkdir(parents=True, exist_ok=True)
        toml_path.write_text(updated, encoding="utf-8")
    return action


def install_skill(src_skill: Path, dst_path: Path, cursor_mdc: bool, uninstall: bool, dry_run: bool) -> str:
    if uninstall:
        if not dst_path.exists():
            return f"unchanged (not present): {dst_path}"
        if not dry_run:
            dst_path.unlink()
            if dst_path.parent.name == "koma-darkroom":
                try:
                    dst_path.parent.rmdir()
                except OSError:
                    pass
        return f"removed {dst_path}"

    content = src_skill.read_text(encoding="utf-8")
    if cursor_mdc:
        # Wrap with Cursor .mdc frontmatter
        body = re.sub(r"(?s)\A---\n.*?\n---\n", "", content)
        content = (
            "---\n"
            "description: Koma physical film darkroom grading, 35-stock reference matching, AI masks & batch export via MCP\n"
            "alwaysApply: false\n"
            "---\n\n"
            + body
        )
    if not dry_run:
        dst_path.parent.mkdir(parents=True, exist_ok=True)
        dst_path.write_text(content, encoding="utf-8")
    return f"installed skill -> {dst_path}"


def setup_doubao(
    home: Path,
    exe: str,
    input_dir: Path,
    output_dir: Path,
    include_images: bool,
    editor: bool,
    toolset: str,
    port: int,
    token: str | None,
    src_skill: Path,
    uninstall: bool,
    dry_run: bool,
) -> list[str]:
    koma_dir = home / ".koma"
    cfg_path = koma_dir / "doubao-http-mcp.json"
    launcher = koma_dir / ("Start-Koma-Doubao-MCP.cmd" if os.name == "nt" else "Start-Koma-Doubao-MCP.command")
    skill_dst = koma_dir / "skills/koma-darkroom/SKILL.md"
    notes: list[str] = []

    if uninstall:
        for p in (cfg_path, launcher, skill_dst):
            if p.exists():
                if not dry_run:
                    p.unlink()
                notes.append(f"removed {p}")
        return notes or ["unchanged (not present): doubao config"]

    # Reuse existing token when re-running so Doubao connector stays valid without re-pasting.
    tok = token
    if not tok and cfg_path.is_file():
        try:
            prev = json.loads(cfg_path.read_text(encoding="utf-8"))
            tok = prev.get("token")
        except Exception:
            tok = None
    if not tok:
        tok = secrets.token_hex(24)

    db_toolset = "essential" if toolset == "all" else toolset
    url = f"http://127.0.0.1:{port}/mcp"
    http_args = ["--mcp-http", str(input_dir), str(output_dir)]
    if include_images:
        http_args.append("--include-images")
    if editor:
        http_args.append("--editor")
    http_args.extend(["--toolset", db_toolset, "--port", str(port), "--token", tok])

    meta = {
        "client": "doubao-workbench",
        "transport": "streamable-http",
        "url": url,
        "token": tok,
        "toolset": db_toolset,
        "connectorForm": {
            "name": "koma",
            "transportType": "HTTP",
            "serverUrl": url,
            "headerName": "Authorization",
            "headerValue": f"Bearer {tok}",
        },
        "command": exe,
        "args": http_args,
    }

    quoted_cmd = " ".join("'" + s.replace("'", "'\"'\"'") + "'" for s in [exe, *http_args])
    launcher_sh = (
        "#!/bin/bash\n"
        "# Koma Local Streamable HTTP MCP Server for Doubao Workbench / WorkBuddy\n"
        "set -euo pipefail\n"
        f"echo 'Koma HTTP MCP URL: {url}'\n"
        f"echo 'Header: Authorization: Bearer {tok}'\n"
        f"exec {quoted_cmd}\n"
    )

    if os.name == "nt":
        # The token stays in the user configuration, never in a cmd file or process arguments.
        meta["args"] = [*http_args[:-2], "--token-file", str(cfg_path)]
        launcher_sh = '@echo off\nchcp 65001 >nul\n"' + exe.replace("%", "%%") + '" --agent-doubao\n'
    if not dry_run:
        koma_dir.mkdir(parents=True, exist_ok=True)
        cfg_path.write_text(json.dumps(meta, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
        os.chmod(cfg_path, 0o600)
        launcher.write_text(launcher_sh, encoding="utf-8")
        os.chmod(launcher, 0o700)
    notes.append(f"wrote Doubao HTTP MCP config -> {cfg_path}")
    notes.append(f"wrote Doubao launcher -> {launcher}")
    notes.append(install_skill(src_skill, skill_dst, False, False, dry_run))
    notes.append(f"Doubao Connector -> URL: {url} | Authorization header saved in {cfg_path} (toolset={db_toolset})")
    return notes


def yaml_single_quote(s: str) -> str:
    return "'" + s.replace("'", "''") + "'"


def merge_dsh_cordis_patch(
    patch_path: Path,
    exe: str | None,
    args: list[str] | None,
    dry_run: bool,
) -> str:
    """Non-destructively merge/remove the mcp-koma @deepseek-ai/dsh-mcp-client block in cordis.patch.yml."""
    existing = patch_path.read_text(encoding="utf-8") if patch_path.is_file() else ""
    begin_marker = "# >>> koma-mcp-begin >>>"
    end_marker = "# <<< koma-mcp-end <<<"
    marker_re = re.compile(rf"(?ms)^{re.escape(begin_marker)}\n.*?^{re.escape(end_marker)}\n?")

    if exe is None:
        if not marker_re.search(existing):
            return f"unchanged (not present): {patch_path}"
        updated = marker_re.sub("", existing).rstrip() + ("\n" if existing.strip() else "")
        if not updated.strip():
            updated = ""
        action = f"removed mcp-koma block from {patch_path}"
    else:
        arg_lines = "\n".join(f"          - {yaml_single_quote(a)}" for a in (args or []))
        block = (
            f"{begin_marker}\n"
            f"- insert:\n"
            f"    - id: mcp-koma\n"
            f"      name: '@deepseek-ai/dsh-mcp-client'\n"
            f"      config:\n"
            f"        serverName: koma\n"
            f"        transport: stdio\n"
            f"        command: {yaml_single_quote(exe)}\n"
            f"        args:\n"
            f"{arg_lines}\n"
            f"{end_marker}\n"
        )
        if marker_re.search(existing):
            updated = marker_re.sub(lambda _: block, existing, count=1)
        else:
            sep = "" if (not existing or existing.endswith("\n\n")) else ("\n" if existing.endswith("\n") else "\n\n")
            updated = existing + sep + block
        action = f"merged mcp-koma (@deepseek-ai/dsh-mcp-client) into {patch_path}"

    if not dry_run:
        backup_once(patch_path, dry_run)
        if exe is None and not updated.strip() and patch_path.is_file():
            patch_path.unlink()
        else:
            patch_path.parent.mkdir(parents=True, exist_ok=True)
            patch_path.write_text(updated, encoding="utf-8")
    return action


def claude_dir(home: Path) -> Path:
    if os.name == "nt":
        roaming = os.environ.get("APPDATA") if home == Path.home() else None
        return (Path(roaming) if roaming else home / "AppData/Roaming") / "Claude"
    return home / "Library/Application Support/Claude"


def detect_clients(home: Path, fallback_all: bool = True, check_system_apps: bool = True) -> list[str]:
    found = []
    claude_desktop_dir = claude_dir(home)
    if (home / ".claude").exists() or (home / ".claude.json").exists() or claude_desktop_dir.exists() or (check_system_apps and Path("/Applications/Claude.app").exists()):
        found.append("claude")
    if (home / ".codex").exists():
        found.append("codex")
    if (home / ".cursor").exists() or (check_system_apps and Path("/Applications/Cursor.app").exists()):
        found.append("cursor")
    if (home / ".workbuddy").exists() or (home / ".codebuddy").exists() or (check_system_apps and Path("/Applications/WorkBuddy.app").exists()):
        found.append("workbuddy")
    if (home / ".dsh").exists() or (check_system_apps and Path("/Applications/DSH NEXT.app").exists()):
        found.append("deepseek")
    if (home / ".koma/doubao-http-mcp.json").exists() or (check_system_apps and (Path("/Applications/Doubao.app").exists() or Path("/Applications/豆包.app").exists())):
        found.append("doubao")
    if (home / ".gemini").exists():
        found.append("gemini")
    if (home / ".config/opencode").exists():
        found.append("opencode")
    return found or (list(ALL_CLIENTS) if fallback_all else [])


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Install Koma MCP & Darkroom Skill for Claude, Codex, Cursor, WorkBuddy, DeepSeek Harness & Doubao.")
    parser.add_argument("--app", help="Path to Koma.app (auto-detected if omitted).")
    parser.add_argument("--input", default="~/Pictures/Koma-Input", help="Input folder for Agent photos.")
    parser.add_argument("--output", default="~/Pictures/Koma-Output", help="Output folder for Agent exports.")
    parser.add_argument("--client", default="auto",
                        help="Comma-separated targets: claude,codex,cursor,workbuddy,deepseek,dsh,doubao,all,auto (default: auto).")
    parser.add_argument("--dsh-profile", default="auto",
                        help="DeepSeek Harness profile under ~/.dsh/profiles/<profile>/ (default: auto — updates all existing desktop/web profiles, or creates desktop).")
    parser.add_argument("--toolset", default="all", choices=("all", "essential", "catalog"),
                        help="MCP toolset profile (Doubao defaults to essential when --toolset=all).")
    parser.add_argument("--editor", action="store_true", default=True, help="Enable live editor window tools (default: on).")
    parser.add_argument("--no-editor", dest="editor", action="store_false", help="Headless folder-only tools.")
    parser.add_argument("--include-images", action="store_true", default=True, help="Enable inline Dual-Track visual JPEGs (default: on).")
    parser.add_argument("--no-images", dest="include_images", action="store_false", help="Disable inline visual JPEGs (recommended for text-only DeepSeek-V3/R1 models).")
    parser.add_argument("--port", type=int, default=47219, help="Loopback HTTP port for Doubao/WorkBuddy HTTP (default: 47219).")
    parser.add_argument("--token", default=None, help="Optional fixed Bearer token for Doubao HTTP MCP.")
    parser.add_argument("--home", default=None, help="Override target HOME directory (useful for isolated tests).")
    parser.add_argument("--list-detected", action="store_true", help="Print JSON list of detected AI clients on this machine and exit.")
    parser.add_argument("--dry-run", action="store_true", help="Print planned changes without modifying files.")
    parser.add_argument("--uninstall", action="store_true", help="Remove Koma MCP entries and installed skills.")
    args = parser.parse_args(argv)

    home = Path(args.home).expanduser().resolve() if args.home else Path.home()
    check_sys = args.home is None
    if args.list_detected:
        print(json.dumps({"ok": True, "detected": detect_clients(home, fallback_all=False, check_system_apps=check_sys)}, ensure_ascii=False))
        return 0
    input_dir = Path(args.input).expanduser()
    output_dir = Path(args.output).expanduser()
    if not args.dry_run and not args.uninstall:
        input_dir.mkdir(parents=True, exist_ok=True)
        output_dir.mkdir(parents=True, exist_ok=True)
    input_dir = input_dir.resolve() if input_dir.exists() else input_dir
    output_dir = output_dir.resolve() if output_dir.exists() else output_dir

    exe = ""
    src_skill = find_skill_source(Path(__file__))
    if not args.uninstall:
        app_path = find_app_bundle(args.app, Path(__file__))
        exe = str(app_path / ("Koma.exe" if os.name == "nt" else "Contents/MacOS/Koma"))

    raw_clients = [CLIENT_ALIASES.get(c.strip().lower(), c.strip().lower()) for c in args.client.split(",") if c.strip()]
    if "all" in raw_clients:
        targets = list(ALL_CLIENTS)
    elif "auto" in raw_clients:
        targets = detect_clients(home, fallback_all=os.name != "nt", check_system_apps=check_sys)
    else:
        unknown = [c for c in raw_clients if c not in ALL_CLIENTS]
        if unknown:
            print(f"Unknown client(s): {', '.join(unknown)}", file=sys.stderr)
            return 2
        targets = list(dict.fromkeys(raw_clients))

    s_args = stdio_args(input_dir, output_dir, args.include_images, args.editor, args.toolset)
    summary: dict[str, list[str]] = {}

    for client in targets:
        actions: list[str] = []
        if client == "claude":
            entry = None if args.uninstall else {"command": exe, "args": s_args}
            actions.append(merge_json_mcp(home / ".claude.json", entry, args.dry_run))
            claude_desktop_cfg = claude_dir(home) / "claude_desktop_config.json"
            if claude_desktop_cfg.parent.exists() or (check_sys and Path("/Applications/Claude.app").exists()):
                actions.append(merge_json_mcp(claude_desktop_cfg, entry, args.dry_run))
            actions.append(install_skill(src_skill, home / ".claude/skills/koma-darkroom/SKILL.md", False, args.uninstall, args.dry_run))
        elif client == "codex":
            actions.append(merge_codex_toml(home / ".codex/config.toml", None if args.uninstall else exe, s_args, args.dry_run))
            actions.append(install_skill(src_skill, home / ".codex/skills/koma-darkroom/SKILL.md", False, args.uninstall, args.dry_run))
        elif client == "cursor":
            entry = None if args.uninstall else {"command": exe, "args": s_args}
            actions.append(merge_json_mcp(home / ".cursor/mcp.json", entry, args.dry_run))
            actions.append(install_skill(src_skill, home / ".cursor/rules/koma-darkroom.mdc", True, args.uninstall, args.dry_run))
            actions.append(install_skill(src_skill, home / ".cursor/skills/koma-darkroom/SKILL.md", False, args.uninstall, args.dry_run))
        elif client == "workbuddy":
            entry = None if args.uninstall else {"type": "stdio", "command": exe, "args": s_args}
            actions.append(merge_json_mcp(home / ".workbuddy/mcp.json", entry, args.dry_run))
            actions.append(install_skill(src_skill, home / ".workbuddy/skills/koma-darkroom/SKILL.md", False, args.uninstall, args.dry_run))
            if (home / ".codebuddy").exists():
                actions.append(merge_json_mcp(home / ".codebuddy/mcp.json", entry, args.dry_run))
                actions.append(install_skill(src_skill, home / ".codebuddy/skills/koma-darkroom/SKILL.md", False, args.uninstall, args.dry_run))
        elif client == "deepseek":
            dsh_home = home / ".dsh"
            profiles_root = dsh_home / "profiles"
            if args.dsh_profile == "auto":
                profile_names = []
                if profiles_root.is_dir():
                    for pdir in sorted(profiles_root.iterdir()):
                        if pdir.is_dir() and pdir.name != "node_modules" and (
                            (pdir / "cordis.patch.yml").is_file() or pdir.name in ("desktop", "web")
                        ):
                            profile_names.append(pdir.name)
                if not profile_names:
                    profile_names = ["desktop", "web"]
            else:
                profile_names = [p.strip() for p in args.dsh_profile.split(",") if p.strip()]
            for pname in profile_names:
                patch_path = profiles_root / pname / "cordis.patch.yml"
                actions.append(merge_dsh_cordis_patch(patch_path, None if args.uninstall else exe, s_args, args.dry_run))
            actions.append(install_skill(src_skill, dsh_home / "skills/koma-darkroom/SKILL.md", False, args.uninstall, args.dry_run))
        elif client == "doubao":
            actions.extend(setup_doubao(
                home, exe, input_dir, output_dir, args.include_images, args.editor,
                args.toolset, args.port, args.token, src_skill, args.uninstall, args.dry_run
            ))
        elif client == "gemini":
            entry = None if args.uninstall else {"command": exe, "args": s_args}
            actions.append(merge_json_mcp(home / ".gemini/settings.json", entry, args.dry_run))
            actions.append(install_skill(src_skill, home / ".gemini/skills/koma-darkroom/SKILL.md", False, args.uninstall, args.dry_run))
        elif client == "opencode":
            entry = None if args.uninstall else {"type": "local", "command": [exe, *s_args]}
            actions.append(merge_json_mcp(home / ".config/opencode/opencode.json", entry, args.dry_run, root_key="mcp"))
            actions.append(install_skill(src_skill, home / ".config/opencode/skills/koma-darkroom/SKILL.md", False, args.uninstall, args.dry_run))
        summary[client] = actions

    vision_mode = "dual_track_vision" if args.include_images else "data_only_degraded"
    mode_guidance = {
        "mode": vision_mode,
        "recommended": args.include_images,
        "zh": (
            "当前为【模式一 · 视觉多模态双路模式（推荐）】：Agent 同时获取定量曲线/直方图/色偏数据与实时渲染预览图，调色与审美控制效果最理想。若接入不支持图片的纯文本模型，请重新运行并加上 --no-images。"
            if args.include_images else
            "当前为【模式二 · 纯文本定量降级模式（效果受限）】：已关闭图像返回，无视觉能力的模型只能通过曲线、直方图、色偏等数值做分析，无法直接查看画面内容，整体效果可能达不到视觉多模态模型的理想水准。建议优先使用支持视觉的模型（去掉 --no-images）。"
        ),
        "en": (
            "Mode 1 (Recommended · Dual-Track Vision): Agent receives BOTH quantitative telemetry (curves/histograms/gamut/casts) AND live rendered visuals for best grading quality. Pass --no-images only if using a text-only model."
            if args.include_images else
            "Mode 2 (Limited · Data-Only Fallback): Inline visuals disabled. Text-only models can only analyze numerical curves/histograms/color metrics without seeing the photo itself, so subjective results may be limited. Prefer a vision-capable model (omit --no-images) for best results."
        ),
    }

    print(json.dumps({
        "ok": True,
        "dryRun": args.dry_run,
        "uninstall": args.uninstall,
        "visionMode": vision_mode,
        "modeGuidance": mode_guidance,
        "clients": summary,
    }, indent=2, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
