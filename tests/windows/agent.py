"""Protocol and folder boundary tests. Pass a staged Windows directory to exercise Koma.exe."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import urllib.request
import urllib.error

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "apps/windows/agent"))
sys.path.insert(0, str(ROOT / "sdk/python"))
from server import main
from koma_agent import Koma, KomaError


def rpc(i, method, params=None):
    return dict(jsonrpc="2.0", id=i, method=method, params=params)


def check(command, source, output):
    def run(mode, flags=(), calls=(), status=0):
        data = "".join(json.dumps(c)+"\n" for c in calls)
        result = subprocess.run([*command, mode, source, output, *flags], input=data, capture_output=True,
                                encoding="utf-8", timeout=30)
        assert result.returncode == status, (result.returncode, result.stderr[:512])
        return [json.loads(x) for x in result.stdout.splitlines()]

    cfg, = run("--mcp-config", ["--include-images","--editor"])
    assert cfg["mcpServers"]["koma"]["args"][-2:] == ["--include-images","--editor"]
    start = rpc(1, "initialize", {"protocolVersion":"2025-11-25"})
    for editor, counts in [(False,(9,6,5)), (True,(28,10,12))]:
        for subset,count in zip(("all","essential","catalog"),counts):
            flags = ["--toolset",subset] + (["--editor"] if editor else [])
            blocked, init, tools, prompts, desc, missing, hdr, lut = run("--mcp", flags, [
                rpc(0,"tools/list"),start, rpc(2,"tools/list"), rpc(3,"prompts/list"),
                rpc(4,"tools/call",{"name":"koma_describe","arguments":None}),
                rpc(5,"tools/call",{"name":"koma_not_a_tool"}),
                rpc(6,"prompts/get",{"name":"export_lut_and_hdr","arguments":{"mode":"hdr"}}),
                rpc(7,"prompts/get",{"name":"export_lut_and_hdr","arguments":{"mode":"lut"}})])
            assert blocked["error"]["code"] == -32002
            assert init["result"]["serverInfo"]["name"] == "koma"
            assert len(tools["result"]["tools"]) == count
            assert len(prompts["result"]["prompts"]) == (5 if editor else 3)
            info = json.loads(desc["result"]["content"][0]["text"])
            assert info["editor"] == editor and info["toolset"] == subset
            assert len(info["profiles"]) == 35 and missing["result"]["isError"]
            assert "hdrGainMap:true" in hdr["result"]["messages"][0]["content"]["text"]
            assert "export_lut" in lut["result"]["messages"][0]["content"]["text"]
    _, prompt, named, bad = run("--mcp", calls=[
        start, rpc(2,"prompts/get",{"name":"reference_match","arguments":{"reference":"ref.jpg"}}),
        rpc(3,"prompts/get",{"name":"reference_match","arguments":{"reference":"ref.jpg","input":"样片.jpg"}}),
        rpc(4,"prompts/get",{"name":"reference_match","arguments":{"reference":42}})])
    assert "input=<target filename>" in prompt["result"]["messages"][0]["content"]["text"]
    assert 'input="样片.jpg"' in named["result"]["messages"][0]["content"]["text"]
    assert bad["error"]["code"] == -32602
    name = "灰 阶.png"
    (source/name).write_bytes(b"fixture")
    (output/"keep.jpg").write_bytes(b"untouched")
    calls = [dict(name="koma_list_photos")]
    for path in ["../outside.png", ".hidden.jpg", "NUL.jpg", "test:alt.jpg", "a\0.jpg"]:
        calls.append(dict(name="koma_preview", arguments=dict(input=path)))
    for path in ["../oops.jpg", "x.exe", "C:\\tmp\\x.jpg", "PRN.jpg"]:
        calls.append(dict(name="koma_export", arguments=dict(input=name, output=path)))
    calls.extend([dict(name="koma_preview", arguments=dict(input=name, samples=[dict(x=.5,y=.5)])),
                  dict(name="koma_preview", arguments=dict(input=name, edit={"recipeId":"invalid"})),
                  dict(name="koma_preview", arguments=dict(input=name, edit={"enableGrain":1})),
                  dict(name="koma_editor_state")])
    listing,*errors = run("--agent", calls=calls, status=1)
    assert listing["photos"] == [name]
    assert [err["error"]["code"] for err in errors] == (
        ["invalid_input"]*5+["invalid_output"]*4+["invalid_arguments","invalid_edit","invalid_arguments","invalid_call"])
    assert (output/"keep.jpg").read_bytes() == b"untouched"
    assert len(list(output.iterdir())) == 1
    print("PASS 9/28 tools, 6/10 essential, 5/12 catalog, prompts, isolation, validation")
    proc = subprocess.Popen([*command,"--mcp-http",source,output,"--port","0","--editor"],
                            stdout=subprocess.PIPE, encoding="utf-8")
    try:
        ready = json.loads(proc.stdout.readline())
        def post(call, auth=True, origin=None, **extra):
            headers = {"Content-Type":"application/json"}
            if auth:
                headers["Authorization"] = "Bearer "+ready["token"]
            if origin:
                headers["Origin"] = origin
            headers.update(extra)
            req = urllib.request.Request(ready["url"],json.dumps(call).encode(),headers)
            try:
                with urllib.request.build_opener(urllib.request.ProxyHandler({})).open(req,timeout=5) as res:
                    return res.status, json.load(res), res.headers
            except urllib.error.HTTPError as err:
                err.read()
                return err.code, None, None
        assert post(start,False)[0] == 401
        assert post(start,origin="http://localhost.invalid")[0] == 403
        # The rejection must arrive intact even when the request does not fit
        # into a single socket buffer on Windows.
        large = rpc(2, "ping", {"padding": "x" * 262144})
        assert post(large, False)[0] == 401
        assert post(large, origin="https://invalid.example")[0] == 403
        assert post(large, **{"Mcp-Session-Id": "expired"})[0] == 404
        assert post(large, **{"Content-Type": "text/plain"})[0] == 415
        assert post(rpc(2, "ping", {"padding": "x" * 1048576}))[0] == 413
        assert post(start)[2]["Mcp-Session-Id"]
        assert len(post(rpc(2,"tools/list"))[1]["result"]["tools"]) == 28
        print("PASS HTTP loopback, authentication, origin, sessions")
    finally:
        proc.terminate()
        proc.wait(timeout=10)


def packaged(stage, source, output):
    sys.path.insert(0, str(ROOT/"tests/windows"))
    from fixtures import png

    exe = stage/"Koma.exe"
    for dep in ["agent/SKILL.md","agent/koma_agent.py","runtime/python313.dll","runtime/pillow_heif","koma.cmd"]:
        assert (stage/dep).exists()
    subprocess.run([stage/"runtime/python.exe", "-I", "-B", "-X", "utf8", __file__, "--heic", stage],
                   check=True, timeout=30)
    with Koma(exe,source,output,images=True) as k:
        assert k.call("koma_describe")["maxColorSamples"] == 8
        try:
            k.preview("灰 阶.png")
        except KomaError as e:
            assert e.code == "decode_failed", e.code
        else:
            raise AssertionError("Corrupt input accepted")
        frames = ["相片 1.png", "相片 2.png"]
        for frame in frames:
            (source/frame).write_bytes(png(240, 180))
        ranked = k.cull(frames)
        assert ranked["evaluatedCount"] == 2
        assert {item["input"] for item in ranked["ranked"]} == set(frames)
        groups = k.cluster(frames)
        assert groups["clusterCount"] == 1 and groups["evaluatedCount"] == 2
        assert groups["clusters"][0]["bestPick"]["input"] in frames
        print("PASS native PNG decoding, culling and burst grouping")
    with Koma(stage,source,output,editor=True) as k:
        try:
            k.state()
        except KomaError as e:
            assert e.code == "editor_offline"
        else:
            raise AssertionError("Editor accessible before activation")
    result = subprocess.check_output([exe,"--cli","--json","stocks"],timeout=30)
    assert json.loads(result)["count"] == 35
    home = source.parent/"test home"
    # Capture real pipes. A GUI host can launch a successful child while
    # silently losing its output when the CLI delegates to another process.
    cli = [exe, "--cli"]
    folders = ["--input", source, "--output", output]
    cfg = subprocess.check_output([*cli, "mcp", "config", *folders], timeout=30)
    mode, configured_source, configured_output = json.loads(cfg)["mcpServers"]["koma"]["args"][:3]
    assert mode == "--mcp"
    # The runner may spell TEMP with an 8.3 alias. Koma resolves both paths
    # before writing them to the client configuration.
    for configured, expected in ((configured_source, source), (configured_output, output)):
        directory = Path(configured)
        assert directory.is_absolute() and directory.samefile(expected), (directory, expected)
    calls = [rpc(1, "initialize", {"protocolVersion":"2025-11-25"}), rpc(2, "tools/list")]
    reply = subprocess.check_output([*cli, "mcp", "serve", *folders], timeout=30,
                                    input="".join(json.dumps(c)+"\n" for c in calls).encode())
    init, listing = [json.loads(row)["result"] for row in reply.splitlines() if row]
    assert init["serverInfo"]["name"] == "koma" and len(listing["tools"]) == 28
    dry = subprocess.check_output([*cli, "agents", "install", "--client", "codex", "--home", home,
                                   *folders, "--dry-run"], timeout=30)
    assert b"codex" in dry.lower() and not home.exists()
    for _ in range(2):
        subprocess.run([stage/"runtime/python.exe","-I","-B","-X","utf8",stage/"agent/install_agent_integration.py",
                        "--home",home,"--client","all","--input",source,"--output",output],check=True,capture_output=True)
    toml = (home/".codex/config.toml").read_text(encoding="utf-8")
    assert toml.count("[mcp_servers.koma]") == 1 and json.dumps(str(exe), ensure_ascii=False) in toml
    assert (home/".koma/Start-Koma-Doubao-MCP.cmd").exists()
    status = subprocess.check_output([*cli, "agents", "status", "--home", home], timeout=30)
    assert "codex" in json.loads(status)["detected"]
    print("PASS CLI redirected MCP config, stdio, installer dry run and client status")
    print("PASS packaged SDK, CLI, native decode failure, editor disabled, isolated installer")


def heic_gain_maps(stage):
    """Exercise the shipped encoder and inspect the derived item without a GPU."""
    from io import BytesIO
    from struct import unpack_from
    from PIL import Image
    import pillow_heif
    sys.path.insert(0, str(stage/"agent"))
    from gainmap import boxes, heic

    for w, h in [(128,96), (129,96), (129,97)]:
        base = pillow_heif.from_bytes("RGB;16", (w,h), bytes(w*h*6))
        base.add_from_pillow(Image.new("L", (w,h), 128))
        stream = BytesIO()
        base.save(stream, bit_depth=10, quality=75)
        data = heic(stream.getvalue(), 1.5)
        assert pillow_heif.open_heif(BytesIO(data)).size == (w,h)
        meta = dict(boxes(dict(boxes(data))[b"meta"][4:]))
        tone, = [unpack_from(">H", v, 4)[0] for _, v in boxes(meta[b"iinf"][6:]) if v[8:12] == b"tmap"]
        props = dict(boxes(meta[b"iprp"]))
        entries = list(boxes(props[b"ipco"]))
        assoc, pos = props[b"ipma"], 8
        attrs = {}
        while pos < len(assoc):
            item, length = unpack_from(">HB", assoc, pos)
            pos += 3
            if item == tone:
                attrs = dict(entries[(i & 127)-1] for i in assoc[pos:pos+length])
            pos += length
        assert b"clap" not in attrs and unpack_from(">II", attrs[b"ispe"], 4) == (w,h)
    print("PASS HEIC gain map display dimensions on even and odd edges")


def analysis_results(stage):
    """Use both native applications with the same inputs and output contract."""
    from agent_systematic import make_test_images
    import base64
    import io
    from PIL import Image

    def diag(d):
        assert set(d["gamut"]["hueSectors"]) == set("red orange yellow green aqua blue purple magenta".split())
        for sector in d["gamut"]["hueSectors"].values():
            assert {"weight","hueDeg","chroma","luma"} <= sector.keys()
        assert all(len(d["rgbHistogram16"][k]) == 16 for k in "rgb")
        assert all({"detail","code","severity"} <= e.keys() for e in d["anomalies"])

    def grade(r):
        assert r["input"] == "hero.png"
        diag(r["beforeDiagnostics"])
        diag(r["afterDiagnostics"])
        for key, group in (("initial","before"),("remaining","after")):
            assert r[key+"Anomalies"] == r[group+"Diagnostics"]["anomalies"]
        assert r["resolvedAnomalies"] == [e for e in r["initialAnomalies"] if e not in r["remainingAnomalies"]]
        assert r["finalLoss"] <= r["initialLoss"]
        assert abs(r["improvement"] - (r["finalScore"]-r["initialScore"])) < .051
        assert r["iterations"] == len(r["trace"]) > 0
        for i, trial in enumerate(r["trace"], 1):
            assert trial["round"] == i and {"loss","score","p50","contrast"} <= trial.keys()
        assert abs(r["finalLoss"]-min([r["initialLoss"]]+[t["loss"] for t in r["trace"]])) < .0011

    def proof(result, size):
        with Image.open(io.BytesIO(base64.b64decode(result["jpegBase64"]))) as image:
            image.load()
            view = result["dualTrack"]
            assert size == image.size == (view["previewWidth"], view["previewHeight"])

    with tempfile.TemporaryDirectory(prefix="koma-parity-") as tmp:
        source, output = Path(tmp)/"source", Path(tmp)/"output"
        source.mkdir()
        output.mkdir()
        make_test_images(source)
        (source/"burst.png").write_bytes((source/"hero.png").read_bytes())
        Image.new("RGB",(120,96),(255,10,10)).save(source/"red.png")
        before = {p:p.read_bytes() for p in source.iterdir()}
        with Koma(stage,source,output,images=True) as k:
            codes = {e["code"] for e in k.preview("red.png")["diagnostics"]["anomalies"]}
            assert {"red_channel_clip","low_contrast_flat","soft_focus"} <= codes
            edit = {"recipeId":"portra400_documentary","userExposureEv":.65}
            preview = k.preview("hero.png", edit=edit, visual_mode="compare", max_edge=480)
            proof(preview,(480,192))
            assert {"p50Delta","contrastDelta","skinLumaDelta","outOfSrgbPctDelta",
                    "dynamicRangeStopsDelta","shadowCastDelta","midtoneCastDelta",
                    "highlightCastDelta","meanChromaDelta"} <= preview["deltaFromOriginal"].keys()
            proof(k.preview("hero.png",visual_mode="scopes"), (720,416))
            proof(k.preview("hero.png",visual_mode="crop",roi=[.25,.25,.6,.7]), (192,168))
            result = k.analyze("hero.png",reference="ref_warm.png",edit=edit)
            proof(result,(1600,612))
            assert result["dualTrack"]["visualMode"] == "reference_compare"
            target = result["diagnostics"]
            ref = result["referenceDiagnostics"]
            diag(target)
            diag(ref)
            assert "histogram16" not in ref
            delta = result["delta"]
            assert {"lumaDiff","contrastDiff","chromaRatio","shadowCastDelta","midtoneCastDelta",
                    "highlightCastDelta"} <= delta.keys()
            for key, metric in (("lumaDiff","p50"),("contrastDiff","contrast")):
                assert abs(delta[key]-(ref["tones"][metric]-target["tones"][metric])) < .0011
            for field, zone in (("shadow","shadows"),("midtone","midtones"),("highlight","highlights")):
                for ch in "ab":
                    expected = ref["zones"][zone][ch]-target["zones"][zone][ch]
                    assert abs(delta[field+"CastDelta"][ch]-expected) < .00011
            assert [p["id"] for p in result["proposals"]] == ["balanced","atmosphere","film_pure"]
            for p in result["proposals"]:
                assert p["refined"] and p["finalLoss"] <= p["initialLoss"]
                assert p["name"] and p["stockName"] and p["desc"] and "matchScore" in p
                assert len(p["edit"]["grading"]["hslHue"]) == 8
                k.preview("hero.png",edit=p["edit"])
            summary = result["summary"]
            assert summary["eligibleStocks"] == 35 and summary["closedLoop"]
            assert max(p["matchScore"] for p in result["proposals"]) == summary["bestMatchScore"]
            original = k.analyze("hero.png",reference="ref_warm.png")
            assert abs(delta["lumaDiff"]-original["delta"]["lumaDiff"]) > .01
            groups = k.cluster(["hero.png","burst.png","frame2.png"])
            assert groups["clusterCount"] == 2 and groups["distanceThreshold"] == .55
            assert [g["bestPick"] for g in groups["clusters"]] == groups["bestPicks"]
            for i, group in enumerate(groups["clusters"],1):
                assert group["clusterId"] == i and group["avgDistance"] == 0
                assert group["bestPick"] == group["members"][0]
                for j, row in enumerate(group["members"]):
                    assert row["isBestPick"] == (j==0) and row["distanceToBest"] == 0
                    assert {"exposureScore","overallScore","sharpnessScore","toneScore","recommendedRating",
                            "hasPortraitSkin","anomalies","focusVerdict","input"} <= row.keys()
            assert k.cluster(["burst.png"],distance_threshold=1.8)["distanceThreshold"] == 1.8
            lut = k.export_lut("mask.cube",edit=dict(edit,grading=dict(masks=[dict(kind=2,ev=1)])),size=17)
            assert lut["title"] == edit["recipeId"] and "Omitted 1 local mask" in lut["warnings"][0]
            result = k.call("koma_export",input="hero.png",output="image.heif",edit=edit)
            assert result["format"] == "heic" and (output/result["output"]).is_file()
            grade(k.auto_grade("hero.png",intent="natural",recipe_id="portra400_documentary"))
        with Koma(stage,source,output) as k:
            for intent in ("natural","editorial_film","airy_jp","cinematic_night","vivid_slide","silver_bw"):
                result = k.auto_grade("hero.png",intent=intent)
                assert result["intent"] == intent and "jpegBase64" not in result
                grade(result)
                assert result["meanLuma"] == result["afterDiagnostics"]["tones"]["p50"]
                k.preview("hero.png",edit=result["edit"])
        assert all(path.read_bytes()==data for path,data in before.items())
    print("PASS analysis values, editable proposals, six grade intents, diagnostics, burst scores, proof sizes and LUT warnings")


def burst_limits(stage):
    """Hit the real folder limits and make sure defocus cannot split a burst."""
    from PIL import Image, ImageDraw, ImageEnhance, ImageFilter

    with tempfile.TemporaryDirectory() as tmp:
        src, dst = Path(tmp)/"in", Path(tmp)/"out"
        src.mkdir()
        dst.mkdir()
        bursts = []
        for i in range(12):
            image = Image.new("RGB", (288,192), (28+i*13,42+12*(i%3),100-i*5))
            draw = ImageDraw.Draw(image)
            for n in range(10):
                x, y = (i*49+n*(16+3*i))%225, (i*13+n*47)%145
                color = (230-12*n,122+8*i,70+14*n)
                box = (x,y,x+36+(i*17+n)%27,y+22+n*3)
                if i%3 == 0:
                    draw.ellipse(box, color, outline=(207,225,190), width=2)
                elif i%3 == 1:
                    draw.rectangle(box, color, outline=(188,182,200), width=2)
                else:
                    draw.polygon([(x,y+36),(x+30,y),(x+58,y+41)], color, outline=(252,171,98), width=2)
            draw.line([0,(71*i)%192,288,191-(61*i)%192], (245,234,227), width=3+i%6)
            versions = [image, image.copy(), ImageEnhance.Brightness(image).enhance(1.04),
                        ImageEnhance.Brightness(image).enhance(.96), image.filter(ImageFilter.GaussianBlur(.6))]
            names = [f"b{i:02d}_{v}.png" for v in range(len(versions))]
            for version, name in zip(versions, names):
                version.save(src/name)
            bursts.append(set(names))
        names = sorted(set.union(*bursts))
        for i in range(44):
            image.save(src/f"extra{i:02d}.png")
        with Koma(stage,src,dst) as k:
            first = k.call("koma_list_photos")
            last = k.call("koma_list_photos", offset=first["nextOffset"])
            assert len(first["photos"]) == 100 and len(last["photos"]) == 4
            assert set(first["photos"]+last["photos"]) == {p.name for p in src.iterdir()}
            assert k.cull(names[:50])["evaluatedCount"] == 50
            result = k.cluster(names)
            assert result["evaluatedCount"] == 60 and result["clusterCount"] > 1
            assert len(result["bestPicks"]) == result["clusterCount"]
            groups = [{p["input"] for p in group["members"]} for group in result["clusters"]]
            assert sorted(n for group in groups for n in group) == names
            for burst in bursts:
                assert any(burst <= group for group in groups), burst
            for call, invalid in ((k.cull, names[:51]), (k.cluster, names+["extra00.png"])):
                try:
                    call(invalid)
                except KomaError as error:
                    assert error.code == "invalid_arguments"
                else:
                    raise AssertionError("Accepted a batch larger than the declared maximum")
    print("PASS pagination 100+4, 50 ratings, 60 burst photos, exposure and mild blur, reject 51/61")


def metadata_exports(stage):
    """Check shooting tags, resized dimensions and GPS policy across containers."""
    from PIL import Image
    from PIL.TiffImagePlugin import IFDRational as Fraction

    formats = ["jpg", "png", "tif"]
    if sys.platform == "win32":
        from pillow_heif import register_heif_opener
        register_heif_opener()
        formats.append("heic")
    with tempfile.TemporaryDirectory() as tmp:
        source, output = Path(tmp)/"in", Path(tmp)/"out"
        source.mkdir()
        output.mkdir()
        tags = Image.Exif()
        tags[271], tags[272], tags[274] = "SONY", "ILCE-7M4", 1
        tags[34665] = {42036:"FE 35mm F1.4 GM", 34855:400, 33434:Fraction(1,125),
                       36867:"2025:05:04 12:34:56", 40962:320, 40963:234}
        tags[34853] = {1:"N", 2:(Fraction(39),Fraction(12),Fraction(12)),
                       3:"E", 4:(Fraction(116),Fraction(2),Fraction(2))}
        image = Image.linear_gradient("L").resize((320,234)).convert("RGB")
        for suffix in ("jpg", "png", "tif"):
            image.save(source/("input."+suffix), exif=tags.tobytes())
        count = 0
        with Koma(stage,source,output) as k:
            for path in sorted(source.iterdir()):
                original = path.read_bytes()
                for suffix in formats:
                    for policy in ({}, {"stripGPS":False}, {"keepMetadata":False}):
                        r = k.call("koma_export", input=path.name, output=f"{count}.{suffix}",
                                   exportOptions=dict(longEdge=240, colorSpace="displayP3", **policy))
                        with Image.open(output/r["output"]) as im:
                            ex = im.getexif()
                            capture = ex.get_ifd(34665)
                            assert im.size == (240,176) and im.info["icc_profile"]
                            assert ex.get(274,1) == 1
                            if suffix == "tif":
                                assert set(im.tag_v2[258]) == {16}
                            if policy.get("keepMetadata",True):
                                assert ex[272] == "ILCE-7M4" and ex[305].startswith("Koma ")
                                assert capture[42036] == "FE 35mm F1.4 GM" and capture[34855] == 400
                                assert (capture[40962], capture[40963]) == im.size
                            else:
                                assert 272 not in ex and 42036 not in capture and 34855 not in capture
                            if policy.get("stripGPS",True):
                                assert 34853 not in ex
                            else:
                                gps = ex.get_ifd(34853)
                                assert gps[2] == (39,12,12) and gps[4] == (116,2,2)
                        count += 1
                assert path.read_bytes() == original
    print("PASS", count, "cross-format metadata, dimensions, GPS opt-in and opt-out cases")


def exports(stage):
    from PIL import Image
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        src, dst = root/"input", root/"output"
        src.mkdir()
        dst.mkdir()
        Image.linear_gradient("L").convert("RGB").save(src/"gradient.png")
        with Koma(stage,src,dst) as k:
            for fmt, bits in (("jpg",8),("heic",10),("png",8),("tif",16)):
                hdr = fmt in ("jpg","heic")
                path = dst/("显影."+fmt)
                result = k.call("koma_export", input="gradient.png", output=path.name,
                                exportOptions=dict(colorSpace="displayP3", hdrGainMap=hdr))
                assert result["bitsPerChannel"] == bits and path.is_file()
                if hdr:
                    assert result["hdrGainMap"] and result["hdrHeadroomStops"] > 1
                    assert (b"MPF" if fmt=="jpg" else b"tmap") in path.read_bytes()
                if fmt != "heic":
                    with Image.open(path) as photo:
                        photo.load()
                        assert photo.info["icc_profile"] and photo.size == (256,256)
                        if bits == 16:
                            assert set(photo.tag_v2[258]) == {16}
            first = (dst/"显影.jpg").read_bytes()
            assert k.call("koma_export", input="gradient.png", output="显影.jpg")["output"] != "显影.jpg"
            assert first == (dst/"显影.jpg").read_bytes()
            k.export_lut("look.cube", edit={"recipeId":"portra400_documentary"}, size=17)
            assert "LUT_3D_SIZE 17" in (dst/"look.cube").read_text()
    print("PASS JPEG/HEIC gain maps, PNG, 16-bit TIFF, ICC, unique names, LUT")


if __name__ == "__main__":
    if sys.argv[1:2] == ["--heic"]:
        heic_gain_maps(Path(sys.argv[2]).resolve())
        raise SystemExit(0)
    if sys.argv[1:2] == ["--protocol"]:
        # Portable runner cannot use the Win32 DLL. Any unexpected native call fails.
        import server
        server.ROOT = ROOT/"assets"
        server.native_api = lambda: None
        raise SystemExit(main(sys.argv[2:]))
    if len(sys.argv)>2 and sys.argv[2] in ("--gpu", "--parity"):
        sys.path.insert(0, str(ROOT/"tests/macos"))
        stage = Path(sys.argv[1]).resolve()
        analysis_results(stage)
        metadata_exports(stage)
        burst_limits(stage)
        if sys.argv[2]=="--parity":
            raise SystemExit(0)
        import agent_systematic, i18n_perf_ai_v2, v12_optics_ai_assistant
        exports(stage)
        agent_systematic.verify_headless(stage)
        i18n_perf_ai_v2.verify_dual_track_and_cull_headless(stage)
        v12_optics_ai_assistant.verify_headless_ai_assistant(stage)
    with tempfile.TemporaryDirectory() as tmp:
        source, output = Path(tmp)/"输入", Path(tmp)/"输出"
        source.mkdir()
        output.mkdir()
        if len(sys.argv)>1:
            stage = Path(sys.argv[1]).resolve()
            check([stage/"Koma.exe"], source, output)
            packaged(stage,source,output)
        else:
            check([sys.executable,"-B",__file__,"--protocol"],source,output)
