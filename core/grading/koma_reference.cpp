#include "koma_reference.hpp"
#include "../recipes/koma_catalog.hpp"
#include "../color/koma_color_space.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

namespace KomaReferenceMatch {

constexpr double kPi = 3.14159265358979323846;

const std::vector<StockSignature>& all_stock_signatures() {
    static const auto signatures = [] {
        std::vector<StockSignature> result;
        for (const auto& stock : koma::recipes::stocks) result.push_back(stock.signature);
        return result;
    }();
    return signatures;
}

static inline float srgb_to_lin(float c) {
    return koma::eotf_channel(koma::ColorSpace::SRGB, c);
}

static inline bool outside_srgb(koma::Vec3 p3, float tolerance, bool extended) {
    static const auto transform = koma::rgb_to_rgb_matrix(koma::ColorSpace::DisplayP3, koma::ColorSpace::SRGB);
    const auto rgb = transform * p3;
    return std::min({rgb.x, rgb.y, rgb.z}) < -tolerance ||
           (!extended && std::max({rgb.x, rgb.y, rgb.z}) > 1.f + tolerance);
}

static inline void rgb_to_oklab(float r, float g, float b, bool p3, float& L, float& a, float& bv, bool* out) {
    const auto space = p3 ? koma::ColorSpace::DisplayP3 : koma::ColorSpace::SRGB;
    const auto lin = koma::eotf(space, {r, g, b});
    const auto lab = koma::rgb_to_oklab(space, lin);
    L = lab.x;
    a = lab.y;
    bv = lab.z;
    *out = p3 && outside_srgb(lin, 0.01f, false);
}

float hue_diff_deg(float a, float b) {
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

static inline std::string hex_color(float r, float g, float b) {
    int ri = std::clamp(static_cast<int>(std::lround(r * 255.f)), 0, 255);
    int gi = std::clamp(static_cast<int>(std::lround(g * 255.f)), 0, 255);
    int bi = std::clamp(static_cast<int>(std::lround(b * 255.f)), 0, 255);
    char value[8];
    std::snprintf(value, sizeof(value), "#%02X%02X%02X", ri, gi, bi);
    return value;
}

ImageStats analyze_rgba8(const unsigned char* rgba, size_t w, size_t h, bool isDisplayP3) {
    ImageStats st{};
    if (!rgba || !w || !h) return st;
    if (w > std::numeric_limits<size_t>::max() / h / 4) return st;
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

    const auto weights = koma::luma_weights(isDisplayP3 ? koma::ColorSpace::DisplayP3 : koma::ColorSpace::SRGB);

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
            float luma = koma::dot(weights, {r, g, b});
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
                float hDeg = hRad * (180.f / float(kPi));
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
            float hd = static_cast<float>(std::atan2(secSin[i], secCos[i]) * (180.0 / kPi));
            if (hd < 0.f) hd += 360.f;
            st.secHueDeg[i] = hd;
            st.secChroma[i] = static_cast<float>(secC[i] / secCnt[i]);
            st.secLuma[i]   = static_cast<float>(secL[i] / secCnt[i]);
        } else {
            st.secHueDeg[i] = kSectorHueDeg[i];
        }
    }

    st.swatches.reserve(5);
    for (int i = 0; i < 5; ++i) {
        if (swN[i] > 0) {
            st.swatches.push_back(hex_color(static_cast<float>(swR[i] / swN[i]),
                                    static_cast<float>(swG[i] / swN[i]),
                                    static_cast<float>(swB[i] / swN[i])));
        } else {
            float g = 0.1f + 0.2f * i;
            st.swatches.push_back(hex_color(g, g, g));
        }
    }
    st.outOfSrgbPct = isDisplayP3 ? static_cast<float>(100.0 * double(oogCnt) / std::max<size_t>(n, 1)) : 0.f;
    st.isWideGamut = isDisplayP3 && (st.outOfSrgbPct > 0.2f);
    st.valid = true;
    return st;
}

// Rank all 35 physical stocks against the reference photo's measured signature.
std::vector<const StockSignature*> rank_all_stocks(const ImageStats& ref) {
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
float perceptual_loss(const ImageStats& rendered, const ImageStats& ref) {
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

float loss_to_score(float loss) {
    double s = 100.0 * std::exp(-double(std::max(0.f, loss)) * 1.65);
    return static_cast<float>(std::round(std::clamp(s, 15.0, 99.0) * 10.0) / 10.0);
}

ImageStats analyze_float_rgba(const float* rgba, size_t w, size_t h, bool isDisplayP3) {
    if (!rgba || !w || !h || w > std::numeric_limits<size_t>::max() / h / (4 * sizeof(float))) return {};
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
            for (int c = 0; c < 3; ++c) {
                const float v = std::isfinite(src[c]) ? std::clamp(src[c], 0.f, 1.f) : 0.f;
                dst[c] = static_cast<unsigned char>(v * 255.f + 0.5f);
            }
            dst[3] = 255;
        }
    }
    return analyze_rgba8(buf.data(), sw, sh, isDisplayP3);
}

// Measure true wide-gamut excursions (sRGB -> Display P3 -> Rec.2020) from Extended Linear Display P3 floats.
void enrich_wide_gamut_from_ext_p3(const float* extLinP3, size_t w, size_t h, ImageStats& st) {
    if (!extLinP3 || !w || !h || !st.valid || w > std::numeric_limits<size_t>::max() / h / (4 * sizeof(float))) return;
    size_t maxDim = std::max(w, h);
    size_t step = std::max<size_t>(1, maxDim / 240);
    size_t total = 0, oogSrgb = 0, oogP3 = 0;
    for (size_t y = 0; y < h; y += step) {
        for (size_t x = 0; x < w; x += step) {
            const float* p = extLinP3 + (y * w + x) * 4;
            float lr = p[0], lg = p[1], lb = p[2];
            if (!std::isfinite(lr) || !std::isfinite(lg) || !std::isfinite(lb)) continue;
            ++total;
            // Outside Display P3 gamut if any Display P3 component is negative (chromaticity outside P3 triangle)
            if (std::min({lr, lg, lb}) < -0.005f) {
                ++oogP3;
                ++oogSrgb;
                continue;
            }
            if (outside_srgb({lr, lg, lb}, 0.005f, true)) ++oogSrgb;
        }
    }
    if (total > 0) {
        st.outOfSrgbPct = static_cast<float>(100.0 * double(oogSrgb) / double(total));
        st.outOfP3Pct   = static_cast<float>(100.0 * double(oogP3)   / double(total));
        st.isWideGamut  = (st.outOfSrgbPct > 0.2f);
    }
}

} // namespace KomaReferenceMatch
