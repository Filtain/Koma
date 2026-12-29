"""Crash/relaunch and transient write failure through the packaged UI, always isolated."""
from contextlib import closing
import json
import os
from pathlib import Path
import sqlite3
import subprocess
import sys
import tempfile
import time

from PIL import Image

TIME_SCALE = max(1.0, float(os.environ.get("KOMA_TEST_TIME_SCALE", "1")))


def when_editable(command):
    # The WebView can signal ready before the first photo and edit arrive.
    return """
    (function waitForEdit() {
      const ui = window.ChromaUI;
      const photo = ui.getLibraryPhotos()[0];
      if (!photo || !window.__chromaHistReady ||
          !ui.agent({name:"koma_editor_state", photoId:photo.id, arguments:{}})?.edit)
        return setTimeout(waitForEdit, 75);
      %s
    })();
    """ % command


EDIT = """
(() => {
  const api = window.ChromaUI;
  const native = window.ChromaNative;
  const previous = native.onSaveStatus;
  native.onSaveStatus = info => {
    previous(info);
    const b = document.getElementById("save-status");
    window.KomaBridge.post("debugLog", {level:"ACK", msg: JSON.stringify({
      ...info, failed: b.dataset.state === "failed", visible: !b.hidden,
      retry: !b.disabled, pending: api.hasPendingEdits()
    })});
  };
  api.selectRecipe("trix400_bw");
  api.flushSaveEdit();
})();
"""


def verify(app, root):
    home = root / "isolated"
    home.mkdir()
    store = root / "catalog"
    src = root / "chart.jpg"
    Image.new("RGB", (640, 400), (120, 61, 39)).save(src)
    db = store / "library.sqlite"
    cmd = [str(app / "Contents/MacOS/Koma")]
    env = dict(os.environ, HOME=str(home), CFFIXED_USER_HOME=str(home), KOMA_LANG="en",
               CHROMAFILM_LIBRARY_DIR=str(store), CHROMAFILM_WAIT_MS=str(int(5500 * TIME_SCALE)))
    env.pop("CHROMAFILM_RECIPE", None)

    def launch(tag, js, first=False):
        out = root / (tag + ".png")
        run = subprocess.run(cmd + ([str(src)] if first else []), capture_output=True, timeout=40 * TIME_SCALE,
                             text=True, env=dict(env, CHROMAFILM_UI_CMD=when_editable(js), CHROMAFILM_SNAPSHOT_OUT=str(out)))
        assert run.returncode == 0 and out.is_file() and "JS_error:" not in run.stderr, run.stderr
        return run.stderr

    launch("start", 'document.getElementById("btn-variant-add").click()', True)
    with closing(sqlite3.connect(db)) as con:
        before = con.execute("SELECT edit_json FROM photos").fetchone()[0]
        copies = con.execute("SELECT id,edit_json FROM variants ORDER BY rowid").fetchall()
        assert len(copies) == 2 and all(row[1] == before for row in copies)
        active = con.execute("SELECT variant_id FROM edit_history ORDER BY revision DESC LIMIT 1").fetchone()[0]
        assert active == copies[-1][0]
        con.execute("CREATE TRIGGER simulated_failure BEFORE UPDATE OF edit_json ON variants "
                    "BEGIN SELECT RAISE(ABORT,'virtual copy update rejected'); END")
        con.commit()

    log = root / "interrupted.log"
    with log.open("w") as output:
        child = subprocess.Popen(cmd, stdout=output, stderr=output,
                                 env=dict(env, CHROMAFILM_UI_CMD=when_editable(EDIT), CHROMAFILM_WAIT_MS="60000",
                                          CHROMAFILM_SNAPSHOT_OUT=str(root / "interrupted.png")))
        try:
            until = time.monotonic() + 30
            while time.monotonic() < until:
                messages = [json.loads(line.split("JS_ACK: ", 1)[1]) for line in log.read_text().splitlines()
                            if "JS_ACK: " in line and line.endswith("}")]
                if messages:
                    break
                time.sleep(.1)
            assert messages, log.read_text()
            ack = messages[0]
            assert all(ack[k] for k in ("failed", "visible", "retry", "pending", "durable", "request")), ack
            with closing(sqlite3.connect(db)) as con:
                assert con.execute("SELECT edit_json FROM photos").fetchone()[0] == before
                assert con.execute("SELECT id,edit_json FROM variants ORDER BY rowid").fetchall() == copies
        finally:
            if child.poll() is None:
                child.kill()  # Only the test process created above. Do not allow a graceful save.
            child.wait(timeout=10)

    with closing(sqlite3.connect(db)) as con:
        con.execute("DROP TRIGGER simulated_failure")
        con.commit()
    check = """
    (() => {
      const ui = window.ChromaUI;
      const photoId = ui.getLibraryPhotos()[0].id;
      const {revision} = ui.agent({name:"koma_editor_state", photoId, arguments:{}});
      const v = ui.agent({name:"koma_editor_variant", photoId, arguments:{action:"list",revision}});
      window.KomaBridge.post("debugLog", {level:"RESTORED", msg:JSON.stringify({
        id:v.activeVariantId, pending:ui.hasPendingEdits(), state:document.getElementById("save-status").dataset.state
      })});
    })();
    """
    for i in range(2):
        output = launch(f"open-{i}", check)
        data = next(json.loads(line.split("JS_RESTORED: ", 1)[1]) for line in output.splitlines() if "JS_RESTORED: " in line)
        assert data["id"] == active and not data["pending"], data
        if not i:
            assert data["state"] == "saved" or data["state"] == "recovered", data
        with closing(sqlite3.connect(db)) as con:
            now = con.execute("SELECT edit_json FROM photos").fetchone()[0]
            assert json.loads(now)["recipeId"] == "trix400_bw"
            assert con.execute("SELECT id,edit_json FROM variants ORDER BY rowid").fetchall() == [copies[0], (active, now)]
            assert con.execute("SELECT count(*) FROM edit_history WHERE request=?", (ack["request"],)).fetchone()[0] == 1
            assert con.execute("PRAGMA integrity_check").fetchone()[0] == "ok"
    print("PASS UI failure indicator, atomic rollback, interrupted process, exact active copy and once-only replay")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="koma-recovery-") as temp:
        verify(Path(sys.argv[1]).resolve(), Path(temp))
