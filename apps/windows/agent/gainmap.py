"""Package the native scene gain plane without recompressing the SDR base.

Only accepts containers just produced by the pinned encoders. Reject unexpected
layouts so that an encoder upgrade cannot silently corrupt item offsets.
"""
import io
from struct import pack, unpack_from


def jpeg(base, gain, stops):
    """MPF with a grayscale auxiliary JPEG and HDR gain metadata."""
    if base[:2] != b"\xff\xd8" or base[-2:] != b"\xff\xd9":
        raise ValueError("Invalid base JPEG")
    tags = dict(Version="1", HDRCapacityMin=0, HDRCapacityMax=stops,
                GainMapMin=0, GainMapMax=stops, OffsetSDR=0, OffsetHDR=0,
                Gamma=1, BaseRenditionIsHDR=0)
    body = "".join(f"<hdrgm:{key}>{value}</hdrgm:{key}>" for key, value in tags.items())
    xml = ('<x:xmpmeta xmlns:x="adobe:ns:meta/"><rdf:RDF xmlns:rdf="http://www.w3.org/1999/02/22-rdf-syntax-ns#">'
           '<rdf:Description rdf:about="" xmlns:hdrgm="http://ns.adobe.com/hdr-gain-map/1.0/" '
           'xmlns:apdi="http://ns.apple.com/pixeldatainfo/1.0/">'+body+
           '<apdi:AuxiliaryImageType>urn:com:apple:photo:2020:aux:hdrgainmap</apdi:AuxiliaryImageType>'
           '<apdi:NativeFormat>1278226488</apdi:NativeFormat><apdi:StoredFormat>1278226488</apdi:StoredFormat>'
           '</rdf:Description></rdf:RDF></x:xmpmeta>')
    buf = io.BytesIO()
    gain.save(buf, "JPEG", quality=96, xmp=xml.encode())
    aux = buf.getvalue()
    pos = 2
    while base[pos:pos+2] in (b"\xff\xe0", b"\xff\xe1"):
        pos += 2 + unpack_from(">H", base, pos+2)[0]
    index = (b"MPF\0MM\0*\0\0\0\x08\0\x03" + pack(">HHI4s", 0xb000, 7, 4, b"0100")
             + pack(">HHII", 0xb001, 4, 1, 2) + pack(">HHII", 0xb002, 7, 32, 50) + bytes(4))
    size = len(base)+4+len(index)+32
    index += pack(">8I", 0x30000, size, 0, 0, 0, len(aux), size-pos-8, 0)
    return base[:pos]+b"\xff\xe2"+pack(">H", len(index)+2)+index+base[pos:]+aux


def box(tag, data):
    return pack(">I4s", len(data)+8, tag)+data


def boxes(data):
    pos = 0
    while pos < len(data):
        size, tag = unpack_from(">I4s", data, pos)
        if size < 8 or pos+size > len(data):
            raise ValueError("Unexpected HEIF box size")
        yield tag, data[pos+8:pos+size]
        pos += size


def heic(encoded, stops):
    """Turn libheif's two images into an ISO tone map and its two inputs."""
    def require(valid):
        if not valid:
            raise ValueError("Unexpected HEIF layout for HDR")

    top = list(boxes(encoded))
    require([k for k, _ in top] == [b"ftyp", b"meta", b"mdat"])
    ftyp, meta, media = (v for _, v in top)
    parts = dict(boxes(meta[4:]))
    require(parts[b"pitm"] == bytes(4)+b"\0\1")
    info = parts[b"iinf"]
    entries = list(boxes(info[6:]))
    require(info[0] == 0 and all(k == b"infe" and v[0] == 2 for k, v in entries))
    images = [unpack_from(">H", v, 4)[0] for _, v in entries if v[8:12] == b"hvc1"]
    require(len(images) == 2 and images[0] == 1)
    primary, gain = images
    tone = max(unpack_from(">H", v, 4)[0] for _, v in entries)+1
    items = b""
    for tag, item in entries:
        if unpack_from(">H", item, 4)[0] == gain:
            item = b"\2\0\0\1"+item[4:]  # hidden gain plane
        items += box(tag, item)
    parts[b"iinf"] = bytes(4)+pack(">H", len(entries)+1)+items+box(b"infe", pack(">IHH4sx", 2<<24, tone, 0, b"tmap"))
    refs = parts.get(b"iref", bytes(4))
    require(refs[:4] == bytes(4))
    parts[b"iref"] = refs+box(b"dimg", pack(">4H", tone, 2, primary, gain))
    parts[b"grpl"] = box(b"altr", pack(">IIIHH", 0, tone+1, 2, 0, tone)+pack(">I", primary))

    props = dict(boxes(parts[b"iprp"]))
    assoc = props[b"ipma"]
    count, first, length = unpack_from(">IHB", assoc, 4)
    require(assoc[:4] == bytes(4) and first == primary)
    properties = list(boxes(props[b"ipco"]))
    indices = assoc[11:11+length]
    require(len(indices) == length and all(0 < (i & 127) <= len(properties) for i in indices))
    source = [(i, *properties[(i & 127)-1]) for i in indices]
    attrs = [i for i, tag, _ in source if tag in (b"colr", b"ispe", b"pixi", b"irot")]
    spatial = [i for i, tag, _ in source if tag == b"ispe"]
    apertures = [v for _, tag, v in source if tag == b"clap"]
    require(len(spatial) == 1 and len(apertures) <= 1)
    if apertures:
        # HEVC can pad an odd edge. The tmap inputs are already cropped to
        # their clean apertures. Applying the primary crop a second time makes
        # ImageIO discard the gain map, even though the SDR base still opens.
        w, wd, h, hd = unpack_from(">4I", apertures[0])
        require(w and h and wd and hd and w % wd == 0 and h % hd == 0 and len(properties) < 127)
        props[b"ipco"] += box(b"ispe", pack(">III", 0, w//wd, h//hd))
        attrs[attrs.index(spatial[0])] = len(properties)+1
    props[b"ipma"] = pack(">II", 0, count+1)+assoc[8:]+pack(">HB", tone, len(attrs))+bytes(attrs)
    parts[b"iprp"] = b"".join(box(k, v) for k, v in props.items())

    # One channel, base colour space, linear interpolation of log2 gains.
    peak = round(stops*1000000)
    payload = pack(">6B14I", 0,0,0,0,0,64, 0,1,peak,1000000, 0,1,peak,1000000, 1,1,0,1,0,1)
    loc = parts[b"iloc"]
    require(loc[:6] == b"\0\0\0\0\x44\x40" and len(loc) == 8+18*len(entries))
    origin = len(encoded)-len(media)
    def build(start):
        locations = loc[:6]+pack(">H", len(entries)+1)
        for i in range(8, len(loc), 18):
            offset, n, delta, size = unpack_from(">IHII", loc, i+4)
            require(n == 1 and origin <= offset+delta <= len(encoded)-size)
            locations += loc[i:i+4]+pack(">IHII", start+offset+delta-origin, 1, 0, size)
        parts[b"iloc"] = locations+pack(">HHIHII", tone, 0, start+len(media), 1, 0, len(payload))
        return box(b"ftyp", ftyp+b"tmap")+box(b"meta", meta[:4]+b"".join(box(k,v) for k,v in parts.items()))
    return build(len(build(0))+8)+box(b"mdat", media+payload)
