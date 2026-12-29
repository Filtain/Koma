#pragma once
#include "koma_engine.h"
#include <cstring>

namespace koma::edit {

inline void resetGrade(CFGradingOptions* opt) {
    if (!opt) return;
    std::memset(opt, 0, sizeof(CFGradingOptions));
    opt->enabled = 0;
    opt->curve_enabled = 0;
    opt->vignette_feather = 0.55f;
    for (int i = 0; i < 256; ++i) {
        float v = static_cast<float>(i) / 255.0f;
        opt->curve_luma[i] = v;
        opt->curve_r[i] = v;
        opt->curve_g[i] = v;
        opt->curve_b[i] = v;
        opt->light_lut[i] = v;
    }
}

} // namespace koma::edit
