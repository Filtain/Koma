"""Synchronous Python client for the same tools exposed through Koma MCP."""
import json
from pathlib import Path
import subprocess
from threading import Lock


class KomaError(RuntimeError):
    def __init__(self, error):
        self.code = error["code"]
        super().__init__(error["message"])


class Koma:
    """Start one local renderer. Use a context manager to close it on exit."""

    def __init__(self, app, source, output, *, editor=False, images=False):
        cmd = [Path(app).resolve() / "Contents/MacOS/Koma", "--agent",
               Path(source).resolve(), Path(output).resolve()]
        if editor:
            cmd.append("--editor")
        if images:
            cmd.append("--include-images")
        self._lock = Lock()
        self._process = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                         text=True, encoding="utf-8")

    def call(self, name, /, **arguments):
        """Send a tool name and keyword arguments. Never retries a failed edit."""
        line = json.dumps({"name": name, "arguments": arguments}, allow_nan=False,
                          ensure_ascii=False, separators=(",", ":"))
        with self._lock:
            self._process.stdin.write(line + "\n")
            self._process.stdin.flush()
            answer = self._process.stdout.readline()
        if not answer:
            raise ConnectionError("Koma stopped. Check the bundle and directory paths.")
        result = json.loads(answer)
        if not result["ok"]:
            raise KomaError(result["error"])
        return result

    def state(self):
        return self.call("koma_editor_state")

    def analyze(self, input, *, reference=None, edit=None):
        args = {"input": input}
        if reference is not None:
            args["reference"] = reference
        if edit is not None:
            args["edit"] = edit
        return self.call("koma_analyze", **args)

    def preview(self, input=None, *, revision=None, edit=None, output=None, samples=None, reset_grading=False):
        if revision is not None:
            args = {"revision": revision}
            if edit is not None:
                args["edit"] = edit
            if output is not None:
                args["output"] = output
            if samples is not None:
                args["samples"] = samples
            if reset_grading:
                args["resetGrading"] = True
            return self.call("koma_editor_preview", **args)
        args = {"input": input}
        if edit is not None:
            args["edit"] = edit
        if output is not None:
            args["output"] = output
        if samples is not None:
            args["samples"] = samples
        return self.call("koma_preview", **args)

    def apply(self, revision, **edit):
        return self.call("koma_editor_apply", revision=revision, edit=edit)

    def mask(self, revision, action, **arguments):
        return self.call("koma_editor_mask", revision=revision, action=action, **arguments)

    def presets(self, revision, action, **arguments):
        return self.call("koma_editor_presets", revision=revision, action=action, **arguments)

    def sync(self, revision, photo_ids, *, include_film=True, include_grading=True,
             include_masks=False, include_mount=True):
        return self.call("koma_editor_sync", revision=revision, photoIds=list(photo_ids),
                         includeFilm=include_film, includeGrading=include_grading,
                         includeMasks=include_masks, includeMount=include_mount)

    def close(self):
        with self._lock:
            self._process.stdin.close()
            self._process.stdout.close()
            self._process.wait()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()
