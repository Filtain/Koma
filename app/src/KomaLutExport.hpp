#pragma once
// KomaLutExport.hpp — Standards-Compliant Adobe .cube 3D LUT Baker (33^3 / 65^3)
// Evaluates Koma's exact Metal v8 81-band optical film darkroom + Stage C global grading
// on a point-wise 3D color lattice (with spatial effects disabled so adjacent LUT nodes never bleed).

#import <Foundation/Foundation.h>
#include "chromafilm_metal.h"
#import "KomaOutput.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace KomaLutExport {

static inline float srgb_eotf(float v) {
    v = std::clamp(v, 0.0f, 1.0f);
    return (v <= 0.04045f) ? (v / 12.92f) : std::pow((v + 0.055f) / 1.055f, 2.4f);
}

// Convert Display P3 linear to Extended Linear sRGB (Koma engine's canonical linear input space)
static inline void lin_p3_to_ext_lin_srgb(float r, float g, float b, float& sr, float& sg, float& sb) {
    sr =  1.2249401763f * r - 0.2249401763f * g;
    sg = -0.0420569547f * r + 1.0420569547f * g;
    sb = -0.0196375546f * r - 0.0786360456f * g + 1.0982736001f * b;
}

static NSString* sanitize_title(NSString* raw) {
    if (![raw isKindOfClass:[NSString class]] || !raw.length) return @"Koma Film Look";
    NSMutableString* out = [NSMutableString string];
    for (NSUInteger i = 0; i < raw.length && out.length < 64; ++i) {
        unichar ch = [raw characterAtIndex:i];
        // Strict printable ASCII (excluding double-quote) for maximum Resolve / in-camera LUT compatibility
        if (ch < 0x20 || ch > 0x7E || ch == '"') continue;
        [out appendFormat:@"%C", ch];
    }
    NSString* trimmed = [out stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
    return trimmed.length ? trimmed : @"Koma Film Look";
}

// Bake current Koma edit into a standards-compliant Adobe .cube 3D LUT string.
// Must be called on the thread owning `engine` (typically _gpuQueue or headless agent thread).
// `size` supports 17, 33 (recommended standard), or 65 (cinema high-precision).
static NSData* bake_cube_lut(CFEngineRef engine,
                             std::string& loadedRecipeId,
                             NSDictionary* edit,
                             int size,
                             NSString* colorSpaceName,
                             NSString* title,
                             NSString* __autoreleasing* outError) {
    if (!engine) {
        if (outError) *outError = @"Metal engine unavailable.";
        return nil;
    }
    const int version = render_version(edit);
    const int N = (size == 65) ? 65 : ((size == 17) ? 17 : 33);
    const uint32_t w = static_cast<uint32_t>(N);
    const uint32_t h = static_cast<uint32_t>(N * N);
    // Legacy v1-v7 renderers only produce sRGB display output; lock both input & header to sRGB
    // so P3-in / sRGB-out gamut mismatch can never occur on older catalog edits.
    const bool useP3 = (version >= 8) && [colorSpaceName isEqualToString:@"displayP3"];
    NSString* effectiveCSName = useP3 ? @"displayP3" : @"sRGB";
    CFColorSpace targetCS = KomaOutput::engineColorSpace(effectiveCSName);

    // 1. Construct identity 3D lattice in Adobe .cube order:
    //    R varies fastest (x = 0..N-1), G next, B slowest (y = b*N + g)
    std::vector<float> lattice(size_t(w) * h * 4);
    const float invNm1 = 1.0f / float(N - 1);
    for (int b = 0; b < N; ++b) {
        const float fb = srgb_eotf(float(b) * invNm1);
        for (int g = 0; g < N; ++g) {
            const float fg = srgb_eotf(float(g) * invNm1);
            const size_t row = size_t(b * N + g);
            for (int r = 0; r < N; ++r) {
                const float fr = srgb_eotf(float(r) * invNm1);
                float lr = fr, lg = fg, lb = fb;
                if (useP3) lin_p3_to_ext_lin_srgb(fr, fg, fb, lr, lg, lb);
                float* px = lattice.data() + (row * w + size_t(r)) * 4;
                px[0] = lr;
                px[1] = lg;
                px[2] = lb;
                px[3] = 1.0f;
            }
        }
    }

    // 2. Prepare point-wise darkroom + global grading options (disable all spatial filters so nodes never bleed)
    std::string rid = profile_for_edit(edit);
    const bool direct = (rid == originalProfile);

    char err[256]{};
    if (!direct && loadedRecipeId != rid) {
        if (cf_engine_load_recipe(engine, rid.c_str(), err, sizeof(err)) != 0) {
            if (outError) *outError = [NSString stringWithFormat:@"Failed to load recipe: %s", err];
            return nil;
        }
        loadedRecipeId = rid;
    }

    cf_engine_set_source(engine, version, 0.0f);

    KomaDevelopOptions dev = develop_options(edit, 0.0f);
    dev.base_exposure_ev = 0.0f;
    dev.format_width_mm = 120.0f;
    dev.enable_grain = 0;
    // CF_OPTICS_FLAG_POINTWISE strictly bypasses spatial scatter, MTF, and RD diffusion
    // so adjacent 3D lattice nodes (even at 65^3) never bleed across RGB slice boundaries.
    dev.optics_flags |= (CF_OPTICS_FLAG_GRAIN_AMOUNT | CF_OPTICS_FLAG_HALATION_AMOUNT | CF_OPTICS_FLAG_POINTWISE);
    dev.grain_amount = 0.0f;
    dev.halation_amount = 0.0f;
    // Apply linear Kelvin/Tint WB if customized in RAW input panel so baked LUT preserves WB intent
    if (dev.hasRawWb()) {
        KomaRawLight::apply_wb_kelvin_tint(lattice.data(), size_t(w) * h, dev.rawTempK, dev.rawTint);
    }

    CFDarkroomOptions dark = darkroom_options(edit);

    KomaGradeOptions grade{};
    parse_grading_options([edit[@"grading"] isKindOfClass:[NSDictionary class]] ? edit[@"grading"] : nil, &grade);
    // Clear spatial-only Layer 2 operations that cannot be represented in a 3D color LUT
    grade.vignette_amount = 0.0f;
    grade.tools.texture = 0.0f;
    grade.tools.clarity = 0.0f;
    grade.tools.dehaze = 0.0f;
    grade.tools.sharpen = 0.0f;
    grade.tools.luma_nr = 0.0f;
    grade.tools.chroma_nr = 0.0f;
    grade.tools.mist_amount = 0.0f;
    grade.tools.flash_amount = 0.0f;
    grade.tools.diagnostic = 0.0f;
    grade.masks = nullptr;
    grade.owner.reset();

    // 3. Evaluate on Metal GPU in one fast single-pass dispatch
    int rc = 0;
    if (direct) {
        rc = cf_engine_prepare_original(engine, lattice.data(), w, h, 0, 0.0f, nullptr);
    } else {
        rc = cf_engine_develop_negative(engine, lattice.data(), w, h, &dev, nullptr);
        if (rc == 0) rc = cf_engine_output_darkroom(engine, &dark, nullptr, nullptr, nullptr);
    }
    if (rc != 0) {
        if (outError) *outError = @"Metal darkroom pass failed during 3D LUT baking.";
        return nil;
    }

    std::vector<float> outRgba(size_t(w) * h * 4);
    if (version >= 8) {
        rc = cf_engine_apply_grading(engine, &grade, nullptr, nullptr, nullptr);
        if (rc == 0) {
            int useGraded = grade.enabled ? 1 : 0;
            rc = cf_engine_output_transform_hist(engine, useGraded, targetCS, CF_SOFT_PROOF_NONE, outRgba.data(), nullptr, nullptr);
        }
    } else {
        rc = cf_engine_apply_grading(engine, &grade, outRgba.data(), nullptr, nullptr);
    }
    if (rc != 0) {
        if (outError) *outError = @"Metal grading pass failed during 3D LUT baking.";
        return nil;
    }

    // 4. Serialize clean Adobe .cube text
    NSString* ver = [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleShortVersionString"] ?: @"1.3.1";
    NSString* safeTitle = sanitize_title(title);
    std::string text;
    text.reserve(size_t(N) * N * N * 30 + 256);
    text += "# Created by Koma ";
    text += ver.UTF8String;
    text += " — Physical 81-Band Optical Film Darkroom\n";
    text += "# Color Space: ";
    text += effectiveCSName.UTF8String;
    text += "\nTITLE \"";
    text += safeTitle.UTF8String;
    text += "\"\nDOMAIN_MIN 0.0 0.0 0.0\nDOMAIN_MAX 1.0 1.0 1.0\nLUT_3D_SIZE ";
    text += std::to_string(N);
    text += "\n";

    char line[64];
    const size_t total = size_t(w) * h;
    for (size_t i = 0; i < total; ++i) {
        const float* p = outRgba.data() + i * 4;
        const float r = std::clamp(p[0], 0.0f, 1.0f);
        const float g = std::clamp(p[1], 0.0f, 1.0f);
        const float b = std::clamp(p[2], 0.0f, 1.0f);
        int len = std::snprintf(line, sizeof(line), "%.6f %.6f %.6f\n", r, g, b);
        if (len > 0) text.append(line, size_t(len));
    }

    return [NSData dataWithBytes:text.data() length:text.size()];
}

} // namespace KomaLutExport
