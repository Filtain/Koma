"""Opt-in Windows desktop check. Only the temporary portable copy receives edits."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

from PIL import Image, ImageCms, TiffImagePlugin


def verify(app, root):
    sys.path.insert(0, str(app/"agent"))
    from koma_agent import Koma, KomaError

    source, output = root/"测试样片", root/"导出"
    source.mkdir()
    output.mkdir()
    first, second = source/"A.png", source/"B.png"
    gradient = Image.linear_gradient("L").convert("RGB")
    gradient.save(first)
    tags = Image.Exif()
    tags[271], tags[272] = "SONY", "ILCE-7M4"
    tags[34665] = {36867:"2025:05:04 13:11:07", 42036:"FE 35mm F1.4 GM", 34855:400,
                   33434:TiffImagePlugin.IFDRational(1,125), 33437:TiffImagePlugin.IFDRational(14,10),
                   37386:TiffImagePlugin.IFDRational(35,1)}
    profile = ImageCms.ImageCmsProfile(ImageCms.createProfile("sRGB")).tobytes()
    gradient.rotate(90).save(second, exif=tags, icc_profile=profile)
    originals = [x.read_bytes() for x in (first, second)]
    print("请仅在新打开的测试窗口中允许 Agent 控制。", flush=True)
    gui = subprocess.Popen([app/"Koma.exe", "--editor", "--portable", first, second])
    try:
        with Koma(app, source, output, editor=True, images=True) as k:
            def wait_for_selection(target=None):
                deadline = time.monotonic()+120
                while time.monotonic() < deadline and gui.poll() is None:
                    try:
                        state = k.state()
                        if state.get("photoId") and (not target or state["photoId"] == target):
                            return state
                    except KomaError as e:
                        if e.code not in ("editor_busy", "editor_offline", "stale_revision"):
                            raise
                    time.sleep(.3)
                raise RuntimeError("Editor did not become ready or control was declined")

            initial = wait_for_selection()
            photos = k.call("koma_editor_photos")["photos"]
            assert {p["filename"] for p in photos} == {"A.png","B.png"} and len(photos) == 2
            ids = [p["photoId"] for p in photos]
            other = next(pid for pid in ids if pid != initial["photoId"])
            rev = initial["revision"]
            info = {p["filename"]:k.exif(rev,photo_id=p["photoId"]) for p in photos}
            assert info["A.png"]["width"] == 256 and info["A.png"]["exif"] == {}
            meta = info["B.png"]
            assert "srgb" in meta["colorProfile"].lower() and "lensProfile" in meta
            lens = meta["lensProfile"]
            assert lens["hasPrecisionModel"] and lens["source"] == "lensfun", lens
            assert lens["opticalProfile"]["distParams"] and lens["opticalProfile"]["tcaParams"]
            assert meta["exif"] == dict(camera="SONY ILCE-7M4", lens="FE 35mm F1.4 GM",
                                         iso="ISO 400", shutter="1/125s", date="2025.05.04",
                                         focal="35mm", focalMm=35, aperture="f/1.4", fNumber=1.4), meta["exif"]
            trial = dict(recipeId="portra400_documentary", userExposureEv=.3)
            assert k.preview(revision=rev,edit=trial)["previewOnly"]
            assert k.state()["revision"] == rev
            k.apply(rev, **trial)
            try:
                k.apply(rev, **trial)
                raise AssertionError("Accepted stale revision")
            except KomaError as e:
                assert e.code == "stale_revision"
            def current():
                return k.state()["revision"]
            for action in ("undo","redo"):
                k.call("koma_editor_history",revision=current(),action=action)
            k.mask(current(),"add",mask=dict(kind=2,ev=.2))
            k.call("koma_editor_view",revision=current(),panel="film",compare=False)
            assert k.presets(current(),"list")["builtins"]
            updated = k.meta(current(),"update",photoIds=ids,rating=3)
            assert updated["updatedCount"] == 2 and updated["photoIds"] == ids
            assert k.sync(current(),[other])["syncedCount"] == 1
            assert k.variant(current(),"create",name="Test copy")["variantCount"] == 2
            ranked = k.editor_cull(current(),ids,apply_ratings=True,min_star_to_favorite=4)
            assert ranked["evaluatedCount"] == 2 and ranked["appliedRatings"]
            assert all("isRaw" in item and "photoId" in item for item in ranked["ranked"])
            groups = k.editor_cluster(current(),ids,apply_best_pick_ratings=True)
            assert groups["evaluatedCount"] == 2 and groups["appliedBestPickRatings"]
            assert groups["ratedBestPickCount"] == groups["clusterCount"]
            assert all("avgDistance" in group and group["bestPick"]["distanceToBest"] == 0
                       for group in groups["clusters"])
            before = k.state()
            trial = k.editor_auto_grade(before["revision"],apply=False)
            assert not trial["applied"] and k.state()["revision"] == before["revision"]
            assert len(trial["trace"]) == trial["iterations"] and "beforeDiagnostics" in trial
            masks = before["edit"]["grading"]["masks"]
            assert len(masks) == 1
            assert k.editor_auto_grade(current(),apply=True)["applied"]
            assert k.state()["edit"]["grading"]["masks"] == masks
            lut = k.editor_export_lut(current(),"test.cube",size=17)
            assert "Omitted 1 local mask" in lut["warnings"][0]
            k.call("koma_editor_export",revision=current(),output="test.png")
            assert (output/"test.png").is_file() and (output/"test.cube").is_file()
            batch = k.batch_export(current(),ids,format="jpg")
            assert batch["exportedCount"] == 2 and not batch["failedCount"]
            tiff = k.batch_export(current(),ids,format="tiff16",prefix="print_")
            assert tiff["exportedCount"] == 2 and all(i["output"].endswith(".tif") for i in tiff["items"])
            k.call("koma_editor_select",revision=current(),photoId=other)
            selected = wait_for_selection(other)
            proposal = k.editor_auto_grade(selected["revision"],apply=False,propose=True)
            assert proposal["proposed"] and not proposal["applied"]
            pending = k.state()["pendingProposal"]
            assert pending["title"] == "AI 基线 · " + proposal["stockName"]
            assert proposal["intentLabel"] in pending["summary"]
            assert originals == [x.read_bytes() for x in (first, second)]
            print("PASS all 19 editor tools on isolated test photos. 请关闭测试窗口。", flush=True)
            gui.wait(timeout=120)
    finally:
        if gui.poll() is None:
            gui.terminate()
            gui.wait(timeout=10)


if __name__ == "__main__":
    if os.name != "nt":
        raise SystemExit("Requires Windows x64 and WebView2")
    stage = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="koma-editor-test-") as folder:
        root = Path(folder)
        app = root/"Koma"
        app.mkdir()
        for sub in ("agent","runtime","web","models","recipes","lensdb"):
            shutil.copytree(stage/sub,app/sub)
        for pattern in ("*.exe","*.dll","*.cl"):
            for item in stage.glob(pattern):
                shutil.copyfile(item,app/item.name)
        verify(app,root)
