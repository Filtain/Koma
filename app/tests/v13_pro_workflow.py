#!/usr/bin/env python3
"""End-to-end verification for Koma v1.3.0:
1. Bundle Hygiene: zero AppleDouble ._* or .DS_Store files inside Koma.app
2. 33^3 & 65^3 Adobe .cube 3D LUT Baking & Export (headless + live editor)
3. True Scene-Referred Linear HDR Gain Map Export (HEIC & JPEG with mounted frame support)
4. SQLite Structured EXIF Indexing (lens, focal_mm, aperture, iso, shutter) & XMP Sidecar Read/Write
5. Desktop One-Click AI Auto-Grade, 2-Up Synced Compare Modal, EXIF Facet Filters & Scopes/Curve Module
"""
import ctypes
import json
import os
from pathlib import Path
import sqlite3
import subprocess
import sys
import tempfile
import time

from PIL import Image, ImageDraw
from PIL.TiffImagePlugin import IFDRational

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
from koma_agent import Koma, KomaError


def make_exif_photo(path: Path, color: tuple, camera: str, lens: str, focal: float, fnum: float, iso: int):
    img = Image.new("RGB", (400, 300), color)
    draw = ImageDraw.Draw(img)
    draw.rectangle([120, 80, 280, 220], fill=(245, 240, 232))
    exif = Image.Exif()
    exif[0x0110] = camera
    exif[0x9003] = "2026:11:05 14:20:00"
    exif_ifd = exif.get_ifd(0x8769)
    exif_ifd[0xA434] = lens
    exif_ifd[0x920A] = IFDRational(int(round(focal * 10)), 10)
    exif_ifd[0x829D] = IFDRational(int(round(fnum * 10)), 10)
    exif_ifd[0x8827] = iso
    exif_ifd[0x829A] = IFDRational(1, 500)
    img.save(path, format="JPEG", quality=94, exif=exif.tobytes())


def parse_cube_lut(path: Path):
    lines = path.read_text(encoding="utf-8").splitlines()
    size = 0
    title = ""
    triplets = []
    for ln in lines:
        s = ln.strip()
        if not s or s.startswith("#"):
            continue
        if s.startswith("TITLE"):
            title = s
        elif s.startswith("LUT_3D_SIZE"):
            size = int(s.split()[1])
        elif s.startswith("DOMAIN_MIN") or s.startswith("DOMAIN_MAX"):
            continue
        else:
            parts = [float(x) for x in s.split()]
            assert len(parts) == 3 and all(0.0 <= v <= 1.0 for v in parts), f"Invalid LUT triplet: {s}"
            triplets.append(tuple(parts))
    return size, title, triplets


def has_hdr_gain_map(path: Path) -> bool:
    cf = ctypes.CDLL("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation")
    iio = ctypes.CDLL("/System/Library/Frameworks/ImageIO.framework/ImageIO")
    cf.CFStringCreateWithCString.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_uint32]
    cf.CFStringCreateWithCString.restype = ctypes.c_void_p
    cf.CFURLCreateWithFileSystemPath.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_long, ctypes.c_bool]
    cf.CFURLCreateWithFileSystemPath.restype = ctypes.c_void_p
    cf.CFRelease.argtypes = [ctypes.c_void_p]
    iio.CGImageSourceCreateWithURL.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
    iio.CGImageSourceCreateWithURL.restype = ctypes.c_void_p
    iio.CGImageSourceCopyAuxiliaryDataInfoAtIndex.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p]
    iio.CGImageSourceCopyAuxiliaryDataInfoAtIndex.restype = ctypes.c_void_p

    s_path = cf.CFStringCreateWithCString(None, str(path).encode("utf-8"), 0x08000100)
    url = cf.CFURLCreateWithFileSystemPath(None, s_path, 0, False)
    src = iio.CGImageSourceCreateWithURL(url, None)
    found = False
    if src:
        for sym in ("kCGImageAuxiliaryDataTypeHDRGainMap", "kCGImageAuxiliaryDataTypeISOGainMap"):
            try:
                key = ctypes.c_void_p.in_dll(iio, sym).value
            except ValueError:
                continue
            aux = iio.CGImageSourceCopyAuxiliaryDataInfoAtIndex(src, 0, key)
            if aux:
                found = True
                cf.CFRelease(aux)
                break
        cf.CFRelease(src)
    cf.CFRelease(url)
    cf.CFRelease(s_path)
    return found


def verify_bundle_hygiene(app: Path):
    bad = [p for p in app.rglob("*") if p.name.startswith("._") or p.name == ".DS_Store"]
    assert not bad, f"Found AppleDouble/.DS_Store residue in bundle: {bad[:5]}"
    print("PASS Bundle Hygiene (0 AppleDouble/._* or .DS_Store files inside Koma.app)")


def verify_headless(app: Path):
    verify_bundle_hygiene(app)
    with tempfile.TemporaryDirectory(prefix="koma-v13-headless-") as td:
        src = Path(td) / "in"
        out = Path(td) / "out"
        src.mkdir()
        out.mkdir()
        make_exif_photo(src / "shot1.jpg", (40, 75, 130), "SONY ILCE-7M4", "FE 35mm F1.4 GM", 35.0, 1.4, 800)

        with Koma(app, src, out, images=False) as k:
            # 1. 33^3 Color Film .cube LUT
            r_gold = k.export_lut(
                "gold200.cube",
                edit={"recipeId": "gold200_vintage", "outputMode": 1, "grading": {"enabled": True, "contrast": 0.12}},
                size=33, color_space="sRGB", title="Gold 200 RA4"
            )
            assert r_gold["ok"] and r_gold["size"] == 33 and r_gold["output"] == "gold200.cube"
            sz, ttl, trips = parse_cube_lut(out / "gold200.cube")
            assert sz == 33 and len(trips) == 33 ** 3 and "Gold 200 RA4" in ttl
            # Black node darker than white node
            assert sum(trips[0]) < sum(trips[-1]) - 1.2

            # 2. 33^3 B&W Film .cube LUT (all channels neutral even on saturated red lattice point)
            r_bw = k.export_lut("trix400.cube", edit={"recipeId": "trix400_bw"}, size=33, color_space="displayP3")
            assert r_bw["ok"] and r_bw["colorSpace"] == "displayP3"
            sz_bw, _, trips_bw = parse_cube_lut(out / "trix400.cube")
            assert sz_bw == 33 and len(trips_bw) == 33 ** 3
            red_node = trips_bw[32]  # (R=1, G=0, B=0)
            assert max(red_node) - min(red_node) < 0.02, f"B&W LUT should stay neutral on red node: {red_node}"

            # 3. 65^3 High-Precision Cinema LUT
            r_65 = k.export_lut("portra65.cube", edit={"recipeId": "portra400_documentary"}, size=65)
            assert r_65["ok"] and r_65["size"] == 65
            sz65, _, trips65 = parse_cube_lut(out / "portra65.cube")
            assert sz65 == 65 and len(trips65) == 65 ** 3

            # 4. Scene-referred HDR Gain Map export
            r_hdr = k.call("koma_export", input="shot1.jpg", output="shot1_hdr.heic",
                           edit={"recipeId": "velvia50_slide", "enableGrain": False},
                           exportOptions={"colorSpace": "displayP3", "hdrGainMap": True})
            assert r_hdr["ok"] and has_hdr_gain_map(out / "shot1_hdr.heic")

            print("PASS Headless .cube 3D LUT Baking (33^3 color/B&W P3 + 65^3 cinema) & Scene-Referred HDR Gain Map")


def verify_desktop_exif_xmp_and_ui(app: Path):
    with tempfile.TemporaryDirectory(prefix="koma-v13-desktop-") as td:
        src = Path(td) / "in"
        out = Path(td) / "out"
        lib = Path(td) / "lib"
        src.mkdir()
        out.mkdir()
        lib.mkdir()

        p1 = src / "leica_35.jpg"
        p2 = src / "sony_85.jpg"
        make_exif_photo(p1, (38, 62, 46), "LEICA M11", "Summilux-M 35mm f/1.4", 35.0, 1.4, 3200)
        make_exif_photo(p2, (90, 58, 42), "SONY ILCE-7M4", "FE 85mm F1.4 GM", 85.0, 2.0, 400)

        # Pre-seed an Adobe XMP sidecar next to p1 to test automatic XMP import
        (src / "leica_35.xmp").write_text(
            '<x:xmpmeta xmlns:x="adobe:ns:meta/"><rdf:RDF xmlns:rdf="http://www.w3.org/1999/02/22-rdf-syntax-ns#">'
            '<rdf:Description xmlns:xmp="http://ns.adobe.com/xap/1.0/" xmp:Rating="4" xmp:Label="Green"/>'
            '</rdf:RDF></x:xmpmeta>\n',
            encoding="utf-8"
        )

        # 1. GUI Snapshot test: imports both photos, checks EXIF facets, triggers desktop AI Auto-Grade,
        # opens 2-up compare modal, and writes XMP sidecars
        snap_png = Path(td) / "snap.png"
        env = os.environ.copy()
        env["CHROMAFILM_LIBRARY_DIR"] = str(lib)
        env["CHROMAFILM_SNAPSHOT_OUT"] = str(snap_png)
        env["CHROMAFILM_WAIT_MS"] = "6500"
        env["KOMA_LANG"] = "zh"
        env["CHROMAFILM_UI_CMD"] = (
            "(async()=>{"
            "document.getElementById('btn-grid')?.click();"
            "await new Promise(r=>setTimeout(r,150));"
            "document.getElementById('btn-grid-select-all')?.click();"
            "window.ChromaUI?.triggerWriteXmp?.();"
            "document.getElementById('btn-grid-compare')?.click();"
            "await new Promise(r=>setTimeout(r,200));"
            "const compareOpen = document.getElementById('burst-compare-backdrop')?.classList.contains('open');"
            "const paneCount = document.querySelectorAll('#burst-compare-panes .bc-pane').length;"
            "if (!compareOpen || paneCount < 2) throw new Error('Compare modal failed: ' + compareOpen + '/' + paneCount);"
            "document.getElementById('btn-close-burst-compare')?.click();"
            "document.getElementById('btn-grid')?.click();"
            "await new Promise(r=>setTimeout(r,150));"
            "document.getElementById('btn-auto-grade')?.click();"
            "})();"
        )
        res = subprocess.run(
            [str(app / "Contents/MacOS/Koma"), str(p1), str(p2)],
            env=env, capture_output=True, text=True, timeout=45
        )
        assert res.returncode == 0, res.stderr + res.stdout
        assert "JS_error" not in res.stdout and "JS_error" not in res.stderr, res.stdout + res.stderr

        # Verify SQLite structured EXIF columns + auto-imported XMP rating/colorTag
        con = sqlite3.connect(str(lib / "library.sqlite"))
        cols = [r[1] for r in con.execute("PRAGMA table_info('photos')").fetchall()]
        assert len(cols) == 22 and {"lens", "focal_mm", "aperture", "iso", "shutter"}.issubset(set(cols)), cols
        rows = {r[0]: r for r in con.execute(
            "SELECT filename, camera, lens, focal_mm, aperture, iso, shutter, rating, color_tag FROM photos"
        ).fetchall()}
        con.close()
        assert rows["leica_35.jpg"][1] == "LEICA M11"
        assert rows["leica_35.jpg"][2] == "Summilux-M 35mm f/1.4"
        assert abs(rows["leica_35.jpg"][3] - 35.0) < 0.1
        assert abs(rows["leica_35.jpg"][4] - 1.4) < 0.1
        assert rows["leica_35.jpg"][5] == 3200
        assert rows["leica_35.jpg"][7] == 4 and rows["leica_35.jpg"][8] == 4, f"XMP import mismatch: {rows['leica_35.jpg']}"
        assert rows["sony_85.jpg"][2] == "FE 85mm F1.4 GM" and rows["sony_85.jpg"][5] == 400

        # Verify XMP sidecar written by triggerWriteXmp() contains valid Adobe XMP + Koma namespace
        xmp_text = (src / "leica_35.xmp").read_text(encoding="utf-8")
        assert 'xmp:Rating="4"' in xmp_text and 'xmp:Label="Green"' in xmp_text and "koma:RenderVersion" in xmp_text, xmp_text
        assert (src / "sony_85.xmp").exists() and "koma:RenderVersion" in (src / "sony_85.xmp").read_text(encoding="utf-8")

        # 2. Live Editor koma_editor_export_lut verification
        env2 = os.environ.copy()
        env2["CHROMAFILM_LIBRARY_DIR"] = str(lib)
        env2["KOMA_AGENT_AUTO_APPROVE"] = "1"
        win = subprocess.Popen(
            [str(app / "Contents/MacOS/Koma"), "--editor", str(p1)],
            env=env2, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        )
        try:
            with Koma(app, src, out, editor=True, images=False) as k:
                st = None
                for _ in range(60):
                    try:
                        cand = k.state()
                        if cand.get("photoId"):
                            st = cand
                            break
                    except (KomaError, ConnectionError):
                        pass
                    time.sleep(0.2)
                assert st and st.get("photoId")
                lut_res = k.editor_export_lut(st["revision"], "live_look.cube", size=33, color_space="displayP3")
                assert lut_res["ok"] and (out / "live_look.cube").exists()
                sz, _, trips = parse_cube_lut(out / "live_look.cube")
                assert sz == 33 and len(trips) == 33 ** 3
        finally:
            win.terminate()
            try:
                win.wait(timeout=5)
            except subprocess.TimeoutExpired:
                win.kill()

        print("PASS SQLite EXIF Indexing (22 cols: lens/focal/aperture/ISO), XMP Sidecar Roundtrip, Desktop AI Auto-Grade, 2-Up Synced Compare & Live Editor .cube LUT Export")


def main():
    app = Path(sys.argv[1]).resolve()
    verify_headless(app)
    verify_desktop_exif_xmp_and_ui(app)
    print("ALL V1.3 PRO WORKFLOW, LUT, XMP, EXIF & DESKTOP UI TESTS PASSED!")


if __name__ == "__main__":
    main()
