#pragma once
#include "../recipes/koma_recipe.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace KomaReferenceMatch {

using koma::recipes::StockSignature;
// 8 HSL hue sector centers in degrees matching Koma's OkLCH HSL mixer:
// Red, Orange, Yellow, Green, Aqua, Blue, Purple, Magenta
static constexpr float kSectorHueDeg[8] = {15.f, 45.f, 88.f, 142.f, 192.f, 245.f, 290.f, 336.f};

struct ImageStats {
    bool valid = false;
    float p00 = 0.0f, p02 = 0.04f, p05 = 0.08f, p10 = 0.12f, p20 = 0.22f, p25 = 0.28f;
    float p30 = 0.33f, p40 = 0.41f, p50 = 0.48f, p60 = 0.56f, p70 = 0.64f, p75 = 0.68f;
    float p80 = 0.74f, p90 = 0.84f, p95 = 0.90f, p98 = 0.95f, p100 = 1.0f;
    float contrast = 0.50f;
    float rmsContrast = 0.20f;
    float dynamicRangeStops = 6.0f;
    float shA = 0.f, shB = 0.f;
    float midA = 0.f, midB = 0.f;
    float hiA = 0.f, hiB = 0.f;
    float meanChroma = 0.06f, p90Chroma = 0.11f;
    bool isBW = false;
    bool isWideGamut = false;
    float outOfSrgbPct = 0.f;
    float outOfP3Pct = 0.f;
    float chClipHigh[3]{}; // % of pixels >= 0.992 in R, G, B
    float chClipLow[3]{};  // % of pixels <= 0.004 in R, G, B
    float rgbP05[3]{}, rgbP25[3]{}, rgbP50[3]{}, rgbP75[3]{}, rgbP95[3]{};
    float rgbHist16[3][16]{};
    float satNeutralPct = 0.f, satModeratePct = 0.f, satVividPct = 0.f, satOverPct = 0.f;
    float sharpnessScore = 50.f; // 0..100 normalized Laplacian + gradient focus score
    float centerLuma = 0.5f, outerLuma = 0.5f, darkOuterFrac = 0.f;
    float brightFrac = 0.f, warmGlow = 0.f;
    float skinFrac = 0.f, skinLuma = 0.58f, skinWarm = 0.f;
    // 8-sector OkLCH chromatic signature for fine-grained HSL matching
    float secWeight[8]{};
    float secHueDeg[8]{};
    float secChroma[8]{};
    float secLuma[8]{};
    std::vector<std::string> swatches;
};

const std::vector<StockSignature>& all_stock_signatures();
ImageStats analyze_rgba8(const unsigned char* rgba, size_t w, size_t h, bool isDisplayP3 = false);
ImageStats analyze_float_rgba(const float* rgba, size_t w, size_t h, bool isDisplayP3 = false);
void enrich_wide_gamut_from_ext_p3(const float* extLinP3, size_t w, size_t h, ImageStats& st);
float hue_diff_deg(float a, float b);
std::vector<const StockSignature*> rank_all_stocks(const ImageStats& ref);
float perceptual_loss(const ImageStats& rendered, const ImageStats& ref);
float loss_to_score(float loss);

} // namespace KomaReferenceMatch
