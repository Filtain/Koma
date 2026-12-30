"""Shoot information for Agent EXIF queries and color-managed Windows exports."""
from pathlib import Path
import io
import math
import re
import shutil
import struct
import zlib

# An output has its own orientation, dimensions, pixel offsets and profile.
# Never copy a source thumbnail, MakerNote, color space or opaque directory.
_TIFF = (269, 270, 271, 272, 306, 315, 33432)
_EXIF = (33434, 33437, 34850, 34852, 34855, 34864, 34865, 34866, 34867,
         36864, 36867, 36868, 36880, 36881, 36882, 37377, 37378, 37379, 37380,
         37381, 37382, 37383, 37384, 37385, 37386, 37520, 37521, 37522,
         41486, 41487, 41488, 41495, 41985, 41986, 41987, 41988, 41989,
         41990, 41991, 41992, 41993, 41994, 41996, 42034, 42035, 42036)


def open_source(path):
    from PIL import Image
    if Path(path).suffix.lower() in (".heic", ".heif"):
        from pillow_heif import register_heif_opener
        register_heif_opener()
    return Image.open(path)


def export_metadata(path, size, strip_gps, result, version):
    """Build fresh directories, including nested EXIF data on PNG and RAW sources."""
    from fractions import Fraction
    from PIL import Image
    from PIL.TiffImagePlugin import IFDRational

    native = result.pop("_capture", {})
    root = {274: 1, 305: "Koma "+version}
    exif = {}
    try:
        with open_source(path) as source:
            tags = source.getexif()
            root.update({k: tags[k] for k in _TIFF if k in tags})
            capture = tags.get_ifd(34665) if 34665 in tags else {}
            for key in _EXIF:
                value = capture.get(key, tags.get(key))
                if value is not None:
                    exif[key] = value
            if not strip_gps and 34853 in tags:
                gps = tags.get_ifd(34853)
                if gps:
                    root[34853] = {key: value for key, value in gps.items() if 0 <= key <= 31}
    except (OSError, ValueError, TypeError, IndexError, OverflowError, KeyError, SyntaxError,
            ZeroDivisionError, struct.error, Image.DecompressionBombError):
        if not native:
            result["metadataWarning"] = "Source metadata unavailable"
    if native:
        if native.get("camera"):
            root.setdefault(272, native["camera"])
        if native.get("lens"):
            exif.setdefault(42036, native["lens"])
        if 0 < native.get("iso", 0) <= 65535:
            exif.setdefault(34855, native["iso"])
        for field, tag in (("focal", 37386), ("aperture", 33437), ("shutter", 33434)):
            if native.get(field):
                fraction = Fraction(str(native[field])).limit_denominator(1000000)
                if fraction > 0:
                    exif.setdefault(tag, IFDRational(fraction.numerator, fraction.denominator))
        date = native.get("date", "")
        if re.fullmatch(r"[0-9]{4}[:-][0-9]{2}[:-][0-9]{2} [0-9]{2}:[0-9]{2}:[0-9]{2}", date):
            exif.setdefault(36867, date.replace("-", ":"))
    if exif:
        root[34665] = {**exif, 40962: size[0], 40963: size[1]}

    # Check that types from an unusual source IFD can be encoded before
    # handing them to the JPEG, TIFF, PNG or HEIC writer.
    tags = Image.Exif()
    tags.update(root)
    try:
        data = tags.tobytes()
        if len(data) <= 65533:
            return root, data
    except (TypeError, ValueError, OverflowError, KeyError, IndexError, struct.error):
        pass
    result["metadataWarning"] = "Source tags are malformed or too large"
    return {}, b""


def embed_metadata(source, target, fmt, data):
    """Add EXIF to a freshly encoded WIC file without re-encoding pixels."""
    with source.open("rb") as src, target.open("xb") as dst:
        if fmt == "jpg":
            start = src.read(2)
            if start != b"\xff\xd8":
                raise ValueError("Expected JPEG")
            dst.write(start)
            if src.peek(2)[:2] == b"\xff\xe0":
                header = src.read(4)
                dst.write(header)
                dst.write(src.read(int.from_bytes(header[2:], "big")-2))
            dst.write(b"\xff\xe1"+struct.pack(">H", len(data)+2)+data)
        elif fmt == "png":
            header = src.read(33)
            if not header.startswith(b"\x89PNG\r\n\x1a\n\0\0\0\rIHDR"):
                raise ValueError("Expected PNG")
            dst.write(header)
            chunk = b"eXIf"+data[6:]  # PNG stores the TIFF stream without the Exif identifier.
            dst.write(struct.pack(">I", len(chunk)-4)+chunk+struct.pack(">I", zlib.crc32(chunk)))
        else:
            raise ValueError("Unexpected metadata container")
        shutil.copyfileobj(src, dst)


def write_tiff(source, target, size, icc, metadata):
    # Pillow's RGB mode would discard the low byte. Keep the native 16-bit
    # strip intact and let the IFD writer calculate the new strip offset.
    from PIL.TiffImagePlugin import ImageFileDirectory_v2
    length = size[0]*size[1]*6
    if source.stat().st_size != length:
        raise ValueError("Unexpected 16-bit TIFF strip length")
    tags = ImageFileDirectory_v2()
    tags.update(metadata)
    tags.update({256:size[0], 257:size[1], 258:(16,16,16), 259:1, 262:2,
                 273:0, 277:3, 278:size[1], 279:length, 284:1, 34675:icc})
    with source.open("rb") as src, target.open("xb") as dst:
        tags.save(dst)
        shutil.copyfileobj(src,dst)


def capture_metadata(path):
    """Supplement WIC/LibRaw metadata with the embedded profile and EXIF IFD."""
    from PIL import Image, ImageCms
    info = {}
    result = dict(exif=info, colorProfile="")
    try:
        with open_source(path) as image:
            icc = image.info.get("icc_profile")
            if icc and len(icc) <= 16*1024*1024:
                try:
                    profile = ImageCms.ImageCmsProfile(io.BytesIO(icc))
                    result["colorProfile"] = ImageCms.getProfileDescription(profile).strip()
                except (ImageCms.PyCMSError, OSError, ValueError):
                    pass
            root = image.getexif()
            exif = root.get_ifd(34665) if 34665 in root else {}
            def tag(key):
                return exif.get(key, root.get(key))

            make = str(tag(271) or "").strip()
            model = str(tag(272) or info.get("camera", "")).strip()
            if make and not model.casefold().startswith(make.casefold()):
                model = (make+" "+model).strip()
            if model:
                info["camera"] = model
            if tag(42036):
                info["lens"] = str(tag(42036)).strip()
            date = str(tag(36867) or tag(36868) or "")
            if re.match(r"^[1-9][0-9]{3}:[0-9]{2}:[0-9]{2}", date):
                info["date"] = date[:10].replace(":", ".")
            iso = tag(34855) or tag(34867)
            if isinstance(iso, (tuple, list)):
                iso = next(iter(iso), None)
            if iso and int(iso) > 0:
                info["iso"] = f"ISO {int(iso)}"
            mm, f, seconds = (float(tag(key) or 0) for key in (37386, 33437, 33434))
            distance = float(tag(37382) or 0)
            if math.isfinite(distance) and distance > 0:
                result["subjectDistance"] = distance
            if math.isfinite(mm) and mm > 0:
                info.update(focalMm=mm, focal=f"{mm:.4g}mm")
            if math.isfinite(f) and f > 0:
                info.update(fNumber=f, aperture=f"f/{f:.1f}")
            if math.isfinite(seconds) and seconds > 0:
                integer = seconds <= .25 and abs(1/seconds-round(1/seconds)) < .05
                info["shutter"] = f"1/{1/seconds:.0f}s" if integer else f"{seconds:.3g}s"
    except (OSError, ValueError, TypeError, OverflowError, ZeroDivisionError, KeyError, SyntaxError,
            struct.error, IndexError, Image.DecompressionBombError):
        # A malformed optional tag or unsupported RAW thumbnail should not
        # discard the lens and capture information that the native reader found.
        pass
    return result
