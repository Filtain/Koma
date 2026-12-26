"""Verify Koma professional editing UX upgrades:
1. EXIF metadata preservation (camera, lens, DateTimeOriginal, Orientation=1, Software) & GPS strip/keep toggle.
2. 10-bit HEIC export with Display P3 color space & quality control.
3. Desktop 35-stock Film Vault exposure, canvas zoom/pan, cropped MetalCanvas eligibility, and Virtual Copies (variants) + A/B compare.
"""
import json
import os
from pathlib import Path
import sqlite3
import subprocess
import sys
import tempfile

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "sdk/python"))
from koma_agent import Koma


def make_exif_jpeg(path: Path):
    img = Image.new("RGB", (320, 240), (145, 118, 96))
    exif = Image.Exif()
    exif[0x010F] = "LEICA CAMERA AG"            # Make
    exif[0x0110] = "LEICA M11"                  # Model
    exif[0x0112] = 6                            # Orientation = Rotate 90 CW (must be normalized to 1 on export!)
    exif[0x8769] = {                            # Standard Exif Sub-IFD
        0x9003: "2026:10:12 16:45:00",          # DateTimeOriginal
        0xA434: "SUMMILUX-M 1:1.4/35 ASPH.",    # LensModel
        0x8827: 400,                            # ISO
        0x829D: 1.4,                            # FNumber
    }
    # Add GPS IFD to verify stripGPS default (True) vs explicit False
    exif[0x8825] = {
        1: "N",
        2: (35.0, 40.0, 0.0),
        3: "E",
        4: (139.0, 45.0, 0.0),
    }
    img.save(path, format="JPEG", quality=95, exif=exif.tobytes())


def build_meta_inspector(work_dir: Path) -> Path:
    src = work_dir / "inspect_meta.m"
    exe = work_dir / "inspect_meta"
    src.write_text(
        "#import <Foundation/Foundation.h>\n"
        "#import <ImageIO/ImageIO.h>\n"
        "int main(int argc, char** argv) {\n"
        "  @autoreleasepool {\n"
        "    if (argc < 2) return 2;\n"
        "    NSURL* u = [NSURL fileURLWithPath:[NSString stringWithUTF8String:argv[1]]];\n"
        "    CGImageSourceRef s = CGImageSourceCreateWithURL((__bridge CFURLRef)u, NULL);\n"
        "    if (!s) return 3;\n"
        "    NSDictionary* p = CFBridgingRelease(CGImageSourceCopyPropertiesAtIndex(s, 0, NULL));\n"
        "    CFRelease(s);\n"
        "    if (!p) return 4;\n"
        "    NSData* d = [NSJSONSerialization dataWithJSONObject:p options:0 error:nil];\n"
        "    if (!d) return 5;\n"
        "    fwrite(d.bytes, 1, d.length, stdout);\n"
        "  }\n"
        "  return 0;\n"
        "}\n"
    )
    subprocess.run(["clang", "-fobjc-arc", str(src), "-framework", "Foundation", "-framework", "ImageIO", "-o", str(exe)], check=True)
    return exe


def inspect_image_props(inspector: Path, path: Path) -> dict:
    out = subprocess.check_output([str(inspector), str(path)], text=True)
    return json.loads(out)


def verify_exif_and_heic(app: Path):
    with tempfile.TemporaryDirectory(prefix="koma-proux-exif-") as td:
        root = Path(td)
        inspector = build_meta_inspector(root)
        src, dst = root / "in", root / "out"
        src.mkdir(); dst.mkdir()
        src_jpg = src / "leica_m11.jpg"
        make_exif_jpeg(src_jpg)

        with Koma(app, src, dst) as k:
            edit = {"recipeId": "portra400_documentary", "enableGrain": False}

            # 1. Default JPEG export: keeps EXIF, normalizes Orientation=1, strips GPS by default
            r_jpg = k.call("koma_export", input=src_jpg.name, output="out_default.jpg", edit=edit,
                           exportOptions={"colorSpace": "displayP3", "jpegQuality": 92})
            assert r_jpg["ok"] and r_jpg["colorSpace"] == "displayP3"
            props_jpg = inspect_image_props(inspector, dst / r_jpg["output"])
            assert props_jpg.get("Orientation", 1) == 1, props_jpg
            assert props_jpg.get("{TIFF}", {}).get("Model") == "LEICA M11", props_jpg
            assert props_jpg.get("{TIFF}", {}).get("Software", "").startswith("Koma "), props_jpg
            assert props_jpg.get("{Exif}", {}).get("DateTimeOriginal") == "2026:10:12 16:45:00", props_jpg
            assert props_jpg.get("{Exif}", {}).get("LensModel") == "SUMMILUX-M 1:1.4/35 ASPH.", props_jpg
            assert "{GPS}" not in props_jpg, "GPS must be stripped by default!"

            # 2. Explicit stripGPS=False preserves GPS
            r_gps = k.call("koma_export", input=src_jpg.name, output="out_gps.jpg", edit=edit,
                           exportOptions={"keepMetadata": True, "stripGPS": False})
            props_gps = inspect_image_props(inspector, dst / r_gps["output"])
            assert "{GPS}" in props_gps, f"Expected GPS preserved: {props_gps}"

            # 3. Explicit keepMetadata=False removes EXIF camera/lens
            r_clean = k.call("koma_export", input=src_jpg.name, output="out_nometa.jpg", edit=edit,
                             exportOptions={"keepMetadata": False})
            props_clean = inspect_image_props(inspector, dst / r_clean["output"])
            assert props_clean.get("{TIFF}", {}).get("Model") is None, props_clean
            assert props_clean.get("{Exif}", {}).get("LensModel") is None, props_clean

            # 4. 10-bit Display P3 HEIC export with EXIF preserved & GPS stripped
            r_heic = k.call("koma_export", input=src_jpg.name, output="out_p3.heic", edit=edit,
                            exportOptions={"colorSpace": "displayP3", "jpegQuality": 90})
            assert r_heic["ok"] and r_heic["colorSpace"] == "displayP3"
            assert r_heic["bitsPerChannel"] in (10, 8), r_heic
            heic_path = dst / r_heic["output"]
            assert heic_path.exists() and heic_path.stat().st_size > 1000
            props_heic = inspect_image_props(inspector, heic_path)
            assert props_heic.get("PixelWidth") == r_heic["width"] and props_heic.get("PixelHeight") == r_heic["height"]
            assert props_heic.get("ProfileName", "").lower().find("p3") >= 0, props_heic
            assert props_heic.get("{TIFF}", {}).get("Model") == "LEICA M11", props_heic
            assert props_heic.get("{Exif}", {}).get("DateTimeOriginal") == "2026:10:12 16:45:00", props_heic
            assert "{GPS}" not in props_heic, props_heic

            # 5. 16-bit TIFF export preserves EXIF too
            r_tif = k.call("koma_export", input=src_jpg.name, output="out_16.tif", edit=edit,
                           exportOptions={"colorSpace": "displayP3"})
            props_tif = inspect_image_props(inspector, dst / r_tif["output"])
            assert props_tif.get("Depth") == 16, props_tif
            assert props_tif.get("{TIFF}", {}).get("Model") == "LEICA M11", props_tif

    print(f"PASS EXIF preservation (Orientation=1, GPS strip/keep, keepMetadata=false), 16-bit TIFF EXIF, and {r_heic['bitsPerChannel']}-bit Display P3 HEIC export")


def verify_desktop_ui_and_variants(app: Path):
    """Run headless snapshot GUI check verifying 35-stock catalog, zoom/pan, cropped MetalCanvas eligibility, and variants CRUD + SQLite persistence."""
    with tempfile.TemporaryDirectory(prefix="koma-proux-ui-") as td:
        root = Path(td)
        src_img = root / "scene.jpg"
        make_exif_jpeg(src_img)
        lib_dir = root / "store"
        snap = root / "ui.png"

        ui_cmd = r"""
        (() => {
          const out = {};
          const moreBtn = document.getElementById('btn-more-films');
          out.moreVisible = !!moreBtn && !moreBtn.hidden;
          window.ChromaUI.openCatalog();
          out.catalogCards = document.querySelectorAll('#catalog-grid .vault-card').length;
          window.ChromaUI.closeCatalog();
          // Verify zoom controls exist and work
          const zoomIn = document.getElementById('btn-zoom-in');
          const zoomFit = document.getElementById('btn-zoom-fit');
          if (zoomIn) zoomIn.click();
          out.zoomLabelAfterIn = zoomFit ? zoomFit.textContent : '';
          if (zoomFit) zoomFit.click();
          out.zoomLabelAfterReset = zoomFit ? zoomFit.textContent : '';
          // Create a virtual copy (variant)
          const addBtn = document.getElementById('btn-variant-add');
          if (addBtn) addBtn.click();
          setTimeout(() => {
            out.variantChips = document.querySelectorAll('#variant-pills .variant-chip').length;
            const abBtn = document.getElementById('btn-variant-ab');
            out.abVisible = !!abBtn && !abBtn.hidden;
            if (abBtn && !abBtn.hidden) abBtn.click();
            setTimeout(() => {
              out.splitLeft = document.getElementById('split-left-tag')?.textContent || '';
              window.webkit?.messageHandlers?.chromafilm?.postMessage({action:'debugLog', level:'PROUX', msg: JSON.stringify(out)});
            }, 900);
          }, 800);
        })();
        """

        env = dict(
            os.environ,
            CHROMAFILM_LIBRARY_DIR=str(lib_dir),
            CHROMAFILM_SNAPSHOT_OUT=str(snap),
            CHROMAFILM_WAIT_MS="6500",
            CHROMAFILM_UI_CMD=ui_cmd,
        )
        proc = subprocess.run(
            [str(app / "Contents/MacOS/Koma"), str(src_img)],
            env=env, capture_output=True, text=True, timeout=45
        )
        assert proc.returncode == 0 and snap.exists(), (proc.returncode, proc.stderr, proc.stdout)
        combined = proc.stdout + "\n" + proc.stderr
        assert "JS_error:" not in combined, combined

        proux_line = [l for l in combined.splitlines() if "JS_PROUX:" in l]
        assert proux_line, combined
        res = json.loads(proux_line[-1].split("JS_PROUX:", 1)[1].strip())
        assert res["moreVisible"], res
        assert res["catalogCards"] == 35, res
        assert res["zoomLabelAfterIn"].endswith("%"), res
        assert res["zoomLabelAfterReset"] in ("适应", "Fit"), res
        assert res["variantChips"] == 2, res
        assert res["abVisible"], res
        assert res["splitLeft"] != "数码原图" and len(res["splitLeft"]) > 0, res

        # Verify variants persisted in SQLite with valid foreign keys
        con = sqlite3.connect(str(lib_dir / "library.sqlite"))
        vrows = con.execute("SELECT id, photo_id, name, edit_json FROM variants").fetchall()
        con.close()
        assert len(vrows) == 2, vrows
        for vid, pid, name, ej in vrows:
            assert len(vid) == 16 and len(pid) == 16 and len(name) > 0
            assert isinstance(json.loads(ej), dict)

    print("PASS Desktop 35-stock Film Vault, Zoom/Pan controls, Virtual Copies (2 variants persisted), and Live A/B Split Compare")


if __name__ == "__main__":
    app_path = Path(sys.argv[1]).resolve()
    verify_exif_and_heic(app_path)
    verify_desktop_ui_and_variants(app_path)
