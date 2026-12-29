"""Verify Koma's systematic AI grading tools: diagnostics, koma_analyze, presets, and batch sync."""
import json
import os
from pathlib import Path
import sqlite3
import subprocess
import sys
import tempfile
import time

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "sdk/python"))
from koma_agent import Koma, KomaError


def make_test_images(folder: Path):
    # Target: cooler, slightly underexposed portrait-ish patch + dark outer border
    src = Image.new("RGB", (320, 240), (42, 50, 62))
    for y in range(60, 180):
        for x in range(100, 220):
            src.putpixel((x, y), (165, 128, 108))
    src.save(folder / "hero.png")

    # Second photo in same shoot (will be batch-synced)
    alt = Image.new("RGB", (320, 240), (58, 66, 74))
    alt.save(folder / "frame2.png")

    # Reference: warmer golden film look with brighter midtone majority (>60% area)
    ref = Image.new("RGB", (320, 240), (78, 62, 46))
    for y in range(25, 215):
        for x in range(30, 290):
            ref.putpixel((x, y), (218, 174, 122))
    ref.save(folder / "ref_warm.png")


def verify_headless(app: Path):
    with tempfile.TemporaryDirectory(prefix="koma-sys-hl-") as td:
        root = Path(td)
        src, dst = root / "in", root / "out"
        src.mkdir(); dst.mkdir()
        make_test_images(src)
        with Koma(app, src, dst) as k:
            desc = k.call("koma_describe")
            assert desc["renderVersion"] == 9
            caps = desc["capabilities"]
            assert caps["diagnostics"] is True and caps["referenceMatch"] is True
            assert caps["dualTrack"] is True and caps["culling"] is True
            assert caps["presets"] is False and caps["batchSync"] is False
            assert caps["metadata"] is False and caps["exif"] is False
            assert caps["variants"] is False and caps["batchExport"] is False
            assert len(desc["tools"]) == 9

            # 1. Single-photo diagnostics in koma_preview & koma_analyze
            prev = k.preview("hero.png")
            diag = prev["diagnostics"]
            assert set(diag.keys()) >= {"tones", "zones", "chroma", "skin", "framing", "swatches", "histogram16"}
            assert len(diag["histogram16"]) == 16 and abs(sum(diag["histogram16"]) - 1.0) < 0.02
            assert len(diag["swatches"]) == 5
            assert diag["skin"]["fraction"] > 0.10

            # 2. Reference matching via koma_analyze
            an = k.analyze("hero.png", reference="ref_warm.png")
            assert an["input"] == "hero.png" and an["reference"] == "ref_warm.png"
            assert "diagnostics" in an and "referenceDiagnostics" in an
            assert "delta" in an and an["delta"]["lumaDiff"] > 0.0
            assert len(an["proposals"]) == 3

            # 3. Every returned proposal edit MUST validate & render cleanly in koma_preview
            for prop in an["proposals"]:
                trial = k.preview("hero.png", edit=prop["edit"])
                assert trial["ok"] and "diagnostics" in trial
                assert trial["diagnostics"]["tones"]["p50"] > diag["tones"]["p50"] * 0.85

            # 4. Reject invalid reference path traversal
            try:
                k.analyze("hero.png", reference="../escape.png")
                raise AssertionError("Expected invalid_input")
            except KomaError as e:
                assert e.code == "invalid_input"
    print("PASS headless diagnostics & koma_analyze (3 schema-valid proposals verified)")


def verify_editor(app: Path):
    with tempfile.TemporaryDirectory(prefix="koma-sys-ed-") as td:
        root = Path(td)
        src, dst, lib_dir = root / "in", root / "out", root / "lib"
        src.mkdir(); dst.mkdir(); lib_dir.mkdir()
        make_test_images(src)
        exe = app / "Contents/MacOS/Koma"
        env = dict(os.environ, CHROMAFILM_LIBRARY_DIR=str(lib_dir))
        gui = subprocess.Popen(
            [str(exe), "--editor", str(src / "hero.png"), str(src / "frame2.png")],
            env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE
        )
        try:
            with Koma(app, src, dst, editor=True) as k:
                desc = k.call("koma_describe")
                assert len(desc["tools"]) == 28
                assert desc["capabilities"]["presets"] and desc["capabilities"]["batchSync"]

                # Wait for editor socket & photo load
                st = None
                deadline = time.time() + 30
                while time.time() < deadline:
                    try:
                        cand = k.state()
                        if cand.get("photoId"):
                            st = cand
                            break
                    except KomaError:
                        pass
                    time.sleep(0.25)
                assert st and st["photoId"], "Editor failed to load photo in time"

                # Wait until both photos are listed
                photos = []
                deadline = time.time() + 15
                while time.time() < deadline:
                    photos = k.call("koma_editor_photos")["photos"]
                    if len(photos) >= 2:
                        break
                    time.sleep(0.25)
                assert len(photos) >= 2, f"Expected >=2 photos, got {photos}"

                # 1. Verify koma_editor_preview returns diagnostics on live trial
                st = k.state()
                trial = k.preview(revision=st["revision"], edit={"recipeId": "portra400_documentary", "outputMode": 1})
                assert trial["previewOnly"] and "diagnostics" in trial
                assert len(trial["diagnostics"]["histogram16"]) == 16

                # 2. Verify koma_editor_presets: list -> apply curated -> save user -> list -> delete
                listed = k.presets(st["revision"], "list")
                assert len(listed["curatedLooks"]) >= 6 and len(listed["builtins"]) >= 4

                applied = k.presets(st["revision"], "apply", name="gold_afternoon", strength=0.8)
                assert applied["source"] == "curated"
                rev = applied["revision"]

                saved = k.presets(rev, "save", name="Agent Systematic Gold", includeFilm=True)
                assert saved["saved"] == "Agent Systematic Gold" and saved["totalUserPresets"] >= 1
                assert (lib_dir / "grade-presets.json").exists()

                listed2 = k.presets(rev, "list")
                assert any(p["name"] == "Agent Systematic Gold" for p in listed2["userPresets"])

                # 3. Verify target photo's crop is preserved across koma_editor_sync
                other = [p["photoId"] for p in photos if p["photoId"] != st["photoId"]][0]
                sel = k.call("koma_editor_select", revision=rev, photoId=other)
                deadline = time.time() + 15
                st2 = None
                while time.time() < deadline:
                    try:
                        cand = k.state()
                        if cand["photoId"] == other:
                            st2 = cand
                            break
                    except KomaError as exc:
                        if exc.code != "editor_busy":
                            raise
                    time.sleep(0.2)
                assert st2 and st2["photoId"] == other
                cropped = k.apply(st2["revision"], corrections={"crop": [0.1, 0.1, 0.8, 0.8], "angle": 2.5})
                assert cropped["ok"]

                # Switch back to hero photo and batch-sync onto `other`
                k.call("koma_editor_select", revision=cropped["revision"], photoId=st["photoId"])
                deadline = time.time() + 15
                st_hero = None
                while time.time() < deadline:
                    try:
                        cand = k.state()
                        if cand["photoId"] == st["photoId"]:
                            st_hero = cand
                            break
                    except KomaError as exc:
                        if exc.code != "editor_busy":
                            raise
                    time.sleep(0.2)
                assert st_hero and st_hero["photoId"] == st["photoId"]

                synced = k.sync(st_hero["revision"], [other], include_film=True, include_grading=True, include_masks=False)
                assert synced["syncedCount"] == 1 and synced["photoIds"] == [other]

                # Verify directly in SQLite that `other` got gold200_vintage AND kept its exact crop + angle!
                con = sqlite3.connect(str(lib_dir / "library.sqlite"))
                row = con.execute("SELECT edit_json FROM photos WHERE id=?", (other,)).fetchone()
                con.close()
                saved_other = json.loads(row[0])
                assert saved_other["recipeId"] == "gold200_vintage", saved_other.get("recipeId")
                assert saved_other["corrections"]["crop"] == [0.1, 0.1, 0.8, 0.8]
                assert abs(saved_other["corrections"]["angle"] - 2.5) < 1e-6

                # Clean up saved preset via delete
                deleted = k.presets(st_hero["revision"], "delete", name="Agent Systematic Gold")
                assert deleted["deleted"] == "Agent Systematic Gold"
        finally:
            gui.terminate()
            try:
                gui.wait(timeout=8)
            except subprocess.TimeoutExpired:
                gui.kill()
    print("PASS editor diagnostics, presets (list/apply/save/delete), and atomic batch sync (crop preserved)")


if __name__ == "__main__":
    app_path = Path(sys.argv[1]).resolve()
    verify_headless(app_path)
    verify_editor(app_path)
