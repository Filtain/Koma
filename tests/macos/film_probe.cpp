// Feed a linear-sRGB float chart through the real engine and read back Display P3.
// The test driver supplies the shader, assets, versions and stocks explicitly.
#ifdef KOMA_PROBE_OPENCL
#include "koma_compute_engine.hpp"
#else
#include "chromafilm_metal.h"
#endif
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
#include "koma_color_space.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <vector>

// A moderate-chroma ring remains inside the working gamut. The relative
// chroma gain should depend on hue, independent of the RGB channel ordering.
static bool verify_grade(CFEngineRef engine) {
    using namespace koma;
    constexpr std::array<float, 7> hues{35, 47, 60, 118, 185, 253, 329};
    constexpr int n = static_cast<int>(hues.size());
    std::array<float, 4*n> pixels{}, before{}, after{}, canvas{}, encoded{};
    for (int i = 0; i < n; ++i) {
        const auto lab = oklch_to_oklab({.62f, .06f, hues[i] * .01745329252f});
        const auto rgb = oklab_to_rgb(ColorSpace::SRGB, lab);
        for (int j = 0; j < 3; ++j) pixels[4*i+j] = rgb[j];
        pixels[4*i+3] = 1;
    }
    cf_engine_set_source(engine, 9, 0.f);
    if (cf_engine_prepare_original(engine, pixels.data(), n, 1, 0, 0.f, nullptr)) return false;
    CFGradingOptions grade{};
    cf_grading_init_default(&grade);
    grade.enabled = 0;
    if (cf_engine_apply_grading(engine, &grade, before.data(), nullptr, nullptr)) return false;
    grade.enabled = 1;
    grade.vibrance = .80f;
    if (cf_engine_apply_grading(engine, &grade, after.data(), nullptr, nullptr)) return false;
#ifdef KOMA_PROBE_OPENCL
    engine->gpu.read(engine->output(true,CF_COLOR_SPACE_EXTENDED_LINEAR_P3,CF_SOFT_PROOF_NONE,true),canvas.data());
#else
    if (cf_engine_render_canvas(engine, 1, CF_SOFT_PROOF_NONE, nullptr, nullptr) == 0 ||
        cf_engine_render_canvas(engine, 1, CF_SOFT_PROOF_NONE, canvas.data(), nullptr)) return false;
#endif
    if (cf_engine_output_transform(engine, 1, CF_COLOR_SPACE_DISPLAY_P3, CF_SOFT_PROOF_NONE,
                                   encoded.data(), nullptr)) return false;
    const auto chroma = [](Vec3 working) {
        return oklab_to_oklch(rgb_to_oklab(ColorSpace::Rec2020, eotf(ColorSpace::SRGB, working))).y;
    };
    for (int i = 0; i < n; ++i) {
        const int k = 4*i;
        Vec3 a{before[k], before[k+1], before[k+2]};
        Vec3 b{after[k], after[k+1], after[k+2]};
        const float spread = std::max({a.x,a.y,a.z}) - std::min({a.x,a.y,a.z});
        const float expected = 1 + grade.vibrance * .85f * (1 - spread) * (i < 3 ? .55f : 1.f);
        const float actual = chroma(b) / chroma(a);
        if (!(std::abs(actual - expected) < .001f)) {
            std::fprintf(stderr, "Vibrance hue %.0f: expected %.6f, got %.6f\n", hues[i], expected, actual);
            return false;
        }
        for (int j = 0; j < 3; ++j) {
            const float code = oetf_channel(ColorSpace::DisplayP3, canvas[k+j]);
            if (!(std::abs(code - encoded[k+j]) < 1.e-5f)) return false;
        }
    }
    std::puts("PASS v9 OkLCH skin protection, other hues and linear P3 canvas readback");
    return true;
}

#include "../core/film_tiles.hpp"

int main(int argc, char** argv) {
#ifdef _WIN32
    _setmode(_fileno(stdin),_O_BINARY);
    _setmode(_fileno(stdout),_O_BINARY);
#endif
    const bool grading = argc == 4 && !std::strcmp(argv[3], "--check-grade");
    const bool large=argc==4 && !std::strcmp(argv[3],"--check-large");
    const bool tiles=large || (argc==4 && !std::strcmp(argv[3],"--check-tiles"));
    if (!grading && !tiles && argc < 8) return 2;
    char err[1024]{};
    auto engine = cf_engine_create(argv[1], argv[2], err, sizeof(err));
    if (!engine) {
        std::fprintf(stderr, "Engine init: %s\n", err);
        return 3;
    }
    std::fprintf(stderr,"Adapter %s\n", cf_engine_gpu_name(engine));
    if (grading || tiles) {
        const bool ok = tiles?verify_tiles(engine,large):verify_grade(engine);
        cf_engine_destroy(engine);
        return ok ? 0 : 11;
    }
    const int w = std::atoi(argv[3]), h = std::atoi(argv[4]);
    const int first = std::atoi(argv[5]), last = std::atoi(argv[6]);
    if (first < 1 || first > last || last > CF_RENDER_VERSION ||
        w <= 0 || h <= 0 || w > 4096 || h > 4096) return 4;
    std::vector<float> input(w*h*4), output(input.size());
    if (std::fread(input.data(), sizeof(float), input.size(), stdin) != input.size()) return 5;
    CFDevelopOptions dev{};
    dev.format_width_mm = 36;
    dev.crop_fraction = 1;
    dev.seed = 42;
    dev.enable_grain = std::getenv("KOMA_PROBE_GRAIN") != nullptr;
    for (int i = 7; i < argc; ++i) {
        if (cf_engine_load_recipe(engine, argv[i], err, sizeof(err))) {
            std::fprintf(stderr, "Recipe %s: %s\n", argv[i], err);
            return 6;
        }
        for (int v = first; v <= last; ++v) {
            cf_engine_set_source(engine, v, .4f);
            if (cf_engine_develop_negative(engine, input.data(), w, h, &dev, nullptr)) return 7;
            for (int mode : {CF_OUTPUT_SCANNER, CF_OUTPUT_RA4_GLOSSY, CF_OUTPUT_SCAN_NARROW,
                             CF_OUTPUT_SCAN_BROAD, CF_OUTPUT_SCAN_PORTRA_1}) {
                if (mode > CF_OUTPUT_RA4_GLOSSY && !std::getenv("KOMA_PROBE_ALL_HEADS")) continue;
                CFDarkroomOptions dark{};
                dark.output_mode = mode;
                if (cf_engine_output_darkroom(engine, &dark, nullptr, nullptr, nullptr) ||
                    cf_engine_output_transform(engine, 0, CF_COLOR_SPACE_DISPLAY_P3, CF_SOFT_PROOF_NONE,
                                               output.data(), nullptr)) return 8;
                if (std::fwrite(output.data(), sizeof(float), output.size(), stdout) != output.size()) return 9;
            }
        }
    }
    cf_engine_destroy(engine);
    return std::fflush(stdout) ? 10 : 0;
}
