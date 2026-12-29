"""Verify renderer selection and explicit upgrade in a disposable WebKit catalog."""
import json
import os
from pathlib import Path
import sqlite3
import subprocess
import sys
import tempfile

from PIL import Image


# The app closes at the snapshot deadline. WebKit startup and the 1.8 s
# post-ready command delay both count toward it on a cold runner.
TIME_SCALE = max(1.0, float(os.environ.get("KOMA_TEST_TIME_SCALE", "1")))


COMMAND = r"""
(function check() {
  const photo = window.ChromaUI.getLibraryPhotos()[0];
  const read = () => window.ChromaUI.agent({name:"koma_editor_state", photoId:photo.id, arguments:{}});
  if (!photo || !window.__chromaHistReady || !read()?.edit) return setTimeout(check, 75);
  const upgrade = document.getElementById("legacy-render");
  const cards = Array.from(document.querySelectorAll("#film-dock button[data-recipe]"));
  const result = {
    edit:read().edit, canUpgrade:!upgrade.hidden, caption:upgrade.textContent,
    dock:cards.map(c => [c.dataset.recipe, c.dataset.code, c.dataset.mood]),
    active:cards.filter(c => c.classList.contains("active")).map(c => c.dataset.recipe),
  };
  window.ChromaUI.setLanguage("zh");
  result.zhCaption = upgrade.textContent;
  window.ChromaUI.setLanguage("en");
  result.enCaption = upgrade.textContent;
  if (RESELECT) {
    window.ChromaUI.selectRecipe(result.edit.recipeId);
    result.selected = read().edit;
    window.ChromaUI.flushSaveEdit();
  }
  if (UPGRADE) {
    upgrade.click();
    result.upgraded = read().edit;
    window.ChromaUI.flushSaveEdit();
  }
  window.KomaBridge.post("debugLog", {level:"REPLAY", msg:JSON.stringify(result)});
})();
"""


def verify(app, root):
    scene = root / "scene.jpg"
    Image.new("RGB", (480, 320), (140, 118, 96)).save(scene)
    resources = app / "Contents/Resources"
    manifest = json.loads((resources / "recipes/v1/manifest.json").read_text(encoding="utf-8"))
    rows = sorted((r for r in manifest["recipes"] if "dock" in r), key=lambda r: r["dock"]["order"])
    dock = [[r["recipe_id"], r["film_code"], r["dock"]["mood"]] for r in rows]
    assert len(dock) == 6
    store = root / "store"
    home = root / "home"
    home.mkdir()
    database = store / "library.sqlite"

    def launch(tag, upgrade=False, reselect=False):
        cmd = [str(app / "Contents/MacOS/Koma")]
        if not database.exists():
            cmd.append(str(scene))
        snap = root / (tag + ".png")
        env = dict(os.environ, HOME=str(home), CFFIXED_USER_HOME=str(home), KOMA_LANG="en",
                   CHROMAFILM_LIBRARY_DIR=str(store), CHROMAFILM_SNAPSHOT_OUT=str(snap),
                   CHROMAFILM_WAIT_MS=str(int(5200 * TIME_SCALE)), CHROMAFILM_UI_CMD=COMMAND.replace(
                       "UPGRADE", json.dumps(upgrade)).replace("RESELECT", json.dumps(reselect)))
        env.pop("CHROMAFILM_RECIPE", None)
        run = subprocess.run(cmd, capture_output=True, text=True, env=env, timeout=40 * TIME_SCALE)
        log = run.stdout + run.stderr
        replies = [line.split("JS_REPLAY: ", 1)[1] for line in log.splitlines() if "JS_REPLAY: " in line]
        assert run.returncode == 0 and snap.is_file() and len(replies) == 1 and "JS_error:" not in log, log
        result = json.loads(replies[0])
        assert result["dock"] == dock and result["active"] == [result["edit"]["recipeId"]]
        return result

    current = launch("new")
    assert current["edit"]["renderVersion"] == 9 and not current["canUpgrade"]
    assert current["edit"]["recipeId"] == manifest["default_recipe"]
    assert current["edit"]["stockCalibration"] == "spectra04"
    # A real saved edit with a calibration variant and a non-default scanner.
    old = dict(current["edit"], renderVersion=8, recipeId="portra400_documentary",
               stockCalibration="statusM1", scannerHead="portraScan1", userExposureEv=.35)
    stored = json.dumps(old, ensure_ascii=False)
    with sqlite3.connect(database) as db:
        assert db.execute("UPDATE photos SET edit_json=?, edited=1", (stored,)).rowcount == 1

    def read_edit():
        with sqlite3.connect(database) as db:
            return db.execute("SELECT edit_json FROM photos").fetchone()[0]

    replay = launch("v8")
    assert replay["canUpgrade"] and replay["caption"] == "Upgrade to v9", replay["caption"]
    assert replay["zhCaption"] == "升级至 v9" and replay["enCaption"] == "Upgrade to v9"
    for key in ("renderVersion", "recipeId", "stockCalibration", "scannerHead", "userExposureEv"):
        assert replay["edit"][key] == old[key], key
    assert read_edit() == stored, "Reopening an older edit must not rewrite its saved values"
    upgraded = launch("upgrade", upgrade=True)
    expected = dict(replay["edit"], renderVersion=9)
    assert upgraded["upgraded"] == expected
    assert json.loads(read_edit()) == expected
    reopened = launch("v9")
    assert not reopened["canUpgrade"] and reopened["edit"] == expected
    print("PASS generated film dock, unchanged v8 reopen, explicit v9 upgrade and persisted scanner/grade")
    # On v9 the old calibration must stay in effect until the user selects the film again.
    selected = launch("select", reselect=True)["selected"]
    assert selected["stockCalibration"] == "spectra04" and selected["scannerHead"] == "stock"
    assert selected["userExposureEv"] == old["userExposureEv"]
    assert launch("spectra")["edit"] == selected
    print("PASS explicit Spectra 0.4 selection and persisted calibration")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="koma-replay-") as temp:
        verify(Path(sys.argv[1]).resolve(), Path(temp))
