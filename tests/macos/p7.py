"""Check the signed main app. Optionally compare a RAW with a second v7 render."""
import hashlib
import json
import os
from pathlib import Path
import plistlib
import subprocess
import sys
import tempfile

from PIL import Image


def run(app, src, dst, requests, editor=False):
    exe = app / "Contents/MacOS/Koma"
    cmd = [exe, "--agent", src, dst] + (["--editor"] if editor else [])
    lines = "".join(json.dumps({"name": "koma_" + name, "arguments": args}) + "\n"
                    for name, args in requests)
    result = subprocess.run(cmd, input=lines, text=True, capture_output=True, timeout=180,
                            env=dict(os.environ, CHROMAFILM_LIBRARY_DIR=str(dst / "unused")))
    data = [json.loads(line) for line in result.stdout.splitlines()]
    assert not result.returncode and len(data) == len(requests) and all(row["ok"] for row in data), (
        result.stderr, [d.get("error") for d in data])
    assert not (dst / "unused").exists()
    return data


def digest(file):
    with file.open("rb") as stream:
        h = hashlib.sha256()
        for block in iter(lambda: stream.read(1 << 20), b""):
            h.update(block)
        return h.hexdigest()


def check(app, root, raw=None, previous=None):
    subprocess.run(["codesign", "--verify", "--strict", "--deep", app], check=True)
    meta = plistlib.loads((app / "Contents/Info.plist").read_bytes())
    repo_plist = plistlib.loads((Path(__file__).resolve().parents[2] / "apps/macos/Info.plist").read_bytes())
    assert meta["CFBundleIdentifier"] == repo_plist["CFBundleIdentifier"]
    assert meta["CFBundleName"] == meta["CFBundleDisplayName"] == repo_plist["CFBundleName"]
    assert meta["KomaLibraryName"] == repo_plist["KomaLibraryName"]
    assert (meta["CFBundleShortVersionString"], meta["CFBundleVersion"]) == (
        repo_plist["CFBundleShortVersionString"], repo_plist["CFBundleVersion"])
    for editor, count in ((False, 9), (True, 28)):
        desc, = run(app, root, root, [("describe", {})], editor)
        assert desc["appVersion"] == meta["CFBundleShortVersionString"]
        assert desc["build"] == meta["CFBundleVersion"] and desc["appName"] == meta["CFBundleName"]
        assert desc["apiVersion"] == 1 and desc["renderVersion"] == 8
        assert len(desc["profiles"]) == 35 and len(desc["tools"]) == count
        assert not desc["includeImages"] and desc["editor"] == editor
        assert desc["previewEdit"] == editor and desc["maxColorSamples"] == 0
        assert desc["capabilities"]["diagnostics"] and desc["capabilities"]["referenceMatch"]
        assert desc["capabilities"]["dualTrack"] and desc["capabilities"]["culling"]
        assert desc["capabilities"]["presets"] == editor and desc["capabilities"]["batchSync"] == editor
    print("PASS signed", desc["appName"], desc["appVersion"], desc["build"],
          f"9/28 tools, 35 profiles, API 1, render {desc['renderVersion']}")
    if not raw:
        return
    initial = digest(raw)
    edit = {"recipeId": "portra400_documentary", "scannerHead": "portraScan1", "enableGrain": False,
            "grading": {"exposureEv": .35, "shadows": .1,
                        "masks": [{"kind": 2, "x": .5, "y": .5, "u": .35, "v": .35, "ev": .65}]}}
    results = []
    for i, target in enumerate([app, previous] if previous else [app]):
        # Compare only apps with the same current renderer. See legacy.py for a pinned v6 replay.
        args = {"input": raw.name, "edit": edit}
        preview, export = run(target, raw.parent, root, [
            ("preview", args), ("export", dict(args, output=f"test{i}.tiff"))])
        file = root / export["output"]
        with Image.open(file) as image:
            assert image.tag_v2[258] == (16, 16, 16) and image.format == "TIFF"
            assert max(image.size) > max(preview["width"], preview["height"])
            # Compare full 16-bit strips, independent of capture metadata or TIFF dates.
            h = hashlib.sha256()
            with file.open("rb") as stream:
                for offset, length in zip(image.tag_v2[273], image.tag_v2[279]):
                    stream.seek(offset)
                    strip = stream.read(length)
                    assert len(strip) == length
                    h.update(strip)
            results.append((preview, image.size, h.digest()))
            print("PASS RAW + Portra scan + grading + radial mask, 16-bit TIFF", image.size)
    assert digest(raw) == initial and results[0] == results[-1]
    if previous:
        print("PASS reference and current preview statistics and TIFF strips identical, RAW unchanged")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        check(Path(sys.argv[1]).resolve(), Path(temp), *(Path(arg).resolve() for arg in sys.argv[2:]))
