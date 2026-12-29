#pragma once
#include <array>
#include <cstddef>

namespace KomaRawLight {
std::array<float, 9> wb_bradford_matrix(float tempK, float tint, int version);
void apply_wb_kelvin_tint(float* rgba, size_t count, float tempK, float tint, int version);
float trim(const float* rgba, size_t count, float ev, int version);
void recover_highlights(float* rgba, size_t count, float ev, float stops, bool balanceDaylight, int mode, int version);
} // namespace KomaRawLight
