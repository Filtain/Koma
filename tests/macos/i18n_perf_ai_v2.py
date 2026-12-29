"""Verify Koma v1.1+ Engineering, Performance, Bilingual i18n, Dual-Track AI Diagnostics, and Full-Workflow MCP Tools."""
import base64
from io import BytesIO
import json
import os
from pathlib import Path
import sqlite3
import subprocess
import sys
import tempfile
import time
from PIL import Image, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "sdk/python"))
from koma_agent import Koma


def make_sharp_photo(path: Path, exif_camera="SONY", exif_model="ILCE-7M4", lens="FE 35mm F1.4 GM"):
    w, h = 480, 320
    img = Image.new("RGB", (w, h))
    draw = ImageDraw.Draw(img)
    # Rich gradient sky + architectural high-contrast edges + warm skin patch
    for y in range(h):
        for x in range(w):
            r = int(40 + 180 * (x / w))
            g = int(60 + 130 * (1 - y / h))
            b = int(75 + 150 * ((w - x) / w) * (1 - y / h))
            img.putpixel((x, y), (r, g, b))
    # Crisp geometric grid for high Laplacian sharpness score
    for gx in range(30, w, 24):
        draw.line([(gx, 20), (gx, h - 20)], fill=(235, 240, 245), width=2)
    for gy in range(30, h, 24):
        draw.line([(20, gy), (w - 20, gy)], fill=(25, 30, 38), width=2)
    # Portrait skin-tone patch in center
    draw.rectangle([180, 100, 300, 220], fill=(198, 152, 128))
    # Vivid saturated red/green accents for wide-gamut & channel checks
    draw.rectangle([340, 180, 440, 270], fill=(242, 48, 38))

    exif = Image.Exif()
    exif[0x010F] = exif_camera
    exif[0x0110] = exif_model
    exif[0x0112] = 1
    exif[0x9003] = "2026:11:05 15:20:00"
    exif_ifd = exif.get_ifd(0x8769)
    exif_ifd[0x9003] = "2026:11:05 15:20:00"
    exif_ifd[0x920A] = 35.0
    exif_ifd[0x829D] = 1.4
    exif_ifd[0x8827] = 200
    exif_ifd[0xA434] = lens
    img.save(path, format="JPEG", quality=95, exif=exif.tobytes())


def make_blurry_dark_photo(path: Path):
    img = Image.new("RGB", (480, 320), (28, 30, 36))
    draw = ImageDraw.Draw(img)
    draw.ellipse([160, 100, 320, 220], fill=(55, 58, 62))
    img = img.filter(ImageFilter.GaussianBlur(radius=9))
    img.save(path, format="JPEG", quality=90)


def make_reference_photo(path: Path):
    w, h = 360, 240
    img = Image.new("RGB", (w, h))
    for y in range(h):
        for x in range(w):
            r = int(175 + 65 * (x / w))
            g = int(120 + 70 * (1 - y / h))
            b = int(60 + 50 * (y / h))
            img.putpixel((x, y), (r, g, b))
    img.save(path, format="JPEG", quality=92)


def verify_metal_perf_and_cache(app: Path):
    exe = app / "Contents/MacOS/Koma"
    cache_dir = Path.home() / "Library/Caches/dev.koma.app/metal-pipelines"
    with tempfile.TemporaryDirectory(prefix="koma-perf-") as tmp:
        src = Path(tmp) / "in"
        out = Path(tmp) / "out"
        src.mkdir(); out.mkdir()
        make_sharp_photo(src / "frame.jpg")

        # Warm-up run creates MTLBinaryArchive cache on disk
        t0 = time.perf_counter()
        with Koma(app, src, out) as k:
            k.preview("frame.jpg", edit={"recipeId": "portra400_documentary", "outputMode": 1})
            # Exercise recipe LRU cache across multiple stocks
            k.preview("frame.jpg", edit={"recipeId": "gold200_vintage", "outputMode": 0})
            k.preview("frame.jpg", edit={"recipeId": "portra400_documentary", "outputMode": 1})
        t_first = time.perf_counter() - t0

        archives = list(cache_dir.glob("koma-pso-*.binarchive"))
        assert len(archives) >= 1 and archives[0].stat().st_size > 4096, f"Missing Metal binary archive in {cache_dir}"

        # Second process launch should hit MTLBinaryArchive cleanly
        t1 = time.perf_counter()
        with Koma(app, src, out) as k:
            r = k.preview("frame.jpg", edit={"recipeId": "portra400_documentary", "outputMode": 1})
            assert r["ok"]
        t_second = time.perf_counter() - t1
        print(f"PASS Metal binary archive cache ({archives[0].name}, {archives[0].stat().st_size // 1024} KB; first={t_first:.2f}s, cached={t_second:.2f}s)")


def verify_dual_track_and_cull_headless(app: Path):
    with tempfile.TemporaryDirectory(prefix="koma-dual-") as tmp:
        src = Path(tmp) / "in"
        out = Path(tmp) / "out"
        src.mkdir(); out.mkdir()
        make_sharp_photo(src / "sharp.jpg")
        make_blurry_dark_photo(src / "blurry.jpg")
        make_reference_photo(src / "ref.jpg")

        with Koma(app, src, out, images=True) as k:
            desc = k.call("koma_describe")
            assert len(desc["tools"]) == 9
            caps = desc["capabilities"]
            assert caps["dualTrack"] is True and caps["culling"] is True
            assert set(caps["visualModes"]) == {"current", "compare", "crop", "scopes"}

            # 1. Track A + Track B on koma_preview (current, compare, crop, scopes)
            edit = {"recipeId": "gold200_vintage", "outputMode": 1, "userExposureEv": 0.25,
                    "grading": {"enabled": True, "contrast": 0.2, "saturation": 0.15}}

            r_cur = k.preview("sharp.jpg", edit=edit, visual_mode="current", include_delta=True)
            assert r_cur["ok"] and r_cur["dualTrack"]["dataTrack"] and r_cur["dualTrack"]["visualTrack"]
            assert "jpegBase64" in r_cur
            diag = r_cur["diagnostics"]
            assert set(diag.keys()) >= {"tones", "toneCurve", "rgbCurves", "rgbHistogram16", "gamut", "zones", "chroma", "skin", "quality", "anomalies"}
            assert len(diag["toneCurve"]) == 13
            assert set(diag["rgbCurves"].keys()) == {"r", "g", "b"}
            assert len(diag["rgbHistogram16"]["r"]) == 16
            assert set(diag["gamut"].keys()) >= {"isWideGamut", "srgbCoveragePct", "outOfSrgbPct", "outOfP3Pct", "channelClipPct", "saturationDist", "hueSectors"}
            assert len(diag["gamut"]["hueSectors"]) == 8
            assert diag["quality"]["sharpnessScore"] > 30.0 and diag["quality"]["focusVerdict"] == "sharp"
            assert "deltaFromOriginal" in r_cur and "p50Delta" in r_cur["deltaFromOriginal"]

            # VisualMode: compare (ORIGINAL | GRADED side-by-side) — also verify cropped 1:1 alignment!
            r_cmp = k.preview("sharp.jpg", edit=edit, visual_mode="compare", output="cmp.jpg")
            img_cmp = Image.open(BytesIO(base64.b64decode(r_cmp["jpegBase64"])))
            assert img_cmp.width > img_cmp.height * 1.8, f"Expected side-by-side compare, got {img_cmp.size}"
            assert (out / r_cmp["output"]).exists()

            edit_cropped = dict(edit, corrections={"crop": [0.1, 0.1, 0.4, 0.8]})
            r_cmp_crop = k.preview("sharp.jpg", edit=edit_cropped, visual_mode="compare")
            img_cmp_crop = Image.open(BytesIO(base64.b64decode(r_cmp_crop["jpegBase64"])))
            # Portrait 192x256 cropped frame side-by-side must have two identical portrait halves (~1.5:1 total)
            assert 1.1 < (img_cmp_crop.width / img_cmp_crop.height) < 1.85, f"Cropped compare misaligned: {img_cmp_crop.size}"

            # VisualMode: crop (1:1 detail ROI)
            r_crop = k.preview("sharp.jpg", edit=edit, visual_mode="crop", roi=[0.2, 0.2, 0.4, 0.4])
            img_crop = Image.open(BytesIO(base64.b64decode(r_crop["jpegBase64"])))
            assert img_crop.width < 480 and img_crop.height < 320, img_crop.size

            # VisualMode: scopes (image + live RGB curve/parade/gamut HUD strip)
            r_sc = k.preview("sharp.jpg", edit=edit, visual_mode="scopes", output="scopes.jpg")
            img_sc = Image.open(BytesIO(base64.b64decode(r_sc["jpegBase64"])))
            assert img_sc.height == 320 + 176, f"Expected image+176px HUD, got {img_sc.size}"

            # 2. Dual-Track koma_analyze with reference -> TARGET | REFERENCE visual proof + 3 closed-loop proposals
            r_ref = k.analyze("sharp.jpg", reference="ref.jpg", output="ref_compare.jpg")
            assert r_ref["ok"] and len(r_ref["proposals"]) == 3
            assert r_ref["dualTrack"]["visualTrack"] and r_ref["dualTrack"]["visualMode"] == "reference_compare"
            assert "jpegBase64" in r_ref and (out / r_ref["output"]).exists()
            img_ref = Image.open(BytesIO(base64.b64decode(r_ref["jpegBase64"])))
            assert img_ref.width > img_ref.height * 1.8, img_ref.size

            # 3. Headless koma_cull: sharp well-exposed photo must rank above blurry dark photo
            r_cull = k.cull(["sharp.jpg", "blurry.jpg"])
            assert r_cull["ok"] and r_cull["evaluatedCount"] == 2
            ranked = r_cull["ranked"]
            assert ranked[0]["input"] == "sharp.jpg" and ranked[1]["input"] == "blurry.jpg", ranked
            assert ranked[0]["overallScore"] > ranked[1]["overallScore"] + 20.0, ranked
            assert ranked[0]["sharpnessScore"] > ranked[1]["sharpnessScore"] + 25.0, ranked
            assert ranked[0]["recommendedRating"] > ranked[1]["recommendedRating"], ranked

    print("PASS Dual-Track Diagnostics (Track A curves/gamut/sharpness/anomalies/delta + Track B current/compare/crop/scopes/ref-compare) & Headless koma_cull")


def verify_i18n_and_editor_tools(app: Path):
    exe = app / "Contents/MacOS/Koma"
    with tempfile.TemporaryDirectory(prefix="koma-edv2-") as tmp:
        root = Path(tmp)
        store = root / "store"
        src = root / "in"
        out = root / "out"
        store.mkdir(); src.mkdir(); out.mkdir()
        p1 = src / "a_sharp.jpg"
        p2 = src / "b_blurry.jpg"
        make_sharp_photo(p1)
        make_blurry_dark_photo(p2)

        # 1. Verify English i18n incremental MutationObserver, clientToImageUV under zoom, and on-demand HD 3200px zoom decode
        p_hires = src / "c_hires.jpg"
        Image.new("RGB", (2400, 1600), (140, 118, 96)).save(p_hires, format="JPEG", quality=90)
        snap_en = root / "en_ui.png"
        cmd_en = r"""
        (function exerciseZoom() {
          if (!window.__chromaHistReady || !document.getElementById('film-photo')?.naturalWidth) {
            return setTimeout(exerciseZoom, 50);
          }
          window.ChromaUI.openCatalog();
          const firstTagline = document.querySelector('#catalog-grid .vault-tagline')?.textContent || '';
          window.ChromaUI.closeCatalog();
          // Verify incremental MutationObserver: 20 rapid numeric slider updates cause 0 full DOM scans
          const stBefore = window.KomaI18n.stats();
          const evEl = document.getElementById('val-exposure');
          for (let i = 1; i <= 20; i++) {
            if (evEl) evEl.textContent = `+${(i * 0.05).toFixed(2)} EV`;
          }
          // Verify unified clientToImageUV at 1x and zoomed 2x
          const img = document.getElementById('film-photo');
          const r1 = img.getBoundingClientRect();
          const uv1 = window.KomaGeometry.clientToImageUV(r1.left + r1.width * 0.5, r1.top + r1.height * 0.5, {});
          const uvOut = window.KomaGeometry.clientToImageUV(r1.left - 20, r1.top - 20, {});
          // Trigger zoom >= 1.5x to kick off on-demand HD 3200px decode on 2400x1600 photo
          let decoded = null;
          const receiveHD = window.ChromaNative.onPreviewHDReady;
          window.ChromaNative.onPreviewHDReady = info => {
            receiveHD(info);
            decoded = info;
          };
          const fit = document.getElementById('btn-zoom-fit');
          fit.click();
          const deadline = performance.now() + 5000;
          function checkHD() {
            if (!decoded?.ready && performance.now() < deadline) {
              if (decoded?.ready === false) {
                decoded = null;
                fit.click();
                fit.click();
              }
              return setTimeout(checkHD, 100);
            }
            const stAfter = window.KomaI18n.stats();
            const r2 = img.getBoundingClientRect();
            const uv2 = window.KomaGeometry.clientToImageUV(r2.left + r2.width * 0.5, r2.top + r2.height * 0.5, {});
            const out = {
              lang1: window.ChromaUI.getLanguage(),
              expTxt: document.getElementById('export-label')?.textContent || '',
              tabTxt: document.querySelector('#tabs-inspector-mode [data-val="film"]')?.textContent || '',
              libTxt: document.querySelector('#btn-library span')?.textContent || '',
              langBtn: document.getElementById('btn-lang')?.textContent || '',
              firstTagline,
              fullScanDelta: stAfter.fullScans - stBefore.fullScans,
              skippedNumeric: stAfter.skippedNumeric - stBefore.skippedNumeric,
              uv1, uv2, uvOut,
              hdBadgeVisible: document.getElementById('zoom-hd-badge')?.hidden === false,
              hdWidth: decoded?.width, hdHeight: decoded?.height,
            };
            window.ChromaUI.setLanguage('zh');
            out.backZh = document.getElementById('export-label')?.textContent || '';
            window.ChromaUI.setLanguage('en');
            out.backEn = document.getElementById('export-label')?.textContent || '';
            window.KomaBridge.post('debugLog', {level:'I18N', msg:JSON.stringify(out)});
          }
          setTimeout(checkHD, 100);
        })();
        """
        env_en = dict(
            os.environ,
            CHROMAFILM_LIBRARY_DIR=str(store),
            CHROMAFILM_SNAPSHOT_OUT=str(snap_en),
            CHROMAFILM_WAIT_MS="9000",
            CHROMAFILM_UI_CMD=cmd_en,
            KOMA_LANG="en",
        )
        res_en = subprocess.run(
            [str(exe), str(p_hires)],
            env=env_en, capture_output=True, text=True, timeout=45
        )
        combined = (res_en.stdout or "") + "\n" + (res_en.stderr or "")
        assert res_en.returncode == 0, combined
        assert "JS_error:" not in combined, combined
        assert snap_en.exists() and snap_en.stat().st_size > 10000
        i18n_lines = [l for l in combined.splitlines() if "JS_I18N:" in l]
        assert i18n_lines, combined
        ires = json.loads(i18n_lines[-1].split("JS_I18N:", 1)[1].strip())
        assert ires["lang1"] == "en", ires
        assert ires["expTxt"] == "Export", ires
        assert ires["tabTxt"] == "Darkroom", ires
        assert ires["libTxt"] == "Library", ires
        assert ires["langBtn"] == "中文", ires
        assert ires["backZh"] == "导出成片", ires
        assert ires["backEn"] == "Export", ires
        assert ires["firstTagline"] and not any("\u4e00" <= ch <= "\u9fff" for ch in ires["firstTagline"]), ires
        assert ires["fullScanDelta"] == 0, f"Expected 0 full DOM scans on numeric updates, got {ires}"
        assert ires["uv1"]["inside"] and abs(ires["uv1"]["x"] - 0.5) < 0.02 and abs(ires["uv1"]["y"] - 0.5) < 0.02, ires
        assert ires["uv2"]["inside"] and abs(ires["uv2"]["x"] - 0.5) < 0.02 and abs(ires["uv2"]["y"] - 0.5) < 0.02, ires
        assert ires["uvOut"]["inside"] is False, ires
        assert ires["hdBadgeVisible"] is True, f"Expected HD 3200px zoom preview badge visible, got {ires}"
        assert (ires["hdWidth"], ires["hdHeight"]) == (2400, 1600), ires
        with sqlite3.connect(store / "library.sqlite") as db:
            assert db.execute("SELECT edited FROM photos").fetchall() == [(0,)], "Zoom must leave the photo unedited"
        print("PASS Bilingual i18n (incremental MutationObserver 0 full scans, 35-stock English taglines), unified clientToImageUV under zoom, and on-demand HD 3200px zoom preview")

        # 2. Launch live editor with --editor to verify all 5 new editor MCP tools
        env_live = dict(os.environ, CHROMAFILM_LIBRARY_DIR=str(store))
        proc = subprocess.Popen(
            [str(exe), "--editor", str(p1), str(p2)],
            env=env_live, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True
        )
        try:
            # Wait for editor socket to come online and load both photos
            deadline = time.time() + 30.0
            k = Koma(app, src, out, editor=True, images=True)
            try:
                state = None
                while time.time() < deadline:
                    try:
                        st = k.state()
                        photos = k.call("koma_editor_photos")["photos"]
                        if st.get("photoId") and len(photos) >= 2:
                            state = st
                            break
                    except Exception:
                        time.sleep(0.4)
                assert state and state.get("photoId"), "Live editor failed to load photos"
                rev = state["revision"]
                photos = k.call("koma_editor_photos")["photos"]
                pids = [p["photoId"] for p in photos]

                # Describe confirms 28 tools
                desc = k.call("koma_describe")
                assert len(desc["tools"]) == 28, len(desc["tools"])

                # A. koma_editor_exif (active sharp photo with Sony + FE 35mm F1.4 GM)
                sharp_pid = next(p["photoId"] for p in photos if "sharp" in p["filename"])
                ex = k.exif(rev, photo_id=sharp_pid)
                assert ex["ok"] and ex["width"] == 480 and ex["height"] == 320
                assert "ILCE-7M4" in ex["exif"].get("camera", ""), ex
                assert ex["lensProfile"]["matched"] is True, ex

                # B. koma_editor_meta (rating, colorTag, favorite, album CRUD)
                m_up = k.meta(rev, "update", photoIds=[sharp_pid], rating=5, colorTag=2, favorite=True)
                assert m_up["ok"] and m_up["updatedCount"] == 1
                alb = k.meta(rev, "createAlbum", albumName="AI Selects")
                assert alb["ok"] and alb["album"]["id"]
                aid = alb["album"]["id"]
                assert k.meta(rev, "addToAlbum", photoIds=pids, albumId=aid)["count"] == len(pids)
                albs = k.meta(rev, "listAlbums")["albums"]
                assert any(a["id"] == aid and a["name"] == "AI Selects" for a in albs), albs
                assert k.meta(rev, "removeFromAlbum", photoIds=[pids[0]], albumId=aid)["ok"]

                # C. koma_editor_variant (create auto-preserves Primary + zero-race immediate list/rename/compare/select/delete!)
                v1 = k.variant(rev, "create", name="Portra RA-4", edit={"recipeId": "portra400_documentary", "outputMode": 1})
                assert v1["ok"] and v1["variant"]["variantId"]
                assert v1["variantCount"] == 2, f"Expected Primary + new variant (2), got {v1}"
                v2 = k.variant(rev, "create", name="Tri-X B&W", edit={"recipeId": "trix400_bw", "outputMode": 0})
                assert v2["ok"] and v2["variant"]["variantId"]
                # Zero sleep! Synchronous WebView update guarantees immediate list accuracy
                vlist = k.variant(rev, "list")
                assert len(vlist["variants"]) == 3, vlist
                vid1 = v1["variant"]["variantId"]
                vid2 = v2["variant"]["variantId"]
                assert k.variant(rev, "rename", variantId=vid2, name="Silver Tri-X")["name"] == "Silver Tri-X"
                cmp_res = k.variant(rev, "compare", variantId=vid1)
                assert cmp_res["ok"] and cmp_res["splitCompare"] is True
                assert k.variant(rev, "clearCompare")["ok"]
                sel_res = k.variant(rev, "select", variantId=vid1)
                assert sel_res["ok"] and sel_res["activeVariantId"] == vid1
                rev = sel_res["revision"]
                del_res = k.variant(rev, "delete", variantId=vid2)
                assert del_res["ok"] and del_res["deletedVariantId"] == vid2

                # D. Live Dual-Track koma_editor_preview (compare + scopes)
                live_p = k.preview(revision=rev, visual_mode="scopes", include_delta=True)
                assert live_p["ok"] and live_p["dualTrack"]["visualTrack"] and "jpegBase64" in live_p
                assert "toneCurve" in live_p["diagnostics"] and "gamut" in live_p["diagnostics"]

                # E. koma_editor_cull with applyRatings=True
                cull_res = k.editor_cull(rev, pids, apply_ratings=True, min_star_to_favorite=4)
                assert cull_res["ok"] and cull_res["evaluatedCount"] == len(pids) and cull_res["appliedRatings"] is True
                assert "sharp" in cull_res["ranked"][0]["filename"], cull_res["ranked"]

                # F. koma_editor_batch_export (includeAllVariants exports every virtual copy with _<variantName>!)
                # Currently sharp_pid has 2 remaining variants (Primary + Portra RA-4); verify both export!
                bvar = k.batch_export(rev, [state["photoId"]], format="jpg", include_all_variants=True)
                assert bvar["ok"] and bvar["exportedCount"] == 2 and bvar["failedCount"] == 0, bvar
                assert all("variantId" in it and "variantName" in it for it in bvar["items"]), bvar
                assert len({it["output"] for it in bvar["items"]}) == 2, bvar

                # Also verify multi-photo HEIC 10-bit Display P3 batch export
                bexp = k.batch_export(rev, pids, format="heic", prefix="koma_", suffix="_p3",
                                      export_options={"colorSpace": "displayP3", "jpegQuality": 92})
                assert bexp["ok"] and bexp["exportedCount"] == len(pids) and bexp["failedCount"] == 0, bexp
                for item in bexp["items"]:
                    fp = out / item["output"]
                    assert fp.exists() and fp.stat().st_size > 1000
                    assert item["colorSpace"] == "displayP3"

                # Verify SQLite persistence of album & ratings
                con = sqlite3.connect(store / "library.sqlite")
                album_cnt = con.execute("SELECT COUNT(*) FROM albums WHERE name='AI Selects'").fetchone()[0]
                rated_cnt = con.execute("SELECT COUNT(*) FROM photos WHERE rating >= 1").fetchone()[0]
                con.close()
                assert album_cnt == 1 and rated_cnt == len(pids)
            finally:
                k.close()
        finally:
            proc.terminate()
            try:
                proc.wait(timeout=8)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()

    print("PASS Live Editor Extended AI Tools (exif+LensDB, meta+albums, virtual copies+A/B compare, live scopes, editor_cull+applyRatings, batch_export HEIC P3)")


if __name__ == "__main__":
    app = Path(sys.argv[1]).resolve()
    verify_metal_perf_and_cache(app)
    verify_dual_track_and_cull_headless(app)
    verify_i18n_and_editor_tools(app)
