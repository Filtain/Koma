#include "../../core/raw/koma_resize.hpp"
#include <Accelerate/Accelerate.h>

namespace koma::raw {

bool resize_preview(const float* src, size_t w, size_t h, float* dst, size_t nw, size_t nh) {
    if (!src || !dst || !nw || !nh || nw > w || nh > h || w > SIZE_MAX / h / (4 * sizeof(float))) return false;
    vImage_Buffer in{const_cast<float*>(src), h, w, w * 4 * sizeof(float)};
    vImage_Buffer out{dst, nh, nw, nw * 4 * sizeof(float)};
    if (vImageScale_ARGBFFFF(&in, &out, nullptr, kvImageHighQualityResampling)) return false;
    for (size_t i = 0; i < nw * nh; ++i) dst[i*4 + 3] = 1.f;
    return true;
}

} // namespace koma::raw
