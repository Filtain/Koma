#include "koma_measurement.hpp"
#include <vector>

namespace koma {

float scene_metering_ev(
    const float* rgba_linear,
    uint32_t width,
    uint32_t height,
    bool is_raw,
    int version
) {
    if (!rgba_linear || width == 0 || height == 0) return 0.0f;
    if (uint64_t(width) * height > SIZE_MAX / (4 * sizeof(float))) return 0.f;
    const bool legacy = version == 1;
    const Vec3 weights = luma_weights(ColorSpace::SRGB);
    size_t nPix = static_cast<size_t>(width) * height;
    // Match the sampling stride and lower order statistics of the original meter.
    size_t step = std::max<size_t>(nPix / 120000, 1);
    std::vector<double> ys;
    ys.reserve(nPix / step + 1);
    for (size_t i = 0; i < nPix; i += step) {
        const float* sample = rgba_linear + 4 * i;
        if (!std::isfinite(sample[0]) || !std::isfinite(sample[1]) || !std::isfinite(sample[2])) continue;
        if (version >= 9) {
            // Preserve signed RGB excursions until after the projection onto CIE Y.
            const double y = double(weights.x) * sample[0] + double(weights.y) * sample[1] + double(weights.z) * sample[2];
            ys.push_back(std::max(0., y));
        } else {
            const double r = std::max<double>(sample[0], 0.0);
            const double g = std::max<double>(sample[1], 0.0);
            const double b = std::max<double>(sample[2], 0.0);
            ys.push_back(0.2126 * r + 0.7152 * g + 0.0722 * b);
        }
    }
    if (ys.empty()) return 0.f;
    std::sort(ys.begin(), ys.end());
    auto pct = [&](double p) -> double {
        size_t idx = std::min<size_t>(static_cast<size_t>(p * 0.01 * (ys.size() - 1)), ys.size() - 1);
        return ys[idx];
    };
    double p10 = pct(10.0), p50 = pct(50.0), p85 = pct(85.0), p95 = pct(95.0), p98 = pct(98.0);
    double log_sum = 0.0;
    size_t cnt = 0;
    double lo = std::max(p10, 1e-4), hi = std::max(p85, 2e-4);
    for (double y : ys) {
        if (y >= lo && y <= hi) {
            log_sum += std::log(std::max(y, 1e-4));
            cnt++;
        }
    }
    double gmean = (cnt > 0) ? std::exp(log_sum / cnt) : 0.14;
    if (!is_raw) {
        double ev = std::log2(0.18 / std::max(gmean, 1e-4));
        return static_cast<float>(std::clamp(ev * 0.25, -0.22, 0.30));
    }
    bool is_night = (p50 < 0.025) && (p85 < 0.065) && (p95 < 0.16) && (p95 / std::max(p50, 1e-4) > 5.0);
    if (is_night) {
        double ev_lit = std::log2(0.095 / std::max(p85, 1e-3));
        double ceiling = 1.55;
        if (!legacy && ev_lit > ceiling) {
            // Allow up to 0.70 EV extra on dim scenes. Keep the 95th percentile
            // near middle grey and leave headroom for bright lamps (linear Y).
            double headroom = std::min(0.20 / std::max(p95, 1e-4),
                                       2.4 / std::max(pct(99.9), 1e-4));
            ceiling = std::clamp(std::log2(headroom), ceiling, 2.25);
        }
        return static_cast<float>(std::clamp(ev_lit, 0.55, ceiling));
    }
    double ev_mid = std::log2(0.105 / std::max(gmean, 1e-4));
    double ev_hi = std::log2(2.4 / std::max(p98, 1e-3)) + 0.90;
    double ev = std::min(ev_mid, std::max(ev_hi, 1.55));
    return static_cast<float>(std::clamp(ev, 0.35, 2.25));
}

} // namespace koma
