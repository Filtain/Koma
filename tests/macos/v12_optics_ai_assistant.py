#!/usr/bin/env python3
"""End-to-end verification for Koma v1.2.0:
1. Independent Film Grain Strength (0 / 1 / 2 monotonic + bit-identical at 1.0)
2. Independent Optical Halation Strength (0 / 1 / 2 monotonic + bit-identical at 1.0)
3. ISO 21496-1 / Apple HDR Gain Map Export (HEIC & JPEG with EXIF + auxiliary Gain Map)
4. Proactive Closed-Loop Auto-Grading (koma_auto_grade + live koma_editor_auto_grade)
5. On-Device Apple Vision Burst Similarity Clustering & Best-Pick (koma_cluster + koma_editor_cluster)
"""
import base64
import ctypes
import io
import json
import math
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from PIL import Image, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "sdk/python"))
from koma_agent import Koma, KomaError


def make_gray_patch(path: Path):
    img = Image.new("RGB", (320, 240), (128, 128, 128))
    img.save(path, format="PNG")


def make_neon_lamp(path: Path):
    img = Image.new("RGB", (1000, 750), (14, 16, 22))
    draw = ImageDraw.Draw(img)
    # Bright tungsten specular lamp at center (radius 45px) to trigger optical TIR halation
    cx, cy, r = 500, 375, 45
    draw.ellipse([cx - r, cy - r, cx + r, cy + r], fill=(255, 252, 245))
    img.save(path, format="PNG")


def make_dark_green_cast(path: Path):
    img = Image.new("RGB", (360, 270), (22, 42, 24))
    draw = ImageDraw.Draw(img)
    for y in range(270):
        for x in range(0, 360, 6):
            r = int(20 + 28 * (x / 360.0))
            g = int(42 + 44 * (x / 360.0))
            b = int(22 + 24 * (y / 270.0))
            draw.line([(x, y), (x + 5, y)], fill=(r, g, b))
    draw.rectangle([120, 75, 240, 195], fill=(64, 86, 56))
    img.save(path, format="PNG")


def make_burst_set(src: Path):
    # Scene A (sharp hero): crisp architectural geometric grid with warm sunset sky
    a_sharp = Image.new("RGB", (400, 300), (48, 92, 168))
    draw = ImageDraw.Draw(a_sharp)
    draw.rectangle([0, 175, 400, 300], fill=(168, 118, 76))
    for x in range(30, 380, 24):
        draw.rectangle([x, 85, x + 12, 220], fill=(235, 228, 214), outline=(30, 34, 42), width=2)
    draw.ellipse([290, 28, 350, 88], fill=(252, 218, 118))
    a_sharp.save(src / "burst_a_sharp.jpg", format="JPEG", quality=95)

    # Scene A (blurry burst duplicate): same composition, slight motion blur
    a_blur = a_sharp.filter(ImageFilter.GaussianBlur(radius=3.5))
    a_blur.save(src / "burst_a_blur.jpg", format="JPEG", quality=92)

    # Scene B (completely distinct subject): deep forest organic circles on dark emerald backdrop
    b_scene = Image.new("RGB", (400, 300), (18, 52, 34))
    draw_b = ImageDraw.Draw(b_scene)
    for idx, (cx, cy, rad, col) in enumerate([
        (90, 90, 65, (212, 54, 48)),
        (230, 155, 85, (238, 186, 44)),
        (320, 80, 52, (42, 162, 198)),
        (135, 230, 58, (186, 68, 152)),
    ]):
        draw_b.ellipse([cx - rad, cy - rad, cx + rad, cy + rad], fill=col, outline=(245, 245, 245), width=3)
    b_scene.save(src / "scene_b_distinct.jpg", format="JPEG", quality=95)


def center_variance(img: Image.Image) -> float:
    crop = img.crop((img.width // 4, img.height // 4, 3 * img.width // 4, 3 * img.height // 4))
    pix = list(crop.getdata())
    lumas = [0.299 * r + 0.587 * g + 0.114 * b for (r, g, b) in pix]
    mean = sum(lumas) / len(lumas)
    return sum((v - mean) ** 2 for v in lumas) / len(lumas)


def halo_ring_red_excess(img: Image.Image) -> float:
    # Measure warm red halo intensity in the physical TIR halation ring 2..16px outside the lamp edge (r=45)
    cx, cy = img.width // 2, img.height // 2
    acc, cnt = 0.0, 0
    for y in range(max(0, cy - 64), min(img.height, cy + 64)):
        for x in range(max(0, cx - 64), min(img.width, cx + 64)):
            d = math.hypot(x - cx, y - cy)
            if 47.0 <= d <= 61.0:
                r, g, b = img.getpixel((x, y))
                acc += (r - 0.5 * (g + b))
                cnt += 1
    return acc / max(1, cnt)


def has_hdr_gain_map(path: Path) -> bool:
    """Inspect via macOS ImageIO C API (ctypes) for HDRGainMap or ISOGainMap auxiliary data."""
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


def verify_optics_and_hdr(app: Path):
    with tempfile.TemporaryDirectory(prefix="koma-v12-optics-") as td:
        src = Path(td) / "in"
        out = Path(td) / "out"
        src.mkdir()
        out.mkdir()
        make_gray_patch(src / "gray.png")
        make_neon_lamp(src / "lamp.png")

        with Koma(app, src, out, images=True) as k:
            # 1. Grain Strength 0 / 1 / 2 monotonic + bit-identical at 1.0
            k.call("koma_export", input="gray.png", output="grain_default.png",
                   edit={"recipeId": "trix400_bw", "enableGrain": True})
            k.call("koma_export", input="gray.png", output="grain_1.png",
                   edit={"recipeId": "trix400_bw", "enableGrain": True, "grainAmount": 1.0})
            k.call("koma_export", input="gray.png", output="grain_0.png",
                   edit={"recipeId": "trix400_bw", "enableGrain": True, "grainAmount": 0.0})
            k.call("koma_export", input="gray.png", output="grain_2.png",
                   edit={"recipeId": "trix400_bw", "enableGrain": True, "grainAmount": 2.0})

            img_def = Image.open(out / "grain_default.png").convert("RGB")
            img_1 = Image.open(out / "grain_1.png").convert("RGB")
            img_0 = Image.open(out / "grain_0.png").convert("RGB")
            img_2 = Image.open(out / "grain_2.png").convert("RGB")
            assert list(img_def.getdata()) == list(img_1.getdata()), "grainAmount=1.0 must be bit-identical to default"
            v0, v1, v2 = center_variance(img_0), center_variance(img_1), center_variance(img_2)
            assert v0 < 1.0 and v0 < v1 < v2, f"Expected monotonic grain variance: {v0:.2f} < {v1:.2f} < {v2:.2f}"

            # 2. Optical Halation Strength 0 / 1 / 2 monotonic + bit-identical at 1.0
            k.call("koma_export", input="lamp.png", output="hal_default.png",
                   edit={"recipeId": "cinestill800t_cinema", "enableGrain": False})
            k.call("koma_export", input="lamp.png", output="hal_1.png",
                   edit={"recipeId": "cinestill800t_cinema", "enableGrain": False, "halationAmount": 1.0})
            k.call("koma_export", input="lamp.png", output="hal_0.png",
                   edit={"recipeId": "cinestill800t_cinema", "enableGrain": False, "halationAmount": 0.0})
            k.call("koma_export", input="lamp.png", output="hal_2.png",
                   edit={"recipeId": "cinestill800t_cinema", "enableGrain": False, "halationAmount": 2.0})

            h_def = Image.open(out / "hal_default.png").convert("RGB")
            h_1 = Image.open(out / "hal_1.png").convert("RGB")
            h_0 = Image.open(out / "hal_0.png").convert("RGB")
            h_2 = Image.open(out / "hal_2.png").convert("RGB")
            assert list(h_def.getdata()) == list(h_1.getdata()), "halationAmount=1.0 must be bit-identical to default"
            r0, r1, r2 = halo_ring_red_excess(h_0), halo_ring_red_excess(h_1), halo_ring_red_excess(h_2)
            assert r0 < r1 < r2, f"Expected monotonic halation ring red excess: {r0:.2f} < {r1:.2f} < {r2:.2f}"

            # 3. ISO 21496-1 / Apple HDR Gain Map export (HEIC & JPEG)
            res_heic = k.call("koma_export", input="lamp.png", output="lamp_hdr.heic",
                              edit={"recipeId": "velvia50_slide", "enableGrain": False},
                              exportOptions={"colorSpace": "displayP3", "hdrGainMap": True, "jpegQuality": 92})
            assert res_heic["ok"] and (out / "lamp_hdr.heic").stat().st_size > 1500
            assert has_hdr_gain_map(out / "lamp_hdr.heic"), "HEIC export missing HDR/ISO Gain Map auxiliary image"

            res_jpg = k.call("koma_export", input="lamp.png", output="lamp_hdr.jpg",
                             edit={"recipeId": "velvia50_slide", "enableGrain": False},
                             exportOptions={"colorSpace": "displayP3", "hdrGainMap": True, "jpegQuality": 92})
            assert res_jpg["ok"] and (out / "lamp_hdr.jpg").stat().st_size > 1500
            assert has_hdr_gain_map(out / "lamp_hdr.jpg"), "JPEG export missing HDR/ISO Gain Map auxiliary image"

            print(f"PASS Independent Grain ({v0:.2f} < {v1:.2f} < {v2:.2f}), Optical Halation ({r0:.2f} < {r1:.2f} < {r2:.2f}), and ISO/Apple HDR Gain Map (HEIC+JPEG)")


def verify_headless_ai_assistant(app: Path):
    with tempfile.TemporaryDirectory(prefix="koma-v12-ai-") as td:
        src = Path(td) / "in"
        out = Path(td) / "out"
        src.mkdir()
        out.mkdir()
        make_dark_green_cast(src / "dark_cast.png")
        make_burst_set(src)

        with Koma(app, src, out, images=True) as k:
            # 4. Headless Closed-Loop Auto-Grade
            ag = k.auto_grade("dark_cast.png", intent="editorial_film", output="autograde_compare.jpg")
            assert ag["ok"] and ag["iterations"] >= 1
            assert ag["finalLoss"] < ag["initialLoss"], f"Expected loss decrease: {ag['initialLoss']} -> {ag['finalLoss']}"
            assert ag["finalScore"] > ag["initialScore"], f"Expected score increase: {ag['initialScore']} -> {ag['finalScore']}"
            assert "jpegBase64" in ag and len(base64.b64decode(ag["jpegBase64"])) > 2000
            assert (out / "autograde_compare.jpg").exists()
            assert ag["edit"]["recipeId"] in {"portra400_documentary", "portra800_warm"}

            # 5. Headless On-Device Apple Vision Burst Similarity Clustering
            cl = k.cluster(["burst_a_sharp.jpg", "burst_a_blur.jpg", "scene_b_distinct.jpg"], distance_threshold=0.65)
            assert cl["ok"] and cl["evaluatedCount"] == 3
            assert cl["clusterCount"] == 2, f"Expected 2 clusters (burst A + scene B), got {cl['clusterCount']}: {cl}"
            burst_clusters = [c for c in cl["clusters"] if c["isBurst"]]
            assert len(burst_clusters) == 1 and burst_clusters[0]["count"] == 2
            assert burst_clusters[0]["bestPick"]["input"] == "burst_a_sharp.jpg", f"Expected sharp frame as bestPick: {burst_clusters[0]}"

            print(f"PASS Headless AI Auto-Grade ({ag['initialScore']} -> {ag['finalScore']} in {ag['iterations']} rounds) & Vision Burst Clustering ({cl['engine']}, 3 -> 2 clusters, bestPick=burst_a_sharp.jpg)")


def verify_live_editor_ai_assistant(app: Path):
    with tempfile.TemporaryDirectory(prefix="koma-v12-live-") as td:
        src = Path(td) / "in"
        out = Path(td) / "out"
        lib = Path(td) / "lib"
        src.mkdir()
        out.mkdir()
        lib.mkdir()
        make_dark_green_cast(src / "dark_cast.png")
        make_burst_set(src)

        env = os.environ.copy()
        env["CHROMAFILM_LIBRARY_DIR"] = str(lib)
        env["KOMA_AGENT_AUTO_APPROVE"] = "1"
        env["KOMA_LANG"] = "zh"
        koma_bin = app / "Contents/MacOS/Koma"
        win = subprocess.Popen(
            [str(koma_bin), "--editor", str(src / "dark_cast.png"),
             str(src / "burst_a_sharp.jpg"), str(src / "burst_a_blur.jpg"), str(src / "scene_b_distinct.jpg")],
            env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        )
        try:
            st = None
            with Koma(app, src, out, editor=True, images=True) as k:
                for _ in range(80):
                    try:
                        cand = k.state()
                        if cand.get("photoId"):
                            st = cand
                            break
                    except (KomaError, ConnectionError):
                        pass
                    time.sleep(0.2)
                assert st and st.get("photoId"), "Editor failed to load photo"

                # Wait until all 4 photos are in library
                photos = []
                for _ in range(40):
                    photos = k.call("koma_editor_photos")["photos"]
                    if len(photos) == 4:
                        break
                    time.sleep(0.2)
                assert len(photos) == 4, photos
                by_name = {p["filename"]: p["photoId"] for p in photos}

                # Select dark_cast.png if not already active
                if st["photoId"] != by_name["dark_cast.png"]:
                    k.call("koma_editor_select", revision=st["revision"], photoId=by_name["dark_cast.png"])
                    for _ in range(40):
                        try:
                            cur = k.state()
                            if cur.get("photoId") == by_name["dark_cast.png"]:
                                st = cur
                                break
                        except KomaError:
                            pass
                        time.sleep(0.2)

                # Live closed-loop auto-grade (apply=True) + single undo step + visual proof
                ag = k.editor_auto_grade(st["revision"], intent="natural", apply=True, output="live_ag.jpg")
                assert ag["ok"] and ag["applied"] is True and ag["canUndo"] is True
                assert ag["finalScore"] > ag["initialScore"], ag
                assert "jpegBase64" in ag and (out / "live_ag.jpg").exists()

                # Verify single undo works cleanly
                undone = k.call("koma_editor_history", revision=ag["revision"], action="undo")
                assert undone["ok"] and undone["canRedo"] is True

                # Live Vision burst clustering + auto-rate best picks
                burst_ids = [by_name["burst_a_sharp.jpg"], by_name["burst_a_blur.jpg"], by_name["scene_b_distinct.jpg"]]
                cl = k.editor_cluster(undone["revision"], burst_ids, distance_threshold=0.65,
                                      apply_best_pick_ratings=True, best_pick_rating=4, favorite_best_picks=True)
                assert cl["ok"] and cl["clusterCount"] == 2 and cl["appliedBestPickRatings"] is True
                assert cl["ratedBestPickCount"] == 2
                burst_group = [c for c in cl["clusters"] if c["isBurst"]][0]
                assert burst_group["bestPick"]["filename"] == "burst_a_sharp.jpg"

                print(f"PASS Live Editor AI Assistant (auto_grade {ag['initialScore']}->{ag['finalScore']} + undo + Vision burst cluster rated {cl['ratedBestPickCount']} best picks)")
        finally:
            win.terminate()
            try:
                win.wait(timeout=5)
            except subprocess.TimeoutExpired:
                win.kill()


def main():
    app = Path(sys.argv[1]).resolve()
    verify_optics_and_hdr(app)
    verify_headless_ai_assistant(app)
    verify_live_editor_ai_assistant(app)
    print("ALL V1.2 OPTICS, XDR HDR & ACTIVE AI ASSISTANT TESTS PASSED!")


if __name__ == "__main__":
    main()
