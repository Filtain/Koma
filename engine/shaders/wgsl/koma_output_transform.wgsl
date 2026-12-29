// Koma Cross-Platform OutputTransform Shader (WGSL / WebGPU)
//
// Shared math with `core/color/koma_color_space.cpp` and the Koma Metal output stage:
//   - Working Space Decode (sRGB, Display P3, Adobe RGB, ProPhoto RGB, Rec.2020, ExtendedLinearP3)
//   - Exact D65 CIE Colorimetry + Bradford D65 <-> D50 (ProPhoto)
//   - Primary-independent OkLab constant-L / constant-hue gamut compression
//   - Optional Soft-Proofing with out-of-gamut overlay
//   - Optional 33^3 Monitor ICC Display 3D LUT (tetrahedral interpolation)
//   - Compute outputs for RGBA16F and RGBA32F, and a split-view viewport pipeline

// BEGIN GENERATED COLOR ABI
// Generated from core/color/color_spec.json by scripts/gen_color_constants.py. Do not edit.
const CS_SRGB : u32 = 0u;
const CS_DISPLAY_P3 : u32 = 1u;
const CS_ADOBE_RGB : u32 = 2u;
const CS_PROPHOTO_RGB : u32 = 3u;
const CS_REC2020 : u32 = 4u;
const CS_EXTENDED_LINEAR_P3 : u32 = 5u;

const PROOF_OFF : u32 = 0u;
const PROOF_SRGB : u32 = 1u;
const PROOF_DISPLAY_P3 : u32 = 2u;
const PROOF_ADOBE_RGB : u32 = 3u;
const PROOF_PROPHOTO_RGB : u32 = 4u;
const PROOF_REC2020 : u32 = 5u;
const PROOF_CUSTOM_ICC : u32 = 6u;

const DISPLAY_STANDARD_SDR : u32 = 0u;
const DISPLAY_WIDE_GAMUT_P3 : u32 = 1u;
const DISPLAY_EXTENDED_LINEAR_P3 : u32 = 2u;
const DISPLAY_SCRGB_FP16 : u32 = 3u;
const DISPLAY_MONITOR_ICC_LUT : u32 = 4u;
// END GENERATED COLOR ABI

struct OutputTransformUniforms {
    working_space     : u32,
    working_is_linear : u32,
    target_space      : u32,
    soft_proof_mode   : u32,

    display_mode      : u32,
    lut_input_space   : u32,
    lut_input_linear  : u32,
    show_oog_overlay  : u32,

    soft_knee         : f32,
    split_ratio       : f32, // < 0 disables split-compare wipe
    zoom_scale        : f32,
    aspect_ratio      : f32, // (img_w / img_h) / (view_w / view_h)

    pan_offset        : vec2<f32>,
    tex_size          : vec2<f32>,
    working_uses_srgb_oetf : u32, // Rec.2020 film texture, distinct from BT.2020-encoded files
    preserve_extended_p3 : u32,
    reserved : vec2<u32>,
};

@group(0) @binding(0) var<uniform> u_params : OutputTransformUniforms;
@group(0) @binding(1) var t_source  : texture_2d<f32>;
@group(0) @binding(2) var t_compare : texture_2d<f32>;
@group(0) @binding(3) var s_linear  : sampler;
@group(0) @binding(4) var t_lut33   : texture_3d<f32>;
@group(0) @binding(5) var s_lut33   : sampler;
@group(0) @binding(6) var t_out     : texture_storage_2d<rgba16float, write>;
@group(0) @binding(7) var t_out_f32 : texture_storage_2d<rgba32float, write>;

// ---------------------------------------------------------------------------
// Exact Row-Major Matrix Helper (WGSL mat3x3 is column-major, so we dot rows)
// ---------------------------------------------------------------------------

struct RowMat3 {
    r0 : vec3<f32>,
    r1 : vec3<f32>,
    r2 : vec3<f32>,
};

fn mul_rm3(m : RowMat3, v : vec3<f32>) -> vec3<f32> {
    return vec3<f32>(dot(m.r0, v), dot(m.r1, v), dot(m.r2, v));
}

// BEGIN GENERATED COLOR TRANSFORMS
// Generated from core/color/color_spec.json by scripts/gen_color_constants.py. Do not edit.
fn rgb_to_xyz_d65_mat(cs : u32) -> RowMat3 {
    if (cs == CS_DISPLAY_P3 || cs == CS_EXTENDED_LINEAR_P3) {
        return RowMat3(
            vec3<f32>(0.4865709486, 0.2656676932, 0.1982172852),
            vec3<f32>(0.2289745641, 0.6917385218, 0.0792869141),
            vec3<f32>(0.0, 0.0451133819, 1.0439443689));
    }
    if (cs == CS_ADOBE_RGB) {
        return RowMat3(
            vec3<f32>(0.5766690429, 0.1855582379, 0.1882286462),
            vec3<f32>(0.2973449753, 0.6273635663, 0.0752914585),
            vec3<f32>(0.0270313614, 0.0706888525, 0.9913375368));
    }
    if (cs == CS_PROPHOTO_RGB) {
        return RowMat3(
            vec3<f32>(0.7555849466, 0.1127239959, 0.0821469845),
            vec3<f32>(0.2683182806, 0.7151231912, 0.0165585281),
            vec3<f32>(0.0039159729, -0.0129335507, 1.0980753286));
    }
    if (cs == CS_REC2020) {
        return RowMat3(
            vec3<f32>(0.6369580483, 0.1446169036, 0.1688809752),
            vec3<f32>(0.262700212, 0.6779980715, 0.0593017165),
            vec3<f32>(0.0, 0.028072693, 1.0609850577));
    }
    return RowMat3(
        vec3<f32>(0.4123907993, 0.3575843394, 0.1804807884),
        vec3<f32>(0.2126390059, 0.7151686788, 0.0721923154),
        vec3<f32>(0.0193308187, 0.1191947798, 0.9505321522));
}

fn xyz_d65_to_rgb_mat(cs : u32) -> RowMat3 {
    if (cs == CS_DISPLAY_P3 || cs == CS_EXTENDED_LINEAR_P3) {
        return RowMat3(
            vec3<f32>(2.4934969119, -0.9313836179, -0.4027107845),
            vec3<f32>(-0.8294889696, 1.7626640603, 0.0236246858),
            vec3<f32>(0.0358458302, -0.0761723893, 0.956884524));
    }
    if (cs == CS_ADOBE_RGB) {
        return RowMat3(
            vec3<f32>(2.0415879038, -0.5650069743, -0.3447313508),
            vec3<f32>(-0.9692436363, 1.8759675015, 0.0415550574),
            vec3<f32>(0.0134442806, -0.1183623922, 1.0151749944));
    }
    if (cs == CS_PROPHOTO_RGB) {
        return RowMat3(
            vec3<f32>(1.4032029378, -0.2230228699, -0.1016104785),
            vec3<f32>(-0.5262303212, 1.4816174226, 0.0170250891),
            vec3<f32>(-0.0112022653, 0.0182464035, 0.9112472275));
    }
    if (cs == CS_REC2020) {
        return RowMat3(
            vec3<f32>(1.716651188, -0.3556707838, -0.2533662814),
            vec3<f32>(-0.6666843518, 1.6164812366, 0.0157685458),
            vec3<f32>(0.0176398574, -0.0427706133, 0.9421031212));
    }
    return RowMat3(
        vec3<f32>(3.2409699419, -1.5373831776, -0.4986107603),
        vec3<f32>(-0.9692436363, 1.8759675015, 0.0415550574),
        vec3<f32>(0.0556300797, -0.2039769589, 1.0569715142));
}

fn xyz_d65_to_oklab(v : vec3<f32>) -> vec3<f32> {
    let a = vec3<f32>(
        dot(vec3<f32>(0.8190224426, 0.3619062605, -0.128873786), v),
        dot(vec3<f32>(0.0329836559, 0.9292868603, 0.0361446659), v),
        dot(vec3<f32>(0.0481771938, 0.2642395277, 0.6335478283), v));
    let b = sign(a) * pow(abs(a), vec3<f32>(1.0 / 3.0));
    return vec3<f32>(
        dot(vec3<f32>(0.2104542553, 0.793617785, -0.0040720468), b),
        dot(vec3<f32>(1.9779984951, -2.428592205, 0.4505937099), b),
        dot(vec3<f32>(0.0259040371, 0.7827717662, -0.808675766), b));
}

fn oklab_to_xyz_d65(v : vec3<f32>) -> vec3<f32> {
    let a = vec3<f32>(
        dot(vec3<f32>(0.9999999985, 0.3963377922, 0.2158037581), v),
        dot(vec3<f32>(1.0000000089, -0.1055613423, -0.0638541748), v),
        dot(vec3<f32>(1.0000000547, -0.0894841821, -1.2914855379), v));
    let b = a * a * a;
    return vec3<f32>(
        dot(vec3<f32>(1.2268798682, -0.5578149935, 0.2813910523), b),
        dot(vec3<f32>(-0.0405757473, 1.1122868054, -0.0717110581), b),
        dot(vec3<f32>(-0.0763729441, -0.4214933224, 1.5869240172), b));
}

fn oetf_1(cs : u32, v : f32) -> f32 {
    if (cs == CS_EXTENDED_LINEAR_P3) { return v; }
    let x = clamp(v, 0.0, 1.0);
    if (cs == CS_ADOBE_RGB) {
        return pow(x, 256.0 / 563.0);
    }
    if (cs == CS_PROPHOTO_RGB) {
        if (x < 0.001953125) { return x * 16.0; }
        return pow(x, 1.0 / 1.8);
    }
    if (cs == CS_REC2020) {
        if (x < 0.018053968510807) { return x * 4.5; }
        return 1.09929682680944 * pow(x, 0.45) - (1.09929682680944 - 1.0);
    }
    if (x <= 0.0031308) { return x * 12.92; }
    return 1.055 * pow(x, 1.0 / 2.4) - 0.055;
}

fn oetf_3(cs : u32, v : vec3<f32>) -> vec3<f32> { return vec3<f32>(oetf_1(cs, v.x), oetf_1(cs, v.y), oetf_1(cs, v.z)); }

fn kc_decode_srgb_positive(x: f32) -> f32 {
    if (x <= 0.04045) { return x / 12.92; }
    return pow((x + 0.055) / 1.055, 2.4);
}
fn kc_decode_extended_srgb(v: f32) -> f32 {
    return sign(v) * kc_decode_srgb_positive(abs(v));
}
fn eotf_1(cs : u32, v : f32) -> f32 {
    if (cs == CS_EXTENDED_LINEAR_P3) { return v; }
    let x = clamp(v, 0.0, 1.0);
    if (cs == CS_ADOBE_RGB) {
        return pow(x, 563.0 / 256.0);
    }
    if (cs == CS_PROPHOTO_RGB) {
        if (x < 0.001953125 * 16.0) { return x / 16.0; }
        return pow(x, 1.8);
    }
    if (cs == CS_REC2020) {
        if (x < 4.5 * 0.018053968510807) { return x / 4.5; }
        return pow((x + (1.09929682680944 - 1.0)) / 1.09929682680944, 1.0 / 0.45);
    }
    return kc_decode_srgb_positive(x);
}

fn eotf_3(cs : u32, v : vec3<f32>) -> vec3<f32> { return vec3<f32>(eotf_1(cs, v.x), eotf_1(cs, v.y), eotf_1(cs, v.z)); }
// END GENERATED COLOR TRANSFORMS

fn in_unit_cube(v : vec3<f32>) -> bool {
    return all(v >= vec3<f32>(0.0)) && all(v <= vec3<f32>(1.0));
}

fn gamut_compress_to_cs(xyz : vec3<f32>, dst_cs : u32, soft_knee : f32) -> vec3<f32> {
    let m = xyz_d65_to_rgb_mat(dst_cs);
    let direct = mul_rm3(m, xyz);
    if (dst_cs == CS_EXTENDED_LINEAR_P3) {
        return direct;
    }
    if (soft_knee >= 0.9999 &&
        all(direct >= vec3<f32>(-1e-6)) && all(direct <= vec3<f32>(1.0 + 1e-6))) {
        return clamp(direct, vec3<f32>(0.0), vec3<f32>(1.0));
    }

    let lab = xyz_d65_to_oklab(xyz);
    if (lab.x <= 0.0) { return vec3<f32>(0.0); }
    if (lab.x >= 1.0) { return vec3<f32>(1.0); }

    let chroma = length(lab.yz);
    if (chroma < 1e-7) {
        return clamp(direct, vec3<f32>(0.0), vec3<f32>(1.0));
    }

    if (soft_knee < 0.9999) {
        let knee = clamp(soft_knee, 0.05, 0.999);
        let inv_knee = 1.0 / knee;
        let inside = all(direct >= vec3<f32>(-1e-6)) && all(direct <= vec3<f32>(1.0 + 1e-6));
        var lo : f32 = 0.0;
        var hi : f32 = 1.0;
        if (inside) {
            let probe = mul_rm3(m, oklab_to_xyz_d65(vec3<f32>(lab.x, lab.yz * inv_knee)));
            if (all(probe >= vec3<f32>(-1e-6)) && all(probe <= vec3<f32>(1.0 + 1e-6))) {
                return clamp(direct, vec3<f32>(0.0), vec3<f32>(1.0));
            }
            lo = 1.0;
            hi = inv_knee;
            for (var i : u32 = 0u; i < 18u; i = i + 1u) {
                let mid = 0.5 * (lo + hi);
                let v = mul_rm3(m, oklab_to_xyz_d65(vec3<f32>(lab.x, lab.yz * mid)));
                if (all(v >= vec3<f32>(-1e-6)) && all(v <= vec3<f32>(1.0 + 1e-6))) { lo = mid; } else { hi = mid; }
            }
        } else {
            lo = 0.0;
            hi = 1.0;
            for (var i : u32 = 0u; i < 18u; i = i + 1u) {
                let mid = 0.5 * (lo + hi);
                let v = mul_rm3(m, oklab_to_xyz_d65(vec3<f32>(lab.x, lab.yz * mid)));
                if (all(v >= vec3<f32>(-1e-6)) && all(v <= vec3<f32>(1.0 + 1e-6))) { lo = mid; } else { hi = mid; }
            }
        }
        let t_bound = max(lo, 1e-6);
        let r = 1.0 / t_bound;
        if (r <= knee) { return clamp(direct, vec3<f32>(0.0), vec3<f32>(1.0)); }
        let span = 1.0 - knee;
        let r_new = knee + span * (r - knee) / ((r - knee) + span);
        let t_new = min(r_new * t_bound, t_bound);
        let mapped = mul_rm3(m, oklab_to_xyz_d65(vec3<f32>(lab.x, lab.yz * t_new)));
        return clamp(mapped, vec3<f32>(0.0), vec3<f32>(1.0));
    }

    var lo : f32 = 0.0;
    var hi : f32 = 1.0;
    for (var i : u32 = 0u; i < 16u; i = i + 1u) {
        let t = 0.5 * (lo + hi);
        let v = mul_rm3(m, oklab_to_xyz_d65(vec3<f32>(lab.x, lab.yz * t)));
        if (in_unit_cube(v)) { lo = t; } else { hi = t; }
    }
    return clamp(mul_rm3(m, oklab_to_xyz_d65(vec3<f32>(lab.x, lab.yz * lo))), vec3<f32>(0.0), vec3<f32>(1.0));
}

fn lut_texel(p: vec3<i32>) -> vec3<f32> {
    return textureLoad(t_lut33, min(p, vec3<i32>(32)), 0).rgb;
}

// Same six tetrahedra and R-fastest addressing as sample_lut_33_tetrahedral.
fn sample_monitor_lut33(rgb: vec3<f32>) -> vec3<f32> {
    let coord = clamp(rgb, vec3<f32>(0.0), vec3<f32>(1.0)) * 32.0;
    let base = vec3<i32>(coord);
    let f = fract(coord);
    let c0 = lut_texel(base);
    let c3 = lut_texel(base + vec3<i32>(1));
    let r = vec3<i32>(1, 0, 0);
    let g = vec3<i32>(0, 1, 0);
    let b = vec3<i32>(0, 0, 1);
    var a1 = r;
    var a2 = g;
    if (f.r >= f.g) {
        if (f.b > f.r) { a1 = b; a2 = r; }
        else if (f.b > f.g) { a2 = b; }
    } else {
        a1 = g;
        a2 = r;
        if (f.b >= f.g) { a1 = b; a2 = g; }
        else if (f.b >= f.r) { a2 = b; }
    }
    let c1 = lut_texel(base + a1);
    let c2 = lut_texel(base + a1 + a2);
    let a3 = vec3<i32>(1) - a1 - a2;
    return c0 + (c1 - c0) * dot(f, vec3<f32>(a1)) + (c2 - c1) * dot(f, vec3<f32>(a2))
              + (c3 - c2) * dot(f, vec3<f32>(a3));
}

fn finite_rgb(rgb: vec3<f32>) -> vec3<f32> {
    let exponent = bitcast<vec3<u32>>(rgb) & vec3<u32>(0x7f800000u);
    return select(rgb, vec3<f32>(0.0), exponent == vec3<u32>(0x7f800000u));
}

fn finite_alpha(v: f32) -> f32 {
    return select(v, 1.0, (bitcast<u32>(v) & 0x7f800000u) == 0x7f800000u);
}

fn apply_output_transform(src : vec3<f32>) -> vec3<f32> {
    if (u_params.soft_proof_mode > PROOF_REC2020) { return vec3<f32>(0.0); }
    let working_rgb = finite_rgb(src);
    let extended = u_params.display_mode == DISPLAY_SCRGB_FP16 ||
        (u_params.preserve_extended_p3 != 0u && (u_params.display_mode == DISPLAY_EXTENDED_LINEAR_P3 ||
                                                u_params.target_space == CS_EXTENDED_LINEAR_P3));
    var work_lin = working_rgb;
    if (u_params.working_is_linear == 0u) {
        if (u_params.working_uses_srgb_oetf != 0u && extended) {
            work_lin = vec3<f32>(kc_decode_extended_srgb(working_rgb.r), kc_decode_extended_srgb(working_rgb.g),
                                 kc_decode_extended_srgb(working_rgb.b));
        } else {
            let curve = select(u_params.working_space, CS_SRGB, u_params.working_uses_srgb_oetf != 0u);
            work_lin = eotf_3(curve, working_rgb);
        }
    }
    if (u_params.target_space == CS_REC2020 && u_params.working_space == CS_REC2020 &&
        u_params.soft_proof_mode == PROOF_OFF && u_params.display_mode <= DISPLAY_WIDE_GAMUT_P3) {
        return oetf_3(CS_REC2020, work_lin);
    }
    var xyz = mul_rm3(rgb_to_xyz_d65_mat(u_params.working_space), work_lin);

    // Optional Soft-Proofing pass
    var did_proof : bool = false;
    var proof_cs : u32 = CS_SRGB;
    var proof_lin : vec3<f32> = vec3<f32>(0.0);
    if (u_params.soft_proof_mode != PROOF_OFF) {
        did_proof = true;
        switch u_params.soft_proof_mode {
            case PROOF_DISPLAY_P3:   { proof_cs = CS_DISPLAY_P3; }
            case PROOF_ADOBE_RGB:    { proof_cs = CS_ADOBE_RGB; }
            case PROOF_PROPHOTO_RGB: { proof_cs = CS_PROPHOTO_RGB; }
            case PROOF_REC2020:      { proof_cs = CS_REC2020; }
            default:                 { proof_cs = CS_SRGB; }
        }
        let raw_proof = mul_rm3(xyz_d65_to_rgb_mat(proof_cs), xyz);
        let is_oog = any(raw_proof < vec3<f32>(-1e-4)) || any(raw_proof > vec3<f32>(1.0001));
        proof_lin = gamut_compress_to_cs(xyz, proof_cs, u_params.soft_knee);
        xyz = mul_rm3(rgb_to_xyz_d65_mat(proof_cs), proof_lin);
        if (u_params.show_oog_overlay != 0u && is_oog) {
            let warn_xyz = mul_rm3(rgb_to_xyz_d65_mat(CS_SRGB), vec3<f32>(0.85, 0.08, 0.55));
            xyz = mix(xyz, warn_xyz, 0.55);
            did_proof = false;
        }
    }

    // Monitor ICC 33^3 Display LUT path (Windows Legacy SDR / calibrated monitor)
    if (u_params.display_mode == DISPLAY_MONITOR_ICC_LUT) {
        let lut_lin = mul_rm3(xyz_d65_to_rgb_mat(u_params.lut_input_space), xyz);
        let lut_in = select(
            oetf_3(u_params.lut_input_space, clamp(lut_lin, vec3<f32>(0.0), vec3<f32>(1.0))),
            clamp(lut_lin, vec3<f32>(0.0), vec3<f32>(1.0)),
            u_params.lut_input_linear != 0u
        );
        return sample_monitor_lut33(lut_in);
    }

    // Windows scRGB FP16 (Linear sRGB / Rec.709 extended range for DWM ACM)
    if (u_params.display_mode == DISPLAY_SCRGB_FP16) {
        return mul_rm3(xyz_d65_to_rgb_mat(CS_SRGB), xyz);
    }

    // macOS / iOS Extended Linear Display P3 (SDR paper-white P3 canvas parity with Metal v8)
    if (u_params.display_mode == DISPLAY_EXTENDED_LINEAR_P3 ||
        u_params.target_space == CS_EXTENDED_LINEAR_P3) {
        if (u_params.preserve_extended_p3 != 0u) {
            return mul_rm3(xyz_d65_to_rgb_mat(CS_DISPLAY_P3), xyz);
        }
        if (did_proof && proof_cs == CS_DISPLAY_P3) { return proof_lin; }
        return gamut_compress_to_cs(xyz, CS_DISPLAY_P3, u_params.soft_knee);
    }

    if (did_proof && proof_cs == u_params.target_space) {
        return oetf_3(u_params.target_space, proof_lin);
    }
    if (u_params.target_space == CS_REC2020 && u_params.working_space == CS_REC2020) {
        return oetf_3(CS_REC2020, mul_rm3(xyz_d65_to_rgb_mat(CS_REC2020), xyz));
    }
    let dst_lin = gamut_compress_to_cs(xyz, u_params.target_space, u_params.soft_knee);
    return oetf_3(u_params.target_space, dst_lin);
}

// ---------------------------------------------------------------------------
// Entry Point 1: Compute Shader (Texture-to-Texture)
// ---------------------------------------------------------------------------

fn transform_texel(xy : vec2<i32>) -> vec4<f32> {
    let src = textureLoad(t_source, xy, 0);
    return vec4<f32>(apply_output_transform(src.rgb), finite_alpha(src.a));
}

// Round finite f32 values to binary16 before writing. Some backends truncate
// on texture stores, and older Vulkan implementations cannot use quantizeToF16.
// Normal values drop 13 fraction bits with a ties-to-even bias. Subnormals
// are uniformly spaced at 2^-24. Cap finite highlights at the largest half.
fn round_to_half(v : vec4<f32>) -> vec4<f32> {
    let x = clamp(v, vec4<f32>(-65504.0), vec4<f32>(65504.0));
    let bits = bitcast<vec4<u32>>(x);
    let odd = (bits >> vec4<u32>(13u)) & vec4<u32>(1u);
    let normal = bitcast<vec4<f32>>((bits + vec4<u32>(0xfffu) + odd) & vec4<u32>(0xffffe000u));
    let subnormal = round(x * 16777216.0) / 16777216.0;
    return select(normal, subnormal, abs(x) < vec4<f32>(1.0 / 16384.0));
}

@compute @workgroup_size(8, 8, 1)
fn cs_output_transform(@builtin(global_invocation_id) gid : vec3<u32>) {
    if (any(gid.xy >= min(textureDimensions(t_source), textureDimensions(t_out)))) { return; }
    let xy = vec2<i32>(gid.xy);
    textureStore(t_out, xy, round_to_half(transform_texel(xy)));
}

// Optional export and metering path. Hosts bind only the chosen output texture.
@compute @workgroup_size(8, 8, 1)
fn cs_output_transform_f32(@builtin(global_invocation_id) gid : vec3<u32>) {
    if (any(gid.xy >= min(textureDimensions(t_source), textureDimensions(t_out_f32)))) { return; }
    let xy = vec2<i32>(gid.xy);
    textureStore(t_out_f32, xy, transform_texel(xy));
}

// ---------------------------------------------------------------------------
// Entry Point 2: Fullscreen Viewport Fragment Shader (with Split-Compare & Zoom/Pan)
// ---------------------------------------------------------------------------

struct VsOut {
    @builtin(position) pos : vec4<f32>,
    @location(0) uv : vec2<f32>,
};

@vertex
fn vs_fullscreen(@builtin(vertex_index) vid : u32) -> VsOut {
    var positions = array<vec2<f32>, 3>(
        vec2<f32>(-1.0, -1.0),
        vec2<f32>( 3.0, -1.0),
        vec2<f32>(-1.0,  3.0)
    );
    let p = positions[vid];
    var out : VsOut;
    out.pos = vec4<f32>(p, 0.0, 1.0);
    out.uv = vec2<f32>(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
    return out;
}

@fragment
fn fs_output_transform(in_v : VsOut) -> @location(0) vec4<f32> {
    // Aspect-fit + zoom/pan transform
    var centered = in_v.uv - vec2<f32>(0.5, 0.5);
    if (u_params.aspect_ratio > 1.0) {
        centered.y = centered.y * u_params.aspect_ratio;
    } else if (u_params.aspect_ratio > 0.0) {
        centered.x = centered.x / u_params.aspect_ratio;
    }
    let zoom = max(u_params.zoom_scale, 0.05);
    let img_uv = centered / zoom + vec2<f32>(0.5, 0.5) - u_params.pan_offset;

    if (any(img_uv < vec2<f32>(0.0)) || any(img_uv > vec2<f32>(1.0))) {
        return vec4<f32>(0.025, 0.025, 0.025, 1.0); // Neutral darkroom surround
    }

    let use_compare = (u_params.split_ratio >= 0.0) && (in_v.uv.x < u_params.split_ratio);
    let sample_rgba = select(
        textureSampleLevel(t_source, s_linear, img_uv, 0.0),
        textureSampleLevel(t_compare, s_linear, img_uv, 0.0),
        use_compare
    );

    var out_rgb = apply_output_transform(sample_rgba.rgb);

    // Subtle 1px hairline divider on split compare
    if (u_params.split_ratio >= 0.0) {
        let px_dist = abs(in_v.uv.x - u_params.split_ratio) * max(u_params.tex_size.x, 1.0);
        if (px_dist < 1.0) {
            out_rgb = mix(out_rgb, vec3<f32>(0.85), 0.75);
        }
    }
    return vec4<f32>(out_rgb, finite_alpha(sample_rgba.a));
}
