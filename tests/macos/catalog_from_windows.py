"""Reopen the two synthetic Smoke.ps1 backups with the macOS Studio editor.

Run with Koma.app, the macOS test_catalog_exchange executable and a directory
holding TestRun/Backup.sqlite and ToolsTest/WithMasks.sqlite (flat also works).
Only the fixture paths inside disposable, independently restored copies change.
"""
from contextlib import closing
import hashlib
import json
import os
from pathlib import Path
import sqlite3
import subprocess
import sys
import tempfile


COMMAND = r"""
(function wait() {
  const ui = window.ChromaUI;
  const photoId = TARGET;
  const current = ui.agent({name:"koma_editor_state", photoId, arguments:{}});
  if (!current?.edit || !window.__chromaHistReady) {
    if (!window.__requestedFixture && ui.getLibraryPhotos().some(p => p.id === photoId)) {
      window.__requestedFixture = true;
      ui.selectPhoto(photoId);
    }
    return setTimeout(wait, 100);
  }
  const variants = ui.agent({name:"koma_editor_variant",photoId,
    arguments:{action:"list",revision:current.revision}});
  const masks = current.edit.grading.masks;
  const result = {photoId, count:variants.variants?.length, active:variants.activeVariantId,
    exposure:current.edit.userExposureEv, recipe:current.edit.recipeId,
    masks:masks.map(m=>[m.kind,!!m.enabled,m.strokes.length,m.name])};
  if (masks.length) {
    ui.openColorTab();
    document.getElementById("tab-local").click();
    result.controls = document.getElementById("mask-list").options.length;
    if (TOGGLE) {
      document.getElementById("mask-show").click();
      ui.flushSaveEdit();
    }
  }
  window.KomaBridge.post("debugLog", {level:"EXCHANGE",msg:JSON.stringify(result)});
})();
"""


def digest(path):
    return hashlib.sha256(path.read_bytes()).digest()


def launch(app, store, home, pid, step, toggle=False):
    command = COMMAND.replace("TARGET", json.dumps(pid)).replace("TOGGLE", json.dumps(toggle))
    screen = home / f"{step}.png"
    env = dict(os.environ, HOME=str(home), CFFIXED_USER_HOME=str(home), KOMA_LANG="en",
               CHROMAFILM_LIBRARY_DIR=str(store), CHROMAFILM_SNAPSHOT_OUT=str(screen),
               CHROMAFILM_WAIT_MS="6500", CHROMAFILM_UI_CMD=command)
    env.pop("CHROMAFILM_RECIPE", None)
    run = subprocess.run([app/"Contents/MacOS/Koma"], env=env, timeout=60, capture_output=True, text=True)
    log = run.stdout + run.stderr
    replies = [line.split("JS_EXCHANGE: ", 1)[1] for line in log.splitlines() if "JS_EXCHANGE: " in line]
    assert run.returncode == 0 and screen.is_file() and "JS_error:" not in log and len(replies) == 1, log[-1800:]
    return json.loads(replies[0])


def verify(app, probe, fixtures, root, mode):
    masks = mode == "ToolsTest"
    name = "WithMasks.sqlite" if masks else "Backup.sqlite"
    source = fixtures / mode / name
    if not source.is_file():
        source = fixtures / name
    before = digest(source)
    store, home = root / mode, root / (mode + "-home")
    home.mkdir()
    subprocess.run([probe, "--stage", source, store], check=True)
    database = store / "library.sqlite"
    expected = {"光影 sample.png", "balloon.png" if masks else "胶片 raw.dng"}
    with closing(sqlite3.connect(database)) as con:
        rows = con.execute("SELECT id,filename,edited,edit_json FROM photos").fetchall()
        assert len(rows) == 2 and {row[1] for row in rows} == expected
        (pid, filename, _, doc), = [row for row in rows if row[2]]
        assert filename == ("balloon.png" if masks else "光影 sample.png")
        saved = json.loads(doc)
        active = con.execute("SELECT variant_id FROM edit_history WHERE photo_id=? "
                             "ORDER BY revision DESC LIMIT 1", (pid,)).fetchone()[0]
        # The core exchange test covers Store::relink. Map only these two
        # synthetic filenames to regenerated local media in our private copy.
        for photo, filename, _, _ in rows:
            image = root / "fixtures" / filename
            assert image.is_file()
            con.execute("UPDATE photos SET path=?,folder=? WHERE id=?", (str(image), str(image.parent), photo))
        con.commit()
    reply = launch(app, store, home, pid, "open", toggle=masks)
    assert reply["photoId"] == pid and reply["recipe"] == saved["recipeId"], reply
    assert abs(reply["exposure"] - saved["userExposureEv"]) < 1e-6, reply
    if masks:
        assert reply["controls"] == 2 and [m[:3] for m in reply["masks"]] == [[5, True, 0], [6, True, 0]], reply
        assert all(m[3] for m in reply["masks"])
        reopened = launch(app, store, home, pid, "reopen")
        assert [m[1] for m in reopened["masks"]] == [False, True], reopened
        with closing(sqlite3.connect(database)) as con:
            updated = json.loads(con.execute("SELECT edit_json FROM photos WHERE id=?", (pid,)).fetchone()[0])
            assert [m["raster"] for m in updated["grading"]["masks"]] == [
                m["raster"] for m in saved["grading"]["masks"]]
        print("PASS Windows to macOS, both masks visible, toggle survives restart, both rasters unchanged")
    else:
        assert reply["count"] == 2 and active and reply["active"] == active, reply
        assert reply["exposure"] == .65, reply
        print("PASS Windows to macOS, both variants, active copy, +0.65 EV")
    assert digest(source) == before


if __name__ == "__main__":
    application, executable, backups = (Path(p).resolve() for p in sys.argv[1:])
    with tempfile.TemporaryDirectory(prefix="koma-exchange-") as temp:
        work = Path(temp)
        script = Path(__file__).resolve().parents[1]/"windows"/"fixtures.py"
        subprocess.run([sys.executable, "-B", script, work/"fixtures"], check=True)
        hashes = {p: digest(p) for p in (work/"fixtures").rglob("*") if p.is_file()}
        for test in ("TestRun", "ToolsTest"):
            verify(application, executable, backups, work, test)
        assert all(digest(p) == h for p, h in hashes.items())
        print("PASS unchanged input fixtures and Windows snapshots")
