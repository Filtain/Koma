#pragma once
#import <Foundation/Foundation.h>
#include "../apple/KomaCanvasColor.gen.hpp"

// Keep the exact embedded shader available to the host-side pipeline test.
static NSString *const kKomaMetalCanvasShaderSource = @R"(

struct ViewportUniforms {
    uint inputColorSpace;
    uint inputIsLinear;
    uint compareEnabled;
    float splitRatio;
    float zoomScale;
    float aspectRatio;
    float panX;
    float panY;
    float viewWidth;
    float viewHeight;
    float edrHeadroom;
    float _pad1;
};

struct VSOut {
    float4 position [[position]];
    float2 uv;
};

vertex VSOut koma_canvas_vs(uint vid [[vertex_id]]) {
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

fragment float4 koma_canvas_fs(
    VSOut in [[stage_in]],
    constant ViewportUniforms& U [[buffer(0)]],
    texture2d<float, access::sample> primaryTex [[texture(0)]],
    texture2d<float, access::sample> compareTex [[texture(1)]],
    sampler samp [[sampler(0)]]
) {
    float2 centered = in.uv - float2(0.5f, 0.5f);
    if (U.aspectRatio > 1.0f) {
        centered.y *= U.aspectRatio;
    } else if (U.aspectRatio > 0.0f) {
        centered.x /= U.aspectRatio;
    }
    float zoom = max(U.zoomScale, 0.05f);
    float2 imgUV = centered / zoom + float2(0.5f, 0.5f) - float2(U.panX, U.panY);

    if (any(imgUV < float2(0.0f)) || any(imgUV > float2(1.0f))) {
        discard_fragment();
    }

    bool useCompare = (U.compareEnabled != 0u) && (in.uv.x < U.splitRatio);
    float4 rgba = kc_finite_rgba(useCompare ? compareTex.sample(samp, imgUV) : primaryTex.sample(samp, imgUV));

    float3 lin = (U.inputIsLinear != 0u || U.inputColorSpace == KC_CS_EXTENDED_LINEAR_P3)
        ? rgba.rgb
        : float3(eotf_1(U.inputColorSpace, rgba.r),
                 eotf_1(U.inputColorSpace, rgba.g),
                 eotf_1(U.inputColorSpace, rgba.b));

    float3 linP3 = (U.inputColorSpace == KC_CS_DISPLAY_P3 || U.inputColorSpace == KC_CS_EXTENDED_LINEAR_P3)
        ? lin
        : xyz_to_lin_p3(to_xyz_d65(U.inputColorSpace, lin));

    if (U.edrHeadroom > 1.01f) {
        // Optical projector / slide lightbox XDR highlight expansion:
        // keep skin and midtones anchored strictly at SDR paper-white (Y <= 0.70),
        // smoothly expanding specular highlights and optical halation into XDR headroom.
        float lum = dot(max(linP3, float3(0.0f)), kc_luma_display_p3);
        float t = clamp((lum - 0.70f) / 0.30f, 0.0f, 1.0f);
        float knee = t * t * (3.0f - 2.0f * t);
        float boost = 1.0f + (U.edrHeadroom - 1.0f) * 0.80f * pow(knee, 1.4f);
        linP3 *= boost;
    }

    if (U.compareEnabled != 0u) {
        float pxDist = fabs(in.uv.x - U.splitRatio) * max(U.viewWidth, 1.0f);
        if (pxDist < 1.0f) {
            linP3 = mix(linP3, float3(0.75f), 0.8f);
        }
    }
    return float4(linP3, rgba.a);
}
)";
