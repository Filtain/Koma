#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace koma::edit {
// Coordinates are normalized to the original sensor plane in the studio.
// Raw card samples use an unaltered 9x9 median. Diagnostic stages use a 5x5
// average in the stage's own space, before any soft proof or clipping overlay.
inline std::optional<std::array<double,3>> samplePatch(const float* rgba, int w, int h,
                                                       double u, double v, bool raw) {
    if (!rgba || w<=0 || h<=0 || !std::isfinite(u) || !std::isfinite(v)) return {};
    auto x=int(std::clamp(u,0.,1.)*w), y=int(std::clamp(v,0.,1.)*h);
    int r=raw?4:2;
    std::array<double,3> result{};
    for (int c=0;c<3;++c) {
        std::array<float,81> patch{};
        int n=0;
        double sum=0;
        for (int j=std::max(y-r,0);j<=std::min(h-1,y+r);++j)
            for (int i=std::max(x-r,0);i<=std::min(w-1,x+r);++i) {
                const float value=rgba[(size_t(j)*w+i)*4+c];
                if (std::isfinite(value)) {patch[n++]=value;sum+=value;}
            }
        if (!n) return {};
        if (raw) {
            std::nth_element(patch.begin(),patch.begin()+n/2,patch.begin()+n);
            result[c]=patch[n/2];
        } else result[c]=sum/n;
    }
    return result;
}
} // namespace koma::edit
