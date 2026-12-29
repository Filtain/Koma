#include "koma_raw_light.hpp"
#include "../color/koma_color_constants.gen.hpp"
#include "../color/koma_measurement.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

namespace KomaRawLight {
static float luminance(const float* rgb, int version) {
    if (version >= 9) {
        constexpr auto m = koma::color_spec::kSRGBToXYZ;
        return std::max(0.f, m.m[3]*rgb[0] + m.m[4]*rgb[1] + m.m[5]*rgb[2]);
    }
    return std::max(0.f, .2126f*rgb[0]+.7152f*rgb[1]+.0722f*rgb[2]);
}

// Compute CIE 1931 xy chromaticity for correlated color temperature T in [2000, 12000]K
// using Kang/Kim/Hernandez-Andres Planckian locus polynomial, plus Duv tint offset.
static void cct_tint_to_xy(double tempK, double tint, double& outX, double& outY) {
    double T = std::clamp(tempK, 2000.0, 12000.0);
    double invT = 1000.0 / T;
    double x = 0.0;
    if (T <= 4000.0) {
        x = -0.2661239 * invT * invT * invT - 0.2343589 * invT * invT + 0.8776956 * invT + 0.179910;
    } else {
        x = -3.0258469 * invT * invT * invT + 2.1070379 * invT * invT + 0.2226347 * invT + 0.240390;
    }
    double y = 0.0;
    if (T <= 2222.0) {
        y = -1.1063814 * x * x * x - 1.34811020 * x * x + 2.18555832 * x - 0.20219683;
    } else if (T <= 4000.0) {
        y = -0.9549476 * x * x * x - 1.37418593 * x * x + 2.09137015 * x - 0.16748867;
    } else {
        y =  3.0817580 * x * x * x - 5.87338670 * x * x + 3.75112997 * x - 0.37001483;
    }
    // Positive tint shifts toward magenta (-Duv in CIE uv -> lower y, slight +x);
    // negative tint shifts toward green (+Duv -> higher y).
    double duv = -std::clamp(tint, -100.0, 100.0) * 0.00032;
    // Approximate normal to Planckian locus in xy near daylight
    outX = std::clamp(x - duv * 0.42, 0.18, 0.58);
    outY = std::clamp(y + duv * 0.91, 0.18, 0.50);
}

// Compute 3x3 linear sRGB Bradford chromatic adaptation matrix shifting camera WB
// relative to a 5500K / 0-tint neutral anchor.
// Semantics match Lightroom/Capture One RAW WB:
//   tempK > 5500 -> warmer (amber); tempK < 5500 -> cooler (blue)
//   tint  > 0    -> magenta;        tint  < 0    -> green
std::array<float, 9> wb_bradford_matrix(float tempK, float tint, int version) {
    // Anchor at 5500K neutral daylight; tempK <= 0 means "As Shot" (use 5500K anchor)
    double targetK = (tempK >= 2000.f && tempK <= 12000.f) ? double(tempK) : 5500.0;
    double targetTint = std::clamp(double(koma::finite_sample(tint)), -100.0, 100.0);

    // Standard RAW WB semantics: higher Kelvin (e.g. 8000K shade) assumes a cooler blue
    // source illuminant, so adapting srcW(targetK, -targetTint) -> dstW(5500K, 0) boosts
    // red/amber (warmer photo); lower Kelvin (e.g. 3200K tungsten) cools the photo.
    // Positive tint shifts srcW greener (+Duv) so adaptation shifts the image toward magenta (+a*).
    double xRef, yRef, xAssumed, yAssumed;
    cct_tint_to_xy(5500.0, 0.0, xRef, yRef);
    cct_tint_to_xy(targetK, -targetTint, xAssumed, yAssumed);

    auto xyToXYZ = [](double x, double y) -> std::array<double, 3> {
        return {x / y, 1.0, (1.0 - x - y) / y};
    };
    auto srcW = xyToXYZ(xAssumed, yAssumed);
    auto dstW = xyToXYZ(xRef, yRef);

    if (version >= 9) {
        const auto adapt = koma::bradford_chromatic_adaptation(
            {float(srcW[0]), 1.f, float(srcW[2])}, {float(dstW[0]), 1.f, float(dstW[2])});
        const auto cat = koma::color_spec::kXYZToSRGB * adapt * koma::color_spec::kSRGBToXYZ;
        const float gain = koma::dot(koma::luma_weights(koma::ColorSpace::SRGB), cat * koma::Vec3{1,1,1});
        std::array<float, 9> result{};
        for (size_t i = 0; i < 9; ++i) result[i] = cat.m[i] / std::max(gain, 1.e-4f);
        return result;
    }

    // Frozen v8 RAW white balance, including the original rounded matrices.
    constexpr double MB[3][3] = {
        { 0.8951000,  0.2664000, -0.1614000},
        {-0.7502000,  1.7135000,  0.0367000},
        { 0.0389000, -0.0685000,  1.0296000}
    };
    constexpr double MBinv[3][3] = {
        { 0.9869929, -0.1470543,  0.1599627},
        { 0.4323053,  0.5183603,  0.0492912},
        {-0.0085287,  0.0400428,  0.9684867}
    };
    // Linear sRGB (D65) <-> XYZ
    constexpr double RGB2XYZ[3][3] = {
        {0.4124564, 0.3575761, 0.1804375},
        {0.2126729, 0.7151522, 0.0721750},
        {0.0193339, 0.1191920, 0.9503041}
    };
    constexpr double XYZ2RGB[3][3] = {
        { 3.2404542, -1.5371385, -0.4985314},
        {-0.9692660,  1.8760108,  0.0415560},
        { 0.0556434, -0.2040259,  1.0572252}
    };

    auto mul3v = [](const double M[3][3], const std::array<double, 3>& v) -> std::array<double, 3> {
        return {
            M[0][0]*v[0] + M[0][1]*v[1] + M[0][2]*v[2],
            M[1][0]*v[0] + M[1][1]*v[1] + M[1][2]*v[2],
            M[2][0]*v[0] + M[2][1]*v[1] + M[2][2]*v[2]
        };
    };
    auto mul3m = [](const double A[3][3], const double B[3][3], double out[3][3]) {
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                out[i][j] = A[i][0]*B[0][j] + A[i][1]*B[1][j] + A[i][2]*B[2][j];
    };

    auto srcCone = mul3v(MB, srcW);
    auto dstCone = mul3v(MB, dstW);
    double D[3][3] = {
        {dstCone[0] / std::max(srcCone[0], 1e-6), 0.0, 0.0},
        {0.0, dstCone[1] / std::max(srcCone[1], 1e-6), 0.0},
        {0.0, 0.0, dstCone[2] / std::max(srcCone[2], 1e-6)}
    };
    double tmp1[3][3], catXYZ[3][3], tmp2[3][3], catRGB[3][3];
    mul3m(D, MB, tmp1);
    mul3m(MBinv, tmp1, catXYZ);
    mul3m(catXYZ, RGB2XYZ, tmp2);
    mul3m(XYZ2RGB, tmp2, catRGB);

    // Normalize overall luminance gain so neutral gray keeps its exposure
    double lumaGain = 0.2126 * (catRGB[0][0]+catRGB[0][1]+catRGB[0][2])
                    + 0.7152 * (catRGB[1][0]+catRGB[1][1]+catRGB[1][2])
                    + 0.0722 * (catRGB[2][0]+catRGB[2][1]+catRGB[2][2]);
    double invLuma = lumaGain > 1e-4 ? (1.0 / lumaGain) : 1.0;

    std::array<float, 9> out{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            out[i * 3 + j] = static_cast<float>(catRGB[i][j] * invLuma);
    return out;
}

// Apply linear RAW Kelvin/Tint chromatic adaptation in-place before film development.
void apply_wb_kelvin_tint(float* rgba, size_t count, float tempK, float tint, int version) {
    const bool hasTemp = (tempK >= 2000.f && tempK <= 12000.f && std::fabs(tempK - 5500.f) > 1.f);
    const bool hasTint = (std::fabs(tint) > 0.01f);
    if (!rgba || !count || (!hasTemp && !hasTint)) return;
    auto m = wb_bradford_matrix(tempK, tint, version);
    for (size_t i = 0; i < count; ++i) {
        float* p = rgba + 4 * i;
        float r = p[0], g = p[1], b = p[2];
        p[0] = m[0]*r + m[1]*g + m[2]*b;
        p[1] = m[3]*r + m[4]*g + m[5]*b;
        p[2] = m[6]*r + m[7]*g + m[8]*b;
    }
}

// A bright, sunlit background and dark foreground can call for very different
// gains. Estimate once on the original preview, then reuse it for exports.
// Leave low-key night scenes and isolated points of light to the night meter.
float trim(const float* rgba, size_t count, float ev, int version) {
    if (!rgba || !count || ev<=0.f) return 0.f;
    const size_t step=std::max<size_t>(count/120000,1);
    std::vector<float> y;
    y.reserve(1+count/step);
    size_t lit=0;
    for (size_t i=0;i<count;i+=step) {
        float sample=luminance(rgba+4*i, version);
        y.push_back(sample);
        if (sample>.16f) ++lit;
    }
    float day=std::clamp((float(lit)/float(y.size())-.01f)/.04f,0.f,1.f);
    if (day<=0.f) return 0.f;
    auto pos=y.begin()+size_t(.99*(y.size()-1));
    std::nth_element(y.begin(),pos,y.end());
    float limit=std::max(0.f,std::log2(.90f/std::max(*pos,1.e-4f)));
    return std::clamp(ev-limit,0.f,2.25f)*day*day*(3.f-2.f*day);
}

// Only attenuate the automatic positive gain above metered middle gray.
// Common RGB scaling keeps chromaticity intact. In stops, smoothstep has a
// maximum slope of 1.5, so 1 - 1.5*t/(2 + .875*t) stays positive up to t=2.25.
static void protect(float* rgba,size_t count,float ev,float stops,int version) {
    if (stops<=0.f) return;
    const float span=2.f+.875f*stops;
    const float lo=.18f*std::exp2(-ev), hi=lo*std::exp2(span);
    const float inverseSpan=1.f/span;
    float maxTrim=std::exp2(-stops);
    for (size_t i=0;i<count;++i) {
        float* p=rgba+4*i;
        float y=luminance(p, version);
        if (y<=lo) continue;
        float gain=maxTrim;
        if (y<hi) {
            float u=std::log2(y/lo)*inverseSpan;
            gain=std::exp2(-stops*u*u*(3.f-2.f*u));
        }
        p[0]*=gain; p[1]*=gain; p[2]*=gain;
    }
}

// Multi-mode linear RAW highlight recovery:
//   mode 0 = Default physical highlight protection (existing behavior when balanceDaylight)
//   mode 1 = Soft shoulder roll-off + gentle highlight chroma desaturation
//   mode 2 = Deep recovery: partial-channel ratio reconstruction + extended highlight shoulder
//   mode 3 = Raw clip (bypass automatic highlight trim)
void recover_highlights(float* rgba, size_t count, float ev, float stops, bool balanceDaylight, int mode, int version) {
    if (!rgba || !count || mode == 3) return;
    if (mode == 0) {
        if (balanceDaylight) protect(rgba, count, ev, stops, version);
        return;
    }
    const bool deep = (mode == 2);
    // First apply base daylight trim if requested, boosted slightly for deep recovery
    const float effectiveStops = balanceDaylight ? stops : (deep ? std::max(stops, 0.85f) : std::max(stops, 0.45f));
    if (effectiveStops > 0.f) protect(rgba, count, ev, effectiveStops, version);

    // Compute scene-referred highlight shoulder threshold relative to metered middle gray
    const float mid = 0.18f * std::exp2(-ev);
    const float shoulderLo = mid * (deep ? 2.2f : 3.0f);   // ~+1.1 to +1.6 EV above middle gray
    const float clipEst    = mid * (deep ? 4.2f : 5.2f);   // near sensor white
    const float rollK      = deep ? 0.68f : 0.38f;
    const float desatAmt   = deep ? 0.42f : 0.22f;

    for (size_t i = 0; i < count; ++i) {
        float* p = rgba + 4 * i;
        float r = p[0], g = p[1], b = p[2];
        float maxC = std::max({r, g, b});
        if (maxC <= shoulderLo) continue;

        float minC = std::max(0.f, std::min({r, g, b}));
        float y = luminance(p, version);

        // In deep mode, detect partial-channel clipping (high channel divergence near clipEst)
        // and reconstruct clipped highlights smoothly toward luminance-consistent neutral rolloff
        if (deep && maxC > clipEst * 0.85f && maxC > minC * 1.15f) {
            float clipT = std::clamp((maxC - clipEst * 0.85f) / std::max(clipEst * 0.65f, 1e-4f), 0.f, 1.f);
            float s = clipT * clipT * (3.f - 2.f * clipT);
            // Pull extreme clipped spikes down toward luminance without raising pixel brightness
            float target = std::min(y, 0.5f * (minC + maxC));
            r = r + (target - r) * (0.48f * s);
            g = g + (target - g) * (0.48f * s);
            b = b + (target - b) * (0.48f * s);
            const float adjusted[3] = {r, g, b};
            y = luminance(adjusted, version);
        }

        // Smooth asymptotic shoulder compression above shoulderLo
        float excess = std::max(0.f, y - shoulderLo);
        if (excess > 0.f) {
            float compressedY = shoulderLo + excess / (1.f + rollK * (excess / std::max(shoulderLo, 1e-4f)));
            float scale = compressedY / std::max(y, 1e-5f);
            r *= scale; g *= scale; b *= scale;

            // Gentle film-like highlight chroma roll-off avoids artificial magenta/cyan highlight rims
            float t = std::clamp(excess / std::max(shoulderLo * 2.5f, 1e-4f), 0.f, 1.f);
            float d = desatAmt * t * t * (3.f - 2.f * t);
            r = r + (compressedY - r) * d;
            g = g + (compressedY - g) * d;
            b = b + (compressedY - b) * d;
        }
        p[0] = r; p[1] = g; p[2] = b;
    }
}
}
