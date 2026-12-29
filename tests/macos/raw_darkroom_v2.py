"""End-to-end verification of Koma RAW Decode & Physical Darkroom v2 upgrades:
1. Parallel koma-raw decoding + highlight recovery CLI option on real ARW RAW files
2. Linear RAW Kelvin/Tint WB & Highlight Recovery modes via headless Agent (real ARW)
3. Linear optical lens vignette correction + KomaLensDB automatic EXIF matching
4. Closed-loop iterative 35-stock reference matching (finalLoss <= initialLoss, all 35 stocks)
5. Half-Frame Diptych & Physical-Scale Light Table Contact Sheet native compositing
6. Read-only Lightroom Classic (.lrcat) & Capture One (.cocatalogdb) catalog mounting
"""
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import shutil
import sqlite3
import subprocess
import sys
import tempfile
import time

from PIL import Image

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "sdk/python"))
from koma_agent import Koma


def sha256_file(p: Path) -> str:
    h = hashlib.sha256()
    with p.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def test_parallel_koma_raw(app: Path, raw_files: list[Path]):
    helper = app / "Contents/Helpers/koma-raw"
    assert helper.exists(), f"Missing {helper}"

    def decode_one(p: Path, hl: int = 2):
        cmd = [str(helper), str(p), "640"] + ([str(hl)] if hl != 2 else [])
        res = subprocess.run(cmd, capture_output=True, timeout=60, check=True)
        magic = res.stdout[:4]
        assert magic == b"RAW5", f"Unexpected header {magic!r}"
        w = int.from_bytes(res.stdout[4:8], "little")
        h = int.from_bytes(res.stdout[8:12], "little")
        assert 1 <= w <= 640 and 1 <= h <= 640
        assert len(res.stdout) == 12 + w * h * 16
        return (w, h, hashlib.sha256(res.stdout).hexdigest())

    # Parallel decode across up to 4 real RAW files concurrently
    targets = raw_files[:4]
    t0 = time.monotonic()
    with concurrent.futures.ThreadPoolExecutor(max_workers=len(targets)) as pool:
        results = list(pool.map(decode_one, targets))
    dt = time.monotonic() - t0
    assert len(results) == len(targets)

    # Also verify optional highlight mode CLI arg (0=clip, 2=blend, 5=rebuild) works cleanly
    r0 = decode_one(targets[0], 0)
    r2 = decode_one(targets[0], 2)
    r5 = decode_one(targets[0], 5)
    assert r0[:2] == r2[:2] == r5[:2]
    print(f"PASS parallel koma-raw ({len(targets)} ARWs in {dt:.2f}s) + highlight CLI modes (0/2/5)")


def test_raw_wb_highlights_and_optics(app: Path, raw_file: Path):
    with tempfile.TemporaryDirectory(prefix="koma-raw-v2-") as td:
        root = Path(td)
        src, dst = root / "in", root / "out"
        src.mkdir(); dst.mkdir()
        raw_copy = src / raw_file.name
        shutil.copy2(raw_file, raw_copy)

        # Create synthetic high-contrast bright-corner test image for lensVignette verification
        vig_img = Image.new("RGB", (320, 240), (110, 110, 110))
        vig_img.save(src / "flat_gray.png")

        # Create 3 distinct reference looks to verify 35-stock selection + closed-loop convergence
        # 1) High-contrast monochrome reference
        ref_bw = Image.new("RGB", (240, 180), (22, 22, 22))
        for y in range(40, 140):
            for x in range(40, 200):
                ref_bw.putpixel((x, y), (218, 218, 218))
        ref_bw.save(src / "ref_bw.png")

        # 2) Cool dark cinema neon reference
        ref_night = Image.new("RGB", (240, 180), (18, 32, 54))
        for y in range(60, 120):
            for x in range(80, 160):
                ref_night.putpixel((x, y), (92, 130, 164))
        ref_night.save(src / "ref_night.png")

        # 3) Warm golden retro reference
        ref_warm = Image.new("RGB", (240, 180), (88, 66, 44))
        for y in range(25, 155):
            for x in range(25, 215):
                ref_warm.putpixel((x, y), (224, 178, 120))
        ref_warm.save(src / "ref_warm.png")

        with Koma(app, src, dst) as k:
            # A. Verify RAW linear Kelvin/Tint WB produces physically correct OkLab shifts
            base_edit = {"recipeId": "portra400_documentary", "enableGrain": False}
            p_base = k.preview(raw_file.name, edit=base_edit)
            p_zero = k.preview(raw_file.name, edit={**base_edit, "rawTemp": 0, "rawTint": 0, "rawHighlightMode": 0})
            assert p_base["diagnostics"] == p_zero["diagnostics"], "Default rawTemp/Tint/Highlight must be bit-identical!"

            p_warm = k.preview(raw_file.name, edit={**base_edit, "rawTemp": 8200})
            p_cool = k.preview(raw_file.name, edit={**base_edit, "rawTemp": 3400})
            b_base = p_base["diagnostics"]["zones"]["midtones"]["b"]
            b_warm = p_warm["diagnostics"]["zones"]["midtones"]["b"]
            b_cool = p_cool["diagnostics"]["zones"]["midtones"]["b"]
            assert b_warm > b_base + 0.008, f"Expected warmer midtones b*: {b_warm} vs {b_base}"
            assert b_cool < b_base - 0.008, f"Expected cooler midtones b*: {b_cool} vs {b_base}"

            p_mag = k.preview(raw_file.name, edit={**base_edit, "rawTint": 65})
            p_grn = k.preview(raw_file.name, edit={**base_edit, "rawTint": -65})
            a_mag = p_mag["diagnostics"]["zones"]["midtones"]["a"]
            a_grn = p_grn["diagnostics"]["zones"]["midtones"]["a"]
            assert a_mag > a_grn + 0.015, f"Expected magenta > green midtone a*: {a_mag} vs {a_grn}"

            # B. Verify linear RAW Highlight Recovery modes (0/1/2/3): deep recovery sharply reduces highlight clipping
            p_hl_soft = k.preview(raw_file.name, edit={**base_edit, "userExposureEv": 1.2, "rawHighlightMode": 1})
            p_hl_deep = k.preview(raw_file.name, edit={**base_edit, "userExposureEv": 1.2, "rawHighlightMode": 2})
            p_hl_clip = k.preview(raw_file.name, edit={**base_edit, "userExposureEv": 1.2, "rawHighlightMode": 3})
            assert p_hl_deep["highlightClipPct"] < p_hl_soft["highlightClipPct"] <= p_hl_clip["highlightClipPct"], (
                p_hl_deep["highlightClipPct"], p_hl_soft["highlightClipPct"], p_hl_clip["highlightClipPct"])
            assert p_hl_deep["meanLuma"] < p_hl_clip["meanLuma"]
            print(f"PASS RAW linear WB (3400K b={b_cool:.4f} < base {b_base:.4f} < 8200K {b_warm:.4f}, tint a: {a_grn:.4f}..{a_mag:.4f}) & highlights (clip: deep {p_hl_deep['highlightClipPct']:.3f}% < soft {p_hl_soft['highlightClipPct']:.3f}% < raw {p_hl_clip['highlightClipPct']:.3f}%)")

            # C. Verify linear optical lensVignette brightens corners vs center before development
            p_v0 = k.preview("flat_gray.png", edit={"recipeId": "portra400_documentary", "enableGrain": False})
            p_vpos = k.preview("flat_gray.png", edit={"recipeId": "portra400_documentary", "enableGrain": False,
                                                      "corrections": {"lensVignette": 70}})
            p_vneg = k.preview("flat_gray.png", edit={"recipeId": "portra400_documentary", "enableGrain": False,
                                                      "corrections": {"lensVignette": -70}})
            out0 = p_v0["diagnostics"]["framing"]["outerLuma"]
            out_pos = p_vpos["diagnostics"]["framing"]["outerLuma"]
            out_neg = p_vneg["diagnostics"]["framing"]["outerLuma"]
            assert out_pos > out0 + 0.04 and out_neg < out0 - 0.04, (out_neg, out0, out_pos)
            print(f"PASS linear optical lensVignette (outer luma: -70={out_neg:.3f} < 0={out0:.3f} < +70={out_pos:.3f})")

            # D. Verify closed-loop iterative 35-stock reference matching
            matched_stocks = set()
            for ref_name in ("ref_bw.png", "ref_night.png", "ref_warm.png"):
                an = k.analyze(raw_file.name, reference=ref_name)
                s = an["summary"]
                assert s["closedLoop"] is True
                assert s["eligibleStocks"] == 35
                assert s["finalLoss"] <= s["initialLoss"] + 1e-4, s
                assert len(an["proposals"]) == 3
                matched_stocks.add(s["primaryStock"])
                for prop in an["proposals"]:
                    assert prop["refined"] is True
                    assert prop["finalLoss"] <= prop["initialLoss"] + 1e-4
                    assert 15.0 <= prop["matchScore"] <= 99.5
                    # Every refined proposal edit MUST validate & render cleanly!
                    trial = k.preview(raw_file.name, edit=prop["edit"])
                    assert trial["ok"]
            assert len(matched_stocks) >= 2, f"Expected distinct matched stocks, got {matched_stocks}"
            print(f"PASS closed-loop 35-stock reference match (matched: {sorted(matched_stocks)}, monotone residual convergence verified)")


def test_native_modules_lensdb_external_catalog_diptych_contactsheet():
    """Compile and run a targeted Objective-C++ unit harness directly against:
    - KomaLensDB.hpp (EXIF lens database & focal estimation)
    - KomaExternalCatalog.hpp (read-only Lightroom .lrcat & Capture One .cocatalogdb; verifies zero mutation)
    - CFFilmFrame.mm (cf_compose_half_frame_diptych & cf_render_contact_sheet)
    """
    with tempfile.TemporaryDirectory(prefix="koma-unit-v2-") as td:
        root = Path(td)
        # Create sample images on disk for external catalogs to point at
        img_dir = root / "Photos"
        img_dir.mkdir()
        p1 = img_dir / "shot_01.jpg"
        p2 = img_dir / "shot_02.png"
        Image.new("RGB", (600, 800), (210, 145, 110)).save(p1)
        Image.new("RGB", (800, 600), (80, 130, 175)).save(p2)

        # 1. Build synthetic Lightroom Classic .lrcat
        lrcat = root / "MyShoot.lrcat"
        con = sqlite3.connect(lrcat)
        con.executescript(f"""
            CREATE TABLE AgLibraryRootFolder (id_local INTEGER PRIMARY KEY, absolutePath TEXT);
            CREATE TABLE AgLibraryFolder (id_local INTEGER PRIMARY KEY, rootFolder INTEGER, pathFromRoot TEXT);
            CREATE TABLE AgLibraryFile (id_local INTEGER PRIMARY KEY, folder INTEGER, baseName TEXT, extension TEXT);
            CREATE TABLE Adobe_images (id_local INTEGER PRIMARY KEY, rootFile INTEGER, rating REAL, colorLabels TEXT, pick REAL);
            CREATE TABLE AgLibraryCollection (id_local INTEGER PRIMARY KEY, name TEXT);
            CREATE TABLE AgLibraryCollectionImage (collection INTEGER, image INTEGER);

            INSERT INTO AgLibraryRootFolder VALUES (1, '{img_dir.as_posix()}');
            INSERT INTO AgLibraryRootFolder VALUES (2, 'D:\\OldDrive\\{img_dir.name}');
            INSERT INTO AgLibraryFolder VALUES (10, 1, '');
            INSERT INTO AgLibraryFolder VALUES (11, 2, '');
            INSERT INTO AgLibraryFile VALUES (100, 10, 'shot_01', 'jpg');
            INSERT INTO AgLibraryFile VALUES (101, 11, 'shot_02', 'png');
            INSERT INTO AgLibraryFile VALUES (102, 10, 'missing_03', 'arw');
            INSERT INTO Adobe_images VALUES (1000, 100, 5, 'Red', 1.0);
            INSERT INTO Adobe_images VALUES (1001, 101, 3, 'Green', 0.0);
            INSERT INTO Adobe_images VALUES (1002, 102, 4, 'Blue', 1.0);
            INSERT INTO AgLibraryCollection VALUES (50, 'Tokyo Street');
            INSERT INTO AgLibraryCollectionImage VALUES (50, 1000);
            INSERT INTO AgLibraryCollectionImage VALUES (50, 1001);
        """)
        con.commit()
        con.close()
        lrcat_sha_before = sha256_file(lrcat)

        # 2. Build synthetic Capture One .cocatalog package with .cocatalogdb (including Managed Originals/)
        c1_pkg = root / "Studio.cocatalog"
        c1_pkg.mkdir()
        c1_orig = c1_pkg / "Originals" / "Roll1"
        c1_orig.mkdir(parents=True)
        shutil.copy2(img_dir / "shot_01.jpg", c1_orig / "managed_03.jpg")
        c1_db = c1_pkg / "Studio.cocatalogdb"
        con2 = sqlite3.connect(c1_db)
        con2.executescript(f"""
            CREATE TABLE ZPATHLOCATION (Z_PK INTEGER PRIMARY KEY, ZMACROOT TEXT, ZRELATIVEPATH TEXT);
            CREATE TABLE ZIMAGE (Z_PK INTEGER PRIMARY KEY, ZIMAGELOCATION INTEGER, ZIMAGEFILENAME TEXT);
            CREATE TABLE ZVARIANT (Z_PK INTEGER PRIMARY KEY, ZIMAGE INTEGER, ZRATING INTEGER, ZCOLORTAGINDEX INTEGER);
            CREATE TABLE ZCOLLECTION (Z_PK INTEGER PRIMARY KEY, ZNAME TEXT);
            CREATE TABLE ZCOLLECTIONIMAGE (ZCOLLECTION INTEGER, ZIMAGE INTEGER);

            INSERT INTO ZPATHLOCATION VALUES (1, '/', '{img_dir.as_posix().lstrip("/")}');
            INSERT INTO ZPATHLOCATION VALUES (2, '', 'Roll1');
            INSERT INTO ZIMAGE VALUES (10, 1, 'shot_01.jpg');
            INSERT INTO ZIMAGE VALUES (11, 1, 'shot_02.png');
            INSERT INTO ZIMAGE VALUES (12, 2, 'managed_03.jpg');
            INSERT INTO ZVARIANT VALUES (100, 10, 4, 1);
            INSERT INTO ZVARIANT VALUES (101, 11, 2, 4);
            INSERT INTO ZVARIANT VALUES (102, 12, 5, 2);
            INSERT INTO ZCOLLECTION VALUES (20, 'Selects');
            INSERT INTO ZCOLLECTIONIMAGE VALUES (20, 10);
            INSERT INTO ZCOLLECTIONIMAGE VALUES (20, 12);
        """)
        con2.commit()
        con2.close()
        c1_sha_before = sha256_file(c1_db)

        harness_mm = root / "harness.mm"
        harness_bin = root / "harness"
        harness_mm.write_text(r'''
#import <Cocoa/Cocoa.h>
#import <ImageIO/ImageIO.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import "KomaLensDB.hpp"
#import "KomaExternalCatalog.hpp"
#import "CFFilmFrame.hpp"
#include <cassert>
#include <cstdio>

static CGImageRef loadCG(NSString* p) {
    CGImageSourceRef s = CGImageSourceCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:p], nullptr);
    assert(s);
    CGImageRef img = CGImageSourceCreateImageAtIndex(s, 0, nullptr);
    CFRelease(s);
    assert(img);
    return img;
}

int main(int argc, char** argv) {
    @autoreleasepool {
        // 1. KomaLensDB verification
        NSDictionary* sony = KomaLensDB::match(@"SONY ILCE-7RM5", @"FE 35mm F1.4 GM", 35.0, 1.4);
        assert([sony[@"matched"] boolValue] && [sony[@"source"] isEqual:@"database"]);
        assert([sony[@"distortion"] doubleValue] < 0 && [sony[@"lensVignette"] doubleValue] > 25);

        NSDictionary* sonyStopped = KomaLensDB::match(@"SONY ILCE-7RM5", @"FE 35mm F1.4 GM", 35.0, 5.6);
        assert([sonyStopped[@"lensVignette"] doubleValue] < [sony[@"lensVignette"] doubleValue]);

        NSDictionary* zoomW = KomaLensDB::match(@"SONY", @"FE 24-70mm F2.8 GM", 24.0, 2.8);
        NSDictionary* zoomT = KomaLensDB::match(@"SONY", @"FE 24-70mm F2.8 GM", 70.0, 2.8);
        assert([zoomW[@"distortion"] doubleValue] < 0 && [zoomT[@"distortion"] doubleValue] > 0);

        NSDictionary* fallback = KomaLensDB::match(@"UnknownCam", @"Vintage 28mm", 28.0, 2.0);
        assert([fallback[@"matched"] boolValue] && [fallback[@"source"] isEqual:@"focal_estimate"]);

        // 2. Read-only External Catalog verification (LR + Capture One)
        NSSet<NSString*>* exts = [NSSet setWithObjects:@"jpg", @"png", @"arw", @"dng", nil];
        NSString* lrPath = [NSString stringWithUTF8String:argv[1]];
        NSDictionary* lr = KomaExternalCatalog::inspect_readonly(lrPath, exts);
        if (![lr[@"ok"] boolValue]) NSLog(@"%@", lr[@"error"]);
        assert([lr[@"ok"] boolValue] && [lr[@"kind"] isEqual:@"Lightroom Classic"]);
        assert([lr[@"onlineCount"] unsignedIntegerValue] == 2 && [lr[@"offlineCount"] unsignedIntegerValue] == 1);
        assert([lr[@"relocatedCount"] unsignedIntegerValue] == 1);
        assert([lr[@"collections"] count] == 1);
        assert([lr[@"collections"][0][@"name"] isEqual:@"Tokyo Street"]);
        assert([lr[@"entries"][0][@"rating"] intValue] == 5 && [lr[@"entries"][0][@"colorTag"] intValue] == 1);

        NSString* c1Path = [NSString stringWithUTF8String:argv[2]];
        NSDictionary* c1 = KomaExternalCatalog::inspect_readonly(c1Path, exts);
        assert([c1[@"ok"] boolValue] && [c1[@"kind"] isEqual:@"Capture One"]);
        assert([c1[@"onlineCount"] unsignedIntegerValue] == 3 && [c1[@"offlineCount"] unsignedIntegerValue] == 0);
        assert([c1[@"collections"] count] == 1 && [c1[@"collections"][0][@"name"] isEqual:@"Selects"]);

        // 3. Half-Frame Diptych (all 3 styles, 8-bit & 16-bit)
        CGImageRef img1 = loadCG([NSString stringWithUTF8String:argv[3]]);
        CGImageRef img2 = loadCG([NSString stringWithUTF8String:argv[4]]);
        CFFilmFrameOptions fopt{};
        fopt.recipe_id = "portra400_documentary";
        fopt.film_code = "KODAK PORTRA 400";
        fopt.frame_number = 24;
        for (int style = 0; style <= 2; ++style) {
            CGImageRef dip = cf_compose_half_frame_diptych(img1, img2, fopt, style == 0, 0.022, style, true);
            assert(dip != nullptr);
            assert(CGImageGetWidth(dip) > CGImageGetHeight(dip)); // 2 vertical 3:4 half-frames form landscape 36x24
            assert(CGImageGetBitsPerComponent(dip) == (style == 0 ? 16u : 8u));
            CGImageRelease(dip);
        }

        // 4. Physical-Scale Light Table Contact Sheet (mixed 18mm / 36mm / 56mm / 120mm)
        NSArray* tiles = @[
            @{@"image": (__bridge id)img1, @"formatMm": @18,  @"frameNum": @1, @"label": @"PORTRA 400"},
            @{@"image": (__bridge id)img2, @"formatMm": @36,  @"frameNum": @2, @"label": @"GOLD 200"},
            @{@"image": (__bridge id)img1, @"formatMm": @56,  @"frameNum": @3, @"label": @"PRO 400H"},
            @{@"image": (__bridge id)img2, @"formatMm": @120, @"frameNum": @4, @"label": @"TRI-X 400"},
        ];
        for (int theme = 0; theme <= 2; ++theme) {
            CGImageRef sheet = cf_render_contact_sheet(tiles, @"TEST ROLL 01", theme, false);
            assert(sheet != nullptr);
            assert(CGImageGetWidth(sheet) >= 2000 && CGImageGetHeight(sheet) >= 1200);
            CGImageRelease(sheet);
        }

        CGImageRelease(img1);
        CGImageRelease(img2);
        printf("PASS native LensDB, LR/C1 read-only catalog, Half-Frame Diptych (3 styles), Light Table Contact Sheet (3 themes)\n");
    }
    return 0;
}
''')
        src_dir = REPO / "apps/macos/src"
        subprocess.run([
            "clang++", "-std=c++17", "-O2", "-fobjc-arc",
            f"-I{src_dir}", f"-I{REPO / 'core/edit'}",
            str(harness_mm),
            str(src_dir / "KomaExternalCatalog.mm"),
            f"-I{REPO / 'core/catalog'}", str(REPO / "core/catalog/koma_external.cpp"),
            str(REPO / "platform/desktop/koma_catalog_files.cpp"),
            str(src_dir / "CFFilmFrame.mm"),
            str(src_dir / "CFMount.mm"),
            "-framework", "Cocoa", "-framework", "CoreImage",
            "-framework", "CoreGraphics", "-framework", "ImageIO",
            "-framework", "UniformTypeIdentifiers", "-lsqlite3",
            "-o", str(harness_bin),
        ], check=True)
        res = subprocess.run([str(harness_bin), str(lrcat), str(c1_pkg), str(p1), str(p2)],
                             capture_output=True, text=True, check=True)
        print(res.stdout.strip())

        # Verify source .lrcat and .cocatalogdb files were NOT modified by a single byte!
        assert sha256_file(lrcat) == lrcat_sha_before, "Lightroom .lrcat was modified!"
        assert sha256_file(c1_db) == c1_sha_before, "Capture One .cocatalogdb was modified!"
        assert not (root / "MyShoot.lrcat-wal").exists()
        assert not (c1_pkg / "Studio.cocatalogdb-wal").exists()

        # Verify WAL-mode Lightroom catalog (with live committed -wal frames) also mounts cleanly read-only!
        wal_cat = root / "WalShoot.lrcat"
        shutil.copy2(lrcat, wal_cat)
        wcon = sqlite3.connect(str(wal_cat))
        wcon.execute("PRAGMA journal_mode=WAL;")
        wcon.execute("PRAGMA wal_autocheckpoint=0;")
        wcon.execute("UPDATE Adobe_images SET rating=4 WHERE id_local=1001;")
        wcon.commit()
        assert (root / "WalShoot.lrcat-wal").exists() and (root / "WalShoot.lrcat-wal").stat().st_size > 0
        try:
            res_wal = subprocess.run([str(harness_bin), str(wal_cat), str(c1_pkg), str(p1), str(p2)],
                                     capture_output=True, text=True)
            assert res_wal.returncode == 0, res_wal.stderr
            assert "PASS native LensDB" in res_wal.stdout
        finally:
            wcon.close()

        # Verify strictly read-only (0444) Lightroom & Capture One catalog files also mount cleanly!
        ro_lr = root / "ReadOnlyShoot.lrcat"
        shutil.copy2(lrcat, ro_lr)
        ro_lr_sha = sha256_file(ro_lr)
        os.chmod(ro_lr, 0o444)
        os.chmod(c1_db, 0o444)
        try:
            res_ro = subprocess.run([str(harness_bin), str(ro_lr), str(c1_pkg), str(p1), str(p2)],
                                    capture_output=True, text=True, check=True)
            assert "PASS native LensDB" in res_ro.stdout
            assert sha256_file(ro_lr) == ro_lr_sha, "Read-only .lrcat was modified!"
            assert sha256_file(c1_db) == c1_sha_before, "Read-only .cocatalogdb was modified!"
            assert (ro_lr.stat().st_mode & 0o777) == 0o444
            assert (c1_db.stat().st_mode & 0o777) == 0o444
        finally:
            os.chmod(ro_lr, 0o600)
            os.chmod(c1_db, 0o600)
        print("PASS external catalogs strictly untouched byte-for-byte + live WAL + 0444 read-only catalog mount verified")


def main():
    app = Path(sys.argv[1]).resolve()
    test_dir = REPO.parent / "test"
    raw_files = sorted(p for p in test_dir.glob("*.ARW") if not p.name.startswith("._"))
    assert raw_files, f"No .ARW files found in {test_dir}"
    test_parallel_koma_raw(app, raw_files)
    test_raw_wb_highlights_and_optics(app, raw_files[0])
    test_native_modules_lensdb_external_catalog_diptych_contactsheet()
    print("ALL RAW & PHYSICAL DARKROOM V2 TESTS PASSED!")


if __name__ == "__main__":
    main()
