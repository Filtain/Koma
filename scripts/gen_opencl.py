#!/usr/bin/env python3
"""Lower the shared film shader to OpenCL C 1.2. No duplicated color math.

This is a deliberately narrow adapter for Koma's shader dialect. A new Metal
resource type or an unsupported attribute must fail the build. All entry points
keep declaration order. Runtime flags replace the Metal specialization bits.
"""
from pathlib import Path
import argparse
import re

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "engine/shaders/metal/chromafilm_kernels.metal"

PRELUDE = r"""// Generated from chromafilm_kernels.metal. See scripts/gen_opencl.py.
// Linear buffers keep alternating reads and writes coherent, including the last
// partial row of the reaction and grain passes on Intel integrated GPUs.
static inline float4 koma_read(global const float4* data, uint4 size, uint2 pos) {
    uint i = pos.y * size.x + pos.x;
    return size.z ? vload_half4(i, (global const half*)data) : data[i];
}
static inline void koma_write(global float4* data, uint4 size, float4 value, uint2 pos) {
    uint i = pos.y * size.x + pos.x;
    if (size.z) vstore_half4_rte(value, i, (global half*)data);
    else data[i] = value;
}
static inline float4 koma_linear(global const float4* data, uint4 size, float2 xy) {
    float2 p = clamp(xy - 0.5f, (float2)(0), convert_float2(size.xy - 1u));
    uint2 a = convert_uint2(p), b = min(a+1u, size.xy-1u);
    float2 f = p - convert_float2(a);
    float4 top = mix(koma_read(data,size,a), koma_read(data,size,(uint2)(b.x,a.y)), f.x);
    float4 bottom = mix(koma_read(data,size,(uint2)(a.x,b.y)), koma_read(data,size,b), f.x);
    return mix(top,bottom,f.y);
}
#define KOMA_READ(img,pos) koma_read(img,img##_extent,convert_uint2(pos))
#define KOMA_WRITE(img,v,pos) koma_write(img,img##_extent,v,convert_uint2(pos))
#define KOMA_SAMPLE3(img,s,pos) read_imagef(img,s,(float4)(pos,0.f))
#define max3(a,b,c) max((a),max((b),(c)))
#define min3(a,b,c) min((a),min((b),(c)))
#define saturate(x) clamp((x),0.f,1.f)
#define koma_fract(x) ((x) - floor(x))
#define use_endura ((komaFlags & 1u)!=0)
#define night_grain ((komaFlags & 2u)!=0)
#define density_grain ((komaFlags & 4u)!=0)
#define wide_gamut ((komaFlags & 8u)!=0)
"""


def lower(source):
    # Histograms use the common C++ implementation on the output pixels.
    source = source[:source.index("struct HistogramParams")] + source[source.index("struct OutputTransformParams"):]
    s = re.sub(r"//[^\n]*", "", source)
    s = s.replace("#include <metal_stdlib>", "").replace("using namespace metal;", "")
    s = re.sub(r"constant bool \w+ \[\[function_constant\(\d+\)\]\];", "", s)
    s = re.sub(r"^struct (\w+) \{(.*?)^\};", r"typedef struct \1 {\2} \1;", s, flags=re.S | re.M)
    s = re.sub(r" *\[\[(texture|buffer)\(\d+\)\]\]", "", s)
    s = re.sub(r"texture([23])d<float,\s*access::(read|sample)>", r"read_only image\1d_t", s)
    s = re.sub(r"texture2d<float,\s*access::write>", "write_only image2d_t", s)
    s = re.sub(r"(\w+)\.get_(width|height)\(\)", r"((uint)get_image_\2(\1))", s)
    s = re.sub(r"(\w+)\.read\(", r"KOMA_READ(\1,", s)
    s = re.sub(r"(\w+)\.write\(", r"KOMA_WRITE(\1,", s)
    s = s.replace("lut3d.sample(", "KOMA_SAMPLE3(lut3d,")
    s = re.sub(r"(\w+)\.sample\(", r"read_imagef(\1,", s)
    s = re.sub(r"constexpr sampler (\w+)\(coord::(normalized|pixel), address::clamp_to_edge, filter::linear\);",
               lambda m: "const sampler_t " + m[1] + " = CLK_NORMALIZED_COORDS_" +
               ("TRUE" if m[2] == "normalized" else "FALSE") + " | CLK_ADDRESS_CLAMP_TO_EDGE | CLK_FILTER_LINEAR;", s)
    s = re.sub(r"uint2 gid \[\[thread_position_in_grid\]\]\s*\)\s*\{",
               "uint komaFlags) {\n    const uint2 gid = (uint2)(get_global_id(0),get_global_id(1));", s)
    # Some scanner parameter blocks exceed CL_DEVICE_MAX_PARAMETER_SIZE.
    s = re.sub(r"constant (\w+)& P\b", r"constant \1* P", s)
    s = re.sub(r"\bP\.", "P->", s)
    s = re.sub(r"constant (\w+)& ", r"\1 ", s)
    s = s.replace("device const CFMask& m", "const CFMask m")
    s = s.replace("auto data=reinterpret_cast<device const uchar*>(grid+m.raster_offset);",
                  "global const uchar* data=(global const uchar*)(grid+m.raster_offset);")
    for name in ("grade_detail", "mask_weight", "local_adjust"):
        s = s.replace(name+"(",name+"(komaFlags, ")
        s = re.sub(r"(inline \w+ " + name + r"\()komaFlags,", r"\1uint komaFlags,", s)
    s = re.sub(r"\bdevice\b", "global", s)
    s = re.sub(r"as_type<(\w+)>", r"as_\1", s)
    s = s.replace("constexpr", "const").replace("const float3 y_weights(", "const float3 y_weights=float3(")
    s = re.sub(r"\babs\(", "fabs(", s)
    s = s.replace("fabs(i)<=1 && fabs(j)<=1","abs(i)<=1 && abs(j)<=1")
    s = re.sub(r"\bfract\(", "koma_fract(", s)
    s = re.sub(r"\b((?:u?int|float)[234]?)\(", r"(\1)(", s)
    # MSL permits implicit vector casts and RGBA aliases. CL 1.2 needs
    # explicit conversions, especially for coordinates read from integer IDs.
    s = re.sub(r"\.([rgba]{1,4})\b",lambda m: "." + m[1].translate(str.maketrans("rgba","xyzw")),s)
    s = re.sub(r"\blocal\b", "local_amount", s)
    s = s.replace("bool current = false", "bool current")
    s = s.replace("fit_lab_rec2020(lin_rec2020_to_oklab(rgb), upper)", "fit_lab_rec2020(lin_rec2020_to_oklab(rgb), upper, false)")
    s = re.sub(r"\(int2\)\((id|pos)\)", r"convert_int2(\1)", s)
    s = re.sub(r"\(uint2\)\((?=convert_int2|clamp\(|p\))", "convert_uint2(", s)
    s = re.sub(r"\(float2\)\((?=gid|dim)", "convert_float2(", s)
    if "[[" in s or "access::" in s or "constexpr" in s:
        raise ValueError("Unhandled shader attribute or binding")
    # Carry logical width, height and precision explicitly. Only the immutable
    # spectral volume needs a hardware sampler. The two field samplers differ
    # in whether their input coordinates are normalized.
    s = re.sub(r"read_only image2d_t (\w+)", r"global const float4* \1, uint4 \1_extent", s)
    s = re.sub(r"write_only image2d_t (\w+)", r"global float4* \1, uint4 \1_extent", s)
    s = re.sub(r"get_image_width\((\w+)\)", r"\1_extent.x", s)
    s = re.sub(r"get_image_height\((\w+)\)", r"\1_extent.y", s)
    s = s.replace("jpeg_dering(in_rgb,", "jpeg_dering(in_rgb, in_rgb_extent,")
    s = s.replace("grade_detail(komaFlags, src_srgb,", "grade_detail(komaFlags, src_srgb, src_srgb_extent,")
    s = s.replace("read_imagef(field,samp, xy)", "koma_linear(field,field_extent,xy)")
    s = s.replace("read_imagef(field_tex,s, uv)", "koma_linear(field_tex,field_tex_extent,uv*convert_float2(field_tex_extent.xy))")
    if "image2d_t" in s or "read_imagef(" in s:
        raise ValueError("Unhandled 2D image binding")
    return PRELUDE + s


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--source", type=Path, default=SOURCE)
    args = parser.parse_args()
    text = lower(args.source.read_text(encoding="utf-8"))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(text.encode("utf-8"))


if __name__ == "__main__":
    main()
