"""Validated Agent calls. Paths, raster masks and editor snapshots stay on the host."""
import base64
import ctypes
import io
import json
import math
import os
from pathlib import Path
import re
import statistics
import tempfile

from photo_metadata import capture_metadata, embed_metadata, export_metadata, write_tiff

RAW = set("dng arw nef nrw raf rw2 cr2 cr3 crw orf pef srw 3fr iiq rwl erf mef mos srf sr2 x3f mrw raw".split())
PHOTOS = RAW | set("jpg jpeg png tif tiff bmp heic heif webp".split())
EXPORTS = set("jpg jpeg png tif tiff heic heif".split())
SPACES = ["sRGB", "displayP3", "adobeRGB", "proPhotoRGB", "rec2020"]


class Failure(Exception):
    def __init__(self, code, message):
        self.code = code
        super().__init__(message)


def ext(name):
    return Path(name).suffix[1:].lower()


def filename(name, formats):
    return (bool(name) and not name.startswith(".") and len(name.encode()) <= 255
            and not re.search(r'[\x00-\x1f<>:"/\\|?*]', name)
            and not re.match(r"(?i)^(con|prn|aux|nul|com[0-9¹²³]|lpt[0-9¹²³]) *\.", name)
            and ext(name) in formats)


def expand_mask(m):
    k = int(m["kind"])
    d = dict(name=["画笔", "线性", "径向", "亮度", "颜色", "主体", "天空"][k],
             enabled=True, inverse=False, opacity=1, feather=.65, x=.5, y=.5, u=.27, v=.34,
             low=.55, high=1, red=.8, green=.4, blue=.18, tolerance=.12, strokes=[],
             ev=0, contrast=0, highlights=0, shadows=0, temp=0, tint=0, saturation=0)
    if k == 1:
        d.update(y=.18, u=.5, v=.72, feather=1)
    if k >= 5:
        d["feather"] = 0
    d.update(m)
    if ((k == 1 and (d["x"], d["y"]) == (d["u"], d["v"])) or
            (k == 2 and not d["u"] * d["v"]) or (k == 3 and d["low"] > d["high"])):
        raise Failure("mask_failed", "Invalid mask geometry")
    return d


def sample(image, region, source):
    w, h = image.size
    cx, cy = region["x"]*w-.5, region["y"]*h-.5
    radius = max(1, min(w, h)*region.get("radius", .02))
    pix = image.load()
    values = [pix[x, y] for y in range(max(0, math.ceil(cy-radius)), min(h, int(cy+radius)+1))
              for x in range(max(0, math.ceil(cx-radius)), min(w, int(cx+radius)+1))
              if (x-cx)**2+(y-cy)**2 <= radius**2]
    return dict(pixels=len(values), medianSRGB=list(map(statistics.median, zip(*values))), sourceXY=source)


def proof(image, other, mode, args, result):
    from PIL import Image, ImageDraw, ImageFont

    def pixels(x):
        return max(1, int(x+.5))

    edge = args.get("maxEdge", 1600)
    if other is not None:
        pair = (other, image)
        labels = ("TARGET", "REFERENCE") if mode == "reference_compare" else ("ORIGINAL", "GRADED")
        available = edge-32 if edge > 96 else 1200
        height = max(160, min(960, *(available//2 * p.height/p.width for p in pair)))
        widths = [pixels(height*p.width/p.height) for p in pair]
        if sum(widths) > available:
            scale = available/sum(widths)
            widths = [pixels(w*scale) for w in widths]
            height = max(120, height*scale)
        height = pixels(height)
        image = Image.new("RGB", (sum(widths)+32, height+24), "#101114")
        draw = ImageDraw.Draw(image)
        font = ImageFont.load_default(size=12)
        x = 12
        for frame, w, label in zip(pair, widths, labels):
            image.paste(frame.resize((w, height), Image.Resampling.LANCZOS), (x, 12))
            length = pixels(draw.textlength(label, font=font))
            if length+28 <= w:
                draw.rounded_rectangle((x+10,22,x+28+length,46), radius=11, fill="#131519", outline="#56595e")
                draw.text((x+19,34), label, font=font, anchor="lm", fill="#f6f6f7")
            x += w+8
    else:
        if mode == "crop":
            x, y, w, h = args.get("roi", [.25, .25, .5, .5])
            x, y = min(x, .95), min(y, .95)
            left, top = int(x*image.width), int(y*image.height)
            width = max(16, int(max(.05, min(w, 1-x))*image.width))
            height = max(16, int(max(.05, min(h, 1-y))*image.height))
            image = image.crop((left, top, min(image.width, left+width), min(image.height, top+height)))
        if max(image.size) > edge:
            scale = edge/max(image.size)
            image = image.resize(tuple(pixels(v*scale) for v in image.size), Image.Resampling.LANCZOS)
        if mode == "scopes":
            d = result["diagnostics"]
            w, h = max(720, image.width), image.height
            canvas = Image.new("RGB", (w, h+176), "#141619")
            canvas.paste(image, ((w-image.width)//2, 0))
            image = canvas
            draw = ImageDraw.Draw(image)
            draw.line((0,h,w,h), fill="#45474a")
            col = (w-64)/3
            top, bottom = h+28, h+162
            for i, label in enumerate(("RGB HISTOGRAM", "TONE & RGB CURVES", "GAMUT & SCOPES")):
                left = 16+i*(col+16)
                draw.text((left,h+8), label, fill="#ccd0d4")
                draw.rectangle((left,top,left+col,bottom), fill="#202328", outline="#393c41")
            mid = 32+col
            draw.line((mid,bottom,mid+col,top),fill="#5a5e67")
            peak = max(.001, *(max(v) for v in d["rgbHistogram16"].values()))
            for k, color in zip("rgb", ("#f25757", "#52e07a", "#5c9efa")):
                bins = d["rgbHistogram16"][k]
                draw.line([(16+(i+.5)*col/16, bottom-4-v*126/peak) for i,v in enumerate(bins)], color, 2)
                curve = d["rgbCurves"][k]
                draw.line([(mid+q*col/100, bottom-curve[f"p{q:02}"]*134) for q in (5,25,50,75,95)], color, 2)
            draw.line([(mid+q*col/100, bottom-d["toneCurve"][f"p{q:02}"]*134)
                       for q in range(0,101,10)], "#e2e5e8", 2)
            t, g, cast = d["tones"], d["gamut"], d["zones"]["midtones"]
            summary = [
                "P50: %.2f  Con: %.2f  DR: %.1f EV" % (t["p50"], t["contrast"], t["dynamicRangeStops"]),
                "Clip Shd: %.1f%%  Hi: %.1f%%" % (result["shadowClipPct"], result["highlightClipPct"]),
                "Out-sRGB: %.1f%%  Out-P3: %.1f%%" % (g["outOfSrgbPct"],g["outOfP3Pct"]),
                "Mid OkLab: a=%+.3f  b=%+.3f" % (cast["a"], cast["b"]),
                "Sharp: %.0f  Skin L: %.2f" % (d["quality"]["sharpnessScore"], d["skin"]["meanLuma"])]
            draw.multiline_text((56+2*col,top+12), "\n".join(summary), fill="#cad3dd", spacing=12)
    out = io.BytesIO()
    image.save(out, "JPEG", quality=92 if mode=="reference_compare" else 95)
    return out.getvalue(), image.size


class Darkroom:
    version = "1.3.2"

    def __init__(self, root, opts, native, vision_guidance):
        self.o, self.native = opts, native
        self.vision_guidance = vision_guidance
        self.dirs = {d: d.stat() for d in (opts.source, opts.output)}
        self.profiles, self.calibrations, self.aliases = {}, {}, {}
        manifest = json.loads((root/"recipes/v1/manifest.json").read_text(encoding="utf-8"))
        for row in manifest["recipes"]:
            rid = row["recipe_id"]
            self.profiles[rid] = dict(name=row["display_name_en"], mood=row["short_mood_zh"],
                                      baseRecipeId=rid, colorScan=not any(row[k] for k in ("is_bw", "is_positive", "cinema_print")))
            cal = self.calibrations[rid] = row.get("default_calibration", "original")
            self.aliases[row.get("variants", {}).get(cal, rid)] = rid

    def describe(self):
        o = self.o
        v, e = o.include_images, o.editor
        caps = dict(diagnostics=True, dualTrack=True, dataTrack=True, visualTrack=v, referenceMatch=True,
                    culling=True, prompts=True, toolAnnotations=True, httpTransport=True, hdrGainMap=True,
                    visualModes=["current", "compare", "crop", "scopes"], presets=e, batchSync=e, metadata=e,
                    exif=e, variants=e, batchExport=e, clusterBackend="hog_oklab", exportColorSpaces=SPACES)
        return dict(ok=True, appName="Koma", appVersion=self.version, build="1.3.2.0", apiVersion=1,
                    renderVersion=9, profiles=self.profiles, includeImages=v, editor=e, previewEdit=e,
                    toolset=o.toolset, maxColorSamples=8 if v else 0, inputDir=str(o.source), outputDir=str(o.output),
                    transport={"--mcp": "stdio", "--mcp-http": "streamable-http"}.get(o.mode, "cli"),
                    capabilities=caps, agentMode="dual_track_vision" if v else "data_only_degraded",
                    visionGuidance=self.vision_guidance)

    def check(self, folder, code):
        try:
            if os.path.samestat(folder.stat(), self.dirs[folder]):
                return
        except OSError:
            pass
        raise Failure(code, "Configured folder changed. Reconnect Koma.")

    def source(self, name):
        self.check(self.o.source, "input_unavailable")
        p = self.o.source/name
        if filename(name, PHOTOS) and p.is_file() and not p.is_symlink() and not getattr(p.lstat(), "st_file_attributes", 0) & 1024:
            return str(p)
        raise Failure("invalid_input", "Expected a regular photo directly inside the input folder.")

    def photos(self):
        self.check(self.o.source, "input_unavailable")
        for f in sorted(self.o.source.iterdir(), key=lambda f: f.name):
            try:
                self.source(f.name)
                yield f.name
            except Failure as err:
                if err.code != "invalid_input":
                    raise

    def destination(self, name, formats):
        self.check(self.o.output, "output_unavailable")
        if not filename(name, formats):
            raise Failure("invalid_output", "Expected a new filename with a supported extension.")
        path = self.o.output/name
        for n in range(1, 10001):
            candidate = path if n == 1 else path.with_name(f"{path.stem} ({n}){path.suffix}")
            if not os.path.lexists(candidate):
                return candidate
        raise Failure("output_unavailable", "No free filename")

    def profile(self, edit, live):
        rid = edit.get("recipeId")
        if rid is not None:
            rid = self.aliases.get(rid, rid)
            if rid not in self.profiles:
                raise Failure("invalid_edit", "Unknown recipeId")
            edit["recipeId"] = rid
        elif not live and edit.keys()-{"grading", "corrections"}:
            raise Failure("invalid_edit", "Film settings require recipeId")
        head = edit.get("scannerHead", "stock")
        if not live and head != "stock" and (not self.profiles[rid]["colorScan"] or edit.get("outputMode")
                                              or (head == "portraScan1" and rid != "portra400_documentary")):
            raise Failure("invalid_edit", "Scanner unavailable")
        if not re.fullmatch("#[0-9a-fA-F]{6}", edit.get("mount", {}).get("color", "#000000")):
            raise Failure("invalid_edit", "Invalid mount color")
        for k, v in edit.get("grading", {}).items():
            if k.startswith("curve") and (v[0][0] != 0 or v[-1][0] != 1 or any(b[0]-a[0]<.0001 for a,b in zip(v,v[1:]))):
                raise Failure("invalid_edit", "Curve x coordinates must increase from 0 to 1")
            if k.startswith("wheel") and math.hypot(*v[:2]) > 1.000001:
                raise Failure("invalid_edit", "Wheel saturation exceeds 1")
        if len(edit.get("rawGray", [])) not in (0, 3):
            raise Failure("invalid_edit", "Expected three RAW gray values")
        crop = edit.get("corrections", {}).get("crop")
        if crop and (crop[2] <= 0 or crop[3] <= 0 or crop[0]+crop[2]>1.000001 or crop[1]+crop[3]>1.000001):
            raise Failure("invalid_edit", "Invalid crop")
        if rid:
            return dict(self.profiles[rid], stockCalibration=self.calibrations[rid])

    def document(self, edit):
        profile = self.profile(edit, False)
        return dict(edit, recipeId=edit.get("recipeId", "gold200_vintage"), filmDisabled=not profile,
                    stockCalibration=profile["stockCalibration"] if profile else "original", renderVersion=9)

    def masks(self, a, path, live):
        grade = a.get("edit", {}).get("grading", {})
        masks = [a["mask"]] if "mask" in a else grade.get("masks", [])
        if not masks:
            return
        if sum(len(s["points"]) for m in masks for s in m.get("strokes", [])) > 16000:
            raise Failure("mask_failed", "Too many brush points")
        expanded = [expand_mask(m) for m in masks]
        cached = {}
        for mask in expanded:
            k = mask["kind"]
            if k < 5:
                continue
            if live and not path:
                state = self.native("editor", name="koma_editor_state", args={}, needPath=True)
                if state["revision"] != a["revision"]:
                    raise Failure("stale_revision", "Photo changed")
                path = state.get("path")
            if k not in cached:
                cached[k] = self.native("mask", path=path, kind=k).get("raster") if path else None
            if not cached[k]:
                raise Failure("mask_failed", "No matching region or selection models unavailable.")
            mask["raster"] = cached[k]
        if "mask" in a:
            a["mask"] = expanded[0]
        else:
            grade["masks"] = expanded

    def render(self, path, edit, args, pixels):
        ref = self.source(args["reference"]) if args.get("reference") else None
        result = self.native("render", path=path, edit=edit, args=args, pixels=pixels, reference=ref)
        image = None
        ptr = result.pop("_pixels", None)
        if ptr:
            from PIL import Image
            size = result["width"], result["height"]
            image = Image.frombytes("RGBA", size, ctypes.string_at(ptr, math.prod(size)*4)).convert("RGB")
        coords = result.pop("_source", [])
        if coords:
            result["samples"] = [sample(image, p, xy) for p, xy in zip(args["samples"], coords)]
        return result, image

    def preview(self, path, edit, args, target):
        mode = args.get("visualMode", "current")
        visual = bool(self.o.include_images or target)
        result, image = self.render(path, edit, args, visual)
        other = None
        if args.get("reference"):
            for item in result["proposals"]:
                public_edit(item["edit"])
            result["reference"] = args["reference"]
            if visual:
                ref = self.source(args["reference"])
                _, reference = self.render(ref, self.document({}), {}, True)
                image, other = reference, image
                mode = "reference_compare"
        elif visual and mode == "compare":
            base = self.document({"corrections":edit["corrections"]} if "corrections" in edit else {})
            _, other = self.render(path, base, {}, True)
        size = result["width"], result["height"]
        if visual:
            jpeg, size = proof(image, other, mode, args, result)
            if self.o.include_images:
                result["jpegBase64"] = base64.b64encode(jpeg).decode()
            if target:
                self.check(self.o.output, "output_unavailable")
                with target.open("xb") as f:
                    f.write(jpeg)
                result["output"] = target.name
        result["dualTrack"] = dict(dataTrack=True, visualTrack=visual, visualMode=mode, previewWidth=size[0], previewHeight=size[1])
        return result

    def export(self, path, edit, target, opts, default=False):
        fmt = {"jpeg":"jpg", "tif":"tiff16", "tiff":"tiff16", "heif":"heic"}.get(ext(target), ext(target))
        space = opts.get("colorSpace", "sRGB")
        if opts.get("hdrGainMap") and fmt not in ("heic","jpg"):
            raise Failure("unsupported_format", "HDR gain maps require HEIC or JPEG.")
        self.check(self.o.output, "output_unavailable")
        with tempfile.TemporaryDirectory(dir=self.o.output) as tmp:
            stage = Path(tmp)/("base.png" if fmt == "heic" else "base"+target.suffix)
            result = self.native("export", path=path, edit=edit, destination=str(stage),
                                 args=dict(opts, space=SPACES.index(space), heic=fmt=="heic"))
            from PIL import Image
            gain = None
            if "_gain" in result:
                import gainmap
                ptr,w,h,stops = result.pop("_gain")
                gain = Image.frombytes("L", (w,h), ctypes.string_at(ptr,w*h))
            size = result["width"], result["height"]
            tags, exif = {}, b""
            if opts.get("keepMetadata", True):
                tags, exif = export_metadata(path, size, opts.get("stripGPS", True), result, self.version)
            if "_icc" in result:
                icc = bytes(result.pop("_icc"))
                source = stage
                stage = Path(tmp)/("encoded."+target.suffix[1:])
                if fmt == "heic":
                    from pillow_heif import from_bytes
                    rgb = from_bytes("RGB;16", size, source.read_bytes())
                    if gain is not None:
                        rgb.add_from_pillow(gain)
                    rgb.save(str(stage), quality=opts.get("jpegQuality",95), bit_depth=10,
                             icc_profile=icc, exif=exif or None)
                elif fmt == "tiff16":
                    write_tiff(source, stage, size, icc, tags)
                else:
                    Image.frombytes("RGB", size, source.read_bytes()).save(stage, quality=opts.get("jpegQuality",95),
                                                                          icc_profile=icc, exif=exif)
            elif exif:
                source = stage
                stage = Path(tmp)/"metadata.bin"
                embed_metadata(source, stage, fmt, exif)
            if gain is not None:
                base = stage.read_bytes()
                encoded = gainmap.heic(base,stops) if fmt=="heic" else gainmap.jpeg(base,gain,stops)
                stage = Path(tmp)/"gainmap.bin"
                stage.write_bytes(encoded)
                result.update(hdrGainMap=True, hdrHeadroomStops=stops)
            self.check(self.o.output, "output_unavailable")
            if os.name == "nt":
                stage.rename(target)  # Windows MoveFile fails on collision.
            else:
                os.link(stage, target)
        result.update(output=target.name, outputPath=str(target), format=fmt, colorSpace=space,
                      usedDefaultEdit=default, appliedRecipe="none" if edit.get("filmDisabled") else edit.get("recipeId"))
        if default:
            result["warning"] = "UNGRADED original. Pass the complete edit to export a graded image."
        return result

    def rank(self, rows, a, cluster, live):
        result = self.native("rank", rows=rows, args=a, cluster=cluster, live=live)
        if live:
            items = result["bestPicks" if cluster else "ranked"]
            apply = bool(items and a.get("applyBestPickRatings" if cluster else "applyRatings"))
            if apply:
                # Group identical updates. A cutoff also clears stale favorites
                # below the requested minimum. Without a cutoff keep them intact.
                batches = {}
                for item in items:
                    rating = a.get("bestPickRating", 4) if cluster else item["recommendedRating"]
                    batches.setdefault(rating, []).append(item["photoId"])
                for rating, ids in batches.items():
                    patch = dict(action="update", photoIds=ids, revision=a["revision"], rating=rating)
                    if cluster and a.get("favoriteBestPicks"):
                        patch["favorite"] = True
                    elif not cluster and a.get("minStarToFavorite"):
                        patch["favorite"] = rating >= a["minStarToFavorite"]
                    self.native("editor", name="koma_editor_meta", args=patch)
                if cluster:
                    result["ratedBestPickCount"] = len(items)
            result["appliedBestPickRatings" if cluster else "appliedRatings"] = apply
        return result

    def run(self, name, a):
        if name == "koma_describe":
            return self.describe()
        if name == "koma_list_photos":
            names, start = list(self.photos()), int(a.get("offset", 0))
            return dict(ok=True, photos=names[start:start+100], **({"nextOffset":start+100} if start+100<len(names) else {}))
        live = name.startswith("koma_editor_")
        op = name.removeprefix("koma_editor_" if live else "koma_")
        opts = a.get("exportOptions", {})
        if sum(k in opts for k in ("percent", "longEdge", "shortEdge"))+bool({"width","height"} & opts.keys()) > 1:
            raise Failure("invalid_arguments", "Choose one sizing mode")
        if op == "mask":
            required = dict(add={"mask"}, update={"index","changes"}, remove={"index"}, move={"index","to"})
            if a.keys()-{"revision","action"} != required[a["action"]]:
                raise Failure("invalid_arguments", "Wrong fields for mask operation")
        if op == "meta":
            if (a["action"] == "createAlbum" and not a.get("albumName","").strip() or
                a["action"] == "update" and not (a.get("photoIds") and a.keys() & {"rating","colorTag","favorite"}) or
                a["action"] in ("addToAlbum","removeFromAlbum") and not (a.get("photoIds") and a.get("albumId"))):
                raise Failure("invalid_arguments", "Missing metadata arguments")
        if op == "auto_grade" and a.get("recipeId") and a["recipeId"] not in self.profiles:
            raise Failure("invalid_edit", "Unknown recipeId")
        formats = EXPORTS if op=="export" else {"cube"} if op=="export_lut" else {"jpg","jpeg"}
        target = self.destination(a["output"], formats) if "output" in a else None
        path = self.source(a["input"]) if "input" in a else None
        if "reference" in a:
            self.source(a["reference"])
        if op in ("cull","cluster") and not live:
            names = a.get("inputs") or list(self.photos())[:60 if op=="cluster" else 50]
            rows = [dict(photoId=f, filename=f, path=self.source(f)) for f in names]
            return dict(self.rank(rows,a,op=="cluster",False),ok=True)
        edit = a.get("edit", {})
        profile = self.profile(edit, live)
        if not live and edit.get("rawGray") and path and ext(path) not in RAW:
            raise Failure("invalid_edit", "Gray card requires a RAW photo")
        if op != "export_lut":
            self.masks(a,path,live)
        r = {"ok":True}
        if live:
            reply = self.native("editor", name=name, args=a, profile=profile)
            path = reply.pop("path", None)
            if op == "exif":
                return dict(reply, **self.native("exif", path=path, args=capture_metadata(path)))
            if op in ("cluster","cull"):
                reply.update(self.rank(reply.pop("rows"), a, op=="cluster", True))
                return reply
            if op == "batch_export":
                items, failed = [], []
                fmt = a.get("format","jpg")
                for row in reply.pop("rows"):
                    src, doc = row.pop("path"), row.pop("edit")
                    tag = re.sub(r'[\s/\\:*?"<>|]', "_", row.get("variantName",""))
                    stem = a.get("prefix","")+Path(src).stem+("_"+tag if tag else "")+a.get("suffix","")
                    try:
                        dst = self.destination(stem+"."+("tif" if fmt=="tiff16" else fmt), EXPORTS)
                        rendered = self.export(src,doc,dst,opts)
                        for key in ("usedDefaultEdit", "appliedRecipe"):
                            rendered.pop(key, None)
                        items.append(dict(row, **rendered))
                    except Exception as exc:
                        failed.append(dict(row, error=str(exc)))
                return dict(ok=True, revision=reply["revision"], items=items, failed=failed,
                            exportedCount=len(items), failedCount=len(failed))
            if op not in ("preview","export","export_lut","auto_grade"):
                return reply
            doc = reply.pop("snapshot", None)
            if op=="preview" and ("edit" in a or a.get("resetGrading")):
                r.update(previewOnly=True, revision=reply["revision"])
        else:
            doc = self.document(edit)
        if op == "export_lut":
            title = a.get("title") or doc.get("filmCode") or (doc.get("recipeId") if not doc.get("filmDisabled") else None) or "Koma Look"
            a["title"] = re.sub(r'[\x00-\x1f"]', '_', title)
            masks = doc.get("grading",{}).get("masks", [])
            if masks:
                doc = dict(doc, grading=dict(doc["grading"], masks=[]))
                r["warnings"] = [f"Omitted {len(masks)} local mask(s): 3D .cube LUTs can only bake global film and color transforms."]
            r.update(self.native("lut", edit=doc, destination=str(target), args=a))
            r.update(output=target.name, outputPath=str(target), size=a.get("size",33), title=a.get("title","Koma"),
                     colorSpace=a.get("colorSpace","sRGB"))
        elif op == "export":
            r.update(self.export(path,doc,target,opts,not live and not edit))
        else:
            if op == "auto_grade":
                r.update(self.native("auto", path=path, args=a))
                graded = public_edit(r["edit"])
                doc = self.document(graded)
                a.setdefault("visualMode","compare")
                if live:
                    r.update(reply, applied=False)
                    if a.get("apply",True) or a.get("propose"):
                        change = self.native("editor", name="koma_editor_apply", profile=self.profile(graded,True),
                            args=dict(edit=graded, revision=a["revision"], mode="propose" if a.get("propose") else "commit",
                                      proposalTitle=f"AI 基线 · {r['stockName']}",
                                      proposalSummary=f"{r['intentLabel']} · {r['iterations']} 轮 GPU 闭环收敛"))
                        r.update(change, applied=not change.get("proposed",False))
                else:
                    r["input"] = a["input"]
                if self.o.include_images or target:
                    preview = self.preview(path,doc,a,target)
                    fields = ("dualTrack", "jpegBase64", "output")
                    if not live:
                        fields += ("meanLuma", "highlightClipPct", "shadowClipPct")
                    for key in fields:
                        if key in preview:
                            r[key] = preview[key]
                elif not live:
                    diag = r["afterDiagnostics"]
                    clip = diag["gamut"]["channelClipPct"]
                    r.update(meanLuma=diag["tones"]["p50"], highlightClipPct=max(clip[k+"High"] for k in "rgb"),
                             shadowClipPct=round(sum(clip[k+"Low"] for k in "rgb")/3, 3))
            else:
                r.update(self.preview(path,doc,a,target))
                if op == "analyze":
                    r["input"] = a["input"]
        return r


def public_edit(edit):
    for key in ("renderVersion","stockCalibration","filmDisabled"):
        edit.pop(key,None)
    return edit
