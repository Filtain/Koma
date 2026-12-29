#pragma once
#include "koma_reference.hpp"
#include <algorithm>
#include <array>
#include <map>
#include <functional>
#include <string_view>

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
};

struct Controls {
    std::map<std::string,double> grading;
    std::map<std::string,std::array<double,3>> wheels;
    double exposure,halation;
    bool setHalation;
};
Controls controls(const GradeState& state);

struct Trial {
    float loss, score, p50, contrast;
};

struct Result {
    IntentTarget target{};
    std::string recipeId, stockName;
    float initialLoss = 0, finalLoss = 0;
    GradeState edit;
    KomaReferenceMatch::ImageStats stats;
    std::vector<Trial> trials;
};

using RenderTrial = std::function<KomaReferenceMatch::ImageStats(const GradeState&, const std::string&)>;
const std::vector<IntentTarget>& all_intents();
float intent_loss(const KomaReferenceMatch::ImageStats& stats, const IntentTarget& target);
float loss_to_quality_score(float loss);
// A host supplies rendered measurements. An invalid trial stops further attempts.
Result optimize(const KomaReferenceMatch::ImageStats& baselineStats, std::string_view intentName,
                std::string_view explicitRecipeId, const RenderTrial& renderTrial);

} // namespace KomaAutoGrade
