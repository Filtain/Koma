// Write the actual native WebGPU uniform layout and C++ reference output for
// each case. The first 42 records are the built-in Metal film pipeline.
#include "koma_gpu_params.hpp"
#include <array>
#include <cstdio>
#include <memory>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

int main() {
    using namespace koma;
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    std::array<float, 256 * 4> pixels{}, output{};
    if (std::fread(pixels.data(), sizeof(float), pixels.size(), stdin) != pixels.size()) return 2;
    auto emit = [&](const OutputTransformOptions& opt) {
        WebGpuOutputParams params{};
        params.tex_size[0] = params.tex_size[1] = 16.f;
        if (!params.set_transform(opt)) return false;
        output_transform_buffer(pixels.data(), output.data(), 256, opt);
        return std::fwrite(&params, sizeof(params), 1, stdout) == 1 &&
               std::fwrite(output.data(), sizeof(float), output.size(), stdout) == output.size();
    };
    for (int target = 0; target < 6; ++target) {
        for (int proof = 0; proof < 6; ++proof) {
            if (!emit(film_output_options(9, ColorSpace(target), SoftProofMode(proof)))) return 3;
        }
    }
    // Paper-white Metal canvas and projected variants both use this intent.
    for (int proof = 0; proof < 6; ++proof) {
        auto canvas = film_output_options(9, ColorSpace::ExtendedLinearP3, SoftProofMode(proof));
        canvas.clampExtendedLinearP3 = true;
        if (!emit(canvas)) return 3;
    }
    for (int src = 0; src < 6; ++src) {
        for (bool linear : {false, true}) {
            for (const auto target : {ColorSpace::SRGB, ColorSpace::ExtendedLinearP3}) {
                OutputTransformOptions opt;
                opt.workingSpace = ColorSpace(src);
                opt.workingIsLinear = linear;
                opt.targetSpace = target;
                opt.clampExtendedLinearP3 = false;
                if (!emit(opt)) return 4;
            }
        }
    }
    auto opt = film_output_options(8, ColorSpace::ExtendedLinearP3);
    if (!emit(opt)) return 5;
    opt = film_output_options(9, ColorSpace::SRGB, SoftProofMode::AdobeRGB);
    opt.showOutOfGamutOverlay = true;
    if (!emit(opt)) return 6;
    opt.displayMode = DisplayMode::ScRgbFp16;
    if (!emit(opt)) return 7;
    auto lut = std::make_unique<DisplayLut33>();
    if (std::fread(lut->data.data(), sizeof(float), lut->data.size(), stdin) != lut->data.size()) return 8;
    lut->valid = true;
    lut->inputSpace = ColorSpace::DisplayP3;
    opt = film_output_options(9, ColorSpace::DisplayP3);
    opt.displayMode = DisplayMode::MonitorIccLut;
    opt.monitorDisplayLut = lut.get();
    if (!emit(opt)) return 9;
    lut->inputIsLinear = true;
    if (!emit(opt)) return 10;
    return std::fflush(stdout) ? 11 : 0;
}
