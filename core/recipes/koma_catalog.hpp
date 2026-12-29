#pragma once
#include "koma_catalog.gen.hpp"
#include <string>

namespace koma::recipes {

inline const Stock* find_stock(std::string_view stock) {
    for (const Stock& s : stocks) if (s.signature.recipeId == stock) return &s;
    return nullptr;
}

inline std::string profile_for(std::string_view stock, std::string_view calibration, int version) {
    if (version >= 6) {
        for (const auto& v : variants) {
            if (v.stock == stock && v.calibration == calibration) return std::string(v.profile);
        }
    }
    return std::string(stock);
}

inline std::string stock_for(std::string_view profile) {
    for (const auto& v : variants) if (v.profile == profile) return std::string(v.stock);
    return std::string(profile);
}

// A built-in fallback also allows replay of older asset bundles without tuning keys.
inline RenderTuning tuning_for(std::string_view profile) {
    for (const auto& row : tunings) if (row.id == profile) return row.tuning;
    return {};
}

} // namespace koma::recipes
