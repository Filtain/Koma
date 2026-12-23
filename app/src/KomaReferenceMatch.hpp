#pragma once
#import <Cocoa/Cocoa.h>
#import <ImageIO/ImageIO.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace KomaReferenceMatch {

struct ImageStats {
    bool valid = false;
    float p02 = 0.04f, p10 = 0.12f, p25 = 0.28f, p50 = 0.48f, p75 = 0.68f, p90 = 0.84f, p98 = 0.95f;
    float contrast = 0.50f;
    float shA = 0.f, shB = 0.f;
    float midA = 0.f, midB = 0.f;
    float hiA = 0.f, hiB = 0.f;
    float meanChroma = 0.06f, p90Chroma = 0.11f;
    bool isBW = false;
    bool isWideGamut = false;
    float centerLuma = 0.5f, outerLuma = 0.5f, darkOuterFrac = 0.f;
    float brightFrac = 0.f, warmGlow = 0.f;
    float skinFrac = 0.f, skinLuma = 0.58f, skinWarm = 0.f;
    NSArray<NSString*>* swatches = @[];
};

static inline float srgb_to_lin(float c) {
    c = std::clamp(c, 0.f, 1.f);
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

static inline void rgb_to_oklab(float r, float g, float b, bool isDisplayP3, float& L, float& a, float& bv, bool* outOogSrgb = nullptr) {
    float lr = srgb_to_lin(r), lg = srgb_to_lin(g), lb = srgb_to_lin(b);
    float l, m, s;
    if (isDisplayP3) {
        // Exact Display P3 (D65) -> Ottosson LMS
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
    lumas.reserve(n);
    chromas.reserve(n);

    double shA = 0, shB = 0, shW = 0;
    double midA = 0, midB = 0, midW = 0;
    double hiA = 0, hiB = 0, hiW = 0;
    double cSum = 0, cW = 0, oSum = 0, oW = 0, darkOuter = 0;
    double brightCnt = 0, warmGlowSum = 0;
    double skinCnt = 0, skinL = 0, skinW = 0;
    size_t oogCnt = 0;

    // 5 tonal buckets for representative swatches
    double swR[5]{}, swG[5]{}, swB[5]{}, swN[5]{};

    const float wyR = isDisplayP3 ? 0.22897456f : 0.2126f;
    const float wyG = isDisplayP3 ? 0.69173852f : 0.7152f;
    const float wyB = isDisplayP3 ? 0.07928692f : 0.0722f;

    for (size_t y = 0; y < h; ++y) {
        float ny = (static_cast<float>(y) + 0.5f) / static_cast<float>(h) * 2.f - 1.f;
        for (size_t x = 0; x < w; ++x) {
            float nx = (static_cast<float>(x) + 0.5f) / static_cast<float>(w) * 2.f - 1.f;
            const unsigned char* p = rgba + (y * w + x) * 4;
            float r = p[0] / 255.f, g = p[1] / 255.f, b = p[2] / 255.f;
            float luma = wyR * r + wyG * g + wyB * b;
            float L, a, bv;
            bool isOog = false;
            rgb_to_oklab(r, g, b, isDisplayP3, L, a, bv, &isOog);
            if (isOog) ++oogCnt;
            float C = std::hypot(a, bv);
            lumas.push_back(luma);
            chromas.push_back(C);

            // Measure ambient color cast on neutral-to-moderate chroma pixels (C < 0.12)
            // so vivid clothing or isolated neon signs don't dye the entire sky/skin.
            if (C < 0.12f) {
                if (L < 0.36f) { shA += a; shB += bv; shW += 1.0; }
                else if (L <= 0.70f) { midA += a; midB += bv; midW += 1.0; }
                else { hiA += a; hiB += bv; hiW += 1.0; }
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

            // Skin cluster heuristic (warm peach-orange tones)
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

    auto quant = [](std::vector<float>& v, float q) -> float {
        if (v.empty()) return 0.f;
        size_t idx = std::min(v.size() - 1, static_cast<size_t>(q * (v.size() - 1)));
        std::nth_element(v.begin(), v.begin() + idx, v.end());
        return v[idx];
    };

    st.p02 = quant(lumas, 0.02f);
    st.p10 = quant(lumas, 0.10f);
    st.p25 = quant(lumas, 0.25f);
    st.p50 = quant(lumas, 0.50f);
    st.p75 = quant(lumas, 0.75f);
    st.p90 = quant(lumas, 0.90f);
    st.p98 = quant(lumas, 0.98f);
    st.contrast = st.p90 - st.p10;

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
    st.isWideGamut = isDisplayP3 && (static_cast<double>(oogCnt) / std::max<size_t>(n, 1) > 0.002);
    st.swatches = sw;
    st.valid = true;
    return st;
}

static ImageStats analyze_image_data(NSData* data, NSData* __autoreleasing* outThumbJpeg = nullptr) {
    if (!data.length) return {};
    CGImageSourceRef src = CGImageSourceCreateWithData((__bridge CFDataRef)data, nullptr);
    if (!src) return {};
    NSDictionary* opts = @{
        (id)kCGImageSourceCreateThumbnailFromImageAlways: @YES,
        (id)kCGImageSourceCreateThumbnailWithTransform: @YES,
        (id)kCGImageSourceThumbnailMaxPixelSize: @360,
    };
    CGImageRef cg = CGImageSourceCreateThumbnailAtIndex(src, 0, (__bridge CFDictionaryRef)opts);
    CFRelease(src);
    if (!cg) return {};

    size_t w = CGImageGetWidth(cg), h = CGImageGetHeight(cg);
    std::vector<unsigned char> rgba(w * h * 4, 0);
    // Decode into Display P3 to preserve wide-gamut chroma of iPhone/camera P3 reference photos.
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

// Convert OKLab (da, db) color cast delta to Koma 3-way color wheel [dx, dy, lum]
static NSArray* oklab_delta_to_wheel(float da, float db, float lum, float gain = 2.0f, float maxMag = 0.42f) {
    // Approximate mapping from OKLab (a: green->red, b: blue->yellow) to RGB wheel angle
    // Wheel angle 0 = red, 60deg = yellow, 120deg = green, 180deg = cyan, 240deg = blue, 300deg = magenta
    float dr = da * 1.15f + db * 0.45f;
    float dg = -da * 0.72f + db * 0.62f;
    float dbv = -db * 1.15f;
    // Project (dr, dg, dbv) onto wheel basis (cos(0), cos(-2pi/3), cos(+2pi/3)) & sin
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

// Build 3 distinct editable Look candidates matched to our 6 flagship film stocks
static NSDictionary* build_proposals(const ImageStats& ref, const ImageStats& src, NSString* refThumbDataUrl) {
    if (!ref.valid || !src.valid) return nil;

    // 1. Pick primary & secondary flagship film stock from the 6 curated stocks
    NSString* primaryStock = @"portra400_documentary";
    NSString* altStock = @"gold200_vintage";
    NSString* moodTag = @"温润胶片";

    if (ref.isBW) {
        primaryStock = @"trix400_bw";
        altStock = @"trix400_bw";
        moodTag = @"银盐黑白";
    } else if (ref.p50 < 0.37f && (ref.shB < -0.010f || ref.darkOuterFrac > 0.48f)) {
        primaryStock = @"cinestill800t_cinema";
        altStock = @"portra400_documentary";
        moodTag = @"电影暗夜 / 霓虹";
    } else if (ref.p90Chroma > 0.148f && ref.contrast > 0.55f) {
        primaryStock = @"velvia50_slide";
        altStock = @"gold200_vintage";
        moodTag = @"浓郁反转";
    } else if (ref.midB < -0.008f || (ref.shA < -0.009f && ref.p50 > 0.42f)) {
        primaryStock = @"pro400h_airy";
        altStock = @"portra400_documentary";
        moodTag = @"清透青绿";
    } else if (ref.midB > 0.025f && ref.hiB > 0.012f) {
        primaryStock = @"gold200_vintage";
        altStock = @"portra400_documentary";
        moodTag = @"暖阳复古";
    } else {
        primaryStock = @"portra400_documentary";
        altStock = (ref.midB >= 0.006f) ? @"gold200_vintage" : @"pro400h_airy";
        moodTag = @"人文柔光";
    }

    // 2. Compute relative tonal & color deltas (bounded to stay natural & filmic)
    float lumaDiff = std::clamp(ref.p50 - src.p50, -0.35f, 0.35f);
    float expEv = std::clamp(lumaDiff * 2.1f, -0.75f, 0.75f);
    float contrastDiff = std::clamp((ref.contrast - src.contrast) * 0.95f, -0.35f, 0.42f);
    float hiAdj = std::clamp((ref.p90 - src.p90) * 1.15f, -0.45f, 0.38f);
    float shAdj = std::clamp((ref.p10 - src.p10) * 1.25f, -0.42f, 0.45f);
    float blackLift = std::clamp(ref.p02 - 0.025f, 0.f, 0.10f); // Matte faded blacks
    float whiteCeil = std::clamp(ref.p98, 0.88f, 1.0f);

    float dTemp = std::clamp((ref.midB - src.midB) * 2.8f, -0.28f, 0.32f);
    float dTint = std::clamp((ref.midA - src.midA) * 1.8f, -0.14f, 0.14f);
    float satRatio = src.meanChroma > 0.015f ? (ref.meanChroma / src.meanChroma - 1.f) : 0.f;
    float dSat = ref.isBW ? -1.f : std::clamp(satRatio * 0.48f, -0.30f, 0.30f);
    float dVib = ref.isBW ? 0.f : std::clamp(satRatio * 0.35f, -0.20f, 0.28f);

    // 3-way wheels capture shadow/highlight split toning without double-counting midtone tint
    NSArray* wheelSh  = ref.isBW ? @[@0, @0, @0] : oklab_delta_to_wheel(ref.shA - src.shA * 0.5f, ref.shB - src.shB * 0.5f, 0.f, 2.2f, 0.36f);
    NSArray* wheelMid = ref.isBW ? @[@0, @0, @0] : oklab_delta_to_wheel((ref.midA - src.midA) * 0.35f, (ref.midB - src.midB) * 0.35f, 0.f, 1.2f, 0.22f);
    NSArray* wheelHi  = ref.isBW ? @[@0, @0, @0] : oklab_delta_to_wheel(ref.hiA - src.hiA * 0.6f, ref.hiB - src.hiB * 0.6f, 0.f, 1.8f, 0.26f);

    // Detect flash / spotlight falloff & optical mist glow in reference
    float flashGap = (ref.centerLuma - ref.outerLuma) - std::max(0.f, (src.centerLuma - src.outerLuma) * 0.5f);
    bool hasFlashSig = (ref.centerLuma - ref.outerLuma > 0.11f && ref.darkOuterFrac > 0.35f) || flashGap > 0.14f;
    float flashAmt = hasFlashSig ? std::clamp(0.28f + flashGap * 1.4f, 0.25f, 0.72f) : 0.f;
    float mistAmt = (ref.brightFrac > 0.04f || ref.p02 > 0.055f || [primaryStock isEqual:@"cinestill800t_cinema"])
                    ? std::clamp(0.18f + ref.brightFrac * 0.9f + blackLift * 1.5f, 0.16f, 0.48f)
                    : 0.12f;
    float mistWarm = std::clamp(ref.hiB * 4.5f, -0.45f, 0.55f);

    // Build tone curve if reference has lifted matte blacks or compressed highlights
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
        @"desc": @"匹配参考图的影调反差、暗部色偏与高光色彩，保留全部可调滑杆。",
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
        @"badge": @"自然肤色",
        @"desc": @"以底片本身物理发色为主，收轻后期色偏，适合追求耐看通透的人像与日常。",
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
        },
        @"proposals": @[prop1, prop2, prop3],
    };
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

static inline double rd4(double v) { return std::round(v * 10000.0) / 10000.0; }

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
    NSMutableDictionary* d = [@{
        @"tones": @{
            @"p02": @(rd3(st.p02)), @"p10": @(rd3(st.p10)), @"p25": @(rd3(st.p25)),
            @"p50": @(rd3(st.p50)), @"p75": @(rd3(st.p75)), @"p90": @(rd3(st.p90)), @"p98": @(rd3(st.p98)),
            @"contrast": @(rd3(st.contrast)),
            @"dynamicRange": @(rd3(std::max(0.f, st.p98 - st.p02))),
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
        @"framing": @{
            @"centerLuma": @(rd3(st.centerLuma)),
            @"outerLuma": @(rd3(st.outerLuma)),
            @"darkOuterFrac": @(rd3(st.darkOuterFrac)),
            @"brightFrac": @(rd3(st.brightFrac)),
        },
        @"swatches": st.swatches ?: @[],
    } mutableCopy];
    if (hist16.count == 16) d[@"histogram16"] = hist16;
    return d;
}

// Strip internal UI fields from build_proposals so each proposal["edit"] validates directly
// against KomaAgent's strict edit schema (both headless koma_preview and koma_editor_apply).
static NSDictionary* build_agent_match(const ImageStats& ref, const ImageStats& src) {
    NSDictionary* raw = build_proposals(ref, src, nil);
    if (!raw) return nil;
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
