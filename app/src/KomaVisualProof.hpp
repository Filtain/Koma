#pragma once
#import <Cocoa/Cocoa.h>
#import <CoreGraphics/CoreGraphics.h>
#import <ImageIO/ImageIO.h>
#import "KomaReferenceMatch.hpp"
#include <algorithm>
#include <cmath>

// Real-time Visual Proof compositor for Dual-Track AI Inspection (Track B).
// Generates:
//   - "compare": Side-by-side ORIGINAL | GRADED (or TARGET | REFERENCE) contact proof
//   - "crop":    High-detail ROI crop for inspecting focus, grain, skin, halation
//   - "scopes":  Rendered image + live RGB Tone Curve, RGB Parade Histogram & Gamut telemetry HUD
namespace KomaVisualProof {

static CGImageRef resize_if_needed(CGImageRef src, size_t maxEdge) {
    if (!src) return nullptr;
    size_t w = CGImageGetWidth(src), h = CGImageGetHeight(src);
    if (!maxEdge || std::max(w, h) <= maxEdge) return CGImageRetain(src);
    double s = double(maxEdge) / double(std::max(w, h));
    size_t nw = std::max<size_t>(1, size_t(std::lround(w * s)));
    size_t nh = std::max<size_t>(1, size_t(std::lround(h * s)));
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef ctx = CGBitmapContextCreate(nullptr, nw, nh, 8, nw * 4, cs,
                                             kCGBitmapByteOrderDefault | kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(cs);
    if (!ctx) return CGImageRetain(src);
    CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
    CGContextDrawImage(ctx, CGRectMake(0, 0, nw, nh), src);
    CGImageRef out = CGBitmapContextCreateImage(ctx);
    CGContextRelease(ctx);
    return out ?: CGImageRetain(src);
}

static void draw_label_pill(CGContextRef ctx, NSString* text, CGFloat x, CGFloat y) {
    if (!text.length) return;
    NSGraphicsContext* prev = [NSGraphicsContext currentContext];
    NSGraphicsContext* nsCtx = [NSGraphicsContext graphicsContextWithCGContext:ctx flipped:NO];
    [NSGraphicsContext setCurrentContext:nsCtx];
    NSDictionary* attrs = @{
        NSFontAttributeName: [NSFont monospacedSystemFontOfSize:13 weight:NSFontWeightSemibold],
        NSForegroundColorAttributeName: [NSColor colorWithWhite:0.96 alpha:1.0],
    };
    NSSize sz = [text sizeWithAttributes:attrs];
    CGRect pill = CGRectMake(x, y, sz.width + 18, sz.height + 8);
    NSBezierPath* bp = [NSBezierPath bezierPathWithRoundedRect:pill xRadius:6 yRadius:6];
    [[NSColor colorWithWhite:0.06 alpha:0.78] setFill];
    [bp fill];
    [[NSColor colorWithWhite:1.0 alpha:0.18] setStroke];
    bp.lineWidth = 1.0;
    [bp stroke];
    [text drawAtPoint:NSMakePoint(x + 9, y + 4) withAttributes:attrs];
    [NSGraphicsContext setCurrentContext:prev];
}

// High-detail ROI crop: roi = [x, y, w, h] in top-left normalized [0..1] coords.
static CGImageRef render_crop(CGImageRef src, NSArray* roi, size_t maxEdge = 1600) {
    if (!src) return nullptr;
    size_t iw = CGImageGetWidth(src), ih = CGImageGetHeight(src);
    double rx = 0.25, ry = 0.25, rw = 0.50, rh = 0.50;
    if ([roi isKindOfClass:NSArray.class] && roi.count == 4) {
        rx = std::clamp([roi[0] doubleValue], 0.0, 0.95);
        ry = std::clamp([roi[1] doubleValue], 0.0, 0.95);
        rw = std::clamp([roi[2] doubleValue], 0.05, 1.0 - rx);
        rh = std::clamp([roi[3] doubleValue], 0.05, 1.0 - ry);
    }
    CGRect rect = CGRectMake(std::floor(rx * iw), std::floor(ry * ih),
                             std::max(16.0, std::floor(rw * iw)),
                             std::max(16.0, std::floor(rh * ih)));
    CGImageRef cropped = CGImageCreateWithImageInRect(src, rect);
    if (!cropped) return resize_if_needed(src, maxEdge);
    CGImageRef sized = resize_if_needed(cropped, maxEdge);
    CGImageRelease(cropped);
    return sized;
}

// Side-by-side contact sheet: leftImg | rightImg with clean labels.
static CGImageRef render_side_by_side(CGImageRef leftImg, CGImageRef rightImg,
                                      NSString* leftLabel, NSString* rightLabel,
                                      size_t maxTotalWidth = 1600) {
    if (!leftImg || !rightImg) return leftImg ? CGImageRetain(leftImg) : (rightImg ? CGImageRetain(rightImg) : nullptr);
    const size_t gap = 8;
    const size_t pad = 12;
    size_t availW = maxTotalWidth > (2 * pad + gap + 64) ? (maxTotalWidth - 2 * pad - gap) : 1200;
    size_t halfMaxW = availW / 2;

    double lw = CGImageGetWidth(leftImg), lh = CGImageGetHeight(leftImg);
    double rw = CGImageGetWidth(rightImg), rh = CGImageGetHeight(rightImg);
    double targetH = std::min({double(halfMaxW) * (lh / std::max(lw, 1.0)),
                               double(halfMaxW) * (rh / std::max(rw, 1.0)),
                               960.0});
    targetH = std::max(targetH, 160.0);
    size_t dlw = std::max<size_t>(1, size_t(std::lround(targetH * lw / std::max(lh, 1.0))));
    size_t drw = std::max<size_t>(1, size_t(std::lround(targetH * rw / std::max(rh, 1.0))));
    if (dlw + drw > availW) {
        double shrink = double(availW) / double(dlw + drw);
        dlw = std::max<size_t>(1, size_t(std::lround(dlw * shrink)));
        drw = std::max<size_t>(1, size_t(std::lround(drw * shrink)));
        targetH = std::max(120.0, targetH * shrink);
    }
    size_t dh = std::max<size_t>(1, size_t(std::lround(targetH)));
    size_t totalW = pad * 2 + dlw + gap + drw;
    size_t totalH = pad * 2 + dh;

    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef ctx = CGBitmapContextCreate(nullptr, totalW, totalH, 8, totalW * 4, cs,
                                             kCGBitmapByteOrderDefault | kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(cs);
    if (!ctx) return CGImageRetain(rightImg);

    CGContextSetRGBFillColor(ctx, 0.06, 0.065, 0.075, 1.0);
    CGContextFillRect(ctx, CGRectMake(0, 0, totalW, totalH));
    CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
    CGContextDrawImage(ctx, CGRectMake(pad, pad, dlw, dh), leftImg);
    CGContextDrawImage(ctx, CGRectMake(pad + dlw + gap, pad, drw, dh), rightImg);

    draw_label_pill(ctx, leftLabel ?: @"ORIGINAL", pad + 10, totalH - pad - 34);
    draw_label_pill(ctx, rightLabel ?: @"GRADED", pad + dlw + gap + 10, totalH - pad - 34);

    CGImageRef out = CGBitmapContextCreateImage(ctx);
    CGContextRelease(ctx);
    return out ?: CGImageRetain(rightImg);
}

// Dual-Track Scopes Composite: Rendered Image on top + Visual RGB Tone Curve, RGB Parade & Gamut HUD strip below.
static CGImageRef render_with_scopes_hud(CGImageRef mainImg, const KomaReferenceMatch::ImageStats& st,
                                         double shadowClipPct, double highlightClipPct,
                                         size_t maxEdge = 1600) {
    if (!mainImg) return nullptr;
    CGImageRef img = resize_if_needed(mainImg, maxEdge);
    size_t iw = CGImageGetWidth(img), ih = CGImageGetHeight(img);
    size_t hudH = 176;
    size_t totalW = std::max<size_t>(iw, 720);
    size_t totalH = ih + hudH;

    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef ctx = CGBitmapContextCreate(nullptr, totalW, totalH, 8, totalW * 4, cs,
                                             kCGBitmapByteOrderDefault | kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(cs);
    if (!ctx) return img;

    CGContextSetRGBFillColor(ctx, 0.055, 0.06, 0.07, 1.0);
    CGContextFillRect(ctx, CGRectMake(0, 0, totalW, totalH));
    CGFloat imgX = (totalW - iw) * 0.5;
    CGContextDrawImage(ctx, CGRectMake(imgX, hudH, iw, ih), img);
    CGImageRelease(img);

    // HUD separator line
    CGContextSetRGBStrokeColor(ctx, 1, 1, 1, 0.14);
    CGContextSetLineWidth(ctx, 1.0);
    CGContextMoveToPoint(ctx, 0, hudH - 0.5);
    CGContextAddLineToPoint(ctx, totalW, hudH - 0.5);
    CGContextStrokePath(ctx);

    CGFloat pad = 16;
    CGFloat boxH = hudH - 42;
    CGFloat boxY = 14;
    CGFloat colW = (totalW - pad * 4) / 3.0;

    // Panel 1: 16-bin RGB Parade Histogram
    CGRect p1 = CGRectMake(pad, boxY, colW, boxH);
    CGContextSetRGBFillColor(ctx, 0.09, 0.095, 0.11, 1.0);
    CGContextFillRect(ctx, p1);
    float maxBin = 0.01f;
    for (int c = 0; c < 3; ++c)
        for (int b = 0; b < 16; ++b) maxBin = std::max(maxBin, st.rgbHist16[c][b]);
    const CGFloat chColors[3][3] = {{0.95, 0.34, 0.34}, {0.32, 0.88, 0.48}, {0.36, 0.62, 0.98}};
    for (int c = 0; c < 3; ++c) {
        CGContextSetRGBStrokeColor(ctx, chColors[c][0], chColors[c][1], chColors[c][2], 0.90);
        CGContextSetLineWidth(ctx, 2.0);
        CGContextBeginPath(ctx);
        for (int b = 0; b < 16; ++b) {
            CGFloat x = p1.origin.x + (b + 0.5) / 16.0 * p1.size.width;
            CGFloat y = p1.origin.y + std::clamp(st.rgbHist16[c][b] / maxBin, 0.f, 1.f) * (p1.size.height - 8) + 4;
            if (b == 0) CGContextMoveToPoint(ctx, x, y);
            else CGContextAddLineToPoint(ctx, x, y);
        }
        CGContextStrokePath(ctx);
    }

    // Panel 2: Cumulative Tone & RGB Percentile Curve
    CGRect p2 = CGRectMake(pad * 2 + colW, boxY, colW, boxH);
    CGContextSetRGBFillColor(ctx, 0.09, 0.095, 0.11, 1.0);
    CGContextFillRect(ctx, p2);
    // Diagonal reference line
    CGContextSetRGBStrokeColor(ctx, 1, 1, 1, 0.18);
    CGContextSetLineWidth(ctx, 1.0);
    CGContextMoveToPoint(ctx, p2.origin.x, p2.origin.y);
    CGContextAddLineToPoint(ctx, p2.origin.x + p2.size.width, p2.origin.y + p2.size.height);
    CGContextStrokePath(ctx);
    // RGB percentile curves (p05, p25, p50, p75, p95)
    const double qx[5] = {0.05, 0.25, 0.50, 0.75, 0.95};
    for (int c = 0; c < 3; ++c) {
        const float vals[5] = {st.rgbP05[c], st.rgbP25[c], st.rgbP50[c], st.rgbP75[c], st.rgbP95[c]};
        CGContextSetRGBStrokeColor(ctx, chColors[c][0], chColors[c][1], chColors[c][2], 0.85);
        CGContextSetLineWidth(ctx, 1.6);
        CGContextBeginPath(ctx);
        for (int i = 0; i < 5; ++i) {
            CGFloat x = p2.origin.x + qx[i] * p2.size.width;
            CGFloat y = p2.origin.y + std::clamp(vals[i], 0.f, 1.f) * p2.size.height;
            if (i == 0) CGContextMoveToPoint(ctx, x, y);
            else CGContextAddLineToPoint(ctx, x, y);
        }
        CGContextStrokePath(ctx);
    }
    // Master luminance curve
    const float tc[11] = {st.p00, st.p10, st.p20, st.p30, st.p40, st.p50, st.p60, st.p70, st.p80, st.p90, st.p100};
    CGContextSetRGBStrokeColor(ctx, 1, 1, 1, 0.95);
    CGContextSetLineWidth(ctx, 2.0);
    CGContextBeginPath(ctx);
    for (int i = 0; i < 11; ++i) {
        CGFloat x = p2.origin.x + (i / 10.0) * p2.size.width;
        CGFloat y = p2.origin.y + std::clamp(tc[i], 0.f, 1.f) * p2.size.height;
        if (i == 0) CGContextMoveToPoint(ctx, x, y);
        else CGContextAddLineToPoint(ctx, x, y);
    }
    CGContextStrokePath(ctx);

    // Panel 3: Telemetry & Gamut Summary Card
    CGRect p3 = CGRectMake(pad * 3 + colW * 2, boxY, colW, boxH);
    CGContextSetRGBFillColor(ctx, 0.09, 0.095, 0.11, 1.0);
    CGContextFillRect(ctx, p3);

    NSGraphicsContext* prev = [NSGraphicsContext currentContext];
    NSGraphicsContext* nsCtx = [NSGraphicsContext graphicsContextWithCGContext:ctx flipped:NO];
    [NSGraphicsContext setCurrentContext:nsCtx];
    NSDictionary* hdrAttr = @{
        NSFontAttributeName: [NSFont monospacedSystemFontOfSize:11 weight:NSFontWeightSemibold],
        NSForegroundColorAttributeName: [NSColor colorWithWhite:0.78 alpha:1.0],
    };
    NSDictionary* txtAttr = @{
        NSFontAttributeName: [NSFont monospacedSystemFontOfSize:11 weight:NSFontWeightRegular],
        NSForegroundColorAttributeName: [NSColor colorWithWhite:0.92 alpha:1.0],
    };
    [@"RGB HISTOGRAM" drawAtPoint:NSMakePoint(p1.origin.x, hudH - 22) withAttributes:hdrAttr];
    [@"TONE & RGB CURVES" drawAtPoint:NSMakePoint(p2.origin.x, hudH - 22) withAttributes:hdrAttr];
    [@"GAMUT & SCOPES" drawAtPoint:NSMakePoint(p3.origin.x, hudH - 22) withAttributes:hdrAttr];

    NSString* summary = [NSString stringWithFormat:
        @"P50: %.2f  Con: %.2f  DR: %.1f EV\n"
        @"Clip Shd: %.1f%%  Hi: %.1f%%\n"
        @"Out-sRGB: %.1f%%  Out-P3: %.1f%%\n"
        @"Mid OkLab: a=%+.3f b=%+.3f\n"
        @"Sharp: %.0f  Skin L: %.2f",
        st.p50, st.contrast, st.dynamicRangeStops,
        shadowClipPct, highlightClipPct,
        st.outOfSrgbPct, st.outOfP3Pct,
        st.midA, st.midB,
        st.sharpnessScore, st.skinLuma];
    [summary drawInRect:CGRectInset(p3, 10, 8) withAttributes:txtAttr];
    [NSGraphicsContext setCurrentContext:prev];

    CGImageRef out = CGBitmapContextCreateImage(ctx);
    CGContextRelease(ctx);
    return out;
}

} // namespace KomaVisualProof
