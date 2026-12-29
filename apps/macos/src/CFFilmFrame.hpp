#pragma once
#include "../../../core/recipes/koma_defaults.gen.hpp"

#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>

#include <cstdint>
#include <string>

struct CFFilmFrameOptions {
    NSDictionary* corrections = nil; // Applied to the photo before mounting
    NSDictionary* mount = nil;       // Serializable layout only
    NSDictionary* metadata = nil;    // Source-specific, never pasted into another edit
    bool enable_film_border = false;
    bool enable_date_back   = false;
    float format_width_mm   = 36.0f;  // 18=Half, 36=135, 56=120, 120=4x5
    int date_style          = 0;      // 0: '26 12 10 | 1: 2026.12.10 | 2: 12 10 '26
    std::string date_text;            // Custom override or formatted date string; empty = auto from captured_at
    std::string captured_at;          // Raw EXIF DateTimeOriginal / ISO timestamp
    int frame_number        = 24;     // 1..36 (or 1..12 for 120)
    std::string recipe_id   = koma::recipes::defaultRecipe;
    std::string film_code   = "KODAK PORTRA 400";
};

// Normalized insets [0..1] of the exposed inner photo inside the framed image
// (used by UI split-compare to align the original image pixel-for-pixel inside the film gate)
struct CFFrameInset {
    float top    = 0.0f;
    float right  = 0.0f;
    float bottom = 0.0f;
    float left   = 0.0f;
};

NSDictionary* cf_photo_metadata(NSString* path);
// Use the same layout functions for the file picker and the final render.
CGSize cf_mount_extent(CGSize input,const CFFilmFrameOptions& opt);
CGSize cf_frame_extent(CGSize input,const CFFilmFrameOptions& opt);
CGImageRef cf_mount_photo(CGImageRef photo, const CFFilmFrameOptions& opt,
                          bool bits16, CFFrameInset* inset);

// Parse framing fields from an edit/action NSDictionary into CFFilmFrameOptions.
void cf_parse_film_frame_options(NSDictionary* dict,
                                 NSString* fallbackCapturedAt,
                                 NSString* photoIdOrName,
                                 CFFilmFrameOptions* out, NSDictionary* metadata = nil);

// Extract YYYY-MM-DD from EXIF/file metadata if captured_at is empty.
std::string cf_extract_photo_date_ymd(NSString* filePath, NSString* capturedAt);

// Format YYYY-MM-DD (or raw string) into Quartz Date Back text according to date_style.
std::string cf_format_quartz_date(const std::string& rawDate, int dateStyle);

// Composite Quartz Date Back (inside photo emulsion) and/or authentic Physical Film Border
// (135 / Half-Frame / 120 / 4x5 sheet with stock-accurate edge markings, DX ticks, sprockets,
// and 4x5 manufacturer code notches). Preserves the source photo's RGB color space (e.g. Display P3,
// Adobe RGB, ProPhoto RGB, sRGB) in both 8-bit and 16-bit integer contexts.
// Returns a newly retained CGImageRef (caller must CGImageRelease).
CGImageRef cf_apply_film_frame(CGImageRef srcPhoto,
                               const CFFilmFrameOptions& opt,
                               bool bits16,
                               CFFrameInset* outInset);

// Compose two independently developed/graded half-frame exposures side-by-side into
// a single 36x24mm frame with an authentic emulsion septum divider.
// style: 0 = 135 sprocket film border, 1 = darkroom matte border, 2 = archival gallery white.
CGImageRef cf_compose_half_frame_diptych(CGImageRef leftPhoto,
                                         CGImageRef rightPhoto,
                                         const CFFilmFrameOptions& opt,
                                         bool bits16,
                                         double septumPct,
                                         int style,
                                         bool crop34);

// Render a physical-scale Darkroom Contact Sheet / Light Table export.
// items: array of @{@"image": (__bridge id)CGImageRef, @"formatMm": @(36), @"frameNum": @(1), @"label": @"..."}
// theme: 0 = 5000K backlit light table, 1 = 3200K warm light table, 2 = darkroom charcoal contact paper.
CGImageRef cf_render_contact_sheet(NSArray<NSDictionary*>* items,
                                   NSString* title,
                                   int theme,
                                   bool bits16);

// Shared ColorSync-safe helpers for mount & film-frame canvas rendering.
// Inherits photo's RGB output color space (falling back to kCGColorSpaceSRGB if null, non-RGB,
// indexed, or unsupported for integer bitmap contexts). Caller must CGColorSpaceRelease.
static inline CGColorSpaceRef cf_canvas_color_space(CGImageRef photo) {
    CGColorSpaceRef src = photo ? CGImageGetColorSpace(photo) : nullptr;
    if (src &&
        CGColorSpaceGetModel(src) == kCGColorSpaceModelRGB &&
        CGColorSpaceSupportsOutput(src) &&
        !CGColorSpaceUsesExtendedRange(src)) {
        return CGColorSpaceRetain(src);
    }
    if (src &&
        CGColorSpaceGetModel(src) == kCGColorSpaceModelRGB &&
        CGColorSpaceUsesExtendedRange(src) &&
        CGColorSpaceIsWideGamutRGB(src)) {
        return CGColorSpaceCreateWithName(kCGColorSpaceDisplayP3);
    }
    return CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
}

// Create an 8-bit or 16-bit premultiplied RGBA bitmap context inheriting photo's color space,
// falling back to sRGB if the inherited profile is rejected by CGBitmapContextCreate.
// If outSpace is non-null and a context is returned, *outSpace receives a retained CGColorSpaceRef.
static inline CGContextRef cf_create_canvas_context(size_t width, size_t height, bool bits16,
                                                    CGImageRef photo,
                                                    CGColorSpaceRef* outSpace = nullptr) {
    const size_t bpc = bits16 ? 16 : 8;
    const size_t bpr = width * (bits16 ? 8 : 4);
    const CGBitmapInfo bi = bits16 ? (kCGBitmapByteOrder16Host | kCGImageAlphaPremultipliedLast)
                                   : (kCGBitmapByteOrderDefault | kCGImageAlphaPremultipliedLast);
    CGColorSpaceRef cs = cf_canvas_color_space(photo);
    CGContextRef ctx = CGBitmapContextCreate(nullptr, width, height, bpc, bpr, cs, bi);
    if (!ctx) {
        CGColorSpaceRelease(cs);
        cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        ctx = CGBitmapContextCreate(nullptr, width, height, bpc, bpr, cs, bi);
    }
    if (ctx && outSpace) {
        *outSpace = cs;
    } else {
        CGColorSpaceRelease(cs);
    }
    return ctx;
}

// Create an explicit sRGB CGColorRef so ColorSync converts UI/border/ink colors accurately
// into wide-gamut contexts (Display P3 / Adobe RGB / ProPhoto RGB) without oversaturating them.
static inline CGColorRef cf_create_srgb_color(CGFloat r, CGFloat g, CGFloat b, CGFloat a) {
    static CGColorSpaceRef srgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    const CGFloat comps[4] = {r, g, b, a};
    return CGColorCreate(srgb, comps);
}

static inline void cf_set_srgb_fill(CGContextRef ctx, CGFloat r, CGFloat g, CGFloat b, CGFloat a) {
    CGColorRef c = cf_create_srgb_color(r, g, b, a);
    CGContextSetFillColorWithColor(ctx, c);
    CGColorRelease(c);
}

static inline void cf_set_srgb_stroke(CGContextRef ctx, CGFloat r, CGFloat g, CGFloat b, CGFloat a) {
    CGColorRef c = cf_create_srgb_color(r, g, b, a);
    CGContextSetStrokeColorWithColor(ctx, c);
    CGColorRelease(c);
}
