#pragma once
#include <array>
#include <cmath>
#include <string_view>

namespace koma::recipes {

// All arrays use RGB order except the three scanner heads (stock, narrow, broad)
// and grain gains at 4/6/9/12 micrometres per pixel, respectively.
struct RenderTuning {
    bool balanceDaylight = false;
    bool compactHalation = false;
    bool portraScan = false;
    std::array<float, 3> baseScatter{.30f, .14f, .03f};
    std::array<float, 4> densityGain{1, 1, 1, 1};
    float shadowChroma = -1; // inherit the emulsion value
    std::array<float, 3> whiteStart{};
    std::array<float, 3> whiteEnd{};
    float whiteLead = 1.55f;
    std::array<float, 3> scanBalance{};
    float scanEv = 0;

    bool valid() const {
        for (float gain : densityGain) if (!(gain > 0 && gain <= 8)) return false;
        for (float v : baseScatter) if (!(v >= 0 && v <= 1)) return false;
        for (float v : scanBalance) if (!(std::abs(v) <= 1)) return false;
        for (int i = 0; i < 3; ++i) {
            if (whiteStart[i] == 0 && whiteEnd[i] == 0) continue;
            if (!(whiteStart[i] >= -16 && whiteStart[i] < whiteEnd[i] && whiteEnd[i] <= 16)) return false;
        }
        return whiteLead > 0 && whiteLead <= 8 && std::abs(scanEv) <= 8 &&
               (shadowChroma == -1 || (shadowChroma >= 0 && shadowChroma <= 1));
    }
};

struct StockSignature {
    const char *recipeId, *nameZh, *category, *moodTag;
    bool isBW;
    float contrast, chroma, warmB, shA, shB, hiB;
    float nightAffinity, skinAffinity, blackLift;
    int preferOutputMode;
};

enum class StockEdgeKind {
    KodakC41, FujiC41, CinemaECN2, SlideE6, Kodachrome, KodakBW, IlfordBW, FujiBW, AltC41
};
struct Edge {
    const char *top, *bottom, *sheet;
    StockEdgeKind kind;
    int notch;
};

struct Stock {
    StockSignature signature;
    Edge edge;
    bool positive;
    const char *calibration, *autoGradeCalibration;
};
struct Variant {
    std::string_view stock, calibration, profile;
};
struct ProfileTuning {
    std::string_view id;
    RenderTuning tuning;
};

} // namespace koma::recipes
