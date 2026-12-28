#pragma once
#import <Cocoa/Cocoa.h>
#import <ImageIO/ImageIO.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace KomaReferenceMatch {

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
    NSArray<NSString*>* swatches = @[];
};

struct StockSignature {
    const char* recipeId;
    const char* nameZh;
    const char* category;   // color_neg | cinema | slide | bw
    const char* moodTag;
    bool isBW;
    float contrast;         // native tonal contrast [0.35..0.85]
    float chroma;           // native chroma richness [0.0..0.18]
    float warmB;            // midtone b* tendency (-cool .. +warm)
    float shA;              // shadow green/magenta tendency
    float shB;              // shadow blue/yellow tendency
    float hiB;              // highlight warmth tendency
    float nightAffinity;    // 0..1 preference for dark/low-key/neon scenes
    float skinAffinity;     // 0..1 portrait/skin suitability
    float blackLift;        // native matte shadow toe
    int preferOutputMode;   // 0=scan, 1=glossy RA-4, 2=pearl RA-4
};

// Full 35-stock physical signature table matching recipes/v1/manifest.json
static const std::vector<StockSignature>& all_stock_signatures() {
    static const std::vector<StockSignature> kStocks = {
        // Color Negative (16)
        {"portra400_documentary", "柯达 Portra 400",     "color_neg", "人文柔光",   false, 0.54f, 0.072f,  0.009f, -0.001f,  0.002f,  0.010f, 0.25f, 0.98f, 0.025f, 0},
        {"portra160_portrait",    "柯达 Portra 160",     "color_neg", "粉润人像",   false, 0.48f, 0.062f,  0.006f,  0.003f,  0.002f,  0.007f, 0.10f, 1.00f, 0.032f, 0},
        {"portra800_warm",        "柯达 Portra 800",     "color_neg", "醇暖夜景",   false, 0.60f, 0.095f,  0.022f,  0.004f,  0.008f,  0.020f, 0.65f, 0.90f, 0.020f, 0},
        {"gold200_vintage",       "柯达 Gold 200",       "color_neg", "暖阳复古",   false, 0.62f, 0.102f,  0.030f,  0.002f,  0.012f,  0.026f, 0.20f, 0.78f, 0.018f, 0},
        {"ektar100_vivid",        "柯达 Ektar 100",      "color_neg", "高饱和风光", false, 0.70f, 0.138f,  0.016f,  0.008f, -0.004f,  0.012f, 0.15f, 0.55f, 0.010f, 0},
        {"ultramax400_street",    "柯达 UltraMax 400",   "color_neg", "街头浓彩",   false, 0.66f, 0.112f,  0.014f, -0.002f, -0.008f,  0.018f, 0.35f, 0.68f, 0.016f, 0},
        {"colorplus200_retro",    "柯达 ColorPlus 200",  "color_neg", "怀旧琥珀",   false, 0.58f, 0.088f,  0.034f, -0.003f,  0.018f,  0.024f, 0.15f, 0.72f, 0.030f, 0},
        {"proimage100_sunny",     "柯达 ProImage 100",   "color_neg", "明快晴日",   false, 0.56f, 0.084f,  0.018f,  0.001f,  0.004f,  0.015f, 0.10f, 0.86f, 0.022f, 0},
        {"pro400h_airy",          "富士 PRO 400H",       "color_neg", "清透青绿",   false, 0.47f, 0.068f, -0.010f, -0.014f, -0.008f, -0.002f, 0.18f, 0.92f, 0.036f, 0},
        {"superia_xtra400",       "富士 Superia 400",    "color_neg", "日系青调",   false, 0.61f, 0.092f, -0.006f, -0.018f, -0.006f,  0.004f, 0.42f, 0.72f, 0.022f, 0},
        {"fujicolor_c200",        "富士 C200",           "color_neg", "清新日常",   false, 0.57f, 0.086f,  0.002f, -0.011f, -0.004f,  0.008f, 0.22f, 0.80f, 0.024f, 0},
        {"superia_premium400",    "富士 Premium 400",    "color_neg", "日系通透",   false, 0.55f, 0.082f,  0.004f, -0.010f, -0.005f,  0.006f, 0.30f, 0.94f, 0.024f, 0},
        {"natura1600_night",      "富士 Natura 1600",    "color_neg", "微光夜拍",   false, 0.52f, 0.075f,  0.008f, -0.012f, -0.010f,  0.012f, 0.88f, 0.80f, 0.042f, 0},
        {"harman_phoenix200",     "Harman Phoenix 200",  "color_neg", "浓烈实验",   false, 0.78f, 0.145f,  0.038f,  0.010f, -0.012f,  0.032f, 0.30f, 0.35f, 0.012f, 0},
        {"agfa_vista200",         "Agfa Vista 200",      "color_neg", "红调复古",   false, 0.63f, 0.106f,  0.014f,  0.014f, -0.004f,  0.016f, 0.25f, 0.70f, 0.020f, 0},
        {"lomo_metropolis",       "Lomo Metropolis",     "color_neg", "冷峻都市",   false, 0.68f, 0.046f, -0.008f, -0.010f, -0.012f,  0.010f, 0.58f, 0.45f, 0.030f, 0},

        // Cinema (7)
        {"cinestill800t_cinema",  "CineStill 800T",      "cinema",    "霓虹暗夜",   false, 0.64f, 0.105f, -0.020f, -0.008f, -0.028f,  0.016f, 1.00f, 0.62f, 0.018f, 0},
        {"vision3_500t",          "柯达 Vision3 500T",   "cinema",    "电影钨丝",   false, 0.56f, 0.078f, -0.016f, -0.006f, -0.022f,  0.006f, 0.92f, 0.76f, 0.030f, 0},
        {"vision3_250d",          "柯达 Vision3 250D",   "cinema",    "电影日光",   false, 0.55f, 0.082f,  0.012f, -0.004f, -0.008f,  0.012f, 0.35f, 0.88f, 0.028f, 0},
        {"vision3_50d",           "柯达 Vision3 50D",    "cinema",    "细腻电影",   false, 0.60f, 0.090f,  0.010f, -0.002f, -0.006f,  0.010f, 0.15f, 0.86f, 0.020f, 0},
        {"cinestill400d_cinema",  "CineStill 400D",      "cinema",    "暖光电影",   false, 0.60f, 0.096f,  0.018f,  0.002f, -0.006f,  0.020f, 0.40f, 0.82f, 0.022f, 0},
        {"cinestill50d_cinema",   "CineStill 50D",       "cinema",    "晴日电影",   false, 0.62f, 0.098f,  0.012f,  0.001f, -0.004f,  0.014f, 0.15f, 0.82f, 0.018f, 0},
        {"eterna250d_cinema",     "富士 Eterna 250D",    "cinema",    "柔和电影",   false, 0.44f, 0.056f, -0.004f, -0.010f, -0.006f,  0.002f, 0.38f, 0.90f, 0.044f, 0},

        // Slide / Reversal (4)
        {"velvia50_slide",        "富士 Velvia 50",      "slide",     "浓郁反转",   false, 0.76f, 0.158f,  0.010f,  0.006f, -0.010f,  0.014f, 0.20f, 0.40f, 0.006f, 0},
        {"provia100f_slide",      "富士 Provia 100F",    "slide",     "清正反转",   false, 0.68f, 0.118f, -0.004f, -0.004f, -0.010f,  0.002f, 0.25f, 0.72f, 0.010f, 0},
        {"ektachrome_e100",       "柯达 Ektachrome E100","slide",     "冷峻反转",   false, 0.70f, 0.112f, -0.012f, -0.002f, -0.016f, -0.004f, 0.32f, 0.68f, 0.010f, 0},
        {"kodachrome64_slide",    "柯达 Kodachrome 64",  "slide",     "经典画报",   false, 0.72f, 0.122f,  0.024f,  0.006f, -0.004f,  0.022f, 0.20f, 0.74f, 0.008f, 0},

        // Black & White (8)
        {"trix400_bw",            "柯达 Tri-X 400",      "bw",        "经典纪实黑白", true,  0.68f, 0.0f, 0.f, 0.f, 0.f, 0.f, 0.55f, 0.75f, 0.015f, 0},
        {"hp5plus400_bw",         "Ilford HP5 Plus 400", "bw",        "宽容柔灰黑白", true,  0.54f, 0.0f, 0.f, 0.f, 0.f, 0.f, 0.45f, 0.85f, 0.032f, 0},
        {"fp4plus125_bw",         "Ilford FP4 Plus 125", "bw",        "细腻中灰黑白", true,  0.58f, 0.0f, 0.f, 0.f, 0.f, 0.f, 0.20f, 0.88f, 0.022f, 0},
        {"acros100ii_bw",         "富士 ACROS 100 II",   "bw",        "极细微反差黑白",true, 0.64f, 0.0f, 0.f, 0.f, 0.f, 0.f, 0.40f, 0.82f, 0.012f, 0},
        {"doublex5222_bw",        "柯达 Double-X 5222",  "bw",        "银幕电影黑白", true,  0.74f, 0.0f, 0.f, 0.f, 0.f, 0.f, 0.75f, 0.72f, 0.010f, 0},
        {"tmax400_bw",            "柯达 T-Max 400",      "bw",        "现代锐利黑白", true,  0.62f, 0.0f, 0.f, 0.f, 0.f, 0.f, 0.35f, 0.80f, 0.018f, 0},
        {"delta3200_bw",          "Ilford Delta 3200",   "bw",        "高感暗夜黑白", true,  0.50f, 0.0f, 0.f, 0.f, 0.f, 0.f, 0.95f, 0.68f, 0.048f, 0},
        {"xp2super400_bw",        "Ilford XP2 Super",    "bw",        "柔滑人像黑白", true,  0.52f, 0.0f, 0.f, 0.f, 0.f, 0.f, 0.30f, 0.92f, 0.036f, 0},
    };
    return kStocks;
}

static inline float srgb_to_lin(float c) {
    c = std::clamp(c, 0.f, 1.f);
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

static inline void rgb_to_oklab(float r, float g, float b, bool isDisplayP3, float& L, float& a, float& bv, bool* outOogSrgb = nullptr) {
    float lr = srgb_to_lin(r), lg = srgb_to_lin(g), lb = srgb_to_lin(b);
    float l, m, s;
    if (isDisplayP3) {
        l = 0.4813798551f * lr + 0.4621183723f * lg + 0.0565017725f * lb;
        m = 0.2288319425f * lr + 0.6532168190f * lg + 0.1179512386f * lb;
        s = 0.0839457536f * lr + 0.2241652694f * lg + 0.6918889771f * lb;
        if (outOogSrgb) {
            float sr =  1.2249401763f * lr - 0.2249401763f * lg;
            float sg = -0.0420569547f * lr + 1.0420569547f * lg;
            float sb = -0.0196375546f * lr - 0.0786360456f * lg + 1.0982736001f * lb;
            *outOogSrgb = (std::min({sr, sg, sb}) < -0.01f);
        }
    } else {
        l = 0.4122214708f * lr + 0.5363325363f * lg + 0.0514459929f * lb;
        m = 0.2119034982f * lr + 0.6806995451f * lg + 0.1073969566f * lb;
        s = 0.0883024619f * lr + 0.2817188376f * lg + 0.6299787005f * lb;
        if (outOogSrgb) *outOogSrgb = false;
    }
    float l_ = std::cbrt(std::max(l, 0.f));
    float m_ = std::cbrt(std::max(m, 0.f));
    float s_ = std::cbrt(std::max(s, 0.f));
    L  = 0.2104542553f * l_ + 0.7936177850f * m_ - 0.0040720468f * s_;
    a  = 1.9779984951f * l_ - 2.4285922050f * m_ + 0.4505937099f * s_;
    bv = 0.0259040371f * l_ + 0.7827717662f * m_ - 0.8086757660f * s_;
}

static inline float hue_diff_deg(float a, float b) {
    float d = std::fmod(a - b + 540.f, 360.f) - 180.f;
    return d;
}

static inline int nearest_sector(float hueDeg) {
    int best = 0;
    float bestD = 360.f;
    for (int i = 0; i < 8; ++i) {
        float d = std::fabs(hue_diff_deg(hueDeg, kSectorHueDeg[i]));
        if (d < bestD) { bestD = d; best = i; }
    }
    return best;
}

static inline NSString* hex_color(float r, float g, float b) {
    int ri = std::clamp(static_cast<int>(std::lround(r * 255.f)), 0, 255);
    int gi = std::clamp(static_cast<int>(std::lround(g * 255.f)), 0, 255);
    int bi = std::clamp(static_cast<int>(std::lround(b * 255.f)), 0, 255);
    return [NSString stringWithFormat:@"#%02X%02X%02X", ri, gi, bi];
}

static ImageStats analyze_rgba8(const unsigned char* rgba, size_t w, size_t h, bool isDisplayP3 = false) {
    ImageStats st{};
    if (!rgba || !w || !h) return st;
    const size_t n = w * h;
    std::vector<float> lumas;
    std::vector<float> chromas;
    std::vector<float> chVals[3];
    lumas.reserve(n);
    chromas.reserve(n);
    for (int c = 0; c < 3; ++c) chVals[c].reserve(n);

    double shA = 0, shB = 0, shW = 0;
    double midA = 0, midB = 0, midW = 0;
    double hiA = 0, hiB = 0, hiW = 0;
    double cSum = 0, cW = 0, oSum = 0, oW = 0, darkOuter = 0;
    double brightCnt = 0, warmGlowSum = 0;
    double skinCnt = 0, skinL = 0, skinW = 0;
    size_t oogCnt = 0;
    size_t chHiCnt[3]{}, chLoCnt[3]{};
    uint64_t rgbBins[3][16]{};
    size_t satNeut = 0, satMod = 0, satViv = 0, satOver = 0;
    double lumaSum = 0, lumaSqSum = 0;

    // 5 tonal buckets for representative swatches
    double swR[5]{}, swG[5]{}, swB[5]{}, swN[5]{};

    // 8 hue sectors for OkLCH chromatic profile
    double secCnt[8]{}, secSin[8]{}, secCos[8]{}, secC[8]{}, secL[8]{};

    const float wyR = isDisplayP3 ? 0.22897456f : 0.2126f;
    const float wyG = isDisplayP3 ? 0.69173852f : 0.7152f;
    const float wyB = isDisplayP3 ? 0.07928692f : 0.0722f;

    for (size_t y = 0; y < h; ++y) {
        float ny = (static_cast<float>(y) + 0.5f) / static_cast<float>(h) * 2.f - 1.f;
        for (size_t x = 0; x < w; ++x) {
            float nx = (static_cast<float>(x) + 0.5f) / static_cast<float>(w) * 2.f - 1.f;
            const unsigned char* p = rgba + (y * w + x) * 4;
            float r = p[0] / 255.f, g = p[1] / 255.f, b = p[2] / 255.f;
            float rgb[3] = {r, g, b};
            for (int c = 0; c < 3; ++c) {
                chVals[c].push_back(rgb[c]);
                if (rgb[c] >= 0.992f) ++chHiCnt[c];
                if (rgb[c] <= 0.004f) ++chLoCnt[c];
                int bin = std::clamp(static_cast<int>(rgb[c] * 16.f), 0, 15);
                ++rgbBins[c][bin];
            }
            float luma = wyR * r + wyG * g + wyB * b;
            lumaSum += luma;
            lumaSqSum += double(luma) * luma;
            float L, a, bv;
            bool isOog = false;
            rgb_to_oklab(r, g, b, isDisplayP3, L, a, bv, &isOog);
            if (isOog) ++oogCnt;
            float C = std::hypot(a, bv);
            lumas.push_back(luma);
            chromas.push_back(C);
            if (C < 0.035f) ++satNeut;
            else if (C < 0.105f) ++satMod;
            else if (C < 0.185f) ++satViv;
            else ++satOver;

            if (C < 0.12f) {
                if (L < 0.36f) { shA += a; shB += bv; shW += 1.0; }
                else if (L <= 0.70f) { midA += a; midB += bv; midW += 1.0; }
                else { hiA += a; hiB += bv; hiW += 1.0; }
            }

            if (C >= 0.042f) {
                float hRad = std::atan2(bv, a);
                float hDeg = hRad * (180.f / float(M_PI));
                if (hDeg < 0.f) hDeg += 360.f;
                int sec = nearest_sector(hDeg);
                secCnt[sec] += 1.0;
                secSin[sec] += std::sin(hRad) * C;
                secCos[sec] += std::cos(hRad) * C;
                secC[sec]   += C;
                secL[sec]   += L;
            }

            float rad = std::hypot(nx, ny);
            if (rad < 0.52f) { cSum += luma; cW += 1.0; }
            else if (rad > 0.72f) {
                oSum += luma; oW += 1.0;
                if (luma < 0.22f) darkOuter += 1.0;
            }

            if (luma > 0.84f) {
                brightCnt += 1.0;
                warmGlowSum += std::max(0.f, r - b);
            }

            float maxc = std::max({r, g, b}), minc = std::min({r, g, b});
            float sat = maxc > 1e-4f ? (maxc - minc) / maxc : 0.f;
            if (r > g && g > b && (r - b) > 0.06f && sat > 0.12f && sat < 0.68f && luma > 0.24f && luma < 0.86f) {
                float rg = (r - g) / std::max(r - b, 1e-4f);
                if (rg > 0.18f && rg < 0.72f) {
                    skinCnt += 1.0;
                    skinL += luma;
                    skinW += bv;
                }
            }

            int bucket = std::clamp(static_cast<int>(luma * 5.f), 0, 4);
            swR[bucket] += r; swG[bucket] += g; swB[bucket] += b; swN[bucket] += 1.0;
        }
    }

    // Compute normalized sharpness/focus energy (Laplacian + gradient magnitude)
    if (w >= 4 && h >= 4) {
        double lapEnergy = 0.0, gradEnergy = 0.0;
        size_t innerCnt = 0;
        for (size_t y = 1; y + 1 < h; ++y) {
            for (size_t x = 1; x + 1 < w; ++x) {
                float c = lumas[y * w + x];
                float l = lumas[y * w + (x - 1)], rr = lumas[y * w + (x + 1)];
                float u = lumas[(y - 1) * w + x], dd = lumas[(y + 1) * w + x];
                float lap = std::fabs(4.f * c - l - rr - u - dd);
                float gx = 0.5f * (rr - l), gy = 0.5f * (dd - u);
                lapEnergy += lap;
                gradEnergy += std::hypot(gx, gy);
                ++innerCnt;
            }
        }
        double meanLap = innerCnt > 0 ? (lapEnergy / double(innerCnt)) : 0.0;
        double meanGrad = innerCnt > 0 ? (gradEnergy / double(innerCnt)) : 0.0;
        double rawSharp = meanLap * 520.0 + meanGrad * 340.0;
        st.sharpnessScore = static_cast<float>(std::clamp(100.0 * (1.0 - std::exp(-rawSharp / 32.0)), 0.0, 100.0));
    }

    auto quant = [](std::vector<float>& v, float q) -> float {
        if (v.empty()) return 0.f;
        size_t idx = std::min(v.size() - 1, static_cast<size_t>(q * (v.size() - 1)));
        std::nth_element(v.begin(), v.begin() + idx, v.end());
        return v[idx];
    };

    double meanL = n > 0 ? (lumaSum / double(n)) : 0.5;
    double varL = n > 0 ? std::max(0.0, (lumaSqSum / double(n)) - meanL * meanL) : 0.0;
    st.rmsContrast = static_cast<float>(std::sqrt(varL));

    st.p00  = quant(lumas, 0.00f);
    st.p02  = quant(lumas, 0.02f);
    st.p05  = quant(lumas, 0.05f);
    st.p10  = quant(lumas, 0.10f);
    st.p20  = quant(lumas, 0.20f);
    st.p25  = quant(lumas, 0.25f);
    st.p30  = quant(lumas, 0.30f);
    st.p40  = quant(lumas, 0.40f);
    st.p50  = quant(lumas, 0.50f);
    st.p60  = quant(lumas, 0.60f);
    st.p70  = quant(lumas, 0.70f);
    st.p75  = quant(lumas, 0.75f);
    st.p80  = quant(lumas, 0.80f);
    st.p90  = quant(lumas, 0.90f);
    st.p95  = quant(lumas, 0.95f);
    st.p98  = quant(lumas, 0.98f);
    st.p100 = quant(lumas, 1.00f);
    st.contrast = st.p90 - st.p10;
    float linLo = std::max(srgb_to_lin(st.p02), 1e-4f);
    float linHi = std::max(srgb_to_lin(st.p98), linLo);
    st.dynamicRangeStops = std::clamp(std::log2(linHi / linLo), 0.f, 14.f);

    for (int c = 0; c < 3; ++c) {
        st.chClipHigh[c] = n > 0 ? static_cast<float>(100.0 * double(chHiCnt[c]) / double(n)) : 0.f;
        st.chClipLow[c]  = n > 0 ? static_cast<float>(100.0 * double(chLoCnt[c]) / double(n)) : 0.f;
        st.rgbP05[c] = quant(chVals[c], 0.05f);
        st.rgbP25[c] = quant(chVals[c], 0.25f);
        st.rgbP50[c] = quant(chVals[c], 0.50f);
        st.rgbP75[c] = quant(chVals[c], 0.75f);
        st.rgbP95[c] = quant(chVals[c], 0.95f);
        for (int b = 0; b < 16; ++b) {
            st.rgbHist16[c][b] = n > 0 ? static_cast<float>(double(rgbBins[c][b]) / double(n)) : 0.f;
        }
    }
    st.satNeutralPct  = n > 0 ? static_cast<float>(100.0 * double(satNeut) / double(n)) : 0.f;
    st.satModeratePct = n > 0 ? static_cast<float>(100.0 * double(satMod)  / double(n)) : 0.f;
    st.satVividPct    = n > 0 ? static_cast<float>(100.0 * double(satViv)  / double(n)) : 0.f;
    st.satOverPct     = n > 0 ? static_cast<float>(100.0 * double(satOver) / double(n)) : 0.f;

    st.shA  = shW  > 0 ? static_cast<float>(shA  / shW)  : 0.f;
    st.shB  = shW  > 0 ? static_cast<float>(shB  / shW)  : 0.f;
    st.midA = midW > 0 ? static_cast<float>(midA / midW) : 0.f;
    st.midB = midW > 0 ? static_cast<float>(midB / midW) : 0.f;
    st.hiA  = hiW  > 0 ? static_cast<float>(hiA  / hiW)  : 0.f;
    st.hiB  = hiW  > 0 ? static_cast<float>(hiB  / hiW)  : 0.f;

    double cMean = 0;
    for (float c : chromas) cMean += c;
    st.meanChroma = n > 0 ? static_cast<float>(cMean / n) : 0.f;
    st.p90Chroma = quant(chromas, 0.90f);
    st.isBW = st.p90Chroma < 0.032f;

    st.centerLuma = cW > 0 ? static_cast<float>(cSum / cW) : st.p50;
    st.outerLuma  = oW > 0 ? static_cast<float>(oSum / oW) : st.p50;
    st.darkOuterFrac = oW > 0 ? static_cast<float>(darkOuter / oW) : 0.f;
    st.brightFrac = n > 0 ? static_cast<float>(brightCnt / n) : 0.f;
    st.warmGlow = brightCnt > 0 ? static_cast<float>(warmGlowSum / brightCnt) : 0.f;
    st.skinFrac = n > 0 ? static_cast<float>(skinCnt / n) : 0.f;
    st.skinLuma = skinCnt > 0 ? static_cast<float>(skinL / skinCnt) : st.p50;
    st.skinWarm = skinCnt > 0 ? static_cast<float>(skinW / skinCnt) : st.midB;

    for (int i = 0; i < 8; ++i) {
        st.secWeight[i] = n > 0 ? static_cast<float>(secCnt[i] / double(n)) : 0.f;
        if (secCnt[i] > 0) {
            float hd = static_cast<float>(std::atan2(secSin[i], secCos[i]) * (180.0 / M_PI));
            if (hd < 0.f) hd += 360.f;
            st.secHueDeg[i] = hd;
            st.secChroma[i] = static_cast<float>(secC[i] / secCnt[i]);
            st.secLuma[i]   = static_cast<float>(secL[i] / secCnt[i]);
        } else {
            st.secHueDeg[i] = kSectorHueDeg[i];
        }
    }

    NSMutableArray<NSString*>* sw = [NSMutableArray arrayWithCapacity:5];
    for (int i = 0; i < 5; ++i) {
        if (swN[i] > 0) {
            [sw addObject:hex_color(static_cast<float>(swR[i] / swN[i]),
                                    static_cast<float>(swG[i] / swN[i]),
                                    static_cast<float>(swB[i] / swN[i]))];
        } else {
            float g = 0.1f + 0.2f * i;
            [sw addObject:hex_color(g, g, g)];
        }
    }
    st.outOfSrgbPct = isDisplayP3 ? static_cast<float>(100.0 * double(oogCnt) / std::max<size_t>(n, 1)) : 0.f;
    st.isWideGamut = isDisplayP3 && (st.outOfSrgbPct > 0.2f);
    st.swatches = sw;
    st.valid = true;
    return st;
}

static ImageStats analyze_image_source(CGImageSourceRef src, NSData* __autoreleasing* outThumbJpeg = nullptr) {
    if (!src) return {};
    NSDictionary* opts = @{
        (id)kCGImageSourceCreateThumbnailFromImageAlways: @YES,
        (id)kCGImageSourceCreateThumbnailWithTransform: @YES,
        (id)kCGImageSourceThumbnailMaxPixelSize: @360,
    };
    CGImageRef cg = CGImageSourceCreateThumbnailAtIndex(src, 0, (__bridge CFDictionaryRef)opts);
    if (!cg) return {};

    size_t w = CGImageGetWidth(cg), h = CGImageGetHeight(cg);
    std::vector<unsigned char> rgba(w * h * 4, 0);
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceDisplayP3);
    CGContextRef ctx = CGBitmapContextCreate(rgba.data(), w, h, 8, w * 4, cs,
        kCGBitmapByteOrderDefault | kCGImageAlphaPremultipliedLast);
    if (ctx) {
        CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), cg);
        if (outThumbJpeg) {
            CGImageRef p3Img = CGBitmapContextCreateImage(ctx);
            if (p3Img) {
                NSMutableData* jpg = [NSMutableData data];
                CGImageDestinationRef dst = CGImageDestinationCreateWithData((__bridge CFMutableDataRef)jpg,
                    (__bridge CFStringRef)@"public.jpeg", 1, nullptr);
                if (dst) {
                    CGImageDestinationAddImage(dst, p3Img, (__bridge CFDictionaryRef)@{
                        (id)kCGImageDestinationLossyCompressionQuality: @0.84
                    });
                    if (CGImageDestinationFinalize(dst)) *outThumbJpeg = jpg;
                    CFRelease(dst);
                }
                CGImageRelease(p3Img);
            }
        }
        CGContextRelease(ctx);
    }
    CGColorSpaceRelease(cs);
    CGImageRelease(cg);
    return analyze_rgba8(rgba.data(), w, h, true);
}

static ImageStats analyze_image_data(NSData* data, NSData* __autoreleasing* outThumbJpeg = nullptr) {
    if (!data.length) return {};
    CGImageSourceRef src = CGImageSourceCreateWithData((__bridge CFDataRef)data, nullptr);
    if (!src) return {};
    ImageStats st = analyze_image_source(src, outThumbJpeg);
    CFRelease(src);
    return st;
}

// Stream thumbnail straight from disk URL without loading 100MB RAW files into RAM.
static ImageStats analyze_image_url(NSURL* url, NSData* __autoreleasing* outThumbJpeg = nullptr) {
    if (!url) return {};
    CGImageSourceRef src = CGImageSourceCreateWithURL((__bridge CFURLRef)url, nullptr);
    if (!src) return {};
    ImageStats st = analyze_image_source(src, outThumbJpeg);
    CFRelease(src);
    return st;
}

// Convert OKLab (da, db) color cast delta to Koma 3-way color wheel [dx, dy, lum]
static NSArray* oklab_delta_to_wheel(float da, float db, float lum, float gain = 2.0f, float maxMag = 0.42f) {
    float dr = da * 1.15f + db * 0.45f;
    float dg = -da * 0.72f + db * 0.62f;
    float dbv = -db * 1.15f;
    float wx = (dr - 0.5f * dg - 0.5f * dbv) * (2.f / 3.f) * gain;
    float wy = (0.8660254f * (dg - dbv)) * (2.f / 3.f) * gain;
    float mag = std::hypot(wx, wy);
    if (mag > maxMag) {
        wx *= maxMag / mag;
        wy *= maxMag / mag;
    }
    lum = std::clamp(lum, -0.35f, 0.35f);
    return @[@(std::round(wx * 1000.0) / 1000.0),
             @(std::round(wy * 1000.0) / 1000.0),
             @(std::round(lum * 1000.0) / 1000.0)];
}

static inline double rd3(double v) { return std::round(v * 1000.0) / 1000.0; }
static inline double rd4(double v) { return std::round(v * 10000.0) / 10000.0; }

// Rank all 35 physical stocks against the reference photo's measured signature.
static std::vector<const StockSignature*> rank_all_stocks(const ImageStats& ref) {
    const auto& all = all_stock_signatures();
    const float refNight = std::clamp((0.46f - ref.p50) * 2.2f + ref.darkOuterFrac * 0.55f, 0.f, 1.f);
    const float refSkin  = std::clamp(ref.skinFrac * 4.5f, 0.f, 1.f);
    const float refBlack = std::clamp(ref.p02, 0.f, 0.12f);

    struct Scored { const StockSignature* s; float cost; };
    std::vector<Scored> scored;
    scored.reserve(all.size());

    for (const auto& s : all) {
        if (ref.isBW != s.isBW) continue;
        float cost = 0.f;
        cost += 2.2f * std::fabs(ref.contrast - s.contrast);
        cost += 2.0f * std::fabs(refBlack - s.blackLift);
        cost += 0.9f * std::fabs(refNight - s.nightAffinity);
        cost += 0.7f * refSkin * (1.f - s.skinAffinity);
        if (!ref.isBW) {
            cost += 4.2f * std::fabs(ref.p90Chroma - s.chroma);
            cost += 12.0f * std::fabs(ref.midB - s.warmB);
            cost += 10.0f * std::fabs(ref.shA - s.shA);
            cost += 10.0f * std::fabs(ref.shB - s.shB);
            cost += 8.0f * std::fabs(ref.hiB - s.hiB);
        }
        scored.push_back({&s, cost});
    }
    std::sort(scored.begin(), scored.end(), [](const Scored& a, const Scored& b) { return a.cost < b.cost; });
    std::vector<const StockSignature*> out;
    out.reserve(scored.size());
    for (const auto& item : scored) out.push_back(item.s);
    return out;
}

// Perceptual residual distance between rendered trial image and target reference image.
static float perceptual_loss(const ImageStats& rendered, const ImageStats& ref) {
    if (!rendered.valid || !ref.valid) return 10.f;
    float toneErr =
        1.2f * std::fabs(rendered.p02 - ref.p02) +
        1.5f * std::fabs(rendered.p10 - ref.p10) +
        1.4f * std::fabs(rendered.p25 - ref.p25) +
        2.6f * std::fabs(rendered.p50 - ref.p50) +
        1.4f * std::fabs(rendered.p75 - ref.p75) +
        1.6f * std::fabs(rendered.p90 - ref.p90) +
        1.0f * std::fabs(rendered.p98 - ref.p98) +
        1.8f * std::fabs(rendered.contrast - ref.contrast);
    toneErr /= 12.5f;

    float colorErr = 0.f;
    float chromaErr = 0.f;
    float sectorErr = 0.f;
    if (ref.isBW) {
        chromaErr = 8.0f * (rendered.meanChroma + rendered.p90Chroma);
    } else {
        float shErr  = std::hypot(rendered.shA - ref.shA, rendered.shB - ref.shB);
        float midErr = std::hypot(rendered.midA - ref.midA, rendered.midB - ref.midB);
        float hiErr  = std::hypot(rendered.hiA - ref.hiA, rendered.hiB - ref.hiB);
        colorErr = (1.1f * shErr + 1.5f * midErr + 1.0f * hiErr) * 2.8f;
        chromaErr = (std::fabs(rendered.meanChroma - ref.meanChroma) * 2.2f +
                     std::fabs(rendered.p90Chroma - ref.p90Chroma) * 1.4f);

        float secW = 0.f, secAcc = 0.f;
        for (int i = 0; i < 8; ++i) {
            float w = std::min(rendered.secWeight[i], ref.secWeight[i]);
            if (w < 0.012f) continue;
            float hd = std::fabs(hue_diff_deg(rendered.secHueDeg[i], ref.secHueDeg[i])) / 45.f;
            float cd = std::fabs(rendered.secChroma[i] - ref.secChroma[i]) * 4.f;
            secAcc += w * (hd + cd);
            secW += w;
        }
        if (secW > 0.f) sectorErr = 0.35f * (secAcc / secW);
    }
    return toneErr * 1.8f + colorErr + chromaErr + sectorErr;
}

static inline float loss_to_score(float loss) {
    double s = 100.0 * std::exp(-double(std::max(0.f, loss)) * 1.65);
    return static_cast<float>(std::round(std::clamp(s, 15.0, 99.0) * 10.0) / 10.0);
}

// Build 3 distinct editable Look candidates across ALL 35 physical film stocks
static NSDictionary* build_proposals(const ImageStats& ref, const ImageStats& src, NSString* refThumbDataUrl) {
    if (!ref.valid || !src.valid) return nil;

    auto ranked = rank_all_stocks(ref);
    const StockSignature* top1 = !ranked.empty() ? ranked[0] : &all_stock_signatures()[0];
    const StockSignature* top2 = ranked.size() > 1 ? ranked[1] : top1;
    // Prefer a distinct category or clearly distinct stock for the 3rd ("film_pure") alternative
    for (size_t i = 1; i < ranked.size(); ++i) {
        if (std::strcmp(ranked[i]->recipeId, top1->recipeId) != 0) {
            top2 = ranked[i];
            if (i <= 4 && std::strcmp(ranked[i]->category, top1->category) != 0) break;
        }
    }

    NSString* primaryStock = [NSString stringWithUTF8String:top1->recipeId];
    NSString* primaryName  = [NSString stringWithUTF8String:top1->nameZh];
    NSString* altStock     = [NSString stringWithUTF8String:top2->recipeId];
    NSString* altName      = [NSString stringWithUTF8String:top2->nameZh];
    NSString* moodTag      = [NSString stringWithUTF8String:top1->moodTag];

    float lumaDiff = std::clamp(ref.p50 - src.p50, -0.38f, 0.38f);
    float expEv = std::clamp(lumaDiff * 2.15f, -0.80f, 0.80f);
    float contrastDiff = std::clamp((ref.contrast - src.contrast) * 0.92f, -0.38f, 0.44f);
    float hiAdj = std::clamp((ref.p90 - src.p90) * 1.15f, -0.45f, 0.40f);
    float shAdj = std::clamp((ref.p10 - src.p10) * 1.25f, -0.42f, 0.45f);
    float blackLift = std::clamp(ref.p02 - 0.024f, 0.f, 0.10f);
    float whiteCeil = std::clamp(ref.p98, 0.88f, 1.0f);

    float dTemp = std::clamp((ref.midB - src.midB) * 2.8f, -0.32f, 0.34f);
    float dTint = std::clamp((ref.midA - src.midA) * 1.8f, -0.16f, 0.16f);
    float satRatio = src.meanChroma > 0.015f ? (ref.meanChroma / src.meanChroma - 1.f) : 0.f;
    float dSat = ref.isBW ? -1.f : std::clamp(satRatio * 0.46f, -0.32f, 0.32f);
    float dVib = ref.isBW ? 0.f : std::clamp(satRatio * 0.34f, -0.22f, 0.28f);

    NSArray* wheelSh  = ref.isBW ? @[@0, @0, @0] : oklab_delta_to_wheel(ref.shA - src.shA * 0.5f, ref.shB - src.shB * 0.5f, 0.f, 2.2f, 0.36f);
    NSArray* wheelMid = ref.isBW ? @[@0, @0, @0] : oklab_delta_to_wheel((ref.midA - src.midA) * 0.35f, (ref.midB - src.midB) * 0.35f, 0.f, 1.2f, 0.22f);
    NSArray* wheelHi  = ref.isBW ? @[@0, @0, @0] : oklab_delta_to_wheel(ref.hiA - src.hiA * 0.6f, ref.hiB - src.hiB * 0.6f, 0.f, 1.8f, 0.26f);

    // 8-sector HSL initial deltas for shared dominant hues
    NSMutableArray* hslHue = [NSMutableArray arrayWithCapacity:8];
    NSMutableArray* hslSat = [NSMutableArray arrayWithCapacity:8];
    NSMutableArray* hslLum = [NSMutableArray arrayWithCapacity:8];
    for (int i = 0; i < 8; ++i) {
        float hAdj = 0.f, sAdj = 0.f, lAdj = 0.f;
        if (!ref.isBW && ref.secWeight[i] > 0.025f && src.secWeight[i] > 0.025f) {
            float dh = hue_diff_deg(ref.secHueDeg[i], src.secHueDeg[i]);
            hAdj = std::clamp(dh / 40.f, -0.40f, 0.40f);
            float sc = src.secChroma[i] > 0.02f ? (ref.secChroma[i] / src.secChroma[i] - 1.f) : 0.f;
            sAdj = std::clamp(sc * 0.35f, -0.35f, 0.35f);
            lAdj = std::clamp((ref.secLuma[i] - src.secLuma[i]) * 0.45f, -0.22f, 0.22f);
        }
        [hslHue addObject:@(rd3(hAdj))];
        [hslSat addObject:@(rd3(sAdj))];
        [hslLum addObject:@(rd3(lAdj))];
    }

    float flashGap = (ref.centerLuma - ref.outerLuma) - std::max(0.f, (src.centerLuma - src.outerLuma) * 0.5f);
    bool hasFlashSig = (ref.centerLuma - ref.outerLuma > 0.11f && ref.darkOuterFrac > 0.35f) || flashGap > 0.14f;
    float flashAmt = hasFlashSig ? std::clamp(0.28f + flashGap * 1.4f, 0.25f, 0.72f) : 0.f;
    float mistAmt = (ref.brightFrac > 0.04f || ref.p02 > 0.055f || [primaryStock isEqual:@"cinestill800t_cinema"])
                    ? std::clamp(0.18f + ref.brightFrac * 0.9f + blackLift * 1.5f, 0.16f, 0.48f)
                    : 0.10f;
    float mistWarm = std::clamp(ref.hiB * 4.5f, -0.45f, 0.55f);

    NSArray* curveLuma = nil;
    if (blackLift > 0.018f || whiteCeil < 0.95f) {
        double p0 = rd3(blackLift);
        double p25 = rd3(std::clamp(0.25 + blackLift * 0.45 + shAdj * 0.06, 0.08, 0.40));
        double p75 = rd3(std::clamp(0.75 + hiAdj * 0.05, 0.62, 0.88));
        double p100 = rd3(std::clamp(static_cast<double>(whiteCeil), 0.90, 1.0));
        curveLuma = @[@[@0, @(p0)], @[@0.25, @(p25)], @[@0.75, @(p75)], @[@1, @(p100)]];
    }

    auto makeGrading = [&](float scale, float mistBoost, float flashBoost) -> NSDictionary* {
        NSMutableDictionary* g = [@{
            @"enabled": @YES,
            @"exposureEv": @(rd3(expEv * scale * 0.65)),
            @"contrast": @(rd3(contrastDiff * scale)),
            @"highlights": @(rd3(hiAdj * scale)),
            @"shadows": @(rd3(shAdj * scale)),
            @"blacks": @(0.0),
            @"temp": @(rd3(dTemp * scale)),
            @"tint": @(rd3(dTint * scale)),
            @"vibrance": @(rd3(dVib * scale)),
            @"saturation": @(ref.isBW ? -1.0 : rd3(dSat * scale)),
            @"mistAmount": @(rd3(std::clamp(mistAmt * scale + mistBoost, 0.f, 0.78f))),
            @"mistRadius": @(0.48),
            @"mistThreshold": @(0.50),
            @"mistWarmth": @(rd3(mistWarm)),
            @"flashAmount": @(rd3(std::clamp(flashAmt * scale + flashBoost, 0.f, 0.82f))),
            @"flashFalloff": @(0.48),
        } mutableCopy];
        auto scaleWheel = [&](NSArray* w) {
            return @[@(rd3([w[0] doubleValue] * scale)),
                     @(rd3([w[1] doubleValue] * scale)),
                     @(rd3([w[2] doubleValue] * scale))];
        };
        g[@"wheelShadows"] = scaleWheel(wheelSh);
        g[@"wheelMidtones"] = scaleWheel(wheelMid);
        g[@"wheelHighlights"] = scaleWheel(wheelHi);
        if (!ref.isBW) {
            NSMutableArray* sh = [NSMutableArray arrayWithCapacity:8];
            NSMutableArray* ss = [NSMutableArray arrayWithCapacity:8];
            NSMutableArray* sl = [NSMutableArray arrayWithCapacity:8];
            for (int i = 0; i < 8; ++i) {
                [sh addObject:@(rd3([hslHue[i] doubleValue] * scale))];
                [ss addObject:@(rd3([hslSat[i] doubleValue] * scale))];
                [sl addObject:@(rd3([hslLum[i] doubleValue] * scale))];
            }
            g[@"hslHue"] = sh;
            g[@"hslSat"] = ss;
            g[@"hslLum"] = sl;
        }
        if (curveLuma) {
            if (scale >= 0.85f) {
                g[@"curveLuma"] = curveLuma;
            } else {
                double p0 = rd3(blackLift * scale);
                g[@"curveLuma"] = @[@[@0, @(p0)], @[@0.28, @(rd3(0.28 + blackLift * scale * 0.35))], @[@0.74, @0.74], @[@1, @0.97]];
            }
        }
        return g;
    };

    double userEv = rd3(std::clamp(expEv * 0.45, -0.55, 0.55));
    double userWarmth = ref.isBW ? 0.0 : rd3(std::clamp(dTemp * 0.45, -0.30, 0.30));

    NSDictionary* prop1 = @{
        @"id": @"balanced",
        @"name": @"精准仿色",
        @"badge": moodTag,
        @"stockName": primaryName,
        @"desc": [NSString stringWithFormat:@"从 35 款物理胶片中匹配「%@」，同步影调反差、三分区色偏与 8 色 HSL。", primaryName],
        @"suggestSubjectMask": @(hasFlashSig),
        @"edit": @{
            @"recipeId": primaryStock,
            @"renderVersion": @8,
            @"filmDisabled": @NO,
            @"userExposureEv": @(userEv),
            @"userWarmth": @(userWarmth),
            @"enableGrain": @YES,
            @"grading": makeGrading(1.0f, 0.f, 0.f),
        }
    };

    NSDictionary* prop2 = @{
        @"id": @"atmosphere",
        @"name": @"氛围增强",
        @"badge": hasFlashSig ? @"直闪 + 黑柔" : @"黑柔光晕",
        @"stockName": primaryName,
        @"desc": hasFlashSig ? @"强化机顶直闪光衰与光学黑柔扩散，突出主体明暗层次。"
                             : @"叠加光学黑柔高光扩散与立体暗角，画面更柔和有电影空气感。",
        @"suggestSubjectMask": @YES,
        @"edit": @{
            @"recipeId": primaryStock,
            @"renderVersion": @8,
            @"filmDisabled": @NO,
            @"userExposureEv": @(userEv),
            @"userWarmth": @(userWarmth),
            @"enableGrain": @YES,
            @"grading": makeGrading(1.05f, 0.22f, hasFlashSig ? 0.16f : 0.12f),
        }
    };

    NSDictionary* prop3 = @{
        @"id": @"film_pure",
        @"name": @"胶片克制",
        @"badge": altName,
        @"stockName": altName,
        @"desc": [NSString stringWithFormat:@"采用次优匹配底片「%@」自然发色，收轻后期滑杆，保留通透肤色与耐看质感。", altName],
        @"suggestSubjectMask": @NO,
        @"edit": @{
            @"recipeId": altStock,
            @"renderVersion": @8,
            @"filmDisabled": @NO,
            @"userExposureEv": @(rd3(userEv * 0.7)),
            @"userWarmth": @(rd3(userWarmth * 0.6)),
            @"enableGrain": @YES,
            @"grading": makeGrading(0.55f, 0.f, 0.f),
        }
    };

    return @{
        @"ok": @YES,
        @"thumbnail": refThumbDataUrl ?: @"",
        @"swatches": ref.swatches ?: @[],
        @"summary": @{
            @"mood": moodTag,
            @"isBW": @(ref.isBW),
            @"isWideGamut": @(ref.isWideGamut),
            @"hasFlash": @(hasFlashSig),
            @"luma": @(rd3(ref.p50)),
            @"contrast": @(rd3(ref.contrast)),
            @"blackLift": @(rd3(blackLift)),
            @"primaryStock": primaryStock,
            @"primaryStockName": primaryName,
            @"altStock": altStock,
            @"altStockName": altName,
            @"eligibleStocks": @(all_stock_signatures().size()),
        },
        @"proposals": @[prop1, prop2, prop3],
    };
}

// Closed-loop GPU refinement: renders each proposal on the real Metal 81-band film engine
// at low preview resolution (~320px), computes exact perceptual residuals against `ref`,
// and applies damped coordinate updates with strict monotone acceptance (finalLoss <= initialLoss).
static NSDictionary* refine_proposals_closed_loop(
    NSDictionary* baseResult,
    const ImageStats& ref,
    const std::function<ImageStats(NSDictionary* edit)>& renderTrial,
    int maxRounds = 3
) {
    if (!baseResult || !ref.valid || !renderTrial) return baseResult;
    NSArray* origProps = baseResult[@"proposals"];
    if (!origProps.count) return baseResult;

    auto clampWheel = [](double x, double y, double lum, double maxMag) -> NSArray* {
        double mag = std::hypot(x, y);
        if (mag > maxMag) { x *= maxMag / mag; y *= maxMag / mag; }
        lum = std::clamp(lum, -0.35, 0.35);
        return @[@(rd3(x)), @(rd3(y)), @(rd3(lum))];
    };

    NSMutableArray* refinedProps = [NSMutableArray arrayWithCapacity:origProps.count];
    float bestOverallScore = 0.f;
    float bestInitLoss = 0.f, bestFinalLoss = 0.f;
    int totalIters = 0;

    for (NSUInteger idx = 0; idx < origProps.count; ++idx) {
        NSMutableDictionary* prop = [origProps[idx] mutableCopy];
        NSMutableDictionary* bestEdit = [prop[@"edit"] mutableCopy];
        NSMutableDictionary* bestGrade = [bestEdit[@"grading"] mutableCopy];
        bestEdit[@"grading"] = bestGrade;

        // Round 0: measure initial Metal render output
        ImageStats bestStats = renderTrial(bestEdit);
        float initLoss = perceptual_loss(bestStats, ref);
        float bestLoss = initLoss;
        int roundsUsed = 0;

        // Keep proposal 3 ("film_pure") gentle (1 fine round); run full 3 rounds on primary proposals
        const int budget = (idx == 2) ? std::min(maxRounds, 1) : maxRounds;
        float damp = (idx == 2) ? 0.45f : 0.78f;

        if (bestStats.valid) {
            for (int r = 0; r < budget && bestLoss > 0.035f; ++r) {
                NSMutableDictionary* candEdit = [bestEdit mutableCopy];
                NSMutableDictionary* g = [bestGrade mutableCopy];
                candEdit[@"grading"] = g;

                // Tonal residual corrections
                float dP50 = ref.p50 - bestStats.p50;
                float dCon = ref.contrast - bestStats.contrast;
                float dP90 = ref.p90 - bestStats.p90;
                float dP10 = ref.p10 - bestStats.p10;
                float dP02 = ref.p02 - bestStats.p02;

                double curExp = [g[@"exposureEv"] doubleValue];
                double curCon = [g[@"contrast"] doubleValue];
                double curHi  = [g[@"highlights"] doubleValue];
                double curSh  = [g[@"shadows"] doubleValue];
                double curBlk = [g[@"blacks"] doubleValue];

                g[@"exposureEv"] = @(rd3(std::clamp(curExp + dP50 * 2.1 * damp, -1.35, 1.35)));
                g[@"contrast"]   = @(rd3(std::clamp(curCon + dCon * 1.15 * damp, -0.75, 0.85)));
                g[@"highlights"] = @(rd3(std::clamp(curHi  + (dP90 - dP50) * 1.35 * damp, -0.85, 0.85)));
                g[@"shadows"]    = @(rd3(std::clamp(curSh  + (dP10 - dP50) * 1.35 * damp, -0.85, 0.85)));
                g[@"blacks"]     = @(rd3(std::clamp(curBlk + dP02 * 1.6 * damp, -0.55, 0.65)));

                if (!ref.isBW) {
                    // Midtone WB residual
                    float dMidB = ref.midB - bestStats.midB;
                    float dMidA = ref.midA - bestStats.midA;
                    double curTemp = [g[@"temp"] doubleValue];
                    double curTint = [g[@"tint"] doubleValue];
                    g[@"temp"] = @(rd3(std::clamp(curTemp + dMidB * 4.2 * damp, -0.70, 0.70)));
                    g[@"tint"] = @(rd3(std::clamp(curTint + dMidA * 3.0 * damp, -0.45, 0.45)));

                    // Shadow & highlight split-tone wheel residuals
                    NSArray* dShW = oklab_delta_to_wheel(ref.shA - bestStats.shA, ref.shB - bestStats.shB, 0.f, 1.8f * damp, 0.25f);
                    NSArray* dHiW = oklab_delta_to_wheel(ref.hiA - bestStats.hiA, ref.hiB - bestStats.hiB, 0.f, 1.6f * damp, 0.22f);
                    NSArray* wSh = g[@"wheelShadows"] ?: @[@0, @0, @0];
                    NSArray* wHi = g[@"wheelHighlights"] ?: @[@0, @0, @0];
                    g[@"wheelShadows"]    = clampWheel([wSh[0] doubleValue] + [dShW[0] doubleValue],
                                                       [wSh[1] doubleValue] + [dShW[1] doubleValue],
                                                       [wSh[2] doubleValue], 0.46);
                    g[@"wheelHighlights"] = clampWheel([wHi[0] doubleValue] + [dHiW[0] doubleValue],
                                                       [wHi[1] doubleValue] + [dHiW[1] doubleValue],
                                                       [wHi[2] doubleValue], 0.42);

                    // Chroma / saturation residual
                    float dChroma = ref.meanChroma - bestStats.meanChroma;
                    double curSat = [g[@"saturation"] doubleValue];
                    double curVib = [g[@"vibrance"] doubleValue];
                    g[@"saturation"] = @(rd3(std::clamp(curSat + dChroma * 4.5 * damp, -0.75, 0.70)));
                    g[@"vibrance"]   = @(rd3(std::clamp(curVib + dChroma * 3.2 * damp, -0.50, 0.65)));

                    // 8-sector HSL residual refinement
                    NSMutableArray* hArr = [g[@"hslHue"] isKindOfClass:NSArray.class] ? [g[@"hslHue"] mutableCopy]
                        : [@[@0,@0,@0,@0,@0,@0,@0,@0] mutableCopy];
                    NSMutableArray* sArr = [g[@"hslSat"] isKindOfClass:NSArray.class] ? [g[@"hslSat"] mutableCopy]
                        : [@[@0,@0,@0,@0,@0,@0,@0,@0] mutableCopy];
                    for (int k = 0; k < 8; ++k) {
                        if (ref.secWeight[k] > 0.025f && bestStats.secWeight[k] > 0.025f) {
                            float dh = hue_diff_deg(ref.secHueDeg[k], bestStats.secHueDeg[k]);
                            double nh = std::clamp([hArr[k] doubleValue] + (dh / 38.0) * damp, -0.55, 0.55);
                            float dc = ref.secChroma[k] - bestStats.secChroma[k];
                            double ns = std::clamp([sArr[k] doubleValue] + dc * 4.0 * damp, -0.55, 0.55);
                            hArr[k] = @(rd3(nh));
                            sArr[k] = @(rd3(ns));
                        }
                    }
                    g[@"hslHue"] = hArr;
                    g[@"hslSat"] = sArr;
                }

                ImageStats candStats = renderTrial(candEdit);
                float candLoss = perceptual_loss(candStats, ref);
                ++totalIters;
                if (candStats.valid && candLoss < bestLoss - 1e-4f) {
                    bestEdit = candEdit;
                    bestGrade = g;
                    bestStats = candStats;
                    bestLoss = candLoss;
                    ++roundsUsed;
                    damp *= 0.82f;
                } else {
                    damp *= 0.45f;
                }
            }
        }

        float score = loss_to_score(bestLoss);
        prop[@"edit"] = bestEdit;
        prop[@"matchScore"] = @(score);
        prop[@"initialLoss"] = @(rd4(initLoss));
        prop[@"finalLoss"] = @(rd4(bestLoss));
        prop[@"iterations"] = @(roundsUsed);
        prop[@"refined"] = @YES;
        if (idx == 0 || score > bestOverallScore) {
            bestOverallScore = score;
            bestInitLoss = initLoss;
            bestFinalLoss = bestLoss;
        }
        [refinedProps addObject:prop];
    }

    NSMutableDictionary* out = [baseResult mutableCopy];
    out[@"proposals"] = refinedProps;
    NSMutableDictionary* sum = [baseResult[@"summary"] mutableCopy] ?: [NSMutableDictionary dictionary];
    sum[@"closedLoop"] = @YES;
    sum[@"bestMatchScore"] = @(bestOverallScore);
    sum[@"initialLoss"] = @(rd4(bestInitLoss));
    sum[@"finalLoss"] = @(rd4(bestFinalLoss));
    sum[@"refinementRounds"] = @(totalIters);
    out[@"summary"] = sum;
    return out;
}

// Fast deterministic float-RGBA analysis (~240 px target) for Agent preview diagnostics.
static ImageStats analyze_float_rgba(const float* rgba, size_t w, size_t h, bool isDisplayP3 = false) {
    if (!rgba || !w || !h) return {};
    size_t maxDim = std::max(w, h);
    size_t step = std::max<size_t>(1, maxDim / 240);
    size_t sw = (w + step - 1) / step;
    size_t sh = (h + step - 1) / step;
    std::vector<unsigned char> buf(sw * sh * 4, 255);
    for (size_t sy = 0; sy < sh; ++sy) {
        size_t y = std::min(sy * step, h - 1);
        for (size_t sx = 0; sx < sw; ++sx) {
            size_t x = std::min(sx * step, w - 1);
            const float* src = rgba + (y * w + x) * 4;
            unsigned char* dst = buf.data() + (sy * sw + sx) * 4;
            dst[0] = static_cast<unsigned char>(std::clamp(src[0], 0.f, 1.f) * 255.f + 0.5f);
            dst[1] = static_cast<unsigned char>(std::clamp(src[1], 0.f, 1.f) * 255.f + 0.5f);
            dst[2] = static_cast<unsigned char>(std::clamp(src[2], 0.f, 1.f) * 255.f + 0.5f);
            dst[3] = 255;
        }
    }
    return analyze_rgba8(buf.data(), sw, sh, isDisplayP3);
}

// Measure true wide-gamut excursions (sRGB -> Display P3 -> Rec.2020) from Extended Linear Display P3 floats.
static void enrich_wide_gamut_from_ext_p3(const float* extLinP3, size_t w, size_t h, ImageStats& st) {
    if (!extLinP3 || !w || !h || !st.valid) return;
    size_t maxDim = std::max(w, h);
    size_t step = std::max<size_t>(1, maxDim / 240);
    size_t total = 0, oogSrgb = 0, oogP3 = 0;
    for (size_t y = 0; y < h; y += step) {
        for (size_t x = 0; x < w; x += step) {
            const float* p = extLinP3 + (y * w + x) * 4;
            float lr = p[0], lg = p[1], lb = p[2];
            ++total;
            // Outside Display P3 gamut if any Display P3 component is negative (chromaticity outside P3 triangle)
            if (std::min({lr, lg, lb}) < -0.005f) {
                ++oogP3;
                ++oogSrgb;
                continue;
            }
            // Linear Display P3 -> Linear sRGB matrix
            float sr =  1.2249401763f * lr - 0.2249401763f * lg;
            float sg = -0.0420569547f * lr + 1.0420569547f * lg;
            float sb = -0.0196375546f * lr - 0.0786360456f * lg + 1.0982736001f * lb;
            if (std::min({sr, sg, sb}) < -0.005f) ++oogSrgb;
        }
    }
    if (total > 0) {
        st.outOfSrgbPct = static_cast<float>(100.0 * double(oogSrgb) / double(total));
        st.outOfP3Pct   = static_cast<float>(100.0 * double(oogP3)   / double(total));
        st.isWideGamut  = (st.outOfSrgbPct > 0.2f);
    }
}

static NSArray<NSDictionary*>* build_anomalies(const ImageStats& st) {
    NSMutableArray* list = [NSMutableArray array];
    auto add = [&](NSString* code, NSString* severity, NSString* detail) {
        [list addObject:@{@"code": code, @"severity": severity, @"detail": detail}];
    };
    if (st.chClipHigh[0] > 1.5f || st.chClipHigh[1] > 1.5f || st.chClipHigh[2] > 1.5f) {
        if (st.chClipHigh[0] > 2.0f && st.chClipHigh[0] > st.chClipHigh[1] * 2.0f)
            add(@"red_channel_clip", @"warn", @"Red channel highlights clipping; lower highlights, saturation, or red/orange luminance.");
        else if (st.chClipHigh[2] > 2.0f && st.chClipHigh[2] > st.chClipHigh[1] * 2.0f)
            add(@"blue_channel_clip", @"warn", @"Blue channel highlights clipping; recover sky/neon highlights or cool saturation.");
        else
            add(@"highlight_clip", @"warn", @"Highlights clipping above 99%; pull highlights/exposure or switch to RA-4 / soft highlight recovery.");
    }
    if (st.chClipLow[0] > 2.5f && st.chClipLow[1] > 2.5f && st.chClipLow[2] > 2.5f)
        add(@"shadow_crush", @"warn", @"Deep shadows crushed near 0%; lift shadows/blacks or curve toe.");
    else if (st.chClipLow[2] > 2.5f && st.chClipLow[2] > st.chClipLow[1] * 2.0f)
        add(@"blue_low_clip", @"warn", @"Blue channel shadows clipping near 0% (often caused by over-saturated green/yellow foliage); reduce saturation/vibrance or lift shadows.");
    if (st.p50 < 0.22f && st.p90 < 0.58f)
        add(@"underexposed", @"warn", @"Midtones and highlights are dim; consider lifting userExposureEv.");
    else if (st.p50 > 0.74f && st.p10 > 0.36f)
        add(@"overexposed", @"warn", @"Frame is bright/washed; consider pulling exposure or blacks.");
    if (st.contrast < 0.32f)
        add(@"low_contrast_flat", @"info", @"Low tonal spread (P90-P10 < 0.32); gentle S-curve or contrast lift may add separation.");
    if (!st.isBW) {
        // Avoid flagging natural heavy foliage (green/yellow hue sectors > 18%) as an ambient WB cast
        // when highlights are near-neutral.
        const bool foliageDominant = (st.secWeight[3] + st.secWeight[2] > 0.18f) &&
                                     (std::fabs(st.hiA) < 0.012f && std::fabs(st.hiB) < 0.018f);
        if (st.midB > 0.032f && !foliageDominant)
            add(@"warm_midtone_cast", @"info", @"Noticeably warm/yellow midtone cast (OkLab b* > +0.032).");
        else if (st.midB < -0.025f)
            add(@"cool_midtone_cast", @"info", @"Noticeably cool/blue midtone cast (OkLab b* < -0.025).");
        if (st.midA > 0.022f)
            add(@"magenta_cast", @"info", @"Magenta tint bias in midtones (OkLab a* > +0.022).");
        else if (st.midA < -0.022f && !foliageDominant)
            add(@"green_cast", @"info", @"Green tint bias in midtones (OkLab a* < -0.022).");
        if (st.shB < -0.024f) add(@"cool_shadow_cast", @"info", @"Cool blue/cyan shadow cast.");
        if (st.satOverPct > 6.0f) add(@"oversaturated_gamut", @"warn", @"High percentage of extreme-chroma pixels (>6%); verify gamut clipping.");
        if (st.outOfSrgbPct > 2.5f) add(@"wide_gamut_rich", @"info", @"Rich Display P3 / Rec.2020 colors outside sRGB; consider Display P3 export.");
    }
    if (st.skinFrac > 0.03f) {
        if (st.skinLuma < 0.44f) add(@"skin_too_dark", @"warn", @"Detected skin tones are dark (<0.44); consider subject mask or exposure lift.");
        else if (st.skinLuma > 0.74f) add(@"skin_overexposed", @"warn", @"Detected skin tones are bright (>0.74); protect highlights and orange luminance.");
    }
    if (st.sharpnessScore < 18.f)
        add(@"soft_focus", @"info", @"Low edge energy detected; inspect 1:1 crop (visualMode='crop') to verify focus.");
    return list;
}

static NSString* focus_verdict(float sharpnessScore) {
    if (sharpnessScore >= 36.f) return @"sharp";
    if (sharpnessScore >= 18.f) return @"acceptable";
    return @"soft";
}

// Quantitative delta between current graded frame and original baseline (Track A before/after telemetry).
static NSDictionary* delta_dict(const ImageStats& cur, const ImageStats& base) {
    if (!cur.valid || !base.valid) return @{};
    return @{
        @"p50Delta": @(rd3(cur.p50 - base.p50)),
        @"contrastDelta": @(rd3(cur.contrast - base.contrast)),
        @"dynamicRangeStopsDelta": @(rd3(cur.dynamicRangeStops - base.dynamicRangeStops)),
        @"shadowCastDelta": @{@"a": @(rd4(cur.shA - base.shA)), @"b": @(rd4(cur.shB - base.shB))},
        @"midtoneCastDelta": @{@"a": @(rd4(cur.midA - base.midA)), @"b": @(rd4(cur.midB - base.midB))},
        @"highlightCastDelta": @{@"a": @(rd4(cur.hiA - base.hiA)), @"b": @(rd4(cur.hiB - base.hiB))},
        @"meanChromaDelta": @(rd4(cur.meanChroma - base.meanChroma)),
        @"skinLumaDelta": @(rd3(cur.skinLuma - base.skinLuma)),
        @"outOfSrgbPctDelta": @(rd3(cur.outOfSrgbPct - base.outOfSrgbPct)),
    };
}

// Technical quality & AI culling score (0..100) + recommended star rating (1..5).
static NSDictionary* cull_score_dict(const ImageStats& st, double shadowClipPct, double highlightClipPct) {
    if (!st.valid) return @{};
    // Exposure balance score (ideal p50 around 0.30..0.62 depending on scene)
    double expErr = 0.0;
    if (st.p50 < 0.25f) expErr = (0.25 - st.p50) * 2.4;
    else if (st.p50 > 0.68f) expErr = (st.p50 - 0.68) * 2.4;
    double clipPen = std::min(0.45, highlightClipPct * 0.05 + shadowClipPct * 0.025 +
        std::max({st.chClipHigh[0], st.chClipHigh[1], st.chClipHigh[2]}) * 0.02);
    double exposureScore = std::clamp(100.0 * (1.0 - expErr - clipPen), 0.0, 100.0);

    // Tonal richness & dynamic range score
    double toneScore = std::clamp((st.contrast / 0.58) * 55.0 + (st.dynamicRangeStops / 8.5) * 45.0, 0.0, 100.0);
    double sharpScore = std::clamp<double>(st.sharpnessScore, 0.0, 100.0);

    // Weighted overall technical quality score
    double overall = std::clamp(0.45 * sharpScore + 0.35 * exposureScore + 0.20 * toneScore, 0.0, 100.0);
    int rating = overall >= 82.0 ? 5 : (overall >= 68.0 ? 4 : (overall >= 52.0 ? 3 : (overall >= 35.0 ? 2 : 1)));

    return @{
        @"overallScore": @(std::round(overall * 10.0) / 10.0),
        @"sharpnessScore": @(std::round(sharpScore * 10.0) / 10.0),
        @"exposureScore": @(std::round(exposureScore * 10.0) / 10.0),
        @"toneScore": @(std::round(toneScore * 10.0) / 10.0),
        @"focusVerdict": focus_verdict(st.sharpnessScore),
        @"recommendedRating": @(rating),
        @"hasPortraitSkin": @(st.skinFrac > 0.03f),
        @"anomalies": build_anomalies(st),
    };
}

// Compact quantitative diagnostics ("scopes") returned to AI Agents for systematic grading.
static NSDictionary* diagnostics_dict(const ImageStats& st, const uint32_t* luma256 = nullptr, uint32_t totalPixels = 0) {
    if (!st.valid) return @{};
    NSMutableArray* hist16 = [NSMutableArray arrayWithCapacity:16];
    if (luma256 && totalPixels > 0) {
        for (int b = 0; b < 16; ++b) {
            uint64_t acc = 0;
            for (int k = 0; k < 16; ++k) acc += luma256[b * 16 + k];
            [hist16 addObject:@(rd4(static_cast<double>(acc) / static_cast<double>(totalPixels)))];
        }
    }
    auto makeRgbHist = [&](int c) -> NSArray* {
        NSMutableArray* arr = [NSMutableArray arrayWithCapacity:16];
        for (int b = 0; b < 16; ++b) [arr addObject:@(rd4(st.rgbHist16[c][b]))];
        return arr;
    };
    auto makeRgbCurve = [&](int c) -> NSDictionary* {
        return @{@"p05": @(rd3(st.rgbP05[c])), @"p25": @(rd3(st.rgbP25[c])),
                 @"p50": @(rd3(st.rgbP50[c])), @"p75": @(rd3(st.rgbP75[c])), @"p95": @(rd3(st.rgbP95[c]))};
    };
    static NSArray<NSString*>* const kSectorNames = @[@"red",@"orange",@"yellow",@"green",@"aqua",@"blue",@"purple",@"magenta"];
    NSMutableDictionary* sectors = [NSMutableDictionary dictionaryWithCapacity:8];
    for (int i = 0; i < 8; ++i) {
        sectors[kSectorNames[i]] = @{
            @"weight": @(rd4(st.secWeight[i])),
            @"hueDeg": @(std::round(st.secHueDeg[i] * 10.0) / 10.0),
            @"chroma": @(rd4(st.secChroma[i])),
            @"luma": @(rd3(st.secLuma[i])),
        };
    }

    NSMutableDictionary* d = [@{
        @"tones": @{
            @"p02": @(rd3(st.p02)), @"p10": @(rd3(st.p10)), @"p25": @(rd3(st.p25)),
            @"p50": @(rd3(st.p50)), @"p75": @(rd3(st.p75)), @"p90": @(rd3(st.p90)), @"p98": @(rd3(st.p98)),
            @"contrast": @(rd3(st.contrast)),
            @"rmsContrast": @(rd3(st.rmsContrast)),
            @"dynamicRange": @(rd3(std::max(0.f, st.p98 - st.p02))),
            @"dynamicRangeStops": @(rd3(st.dynamicRangeStops)),
        },
        @"toneCurve": @{
            @"p00": @(rd3(st.p00)), @"p05": @(rd3(st.p05)), @"p10": @(rd3(st.p10)),
            @"p20": @(rd3(st.p20)), @"p30": @(rd3(st.p30)), @"p40": @(rd3(st.p40)),
            @"p50": @(rd3(st.p50)), @"p60": @(rd3(st.p60)), @"p70": @(rd3(st.p70)),
            @"p80": @(rd3(st.p80)), @"p90": @(rd3(st.p90)), @"p95": @(rd3(st.p95)), @"p100": @(rd3(st.p100)),
        },
        @"rgbCurves": @{
            @"r": makeRgbCurve(0),
            @"g": makeRgbCurve(1),
            @"b": makeRgbCurve(2),
        },
        @"rgbHistogram16": @{
            @"r": makeRgbHist(0),
            @"g": makeRgbHist(1),
            @"b": makeRgbHist(2),
        },
        @"gamut": @{
            @"isWideGamut": @(st.isWideGamut),
            @"srgbCoveragePct": @(rd3(std::clamp(100.0 - double(st.outOfSrgbPct), 0.0, 100.0))),
            @"outOfSrgbPct": @(rd3(st.outOfSrgbPct)),
            @"outOfP3Pct": @(rd3(st.outOfP3Pct)),
            @"channelClipPct": @{
                @"rHigh": @(rd3(st.chClipHigh[0])), @"gHigh": @(rd3(st.chClipHigh[1])), @"bHigh": @(rd3(st.chClipHigh[2])),
                @"rLow":  @(rd3(st.chClipLow[0])),  @"gLow":  @(rd3(st.chClipLow[1])),  @"bLow":  @(rd3(st.chClipLow[2])),
            },
            @"saturationDist": @{
                @"neutralPct": @(rd3(st.satNeutralPct)),
                @"moderatePct": @(rd3(st.satModeratePct)),
                @"vividPct": @(rd3(st.satVividPct)),
                @"oversaturatedPct": @(rd3(st.satOverPct)),
            },
            @"hueSectors": sectors,
        },
        @"zones": @{
            @"shadows":    @{@"a": @(rd4(st.shA)),  @"b": @(rd4(st.shB))},
            @"midtones":   @{@"a": @(rd4(st.midA)), @"b": @(rd4(st.midB))},
            @"highlights": @{@"a": @(rd4(st.hiA)),  @"b": @(rd4(st.hiB))},
        },
        @"chroma": @{
            @"mean": @(rd4(st.meanChroma)),
            @"p90": @(rd4(st.p90Chroma)),
            @"isBW": @(st.isBW),
        },
        @"skin": @{
            @"fraction": @(rd4(st.skinFrac)),
            @"meanLuma": @(rd3(st.skinLuma)),
            @"warmthB": @(rd4(st.skinWarm)),
        },
        @"quality": @{
            @"sharpnessScore": @(std::round(st.sharpnessScore * 10.0) / 10.0),
            @"focusVerdict": focus_verdict(st.sharpnessScore),
        },
        @"framing": @{
            @"centerLuma": @(rd3(st.centerLuma)),
            @"outerLuma": @(rd3(st.outerLuma)),
            @"darkOuterFrac": @(rd3(st.darkOuterFrac)),
            @"brightFrac": @(rd3(st.brightFrac)),
        },
        @"anomalies": build_anomalies(st),
        @"swatches": st.swatches ?: @[],
    } mutableCopy];
    if (hist16.count == 16) d[@"histogram16"] = hist16;
    return d;
}

// Strip internal UI fields from build_proposals so each proposal["edit"] validates directly
// against KomaAgent's strict edit schema (both headless koma_preview and koma_editor_apply).
static NSDictionary* build_agent_match(
    const ImageStats& ref,
    const ImageStats& src,
    const std::function<ImageStats(NSDictionary* edit)>& renderTrial = nullptr
) {
    NSDictionary* raw = build_proposals(ref, src, nil);
    if (!raw) return nil;
    if (renderTrial) {
        raw = refine_proposals_closed_loop(raw, ref, renderTrial, 3);
    }
    NSMutableArray* cleanProps = [NSMutableArray arrayWithCapacity:3];
    for (NSDictionary* p in raw[@"proposals"]) {
        NSMutableDictionary* edit = [p[@"edit"] mutableCopy];
        [edit removeObjectsForKeys:@[@"renderVersion", @"filmDisabled"]];
        NSMutableDictionary* cp = [p mutableCopy];
        cp[@"edit"] = edit;
        [cleanProps addObject:cp];
    }
    return @{
        @"summary": raw[@"summary"],
        @"delta": @{
            @"lumaDiff": @(rd3(ref.p50 - src.p50)),
            @"contrastDiff": @(rd3(ref.contrast - src.contrast)),
            @"shadowCastDelta": @{@"a": @(rd4(ref.shA - src.shA)), @"b": @(rd4(ref.shB - src.shB))},
            @"midtoneCastDelta": @{@"a": @(rd4(ref.midA - src.midA)), @"b": @(rd4(ref.midB - src.midB))},
            @"highlightCastDelta": @{@"a": @(rd4(ref.hiA - src.hiA)), @"b": @(rd4(ref.hiB - src.hiB))},
            @"chromaRatio": @(rd3(src.meanChroma > 0.01f ? (ref.meanChroma / src.meanChroma) : 1.0)),
        },
        @"proposals": cleanProps,
    };
}

} // namespace KomaReferenceMatch
