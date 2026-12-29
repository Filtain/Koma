#import "KomaReferenceMatch.hpp"
#include "chromafilm_metal.h"
#include "../../../core/recipes/koma_catalog.hpp"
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
static NSArray<NSString*>* palette(const ImageStats& stats) {
    NSMutableArray* colors = [NSMutableArray arrayWithCapacity:stats.swatches.size()];
    for (const auto& hex : stats.swatches) [colors addObject:@(hex.c_str())];
    return colors;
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

ImageStats analyze_image_data(NSData* data, NSData* __autoreleasing* outThumbJpeg) {
    if (!data.length) return {};
    CGImageSourceRef src = CGImageSourceCreateWithData((__bridge CFDataRef)data, nullptr);
    if (!src) return {};
    ImageStats st = analyze_image_source(src, outThumbJpeg);
    CFRelease(src);
    return st;
}

// Stream thumbnail straight from disk URL without loading 100MB RAW files into RAM.
ImageStats analyze_image_url(NSURL* url, NSData* __autoreleasing* outThumbJpeg) {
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

double rd3(double v) { return std::round(v * 1000.0) / 1000.0; }
static inline double rd4(double v) { return std::round(v * 10000.0) / 10000.0; }

// Build 3 distinct editable Look candidates across ALL 35 physical film stocks
NSDictionary* build_proposals(const ImageStats& ref, const ImageStats& src, NSString* refThumbDataUrl) {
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
    float mistAmt = (ref.brightFrac > 0.04f || ref.p02 > 0.055f || koma::recipes::tuning_for(primaryStock.UTF8String ?: "").compactHalation)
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
            @"renderVersion": @(CF_RENDER_VERSION),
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
            @"renderVersion": @(CF_RENDER_VERSION),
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
            @"renderVersion": @(CF_RENDER_VERSION),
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
        @"swatches": palette(ref),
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
NSDictionary* refine_proposals_closed_loop(
    NSDictionary* baseResult,
    const ImageStats& ref,
    const std::function<ImageStats(NSDictionary* edit)>& renderTrial,
    int maxRounds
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
NSDictionary* delta_dict(const ImageStats& cur, const ImageStats& base) {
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
NSDictionary* cull_score_dict(const ImageStats& st, double shadowClipPct, double highlightClipPct) {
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
NSDictionary* diagnostics_dict(const ImageStats& st, const uint32_t* luma256, uint32_t totalPixels) {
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
        @"swatches": palette(st),
    } mutableCopy];
    if (hist16.count == 16) d[@"histogram16"] = hist16;
    return d;
}

// Strip internal UI fields from build_proposals so each proposal["edit"] validates directly
// against KomaAgent's strict edit schema (both headless koma_preview and koma_editor_apply).
NSDictionary* build_agent_match(
    const ImageStats& ref,
    const ImageStats& src,
    const std::function<ImageStats(NSDictionary* edit)>& renderTrial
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
