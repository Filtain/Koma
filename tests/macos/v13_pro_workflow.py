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
sys.path.insert(0, str(ROOT / "sdk/python"))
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
    # Verify every CSS class referenced in index.html exists in ui/studio-web/*.css
    import re
    web_dir = app / "Contents/Resources/web"
    html = (web_dir / "index.html").read_text(encoding="utf-8")
    css_all = "\n".join(p.read_text(encoding="utf-8") for p in web_dir.glob("*.css"))
    html_classes = set()
    for m in re.finditer(r'class="([^"]+)"', html):
        for c in m.group(1).split():
            html_classes.add(c)
    state_only = {"hidden", "active", "open", "selected", "disabled", "on"}
    missing = sorted(c for c in html_classes if f".{c}" not in css_all and c not in state_only)
    assert not missing, f"Undefined CSS classes in index.html: {missing}"
    print("PASS Bundle Hygiene (0 AppleDouble/.DS_Store & 0 undefined CSS classes in index.html)")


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

            # 3. 65^3 High-Precision Cinema LUT + Zero Cross-Slice Bleed + ASCII Title Sanitization
            r_65 = k.export_lut("portra65.cube", edit={"recipeId": "portra400_documentary"}, size=65, title="胶片 · Portra 65")
            assert r_65["ok"] and r_65["size"] == 65
            sz65, ttl65, trips65 = parse_cube_lut(out / "portra65.cube")
            assert sz65 == 65 and len(trips65) == 65 ** 3
            assert all(32 <= ord(ch) <= 126 for ch in ttl65), f"Non-ASCII LUT title: {ttl65!r}"
            # Node (R=0,G=0,B=1) sits directly adjacent to bright white node (R=64,G=64,B=0) in 2D row packing.
            # With CF_OPTICS_FLAG_POINTWISE, R and G must NOT bleed from the white row above!
            n000 = trips65[0]
            n001 = trips65[65 * 65]
            assert abs(n001[0] - n000[0]) < 0.04 and abs(n001[1] - n000[1]) < 0.04, (
                f"65^3 LUT cross-slice spatial bleed detected: n000={n000} n001={n001}"
            )

            # 3b. RAW linear Kelvin WB shift is faithfully baked into the .cube 3D LUT
            r_cool = k.export_lut("wb_cool.cube", edit={"recipeId": "portra400_documentary", "rawTemp": 3400}, size=17)
            r_warm = k.export_lut("wb_warm.cube", edit={"recipeId": "portra400_documentary", "rawTemp": 7600}, size=17)
            assert r_cool["ok"] and r_warm["ok"]
            _, _, tc = parse_cube_lut(out / "wb_cool.cube")
            _, _, tw = parse_cube_lut(out / "wb_warm.cube")
            mid_idx = 8 * 17 * 17 + 8 * 17 + 8
            assert (tw[mid_idx][0] - tw[mid_idx][2]) > (tc[mid_idx][0] - tc[mid_idx][2]) + 0.08, (tc[mid_idx], tw[mid_idx])

            # 3c. Wide-gamut Display P3 preservation under Lateral CA + Spot Healing (no sRGB negative clamp!)
            p3_icc_path = Path("/System/Library/ColorSync/Profiles/Display P3.icc")
            if p3_icc_path.exists():
                p3_img = Image.new("RGB", (320, 240), (255, 0, 0))
                p3_img.save(src / "p3_red.png", format="PNG", icc_profile=p3_icc_path.read_bytes())
                r_plain = k.call("koma_export", input="p3_red.png", output="p3_red_plain.tiff",
                                 edit={}, exportOptions={"colorSpace": "displayP3"})
                r_ca = k.call(
                    "koma_export", input="p3_red.png", output="p3_red_ca.tiff",
                    edit={
                        "corrections": {
                            "caRed": 1.5,
                            "caBlue": -0.8,
                            "spots": [{"mode": "heal", "x": 0.5, "y": 0.5, "sx": 0.35, "sy": 0.5, "radius": 0.08}],
                        },
                    },
                    exportOptions={"colorSpace": "displayP3"},
                )
                assert r_plain["ok"] and r_ca["ok"]
                with Image.open(out / r_plain["output"]) as im_pl, Image.open(out / r_ca["output"]) as im_ca:
                    px_pl = im_pl.getpixel((160, 120))
                    px_ca = im_ca.getpixel((160, 120))
                    # Must match plain wide-gamut P3 red identically (sRGB clipping shifts green +30 levels to ~51)
                    assert all(abs(px_ca[c] - px_pl[c]) <= 1 for c in range(3)) and px_ca[1] <= 25, (
                        f"CA/Spot Healing clipped Display P3 wide-gamut red: plain={px_pl}, ca+spot={px_ca}"
                    )

            # 3d. Black Pro-Mist resolution-independent tiled full-res export consistency
            for tag, (lw, lh) in (("sm", (900, 600)), ("lg", (2400, 1600))):
                lamp = Image.new("RGB", (lw, lh), (12, 12, 16))
                ld = ImageDraw.Draw(lamp)
                rad = int(round(lw * 0.04))
                ld.ellipse([lw // 2 - rad, lh // 2 - rad, lw // 2 + rad, lh // 2 + rad], fill=(255, 252, 246))
                lamp.save(src / f"lamp_{tag}.png", format="PNG")
            mist_edit = {
                "grading": {"enabled": True, "mistAmount": 0.85, "mistRadius": 1.0, "mistThreshold": 0.30},
            }
            r_sm = k.call("koma_export", input="lamp_sm.png", output="mist_sm.png", edit=mist_edit)
            r_lg = k.call("koma_export", input="lamp_lg.png", output="mist_lg.png", edit=mist_edit)
            assert r_sm["ok"] and r_lg["ok"]
            def sample_mist_ring(path: Path) -> float:
                with Image.open(path) as im:
                    w0, h0 = im.size
                    cx, cy = w0 // 2, h0 // 2
                    # Sample at 7.5% of width from center (well outside the 4% lamp disc, inside full mist halo)
                    d_px = int(round(w0 * 0.075))
                    vals = [
                        sum(im.getpixel((cx + d_px, cy))) / 3.0,
                        sum(im.getpixel((cx - d_px, cy))) / 3.0,
                        sum(im.getpixel((cx, cy + d_px))) / 3.0,
                        sum(im.getpixel((cx, cy - d_px))) / 3.0,
                    ]
                    return sum(vals) / len(vals)
            ring_sm = sample_mist_ring(out / r_sm["output"])
            ring_lg = sample_mist_ring(out / r_lg["output"])
            assert ring_sm > 18.0 and ring_lg > ring_sm * 0.70, (
                f"Tiled Black Pro-Mist bloom shrank vs single-tile preview: sm={ring_sm:.1f}, lg={ring_lg:.1f}"
            )

            # 4. Scene-referred HDR Gain Map export (10-bit HEIC preferred on macOS 15+)
            r_hdr = k.call("koma_export", input="shot1.jpg", output="shot1_hdr.heic",
                           edit={"recipeId": "velvia50_slide", "enableGrain": False},
                           exportOptions={"colorSpace": "displayP3", "hdrGainMap": True})
            assert r_hdr["ok"] and has_hdr_gain_map(out / "shot1_hdr.heic")

            # 5. Headless GPU texture cache invalidation across preview -> export_lut -> preview & auto_grade -> preview
            base_ed = {"recipeId": "portra400_documentary", "enableGrain": False}
            p_before = k.preview("shot1.jpg", edit=base_ed)
            assert p_before["ok"] and p_before["width"] == 400 and p_before["height"] == 300
            lut_mid = k.export_lut("mid_check.cube", edit=base_ed, size=33, color_space="sRGB")
            assert lut_mid["ok"]
            p_after_lut = k.preview("shot1.jpg", edit={**base_ed, "grading": {"enabled": True, "exposureEv": 0.1}})
            assert p_after_lut["ok"] and p_after_lut["width"] == 400 and p_after_lut["height"] == 300
            assert p_after_lut["meanLuma"] > p_before["meanLuma"], "Stale LUT GPU texture reused after koma_export_lut!"
            ag_mid = k.auto_grade("shot1.jpg", intent="editorial_film")
            assert ag_mid["ok"] and ag_mid["iterations"] >= 1
            p_after_ag = k.preview("shot1.jpg", edit=base_ed)
            assert p_after_ag["ok"] and abs(p_after_ag["meanLuma"] - p_before["meanLuma"]) < 1e-3

            print("PASS Headless .cube 3D LUT (0-bleed 65^3 + ASCII title), Wide-Gamut CA/Spot, Tiled Black Pro-Mist, HDR Gain Map & GPU Cache Safety")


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

        # Pre-seed an Adobe XMP sidecar next to p1 with Lightroom crs: + Dublin Core keywords
        # to verify BOTH automatic XMP import AND non-destructive XML merge on write-back
        (src / "leica_35.xmp").write_text(
            '<x:xmpmeta xmlns:x="adobe:ns:meta/">\n'
            ' <rdf:RDF xmlns:rdf="http://www.w3.org/1999/02/22-rdf-syntax-ns#">\n'
            '  <rdf:Description rdf:about="" xmlns:xmp="http://ns.adobe.com/xap/1.0/" '
            'xmlns:crs="http://ns.adobe.com/camera-raw-settings/1.0/" '
            'xmlns:dc="http://purl.org/dc/elements/1.1/" '
            'xmp:CreatorTool="Adobe Photoshop Lightroom Classic 14.0" '
            'xmp:Rating="4" xmp:Label="Green" crs:Temperature="5600">\n'
            '   <dc:subject><rdf:Bag><rdf:li>Street</rdf:li></rdf:Bag></dc:subject>\n'
            '  </rdf:Description>\n'
            ' </rdf:RDF>\n'
            '</x:xmpmeta>\n',
            encoding="utf-8"
        )

        # 1. GUI Snapshot test: imports both photos, checks EXIF facets, triggers desktop AI Auto-Grade,
        # opens 2-up compare modal (verifying mode toggle + Escape close), and writes merged XMP sidecars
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
            "document.getElementById('btn-bc-mode-toggle')?.click();"
            "if (window.ChromaUI?.compareGrid?.getMode?.() !== 'graded') throw new Error('Compare mode toggle failed');"
            "window.dispatchEvent(new KeyboardEvent('keydown', { key: 'Escape' }));"
            "if (document.getElementById('burst-compare-backdrop')?.classList.contains('open')) throw new Error('Escape did not close compare modal');"
            "document.getElementById('btn-grid')?.click();"
            "await new Promise(r=>setTimeout(r,150));"
            "window.ChromaUI?.setInspectorSize?.(420, 520);"
            "const inspRect = document.getElementById('inspector')?.getBoundingClientRect();"
            "if (!inspRect || Math.abs(inspRect.width - 420) > 4 || Math.abs(inspRect.height - 520) > 4) throw new Error('Inspector resize failed: ' + JSON.stringify(inspRect));"
            "window.ChromaUI?.resetInspectorSize?.(true);"
            "document.querySelector('#tabs-inspector-mode [data-val=\"color\"]')?.click();"
            "await new Promise(r=>setTimeout(r,150));"
            "const cc = document.getElementById('curve-canvas');"
            "const cdata = cc?.getContext('2d')?.getImageData(0, 0, cc.width || 1, cc.height || 1)?.data;"
            "let nonZeroPx = 0; if (cdata) { for (let i = 3; i < cdata.length; i += 4) if (cdata[i] > 0) nonZeroPx++; }"
            "if (nonZeroPx < 50) throw new Error('Tone curve canvas is blank! nonZeroPx=' + nonZeroPx);"
            "window.ChromaUI?.clearAllFilters?.(false);"
            "const activeCol = document.querySelector('#lib-filter-colors .color-dot-btn.active')?.dataset?.color;"
            "if (activeCol !== '-1') throw new Error('clearAllFilters broke colorTag button: ' + activeCol);"
            "document.querySelector('#tabs-inspector-mode [data-val=\"film\"]')?.click();"
            "await new Promise(r=>setTimeout(r,100));"
            "const activePid = document.querySelector('.filmstrip-item.active')?.dataset?.photoId || window.ChromaUI.getLibraryPhotos()[0]?.id;"
            "const st0 = window.ChromaUI.agent({ name: 'koma_editor_state', photoId: activePid, arguments: {} });"
            "if (!st0.ok || !st0.photoId) throw new Error('editor_state failed: ' + JSON.stringify(st0));"
            "const origExp = st0.edit.userExposureEv || 0;"
            "const pRes1 = window.ChromaUI.agent({ name: 'koma_editor_apply', photoId: st0.photoId, arguments: { revision: st0.revision, mode: 'propose', proposalTitle: 'Pro 400H Airy', proposalSummary: 'Clean overcast highlights', edit: { userExposureEv: 0.35 } } });"
            "if (!pRes1.ok || !pRes1.proposed || pRes1.pendingProposal?.status !== 'pending_review') throw new Error('propose failed: ' + JSON.stringify(pRes1));"
            "const pBar = document.getElementById('ai-proposal-bar');"
            "if (!pBar || pBar.hidden) throw new Error('ai-proposal-bar did not open');"
            "document.getElementById('btn-proposal-compare')?.click();"
            "document.getElementById('btn-proposal-compare')?.click();"
            "document.getElementById('btn-proposal-reject')?.click();"
            "if (!pBar.hidden || window.ChromaUI.getProposalState().lastProposalDecision?.decision !== 'rejected') throw new Error('reject proposal failed');"
            "const stAfterReject = window.ChromaUI.agent({ name: 'koma_editor_state', photoId: st0.photoId, arguments: {} });"
            "if (Math.abs((stAfterReject.edit.userExposureEv || 0) - origExp) > 0.01) throw new Error('reject did not restore baseline');"
            "const pRes2 = window.ChromaUI.agent({ name: 'koma_editor_apply', photoId: stAfterReject.photoId, arguments: { revision: stAfterReject.revision, mode: 'propose', proposalTitle: 'Copy Look', edit: { userExposureEv: 0.25 } } });"
            "if (!pRes2.ok || !pRes2.proposed) throw new Error('propose 2 failed');"
            "document.getElementById('btn-proposal-variant')?.click();"
            "if (!pBar.hidden || window.ChromaUI.getProposalState().lastProposalDecision?.decision !== 'saved_as_variant') throw new Error('saveProposalAsVariant failed');"
            "await new Promise(r=>setTimeout(r,200));"
            "const stForAccept = window.ChromaUI.agent({ name: 'koma_editor_state', photoId: st0.photoId, arguments: {} });"
            "const pRes3 = window.ChromaUI.agent({ name: 'koma_editor_apply', photoId: stForAccept.photoId, arguments: { revision: stForAccept.revision, mode: 'propose', proposalTitle: 'Accept Look', edit: { userExposureEv: 0.15 } } });"
            "if (!pRes3.ok || !pRes3.proposed) throw new Error('propose 3 failed');"
            "document.getElementById('btn-proposal-accept')?.click();"
            "if (!pBar.hidden || window.ChromaUI.getProposalState().lastProposalDecision?.decision !== 'accepted') throw new Error('acceptProposal failed');"
            "const stAfterAccept = window.ChromaUI.agent({ name: 'koma_editor_state', photoId: st0.photoId, arguments: {} });"
            "if (Math.abs((stAfterAccept.edit.userExposureEv || 0) - 0.15) > 0.01) throw new Error('accept did not apply edit');"
            "window.dispatchEvent(new KeyboardEvent('keydown', { key: '1', metaKey: true }));"
            "window.dispatchEvent(new KeyboardEvent('keydown', { key: '0', metaKey: true }));"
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

        # Verify XMP sidecar written by triggerWriteXmp() preserved Lightroom crs: + dc:subject while adding koma:*
        xmp_text = (src / "leica_35.xmp").read_text(encoding="utf-8")
        assert 'xmp:Rating="4"' in xmp_text and 'xmp:Label="Green"' in xmp_text and "koma:RenderVersion" in xmp_text, xmp_text
        assert 'crs:Temperature="5600"' in xmp_text and "<rdf:li>Street</rdf:li>" in xmp_text, xmp_text
        assert "Adobe Photoshop Lightroom Classic 14.0" in xmp_text, xmp_text
        assert (src / "sony_85.xmp").exists() and "koma:RenderVersion" in (src / "sony_85.xmp").read_text(encoding="utf-8")

        # 1b. Verify automatic background EXIF backfill for legacy migrated catalogs
        con_bf = sqlite3.connect(str(lib / "library.sqlite"))
        con_bf.execute("UPDATE photos SET lens='', focal_mm=0, aperture=0, iso=0, shutter=''")
        con_bf.commit()
        con_bf.close()
        env_bf = os.environ.copy()
        env_bf["CHROMAFILM_LIBRARY_DIR"] = str(lib)
        env_bf["CHROMAFILM_SNAPSHOT_OUT"] = str(Path(td) / "snap_bf.png")
        env_bf["CHROMAFILM_WAIT_MS"] = "3200"
        res_bf = subprocess.run([str(app / "Contents/MacOS/Koma")], env=env_bf, capture_output=True, text=True, timeout=45)
        assert res_bf.returncode == 0 and "JS_error" not in res_bf.stderr, res_bf.stderr + res_bf.stdout
        con_bf2 = sqlite3.connect(str(lib / "library.sqlite"))
        bf_rows = {r[0]: r for r in con_bf2.execute("SELECT filename, lens, iso FROM photos").fetchall()}
        con_bf2.close()
        assert bf_rows["leica_35.jpg"][1] == "Summilux-M 35mm f/1.4" and bf_rows["leica_35.jpg"][2] == 3200, bf_rows
        assert bf_rows["sony_85.jpg"][1] == "FE 85mm F1.4 GM" and bf_rows["sony_85.jpg"][2] == 400, bf_rows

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
                prop_res = k.call("koma_editor_apply", revision=st["revision"], mode="propose",
                                  proposalTitle="Live IPC Proposal", proposalSummary="Testing native review bar",
                                  edit={"recipeId": "pro400h_airy", "userExposureEv": 0.18})
                assert prop_res["ok"] and prop_res.get("proposed") and prop_res["pendingProposal"]["status"] == "pending_review", prop_res
                st2 = k.state()
                assert st2.get("pendingProposal", {}).get("title") == "Live IPC Proposal", st2
                ag_prop = k.call("koma_editor_auto_grade", revision=st2["revision"], intent="airy_jp", propose=True)
                assert ag_prop["ok"] and ag_prop.get("proposed") and not ag_prop.get("applied") and ag_prop.get("pendingProposal"), ag_prop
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
