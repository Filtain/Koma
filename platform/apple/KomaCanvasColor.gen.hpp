// Generated from core/color/color_spec.json by scripts/gen_color_constants.py. Do not edit.
#pragma once
inline constexpr char kCanvasColorMSL[] = R"msl(
#include <metal_stdlib>
using namespace metal;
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
static inline float4 kc_finite_rgba(float4 v) {
    return select(v, float4(0.0f,0.0f,0.0f,1.0f), (as_type<uint4>(v) & 0x7f800000u) == 0x7f800000u);
}
static inline float3 xyz_to_lin_p3(float3 v) { return kc_from_xyz(KC_CS_DISPLAY_P3, v); }
static inline float3 xyz_to_lin_srgb(float3 v) { return kc_from_xyz(KC_CS_SRGB, v); }
static inline float3 xyz_to_oklab(float3 v) { return kc_xyz_lab(v); }
static inline float3 oklab_to_xyz(float3 v) { return kc_lab_xyz(v); }
static inline float srgb_oetf_1(float v) { return oetf_1(KC_CS_SRGB, v); }
)msl";
