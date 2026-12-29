// ChromaFilm Stage 3 — Apple Silicon Metal 3 First-Principles Physical Film Compute Shaders
//
// Implements all 5 optical & chemical stages strictly matching Python Stage 1 / 2.5:
//   1. Stage 1.2: 33^3 power-warped 81-band natural-material-prior spectral entry
//   2. Stage 1.3: Physical TIR halation pyramid + front-surface Mie optical bloom + emulsion MTF
//   3. Stage 1.4: 10-step coupled Frank-Kamenetzky reaction-diffusion with Lindeberg Bessel heat kernel
//   4. Stage 1.5: Tile-seamless coordinate-deterministic PCG3D Boolean dye-cloud grain + Callier
//   5. Stage 1.6: Full 81-wavelength register-integrated Minilab Scanner & Williams-Clapper Paper
//                 (3-in -> 81-register -> 3-out, zero 81-channel VRAM buffers!)

#include <metal_stdlib>
using namespace metal;

// BEGIN GENERATED COLOR TRANSFORMS
// Generated from core/color/color_spec.json by scripts/gen_color_constants.py. Do not edit.
constant uint KC_CS_SRGB = 0u;
constant uint KC_CS_DISPLAY_P3 = 1u;
constant uint KC_CS_ADOBE_RGB = 2u;
constant uint KC_CS_PROPHOTO_RGB = 3u;
constant uint KC_CS_REC2020 = 4u;
constant uint KC_CS_EXTENDED_LINEAR_P3 = 5u;

constant uint KC_PROOF_OFF = 0u;
constant uint KC_PROOF_SRGB = 1u;
constant uint KC_PROOF_DISPLAY_P3 = 2u;
constant uint KC_PROOF_ADOBE_RGB = 3u;
constant uint KC_PROOF_PROPHOTO_RGB = 4u;
constant uint KC_PROOF_REC2020 = 5u;
constant uint KC_PROOF_CUSTOM_ICC = 6u;

constant uint KC_DISPLAY_STANDARD_SDR = 0u;
constant uint KC_DISPLAY_WIDE_GAMUT_P3 = 1u;
constant uint KC_DISPLAY_EXTENDED_LINEAR_P3 = 2u;
constant uint KC_DISPLAY_SCRGB_FP16 = 3u;
constant uint KC_DISPLAY_MONITOR_ICC_LUT = 4u;

static inline float3 to_xyz_d65(uint cs, float3 v) {
    if (cs == KC_CS_DISPLAY_P3 || cs == KC_CS_EXTENDED_LINEAR_P3) {
        return float3(
            dot(float3(0.4865709486f, 0.2656676932f, 0.1982172852f), v),
            dot(float3(0.2289745641f, 0.6917385218f, 0.0792869141f), v),
            dot(float3(0.0f, 0.0451133819f, 1.0439443689f), v));
    }
    if (cs == KC_CS_ADOBE_RGB) {
        return float3(
            dot(float3(0.5766690429f, 0.1855582379f, 0.1882286462f), v),
            dot(float3(0.2973449753f, 0.6273635663f, 0.0752914585f), v),
            dot(float3(0.0270313614f, 0.0706888525f, 0.9913375368f), v));
    }
    if (cs == KC_CS_PROPHOTO_RGB) {
        return float3(
            dot(float3(0.7555849466f, 0.1127239959f, 0.0821469845f), v),
            dot(float3(0.2683182806f, 0.7151231912f, 0.0165585281f), v),
            dot(float3(0.0039159729f, -0.0129335507f, 1.0980753286f), v));
    }
    if (cs == KC_CS_REC2020) {
        return float3(
            dot(float3(0.6369580483f, 0.1446169036f, 0.1688809752f), v),
            dot(float3(0.262700212f, 0.6779980715f, 0.0593017165f), v),
            dot(float3(0.0f, 0.028072693f, 1.0609850577f), v));
    }
    return float3(
        dot(float3(0.4123907993f, 0.3575843394f, 0.1804807884f), v),
        dot(float3(0.2126390059f, 0.7151686788f, 0.0721923154f), v),
        dot(float3(0.0193308187f, 0.1191947798f, 0.9505321522f), v));
}

static inline float3 kc_from_xyz(uint cs, float3 v) {
    if (cs == KC_CS_DISPLAY_P3 || cs == KC_CS_EXTENDED_LINEAR_P3) {
        return float3(
            dot(float3(2.4934969119f, -0.9313836179f, -0.4027107845f), v),
            dot(float3(-0.8294889696f, 1.7626640603f, 0.0236246858f), v),
            dot(float3(0.0358458302f, -0.0761723893f, 0.956884524f), v));
    }
    if (cs == KC_CS_ADOBE_RGB) {
        return float3(
            dot(float3(2.0415879038f, -0.5650069743f, -0.3447313508f), v),
            dot(float3(-0.9692436363f, 1.8759675015f, 0.0415550574f), v),
            dot(float3(0.0134442806f, -0.1183623922f, 1.0151749944f), v));
    }
    if (cs == KC_CS_PROPHOTO_RGB) {
        return float3(
            dot(float3(1.4032029378f, -0.2230228699f, -0.1016104785f), v),
            dot(float3(-0.5262303212f, 1.4816174226f, 0.0170250891f), v),
            dot(float3(-0.0112022653f, 0.0182464035f, 0.9112472275f), v));
    }
    if (cs == KC_CS_REC2020) {
        return float3(
            dot(float3(1.716651188f, -0.3556707838f, -0.2533662814f), v),
            dot(float3(-0.6666843518f, 1.6164812366f, 0.0157685458f), v),
            dot(float3(0.0176398574f, -0.0427706133f, 0.9421031212f), v));
    }
    return float3(
        dot(float3(3.2409699419f, -1.5373831776f, -0.4986107603f), v),
        dot(float3(-0.9692436363f, 1.8759675015f, 0.0415550574f), v),
        dot(float3(0.0556300797f, -0.2039769589f, 1.0569715142f), v));
}

static inline float3 kc_xyz_lab(float3 v) {
    float3 a = float3(
        dot(float3(0.8190224426f, 0.3619062605f, -0.128873786f), v),
        dot(float3(0.0329836559f, 0.9292868603f, 0.0361446659f), v),
        dot(float3(0.0481771938f, 0.2642395277f, 0.6335478283f), v));
    float3 b = sign(a) * pow(abs(a), float3(1.0 / 3.0));
    return float3(
        dot(float3(0.2104542553f, 0.793617785f, -0.0040720468f), b),
        dot(float3(1.9779984951f, -2.428592205f, 0.4505937099f), b),
        dot(float3(0.0259040371f, 0.7827717662f, -0.808675766f), b));
}

static inline float3 kc_lab_xyz(float3 v) {
    float3 a = float3(
        dot(float3(0.9999999985f, 0.3963377922f, 0.2158037581f), v),
        dot(float3(1.0000000089f, -0.1055613423f, -0.0638541748f), v),
        dot(float3(1.0000000547f, -0.0894841821f, -1.2914855379f), v));
    float3 b = a * a * a;
    return float3(
        dot(float3(1.2268798682f, -0.5578149935f, 0.2813910523f), b),
        dot(float3(-0.0405757473f, 1.1122868054f, -0.0717110581f), b),
        dot(float3(-0.0763729441f, -0.4214933224f, 1.5869240172f), b));
}

static inline float oetf_1(uint cs, float v) {
    if (cs == KC_CS_EXTENDED_LINEAR_P3) { return v; }
    const float x = clamp(v, 0.0f, 1.0f);
    if (cs == KC_CS_ADOBE_RGB) {
        return pow(x, 256.0f / 563.0f);
    }
    if (cs == KC_CS_PROPHOTO_RGB) {
        if (x < 0.001953125f) { return x * 16.0f; }
        return pow(x, 1.0f / 1.8f);
    }
    if (cs == KC_CS_REC2020) {
        if (x < 0.018053968510807f) { return x * 4.5f; }
        return 1.09929682680944f * pow(x, 0.45f) - (1.09929682680944f - 1.0f);
    }
    if (x <= 0.0031308f) { return x * 12.92f; }
    return 1.055f * pow(x, 1.0f / 2.4f) - 0.055f;
}

static inline float3 oetf_3(uint cs, float3 v) { return float3(oetf_1(cs, v.x), oetf_1(cs, v.y), oetf_1(cs, v.z)); }

static inline float kc_decode_srgb_positive(float x) {
    if (x <= 0.04045f) { return x / 12.92f; }
    return pow((x + 0.055f) / 1.055f, 2.4f);
}
static inline float kc_decode_extended_srgb(float v) {
    return copysign(kc_decode_srgb_positive(abs(v)), v);
}
static inline float eotf_1(uint cs, float v) {
    if (cs == KC_CS_EXTENDED_LINEAR_P3) { return v; }
    const float x = clamp(v, 0.0f, 1.0f);
    if (cs == KC_CS_ADOBE_RGB) {
        return pow(x, 563.0f / 256.0f);
    }
    if (cs == KC_CS_PROPHOTO_RGB) {
        if (x < 0.001953125f * 16.0f) { return x / 16.0f; }
        return pow(x, 1.8f);
    }
    if (cs == KC_CS_REC2020) {
        if (x < 4.5f * 0.018053968510807f) { return x / 4.5f; }
        return pow((x + (1.09929682680944f - 1.0f)) / 1.09929682680944f, 1.0f / 0.45f);
    }
    return kc_decode_srgb_positive(x);
}

static inline float3 eotf_3(uint cs, float3 v) { return float3(eotf_1(cs, v.x), eotf_1(cs, v.y), eotf_1(cs, v.z)); }

constant float3 kc_luma_srgb = float3(0.2126390059f, 0.7151686788f, 0.0721923154f);
constant float3 kc_luma_display_p3 = float3(0.2289745641f, 0.6917385218f, 0.0792869141f);
constant float3 kc_luma_adobe_rgb = float3(0.2973449753f, 0.6273635663f, 0.0752914585f);
constant float3 kc_luma_prophoto_rgb = float3(0.2880711282f, 0.7118432178f, 8.5654e-05f);
constant float3 kc_luma_rec2020 = float3(0.262700212f, 0.6779980715f, 0.0593017165f);
constant float kc_soft_knee = 0.96f;
// Frozen precision of v1..v8 film coefficients and v8 proofing.
static inline float3 xyz_from_srgb(float3 v) {
    return float3(dot(float3(0.41239080f, 0.35758434f, 0.18048079f), v),
                  dot(float3(0.21263901f, 0.71516868f, 0.07219232f), v),
                  dot(float3(0.01933082f, 0.11919478f, 0.95053215f), v));
}
static inline float3 srgb_from_xyz(float3 v) {
    return float3(dot(float3(3.24096994f, -1.53738318f, -0.49861076f), v),
                  dot(float3(-0.96924364f, 1.87596750f, 0.04155506f), v),
                  dot(float3(0.05563008f, -0.20397696f, 1.05697151f), v));
}
static inline float3 xyz_from_p3(float3 v) {
    return float3(dot(float3(0.48657095f, 0.26566769f, 0.19821729f), v),
                  dot(float3(0.22897456f, 0.69173852f, 0.07928691f), v),
                  dot(float3(0.00000000f, 0.04511338f, 1.04394437f), v));
}
static inline float3 p3_from_xyz(float3 v) {
    return float3(dot(float3(2.49349691f, -0.93138362f, -0.40271078f), v),
                  dot(float3(-0.82948897f, 1.76266406f, 0.02362469f), v),
                  dot(float3(0.03584583f, -0.07617239f, 0.95688452f), v));
}
static inline float3 xyz_from_adobergb(float3 v) {
    return float3(dot(float3(0.57666904f, 0.18555824f, 0.18822865f), v),
                  dot(float3(0.29734498f, 0.62736357f, 0.07529146f), v),
                  dot(float3(0.02703136f, 0.07068885f, 0.99133754f), v));
}
static inline float3 adobergb_from_xyz(float3 v) {
    return float3(dot(float3(2.04158790f, -0.56500697f, -0.34473135f), v),
                  dot(float3(-0.96924364f, 1.87596750f, 0.04155506f), v),
                  dot(float3(0.01344428f, -0.11836239f, 1.01517499f), v));
}
static inline float3 xyz_from_prophoto(float3 v) {
    return float3(dot(float3(0.75558495f, 0.11272400f, 0.08214698f), v),
                  dot(float3(0.26831828f, 0.71512319f, 0.01655853f), v),
                  dot(float3(0.00391597f, -0.01293355f, 1.09807533f), v));
}
static inline float3 prophoto_from_xyz(float3 v) {
    return float3(dot(float3(1.40320294f, -0.22302287f, -0.10161048f), v),
                  dot(float3(-0.52623032f, 1.48161742f, 0.01702509f), v),
                  dot(float3(-0.01120227f, 0.01824640f, 0.91124723f), v));
}
static inline float3 xyz_from_rec2020(float3 v) {
    return float3(dot(float3(0.63695805f, 0.14461690f, 0.16888098f), v),
                  dot(float3(0.26270021f, 0.67799807f, 0.05930172f), v),
                  dot(float3(0.00000000f, 0.02807269f, 1.06098506f), v));
}
static inline float3 rec2020_from_xyz(float3 v) {
    return float3(dot(float3(1.71665119f, -0.35567078f, -0.25336628f), v),
                  dot(float3(-0.66668435f, 1.61648124f, 0.01576855f), v),
                  dot(float3(0.01763986f, -0.04277061f, 0.94210312f), v));
}
static inline float3 srgb_to_rec2020(float3 v) {
    return float3(dot(float3(0.62740390f, 0.32928304f, 0.04331307f), v),
                  dot(float3(0.06909729f, 0.91954040f, 0.01136232f), v),
                  dot(float3(0.01639144f, 0.08801331f, 0.89559525f), v));
}
static inline float3 rec2020_to_srgb(float3 v) {
    return float3(dot(float3(1.66049100f, -0.58764114f, -0.07284986f), v),
                  dot(float3(-0.12455047f, 1.13289990f, -0.00834942f), v),
                  dot(float3(-0.01815076f, -0.10057890f, 1.11872966f), v));
}
// END GENERATED COLOR TRANSFORMS

// Bit checks remain valid under the release compiler's fast-math assumptions.
static inline float3 finite_rgb(float3 v) {
    return select(v, float3(0.0f), (as_type<uint3>(v) & 0x7f800000u) == 0x7f800000u);
}

static inline float finite_alpha(float a) {
    return (as_type<uint>(a) & 0x7f800000u) == 0x7f800000u ? 1.f : a;
}


// ---------------------------------------------------------------------------
// Shared Parameter Structs (16-byte aligned for clean C/ObjC++ interop)
// ---------------------------------------------------------------------------

struct SpectralEntryParams {
    uint width;
    uint height;
    uint lut_size;
    float inv_grid_power;
    float ev_gain;
    float jpeg_strength;
    uint jpeg_flags; // 1 rim, 2 colour, 4 continuous HDR normalization for all sources
    float _pad2;
    float4 srgb_to_rec2020_r0;
    float4 srgb_to_rec2020_r1;
    float4 srgb_to_rec2020_r2;
};

struct Conv1DParams {
    uint width;
    uint height;
    int radius;
    uint channel_mask; // bit 0=R, 1=G, 2=B, 3=A
};

struct Blend3Params {
    uint width;
    uint height;
    float w0;
    float w1;
    float w2;
    float scale_a;
    float scale_b;
    float edge_reflection;
};

struct HDInitParams {
    uint width;
    uint height;
    uint is_positive;
    uint n_curve;
    float log_e_min;
    float log_e_max;
    float push_stops;
    float gamma_scale;
    float4 pivots;     // xyz = per-channel pivots
    float4 d_min;      // xyz = effective d_min
    float4 d_max;      // xyz = effective d_max
    float4 d_span;     // xyz = effective span
};

struct RDStepParams {
    uint width;
    uint height;
    float dt;
    float beta_c;
    float beta_i;
    float rep_decay;
    float wash_decay;
    float _pad;
    float4 w_row0;
    float4 w_row1;
    float4 w_row2;
};

struct RDCalibParams {
    uint width;
    uint height;
    uint n_wedge;
    uint is_positive;
    float4 d_min;
    float4 d_max;
    float4 d_span;
};

struct GrainSublayerParams {
    uint width;
    uint height;
    uint tile_x0;
    uint tile_y0;
    uint sublayer_idx;
    uint seed;
    uint grain_flags;      // bit 0 = is_bw, bit 1 = is_positive
    float pixel_area_um2;
    float u_start;
    float u_span;
    float cap_weight;
    float cal_gain;
    float4 d_min;
    float4 d_span;
    float4 grain_area_um2; // per channel (R, G, B)
    float4 coverage_coeff; // v1–5 squared kernel norm, v6 Poisson attenuation
    float density_gain;
};

struct CallierParams {
    uint width;
    uint height;
    float collimation;
    float q_factor;
    float d_knee;
    float _pad0;
    float _pad1;
    float _pad2;
};

struct Scanner81Params {
    uint width;
    uint height;
    uint scan_flags;       // bit 0 = is_color_neg, bit 1 = is_bw, bit 2 = is_positive (slide lightbox)
    float slide_gamma;    // lightbox luminance scale through midgray and Dmin
    float eff_gamma;
    float exposure_log10;
    float highlight_rolloff;
    float _pad;
    float4 d_scan_mid;
    float4 color_balance;
    float4 veiling_flare;
    float4 jac_inv_row0;
    float4 jac_inv_row1;
    float4 jac_inv_row2;
    float4 mat_row0;
    float4 mat_row1;
    float4 mat_row2;
    float channel_shoulder;
    float white_start;
    float white_end;
    float white_lead;
    float4 scan_offsets[97];
};

struct PaperWC81Params {
    uint width;
    uint height;
    uint paper_flags;     // bit 0 = is_positive (Ilfochrome reversal paper), bit 1 = is_bw (silver-gelatin)
    uint n_curve;
    uint n_bounce_lut;
    float log_e_min;
    float log_e_max;
    float paper_grade;
    float enlarger_flare;
    float r1_surface;
    float r2_internal;
    float scattering_ratio;
    float oblique_exp;
    float wc_d_max;
    float _pad0;
    float _pad1;
    float4 gain_cmy_ev;   // gain_rgb * 2^(exposure_ev) * 10^(-cmy_head)
    float4 mean_e_raw;    // mean raw enlarger exposure for flare
    float4 xyz_to_srgb_r0;
    float4 xyz_to_srgb_r1;
    float4 xyz_to_srgb_r2;
    float4 paper_x_mid;   // neutral midgray paper log_exposure
    float4 grade_mask;    // optional CMY layer grades and neutral contrast mask
};

// ---------------------------------------------------------------------------
// Helper Functions
// ---------------------------------------------------------------------------

static inline int reflect_index(int i, int n) {
    if (n <= 1) return 0;
    // Matches scipy.ndimage mode="reflect" (d c b a | a b c d | d c b a)
    while (i < 0 || i >= n) {
        if (i < 0) i = -i - 1;
        if (i >= n) i = 2 * n - 1 - i;
    }
    return i;
}

static inline float srgb_encode_1(float x) { return oetf_1(KC_CS_SRGB, x); }
static inline float3 srgb_encode_3(float3 rgb) { return oetf_3(KC_CS_SRGB, rgb); }

static inline float interp_uniform_1d(
    float x,
    float x_min,
    float x_max,
    uint n,
    device const float* table,
    uint stride,
    uint offset
) {
    float t = clamp((x - x_min) / max(x_max - x_min, 1e-6f), 0.0f, 1.0f) * float(n - 1);
    uint idx0 = min(uint(floor(t)), n - 1);
    uint idx1 = min(idx0 + 1, n - 1);
    float frac = t - float(idx0);
    return mix(table[idx0 * stride + offset], table[idx1 * stride + offset], frac);
}

static inline float smoothstep01(float x) {
    float t = clamp(x, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Stateless PCG3D hash for tile-seamless deterministic physical grain
static inline uint3 pcg3d(uint3 v) {
    v = v * 1664525u + 1013904223u;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v ^= v >> 16u;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    return v;
}

static inline float u01_from_u32(uint h) {
    return (float(h >> 8u) + 0.5f) * (1.0f / 16777216.0f);
}

// Fast accurate Poisson sampler matching numpy rng.poisson (Knuth for small lambda,
// Box-Muller Gaussian approximation for lambda >= 24)
static inline float sample_poisson(float lam, uint gx, uint gy, uint key) {
    if (lam <= 1e-7f) return 0.0f;
    if (lam >= 24.0f) {
        uint3 h = pcg3d(uint3(gx, gy, key));
        float u1 = max(u01_from_u32(h.x), 1e-7f);
        float u2 = u01_from_u32(h.y);
        float z = sqrt(-2.0f * log(u1)) * cos(6.28318530718f * u2);
        return max(round(lam + sqrt(lam) * z), 0.0f);
    }
    float L = exp(-lam);
    float p = 1.0f;
    int k = 0;
    uint step = 0u;
    while (p > L && k < 96) {
        k++;
        uint3 h = pcg3d(uint3(gx, gy, key ^ (step * 747796405u + 2891336453u)));
        p *= max(u01_from_u32(h.x), 1e-7f);
        step++;
    }
    return float(max(k - 1, 0));
}

// ---------------------------------------------------------------------------
// Stage 1.2: Single-Pass Rec.2020 Wide-Gamut Power-Warped Spectral Entry
// ---------------------------------------------------------------------------

// JPEG has already passed through a camera tone curve. Place its shadows
// and shoulder before film exposure, keeping linear RGB ratios and endpoints.
// Each pair is (EV, PCHIP tangent per 10 L*) from the JPEG wedge study.
constant float2 jpeg_placement[11] = {
    {0.f, .47f}, {.30f, 0.f}, {.26f, -.05714286f}, {.16f, -.08888889f},
    {.08f, -.096f}, {-.04f, -.14709677f}, {-.23f, -.18486486f},
    {-.41f, -.1008f}, {-.48f, 0.f}, {-.44f, .07333333f}, {0.f, .64f}
};

inline float jpeg_exposure_ev(float3 rgb) {
    float y = saturate(dot(rgb, float3(.2126f, .7152f, .0722f)));
    if (y <= 0.f || y >= 1.f) return 0.f;
    float x = y <= 216.f / 24389.f ? y * (24389.f / 270.f)
                                    : 11.6f * pow(y, 1.f / 3.f) - 1.6f;
    uint i = min(uint(x), 9u);
    float t = x - float(i);
    float2 a = jpeg_placement[i], b = jpeg_placement[i+1];
    return mix(a.x, b.x, t*t*(3.f - 2.f*t)) +
           t*(1.f-t)*((1.f-t)*a.y - t*b.y);
}

// Björn Ottosson OkLab / OkLCH perceptual uniform transforms shared by JPEG entry and grading
static inline float3 lin_srgb_to_oklab(float3 c) {
    float l = 0.4122214708f * c.x + 0.5363325363f * c.y + 0.0514459929f * c.z;
    float m = 0.2119034982f * c.x + 0.6806995451f * c.y + 0.1073969566f * c.z;
    float s = 0.0883024619f * c.x + 0.2817188376f * c.y + 0.6299787005f * c.z;
    float l_ = pow(max(l, 0.0f), 1.0f / 3.0f);
    float m_ = pow(max(m, 0.0f), 1.0f / 3.0f);
    float s_ = pow(max(s, 0.0f), 1.0f / 3.0f);
    return float3(
        0.2104542553f * l_ + 0.7936177850f * m_ - 0.0040720468f * s_,
        1.9779984951f * l_ - 2.4285922050f * m_ + 0.4505937099f * s_,
        0.0259040371f * l_ + 0.7827717662f * m_ - 0.8086757660f * s_
    );
}

static inline float3 oklab_to_lin_srgb(float3 lab) {
    float l_ = lab.x + 0.3963377774f * lab.y + 0.2158037573f * lab.z;
    float m_ = lab.x - 0.1055613458f * lab.y - 0.0638541728f * lab.z;
    float s_ = lab.x - 0.0894841775f * lab.y - 1.2914855480f * lab.z;
    float l = l_ * l_ * l_;
    float m = m_ * m_ * m_;
    float s = s_ * s_ * s_;
    return float3(
        +4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s,
        -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s,
        -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s
    );
}

// Correct only narrow excursions beyond an edge's plateaus. Work in roughly
// display-referred luma so light and dark rims have comparable thresholds.
static inline float jpeg_luma(float3 c) {
    return sqrt(max(0.f, dot(c, float3(.2126f, .7152f, .0722f))));
}

static inline float jpeg_rim(float center, float3 nearSide, float3 farSide) {
    // The two outside samples on each side must support a persistent step.
    // An isolated hair or a thin wire has the same plateau on both sides.
    float a = (nearSide.y + nearSide.z) * .5f;
    float b = (farSide.y + farSide.z) * .5f;
    float step = a - b;
    float contrast = abs(step);
    float dir = sign(step);
    float excursion = (center - a) * dir;
    float variation = max(abs(nearSide.y - nearSide.z), abs(farSide.y - farSide.z));
    float flat = 1.f - smoothstep(.035f, .15f, variation / max(contrast, .05f));
    float edge = smoothstep(.045f, .18f, contrast) *
                 smoothstep(.22f, .8f, (center - farSide.x) * dir / max(contrast, .05f));
    float narrow = 1.f - smoothstep(.20f, .42f, excursion / max(contrast, .05f));
    float local = smoothstep(.001f, .009f, (center - nearSide.x) * dir);
    // If both flanks have a rim, correct more confidently.
    float paired = smoothstep(.003f, .018f, (b - farSide.x) * dir);
    return dir * min(max(excursion, 0.f), .075f) * edge * flat * narrow * local *
           (.48f + .34f * paired);
}

static inline float3 jpeg_dering(texture2d<float, access::read> src, uint2 pos,
                                 uint2 size, float3 rgb) {
    float y = jpeg_luma(rgb);
    float rim = 0.f;
    for (int axis = 0; axis < 2; ++axis) {
        int2 d = axis == 0 ? int2(1, 0) : int2(0, 1);
        if (pos[axis] < 3u || pos[axis] + 3u >= size[axis]) continue;
        float3 left, right;
        for (int k = 1; k <= 3; ++k) {
            left[k-1] = jpeg_luma(src.read(uint2(int2(pos) - d*k)).rgb);
            right[k-1] = jpeg_luma(src.read(uint2(int2(pos) + d*k)).rgb);
        }
        float r = jpeg_rim(y, left, right) + jpeg_rim(y, right, left);
        if (abs(r) > abs(rim)) rim = r;
    }
    if (rim == 0.f) return rgb;
    // Scale all channels together, limiting gain in nearly black noise.
    float gain = clamp(1.f - rim / max(y, .055f), .72f, 1.45f);
    return rgb * (gain * gain);
}

// JPEG-specific compensation for camera colour rendering before film exposure.
// These soft hue bands describe colours, not people or scene semantics.
static inline float3 jpeg_colour(float3 rgb) {
    float3 lab = lin_srgb_to_oklab(rgb);
    float chroma = length(lab.yz);
    float light = smoothstep(.22f, .43f, lab.x) * (1.f - smoothstep(.78f, .95f, lab.x));
    if (chroma <= .011f || light <= 0.f) return rgb;
    float hue = atan2(lab.z, lab.y) * (180.f / M_PI_F);
    float skin = smoothstep(16.f, 33.f, hue) * (1.f - smoothstep(55.f, 76.f, hue)) *
                 smoothstep(.017f, .055f, chroma) * (1.f - smoothstep(.101f, .163f, chroma));
    float green = smoothstep(102.f, 121.f, hue) * (1.f - smoothstep(151.f, 183.f, hue)) *
                  smoothstep(.015f, .054f, chroma) * (1.f - smoothstep(.145f, .204f, chroma));
    if (skin + green <= 0.f) return rgb;
    // Reduce the red bias on cheeks and forearms. Protect saturated reds,
    // yellows, cool green fabrics, near-neutrals and the white point.
    float turn = (6.5f * skin + 7.5f * green) * (M_PI_F / 180.f) * light;
    float2 ab = lab.yz * cos(turn) + float2(-lab.z,lab.y) * sin(turn);
    lab.yz = ab * (1.f + light * (.115f * green - .125f * skin));
    lab.x += light * (.014f * skin + .010f * green);
    float3 corrected = oklab_to_lin_srgb(lab);
    // Fade near the gamut boundary rather than clipping transformed channels.
    float lowest = min(corrected.x, min(corrected.y, corrected.z));
    return mix(rgb, corrected, smoothstep(0.f, .008f, lowest));
}

kernel void k_spectral_entry_3d(
    texture2d<float, access::read> in_rgb [[texture(0)]],
    texture3d<float, access::sample> lut3d [[texture(1)]],
    texture2d<float, access::write> out_exp [[texture(2)]],
    constant SpectralEntryParams& P [[buffer(0)]],
    uint2 gid [[thread_position_in_grid]]
) {
    if (gid.x >= P.width || gid.y >= P.height) return;

    // Preserve negative ExtendedLinearSRGB wide-gamut coordinates (P3 / Sony RAW) by lifting
    // losslessly into Rec.2020 linear space BEFORE non-negative bounding!
    float3 lin_in = in_rgb.read(gid).rgb;
    if (P.jpeg_flags & 1u)
        lin_in = jpeg_dering(in_rgb, gid, uint2(P.width, P.height), lin_in);
    if (P.jpeg_flags & 2u)
        lin_in = jpeg_colour(lin_in);
    if (P.jpeg_strength > 0.f)
        lin_in *= exp2(P.jpeg_strength * jpeg_exposure_ev(lin_in));
    float3 rgb = max(float3(
        dot(P.srgb_to_rec2020_r0.xyz, lin_in),
        dot(P.srgb_to_rec2020_r1.xyz, lin_in),
        dot(P.srgb_to_rec2020_r2.xyz, lin_in)
    ), float3(0.0f));

    float max_c = max(rgb.x, max(rgb.y, rgb.z));
    if (max_c <= 1e-12f) {
        out_exp.write(float4(0.0f), gid);
        return;
    }

    float hdr_scale = (max_c <= 1.0f) ? 1.0f : (max_c * 1.02f);
    if (P.jpeg_flags & 4u) hdr_scale = max(1.0f, max_c);
    // A smooth approach to the LUT boundary removes the cyan discontinuity
    // around unity even for low chroma. Restore the common gain after lookup.
    if ((P.jpeg_flags & 8u) && max_c > .58f) {
        float sat = 1.f - min(rgb.x, min(rgb.y, rgb.z)) / max_c;
        float amount = smoothstep(.25f, .62f, sat);
        float knee = mix(.90f, .74f, amount);
        float width = mix(.08f, .16f, amount);
        float x = max_c - knee;
        float u = clamp(.5f + x / (2.f * width), 0.f, 1.f);
        hdr_scale = x >= width ? max_c / knee : 1.f + (width / knee) * u * u;
    }
    float3 c_norm = clamp(rgb / hdr_scale, 0.0f, 1.0f);
    float3 u = pow(c_norm, float3(P.inv_grid_power));

    // Exact texel-center mapping for hardware trilinear interpolation across [0..N-1]
    float n = float(P.lut_size);
    float3 cell = min(floor(u * (n - 1.0f)), n - 2.0f);
    float3 lo = pow(cell / (n - 1.0f), float3(1.0f / P.inv_grid_power));
    float3 hi = pow((cell + 1.0f) / (n - 1.0f), float3(1.0f / P.inv_grid_power));
    float3 fraction = clamp((c_norm - lo) / (hi - lo), 0.0f, 1.0f);
    constexpr sampler s(coord::normalized, address::clamp_to_edge, filter::linear);
    // Two exterior taps plus one hardware interpolation combine four cubic weights.
    float3 t2 = fraction * fraction;
    float3 t3 = t2 * fraction;
    float3 w0 = -0.5f * fraction + t2 - 0.5f * t3;
    float3 w1 = 1.0f - 2.5f * t2 + 1.5f * t3;
    float3 w2 = 0.5f * fraction + 2.0f * t2 - 1.5f * t3;
    float3 w3 = -0.5f * t2 + 0.5f * t3;
    float3 weights[3] = {w0, w1 + w2, w3};
    float3 nodes[3] = {(cell - 0.5f) / n, (cell + w2 / (w1 + w2) + 0.5f) / n, (cell + 2.5f) / n};
    float4 exp_norm = float4(0.0f);
    for (int r = 0; r < 3; ++r)
        for (int g = 0; g < 3; ++g)
            for (int b = 0; b < 3; ++b)
                exp_norm += weights[r].x * weights[g].y * weights[b].z *
                    lut3d.sample(s, float3(nodes[b].z, nodes[g].y, nodes[r].x));
    out_exp.write(max(exp_norm * hdr_scale * P.ev_gain, float4(0.0f)), gid);
}

// ---------------------------------------------------------------------------
// General Separable 1D Convolution + 2x Pyramid Down/Upsample (Stages 1.3-1.5)
// ---------------------------------------------------------------------------

kernel void k_sep_conv1d_h(
    texture2d<float, access::read> src [[texture(0)]],
    texture2d<float, access::write> dst [[texture(1)]],
    constant float* k1d [[buffer(0)]],
    constant Conv1DParams& P [[buffer(1)]],
    uint2 gid [[thread_position_in_grid]]
) {
    if (gid.x >= P.width || gid.y >= P.height) return;
    int W = int(P.width);
    int r = P.radius;
    float4 acc = float4(0.0f);
    for (int dx = -r; dx <= r; ++dx) {
        int sx = reflect_index(int(gid.x) + dx, W);
        acc += src.read(uint2(uint(sx), gid.y)) * k1d[dx + r];
    }
    float4 orig = src.read(gid);
    float4 out = float4(
        (P.channel_mask & 1u) ? acc.x : orig.x,
        (P.channel_mask & 2u) ? acc.y : orig.y,
        (P.channel_mask & 4u) ? acc.z : orig.z,
        (P.channel_mask & 8u) ? acc.w : orig.w
    );
    dst.write(out, gid);
}

kernel void k_sep_conv1d_v(
    texture2d<float, access::read> src [[texture(0)]],
    texture2d<float, access::write> dst [[texture(1)]],
    constant float* k1d [[buffer(0)]],
    constant Conv1DParams& P [[buffer(1)]],
    uint2 gid [[thread_position_in_grid]]
) {
    if (gid.x >= P.width || gid.y >= P.height) return;
    int H = int(P.height);
    int r = P.radius;
    float4 acc = float4(0.0f);
    for (int dy = -r; dy <= r; ++dy) {
        int sy = reflect_index(int(gid.y) + dy, H);
        acc += src.read(uint2(gid.x, uint(sy))) * k1d[dy + r];
    }
    float4 orig = src.read(gid);
    float4 out = float4(
        (P.channel_mask & 1u) ? acc.x : orig.x,
        (P.channel_mask & 2u) ? acc.y : orig.y,
        (P.channel_mask & 4u) ? acc.z : orig.z,
        (P.channel_mask & 8u) ? acc.w : orig.w
    );
    dst.write(out, gid);
}

// Night 1: quarter-plane positive radial weights, with reflection at frame edges.
// Four symmetric samples per iteration. Axis weights already include multiplicity.
kernel void k_radial_return(texture2d<float, access::read> src [[texture(0)]],
                            texture2d<float, access::write> dst [[texture(1)]],
                            device const float4* weights [[buffer(0)]],
                            constant int& radius [[buffer(1)]],
                            uint2 gid [[thread_position_in_grid]]) {
    int w = int(src.get_width()), h = int(src.get_height());
    if (gid.x >= uint(w) || gid.y >= uint(h)) return;
    float3 sum = 0.f;
    for (int y = 0; y <= radius; ++y) {
        uint top = reflect_index(int(gid.y)-y,h), bottom = reflect_index(int(gid.y)+y,h);
        for (int x = 0; x <= radius; ++x) {
            uint left = reflect_index(int(gid.x)-x,w), right = reflect_index(int(gid.x)+x,w);
            float3 quad = src.read(uint2(left,top)).rgb + src.read(uint2(right,top)).rgb
                        + src.read(uint2(left,bottom)).rgb + src.read(uint2(right,bottom)).rgb;
            sum += quad * weights[y*(radius+1)+x].xyz;
        }
    }
    dst.write(float4(sum,1.f),gid);
}

// Reduce after the spectral response. Last partial blocks replicate the frame edge.
kernel void k_reduce_field(texture2d<float, access::read> src [[texture(0)]],
                           texture2d<float, access::write> dst [[texture(1)]],
                           constant uint* p [[buffer(0)]], uint2 gid [[thread_position_in_grid]]) {
    if (gid.x >= p[5] || gid.y >= p[6]) return;
    uint2 start = uint2(p[0], p[1]) + gid * p[4];
    uint2 hi = uint2(src.get_width(), src.get_height()) - 1u;
    float4 sum = 0.f;
    for (uint j = 0; j < p[4]; ++j)
        for (uint i = 0; i < p[4]; ++i)
            sum += src.read(min(start + uint2(i,j), hi));
    dst.write(sum / float(p[4] * p[4]), gid + uint2(p[2], p[3]));
}

kernel void k_apply_field(texture2d<float, access::read> src [[texture(0)]],
                          texture2d<float, access::sample> field [[texture(1)]],
                          texture2d<float, access::write> dst [[texture(2)]],
                          constant uint4& p [[buffer(0)]], constant float3& direct [[buffer(1)]],
                          uint2 gid [[thread_position_in_grid]]) {
    if (gid.x >= dst.get_width() || gid.y >= dst.get_height()) return;
    constexpr sampler samp(coord::pixel, address::clamp_to_edge, filter::linear);
    float2 xy = (float2(gid + p.xy) + 0.5f) / float(p.z);
    float4 base = src.read(gid);
    float3 value = direct * base.rgb + field.sample(samp, xy).rgb;
    dst.write(float4(max(value, float3(0.f)), base.a), gid);
}

kernel void k_downsample2x(
    texture2d<float, access::read> src [[texture(0)]],
    texture2d<float, access::write> dst [[texture(1)]],
    constant uint2& dst_size [[buffer(0)]],
    uint2 gid [[thread_position_in_grid]]
) {
    if (gid.x >= dst_size.x || gid.y >= dst_size.y) return;
    uint sw = src.get_width();
    uint sh = src.get_height();
    uint x0 = min(gid.x * 2u, sw - 1u);
    uint y0 = min(gid.y * 2u, sh - 1u);
    uint x1 = min(x0 + 1u, sw - 1u);
    uint y1 = min(y0 + 1u, sh - 1u);
    float4 v = 0.25f * (
        src.read(uint2(x0, y0)) + src.read(uint2(x1, y0)) +
        src.read(uint2(x0, y1)) + src.read(uint2(x1, y1))
    );
    dst.write(v, gid);
}

kernel void k_upsample_bilinear(
    texture2d<float, access::read> src [[texture(0)]],
    texture2d<float, access::write> dst [[texture(1)]],
    constant uint4& dst_size [[buffer(0)]],
    uint2 gid [[thread_position_in_grid]]
) {
    if (gid.x >= dst_size.x || gid.y >= dst_size.y) return;
    float sw = float(src.get_width());
    float sh = float(src.get_height());
    float dw = float(dst_size.x);
    float dh = float(dst_size.y);
    float fx = (dw > 1.0f) ? (float(gid.x) * (sw - 1.0f) / (dw - 1.0f)) : 0.0f;
    float fy = (dh > 1.0f) ? (float(gid.y) * (sh - 1.0f) / (dh - 1.0f)) : 0.0f;
    if (dst_size.z != 0u) {
        // A box-filtered texel spans [2i, 2i+1], including odd-sized images.
        fx = max(0.f, 0.5f * float(gid.x) - 0.25f);
        fy = max(0.f, 0.5f * float(gid.y) - 0.25f);
    }
    uint x0 = min(uint(floor(fx)), src.get_width() - 1u);
    uint y0 = min(uint(floor(fy)), src.get_height() - 1u);
    uint x1 = min(x0 + 1u, src.get_width() - 1u);
    uint y1 = min(y0 + 1u, src.get_height() - 1u);
    float wx = fx - float(x0);
    float wy = fy - float(y0);
    float4 c00 = src.read(uint2(x0, y0));
    float4 c10 = src.read(uint2(x1, y0));
    float4 c01 = src.read(uint2(x0, y1));
    float4 c11 = src.read(uint2(x1, y1));
    float4 res = mix(mix(c00, c10, wx), mix(c01, c11, wx), wy);
    dst.write(res, gid);
}

kernel void k_accum_weighted(
    texture2d<float, access::read> a [[texture(0)]],
    texture2d<float, access::read> b [[texture(1)]],
    texture2d<float, access::write> dst [[texture(2)]],
    constant Blend3Params& P [[buffer(0)]],
    uint2 gid [[thread_position_in_grid]]
) {
    if (gid.x >= P.width || gid.y >= P.height) return;
    float4 va = P.scale_a == 0.f ? float4(0.f) : a.read(gid);
    float4 vb = b.read(gid);
    float3 w = float3(P.w0, P.w1, P.w2);
    float3 out = P.scale_a * va.rgb + P.scale_b * (w * vb.rgb);
    dst.write(float4(out, 1.0f), gid);
}

kernel void k_blend_per_channel(
    texture2d<float, access::read> base_tex [[texture(0)]],
    texture2d<float, access::read> halo_tex [[texture(1)]],
    texture2d<float, access::write> dst [[texture(2)]],
    constant Blend3Params& P [[buffer(0)]],
    uint2 gid [[thread_position_in_grid]]
) {
    if (gid.x >= P.width || gid.y >= P.height) return;
    float4 base = base_tex.read(gid);
    float3 b = base.rgb;
    float3 h = max(halo_tex.read(gid).rgb, float3(0.0f));
    float3 s = float3(P.w0, P.w1, P.w2);
    float3 out = max((1.0f - s) * b + s * h, float3(0.0f));

    // Guarded HDR cross-layer optical base reflection (only for remjet-removed films on
    // true high-radiance emitters > 2.6x midgray; overcast skies/white walls stay untouched!)
    if (P.edge_reflection > .5f) {
        // Keep the selected stock's uniform-field cross-layer response. Separate
        // the fraction arriving from brighter neighbors so only edges form a fringe.
        float3 shared = max(min(h,b) - float3(2.6f), float3(0.f));
        float3 edge = max(h - max(b, float3(2.6f)), float3(0.f));
        out.x += .22f * (.70f * shared.y + .30f * shared.z)
              + .086f * (.70f * edge.y + .30f * edge.z);
        out.y += .055f * shared.x + .013f * edge.x;
    } else if (P.scale_a > 1e-4f) {
        float3 ex = max(h - float3(2.6f), float3(0.0f));
        out.x += (0.22f * P.scale_a) * (0.70f * ex.y + 0.30f * ex.z);
        out.y += (0.055f * P.scale_a) * ex.x;
    }
    dst.write(float4(out, base.a), gid);
}

// ---------------------------------------------------------------------------
// Stage 1.4: Coupled Frank-Kamenetzky Reaction-Diffusion Development
// ---------------------------------------------------------------------------

kernel void k_rd_init_lambda(
    texture2d<float, access::read> exp_tex [[texture(0)]],
    texture2d<float, access::write> lam_tex [[texture(1)]],
    texture2d<float, access::write> u_tex [[texture(2)]],
    texture2d<float, access::write> inhib_c_tex [[texture(3)]], // rgb = inhib, a = c_dev
    device const float* hd_curves [[buffer(0)]],               // n_curve * 3
    constant HDInitParams& P [[buffer(1)]],
    uint2 gid [[thread_position_in_grid]]
) {
    if (gid.x >= P.width || gid.y >= P.height) return;
    float4 exposures = max(exp_tex.read(gid), float4(0.0f));
    float3 log_e = log10(max(exposures.rgb, float3(1e-8f)));
    float cyan = exposures.a, green = exposures.g;
    log_e.r -= P.d_span.a * (cyan / (1.0f + cyan) - green / (1.0f + green));

    float3 d_hd;
    float delta_log_e = P.push_stops * 0.30102999566f;
    for (uint c = 0; c < 3; ++c) {
        float x_in = log_e[c];
        float d_val;
        if (fabs(P.push_stops) <= 1e-6f) {
            d_val = interp_uniform_1d(x_in, P.log_e_min, P.log_e_max, P.n_curve, hd_curves, 3, c);
        } else {
            float x_eff = P.pivots[c] + P.gamma_scale * ((x_in + delta_log_e) - P.pivots[c]);
            float d_base = interp_uniform_1d(x_eff, P.log_e_min, P.log_e_max, P.n_curve, hd_curves, 3, c);
            float d_cmin = min(hd_curves[c], hd_curves[(P.n_curve - 1) * 3 + c]);
            float d_cmax = max(hd_curves[c], hd_curves[(P.n_curve - 1) * 3 + c]);
            float u_n = clamp((d_base - d_cmin) / max(d_cmax - d_cmin, 1e-6f), 0.0f, 1.0f);
            if (P.is_positive == 0u) {
                float fog = (0.030f * max(P.push_stops, 0.0f) - 0.012f * max(-P.push_stops, 0.0f)) * pow(1.0f - u_n, 1.5f);
                float dmax_s = (0.045f * P.push_stops) * pow(u_n, 1.5f);
                d_val = max(d_base + fog + dmax_s, 0.02f);
            } else {
                float sf = (-0.055f * max(P.push_stops, 0.0f) + 0.020f * max(-P.push_stops, 0.0f)) * pow(u_n, 1.5f);
                float hl = (-0.008f * P.push_stops) * pow(1.0f - u_n, 1.5f);
                d_val = max(d_base + sf + hl, 0.02f);
            }
        }
        d_hd[c] = d_val;
    }

    float3 u_macro = (P.is_positive != 0u)
        ? clamp((P.d_max.xyz - d_hd) / P.d_span.xyz, 0.0f, 1.0f - 1e-5f)
        : clamp((d_hd - P.d_min.xyz) / P.d_span.xyz, 0.0f, 1.0f - 1e-5f);
    float3 lam = -log(1.0f - u_macro);

    lam_tex.write(float4(lam, 1.0f), gid);
    u_tex.write(float4(0.0f, 0.0f, 0.0f, 1.0f), gid);
    inhib_c_tex.write(float4(0.0f, 0.0f, 0.0f, 1.0f), gid); // inhib = 0, c_dev = 1
}

kernel void k_rd_react_step(
    texture2d<float, access::read> lam_tex [[texture(0)]],
    texture2d<float, access::read> u_in [[texture(1)]],
    texture2d<float, access::read> ic_in [[texture(2)]],
    texture2d<float, access::write> u_out [[texture(3)]],
    texture2d<float, access::write> ic_out [[texture(4)]],
    constant RDStepParams& P [[buffer(0)]],
    uint2 gid [[thread_position_in_grid]]
) {
    if (gid.x >= P.width || gid.y >= P.height) return;
    float3 lam = lam_tex.read(gid).rgb;
    float3 u = u_in.read(gid).rgb;
    float4 ic = ic_in.read(gid);
    float3 inhib = ic.rgb;
    float c_dev = ic.a;

    float3 rate = lam * (c_dev / (1.0f + inhib));
    float3 du = (1.0f - u) * (1.0f - exp(-rate * P.dt));
    u += du;

    float du_mean = (du.x + du.y + du.z) * (1.0f / 3.0f);
    c_dev = 1.0f - (1.0f - c_dev * exp(-P.beta_c * du_mean)) * P.rep_decay;

    float3 di = P.beta_i * float3(
        dot(P.w_row0.xyz, du),
        dot(P.w_row1.xyz, du),
        dot(P.w_row2.xyz, du)
    );
    inhib = (inhib + di) * P.wash_decay;

    u_out.write(float4(u, 1.0f), gid);
    ic_out.write(float4(inhib, c_dev), gid);
}

kernel void k_rd_calibrate_density(
    texture2d<float, access::read> u_tex [[texture(0)]],
    texture2d<float, access::write> density_tex [[texture(1)]],
    device const float* u_ref_tbl [[buffer(0)]],   // n_wedge * 3 (monotonically increasing per channel)
    device const float* u_wedge_tbl [[buffer(1)]], // n_wedge * 3
    constant RDCalibParams& P [[buffer(2)]],
    uint2 gid [[thread_position_in_grid]]
) {
    if (gid.x >= P.width || gid.y >= P.height) return;
    float3 u = u_tex.read(gid).rgb;
    float3 u_cal;

    for (uint c = 0; c < 3; ++c) {
        float val = u[c];
        uint lo = 0;
        uint hi = P.n_wedge - 1;
        if (val <= u_ref_tbl[c]) {
            u_cal[c] = u_wedge_tbl[c];
        } else if (val >= u_ref_tbl[hi * 3 + c]) {
            u_cal[c] = u_wedge_tbl[hi * 3 + c];
        } else {
            while (hi - lo > 1) {
                uint mid = (lo + hi) >> 1;
                if (u_ref_tbl[mid * 3 + c] <= val) lo = mid;
                else hi = mid;
            }
            float r0 = u_ref_tbl[lo * 3 + c];
            float r1 = u_ref_tbl[hi * 3 + c];
            float frac = (r1 > r0 + 1e-12f) ? ((val - r0) / (r1 - r0)) : 0.0f;
            u_cal[c] = mix(u_wedge_tbl[lo * 3 + c], u_wedge_tbl[hi * 3 + c], frac);
        }
    }

    float3 density = (P.is_positive != 0u)
        ? (P.d_max.xyz - P.d_span.xyz * u_cal)
        : (P.d_min.xyz + P.d_span.xyz * u_cal);
    density_tex.write(float4(max(density, float3(0.0f)), 1.0f), gid);
}

// ---------------------------------------------------------------------------
// Stage 1.5: Seamless Coordinate-Deterministic Boolean Dye-Cloud Grain + Callier
// ---------------------------------------------------------------------------

kernel void k_grain_sublayer_sample(
    texture2d<float, access::read> density_tex [[texture(0)]],
    texture2d<float, access::write> theta_real_tex [[texture(1)]],
    texture2d<float, access::write> theta_mean_tex [[texture(2)]],
    constant GrainSublayerParams& P [[buffer(0)]],
    uint2 gid [[thread_position_in_grid]]
) {
    if (gid.x >= P.width || gid.y >= P.height) return;
    bool is_bw = (P.grain_flags & 1u) != 0u;
    float3 d = density_tex.read(gid).rgb;
    if (is_bw) {
        float dm = (d.x + d.y + d.z) * (1.0f / 3.0f);
        d = float3(dm);
    }
    float3 u = clamp((d - P.d_min.xyz) / P.d_span.xyz, 0.0f, 1.0f);
    float3 u_eff = 0.02f + 0.98f * u;

    float3 theta_k, theta_r;
    uint gx = gid.x + P.tile_x0;
    uint gy = gid.y + P.tile_y0;

    for (uint c = 0; c < 3; ++c) {
        if (is_bw && c > 0u) {
            theta_k[c] = theta_k[0];
            theta_r[c] = theta_r[0];
            continue;
        }
        float pk = 0.94f * smoothstep01((u_eff[c] - P.u_start) / P.u_span);
        float tk = -log(max(1.0f - pk, 1e-4f));
        float area = max(P.grain_area_um2[c], 1e-6f);
        float lam = (P.pixel_area_um2 / area) * tk;
        uint key = P.seed * 747796405u + P.sublayer_idx * 2654435761u + c * 2246822519u + 1337u;
        float germs = sample_poisson(lam, gx, gy, key);
        theta_k[c] = tk;
        theta_r[c] = (area / P.pixel_area_um2) * germs;
    }

    theta_real_tex.write(float4(theta_r, 1.0f), gid);
    theta_mean_tex.write(float4(theta_k, 1.0f), gid);
}

constant bool night_grain [[function_constant(1)]];
// Specialize so the optimizer preserves the original accumulation order for historical negatives.
constant bool density_grain [[function_constant(2)]];
kernel void k_grain_sublayer_accum(
    texture2d<float, access::read> theta_smooth_tex [[texture(0)]],
    texture2d<float, access::read> theta_mean_tex [[texture(1)]],
    texture2d<float, access::read> acc_in [[texture(2)]],
    texture2d<float, access::write> acc_out [[texture(3)]],
    texture2d<float, access::read> base_density_tex [[texture(4)]],
    constant GrainSublayerParams& P [[buffer(0)]],
    uint2 gid [[thread_position_in_grid]]
) {
    if (gid.x >= P.width || gid.y >= P.height) return;
    bool is_bw = (P.grain_flags & 1u) != 0u;
    bool is_positive = (P.grain_flags & 2u) != 0u;
    float3 ts = theta_smooth_tex.read(gid).rgb;
    float3 tm = theta_mean_tex.read(gid).rgb;
    float3 prev = acc_in.read(gid).rgb;
    float3 d_base = base_density_tex.read(gid).rgb;
    float3 u_base = clamp((d_base - P.d_min.xyz) / P.d_span.xyz, 0.0f, 1.0f);

    float3 var_t = (P.grain_area_um2.xyz / P.pixel_area_um2) * tm * P.coverage_coeff.xyz;
    float3 exp_m = exp(-tm);
    float3 jensen = 0.5f * exp_m * var_t;
    float3 delta_p = ((1.0f - exp(-ts)) - (1.0f - exp_m)) + jensen;

    if (P.grain_flags & 4u) {
        // coverage_coeff holds the Poisson attenuation coefficient in v6.
        delta_p = exp(-tm * P.coverage_coeff.xyz) - exp(-ts);
    }

    // Authentic negative shadow-midtone granularity envelope with deep-black CMOS-noise guardrail
    float3 fast_env = float3(1.0f);
    if (P.sublayer_idx == 0u && !is_positive) {
        for (uint c = 0; c < 3; ++c) {
            float sr = smoothstep01((u_base[c] - 0.02f) / 0.12f);
            float ht = 1.0f - smoothstep01((u_base[c] - 0.30f) / 0.42f);
            fast_env[c] = 1.0f + 0.42f * sr * ht;
        }
    }

    float3 delta_d = (P.cap_weight * P.cal_gain * P.d_span.xyz) * fast_env * delta_p;
    if (!is_bw) {
        // Density-adaptive organic dye-cloud luminance-chroma coupling (matches grain.py)
        float m_lum = (delta_d.x + delta_d.y + delta_d.z) * (1.0f / 3.0f);
        float u_lum = (u_base.x + u_base.y + u_base.z) * (1.0f / 3.0f);
        float chroma_w = 0.22f + 0.12f * (1.0f - smoothstep01((u_lum - 0.18f) / 0.48f));
        // Reduce independent dye fluctuations in the toe without softening the
        // shared grain field. Original profiles leave the coefficient at unity.
        if (night_grain) {
            chroma_w *= mix(P.coverage_coeff.w, 1.f, smoothstep(0.12f, 0.44f, u_lum));
        }
        delta_d = float3(1.10f * m_lum) + chroma_w * (delta_d - float3(m_lum));
        // Calibrate common density fluctuations at the measured density. Leave the
        // toe, deep shoulder, dye chroma and cloud size intact.
        if (density_grain) {
            float d = dot(d_base, float3(1.f/3.f));
            float band = smoothstep(.77f, 1.07f, d) * (1.f - smoothstep(1.14f, 1.55f, d));
            delta_d += float3(1.10f * m_lum * (P.density_gain - 1.f) * band);
        }
    }

    acc_out.write(float4(max(prev + delta_d, float3(0.0f)), 1.0f), gid);
}

kernel void k_callier_effect(
    texture2d<float, access::read> d_in [[texture(0)]],
    texture2d<float, access::write> d_out [[texture(1)]],
    constant CallierParams& P [[buffer(0)]],
    uint2 gid [[thread_position_in_grid]]
) {
    if (gid.x >= P.width || gid.y >= P.height) return;
    float3 d = max(d_in.read(gid).rgb, float3(0.0f));
    float3 boost = P.collimation * (P.q_factor - 1.0f) * (d / (d + P.d_knee));
    d_out.write(float4(d + d * boost, 1.0f), gid);
}

// Dual-kernel separable diffusion for RD: RGB channels use k_rgb (radius_rgb), Alpha uses k_a (radius_a)
struct DualConv1DParams {
    uint width;
    uint height;
    int radius_rgb;
    int radius_a;
};

kernel void k_sep_dual_conv1d_h(
    texture2d<float, access::read> src [[texture(0)]],
    texture2d<float, access::write> dst [[texture(1)]],
    constant float* k_rgb [[buffer(0)]],
    constant float* k_a [[buffer(1)]],
    constant DualConv1DParams& P [[buffer(2)]],
    uint2 gid [[thread_position_in_grid]]
) {
    if (gid.x >= P.width || gid.y >= P.height) return;
    int W = int(P.width);
    float3 acc_rgb = float3(0.0f);
    int r1 = P.radius_rgb;
    for (int dx = -r1; dx <= r1; ++dx) {
        int sx = reflect_index(int(gid.x) + dx, W);
        acc_rgb += src.read(uint2(uint(sx), gid.y)).rgb * k_rgb[dx + r1];
    }
    float acc_a = 0.0f;
    int r2 = P.radius_a;
    for (int dx = -r2; dx <= r2; ++dx) {
        int sx = reflect_index(int(gid.x) + dx, W);
        acc_a += src.read(uint2(uint(sx), gid.y)).a * k_a[dx + r2];
    }
    dst.write(float4(acc_rgb, acc_a), gid);
}

kernel void k_sep_dual_conv1d_v(
    texture2d<float, access::read> src [[texture(0)]],
    texture2d<float, access::write> dst [[texture(1)]],
    constant float* k_rgb [[buffer(0)]],
    constant float* k_a [[buffer(1)]],
    constant DualConv1DParams& P [[buffer(2)]],
    uint2 gid [[thread_position_in_grid]]
) {
    if (gid.x >= P.width || gid.y >= P.height) return;
    int H = int(P.height);
    float3 acc_rgb = float3(0.0f);
    int r1 = P.radius_rgb;
    for (int dy = -r1; dy <= r1; ++dy) {
        int sy = reflect_index(int(gid.y) + dy, H);
        acc_rgb += src.read(uint2(gid.x, uint(sy))).rgb * k_rgb[dy + r1];
    }
    float acc_a = 0.0f;
    int r2 = P.radius_a;
    for (int dy = -r2; dy <= r2; ++dy) {
        int sy = reflect_index(int(gid.y) + dy, H);
        acc_a += src.read(uint2(gid.x, uint(sy))).a * k_a[dy + r2];
    }
    dst.write(float4(acc_rgb, acc_a), gid);
}

// ---------------------------------------------------------------------------
// Stage 1.6 Shared Filmic Path-to-White & Hue-Preserving Soft Gamut Compression
// ---------------------------------------------------------------------------

constant float LOG2_10 = 3.32192809489f;

static inline float3 soft_gamut_compress_rgb(float3 rgb) {
    float min_c = min(rgb.x, min(rgb.y, rgb.z));
    if (min_c >= 0.0f) return rgb;
    float lum = max(0.2126f * rgb.x + 0.7152f * rgb.y + 0.0722f * rgb.z, 1e-6f);
    float neg_depth = max(-min_c, 0.0f);
    float denom = max(lum - min_c, 1e-6f);
    float alpha_exact = clamp(neg_depth / denom, 0.0f, 1.0f);
    float alpha = clamp(alpha_exact + 0.04f * (1.0f - alpha_exact) * min(neg_depth / 0.05f, 1.0f), 0.0f, 1.0f);
    return max(mix(rgb, float3(lum), alpha), float3(0.0f));
}

// Constant OKLab lightness and hue. Search only out-of-gamut pixels.
// The upper bound can remain open for scanner values awaiting the shoulder.
static inline float3 fit_lab(float3 lab, float upper) {
    float3 rgb = oklab_to_lin_srgb(lab);
    if (all(rgb >= 0.f) && all(rgb <= upper)) return rgb;
    if (lab.x <= 0.f) return float3(0.f);
    if (upper == 1.f && lab.x >= 1.f) return float3(1.f);
    float lo = 0.f, hi = 1.f;
    for (int i=0; i<12; ++i) {
        float t = (lo + hi) * 0.5f;
        float3 v = oklab_to_lin_srgb(float3(lab.x, lab.yz*t));
        if (all(v >= 0.f) && all(v <= upper)) lo = t;
        else hi = t;
    }
    return clamp(oklab_to_lin_srgb(float3(lab.x, lab.yz * lo)), 0.f, upper);
}

static inline float3 fit_rgb(float3 rgb, float upper) {
    if (all(rgb >= 0.f) && all(rgb <= upper)) return rgb;
    float3 lms = float3(dot(rgb, float3(.4122214708f,.5363325363f,.0514459929f)),
                        dot(rgb, float3(.2119034982f,.6806995451f,.1073969566f)),
                        dot(rgb, float3(.0883024619f,.2817188376f,.6299787005f)));
    float3 v = sign(lms) * pow(abs(lms), float3(1.f/3.f));
    return fit_lab(float3(dot(v,float3(.2104542553f,.7936177850f,-.0040720468f)),
                          dot(v,float3(1.9779984951f,-2.4285922050f,.4505937099f)),
                          dot(v,float3(.0259040371f,.7827717662f,-.8086757660f))), upper);
}

static inline float3 scanner_shoulder(float3 rgb, float rolloff) {
    float r = clamp(rolloff, 0.0f, 0.95f);
    float peak = max(rgb.x, max(rgb.y, rgb.z));
    constexpr float knee = 0.58f;
    if (r <= 1e-8f || peak <= knee) return rgb;
    float delta = peak - knee;
    float p = 1.6f - r;
    float mapped = knee + delta / pow(1.0f + pow(delta / (0.995f - knee), p), 1.0f / p);
    return rgb * (mapped / peak);
}

// D65, average surround, adapting luminance 64 cd/m², 20% background.
// These are the fixed viewing parameters of output.py's CAM16-UCS.
constant float CAM_FL = 0.68399038457f;
constant float CAM_AW = 37.1690753022f;
constant float CAM_NBB = 1.00030400456f;
constant float CAM_CZ = 0.69f * 1.92721359550f;
constant float CAM_M_SCALE = 0.89521788481f * 0.90941580807f;

static inline float cam16_p1(float2 hue) {
    float et = 0.25f * (dot(hue, float2(-0.41614684f, -0.90929743f)) + 3.8f);
    return (50000.0f / 13.0f) * CAM_NBB * et;
}

static inline float3 cam16_ucs_from_xyz(float3 xyz) {
    float3 cone = float3(dot(float3(0.41046828f, 0.66504703f, -0.05263827f), xyz),
                         dot(float3(-0.24656591f, 1.18659768f, 0.04517570f), xyz),
                         dot(float3(-0.00193045f, 0.04545414f, 0.88502137f), xyz));
    float3 p = pow(CAM_FL * abs(cone), float3(0.42f));
    float3 a = sign(cone) * 400.0f * p / (27.13f + p) + 0.1f;
    float2 opponent = float2(a.x - (12.0f / 11.0f) * a.y + a.z / 11.0f,
                             (a.x + a.y - 2.0f * a.z) / 9.0f);
    float chroma = length(opponent);
    float2 hue = opponent / max(chroma, 1e-12f);
    float ach = max((dot(a, float3(2.0f, 1.0f, 0.05f)) - 0.305f) * CAM_NBB, 0.0f);
    float j = 100.0f * pow(ach / CAM_AW, CAM_CZ);
    float t = cam16_p1(hue) * chroma / max(dot(a, float3(1.0f, 1.0f, 1.05f)), 1e-12f);
    float m = pow(t, 0.9f) * sqrt(j / 100.0f) * CAM_M_SCALE;
    float mp = log(1.0f + 0.0228f * m) / 0.0228f;
    return float3(1.7f * j / (1.0f + 0.007f * j), mp * hue);
}

static inline float3 srgb_from_cam16(float j, float2 hue, float p1, float mp) {
    if (j <= 1e-12f) return float3(0.0f);
    float m = (exp(0.0228f * mp) - 1.0f) / 0.0228f;
    float t = pow(m / max(sqrt(j / 100.0f) * CAM_M_SCALE, 1e-15f), 1.0f / 0.9f);
    float ach = CAM_AW * pow(j / 100.0f, 1.0f / CAM_CZ);
    float p2 = ach / CAM_NBB + 0.305f;
    float denom = 1403.0f * p1 + t * dot(float2(671.0f, 6588.0f), hue);
    float2 op = (abs(denom) > 1e-15f) ? (1403.0f * t * p2 / denom) * hue : float2(0.0f);
    float3 a = (460.0f * p2 + float3(dot(float2(451.0f, 288.0f), op),
                                     dot(float2(-891.0f, -261.0f), op),
                                     dot(float2(-220.0f, -6300.0f), op))) / 1403.0f - 0.1f;
    float3 x = min(abs(a), 399.999f);
    float3 cone = sign(a) * pow(27.13f * x / (400.0f - x), float3(1.0f / 0.42f)) / CAM_FL;
    return float3(dot(float3(5.32520308f, -4.27913382f, -0.02823477f), cone),
                  dot(float3(-1.05434816f, 2.17674895f, -0.12686719f), cone),
                  dot(float3(0.00762211f, -0.22237357f, 1.20609361f), cone));
}

static inline float3 slide_cam16_gamut(float3 rgb, float rolloff) {
    float3 xyz = max(xyz_from_srgb(rgb), float3(0.0f));
    constexpr float knee = 0.72f, headroom = 0.992f - knee;
    if (xyz.y > knee) {
        float d = xyz.y - knee;
        float gain = 1.0f / max(3.2f * rolloff, 0.35f);
        xyz *= (knee + headroom * d / (d + headroom * gain)) / xyz.y;
    }
    float3 after_shoulder = srgb_from_xyz(xyz);
    if (all(after_shoulder >= 0.04f) && all(after_shoulder <= 0.96f)) return after_shoulder;
    float3 jab = cam16_ucs_from_xyz(xyz);
    float mp = length(jab.yz);
    if (mp <= 1e-7f) return clamp(after_shoulder, 0.0f, 1.0f);
    float jp = clamp(jab.x, 0.0f, 99.6f);
    float j = jp / (1.7f - 0.007f * jp);
    float2 hue = jab.yz / mp;
    float p1 = cam16_p1(hue);
    float lo = 0.0f, hi = max(mp * 1.15f, 65.0f);
    for (uint i = 0; i < 16; ++i) {
        float mid = 0.5f * (lo + hi);
        float3 probe = srgb_from_cam16(j, hue, p1, mid);
        if (all(probe >= -1e-6f) && all(probe <= 1.0f + 1e-6f)) lo = mid;
        else hi = mid;
    }
    float bound = max(lo * 0.998f, 1e-8f);
    float mk = 0.8f * bound;
    float span = max(bound - mk, 1e-8f);
    if (mp > mk) mp = mk + span * (mp - mk) / (mp - mk + span);
    return clamp(srgb_from_cam16(j, hue, p1, mp), 0.0f, 1.0f);
}

// ---------------------------------------------------------------------------
// v8 Wide-Gamut Working Space (Rec.2020 D65) & Multi-Space Output Transform Helpers
// ---------------------------------------------------------------------------

// Compile-time specialization so v1-v7 preserves bit-for-bit identical machine code under fast-math.
constant bool wide_gamut [[function_constant(3)]];

// Keep the old precomposed OkLab approximation for the calibrated film fit
// and the v8 replay path. v9 grading derives both directions from D65 XYZ.
static inline float3 lin_rec2020_to_oklab(float3 c) {
    float3 lms = float3(
        dot(float3(0.61675579f, 0.36019840f, 0.02304581f), c),
        dot(float3(0.26513306f, 0.63583936f, 0.09902757f), c),
        dot(float3(0.10010263f, 0.20390652f, 0.69599085f), c)
    );
    float3 v = sign(lms) * pow(abs(lms), float3(1.0f / 3.0f));
    return float3(
        dot(float3(0.2104542553f, +0.7936177850f, -0.0040720468f), v),
        dot(float3(1.9779984951f, -2.4285922050f, +0.4505937099f), v),
        dot(float3(0.0259040371f, +0.7827717662f, -0.8086757660f), v)
    );
}

static inline float3 oklab_to_lin_rec2020(float3 lab) {
    float l_ = lab.x + 0.3963377774f * lab.y + 0.2158037573f * lab.z;
    float m_ = lab.x - 0.1055613458f * lab.y - 0.0638541728f * lab.z;
    float s_ = lab.x - 0.0894841775f * lab.y - 1.2914855480f * lab.z;
    float l = l_ * l_ * l_;
    float m = m_ * m_ * m_;
    float s = s_ * s_ * s_;
    return float3(
        +2.13990674f * l - 1.24638951f * m + 0.10648277f * s,
        -0.88473586f * l + 2.16323098f * m - 0.27849512f * s,
        -0.04857376f * l - 0.45450314f * m + 1.50307690f * s
    );
}

static inline float3 xyz_to_oklab(float3 xyz) {
    float3 lms = float3(
        dot(float3(+0.81902244f, +0.36190626f, -0.12887378f), xyz),
        dot(float3(+0.03298367f, +0.92928685f, +0.03614467f), xyz),
        dot(float3(+0.04817720f, +0.26423952f, +0.63354783f), xyz)
    );
    float3 v = sign(lms) * pow(abs(lms), float3(1.0f / 3.0f));
    return float3(
        dot(float3(0.2104542553f, +0.7936177850f, -0.0040720468f), v),
        dot(float3(1.9779984951f, -2.4285922050f, +0.4505937099f), v),
        dot(float3(0.0259040371f, +0.7827717662f, -0.8086757660f), v)
    );
}

static inline float3 oklab_to_xyz(float3 lab) {
    float l_ = lab.x + 0.3963377774f * lab.y + 0.2158037573f * lab.z;
    float m_ = lab.x - 0.1055613458f * lab.y - 0.0638541728f * lab.z;
    float s_ = lab.x - 0.0894841775f * lab.y - 1.2914855480f * lab.z;
    float l = l_ * l_ * l_;
    float m = m_ * m_ * m_;
    float s = s_ * s_ * s_;
    return float3(
        +1.22687987f * l - 0.55781500f * m + 0.28139105f * s,
        -0.04057576f * l + 1.11228683f * m - 0.07171107f * s,
        -0.07637295f * l - 0.42149332f * m + 1.58692402f * s
    );
}

static inline float3 grade_lab_rec2020(float3 rgb, bool current) {
    return current ? kc_xyz_lab(to_xyz_d65(KC_CS_REC2020, rgb)) : lin_rec2020_to_oklab(rgb);
}

static inline float3 grade_rgb_rec2020(float3 lab, bool current) {
    return current ? kc_from_xyz(KC_CS_REC2020, kc_lab_xyz(lab)) : oklab_to_lin_rec2020(lab);
}

static inline float3 fit_lab_rec2020(float3 lab, float upper, bool current = false) {
    constexpr float kEps = 1e-5f;
    float3 rgb = grade_rgb_rec2020(lab, current);
    if (all(rgb >= -kEps) && all(rgb <= upper + kEps)) return clamp(rgb, 0.f, upper);
    if (lab.x <= 0.f) return float3(0.f);
    if (upper == 1.f && lab.x >= 1.f) return float3(1.f);
    float lo = 0.f, hi = 1.f;
    for (int i = 0; i < 16; ++i) {
        float t = (lo + hi) * 0.5f;
        float3 v = grade_rgb_rec2020(float3(lab.x, lab.yz * t), current);
        if (all(v >= -1e-6f) && all(v <= upper + 1e-6f)) lo = t;
        else hi = t;
    }
    return clamp(grade_rgb_rec2020(float3(lab.x, lab.yz * lo), current), 0.f, upper);
}

static inline float3 fit_rgb_rec2020(float3 rgb, float upper) {
    constexpr float kEps = 1e-5f;
    if (all(rgb >= -kEps) && all(rgb <= upper + kEps)) return clamp(rgb, 0.f, upper);
    return fit_lab_rec2020(lin_rec2020_to_oklab(rgb), upper);
}

// v8 Optical Film Darkroom: silky perceptual chroma cushion in constant-hue/lightness OkLCH.
// Leaves all natural colors & skin tones (< 0.84 of Display P3 gamut) 100% untouched, while
// giving extreme high-chroma edges an organic analog roll-off instead of hard gamut clipping.
static inline float3 film_chroma_cushion_rec2020(float3 rgb2020) {
    float3 safe = fit_rgb_rec2020(rgb2020, 1.0f);
    float3 xyz = xyz_from_rec2020(safe);
    float3 lab = xyz_to_oklab(xyz);
    if (dot(lab.yz, lab.yz) <= 1e-10f || lab.x <= 1e-5f || lab.x >= 0.9999f) return safe;
    constexpr float knee = 0.84f;
    constexpr float inv_knee = 1.0f / knee;
    constexpr float kEps = 1e-5f;
    float3 p3_probe = p3_from_xyz(oklab_to_xyz(float3(lab.x, lab.yz * inv_knee)));
    if (all(p3_probe >= -kEps) && all(p3_probe <= 1.0f + kEps)) return safe;
    float3 p3_cur = p3_from_xyz(xyz);
    bool inside_p3 = all(p3_cur >= -kEps) && all(p3_cur <= 1.0f + kEps);
    float lo = inside_p3 ? 1.0f : 0.0f;
    float hi = inside_p3 ? inv_knee : 1.0f;
    for (int i = 0; i < 14; ++i) {
        float mid = 0.5f * (lo + hi);
        float3 v = p3_from_xyz(oklab_to_xyz(float3(lab.x, lab.yz * mid)));
        if (all(v >= -kEps) && all(v <= 1.0f + kEps)) lo = mid;
        else hi = mid;
    }
    float t_bound = max(lo, 1e-5f);
    float r = 1.0f / t_bound;
    if (r <= knee) return safe;
    constexpr float span = 1.0f - knee;
    float r_new = knee + span * (r - knee) / ((r - knee) + span);
    float t_new = min(r_new * t_bound, t_bound);
    return fit_rgb_rec2020(rec2020_from_xyz(oklab_to_xyz(float3(lab.x, lab.yz * t_new))), 1.0f);
}

static inline float3 scanner_shoulder_v8(float3 rgb, float rolloff) {
    float r = clamp(rolloff, 0.0f, 0.95f);
    float peak = max(rgb.x, max(rgb.y, rgb.z));
    constexpr float knee = 0.32f;
    constexpr float ceiling = 0.955f;
    if (r <= 1e-8f || peak <= knee) return rgb;
    float delta = peak - knee;
    float p = clamp(1.48f - 0.85f * r, 0.70f, 1.40f);
    float mapped = knee + delta / pow(1.0f + pow(delta / (ceiling - knee), p), 1.0f / p);
    return rgb * (mapped / peak);
}

static inline float3 rec2020_from_cam16(float j, float2 hue, float p1, float mp) {
    if (j <= 1e-12f) return float3(0.0f);
    float m = (exp(0.0228f * mp) - 1.0f) / 0.0228f;
    float t = pow(m / max(sqrt(j / 100.0f) * CAM_M_SCALE, 1e-15f), 1.0f / 0.9f);
    float ach = CAM_AW * pow(j / 100.0f, 1.0f / CAM_CZ);
    float p2 = ach / CAM_NBB + 0.305f;
    float denom = 1403.0f * p1 + t * dot(float2(671.0f, 6588.0f), hue);
    float2 op = (abs(denom) > 1e-15f) ? (1403.0f * t * p2 / denom) * hue : float2(0.0f);
    float3 a = (460.0f * p2 + float3(dot(float2(451.0f, 288.0f), op),
                                     dot(float2(-891.0f, -261.0f), op),
                                     dot(float2(-220.0f, -6300.0f), op))) / 1403.0f - 0.1f;
    float3 x = min(abs(a), 399.999f);
    float3 cone = sign(a) * pow(27.13f * x / (400.0f - x), float3(1.0f / 0.42f)) / CAM_FL;
    return float3(dot(float3(+2.99420429f, -1.97761039f, -0.00725024f), cone),
                  dot(float3(-0.60147200f, +1.70340535f, -0.10490643f), cone),
                  dot(float3(+0.00131741f, -0.07771501f, +1.06854290f), cone));
}

static inline float3 slide_cam16_gamut_rec2020(float3 rgb_srgb, float rolloff) {
    float3 xyz = max(xyz_from_srgb(rgb_srgb), float3(0.0f));
    constexpr float knee = 0.72f, headroom = 0.992f - knee;
    if (xyz.y > knee) {
        float d = xyz.y - knee;
        float gain = 1.0f / max(3.2f * rolloff, 0.35f);
        xyz *= (knee + headroom * d / (d + headroom * gain)) / xyz.y;
    }
    float3 after_shoulder = rec2020_from_xyz(xyz);
    if (all(after_shoulder >= 0.04f) && all(after_shoulder <= 0.96f)) return after_shoulder;
    float3 jab = cam16_ucs_from_xyz(xyz);
    float mp = length(jab.yz);
    if (mp <= 1e-7f) return clamp(after_shoulder, 0.0f, 1.0f);
    float jp = clamp(jab.x, 0.0f, 99.6f);
    float j = jp / (1.7f - 0.007f * jp);
    float2 hue = jab.yz / mp;
    float p1 = cam16_p1(hue);
    float lo = 0.0f, hi = max(mp * 1.15f, 80.0f);
    for (uint i = 0; i < 16; ++i) {
        float mid = 0.5f * (lo + hi);
        float3 probe = rec2020_from_cam16(j, hue, p1, mid);
        if (all(probe >= -1e-6f) && all(probe <= 1.0f + 1e-6f)) lo = mid;
        else hi = mid;
    }
    float bound = max(lo * 0.998f, 1e-8f);
    float mk = 0.8f * bound;
    float span = max(bound - mk, 1e-8f);
    if (mp > mk) mp = mk + span * (mp - mk) / (mp - mk + span);
    return clamp(rec2020_from_cam16(j, hue, p1, mp), 0.0f, 1.0f);
}

// ---------------------------------------------------------------------------
// Stage 1.6A: Full 81-Wavelength Register-Integrated Minilab Scanner & Slide Lightbox
// ---------------------------------------------------------------------------

static inline float3 srgb_decode_3(float3 c);

// Frozen P5 scan, fitted to display RGB pairs. See calibration/portra400.
// Interpolate between six hue directions around the median channel.
static inline float3 portra_scan_1(float3 c) {
    float mid = max(min(c.r, c.g), min(max(c.r, c.g), c.b));
    float t = 4.f * mid * (1.f - mid);
    float3 high = max(c - mid, 0.f);
    float3 low = max(mid - c, 0.f);
    float3 delta = high.r * float3(-0.149449f, -0.034122f, -0.054376f)
        + high.g * float3(0.013318f, -0.072641f, 0.011894f)
        + high.b * float3(-0.026319f, -0.003508f, -0.069240f)
        + low.r * float3(-0.020039f, 0.040107f, -0.030253f)
        + low.g * float3(-0.013114f, 0.003506f, -0.033284f)
        + low.b * float3(0.039698f, -0.046828f, -0.008528f);
    float chroma = max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b));
    delta *= smoothstep(0.05f, 0.30f, chroma);
    // Preserve warm midtones where the red sector would darken skin or orange.
    float spread = c.r - c.b;
    float hue = (c.g - c.b) / max(spread, 1e-5f);
    float warm = smoothstep(0.035f, 0.18f, spread) * smoothstep(0.02f, 0.17f, hue)
               * (1.f - smoothstep(0.54f, 0.80f, hue));
    delta = mix(delta, t * float3(0.016f, 0.f, 0.f), warm);
    float3 room = select(1.f - c, c, delta < 0.f);
    float3 excess = max(abs(delta) - 0.8f * room, 0.f);
    return clamp(c + delta - sign(delta) * excess * excess / max(excess + 0.2f * room, 1e-8f), 0.f, 1.f);
}

kernel void k_output_scanner_81(
    texture2d<float, access::read> density_tex [[texture(0)]],
    texture2d<float, access::write> out_srgb_tex [[texture(1)]],
    texture2d<float, access::write> out_lin_tex [[texture(2)]],
    constant float4* film_dye_eff [[buffer(0)]],      // 81 entries in constant L1 cache
    constant float* film_base [[buffer(1)]],          // 81 entries in constant L1 cache
    constant float4* scan_resp [[buffer(2)]],         // 81 entries: scanner LED/CCD OR fused slide lightbox sRGB weights
    constant Scanner81Params& P [[buffer(3)]],
    uint2 gid [[thread_position_in_grid]]
) {
    if (gid.x >= P.width || gid.y >= P.height) return;
    float3 d_neg = max(density_tex.read(gid).rgb, float3(0.0f));
    bool is_bw = (P.scan_flags & 2u) != 0u;
    bool is_positive = (P.scan_flags & 4u) != 0u;

    // Exact 81-wavelength spectral integration entirely in GPU registers using 1-cycle hardware exp2!
    float3 raw_scan = float3(0.0f);
    for (uint w = 0; w < 81; ++w) {
        float spec_d = dot(d_neg, film_dye_eff[w].xyz) + film_base[w];
        float t_w = exp2(-max(spec_d, 0.0f) * LOG2_10);
        raw_scan = fma(float3(t_w), scan_resp[w].xyz, raw_scan);
    }

    float3 lin_out;
    if (is_positive) {
        float3 balance = clamp(P.color_balance.xyz, -0.35f, 0.35f);
        float3 balanced = raw_scan * exp2((P.exposure_log10 + balance) * LOG2_10);
        const float3 y_weights(0.21263901f, 0.71516868f, 0.07219232f);
        float y = max(dot(balanced, y_weights), 1e-8f);
        float3 toned = balanced * pow(y / 0.184f, P.slide_gamma - 1.0f);
        float sw = clamp(1.0f - dot(toned, y_weights) / 0.184f, 0.0f, 1.0f);
        toned += sw * sw * sw * max(P.veiling_flare.xyz, float3(0.0f));
        if (wide_gamut) {
            lin_out = slide_cam16_gamut_rec2020(toned, max(P.highlight_rolloff, 0.24f));
        } else {
            lin_out = slide_cam16_gamut(toned, max(P.highlight_rolloff, 0.24f));
        }
    } else {
        float3 d_scan = -log10(max(raw_scan, float3(1e-8f)));
        float3 dd = d_scan - P.d_scan_mid.xyz;
        float3 log_rel = float3(
            dot(P.jac_inv_row0.xyz, dd),
            dot(P.jac_inv_row1.xyz, dd),
            dot(P.jac_inv_row2.xyz, dd)
        );

        if (P.scan_flags & 16u) {
            float x = clamp(48.f + (16.f/3.f)*(log_rel.x+log_rel.y+log_rel.z), 0.f, 96.f);
            uint i = min(uint(x),95u);
            log_rel += mix(P.scan_offsets[i].xyz, P.scan_offsets[i+1u].xyz, x-float(i));
        }
        float3 log_toned = P.eff_gamma * (log_rel + P.exposure_log10 + P.color_balance.xyz);

        float3 lin_unmixed = 0.184f * exp2(clamp(log_toned, float3(-5.0f), float3(2.5f)) * LOG2_10);

        float3 lin_mat;
        if (!is_bw) {
            float3 m_rgb = float3(
                dot(P.mat_row0.xyz, lin_unmixed),
                dot(P.mat_row1.xyz, lin_unmixed),
                dot(P.mat_row2.xyz, lin_unmixed)
            );
            if (wide_gamut) {
                lin_mat = fit_rgb_rec2020(srgb_to_rec2020(m_rgb), 1.e20f);
            } else {
                lin_mat = (P.scan_flags & 8u) ? fit_rgb(m_rgb, 1.e20f) : soft_gamut_compress_rgb(m_rgb);
            }
        } else {
            float lum = (lin_unmixed.x + lin_unmixed.y + lin_unmixed.z) * (1.0f / 3.0f);
            lin_mat = float3(max(lum, 0.0f));
        }

        float3 rolled = wide_gamut
            ? scanner_shoulder_v8(lin_mat, P.highlight_rolloff)
            : scanner_shoulder(lin_mat, P.highlight_rolloff);
        if (P.channel_shoulder > 0.0f) {
            float3 independent = wide_gamut
                ? float3(scanner_shoulder_v8(lin_mat.xxx, P.highlight_rolloff).x,
                         scanner_shoulder_v8(lin_mat.yyy, P.highlight_rolloff).x,
                         scanner_shoulder_v8(lin_mat.zzz, P.highlight_rolloff).x)
                : float3(scanner_shoulder(lin_mat.xxx, P.highlight_rolloff).x,
                         scanner_shoulder(lin_mat.yyy, P.highlight_rolloff).x,
                         scanner_shoulder(lin_mat.zzz, P.highlight_rolloff).x);
            rolled = mix(rolled, independent, P.channel_shoulder);
        }

        // Peak-channel compression alone can darken bright neutrals when the
        // layers saturate at different rates. Follow the geometric mean of the
        // unmixed exposures through the same shoulder, without lifting shadows.
        if (P.white_end > P.white_start) {
            float e = log2(.184f) + dot(log_toned, float3(LOG2_10 / 3.f));
            // A leading channel can reach the shoulder long before the mean.
            float peak = log2(.184f) + max(log_toned.x, max(log_toned.y, log_toned.z)) * LOG2_10;
            // As two channels approach saturation, a roll-off based solely
            // on the strongest one can dim the second. Give the near-peak
            // layers more of their own shoulder, retaining weak-channel color.
            if (peak > .30f) {
                float3 ratio = lin_mat / max(max(lin_mat.x, lin_mat.y), max(lin_mat.z, 1.e-6f));
                float3 individual = wide_gamut
                    ? float3(scanner_shoulder_v8(lin_mat.xxx, P.highlight_rolloff).x,
                             scanner_shoulder_v8(lin_mat.yyy, P.highlight_rolloff).x,
                             scanner_shoulder_v8(lin_mat.zzz, P.highlight_rolloff).x)
                    : float3(scanner_shoulder(lin_mat.xxx, P.highlight_rolloff).x,
                             scanner_shoulder(lin_mat.yyy, P.highlight_rolloff).x,
                             scanner_shoulder(lin_mat.zzz, P.highlight_rolloff).x);
                float3 w = (.08f + .92f * ratio * sqrt(ratio)) * smoothstep(.30f, 2.10f, peak);
                rolled = mix(rolled, individual, w);
            }
            float start = P.white_start - clamp(peak - e - P.white_lead, 0.f, 1.25f);
            if (e > start) {
                float3 white = wide_gamut
                    ? scanner_shoulder_v8(float3(exp2(min(e, 10.f))), P.highlight_rolloff)
                    : scanner_shoulder(float3(exp2(min(e, 10.f))), P.highlight_rolloff);
                rolled = mix(rolled, white, smoothstep(start, P.white_end, e));
            }
        }

        // Physical highlight dye convergence: gentle desaturation in upper shoulder (v8)
        if (wide_gamut && !is_bw) {
            float y_hi = dot(rolled, float3(0.26270021f, 0.67799807f, 0.05930172f));
            float hi_desat = 0.16f * smoothstep(0.56f, 0.96f, y_hi);
            rolled = mix(rolled, float3(y_hi), hi_desat);
        }

        // Balanced minilab darkroom black anchor (deep velvety blacks without crushing emulsion toe)
        float lum_pre = wide_gamut
            ? (0.26270021f * rolled.x + 0.67799807f * rolled.y + 0.05930172f * rolled.z)
            : (0.2126f * rolled.x + 0.7152f * rolled.y + 0.0722f * rolled.z);
        float u_toe = clamp(lum_pre / 0.14f, 0.0f, 1.0f);
        float one_m_u = 1.0f - u_toe;
        float toe_scale = 1.0f - (wide_gamut ? 0.18f : 0.26f) * (one_m_u * one_m_u);
        rolled *= toe_scale;
        float lum_est = lum_pre * toe_scale;

        // Strictly non-negative optical veiling flare in deep shadows (zero black-crushing!)
        float sw = clamp(1.0f - lum_est / 0.184f, 0.0f, 1.0f);
        float sw3 = sw * sw * sw;
        float3 flare = wide_gamut ? max(P.veiling_flare.xyz, float3(0.0008f)) : max(P.veiling_flare.xyz, float3(0.0f));
        if (is_bw) flare = float3(dot(flare, float3(1.0f / 3.0f)));
        lin_out = rolled * (1.0f - sw3 * flare) + sw3 * flare;
    }

    if (wide_gamut) {
        // Only v8 applies a Display-P3 shoulder before the destination is known.
        if (!is_positive) lin_out = (is_bw || (P.scan_flags & 128u))
            ? fit_rgb_rec2020(lin_out, 1.f) : film_chroma_cushion_rec2020(lin_out);
        if (P.scan_flags & 32u) {
            float3 lin_s = fit_rgb(rec2020_to_srgb(lin_out), 1.f);
            float3 scan_s = portra_scan_1(srgb_encode_3(lin_s));
            float3 lin_2020 = fit_rgb_rec2020(srgb_to_rec2020(srgb_decode_3(scan_s)), 1.f);
            out_srgb_tex.write(float4(srgb_encode_3(lin_2020), 1.f), gid);
            if (P._pad > 0.5f) out_lin_tex.write(float4(lin_2020, 1.f), gid);
            return;
        }
    } else {
        if ((P.scan_flags & 8u) && !is_positive) lin_out = fit_rgb(lin_out, 1.f);
        if (P.scan_flags & 32u) {
            float3 scan = portra_scan_1(srgb_encode_3(lin_out));
            out_srgb_tex.write(float4(scan, 1.f), gid);
            if (P._pad > 0.5f) out_lin_tex.write(float4(srgb_decode_3(scan), 1.f), gid);
            return;
        }
    }
    out_srgb_tex.write(float4(srgb_encode_3(lin_out), 1.0f), gid);
    if (P._pad > 0.5f) {
        out_lin_tex.write(float4(lin_out, 1.0f), gid);
    }
}

// ---------------------------------------------------------------------------
// Stage 1.6B: Full 81-Wavelength Register-Integrated Williams-Clapper Paper
// ---------------------------------------------------------------------------

// Keep the original fast-math instruction path for previously saved prints.
constant bool use_endura [[function_constant(0)]];
kernel void k_output_paper_wc_81(
    texture2d<float, access::read> density_tex [[texture(0)]],
    texture2d<float, access::write> out_srgb_tex [[texture(1)]],
    texture2d<float, access::write> out_lin_tex [[texture(2)]],
    constant float4* film_dye_eff [[buffer(0)]],         // 81 entries
    constant float* film_base [[buffer(1)]],             // 81 entries
    constant float4* enl_x_psens [[buffer(2)]],          // 81 entries
    constant float4* paper_dye_rg [[buffer(3)]],         // 81 entries
    constant float* paper_curves [[buffer(4)]],          // n_curve * 3
    device const float* wc_bounce_lut [[buffer(5)]],     // 2048 entries
    constant float4* view_x_cmf [[buffer(6)]],           // 81 entries
    constant PaperWC81Params& P [[buffer(7)]],
    uint2 gid [[thread_position_in_grid]]
) {
    if (gid.x >= P.width || gid.y >= P.height) return;
    float3 d_neg = max(density_tex.read(gid).rgb, float3(0.0f));

    // Pass 1 (in registers): Negative transmittance -> Enlarger -> Paper RGB Exposure
    float3 e_raw = float3(0.0f);
    for (uint w = 0; w < 81; ++w) {
        float spec_d = dot(d_neg, film_dye_eff[w].xyz) + film_base[w];
        float t_w = exp2(-max(spec_d, 0.0f) * LOG2_10);
        e_raw = fma(float3(t_w), enl_x_psens[w].xyz, e_raw);
    }

    if (P.enlarger_flare > 0.0f) {
        e_raw = (1.0f - P.enlarger_flare) * e_raw + P.enlarger_flare * P.mean_e_raw.xyz;
    }

    float3 e_paper = max(e_raw * P.gain_cmy_ev.xyz, float3(1e-10f));
    bool is_pos = (P.paper_flags & 1u) != 0u;
    bool is_bw = (P.paper_flags & 2u) != 0u;
    bool is_transmission = (P.paper_flags & 4u) != 0u;
    if (wide_gamut && !is_pos && !is_bw && !is_transmission && P._pad1 > 0.0f) {
        // Physical darkroom paper pre-flash: tiny uniform exposure lifts bright highlight toe
        // smoothly into creamy paper white without touching midtones or shadows.
        e_paper += exp2(P.paper_x_mid.xyz * LOG2_10) * P._pad1;
    }
    float3 log_e_p;
    if (is_pos) {
        // Positive-to-positive Ilfochrome/Cibachrome dye-bleach reversal paper around neutral x_mid
        float3 x_mid = P.paper_x_mid.xyz;
        log_e_p = x_mid - 0.63f * (log10(e_paper) - x_mid) * P.paper_grade;
    } else if (is_bw) {
        // Silver-gelatin monochrome reflection paper preserving authentic paper substrate tone
        float3 x_mid = P.paper_x_mid.xyz;
        float delta_bw = dot(log10(e_paper) - x_mid, float3(1.0f / 3.0f));
        log_e_p = x_mid + float3(delta_bw) * P.paper_grade;
    } else if (wide_gamut && !is_transmission) {
        // v8 Physical Darkroom Soft Contrast Mask + Symmetric Optical Dye Separation:
        // Separates neutral luminance compression from symmetric RGB dye-coupler chroma
        // (chroma_d has zero mean -> strictly preserves D65 neutral axis with zero hue twist).
        // Protects both deep shadows (neutral > 0.46) and bright sky/skin highlights (neutral < -0.16)
        // while delivering lush Supra-Endura-grade 3D color density and velvety black floor.
        float3 delta = log10(e_paper) - P.paper_x_mid.xyz;
        float neutral = dot(delta, float3(1.0f / 3.0f));
        float3 chroma_d = delta - float3(neutral);
        float neutral_m = neutral;
        constexpr float k_sh = 0.46f, h_sh = 0.50f;
        constexpr float k_hi = 0.16f, h_hi = 0.44f;
        if (neutral > k_sh) {
            float d = neutral - k_sh;
            neutral_m = k_sh + (d * h_sh) * rsqrt(h_sh * h_sh + d * d);
        } else if (neutral < -k_hi) {
            float d = -k_hi - neutral;
            neutral_m = -(k_hi + (d * h_hi) * rsqrt(h_hi * h_hi + d * d));
        }
        // Taper chroma boost gently in extreme shadows & highlights so darks stay clean and whites stay pure
        float chroma_env = 1.0f + 0.18f * exp(-2.2f * neutral * neutral);
        log_e_p = P.paper_x_mid.xyz + float3(neutral_m) * P.paper_grade
                + chroma_d * (P.paper_grade * chroma_env);
    } else if (use_endura) {
        // Mask only the negative's neutral density, leaving operator trims intact.
        float3 dose = log10(max(e_raw / P.mean_e_raw.xyz, float3(1e-10f)));
        float neutral = dot(dose, float3(1.0f / 3.0f));
        float3 delta = log10(e_paper) - P.paper_x_mid.xyz;
        log_e_p = P.paper_x_mid.xyz + (delta - P.grade_mask.w * neutral) * P.grade_mask.xyz;
    } else {
        log_e_p = P.paper_x_mid.xyz + (log10(e_paper) - P.paper_x_mid.xyz) * P.paper_grade;
    }

    float3 d_paper;
    float inv_span = 1.0f / max(P.log_e_max - P.log_e_min, 1e-6f);
    for (uint c = 0; c < 3; ++c) {
        float t = clamp((log_e_p[c] - P.log_e_min) * inv_span, 0.0f, 1.0f) * float(P.n_curve - 1u);
        uint i0 = min(uint(floor(t)), P.n_curve - 1u);
        uint i1 = min(i0 + 1u, P.n_curve - 1u);
        d_paper[c] = mix(paper_curves[i0 * 3u + c], paper_curves[i1 * 3u + c], t - float(i0));
    }

    // Pass 2 (in registers): Exact Williams-Clapper (1953) + Kubelka-Munk + Saunderson -> XYZ D65
    float3 xyz_d65 = float3(0.0f);
    float s_r = P.scattering_ratio;
    float r1 = (wide_gamut && !is_transmission) ? max(P.r1_surface, 0.0028f) : P.r1_surface;
    float r2 = P.r2_internal;
    float inv_dmax = float(P.n_bounce_lut - 1u) / max(P.wc_d_max, 1e-6f);
    float oblique_log2 = -P.oblique_exp * LOG2_10;
    float3 d_pos = max(d_paper, float3(0.0f));

    for (uint w = 0; w < 81; ++w) {
        float4 pd = paper_dye_rg[w];
        float rg = pd.w;
        float d_single = 0.5f * (is_bw ? d_pos.g : dot(d_pos, pd.xyz));
        if (is_transmission) {
            float t = rg * exp2(-2.0f * d_single * LOG2_10);
            xyz_d65 = fma(float3(t), view_x_cmf[w].xyz, xyz_d65);
            continue;
        }
        float r_clear = rg * exp2(d_single * oblique_log2);

        float r_pass = r_clear;
        if (s_r > 1e-6f) {
            float k_m = 2.302585093f * max(d_single, 0.0f);
            float b_tilde = sqrt(k_m * k_m + 2.0f * k_m * s_r);
            float r_zero_k = (rg + s_r * (1.0f - rg)) / (1.0f + s_r * (1.0f - rg));
            float r_inf = s_r / max(s_r + k_m + b_tilde, 1e-12f);
            float e_term = exp(-2.0f * min(b_tilde, 250.0f));
            float om = 1.0f - rg * r_inf;
            float substrate_term = (rg - r_inf) * e_term;
            float num_km = r_inf * om + substrate_term;
            float den_km = max(om + r_inf * substrate_term, 1e-12f);
            float r_km = (k_m <= 1e-11f) ? r_zero_k : num_km / den_km;
            float r_bl = rg * exp2(-2.0f * d_single * LOG2_10);
            r_pass = min(r_clear + max(r_km - r_bl, 0.0f) * exp(-0.35f * d_single), 1.0f);
        }

        // Lookup exact 64-angle Fresnel hemisphere bounce B(d_single)
        float b_bounce = 0.0f;
        if (d_single < P.wc_d_max) {
            float pos = max(d_single, 0.0f) * inv_dmax;
            uint i0 = min(uint(floor(pos)), P.n_bounce_lut - 1u);
            uint i1 = min(i0 + 1u, P.n_bounce_lut - 1u);
            b_bounce = mix(wc_bounce_lut[i0], wc_bounce_lut[i1], pos - float(i0));
        }

        float denom = max(1.0f - rg * b_bounce, 1e-12f);
        float r_body = ((1.0f - r2) * r_pass) / denom;
        float r_total = clamp(r1 + (1.0f - r1) * r_body, 0.0f, 1.0f);

        xyz_d65 = fma(float3(r_total), view_x_cmf[w].xyz, xyz_d65);
    }

    float3 lin_srgb_raw = float3(
        dot(P.xyz_to_srgb_r0.xyz, xyz_d65),
        dot(P.xyz_to_srgb_r1.xyz, xyz_d65),
        dot(P.xyz_to_srgb_r2.xyz, xyz_d65)
    );
    float3 lin_srgb = wide_gamut
        ? ((is_bw || (P.paper_flags & 32u)) ? fit_rgb_rec2020(lin_srgb_raw, 1.f) : film_chroma_cushion_rec2020(lin_srgb_raw))
        : ((P.paper_flags & 8u) ? fit_rgb(lin_srgb_raw, 1.f) : soft_gamut_compress_rgb(lin_srgb_raw));

    out_srgb_tex.write(float4(srgb_encode_3(lin_srgb), 1.0f), gid);
    if (P._pad0 > 0.5f) {
        out_lin_tex.write(float4(lin_srgb, 1.0f), gid);
    }
}

// ---------------------------------------------------------------------------
// Stage C: Layer 2 Sub-Millisecond Post-Develop Color Grading (Metal 3)
// Strictly runs AFTER Stage B physical darkroom output (never pollutes film!)
// ---------------------------------------------------------------------------

struct PostGradingParams {
    uint width;
    uint height;
    uint tile_x0;
    uint tile_y0;
    uint full_width;
    uint full_height;
    uint curve_enabled;
    uint perceptual;
    float temp;
    float tint;
    float exposure_ev;
    float contrast;
    float highlights;
    float shadows;
    float whites;
    float blacks;
    float vibrance;
    float saturation;
    float vignette_amount;
    float vignette_feather;
    float4 wheel_shadows;
    float4 wheel_midtones;
    float4 wheel_highlights;
    float4 hsl_hue_0;
    float4 hsl_hue_1;
    float4 hsl_sat_0;
    float4 hsl_sat_1;
    float4 hsl_lum_0;
    float4 hsl_lum_1;
    float texture;
    float clarity;
    float dehaze;
    float sharpen;
    float luma_nr;
    float chroma_nr;
    float blending;
    float balance;
    float vignette_mid;
    float vignette_round;
    float vignette_protect;
    float point_h;
    float point_s;
    float point_l;
    float range_h;
    float range_s;
    float range_l;
    float shift_h;
    float shift_s;
    float shift_l;
    float light_curve;
    float diagnostic;
    float global_wheel[4];
    float mist_amount;
    float mist_radius;
    float mist_threshold;
    float mist_warmth;
    float flash_amount;
    float flash_falloff;
    uint mask_count;
};

static inline float srgb_decode_1(float c) { return kc_decode_srgb_positive(max(c, 0.0f)); }

static inline float3 srgb_decode_3(float3 c) {
    return float3(srgb_decode_1(c.x), srgb_decode_1(c.y), srgb_decode_1(c.z));
}

static inline float3 rgb_to_hsl_cf(float3 c) {
    float maxc = max(c.x, max(c.y, c.z));
    float minc = min(c.x, min(c.y, c.z));
    float d = maxc - minc;
    float l = 0.5f * (maxc + minc);
    float s = 0.0f;
    float h = 0.0f;
    if (d > 1e-6f) {
        s = d / max(1.0f - fabs(2.0f * l - 1.0f), 1e-6f);
        if (maxc == c.x) {
            h = (c.y - c.z) / d + (c.y < c.z ? 6.0f : 0.0f);
        } else if (maxc == c.y) {
            h = (c.z - c.x) / d + 2.0f;
        } else {
            h = (c.x - c.y) / d + 4.0f;
        }
        h *= 60.0f;
    }
    return float3(h, clamp(s, 0.0f, 1.0f), clamp(l, 0.0f, 1.0f));
}

static inline float hue_to_rgb_cf(float p, float q, float t) {
    if (t < 0.0f) t += 1.0f;
    if (t > 1.0f) t -= 1.0f;
    if (t < 1.0f / 6.0f) return p + (q - p) * 6.0f * t;
    if (t < 0.5f) return q;
    if (t < 2.0f / 3.0f) return p + (q - p) * (2.0f / 3.0f - t) * 6.0f;
    return p;
}

static inline float3 hsl_to_rgb_cf(float3 hsl) {
    float h = fract(hsl.x / 360.0f);
    float s = clamp(hsl.y, 0.0f, 1.0f);
    float l = clamp(hsl.z, 0.0f, 1.0f);
    if (s <= 1e-6f) return float3(l);
    float q = (l < 0.5f) ? (l * (1.0f + s)) : (l + s - l * s);
    float p = 2.0f * l - q;
    return float3(
        hue_to_rgb_cf(p, q, h + 1.0f / 3.0f),
        hue_to_rgb_cf(p, q, h),
        hue_to_rgb_cf(p, q, h - 1.0f / 3.0f)
    );
}

static inline float3 wheel_tint_vec(float2 xy) {
    float mag = min(length(xy), 1.0f);
    if (mag < 1e-5f) return float3(0.0f);
    float th = atan2(xy.y, xy.x);
    return mag * float3(cos(th), cos(th - 2.0943951f), cos(th + 2.0943951f));
}

static inline float sample_curve_lut(constant float* lut, uint offset, float x) {
    float p = clamp(x, 0.0f, 1.0f) * 255.0f;
    uint i0 = min(uint(floor(p)), 255u);
    uint i1 = min(i0 + 1u, 255u);
    return mix(lut[offset + i0], lut[offset + i1], p - float(i0));
}

// All neighborhoods read the immutable print, never a previously graded tile.
// The largest footprint is 24 px. Keep it inside the export halo.
static inline float3 grade_detail(texture2d<float, access::read> src, uint2 id,
                                  float3 c, constant PostGradingParams& P) {
    const float3 Y = wide_gamut ? float3(0.26270021f, 0.67799807f, 0.05930172f) : float3(.2126f,.7152f,.0722f);
    float y = dot(c,Y);
    int2 edge = int2(P.width,P.height)-1;
    if (P.luma_nr>0 || P.chroma_nr>0 || P.sharpen>0 || P.texture!=0) {
        float3 sum = 0;
        float weights = 0, nearY = 0, middleY = 0;
        int stride = clamp(int(max(P.full_width,P.full_height)/1400u),1,4);
        for (int j=-2; j<=2; ++j) for (int i=-2; i<=2; ++i) {
            int2 d = int2(i,j);
            float3 n = src.read(uint2(clamp(int2(id)+d,int2(0),edge))).rgb;
            float dy = dot(n,Y)-y;
            float w = exp2(-float(i*i+j*j)*.32f-dy*dy*150.f);
            sum += w*n; weights += w;
            if (abs(i)<=1 && abs(j)<=1) nearY += dot(n,Y)/9.f;
            if (P.texture!=0)
                middleY += dot(src.read(uint2(clamp(int2(id)+stride*d,int2(0),edge))).rgb,Y)/25.f;
        }
        float3 avg = sum/weights;
        float change = dot(avg,Y)-y;
        c += P.luma_nr*change + P.chroma_nr*(avg-c-change);
        float detail = y-nearY;
        c += (1.f-.8f*P.luma_nr)*P.sharpen*1.5f*detail*smoothstep(.004f,.03f,abs(detail));
        c += P.texture*(nearY-middleY)*1.8f*(1.f-smoothstep(.08f,.25f,abs(nearY-middleY)));
    }
    if (P.clarity!=0 || P.dehaze!=0) {
        int stride = clamp(int(max(P.full_width,P.full_height)/460u),1,8);
        float avg = 0, weights=0, dark=1;
        for (int j=-3; j<=3; ++j) for (int i=-3; i<=3; ++i) {
            float3 n = src.read(uint2(clamp(int2(id)+stride*int2(i,j),int2(0),edge))).rgb;
            float dy=dot(n,Y)-y;
            float w=exp2(-float(i*i+j*j)*.18f-dy*dy*10.f);
            avg+=w*dy; weights+=w;
            dark=min(dark,min(n.x,min(n.y,n.z)));
        }
        c -= P.clarity*avg/weights*1.6f*4.f*y*(1.f-y);
        float fog=P.dehaze*(.09f+.42f*dark);
        c=(c-.92f*fog)/max(.4f,1.f-fog);
    }
    return saturate(c);
}

// Positions use oriented image fractions. Radius uses the shorter side.
typedef struct CFMask {
    float kind, inverse, opacity, feather, x, y, u, v;
    float low, high, red, green, blue, tolerance;
    float ev, contrast, highlights, shadows, temp, tint, saturation;
    uint enabled;
    uint raster_offset, raster_width, raster_height;
} CFMask;
typedef struct CFSegment {
    float x, y, u, v, radius, softness, flow;
    uint stroke;
} CFSegment;

// Source coordinates include the tile origin. Sample coverage at pixel centers.
static inline float selection_sample(device const uchar* data, uint2 dim, float2 p) {
    p=clamp(p,float2(0),float2(dim-1u));
    uint2 a=uint2(p), b=min(dim-1u,a+1u);
    float2 f=fract(p);
    return mix(mix(float(data[a.y*dim.x+a.x]),float(data[a.y*dim.x+b.x]),f.x),
               mix(float(data[b.y*dim.x+a.x]),float(data[b.y*dim.x+b.x]),f.x),f.y)/255.f;
}

static inline float mask_weight(device const CFMask& m,float2 uv,float2 size,float3 base,
        device const CFSegment* strokes,device const uint* grid,uint index) {
    float a=0, f=max(.001f,m.feather);
    float2 p=uv-float2(m.x,m.y);
    if (m.kind==1) {
        float2 axis=(float2(m.u,m.v)-float2(m.x,m.y))*size;
        float t=dot(p*size,axis)/max(dot(axis,axis),.001f);
        a=1.f-smoothstep(.5f-.5f*f,.5f+.5f*f,t);
    } else if (m.kind==2) {
        a=1.f-smoothstep(1.f-f,1.f,length(p/max(float2(m.u,m.v),float2(.001f))));
    } else if (m.kind==3) {
        float l=dot(base, wide_gamut ? float3(0.26270021f, 0.67799807f, 0.05930172f) : float3(.2126f,.7152f,.0722f));
        a=smoothstep(m.low-.25f*f,m.low,l)*(1.f-smoothstep(m.high,m.high+.25f*f,l));
    } else if (m.kind==4) {
        float3 target=lin_srgb_to_oklab(srgb_decode_3(float3(m.red,m.green,m.blue)));
        float3 base_lab=wide_gamut ? lin_rec2020_to_oklab(srgb_decode_3(base)) : lin_srgb_to_oklab(srgb_decode_3(base));
        float d=distance(base_lab,target);
        a=1.f-smoothstep(m.tolerance*(1.f-f),m.tolerance,d);
    }
    if (m.kind>=5 && m.raster_width && m.raster_height) {
        auto data=reinterpret_cast<device const uchar*>(grid+m.raster_offset);
        uint2 dim=uint2(m.raster_width,m.raster_height);
        float2 pos=uv*float2(dim)-.5f;
        if (m.feather==0) a=selection_sample(data,dim,pos);
        else {
            // Binomial filter over the original soft matte, before additive/eraser strokes.
            float step=m.feather*float(min(dim.x,dim.y))*.003f;
            constexpr float weights[]={1,4,6,4,1};
            for(int y=-2;y<=2;y++) for(int x=-2;x<=2;x++)
                a+=selection_sample(data,dim,pos+float2(x,y)*step)*weights[x+2]*weights[y+2]/256.f;
        }
    }
    // Same-stroke joints never accumulate extra opacity.
    uint cell=index*256u+min(uint(uv.y*16),15u)*16u+min(uint(uv.x*16),15u);
    uint start=grid[cell], end=grid[cell+1];
    float2 scale=size/min(size.x,size.y);
    for(uint j=start;j<end;){
        uint id=strokes[grid[j]].stroke;
        float coverage=0,flow=0;
        do {
            CFSegment b=strokes[grid[j++]];
            float2 q=(uv-float2(b.x,b.y))*scale;
            float2 axis=(float2(b.u,b.v)-float2(b.x,b.y))*scale;
            float t=saturate(dot(q,axis)/max(dot(axis,axis),1e-10f));
            float d=length(q-t*axis)/b.radius;
            coverage=max(coverage,1.f-smoothstep(1.f-max(.001f,b.softness),1.f,d));
            flow=b.flow;
        } while(j<end && strokes[grid[j]].stroke==id);
        a=mix(a,flow<0?0.f:1.f,coverage*abs(flow));
    }
    return (m.inverse>0?1.f-a:a)*m.opacity;
}

static inline float3 local_adjust(float3 c,device const CFMask& m) {
    const float3 Y_w = wide_gamut ? float3(0.26270021f, 0.67799807f, 0.05930172f) : float3(.2126f,.7152f,.0722f);
    float y=dot(c,Y_w);
    float ev=m.ev+1.25f*(m.highlights*y*y+m.shadows*(1-y)*(1-y));
    float3 wb=float3(.25f*m.temp+.1f*m.tint,-.16f*m.tint,-.25f*m.temp+.1f*m.tint);
    float3 t=saturate(srgb_encode_3(srgb_decode_3(c)*exp2(wb+ev)));
    t-=.145f*m.contrast*sin(6.2831853f*t);
    return saturate(mix(float3(dot(t,Y_w)),t,1.f+m.saturation));
}

// Match encode_linear_preview_to_srgb_jpeg, without its JPEG or 8-bit quantization.
kernel void k_original(texture2d<float,access::read> src [[texture(0)]],
                       texture2d<float,access::write> dst [[texture(1)]],
                       constant float& rawGain [[buffer(0)]], uint2 gid [[thread_position_in_grid]]) {
    if (gid.x>=src.get_width() || gid.y>=src.get_height()) return;
    if (wide_gamut) {
        float3 c = fit_rgb_rec2020(srgb_to_rec2020(src.read(gid).rgb), 1.e20f);
        if (rawGain > 0.f) {
            c *= rawGain;
            float3 d = max(c - 0.75f, 0.f);
            c = min(c, 0.75f) + 0.25f * d / (d + 0.35f);
        }
        c = fit_rgb_rec2020(c, 1.f);
        dst.write(float4(srgb_encode_3(c), 1.f), gid);
        return;
    }
    float3 c=max(src.read(gid).rgb,0.f);
    if (rawGain>0) {
        c*=rawGain;
        float3 d=max(c-.75f,0.f);
        c=min(c,.75f)+.25f*d/(d+.35f);
    }
    dst.write(float4(srgb_encode_3(c),1),gid);
}

kernel void k_post_grading(
    texture2d<float, access::read> src_srgb [[texture(0)]],
    texture2d<float, access::write> dst_srgb [[texture(1)]],
    constant PostGradingParams& P [[buffer(0)]],
    constant float* curve_luts [[buffer(1)]], // 5 * 256 floats: master, r, g, b, lightness
    device const CFMask* masks [[buffer(2)]],
    device const CFSegment* strokes [[buffer(3)]],
    device const uint* grid [[buffer(4)]],
    uint2 gid [[thread_position_in_grid]]
) {
    if (gid.x >= P.width || gid.y >= P.height) return;

    float3 srgb = clamp(src_srgb.read(gid).rgb, float3(0.0f), float3(1.0f));
    srgb = grade_detail(src_srgb, gid, srgb, P);
    if (P.diagnostic==1) { dst_srgb.write(float4(srgb,1),gid); return; }
    float3 lin = srgb_decode_3(srgb);

    const bool current = (P.perceptual & 4u) != 0u;
    const float3 luma_w = current ? kc_luma_rec2020 :
        (wide_gamut ? float3(0.26270021f, 0.67799807f, 0.05930172f) : float3(0.2126f, 0.7152f, 0.0722f));

    // 1. White balance (Temp / Tint) in linear light with luma preservation
    if (fabs(P.temp) > 1e-5f || fabs(P.tint) > 1e-5f) {
        float t = clamp(P.temp, -1.0f, 1.0f) * 0.24f;
        float g = clamp(P.tint, -1.0f, 1.0f) * 0.18f;
        float3 wb = float3(exp2(t + 0.35f * g), exp2(-0.65f * g), exp2(-t + 0.35f * g));
        float wb_lum = dot(wb, luma_w);
        lin *= wb / max(wb_lum, 1e-5f);
    }

    // 2. Post-print exposure trim (EV)
    if (fabs(P.exposure_ev) > 1e-5f) {
        lin *= exp2(clamp(P.exposure_ev, -2.5f, 2.5f));
    }

    // 3. Smooth zonal tonal recovery (Highlights / Shadows / Whites / Blacks)
    if (fabs(P.highlights) > 1e-5f || fabs(P.shadows) > 1e-5f ||
        fabs(P.whites) > 1e-5f || fabs(P.blacks) > 1e-5f) {
        float y = max(dot(lin, luma_w), 1e-6f);
        float l_p = srgb_encode_1(clamp(y, 0.0f, 1.0f));
        float w_sh = pow(1.0f - l_p, 2.2f);
        float w_hi = pow(l_p, 2.2f);
        float w_bk = pow(1.0f - l_p, 4.0f);
        float w_wh = pow(l_p, 4.0f);
        float ev_delta = P.shadows * 1.15f * w_sh
                       + P.highlights * 1.05f * w_hi
                       + P.whites * 0.85f * w_wh
                       + P.blacks * 0.85f * w_bk;
        float gain = exp2(clamp(ev_delta, -2.2f, 2.2f));
        lin *= gain;
        // Soft shoulder compression above 0.92 when lifting highlights/whites
        float max_c = max(lin.x, max(lin.y, lin.z));
        if (max_c > 0.92f) {
            float over = max_c - 0.92f;
            float comp = 0.92f + 0.08f * (1.0f - exp(-over / 0.16f));
            lin *= comp / max_c;
        }
    }

    // Encode back to perceptual sRGB for contrast, color wheels, HSL, vibrance & curves
    float3 c = clamp(srgb_encode_3(max(lin, float3(0.0f))), float3(0.0f), float3(1.0f));

    // 4. Filmic monotonic S-curve Contrast (exact pivot at 0.5, zero endpoint clipping)
    if (fabs(P.contrast) > 1e-5f) {
        float k = clamp(P.contrast, -1.0f, 1.0f) * 0.145f;
        c = clamp(c - k * sin(6.2831853f * c), float3(0.0f), float3(1.0f));
    }

    // 5. 3-Way Color Wheels (Lift / Gamma / Gain)
    if (length(P.wheel_shadows.xyz) > 1e-5f ||
        length(P.wheel_midtones.xyz) > 1e-5f ||
        length(P.wheel_highlights.xyz) > 1e-5f) {
        float lum = dot(c, luma_w);
        lum = saturate(lum + P.balance * lum * (1.f-lum) * 1.6f);
        float w_s = (1.0f - lum) * (1.0f - lum);
        float w_m = 4.0f * lum * (1.0f - lum);
        float w_h = lum * lum;
        if (P.blending!=0) {
            float3 weights=pow(float3(w_s,w_m,w_h),float3(exp2(-P.blending*1.6f)));
            weights *= (w_s+w_m+w_h)/max(dot(weights,float3(1)),1e-6f);
            w_s=weights.x; w_m=weights.y; w_h=weights.z;
        }
        float3 delta = w_s * (wheel_tint_vec(P.wheel_shadows.xy) * 0.22f + P.wheel_shadows.z * 0.16f)
                     + w_m * (wheel_tint_vec(P.wheel_midtones.xy) * 0.22f + P.wheel_midtones.z * 0.16f)
                     + w_h * (wheel_tint_vec(P.wheel_highlights.xy) * 0.22f + P.wheel_highlights.z * 0.16f);
        c = clamp(c + delta, float3(0.0f), float3(1.0f));
    }

    float3 wheel = float3(P.global_wheel[0],P.global_wheel[1],P.global_wheel[2]);
    if (length(wheel)>1e-5f) c=saturate(c+wheel_tint_vec(wheel.xy)*.22f+wheel.z*.16f);
    if (P.diagnostic==2) { dst_srgb.write(float4(c,1),gid); return; }
    // A point selection is evaluated before the fixed eight bands. Hue is circular.
    if (P.range_h>0 && (P.diagnostic==4 || P.shift_h!=0 || P.shift_s!=0 || P.shift_l!=0)) {
        float3 c_key = wide_gamut ? srgb_encode_3(fit_rgb(rec2020_to_srgb(srgb_decode_3(c)), 1.f)) : c;
        float3 hsl=rgb_to_hsl_cf(c_key);
        float angle=abs(hsl.x-P.point_h);
        float3 dist=float3(min(angle,360.f-angle),abs(hsl.y-P.point_s),abs(hsl.z-P.point_l));
        float3 t=1.f-smoothstep(float3(.3f),float3(1),dist/float3(P.range_h,P.range_s,P.range_l));
        float w=t.x*t.y*t.z;
        if (P.diagnostic==4) {
            dst_srgb.write(float4(mix(float3(dot(c,luma_w)*.26f),c,w),1),gid);
            return;
        }
        if (w>0) {
            if (wide_gamut) {
                float3 lab = grade_lab_rec2020(srgb_decode_3(c), current);
                float C = length(lab.yz);
                float ch_ang = atan2(lab.z, lab.y) + P.shift_h * (60.0f * 0.0174532925f) * w;
                float C_new = max(C * (1.0f + P.shift_s * 0.85f * w), 0.0f);
                float L_new = clamp(lab.x + P.shift_l * 0.28f * w * (1.0f - fabs(2.0f * lab.x - 1.0f)), 0.0f, 1.0f);
                float3 target = float3(L_new, C_new * cos(ch_ang), C_new * sin(ch_ang));
                c = clamp(srgb_encode_3(fit_lab_rec2020(target, 1.f, current)), float3(0.0f), float3(1.0f));
            } else {
                hsl.x+=P.shift_h*60.f*w;
                hsl.y+=P.shift_s*w*(P.shift_s<0?hsl.y:1.f-hsl.y);
                hsl.z+=P.shift_l*.35f*w;
                c=hsl_to_rgb_cf(hsl);
            }
        }
    }
    // 6. 8-Hue Perceptual OkLCH HSL with C1 raised-cosine unity partition
    //    (Preserves perceptual lightness cleanly across blues, yellows, foliage & skin tones!)
    bool has_hsl = (dot(fabs(P.hsl_hue_0), float4(1.0f)) + dot(fabs(P.hsl_hue_1), float4(1.0f)) +
                    dot(fabs(P.hsl_sat_0), float4(1.0f)) + dot(fabs(P.hsl_sat_1), float4(1.0f)) +
                    dot(fabs(P.hsl_lum_0), float4(1.0f)) + dot(fabs(P.hsl_lum_1), float4(1.0f))) > 1e-5f;
    if (has_hsl) {
        float3 lin_cur = srgb_decode_3(c);
        float3 hsl_key = rgb_to_hsl_cf(wide_gamut ? srgb_encode_3(fit_rgb(rec2020_to_srgb(lin_cur), 1.f)) : c);
        float3 lab = wide_gamut ? grade_lab_rec2020(lin_cur, current) : lin_srgb_to_oklab(lin_cur);
        float C = length(lab.yz);
        float sat_gate = smoothstep(0.012f, 0.075f, C);
        if (sat_gate > 1e-4f) {
            const float centers[9] = {0.0f, 30.0f, 60.0f, 120.0f, 180.0f, 240.0f, 285.0f, 330.0f, 360.0f};
            const float hh[8] = {P.hsl_hue_0.x, P.hsl_hue_0.y, P.hsl_hue_0.z, P.hsl_hue_0.w,
                                 P.hsl_hue_1.x, P.hsl_hue_1.y, P.hsl_hue_1.z, P.hsl_hue_1.w};
            const float hs[8] = {P.hsl_sat_0.x, P.hsl_sat_0.y, P.hsl_sat_0.z, P.hsl_sat_0.w,
                                 P.hsl_sat_1.x, P.hsl_sat_1.y, P.hsl_sat_1.z, P.hsl_sat_1.w};
            const float hl[8] = {P.hsl_lum_0.x, P.hsl_lum_0.y, P.hsl_lum_0.z, P.hsl_lum_0.w,
                                 P.hsl_lum_1.x, P.hsl_lum_1.y, P.hsl_lum_1.z, P.hsl_lum_1.w};
            float h = hsl_key.x;
            uint seg = 7u;
            for (uint i = 0u; i < 8u; ++i) {
                if (h >= centers[i] && h < centers[i + 1u]) {
                    seg = i;
                    break;
                }
            }
            uint next_seg = (seg + 1u) & 7u;
            float t = (h - centers[seg]) / max(centers[seg + 1u] - centers[seg], 1.0f);
            float u = 0.5f - 0.5f * cos(3.14159265f * clamp(t, 0.0f, 1.0f));
            float dh_rad = mix(hh[seg], hh[next_seg], u) * (30.0f * 0.0174532925f) * sat_gate;
            float ds = mix(hs[seg], hs[next_seg], u) * sat_gate;
            float dl = mix(hl[seg], hl[next_seg], u) * 0.22f * sat_gate;

            float ch_ang = atan2(lab.z, lab.y) + dh_rad;
            float C_new = max(C * (1.0f + ds * 0.85f), 0.0f);
            float L_new = clamp(lab.x + dl * (1.0f - fabs(2.0f * lab.x - 1.0f)), 0.0f, 1.0f);
            float3 target = float3(L_new, C_new * cos(ch_ang), C_new * sin(ch_ang));
            float3 lin_new = wide_gamut
                ? fit_lab_rec2020(target, 1.f, current)
                : (P.perceptual ? fit_lab(target, 1.f) : soft_gamut_compress_rgb(oklab_to_lin_srgb(target)));
            c = clamp(srgb_encode_3(lin_new), float3(0.0f), float3(1.0f));
        }
    }

    // 7. Skin-safe Vibrance & Global Saturation
    if (wide_gamut) {
        if (fabs(P.vibrance) > 1e-5f || fabs(P.saturation) > 1e-5f) {
            float3 lab = grade_lab_rec2020(srgb_decode_3(c), current);
            float skin;
            if (current) {
                // A feathered OkLCH hue window protects warm skin tones. Suppress
                // undefined hue near neutral and avoid classifying vivid reds as skin.
                float chroma = length(lab.yz);
                float hue = chroma < 1.e-6f ? 0.f : atan2(lab.z, lab.y) * (180.f / M_PI_F);
                skin = smoothstep(18.f, 30.f, hue) * (1.f - smoothstep(65.f, 78.f, hue))
                     * smoothstep(.012f, .04f, chroma) * (1.f - smoothstep(.17f, .26f, chroma));
            } else {
                skin = smoothstep(0.f, .15f, c.r-c.g) * smoothstep(0.f, .15f, c.g-c.b);
            }
            float boost = P.vibrance * .85f * (1.f - (max3(c.r,c.g,c.b)-min3(c.r,c.g,c.b))) * (1.f - .45f*skin);
            lab.yz *= (1.f + boost) * (1.f + clamp(P.saturation, -1.f, 1.f));
            c = srgb_encode_3(fit_lab_rec2020(lab, 1.f, current));
        }
    } else if (P.perceptual && (fabs(P.vibrance) > 1e-5f || fabs(P.saturation) > 1e-5f)) {
        float3 lab = lin_srgb_to_oklab(srgb_decode_3(c));
        float skin = smoothstep(0.f, .15f, c.r-c.g) * smoothstep(0.f, .15f, c.g-c.b);
        float boost = P.vibrance * .85f * (1.f - (max3(c.r,c.g,c.b)-min3(c.r,c.g,c.b))) * (1.f - .45f*skin);
        lab.yz *= (1.f + boost) * (1.f + clamp(P.saturation, -1.f, 1.f));
        c = srgb_encode_3(fit_lab(lab, 1.f));
    } else if (fabs(P.vibrance) > 1e-5f) {
        float maxc = max(c.x, max(c.y, c.z));
        float minc = min(c.x, min(c.y, c.z));
        float sat = maxc - minc;
        float lum = dot(c, float3(0.2126f, 0.7152f, 0.0722f));
        // Gentle skin protection (warm orange tones where R > G > B)
        float skin = smoothstep(0.0f, 0.15f, c.x - c.y) * smoothstep(0.0f, 0.15f, c.y - c.z);
        float skin_guard = mix(1.0f, 0.55f, skin);
        float boost = P.vibrance * 0.85f * (1.0f - sat) * skin_guard;
        c = clamp(mix(float3(lum), c, 1.0f + boost), float3(0.0f), float3(1.0f));
    }
    if (!wide_gamut && !P.perceptual && fabs(P.saturation) > 1e-5f) {
        float lum = dot(c, float3(0.2126f, 0.7152f, 0.0722f));
        c = clamp(mix(float3(lum), c, 1.0f + clamp(P.saturation, -1.0f, 1.0f)), float3(0.0f), float3(1.0f));
    }

    if (P.diagnostic==3) { dst_srgb.write(float4(c,1),gid); return; }
    // 8. Master + RGB Tone Curve LUTs
    if (P.curve_enabled != 0u) {
        c.x = sample_curve_lut(curve_luts, 0u, c.x);
        c.y = sample_curve_lut(curve_luts, 0u, c.y);
        c.z = sample_curve_lut(curve_luts, 0u, c.z);
        if (P.diagnostic==5) { dst_srgb.write(float4(c,1),gid); return; }
        c.x = sample_curve_lut(curve_luts, 256u, c.x);
        c.y = sample_curve_lut(curve_luts, 512u, c.y);
        c.z = sample_curve_lut(curve_luts, 768u, c.z);
    }

    if (P.diagnostic==5 || P.diagnostic==6) { dst_srgb.write(float4(c,1),gid); return; }
    if (P.light_curve>0) {
        float3 lab = wide_gamut ? grade_lab_rec2020(srgb_decode_3(c), current) : lin_srgb_to_oklab(srgb_decode_3(c));
        lab.x=sample_curve_lut(curve_luts,1024u,lab.x);
        c=saturate(srgb_encode_3(wide_gamut ? fit_lab_rec2020(lab,1.f,current) : fit_lab(lab,1.f)));
    }

    // 9a. Tile-seamless On-Camera Direct Flash Falloff (center pop + inverse-square ambient drop)
    if (P.flash_amount > 1e-4f && P.diagnostic == 0.0f) {
        float fw = max(float(P.full_width), 1.0f);
        float fh = max(float(P.full_height), 1.0f);
        float nx = (float(P.tile_x0 + gid.x) + 0.5f) / fw * 2.0f - 1.0f;
        float ny = (float(P.tile_y0 + gid.y) + 0.5f) / fh * 2.0f - 1.0f;
        float aspect = fw / fh;
        float2 p = float2(nx * min(aspect, 1.35f), ny * min(1.0f / aspect, 1.35f));
        float r2 = dot(p, p);
        float f_amt = clamp(P.flash_amount, 0.0f, 1.0f);
        float beam = mix(0.45f, 1.05f, clamp(P.flash_falloff, 0.0f, 1.0f));
        float center_w = exp(-r2 / max(beam * beam, 0.10f));
        float edge_w = 1.0f - center_w;
        float ev_pop = f_amt * (0.36f * center_w - 1.02f * edge_w * edge_w);
        float3 flin = srgb_decode_3(c) * exp2(ev_pop);
        // Gentle specular crispness in flash center + soft shoulder protection
        float max_fc = max3(flin.x, flin.y, flin.z);
        if (max_fc > 0.90f) {
            float over = max_fc - 0.90f;
            flin *= (0.90f + 0.10f * (1.0f - exp(-over / 0.18f))) / max_fc;
        }
        c = clamp(srgb_encode_3(max(flin, float3(0.0f))), float3(0.0f), float3(1.0f));
        float k_pop = 0.055f * f_amt * center_w;
        c = clamp(c - k_pop * sin(6.2831853f * c), float3(0.0f), float3(1.0f));
    }

    // 9. Tile-seamless Natural Optical Vignette
    if (fabs(P.vignette_amount) > 1e-5f) {
        float fw = max(float(P.full_width), 1.0f);
        float fh = max(float(P.full_height), 1.0f);
        float nx = (float(P.tile_x0 + gid.x) + 0.5f) / fw * 2.0f - 1.0f;
        float ny = (float(P.tile_y0 + gid.y) + 0.5f) / fh * 2.0f - 1.0f;
        float rad = sqrt(0.5f * (nx * nx + ny * ny));
        float feather = clamp(P.vignette_feather, 0.15f, 1.0f);
        float v = smoothstep(max(0.95f - feather, 0.05f), 1.32f, rad);
        if (P.vignette_round!=0 || P.vignette_mid!=0) {
            float shape = P.vignette_round > 0 ? length(float2(nx*fw,ny*fh))/max(fw,fh) : max(abs(nx),abs(ny));
            rad=mix(rad,shape,abs(P.vignette_round));
            v=smoothstep(max(.95f-feather, .05f),1.32f,rad*exp2(-P.vignette_mid*.9f));
        }
        if (P.vignette_amount<0 && P.vignette_protect>0)
            v*=1.f-P.vignette_protect*smoothstep(.48f,.97f,max3(c.x,c.y,c.z));
        float v_mul = exp2(clamp(P.vignette_amount, -1.0f, 1.0f) * 1.45f * v);
        c = clamp(c * v_mul, float3(0.0f), float3(1.0f));
    }

    if (P.mask_count && P.diagnostic!=7) {
        float2 size=float2(P.full_width,P.full_height);
        float2 uv=(float2(gid+uint2(P.tile_x0,P.tile_y0))+.5f)/size;
        float3 base=c;
        float overlay=0;
        for(uint i=0;i<P.mask_count;++i) {
            device const CFMask& m=masks[i];
            if (!m.enabled) continue;
            float a=mask_weight(m,uv,size,base,strokes,grid,i);
            if(P.diagnostic==float(32u+i)) overlay=a;
            if(a>0 && (m.ev || m.contrast || m.temp || m.tint || m.saturation || m.shadows || m.highlights))
                c=mix(c,local_adjust(c,m),a);
        }
        if(overlay>0)c=mix(c,float3(1.f,.08f,.22f),overlay*.58f);
    }
    dst_srgb.write(float4(c, 1.0f), gid);
}

// ---------------------------------------------------------------------------
// Stage C2: Optical Black Pro-Mist / Highlight Diffusion (Metal 3)
// ---------------------------------------------------------------------------

struct MistParams {
    uint width;
    uint height;
    float amount;
    float threshold;
    float warmth;
    uint is_wide;
    float _pad0;
    float _pad1;
};

static inline float3 mist_tint_color(float warmth) {
    float w = clamp(warmth, -1.0f, 1.0f);
    // Neutral optical glass at 0; warm tungsten/amber mist > 0; cool ethereal mist < 0
    return float3(1.0f + 0.22f * w, 1.0f + 0.04f * w, 1.0f - 0.24f * w);
}

kernel void k_mist_extract(
    texture2d<float, access::read> src [[texture(0)]],
    texture2d<float, access::write> dst [[texture(1)]],
    constant MistParams& P [[buffer(0)]],
    uint2 gid [[thread_position_in_grid]]
) {
    if (gid.x >= P.width || gid.y >= P.height) return;
    float3 s = clamp(src.read(gid).rgb, float3(0.0f), float3(1.0f));
    float3 lin = srgb_decode_3(s);
    const float3 Yw = P.is_wide ? float3(0.26270021f, 0.67799807f, 0.05930172f)
                                : float3(0.2126f, 0.7152f, 0.0722f);
    float y = dot(lin, Yw);
    float peak = max(y, 0.65f * max3(lin.x, lin.y, lin.z));
    float thr = mix(0.16f, 0.76f, clamp(P.threshold, 0.0f, 1.0f));
    float mask = smoothstep(thr, min(thr + 0.36f, 1.05f), peak);
    // Keep soft proportional glow energy without harsh cutoff
    float3 glow = lin * (mask * (0.28f + 0.72f * mask)) * mist_tint_color(P.warmth);
    dst.write(float4(glow, 1.0f), gid);
}

kernel void k_mist_composite(
    texture2d<float, access::read> base_tex [[texture(0)]],
    texture2d<float, access::read> bloom_tex [[texture(1)]],
    texture2d<float, access::write> dst [[texture(2)]],
    constant MistParams& P [[buffer(0)]],
    uint2 gid [[thread_position_in_grid]]
) {
    if (gid.x >= P.width || gid.y >= P.height) return;
    float3 s = clamp(base_tex.read(gid).rgb, float3(0.0f), float3(1.0f));
    float3 lin = srgb_decode_3(s);
    float3 glow = max(bloom_tex.read(gid).rgb, float3(0.0f));
    float amt = clamp(P.amount, 0.0f, 1.0f);
    const float3 Yw = P.is_wide ? float3(0.26270021f, 0.67799807f, 0.05930172f)
                                : float3(0.2126f, 0.7152f, 0.0722f);
    float y = dot(lin, Yw);
    // Filmic screen-like highlight bloom (wraps softly without hard-clipping whites)
    float3 out_lin = lin + glow * (amt * 0.92f) * (1.0f - 0.52f * lin);
    // Subtle optical shadow-veil characteristic of Tiffen Black Pro-Mist glass
    float veil = amt * 0.010f * (1.0f - smoothstep(0.0f, 0.32f, y));
    out_lin += veil * mist_tint_color(P.warmth);
    float max_c = max3(out_lin.x, out_lin.y, out_lin.z);
    if (max_c > 0.93f) {
        float over = max_c - 0.93f;
        out_lin *= (0.93f + 0.07f * (1.0f - exp(-over / 0.16f))) / max_c;
    }
    dst.write(float4(clamp(srgb_encode_3(max(out_lin, float3(0.0f))), float3(0.0f), float3(1.0f)), 1.0f), gid);
}

struct MistFieldParams {
    uint width;
    uint height;
    uint tile_x0;
    uint tile_y0;
    uint full_width;
    uint full_height;
    float amount;
    float warmth;
    uint is_wide;
    float _pad0;
    float _pad1;
    float _pad2;
};

kernel void k_mist_composite_field(
    texture2d<float, access::read> base_tex [[texture(0)]],
    texture2d<float, access::sample> field_tex [[texture(1)]],
    texture2d<float, access::write> dst [[texture(2)]],
    constant MistFieldParams& P [[buffer(0)]],
    uint2 gid [[thread_position_in_grid]]
) {
    if (gid.x >= P.width || gid.y >= P.height) return;
    constexpr sampler s(coord::normalized, address::clamp_to_edge, filter::linear);
    float2 uv = (float2(float(P.tile_x0 + gid.x) + 0.5f, float(P.tile_y0 + gid.y) + 0.5f)) /
                max(float2(float(P.full_width), float(P.full_height)), float2(1.0f));
    float3 b = clamp(base_tex.read(gid).rgb, float3(0.0f), float3(1.0f));
    float3 lin = srgb_decode_3(b);
    float3 glow = max(field_tex.sample(s, uv).rgb, float3(0.0f));
    float amt = clamp(P.amount, 0.0f, 1.0f);
    const float3 Yw = P.is_wide ? float3(0.26270021f, 0.67799807f, 0.05930172f)
                                : float3(0.2126f, 0.7152f, 0.0722f);
    float y = dot(lin, Yw);
    float3 out_lin = lin + glow * (amt * 0.92f) * (1.0f - 0.52f * lin);
    float veil = amt * 0.010f * (1.0f - smoothstep(0.0f, 0.32f, y));
    out_lin += veil * mist_tint_color(P.warmth);
    float max_c = max3(out_lin.x, out_lin.y, out_lin.z);
    if (max_c > 0.93f) {
        float over = max_c - 0.93f;
        out_lin *= (0.93f + 0.07f * (1.0f - exp(-over / 0.16f))) / max_c;
    }
    dst.write(float4(clamp(srgb_encode_3(max(out_lin, float3(0.0f))), float3(0.0f), float3(1.0f)), 1.0f), gid);
}

// ---------------------------------------------------------------------------
// Stage D: Sub-Millisecond GPU 4-Channel (R/G/B/Luma) 256-Bin Histogram
// ---------------------------------------------------------------------------

struct HistogramParams {
    uint width, height;
    float red, green, blue;
    uint linear_p3;
};

kernel void k_histogram_256(
    texture2d<float, access::read> src_srgb [[texture(0)]],
    device atomic_uint* out_bins [[buffer(0)]], // [0..255]=R, [256..511]=G, [512..767]=B, [768..1023]=L, [1024]=shClip, [1025]=hiClip
    constant HistogramParams& P [[buffer(1)]],
    uint2 gid [[thread_position_in_grid]],
    uint tid [[thread_index_in_threadgroup]]
) {
    threadgroup atomic_uint tg_r[256];
    threadgroup atomic_uint tg_g[256];
    threadgroup atomic_uint tg_b[256];
    threadgroup atomic_uint tg_l[256];
    threadgroup atomic_uint tg_clip[2];

    if (tid < 256u) {
        atomic_store_explicit(&tg_r[tid], 0u, memory_order_relaxed);
        atomic_store_explicit(&tg_g[tid], 0u, memory_order_relaxed);
        atomic_store_explicit(&tg_b[tid], 0u, memory_order_relaxed);
        atomic_store_explicit(&tg_l[tid], 0u, memory_order_relaxed);
    }
    if (tid < 2u) {
        atomic_store_explicit(&tg_clip[tid], 0u, memory_order_relaxed);
    }
    threadgroup_barrier(mem_flags::mem_threadgroup);

    if (gid.x < P.width && gid.y < P.height) {
        float3 c = clamp(finite_rgb(src_srgb.read(gid).rgb), 0.f, 1.f);
        if (P.linear_p3) c = srgb_encode_3(c);
        float l = clamp(dot(c, float3(P.red, P.green, P.blue)), 0.0f, 1.0f);
        uint br = min(uint(c.x * 255.0f + 0.5f), 255u);
        uint bg = min(uint(c.y * 255.0f + 0.5f), 255u);
        uint bb = min(uint(c.z * 255.0f + 0.5f), 255u);
        uint bl = min(uint(l   * 255.0f + 0.5f), 255u);
        atomic_fetch_add_explicit(&tg_r[br], 1u, memory_order_relaxed);
        atomic_fetch_add_explicit(&tg_g[bg], 1u, memory_order_relaxed);
        atomic_fetch_add_explicit(&tg_b[bb], 1u, memory_order_relaxed);
        atomic_fetch_add_explicit(&tg_l[bl], 1u, memory_order_relaxed);
        if (br == 0u || bg == 0u || bb == 0u) {
            atomic_fetch_add_explicit(&tg_clip[0], 1u, memory_order_relaxed);
        }
        if (br == 255u || bg == 255u || bb == 255u) {
            atomic_fetch_add_explicit(&tg_clip[1], 1u, memory_order_relaxed);
        }
    }

    threadgroup_barrier(mem_flags::mem_threadgroup);

    if (tid < 256u) {
        uint vr = atomic_load_explicit(&tg_r[tid], memory_order_relaxed);
        uint vg = atomic_load_explicit(&tg_g[tid], memory_order_relaxed);
        uint vb = atomic_load_explicit(&tg_b[tid], memory_order_relaxed);
        uint vl = atomic_load_explicit(&tg_l[tid], memory_order_relaxed);
        if (vr) atomic_fetch_add_explicit(&out_bins[0u + tid], vr, memory_order_relaxed);
        if (vg) atomic_fetch_add_explicit(&out_bins[256u + tid], vg, memory_order_relaxed);
        if (vb) atomic_fetch_add_explicit(&out_bins[512u + tid], vb, memory_order_relaxed);
        if (vl) atomic_fetch_add_explicit(&out_bins[768u + tid], vl, memory_order_relaxed);
    }
    if (tid < 2u) {
        uint vc = atomic_load_explicit(&tg_clip[tid], memory_order_relaxed);
        if (vc) atomic_fetch_add_explicit(&out_bins[1024u + tid], vc, memory_order_relaxed);
    }
}

// ---------------------------------------------------------------------------
// Stage E (v8+): Single-Pass Perceptual OutputTransform + Soft Proofing
// ---------------------------------------------------------------------------

struct OutputTransformParams {
    uint width;
    uint height;
    uint src_is_wide;   // 0 = perceptual sRGB (v1..v7), 1 = perceptual Rec.2020 (v8)
    uint target_space;  // CFColorSpace: 0=sRGB, 1=DisplayP3, 2=AdobeRGB, 3=ProPhoto, 4=Rec2020, 5=ExtLinP3
    uint soft_proof;    // Built-in CFSoftProofMode (0..5)
    uint render_version;
    uint clamp_linear_p3; // paper-white canvas, matching the Display P3 preview
    uint _pad2;
};

static inline float3 rgb_from_xyz_space(float3 xyz, uint space_id) {
    switch (space_id) {
        case 1u: return p3_from_xyz(xyz);
        case 2u: return adobergb_from_xyz(xyz);
        case 3u: return prophoto_from_xyz(xyz);
        case 4u: return rec2020_from_xyz(xyz);
        default: return srgb_from_xyz(xyz);
    }
}

static inline float3 xyz_from_rgb_space(float3 rgb, uint space_id) {
    switch (space_id) {
        case 1u: return xyz_from_p3(rgb);
        case 2u: return xyz_from_adobergb(rgb);
        case 3u: return xyz_from_prophoto(rgb);
        case 4u: return xyz_from_rec2020(rgb);
        default: return xyz_from_srgb(rgb);
    }
}

// Perceptual OkLCH constant-hue, constant-lightness soft gamut compression into [0, 1] of space_id.
// Colors inside `knee` (0.96) of the gamut boundary are 100% untouched; colors near/beyond the
// boundary compress smoothly along a C1 hyperbolic shoulder with zero hue shift and zero flat clipping.
static inline float3 output_lab_to_space(float3 lab, uint space_id, bool current) {
    return current ? kc_from_xyz(space_id, kc_lab_xyz(lab)) : rgb_from_xyz_space(oklab_to_xyz(lab), space_id);
}

static inline float3 soft_fit_gamut_rgb(float3 xyz, uint space_id, bool current) {
    constexpr float kEps = 1e-6f;
    float3 rgb = current ? kc_from_xyz(space_id, xyz) : rgb_from_xyz_space(xyz, space_id);
    const float knee = current ? kc_soft_knee : 0.96f;
    const float inv_knee = 1.0f / knee;

    bool inside = all(rgb >= -kEps) && all(rgb <= 1.0f + kEps);
    float3 lab = current ? kc_xyz_lab(xyz) : xyz_to_oklab(xyz);
    float c2 = dot(lab.yz, lab.yz);
    if (c2 <= 1e-12f) return clamp(rgb, 0.0f, 1.0f);

    float lo, hi;
    if (inside) {
        float3 probe = output_lab_to_space(float3(lab.x, lab.yz * inv_knee), space_id, current);
        if (all(probe >= -kEps) && all(probe <= 1.0f + kEps)) {
            return clamp(rgb, 0.0f, 1.0f);
        }
        lo = 1.0f;
        hi = inv_knee;
        for (int i = 0; i < (current ? 18 : 16); ++i) {
            float mid = 0.5f * (lo + hi);
            float3 v = output_lab_to_space(float3(lab.x, lab.yz * mid), space_id, current);
            if (all(v >= -kEps) && all(v <= 1.0f + kEps)) lo = mid;
            else hi = mid;
        }
    } else {
        if (lab.x <= 0.0f) return float3(0.0f);
        if (lab.x >= 1.0f) return float3(1.0f);
        lo = 0.0f;
        hi = 1.0f;
        for (int i = 0; i < (current ? 18 : 16); ++i) {
            float mid = 0.5f * (lo + hi);
            float3 v = output_lab_to_space(float3(lab.x, lab.yz * mid), space_id, current);
            if (all(v >= -kEps) && all(v <= 1.0f + kEps)) lo = mid;
            else hi = mid;
        }
    }

    float t_bound = max(lo, 1e-6f);
    float r = 1.0f / t_bound;
    if (r <= knee) return clamp(rgb, 0.0f, 1.0f);
    const float span = 1.0f - knee;
    float r_new = knee + span * (r - knee) / ((r - knee) + span);
    float t_new = min(r_new * t_bound, t_bound);
    return clamp(output_lab_to_space(float3(lab.x, lab.yz * t_new), space_id, current), 0.0f, 1.0f);
}

kernel void k_output_transform(
    texture2d<float, access::read> src_tex [[texture(0)]],
    texture2d<float, access::write> dst_tex [[texture(1)]],
    constant OutputTransformParams& P [[buffer(0)]],
    uint2 gid [[thread_position_in_grid]]
) {
    if (gid.x >= P.width || gid.y >= P.height) return;

    float4 raw = src_tex.read(gid);
    float alpha = finite_alpha(raw.a);
    raw.rgb = finite_rgb(raw.rgb);
    const bool current = P.render_version >= 9u;

    // Fast identity bypass when legacy sRGB source targets sRGB without soft proofing
    if (P.src_is_wide == 0u && P.soft_proof == KC_PROOF_OFF && P.target_space == KC_CS_SRGB) {
        dst_tex.write(float4(clamp(raw.rgb, 0.0f, 1.0f), alpha), gid);
        return;
    }

    const bool extended = current && P.target_space == KC_CS_EXTENDED_LINEAR_P3 && !P.clamp_linear_p3;
    float3 lin_src = extended
        ? float3(kc_decode_extended_srgb(raw.r), kc_decode_extended_srgb(raw.g), kc_decode_extended_srgb(raw.b))
        : srgb_decode_3(clamp(raw.rgb, 0.0f, 1.0f));

    // Direct Rec.2020 working space -> ITU-R BT.2020 OETF without matrix roundtrip when no soft proof
    if (P.src_is_wide != 0u && P.soft_proof == KC_PROOF_OFF && P.target_space == KC_CS_REC2020) {
        dst_tex.write(float4(oetf_3(KC_CS_REC2020, lin_src), alpha), gid);
        return;
    }

    float3 xyz = current ? to_xyz_d65(P.src_is_wide ? KC_CS_REC2020 : KC_CS_SRGB, lin_src)
                         : (P.src_is_wide ? xyz_from_rec2020(lin_src) : xyz_from_srgb(lin_src));

    // Optional soft proofing: compress into proof gamut in OkLCH, then return to XYZ D65
    bool did_proof = false;
    uint proof_space = 0u;
    float3 proof_rgb = float3(0.0f);
    if (P.soft_proof >= KC_PROOF_SRGB && P.soft_proof <= KC_PROOF_REC2020) {
        did_proof = true;
        proof_space = P.soft_proof - 1u;
        proof_rgb = soft_fit_gamut_rgb(xyz, proof_space, current);
        xyz = current ? to_xyz_d65(proof_space, proof_rgb) : xyz_from_rgb_space(proof_rgb, proof_space);
    }

    uint dest_gamut = P.target_space == KC_CS_EXTENDED_LINEAR_P3 ? KC_CS_DISPLAY_P3 : P.target_space;
    float3 dst_lin;
    if (extended) {
        // Extended linear coordinates carry both EDR headroom and colours outside P3.
        dst_lin = kc_from_xyz(KC_CS_DISPLAY_P3, xyz);
    } else if (did_proof && proof_space == dest_gamut) {
        dst_lin = proof_rgb;
    } else if (P.src_is_wide == 0u && !did_proof && dest_gamut != KC_CS_SRGB) {
        // Legacy sRGB source strictly fits inside Display P3, Adobe RGB, ProPhoto, and Rec.2020
        dst_lin = clamp(current ? kc_from_xyz(dest_gamut, xyz) : rgb_from_xyz_space(xyz, dest_gamut), 0.0f, 1.0f);
    } else if (dest_gamut == KC_CS_REC2020 && P.src_is_wide != 0u) {
        dst_lin = clamp(current ? kc_from_xyz(KC_CS_REC2020, xyz) : rec2020_from_xyz(xyz), 0.0f, 1.0f);
    } else {
        dst_lin = soft_fit_gamut_rgb(xyz, dest_gamut, current);
    }

    float3 out_rgb = oetf_3(P.target_space, finite_rgb(dst_lin));
    dst_tex.write(float4(out_rgb, alpha), gid);
}
