#import "KomaAutoGrade.hpp"
#include "koma_auto_grade.hpp"
#include <cmath>

namespace KomaAutoGrade {

static inline double rd3(double v) { return std::round(v * 1000.0) / 1000.0; }

struct NativeGrade : GradeState {
    NSDictionary* toEdit(NSString* recipeId) const {
        auto values=controls(*this);
        NSMutableDictionary* g=[@{@"enabled":@YES} mutableCopy];
        for (const auto& [key,number]:values.grading) g[@(key.c_str())]=@(number);
        for (const auto& [key,w]:values.wheels) g[@(key.c_str())]=@[@(w[0]),@(w[1]),@(w[2])];
        NSMutableDictionary* edit=[@{@"recipeId":recipeId,@"userExposureEv":@(values.exposure),@"grading":g} mutableCopy];
        if (values.setHalation) edit[@"halationAmount"]=@(values.halation);
        return edit;
    }
};

NSDictionary* run_closed_loop_auto_grade(
    const KomaReferenceMatch::ImageStats& baselineStats,
    NSString* intentName,
    NSString* explicitRecipeId,
    const TrialFn& renderTrial
) {
    if (!baselineStats.valid || !renderTrial) return nil;
    const auto result = optimize(baselineStats, intentName.UTF8String ?: "", explicitRecipeId.UTF8String ?: "",
        [&](const GradeState& state, const std::string& id) {
            return renderTrial(NativeGrade{state}.toEdit(@(id.c_str())));
        });
    if (result.trials.empty()) return nil;
    const auto& tgt = result.target;
    NSString* recipeId = @(result.recipeId.c_str());
    NSString* stockName = @(result.stockName.c_str());
    NSDictionary* bestEdit = NativeGrade{result.edit}.toEdit(recipeId);
    const auto& bestStats = result.stats;
    const float initialLoss = result.initialLoss, finalLoss = result.finalLoss;
    const float initialScore = loss_to_quality_score(initialLoss), finalScore = loss_to_quality_score(finalLoss);
    NSMutableArray* trace = [NSMutableArray array];
    int iterations = 0;
    for (const auto& trial : result.trials) {
        [trace addObject:@{@"round":@(++iterations), @"loss":@(rd3(trial.loss)), @"score":@(trial.score),
                           @"p50":@(rd3(trial.p50)), @"contrast":@(rd3(trial.contrast))}];
    }
    NSDictionary* beforeDiag = KomaReferenceMatch::diagnostics_dict(baselineStats);
    NSArray* initialAnomalies = [beforeDiag[@"anomalies"] isKindOfClass:[NSArray class]] ? beforeDiag[@"anomalies"] : @[];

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
