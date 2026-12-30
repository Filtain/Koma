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
        root = Path(app).resolve()
        exe = root if root.name.lower() == "koma.exe" else root / "Koma.exe"
        if not exe.is_file():
            exe = root / "Contents/MacOS/Koma"
        cmd = [exe, "--agent",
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

    def analyze(self, input, *, reference=None, edit=None, output=None,
                visual_mode=None, roi=None, max_edge=None):
        args = {"input": input}
        if reference is not None:
            args["reference"] = reference
        if edit is not None:
            args["edit"] = edit
        if output is not None:
            args["output"] = output
        if visual_mode is not None:
            args["visualMode"] = visual_mode
        if roi is not None:
            args["roi"] = list(roi)
        if max_edge is not None:
            args["maxEdge"] = max_edge
        return self.call("koma_analyze", **args)

    def cull(self, inputs=None):
        args = {}
        if inputs is not None:
            args["inputs"] = list(inputs)
        return self.call("koma_cull", **args)

    def auto_grade(self, input, *, intent="editorial_film", recipe_id=None, output=None,
                   visual_mode=None, max_edge=None):
        args = {"input": input, "intent": intent}
        if recipe_id is not None:
            args["recipeId"] = recipe_id
        if output is not None:
            args["output"] = output
        if visual_mode is not None:
            args["visualMode"] = visual_mode
        if max_edge is not None:
            args["maxEdge"] = max_edge
        return self.call("koma_auto_grade", **args)

    def cluster(self, inputs=None, *, distance_threshold=None):
        args = {}
        if inputs is not None:
            args["inputs"] = list(inputs)
        if distance_threshold is not None:
            args["distanceThreshold"] = distance_threshold
        return self.call("koma_cluster", **args)

    def export_lut(self, output, *, edit=None, size=33, color_space="sRGB", title=None):
        args = {"output": output, "size": int(size), "colorSpace": color_space}
        if edit is not None:
            args["edit"] = edit
        if title is not None:
            args["title"] = title
        return self.call("koma_export_lut", **args)

    def preview(self, input=None, *, revision=None, edit=None, output=None, samples=None,
                reset_grading=False, visual_mode=None, roi=None, max_edge=None, include_delta=False):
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
            if visual_mode is not None:
                args["visualMode"] = visual_mode
            if roi is not None:
                args["roi"] = list(roi)
            if max_edge is not None:
                args["maxEdge"] = max_edge
            if include_delta:
                args["includeDelta"] = True
            return self.call("koma_editor_preview", **args)
        args = {"input": input}
        if edit is not None:
            args["edit"] = edit
        if output is not None:
            args["output"] = output
        if samples is not None:
            args["samples"] = samples
        if visual_mode is not None:
            args["visualMode"] = visual_mode
        if roi is not None:
            args["roi"] = list(roi)
        if max_edge is not None:
            args["maxEdge"] = max_edge
        if include_delta:
            args["includeDelta"] = True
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

    def meta(self, revision, action, **arguments):
        return self.call("koma_editor_meta", revision=revision, action=action, **arguments)

    def exif(self, revision, *, photo_id=None):
        args = {"revision": revision}
        if photo_id is not None:
            args["photoId"] = photo_id
        return self.call("koma_editor_exif", **args)

    def variant(self, revision, action, **arguments):
        return self.call("koma_editor_variant", revision=revision, action=action, **arguments)

    def batch_export(self, revision, photo_ids, *, format="jpg", prefix="", suffix="",
                     include_all_variants=False, variant_ids=None, export_options=None):
        args = {"revision": revision, "photoIds": list(photo_ids), "format": format}
        if prefix:
            args["prefix"] = prefix
        if suffix:
            args["suffix"] = suffix
        if include_all_variants:
            args["includeAllVariants"] = True
        if variant_ids is not None:
            args["variantIds"] = list(variant_ids)
        if export_options is not None:
            args["exportOptions"] = export_options
        return self.call("koma_editor_batch_export", **args)

    def editor_cull(self, revision, photo_ids, *, apply_ratings=False, min_star_to_favorite=None):
        args = {"revision": revision, "photoIds": list(photo_ids), "applyRatings": bool(apply_ratings)}
        if min_star_to_favorite is not None:
            args["minStarToFavorite"] = min_star_to_favorite
        return self.call("koma_editor_cull", **args)

    def editor_auto_grade(self, revision, *, intent="editorial_film", recipe_id=None, apply=True,
                          propose=False, output=None, visual_mode=None, max_edge=None):
        args = {"revision": revision, "intent": intent, "apply": bool(apply)}
        if propose:
            args["propose"] = True
        if recipe_id is not None:
            args["recipeId"] = recipe_id
        if output is not None:
            args["output"] = output
        if visual_mode is not None:
            args["visualMode"] = visual_mode
        if max_edge is not None:
            args["maxEdge"] = max_edge
        return self.call("koma_editor_auto_grade", **args)

    def editor_cluster(self, revision, photo_ids, *, distance_threshold=None,
                       apply_best_pick_ratings=False, best_pick_rating=4, favorite_best_picks=False):
        args = {
            "revision": revision,
            "photoIds": list(photo_ids),
            "applyBestPickRatings": bool(apply_best_pick_ratings),
            "bestPickRating": int(best_pick_rating),
            "favoriteBestPicks": bool(favorite_best_picks),
        }
        if distance_threshold is not None:
            args["distanceThreshold"] = distance_threshold
        return self.call("koma_editor_cluster", **args)

    def editor_export_lut(self, revision, output, *, size=33, color_space="sRGB", title=None):
        args = {"revision": revision, "output": output, "size": int(size), "colorSpace": color_space}
        if title is not None:
            args["title"] = title
        return self.call("koma_editor_export_lut", **args)

    def close(self):
        with self._lock:
            self._process.stdin.close()
            self._process.stdout.close()
            self._process.wait()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()
