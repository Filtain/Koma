#include "koma_catalog.hpp"
#include "koma_auto_grade.hpp"
#include <cmath>
#include <cstdio>
#include <limits>
#include <set>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "Failed at %d: %s\n", __LINE__, #expr); return 1; } } while (0)

int main() {
    using namespace koma::recipes;
    using namespace KomaReferenceMatch;
    using namespace KomaAutoGrade;
    std::set<std::string> profiles;
    CHECK(find_stock(defaultRecipe));
    for (const auto& stock : stocks) {
        const auto* id = stock.signature.recipeId;
        CHECK(profiles.insert(id).second && find_stock(id) == &stock);
        CHECK(tuning_for(id).valid());
        for (const auto key : {stock.calibration, stock.autoGradeCalibration}) {
            const auto profile = profile_for(id, key, 9);
            CHECK(profile_for(id, key, 5) == id && stock_for(profile) == id);
            CHECK((profile == id) == (std::string(key) == "original"));
        }
    }
    for (const auto& v : variants) {
        CHECK(profiles.insert(std::string(v.profile)).second);
        CHECK(profile_for(v.stock, v.calibration, 6) == v.profile);
        CHECK(stock_for(v.profile) == v.stock && tuning_for(v.profile).valid());
    }
    CHECK(profiles.size() == 48 && all_stock_signatures().size() == 35);
    for (const auto id : {"gold200_vintage", "portra400_documentary", "ektar100_vivid", "pro400h_airy"}) {
        const auto* stock = find_stock(id);
        const auto legacy = std::string(id) + "_statusm1";
        CHECK(stock && profile_for(id, stock->calibration, 9) == "ks04_" + legacy);
        CHECK(profile_for(id, "statusM1", 9) == legacy);
        const bool fuji = std::string_view(id) == "pro400h_airy";
        CHECK(profile_for(id, stock->autoGradeCalibration, 9) ==
              (fuji ? "ks04_pro400h_airy_statusm2" : "ks04_" + legacy));
    }
    CHECK(profile_for("pro400h_airy", "rms2", 9) == "pro400h_airy_statusm2");
    CHECK(stock_for("unknown_statusm1") == "unknown_statusm1");
    auto invalid = RenderTuning{};
    invalid.whiteStart[2] = 5;
    CHECK(!invalid.valid());
    for (const auto& t : all_intents()) {
        CHECK(find_stock(t.nightRecipeId) && find_stock(t.defaultRecipeId) && find_stock(t.portraitRecipeId));
    }

    const unsigned char gray[] = {128,128,128,255, 64,64,64,255};
    const unsigned char color[] = {255,0,0,255, 0,255,0,255, 0,0,255,255, 128,64,32,255};
    const auto mono = analyze_rgba8(gray, 2, 1);
    const auto src = analyze_rgba8(color, 2, 2, true);
    CHECK(mono.valid && mono.isBW && !src.isBW && src.valid && src.isWideGamut);
    CHECK(src.swatches.size() == 5 && src.outOfSrgbPct >= 75 && src.chClipHigh[2] == 25);
    CHECK(perceptual_loss(src, src) == 0 && perceptual_loss(mono, src) > 0);
    CHECK(rank_all_stocks(mono).front()->isBW && !rank_all_stocks(src).front()->isBW);
    CHECK(!analyze_rgba8(nullptr, 2, 2).valid);
    const float extreme[] = {1.2f,-.01f,.05f,1, std::numeric_limits<float>::quiet_NaN(),0,0,1};
    auto seen = analyze_float_rgba(extreme, 2, 1, true);
    enrich_wide_gamut_from_ext_p3(extreme, 2, 1, seen);
    CHECK(seen.valid && seen.outOfP3Pct == 100 && std::isfinite(seen.p50));

    int calls = 0;
    const auto result = optimize(src, "silver_bw", "", [&](const GradeState& state, const std::string& id) {
        if (!state.isBW || !find_stock(id) || state.saturation != 0) return ImageStats{};
        ++calls;
        return calls == 1 ? src : mono;
    });
    CHECK(result.stats.valid && result.trials.size() == 3 && calls == 3);
    for (const auto& t : result.trials) CHECK(result.finalLoss <= t.loss);
    CHECK(optimize(src, "natural", "", [](const auto&, const auto&){ return ImageStats{}; }).trials.empty());
    std::puts("PASS portable recipe selection, tuning, image analysis, ranking and automatic grading");
}
