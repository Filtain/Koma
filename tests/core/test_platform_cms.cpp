#include "koma_color_space.hpp"
#include "windows/KomaWinDisplayCMS.hpp"
#include "android/KomaAndroidColor.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void check(bool cond, const char* expr, const char* file, int line, const std::string& detail = {}) {
    if (!cond) {
        ++g_failures;
        std::fprintf(stderr, "[FAIL] %s:%d: %s%s%s\n",
                     file, line, expr,
                     detail.empty() ? "" : " -- ",
                     detail.c_str());
    }
}

#define EXPECT(cond) check((cond), #cond, __FILE__, __LINE__)
#define EXPECT_MSG(cond, msg) check((cond), #cond, __FILE__, __LINE__, (msg))

float max_abs_diff(const koma::Vec3& a, const koma::Vec3& b) {
    return std::max({std::fabs(a.x - b.x), std::fabs(a.y - b.y), std::fabs(a.z - b.z)});
}

float angle_diff(float a, float b) {
    constexpr float kPi = 3.14159265358979323846f;
    float d = std::fmod(a - b + 3.0f * kPi, 2.0f * kPi) - kPi;
    return std::fabs(d);
}

// ---------------------------------------------------------------------------
// Test 1: Exact Matrix Round-Trips Across All 5 Primaries (< 1e-6)
// ---------------------------------------------------------------------------
void test_matrix_roundtrips() {
    using namespace koma;
    const ColorSpace spaces[5] = {
        ColorSpace::SRGB,
        ColorSpace::DisplayP3,
        ColorSpace::AdobeRGB,
        ColorSpace::ProPhotoRGB,
        ColorSpace::Rec2020,
    };

    const Vec3 probes[7] = {
        {1.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f},
        {0.0f, 0.0f, 1.0f},
        {1.0f, 1.0f, 1.0f},
        {0.18f, 0.18f, 0.18f},
        {0.73f, 0.21f, 0.54f},
        {0.05f, 0.89f, 0.37f},
    };

    float worstErr = 0.0f;
    for (ColorSpace cs : spaces) {
        const Mat3 fwd = rgb_to_xyz_d65(cs);
        const Mat3 inv = xyz_d65_to_rgb(cs);
        const Mat3 prod = inv * fwd;
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) {
                const float expected = (r == c) ? 1.0f : 0.0f;
                const float err = std::fabs(prod.m[r * 3 + c] - expected);
                worstErr = std::max(worstErr, err);
                EXPECT_MSG(err < 1e-6f, std::string(color_space_name(cs)) + " matrix roundtrip");
            }
        }
        // White point preservation: (1,1,1) -> W_D65 -> (1,1,1)
        const Vec3 wXyz = fwd * Vec3{1.0f, 1.0f, 1.0f};
        EXPECT_MSG(max_abs_diff(wXyz, white_point_d65_xyz()) < 1e-5f,
                   std::string(color_space_name(cs)) + " D65 whitepoint");

        for (const Vec3& p : probes) {
            const Vec3 rt = inv * (fwd * p);
            const float err = max_abs_diff(rt, p);
            worstErr = std::max(worstErr, err);
            EXPECT(err < 1e-6f);
        }
    }

    // Verify Bradford D65 <-> D50 round-trip & ProPhoto native D50 round-trip
    const Mat3 bfdProd = bradford_d50_to_d65() * bradford_d65_to_d50();
    for (int i = 0; i < 9; ++i) {
        const float expected = (i % 4 == 0) ? 1.0f : 0.0f;
        EXPECT(std::fabs(bfdProd.m[i] - expected) < 1e-6f);
    }
    const Mat3 ppD50Prod = xyz_d50_to_rgb_prophoto() * rgb_to_xyz_d50_prophoto();
    for (int i = 0; i < 9; ++i) {
        const float expected = (i % 4 == 0) ? 1.0f : 0.0f;
        EXPECT(std::fabs(ppD50Prod.m[i] - expected) < 1e-6f);
    }

    std::printf("[PASS] test_matrix_roundtrips (max error = %.2e)\n", worstErr);
}

// ---------------------------------------------------------------------------
// Test 2: Exact OETF / EOTF Round-Trips (< 1e-6)
// ---------------------------------------------------------------------------
void test_oetf_eotf_roundtrips() {
    using namespace koma;
    const ColorSpace spaces[6] = {
        ColorSpace::SRGB,
        ColorSpace::DisplayP3,
        ColorSpace::AdobeRGB,
        ColorSpace::ProPhotoRGB,
        ColorSpace::Rec2020,
        ColorSpace::ExtendedLinearP3,
    };

    float worstErr = 0.0f;
    for (ColorSpace cs : spaces) {
        for (int i = 0; i <= 1000; ++i) {
            const float x = static_cast<float>(i) / 1000.0f;
            const float enc = oetf_channel(cs, x);
            const float dec = eotf_channel(cs, enc);
            const float err = std::fabs(dec - x);
            worstErr = std::max(worstErr, err);
            EXPECT_MSG(err < 1e-6f, std::string(color_space_name(cs)) + " OETF->EOTF");

            const float lin = eotf_channel(cs, x);
            const float reEnc = oetf_channel(cs, lin);
            const float err2 = std::fabs(reEnc - x);
            worstErr = std::max(worstErr, err2);
            EXPECT_MSG(err2 < 1e-6f, std::string(color_space_name(cs)) + " EOTF->OETF");
        }
    }
    std::printf("[PASS] test_oetf_eotf_roundtrips (max error = %.2e)\n", worstErr);
}

// ---------------------------------------------------------------------------
// Test 3: OkLab Round-Trip & Neutral Axis Invariance
// ---------------------------------------------------------------------------
void test_oklab_roundtrip() {
    using namespace koma;
    const Vec3 samples[6] = {
        {0.0f, 0.0f, 0.0f},
        {1.0f, 1.0f, 1.0f},
        {0.5f, 0.5f, 0.5f},
        {0.9f, 0.1f, 0.1f},
        {0.1f, 0.85f, 0.2f},
        {0.15f, 0.25f, 0.95f},
    };
    float worstErr = 0.0f;
    for (const Vec3& rgb : samples) {
        const Vec3 xyz = rgb_to_xyz_d65(ColorSpace::DisplayP3) * rgb;
        const Vec3 lab = xyz_d65_to_oklab(xyz);
        const Vec3 xyzBack = oklab_to_xyz_d65(lab);
        const float err = max_abs_diff(xyz, xyzBack);
        worstErr = std::max(worstErr, err);
        EXPECT(err < 1e-6f);
    }

    // Neutral gray must have exact a=0, b=0 in OkLab across all primaries
    for (float g : {0.05f, 0.18f, 0.5f, 1.0f}) {
        const Vec3 lab = rgb_to_oklab(ColorSpace::Rec2020, {g, g, g});
        EXPECT(std::fabs(lab.y) < 1e-6f);
        EXPECT(std::fabs(lab.z) < 1e-6f);
    }
    std::printf("[PASS] test_oklab_roundtrip (max error = %.2e)\n", worstErr);
}

// ---------------------------------------------------------------------------
// Test 4: Display P3 Red/Green Preserved in P3 Output & Hue-Preserved in sRGB
// ---------------------------------------------------------------------------
void test_p3_preservation_and_srgb_compression() {
    using namespace koma;

    const Vec3 p3RedLin   = {1.0f, 0.0f, 0.0f};
    const Vec3 p3GreenLin = {0.0f, 1.0f, 0.0f};

    // Convert P3 Red & Green into working linear Rec.2020 (preserving the tiny -0.00121 B
    // coordinate of Display P3 Red in Rec.2020, just as Koma's float32 GPU pipeline does).
    const Vec3 p3RedRec2020Lin   = rgb_to_rgb_matrix(ColorSpace::DisplayP3, ColorSpace::Rec2020) * p3RedLin;
    const Vec3 p3GreenRec2020Lin = rgb_to_rgb_matrix(ColorSpace::DisplayP3, ColorSpace::Rec2020) * p3GreenLin;

    // 4a. Display P3 Output MUST preserve P3 Red & Green accurately!
    OutputTransformOptions p3Opt{};
    p3Opt.workingSpace = ColorSpace::Rec2020;
    p3Opt.workingIsLinear = true;
    p3Opt.targetSpace = ColorSpace::DisplayP3;
    p3Opt.displayMode = DisplayMode::WideGamutP3;

    const Vec3 outP3Red   = output_transform_pixel(p3RedRec2020Lin, p3Opt);
    const Vec3 outP3Green = output_transform_pixel(p3GreenRec2020Lin, p3Opt);

    EXPECT_MSG(max_abs_diff(outP3Red, Vec3{1.0f, 0.0f, 0.0f}) < 1e-5f, "P3 Red preserved in P3 output");
    EXPECT_MSG(max_abs_diff(outP3Green, Vec3{0.0f, 1.0f, 0.0f}) < 1e-5f, "P3 Green preserved in P3 output");

    // 4b. sRGB Output MUST compress P3 Red & Green smoothly into [0,1] preserving OkLab L and hue!
    OutputTransformOptions srgbOpt{};
    srgbOpt.workingSpace = ColorSpace::Rec2020;
    srgbOpt.workingIsLinear = true;
    srgbOpt.targetSpace = ColorSpace::SRGB;
    srgbOpt.displayMode = DisplayMode::StandardSDR;

    const Vec3 outSrgbRed   = output_transform_pixel(p3RedRec2020Lin, srgbOpt);
    const Vec3 outSrgbGreen = output_transform_pixel(p3GreenRec2020Lin, srgbOpt);

    // Both must be strictly bounded in [0, 1]
    EXPECT(outSrgbRed.x >= 0.0f && outSrgbRed.x <= 1.0f &&
           outSrgbRed.y >= 0.0f && outSrgbRed.y <= 1.0f &&
           outSrgbRed.z >= 0.0f && outSrgbRed.z <= 1.0f);
    EXPECT(outSrgbGreen.x >= 0.0f && outSrgbGreen.x <= 1.0f &&
           outSrgbGreen.y >= 0.0f && outSrgbGreen.y <= 1.0f &&
           outSrgbGreen.z >= 0.0f && outSrgbGreen.z <= 1.0f);

    // Compare OkLCH lightness & hue before and after compression
    const Vec3 origRedLch   = oklab_to_oklch(rgb_to_oklab(ColorSpace::DisplayP3, p3RedLin));
    const Vec3 compRedLch   = oklab_to_oklch(rgb_to_oklab(ColorSpace::SRGB, eotf(ColorSpace::SRGB, outSrgbRed)));
    const Vec3 origGreenLch = oklab_to_oklch(rgb_to_oklab(ColorSpace::DisplayP3, p3GreenLin));
    const Vec3 compGreenLch = oklab_to_oklch(rgb_to_oklab(ColorSpace::SRGB, eotf(ColorSpace::SRGB, outSrgbGreen)));

    EXPECT_MSG(std::fabs(origRedLch.x - compRedLch.x) < 1e-3f, "P3 Red -> sRGB preserves OkLab L");
    EXPECT_MSG(angle_diff(origRedLch.z, compRedLch.z) < 1e-3f, "P3 Red -> sRGB preserves OkLab hue");
    EXPECT_MSG(compRedLch.y < origRedLch.y, "P3 Red chroma reduced to fit sRGB");

    EXPECT_MSG(std::fabs(origGreenLch.x - compGreenLch.x) < 1e-3f, "P3 Green -> sRGB preserves OkLab L");
    EXPECT_MSG(angle_diff(origGreenLch.z, compGreenLch.z) < 1e-3f, "P3 Green -> sRGB preserves OkLab hue");
    EXPECT_MSG(compGreenLch.y < origGreenLch.y, "P3 Green chroma reduced to fit sRGB");

    // Verify perceptual Rec.2020 (non-linear) working path preserves saturated P3 Green exactly too
    OutputTransformOptions p3PerceptualOpt = p3Opt;
    p3PerceptualOpt.workingIsLinear = false;
    const Vec3 p3GreenRec2020Enc = oetf(ColorSpace::Rec2020, p3GreenRec2020Lin);
    const Vec3 outP3GreenPercep = output_transform_pixel(p3GreenRec2020Enc, p3PerceptualOpt);
    EXPECT_MSG(max_abs_diff(outP3GreenPercep, Vec3{0.0f, 1.0f, 0.0f}) < 1e-5f,
               "P3 Green preserved through perceptual Rec.2020 working path");

    // 4c. Soft-proofing sRGB on Display P3 display must match sRGB-compressed colorimetry
    OutputTransformOptions proofOpt = p3Opt;
    proofOpt.softProof = SoftProofMode::SRGB;
    const Vec3 proofP3Red = output_transform_pixel(p3RedRec2020Lin, proofOpt);
    const Vec3 proofRedXyz = rgb_to_xyz_d65(ColorSpace::DisplayP3) * eotf(ColorSpace::DisplayP3, proofP3Red);
    const Vec3 srgbRedXyz  = rgb_to_xyz_d65(ColorSpace::SRGB) * eotf(ColorSpace::SRGB, outSrgbRed);
    EXPECT_MSG(max_abs_diff(proofRedXyz, srgbRedXyz) < 5e-4f, "Soft-proof sRGB on P3 matches sRGB target");

    // 4d. Buffer helper preserves alpha & matches single-pixel transform
    const float srcBuf[8] = {
        p3RedRec2020Lin.x, p3RedRec2020Lin.y, p3RedRec2020Lin.z, 0.75f,
        p3GreenRec2020Lin.x, p3GreenRec2020Lin.y, p3GreenRec2020Lin.z, 0.25f,
    };
    float dstBuf[8] = {};
    output_transform_buffer(srcBuf, dstBuf, 2, srgbOpt);
    EXPECT(max_abs_diff({dstBuf[0], dstBuf[1], dstBuf[2]}, outSrgbRed) < 1e-6f);
    EXPECT(std::fabs(dstBuf[3] - 0.75f) < 1e-6f);
    EXPECT(max_abs_diff({dstBuf[4], dstBuf[5], dstBuf[6]}, outSrgbGreen) < 1e-6f);
    EXPECT(std::fabs(dstBuf[7] - 0.25f) < 1e-6f);

    std::printf("[PASS] test_p3_preservation_and_srgb_compression (Red dHue=%.2e rad, Green dHue=%.2e rad)\n",
                angle_diff(origRedLch.z, compRedLch.z),
                angle_diff(origGreenLch.z, compGreenLch.z));
}

// ---------------------------------------------------------------------------
// Test 5: CICP Metadata Descriptors
// ---------------------------------------------------------------------------
void test_cicp_descriptors() {
    using namespace koma;
    const auto srgb = get_cicp_descriptor(ColorSpace::SRGB);
    EXPECT(srgb.colorPrimaries == 1 && srgb.transferCharacteristics == 13 &&
           srgb.matrixCoefficients == 0 && srgb.fullRange == 1 && !srgb.requiresIccProfile);

    const auto p3 = get_cicp_descriptor(ColorSpace::DisplayP3);
    EXPECT(p3.colorPrimaries == 12 && p3.transferCharacteristics == 13 &&
           p3.matrixCoefficients == 0 && p3.fullRange == 1 && !p3.requiresIccProfile);

    const auto r2020 = get_cicp_descriptor(ColorSpace::Rec2020);
    EXPECT(r2020.colorPrimaries == 9 && r2020.transferCharacteristics == 14 &&
           r2020.matrixCoefficients == 0 && r2020.fullRange == 1 && !r2020.requiresIccProfile);

    const auto extP3 = get_cicp_descriptor(ColorSpace::ExtendedLinearP3);
    EXPECT(extP3.colorPrimaries == 12 && extP3.transferCharacteristics == 8 &&
           extP3.matrixCoefficients == 0 && extP3.fullRange == 1);

    const auto adobe = get_cicp_descriptor(ColorSpace::AdobeRGB);
    const auto prophoto = get_cicp_descriptor(ColorSpace::ProPhotoRGB);
    EXPECT(adobe.requiresIccProfile && prophoto.requiresIccProfile);

    std::printf("[PASS] test_cicp_descriptors\n");
}

// ---------------------------------------------------------------------------
// Test 6: Synthetic ICC v2 Matrix-TRC & v4 Para3 Parsing + 33^3 Display LUT
// ---------------------------------------------------------------------------
void test_icc_parsing_and_display_lut_33() {
    using namespace koma;

    // Build a synthetic Display-P3-like monitor ICC v2 profile with gamma 2.2 in ICC PCS D50
    const Mat3 p3ToIccD50 = bradford_d65_to_icc_d50() * rgb_to_xyz_d65(ColorSpace::DisplayP3);
    const float testGamma = 2.2f;
    const std::vector<uint8_t> iccV2 = build_synthetic_icc_v2_matrix_trc(
        p3ToIccD50, testGamma, "Koma Test Monitor P3 Gamma 2.2"
    );

    IccMatrixTrcProfile parsedV2{};
    std::string errMsg;
    EXPECT_MSG(parse_icc_matrix_trc(iccV2.data(), iccV2.size(), parsedV2, &errMsg), errMsg);
    EXPECT(parsedV2.valid && !parsedV2.isLutBased);
    EXPECT(parsedV2.description == "Koma Test Monitor P3 Gamma 2.2");
    EXPECT(std::fabs(parsedV2.rTrc.gamma - testGamma) < 0.005f); // u8Fixed8 resolution = 1/256

    // Bake 33^3 Display 3D LUT mapping perceptual Display P3 -> monitor ICC RGB
    auto lut33 = std::make_unique<DisplayLut33>();
    EXPECT_MSG(bake_display_lut_33(parsedV2, ColorSpace::DisplayP3, *lut33, false, 1.0f, &errMsg), errMsg);
    EXPECT(lut33->valid);

    // Verify < 1e-3 error across a grid of interior/saturated colors vs exact analytical monitor encoding
    const Mat3 xyzD65ToMon = parsedV2.xyzD50ToRgb * bradford_d65_to_icc_d50();
    float maxLutErr = 0.0f;
    const float vals[5] = {0.05f, 0.25f, 0.50f, 0.75f, 0.95f};
    for (float r : vals) {
        for (float g : vals) {
            for (float b : vals) {
                const Vec3 p3Enc{r, g, b};
                const Vec3 lutOut = sample_lut_33_tetrahedral(*lut33, p3Enc);

                // Analytical ground truth: DisplayP3 EOTF -> XYZ D65 -> Monitor Linear -> Monitor OETF
                const Vec3 xyz = rgb_to_xyz_d65(ColorSpace::DisplayP3) * eotf(ColorSpace::DisplayP3, p3Enc);
                const Vec3 monLin = clamp_vec3(xyzD65ToMon * xyz, 0.0f, 1.0f);
                const Vec3 expected{
                    parsedV2.rTrc.eval_oetf(monLin.x),
                    parsedV2.gTrc.eval_oetf(monLin.y),
                    parsedV2.bTrc.eval_oetf(monLin.z),
                };
                const float err = max_abs_diff(lutOut, expected);
                maxLutErr = std::max(maxLutErr, err);
                EXPECT_MSG(err < 1e-3f, "33^3 Display LUT tetrahedral accuracy < 1e-3");
            }
        }
    }

    // Also test ICC v4 parametricCurveType (functionType 3: exact sRGB TRC)
    const Mat3 srgbToIccD50 = bradford_d65_to_icc_d50() * rgb_to_xyz_d65(ColorSpace::SRGB);
    const std::array<float, 5> srgbPara3 = {2.4f, 1.0f / 1.055f, 0.055f / 1.055f, 1.0f / 12.92f, 0.04045f};
    const std::vector<uint8_t> iccV4 = build_synthetic_icc_v4_para3(
        srgbToIccD50, srgbPara3, "Koma Test sRGB Para3"
    );
    IccMatrixTrcProfile parsedV4{};
    EXPECT_MSG(parse_icc_matrix_trc(iccV4.data(), iccV4.size(), parsedV4, &errMsg), errMsg);
    EXPECT(parsedV4.valid && parsedV4.rTrc.type == IccTrcCurve::Type::Parametric);
    EXPECT(parsedV4.rTrc.paraFuncType == 3);

    // Bake Rec.2020 -> sRGB monitor ICC LUT and verify wide-gamut Rec.2020 red maps smoothly into [0,1]
    auto lutRec2020ToSrgb = std::make_unique<DisplayLut33>();
    EXPECT_MSG(bake_display_lut_33(parsedV4, ColorSpace::Rec2020, *lutRec2020ToSrgb, false, 1.0f, &errMsg), errMsg);
    const Vec3 wideRedOut = sample_lut_33_tetrahedral(*lutRec2020ToSrgb, {1.0f, 0.0f, 0.0f});
    EXPECT(wideRedOut.x >= 0.0f && wideRedOut.x <= 1.0f &&
           wideRedOut.y >= 0.0f && wideRedOut.y <= 1.0f &&
           wideRedOut.z >= 0.0f && wideRedOut.z <= 1.0f);

    // Reject corrupted ICC payloads cleanly
    const uint8_t garbage[32] = {0};
    IccMatrixTrcProfile bad{};
    EXPECT(!parse_icc_matrix_trc(garbage, sizeof(garbage), bad));

    std::printf("[PASS] test_icc_parsing_and_display_lut_33 (max LUT error = %.2e)\n", maxLutErr);
}

// ---------------------------------------------------------------------------
// Test 7: Windows ACM vs Legacy-ICC Double-CMS Prevention State Machine
// ---------------------------------------------------------------------------
void test_windows_double_cms_prevention() {
    using namespace koma;

    // Branch 1: Win11 ACM enabled WITH monitor ICC profile -> MUST use ScRgbFp16 and DISABLE app ICC LUT!
    {
        WinMonitorState st{};
        st.advancedColorSupported = true;
        st.advancedColorEnabled = true;
        st.hasMonitorIccProfile = true;
        st.iccProfileIsValid = true;

        const WindowsDisplayStrategy s = resolve_windows_display_strategy(st);
        EXPECT(s.mode == WindowsSwapChainMode::ScRgbFp16);
        EXPECT(s.dxgiFormat == WinDxgiFormat::R16G16B16A16_FLOAT);
        EXPECT(s.dxgiColorSpace == WinDxgiColorSpace::RGB_FULL_G10_NONE_P709);
        EXPECT(s.displayMode == DisplayMode::ScRgbFp16);
        EXPECT(!s.enableAppMonitorIccLut);
        EXPECT(s.doubleCmsPrevented);
    }

    // Branch 2: Win11 ACM enabled WITHOUT monitor ICC profile -> ScRgbFp16, no ICC LUT
    {
        WinMonitorState st{};
        st.advancedColorSupported = true;
        st.advancedColorEnabled = true;
        st.hasMonitorIccProfile = false;

        const WindowsDisplayStrategy s = resolve_windows_display_strategy(st);
        EXPECT(s.mode == WindowsSwapChainMode::ScRgbFp16);
        EXPECT(!s.enableAppMonitorIccLut);
        EXPECT(!s.doubleCmsPrevented);
    }

    // Branch 3: Legacy SDR desktop + valid ICC (10-bit preferred) -> SdrWithMonitorIccLut
    {
        WinMonitorState st{};
        st.advancedColorEnabled = false;
        st.hasMonitorIccProfile = true;
        st.iccProfileIsValid = true;
        st.prefer10BitSdr = true;

        const WindowsDisplayStrategy s = resolve_windows_display_strategy(st);
        EXPECT(s.mode == WindowsSwapChainMode::SdrWithMonitorIccLut);
        EXPECT(s.dxgiFormat == WinDxgiFormat::R10G10B10A2_UNORM);
        EXPECT(s.dxgiColorSpace == WinDxgiColorSpace::RGB_FULL_G22_NONE_P709);
        EXPECT(s.displayMode == DisplayMode::MonitorIccLut);
        EXPECT(s.enableAppMonitorIccLut);
        EXPECT(!s.doubleCmsPrevented);
    }

    // Branch 4: Legacy SDR desktop + valid ICC (8-bit fallback) -> R8G8B8A8_UNORM + LUT
    {
        WinMonitorState st{};
        st.advancedColorEnabled = false;
        st.hasMonitorIccProfile = true;
        st.iccProfileIsValid = true;
        st.prefer10BitSdr = false;

        const WindowsDisplayStrategy s = resolve_windows_display_strategy(st);
        EXPECT(s.mode == WindowsSwapChainMode::SdrWithMonitorIccLut);
        EXPECT(s.dxgiFormat == WinDxgiFormat::R8G8B8A8_UNORM);
        EXPECT(s.enableAppMonitorIccLut);
    }

    // Branch 5: Legacy SDR desktop WITHOUT ICC -> Safe sRGB gamut compression (NOT unclamped!)
    {
        WinMonitorState st{};
        st.advancedColorEnabled = false;
        st.hasMonitorIccProfile = false;

        const WindowsDisplayStrategy s = resolve_windows_display_strategy(st);
        EXPECT(s.mode == WindowsSwapChainMode::SdrFallbackSrgb);
        EXPECT(s.displayMode == DisplayMode::StandardSDR);
        EXPECT(s.engineTargetSpace == ColorSpace::SRGB);
        EXPECT(!s.enableAppMonitorIccLut);
        EXPECT(s.applySrgbGamutCompression);
    }

    // Branch 6: Legacy SDR desktop with CORRUPT ICC -> Safe sRGB gamut compression
    {
        WinMonitorState st{};
        st.advancedColorEnabled = false;
        st.hasMonitorIccProfile = true;
        st.iccProfileIsValid = false;

        const WindowsDisplayStrategy s = resolve_windows_display_strategy(st);
        EXPECT(s.mode == WindowsSwapChainMode::SdrFallbackSrgb);
        EXPECT(!s.enableAppMonitorIccLut);
        EXPECT(s.applySrgbGamutCompression);
    }

    // Controller integration: cache baking + WM_DISPLAYCHANGE invalidation + Double-CMS prevention
    {
        WinDisplayCmsController ctrl;
        const Mat3 p3ToIccD50 = bradford_d65_to_icc_d50() * rgb_to_xyz_d65(ColorSpace::DisplayP3);
        const auto iccBytes = build_synthetic_icc_v2_matrix_trc(p3ToIccD50, 2.2f, "Win Legacy Monitor");

        WinMonitorState legacy{};
        legacy.advancedColorEnabled = false;
        const auto& e1 = ctrl.configure_monitor("DISPLAY1", legacy, iccBytes.data(), iccBytes.size());
        EXPECT(e1.strategy.mode == WindowsSwapChainMode::SdrWithMonitorIccLut);
        EXPECT(e1.displayLut.valid);
        EXPECT(e1.matches(e1.state, ColorSpace::Rec2020, false));
        EXPECT(!e1.matches(e1.state, ColorSpace::Rec2020, true));
        EXPECT(!e1.matches(e1.state, ColorSpace::DisplayP3, false));
        WinMonitorState changed = e1.state;
        changed.sdrWhiteLevelNits = 160.f;
        EXPECT(!e1.matches(changed, ColorSpace::Rec2020, false));
        const auto& p3 = ctrl.configure_monitor("DISPLAY1", legacy, iccBytes.data(),
                                                iccBytes.size(), ColorSpace::DisplayP3, true);
        EXPECT(p3.matches(p3.state, ColorSpace::DisplayP3, true));
        EXPECT(p3.strategy.engineTargetSpace == ColorSpace::DisplayP3);
        // A profile advertised by the OS can be unreadable after a display change.
        const auto& absent = ctrl.configure_monitor("DISPLAY1", p3.state);
        EXPECT(!absent.iccProfile.valid && !absent.displayLut.valid);
        EXPECT(absent.strategy.mode == WindowsSwapChainMode::SdrFallbackSrgb);

        // Simulate WM_DISPLAYCHANGE (user enabled Win11 ACM on DISPLAY1)
        const uint64_t prevGen = ctrl.generation();
        ctrl.on_display_change();
        EXPECT(ctrl.generation() == prevGen + 1);
        EXPECT(ctrl.find_cached("DISPLAY1") == nullptr);

        WinMonitorState acm{};
        acm.advancedColorEnabled = true;
        const auto& e2 = ctrl.configure_monitor("DISPLAY1", acm, iccBytes.data(), iccBytes.size());
        EXPECT(e2.strategy.mode == WindowsSwapChainMode::ScRgbFp16);
        EXPECT(e2.strategy.doubleCmsPrevented);
        EXPECT(!e2.displayLut.valid); // LUT must NOT be baked/active when ACM is on!
    }

    std::printf("[PASS] test_windows_double_cms_prevention\n");
}

// ---------------------------------------------------------------------------
// Test 8: Android Vulkan Wide-Gamut P3 vs sRGB Fallback & OEM Vivid Warning
// ---------------------------------------------------------------------------
void test_android_display_strategy() {
    using namespace koma;

    // Branch 1: Full P3 + FP16 + Android 14 Ultra HDR + clean OEM
    {
        AndroidDisplayCaps caps{};
        caps.apiLevel = 34;
        caps.activityWideColorEnabled = true;
        caps.displayIsWideColorGamut = true;
        caps.vulkanSupportsDisplayP3 = true;
        caps.vulkanSupportsFp16Swapchain = true;
        caps.vulkanSupports10BitSwapchain = true;
        caps.ultraHdrGainMapSupported = true;
        caps.oemVividModeSuspected = false;

        const AndroidDisplayStrategy s = resolve_android_display_strategy(caps);
        EXPECT(s.wideColorActive);
        EXPECT(s.vkColorSpace == AndroidVkColorSpace::DISPLAY_P3_NONLINEAR_EXT);
        EXPECT(s.vkFormat == AndroidVkFormat::R16G16B16A16_SFLOAT);
        EXPECT(s.engineTargetSpace == ColorSpace::DisplayP3);
        EXPECT(!s.useEngineSrgbGamutCompression);
        EXPECT(!s.showOemVividModeWarning);
        EXPECT(s.ultraHdrExportAvailable);
    }

    // Branch 2: Full P3 without FP16 -> 10-bit A2B10G10R10 + OEM Vivid Warning
    {
        AndroidDisplayCaps caps{};
        caps.apiLevel = 33;
        caps.activityWideColorEnabled = true;
        caps.displayIsWideColorGamut = true;
        caps.vulkanSupportsDisplayP3 = true;
        caps.vulkanSupportsFp16Swapchain = false;
        caps.vulkanSupports10BitSwapchain = true;
        caps.ultraHdrGainMapSupported = true; // API 33 < 34 -> not available
        caps.oemVividModeSuspected = true;

        const AndroidDisplayStrategy s = resolve_android_display_strategy(caps);
        EXPECT(s.wideColorActive);
        EXPECT(s.vkColorSpace == AndroidVkColorSpace::DISPLAY_P3_NONLINEAR_EXT);
        EXPECT(s.vkFormat == AndroidVkFormat::A2B10G10R10_UNORM_PACK32);
        EXPECT(s.showOemVividModeWarning);
        EXPECT(!s.ultraHdrExportAvailable);
    }

    // Branch 3: Activity wide-color NOT enabled -> sRGB fallback + perceptual gamut compression
    {
        AndroidDisplayCaps caps{};
        caps.activityWideColorEnabled = false;
        caps.displayIsWideColorGamut = true;
        caps.vulkanSupportsDisplayP3 = true;

        const AndroidDisplayStrategy s = resolve_android_display_strategy(caps);
        EXPECT(!s.wideColorActive);
        EXPECT(s.vkColorSpace == AndroidVkColorSpace::SRGB_NONLINEAR_KHR);
        EXPECT(s.engineTargetSpace == ColorSpace::SRGB);
        EXPECT(s.useEngineSrgbGamutCompression);
    }

    // Branch 4: Display hardware is NOT wide gamut -> sRGB fallback
    {
        AndroidDisplayCaps caps{};
        caps.activityWideColorEnabled = true;
        caps.displayIsWideColorGamut = false;
        caps.vulkanSupportsDisplayP3 = true;

        const AndroidDisplayStrategy s = resolve_android_display_strategy(caps);
        EXPECT(!s.wideColorActive);
        EXPECT(s.vkColorSpace == AndroidVkColorSpace::SRGB_NONLINEAR_KHR);
        EXPECT(s.useEngineSrgbGamutCompression);
    }

    // Branch 5: Vulkan driver lacks DISPLAY_P3_NONLINEAR_EXT -> sRGB fallback + OEM warning preserved
    {
        AndroidDisplayCaps caps{};
        caps.activityWideColorEnabled = true;
        caps.displayIsWideColorGamut = true;
        caps.vulkanSupportsDisplayP3 = false;
        caps.oemVividModeSuspected = true;

        const AndroidDisplayStrategy s = resolve_android_display_strategy(caps);
        EXPECT(!s.wideColorActive);
        EXPECT(s.vkColorSpace == AndroidVkColorSpace::SRGB_NONLINEAR_KHR);
        EXPECT(s.useEngineSrgbGamutCompression);
        EXPECT(s.showOemVividModeWarning);
    }

    // OEM manufacturer heuristic check
    EXPECT(is_oem_vivid_mode_prone_manufacturer("Samsung"));
    EXPECT(is_oem_vivid_mode_prone_manufacturer("Xiaomi"));
    EXPECT(!is_oem_vivid_mode_prone_manufacturer("Google"));

    std::printf("[PASS] test_android_display_strategy\n");
}

void test_lcms_sources() {
    using namespace koma;
    IccMatrixTrcProfile monitor;
    monitor.valid = monitor.isLutBased = true;
    auto lut = std::make_unique<DisplayLut33>();
    std::string error;
    EXPECT(!bake_display_lut_33(monitor, ColorSpace::SRGB, *lut, false, 1.f, &error));
    EXPECT(!lut->valid && !error.empty());
#ifdef KOMA_USE_LCMS2
    // Force the LittleCMS branch with a synthetic linear sRGB monitor. Compare
    // exact lattice nodes in the overlap of all gamuts, without interpolation.
    monitor.rawBytes = build_synthetic_icc_v2_matrix_trc(
        bradford_d65_to_icc_d50() * rgb_to_xyz_d65(ColorSpace::SRGB), 1.0f);
    for (auto cs : {ColorSpace::SRGB, ColorSpace::DisplayP3, ColorSpace::AdobeRGB,
                    ColorSpace::ProPhotoRGB, ColorSpace::Rec2020, ColorSpace::ExtendedLinearP3}) {
        for (bool linear : {false, true}) {
            EXPECT_MSG(bake_display_lut_33(monitor, cs, *lut, linear, 1.f, &error), error);
            const Vec3 input{0.625f, 0.5f, 0.4375f};
            const auto expected = rgb_to_rgb_matrix(cs, ColorSpace::SRGB) * (linear ? input : eotf(cs, input));
            const auto actual = sample_lut_33_tetrahedral(*lut, input);
            EXPECT_MSG(max_abs_diff(expected, actual) < 0.001f,
                       "LCMS source " + std::to_string(int(cs)) + ", linear " + std::to_string(linear));
        }
    }
#endif
}

} // namespace

int main() {
    test_lcms_sources();
    test_matrix_roundtrips();
    test_oetf_eotf_roundtrips();
    test_oklab_roundtrip();
    test_p3_preservation_and_srgb_compression();
    test_cicp_descriptors();
    test_icc_parsing_and_display_lut_33();
    test_windows_double_cms_prevention();
    test_android_display_strategy();

    if (g_failures == 0) {
        std::printf("\nALL KOMA PLATFORM CMS TESTS PASSED (0 failures)\n");
        return 0;
    }
    std::fprintf(stderr, "\nKOMA PLATFORM CMS TESTS FAILED (%d failures)\n", g_failures);
    return 1;
}
