#!/usr/bin/env python3
"""Koma CLI — Terminal control for Koma Physical Film Darkroom (macOS Metal / Windows OpenCL).

Zero third-party dependencies. Works both as a standalone `koma` command on PATH
(installed via `koma install-cli` or Koma.app's File menu) and via `Koma --cli ...`.

Supports:
  - Offline headless film development & grading: stocks, describe, analyze, grade,
    auto-grade, preview, batch, cull, cluster, lut
  - Live Koma Desktop window control: editor (state, photos, select, exif, preview,
    auto-grade, apply, undo, redo, presets, export, lut)
  - MCP server & multi-client setup: mcp (serve, http, config), agents (install, status, uninstall)
  - Self-diagnostics & PATH installation: doctor, install-cli
"""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

PAPER_MODES = {"scan": 0, "glossy": 1, "pearl": 2, "matte": 3}
IMAGE_EXTS = {
    ".jpg", ".jpeg", ".png", ".tif", ".tiff", ".heic", ".heif",
    ".dng", ".arw", ".cr2", ".cr3", ".nef", ".raf", ".orf", ".rw2", ".pef", ".srw", ".iiq", ".3fr",
}


def executable(app: Path) -> Path:
    return app / ("Koma.exe" if os.name == "nt" else "Contents/MacOS/Koma")


def find_koma_app(explicit: str | None = None) -> Path:
    env_app = os.environ.get("KOMA_APP")
    for raw in (explicit, env_app):
        if raw:
            p = Path(raw).expanduser().resolve()
            if os.name == "nt" and p.name.lower() == "koma.exe":
                p = p.parent
            if executable(p).is_file():
                return p
            raise FileNotFoundError(f"Koma binary not found inside: {p}")

    here = Path(__file__).resolve()
    candidates: list[Path] = []
    if os.name == "nt":
        local = here.parents[1]
        if executable(local).is_file():
            return local
        raise FileNotFoundError("Pass --app with the Koma installation directory.")
    # Self-contained bundle path: Koma.app/Contents/Resources/cli/koma
    if len(here.parents) >= 4 and here.parents[3].suffix == ".app":
        candidates.append(here.parents[3])
    if (here.parent / "Koma.app").is_dir():
        candidates.append(here.parent / "Koma.app")
    if len(here.parents) >= 2:
        repo_root = here.parents[1]
        candidates.append(repo_root / "build/Koma.app")
        candidates.append(repo_root / "build/release/Koma.app")
    candidates.extend([
        Path("/Applications/Koma.app"),
        Path.cwd() / "Koma.app",
        Path.cwd() / "build/Koma.app",
        Path.cwd() / "build/release/Koma.app",
    ])
    for cand in candidates:
        if (cand / "Contents/MacOS/Koma").is_file():
            return cand.resolve()
    raise FileNotFoundError("Could not locate Koma.app. Pass --app /path/to/Koma.app or set KOMA_APP.")


def find_installer_script(app: Path) -> Path:
    here = Path(__file__).resolve()
    candidates = [
        app / "agent/install_agent_integration.py",
        app / "Contents/Resources/agent/install_agent_integration.py",
        here.parent / "install_agent_integration.py",
        here.parents[1] / "scripts/install_agent_integration.py" if len(here.parents) >= 2 else here,
    ]
    for c in candidates:
        if c.is_file():
            return c
    raise FileNotFoundError("Could not locate install_agent_integration.py")


class AgentSession:
    """Persistent Koma --agent subprocess reusing one warm GPU context with leak-free cleanup."""

    def __init__(self, app: Path, input_dir: Path, output_dir: Path, *, editor: bool = False):
        self.app = app
        self.input_dir = input_dir
        self.output_dir = output_dir
        self.editor = editor
        self.proc: subprocess.Popen[str] | None = None

    def __enter__(self) -> "AgentSession":
        exe = executable(self.app)
        cmd = [str(exe), "--agent", str(self.input_dir), str(self.output_dir)]
        if self.editor:
            cmd.append("--editor")
        self.proc = subprocess.Popen(
            cmd,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True, encoding="utf-8",
        )
        return self

    def call(self, name: str, args: dict) -> dict:
        assert self.proc is not None and self.proc.stdin is not None and self.proc.stdout is not None
        self.proc.stdin.write(json.dumps({"name": name, "arguments": args}, ensure_ascii=False) + "\n")
        self.proc.stdin.flush()
        line = self.proc.stdout.readline()
        if not line:
            err = self.proc.stderr.read().strip() if self.proc.stderr else ""
            raise RuntimeError(err or f"Koma agent exited unexpectedly while running {name}")
        return json.loads(line)

    def __exit__(self, exc_type, exc, tb) -> None:
        p = self.proc
        self.proc = None
        if p is None:
            return
        try:
            if p.stdin:
                p.stdin.close()
        except OSError:
            pass
        try:
            p.wait(timeout=5)
        except subprocess.TimeoutExpired:
            p.terminate()
            try:
                p.wait(timeout=3)
            except subprocess.TimeoutExpired:
                p.kill()
                p.wait(timeout=2)
        for stream in (p.stdout, p.stderr):
            try:
                if stream:
                    stream.close()
            except OSError:
                pass


def call_agent(
    app: Path,
    input_dir: Path,
    output_dir: Path,
    calls: list[tuple[str, dict]],
    *,
    editor: bool = False,
) -> list[dict]:
    with AgentSession(app, input_dir, output_dir, editor=editor) as sess:
        return [sess.call(name, args) for name, args in calls]


def fail_if_error(resp: dict, as_json: bool) -> dict:
    if not resp.get("ok"):
        if as_json:
            print(json.dumps(resp, indent=2, ensure_ascii=False))
        else:
            err = resp.get("error") or {}
            code = err.get("code", "error")
            msg = err.get("message", json.dumps(resp, ensure_ascii=False))
            print(f"Error [{code}]: {msg}", file=sys.stderr)
        raise SystemExit(1)
    return resp


def emit(data: dict, as_json: bool, human_fn) -> int:
    if as_json:
        print(json.dumps(data, indent=2, ensure_ascii=False))
    else:
        human_fn(data)
    return 0


def add_edit_args(p: argparse.ArgumentParser) -> None:
    p.add_argument("--recipe", dest="recipe_id", help="Film profile ID (see `koma stocks`).")
    p.add_argument("--ev", type=float, help="Film exposure compensation in EV (-2..2).")
    p.add_argument("--push", type=int, choices=(-1, 0, 1, 2), help="Film push/pull stops.")
    p.add_argument("--format-mm", type=int, choices=(18, 36, 56, 120), help="Film format width in mm.")
    p.add_argument("--paper", choices=tuple(PAPER_MODES.keys()), help="Output medium: scan, glossy, pearl, matte.")
    p.add_argument("--warmth", type=float, help="Darkroom print warmth (-1..1).")
    p.add_argument("--print-ev", type=float, help="Enlarger print exposure EV (-1..1).")
    p.add_argument("--grain", type=float, help="Independent grain strength multiplier (0..2).")
    p.add_argument("--halation", type=float, help="Independent optical halation multiplier (0..2).")
    p.add_argument("--raw-temp", type=float, help="Linear RAW white balance Kelvin (2000..12000).")
    p.add_argument("--raw-tint", type=float, help="Linear RAW green-magenta tint (-100..100).")
    p.add_argument("--raw-highlight", type=int, choices=(0, 1, 2, 3), help="RAW highlight recovery mode (0..3).")
    # Grading controls
    p.add_argument("--exposure", type=float, help="Grading exposure EV (-1.5..1.5).")
    p.add_argument("--contrast", type=float, help="Contrast (-1..1).")
    p.add_argument("--highlights", type=float, help="Highlights (-1..1).")
    p.add_argument("--shadows", type=float, help="Shadows (-1..1).")
    p.add_argument("--whites", type=float, help="Whites (-1..1).")
    p.add_argument("--blacks", type=float, help="Blacks (-1..1).")
    p.add_argument("--temp", type=float, help="Color temperature shift (-1..1).")
    p.add_argument("--tint", type=float, help="Tint shift (-1..1).")
    p.add_argument("--vibrance", type=float, help="Vibrance (-1..1).")
    p.add_argument("--saturation", type=float, help="Saturation (-1..1).")
    p.add_argument("--clarity", type=float, help="Clarity (-1..1).")
    p.add_argument("--dehaze", type=float, help="Dehaze (-1..1).")
    p.add_argument("--sharpen", type=float, help="Sharpening (0..1).")
    p.add_argument("--mist", type=float, help="Black Pro-Mist halation diffusion (0..1).")
    p.add_argument("--edit-json", help="Path to JSON file or inline JSON string for a complete/partial edit object.")


def add_export_option_args(p: argparse.ArgumentParser) -> None:
    p.add_argument("--color-space", choices=("sRGB", "displayP3", "adobeRGB", "proPhotoRGB", "rec2020"),
                   help="Target output color space.")
    p.add_argument("--quality", type=int, help="JPEG/HEIC quality (1..100).")
    p.add_argument("--long-edge", type=int, help="Resize long edge to pixels.")
    p.add_argument("--short-edge", type=int, help="Resize short edge to pixels.")
    p.add_argument("--hdr", action="store_true", help="Embed ISO/Apple HDR Gain Map (HEIC/JPEG).")
    p.add_argument("--strip-metadata", action="store_true", help="Strip EXIF/TIFF metadata.")
    p.add_argument("--keep-gps", action="store_true", help="Keep GPS metadata (stripped by default).")


def build_edit_from_args(args: argparse.Namespace) -> dict:
    edit: dict = {}
    if getattr(args, "edit_json", None):
        raw = args.edit_json.strip()
        if raw.startswith("{"):
            loaded = json.loads(raw)
        else:
            loaded = json.loads(Path(raw).expanduser().read_text(encoding="utf-8"))
        if not isinstance(loaded, dict):
            raise ValueError("--edit-json must be a JSON object")
        edit = loaded

    if getattr(args, "recipe_id", None):
        edit["recipeId"] = args.recipe_id
    if getattr(args, "ev", None) is not None:
        edit["userExposureEv"] = args.ev
    if getattr(args, "push", None) is not None:
        edit["pushStops"] = args.push
    if getattr(args, "format_mm", None) is not None:
        edit["formatMm"] = args.format_mm
    if getattr(args, "paper", None) is not None:
        edit["outputMode"] = PAPER_MODES[args.paper]
    if getattr(args, "warmth", None) is not None:
        edit["userWarmth"] = args.warmth
    if getattr(args, "print_ev", None) is not None:
        edit["printExposureEv"] = args.print_ev
    if getattr(args, "grain", None) is not None:
        edit["grainAmount"] = args.grain
    if getattr(args, "halation", None) is not None:
        edit["halationAmount"] = args.halation
    if getattr(args, "raw_temp", None) is not None:
        edit["rawTemp"] = args.raw_temp
    if getattr(args, "raw_tint", None) is not None:
        edit["rawTint"] = args.raw_tint
    if getattr(args, "raw_highlight", None) is not None:
        edit["rawHighlightMode"] = args.raw_highlight

    grading_map = {
        "exposure": "exposureEv",
        "contrast": "contrast",
        "highlights": "highlights",
        "shadows": "shadows",
        "whites": "whites",
        "blacks": "blacks",
        "temp": "temp",
        "tint": "tint",
        "vibrance": "vibrance",
        "saturation": "saturation",
        "clarity": "clarity",
        "dehaze": "dehaze",
        "sharpen": "sharpen",
        "mist": "mistAmount",
    }
    grading = dict(edit.get("grading") or {})
    touched_grading = False
    for arg_name, key in grading_map.items():
        val = getattr(args, arg_name, None)
        if val is not None:
            grading[key] = val
            touched_grading = True
    if touched_grading:
        grading.setdefault("enabled", True)
        edit["grading"] = grading
    return edit


def build_export_options(args: argparse.Namespace) -> dict:
    opts: dict = {}
    if getattr(args, "color_space", None):
        opts["colorSpace"] = args.color_space
    if getattr(args, "quality", None) is not None:
        opts["jpegQuality"] = args.quality
    if getattr(args, "long_edge", None) is not None:
        opts["longEdge"] = args.long_edge
    if getattr(args, "short_edge", None) is not None:
        opts["shortEdge"] = args.short_edge
    if getattr(args, "hdr", False):
        opts["hdrGainMap"] = True
    if getattr(args, "strip_metadata", False):
        opts["keepMetadata"] = False
    if getattr(args, "keep_gps", False):
        opts["stripGPS"] = False
    return opts


def resolve_input_file(path_str: str) -> Path:
    p = Path(path_str).expanduser().resolve()
    if not p.is_file():
        raise FileNotFoundError(f"Input image not found: {p}")
    return p


def cmd_describe(app: Path, args: argparse.Namespace) -> int:
    with tempfile.TemporaryDirectory(prefix="koma-cli-") as td:
        in_d, out_d = Path(td) / "in", Path(td) / "out"
        in_d.mkdir(); out_d.mkdir()
        resp = fail_if_error(call_agent(app, in_d, out_d, [("koma_describe", {})])[0], args.json)
    def show(d: dict) -> None:
        print(f"{d.get('appName', 'Koma')} {d.get('appVersion')} (build {d.get('build')}) · Render v{d.get('renderVersion')} · API v{d.get('apiVersion')}")
        print(f"Bundle:   {app}")
        print(f"Profiles: {len(d.get('profiles') or {})} physical film stocks")
    return emit(resp, args.json, show)


def cmd_stocks(app: Path, args: argparse.Namespace) -> int:
    with tempfile.TemporaryDirectory(prefix="koma-cli-") as td:
        in_d, out_d = Path(td) / "in", Path(td) / "out"
        in_d.mkdir(); out_d.mkdir()
        resp = fail_if_error(call_agent(app, in_d, out_d, [("koma_describe", {})])[0], args.json)
    profiles = resp.get("profiles") or {}
    q = (args.search or "").lower()
    cat = (args.category or "").lower()
    rows = []
    for rid in sorted(profiles.keys()):
        info = profiles[rid]
        blob = f"{rid} {info.get('name', '')} {info.get('category', '')} {info.get('family', '')}".lower()
        if q and q not in blob:
            continue
        if cat and cat not in str(info.get("category", "")).lower():
            continue
        rows.append({"recipeId": rid, **info})
    payload = {"ok": True, "count": len(rows), "stocks": rows}
    def show(d: dict) -> None:
        print(f"{'RECIPE ID':32s} {'NAME':28s} {'CATEGORY':14s}")
        print("-" * 76)
        for r in d["stocks"]:
            print(f"{r['recipeId']:32s} {str(r.get('name', '')):28s} {str(r.get('category', '')):14s}")
        print(f"\nTotal: {d['count']} film stocks")
    return emit(payload, args.json, show)


def cmd_analyze(app: Path, args: argparse.Namespace) -> int:
    photo = resolve_input_file(args.photo)
    edit = build_edit_from_args(args)
    ref = resolve_input_file(args.reference) if args.reference else None
    out_file = Path(args.output).expanduser().resolve() if args.output else None
    with tempfile.TemporaryDirectory(prefix="koma-cli-an-") as td:
        tmp = Path(td)
        if ref and ref.parent != photo.parent:
            in_dir = tmp / "in"
            in_dir.mkdir()
            shutil.copy2(photo, in_dir / photo.name)
            ref_name = ref.name if ref.name != photo.name else f"ref_{ref.name}"
            shutil.copy2(ref, in_dir / ref_name)
        else:
            in_dir = photo.parent
            ref_name = ref.name if ref else None
        if out_file:
            out_file.parent.mkdir(parents=True, exist_ok=True)
            out_dir = out_file.parent
        else:
            out_dir = tmp / "out"
            out_dir.mkdir()
        call_args: dict = {"input": photo.name}
        if ref_name:
            call_args["reference"] = ref_name
        if edit:
            call_args["edit"] = edit
        if out_file:
            call_args["output"] = out_file.name
        if args.mode:
            call_args["visualMode"] = args.mode
        if args.max_edge:
            call_args["maxEdge"] = args.max_edge
        resp = fail_if_error(call_agent(app, in_dir, out_dir, [("koma_analyze", call_args)])[0], args.json)
        if out_file and resp.get("output"):
            resp["outputPath"] = str(out_dir / resp["output"])
    def show(d: dict) -> None:
        diag = d.get("diagnostics") or {}
        tones = diag.get("tones") or {}
        gamut = diag.get("gamut") or {}
        qual = diag.get("quality") or {}
        print(f"Photo:      {photo}")
        print(f"Luma:       mean={d.get('meanLuma')} p50={tones.get('p50')} p05={tones.get('p05')} p95={tones.get('p95')}")
        print(f"Clipping:   highlight={d.get('highlightClipPct')}% shadow={d.get('shadowClipPct')}%")
        print(f"Gamut/Blur: outOfSrgb={gamut.get('outOfSrgbPct')}% sharpness={qual.get('sharpnessScore')} ({qual.get('focusVerdict')})")
        anoms = diag.get("anomalies") or []
        if anoms:
            print("Anomalies:")
            for a in anoms:
                print(f"  - [{a.get('severity')}] {a.get('code')}: {a.get('detail')}")
        props = d.get("proposals") or []
        if props:
            print(f"Reference Match Proposals ({len(props)}):")
            for i, pr in enumerate(props, 1):
                ed = pr.get("edit") or {}
                print(f"  {i}. {ed.get('recipeId')} (score={pr.get('score')}, loss={pr.get('loss')})")
        if d.get("outputPath"):
            print(f"Proof:      {d['outputPath']}")
    return emit(resp, args.json, show)


def cmd_grade(app: Path, args: argparse.Namespace) -> int:
    photo = resolve_input_file(args.photo)
    out_file = Path(args.output).expanduser().resolve()
    out_file.parent.mkdir(parents=True, exist_ok=True)
    edit = build_edit_from_args(args)
    exp_opts = build_export_options(args)
    call_args: dict = {"input": photo.name, "output": out_file.name}
    if edit:
        call_args["edit"] = edit
    if exp_opts:
        call_args["exportOptions"] = exp_opts
    resp = fail_if_error(call_agent(app, photo.parent, out_file.parent, [("koma_export", call_args)])[0], args.json)
    def show(d: dict) -> None:
        print(f"Exported:   {d.get('outputPath') or (out_file.parent / d['output'])}")
        print(f"Specs:      {d.get('width')}x{d.get('height')} · {d.get('format')} · {d.get('bitsPerChannel')}-bit · {d.get('colorSpace')}")
        print(f"Recipe:     {d.get('appliedRecipe')} (usedDefaultEdit={d.get('usedDefaultEdit')})")
        if d.get("warning"):
            print(f"Warning:    {d['warning']}", file=sys.stderr)
    return emit(resp, args.json, show)


def cmd_auto_grade(app: Path, args: argparse.Namespace) -> int:
    photo = resolve_input_file(args.photo)
    out_file = Path(args.output).expanduser().resolve() if args.output else None
    proof_file = Path(args.proof).expanduser().resolve() if args.proof else None
    exp_opts = build_export_options(args)

    with tempfile.TemporaryDirectory(prefix="koma-cli-ag-") as td:
        tmp_out = Path(td) / "out"
        tmp_out.mkdir()
        out_dir = out_file.parent if out_file else (proof_file.parent if proof_file else tmp_out)
        out_dir.mkdir(parents=True, exist_ok=True)

        ag_args: dict = {"input": photo.name, "intent": args.intent}
        if args.recipe_id:
            ag_args["recipeId"] = args.recipe_id
        if proof_file and proof_file.parent == out_dir:
            ag_args["output"] = proof_file.name
            ag_args["visualMode"] = "compare"
        ag_resp = fail_if_error(call_agent(app, photo.parent, out_dir, [("koma_auto_grade", ag_args)])[0], args.json)

        result: dict = {"ok": True, "autoGrade": ag_resp}
        if proof_file and ag_resp.get("output"):
            result["proofPath"] = str(out_dir / ag_resp["output"])
        if out_file:
            export_args: dict = {"input": photo.name, "output": out_file.name, "edit": ag_resp["edit"]}
            if exp_opts:
                export_args["exportOptions"] = exp_opts
            exp_resp = fail_if_error(call_agent(app, photo.parent, out_file.parent, [("koma_export", export_args)])[0], args.json)
            result["export"] = exp_resp
            result["outputPath"] = exp_resp.get("outputPath")

    def show(d: dict) -> None:
        ag = d["autoGrade"]
        ed = ag.get("edit") or {}
        print(f"Intent:     {args.intent}")
        print(f"Recipe:     {ed.get('recipeId')} (userExposureEv={ed.get('userExposureEv')})")
        print(f"Loss/Score: loss {ag.get('initialLoss')} -> {ag.get('finalLoss')} | score {ag.get('initialScore')} -> {ag.get('finalScore')}")
        if d.get("proofPath"):
            print(f"Proof:      {d['proofPath']}")
        if d.get("export"):
            ex = d["export"]
            print(f"Exported:   {ex.get('outputPath')} ({ex.get('width')}x{ex.get('height')} {ex.get('format')} {ex.get('colorSpace')})")
    return emit(result, args.json, show)


def cmd_preview(app: Path, args: argparse.Namespace) -> int:
    photo = resolve_input_file(args.photo)
    out_file = Path(args.output).expanduser().resolve()
    out_file.parent.mkdir(parents=True, exist_ok=True)
    edit = build_edit_from_args(args)
    call_args: dict = {"input": photo.name, "output": out_file.name, "visualMode": args.mode}
    if edit:
        call_args["edit"] = edit
    if args.max_edge:
        call_args["maxEdge"] = args.max_edge
    if args.roi:
        vals = [float(x.strip()) for x in args.roi.split(",")]
        if len(vals) != 4:
            raise ValueError("--roi requires 4 comma-separated floats: x,y,w,h")
        call_args["roi"] = vals
    resp = fail_if_error(call_agent(app, photo.parent, out_file.parent, [("koma_preview", call_args)])[0], args.json)
    resp["outputPath"] = str(out_file.parent / resp["output"])
    def show(d: dict) -> None:
        print(f"Preview:    {d['outputPath']} ({args.mode})")
        print(f"Metrics:    meanLuma={d.get('meanLuma')} highlightClip={d.get('highlightClipPct')}% shadowClip={d.get('shadowClipPct')}%")
    return emit(resp, args.json, show)


def cmd_batch(app: Path, args: argparse.Namespace) -> int:
    in_dir = Path(args.input_dir).expanduser().resolve()
    out_dir = Path(args.output_dir).expanduser().resolve()
    if not in_dir.is_dir():
        raise FileNotFoundError(f"Input directory not found: {in_dir}")
    out_dir.mkdir(parents=True, exist_ok=True)

    fixed_edit = build_edit_from_args(args)
    exp_opts = build_export_options(args)
    ext = {"jpg": "jpg", "png": "png", "heic": "heic", "tif": "tif"}[args.format]
    items = []
    # Reuse a single warm GPU subprocess across the entire batch!
    with AgentSession(app, in_dir, out_dir) as sess:
        listed = fail_if_error(sess.call("koma_list_photos", {}), args.json)
        photos = listed.get("photos") or []
        if args.limit:
            photos = photos[:args.limit]
        if not photos:
            return emit({"ok": True, "exportedCount": 0, "items": []}, args.json, lambda _: print("No images found."))
        for fname in photos:
            stem = Path(fname).stem
            out_name = f"{stem}{args.suffix}.{ext}"
            if args.auto_grade:
                ag_args: dict = {"input": fname, "intent": args.auto_grade}
                if args.recipe_id:
                    ag_args["recipeId"] = args.recipe_id
                ag = fail_if_error(sess.call("koma_auto_grade", ag_args), args.json)
                use_edit = ag["edit"]
            else:
                use_edit = fixed_edit
            ex_args: dict = {"input": fname, "output": out_name}
            if use_edit:
                ex_args["edit"] = use_edit
            if exp_opts:
                ex_args["exportOptions"] = exp_opts
            ex = fail_if_error(sess.call("koma_export", ex_args), args.json)
            items.append({"input": fname, **ex})

    payload = {"ok": True, "exportedCount": len(items), "outputDir": str(out_dir), "items": items}
    def show(d: dict) -> None:
        print(f"Batch exported {d['exportedCount']} photo(s) -> {d['outputDir']}")
        for it in d["items"]:
            print(f"  ✓ {it['input']} -> {it['output']} ({it.get('appliedRecipe')}, {it.get('width')}x{it.get('height')})")
    return emit(payload, args.json, show)


def _prepare_multi_inputs(paths: list[str], tmp_dir: Path) -> tuple[Path, list[str]]:
    if len(paths) == 1 and Path(paths[0]).expanduser().is_dir():
        return Path(paths[0]).expanduser().resolve(), []
    files = [resolve_input_file(p) for p in paths]
    parents = {f.parent for f in files}
    if len(parents) == 1:
        return next(iter(parents)), [f.name for f in files]
    staged = tmp_dir / "in"
    staged.mkdir()
    names = []
    for idx, f in enumerate(files):
        dst = staged / f"{idx:02d}_{f.name}"
        shutil.copy2(f, dst)
        names.append(dst.name)
    return staged, names


def cmd_cull(app: Path, args: argparse.Namespace) -> int:
    with tempfile.TemporaryDirectory(prefix="koma-cli-cull-") as td:
        tmp = Path(td)
        in_dir, names = _prepare_multi_inputs(args.targets, tmp)
        out_dir = tmp / "out"
        out_dir.mkdir()
        call_args = {"inputs": names} if names else {}
        resp = fail_if_error(call_agent(app, in_dir, out_dir, [("koma_cull", call_args)])[0], args.json)
    def show(d: dict) -> None:
        print(f"Evaluated {d.get('evaluatedCount', 0)} photo(s):")
        for r in d.get("ranked") or []:
            print(f"  {r.get('overallScore', 0):5.1f}  ★{r.get('recommendedRating', 0)}  {r.get('input')}  (p50={r.get('p50')}, focus={r.get('focusVerdict')})")
    return emit(resp, args.json, show)


def cmd_cluster(app: Path, args: argparse.Namespace) -> int:
    with tempfile.TemporaryDirectory(prefix="koma-cli-cluster-") as td:
        tmp = Path(td)
        in_dir, names = _prepare_multi_inputs(args.targets, tmp)
        out_dir = tmp / "out"
        out_dir.mkdir()
        call_args: dict = {"distanceThreshold": args.threshold}
        if names:
            call_args["inputs"] = names
        resp = fail_if_error(call_agent(app, in_dir, out_dir, [("koma_cluster", call_args)])[0], args.json)
    def show(d: dict) -> None:
        clusters = d.get("clusters") or []
        print(f"Apple Vision clustered into {len(clusters)} group(s):")
        for i, c in enumerate(clusters, 1):
            print(f"  Cluster {i}: best={c.get('bestPick')} | members={c.get('members')}")
    return emit(resp, args.json, show)


def cmd_lut(app: Path, args: argparse.Namespace) -> int:
    out_file = Path(args.output).expanduser().resolve()
    if out_file.suffix.lower() != ".cube":
        out_file = out_file.with_suffix(".cube")
    out_file.parent.mkdir(parents=True, exist_ok=True)
    edit = build_edit_from_args(args)
    call_args: dict = {"output": out_file.name, "size": args.size, "colorSpace": args.color_space}
    if edit:
        call_args["edit"] = edit
    if args.title:
        call_args["title"] = args.title
    with tempfile.TemporaryDirectory(prefix="koma-cli-lut-") as td:
        in_dir = Path(td) / "in"
        in_dir.mkdir()
        resp = fail_if_error(call_agent(app, in_dir, out_file.parent, [("koma_export_lut", call_args)])[0], args.json)
    def show(d: dict) -> None:
        print(f"Baked LUT:  {d.get('outputPath') or (out_file.parent / d['output'])}")
        print(f"Specs:      {d.get('size')}^3 · {d.get('colorSpace')} · {d.get('bytes')} bytes · title='{d.get('title')}'")
    return emit(resp, args.json, show)


def cmd_editor(app: Path, args: argparse.Namespace) -> int:
    with tempfile.TemporaryDirectory(prefix="koma-cli-ed-") as td:
        tmp = Path(td)
        in_dir, default_out = tmp / "in", tmp / "out"
        in_dir.mkdir(); default_out.mkdir()
        out_dir = Path(args.output).expanduser().resolve().parent if getattr(args, "output", None) else default_out
        out_dir.mkdir(parents=True, exist_ok=True)

        action = args.editor_cmd
        if action == "state":
            resp = fail_if_error(call_agent(app, in_dir, out_dir, [("koma_editor_state", {})], editor=True)[0], args.json)
        elif action == "photos":
            resp = fail_if_error(call_agent(app, in_dir, out_dir, [("koma_editor_photos", {"offset": args.offset})], editor=True)[0], args.json)
        else:
            st = fail_if_error(call_agent(app, in_dir, out_dir, [("koma_editor_state", {})], editor=True)[0], args.json)
            rev = st.get("revision") or ""
            if action == "select":
                resp = fail_if_error(call_agent(app, in_dir, out_dir, [("koma_editor_select", {"revision": rev, "photoId": args.photo_id})], editor=True)[0], args.json)
            elif action == "exif":
                cargs = {"revision": rev}
                if args.photo_id:
                    cargs["photoId"] = args.photo_id
                resp = fail_if_error(call_agent(app, in_dir, out_dir, [("koma_editor_exif", cargs)], editor=True)[0], args.json)
            elif action in ("undo", "redo"):
                resp = fail_if_error(call_agent(app, in_dir, out_dir, [("koma_editor_history", {"revision": rev, "action": action})], editor=True)[0], args.json)
            elif action == "apply":
                edit = build_edit_from_args(args)
                resp = fail_if_error(call_agent(app, in_dir, out_dir, [("koma_editor_apply", {"revision": rev, "edit": edit})], editor=True)[0], args.json)
            elif action == "auto-grade":
                cargs = {"revision": rev, "intent": args.intent, "apply": bool(args.apply)}
                if args.recipe_id:
                    cargs["recipeId"] = args.recipe_id
                resp = fail_if_error(call_agent(app, in_dir, out_dir, [("koma_editor_auto_grade", cargs)], editor=True)[0], args.json)
            elif action == "preview":
                out_file = Path(args.output).expanduser().resolve()
                cargs = {"revision": rev, "output": out_file.name, "visualMode": args.mode}
                edit = build_edit_from_args(args)
                if edit:
                    cargs["edit"] = edit
                resp = fail_if_error(call_agent(app, in_dir, out_dir, [("koma_editor_preview", cargs)], editor=True)[0], args.json)
                resp["outputPath"] = str(out_dir / resp["output"])
            elif action == "export":
                out_file = Path(args.output).expanduser().resolve()
                cargs = {"revision": rev, "output": out_file.name}
                exp_opts = build_export_options(args)
                if exp_opts:
                    cargs["exportOptions"] = exp_opts
                resp = fail_if_error(call_agent(app, in_dir, out_dir, [("koma_editor_export", cargs)], editor=True)[0], args.json)
            elif action == "lut":
                out_file = Path(args.output).expanduser().resolve()
                if out_file.suffix.lower() != ".cube":
                    out_file = out_file.with_suffix(".cube")
                cargs = {"revision": rev, "output": out_file.name, "size": args.size, "colorSpace": args.color_space}
                resp = fail_if_error(call_agent(app, in_dir, out_dir, [("koma_editor_export_lut", cargs)], editor=True)[0], args.json)
            elif action == "presets":
                cargs = {"revision": rev, "action": args.preset_action}
                if args.name:
                    cargs["name"] = args.name
                resp = fail_if_error(call_agent(app, in_dir, out_dir, [("koma_editor_presets", cargs)], editor=True)[0], args.json)
            else:
                raise ValueError(f"Unsupported editor subcommand: {action}")
    return emit(resp, args.json, lambda d: print(json.dumps(d, indent=2, ensure_ascii=False)))


def run_cli_child(cmd: list[str]) -> int:
    # A Windows GUI executable does not automatically pass its redirected
    # handles to grandchildren. Duplicate just the three standard streams.
    if os.name == "nt":
        return subprocess.call(cmd, stdin=sys.stdin, stdout=sys.stdout, stderr=sys.stderr)
    return subprocess.call(cmd)


def cmd_mcp(app: Path, args: argparse.Namespace) -> int:
    exe = str(executable(app))
    in_dir = Path(args.input).expanduser()
    out_dir = Path(args.output).expanduser()
    in_dir.mkdir(parents=True, exist_ok=True)
    out_dir.mkdir(parents=True, exist_ok=True)
    mode_flag = {"serve": "--mcp", "http": "--mcp-http", "config": "--mcp-config"}[args.mcp_cmd]
    cmd = [exe, mode_flag, str(in_dir.resolve()), str(out_dir.resolve())]
    if args.include_images:
        cmd.append("--include-images")
    if args.editor:
        cmd.append("--editor")
    if args.toolset != "all":
        cmd.extend(["--toolset", args.toolset])
    if args.mcp_cmd == "config" and args.client:
        cmd.extend(["--client", args.client])
    if args.mcp_cmd in ("http", "config") and args.port is not None:
        cmd.extend(["--port", str(args.port)])
    if args.mcp_cmd in ("http", "config") and args.token:
        cmd.extend(["--token", args.token])
    if os.name == "nt":
        # In Koma.exe, keep the server in the process the client owns so that
        # closing it also closes the HTTP listener. Py_Main sets sys.executable
        # to the bundled python.exe, so check the actual Windows process image.
        import ctypes
        import runpy
        image = ctypes.create_unicode_buffer(32768)
        if (ctypes.windll.kernel32.GetModuleFileNameW(None, image, len(image))
                and Path(image.value) == Path(exe)):
            return runpy.run_path(str(app / "agent/server.py"))["main"](cmd[1:])
        return run_cli_child(cmd)
    os.execv(exe, cmd)
    return 0


def cmd_agents(app: Path, args: argparse.Namespace) -> int:
    installer = find_installer_script(app)
    python = str(app / "runtime/python.exe") if os.name == "nt" else sys.executable
    cmd = [python, "-B", "-X", "utf8", str(installer)]
    if args.agents_cmd == "status":
        cmd.append("--list-detected")
        if args.home:
            cmd.extend(["--home", args.home])
        return run_cli_child(cmd)
    cmd.extend(["--app", str(app), "--input", args.input, "--output", args.output, "--client", args.client, "--toolset", args.toolset])
    cmd.append("--include-images" if args.include_images else "--no-images")
    cmd.append("--editor" if args.editor else "--no-editor")
    if args.home:
        cmd.extend(["--home", args.home])
    if args.dry_run:
        cmd.append("--dry-run")
    if args.agents_cmd == "uninstall":
        cmd.append("--uninstall")
    return run_cli_child(cmd)


def cmd_install_cli(app: Path, args: argparse.Namespace) -> int:
    bin_dir = Path(args.bin_dir).expanduser().resolve()
    bin_dir.mkdir(parents=True, exist_ok=True)
    if os.name == "nt":
        dst = bin_dir / "koma.cmd"
        with dst.open("x", encoding="utf-8") as f:
            f.write('@echo off\nchcp 65001 >nul\n"' + str(executable(app)).replace("%", "%%") + '" --cli %*\n')
        return emit(dict(ok=True, installed=str(dst), target=str(executable(app)), app=str(app),
                         inPath=str(bin_dir) in os.get_exec_path()), args.json, lambda d: print(d["installed"]))
    bundled_cli = app / "Contents/Resources/cli/koma"
    src_cli = bundled_cli if bundled_cli.is_file() else Path(__file__).resolve()
    dst = bin_dir / "koma"
    if dst.is_symlink() or dst.exists():
        dst.unlink()
    dst.symlink_to(src_cli)
    in_path = str(bin_dir) in os.environ.get("PATH", "").split(":")
    payload = {
        "ok": True,
        "installed": str(dst),
        "target": str(src_cli),
        "app": str(app),
        "inPath": in_path,
        "pathHint": None if in_path else f'export PATH="{bin_dir}:$PATH"',
    }
    def show(d: dict) -> None:
        print(f"Installed Koma CLI: {d['installed']} -> {d['target']}")
        if d["inPath"]:
            print("PATH check: OK (`koma --help` is ready to use)")
        else:
            print(f"Add to ~/.zshrc to use `koma` anywhere:\n  {d['pathHint']}")
    return emit(payload, args.json, show)


def _check_client_registration(home: Path) -> dict[str, dict]:
    status: dict[str, dict] = {}
    def json_has_koma(p: Path, root: str = "mcpServers") -> bool:
        if not p.is_file():
            return False
        try:
            d = json.loads(p.read_text(encoding="utf-8"))
            return isinstance(d.get(root), dict) and "koma" in d[root]
        except Exception:
            return False

    status["claude_code"] = {"present": (home / ".claude.json").exists(), "komaConfigured": json_has_koma(home / ".claude.json")}
    cd_cfg = home / ("AppData/Roaming/Claude" if os.name == "nt" else "Library/Application Support/Claude") / "claude_desktop_config.json"
    status["claude_desktop"] = {"present": cd_cfg.parent.exists(), "komaConfigured": json_has_koma(cd_cfg)}
    codex_cfg = home / ".codex/config.toml"
    status["codex"] = {"present": codex_cfg.parent.exists(), "komaConfigured": codex_cfg.is_file() and "[mcp_servers.koma]" in codex_cfg.read_text(encoding="utf-8", errors="ignore")}
    status["cursor"] = {"present": (home / ".cursor").exists(), "komaConfigured": json_has_koma(home / ".cursor/mcp.json")}
    status["workbuddy"] = {"present": (home / ".workbuddy").exists() or Path("/Applications/WorkBuddy.app").exists(), "komaConfigured": json_has_koma(home / ".workbuddy/mcp.json")}
    status["codebuddy"] = {"present": (home / ".codebuddy").exists(), "komaConfigured": json_has_koma(home / ".codebuddy/mcp.json")}
    dsh_desk = home / ".dsh/profiles/desktop/cordis.patch.yml"
    dsh_web = home / ".dsh/profiles/web/cordis.patch.yml"
    status["deepseek_desktop"] = {"present": dsh_desk.parent.exists() or Path("/Applications/DSH NEXT.app").exists(), "komaConfigured": dsh_desk.is_file() and "id: mcp-koma" in dsh_desk.read_text(encoding="utf-8", errors="ignore")}
    status["deepseek_cli_web"] = {"present": dsh_web.parent.exists(), "komaConfigured": dsh_web.is_file() and "id: mcp-koma" in dsh_web.read_text(encoding="utf-8", errors="ignore")}
    status["gemini_cli"] = {"present": (home / ".gemini").exists(), "komaConfigured": json_has_koma(home / ".gemini/settings.json")}
    status["opencode"] = {"present": (home / ".config/opencode").exists(), "komaConfigured": json_has_koma(home / ".config/opencode/opencode.json", root="mcp")}
    status["doubao_http"] = {"present": (home / ".koma/doubao-http-mcp.json").exists(), "komaConfigured": (home / ".koma/doubao-http-mcp.json").is_file()}
    return status


def cmd_doctor(app: Path, args: argparse.Namespace) -> int:
    sig_ok = None if os.name == "nt" else subprocess.run(["codesign", "--verify", "--strict", "--deep", str(app)], capture_output=True).returncode == 0
    with tempfile.TemporaryDirectory(prefix="koma-doctor-") as td:
        tmp = Path(td)
        in_d, out_d = tmp / "in", tmp / "out"
        in_d.mkdir(); out_d.mkdir()
        # Generate a tiny valid 64x64 PPM -> PNG via sips (zero external deps!)
        ppm = tmp / "probe.ppm"
        ppm.write_bytes(b"P6\n64 64\n255\n" + bytes([150, 128, 110]) * (64 * 64))
        probe_png = in_d / "probe.png"
        if os.name == "nt":
            from PIL import Image
            Image.open(ppm).save(probe_png)
        else:
            subprocess.run(["sips", "-s", "format", "png", str(ppm), "--out", str(probe_png)], capture_output=True, check=True)
        res = call_agent(app, in_d, out_d, [
            ("koma_describe", {}),
            ("koma_preview", {"input": "probe.png"}),
            ("koma_preview", {"input": "probe.png", "edit": {"recipeId": "portra400_documentary", "userExposureEv": 0.6}}),
            ("koma_export", {"input": "probe.png", "output": "graded.jpg", "edit": {"recipeId": "portra400_documentary", "userExposureEv": 0.6}}),
        ])
        desc, base_p, graded_p, exp_p = res
        grading_effective = (
            bool(base_p.get("ok")) and bool(graded_p.get("ok")) and bool(exp_p.get("ok"))
            and abs(float(graded_p.get("meanLuma", 0)) - float(base_p.get("meanLuma", 0))) > 0.03
            and exp_p.get("appliedRecipe") == "portra400_documentary"
            and exp_p.get("usedDefaultEdit") is False
            and Path(exp_p.get("outputPath", "")).is_file()
        )
    home = Path(args.home).expanduser().resolve() if args.home else Path.home()
    clients = _check_client_registration(home)
    cli_on_path = shutil.which("koma")
    payload = {
        "ok": sig_ok is not False and bool(desc.get("ok")) and grading_effective,
        "app": str(app),
        "version": desc.get("appVersion"),
        "build": desc.get("build"),
        "renderVersion": desc.get("renderVersion"),
        "signed": sig_ok,
        "stockCount": len(desc.get("profiles") or {}),
        ("openclGradingSmoke" if os.name == "nt" else "metalGradingSmoke"): {
            "effective": grading_effective,
            "baseMeanLuma": base_p.get("meanLuma"),
            "gradedMeanLuma": graded_p.get("meanLuma"),
            "appliedRecipe": exp_p.get("appliedRecipe"),
        },
        "cliOnPath": cli_on_path,
        "clients": clients,
    }
    def show(d: dict) -> None:
        print(f"Koma Doctor — {'PASS' if d['ok'] else 'ISSUES FOUND'}")
        print(f"  App:        {d['app']} (v{d['version']} build {d['build']}, render v{d['renderVersion']})")
        print(f"  Signed:     {'N/A' if d['signed'] is None else 'OK' if d['signed'] else 'FAIL'} | Film Stocks: {d['stockCount']}")
        sm = d["openclGradingSmoke" if os.name == "nt" else "metalGradingSmoke"]
        print(f"  GPU:  {'OK' if sm['effective'] else 'FAIL'} (meanLuma {sm['baseMeanLuma']} -> {sm['gradedMeanLuma']} via {sm['appliedRecipe']})")
        print(f"  CLI PATH:   {d['cliOnPath'] or 'not installed (run `koma install-cli`)'}")
        print("  AI Clients:")
        for name, info in d["clients"].items():
            mark = "✓ configured" if info["komaConfigured"] else ("○ detected (not configured)" if info["present"] else "· not installed")
            print(f"    - {name:18s} {mark}")
    return emit(payload, args.json, show)


def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(prog="koma", description="Koma Physical Film Darkroom CLI (macOS Metal / Windows OpenCL)")
    p.add_argument("--app", help="Path to Koma.app (auto-detected if omitted).")
    p.add_argument("--json", action="store_true", help="Emit machine-readable JSON output.")
    p.add_argument("--version", action="store_true", help="Print Koma version and exit.")
    sub = p.add_subparsers(dest="cmd")

    sub.add_parser("describe", help="Show Koma app, render engine, and capability metadata.")

    sp_stocks = sub.add_parser("stocks", help="List all 35 physical film stock recipe IDs.")
    sp_stocks.add_argument("--search", help="Filter stocks by keyword (e.g. portra, bw, slide).")
    sp_stocks.add_argument("--category", help="Filter by stock category.")

    sp_an = sub.add_parser("analyze", help="Analyze photo exposure/gamut/color casts, or match a reference photo.")
    sp_an.add_argument("photo", help="Path to target photo.")
    sp_an.add_argument("--reference", help="Optional reference photo path for 35-stock closed-loop matching.")
    sp_an.add_argument("-o", "--output", help="Optional JPEG proof output path.")
    sp_an.add_argument("--mode", choices=("current", "compare", "crop", "scopes"), help="Visual proof mode.")
    sp_an.add_argument("--max-edge", type=int, default=1024, help="Visual proof max edge (default 1024).")
    add_edit_args(sp_an)

    sp_gr = sub.add_parser("grade", help="Develop and export a photo with film & darkroom controls.")
    sp_gr.add_argument("photo", help="Path to input photo (JPG/PNG/HEIC/RAW).")
    sp_gr.add_argument("-o", "--output", required=True, help="Output file path (.jpg/.png/.heic/.tif).")
    add_edit_args(sp_gr)
    add_export_option_args(sp_gr)

    sp_ag = sub.add_parser("auto-grade", help="Run GPU 3-round closed-loop auto-grade and optionally export.")
    sp_ag.add_argument("photo", help="Path to input photo.")
    sp_ag.add_argument("--intent", default="editorial_film",
                       choices=("natural", "editorial_film", "airy_jp", "cinematic_night", "vivid_slide", "silver_bw"))
    sp_ag.add_argument("--recipe", dest="recipe_id", help="Optional explicit film stock ID.")
    sp_ag.add_argument("-o", "--output", help="Optional final full-resolution export path.")
    sp_ag.add_argument("--proof", help="Optional before/after compare JPEG proof path.")
    add_export_option_args(sp_ag)

    sp_pr = sub.add_parser("preview", help="Render a visual proof JPEG (current/compare/crop/scopes).")
    sp_pr.add_argument("photo", help="Path to input photo.")
    sp_pr.add_argument("-o", "--output", required=True, help="Output JPEG path.")
    sp_pr.add_argument("--mode", default="compare", choices=("current", "compare", "crop", "scopes"))
    sp_pr.add_argument("--roi", help="Crop ROI for mode=crop as x,y,w,h (0..1).")
    sp_pr.add_argument("--max-edge", type=int, default=1200, help="Proof max edge pixels.")
    add_edit_args(sp_pr)

    sp_ba = sub.add_parser("batch", help="Batch-grade a folder of photos.")
    sp_ba.add_argument("input_dir", help="Input folder containing photos.")
    sp_ba.add_argument("-o", "--output-dir", required=True, help="Output folder for graded exports.")
    sp_ba.add_argument("--auto-grade", choices=("natural", "editorial_film", "airy_jp", "cinematic_night", "vivid_slide", "silver_bw"),
                       help="Auto-grade each photo toward this intent instead of applying a fixed edit.")
    sp_ba.add_argument("--format", default="jpg", choices=("jpg", "png", "heic", "tif"))
    sp_ba.add_argument("--suffix", default="_koma", help="Filename suffix (default: _koma).")
    sp_ba.add_argument("--limit", type=int, help="Max photos to process.")
    add_edit_args(sp_ba)
    add_export_option_args(sp_ba)

    sp_cull = sub.add_parser("cull", help="Technical culling & ranking (sharpness, exposure, clipping).")
    sp_cull.add_argument("targets", nargs="+", help="Folder or list of image paths.")

    sp_cl = sub.add_parser("cluster", help="Offline Apple Vision burst similarity clustering & best-pick.")
    sp_cl.add_argument("targets", nargs="+", help="Folder or list of image paths.")
    sp_cl.add_argument("--threshold", type=float, default=0.55, help="Feature distance threshold (0.05..1.8).")

    sp_lut = sub.add_parser("lut", help="Bake a Koma film + grading recipe into an Adobe 3D .cube LUT.")
    sp_lut.add_argument("-o", "--output", required=True, help="Output .cube file path.")
    sp_lut.add_argument("--size", type=int, default=33, choices=(17, 33, 65))
    sp_lut.add_argument("--color-space", default="sRGB", choices=("sRGB", "displayP3"))
    sp_lut.add_argument("--title", help="Optional LUT title header.")
    add_edit_args(sp_lut)

    sp_ed = sub.add_parser("editor", help="Control a running Koma Desktop window live from CLI.")
    ed_sub = sp_ed.add_subparsers(dest="editor_cmd", required=True)
    ed_sub.add_parser("state", help="Read active photo, edit, revision and undo/redo state.")
    ed_ph = ed_sub.add_parser("photos", help="List photos in current editor filter.")
    ed_ph.add_argument("--offset", type=int, default=0)
    ed_sel = ed_sub.add_parser("select", help="Open a photo by ID in the editor window.")
    ed_sel.add_argument("photo_id")
    ed_ex = ed_sub.add_parser("exif", help="Read EXIF + KomaLensDB optical profile.")
    ed_ex.add_argument("photo_id", nargs="?")
    ed_sub.add_parser("undo", help="Undo one step in the editor window.")
    ed_sub.add_parser("redo", help="Redo one step in the editor window.")
    ed_ap = ed_sub.add_parser("apply", help="Apply an edit patch to the active editor photo.")
    add_edit_args(ed_ap)
    ed_ag = ed_sub.add_parser("auto-grade", help="Run closed-loop auto-grade on the active editor photo.")
    ed_ag.add_argument("--intent", default="editorial_film",
                       choices=("natural", "editorial_film", "airy_jp", "cinematic_night", "vivid_slide", "silver_bw"))
    ed_ag.add_argument("--recipe", dest="recipe_id")
    ed_ag.add_argument("--apply", action="store_true", help="Commit converged look in one undo step.")
    ed_pr = ed_sub.add_parser("preview", help="Render non-destructive preview of active editor photo.")
    ed_pr.add_argument("-o", "--output", required=True)
    ed_pr.add_argument("--mode", default="compare", choices=("current", "compare", "crop", "scopes"))
    add_edit_args(ed_pr)
    ed_exp = ed_sub.add_parser("export", help="Export active editor photo with saved edit & mount.")
    ed_exp.add_argument("-o", "--output", required=True)
    add_export_option_args(ed_exp)
    ed_lut = ed_sub.add_parser("lut", help="Bake active editor photo's look into a 3D .cube LUT.")
    ed_lut.add_argument("-o", "--output", required=True)
    ed_lut.add_argument("--size", type=int, default=33, choices=(17, 33, 65))
    ed_lut.add_argument("--color-space", default="sRGB", choices=("sRGB", "displayP3"))
    ed_pre = ed_sub.add_parser("presets", help="List/apply/save/delete presets in the editor.")
    ed_pre.add_argument("preset_action", choices=("list", "apply", "save", "delete"))
    ed_pre.add_argument("--name")

    sp_mcp = sub.add_parser("mcp", help="Run Koma MCP server (stdio / Streamable HTTP) or print client config.")
    sp_mcp.add_argument("mcp_cmd", choices=("serve", "http", "config"))
    sp_mcp.add_argument("--input", default="~/Pictures/Koma-Input")
    sp_mcp.add_argument("--output", default="~/Pictures/Koma-Output")
    sp_mcp.add_argument("--toolset", default="all", choices=("all", "essential", "catalog"))
    sp_mcp.add_argument("--client", default="generic")
    sp_mcp.add_argument("--port", type=int)
    sp_mcp.add_argument("--token")
    sp_mcp.add_argument("--include-images", action="store_true", default=True)
    sp_mcp.add_argument("--no-images", dest="include_images", action="store_false")
    sp_mcp.add_argument("--editor", action="store_true", default=True)
    sp_mcp.add_argument("--no-editor", dest="editor", action="store_false")

    sp_agts = sub.add_parser("agents", help="Install, inspect, or uninstall Desktop & CLI AI Agent integrations.")
    sp_agts.add_argument("agents_cmd", choices=("install", "status", "uninstall"))
    sp_agts.add_argument("--client", default="auto",
                         help="auto, all, or comma-separated: claude,codex,cursor,workbuddy,deepseek,doubao,gemini,opencode")
    sp_agts.add_argument("--input", default="~/Pictures/Koma-Input")
    sp_agts.add_argument("--output", default="~/Pictures/Koma-Output")
    sp_agts.add_argument("--toolset", default="all", choices=("all", "essential", "catalog"))
    sp_agts.add_argument("--include-images", action="store_true", default=True)
    sp_agts.add_argument("--no-images", dest="include_images", action="store_false")
    sp_agts.add_argument("--editor", action="store_true", default=True)
    sp_agts.add_argument("--no-editor", dest="editor", action="store_false")
    sp_agts.add_argument("--home")
    sp_agts.add_argument("--dry-run", action="store_true")

    sp_ic = sub.add_parser("install-cli", help="Install `koma` command symlink into ~/.local/bin (or --bin-dir).")
    sp_ic.add_argument("--bin-dir", default="~/.local/bin")

    sp_doc = sub.add_parser("doctor", help="Verify Koma signature, GPU grading effect, CLI PATH & all AI clients.")
    sp_doc.add_argument("--home")

    return p


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    try:
        app = find_koma_app(args.app)
        if args.version:
            return cmd_describe(app, args)
        if not args.cmd:
            parser.print_help()
            return 0
        dispatch = {
            "describe": cmd_describe,
            "stocks": cmd_stocks,
            "analyze": cmd_analyze,
            "grade": cmd_grade,
            "auto-grade": cmd_auto_grade,
            "preview": cmd_preview,
            "batch": cmd_batch,
            "cull": cmd_cull,
            "cluster": cmd_cluster,
            "lut": cmd_lut,
            "editor": cmd_editor,
            "mcp": cmd_mcp,
            "agents": cmd_agents,
            "install-cli": cmd_install_cli,
            "doctor": cmd_doctor,
        }
        return dispatch[args.cmd](app, args)
    except SystemExit:
        raise
    except Exception as exc:
        if getattr(args, "json", False):
            print(json.dumps({"ok": False, "error": {"code": "cli_error", "message": str(exc)}}, ensure_ascii=False))
        else:
            print(f"Error: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
