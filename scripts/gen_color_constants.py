"""Generate the color ABI, matrices and transfer functions for all rendering hosts.

MSL loaded with newLibraryWithSource and WGSL modules must be self-contained.
Keep their generated blocks inline and reject stale output with --check.
"""
import argparse
import json
import math
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
SPEC = json.loads((ROOT / "core/color/color_spec.json").read_text(encoding="utf-8"))
COLORS = SPEC["colors"]
NAMES = {r[0]: r[1] for r in COLORS}
NAMES.update(Off="OFF", CustomIcc="CUSTOM_ICC")
GROUPS = [
    ("ColorSpace", "CS", [(r[0], r[1]) for r in COLORS]),
    ("SoftProofMode", "PROOF", [(v, NAMES[v]) for v in SPEC["proof"]]),
    ("DisplayMode", "DISPLAY", SPEC["displays"]),
]
MAT = SPEC["matrices"]
HEADER = "// Generated from core/color/color_spec.json by scripts/gen_color_constants.py. Do not edit.\n"


def number(v, lang):
    if not math.isfinite(v):
        raise ValueError("Non-finite color coefficient")
    return str(float(v)) + ("" if lang == "wgsl" else "f")


def vector(row, lang):
    return ", ".join(number(v, lang) for v in row)


def abi(lang):
    lines = []
    for name, prefix, rows in GROUPS:
        if lang == "c" and name == "DisplayMode":
            continue
        if lang == "cpp":
            lines.append(f"enum class {name} : uint32_t {{")
        if lang == "c":
            lines.append(f"typedef enum CF{name} {{")
        for i, (cpp, cname) in enumerate(rows):
            if lang == "cpp":
                lines.append(f"    {cpp} = {i},")
            elif lang == "c":
                cprefix = "COLOR_SPACE" if name == "ColorSpace" else "SOFT_PROOF"
                token = "NONE" if cpp == "Off" else cname
                lines.append(f"    CF_{cprefix}_{token} = {i},")
            elif lang == "wgsl":
                lines.append(f"const {prefix}_{cname} : u32 = {i}u;")
            else:
                lines.append(f"constant uint KC_{prefix}_{cname} = {i}u;")
        if lang == "cpp":
            lines.append("};")
        if lang == "c":
            lines.append(f"}} CF{name};")
        lines.append("")
    return "\n".join(lines)


def transfer(lang):
    """Emit exactly the same branch thresholds, exponents and operations."""
    wg, cpp = lang == "wgsl", lang == "cpp"
    params = {k: number(v, lang) for k, v in SPEC["transfer"].items()}
    one = number(1, lang)
    zero = number(0, lang)
    alpha = params["rec_alpha"]
    beta = params["rec_beta"]
    slope = params["rec_slope"]
    exponent = params["rec_exp"]
    den, num = params["adobe_den"], params["adobe_num"]
    scale, offset = params["srgb_scale"], params["srgb_offset"]
    gamma, sr = params["srgb_gamma"], params["srgb_slope"]
    pc, ps, pg = params["prophoto_cut"], params["prophoto_slope"], params["prophoto_gamma"]
    cases = {
        "oetf_1": [
            ("AdobeRGB", [], f"pow(x, {den} / {num})"),
            ("ProPhotoRGB", [f"x < {pc}", f"x * {ps}"], f"pow(x, {one} / {pg})"),
            ("Rec2020", [f"x < {beta}", f"x * {slope}"], f"{alpha} * pow(x, {exponent}) - ({alpha} - {one})"),
            ("", [f"x <= {params['srgb_encode_cut']}", f"x * {sr}"], f"{scale} * pow(x, {one} / {gamma}) - {offset}"),
        ],
        "eotf_1": [
            ("AdobeRGB", [], f"pow(x, {num} / {den})"),
            ("ProPhotoRGB", [f"x < {pc} * {ps}", f"x / {ps}"], f"pow(x, {pg})"),
            ("Rec2020", [f"x < {slope} * {beta}", f"x / {slope}"], f"pow((x + ({alpha} - {one})) / {alpha}, {one} / {exponent})"),
            ("", [f"x <= {params['srgb_decode_cut']}", f"x / {sr}"], f"pow((x + {offset}) / {scale}, {gamma})"),
        ],
    }
    def token(cs):
        if cpp:
            return "ColorSpace::" + cs
        return ("CS_" if wg else "KC_CS_") + NAMES[cs]

    lines = []
    for name, rows in cases.items():
        if name == "eotf_1":
            # The film kernels also decode unbounded positive values before
            # their shoulder. Standard output conversion clamps at one.
            _, (cut, low), high = rows[-1]
            lines.extend(["fn kc_decode_srgb_positive(x: f32) -> f32 {" if wg else
                          "static inline float kc_decode_srgb_positive(float x) {",
                          f"    if ({cut}) {{ return {low}; }}", f"    return {high};", "}"])
            # Extended working pixels use the sign-preserving continuation.
            if wg:
                lines.extend(["fn kc_decode_extended_srgb(v: f32) -> f32 {",
                              "    return sign(v) * kc_decode_srgb_positive(abs(v));", "}"])
            else:
                prefix = "std::" if cpp else ""
                lines.extend(["static inline float kc_decode_extended_srgb(float v) {",
                              f"    return {prefix}copysign(kc_decode_srgb_positive({prefix}abs(v)), v);", "}"])
            rows = rows[:-1] + [("", [], "kc_decode_srgb_positive(x)")]
        if wg:
            lines.append(f"fn {name}(cs : u32, v : f32) -> f32 {{")
        else:
            typ = "ColorSpace" if cpp else "uint"
            lines.append(f"static inline float {name}({typ} cs, float v) {{")
        lines.append(f"    if (cs == {token('ExtendedLinearP3')}) {{ return v; }}")
        lines.append(("    let" if wg else "    const float") + f" x = clamp(v, {zero}, {one});")
        for cs, condition, expression in rows:
            indent = "        " if cs else "    "
            if cs:
                lines.append(f"    if (cs == {token(cs)}) {{")
            if condition:
                lines.append(indent + f"if ({condition[0]}) {{ return {condition[1]}; }}")
            lines.append(indent + f"return {expression};")
            if cs:
                lines.append("    }")
        lines.append("}\n")
        if wg:
            calls = ", ".join(f"{name}(cs, v.{c})" for c in "xyz")
            lines.append(f"fn {name[:-1]}3(cs : u32, v : vec3<f32>) -> vec3<f32> {{ return vec3<f32>({calls}); }}\n")
        elif lang == "metal":
            calls = ", ".join(f"{name}(cs, v.{c})" for c in "xyz")
            lines.append(f"static inline float3 {name[:-1]}3(uint cs, float3 v) {{ return float3({calls}); }}\n")
    code = "\n".join(lines)
    return code.replace("clamp(", "std::clamp(").replace("pow(", "std::pow(") if cpp else code


def multiply(a, b):
    # Precompose before quantizing to float32, notably for the RAW decoder.
    # Built-in sum changed its float algorithm in Python 3.12. Keep generation reproducible.
    return [[math.fsum(x * y for x, y in zip(row, column)) for column in zip(*b)] for row in a]


def validate():
    """Catch internally inconsistent specifications even after regeneration."""
    if type(SPEC["render_version"]) is not int or SPEC["render_version"] < 1:
        raise ValueError("Expected a positive integral render_version")
    if not 0 < SPEC["soft_knee"] <= 1:
        raise ValueError("Expected soft_knee in (0, 1]")
    if SPEC["proof"] != ["Off", *(row[0] for row in COLORS[:-1]), "CustomIcc"]:
        raise ValueError("The built-in proof IDs must follow the RGB space IDs")
    for name, _, rows in GROUPS:
        for column in zip(*rows):
            if len(set(column)) != len(rows):
                raise ValueError(f"Duplicate {name} token")
    for name, m in MAT.items():
        if len(m) != 3 or any(len(row) != 3 or not all(math.isfinite(v) for v in row) for row in m):
            raise ValueError(f"{name} must contain three finite RGB rows")

    def close(a, b, label):
        if any(abs(x - y) > 1e-7 for u, v in zip(a, b) for x, y in zip(u, v)):
            raise ValueError("Inconsistent color matrices for " + label)

    identity = [[1, 0, 0], [0, 1, 0], [0, 0, 1]]
    def white(key):
        return [[v] for v in SPEC["white_points"][key]]
    for name, _, forward, inverse in COLORS:
        close(multiply(MAT[forward], MAT[inverse]), identity, name + " inverse")
        close(multiply(MAT[forward], [[1], [1], [1]]), white("d65"), name + " white")
    for target, key in [("D50", "d50_romm"), ("IccD50", "icc_d50")]:
        forward, inverse = MAT["kBradfordD65To" + target], MAT["kBradford" + target + "ToD65"]
        close(multiply(forward, white("d65")), white(key), target + " adaptation")
        close(multiply(forward, inverse), identity, target + " inverse")
    close(multiply(MAT["kBradfordD50ToD65"], MAT["kProPhotoToXYZD50"]),
          MAT["kProPhotoToXYZD65"], "ProPhoto adaptation")
    for name in ["kOkLabM1", "kOkLabM2"]:
        close(multiply(MAT[name], MAT[name + "Inv"]), identity, name + " inverse")


def cpp_header():
    lines = [HEADER + '#pragma once\n#include "koma_color_space.hpp"\n#include <algorithm>\n',
             "namespace koma::color_spec {", ""]
    for key, row in SPEC["white_points"].items():
        lines.append("inline constexpr Vec3 white_" + key + " = {" + vector(row, "cpp") + "};")
    lines.append("inline constexpr float softKnee = " + number(SPEC["soft_knee"], "cpp") + ";\n")
    t = SPEC["transfer"]
    srgb_icc = [t["srgb_gamma"], 1 / t["srgb_scale"], t["srgb_offset"] / t["srgb_scale"],
                1 / t["srgb_slope"], t["srgb_decode_cut"]]
    lines.append("inline constexpr std::array<float,5> kSRGBIccPara3 = {" + vector(srgb_icc, "cpp") + "};\n")
    matrices = dict(MAT)
    for src, dst in (("Rec2020", "SRGB"), ("SRGB", "DisplayP3"), ("SRGB", "Rec2020"), ("DisplayP3", "SRGB")):
        matrices["k" + src + "To" + dst] = multiply(MAT["kXYZTo" + dst], MAT["k" + src + "ToXYZ"])
    for name, matrix in matrices.items():
        lines.append("inline constexpr Mat3 " + name + " = {{")
        lines.extend("    " + vector(row, "cpp") + "," for row in matrix)
        lines.append("}};\n")
    lines.extend([transfer("cpp"), "} // namespace koma::color_spec", ""])
    return "\n".join(lines)


def metal_film_matrices():
    """Film calibrations were fitted with the matrices rounded to 8 decimals."""
    lines = ["// Frozen precision of v1..v8 film coefficients and v8 proofing."]
    matrices = {}
    for name, row in zip(("srgb", "p3", "adobergb", "prophoto", "rec2020"), COLORS):
        matrices["xyz_from_" + name] = MAT[row[2]]
        matrices[name + "_from_xyz"] = MAT[row[3]]
    matrices["srgb_to_rec2020"] = multiply(MAT["kXYZToRec2020"], MAT["kSRGBToXYZ"])
    matrices["rec2020_to_srgb"] = multiply(MAT["kXYZToSRGB"], MAT["kRec2020ToXYZ"])
    for fn, matrix in matrices.items():
        rows = [", ".join(f"{x:.8f}f" for x in row) for row in matrix]
        lines.append(f"static inline float3 {fn}(float3 v) {{")
        lines.append("    return float3(" + ",\n                  ".join(f"dot(float3({row}), v)" for row in rows) + ");")
        lines.append("}")
    return "\n".join(lines)


def shader(lang, canvas=False):
    wg = lang == "wgsl"
    vec = "vec3<f32>" if wg else "float3"
    lines = [] if wg else [abi("metal")]
    # The generated functions leave the v1..v8 replay arithmetic untouched.
    for direction, name in [(2, "rgb_to_xyz_d65_mat"), (3, "xyz_d65_to_rgb_mat")]:
        if wg:
            lines.append(f"fn {name}(cs : u32) -> RowMat3 {{")
        else:
            func = "to_xyz_d65" if direction == 2 else "kc_from_xyz"
            lines.append(f"static inline float3 {func}(uint cs, float3 v) {{")
        for row in COLORS[1:-1] + COLORS[:1]:
            token = ("CS_" if wg else "KC_CS_") + row[1]
            cond = "cs == " + token
            if row[0] == "DisplayP3":
                cond += " || cs == " + ("CS_" if wg else "KC_CS_") + "EXTENDED_LINEAR_P3"
            if row[0] != "SRGB":
                lines.append("    if (" + cond + ") {")
            ind = "    " if row[0] == "SRGB" else "        "
            rows = [vec + "(" + vector(r, lang) + ")" for r in MAT[row[direction]]]
            if wg:
                args = rows
            else:
                args = [f"dot({x}, v)" for x in rows]
            lines.append(ind + "return " + ("RowMat3" if wg else vec) + "(\n" +
                         (",\n").join(ind + "    " + x for x in args) + ");")
            if row[0] != "SRGB":
                lines.append("    }")
        lines.append("}\n")

    def product(name, var):
        return vec + "(\n        " + ",\n        ".join(
            f"dot({vec}({vector(r, lang)}), {var})" for r in MAT[name]) + ")"

    begin = "let" if wg else "float3"
    for inv in (False, True):
        name = ("oklab_to_xyz_d65" if inv else "xyz_d65_to_oklab") if wg else ("kc_lab_xyz" if inv else "kc_xyz_lab")
        lines.append((f"fn {name}(v : {vec}) -> {vec}" if wg else f"static inline float3 {name}(float3 v)") + " {")
        lines.append(f"    {begin} a = " + product("kOkLabM2Inv" if inv else "kOkLabM1", "v") + ";")
        expr = "a * a * a" if inv else f"sign(a) * pow(abs(a), {vec}(1.0 / 3.0))"
        lines.append(f"    {begin} b = {expr};")
        lines.append("    return " + product("kOkLabM1Inv" if inv else "kOkLabM2", "b") + ";")
        lines.append("}\n")
    lines.append(transfer(lang))
    if not wg:
        for _, cs, m, _ in COLORS[:-1]:
            native = "kProPhotoToXYZD50" if cs == "PROPHOTO_RGB" else m
            lines.append(f"constant float3 kc_luma_{cs.lower()} = float3({vector(MAT[native][1], lang)});")
        lines.append("constant float kc_soft_knee = " + number(SPEC["soft_knee"], lang) + ";")
    if lang == "metal" and not canvas:
        lines.append(metal_film_matrices())
    if canvas:
        lines.extend([
            "static inline float4 kc_finite_rgba(float4 v) {",
            "    return select(v, float4(0.0f,0.0f,0.0f,1.0f), (as_type<uint4>(v) & 0x7f800000u) == 0x7f800000u);",
            "}",
            "static inline float3 xyz_to_lin_p3(float3 v) { return kc_from_xyz(KC_CS_DISPLAY_P3, v); }",
            "static inline float3 xyz_to_lin_srgb(float3 v) { return kc_from_xyz(KC_CS_SRGB, v); }",
            "static inline float3 xyz_to_oklab(float3 v) { return kc_xyz_lab(v); }",
            "static inline float3 oklab_to_xyz(float3 v) { return kc_lab_xyz(v); }",
            "static inline float srgb_oetf_1(float v) { return oetf_1(KC_CS_SRGB, v); }",
        ])
    return "\n".join(lines)


def replace_block(text, title, body):
    start = "// BEGIN GENERATED " + title + "\n"
    end = "// END GENERATED " + title
    if text.count(start) != 1 or text.count(end) != 1:
        raise ValueError("Missing generated region for " + title)
    a = text.index(start) + len(start)
    b = text.index(end, a)
    return text[:a] + HEADER + body.rstrip() + "\n" + text[b:]


def generate():
    validate()
    version = SPEC["render_version"]
    blocks = {
        "core/color/koma_color_space.hpp": {"COLOR ABI": abi("cpp")},
        "engine/include/koma_engine.h": {"COLOR ABI": abi("c"), "RENDER VERSION": f"#define CF_RENDER_VERSION {version}"},
        "ui/studio-web/app.js": {"RENDER VERSION": f"  const CURRENT_RENDER_VERSION = {version};"},
        "engine/shaders/metal/chromafilm_kernels.metal": {"COLOR TRANSFORMS": shader("metal")},
        "engine/shaders/wgsl/koma_output_transform.wgsl": {"COLOR ABI": abi("wgsl"), "COLOR TRANSFORMS": shader("wgsl")},
    }
    for platform, header, prefix in (("macos", "KomaMetalCanvas.h", "KomaCanvasInput"),
                                     ("ios", "KomaIOSCanvasView.h", "KomaIOSInput")):
        tokens = [f"    {prefix}{c[0]} = {idx}," for idx, c in enumerate(COLORS)]
        blocks[f"platform/{platform}/{header}"] = {"INPUT SPACES": "\n".join(tokens)}
    for file, parts in blocks.items():
        text = (ROOT / file).read_text(encoding="utf-8")
        for title, body in parts.items():
            text = replace_block(text, title, body)
        yield file, text
    yield "core/color/koma_color_constants.gen.hpp", cpp_header()
    canvas = HEADER + '#pragma once\ninline constexpr char kCanvasColorMSL[] = R"msl(\n#include <metal_stdlib>\nusing namespace metal;\n'
    yield "platform/apple/KomaCanvasColor.gen.hpp", canvas + shader("metal", True) + '\n)msl";\n'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true")
    opts = parser.parse_args()
    stale = []
    for file, text in generate():
        path = ROOT / file
        if path.is_file() and text == path.read_text(encoding="utf-8"):
            continue
        if opts.check:
            stale.append(file)
        else:
            path.write_bytes(text.encode("utf-8"))
    if stale:
        sys.exit("Run python3 scripts/gen_color_constants.py to update " + ", ".join(stale))


if __name__ == "__main__":
    main()
