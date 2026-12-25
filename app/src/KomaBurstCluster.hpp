#pragma once
// KomaBurstCluster.hpp — On-Device Apple Vision Burst Similarity Clustering & Best-Pick Selector (v1.2).
// Uses offline VNGenerateImageFeaturePrintRequest + pairwise perceptual distance + technical culling scores.

#import <Cocoa/Cocoa.h>
#import <ImageIO/ImageIO.h>
#import <Vision/Vision.h>
#import "KomaReferenceMatch.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <numeric>
#include <vector>

namespace KomaBurstCluster {

struct CandidatePhoto {
    NSString* identifier = @""; // photoId (editor) or filename (headless)
    NSString* filename = @"";
    NSString* path = @"";
    BOOL isRaw = NO;
};

using FallbackJpegFn = std::function<NSData*(const CandidatePhoto& item)>;

static CGImageRef load_cluster_thumb(const CandidatePhoto& item, const FallbackJpegFn& fallbackJpeg) {
    NSURL* url = [NSURL fileURLWithPath:item.path];
    CGImageSourceRef src = CGImageSourceCreateWithURL((__bridge CFURLRef)url, nullptr);
    CGImageRef cg = nullptr;
    if (src) {
        NSDictionary* opts = @{
            (__bridge NSString*)kCGImageSourceCreateThumbnailFromImageAlways: @YES,
            (__bridge NSString*)kCGImageSourceCreateThumbnailWithTransform: @YES,
            (__bridge NSString*)kCGImageSourceThumbnailMaxPixelSize: @360,
        };
        cg = CGImageSourceCreateThumbnailAtIndex(src, 0, (__bridge CFDictionaryRef)opts);
        CFRelease(src);
    }
    if (!cg && fallbackJpeg) {
        NSData* data = fallbackJpeg(item);
        if (data.length) {
            CGImageSourceRef dsrc = CGImageSourceCreateWithData((__bridge CFDataRef)data, nullptr);
            if (dsrc) {
                cg = CGImageSourceCreateImageAtIndex(dsrc, 0, nullptr);
                CFRelease(dsrc);
            }
        }
    }
    return cg;
}

static VNFeaturePrintObservation* compute_feature_print(CGImageRef cg) {
    if (!cg) return nil;
    @autoreleasepool {
        VNGenerateImageFeaturePrintRequest* req = [[VNGenerateImageFeaturePrintRequest alloc] init];
        VNImageRequestHandler* handler = [[VNImageRequestHandler alloc] initWithCGImage:cg options:@{}];
        NSError* err = nil;
        if (![handler performRequests:@[req] error:&err]) return nil;
        VNFeaturePrintObservation* obs = req.results.firstObject;
        return [obs isKindOfClass:[VNFeaturePrintObservation class]] ? obs : nil;
    }
}

// Fallback compact perceptual descriptor distance when Vision feature print is unavailable
static float stats_fallback_distance(const KomaReferenceMatch::ImageStats& a, const KomaReferenceMatch::ImageStats& b) {
    float d = 0.f;
    d += std::fabs(a.p25 - b.p25) + std::fabs(a.p50 - b.p50) + std::fabs(a.p75 - b.p75);
    d += 4.0f * (std::hypot(a.shA - b.shA, a.shB - b.shB) +
                 std::hypot(a.midA - b.midA, a.midB - b.midB) +
                 std::hypot(a.hiA - b.hiA, a.hiB - b.hiB));
    for (int i = 0; i < 8; ++i) d += 0.35f * std::fabs(a.secWeight[i] - b.secWeight[i]);
    return d;
}

static KomaReferenceMatch::ImageStats analyze_cgimage_stats(CGImageRef cg) {
    if (!cg) return {};
    const size_t w = CGImageGetWidth(cg);
    const size_t h = CGImageGetHeight(cg);
    if (!w || !h) return {};
    std::vector<unsigned char> buf(w * h * 4);
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceDisplayP3);
    CGContextRef ctx = CGBitmapContextCreate(buf.data(), w, h, 8, w * 4, cs,
                                             kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
    CGColorSpaceRelease(cs);
    if (!ctx) return {};
    CGContextSetInterpolationQuality(ctx, kCGInterpolationMedium);
    CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), cg);
    CGContextRelease(ctx);
    return KomaReferenceMatch::analyze_rgba8(buf.data(), w, h, true);
}

static NSDictionary* cluster_and_pick(
    const std::vector<CandidatePhoto>& candidates,
    double distanceThreshold,
    bool idIsPhotoId,
    const FallbackJpegFn& fallbackJpeg = nullptr
) {
    const double thresh = std::clamp(distanceThreshold, 0.05, 1.80);
    struct Evaluated {
        CandidatePhoto info;
        VNFeaturePrintObservation* fp = nil;
        KomaReferenceMatch::ImageStats stats;
        NSMutableDictionary* cullDict = nil;
        double overallScore = 0.0;
        double sharpnessScore = 0.0;
        NSInteger recommendedRating = 3;
    };

    std::vector<Evaluated> items;
    items.reserve(candidates.size());

    for (const auto& c : candidates) {
        @autoreleasepool {
            CGImageRef cg = load_cluster_thumb(c, fallbackJpeg);
            if (!cg) continue;
            Evaluated ev;
            ev.info = c;
            ev.fp = compute_feature_print(cg);
            ev.stats = analyze_cgimage_stats(cg);
            CGImageRelease(cg);
            if (!ev.stats.valid) continue;

            double shClip = (ev.stats.chClipLow[0] + ev.stats.chClipLow[1] + ev.stats.chClipLow[2]) / 3.0;
            double hiClip = (ev.stats.chClipHigh[0] + ev.stats.chClipHigh[1] + ev.stats.chClipHigh[2]) / 3.0;
            ev.cullDict = [KomaReferenceMatch::cull_score_dict(ev.stats, shClip, hiClip) mutableCopy];
            if (idIsPhotoId) {
                ev.cullDict[@"photoId"] = c.identifier;
                ev.cullDict[@"filename"] = c.filename;
                ev.cullDict[@"isRaw"] = @(c.isRaw);
            } else {
                ev.cullDict[@"input"] = c.identifier;
            }
            ev.overallScore = [ev.cullDict[@"overallScore"] doubleValue];
            ev.sharpnessScore = [ev.cullDict[@"sharpnessScore"] doubleValue];
            ev.recommendedRating = [ev.cullDict[@"recommendedRating"] integerValue];
            items.push_back(std::move(ev));
        }
    }

    const size_t N = items.size();
    std::vector<std::vector<float>> distMat(N, std::vector<float>(N, 0.f));
    bool usedVision = false;
    for (size_t i = 0; i < N; ++i) {
        for (size_t j = i + 1; j < N; ++j) {
            float d = 1.0f;
            if (items[i].fp && items[j].fp) {
                NSError* err = nil;
                if ([items[i].fp computeDistance:&d toFeaturePrintObservation:items[j].fp error:&err]) {
                    usedVision = true;
                } else {
                    d = stats_fallback_distance(items[i].stats, items[j].stats);
                }
            } else {
                d = stats_fallback_distance(items[i].stats, items[j].stats);
            }
            distMat[i][j] = distMat[j][i] = d;
        }
    }

    // Complete-linkage agglomerative clustering so distinct scenes never chain across bridges
    std::vector<std::vector<size_t>> groups;
    groups.reserve(N);
    for (size_t i = 0; i < N; ++i) groups.push_back({i});

    while (groups.size() > 1) {
        double bestPairDist = thresh + 1.0;
        size_t mergeA = 0, mergeB = 0;
        for (size_t a = 0; a < groups.size(); ++a) {
            for (size_t b = a + 1; b < groups.size(); ++b) {
                float maxD = 0.f;
                for (size_t u : groups[a]) {
                    for (size_t v : groups[b]) {
                        maxD = std::max(maxD, distMat[u][v]);
                    }
                }
                if (maxD <= thresh && maxD < bestPairDist) {
                    bestPairDist = maxD;
                    mergeA = a;
                    mergeB = b;
                }
            }
        }
        if (bestPairDist > thresh) break;
        groups[mergeA].insert(groups[mergeA].end(), groups[mergeB].begin(), groups[mergeB].end());
        groups.erase(groups.begin() + mergeB);
    }

    NSMutableArray* clusterArr = [NSMutableArray arrayWithCapacity:groups.size()];
    for (auto& g : groups) {
        std::sort(g.begin(), g.end(), [&](size_t a, size_t b) {
            if (std::fabs(items[a].overallScore - items[b].overallScore) > 0.05) {
                return items[a].overallScore > items[b].overallScore;
            }
            return items[a].sharpnessScore > items[b].sharpnessScore;
        });
        double pairSum = 0.0;
        int pairCnt = 0;
        for (size_t ii = 0; ii < g.size(); ++ii) {
            for (size_t jj = ii + 1; jj < g.size(); ++jj) {
                pairSum += distMat[g[ii]][g[jj]];
                ++pairCnt;
            }
        }
        double avgDist = pairCnt > 0 ? (pairSum / pairCnt) : 0.0;
        size_t bestIdx = g[0];
        NSMutableArray* members = [NSMutableArray arrayWithCapacity:g.size()];
        for (size_t idx : g) {
            NSMutableDictionary* m = [items[idx].cullDict mutableCopy];
            m[@"distanceToBest"] = @(std::round(distMat[idx][bestIdx] * 1000.0) / 1000.0);
            m[@"isBestPick"] = @(idx == bestIdx);
            [members addObject:m];
        }
        [clusterArr addObject:@{
            @"count": @(g.size()),
            @"isBurst": @(g.size() > 1),
            @"avgDistance": @(std::round(avgDist * 1000.0) / 1000.0),
            @"bestPick": members.firstObject,
            @"members": members,
        }];
    }

    [clusterArr sortUsingComparator:^NSComparisonResult(NSDictionary* a, NSDictionary* b) {
        return [b[@"bestPick"][@"overallScore"] compare:a[@"bestPick"][@"overallScore"]];
    }];

    NSMutableArray* finalized = [NSMutableArray arrayWithCapacity:clusterArr.count];
    NSMutableArray* bestPicks = [NSMutableArray arrayWithCapacity:clusterArr.count];
    for (NSUInteger idx = 0; idx < clusterArr.count; ++idx) {
        NSMutableDictionary* c = [clusterArr[idx] mutableCopy];
        c[@"clusterId"] = @(idx + 1);
        [finalized addObject:c];
        [bestPicks addObject:c[@"bestPick"]];
    }

    return @{
        @"ok": @YES,
        @"engine": usedVision ? @"apple_vision_feature_print" : @"oklab_descriptor_fallback",
        @"evaluatedCount": @(N),
        @"clusterCount": @(finalized.count),
        @"distanceThreshold": @(std::round(thresh * 1000.0) / 1000.0),
        @"bestPicks": bestPicks,
        @"clusters": finalized,
    };
}

} // namespace KomaBurstCluster
