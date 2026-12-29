#pragma once
#include <cmath>
#include <cstddef>

// Persisted mask shape shared by Foundation and the portable JSON adapter.
// Segmentation masks can be fully described by a raster and numeric controls.
// A name and an empty stroke list are optional in this compact form.
namespace koma::edit::mask {
inline constexpr std::size_t maxLayers=12;
inline constexpr std::size_t maxPoints=16000;
inline constexpr std::size_t maxExtent=2048;
inline constexpr std::size_t maxEncodedBytes=6000000;

inline bool validLayout(double kind, bool raster, bool named, bool strokes, bool preset=false) {
    if (!(kind>=0 && kind<=6) || std::floor(kind)!=kind) return false;
    if (kind>=5 && raster) return true;
    return !raster && (kind<5 || preset) && named && strokes;
}
} // namespace koma::edit::mask
