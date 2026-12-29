"""Black-box tests of --agent using a synthetic chart and isolated folders."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from PIL import Image, ImageChops, ImageStat


def check(binary, root):
    source, output = root / "输入", root / "输出"
    source.mkdir()
    output.mkdir()
    image = source / "灰 阶.png"
    Image.linear_gradient("L").resize((2048, 1024)).convert("RGB").save(image)
    original = image.read_bytes()
    small = source / "mini.png"
    Image.new("RGB", (128, 96), (64, 128, 192)).save(small)
    (root / "outside.png").write_bytes(original)
    (source / "link.png").symlink_to(root / "outside.png")
    (source / ".hidden.png").write_bytes(original)
    (source / "bad.jpg").write_bytes(b"broken")
    (output / "result.png").write_bytes(b"existing")
    (output / "link.png").symlink_to(image)
    env = dict(os.environ, CHROMAFILM_LIBRARY_DIR=str(root / "no-library"))
    cmd = [binary, "--agent", source, output]
    assert subprocess.run(cmd[:-1], env=env, capture_output=True).returncode == 2
    with subprocess.Popen(cmd, env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as proc:
        def request(line, code=None):
            proc.stdin.write(line + "\n")
            proc.stdin.flush()
            response = json.loads(proc.stdout.readline())
            assert response["ok"] == (code is None), response
            if code:
                assert response["error"]["code"] == code, response
            return response

        def call(name, code=None, **args):
            return request(json.dumps({"name": "koma_" + name, "arguments": args}), code)

        request("{", "invalid_json")
        request(" " * 1048577 + '{"name":"koma_list_photos"}', "invalid_json")
        request('{"name":"koma_list_photos","edit":{}}', "invalid_call")
        call("unknown", "invalid_call")
        info = call("describe")
        assert len(info["profiles"]) == 35 and info["apiVersion"] == 1 and not info["includeImages"]
        assert {t["name"] for t in info["tools"]} == {"koma_" + k for k in ("analyze", "cull", "auto_grade", "cluster", "export_lut", "preview", "export", "describe", "list_photos")}
        assert set(call("list_photos")["photos"]) == {image.name, small.name, "bad.jpg"}
        for file in ("../outside.png", str(image), "link.png", ".hidden.png", "x\0.png", "no.jpg"):
            call("preview", "invalid_input", input=file)
        call("preview", "decode_failed", input="bad.jpg")
        for card in ([.2], [.2,.18], [.2,.18,.13]):
            call("preview", "invalid_edit", input=image.name, edit={"recipeId":"gold200_vintage","rawGray":card})
        for out in ("../outside.png", "x/escape.jpg", "script.sh", ".hidden.png", "a\0.png"):
            call("export", "invalid_output", input=image.name, output=out)
        call("preview", "invalid_output", input=image.name, output="preview.png")
        call("export", "invalid_arguments", input=image.name)
        for edit in (None, {"grading": {"exposureEv": 1.51}}, {"enableGrain": 1},
                     {"grading": {"temp": True}}, {"outputMode": False}, {"grading": {"wrong": 0}},
                     {"grading": {"curveR": [[0, 1], [1, "1"]]}}, {"grading": {"hslSat": [0]}}):
            call("preview", "invalid_arguments", input=image.name, edit=edit)
        for edit in ({"recipeId": "../x"}, {"enableGrain": True}, {"grading": {"wheelGlobal": [1, 1, 0]}},
                     {"recipeId": "acros100ii_bw", "scannerHead": "narrow"},
                     {"recipeId": "gold200_vintage", "scannerHead": "portraScan1"},
                     {"grading": {"curveR": [[0, 0], [.8, .7], [.2, .1], [1, 1]]}}):
            call("preview", "invalid_edit", input=image.name, edit=edit)
        assert set(p.name for p in output.iterdir()) == {"result.png", "link.png"}

        base = call("preview", input=image.name)
        assert "jpegBase64" not in base and (base["width"], base["height"]) == (1600, 800)
        edit = {"grading": {"exposureEv": .6, "shadows": .1}}
        bright = call("preview", input=image.name, edit=edit, output="preview.jpg")
        assert bright["meanLuma"] > base["meanLuma"] + .02
        assert Image.open(output / bright["output"]).size == (1600, 800)
        assert call("preview", input=image.name) == base
        result = call("export", input=image.name, output="result.png", edit=edit)
        assert result["output"] == "result (2).png"
        assert (output / "result.png").read_bytes() == b"existing"
        rendered = Image.open(output / result["output"])
        assert rendered.size == (2048, 1024)
        assert ImageStat.Stat(rendered).mean[0] > 130
        result = call("export", input=image.name, output="link.png")
        assert result["output"] == "link (2).png" and (output / "link.png").is_symlink()
        neutral = Image.open(output / result["output"])
        assert ImageChops.difference(neutral, rendered).getbbox()
        call("editor_state", "invalid_call")
        for mask in ({"kind": 7}, {"kind": 5, "raster": "fake"}, {"kind": False},
                     {"kind": 0, "strokes": [{"points": [[1.2,0]]}]}, {"kind": 3, "low": -.1}):
            call("preview", "invalid_arguments", input=image.name, edit={"grading": {"masks": [mask]}})
        call("preview", "mask_failed", input=image.name, edit={"grading": {"masks": [{"kind": 3, "low": .8, "high": .2}]}})
        call("preview", "invalid_arguments", input=image.name, edit={"grading": {"masks": [{"kind": 2}]*13}})
        masks = [{"kind": 0, "strokes": [{"points": [[.5,.4],[.5,.6]], "flow": 1, "softness": .2, "radius": .2}]},
                 {"kind": 1}, {"kind": 2}, {"kind": 3, "low": .2, "high": .75},
                 {"kind": 4, "red": 64/255, "green": 128/255, "blue": 192/255, "tolerance": .2}]
        for mask in masks:
            mask["ev"] = .8
            edits = {"grading": {"masks": [mask]}}
            call("export", input=small.name, output="mask%d.png" % mask["kind"], edit=edits)
            with Image.open(output / ("mask%d.png" % mask["kind"])) as frame:
                assert frame.getpixel((64,48))[1] > 130, mask
                if mask["kind"] in (0,2):
                    assert frame.getpixel((0,0))[1] == 128
            masked = call("preview", input=small.name, edit=edits)
            assert masked["meanLuma"] > call("preview", input=small.name)["meanLuma"]
        for rid, profile in info["profiles"].items():
            assert profile["baseRecipeId"] == rid and "stockCalibration" not in profile
            call("preview", input=small.name, edit={"recipeId": rid, "enableGrain": False})
        film = {"recipeId": "portra400_documentary", "scannerHead": "portraScan1",
                "grading": {"curveLight": [[0, 0], [.5, .6], [1, 1]], "hslSat": [0, .1] + [0] * 6}}
        first = call("preview", input=small.name, edit=film)
        assert call("preview", input=small.name, edit=dict(film, recipeId="ks04_portra400_documentary_statusm1")) == first
        call("preview", "invalid_edit", input=small.name, edit={"recipeId": "portra400_documentary_statusm1"})
        call("preview", "invalid_edit", input=small.name, edit={"recipeId": "gold200_vintage_statusm1"})
        assert call("preview", input=small.name, edit=dict(film, userExposureEv=-1)) != first
        for name, fmt in (("film.tif", "TIFF"), ("film.jpeg", "JPEG")):
            saved = call("export", input=small.name, edit=film, output=name)
            with Image.open(output / saved["output"]) as result:
                assert result.format == fmt and result.size == (128, 96)
                if fmt == "TIFF":
                    assert result.tag_v2[258] == (16, 16, 16)
        assert call("preview", input=small.name, edit=film) == first
        assert call("preview", input=image.name) == base
        assert image.read_bytes() == original
        output.rename(root / "original-output")
        output.mkdir()
        call("export", "output_unavailable", input=image.name, output="wrong.png")
        assert not list(output.iterdir())
        source.rename(root / "original-input")
        source.mkdir()
        call("list_photos", "input_unavailable")
        proc.stdin.close()
        assert proc.wait(timeout=10) == 1  # bad requests make the overall CLI exit nonzero
    assert not (root / "no-library").exists()
    result = subprocess.run(cmd, input='{"name":"koma_list_photos"}', env=env,
                            text=True, capture_output=True, check=True)
    assert json.loads(result.stdout) == {"ok": True, "photos": []}
    print("PASS CLI validation, isolation, 35 film profiles, preview changes, full export, no overwrite")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        check(Path(sys.argv[1]).resolve() / "Contents/MacOS/Koma", Path(folder))
