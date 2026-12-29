#pragma once
#import "KomaReferenceMatch.hpp"

namespace KomaAutoGrade {
using TrialFn = std::function<KomaReferenceMatch::ImageStats(NSDictionary* candidateEdit)>;

NSDictionary* run_closed_loop_auto_grade(
    const KomaReferenceMatch::ImageStats& baselineStats,
    NSString* intentName,
    NSString* explicitRecipeId,
    const TrialFn& renderTrial
);
} // namespace KomaAutoGrade
