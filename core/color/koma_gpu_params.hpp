#pragma once
#include "koma_color_space.hpp"
#include <cstddef>
#include <cstdint>

namespace koma {

// Buffer 0 of k_output_transform. v8 callers sent zero padding in the last 12 bytes.
struct MetalOutputParams {
    uint32_t width, height, src_is_wide, target_space;
    uint32_t soft_proof, render_version, clamp_linear_p3, reserved;
};
static_assert(sizeof(MetalOutputParams) == 32 && offsetof(MetalOutputParams, render_version) == 20);

struct HistogramParams {
    uint32_t width, height;
    float red, green, blue;
    uint32_t linear_p3;
};
static_assert(sizeof(HistogramParams) == 24);

// Binding 0 of koma_output_transform.wgsl. The original 64-byte prefix is
// unchanged. New hosts must allocate the entire uniform buffer.
struct alignas(16) WebGpuOutputParams {
    uint32_t working_space = 0, working_is_linear = 0, target_space = 0, soft_proof_mode = 0;
    uint32_t display_mode = 0, lut_input_space = 0, lut_input_linear = 0, show_oog_overlay = 0;
    float soft_knee = 1, split_ratio = -1, zoom_scale = 1, aspect_ratio = 1;
    float pan_offset[2]{}, tex_size[2]{};
    uint32_t working_uses_srgb_oetf = 0, preserve_extended_p3 = 0, reserved[2]{};

    // Custom proof ICCs require the CPU matrix/TRC path. Never substitute sRGB.
    bool set_transform(const OutputTransformOptions& opt) {
        if (!output_transform_supported(opt) || opt.softProof > SoftProofMode::Rec2020 ||
            opt.targetSpace > ColorSpace::ExtendedLinearP3 ||
            opt.workingSpace > ColorSpace::ExtendedLinearP3 ||
            opt.displayMode > DisplayMode::MonitorIccLut) return false;
        if (opt.displayMode == DisplayMode::MonitorIccLut) {
            if (!opt.monitorDisplayLut || !opt.monitorDisplayLut->valid) return false;
            lut_input_space = static_cast<uint32_t>(opt.monitorDisplayLut->inputSpace);
            lut_input_linear = opt.monitorDisplayLut->inputIsLinear;
        }
        working_space = static_cast<uint32_t>(opt.workingSpace);
        working_is_linear = opt.workingIsLinear;
        target_space = static_cast<uint32_t>(opt.targetSpace);
        soft_proof_mode = static_cast<uint32_t>(opt.softProof);
        display_mode = static_cast<uint32_t>(opt.displayMode);
        show_oog_overlay = opt.showOutOfGamutOverlay;
        soft_knee = opt.softKnee;
        working_uses_srgb_oetf = opt.workingUsesSrgbOetf;
        preserve_extended_p3 = !opt.clampExtendedLinearP3;
        return true;
    }
};
static_assert(sizeof(WebGpuOutputParams) == 80 && offsetof(WebGpuOutputParams, working_uses_srgb_oetf) == 64);

} // namespace koma
