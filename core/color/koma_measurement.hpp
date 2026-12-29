#pragma once
#include "koma_color_space.hpp"
#include <algorithm>
#include <cmath>

namespace koma {

inline float finite_sample(float v, float fallback = 0.f) {
    return std::isfinite(v) ? v : fallback;
}

inline float unit_sample(float v) {
    return std::clamp(finite_sample(v), 0.f, 1.f);
}

inline uint32_t sample_bin(float v) {
    return static_cast<uint32_t>(unit_sample(v) * 255.f + .5f);
}

// Meter the decoded extended-linear sRGB image. Versions 1..8 retain the
// original per-channel clipping and version 1 uses the original night ceiling.
float scene_metering_ev(const float* rgba, uint32_t width, uint32_t height, bool raw, int version);

struct Histogram {
    uint32_t r[256]{}, g[256]{}, b[256]{}, luma[256]{};
    uint32_t total_pixels = 0;
    float shadow_clip_pct = 0, highlight_clip_pct = 0;
};

// Output scopes measure displayed code values. Linear P3 is encoded for
// display before binning. The input is always unpremultiplied float RGBA.
template<class Bins = Histogram>
void compute_histogram(const float* pixels, uint32_t w, uint32_t h, ColorSpace space, Bins& bins) {
    bins = {};
    if (!pixels || !w || !h || uint64_t(w) * h > UINT32_MAX) return;
    bins.total_pixels = w * h;
    const Vec3 weights = luma_weights(space);
    uint32_t light = 0, shadow = 0;
    for (size_t i = 0; i < bins.total_pixels; ++i) {
        const auto p = pixels + i * 4;
        Vec3 v{unit_sample(p[0]), unit_sample(p[1]), unit_sample(p[2])};
        if (space == ColorSpace::ExtendedLinearP3) v = oetf(ColorSpace::DisplayP3, v);
        const auto r = sample_bin(v.x), g = sample_bin(v.y), b = sample_bin(v.z);
        ++bins.r[r];
        ++bins.g[g];
        ++bins.b[b];
        ++bins.luma[sample_bin(dot(weights, v))];
        light += std::max({r, g, b}) == 255;
        shadow += std::min({r, g, b}) == 0;
    }
    bins.highlight_clip_pct = 100.f * light / bins.total_pixels;
    bins.shadow_clip_pct = 100.f * shadow / bins.total_pixels;
}

} // namespace koma
