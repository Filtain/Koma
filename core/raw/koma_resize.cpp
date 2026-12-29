#include "koma_resize.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace koma::raw {

bool resize_area(const float* src, size_t w, size_t h, float* dst, size_t nw, size_t nh) {
    if (!src || !dst || !nw || !nh || nw > w || nh > h || w > SIZE_MAX / h / (4 * sizeof(float))) return false;
    const double dx = double(w) / nw, dy = double(h) / nh;
    for (size_t y = 0; y < nh; ++y) {
        const double y0 = y * dy, y1 = (y + 1) * dy;
        const size_t endY = std::min(h, size_t(std::ceil(y1)));
        for (size_t x = 0; x < nw; ++x) {
            const double x0 = x * dx, x1 = (x + 1) * dx;
            const size_t endX = std::min(w, size_t(std::ceil(x1)));
            double sum[3]{};
            for (size_t j = size_t(y0); j < endY; ++j) {
                const double wy = std::min(y1, double(j + 1)) - std::max(y0, double(j));
                for (size_t i = size_t(x0); i < endX; ++i) {
                    const double area = wy * (std::min(x1, double(i + 1)) - std::max(x0, double(i)));
                    for (size_t k = 0; k < 3; ++k) sum[k] += area * src[(j*w + i)*4 + k];
                }
            }
            for (size_t k = 0; k < 3; ++k) dst[(y*nw + x)*4 + k] = float(sum[k] / (dx*dy));
            dst[(y*nw + x)*4 + 3] = 1.f;
        }
    }
    return true;
}

#ifndef KOMA_NATIVE_RESIZE
bool resize_preview(const float* src, size_t w, size_t h, float* dst, size_t nw, size_t nh) {
    return resize_area(src, w, h, dst, nw, nh);
}
#endif

} // namespace koma::raw
