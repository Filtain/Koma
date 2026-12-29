#pragma once
#include <cstddef>

namespace koma::raw {

// Downsample oriented, unpremultiplied RGBA32F. Preserve signed channels.
// The RAW5 protocol always produces opaque pixels.
using Resize = bool(const float*, size_t, size_t, float*, size_t, size_t);
Resize resize_area;
Resize resize_preview; // the selected native adapter, or the portable area filter

} // namespace koma::raw
