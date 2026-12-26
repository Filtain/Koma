"""Launch an isolated Koma window and drive it from both Python and MCP."""
import asyncio
import json
import os
from pathlib import Path
import plistlib
import sqlite3
import subprocess
import sys
import tempfile
import time

from mcp import ClientSession, StdioServerParameters
from mcp.client.stdio import stdio_client
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "sdk/python"))
from koma_agent import Koma, KomaError

# Match the other native WebKit tests on slower disks. Keep all state, history,
# permission and pixel checks independent of the snapshot deadline.
TIME_SCALE = max(1.0, float(os.environ.get("KOMA_TEST_TIME_SCALE", "1")))


def expect(code, fn, *args, **kw):
    try:
        fn(*args, **kw)
    except KomaError as exc:
        assert exc.code == code, (exc.code, str(exc))
    else:
        raise AssertionError("Expected " + code)


def wait_photo(k, filename=None):
    for _ in range(int(80 * TIME_SCALE)):
        try:
            state = k.state()
            if state["photoId"] and (not filename or state["filename"] == filename):
                return state
        except KomaError as exc:
            if exc.code not in ("editor_offline", "editor_busy", "stale_revision"):
                raise
        time.sleep(.2)
    raise AssertionError("Photo did not load")


async def mcp_check(config, k, revision):
    async with stdio_client(StdioServerParameters(**config)) as streams, ClientSession(*streams) as client:
        await client.initialize()
        tools = await client.list_tools()
        assert len(tools.tools) == 28

        async def call(tool, **args):
            result = await client.call_tool("koma_editor_" + tool, args)
            assert not result.isError, result.content[0].text
            return json.loads(result.content[0].text)

        state = await call("state")
        assert state["revision"] == revision and state["edit"]["grading"]["masks"][0]["kind"] == 2
        # Trial patches must not accumulate, drop layers, or create undo steps.
        base = await call("preview", revision=revision)
        trial = await call("preview", revision=revision, edit={"grading": {"exposureEv": .5}})
        reset = await call("preview", revision=revision, resetGrading=True)
        assert trial["previewOnly"] and trial["revision"] == revision and reset["previewOnly"]
        assert trial["meanLuma"] > base["meanLuma"] > reset["meanLuma"]
        assert await call("preview", revision=revision) == base
        assert await call("state") == state
        expect("invalid_arguments", k.call, "koma_editor_preview", revision=revision, samples=[{"x": .5, "y": .5}])
        expect("invalid_arguments", k.call, "koma_editor_preview", revision=revision, edit={"mount": {"style": "film"}})
        expect("invalid_edit", k.call, "koma_editor_preview", revision=revision, edit={"rawGray": [.2, .2, .2]})
        assert k.state() == state
        updated = await call("mask", revision=revision, action="update", index=0, changes={"ev": 1.2})
        rev = updated["revision"]
        expect("stale_revision", k.apply, revision, grading={"exposureEv": -.9})
        expect("stale_revision", k.call, "koma_editor_preview", revision=revision, edit={"grading": {"temp": .1}})
        assert k.state()["edit"]["grading"]["masks"][0]["ev"] == 1.2
        view = await call("view", revision=rev, panel="local", index=0, overlay=True)
        assert view["overlay"] and view["panel"] == "color", view
        view = await call("view", revision=rev, panel="global", compare=True, split=.35)
        assert view["compare"] and view["split"] == .35 and not view["overlay"]
        await call("view", revision=rev, compare=False)
        await call("preview", revision=rev, output="view.jpg")
        await call("export", revision=rev, output="full.png")
        undo = await call("history", revision=rev, action="undo")
        assert k.state()["edit"]["grading"]["masks"][0]["ev"] == .3
        before = k.state()
        # A read-only trial must preserve a pending redo as well.
        await call("preview", revision=undo["revision"], edit={"grading": {"masks": []}})
        assert before["canRedo"] and k.state() == before
        redo = await call("history", revision=undo["revision"], action="redo")
        assert redo["revision"] != rev
        return redo["revision"]


def check_relaunch(binary, root, env, k):
    # This catalog was opened with --editor. A transient launch must not grant
    # access to subsequent ordinary launches, even with the same MCP client.
    approval = root / "db/AgentControl.plist"
    assert not approval.exists()
    for n, value in enumerate([None, True, True, False, "true"]):
        if value is not None and n != 2:  # second allowed launch reuses the first one's file
            approval.write_bytes(plistlib.dumps({"allowEditor": value}))
        snapshot = root / f"restart-{n}.png"
        restart = dict(env, CHROMAFILM_SNAPSHOT_OUT=str(snapshot),
                       CHROMAFILM_WAIT_MS=str(int(3200 * TIME_SCALE)))
        with subprocess.Popen([binary], env=restart) as gui:
            if value is True:
                for _ in range(int(60 * TIME_SCALE)):
                    try:
                        assert k.state()["ok"]
                        break
                    except KomaError as exc:
                        assert exc.code in ("editor_busy", "editor_offline")
                    time.sleep(.1)
                else:
                    raise AssertionError("No automatic editor connection")
            else:
                time.sleep(2 * TIME_SCALE)
                assert gui.poll() is None
                expect("editor_offline", k.state)
            assert gui.wait(timeout=15 * TIME_SCALE) == 0 and snapshot.exists()
        expect("editor_offline", k.state)
    print("PASS temporary launch, remembered approval across two launches, revoke and invalid preference")


def check(app, root, scene):
    binary = app / "Contents/MacOS/Koma"
    source, output = root / "source", root / "output"
    source.mkdir()
    output.mkdir()
    gray, other = root / "a.png", root / "b.jpg"
    Image.new("RGB", (512, 384), (112, 112, 112)).save(gray)
    if scene:
        other.write_bytes(scene.read_bytes())
    else:
        Image.new("RGB", (256, 192), (140, 108, 96)).save(other)
    env = dict(os.environ, CHROMAFILM_LIBRARY_DIR=str(root / "db"),
               CHROMAFILM_SNAPSHOT_OUT=str(root / "window.png"),
               CHROMAFILM_WAIT_MS=str(int((65000 if scene else 26000) * TIME_SCALE)))
    config = json.loads(subprocess.check_output([binary, "--mcp-config", source, output, "--editor"]))["mcpServers"]["koma"]
    assert "--editor" in config["args"]
    with Koma(app, source, output, editor=True) as k:
        expect("editor_offline", k.state)
        gui = subprocess.Popen([binary, "--editor", gray, other], env=env)
        try:
            state = wait_photo(k)
            photos = k.call("koma_editor_photos")["photos"]
            ids = {p["filename"]: p["photoId"] for p in photos}
            assert len(ids) == 2 and k.call("koma_list_photos")["photos"] == []
            if state["filename"] != gray.name:
                k.call("koma_editor_select", photoId=ids[gray.name], revision=state["revision"])
                state = wait_photo(k, gray.name)
            candidate = {"filmDisabled": True, "grading": {"masks": [{"kind": 2, "ev": .3}]}}
            trial = k.call("koma_editor_preview", revision=state["revision"], edit=candidate)
            assert trial.pop("previewOnly") and trial.pop("revision") == state["revision"]
            assert not list(output.iterdir()) and k.state() == state
            first = k.apply(state["revision"], **candidate)
            assert k.call("koma_editor_preview", revision=first["revision"]) == trial
            rev = asyncio.run(mcp_check(config, k, first["revision"]))
            print("PASS Python + MCP live edits, views, undo and redo", flush=True)
            for name in ["view.jpg", "full.png"]:
                with Image.open(output / name) as image:
                    center, corner = image.getpixel((256,192))[0], image.getpixel((0,0))[0]
                    assert center > corner + 35 and abs(corner-112) < 3, (center,corner)
            expect("invalid_mask", k.mask, rev, "update", index=0, changes={"u": 0})
            expect("invalid_arguments", k.mask, rev, "remove")
            expect("invalid_output", k.call, "koma_editor_export", revision=rev, output="../x.png")
            assert k.state()["revision"] == rev
            rev = k.mask(rev, "add", mask={"kind": 1, "ev": -.1})["revision"]
            rev = k.mask(rev, "move", index=1, to=0)["revision"]
            assert k.state()["edit"]["grading"]["masks"][0]["kind"] == 1
            rev = k.mask(rev, "remove", index=0)["revision"]
            rev = k.apply(rev, recipeId="portra400_documentary", scannerHead="portraScan1",
                          enableGrain=False, mount={"style": "gallery", "width": 9})["revision"]
            state = k.state()
            assert state["edit"]["recipeId"] == "portra400_documentary"
            assert state["edit"]["scannerHead"] == "portraScan1"
            rev = k.apply(rev, recipeId="portra400_documentary")["revision"]
            assert k.state()["edit"] == state["edit"]
            print("PASS explicit Portra reselect retains scan, masks and frame", flush=True)
            assert not state["edit"]["enableGrain"] and not state["edit"]["filmDisabled"]
            mounted = k.call("koma_editor_export", revision=rev, output="mounted.jpg")
            with Image.open(output / "mounted.jpg") as image:
                assert image.width > 512
                assert image.size == (mounted["width"], mounted["height"])
            for panel in ("crop", "optics", "repair"):
                view = k.call("koma_editor_view", revision=rev, panel=panel, compare=(panel=="crop"))
                assert view["photoTool"] == panel and view["compare"] == (panel=="crop"), view
            spot = {"x": .6, "y": .35, "sx": .5, "sy": .3, "radius": .022, "mode": "clone"}
            corrections = {"turns": 1, "angle": 6, "vertical": -11, "crop": [.25, .125, .5, .75],
                           "caRed": 1.4, "spots": [spot]}
            before = rev
            with Koma(app, source, output, editor=True, images=True) as visual:
                points = [{"x": .5, "y": .5}, {"x": 0, "y": 1, "radius": .001}]
                trial = visual.call("koma_editor_preview", revision=rev, edit={"corrections": corrections}, samples=points)
                assert trial["previewOnly"] and trial["revision"] == rev and len(trial["samples"]) == 2
                assert all(p["pixels"] > 0 for p in trial["samples"])
                assert k.state()["revision"] == before
                assert k.call("koma_editor_preview", revision=rev)["width"] == 512
                assert not k.state()["edit"].get("corrections")
            rev = k.apply(rev, corrections=corrections)["revision"]
            with Koma(app, source, output, editor=True, images=True) as visual:
                applied = visual.call("koma_editor_preview", revision=rev, samples=points)
                assert trial["samples"] == applied["samples"] and trial["jpegBase64"] == applied["jpegBase64"]
            print("PASS isolated editor trials, permissions, history, masks and projected sample parity", flush=True)
            expect("stale_revision", k.apply, before, corrections={"angle": 3})
            preview = k.call("koma_editor_preview", revision=rev, output="crop.jpg")
            assert (preview["width"], preview["height"]) == (192, 384)
            rev = k.call("koma_editor_history", revision=rev, action="undo")["revision"]
            assert not k.state()["edit"].get("corrections")
            rev = k.call("koma_editor_history", revision=rev, action="redo")["revision"]
            assert k.state()["edit"]["corrections"] == corrections
            rev = k.apply(rev, corrections={"angle": 2.5})["revision"]
            corrections["angle"] = 2.5
            assert k.state()["edit"]["corrections"] == corrections
            saved = k.call("koma_editor_export", revision=rev, output="cropped.tif",
                           exportOptions={"longEdge": 256, "colorSpace": "displayP3"})
            with Image.open(output / "cropped.tif") as im:
                assert max(im.size) == 256 and im.height > im.width and im.info["icc_profile"]
                assert im.size == (saved["width"], saved["height"])
                assert saved["bitsPerChannel"] == 16 and saved["colorSpace"] == "displayP3"
                assert im.tag_v2[258] == (16, 16, 16)
            print("PASS live corrections, stale revisions, partial updates, undo/redo, mounted P3 TIFF", flush=True)
            k.call("koma_editor_select", photoId=ids[other.name], revision=rev)
            second = wait_photo(k, other.name)
            expect("stale_revision", k.apply, rev, filmDisabled=True)
            assert not second["edit"]["grading"]["masks"]
            if scene:
                patch = {"grading": {"masks": [{"kind": 5, "ev": .25}, {"kind": 6, "ev": -.4}]}}
                proof = k.call("koma_editor_preview", revision=second["revision"], edit=patch)
                assert proof.pop("previewOnly") and proof.pop("revision") == second["revision"]
                assert k.state() == second and "raster" not in str(proof)
                second = k.apply(second["revision"], **patch)
                assert k.call("koma_editor_preview", revision=second["revision"]) == proof
                exposed = k.state()["edit"]["grading"]["masks"]
                assert len(exposed) == 2 and all("raster" not in m for m in exposed)
                second = k.mask(second["revision"], "update", index=1, changes={"inverse": True})
                k.call("koma_editor_export", revision=second["revision"], output="selected.jpg")
            k.call("koma_editor_select", photoId=ids[gray.name], revision=second["revision"])
            restored = wait_photo(k, gray.name)
            assert restored["edit"]["grading"]["masks"][0]["ev"] == 1.2
            assert restored["edit"]["corrections"] == corrections
            print("PASS live window, Python + MCP, stale revisions, masks, view, undo/redo, export and switch", flush=True)
        finally:
            gui.wait(timeout=90 * TIME_SCALE)
        assert gui.returncode == 0 and (root / "window.png").exists()
        expect("editor_offline", k.state)
        check_relaunch(binary, root, env, k)
    with sqlite3.connect((root / "db/library.sqlite").as_uri()+"?mode=ro", uri=True) as db:
        edits = dict(db.execute("select filename,edit_json from photos"))
        assert json.loads(edits[gray.name])["mount"]["style"] == "gallery"
        assert json.loads(edits[gray.name])["corrections"] == corrections
        if scene:
            masks = json.loads(edits[other.name])["grading"]["masks"]
            assert all(m["raster"] for m in masks) and masks[1]["inverse"]
    print("PASS isolated catalog persistence and disconnect", "including subject and sky" if scene else "")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        check(Path(sys.argv[1]).resolve(), Path(directory), Path(sys.argv[2]) if len(sys.argv)>2 else None)
