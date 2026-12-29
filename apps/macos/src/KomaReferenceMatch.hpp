#pragma once
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>
#include <functional>
#include "../../../core/grading/koma_reference.hpp"

namespace KomaReferenceMatch {
ImageStats analyze_image_data(NSData* data, NSData* __autoreleasing* outThumbJpeg = nullptr);
ImageStats analyze_image_url(NSURL* url, NSData* __autoreleasing* outThumbJpeg = nullptr);
double rd3(double v);
NSDictionary* build_proposals(const ImageStats& ref, const ImageStats& src, NSString* refThumbDataUrl);
NSDictionary* refine_proposals_closed_loop(
    NSDictionary* baseResult,
    const ImageStats& ref,
    const std::function<ImageStats(NSDictionary* edit)>& renderTrial,
    int maxRounds = 3
);
NSDictionary* delta_dict(const ImageStats& cur, const ImageStats& base);
NSDictionary* cull_score_dict(const ImageStats& st, double shadowClipPct, double highlightClipPct);
NSDictionary* diagnostics_dict(const ImageStats& st, const uint32_t* luma256 = nullptr, uint32_t totalPixels = 0);
NSDictionary* build_agent_match(
    const ImageStats& ref,
    const ImageStats& src,
    const std::function<ImageStats(NSDictionary* edit)>& renderTrial = nullptr
);
} // namespace KomaReferenceMatch
