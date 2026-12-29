#pragma once
#include "koma_edit.hpp"
#include "koma_color_constants.gen.hpp"

namespace koma::edit {
// Both hosts bake the same lattice. No local adjustment may leak into
// neighboring RGB nodes. The caller selects the recipe and serializes the file.
inline int bakeLut(CFEngineRef engine,int N,bool direct,CFColorSpace targetCS,DevelopOptions dev,
                   CFDarkroomOptions dark,GradeOptions grade,std::vector<float>& outRgba) {
    if (!engine || (N!=17 && N!=33 && N!=65)) return -1;
    const uint32_t w=uint32_t(N),h=w*w;
    const auto version=dev.version;
    const bool useP3=version>=8 && targetCS==CF_COLOR_SPACE_DISPLAY_P3;
    // 1. Construct identity 3D lattice in Adobe .cube order:
    //    R varies fastest (x = 0..N-1), G next, B slowest (y = b*N + g)
    std::vector<float> lattice(size_t(w) * h * 4);
    const float invNm1 = 1.0f / float(N - 1);
    for (int b = 0; b < N; ++b) {
        const float fb = koma::color_spec::eotf_1(koma::ColorSpace::SRGB, float(b) * invNm1);
        for (int g = 0; g < N; ++g) {
            const float fg = koma::color_spec::eotf_1(koma::ColorSpace::SRGB, float(g) * invNm1);
            const size_t row = size_t(b * N + g);
            for (int r = 0; r < N; ++r) {
                const float fr = koma::color_spec::eotf_1(koma::ColorSpace::SRGB, float(r) * invNm1);
                float lr = fr, lg = fg, lb = fb;
                if (useP3) {
                    const auto linear = koma::color_spec::kDisplayP3ToSRGB * koma::Vec3{fr, fg, fb};
                    lr = linear.x; lg = linear.y; lb = linear.z;
                }
                float* px = lattice.data() + (row * w + size_t(r)) * 4;
                px[0] = lr;
                px[1] = lg;
                px[2] = lb;
                px[3] = 1.0f;
            }
        }
    }

    cf_engine_set_source(engine, version, 0.0f);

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
        KomaRawLight::apply_wb_kelvin_tint(lattice.data(), size_t(w) * h, dev.rawTempK, dev.rawTint, dev.version);
    }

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

    int rc = 0;
    if (direct) {
        rc = cf_engine_prepare_original(engine, lattice.data(), w, h, 0, 0.0f, nullptr);
    } else {
        rc = cf_engine_develop_negative(engine, lattice.data(), w, h, &dev, nullptr);
        if (rc == 0) rc = cf_engine_output_darkroom(engine, &dark, nullptr, nullptr, nullptr);
    }
    if (rc) return rc;
    outRgba.resize(size_t(w)*h*4);
    if (version >= 8) {
        rc = cf_engine_apply_grading(engine, &grade, nullptr, nullptr, nullptr);
        if (rc == 0) {
            int useGraded = grade.enabled ? 1 : 0;
            rc = cf_engine_output_transform_hist(engine, useGraded, targetCS, CF_SOFT_PROOF_NONE, outRgba.data(), nullptr, nullptr);
        }
    } else {
        rc = cf_engine_apply_grading(engine, &grade, outRgba.data(), nullptr, nullptr);
    }
    return rc;
}
} // namespace koma::edit
