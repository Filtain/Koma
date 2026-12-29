"""Run with python3 tests/macos/switch_preview.py path/to/Koma.app on macOS."""
import os
import sqlite3
from pathlib import Path
import subprocess
import sys
import tempfile

from PIL import Image

COMMAND = r"""
(async () => {
  const wait = ms => new Promise(resolve => setTimeout(resolve, ms));
  const el = id => document.getElementById(id);
  async function until(test, label) {
    for (let i = 0; i < 300; ++i) {
      if (test()) return;
      await wait(20);
    }
    throw Error(label);
  }
  await until(() => ChromaUI.getLibraryPhotos().length === 4 && window.__chromaHistReady, "import");
  const photos = ChromaUI.getLibraryPhotos();
  const preview = el("switch-preview");
  const film = el("film-photo");
  let sawPreview = false;
  new MutationObserver(() => { if (!preview.hidden) sawPreview = true; })
    .observe(preview, {childList: true});
  async function select(photo, duringLoad) {
    const version = window.__lastSwitchPerf?.version;
    ChromaUI.selectPhoto(photo.id);
    duringLoad?.();
    await until(() => window.__lastSwitchPerf?.photoId === photo.id &&
      window.__lastSwitchPerf.version !== version && preview.hidden &&
      film.complete && film.naturalWidth, "final frame " + photo.filename);
    return new Uint8Array(await (await fetch(film.src)).arrayBuffer());
  }
  const target = photos.find(p => p.id !== window.__lastSwitchPerf?.photoId);
  const expected = await select(target);
  await select(photos.find(p => p.id !== target.id));
  sawPreview = false;
  for (let i = 0; i < 20; ++i) {
    ChromaUI.selectPhoto(photos[i % photos.length].id);
    await wait(35);
  }
  if (!sawPreview) throw Error("no preview during burst");
  const actual = await select(target);
  if (!sawPreview || !el("photo-title").textContent.startsWith(target.filename) ||
      actual.length !== expected.length || actual.some((v, i) => v !== expected[i]))
    throw Error("provisional or stale frame");
  if (el("orig-photo").hasAttribute("src")) throw Error("eager comparison");
  document.body.dispatchEvent(new KeyboardEvent("keydown", {code:"Space", bubbles:true}));
  await until(() => el("orig-photo").naturalWidth > 0, "original comparison");
  document.body.dispatchEvent(new KeyboardEvent("keyup", {code:"Space", bubbles:true}));
  // Edit a photo and switch while its old Metal job is in flight. Each
  // synthetic source has a distinct height so a stale original is observable.
  const sorted = photos.slice().sort((a, b) => a.filename.localeCompare(b.filename));
  const [a, b, c, d] = sorted;
  await select(b);
  await select(a);
  const filmChoice = document.querySelector(".film-card-btn.active[data-recipe]");
  filmChoice.click();
  await wait(36);
  await select(b);
  await wait(500);
  document.body.dispatchEvent(new KeyboardEvent("keydown", {code:"Space", bubbles:true}));
  await until(() => el("orig-photo").naturalHeight === 840, "wrong cached original");
  document.body.dispatchEvent(new KeyboardEvent("keyup", {code:"Space", bubbles:true}));
  if (film.naturalHeight !== 840) throw Error("wrong cached image");
  ChromaUI.selectRecipe("gold200_vintage");
  await wait(45);
  await select(c);
  if (film.naturalHeight !== 880) throw Error("stuck on a provisional frame");

  // Capture only the export request. Never open a save dialog in this test.
  const bridge = window.KomaBridge;
  const exports = [];
  window.KomaBridge = {...bridge, post(action, payload) {
    if (action === "exportFile") { exports.push(payload); return true; }
    return bridge.post(action, payload);
  }};
  ChromaUI.selectPhoto(d.id);
  el("btn-active-fav").click();
  el("btn-export").click();
  ChromaUI.selectPhoto(a.id);
  await select(d, () => {
    el("btn-active-fav").click();
    document.querySelector('#active-stars [data-star="4"]').click();
    ChromaUI.selectRecipe("portra400_documentary");
    el("btn-export").click();
    if (exports.length) throw Error("export before selection commit");
  });
  ChromaUI.saveBarrier();
  await until(() => !ChromaUI.hasPendingEdits(), "pending edit");
  if (exports.length !== 1 || exports[0].photoId !== d.id ||
      exports[0].recipeId !== "portra400_documentary") throw Error("wrong export target");
  window.KomaBridge = bridge;
  KomaBridge.post("debugLog", {level:"SWITCH", msg:"ok"});
})().catch(error => KomaBridge.post("debugLog", {level:"FAIL", msg:String(error)}));
"""


def check(app):
    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder)
        images = []
        for i in range(4):
            path = root / f"photo-{i}.jpg"
            Image.new("RGB", (1200, 800 + 40 * i), (40 + i * 50, 70, 140)).save(path)
            images.append(path)
        env = dict(os.environ, HOME=folder, CFFIXED_USER_HOME=folder,
                   CHROMAFILM_LIBRARY_DIR=str(root / "library"),
                   CHROMAFILM_SNAPSHOT_OUT=str(root / "snapshot.png"),
                   CHROMAFILM_WAIT_MS="24000", CHROMAFILM_UI_CMD=COMMAND)
        result = subprocess.run([app / "Contents/MacOS/Koma", *images], env=env,
                                capture_output=True, text=True, timeout=45)
        assert result.returncode == 0 and "JS_SWITCH: ok" in result.stderr, result.stderr
        assert "JS_error:" not in result.stderr, result.stderr
        with sqlite3.connect(root / "library/library.sqlite") as db:
            rows = db.execute("SELECT filename, rating, favorite FROM photos "
                              "WHERE rating != 0 OR favorite != 0").fetchall()
            assert rows == [("photo-3.jpg", 4, 1)], rows
            recipe, = db.execute("SELECT json_extract(edit_json, '$.recipeId') FROM photos "
                                 "WHERE filename = 'photo-3.jpg'").fetchone()
            assert recipe == "portra400_documentary", recipe
        print("PASS fast switching, final frame, original comparison, edits and export target")


if __name__ == "__main__":
    check(Path(sys.argv[1]).resolve())
