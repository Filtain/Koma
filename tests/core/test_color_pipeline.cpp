#include "koma_engine.h"
#include "koma_measurement.hpp"
#include "koma_preview_color.hpp"
#include "koma_gpu_params.hpp"
#include "koma_raw_light.hpp"
#include "koma_resize.hpp"
#include <cmath>
#include <cstdio>
#include <limits>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "Failed at %d: %s\n", __LINE__, #expr); return 1; } } while (0)

// These IDs are externally visible to old clients. Keep the expectations
// independent of the generator, including the reserved CPU proof mode.
static_assert(CF_COLOR_SPACE_SRGB == 0 && uint32_t(koma::ColorSpace::SRGB) == 0);
static_assert(CF_COLOR_SPACE_DISPLAY_P3 == 1 && uint32_t(koma::ColorSpace::DisplayP3) == 1);
static_assert(CF_COLOR_SPACE_ADOBE_RGB == 2 && uint32_t(koma::ColorSpace::AdobeRGB) == 2);
static_assert(CF_COLOR_SPACE_PROPHOTO_RGB == 3 && uint32_t(koma::ColorSpace::ProPhotoRGB) == 3);
static_assert(CF_COLOR_SPACE_REC2020 == 4 && uint32_t(koma::ColorSpace::Rec2020) == 4);
static_assert(CF_COLOR_SPACE_EXTENDED_LINEAR_P3 == 5 && uint32_t(koma::ColorSpace::ExtendedLinearP3) == 5);
static_assert(CF_SOFT_PROOF_NONE == 0 && uint32_t(koma::SoftProofMode::Off) == 0);
static_assert(CF_SOFT_PROOF_SRGB == 1 && uint32_t(koma::SoftProofMode::SRGB) == 1);
static_assert(CF_SOFT_PROOF_DISPLAY_P3 == 2 && uint32_t(koma::SoftProofMode::DisplayP3) == 2);
static_assert(CF_SOFT_PROOF_ADOBE_RGB == 3 && uint32_t(koma::SoftProofMode::AdobeRGB) == 3);
static_assert(CF_SOFT_PROOF_PROPHOTO_RGB == 4 && uint32_t(koma::SoftProofMode::ProPhotoRGB) == 4);
static_assert(CF_SOFT_PROOF_REC2020 == 5 && uint32_t(koma::SoftProofMode::Rec2020) == 5);
static_assert(CF_SOFT_PROOF_CUSTOM_ICC == 6 && uint32_t(koma::SoftProofMode::CustomIcc) == 6);

int main() {
    using namespace koma;
    const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
    const float invalid[]{nan, inf, -inf, nan};
    CHECK(scene_metering_ev(invalid, 1, 1, false, 9) == 0.f);
    CHECK(scene_metering_ev(nullptr, 16, 16, true, 9) == 0.f);
    const float scene[]{-.25f, .28f, .1f, 1};
    const float signedY = dot(luma_weights(ColorSpace::SRGB), {scene[0],scene[1],scene[2]});
    const float ev9 = scene_metering_ev(scene, 1, 1, false, 9);
    const float ev8 = scene_metering_ev(scene, 1, 1, false, 8);
    CHECK(std::abs(ev9 - .25f*std::log2(.18f/signedY)) < 1.e-6f);
    CHECK(ev8 < 0 && ev9 > 0);
    const OriginalPreview preview(false, ev9, 9);
    const auto fit = preview.p3_linear({scene[0], scene[1], scene[2]});
    CHECK(fit.x >= 0 && fit.x < 1e-6f);
    CHECK(std::abs(dot(luma_weights(ColorSpace::DisplayP3), fit) - signedY) < 1.e-6f);
    CHECK(preview.p3_linear({nan, inf, -inf}).x == 0);
    const OriginalPreview rawPreview(true, 1.f, 9);
    CHECK(rawPreview.srgb_linear(.75f) > .75f && rawPreview.srgb_linear(4.f) < 1.f);
    CHECK(rawPreview.srgb_linear(inf) == 0.f && rawPreview.srgb_linear(-.01f) == 0.f);
    const float red[]{1,0,0,1};
    Histogram hist;
    for (const auto cs : {ColorSpace::SRGB, ColorSpace::DisplayP3, ColorSpace::AdobeRGB,
                         ColorSpace::ProPhotoRGB, ColorSpace::Rec2020, ColorSpace::ExtendedLinearP3}) {
        compute_histogram(red, 1, 1, cs, hist);
        CHECK(hist.total_pixels == 1 && hist.luma[sample_bin(luma_weights(cs).x)] == 1);
        CHECK(hist.highlight_clip_pct == 100 && hist.shadow_clip_pct == 100);
    }
    const float mid[]{.18f, .18f, .18f, 1};
    compute_histogram(mid, 1, 1, ColorSpace::ExtendedLinearP3, hist);
    CHECK(hist.r[118] == 1 && hist.luma[118] == 1);
    compute_histogram(invalid, 1, 1, ColorSpace::SRGB, hist);
    CHECK(hist.luma[0] == 1 && hist.g[0] == 1);
    compute_histogram(nullptr, 0, 0, ColorSpace::SRGB, hist);
    CHECK(hist.total_pixels == 0 && hist.luma[0] == 0);

    auto opt = film_output_options(9, ColorSpace::ExtendedLinearP3);
    float out[4]{};
    output_transform_buffer(invalid, out, 1, opt);
    CHECK(out[0] == 0 && out[1] == 0 && out[2] == 0 && out[3] == 1);
    auto ext = output_transform_pixel({1, 0, 0}, opt);
    // Linear Rec.2020 red expressed in extended P3. Only green is negative.
    CHECK(std::abs(ext.x - 1.34357825f) < 1.e-6f && std::abs(ext.y + .06529745f) < 1.e-6f);
    CHECK(std::abs(ext.z - .00282179f) < 1.e-6f);
    // Encoded film data can itself exceed the display range before conversion.
    for (float encoded : {-0.15f, 1.5f, 2.f}) {
        const float expected = std::copysign(std::pow((std::abs(encoded) + .055f) / 1.055f, 2.4f), encoded);
        const auto e = output_transform_pixel({encoded, encoded, encoded}, opt);
        CHECK(std::abs(e.x - expected) < 1.e-5f && std::abs(e.y - expected) < 1.e-5f &&
              std::abs(e.z - expected) < 1.e-5f);
    }
    auto sdr = output_transform_pixel({1, 0, 0}, film_output_options(8, ColorSpace::ExtendedLinearP3));
    CHECK(sdr.x <= 1 && sdr.y >= 0 && sdr.z >= 0);
    opt.workingIsLinear = true;
    ext = output_transform_pixel({2,2,2}, opt);
    CHECK(std::abs(ext.x - 2.f) < 1.e-5f);
    WebGpuOutputParams gpu;
    CHECK(gpu.set_transform(opt) && gpu.preserve_extended_p3 && gpu.working_is_linear);
    opt.softProof = SoftProofMode::CustomIcc;
    CHECK(!output_transform_supported(opt) && !gpu.set_transform(opt));

    // White balance keeps a neutral card at constant luminance.
    for (float k : {2600.f, 5500.f, 9000.f}) {
        float gray[]{.18f,.18f,.18f,1};
        KomaRawLight::apply_wb_kelvin_tint(gray, 1, k, 0, 9);
        CHECK(std::abs(dot(luma_weights(ColorSpace::SRGB), {gray[0],gray[1],gray[2]}) - .18f) < 1.e-5f);
        if (k < 5500) CHECK(gray[0] < gray[2]);
        if (k > 5500) CHECK(gray[0] > gray[2]);
    }
    const float strip[]{-.5f,0,1,1, .25f,1,1,1, 2,2,1,1};
    float small[8]{};
    CHECK(raw::resize_area(strip, 3, 1, small, 2, 1));
    CHECK(small[0] == -.25f && std::abs(small[1] - 1.f/3) < 1.e-6f && small[3] == 1);
    CHECK(small[4] > 1 && small[6] == 1 && small[7] == 1);
    CHECK(!raw::resize_area(strip, 3, 1, small, 0, 1));
    std::puts("PASS scene metering, histogram, EDR, non-finite pixels, white balance and RAW resize");
}
