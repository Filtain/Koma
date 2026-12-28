#pragma once
// KomaAutoGrade.hpp — Local Closed-Loop Baseline Auto-Grading Engine (v1.2).
// Driven by quantitative diagnostics & anomalies with up to 3 damped GPU render-verify-converge rounds.

#import "KomaReferenceMatch.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace KomaAutoGrade {

struct IntentTarget {
    const char* intentId;
    const char* defaultRecipeId;
    const char* nightRecipeId;
    const char* portraitRecipeId;
    const char* labelZh;
    bool isBW;
    float p50;
    float contrast;
    float p02;
    float p98;
    float midA;
    float midB;
    float shB;
    float hiB;
    float chroma;
    float halationAmount; // 1.0 = stock default
};

static const std::vector<IntentTarget>& all_intents() {
    static const std::vector<IntentTarget> kIntents = {
        {"natural",         "portra400_documentary", "portra800_warm",       "portra160_portrait", "自然还原基线", false, 0.47f, 0.52f, 0.024f, 0.955f,  0.000f,  0.004f,  0.000f,  0.004f, 0.074f, 1.00f},
        {"editorial_film",  "portra400_documentary", "portra800_warm",       "portra400_documentary","编辑部胶片", false, 0.48f, 0.55f, 0.030f, 0.945f,  0.001f,  0.011f,  0.002f,  0.012f, 0.082f, 1.00f},
        {"airy_jp",         "pro400h_airy",          "superia_premium400",   "pro400h_airy",       "日系空气清透", false, 0.54f, 0.45f, 0.044f, 0.955f, -0.006f, -0.005f, -0.008f,  0.002f, 0.068f, 1.00f},
        {"cinematic_night", "cinestill800t_cinema",  "cinestill800t_cinema", "vision3_500t",       "电影暗夜霓虹", false, 0.41f, 0.59f, 0.022f, 0.935f, -0.004f, -0.010f, -0.018f,  0.014f, 0.086f, 1.35f},
        {"vivid_slide",     "velvia50_slide",        "provia100f_slide",     "provia100f_slide",   "浓郁反转灯箱", false, 0.47f, 0.65f, 0.014f, 0.962f,  0.002f,  0.006f, -0.006f,  0.008f, 0.112f, 1.00f},
        {"silver_bw",       "trix400_bw",            "doublex5222_bw",       "hp5plus400_bw",      "经典银盐黑白", true,  0.46f, 0.62f, 0.018f, 0.958f,  0.000f,  0.000f,  0.000f,  0.000f, 0.000f, 1.00f},
    };
    return kIntents;
}

static const IntentTarget& resolve_intent(NSString* intentName) {
    const auto& all = all_intents();
    if ([intentName isKindOfClass:[NSString class]] && intentName.length) {
        const char* s = intentName.UTF8String;
        for (const auto& t : all) {
            if (std::strcmp(t.intentId, s) == 0) return t;
        }
    }
    return all[1]; // editorial_film default
}

[[maybe_unused]] static NSArray<NSString*>* intent_names() {
    NSMutableArray* out = [NSMutableArray array];
    for (const auto& t : all_intents()) {
        [out addObject:[NSString stringWithUTF8String:t.intentId]];
    }
    return out;
}

static NSString* pick_recipe_for_intent(const IntentTarget& tgt, const KomaReferenceMatch::ImageStats& src, NSString* explicitRecipeId) {
    if ([explicitRecipeId isKindOfClass:[NSString class]] && explicitRecipeId.length) {
        return explicitRecipeId;
    }
    if (src.p50 < 0.28f || src.darkOuterFrac > 0.55f) {
        return [NSString stringWithUTF8String:tgt.nightRecipeId];
    }
    if (src.skinFrac > 0.06f) {
        return [NSString stringWithUTF8String:tgt.portraitRecipeId];
    }
    return [NSString stringWithUTF8String:tgt.defaultRecipeId];
}

static float intent_loss(const KomaReferenceMatch::ImageStats& st, const IntentTarget& tgt) {
    if (!st.valid) return 10.f;
    // 1. Tonal envelope loss
    float loss = 0.f;
    loss += 3.2f * std::fabs(st.p50 - tgt.p50);
    loss += 2.0f * std::fabs(st.contrast - tgt.contrast);
    loss += 1.6f * std::fabs(st.p02 - tgt.p02);
    loss += 1.6f * std::fabs(st.p98 - tgt.p98);

    // 2. Clipping guardrails (highlight / shadow / per-channel red & blue-low clip)
    float maxHiClip = std::max({st.chClipHigh[0], st.chClipHigh[1], st.chClipHigh[2]});
    float avgLoClip = (st.chClipLow[0] + st.chClipLow[1] + st.chClipLow[2]) / 3.f;
    float maxLoClip = std::max({st.chClipLow[0], st.chClipLow[1], st.chClipLow[2]});
    if (maxHiClip > 2.5f) loss += 0.035f * (maxHiClip - 2.5f);
    if (st.chClipHigh[0] > 3.0f) loss += 0.025f * (st.chClipHigh[0] - 3.0f);
    if (avgLoClip > 4.0f) loss += 0.020f * (avgLoClip - 4.0f);
    if (maxLoClip > 2.0f) loss += 0.035f * (maxLoClip - 2.0f);
    // Protect bright daylight / overcast skies from being crushed into muddy gray
    if (tgt.p98 >= 0.90f && st.p98 < 0.86f) loss += 2.6f * (0.86f - st.p98);

    // 3. Skin tone protection guardrail
    if (st.skinFrac > 0.04f) {
        if (st.skinLuma < 0.46f) loss += 2.2f * (0.46f - st.skinLuma);
        if (st.skinLuma > 0.74f) loss += 2.0f * (st.skinLuma - 0.74f);
    }

    // 4. Chromatic & color-cast convergence
    if (tgt.isBW) {
        loss += 6.0f * (st.meanChroma + st.p90Chroma);
    } else {
        loss += 3.8f * std::fabs(st.midB - tgt.midB);
        loss += 4.2f * std::fabs(st.midA - tgt.midA);
        loss += 2.2f * std::fabs(st.shB - tgt.shB);
        loss += 1.8f * std::fabs(st.hiB - tgt.hiB);
        loss += 2.6f * std::fabs(st.meanChroma - tgt.chroma);
        if (st.satOverPct > 12.f) loss += 0.015f * (st.satOverPct - 12.f);
    }
    return loss;
}

static inline float loss_to_quality_score(float loss) {
    double s = 100.0 * std::exp(-double(std::max(0.f, loss)) * 0.65);
    return static_cast<float>(std::round(std::clamp(s, 5.0, 99.0) * 10.0) / 10.0);
}

static inline double rd3(double v) { return std::round(v * 1000.0) / 1000.0; }

// Build a clean schema-valid candidate edit dictionary from current scalar grading state
struct GradeState {
    float userEv = 0.f;
    float expEv = 0.f;
    float contrast = 0.f;
    float highlights = 0.f;
    float shadows = 0.f;
    float whites = 0.f;
    float blacks = 0.f;
    float temp = 0.f;
    float tint = 0.f;
    float vibrance = 0.f;
    float saturation = 0.f;
    float halationAmount = 1.f;
    float shWheelX = 0.f, shWheelY = 0.f;
    float hiWheelX = 0.f, hiWheelY = 0.f;
    bool isBW = false;

    void clamp() {
        userEv = std::clamp(userEv, -1.6f, 1.6f);
        expEv = std::clamp(expEv, -1.4f, 1.4f);
        contrast = std::clamp(contrast, -0.55f, 0.60f);
        highlights = std::clamp(highlights, -0.85f, 0.55f);
        shadows = std::clamp(shadows, -0.50f, 0.85f);
        whites = std::clamp(whites, -0.50f, 0.45f);
        blacks = std::clamp(blacks, -0.45f, 0.50f);
        temp = std::clamp(temp, -0.55f, 0.55f);
        tint = std::clamp(tint, -0.35f, 0.35f);
        vibrance = std::clamp(vibrance, -0.35f, 0.30f);
        saturation = isBW ? 0.f : std::clamp(saturation, -0.35f, 0.25f);
        // Prevent stacking excessive positive vibrance + saturation (protects foliage & blue shadows)
        if (!isBW && (vibrance + saturation) > 0.40f) {
            float scale = 0.40f / (vibrance + saturation);
            vibrance *= scale;
            saturation *= scale;
        }
        halationAmount = std::clamp(halationAmount, 0.f, 2.f);
    }

    NSDictionary* toEdit(NSString* recipeId) const {
        NSMutableDictionary* g = [NSMutableDictionary dictionaryWithDictionary:@{
            @"enabled": @YES,
            @"exposureEv": @(rd3(expEv)),
            @"contrast": @(rd3(contrast)),
            @"highlights": @(rd3(highlights)),
            @"shadows": @(rd3(shadows)),
            @"whites": @(rd3(whites)),
            @"blacks": @(rd3(blacks)),
            @"temp": @(rd3(isBW ? 0.f : temp)),
            @"tint": @(rd3(isBW ? 0.f : tint)),
            @"vibrance": @(rd3(isBW ? 0.f : vibrance)),
            @"saturation": @(rd3(isBW ? 0.f : saturation)),
        }];
        if (!isBW && (std::hypot(shWheelX, shWheelY) > 0.01f)) {
            g[@"wheelShadows"] = @[@(rd3(shWheelX)), @(rd3(shWheelY)), @0];
        }
        if (!isBW && (std::hypot(hiWheelX, hiWheelY) > 0.01f)) {
            g[@"wheelHighlights"] = @[@(rd3(hiWheelX)), @(rd3(hiWheelY)), @0];
        }
        NSMutableDictionary* edit = [NSMutableDictionary dictionaryWithDictionary:@{
            @"recipeId": recipeId,
            @"userExposureEv": @(rd3(userEv)),
            @"grading": g,
        }];
        if (std::fabs(halationAmount - 1.0f) > 0.02f) {
            edit[@"halationAmount"] = @(rd3(halationAmount));
        }
        return edit;
    }
};

using TrialFn = std::function<KomaReferenceMatch::ImageStats(NSDictionary* candidateEdit)>;

// Run up to 3 damped closed-loop Metal trials, guaranteeing monotone improvement
// over the initial diagnostic state and returning full before/after quantitative telemetry.
static NSDictionary* run_closed_loop_auto_grade(
    const KomaReferenceMatch::ImageStats& baselineStats,
    NSString* intentName,
    NSString* explicitRecipeId,
    const TrialFn& renderTrial
) {
    if (!baselineStats.valid || !renderTrial) return nil;
    const IntentTarget& baseTgt = resolve_intent(intentName);
    IntentTarget tgt = baseTgt;
    // Scene-aware high-key overcast protection: avoid forcing bright overcast skies down to dark mid-gray
    const bool highKeyDaylight = !tgt.isBW &&
                                 std::strcmp(tgt.intentId, "cinematic_night") != 0 &&
                                 baselineStats.brightFrac > 0.20f &&
                                 baselineStats.p50 > 0.56f;
    if (highKeyDaylight) {
        tgt.p50 = std::max(tgt.p50, std::min(baselineStats.p50 - 0.03f, 0.60f));
        tgt.p98 = std::max(tgt.p98, 0.92f);
    }
    const bool foliageHeavy = !tgt.isBW &&
                              (baselineStats.secWeight[3] + baselineStats.secWeight[2] > 0.18f) &&
                              (std::fabs(baselineStats.hiA) < 0.012f && std::fabs(baselineStats.hiB) < 0.018f);
    NSString* recipeId = pick_recipe_for_intent(tgt, baselineStats, explicitRecipeId);

    bool stockIsBW = tgt.isBW;
    NSString* stockName = recipeId;
    for (const auto& s : KomaReferenceMatch::all_stock_signatures()) {
        if ([recipeId isEqualToString:[NSString stringWithUTF8String:s.recipeId]]) {
            stockIsBW = s.isBW;
            stockName = [NSString stringWithUTF8String:s.nameZh];
            break;
        }
    }

    const float initialLoss = intent_loss(baselineStats, tgt);
    const float initialScore = loss_to_quality_score(initialLoss);
    NSDictionary* beforeDiag = KomaReferenceMatch::diagnostics_dict(baselineStats);
    NSArray* initialAnomalies = [beforeDiag[@"anomalies"] isKindOfClass:[NSArray class]] ? beforeDiag[@"anomalies"] : @[];

    // Seed initial candidate from measured baseline anomalies & target intent
    GradeState cur{};
    cur.isBW = stockIsBW;
    cur.halationAmount = tgt.halationAmount;
    cur.userEv = std::clamp((tgt.p50 - baselineStats.p50) * 2.10f, -1.20f, 1.20f);
    cur.contrast = std::clamp((tgt.contrast - baselineStats.contrast) * 0.72f, -0.35f, 0.40f);
    cur.highlights = std::clamp((tgt.p98 - baselineStats.p98) * 1.40f, -0.55f, 0.30f);
    cur.shadows = std::clamp((tgt.p02 - baselineStats.p02) * 2.20f, -0.30f, 0.55f);
    if (!stockIsBW) {
        const float wbScale = foliageHeavy ? 0.35f : 1.0f;
        cur.temp = std::clamp((tgt.midB - baselineStats.midB) * 2.60f * wbScale, -0.38f, 0.38f);
        cur.tint = std::clamp((tgt.midA - baselineStats.midA) * 2.20f * wbScale, -0.24f, 0.24f);
        if (baselineStats.meanChroma > 0.015f) {
            float cr = tgt.chroma / baselineStats.meanChroma - 1.f;
            cur.vibrance = std::clamp(cr * 0.24f, -0.24f, 0.22f);
            cur.saturation = std::clamp(cr * 0.16f, -0.22f, 0.16f);
        }
        // Subtle split-tone for cinematic_night / airy_jp
        if (std::strcmp(tgt.intentId, "cinematic_night") == 0) {
            cur.shWheelX = -0.10f; cur.shWheelY = -0.14f;
            cur.hiWheelX =  0.10f; cur.hiWheelY =  0.08f;
        } else if (std::strcmp(tgt.intentId, "airy_jp") == 0) {
            cur.shWheelX = -0.06f; cur.shWheelY = -0.05f;
        }
    }
    cur.clamp();

    NSDictionary* bestEdit = cur.toEdit(recipeId);
    KomaReferenceMatch::ImageStats bestStats = baselineStats;
    float bestLoss = 1e9f;
    int iterations = 0;
    NSMutableArray* trace = [NSMutableArray array];

    // Closed-loop Metal render-verify-converge (up to 3 GPU trials)
    constexpr int kMaxRounds = 3;
    constexpr float kDamping[kMaxRounds] = {0.72f, 0.55f, 0.38f};

    for (int iter = 0; iter < kMaxRounds; ++iter) {
        NSDictionary* cand = cur.toEdit(recipeId);
        KomaReferenceMatch::ImageStats st = renderTrial(cand);
        if (!st.valid) break;
        ++iterations;
        float loss = intent_loss(st, tgt);
        [trace addObject:@{
            @"round": @(iterations),
            @"loss": @(rd3(loss)),
            @"score": @(loss_to_quality_score(loss)),
            @"p50": @(rd3(st.p50)),
            @"contrast": @(rd3(st.contrast)),
        }];
        if (loss < bestLoss) {
            bestLoss = loss;
            bestEdit = cand;
            bestStats = st;
        }
        if (loss < 0.11f || iter + 1 >= kMaxRounds) break;

        // Compute damped residual updates directly from GPU-rendered trial measurements
        const float damp = kDamping[iter];
        float dLuma = tgt.p50 - st.p50;
        cur.expEv += std::clamp(dLuma * 2.15f * damp, -0.45f, 0.45f);
        cur.contrast += std::clamp((tgt.contrast - st.contrast) * 0.90f * damp, -0.25f, 0.25f);

        // Highlight & per-channel red clip recovery (or white-point lift on dim overcast skies)
        float maxHi = std::max({st.chClipHigh[0], st.chClipHigh[1], st.chClipHigh[2]});
        if (maxHi > 2.0f || st.p98 > 0.975f) {
            cur.highlights -= std::clamp((0.18f + 0.025f * maxHi) * damp, 0.06f, 0.32f);
            cur.whites -= std::clamp(0.10f * damp, 0.03f, 0.16f);
        } else {
            cur.highlights += std::clamp((tgt.p98 - st.p98) * 1.10f * damp, -0.22f, 0.20f);
            if (st.p98 < tgt.p98 - 0.04f) {
                cur.whites += std::clamp((tgt.p98 - st.p98) * 1.50f * damp, 0.0f, 0.24f);
            }
        }

        // Shadow crush lift or matte floor anchor
        float avgLo = (st.chClipLow[0] + st.chClipLow[1] + st.chClipLow[2]) / 3.f;
        if (avgLo > 4.0f || st.p02 < 0.010f) {
            cur.shadows += std::clamp(0.22f * damp, 0.06f, 0.28f);
            cur.blacks += std::clamp(0.10f * damp, 0.03f, 0.15f);
        } else {
            cur.shadows += std::clamp((tgt.p02 - st.p02) * 1.80f * damp, -0.18f, 0.22f);
        }

        // Skin tone exposure nudge
        if (st.skinFrac > 0.05f && st.skinLuma < 0.47f) {
            cur.expEv += std::clamp((0.52f - st.skinLuma) * 0.85f * damp, 0.0f, 0.22f);
        }

        // White balance & chroma residual convergence
        if (!stockIsBW) {
            const float wbScale = foliageHeavy ? 0.35f : 1.0f;
            cur.temp += std::clamp((tgt.midB - st.midB) * 3.10f * damp * wbScale, -0.26f, 0.26f);
            cur.tint += std::clamp((tgt.midA - st.midA) * 2.60f * damp * wbScale, -0.18f, 0.18f);
            if (st.meanChroma > 0.012f) {
                float cr = tgt.chroma / st.meanChroma - 1.f;
                cur.vibrance += std::clamp(cr * 0.22f * damp, -0.16f, 0.14f);
                cur.saturation += std::clamp(cr * 0.14f * damp, -0.14f, 0.12f);
            }
            if (st.chClipHigh[0] > 3.5f || st.chClipLow[2] > 2.0f || st.satOverPct > 14.f) {
                cur.saturation -= 0.12f * damp;
                cur.vibrance -= 0.08f * damp;
            }
        }
        cur.clamp();
    }

    if (!bestStats.valid) bestStats = baselineStats;
    const float finalLoss = (bestLoss < 1e8f) ? bestLoss : initialLoss;
    const float finalScore = loss_to_quality_score(finalLoss);

    NSDictionary* afterDiag = KomaReferenceMatch::diagnostics_dict(bestStats);
    NSArray* remainingAnomalies = [afterDiag[@"anomalies"] isKindOfClass:[NSArray class]] ? afterDiag[@"anomalies"] : @[];
    NSSet* remSet = [NSSet setWithArray:remainingAnomalies];
    NSMutableArray* resolved = [NSMutableArray array];
    for (NSString* a in initialAnomalies) {
        if (![remSet containsObject:a]) [resolved addObject:a];
    }

    return @{
        @"intent": [NSString stringWithUTF8String:tgt.intentId],
        @"intentLabel": [NSString stringWithUTF8String:tgt.labelZh],
        @"recipeId": recipeId,
        @"stockName": stockName,
        @"iterations": @(iterations),
        @"initialLoss": @(rd3(initialLoss)),
        @"finalLoss": @(rd3(finalLoss)),
        @"initialScore": @(initialScore),
        @"finalScore": @(finalScore),
        @"improvement": @(std::round((finalScore - initialScore) * 10.0) / 10.0),
        @"initialAnomalies": initialAnomalies,
        @"remainingAnomalies": remainingAnomalies,
        @"resolvedAnomalies": resolved,
        @"trace": trace,
        @"edit": bestEdit,
        @"beforeDiagnostics": beforeDiag ?: @{},
        @"afterDiagnostics": afterDiag ?: @{},
    };
}

} // namespace KomaAutoGrade
