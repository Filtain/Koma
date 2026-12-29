#pragma once
#import <Foundation/Foundation.h>
#include "../apple/KomaCanvasColor.gen.hpp"

// Keep the exact embedded shader available to the host-side pipeline test.
static NSString *const kKomaIOSCanvasShaderSource = @R"(

struct IOSViewportUniforms {
    uint inputColorSpace;
    uint inputIsLinear;
    uint outputIsSrgbFallback;
    uint compareEnabled;
    float splitRatio;
    float zoomScale;
    float aspectRatio;
    float panX;
    float panY;
    float viewWidth;
    float _pad0;
    float _pad1;
};

struct VSOut {
    float4 position [[position]];
    float2 uv;
};

vertex VSOut koma_ios_canvas_vs(uint vid [[vertex_id]]) {
    constexpr float2 pos[3] = {
        float2(-1.0f, -1.0f),
        float2( 3.0f, -1.0f),
        float2(-1.0f,  3.0f),
    };
    VSOut out;
    out.position = float4(pos[vid], 0.0f, 1.0f);
    out.uv = float2(pos[vid].x * 0.5f + 0.5f, 0.5f - pos[vid].y * 0.5f);
    return out;
}

static inline float3 fit_srgb_oklab(float3 xyz) {
    float3 direct = xyz_to_lin_srgb(xyz);
    if (all(direct >= 0.0f) && all(direct <= 1.0f)) return direct;
    float3 lab = xyz_to_oklab(xyz);
    if (lab.x <= 0.0f) return float3(0.0f);
    if (lab.x >= 1.0f) return float3(1.0f);
    float lo = 0.0f, hi = 1.0f;
    for (int i = 0; i < 12; ++i) {
        float t = 0.5f * (lo + hi);
        float3 v = xyz_to_lin_srgb(oklab_to_xyz(float3(lab.x, lab.yz * t)));
        if (all(v >= 0.0f) && all(v <= 1.0f)) lo = t; else hi = t;
    }
    return clamp(xyz_to_lin_srgb(oklab_to_xyz(float3(lab.x, lab.yz * lo))), 0.0f, 1.0f);
}

fragment float4 koma_ios_canvas_fs(
    VSOut in [[stage_in]],
    constant IOSViewportUniforms& U [[buffer(0)]],
    texture2d<float, access::sample> primaryTex [[texture(0)]],
    texture2d<float, access::sample> compareTex [[texture(1)]],
    sampler samp [[sampler(0)]]
) {
    float2 centered = in.uv - float2(0.5f, 0.5f);
    if (U.aspectRatio > 1.0f) centered.y *= U.aspectRatio;
    else if (U.aspectRatio > 0.0f) centered.x /= U.aspectRatio;
    float2 imgUV = centered / max(U.zoomScale, 0.05f) + float2(0.5f, 0.5f) - float2(U.panX, U.panY);
    if (any(imgUV < float2(0.0f)) || any(imgUV > float2(1.0f))) discard_fragment();

    bool useCompare = (U.compareEnabled != 0u) && (in.uv.x < U.splitRatio);
    float4 rgba = kc_finite_rgba(useCompare ? compareTex.sample(samp, imgUV) : primaryTex.sample(samp, imgUV));

    float3 lin = (U.inputIsLinear != 0u || U.inputColorSpace == KC_CS_EXTENDED_LINEAR_P3)
        ? rgba.rgb
        : float3(eotf_1(U.inputColorSpace, rgba.r),
                 eotf_1(U.inputColorSpace, rgba.g),
                 eotf_1(U.inputColorSpace, rgba.b));
    float3 xyz = to_xyz_d65(U.inputColorSpace, lin);

    float3 outRGB;
    if (U.outputIsSrgbFallback != 0u) {
        float3 srgbLin = fit_srgb_oklab(xyz);
        outRGB = float3(srgb_oetf_1(srgbLin.r), srgb_oetf_1(srgbLin.g), srgb_oetf_1(srgbLin.b));
    } else {
        outRGB = (U.inputColorSpace == KC_CS_DISPLAY_P3 || U.inputColorSpace == KC_CS_EXTENDED_LINEAR_P3)
            ? lin : xyz_to_lin_p3(xyz);
    }

    if (U.compareEnabled != 0u) {
        float pxDist = fabs(in.uv.x - U.splitRatio) * max(U.viewWidth, 1.0f);
        if (pxDist < 1.5f) outRGB = mix(outRGB, float3(0.8f), 0.8f);
    }
    return float4(outRGB, rgba.a);
}
)";
